#ifndef CHAT_H
#define CHAT_H
#include "app.h"
#include "bare_html.h"
#include "bare_session.h"
#include "bare_files.h"
#include "bare_mail.h"
#include <curl/curl.h>
#include <json-c/json.h>
#include <sqlite3.h>

#define DEFAULT_UPLOAD_BYTES (32U * 1024 * 1024)
#define MAX_UPLOAD_BYTES (64U * 1024 * 1024 - 8192)
#define MAX_IMPORT_ENTRY (32U * 1024 * 1024)
#define PROFILE_BIO_LIMIT 600
size_t upload_limit(const app_state *);
typedef long long Id;
typedef json_object Json;
typedef struct {
    Id id;
    char csrf[65];
    bool demo;
} Actor;
typedef struct {
    sqlite3 *db;
    bare_request *req;
    const Actor *actor;
    Id workspace, channel;
    char workspace_key[11];
    const char *role;
    Json *mentions; /* optional per-request cache of mention_name answers */
    bare_tx *tx;    /* outside requests: the transaction behind db, for bare's enqueue APIs */
} Context;
typedef bare_buffer Buffer;

int temporary_file(const app_state *);
bool storage_open(app_state *);
bool storage_check(const app_state *);
void storage_close(app_state *);
bool storage_stage(sqlite3 *, Id backend, char key[65]);
bool storage_publish(bare_request *, const bare_part *, const char *key);
int storage_read(const app_state *, bare_request *, const char *key, Id backend, size_t, sqlite3 *legacy_db, Id legacy_file);
bare_response *storage_image_reply(bare_request *, const char *key, Id backend, size_t,
                                   const char *mime, const char *unavailable);
void storage_collect(const app_state *);
bare_status storage_migrate(app_state *);
const char *upload_image_type(bare_request *);
bare_response *workspace_icon_upload(bare_request *);
bare_response *workspace_icon_read(bare_request *);
bool write_bytes(int, const char *, size_t);
sqlite3 *request_db(bare_request *, bool write);
bool request_commit(bare_request *);
void request_close(bare_request *);
sqlite3 *db_begin(const app_state *, bool write, bare_tx **);
bool db_end(bare_tx *, bool commit);
bare_status workspace_db_check(app_state *, const char *expected_key);
bare_status workspace_db_snapshot(const app_state *, const char *key, const char *destination, bool remainder);
bare_status workspace_db_objects(const app_state *);
bool run_sql(sqlite3 *, const char *, const char *, ...);
sqlite3_stmt *sql(sqlite3 *, const char *, const char *, ...);
Id number(sqlite3 *, const char *, const char *, ...);
const char *col(sqlite3_stmt *, int);
Json *rows(sqlite3 *, const char *, const char *, ...);
void add(Json *, const char *, Json *);
void add_text(Json *, const char *, const char *);
void add_int(Json *, const char *, Id);
Json *item(Json *, const char *);
const char *str(Json *, const char *);
Id val(Json *, const char *);
bool flag(Json *, const char *);
bool account_email(const char *);
bool signup_policy_save(Context *, const char *, const char *, const char *);
bool signup_link_key(const char *);
sqlite3_stmt *signup_link(sqlite3 *, const char *);
Id signup_link_create(Context *, const char *);
bool signup_link_change(Context *, Id, bool);
bool signup_allowed(sqlite3 *, Id, const char *);
bool signup_allowed_identity(sqlite3 *, Id, const char *, const char *);
bool account_mail_ready(const app_state *);
bool account_mail_enqueue(const app_state *, bare_request *, const char *, const char *);
bool account_mail_deliver(const app_state *, const bare_job *);
bool invitation_mail_deliver(const app_state *, const bare_job *);
Json *read_json(bare_str);
char *request_string(bare_request *, bare_str);
const char *query(bare_request *, const char *);
const char *param(bare_request *, const char *);
Id integer(const char *);
bool matching(bare_str, const char *);
bool random_hex(char *, size_t);
void sha(const char *, char *);
bool name_ok(const char *, size_t);
bool slug_ok(const char *);
/* Plain printf for SQL, JSON, text and email bodies. Nothing is escaped: write markup with bare_html_*. */
#define buf bare_buffer_printf
/* Trusted markup from another view, the message renderer or an app constant. Never pass request or database data. */
void html_raw(Buffer *, const char *trusted);
void clear(Buffer *);
bare_response *html(bare_request *, Buffer *, int);
bare_response *reply(bare_request *, Json *, int);
bare_response *problem(bare_request *, int, const char *);
bare_response *ok(bare_request *);
bool context_open(Context *, bare_request *, bool);
bool context_write(Context *);
bool context_commit(Context *);
void context_close(Context *);
bare_tx *context_tx(const Context *);
Id preference_workspace(const Context *);
bool prefers_display_names(const Context *);
const char *person_name(Json *, bool);
const char *person_alternate(Json *, bool);
#define CHAT_USER_NAME(alias, preference) \
    "coalesce(CASE WHEN " preference " THEN nullif(" alias ".display_name,'') END," alias ".name)"
