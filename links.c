#include "chat.h"
#include <ctype.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool web_parts(CURLU *parts)
{
    char *scheme=NULL, *host=NULL;
    bool valid=parts && curl_url_get(parts,CURLUPART_SCHEME,&scheme,0)==CURLUE_OK &&
        (!strcmp(scheme,"https") || !strcmp(scheme,"http")) &&
        curl_url_get(parts,CURLUPART_HOST,&host,0)==CURLUE_OK && *host;
    curl_free(scheme);
    curl_free(host);
    return valid;
}

bool public_url(const char *url)
{
    if (strlen(url)>2048 || strpbrk(url,"\\<>\r\n\t") ||
        (strncmp(url,"https://",8) && strncmp(url,"http://",7))) return false;
    CURLU *parts=curl_url();
    bool valid=parts && curl_url_set(parts,CURLUPART_URL,url,CURLU_DISALLOW_USER)==CURLUE_OK && web_parts(parts);
    curl_url_cleanup(parts);
    return valid;
}

Id register_link(sqlite3 *db,const char *url)
{
    CURLU *parts=curl_url();
    char *host=NULL;
    bool valid=public_url(url) && parts && curl_url_set(parts,CURLUPART_URL,url,CURLU_DISALLOW_USER)==CURLUE_OK &&
        curl_url_get(parts,CURLUPART_HOST,&host,0)==CURLUE_OK;
    Id id=0;
    if (valid && run_sql(db,"INSERT OR IGNORE INTO link_cards(url,host) VALUES(?,?)","ss",url,host))
        id=number(db,"SELECT id FROM link_cards WHERE url=?","s",url);
    curl_free(host);
    curl_url_cleanup(parts);
    return id;
}

/* Pure parsing, so callers can run it before they take the write lock. */
unsigned message_urls(const char *body,char urls[3][2049])
{
    bool fenced=false;
    unsigned found=0;
    while (*body && found<3) {
        const char *end=strchr(body,'\n');
        if (!end) end=body+strlen(body);
        size_t language=0;
        if (markup_fence(body,end,&language) && (!fenced || !language)) fenced=!fenced;
        else if (!fenced) for (const char *p=body;p<end && found<3;) {
            if (*p=='`') {
                const char *close=memchr(p+1,'`',(size_t)(end-p-1));
                if (close) { p=close+1; continue; }
            }
            if (strncmp(p,"http://",7) && strncmp(p,"https://",8)) { p++; continue; }
            bool markdown=p>=body+2 && p[-2]==']' && p[-1]=='(';
            size_t len=strcspn(p,markdown ? ") \t\r\n<>\"\x60" : " \t\r\n<>\"]\x60");
            while (!markdown && len && strchr(".,;!?)}",p[len-1])) len--;
            if (len && len<=2048) {
                char url[2049];
                memcpy(url,p,len);
                url[len]=0;
                if (public_url(url)) memcpy(urls[found++],url,len+1);
            }
            p+=len ? len : 1;
        }
        body=*end ? end+1 : end;
    }
    return found;
}

bool store_message_links(sqlite3 *db,Id message,char urls[3][2049],unsigned count)
{
    if (!run_sql(db,"DELETE FROM message_links WHERE message_id=?","i",message)) return false;
    for (unsigned i=0;i<count;i++) {
        Id link=register_link(db,urls[i]);
        if (!link || !run_sql(db,"INSERT OR IGNORE INTO message_links VALUES(?,?)","ii",message,link))
            return false;
    }
    return true;
}

bool save_message_links(sqlite3 *db,Id message,const char *body)
{
    char urls[3][2049];
    return store_message_links(db,message,urls,message_urls(body,urls));
}

