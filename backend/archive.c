#include "chat.h"
#include <archive.h>
#include <archive_entry.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *read_entry(struct archive *a, size_t len)
{
    if (!len || len > MAX_IMPORT_ENTRY)
        return NULL;
    char *data = malloc(len);
    if (!data)
        return NULL;
    size_t done = 0;
    while (done < len) {
        la_ssize_t n = archive_read_data(a, data + done, len - done);
        if (n <= 0) {
            free(data);
            return NULL;
        }
        done += (size_t)n;
    }
    return data;
}

static bool safe_archive_path(const char *p)
{
    return p && strlen(p) < 400 && *p != '/' && !strstr(p, "..") && !strchr(p, '\\');
}

static const char *basename_of(const char *path)
{
    const char *last = strrchr(path, '/');
    return last ? last + 1 : path;
}

static size_t array_len(Json *value)
{
    return json_object_is_type(value, json_type_array) ? json_object_array_length(value) : 0;
}

static Id mapped_user(Context *c, Json *users, const char *user)
{
    const char *email = str(item(item(users, user), "profile"), "email");
    if (!*email)
        email = str(item(users, user), "email");
    return *email ? number(c->db,
                           "SELECT u.id FROM users u JOIN members m ON m.user_id=u.id WHERE m.workspace_id=? "
                           "AND u.email=?",
                           "is", c->workspace, email)
                  : 0;
}

static const char *slack_name(Json *users, const char *id)
{
    Json *u = item(users, id);
    const char *name = str(u, "real_name");
    if (!*name)
        name = str(item(u, "profile"), "display_name");
    if (!*name)
        name = str(u, "name");
    return *name ? name : id;
}

static void slack_text(Buffer *b, Json *m, Json *users)
{
    const char *t = str(m, "text");
    while (*t && b->len < 32000) {
        if (!strncmp(t, "&amp;", 5)) {
            buf(b, "&");
            t += 5;
        } else if (!strncmp(t, "&lt;", 4)) {
            buf(b, "<");
            t += 4;
        } else if (!strncmp(t, "&gt;", 4)) {
            buf(b, ">");
            t += 4;
        } else if (*t == '<') {
            const char *end = strchr(t, '>');
            if (!end || end - t > 3000) {
                buf(b, "%c", *t++);
                continue;
            }
            if (t[1] == '@') {
                char *id = strndup(t + 2, (size_t)(end - t - 2));
                if (id) {
                    buf(b, "@%s", slack_name(users, id));
                    free(id);
                }
            } else if (t[1] == '#' || t[1] == '!') {
                const char *label = memchr(t, '|', (size_t)(end - t));
                buf(b, "%c%.*s", t[1] == '#' ? '#' : '@', (int)(end - (label ? label + 1 : t + 2)),
                    label ? label + 1 : t + 2);
            } else {
                const char *label = memchr(t, '|', (size_t)(end - t));
                buf(b, "%.*s", (int)((label ? label : end) - t - 1), t + 1);
                if (label)
                    buf(b, " (%.*s)", (int)(end - label - 1), label + 1);
            }
            t = end + 1;
        } else {
            const char *next = t + strcspn(t + 1, "<&") + 1;
            buf(b, "%.*s", (int)(next - t), t);
            t = next;
        }
    }
    Json *files = item(m, "files");
    for (size_t i = 0; i < array_len(files) && i < 50; i++) {
        Json *f = json_object_array_get_idx(files, i);
        const char *link = str(f, "permalink");
        if (!*link)
            link = str(f, "url_private");
        if (!strncmp(link, "https://", 8))
            buf(b, "\n%s %s", str(f, "name"), link);
    }
}

