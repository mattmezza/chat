#include "chat.h"
#include "image_preview.h"
#include "contracts.gen.h"
#include "bare_jobs.h"
#include "bare_webhook.h"
#ifdef APP_HTML
#include "views.h"
#endif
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
    "cm.user_id IS NOT NULL AND "
    "(?4=0 OR EXISTS(SELECT 1 FROM messages WHERE id=?4 AND channel_id=c.id AND thread_id IS NULL)) AND "
    "(?5=0 OR EXISTS(SELECT 1 FROM messages WHERE id=?5 AND channel_id=c.id)) AND "
    "(SELECT count(*) FROM scheduled_messages WHERE user_id=?2 AND state='pending')<200 "
    "ON CONFLICT(user_id,nonce) DO NOTHING";

static const char *const schedule_edit =
    "UPDATE scheduled_messages SET body=?1,due=?2,generation=generation+1,state='pending' "
    "WHERE id=?3 AND generation=?4 AND user_id=?5 AND channel_id=?6 AND state<>'sent' AND "
    "(state='pending' OR (SELECT count(*) FROM scheduled_messages WHERE user_id=?5 AND state='pending')<200) "
    "AND EXISTS(SELECT 1 FROM channels c JOIN members m ON m.workspace_id=c.workspace_id AND m.user_id=?5 "
    "LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=?5 "
    "WHERE c.id=?6 AND c.workspace_id=?7 AND c.archived IS NULL AND "
    "cm.user_id IS NOT NULL AND "
    "(scheduled_messages.thread_id IS NULL OR EXISTS(SELECT 1 FROM messages WHERE id=scheduled_messages.thread_id "
    "AND channel_id=c.id AND thread_id IS NULL)) AND "
    "(scheduled_messages.quote_id IS NULL OR EXISTS(SELECT 1 FROM messages WHERE id=scheduled_messages.quote_id AND channel_id=c.id)))";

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
    scheduled_message_input p = {0};
    scheduled_cancel_input cancel = {0};
    if ((channel ? scheduled_message_input_bind(r, &p) : scheduled_cancel_input_bind(r, &cancel)) != BARE_OK)
        return problem(r, 422, "Choose a future send time within one year and enter a message.");
    Id edited = channel ? p.id : cancel.id, generation = channel ? p.generation : cancel.generation;
    if (!channel) {
        sqlite3 *db = request_db(r, true);
        bool removed = db && run_sql(db,
            "DELETE FROM scheduled_messages WHERE id=?1 AND user_id=?2 AND state<>'sent' AND (?4=0 OR generation=?4) "
            "AND channel_id IN (SELECT id FROM channels WHERE workspace_id=?3)",
            "iiii", edited, actor->id, workspace,generation) && sqlite3_changes(db) && request_commit(r);
        request_close(r);
        return removed ? ok(r) : problem(r, 404, "Scheduled message unavailable.");
    }

    const char *body = request_string(r, p.body), *nonce = request_string(r, p.nonce);
    Id due = p.due, now = time(NULL), id = 0;
    if (!*body || strlen(body)>32000 || strspn(body," \r\n\t")==strlen(body) ||
        (edited ? generation<1 : !name_ok(nonce,80)) || due<=now || due>now+366*86400LL) {
        return problem(r, 422, "Choose a future send time within one year and enter a message.");
    }
    const bare_value args[] = {bare_i64(channel), bare_i64(actor->id), bare_text(bytes(body)),
        bare_i64(p.thread), bare_i64(p.quote), bare_i64(due), bare_text(bytes(nonce)),
        bare_i64(workspace)};
    bare_tx *tx = NULL;
    bare_status status = bare_request_tx(r, app->db, true, &tx);
    int64_t changed = 0;
    if (status==BARE_OK) {
        sqlite3 *db=bare_tx_sqlite(tx);
        Id scope=0, thread=edited ? number(db,"SELECT thread_id FROM scheduled_messages WHERE id=? AND channel_id=? AND user_id=?",
            "iii",edited,channel,actor->id) : p.thread;
        if (channel_access(db,channel,actor->id,&scope,NULL) && scope==workspace) {
            bool allowed=channel_post_allowed(db,channel,actor->id);
            if (!allowed || thread_locked(db,channel,thread)) {
                request_close(r);
                return problem(r,allowed ? 409 : 403,allowed ? "This thread is locked." :
                    "You do not have permission to post in this channel.");
            }
        }
    }
    if (status==BARE_OK && edited) {
        const bare_value update[]={bare_text(bytes(body)),bare_i64(due),bare_i64(edited),bare_i64(generation),
            bare_i64(actor->id),bare_i64(channel),bare_i64(workspace)};
        size_t count=sizeof(update)/sizeof(*update);
        status=bare_tx_exec(tx,schedule_edit,update,count,&changed);
        if (changed) id=edited;
        if (status==BARE_OK && !changed)
            status=bare_tx_query(tx,"SELECT id FROM scheduled_messages WHERE body=?1 AND due=?2 AND id=?3 "
                "AND generation=?4+1 AND user_id=?5 AND channel_id=?6 AND state='pending' AND "
                "EXISTS(SELECT 1 FROM channels WHERE id=?6 AND workspace_id=?7)",
                update,count,save_id,&id);
    } else if (status == BARE_OK) {
        status = bare_tx_exec(tx, schedule_insert, args, sizeof(args)/sizeof(*args), &changed);
        if (status == BARE_OK)
            status = bare_tx_query(tx, "SELECT id FROM scheduled_messages WHERE channel_id=?1 AND user_id=?2 "
                "AND body=?3 AND coalesce(thread_id,0)=?4 AND coalesce(quote_id,0)=?5 AND due=?6 AND nonce=?7 "
                "AND channel_id IN (SELECT id FROM channels WHERE workspace_id=?8)",
                args, sizeof(args)/sizeof(*args), save_id, &id);
    }
    if (status == BARE_OK && changed) {
        char key[48];
        snprintf(key, sizeof(key), "%lld:%lld", id, edited ? generation+1 : 1LL);
        const bare_job_input job = {.kind = BARE_STR("scheduled_message"), .payload = bytes(key),
            .locale = BARE_STR("en"), .available_at = due, .max_attempts = 8};
        status = bare_job_enqueue(tx, &job);
    }
    if (status == BARE_OK && id)
        status = bare_request_tx_finish(r, true);
    else
        request_close(r);
    if (status != BARE_OK || !id)
        return problem(r,status==BARE_BUSY ? 503 : edited ? 409 : 422,
            edited ? "The scheduled message changed or is no longer available. Refresh and try again." :
                     "Unable to schedule this message.");
    Json *out = json_object_new_object();
    add_int(out, "id", id);
    return reply(r, out, edited ? 200 : 201);
}

