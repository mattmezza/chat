#include "slack_payload.h"
#include "contracts.gen.h"
#include "bare_middleware.h"
#include <ctype.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define COMMAND_SCOPE \
    "sc.workspace_id=?1 AND (sc.channel_id IS NULL OR (sc.channel_id=?2 AND ch.kind<>'dm')) AND i.enabled=1"

static const char *command_access(const Context *c)
{
    if (!channel_joined(c->db,c->channel,c->actor->id)) return "Join the channel to use a command.";
    if (!channel_post_allowed(c->db,c->channel,c->actor->id) ||
        !number(c->db,"SELECT 1 FROM channels WHERE id=? AND archived IS NULL","i",c->channel))
        return "You do not have permission to post in this channel.";
    return NULL;
}

bare_response *slash_commands(bare_request *r)
{
    const char *prefix=query(r,"q");
    if (strlen(prefix)>81 || (*prefix && (*prefix!='/' ||
            strspn(prefix+1,"abcdefghijklmnopqrstuvwxyz0123456789-_")!=strlen(prefix+1))))
        return problem(r,422,"Enter a slash command.");
    Context c;
    if (!context_open(&c,r,false)) return problem(r,404,"Channel unavailable.");
    const char *denied=command_access(&c);
    if (denied) {
        context_close(&c);
        return problem(r,403,denied);
    }
    Json *options=rows(c.db,"SELECT sc.command,i.name,sc.hint FROM slash_commands sc "
        "JOIN integrations i ON i.id=sc.integration_id JOIN channels ch ON ch.id=?2 "
        "WHERE " COMMAND_SCOPE " AND substr(sc.command,1,length(?3))=?3 "
        "AND (sc.channel_id IS NOT NULL OR NOT EXISTS(SELECT 1 FROM slash_commands local "
        "JOIN integrations li ON li.id=local.integration_id WHERE local.channel_id=?2 "
        "AND local.command=sc.command AND li.enabled=1 AND ch.kind<>'dm')) ORDER BY sc.command LIMIT 12",
        "iis",c.workspace,c.channel,prefix);
    context_close(&c);
    return options ? reply(r,options,200) : problem(r,503,"Commands temporarily unavailable.");
}

static void form_field(Buffer *b,const char *key,const char *value)
{
    char *escaped=curl_easy_escape(NULL,value,0);
    if (!escaped) { b->failed=true; return; }
    buf(b,"%s%s=%s",b->len?"&":"",key,escaped);
    curl_free(escaped);
}

static void form_id(Buffer *b,const char *key,char prefix,Id id)
{
    char identifier[32];
    snprintf(identifier,sizeof(identifier),"%c%lld",prefix,id);
    form_field(b,key,identifier);
}

static Buffer reply_body(Json *payload,bool in_channel)
{
    Buffer body={0};
    const char *text=str(payload,"text");
    if (!in_channel && *text) {
        buf(&body,"%s",text);
        return body;
    }
    slack_visible_blocks(&body,item(payload,"blocks"));
    if (!body.len) slack_text(&body,text);
    return body;
}

static bool post_reply(sqlite3 *db,Id integration,Id channel,Json *payload,const Buffer *body)
{
    Json *records=rows(db,"SELECT i.name,i.workspace_id FROM integrations i "
        "JOIN slash_commands sc ON sc.integration_id=i.id JOIN channels ch ON ch.id=?2 "
        "WHERE i.id=?1 AND i.workspace_id=ch.workspace_id AND i.enabled=1 AND ch.archived IS NULL "
        "AND (sc.channel_id IS NULL OR (sc.channel_id=ch.id AND ch.kind<>'dm'))","ii",integration,channel);
    Json *record=json_object_array_get_idx(records,0);
    Id workspace=val(record,"workspace_id");
    Buffer resolved={0};
    bool sent=record!=NULL;
    if (!sent || !body->len) {
        json_object_put(records);
        return sent;
    }
    sent=channel_post_allowed(db,channel,0) &&
        resolve_mentions(db,workspace,0,body->data,&resolved) &&
        run_sql(db,"INSERT INTO messages(channel_id,original_author,body,source_body) VALUES(?,?,?,?)",
            "isss",channel,str(record,"name"),resolved.data?resolved.data:body->data,resolved.data?body->data:"");
    clear(&resolved);
    if (sent) {
        Id id=sqlite3_last_insert_rowid(db);
        sent=(!strstr(body->data,"://") || save_message_links(db,id,body->data)) &&
            activity_message(db,workspace,id,false) && slack_persist_payload(db,id,payload,str(payload,"text"));
    }
    json_object_put(records);
    return sent;
}

static bool reply_valid(const Buffer *body)
{
    return !body->failed && body->len<=32000 &&
        (!body->len || strspn(body->data," \t\r\n")<body->len);
}

/* These requests wait for the remote acknowledgement on a request worker. */
static atomic_int slash_calls;
static bare_rate_limiter *slash_rate;
static pthread_once_t slash_rate_once=PTHREAD_ONCE_INIT;

