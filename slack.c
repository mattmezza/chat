#include "chat.h"
#include "bare_middleware.h"
#include <ctype.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bare_response *slack_result(bare_request *r,Json *body,const char *error)
{
    if (!body) body=json_object_new_object();
    add(body,"ok",json_object_new_boolean(!error));
    if (error) add_text(body,"error",error);
    return reply(r,body,200);
}

static void field_id(Json *o,const char *field,char prefix,Id id)
{
    if (!id) return;
    char value[32];
    snprintf(value,sizeof(value),"%c%lld",prefix,id);
    add_text(o,field,value);
}

static const char *const input_fields[]={
    "token","channel","user","text","thread_ts","ts","limit","cursor","oldest","latest","inclusive",
    "blocks","attachments","client_msg_id","name","types","exclude_archived","unfurl_links","unfurl_media","timestamp",NULL
};

static Json *slack_input(bare_request *r)
{
    bare_str content=bare_request_header(r,"Content-Type"), body=bare_request_body(r);
    if (body.len>262144) return NULL;
    Json *p=content.len>=16 && !strncasecmp(content.data,"application/json",16) ?
        read_json(body) : json_object_new_object();
    if (!p || !json_object_is_type(p,json_type_object)) {
        json_object_put(p);
        return NULL;
    }
    if (content.len>=33 && !strncasecmp(content.data,"application/x-www-form-urlencoded",33)) {
        const char *end=body.data+body.len;
        for (const char *pair=body.data;pair && pair<end;) {
            const char *next=memchr(pair,'&',(size_t)(end-pair));
            if (!next) next=end;
            const char *split=memchr(pair,'=',(size_t)(next-pair));
            for (const char *const *key=input_fields;split && *key;key++) {
                if (strlen(*key)!=(size_t)(split-pair) || memcmp(*key,pair,(size_t)(split-pair))) continue;
                char *raw=strndup(split+1,(size_t)(next-split-1));
                if (!raw) break;
                for (char *plus=raw;(plus=strchr(plus,'+'));plus++) *plus=' ';
                int length=0;
                char *decoded=curl_easy_unescape(NULL,raw,0,&length);
                if (decoded && strlen(decoded)==(size_t)length) add_text(p,*key,decoded);
                curl_free(decoded);
                free(raw);
                break;
            }
            pair=next<end?next+1:end;
        }
    }
    for (const char *const *key=input_fields;*key;key++)
        if (!item(p,*key) && strcmp(*key,"token") && *query(r,*key)) add_text(p,*key,query(r,*key));
    for (const char *const *key=input_fields+11; key<input_fields+13;key++) {
        Json *value=item(p,*key);
        if (json_object_is_type(value,json_type_string)) {
            const char *raw=json_object_get_string(value);
            Json *decoded=read_json((bare_str){raw,strlen(raw)});
            if (decoded) add(p,*key,decoded);
        }
    }
    return p;
}

static Id lookup_token(sqlite3 *db,bare_request *r,Json *p,Id *ws,Id *bot)
{
    bare_str auth=bare_request_header(r,"Authorization");
    const char *token=str(p,"token");
    size_t length=strlen(token);
    if (auth.len>=7 && !strncasecmp(auth.data,"Bearer ",7)) {
        token=auth.data+7;
        length=auth.len-7;
    }
    if (length==69 && !memcmp(token,"xoxb-",5)) { token+=5; length-=5; }
    char digest[65];
    if (length!=64 || !bare_secret_digest((bare_str){token,length},digest)) return 0;
    sqlite3_stmt *s=sql(db,"SELECT user_id,workspace_id,id FROM bots WHERE token_hash=? AND enabled=1","s",digest);
    Id user=0;
    if (s && sqlite3_step(s)==SQLITE_ROW) {
        user=sqlite3_column_int64(s,0);
        *ws=sqlite3_column_int64(s,1);
        *bot=sqlite3_column_int64(s,2);
    }
    sqlite3_finalize(s);
    return user;
}

static Id key_id(const char *key,const char *prefixes)
{
    if (!*key) return 0;
    return integer(strchr(prefixes,*key)?key+1:key);
}

static bool switch_on(Json *p,const char *key)
{
    Json *value=item(p,key);
    return json_object_is_type(value,json_type_string) ?
        (!strcmp(str(p,key),"true") || !strcmp(str(p,key),"1")) : json_object_get_boolean(value);
}

static Id ts_message(sqlite3 *db,Id channel,const char *ts)
{
    const char *point=strchr(ts,'.');
    Id id=point?integer(point+1):0;
    return id ? number(db,"SELECT id FROM messages WHERE channel_id=? AND id=? "
        "AND (printf('%lld.%06lld',created,id)=? OR slack_ts=?)","iiss",channel,id,ts,ts) :
        number(db,"SELECT id FROM messages WHERE channel_id=? AND slack_ts=?","is",channel,ts);
}