#ifdef APP_HTML
static void scheduled_card(Buffer *b,Json *row,const Context *c,bool prefer)
{
    Id id=val(row,"id"), generation=val(row,"generation");
    bool failed=!strcmp(str(row,"state"),"failed");
    bare_html_format(b,"<article class=\"message scheduled-message%s\"><span class=\"scheduled-icon\" aria-hidden=\"true\">",
        failed?" schedule-failed":"");
    view_icon(b,failed?"circle-dot":"clock");
    bare_html_format(b,"</span><div class=\"message-content\"><div class=\"message-byline\">");
    if (!c->channel) {
        bare_html_format(b,"<b>");
        bare_html_text(b,str(row,"channel"));
        if (val(row,"thread_id")) bare_html_format(b," · Thread reply");
        bare_html_format(b,"</b>");
    }
    bare_html_format(b,"<span class=\"scheduled-status\">%s</span>",failed?"Failed to send":"Scheduled");
    if (!failed) bare_html_format(b,"<time data-local-time=\"%lld\" data-clock></time>",val(row,"due"));
    bare_html_format(b,"<div class=\"scheduled-actions\">"
        "<button type=\"button\" data-do=\"edit-scheduled\" data-schedule-id=\"%lld\">Edit</button>"
        "<button type=\"button\" data-do=\"cancel-scheduled\" data-schedule-id=\"%lld\" data-generation=\"%lld\">Cancel</button></div></div>",
        id,id,generation);
    if (failed) bare_html_format(b,"<small class=\"scheduled-failure\">Check that the conversation and parent message are still available.</small>");
    bare_html_format(b,"<div class=\"message-body\">");
    Buffer preview={0};
    message_markup(&preview,str(row,"body"),c,prefer);
    if (!preview.failed && preview.len<=3200 && !flag(row,"preview_cut")) {
        html_raw(b,preview.data); /* message_markup output */
    } else {
        mention_text_preview(row,"snippet",c,prefer);
        bare_html_format(b, "%s…", str(row,"snippet"));
    }
    clear(&preview);
    bare_html_format(b,"</div></div></article>");
}
#endif