void render_link_cards(Buffer *b,sqlite3 *db,Id message)
{
    Json *cards=rows(db,"SELECT p.id,p.url,p.host,p.title,p.description,p.icon IS NOT NULL AS icon FROM message_links ml "
        "JOIN link_cards p ON p.id=ml.link_id WHERE ml.message_id=? AND (p.title<>'' OR p.description<>'') "
        "ORDER BY ml.rowid","i",message);
    for (size_t i=0;i<json_object_array_length(cards);i++) {
        Json *card=json_object_array_get_idx(cards,i);
        buf(b,"<a class=\"link-preview\" target=\"_blank\" rel=\"noopener noreferrer\" href=\"");
        escape(b,str(card,"url"));
        buf(b,"\">");
        if (flag(card,"icon")) buf(b,"<img alt=\"\" src=\"/link-icons/%lld\" loading=\"lazy\">",val(card,"id"));
        buf(b,"<span><small>");
        escape(b,str(card,"host"));
        buf(b,"</small><strong>");
        escape(b,*str(card,"title")?str(card,"title"):str(card,"url"));
        buf(b,"</strong>");
        if (*str(card,"description")) {
            buf(b,"<span>");
            escape(b,str(card,"description"));
            buf(b,"</span>");
        }
        buf(b,"</span></a>");
    }
    json_object_put(cards);
}

bare_response *link_icon(bare_request *r)
{
    const Actor *actor=bare_request_actor(r);
    sqlite3 *db=chat_db(bare_request_app_context(r));
    if (!db) return problem(r,503,"Link icon unavailable.");
    /* Icons are visible wherever the viewer can see a referencing message or bookmark. */
    sqlite3_stmt *s=sql(db,"SELECT icon,icon_type FROM link_cards WHERE id=?1 AND icon IS NOT NULL AND "
        "(EXISTS(SELECT 1 FROM channel_bookmarks b JOIN channel_members cm ON cm.channel_id=b.channel_id "
        "AND cm.user_id=?2 WHERE b.link_id=?1) OR EXISTS(SELECT 1 FROM message_links l "
        "JOIN messages m ON m.id=l.message_id JOIN channels c ON c.id=m.channel_id "
        "JOIN members w ON w.workspace_id=c.workspace_id AND w.user_id=?2 "
        "LEFT JOIN channel_members cm ON cm.user_id=?2 AND cm.channel_id=c.id WHERE l.link_id=?1 "
        "AND (cm.user_id IS NOT NULL OR (c.kind='public' AND w.role<>'guest') OR "
        "(c.kind='private' AND c.members_only=0 AND w.role IN ('owner','admin')))))",
        "ii",integer(param(r,"link")),actor->id);
    bare_response *response=s && sqlite3_step(s)==SQLITE_ROW
        ? bare_reply(r,200,col(s,1),(bare_str){sqlite3_column_blob(s,0),(size_t)sqlite3_column_bytes(s,0)})
        : problem(r,404,"Link icon unavailable.");
    sqlite3_finalize(s);
    chat_close(db);
    return response;
}

typedef struct {
    char *data;
    size_t len, max;
} Download;

static size_t receive(char *data,size_t size,size_t count,void *opaque)
{
    Download *d=opaque;
    size_t n=size*count;
    if (n>d->max-d->len) return 0;
    memcpy(d->data+d->len,data,n);
    d->len+=n;
    d->data[d->len]=0;
    return n;
}