static void slash_rate_open(void)
{
    bare_rate_open(&(bare_rate_options){.requests=10,.window_ms=60000,.capacity=4096},&slash_rate);
}

static Json *command_target(const Context *c,const char *command)
{
    return rows(c->db,"SELECT i.id,i.endpoint,i.token,"
        "CASE ch.kind WHEN 'dm' THEN 'directmessage' ELSE ch.name END channel,"
        "CASE ch.kind WHEN 'dm' THEN 'D' ELSE 'C' END channel_prefix,"
        "u.profile_key,w.url_key FROM slash_commands sc JOIN integrations i ON i.id=sc.integration_id "
        "JOIN channels ch ON ch.id=?2 AND ch.archived IS NULL "
        "JOIN users u ON u.id=?3 JOIN workspaces w ON w.id=sc.workspace_id "
        "WHERE " COMMAND_SCOPE " AND sc.command=?4 ORDER BY sc.channel_id IS NULL LIMIT 1",
        "iiis",c->workspace,c->channel,c->actor->id,command);
}

static bool defer_reply(Context *c,Id integration,char token[65],char receipt[33])
{
    char digest[65];
    if (!random_hex(token,32) || !random_hex(receipt,16)) return false;
    sha(token,digest);
    return run_sql(c->db,"INSERT INTO slash_responses(token_hash,integration_id,channel_id,user_id,receipt,expires) "
        "VALUES(?,?,?,?,?,unixepoch()+1800)","siiis",digest,integration,c->channel,c->actor->id,receipt) &&
        request_commit(c->req);
}

static bool immediate_reply(bare_request *r,Id integration,const char *invocation,Buffer *response,Json *out)
{
    Json *payload=read_json((bare_str){response->data,response->len});
    if (!payload) {
        if (response->len>32000) return false;
        add_text(out,"text",response->data);
        return true;
    }
    const char *type=str(payload,"response_type");
    bool in_channel=!strcmp(type,"in_channel");
    Buffer body=reply_body(payload,in_channel);
    bool sent=json_object_is_type(payload,json_type_object) && reply_valid(&body) &&
        (!*type || !strcmp(type,"ephemeral") || in_channel);
    if (sent && in_channel) {
        Context c;
        sent=context_open(&c,r,true) && !command_access(&c) &&
            insert_message(&c,invocation,0,0,"") &&
            post_reply(c.db,integration,c.channel,payload,&body) &&
            request_commit(r);
        request_close(r);
    } else if (sent && body.len) {
        add_text(out,"text",body.data);
    }
    clear(&body);
    json_object_put(payload);
    return sent;
}

bare_response *slash_command(bare_request *r)
{
    command_input input;
    if (command_input_bind(r,&input)!=BARE_OK) return problem(r,422,"Enter a slash command.");
    const char *body=request_string(r,input.text);
    size_t width=strcspn(body," \t\r\n");
    char command[82];
    if (!width || width>=sizeof(command) || *body!='/') return problem(r,422,"Enter a slash command.");
    memcpy(command,body,width);
    command[width]=0;
    if (!slug_ok(command+1)) return problem(r,422,"Enter a slash command.");
    while (isspace((unsigned char)body[width])) width++;

    Context c;
    if (!context_open(&c,r,false)) return problem(r,404,"Channel unavailable.");
    const char *denied=command_access(&c);
    if (denied) {
        context_close(&c);
        return problem(r,403,denied);
    }
    Json *records=command_target(&c,command);
    Json *record=json_object_array_get_idx(records,0);
    Json *out=json_object_new_object();
    add(out,"handled",json_object_new_boolean(record!=NULL));
    if (!record) {
        context_close(&c);
        if (records) {
            json_object_put(records);
            return reply(r,out,200);
        }
        json_object_put(out);
        return problem(r,503,"Commands temporarily unavailable.");
    }
    char member[24];
    unsigned retry=0;
    snprintf(member,sizeof(member),"%lld",c.actor->id);
    pthread_once(&slash_rate_once,slash_rate_open);
    bool limited=bare_rate_take(slash_rate,r,(bare_str){member,strlen(member)},&retry)!=BARE_OK || retry;
    if (limited || atomic_fetch_add(&slash_calls,1)>=2) {
        if (!limited) atomic_fetch_sub(&slash_calls,1);
        context_close(&c);
        json_object_put(records);
        json_object_put(out);
        return limited ? problem(r,429,"Too many commands. Try again in a minute.")
                       : problem(r,503,"Commands are busy. Try again in a moment.");
    }

    const app_state *app=bare_request_app_context(r);
    Id integration=val(record,"id");
    char token[65], receipt[33];
    bool callback=app->origin && *app->origin;
    bool ready=true;
    if (callback) {
        /* A disable, membership change, or scope change may have raced the initial read. */
        ready=context_write(&c) && !command_access(&c);
        if (ready) {
            json_object_put(records);
            records=command_target(&c,command);
            record=json_object_array_get_idx(records,0);
            ready=val(record,"id")==integration && defer_reply(&c,integration,token,receipt);
        }
    }
    context_close(&c);

    Buffer request={0}, response={0}, url={0};
    if (ready) {
        form_field(&request,"command",command);
        form_field(&request,"text",body+width);
        form_id(&request,"team_id",'T',c.workspace);
        form_field(&request,"team_domain",str(record,"url_key"));
        form_id(&request,"channel_id",*str(record,"channel_prefix"),c.channel);
        form_field(&request,"channel_name",str(record,"channel"));
        form_id(&request,"user_id",'U',c.actor->id);
        form_field(&request,"user_name",str(record,"profile_key"));
        form_id(&request,"api_app_id",'A',integration);
        if (callback) {
            buf(&url,"%s/hooks/slash/%s",app->origin,token);
            if (!url.failed) form_field(&request,"response_url",url.data);
        }
        ready=!url.failed && !request.failed;
    }
    bool sent=ready && slack_request(str(record,"endpoint"),str(record,"token"),request.data,&response);
    atomic_fetch_sub(&slash_calls,1);
    if (sent && response.len) sent=immediate_reply(r,integration,body,&response,out);
    clear(&request);
    clear(&response);
    clear(&url);
    json_object_put(records);
    if (sent) {
        if (callback) add_text(out,"receipt",receipt);
        return reply(r,out,200);
    }
    json_object_put(out);
    return ready ? problem(r,502,"The command endpoint did not return a successful response.")
                 : problem(r,503,"The command is temporarily unavailable.");
}