#define CHAT_SCOPED_NAME(user, profile, preference) \
    "coalesce(CASE WHEN " preference " THEN nullif(coalesce(" profile ".display_name," user ".display_name),'') END," \
    profile ".name," user ".name)"
#define CHAT_GROUP_DM(channel) \
    channel ".kind='dm' AND (" channel ".name LIKE 'group-%' OR " channel ".name LIKE 'slack-%' OR " channel ".name LIKE 'retired-%')"
#define CHAT_CONVERSATION_NAME(channel, actor, preference, peer_name) \
    "CASE WHEN " CHAT_GROUP_DM(channel) " THEN coalesce((SELECT group_concat(person, ', ') FROM (SELECT " \
    CHAT_USER_NAME("u2",preference) " person FROM channel_members x JOIN workspace_people u2 ON u2.id=x.user_id " \
    "AND u2.workspace_id=" channel ".workspace_id WHERE x.channel_id=" channel ".id AND x.user_id<>" actor \
    " ORDER BY x.user_id LIMIT 8)), 'Group message') WHEN " channel ".kind='dm' THEN " \
    "coalesce(" peer_name ",'Direct message') ELSE " channel ".name END"
void workspace_url_key(sqlite3 *, Id, char [11]);
bool channel_access(sqlite3 *, Id, Id, Id *, const char **);
bool channel_joined(sqlite3 *, Id, Id);
bool channel_manage(const Context *);
#define CHAT_CHANNEL_READER(channel, membership, role) \
    "(" membership ".user_id IS NOT NULL OR (" channel ".kind='public' AND " role "<>'guest') OR " \
    "(" channel ".kind='private' AND " channel ".members_only=0 AND " role " IN ('owner','admin')))"
#define CHAT_POSTING_ALLOWED(channel, membership, role) \
    "(" channel ".posting='everyone' OR " role " IN ('owner','admin') OR " membership ".manager=1 OR (" \
    channel ".posting='selected' AND " membership ".may_post=1))"
bool channel_post_allowed(sqlite3 *, Id channel, Id user);
bool thread_locked(sqlite3 *, Id channel, Id thread);
void workspace_threads(const Context *, Json *, Id before, Id after, Id through, const char *filter);
Id latest_thread_reply(const Context *, Id thread);
void mark_thread_seen(Context *, Id thread, Id through);
bare_response *thread_read(bare_request *);
bool admin(const Context *);
void audit(sqlite3 *, Id, Id, const char *, const char *);
void retention(const app_state *, Id);
bool message_delivery(bare_tx *, Id, Id);
Id insert_message(Context *, const char *, Id, Id, const char *);
bool message_edit_open(const Context *, Id message);
bool delete_message(const Context *, Id message);
bool push_keygen(void);
bool push_configured(void);
int push_send(const char *, const char *, const char *, const char *);
bool push_can_reply(sqlite3 *, Id user, Id activity);
void dispatch_push(const app_state *, Id now);
void queue_due_digests(const app_state *, Id now);
bool digest_mail_deliver(const app_state *, const bare_job *);
bool smtp_mail_configured(void);
void workspace_initials(const char *name, char initials[9]);
#define MAIL_WORKSPACE_FIELDS "w.name,w.color,w.icon_key,w.icon_storage,w.icon_mime,w.icon_bytes"
bool smtp_workspace_mail(const app_state *, const char *recipient, Json *workspace, const bare_mail_template *,
                         const bare_template_field *, size_t);
