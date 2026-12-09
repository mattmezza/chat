#include "chat.h"
#include "contracts.gen.h"
#include <arpa/inet.h>
#include <curl/curl.h>
#include <openssl/hmac.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>

bool message_delivery(sqlite3 *db, Id ws, Id id)
{
    return run_sql(
        db,
        "INSERT INTO deliveries(integration_id,message_id,payload) "
        "SELECT "
        "i.id,m.id,CASE i.protocol WHEN 'slack' THEN json_object('type','event_callback',"
        "'team_id',printf('T%lld',i.workspace_id),'api_app_id',printf('A%lld',i.id),"
        "'event_id',printf('Ev%lld-%lld',i.id,m.id),'event_time',m.created,"
        "'event',json_object('type','message','channel',printf('C%lld',m.channel_id),"
        "'channel_type',CASE ch.kind WHEN 'private' THEN 'group' ELSE 'channel' END,"
        "'user',CASE WHEN m.user_id IS NOT NULL THEN printf('U%lld',m.user_id) END,"
        "'text',coalesce(nullif(m.source_body,''),m.body),'ts',printf('%lld.%06lld',m.created,m.id),"
        "'event_ts',printf('%lld.%06lld',m.created,m.id),'thread_ts',"
        "CASE WHEN thread.id IS NOT NULL THEN printf('%lld.%06lld',thread.created,thread.id) END))"
        " ELSE json_object('type','message.created','workspace',i.workspace_id,'channel',m.channel_id,'id',m.id,"
        "'text',coalesce(nullif(m.source_body,''),m.body),'actor',coalesce(m.original_author,u.name),"
        "'timestamp',m.created) END FROM messages m JOIN channels ch ON ch.id=m.channel_id "
        "LEFT JOIN messages thread ON thread.id=m.thread_id "
        "LEFT JOIN users u ON u.id=m.user_id JOIN integrations i ON i.channel_id=m.channel_id "
        "WHERE i.workspace_id=? AND m.id=? AND i.kind='outbound' AND i.enabled=1 "
        "AND NOT EXISTS(SELECT 1 FROM slash_commands sc WHERE sc.integration_id=i.id)",
        "ii", ws, id);
}

bare_response *webhook(bare_request *r)
{
    bare_str auth = bare_request_header(r, "Authorization");
    char digest[65];
    if (auth.len != 71 || memcmp(auth.data, "Bearer ", 7) ||
        !bare_secret_digest((bare_str){auth.data + 7, 64}, digest))
        return problem(r, 401, "Supply a valid integration bearer token.");
    hook_message_input input;
    if (hook_message_input_bind(r, &input) != BARE_OK)
        return problem(r, 422, "Supply a text message.");
    const char *body = request_string(r, input.text), *nonce = request_string(r, input.nonce);
    sqlite3 *db = chat_db(bare_request_app_context(r));
    if (!db || !run_sql(db, "BEGIN IMMEDIATE", "")) {
        chat_close(db);
        return problem(r, 503, "Integration temporarily unavailable.");
    }
    sqlite3_stmt *s = sql(db,
                          "SELECT workspace_id,channel_id,name,id FROM integrations WHERE kind='inbound' AND "
                          "token=? AND enabled=1 AND EXISTS(SELECT 1 FROM channels WHERE id=channel_id AND archived IS NULL)",
                          "s", digest);
    bool valid = s && sqlite3_step(s) == SQLITE_ROW;
    Id ws = valid ? sqlite3_column_int64(s, 0) : 0, channel = valid ? sqlite3_column_int64(s, 1) : 0;
    Id integration = valid ? sqlite3_column_int64(s, 3) : 0;
    Id id = 0;
    if (valid && *nonce)
        id = number(db, "SELECT message_id FROM hook_receipts WHERE integration_id=? AND nonce=?", "is",
                    integration, nonce);
    Buffer resolved={0};
    bool success = valid && (id || (resolve_mentions(db,ws,0,body,&resolved) &&
        run_sql(db, "INSERT INTO messages(channel_id,original_author,body,source_body) VALUES(?,?,?,?)",
            "isss",channel,col(s,2),resolved.data?resolved.data:body,resolved.data?body:"")));
    clear(&resolved);
    sqlite3_finalize(s);
    if (success && !id) {
        id = sqlite3_last_insert_rowid(db);
        success = (!strstr(body,"://") || save_message_links(db,id,body)) && activity_message(db,ws,id,false);
        if (success && *nonce)
            success = run_sql(db, "INSERT INTO hook_receipts VALUES(?,?,?,unixepoch())", "isi", integration,
                              nonce, id);
    }
    if (success)
        success = run_sql(db, "COMMIT", "");
    chat_close(db);
    if (!success)
        return problem(r, valid ? 500 : 401,
                       valid ? "The message could not be posted." : "Integration token is inactive.");
    Json *out = json_object_new_object();
    add_int(out, "id", id);
    add_int(out, "workspace", ws);
    return reply(r, out, 201);
}