bare_response *slash_command_replies(bare_request *r)
{
    const char *receipt=param(r,"receipt");
    if (strlen(receipt)!=32 || strspn(receipt,"0123456789abcdef")!=32)
        return problem(r,404,"Command reply unavailable.");
    Context c;
    if (!context_open(&c,r,false)) return problem(r,404,"Channel unavailable.");
    Json *records=channel_joined(c.db,c.channel,c.actor->id) ? rows(c.db,
        "SELECT s.replies,s.remaining FROM slash_responses s JOIN integrations i ON i.id=s.integration_id "
        "WHERE s.receipt=? AND s.channel_id=? AND s.user_id=? AND s.expires>unixepoch() AND i.enabled=1",
        "sii",receipt,c.channel,c.actor->id) : NULL;
    context_close(&c);
    Json *record=json_object_array_get_idx(records,0);
    if (!record) {
        json_object_put(records);
        return problem(r,404,"Command reply unavailable.");
    }
    const char *replies=str(record,"replies");
    Json *out=json_object_new_object();
    add(out,"replies",read_json((bare_str){replies,strlen(replies)}));
    add(out,"done",json_object_new_boolean(val(record,"remaining")==0));
    json_object_put(records);
    return reply(r,out,200);
}

static bare_response *callback_result(bare_request *r,int status,const char *text)
{
    return bare_reply(r,status,"text/plain; charset=utf-8",(bare_str){text,strlen(text)});
}

bare_response *slash_response(bare_request *r)
{
    const char *token=param(r,"token");
    char digest[65];
    if (strlen(token)!=64 || !bare_secret_digest((bare_str){token,64},digest))
        return callback_result(r,404,"expired");
    Json *payload=slack_input(r);
    const char *type=str(payload,"response_type");
    bool in_channel=!strcmp(type,"in_channel");
    Buffer body=reply_body(payload,in_channel);
    if (!payload || (!in_channel && *type && strcmp(type,"ephemeral")) || !body.len || !reply_valid(&body)) {
        json_object_put(payload);
        clear(&body);
        return callback_result(r,400,"invalid_payload");
    }

    sqlite3 *db=request_db(r,true);
    Json *records=db ? rows(db,"SELECT s.integration_id,s.channel_id,s.user_id FROM slash_responses s "
        "JOIN integrations i ON i.id=s.integration_id JOIN channels c ON c.id=s.channel_id "
        "LEFT JOIN members m ON m.workspace_id=i.workspace_id AND m.user_id=s.user_id "
        "LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=m.user_id "
        "WHERE s.token_hash=? AND s.expires>unixepoch() AND s.remaining>0 AND i.enabled=1 AND c.archived IS NULL "
        "AND (s.user_id IS NULL OR cm.user_id IS NOT NULL)","s",digest) : NULL;
    Json *record=json_object_array_get_idx(records,0);
    bool sent=false;
    if (record && (in_channel || val(record,"user_id"))) {
        sent=in_channel ? post_reply(db,val(record,"integration_id"),val(record,"channel_id"),payload,&body) :
            run_sql(db,"UPDATE slash_responses SET replies=json_insert(replies,'$[#]',?) WHERE token_hash=?",
                "ss",body.data,digest);
        sent=sent && run_sql(db,"UPDATE slash_responses SET remaining=remaining-1 WHERE token_hash=?","s",digest) &&
            request_commit(r);
    }
    int status=sent?200:!db || record?503:404;
    json_object_put(records);
    json_object_put(payload);
    clear(&body);
    request_close(r);
    return callback_result(r,status,sent?"ok":status==404?"expired":"unavailable");
}