static void cursor_meta(Json *out,Id next)
{
    Json *meta=json_object_new_object();
    char cursor[32]="";
    if (next) snprintf(cursor,sizeof(cursor),"%lld",next);
    add_text(meta,"next_cursor",cursor);
    add(out,"response_metadata",meta);
}

static void message_ts(Json *o,const char *field,Id date,Id id)
{
    char ts[48];
    snprintf(ts,sizeof(ts),"%lld.%06lld",date,id);
    add_text(o,field,ts);
}

static Json *api_message(Json *row)
{
    Json *o=json_object_new_object();
    add_text(o,"type","message");
    if (val(row,"bot")) { add_text(o,"subtype","bot_message"); field_id(o,"bot_id",'B',val(row,"bot")); }
    field_id(o,"user",'U',val(row,"user_id"));
    message_ts(o,"ts",val(row,"created"),val(row,"id"));
    if (val(row,"thread_id")) message_ts(o,"thread_ts",val(row,"thread_time"),val(row,"thread_id"));
    add_int(o,"reply_count",val(row,"replies"));
    add_text(o,"text",str(row,"text"));
    const char *keys[]={"blocks","attachments"};
    for (size_t i=0;i<2;i++) {
        const char *value=str(row,keys[i]);
        Json *decoded=*value ? read_json((bare_str){value,strlen(value)}) : NULL;
        if (decoded) add(o,keys[i],decoded);
    }
    return o;
}

static const char message_fields[]=
    "SELECT m.id,m.created,m.user_id,m.thread_id,p.created thread_time,b.id bot,"
    "CASE WHEN m.deleted_at IS NOT NULL THEN 'Message deleted' ELSE coalesce(m.api_text,nullif(m.source_body,''),m.body) END text,"
    "m.api_blocks blocks,m.api_attachments attachments,"
    "(SELECT count(*) FROM messages WHERE thread_id=m.id) replies FROM messages m "
    "LEFT JOIN messages p ON p.id=m.thread_id LEFT JOIN bots b ON b.user_id=m.user_id ";

static Json *one_message(sqlite3 *db,Id id)
{
    char statement[600];
    snprintf(statement,sizeof(statement),"%s WHERE m.id=?",message_fields);
    Json *set=rows(db,statement,"i",id);
    Json *row=json_object_array_get_idx(set,0);
    Json *message=row?api_message(row):NULL;
    json_object_put(set);
    return message;
}

static Json *api_channel(Json *row)
{
    Json *o=json_object_new_object(), *topic=json_object_new_object();
    field_id(o,"id",'C',val(row,"id"));
    field_id(o,"creator",'U',val(row,"created_by"));
    add_text(o,"name",str(row,"name"));
    add_text(o,"name_normalized",str(row,"name"));
    add_int(o,"created",val(row,"created"));
    add(o,"is_archived",json_object_new_boolean(flag(row,"archived")));
    add(o,"is_private",json_object_new_boolean(!strcmp(str(row,"kind"),"private")));
    add(o,"is_channel",json_object_new_boolean(true));
    add(o,"is_member",json_object_new_boolean(true));
    add(o,"is_general",json_object_new_boolean(val(row,"auto_join")==1));
    add_text(topic,"value",str(row,"topic"));
    add(o,"topic",topic);
    return o;
}

static Json *api_user(Json *row,Id workspace)
{
    Json *o=json_object_new_object(), *profile=json_object_new_object();
    field_id(o,"id",'U',val(row,"id"));
    field_id(o,"team_id",'T',workspace);
    add_text(o,"name",str(row,"profile_key"));
    add_text(o,"real_name",str(row,"name"));
    add(o,"is_bot",json_object_new_boolean(flag(row,"bot")));
    add(o,"deleted",json_object_new_boolean(false));
    add_text(profile,"display_name",str(row,"display_name"));
    add_text(profile,"real_name",str(row,"name"));
    add_text(profile,"title",str(row,"job_title"));
    add_text(profile,"status_text",str(row,"status_text"));
    add_text(profile,"status_emoji",str(row,"status_emoji"));
    add(o,"profile",profile);
    return o;
}