static Id slack_dm(Context *c, Json *meta, Json *users)
{
    Json *members = item(meta, "members");
    size_t total = array_len(members);
    const char *slack_id = str(meta, "id");
    if (total < 2 || total > 40 || !*slack_id || strlen(slack_id) > 40 ||
        strspn(slack_id, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ") != strlen(slack_id))
        return -1;
    Id people[40];
    for (size_t i = 0; i < total; i++) {
        Json *member = json_object_array_get_idx(members, i);
        const char *key = json_object_is_type(member, json_type_string) ? json_object_get_string(member) : "";
        people[i] = mapped_user(c, users, key);
        if (!people[i])
            return -1;
        for (size_t j = 0; j < i; j++)
            if (people[j] == people[i])
                return -1;
    }
    char name[83], title[83] = "Imported direct message";
    if (total == 2) {
        Id a = people[0], b = people[1];
        snprintf(name, sizeof(name), "%lld-%lld", a < b ? a : b, a < b ? b : a);
    } else {
        snprintf(name, sizeof(name), "slack-%s", slack_id);
        snprintf(title, sizeof(title), "Imported group DM · %zu teammates", total);
    }
    Id channel = number(c->db, "SELECT id FROM channels WHERE workspace_id=? AND kind='dm' AND name=?", "is",
                        c->workspace, name);
    /* Admins can't open other members' DMs: keep their imported history apart instead of planting it there. */
    if (channel && total == 2 && !channel_joined(c->db, channel, c->actor->id)) {
        snprintf(name, sizeof(name), "slack-%s", slack_id);
        channel = number(c->db, "SELECT id FROM channels WHERE workspace_id=? AND kind='dm' AND name=?", "is",
                         c->workspace, name);
    }
    if (!channel) {
        if (!run_sql(c->db, "INSERT INTO channels(workspace_id,name,topic,kind) VALUES(?,?,?,'dm')", "iss",
                     c->workspace, name, title))
            return 0;
        channel = sqlite3_last_insert_rowid(c->db);
    }
    for (size_t i = 0; i < total; i++)
        if (!run_sql(c->db, "INSERT OR IGNORE INTO channel_members(channel_id,user_id) VALUES(?,?)", "ii",
                     channel, people[i]))
            return 0;
    return channel;
}

static Id slack_channel(Context *c, Json *channels, Json *users, const char *folder)
{
    Json *meta = item(channels, folder);
    if (flag(meta, "chat_import_dm"))
        return slack_dm(c, meta, users);
    const char *kind = flag(meta, "is_private") || flag(meta, "chat_import_private") ? "private" : "public";
    const char *named = str(meta, "name"), *name = *named ? named : folder;
    if (!slug_ok(name))
        return -1;
    Id id = number(c->db, "SELECT id FROM channels WHERE workspace_id=? AND kind=? AND name=?", "iss",
                   c->workspace, kind, name);
    if (id && !channel_access(c->db, id, c->actor->id, NULL, NULL))
        return -1;
    if (!id) {
        const char *topic = str(item(meta, "topic"), "value");
        if (!run_sql(
                c->db,
                "INSERT INTO channels(workspace_id,name,topic,kind,created_by) VALUES(?,?,substr(?,1,300),?,?)",
                "isssi", c->workspace, name, topic, kind, c->actor->id))
            return 0;
        id = sqlite3_last_insert_rowid(c->db);
        if (!run_sql(c->db, "INSERT INTO channel_members(channel_id,user_id,manager) VALUES(?,?,1)", "ii", id,
                     c->actor->id))
            return 0;
    }
    Json *members = item(meta, "members");
    for (size_t i = 0; i < array_len(members); i++) {
        Json *member = json_object_array_get_idx(members, i);
        Id user = mapped_user(
            c, users, json_object_is_type(member, json_type_string) ? json_object_get_string(member) : "");
        if (user && !run_sql(c->db, "INSERT OR IGNORE INTO channel_members(channel_id,user_id) VALUES(?,?)",
                             "ii", id, user))
            return 0;
    }
    return id;
}

/* Commit every 500 messages so other writers aren't locked out for the whole upload. A rerun after a partial
 * import skips stored messages (ON CONFLICT) and only adds what is missing. */
static bool import_batch(Context *c)
{
    return context_commit(c) && context_write(c) && admin(c);
}

/* Replies wait for the final pass. Batches commit in between and may land on another pooled connection, so they
 * are kept here rather than in a temporary table. */
typedef struct {
    struct { Id message, channel; char parent[33]; } *rows;
    size_t count, cap;
} Threads;

static bool thread_add(Threads *t, Id message, Id channel, const char *parent)
{
    if (t->count == t->cap) {
        size_t cap = t->cap ? t->cap * 2 : 256;
        void *grown = realloc(t->rows, cap * sizeof(*t->rows));
        if (!grown)
            return false;
        t->rows = grown;
        t->cap = cap;
    }
    t->rows[t->count].message = message;
    t->rows[t->count].channel = channel;
    snprintf(t->rows[t->count++].parent, sizeof(t->rows->parent), "%s", parent);
    return true;
}

static bool slack_messages(Context *c, Id channel, Json *messages, Json *users, Id *imported, Threads *threads)
{
    for (size_t i = 0; i < json_object_array_length(messages); i++) {
        Json *m = json_object_array_get_idx(messages, i);
        const char *timestamp = str(m, "ts"), *subtype = str(m, "subtype");
        if (strcmp(str(m, "type"), "message") || !strcmp(subtype, "channel_join") ||
            !strcmp(subtype, "channel_leave") || !*timestamp || strlen(timestamp) > 32 ||
            strspn(timestamp, "0123456789.") != strlen(timestamp))
            continue;
        Id created = strtoll(timestamp, NULL, 10);
        if (created <= 0)
            continue;
        const char *author = str(m, "user"), *name = slack_name(users, author), *thread = str(m, "thread_ts");
        if (!*name)
            name = str(m, "username");
        if (!*name)
            name = "Imported teammate";
        Id user = mapped_user(c, users, author);
        Buffer text = {0};
        slack_text(&text, m, users);
        bool stored = !text.failed &&
                      run_sql(c->db,
                              "INSERT INTO messages(channel_id,user_id,original_author,body,slack_ts,created) "
                              "VALUES(?,nullif(?,0),substr(?,1,80),substr(?,1,32000),?,min(?,unixepoch())) ON "
                              "CONFLICT(channel_id,slack_ts) DO NOTHING",
                              "iisssi", channel, user, name, text.data ? text.data : "", timestamp, created);
        clear(&text);
        if (!stored)
            return false;
        if (!sqlite3_changes(c->db)) {
            /* Stored by an earlier, interrupted import: its reply may still need the final thread pass. */
            Id stored = *thread && strcmp(thread, timestamp)
                ? number(c->db, "SELECT id FROM messages WHERE channel_id=? AND slack_ts=? AND thread_id IS NULL",
                         "is", channel, timestamp) : 0;
            if (stored && !thread_add(threads, stored, channel, thread))
                return false;
            continue;
        }
        ++*imported;
        Id message = sqlite3_last_insert_rowid(c->db);
        if (*thread && strcmp(thread, timestamp) &&
            !thread_add(threads, message, channel, thread))
            return false;
        Json *reactions = item(m, "reactions");
        for (size_t k = 0; k < array_len(reactions) && k < 100; k++) {
            Json *reaction = json_object_array_get_idx(reactions, k), *people = item(reaction, "users");
            const char *emoji = str(reaction, "name");
            if (!slug_ok(emoji) || strlen(emoji) > 28)
                continue;
            char display[40];
            snprintf(display, sizeof(display), ":%.28s:", emoji);
            for (size_t l = 0; l < array_len(people) && l < 500; l++) {
                const char *slack_id = json_object_get_string(json_object_array_get_idx(people, l));
                Id reactor = slack_id ? mapped_user(c, users, slack_id) : 0;
                if (reactor && !run_sql(c->db, "INSERT OR IGNORE INTO reactions VALUES(?,?,?)", "iis", message,
                                        reactor, display))
                    return false;
            }
        }
        if (*imported % 500 == 0 && !import_batch(c))
            return false;
    }
    return true;
}

typedef struct {
    bare_request *request;
    size_t size, offset;
    char bytes[64 * 1024];
} ImportReader;

static la_ssize_t import_read(struct archive *a, void *client, const void **data)
{
    ImportReader *input=client;
    size_t amount=0;
    if (input->offset==input->size) return 0;
    if (bare_upload_read(input->request,input->offset,input->bytes,sizeof(input->bytes),&amount)!=BARE_OK || !amount) {
        archive_set_error(a,EIO,"Could not read the upload");
        return -1;
    }
    input->offset+=amount;
    *data=input->bytes;
    return (la_ssize_t)amount;
}

static la_int64_t import_seek(struct archive *a, void *client, la_int64_t offset, int mode)
{
    ImportReader *input=client;
    la_int64_t from=mode==SEEK_CUR ? (la_int64_t)input->offset : mode==SEEK_END ? (la_int64_t)input->size : 0;
    if ((mode!=SEEK_SET && mode!=SEEK_CUR && mode!=SEEK_END) || offset < -from || offset > (la_int64_t)input->size-from) {
        archive_set_error(a,EINVAL,"Invalid offset in the upload");
        return ARCHIVE_FATAL;
    }
    input->offset=(size_t)(from+offset);
    return (la_int64_t)input->offset;
}

bare_response *archive_import(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false))
        return problem(r, 403, "A workspace admin is required.");
    if (!admin(&c)) {
        context_close(&c);
        return problem(r, 403, "A workspace admin is required.");
    }
    ImportReader upload={.request=r,.size=bare_upload_size(r)};
    if (!upload.size || upload.size>upload_limit(bare_request_app_context(r))) {
        context_close(&c);
        return problem(r, 422, "Choose a Slack export ZIP within the server upload limit.");
    }
    Json *users = json_object_new_object(), *channels = json_object_new_object();
    bool success = true;
    Threads threads = {0};
    Id imported = 0, taken = 0;
    Json *skipped = json_object_new_object();
    for (int pass = 0; pass < 2 && success; pass++) {
        struct archive *a = archive_read_new();
        upload.offset=0;
        success = a && archive_read_support_format_zip(a)==ARCHIVE_OK &&
            archive_read_set_seek_callback(a,import_seek)==ARCHIVE_OK &&
            archive_read_open(a,&upload,NULL,import_read,NULL)==ARCHIVE_OK;
        struct archive_entry *entry;
        size_t entries = 0, uncompressed = 0;
        int result = ARCHIVE_EOF;
        while (success && (result = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
            const char *path = archive_entry_pathname(entry);
            if (++entries > 20000 || bare_request_cancelled(r)) {
                success = false;
                break;
            }
            if (!safe_archive_path(path) || archive_entry_filetype(entry) != AE_IFREG)
                continue;
            const char *base = basename_of(path);
            bool people = !strcmp(base, "users.json") || !strcmp(base, "org_users.json");
            bool dm = !strcmp(base, "dms.json") || !strcmp(base, "mpims.json");
            bool metadata = people || dm || !strcmp(base, "channels.json") || !strcmp(base, "groups.json");
            size_t n = strlen(base);
            bool dated =
                n == 15 && base[4] == '-' && base[7] == '-' && !strcmp(base + 10, ".json") && base > path;
            if ((!pass && !metadata) || (pass && !dated))
                continue;
            la_int64_t size = archive_entry_size(entry);
            if (size < 1 || size > MAX_IMPORT_ENTRY || (uncompressed += (size_t)size) > 256 * 1024 * 1024) {
                success = false;
                break;
            }
            char *raw = read_entry(a, (size_t)size);
            Json *value = raw ? read_json((bare_str){raw, (size_t)size}) : NULL;
            free(raw);
            if (!json_object_is_type(value, json_type_array)) {
                json_object_put(value);
                success = false;
                break;
            }
            if (!pass) {
                for (size_t i = 0; i < json_object_array_length(value); i++) {
                    Json *line = json_object_array_get_idx(value, i);
                    if (!json_object_is_type(line, json_type_object))
                        continue;
                    const char *id = str(line, "id"), *name = str(line, "name");
                    if (dm)
                        add_int(line, "chat_import_dm", 1);
                    if (!strcmp(base, "groups.json"))
                        add_int(line, "chat_import_private", 1);
                    if (*id)
                        add(people ? users : channels, id, json_object_get(line));
                    if (!people && *name && strcmp(name, id))
                        add(channels, name, json_object_get(line));
                }
            } else {
                const char *folder = base - 1;
                while (folder > path && folder[-1] != '/')
                    folder--;
                size_t len = (size_t)(base - 1 - folder);
                char name[81] = {0};
                if (len && len < sizeof(name))
                    memcpy(name, folder, len);
                if (*name) {
                    /* Parse without the write lock; take it only for this file's inserts. */
                    Id channel = context_write(&c) && admin(&c) ? slack_channel(&c, channels, users, name) : 0;
                    if (channel > 0) {
                        taken++;
                        success = slack_messages(&c, channel, value, users, &imported, &threads);
                    } else if (channel < 0)
                        add_int(skipped, name, 1);
                    else
                        success = false;
                    success = success && context_commit(&c);
                }
            }
            json_object_put(value);
        }
        success = success && result == ARCHIVE_EOF;
        if (a) archive_read_free(a);
    }
    json_object_put(users);
    json_object_put(channels);
    Id skipped_count = (Id)json_object_object_length(skipped);
    json_object_put(skipped);
    if (success && (taken || skipped_count)) {
        /* Until this pass replies show as plain messages; never turn one that got replies meanwhile into a reply. */
        success = context_write(&c) && admin(&c) &&
                  run_sql(c.db, "CREATE TEMP TABLE slack_threads(message INTEGER,channel INTEGER,parent TEXT)", "");
        for (size_t i = 0; success && i < threads.count; i++)
            success = run_sql(c.db, "INSERT INTO slack_threads VALUES(?,?,?)", "iis", threads.rows[i].message,
                              threads.rows[i].channel, threads.rows[i].parent);
        success = success &&
                  run_sql(c.db,
                          "UPDATE messages SET thread_id=(SELECT p.id FROM slack_threads t JOIN messages p "
                          "ON p.channel_id=t.channel AND p.slack_ts=t.parent WHERE t.message=messages.id AND "
                          "p.id<>messages.id "
                          "AND p.thread_id IS NULL AND p.thread_locked=0 AND NOT EXISTS(SELECT 1 FROM slack_threads nested WHERE "
                          "nested.message=p.id) LIMIT 1) "
                          "WHERE thread_locked=0 AND id IN(SELECT message FROM slack_threads) AND "
                          "NOT EXISTS(SELECT 1 FROM messages child WHERE child.thread_id=messages.id)",
                          "") &&
                  run_sql(c.db, "DROP TABLE slack_threads", "");
        char detail[96];
        snprintf(detail, sizeof(detail), "%lld messages imported from Slack", imported);
        if (success)
            audit(c.db, c.workspace, c.actor->id, "slack.imported", detail);
        success = success && context_commit(&c);
    } else
        success = false;
    free(threads.rows);
    context_close(&c);
    if (!success)
        return problem(r, 422, "The ZIP could not be imported. Use a Slack JSON export with channel folders.");
    Json *out = json_object_new_object();
    add_int(out, "messages", imported);
    add_int(out, "skipped", skipped_count);
    return reply(r, out, 200);
}

static bool zip_bytes(struct archive *zip, const char *name, const char *data, size_t len)
{
    struct archive_entry *entry = archive_entry_new();
    if (!entry)
        return false;
    archive_entry_set_pathname(entry, name);
    archive_entry_set_size(entry, (la_int64_t)len);
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0600);
    bool ok = archive_write_header(zip, entry) == ARCHIVE_OK &&
              (!len || archive_write_data(zip, data, len) == (la_ssize_t)len);
    archive_entry_free(entry);
    return ok;
}