static bool fetch(CURLU *url,Download *download,char *type,size_t type_size)
{
    if (!web_parts(url)) return false;
    CURL *curl=curl_easy_init();
    if (!curl) return false;
    curl_easy_setopt(curl,CURLOPT_CURLU,url);
    curl_easy_setopt(curl,CURLOPT_PROTOCOLS_STR,"http,https");
    curl_easy_setopt(curl,CURLOPT_PROXY,"");
    curl_easy_setopt(curl,CURLOPT_OPENSOCKETFUNCTION,open_public);
    curl_easy_setopt(curl,CURLOPT_DISALLOW_USERNAME_IN_URL,1L);
    curl_easy_setopt(curl,CURLOPT_SSL_VERIFYPEER,1L);
    curl_easy_setopt(curl,CURLOPT_SSL_VERIFYHOST,2L);
    curl_easy_setopt(curl,CURLOPT_CONNECTTIMEOUT_MS,850L);
    curl_easy_setopt(curl,CURLOPT_TIMEOUT_MS,1700L);
    curl_easy_setopt(curl,CURLOPT_USERAGENT,"Super Simple Chat Link Preview");
    curl_easy_setopt(curl,CURLOPT_ACCEPT_ENCODING,"");
    curl_easy_setopt(curl,CURLOPT_NOSIGNAL,1L);
    curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,receive);
    curl_easy_setopt(curl,CURLOPT_WRITEDATA,download);
    bool success=false;
    for (int hop=0;hop<4;hop++) {
        char *port=NULL;
        if (curl_url_get(url,CURLUPART_PORT,&port,0)==CURLUE_OK && strcmp(port,"443") && strcmp(port,"80")) {
            curl_free(port);
            break;
        }
        curl_free(port);
        download->len=0;
        download->data[0]=0;
        CURLcode status=curl_easy_perform(curl);
        long code=0;
        curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&code);
        if (status==CURLE_OK && code>=300 && code<400) {
            char *redirect=NULL;
            curl_easy_getinfo(curl,CURLINFO_REDIRECT_URL,&redirect);
            if (redirect && public_url(redirect) && curl_url_set(url,CURLUPART_URL,redirect,CURLU_DISALLOW_USER)==CURLUE_OK)
                continue;
        }
        char *content=NULL;
        curl_easy_getinfo(curl,CURLINFO_CONTENT_TYPE,&content);
        if (code==200 && (status==CURLE_OK || (status==CURLE_WRITE_ERROR && download->max>65536)) && content) {
            snprintf(type,type_size,"%s",content);
            success=true;
        }
        break;
    }
    curl_easy_cleanup(curl);
    return success;
}

static void decode(char *out,size_t cap,const char *src,size_t len)
{
    size_t used=0;
    const char *end=src+len;
    while (src<end && used+1<cap) {
        if (*src=='&') {
            static const char *const entities[][2]={{"amp;","&"},{"lt;","<"},{"gt;",">"},{"quot;","\""},{"apos;","'"},{"#39;","'"},{"nbsp;"," "}};
            bool matched=false;
            for (size_t i=0;i<sizeof(entities)/sizeof(*entities);i++) {
                size_t n=strlen(entities[i][0]);
                if ((size_t)(end-src)>n && !strncmp(src+1,entities[i][0],n)) {
                    out[used++]=entities[i][1][0];
                    src+=n+1;
                    matched=true;
                    break;
                }
            }
            if (matched) continue;
        }
        if (isspace((unsigned char)*src)) {
            if (used && out[used-1]!=' ') out[used++]=' ';
        } else if ((unsigned char)*src>=32) out[used++]=*src;
        src++;
    }
    if (src<end && used && (unsigned char)*src>=128 && (unsigned char)*src<192) {
        while (used && (unsigned char)out[used-1]>=128 && (unsigned char)out[used-1]<192) used--;
        if (used) used--;
    }
    if (used && out[used-1]==' ') used--;
    out[used]=0;
}

static const char *attribute(const char *p,const char *end,const char *name,char *out,size_t cap)
{
    out[0]=0;
    for (;p<end;) {
        while (p<end && (isspace((unsigned char)*p) || *p=='/')) p++;
        const char *start=p;
        while (p<end && !isspace((unsigned char)*p) && *p!='=' && *p!='>') p++;
        size_t n=(size_t)(p-start);
        while (p<end && isspace((unsigned char)*p)) p++;
        if (p==end || *p!='=') {
            /* A quoted name can leave a stray '>' here: step over it so the scan always advances. */
            if (!n && p<end) p++;
            continue;
        }
        p++;
        while (p<end && isspace((unsigned char)*p)) p++;
        char quote=p<end && (*p=='\'' || *p=='"') ? *p++ : 0;
        const char *value=p;
        while (p<end && (quote ? *p!=quote : !isspace((unsigned char)*p))) p++;
        if (n==strlen(name) && !strncasecmp(start,name,n)) {
            decode(out,cap,value,(size_t)(p-value));
            break;
        }
        if (p<end && quote) p++;
    }
    return out;
}