static void slack_text(Buffer *out,const char *text)
{
    bool code=false, fenced=false;
    for (const char *p=text;*p;) {
        if (!strncmp(p,"```",3)) { fenced=!fenced; buf(out,"```"); p+=3; continue; }
        if (*p=='`' && !fenced) { code=!code; buf(out,"`"); p++; continue; }
        if (!code && !fenced) {
            if (*p=='<') {
                const char *end=strchr(p,'>');
                if (end && end-p<4096 && !memchr(p,'\n',(size_t)(end-p))) {
                    const char *bar=memchr(p,'|',(size_t)(end-p));
                    const char *target_end=bar?bar:end;
                    if (!strncmp(p,"<https://",9) || !strncmp(p,"<http://",8)) {
                        if (bar) buf(out,"[%.*s](%.*s)",(int)(end-bar-1),bar+1,(int)(target_end-p-1),p+1);
                        else buf(out,"%.*s",(int)(end-p-1),p+1);
                        p=end+1; continue;
                    }
                    if (!strncmp(p,"<!here",6) || !strncmp(p,"<!channel",9) || !strncmp(p,"<!everyone",10)) {
                        buf(out,!strncmp(p,"<!here",6)?"@here":"@all");
                        p=end+1; continue;
                    }
                    if (!strncmp(p,"<@U",3)) {
                        char user[24];
                        size_t len=(size_t)(target_end-p-3);
                        if (len>0 && len<sizeof(user)) {
                            memcpy(user,p+3,len); user[len]=0;
                            Id id=integer(user);
                            if (id) { buf(out,"@[teammate](user:%lld)",id); p=end+1; continue; }
                        }
                    }
                    if (!strncmp(p,"<#C",3) || !strncmp(p,"<#G",3)) {
                        const char *label=bar?bar+1:p+2;
                        buf(out,"#%.*s",(int)(end-label),label);
                        p=end+1; continue;
                    }
                }
            }
            if (*p=='&') {
                if (!strncmp(p,"&amp;",5)) { buf(out,"&"); p+=5; continue; }
                if (!strncmp(p,"&lt;",4)) { buf(out,"<"); p+=4; continue; }
                if (!strncmp(p,"&gt;",4)) { buf(out,">"); p+=4; continue; }
            }
            if (*p=='*' || *p=='~') { buf(out,"%c%c",*p,*p); p++; continue; }
        }
        buf(out,"%c",*p++);
    }
}

/* Retain the original API payload and render visible Block Kit text in the conversation. */
static void visible_blocks(Buffer *b,Json *blocks)
{
    for (size_t index=0;json_object_is_type(blocks,json_type_array) && index<50 && index<json_object_array_length(blocks);index++) {
        Json *block=json_object_array_get_idx(blocks,index), *text=item(block,"text"), *accessory=item(block,"accessory");
        const char *visible=str(text,"text");
        if (*visible) {
            if (b->len) buf(b,"\n");
            slack_text(b,visible);
        }
        Json *fields=item(block,"fields"), *elements=item(block,"elements");
        for (size_t j=0;json_object_is_type(fields,json_type_array) && j<10 && j<json_object_array_length(fields);j++) {
            if (b->len) buf(b,"\n");
            slack_text(b,str(json_object_array_get_idx(fields,j),"text"));
        }
        for (size_t j=0;json_object_is_type(elements,json_type_array) && j<10 && j<json_object_array_length(elements);j++) {
            Json *element=json_object_array_get_idx(elements,j);
            if (json_object_is_type(item(element,"text"),json_type_string)) {
                if (b->len) buf(b," ");
                slack_text(b,str(element,"text"));
            }
            const char *url=str(element,"url");
            if (public_url(url)) buf(b,"\n%s",url);
        }
        const char *image=str(block,"image_url");
        if (!*image) image=str(accessory,"image_url");
        if (public_url(image)) buf(b,"\n%s",image);
    }
}

static bool persist_payload(sqlite3 *db,Id id,Json *p,const char *text)
{
    Json *blocks=item(p,"blocks"), *attachments=item(p,"attachments");
    bool unfurl=(!item(p,"unfurl_links") || switch_on(p,"unfurl_links")) &&
                (!item(p,"unfurl_media") || switch_on(p,"unfurl_media"));
    return run_sql(db,"UPDATE messages SET api_text=?,api_blocks=nullif(?,''),api_attachments=nullif(?,'') WHERE id=?",
        "sssi",text,blocks?json_object_to_json_string_ext(blocks,JSON_C_TO_STRING_PLAIN):"",
        attachments?json_object_to_json_string_ext(attachments,JSON_C_TO_STRING_PLAIN):"",id) &&
        (unfurl || run_sql(db,"DELETE FROM message_links WHERE message_id=?","i",id)) &&
        run_sql(db,"UPDATE bare_webhook_deliveries SET body=json_set(body,'$.event.text',?) WHERE reference<>'' "
            "AND reference=printf('message:%lld',?) AND status='pending' AND topic='slack.event_callback'","si",text,id);
}