static bool zip_file(struct archive *zip, const char *path, size_t size, int fd)
{
    struct archive_entry *entry = archive_entry_new();
    if (!entry)
        return false;
    archive_entry_set_pathname(entry, path);
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0600);
    archive_entry_set_size(entry, (la_int64_t)size);
    bool saved = lseek(fd, 0, SEEK_SET) == 0 && archive_write_header(zip, entry) == ARCHIVE_OK;
    archive_entry_free(entry);
    char buffer[32768];
    while (saved && size) {
        ssize_t n = read(fd, buffer, size < sizeof(buffer) ? size : sizeof(buffer));
        if (n < 0 && errno == EINTR)
            continue;
        saved = n > 0 && archive_write_data(zip, buffer, (size_t)n) == n;
        if (saved)
            size -= (size_t)n;
    }
    return saved;
}

static bool zip_rows(struct archive *zip, const char *name, Json *data)
{
    const char *value = json_object_to_json_string_ext(data, JSON_C_TO_STRING_PRETTY);
    bool ok = value && zip_bytes(zip, name, value, strlen(value));
    json_object_put(data);
    return ok;
}

typedef struct {
    int fd;
    size_t written;
    bool exceeded;
} ExportWriter;

static la_ssize_t export_write(struct archive *zip, void *client, const void *bytes, size_t length)
{
    ExportWriter *output=client;
    const size_t max=128U*1024*1024;
    output->exceeded=length>max-output->written;
    if (output->exceeded || !write_bytes(output->fd,bytes,length)) {
        archive_set_error(zip,output->exceeded?EFBIG:errno,"Could not write the export");
        return -1;
    }
    output->written+=length;
    return (la_ssize_t)length;
}

