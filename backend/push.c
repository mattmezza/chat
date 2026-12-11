#include "chat.h"
#include "contracts.gen.h"
#include "bare_http_client.h"
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool suffix(const char *host, const char *tail)
{
    size_t h=strlen(host), t=strlen(tail);
    return h>t && !strcmp(host+h-t,tail);
}

static const char *push_origin(const char *endpoint, char origin[128])
{
    if (strncmp(endpoint,"https://",8) || strlen(endpoint)>2048 || strpbrk(endpoint,"\r\n\t #\\"))
        return NULL;
    const char *path=strchr(endpoint+8,'/');
    if (!path || path-endpoint>=128 || !path[1] || path[1]=='/') return NULL;
    memcpy(origin,endpoint,(size_t)(path-endpoint));
    origin[path-endpoint]=0;
    const char *host=origin+8;
    if (strspn(host,"abcdefghijklmnopqrstuvwxyz0123456789.-")!=strlen(host)) return NULL;
    return !strcmp(host,"fcm.googleapis.com") || !strcmp(host,"android.googleapis.com") ||
        !strcmp(host,"updates.push.services.mozilla.com") || !strcmp(host,"push.helium.computer") ||
        suffix(host,".push.apple.com") || suffix(host,".notify.windows.com") ? path : NULL;
}

static size_t b64url(const unsigned char *input, size_t len, char *out)
{
    size_t n=(size_t)EVP_EncodeBlock((unsigned char *)out,input,(int)len);
    while (n && out[n-1]=='=') n--;
    out[n]=0;
    for (size_t i=0;i<n;i++) {
        if (out[i]=='+') out[i]='-';
        else if (out[i]=='/') out[i]='_';
    }
    return n;
}

