#include "chat.h"
#include "contracts.gen.h"
#include "bare_http_client.h"
#include <openssl/hmac.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    sqlite3 *db = request_db(r, true);
    if (!db)
        return problem(r, 503, "Integration temporarily unavailable.");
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
        success = request_commit(r);
    request_close(r);
    if (!success)
        return problem(r, valid ? 500 : 401,
                       valid ? "The message could not be posted." : "Integration token is inactive.");
    Json *out = json_object_new_object();
    add_int(out, "id", id);
    add_int(out, "workspace", ws);
    return reply(r, out, 201);
}

static bool send_hook(const char *endpoint,const char *secret,const char *payload,Id id,bool slack,Buffer *response)
{
    unsigned char mac[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    char signature[80], delivery[32];
    Buffer signed_body={0};
    if (slack) {
        Id timestamp=time(NULL);
        snprintf(delivery,sizeof(delivery),"%lld",timestamp);
        buf(&signed_body,"v0:%lld:%s",timestamp,payload);
    } else
        snprintf(delivery,sizeof(delivery),"%lld",id);
    const char *signed_value=signed_body.data?signed_body.data:payload;
    HMAC(EVP_sha256(),secret,(int)strlen(secret),(const unsigned char *)signed_value,strlen(signed_value),mac,&len);
    clear(&signed_body);
    size_t offset = (size_t)snprintf(signature,sizeof(signature),slack?"v0=":"sha256=");
    for (unsigned i = 0; i < len && offset + 2 < sizeof(signature); i++, offset += 2)
        snprintf(signature + offset, 3, "%02x", mac[i]);
    const bare_header headers[] = {
        {"Content-Type", response ? "application/x-www-form-urlencoded" : "application/json"},
        {slack ? "X-Slack-Signature" : "X-Chat-Signature", signature},
        {slack ? "X-Slack-Request-Timestamp" : "X-Chat-Delivery", delivery},
    };
    /* A slash reply is kept for the channel; a webhook's body only needs reading far enough to finish. */
    size_t capacity = response ? 64000 : 512;
    char *body = malloc(capacity);
    if (!body) return false;
    const char *trust = getenv("CHAT_WEBHOOK_CA_FILE");
    bare_public_request request = {
        .method = BARE_POST, .url = endpoint, .require_https = true, .any_port = true,
        .headers = headers, .header_count = 3, .body = {payload, strlen(payload)},
        .buffer = body, .max_bytes = capacity, .truncate = !response,
        /* A slash command (id 0) holds a request worker while it waits. */
        .connect_ms = id ? 2200 : 1000, .timeout_ms = id ? 4800 : 3000,
        .ca_file = trust && *trust ? trust : NULL,
    };
    bare_public_response answer = {0};
    bare_status status = bare_public_fetch(&request, &answer);
    bool delivered = status == BARE_OK && answer.status >= 200 && answer.status < 300 &&
        !(response && memchr(answer.body.data, 0, answer.body.len));
    if (delivered && response) {
        buf(response, "%.*s", (int)answer.body.len, answer.body.data);
        delivered = !response->failed;
    }
    free(body);
    if (!delivered)
        fprintf(stderr, "chat webhook delivery %lld: status %d (HTTP %d)\n", id, (int)status, answer.status);
    return delivered;
}

bool slack_request(const char *endpoint,const char *secret,const char *body,bool form,Buffer *response)
{
    return send_hook(endpoint,secret,body,0,true,form?response:NULL);
}

/* Claims commit before the endpoints are called, and each outcome is its own short write. */
static void deliver(const app_state *app)
{
    bare_tx *tx;
    sqlite3 *db = db_begin(app, true, &tx);
    if (!db)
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
    bool claimed = db_end(tx, true);
    for (size_t i = 0; claimed && i < json_object_array_length(pending); i++) {
        Json *d = json_object_array_get_idx(pending, i);
        Id id = val(d, "id"), tries = val(d, "tries") + 1;
        bool sent = send_hook(str(d,"endpoint"),str(d,"token"),str(d,"payload"),id,!strcmp(str(d,"protocol"),"slack"),NULL);
        if (!(db = db_begin(app, true, &tx)))
            break;
        db_end(tx, run_sql(db, "UPDATE deliveries SET tries=?,status=?,next=unixepoch()+? WHERE id=?", "isii", tries,
                sent         ? "delivered"
                : tries >= 8 ? "failed"
                             : "pending",
                (Id)15 << tries, id));
    }
    json_object_put(pending);
}

/* Each kind of upkeep runs on its own worker thread: a slow webhook endpoint delays only other webhooks. */
void chat_deliveries(void *app, const bare_worker_control *control)
{
    (void)control;
    deliver(app);
}

void chat_storage_gc(void *app, const bare_worker_control *control)
{
    (void)control;
    storage_collect(app);
}

void chat_cleanup(void *app, const bare_worker_control *control)
{
    (void)control;
    bare_tx *tx;
    sqlite3 *db = db_begin(app, false, &tx);
    if (!db) return;
    Json *workspaces = rows(db, "SELECT id FROM workspaces WHERE retention>0", "");
    db_end(tx, false);
    /* Retention commits its own batches, so it runs before the cleanup transaction. */
    for (size_t i = 0; i < json_object_array_length(workspaces); i++)
        retention(app, val(json_object_array_get_idx(workspaces, i), "id"));
    json_object_put(workspaces);
    if ((db = db_begin(app, true, &tx))) {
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
        db_end(tx, true);
    }
}