static const char *post_message(Context *c,Json *p,const char *method,Json *out)
{
    bool edit=!strcmp(method,"chat.update"), drop=!strcmp(method,"chat.delete");
    const char *text=str(p,"text"), *ts=str(p,"ts"), *thread_ts=str(p,"thread_ts");
    Id id=0, thread=ts_message(c->db,c->channel,thread_ts);
    if (*thread_ts && !thread) return "thread_not_found";
    if (edit || drop) {
        id=ts_message(c->db,c->channel,ts);
        if (!id) return "message_not_found";
        if (!number(c->db,"SELECT 1 FROM messages WHERE id=? AND user_id=? AND deleted_at IS NULL","ii",id,c->actor->id) ||
            (edit && !message_edit_open(c,id)))
            return drop?"cant_delete_message":"cant_update_message";
    }
    if (drop) {
        if (!delete_message(c,id)) return "internal_error";
        add_text(out,"ts",ts);
        field_id(out,"channel",'C',c->channel);
        return NULL;
    }
    Json *blocks=item(p,"blocks"), *attachments=item(p,"attachments");
    if ((blocks && !json_object_is_type(blocks,json_type_array)) ||
        (attachments && !json_object_is_type(attachments,json_type_array))) return "invalid_arguments";
    Buffer body={0};
    visible_blocks(&body,blocks);
    if (!body.len) slack_text(&body,text);
    if (json_object_is_type(attachments,json_type_array))
        for (size_t i=0;i<20 && i<json_object_array_length(attachments);i++) {
            Json *a=json_object_array_get_idx(attachments,i);
            const char *caption=*str(a,"text")?str(a,"text"):str(a,"fallback");
            const char *url=str(a,"image_url");
            if (*caption) { buf(&body,"\n"); slack_text(&body,caption); }
            if (public_url(url)) buf(&body,"\n%s",url);
        }
    if (body.failed || !body.len || body.len>32000 || strspn(body.data," \t\r\n")==body.len) {
        clear(&body);
        return "no_text";
    }
    const char *nonce=str(p,"client_msg_id");
    bool written;
    if (edit) {
        Buffer resolved={0};
        written=resolve_mentions(c->db,c->workspace,c->actor->id,body.data,&resolved) &&
            run_sql(c->db,"UPDATE messages SET body=?,source_body=?,edited=unixepoch() WHERE id=?",
                "ssi",resolved.data?resolved.data:body.data,resolved.data?body.data:"",id) &&
            save_message_links(c->db,id,body.data) && activity_message(c->db,c->workspace,id,true);
        clear(&resolved);
    } else {
        id=insert_message(c,body.data,0,thread,strlen(nonce)<=80?nonce:"");
        written=id>0;
    }
    clear(&body);
    if (!written || !persist_payload(c->db,id,p,text)) return "internal_error";
    Json *message=one_message(c->db,id);
    if (!message) return "internal_error";
    add_text(out,"ts",str(message,"ts"));
    field_id(out,"channel",'C',c->channel);
    add(out,"message",message);
    return NULL;
}

static const char *reaction_symbol(const char *name)
{
    static const char *const entries[][2]={
        {"+1","👍"},{"thumbsup","👍"},{"-1","👎"},{"thumbsdown","👎"},{"eyes","👀"},{"white_check_mark","✅"},
        {"heart","❤️"},{"joy","😂"},{"tada","🎉"},{"fire","🔥"},{"wave","👋"},{"rocket","🚀"},{"star","⭐"},
        {"smile","😄"},{"grinning","😀"},{"clap","👏"},{"raised_hands","🙌"},{"thinking_face","🤔"}
    };
    for (size_t i=0;i<sizeof(entries)/sizeof(*entries);i++)
        if (!strcmp(name,entries[i][0])) return entries[i][1];
    return name;
}

static const char *reaction(Context *c,Json *p,bool remove)
{
    Id id=ts_message(c->db,c->channel,str(p,"timestamp"));
    if (!id) id=ts_message(c->db,c->channel,str(p,"ts"));
    if (!id || number(c->db,"SELECT deleted_at FROM messages WHERE id=?","i",id)) return "message_not_found";
    const char *name=str(p,"name");
    if (!*name || strlen(name)>58 || strspn(name,"abcdefghijklmnopqrstuvwxyz0123456789_+-")!=strlen(name))
        return "invalid_name";
    const char *symbol=reaction_symbol(name);
    char fallback[64];
    if (symbol==name) { snprintf(fallback,sizeof(fallback),":%s:",name); symbol=fallback; }
    bool changed=run_sql(c->db,remove?"DELETE FROM reactions WHERE message_id=? AND user_id=? AND emoji=?" :
        "INSERT OR IGNORE INTO reactions(message_id,user_id,emoji) VALUES(?,?,?)","iis",id,c->actor->id,symbol) &&
        sqlite3_changes(c->db);
    return changed?NULL:remove?"no_reaction":"already_reacted";
}