bool mail_job_active(sqlite3 *, const bare_job *);
bare_response *push_settings(bare_request *);
bare_response *push_test(bare_request *);
bare_response *push_reply(bare_request *);
Json *meeting_invitations(const Context *);
void chat_schedule(void *, const bare_worker_control *);
extern const bare_job_handler chat_job_handlers[];
extern const size_t chat_job_handler_count;
bool live_start(app_state *);
void live_serve(app_state *, bare_server *);
void live_committed(void *app);
void live_stop(app_state *);
bare_response *live_connect(bare_request *);
/* One live or /changes update; workspace is the sidebar stamp /state reports as sync_stamp. */
typedef struct {
    char workspace[17], counts[17], cursor[17], room[65], message_sound[17];
    Id channel, revision, unread, activity, sound_activity;
    uint64_t scheduled;
    bool available;
} WorkspaceUpdate;
uint64_t channel_stamp(Id, Id, const char *, const char *, const char *);
uint64_t sidebar_stamp(const char *, Id, Id);
uint64_t joined_stamp(uint64_t, uint64_t, Id, Id);
sqlite3_stmt *joined_channels(sqlite3 *, Id user, Id workspace);
void workspace_personal(const Context *, WorkspaceUpdate *);
void workspace_cursor(WorkspaceUpdate *);
Json *workspace_json(const WorkspaceUpdate *);
const char *mention_end(const char *, const char **);
bool resolve_mentions(sqlite3 *, Id, Id, const char *, Buffer *);
void mention_text_preview(Json *,const char *,const Context *,bool);
Json *mention_name(const Context *, Id, bool);
void message_markup(Buffer *,const char *,const Context *,bool);
void profile_markup(Buffer *,const char *,const Context *,bool);
bool markup_fence(const char *, const char *, size_t *);
bool activity_message(sqlite3 *, Id, Id, bool);
Id activity_count(sqlite3 *, Id);
Id digest_activity_count(sqlite3 *, Id user, Id workspace, bool all);
Id activity_latest(sqlite3 *, Id);
Id activity_sound(sqlite3 *, Id, char sound[17]);
Json *activity_unread_workspaces(sqlite3 *, Id);
Json *activity_rows(sqlite3 *, Id, Id, Id, Id, bool, Id);
Json *push_activity_rows(sqlite3 *, Id, Id, Id);
#define CHAT_PUSH_ACTIVITY_ALLOWED(clock) \
    "coalesce(p.push,1)=1 AND coalesce(p.notify,'mentions')<>'nothing' " \
    "AND (a.reason>1 OR p.notify='all') AND coalesce(p.paused_until,0)<=" clock " " \
    "AND (coalesce(recipient.status_snooze,recipient_user.status_snooze,0)=0 OR " \
    "coalesce(CASE WHEN recipient.status_text IS NULL THEN recipient_user.status_until ELSE recipient.status_until END,0)<=" clock ") " \
    "AND a.created<=" clock "-15 AND a.created>" clock "-86400"
bare_response *bot_channels(bare_request *);
bare_response *bot_messages(bare_request *);
bare_response *bot_manage(bare_request *);
bare_response *slack_api(bare_request *);
bare_response *slack_hook(bare_request *);
bare_response *slash_command(bare_request *);
bare_response *slash_commands(bare_request *);
bare_response *slash_command_replies(bare_request *);
bare_response *slash_response(bare_request *);
bool public_url(const char *);
bool slack_request(const char *,const char *,const char *,Buffer *);
Id register_link(sqlite3 *,const char *);
bool save_message_links(sqlite3 *,Id,const char *);
unsigned message_urls(const char *,char [3][2049]);
bool store_message_links(sqlite3 *,Id,char [3][2049],unsigned);
void link_task(void *, const bare_worker_control *);
void render_link_cards(Buffer *,Json *);
bare_response *link_icon(bare_request *);
bare_response *channel_resources(bare_request *);
bare_response *files_overview(bare_request *);
bare_response *activity_feed(bare_request *);
bare_response *activity_write(bare_request *);
bare_response *mention_picker(bare_request *);
bare_response *contact_profile(bare_request *);
Json *account_profile(sqlite3 *, Id, Id);
const char *person_presence(Json *, const char *);
bool valid_palette(const char *);
extern const char *const chat_palettes[][2];
extern const size_t chat_palette_count;
Json *search_messages(const Context *, const char *, Id);
bool zone_offset(const char *, Id, int *);
bare_response *account_write(bare_request *);
bare_response *avatar_upload(bare_request *);
bare_response *avatar_read(bare_request *);
bare_response *scheduled_write(bare_request *);
bare_response *scheduled_list(bare_request *);
bare_response *scheduled_edit_fields(bare_request *);
bare_status webhook_job(void *, const bare_job *, const bare_worker_control *);
void chat_storage_gc(void *, const bare_worker_control *);
void chat_cleanup(void *, const bare_worker_control *);
void remove_inactive_members(const app_state *);
bare_status chat_authorize(bare_request *, bare_access);
bare_response *chat_error(bare_request *, bare_status);
bare_response *home(bare_request *);
bare_response *login_page(bare_request *);
bare_response *auth_write(bare_request *);
bare_response *sso(bare_request *);
bare_response *signout(bare_request *);
bare_response *state_view(bare_request *);
bare_response *workspace_changes(bare_request *);
bare_response *timeline(bare_request *);
bare_response *reaction_people(bare_request *);
bare_response *message_write(bare_request *);
bare_response *media_write(bare_request *);
bare_response *media_read(bare_request *);
bare_response *workspace_action(bare_request *);
bare_response *direct_message(bare_request *);
bare_response *channel_action(bare_request *);
bare_response *member_list(bare_request *);
bare_response *insights(bare_request *);
bare_response *room_action(bare_request *);
bool meeting_configure(app_state *);
bool meeting_recordings_enabled(const app_state *);
bool meeting_recording_ticket(const Context *, const char *room, Id thread, const char *ticket);
bool meeting_recording_saved(const Context *, const char *room, Id message, const char *ticket);
void meeting_task(void *, const bare_worker_control *);
bare_response *archive_import(bare_request *);
bare_response *archive_export(bare_request *);
bare_response *webhook(bare_request *);
bare_status chat_seed(const app_state *);
#endif