typedef struct {
    char title[300], description[560], icon[2049], image[2049];
} Metadata;

static void metadata(const char *html,Metadata *site)
{
    for (const char *p=html;(p=strchr(p,'<'))!=NULL;) {
        if (!strncmp(p,"<!--",4)) {
            const char *end=strstr(p+4,"-->");
            if (!end) break;
            p=end+3;
            continue;
        }
        if (!strncasecmp(p,"</head",6) || !strncasecmp(p,"<body",5)) break;
        const char *attrs=p+1;
        while (isalnum((unsigned char)*attrs)) attrs++;
        size_t tag=(size_t)(attrs-p-1);
        if (!tag) { p++; continue; }
        char quote=0;
        const char *end=attrs;
        for (;*end;end++) {
            if (quote) { if (*end==quote) quote=0; }
            else if (*end=='"' || *end=='\'') quote=*end;
            else if (*end=='>') break;
        }
        if (!*end) break;
        if (tag==6 && !strncasecmp(p,"<script",7)) {
            p=strcasestr(end+1,"</script");
            if (!p) break;
            continue;
        }
        if (tag==5 && !strncasecmp(p,"<title",6) && !*site->title) {
            const char *stop=strchr(end+1,'<');
            if (stop) decode(site->title,sizeof(site->title),end+1,(size_t)(stop-end-1));
        } else if (tag==4 && !strncasecmp(p,"<meta",5)) {
            char key[80];
            attribute(attrs,end,"property",key,sizeof(key));
            if (!*key) attribute(attrs,end,"name",key,sizeof(key));
            if (!strcasecmp(key,"og:title")) attribute(attrs,end,"content",site->title,sizeof(site->title));
            else if (!strcasecmp(key,"og:description") || (!*site->description && !strcasecmp(key,"description")))
                attribute(attrs,end,"content",site->description,sizeof(site->description));
            else if (!*site->image && !strcasecmp(key,"og:image"))
                attribute(attrs,end,"content",site->image,sizeof(site->image));
        } else if (tag==4 && !strncasecmp(p,"<link",5) && !*site->icon) {
            char rel[80];
            attribute(attrs,end,"rel",rel,sizeof(rel));
            if (!strcasecmp(rel,"icon") || !strcasecmp(rel,"shortcut icon") || !strcasecmp(rel,"apple-touch-icon"))
                attribute(attrs,end,"href",site->icon,sizeof(site->icon));
        }
        p=end+1;
    }
}

static const char *image_type(const Download *d)
{
    if (d->len>=12 && !memcmp(d->data,"RIFF",4) && !memcmp(d->data+8,"WEBP",4)) return "image/webp";
    if (d->len>=8 && !memcmp(d->data,"\x89PNG\r\n\x1a\n",8)) return "image/png";
    if (d->len>=4 && !memcmp(d->data,"\xff\xd8\xff",3)) return "image/jpeg";
    if (d->len>=6 && (!memcmp(d->data,"GIF87a",6) || !memcmp(d->data,"GIF89a",6))) return "image/gif";
    if (d->len>=6 && !memcmp(d->data,"\0\0\x01\0",4)) return "image/x-icon";
    return "";
}