static void history(Context *c,Json *p,Json *out,Id thread,Id cursor,Id limit)
{
    Id oldest=(Id)strtoll(str(p,"oldest"),NULL,10), latest=(Id)strtoll(str(p,"latest"),NULL,10);
    Id low=ts_message(c->db,c->channel,str(p,"oldest")), high=ts_message(c->db,c->channel,str(p,"latest"));
    bool inclusive=switch_on(p,"inclusive");
    char statement[1100];
    snprintf(statement,sizeof(statement),"%s WHERE m.channel_id=?1 AND %s "
        "AND (?3=0 OR m.id%s?3) "
        "AND (?4=0 OR (m.created,m.id)>=(?4,?5)) AND (?6=0 OR (m.created,m.id)<=(?6,?7)) "
        "ORDER BY m.id %s LIMIT ?8",message_fields,thread?"(m.thread_id=?2 OR m.id=?2)":"(?2=0 AND m.thread_id IS NULL)",
        thread?">":"<",thread?"ASC":"DESC");
    Json *set=rows(c->db,statement,"iiiiiiii",c->channel,thread,cursor,oldest,low?low+!inclusive:0,
        latest,high?high-!inclusive:9223372036854775807LL,limit+1);
    bool more=json_object_array_length(set)>(size_t)limit;
    Json *messages=json_object_new_array();
    for (size_t i=0;i<json_object_array_length(set) && i<(size_t)limit;i++)
        json_object_array_add(messages,api_message(json_object_array_get_idx(set,i)));
    add(out,"messages",messages);
    add(out,"has_more",json_object_new_boolean(more));
    cursor_meta(out,more?val(json_object_array_get_idx(set,(size_t)limit-1),"id"):0);
    json_object_put(set);
}