static bool public_ip(const struct curl_sockaddr *a)
{
    if (a->family == AF_INET) {
        struct sockaddr_in address;
        memcpy(&address, &a->addr, sizeof(address));
        uint32_t ip = ntohl(address.sin_addr.s_addr);
        unsigned first = ip >> 24, second = (ip >> 16) & 255;
        return first > 0 && first < 224 && first != 10 && first != 127 && !(first == 169 && second == 254) &&
               !(first == 172 && second >= 16 && second <= 31) &&
               !(first == 192 && (second == 168 || second == 0)) &&
               !(first == 100 && second >= 64 && second <= 127) &&
               !(first == 198 && (second == 18 || second == 19));
    }
    if (a->family == AF_INET6) {
        struct sockaddr_in6 address;
        memcpy(&address, &a->addr, sizeof(address));
        /* Global unicast only. Exclude transition and documentation space. */
        const unsigned char *b = address.sin6_addr.s6_addr;
        return (b[0] & 0xe0) == 0x20 && !(b[0] == 0x20 && b[1] == 0x02) &&
               !(b[0] == 0x20 && b[1] == 0x01 && (b[2] == 0 || (b[2] == 0x0d && b[3] == 0xb8)));
    }
    return false;
}

curl_socket_t open_public(void *context, curlsocktype purpose, struct curl_sockaddr *address)
{
    (void)context;
    (void)purpose;
    return public_ip(address) ? socket(address->family, address->socktype, address->protocol) : CURL_SOCKET_BAD;
}

static size_t discard(char *bytes, size_t size, size_t count, void *opaque)
{
    (void)bytes;
    size_t *total = opaque, length = size * count;
    if (*total + length > 65536)
        return 0;
    *total += length;
    return length;
}

static size_t capture(char *bytes,size_t size,size_t count,void *opaque)
{
    Buffer *out=opaque;
    size_t length=size*count;
    if (length+out->len>64000 || memchr(bytes,0,length)) return 0;
    buf(out,"%.*s",(int)length,bytes);
    return out->failed?0:length;
}

static bool send_hook(const char *endpoint,const char *secret,const char *payload,Id id,bool slack,Buffer *response)
{
    CURL *curl = curl_easy_init();
    if (!curl)
        return false;
    unsigned char mac[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    char signature[96], delivery[80];
    Buffer signed_body={0};
    if (slack) {
        Id timestamp=time(NULL);
        strcpy(signature,"X-Slack-Signature: v0=");
        snprintf(delivery,sizeof(delivery),"X-Slack-Request-Timestamp: %lld",timestamp);
        buf(&signed_body,"v0:%lld:%s",timestamp,payload);
    } else {
        strcpy(signature,"X-Chat-Signature: sha256=");
        snprintf(delivery,sizeof(delivery),"X-Chat-Delivery: %lld",id);
    }
    const char *signed_value=signed_body.data?signed_body.data:payload;
    HMAC(EVP_sha256(),secret,(int)strlen(secret),(const unsigned char *)signed_value,strlen(signed_value),mac,&len);
    clear(&signed_body);
    size_t offset = strlen(signature);
    for (unsigned i = 0; i < len && offset + 2 < sizeof(signature); i++, offset += 2)
        snprintf(signature + offset, 3, "%02x", mac[i]);
    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers,response ? "Content-Type: application/x-www-form-urlencoded" : "Content-Type: application/json");
    headers = curl_slist_append(headers, signature);
    headers = curl_slist_append(headers, delivery);
    size_t total = 0;
    curl_easy_setopt(curl, CURLOPT_URL, endpoint);
    const char *trust = getenv("CHAT_WEBHOOK_CA_FILE");
    if (trust && *trust)
        curl_easy_setopt(curl, CURLOPT_CAINFO, trust);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_DISALLOW_USERNAME_IN_URL, 1L);
    curl_easy_setopt(curl, CURLOPT_PROXY, "");
    curl_easy_setopt(curl, CURLOPT_OPENSOCKETFUNCTION, open_public);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload);
    /* A slash command (id 0) holds a request worker while it waits. */
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, id ? 2200L : 1000L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, id ? 4800L : 3000L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,response?capture:discard);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA,response?(void *)response:(void *)&total);
    long code = 0;
    CURLcode status = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    bool delivered = status == CURLE_OK && code >= 200 && code < 300;
    if (!delivered)
        fprintf(stderr, "chat webhook delivery %lld: %s (HTTP %ld)\n", id, curl_easy_strerror(status), code);
    return delivered;
}