static void fetch_metadata(sqlite3 *db,Id id,const char *url)
{
    char *page=malloc(196609);
    char *icon=malloc(65537);
    CURLU *parts=curl_url();
    if (!page || !icon || !parts) goto done;
    Download html={.data=page,.max=196608}, image={.data=icon,.max=65536};
    Metadata site={0};
    char type[100]="";
    if (curl_url_set(parts,CURLUPART_URL,url,CURLU_DISALLOW_USER)!=CURLUE_OK || !fetch(parts,&html,type,sizeof(type))) goto done;
    bool document=!strncasecmp(type,"text/html",9) || !strncasecmp(type,"application/xhtml+xml",21);
    if (document) metadata(page,&site);
    else if (!*image_type(&html) || html.len>65536) goto done;
    const char *mime="";
    const char *sources[]={site.icon,"/favicon.ico",site.image};
    for (size_t i=0;document && i<3 && !*mime;i++) {
        CURLU *image_url=curl_url_dup(parts);
        if (image_url && *sources[i] && curl_url_set(image_url,CURLUPART_URL,sources[i],CURLU_DISALLOW_USER)==CURLUE_OK &&
            fetch(image_url,&image,type,sizeof(type))) mime=image_type(&image);
        curl_url_cleanup(image_url);
    }
    if (!document) {
        mime=image_type(&html);
        image.len=html.len;
        memcpy(icon,page,image.len);
        const char *name=strrchr(url,'/');
        snprintf(site.title,sizeof(site.title),"%s",name && name[1]?name+1:"Image");
    }
    if (run_sql(db,"BEGIN IMMEDIATE","")) {
        sqlite3_stmt *s=sql(db,"UPDATE link_cards SET title=?,description=?,icon_type=?,icon=?4,due=NULL,updated=unixepoch() "
            "WHERE id=?5","ssssi",site.title,site.description,mime,"",id);
        bool saved=s && (*mime ? sqlite3_bind_blob(s,4,icon,(int)image.len,SQLITE_TRANSIENT) : sqlite3_bind_null(s,4))==SQLITE_OK &&
            sqlite3_step(s)==SQLITE_DONE;
        sqlite3_finalize(s);
        saved=saved && run_sql(db,"UPDATE channels SET revision=revision+1 WHERE id IN "
            "(SELECT channel_id FROM channel_bookmarks WHERE link_id=?1 UNION "
            "SELECT m.channel_id FROM message_links l JOIN messages m ON m.id=l.message_id WHERE l.link_id=?1)","i",id);
        if (!saved || !run_sql(db,"COMMIT","")) run_sql(db,"ROLLBACK","");
    }
done:
    run_sql(db,"UPDATE link_cards SET due=NULL,updated=unixepoch() WHERE id=? AND due IS NOT NULL","i",id);
    curl_url_cleanup(parts);
    free(icon);
    free(page);
}

void *link_worker(void *state)
{
    for (;;) {
        pthread_setcancelstate(PTHREAD_CANCEL_DISABLE,NULL);
        sqlite3 *db=chat_db(state);
        if (db) {
            Id id=number(db,"SELECT id FROM link_cards p WHERE due<=unixepoch() AND "
                "(EXISTS(SELECT 1 FROM message_links WHERE link_id=p.id) OR "
                "EXISTS(SELECT 1 FROM channel_bookmarks WHERE link_id=p.id)) ORDER BY due,id LIMIT 1","");
            if (id && run_sql(db,"UPDATE link_cards SET due=unixepoch()+90 WHERE id=? AND due<=unixepoch()","i",id)
                && sqlite3_changes(db)==1) {
                sqlite3_stmt *s=sql(db,"SELECT url FROM link_cards WHERE id=?","i",id);
                char *url=s && sqlite3_step(s)==SQLITE_ROW ? strdup(col(s,0)) : NULL;
                sqlite3_finalize(s);
                if (url) fetch_metadata(db,id,url);
                free(url);
            }
            chat_close(db);
        }
        pthread_setcancelstate(PTHREAD_CANCEL_ENABLE,NULL);
        struct timespec delay={.tv_sec=1};
        nanosleep(&delay,NULL);
    }
}