bare_response *slack_api(bare_request *r)
{
    const char *method=param(r,"method"), *error=NULL;
    Json *p=slack_input(r);
    if (!p) return slack_result(r,NULL,"invalid_arguments");
    sqlite3 *db=chat_db(bare_request_app_context(r));
    Id ws=0, bot=0, actor=0;
    bool write=!strcmp(method,"chat.postMessage") || !strcmp(method,"chat.update") ||
        !strcmp(method,"chat.delete") || !strcmp(method,"reactions.add") || !strcmp(method,"reactions.remove");
    if (!db || !run_sql(db,write?"BEGIN IMMEDIATE":"BEGIN","")) error="internal_error";
    if (!error && !(actor=lookup_token(db,r,p,&ws,&bot))) error="invalid_auth";
    Json *out=json_object_new_object();
    Id cursor=key_id(str(p,"cursor"),""), limit=val(p,"limit");
    if (!limit) limit=integer(str(p,"limit"));
    if (limit<1 || limit>200) limit=100;
    if (!error && write && bare_request_method(r)!=BARE_POST) error="invalid_method";
    Actor identity={.id=actor};
    Context c={.db=db,.req=r,.actor=&identity,.workspace=ws};
    if (!error && !strcmp(method,"auth.test")) {
        Json *who=rows(db,"SELECT w.name team,u.name user FROM workspaces w JOIN users u ON u.id=? WHERE w.id=?","ii",actor,ws);
        Json *row=json_object_array_get_idx(who,0);
        const app_state *app=bare_request_app_context(r);
        add_text(out,"url",app->origin?app->origin:"");
        add_text(out,"team",str(row,"team"));
        add_text(out,"user",str(row,"user"));
        field_id(out,"user_id",'U',actor);
        field_id(out,"bot_id",'B',bot);
        field_id(out,"team_id",'T',ws);
        json_object_put(who);
    } else if (!error && !strcmp(method,"conversations.list")) {
        const char *types=str(p,"types");
        Json *set=rows(db,"SELECT c.* FROM bot_channels b JOIN channels c ON c.id=b.channel_id WHERE b.bot_id=?1 "
            "AND c.id>?2 AND (NOT ?3 OR c.archived IS NULL) "
            "AND ((c.kind='public' AND (?4='' OR instr(?4,'public_channel')>0)) OR "
            "(c.kind='private' AND instr(?4,'private_channel')>0)) ORDER BY c.id LIMIT ?5",
            "iiisi",bot,cursor,(Id)switch_on(p,"exclude_archived"),types,limit+1);
        Json *channels=json_object_new_array();
        for (size_t i=0;i<json_object_array_length(set) && i<(size_t)limit;i++)
            json_object_array_add(channels,api_channel(json_object_array_get_idx(set,i)));
        add(out,"channels",channels);
        cursor_meta(out,json_object_array_length(set)>(size_t)limit?val(json_object_array_get_idx(set,(size_t)limit-1),"id"):0);
        json_object_put(set);
    } else if (!error && (!strcmp(method,"users.list") || !strcmp(method,"users.info"))) {
        bool all=!strcmp(method,"users.list");
        Id user=key_id(str(p,"user"),"UW");
        Json *set=rows(db,"SELECT u.*,b.id bot FROM users u LEFT JOIN bots b ON b.user_id=u.id AND b.workspace_id=?1 "
            "WHERE (EXISTS(SELECT 1 FROM members WHERE workspace_id=?1 AND user_id=u.id) OR b.id IS NOT NULL) "
            "AND u.id>?2 AND (?3 OR u.id=?4) ORDER BY u.id LIMIT ?5","iiiii",ws,cursor,(Id)all,user,all?limit+1:1);
        if (all) {
            Json *users=json_object_new_array();
            for (size_t i=0;i<json_object_array_length(set) && i<(size_t)limit;i++)
                json_object_array_add(users,api_user(json_object_array_get_idx(set,i),ws));
            add(out,"members",users);
            cursor_meta(out,json_object_array_length(set)>(size_t)limit?val(json_object_array_get_idx(set,(size_t)limit-1),"id"):0);
        } else if (json_object_array_length(set)) add(out,"user",api_user(json_object_array_get_idx(set,0),ws));
        else error="user_not_found";
        json_object_put(set);
    } else if (!error && (write || !strncmp(method,"conversations.",14))) {
        const char *channel=str(p,"channel");
        c.channel=key_id(channel,"CG");
        if (!c.channel && *channel) c.channel=number(db,"SELECT c.id FROM channels c JOIN bot_channels bc ON bc.channel_id=c.id "
            "WHERE bc.bot_id=? AND c.name=? ORDER BY c.id LIMIT 1","is",bot,*channel=='#'?channel+1:channel);
        Json *set=rows(db,"SELECT c.* FROM bot_channels b JOIN channels c ON b.channel_id=c.id "
            "WHERE b.bot_id=? AND c.id=? AND c.workspace_id=? AND c.kind<>'dm'","iii",bot,c.channel,ws);
        Json *ch=json_object_array_get_idx(set,0);
        if (!ch) error="channel_not_found";
        else if (write && flag(ch,"archived")) error="is_archived";
        else if (!strcmp(method,"conversations.info")) add(out,"channel",api_channel(ch));
        else if (!strcmp(method,"conversations.history")) history(&c,p,out,0,cursor,limit);
        else if (!strcmp(method,"conversations.replies")) {
            Id thread=ts_message(db,c.channel,str(p,"ts"));
            if (thread) history(&c,p,out,thread,cursor,limit);
            else error="thread_not_found";
        } else if (!strcmp(method,"conversations.members")) {
            Json *list=rows(db,"SELECT user_id FROM channel_members WHERE channel_id=? AND user_id>? ORDER BY user_id LIMIT ?",
                "iii",c.channel,cursor,limit+1);
            Json *members=json_object_new_array();
            for (size_t i=0;i<json_object_array_length(list) && i<(size_t)limit;i++) {
                char user[32];
                snprintf(user,sizeof(user),"U%lld",val(json_object_array_get_idx(list,i),"user_id"));
                json_object_array_add(members,json_object_new_string(user));
            }
            add(out,"members",members);
            cursor_meta(out,json_object_array_length(list)>(size_t)limit?val(json_object_array_get_idx(list,(size_t)limit-1),"user_id"):0);
            json_object_put(list);
        } else if (!strncmp(method,"reactions.",10)) error=reaction(&c,p,!strcmp(method,"reactions.remove"));
        else if (write) error=post_message(&c,p,method,out);
        else error="unknown_method";
        json_object_put(set);
    } else if (!error) error="unknown_method";
    if (write && !error && !run_sql(db,"COMMIT","")) error="internal_error";
    chat_close(db);
    json_object_put(p);
    if (error) { json_object_put(out); out=NULL; }
    return slack_result(r,out,error);
}

bare_response *slack_hook(bare_request *r)
{
    const char *token=param(r,"token");
    char digest[65];
    if (!bare_secret_digest((bare_str){token,strlen(token)},digest))
        return bare_reply(r,404,"text/plain; charset=utf-8",BARE_STR("invalid_token"));
    Json *p=slack_input(r);
    if (!p) return bare_reply(r,400,"text/plain; charset=utf-8",BARE_STR("invalid_payload"));
    sqlite3 *db=chat_db(bare_request_app_context(r));
    if (!db || !run_sql(db,"BEGIN IMMEDIATE","")) {
        chat_close(db);
        json_object_put(p);
        return bare_reply(r,503,"text/plain; charset=utf-8",BARE_STR("unavailable"));
    }
    Json *webhooks=rows(db,"SELECT i.name,i.workspace_id,i.channel_id FROM integrations i JOIN channels c ON c.id=i.channel_id "
        "WHERE i.token=? AND i.kind='inbound' AND i.enabled=1 AND c.archived IS NULL","s",digest);
    Json *hook=json_object_array_get_idx(webhooks,0);
    Buffer body={0};
    visible_blocks(&body,item(p,"blocks"));
    const char *text=str(p,"text");
    if (!body.len) slack_text(&body,text);
    bool valid=body.len && body.len<=32000 && !body.failed && strspn(body.data," \t\r\n")!=body.len;
    Id channel=val(hook,"channel_id"), ws=val(hook,"workspace_id");
    bool posted=false;
    if (hook && valid) {
        Buffer resolved={0};
        posted=resolve_mentions(db,ws,0,body.data,&resolved) &&
            run_sql(db,"INSERT INTO messages(channel_id,original_author,body,source_body) VALUES(?,?,?,?)",
                "isss",channel,str(hook,"name"),resolved.data?resolved.data:body.data,resolved.data?body.data:"");
        clear(&resolved);
        if (posted) {
            Id id=sqlite3_last_insert_rowid(db);
            posted=(!strstr(body.data,"://") || save_message_links(db,id,body.data)) &&
                activity_message(db,ws,id,false) && persist_payload(db,id,p,text) && run_sql(db,"COMMIT","");
        }
    }
    int status=posted?200:!hook?404:!valid?400:503;
    clear(&body);
    json_object_put(webhooks);
    json_object_put(p);
    chat_close(db);
    return bare_reply(r,status,"text/plain; charset=utf-8",posted?BARE_STR("ok"):
        status==404?BARE_STR("no_service"):status==400?BARE_STR("invalid_payload"):BARE_STR("unavailable"));
}

