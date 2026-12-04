#include "chat.h"
#include "bare_jobs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *const schedule_insert =
    "INSERT INTO scheduled_messages(channel_id,user_id,body,thread_id,quote_id,due,nonce) "
    "SELECT ?1,?2,?3,nullif(?4,0),nullif(?5,0),?6,?7 FROM channels c "
    "JOIN members m ON m.workspace_id=c.workspace_id AND m.user_id=?2 "
    "LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=?2 "
    "WHERE c.id=?1 AND c.workspace_id=?8 AND c.archived IS NULL AND "
    "(cm.user_id IS NOT NULL OR (c.kind='public' AND m.role<>'guest') OR "
    "(c.kind='private' AND c.members_only=0 AND m.role IN('owner','admin'))) AND "
    "(?4=0 OR EXISTS(SELECT 1 FROM messages WHERE id=?4 AND channel_id=c.id AND thread_id IS NULL)) AND "
    "(?5=0 OR EXISTS(SELECT 1 FROM messages WHERE id=?5 AND channel_id=c.id)) AND "
    "(SELECT count(*) FROM scheduled_messages WHERE user_id=?2 AND state='pending')<200 "
    "ON CONFLICT(user_id,nonce) DO NOTHING";

static bare_status save_id(const bare_row *row, void *out)
{
    *(Id *)out = bare_row_get(row, 0).i64;
    return BARE_OK;
}

static bare_str bytes(const char *s) { return (bare_str){s, strlen(s)}; }

bare_response *scheduled_write(bare_request *r)
{
    const app_state *app = bare_request_app_context(r);
    const Actor *actor = bare_request_actor(r);
    Id channel = integer(param(r, "channel")), workspace = integer(param(r, "workspace"));
    Json *p = read_json(bare_request_body(r));
    if (!channel) {
        sqlite3 *db = chat_db(app);
        bool removed = db && run_sql(db,
            "DELETE FROM scheduled_messages WHERE id=? AND user_id=? AND state<>'sent' "
            "AND channel_id IN (SELECT id FROM channels WHERE workspace_id=?)",
            "iii", val(p, "id"), actor->id, workspace) && sqlite3_changes(db);
        sqlite3_close(db);
        json_object_put(p);
        return removed ? ok(r) : problem(r, 404, "Scheduled message unavailable.");
    }

    const char *body = str(p, "body"), *nonce = str(p, "nonce");
    Id due = val(p, "due"), now = time(NULL), id = 0;
    if (!*body || strlen(body)>32000 || strspn(body," \r\n\t")==strlen(body) || !name_ok(nonce, 80) || due <= now || due > now + 366 * 86400LL) {
        json_object_put(p);
        return problem(r, 422, "Choose a future send time within one year and enter a message.");
    }
    const bare_value args[] = {bare_i64(channel), bare_i64(actor->id), bare_text(bytes(body)),
        bare_i64(val(p, "thread")), bare_i64(val(p, "quote")), bare_i64(due), bare_text(bytes(nonce)),
        bare_i64(workspace)};
    bare_tx *tx = NULL;
    bare_status status = bare_tx_begin_write(app->db, r, &tx);
    int64_t changed = 0;
    if (status == BARE_OK)
        status = bare_tx_exec(tx, schedule_insert, args, sizeof(args)/sizeof(*args), &changed);
    if (status == BARE_OK)
        status = bare_tx_query(tx, "SELECT id FROM scheduled_messages WHERE channel_id=?1 AND user_id=?2 "
            "AND body=?3 AND coalesce(thread_id,0)=?4 AND coalesce(quote_id,0)=?5 AND due=?6 AND nonce=?7 "
            "AND channel_id IN (SELECT id FROM channels WHERE workspace_id=?8)",
            args, sizeof(args)/sizeof(*args), save_id, &id);
    if (status == BARE_OK && changed) {
        char key[32];
        snprintf(key, sizeof(key), "%lld", id);
        const bare_job_input job = {.kind = BARE_STR("scheduled_message"), .payload = bytes(key),
            .locale = BARE_STR("en"), .available_at = due, .max_attempts = 8};
        status = bare_job_enqueue(tx, &job);
    }
    if (status == BARE_OK && id)
        status = bare_tx_commit(tx);
    else if (tx)
        bare_tx_rollback(tx);
    json_object_put(p);
    if (status != BARE_OK || !id)
        return problem(r, status == BARE_BUSY ? 503 : 422, "Unable to schedule this message.");
    Json *out = json_object_new_object();
    add_int(out, "id", id);
    return reply(r, out, 201);
}