bare_response *archive_export(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false))
        return problem(r, 403, "Workspace access is required.");
    if (!admin(&c) && (!c.channel || !channel_manage(&c))) {
        context_close(&c);
        return problem(r, 403, "A workspace admin or channel manager is required.");
    }
    Id w = c.workspace, user = c.actor->id;
    const app_state *app=bare_request_app_context(r);
    int fd = temporary_file(app);
    ExportWriter output={.fd=fd};
    struct archive *zip = archive_write_new();
    /* The request's read transaction gives the whole export one snapshot. */
    bool success = fd >= 0 && zip &&
                   archive_write_set_format_zip(zip) == ARCHIVE_OK &&
                   (app->s3_only ? archive_write_open(zip,&output,NULL,export_write,NULL) :
                                   archive_write_open_fd(zip,fd)) == ARCHIVE_OK;
    Json *channels = success ? rows(c.db,
                                    "SELECT c.id,c.name,c.kind,c.topic FROM channels c WHERE c.workspace_id=? "
                                    "AND (?=0 OR c.id=?) ORDER BY id",
                                    "iii", w, c.channel, c.channel)
                             : NULL;
    Json *scope = json_object_new_array();
    for (size_t i = 0; success && i < json_object_array_length(channels); i++) {
        Json *channel = json_object_array_get_idx(channels, i);
        Id id = val(channel, "id");
        if (!channel_access(c.db, id, user, NULL, NULL))
            continue;
        json_object_array_add(scope, json_object_get(channel));
        /* Chunk JSON files so memory use stays bounded even for very large histories. */
        Id next = 0, page = 1;
        for (;;) {
            if (bare_request_cancelled(r)) {
                success = false;
                break;
            }
            Json *batch = rows(c.db,
                               "SELECT m.id,m.user_id,coalesce(m.original_author,u.name) "
                               "author,m.body,m.created,m.edited,m.quote_id,m.thread_id,m.deleted_at,m.deleted_by "
                               "FROM messages m LEFT JOIN users u ON u.id=m.user_id WHERE m.channel_id=? AND "
                               "m.id>? ORDER BY m.id LIMIT 250",
                               "ii", id, next);
            size_t count = json_object_array_length(batch);
            if (!count) {
                json_object_put(batch);
                break;
            }
            char path[112];
            snprintf(path, sizeof(path), "channels/%lld/messages-%lld.json", id, page++);
            next = val(json_object_array_get_idx(batch, count - 1), "id");
            success = zip_rows(zip, path, batch);
            if (!success)
                break;
        }
        char path[112];
        snprintf(path, sizeof(path), "channels/%lld/attachments.json", id);
        if (success)
            success = zip_rows(
                zip, path,
                rows(c.db,
                     "SELECT f.id,f.message_id,f.user_id,f.name,f.mime,f.size FROM files f JOIN messages m "
                     "ON m.id=f.message_id WHERE m.channel_id=? ORDER BY f.id",
                     "i", id));
        snprintf(path, sizeof(path), "channels/%lld/reactions.json", id);
        if (success)
            success = zip_rows(zip, path,
                               rows(c.db,
                                    "SELECT r.message_id,r.user_id,r.emoji FROM reactions r JOIN messages m ON "
                                    "m.id=r.message_id "
                                    "WHERE m.channel_id=? ORDER BY m.id",
                                    "i", id));
        sqlite3_stmt *files = success ? sql(c.db,
                                            "SELECT f.id,NULL,f.size,f.object_key,f.storage FROM files f JOIN messages m ON "
                                            "m.id=f.message_id WHERE m.channel_id=? ORDER BY f.id",
                                            "i", id)
                                      : NULL;
        int step = SQLITE_DONE;
        while (files && (step = sqlite3_step(files)) == SQLITE_ROW) {
            Id file = sqlite3_column_int64(files, 0);
            snprintf(path, sizeof(path), "attachments/%lld", file);
            size_t size = (size_t)sqlite3_column_int64(files, 2);
            int attachment = bare_request_cancelled(r) ? -1 :
                storage_read(bare_request_app_context(r), r, col(files, 3), sqlite3_column_int64(files, 4),
                             size, c.db, file);
            success = attachment >= 0 && zip_file(zip, path, size, attachment);
            if (attachment >= 0)
                close(attachment);
            if (!success)
                break;
        }
        if (step != SQLITE_DONE)
            success = false;
        sqlite3_finalize(files);
    }
    json_object_put(channels);
    Json *manifest = json_object_new_object();
    add_text(manifest, "format", "chat-export-v1");
    add(manifest, "channels", scope);
    add(manifest, "workspace", rows(c.db, "SELECT id,name FROM workspaces WHERE id=?", "i", w));
    if (success)
        success = zip_rows(zip, "manifest.json", manifest);
    else
        json_object_put(manifest);
    if (zip) {
        if (archive_write_close(zip) != ARCHIVE_OK)
            success = false;
        archive_write_free(zip);
    }
    if (success && context_write(&c)) {
        audit(c.db, w, user, "workspace.exported", c.channel ? "Channel export" : "Workspace export");
        context_commit(&c);
    }
    context_close(&c);
    if (!success) {
        if (fd >= 0)
            close(fd);
        return output.exceeded ? problem(r,413,"This export exceeds 128 MiB. Export individual channels instead.") :
                                 problem(r,500,"The export could not be prepared.");
    }
    return bare_file_reply(
        r, fd, &(bare_file_options){.content_type = "application/zip", .attachment = "supersimplechat-export.zip"});
}