static void form_field(Buffer *b,const char *key,const char *value)
{
    char *escaped=curl_easy_escape(NULL,value,0);
    if (!escaped) { b->failed=true; return; }
    buf(b,"%s%s=%s",b->len?"&":"",key,escaped);
    curl_free(escaped);
}

static bool command_post(sqlite3 *db,Id integration,Json *p)
{
    Buffer body={0};
    visible_blocks(&body,item(p,"blocks"));
    if (!body.len) slack_text(&body,str(p,"text"));
    if (!body.len) { clear(&body); return true; }
    Json *record=rows(db,"SELECT i.channel_id,i.name,i.workspace_id FROM integrations i JOIN channels c ON c.id=i.channel_id "
        "WHERE i.id=? AND i.enabled=1 AND c.archived IS NULL","i",integration);
    Json *hook=json_object_array_get_idx(record,0);
    Id channel=val(hook,"channel_id"), ws=val(hook,"workspace_id");
    bool sent=hook && body.len<=32000 && !body.failed &&
        run_sql(db,"INSERT INTO messages(channel_id,original_author,body) VALUES(?,?,?)","iss",channel,str(hook,"name"),body.data);
    if (sent) {
        Id id=sqlite3_last_insert_rowid(db);
        sent=(!strstr(body.data,"://") || save_message_links(db,id,body.data)) &&
            activity_message(db,ws,id,false) && persist_payload(db,id,p,str(p,"text"));
    }
    json_object_put(record);
    clear(&body);
    return sent;
}

/* Slash commands call out on a request worker: at most 2 at once and 10 a minute per member.
 * ponytail: in-process limits, a durable job queue if commands need more. */
static atomic_int slash_calls;
static bare_rate_limiter *slash_rate;
static pthread_once_t slash_rate_once=PTHREAD_ONCE_INIT;
static void slash_rate_open(void)
{
    bare_rate_open(&(bare_rate_options){.requests=10,.window_ms=60000,.capacity=4096},&slash_rate);
}