bool slack_request(const char *endpoint,const char *secret,const char *body,bool form,Buffer *response)
{
    return send_hook(endpoint,secret,body,0,true,form?response:NULL);
}

static void deliver(sqlite3 *db)
{
    if (!run_sql(db, "BEGIN IMMEDIATE", ""))
        return;
    Json *pending =
        rows(db,
             "SELECT d.id,d.payload,d.tries,i.endpoint,i.token,i.protocol FROM deliveries d JOIN integrations i ON "
             "i.id=d.integration_id "
             "WHERE d.status='pending' AND d.next<=unixepoch() AND i.enabled=1 ORDER BY d.next,d.id LIMIT 4",
             "");
    for (size_t i = 0; i < json_object_array_length(pending); i++)
        run_sql(db, "UPDATE deliveries SET next=unixepoch()+90 WHERE id=?", "i",
                val(json_object_array_get_idx(pending, i), "id"));
    bool claimed = run_sql(db, "COMMIT", "");
    for (size_t i = 0; claimed && i < json_object_array_length(pending); i++) {
        Json *d = json_object_array_get_idx(pending, i);
        Id id = val(d, "id"), tries = val(d, "tries") + 1;
        bool sent = send_hook(str(d,"endpoint"),str(d,"token"),str(d,"payload"),id,!strcmp(str(d,"protocol"),"slack"),NULL);
        run_sql(db, "UPDATE deliveries SET tries=?,status=?,next=unixepoch()+? WHERE id=?", "isii", tries,
                sent         ? "delivered"
                : tries >= 8 ? "failed"
                             : "pending",
                (Id)15 << tries, id);
    }
    json_object_put(pending);
}

void *chat_maintenance(void *app)
{
    /* Cancellation is limited to the wait between batches of operations. */
    const app_state *state = app;
    unsigned tick = 0;
    for (;;) {
        pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, NULL);
        chat_jobs(state);
        sqlite3 *db = chat_db(app);
        if (db) {
            deliver(db);
            storage_collect(app, db);
            if (tick % 15 == 0) {
                Json *workspaces = rows(db, "SELECT id FROM workspaces WHERE retention>0", "");
                for (size_t i = 0; i < json_object_array_length(workspaces); i++)
                    retention(db, val(json_object_array_get_idx(workspaces, i), "id"));
                json_object_put(workspaces);
            }
            if (tick++ % 15 == 0 && run_sql(db, "BEGIN IMMEDIATE", "")) {
                run_sql(db, "UPDATE users SET status_text='',status_emoji='',status_until=NULL,status_snooze=0 "
                    "WHERE status_until<=unixepoch()", "");
                run_sql(db, "UPDATE workspace_profiles SET status_text='',status_emoji='',status_until=NULL,status_snooze=0 "
                    "WHERE status_until<=unixepoch()", "");
                run_sql(db,"DELETE FROM bare_jobs WHERE id IN (SELECT id FROM bare_jobs "
                    "WHERE state IN('done','failed') AND available_at<unixepoch()-604800 LIMIT 100)","");
                run_sql(db,"DELETE FROM scheduled_messages WHERE (state='sent' AND due<unixepoch()-604800) OR (state='failed' AND due<unixepoch()-2592000)","");
                run_sql(db, "DELETE FROM sessions WHERE expires<unixepoch()", "");
                run_sql(db, "DELETE FROM sign_in_limits WHERE bucket<unixepoch()/300-2", "");
                run_sql(db, "DELETE FROM invitations WHERE expires<unixepoch()", "");
                run_sql(db, "DELETE FROM account_tokens WHERE expires<=unixepoch()", "");
                run_sql(db, "DELETE FROM account_mail_requests WHERE created<unixepoch()-900", "");
                run_sql(db, "DELETE FROM slash_responses WHERE expires<unixepoch()", "");
                Id gc=number(db,"SELECT max(link_id) FROM (SELECT link_id FROM link_gc ORDER BY link_id LIMIT 100)","");
                if (gc && run_sql(db,"DELETE FROM link_cards WHERE id IN (SELECT link_id FROM link_gc WHERE link_id<=?) "
                    "AND NOT EXISTS(SELECT 1 FROM message_links WHERE link_id=link_cards.id) "
                    "AND NOT EXISTS(SELECT 1 FROM channel_bookmarks WHERE link_id=link_cards.id)","i",gc))
                    run_sql(db,"DELETE FROM link_gc WHERE link_id<=?","i",gc);
                run_sql(db, "DELETE FROM signals WHERE created<unixepoch()-180", "");
                run_sql(db, "COMMIT", "");
            }
            chat_close(db);
        }
        pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, NULL);
        struct timespec interval = {.tv_sec = 2};
        nanosleep(&interval, NULL);
    }
}
