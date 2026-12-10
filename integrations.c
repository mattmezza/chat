#include "chat.h"
#include "contracts.gen.h"
#include "bare_http_client.h"
#include "bare_webhook.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Each outbound integration gets one delivery per message, retried for about an hour: bare's job backoff
 * doubles from 2 s and caps at 1024 s, so the 13th attempt comes about 68 minutes after the first. */
enum { WEBHOOK_ATTEMPTS = 13 };

/* ponytail: the message insert runs on a raw chat_db connection, so this writes the rows that
 * bare_webhook_enqueue would (delivery row plus a job carrying its ID) in that transaction. Once the
 * callers hold a bare_tx, call bare_webhook_enqueue(tx, ...) for each row instead. */
bool message_delivery(sqlite3 *db, Id ws, Id id)
{
    Json *events = rows(
        db,
        "SELECT 'integration:'||i.id subscription,"
        "CASE i.protocol WHEN 'slack' THEN 'slack.event_callback' ELSE 'message.created' END topic,"
        "CASE i.protocol WHEN 'slack' THEN json_object('type','event_callback',"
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
        "'timestamp',m.created) END body FROM messages m JOIN channels ch ON ch.id=m.channel_id "
        "LEFT JOIN messages thread ON thread.id=m.thread_id "
        "LEFT JOIN users u ON u.id=m.user_id JOIN integrations i ON i.channel_id=m.channel_id "
        "WHERE i.workspace_id=? AND m.id=? AND i.kind='outbound' AND i.enabled=1 "
        "AND NOT EXISTS(SELECT 1 FROM slash_commands sc WHERE sc.integration_id=i.id)",
        "ii", ws, id);
    char reference[32];
    snprintf(reference, sizeof(reference), "message:%lld", id);
    bool queued = events != NULL;
    for (size_t i = 0; queued && i < json_object_array_length(events); i++) {
        Json *event = json_object_array_get_idx(events, i);
        char key[BARE_SECRET_BUFFER];
        /* bare refuses a larger body; only text made of escaped control characters could reach it. */
        queued = strlen(str(event, "body")) <= BARE_WEBHOOK_MAX_BODY && bare_secret_generate(key) == BARE_OK &&
            run_sql(db, "INSERT INTO bare_webhook_deliveries(id,subscription,topic,body,reference,created_at) "
                "VALUES(?,?,?,?,?,unixepoch())", "sssss", key, str(event, "subscription"), str(event, "topic"),
                str(event, "body"), reference) &&
            run_sql(db, "INSERT INTO bare_jobs(kind,payload,locale,available_at,max_attempts) "
                "VALUES('" BARE_WEBHOOK_DELIVERY_JOB "',?,'en',unixepoch(),?)", "si", key, (Id)WEBHOOK_ATTEMPTS);
    }
    json_object_put(events);
    return queued;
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

/* A slash command holds a request worker while the endpoint answers, so it gets short timeouts. */
bool slack_request(const char *endpoint,const char *secret,const char *body,Buffer *response)
{
    static const bare_webhook_signer slack = {.sign = bare_webhook_sign_slack};
    bare_webhook_headers signed_headers;
    if (bare_webhook_sign(&slack, &(bare_webhook_message){.body = {body, strlen(body)},
            .secret = {secret, strlen(secret)}, .timestamp = time(NULL)}, &signed_headers) != BARE_OK)
        return false;
    bare_header headers[5] = {{"Content-Type", "application/x-www-form-urlencoded"}};
    memcpy(headers + 1, signed_headers.items, signed_headers.count * sizeof(*headers));
    /* The reply is kept for the channel. */
    char *reply = malloc(64000);
    if (!reply) return false;
    const char *trust = getenv("CHAT_WEBHOOK_CA_FILE");
    bare_public_request request = {
        .method = BARE_POST, .url = endpoint, .require_https = true, .any_port = true,
        .headers = headers, .header_count = signed_headers.count + 1, .body = {body, strlen(body)},
        .buffer = reply, .max_bytes = 64000, .connect_ms = 1000, .timeout_ms = 3000,
        .ca_file = trust && *trust ? trust : NULL,
    };
    bare_public_response answer = {0};
    bare_status status = bare_public_fetch(&request, &answer);
    bool answered = status == BARE_OK && answer.status >= 200 && answer.status < 300 &&
        !memchr(answer.body.data, 0, answer.body.len);
    if (answered) {
        buf(response, "%.*s", (int)answer.body.len, answer.body.data);
        answered = !response->failed;
    }
    free(reply);
    if (!answered) fprintf(stderr, "chat slash command: status %d (HTTP %d)\n", (int)status, answer.status);
    return answered;
}

static const bare_webhook_hmac chat_signature = {"X-Chat-Signature", "X-Chat-Delivery"};

static bare_status integration_target(const bare_row *row, void *context)
{
    bare_webhook_target *target = context;
    bare_str endpoint = bare_row_get(row, 0).bytes, token = bare_row_get(row, 1).bytes;
    if (endpoint.len >= sizeof(target->url) || token.len >= sizeof(target->secret)) return BARE_INVALID;
    memcpy(target->url, endpoint.data, endpoint.len);
    target->url[endpoint.len] = 0;
    memcpy(target->secret, token.data, token.len);
    target->secret[token.len] = 0;
    target->signer = bare_row_get(row, 2).i64 ? (bare_webhook_signer){.sign = bare_webhook_sign_slack}
                                              : (bare_webhook_signer){&chat_signature, bare_webhook_sign_hmac};
    return BARE_OK;
}

/* Read at send time, so a disabled integration fails its queued deliveries instead of sending them. */
static bare_status resolve_integration(void *context, bare_tx *tx, bare_str subscription, bare_webhook_target *target)
{
    (void)context;
    const bare_value name = bare_text(subscription);
    return bare_tx_row(tx, "SELECT endpoint,token,protocol='slack' FROM integrations "
        "WHERE id=CAST(substr(?1,13) AS INTEGER) AND 'integration:'||id=?1 AND kind='outbound' AND enabled=1",
        &name, 1, integration_target, target);
}

bare_status webhook_job(void *context, const bare_job *job, const bare_worker_control *control)
{
    (void)control;
    const app_state *app = context;
    const char *trust = getenv("CHAT_WEBHOOK_CA_FILE");
    const bare_webhook_fetch_options fetch = {.ca_file = trust && *trust ? trust : NULL,
        .connect_ms = 2200, .timeout_ms = 4800, .any_port = true};
    bare_webhook_outbox outbox = {.db = app->db, .resolve = resolve_integration};
    bare_status status = bare_webhook_public_transport(&fetch, &outbox.transport);
    if (status == BARE_OK) status = bare_webhook_deliver(&outbox, job, time(NULL));
    if (status != BARE_OK)
        fprintf(stderr, "chat webhook delivery job %lld attempt %u: status %d\n", (Id)job->id, job->attempt, (int)status);
    return status;
}

void chat_storage_gc(void *app, const bare_worker_control *control)
{
    (void)control;
    sqlite3 *db = chat_db(app);
    if (db) storage_collect(app, db);
    chat_close(db);
}

void chat_cleanup(void *app, const bare_worker_control *control)
{
    (void)control;
    sqlite3 *db = chat_db(app);
    if (!db) return;
    /* Retention commits its own batches, so it runs before the cleanup transaction. */
    Json *workspaces = rows(db, "SELECT id FROM workspaces WHERE retention>0", "");
    for (size_t i = 0; i < json_object_array_length(workspaces); i++)
        retention(db, val(json_object_array_get_idx(workspaces, i), "id"));
    json_object_put(workspaces);
    if (run_sql(db, "BEGIN IMMEDIATE", "")) {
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