bare_response *slash_command(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,false)) return problem(r,404,"Channel unavailable.");
    Json *input=read_json(bare_request_body(r));
    const char *body=str(input,"text");
    size_t width=strcspn(body," \t\r\n");
    if (!width || width>81 || *body!='/' || strlen(body)>32000) {
        chat_close(c.db);
        json_object_put(input);
        return problem(r,422,"Enter a slash command.");
    }
    if (!channel_joined(c.db,c.channel,c.actor->id)) {
        chat_close(c.db);
        json_object_put(input);
        return problem(r,403,"Join the channel to use a command.");
    }
    char command[82];
    memcpy(command,body,width);
    command[width]=0;
    while (body[width] && isspace((unsigned char)body[width])) width++;
    Json *records=rows(c.db,"SELECT i.id,i.endpoint,i.token,c.name channel,u.profile_key,w.url_key "
        "FROM slash_commands sc JOIN integrations i ON i.id=sc.integration_id "
        "JOIN channels c ON c.id=i.channel_id JOIN users u ON u.id=? JOIN workspaces w ON w.id=i.workspace_id "
        "WHERE sc.channel_id=? AND sc.command=? AND i.enabled=1 AND c.archived IS NULL",
        "iis",c.actor->id,c.channel,command);
    Json *record=json_object_array_get_idx(records,0);
    Json *out=json_object_new_object();
    add(out,"handled",json_object_new_boolean(record!=NULL));
    if (!record) {
        chat_close(c.db);
        json_object_put(records);
        json_object_put(input);
        return reply(r,out,200);
    }
    char member[24];
    unsigned retry=0;
    snprintf(member,sizeof(member),"%lld",c.actor->id);
    pthread_once(&slash_rate_once,slash_rate_open);
    bool limited=bare_rate_take(slash_rate,r,(bare_str){member,strlen(member)},&retry)!=BARE_OK || retry;
    bool busy=!limited && atomic_fetch_add(&slash_calls,1)>=2;
    if (limited || busy) {
        if (busy) atomic_fetch_sub(&slash_calls,1);
        chat_close(c.db);
        json_object_put(records);
        json_object_put(input);
        json_object_put(out);
        return limited ? problem(r,429,"Too many commands. Try again in a minute.")
                       : problem(r,503,"Commands are busy. Try again in a moment.");
    }
    const app_state *app=bare_request_app_context(r);
    Id id=val(record,"id");
    char token[65]="", digest[65];
    if (app->origin && *app->origin && random_hex(token,32)) {
        sha(token,digest);
        if (!run_sql(c.db,"INSERT INTO slash_responses(token_hash,integration_id,expires) VALUES(?,?,unixepoch()+1800)",
                "si",digest,id)) *token=0;
    }
    Buffer request={0}, response={0}, callback={0};
    form_field(&request,"command",command);
    form_field(&request,"text",body+width);
    char identifier[32];
    snprintf(identifier,sizeof(identifier),"T%lld",c.workspace);
    form_field(&request,"team_id",identifier);
    form_field(&request,"team_domain",str(record,"url_key"));
    snprintf(identifier,sizeof(identifier),"C%lld",c.channel);
    form_field(&request,"channel_id",identifier);
    form_field(&request,"channel_name",str(record,"channel"));
    snprintf(identifier,sizeof(identifier),"U%lld",c.actor->id);
    form_field(&request,"user_id",identifier);
    form_field(&request,"user_name",str(record,"profile_key"));
    snprintf(identifier,sizeof(identifier),"A%lld",id);
    form_field(&request,"api_app_id",identifier);
    if (*token) {
        buf(&callback,"%s/hooks/slash/%s",app->origin,token);
        if (callback.data) form_field(&request,"response_url",callback.data);
    }
    chat_close(c.db); /* the connection isn't needed while the endpoint answers */
    bool sent=!request.failed && slack_request(str(record,"endpoint"),str(record,"token"),request.data,&response);
    atomic_fetch_sub(&slash_calls,1);
    if (sent && response.len) {
        Json *data=read_json((bare_str){response.data,response.len});
        if (!strcmp(str(data,"response_type"),"in_channel")) {
            sqlite3 *db=chat_db(app);
            sent=db && run_sql(db,"BEGIN IMMEDIATE","") && command_post(db,id,data) && run_sql(db,"COMMIT","");
            chat_close(db);
        } else {
            const char *text=data?str(data,"text"):response.data;
            if (*text) add_text(out,"text",text);
        }
        json_object_put(data);
    }
    clear(&request);
    clear(&response);
    clear(&callback);
    json_object_put(records);
    json_object_put(input);
    if (sent) return reply(r,out,200);
    json_object_put(out);
    return problem(r,502,"The command endpoint did not return a successful response.");
}

bare_response *slash_response(bare_request *r)
{
    Json *p=slack_input(r);
    const char *token=param(r,"token");
    char digest[65];
    if (!p || !bare_secret_digest((bare_str){token,strlen(token)},digest)) {
        json_object_put(p);
        return bare_reply(r,400,"text/plain; charset=utf-8",BARE_STR("invalid_payload"));
    }
    if (strcmp(str(p,"response_type"),"in_channel")) {
        json_object_put(p);
        return bare_reply(r,400,"text/plain; charset=utf-8",BARE_STR("in_channel_required"));
    }
    sqlite3 *db=chat_db(bare_request_app_context(r));
    if (!db || !run_sql(db,"BEGIN IMMEDIATE","")) {
        chat_close(db);
        json_object_put(p);
        return bare_reply(r,503,"text/plain; charset=utf-8",BARE_STR("unavailable"));
    }
    Id integration=number(db,"SELECT s.integration_id FROM slash_responses s JOIN integrations i ON i.id=s.integration_id "
        "WHERE s.token_hash=? AND s.expires>unixepoch() AND s.remaining>0 AND i.enabled=1","s",digest);
    bool sent=integration && command_post(db,integration,p) &&
        run_sql(db,"UPDATE slash_responses SET remaining=remaining-1 WHERE token_hash=?","s",digest) && run_sql(db,"COMMIT","");
    json_object_put(p);
    chat_close(db);
    return bare_reply(r,sent?200:integration?503:404,"text/plain; charset=utf-8",
        sent?BARE_STR("ok"):integration?BARE_STR("unavailable"):BARE_STR("expired"));
}