static bool unbase(const char *encoded, unsigned char *out, size_t expect)
{
    char padded[96];
    unsigned char buffer[72];
    size_t n=strlen(encoded);
    if (n!=(expect*8+5)/6 || n>=sizeof(padded)-4 ||
        strspn(encoded,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")!=n) return false;
    for (size_t i=0;i<n;i++)
        padded[i]=encoded[i]=='-' ? '+' : encoded[i]=='_' ? '/' : encoded[i];
    size_t trailing=(4-n%4)%4;
    memset(padded+n,'=',trailing);
    if (EVP_DecodeBlock(buffer,(const unsigned char *)padded,(int)(n+trailing))!=(int)(expect+trailing))
        return false;
    memcpy(out,buffer,expect);
    return true;
}

static int reject_password(char *buffer, int size, int flag, void *opaque)
{
    (void)buffer; (void)size; (void)flag; (void)opaque;
    return 0;
}

static EVP_PKEY *read_key(void)
{
    const char *path=getenv("CHAT_VAPID_KEY_FILE");
    FILE *file=path && *path ? fopen(path,"rb") : NULL;
    if (!file) return NULL;
    EVP_PKEY *key=PEM_read_PrivateKey(file,NULL,reject_password,NULL);
    fclose(file);
    char curve[32];
    if (key && EVP_PKEY_is_a(key,"EC") &&
        EVP_PKEY_get_utf8_string_param(key,OSSL_PKEY_PARAM_GROUP_NAME,curve,sizeof(curve),NULL) &&
        !strcmp(curve,"prime256v1")) return key;
    EVP_PKEY_free(key);
    return NULL;
}

static bool public_point(EVP_PKEY *key, unsigned char out[65])
{
    size_t n=0;
    return key && EVP_PKEY_get_octet_string_param(key,OSSL_PKEY_PARAM_PUB_KEY,out,65,&n) && n==65 && out[0]==4;
}

/* The key is parsed once per CHAT_VAPID_KEY_FILE path, and each push service's JWT (valid 60 minutes) is
 * reused for 50. ponytail: 16 cached push origins, the one expiring first is replaced. */
static pthread_mutex_t vapid_lock=PTHREAD_MUTEX_INITIALIZER;
static EVP_PKEY *vapid_key;
static char vapid_path[4096];
static struct { char origin[128], header[800]; time_t until; } vapid_tokens[16];

/* Caller holds vapid_lock. */
static EVP_PKEY *cached_key(void)
{
    const char *path=getenv("CHAT_VAPID_KEY_FILE");
    if (!path) path="";
    if (!vapid_key || strcmp(path,vapid_path)) {
        EVP_PKEY_free(vapid_key);
        vapid_key=read_key();
        snprintf(vapid_path,sizeof(vapid_path),"%s",path);
        memset(vapid_tokens,0,sizeof(vapid_tokens));
    }
    return vapid_key;
}

bool push_keygen(void)
{
    EVP_PKEY *key=EVP_EC_gen("prime256v1");
    bool generated=key && PEM_write_PrivateKey(stdout,key,NULL,NULL,0,NULL,NULL)==1;
    EVP_PKEY_free(key);
    return generated;
}

bool push_configured(void)
{
    pthread_mutex_lock(&vapid_lock);
    bool ready=cached_key()!=NULL;
    pthread_mutex_unlock(&vapid_lock);
    return ready;
}

static EVP_PKEY *peer_key(unsigned char pub[65])
{
    char group[]="prime256v1";
    OSSL_PARAM params[]={
        OSSL_PARAM_construct_utf8_string(OSSL_PKEY_PARAM_GROUP_NAME,group,0),
        OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_PUB_KEY,pub,65),
        OSSL_PARAM_construct_end()
    };
    EVP_PKEY *peer=NULL;
    EVP_PKEY_CTX *ctx=EVP_PKEY_CTX_new_from_name(NULL,"EC",NULL);
    if (ctx && EVP_PKEY_fromdata_init(ctx)>0)
        EVP_PKEY_fromdata(ctx,&peer,EVP_PKEY_PUBLIC_KEY,params);
    EVP_PKEY_CTX_free(ctx);
    return peer;
}

static bool mac(const unsigned char *key, size_t length, const void *in, size_t n, unsigned char out[32])
{
    unsigned int size=0;
    return HMAC(EVP_sha256(),key,(int)length,in,n,out,&size) && size==32;
}

/* Single final RFC 8291 record. Each delivery derives a fresh ECDH key and salt. */
static size_t encrypt_payload(const char *text, const char *p256dh, const char *auth, unsigned char out[1536])
{
    size_t length=strlen(text), secret_length=32;
    if (length>1400) return 0;
    unsigned char client[65], token[16], server[65], secret[32], salt[16], ikm[32], prk[32], cek[32], nonce[32];
    if (!unbase(p256dh,client,65) || !unbase(auth,token,16) || RAND_bytes(salt,sizeof(salt))!=1) return 0;
    EVP_PKEY *peer=peer_key(client), *key=EVP_EC_gen("prime256v1");
    EVP_PKEY_CTX *agree=key ? EVP_PKEY_CTX_new(key,NULL) : NULL;
    bool derived=agree && peer && public_point(key,server) && EVP_PKEY_derive_init(agree)>0 &&
        EVP_PKEY_derive_set_peer(agree,peer)>0 && EVP_PKEY_derive(agree,secret,&secret_length)>0 && secret_length==32;
    EVP_PKEY_CTX_free(agree);
    EVP_PKEY_free(peer);
    EVP_PKEY_free(key);
    unsigned char info[145]="WebPush: info";
    memcpy(info+14,client,65);
    memcpy(info+79,server,65);
    info[144]=1;
    if (!derived || !mac(token,sizeof(token),secret,sizeof(secret),prk) ||
        !mac(prk,sizeof(prk),info,sizeof(info),ikm) || !mac(salt,sizeof(salt),ikm,sizeof(ikm),prk) ||
        !mac(prk,sizeof(prk),"Content-Encoding: aes128gcm\0\1",sizeof("Content-Encoding: aes128gcm\0\1")-1,cek) ||
        !mac(prk,sizeof(prk),"Content-Encoding: nonce\0\1",sizeof("Content-Encoding: nonce\0\1")-1,nonce)) return 0;
    memcpy(out,salt,16);
    memcpy(out+16,"\0\0\x10\0\x41",5);
    memcpy(out+21,server,65);
    unsigned char plain[1401];
    memcpy(plain,text,length);
    plain[length]=2;
    EVP_CIPHER_CTX *cipher=EVP_CIPHER_CTX_new();
    int n=0, final=0;
    bool made=cipher && EVP_EncryptInit_ex(cipher,EVP_aes_128_gcm(),NULL,NULL,NULL)==1 &&
        EVP_EncryptInit_ex(cipher,NULL,NULL,cek,nonce)==1 &&
        EVP_EncryptUpdate(cipher,out+86,&n,plain,(int)(length+1))==1 &&
        EVP_EncryptFinal_ex(cipher,out+86+n,&final)==1 &&
        EVP_CIPHER_CTX_ctrl(cipher,EVP_CTRL_GCM_GET_TAG,16,out+86+n+final)==1;
    EVP_CIPHER_CTX_free(cipher);
    return made ? (size_t)(86+n+final+16) : 0;
}

static bool sign_vapid(EVP_PKEY *key, const char *origin, time_t now, char out[800])
{
    unsigned char point[65], der[90], raw[64];
    size_t size=sizeof(der);
    if (!public_point(key,point)) return false;
    const char *subject=getenv("CHAT_PUSH_SUBJECT");
    Json *claims=json_object_new_object();
    add_text(claims,"aud",origin);
    add_int(claims,"exp",now+3600);
    if (subject && *subject && strlen(subject)<=150 &&
        (!strncmp(subject,"mailto:",7) || !strncmp(subject,"https://",8)))
        add_text(claims,"sub",subject);
    const char *json=json_object_to_json_string_ext(claims,JSON_C_TO_STRING_PLAIN);
    char input[560]="eyJ0eXAiOiJKV1QiLCJhbGciOiJFUzI1NiJ9.";
    size_t length=strlen(input);
    if (strlen(json)>360) {
        json_object_put(claims);
        return false;
    }
    length+=b64url((const unsigned char *)json,strlen(json),input+length);
    json_object_put(claims);
    EVP_MD_CTX *ctx=EVP_MD_CTX_new();
    bool signed_ok=ctx && EVP_DigestSignInit(ctx,NULL,EVP_sha256(),NULL,key)==1 &&
        EVP_DigestSign(ctx,der,&size,(const unsigned char *)input,length)==1;
    EVP_MD_CTX_free(ctx);
    if (!signed_ok) return false;
    const unsigned char *start=der;
    ECDSA_SIG *signature=d2i_ECDSA_SIG(NULL,&start,(long)size);
    const BIGNUM *r=NULL,*s=NULL;
    if (signature) ECDSA_SIG_get0(signature,&r,&s);
    bool valid=r && s && BN_bn2binpad(r,raw,32)==32 && BN_bn2binpad(s,raw+32,32)==32;
    ECDSA_SIG_free(signature);
    if (!valid) return false;
    char sig[90], pub[90];
    b64url(raw,sizeof(raw),sig);
    b64url(point,sizeof(point),pub);
    snprintf(out,800,"vapid t=%s.%s, k=%s",input,sig,pub);
    return true;
}

static bool vapid(const char *origin, char out[800])
{
    pthread_mutex_lock(&vapid_lock);
    EVP_PKEY *key=cached_key();
    time_t now=time(NULL);
    size_t slot=0;
    for (size_t i=0;i<sizeof(vapid_tokens)/sizeof(*vapid_tokens);i++) {
        if (vapid_tokens[i].until>now && !strcmp(vapid_tokens[i].origin,origin)) {
            memcpy(out,vapid_tokens[i].header,800);
            pthread_mutex_unlock(&vapid_lock);
            return true;
        }
        if (vapid_tokens[i].until<vapid_tokens[slot].until) slot=i;
    }
    bool made=sign_vapid(key,origin,now,out);
    if (made) {
        snprintf(vapid_tokens[slot].origin,sizeof(vapid_tokens[slot].origin),"%s",origin);
        memcpy(vapid_tokens[slot].header,out,800);
        vapid_tokens[slot].until=now+3000;
    }
    pthread_mutex_unlock(&vapid_lock);
    return made;
}

static int send_push(const char *endpoint, const char *p256dh, const char *auth, const char *body, bool test)
{
    char origin[128], authorization[800];
    const char *target=push_origin(endpoint,origin);
    if (!target) return 410;
    unsigned char payload[1536];
    size_t n=encrypt_payload(body,p256dh,auth,payload);
    if (!n || !vapid(origin,authorization)) return 0;
    const bare_http_options options={.origin=origin,.timeout_ms=2400,.max_response=8192};
    bare_http_client client;
    if (bare_curl_http(&options,&client)!=BARE_OK) return 0;
    const bare_header headers[]={
        {"Authorization",authorization},{"TTL",test ? "60" : "900"},{"Urgency",test ? "high" : "normal"},
        {"Topic",test ? "ChatTest" : "ChatActivity"},
        {"Content-Type","application/octet-stream"},{"Content-Encoding","aes128gcm"}
    };
    const bare_http_call call={.method=BARE_POST,.target=target,.headers=headers,.header_count=6,
        .body={(const char *)payload,n}};
    char response[8192];
    bare_http_buffers buffers={.body=response,.body_capacity=sizeof(response)};
    bare_http_result result;
    return bare_http_send(&client,NULL,&call,buffers,&result)==BARE_OK ? result.status : 0;
}

int push_send(const char *endpoint, const char *p256dh, const char *auth, const char *body)
{
    return send_push(endpoint,p256dh,auth,body,false);
}

bare_response *push_settings(bare_request *r)
{
    Context c;
    bool write=bare_request_method(r)==BARE_POST;
    push_subscription_input p;
    if (write && push_subscription_input_bind(r,&p)!=BARE_OK)
        return problem(r,422,"This device’s push subscription could not be saved.");
    if (!context_open(&c,r,write)) return problem(r,403,"Please sign in.");
    if (!write) {
        context_close(&c);
        unsigned char point[65];
        char text[90]="";
        pthread_mutex_lock(&vapid_lock);
        if (public_point(cached_key(),point)) b64url(point,sizeof(point),text);
        pthread_mutex_unlock(&vapid_lock);
        Json *out=json_object_new_object();
        add_text(out,"key",text);
        return reply(r,out,200);
    }
    const char *endpoint=request_string(r,p.endpoint), *p256dh=request_string(r,p.keys.p256dh),
               *auth=request_string(r,p.keys.auth);
    char origin[128];
    unsigned char pub[65], token[16];
    Id user=c.actor->id;
    bool saved=false;
    if (p.remove)
        saved=run_sql(c.db,"DELETE FROM push_subscriptions WHERE user_id=? AND endpoint=?","is",user,endpoint);
    else if (push_origin(endpoint,origin) && unbase(p256dh,pub,65) && pub[0]==4 && unbase(auth,token,16) &&
        number(c.db,"SELECT count(*) FROM push_subscriptions WHERE user_id=?","i",user)<32) {
        EVP_PKEY *peer=peer_key(pub);
        if (peer)
            saved=run_sql(c.db,"INSERT INTO push_subscriptions(user_id,endpoint,p256dh,auth,last_activity) "
                "VALUES(?1,?2,?3,?4,coalesce((SELECT max(id) FROM activity WHERE user_id=?1),0)) "
                "ON CONFLICT(endpoint) DO UPDATE SET user_id=excluded.user_id,p256dh=excluded.p256dh,auth=excluded.auth,"
                "last_activity=CASE WHEN user_id=excluded.user_id THEN last_activity ELSE excluded.last_activity END,"
                "failures=0,next_attempt=0","isss",user,endpoint,p256dh,auth);
        EVP_PKEY_free(peer);
    }
    saved=saved && context_commit(&c);
    context_close(&c);
    return saved ? ok(r) : problem(r,422,"This device’s push subscription could not be saved.");
}

bare_response *push_test(bare_request *r)
{
    push_test_input p;
    if (push_test_input_bind(r,&p)!=BARE_OK)
        return problem(r,422,"Enable push on this device first.");
    Context c;
    if (!context_open(&c,r,true)) return problem(r,403,"Please sign in.");
    const char *endpoint=request_string(r,p.endpoint);
    Json *targets=rows(c.db,"SELECT id,p256dh,auth,last_test FROM push_subscriptions WHERE user_id=? AND endpoint=?",
        "is",c.actor->id,endpoint);
    Json *target=json_object_array_get_idx(targets,0);
    Id now=time(NULL);
    int status=0;
    if (!target) status=404;
    else if (!push_configured()) status=503;
    else if (val(target,"last_test")>now-15) status=429;
    else if (!run_sql(c.db,"UPDATE push_subscriptions SET last_test=? WHERE id=?","ii",now,val(target,"id")) ||
        !context_commit(&c)) status=503;
    context_close(&c);
    bare_response *response;
    if (status==404) response=problem(r,404,"Enable push on this device first.");
    else if (status==429) response=problem(r,429,"Wait 15 seconds between push tests.");
    else if (status==503) response=problem(r,503,"Push is unavailable right now.");
    else {
        int sent=send_push(endpoint,str(target,"p256dh"),str(target,"auth"),
            "{\"test\":true,\"title\":\"Super Simple Chat\",\"body\":\"Push notifications are working on this device.\"}",true);
        if (sent>=200 && sent<300) response=ok(r);
        else if (sent==404 || sent==410)
            response=problem(r,410,"This subscription has expired. Disable and re-enable push on this device.");
        else response=problem(r,502,"The push service couldn’t deliver the test. Try again shortly.");
    }
    json_object_put(targets);
    return response;
}

static Id push_reply_thread(Context *c, Id activity)
{
    sqlite3_stmt *s=sql(c->db,"SELECT ch.id,root.id FROM activity a JOIN messages msg ON msg.id=a.message_id "
        "JOIN channels ch ON ch.id=msg.channel_id "
        "JOIN messages root ON root.id=coalesce(msg.thread_id,msg.id) AND root.channel_id=ch.id "
        "WHERE a.id=? AND a.user_id=? AND msg.deleted_at IS NULL AND root.deleted_at IS NULL "
        "AND root.thread_id IS NULL AND root.thread_locked=0 AND ch.archived IS NULL","ii",activity,c->actor->id);
    Id thread=0;
    if (s && sqlite3_step(s)==SQLITE_ROW) {
        c->channel=sqlite3_column_int64(s,0);
        thread=sqlite3_column_int64(s,1);
    }
    sqlite3_finalize(s);
    return thread && channel_access(c->db,c->channel,c->actor->id,&c->workspace,&c->role) &&
        channel_joined(c->db,c->channel,c->actor->id) && channel_post_allowed(c->db,c->channel,c->actor->id) ? thread : 0;
}

bool push_can_reply(sqlite3 *db, Id user, Id activity)
{
    Actor recipient={.id=user};
    Context c={.db=db,.actor=&recipient};
    return push_reply_thread(&c,activity)>0;
}

bare_response *push_reply(bare_request *r)
{
    bool write=bare_request_method(r)==BARE_POST;
    push_reply_input p;
    if (write && push_reply_input_bind(r,&p)!=BARE_OK)
        return problem(r,422,"Check the reply and try again.");
    Id activity=write ? p.activity : integer(param(r,"activity"));
    Context c;
    if (!context_open(&c,r,write)) return problem(r,503,"Reply unavailable.");
    Id thread=push_reply_thread(&c,activity);
    if (!thread) {
        context_close(&c);
        return problem(r,404,"Reply unavailable.");
    }
    if (!write) {
        Json *out=json_object_new_object();
        add_text(out,"csrf",c.actor->csrf);
        context_close(&c);
        return reply(r,out,200);
    }
    Id id=insert_message(&c,request_string(r,p.body),0,thread,request_string(r,p.nonce));
    bool saved=id && run_sql(c.db,"UPDATE activity SET read_at=unixepoch() "
        "WHERE id=? AND user_id=? AND read_at IS NULL","ii",activity,c.actor->id) && context_commit(&c);
    context_close(&c);
    message_id_output result={.id=id};
    return saved ? bare_json(r,&message_id_output_spec,&result) : problem(r,422,"Could not send this reply.");
}