bare_response *scheduled_list(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false))
        return problem(r, 403, "Workspace access is required.");
    Id thread=integer(query(r,"thread"));
    bool fragment=!strcmp(query(r,"fragment"),"1"), data=!strcmp(query(r,"data"),"1");
    Buffer statement={0};
    buf(&statement,"SELECT s.id,s.channel_id,s.thread_id,s.due,s.state,s.generation,%s,"
        "CASE WHEN ch.kind='dm' THEN coalesce((SELECT group_concat(name,', ') FROM (SELECT " CHAT_USER_NAME("u","?5") " name FROM channel_members cm "
        "JOIN workspace_people u ON u.id=cm.user_id AND u.workspace_id=ch.workspace_id WHERE cm.channel_id=ch.id AND cm.user_id<>s.user_id ORDER BY u.id LIMIT 8)),"
        "'Direct message') ELSE '#'||ch.name END channel "
        "FROM scheduled_messages s JOIN channels ch ON ch.id=s.channel_id "
        "WHERE ch.workspace_id=?1 AND s.user_id=?2 AND s.state<>'sent' AND "
        "(?3=0 OR (s.channel_id=?3 AND coalesce(s.thread_id,0)=?4)) ORDER BY s.state='failed',s.due,s.id LIMIT 200",
        fragment || data ? "substr(s.body,1,4000) body,length(s.body)>4000 preview_cut,substr(s.body,1,300) snippet" :
                   "substr(s.body,1,400) body");
    bool prefer=prefers_display_names(&c);
    Json *list=rows(c.db,statement.data,"iiiii",c.workspace,c.actor->id,c.channel,thread,(Id)prefer);
    clear(&statement);
    if (data) {
        for (size_t i=0; i<json_object_array_length(list); i++) {
            Json *entry=json_object_array_get_idx(list,i);
            Buffer preview={0};
            if (!flag(entry,"preview_cut"))
                message_markup(&preview,str(entry,"body"),&c,prefer);
            if (!preview.failed && preview.len<=3200 && !flag(entry,"preview_cut"))
                add_text(entry,"body_html",preview.data ? preview.data : "");
            else
                mention_text_preview(entry,"snippet",&c,prefer);
            clear(&preview);
        }
    }
#ifdef APP_HTML
    if (!fragment) {
        context_close(&c);
        return reply(r, list, 200);
    }
    Buffer b = {0};
    if (!c.channel)
        bare_html_format(&b,"<div class=\"wide-page\"><header class=\"panel-heading\"><h1 tabindex=\"-1\">Scheduled messages</h1></header>");
    bare_html_format(&b,"<div class=\"scheduled-list\">");
    for (size_t i=0; i<json_object_array_length(list); i++)
        scheduled_card(&b,view_row(list,i),&c,prefer);
    if (!c.channel && !json_object_array_length(list))
        bare_html_format(&b, "<p class=\"feature-empty\">No messages are scheduled.</p>");
    bare_html_format(&b, c.channel ? "</div>" : "</div></div>");
    json_object_put(list);
    context_close(&c);
    return html(r, &b, 200);
#else
    context_close(&c);
    return reply(r,list,200);
#endif
}

#ifdef APP_HTML
bare_response *scheduled_edit_fields(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,false)) return problem(r,404,"Scheduled message unavailable.");
    Json *list=rows(c.db,"SELECT s.id,s.channel_id,coalesce(s.thread_id,0) thread_id,s.generation,s.due,s.body FROM scheduled_messages s "
        "JOIN channels ch ON ch.id=s.channel_id WHERE ch.workspace_id=? AND s.user_id=? AND s.id=? AND s.state<>'sent'",
        "iii",c.workspace,c.actor->id,integer(param(r,"scheduled")));
    Json *row=view_row(list,0);
    Id scope=0;
    bool allowed=row && channel_access(c.db,val(row,"channel_id"),c.actor->id,&scope,NULL) && scope==c.workspace;
    context_close(&c);
    if (!allowed) {
        json_object_put(list);
        return problem(r,404,"Scheduled message unavailable.");
    }
    if (!strcmp(query(r, "data"), "1")) {
        json_object_get(row);
        json_object_put(list);
        return reply(r, row, 200);
    }
    Buffer b={0};
    bare_html_format(&b, "<div class=\"form-stack\" data-schedule-edit data-channel=\"%lld\" data-generation=\"%lld\" data-due=\"%lld\">"
                         "<label for=\"scheduled-body\">Message</label><div class=\"composer-input\">"
                         "<textarea id=\"scheduled-body\" name=\"body\" rows=\"4\" maxlength=\"32000\" required data-focus>\n%s"
                         "</textarea></div></div>", val(row,"channel_id"), val(row,"generation"), val(row,"due"), str(row,"body"));
    json_object_put(list);
    return html(r,&b,200);
}
#endif