bare_response *scheduled_list(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false))
        return problem(r, 403, "Workspace access is required.");
    Json *list = rows(c.db, "SELECT s.id,s.channel_id,s.due,s.state,substr(s.body,1,400) body,"
        "CASE WHEN ch.kind='dm' THEN 'Direct message' ELSE ch.name END channel "
        "FROM scheduled_messages s JOIN channels ch ON ch.id=s.channel_id "
        "WHERE ch.workspace_id=? AND s.user_id=? AND s.state<>'sent' ORDER BY s.state='failed',s.due,s.id LIMIT 200",
        "ii", c.workspace, c.actor->id);
    sqlite3_close(c.db);
    if (strcmp(query(r, "fragment"), "1"))
        return reply(r, list, 200);
    Buffer b = {0};
    buf(&b, "<div class=\"wide-page\"><header class=\"panel-heading\"><h1 tabindex=\"-1\">Scheduled messages</h1></header><div class=\"feature-list\">");
    for (size_t i = 0; i < json_object_array_length(list); i++) {
        Json *row = json_object_array_get_idx(list, i);
        buf(&b, "<article class=\"feature-row\"><div><strong>");
        escape(&b, str(row, "channel"));
        buf(&b, "</strong><p>");
        mention_text_preview(row,"body");
        escape(&b, str(row, "body"));
        buf(&b, "</p><small>");
        if (!strcmp(str(row, "state"), "failed"))
            buf(&b, "Could not send. Check that the conversation and parent message are still available.");
        else
            buf(&b, "<time data-local-time=\"%lld\" data-clock></time>", val(row, "due"));
        buf(&b, "</small></div><button class=\"secondary\" type=\"button\" data-cancel-scheduled=\"%lld\">Cancel</button></article>",
            val(row, "id"));
    }
    if (!json_object_array_length(list))
        buf(&b, "<p class=\"feature-empty\">No messages are scheduled.</p>");
    buf(&b, "</div></div>");
    json_object_put(list);
    return html(r, &b, 200);
}

static bool deliver_scheduled(sqlite3 *db, Id id)
{
    Json *list = rows(db, "SELECT * FROM scheduled_messages WHERE id=? AND state='pending'", "i", id);
    Json *row = json_object_array_get_idx(list, 0);
    bool success = true;
    if (row) {
        Actor actor = {.id = val(row, "user_id")};
        Id channel = val(row, "channel_id"), workspace = 0;
        Id quote = val(row, "quote_id"), thread = val(row, "thread_id");
        bool allowed = channel_access(db, channel, actor.id, &workspace, NULL) &&
            !number(db, "SELECT archived FROM channels WHERE id=?", "i", channel) &&
            (!quote || number(db, "SELECT 1 FROM messages WHERE id=? AND channel_id=?", "ii", quote, channel)) &&
            (!thread || number(db, "SELECT 1 FROM messages WHERE id=? AND channel_id=? AND thread_id IS NULL",
                            "ii", thread, channel));
        Context c = {.db = db, .actor = &actor, .channel = channel, .workspace = workspace};
        success = (!allowed || insert_message(&c, str(row, "body"), quote, thread, "")) &&
            run_sql(db, "UPDATE scheduled_messages SET state=? WHERE id=?", "si", allowed ? "sent" : "failed", id);
    }
    json_object_put(list);
    return success;
}

void chat_jobs(const app_state *app)
{
    if (getenv("CHAT_VAPID_KEY_FILE") || getenv("CHAT_SMTP_URL")) {
        const bare_schedule_spec periodic = {.name=BARE_STR("notification_delivery"),.every_seconds=20,
            .job={.kind=BARE_STR("notification_delivery"),.payload=BARE_STR("{}"),.locale=BARE_STR("en"),.max_attempts=4},
            .overlap=BARE_SCHEDULE_COALESCE};
        bare_schedule_tick(app->db,&periodic,1,time(NULL),NULL);
    }
    for (unsigned i = 0; i < 8; i++) {
        bare_job job;
        if (bare_job_claim(app->db, time(NULL), 120, &job) != BARE_OK)
            return;
        bool completed = false;
        if (!strcmp(job.kind, "scheduled_message")) {
            sqlite3 *db = chat_db(app);
            completed = db && run_sql(db, "BEGIN IMMEDIATE", "") &&
                deliver_scheduled(db, integer(job.payload)) && run_sql(db, "COMMIT", "");
            sqlite3_close(db);
        } else if (!strcmp(job.kind,"notification_delivery")) {
            completed=dispatch_notifications(app);
        }
        if (completed) bare_job_ack(app->db, time(NULL), &job);
        else {
            bare_job_fail(app->db, time(NULL), &job);
            if (!strcmp(job.kind,"scheduled_message") && job.attempt>=8) {
                sqlite3 *db=chat_db(app);
                if (db) {
                    run_sql(db,"UPDATE scheduled_messages SET state='failed' WHERE id=? AND state='pending'","i",
                        integer(job.payload));
                    sqlite3_close(db);
                }
            }
        }
    }
}