static bool deliver_scheduled(bare_tx *tx, Id id, Id generation)
{
    sqlite3 *db = bare_tx_sqlite(tx);
    Json *list = rows(db, "SELECT * FROM scheduled_messages WHERE id=? AND generation=? AND state='pending'", "ii", id,generation);
    Json *row = json_object_array_get_idx(list, 0);
    bool success = true;
    if (row) {
        Actor actor = {.id = val(row, "user_id")};
        Id channel = val(row, "channel_id"), workspace = 0;
        Id quote = val(row, "quote_id"), thread = val(row, "thread_id");
        bool allowed = channel_access(db, channel, actor.id, &workspace, NULL) &&
            channel_joined(db,channel,actor.id) &&
            channel_post_allowed(db,channel,actor.id) && !thread_locked(db,channel,thread) &&
            !number(db, "SELECT archived FROM channels WHERE id=?", "i", channel) &&
            (!quote || number(db, "SELECT 1 FROM messages WHERE id=? AND channel_id=?", "ii", quote, channel)) &&
            (!thread || number(db, "SELECT 1 FROM messages WHERE id=? AND channel_id=? AND thread_id IS NULL",
                            "ii", thread, channel));
        Context c = {.db = db, .tx = tx, .actor = &actor, .channel = channel, .workspace = workspace};
        success = (!allowed || insert_message(&c, str(row, "body"), quote, thread, "")) &&
            run_sql(db, "UPDATE scheduled_messages SET state=? WHERE id=?", "si", allowed ? "sent" : "failed", id);
    }
    json_object_put(list);
    return success;
}

void chat_schedule(void *context, const bare_worker_control *control)
{
    (void)control;
    const app_state *app = context;
    Id now=time(NULL);
    queue_due_digests(app,now);
    const char *vapid_key=getenv("CHAT_VAPID_KEY_FILE");
    if (!vapid_key || !*vapid_key) return;
    const bare_schedule_spec periodic = {.name=BARE_STR("notification_delivery"),.every_seconds=20,
        .job={.kind=BARE_STR("notification_delivery"),.payload=BARE_STR("{}"),.locale=BARE_STR("en"),.max_attempts=4},
        .overlap=BARE_SCHEDULE_COALESCE};
    bare_schedule_tick(app->db,&periodic,1,now,NULL);
}

static bare_status scheduled_message_job(void *context, const bare_job *job, const bare_worker_control *control)
{
    (void)control;
    const app_state *app = context;
    char *tail;
    Id id=strtoll(job->payload,&tail,10), generation=*tail==':' ? integer(tail+1) : 1;
    bare_tx *tx;
    sqlite3 *db = db_begin(app, true, &tx);
    bool completed = db && db_end(tx, deliver_scheduled(tx,id,generation));
    /* The last of the job's 8 attempts stops showing the message as pending. */
    if (!completed && job->attempt>=8 && (db = db_begin(app, true, &tx)))
        db_end(tx, run_sql(db,"UPDATE scheduled_messages SET state='failed' WHERE id=? AND generation=? AND state='pending'",
            "ii",id,generation));
    return completed ? BARE_OK : BARE_IO;
}
static bare_status notification_job(void *context, const bare_job *job, const bare_worker_control *control)
{
    (void)job; (void)control;
    dispatch_push(context,time(NULL));
    return BARE_OK;
}
static bare_status account_mail_job(void *context, const bare_job *job, const bare_worker_control *control)
{
    (void)control;
    return account_mail_deliver(context,job) ? BARE_OK : BARE_IO;
}
static bare_status invitation_mail_job(void *context, const bare_job *job, const bare_worker_control *control)
{
    (void)control;
    return invitation_mail_deliver(context,job) ? BARE_OK : BARE_IO;
}
static bare_status digest_mail_job(void *context, const bare_job *job, const bare_worker_control *control)
{
    (void)control;
    return digest_mail_deliver(context,job) ? BARE_OK : BARE_IO;
}
const bare_job_handler chat_job_handlers[] = {
    {"scheduled_message", scheduled_message_job}, {"notification_delivery", notification_job},
    {"account_mail", account_mail_job}, {"invitation_mail", invitation_mail_job}, {"digest_mail", digest_mail_job},
    {"attachment_color", image_preview_job},
    {BARE_WEBHOOK_DELIVERY_JOB, webhook_job},
};
const size_t chat_job_handler_count = sizeof(chat_job_handlers)/sizeof(*chat_job_handlers);
