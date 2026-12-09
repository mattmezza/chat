#include "chat.h"
#ifdef APP_HTML
#include "views.h"
#endif
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <ctype.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static sqlite3 *open_db(const app_state *app)
{
    sqlite3 *db = NULL;
    int rc = sqlite3_open_v2(app->database_path, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_NOMUTEX, NULL);
    if (rc != SQLITE_OK) {
        sqlite3_close(db);
        return NULL;
    }
    sqlite3_busy_timeout(db, 4500);
    if (sqlite3_exec(db, app->s3_only ? "PRAGMA foreign_keys=ON; PRAGMA temp_store=MEMORY"
                                      : "PRAGMA foreign_keys=ON", NULL, NULL, NULL) != SQLITE_OK) {
        sqlite3_close(db);
        return NULL;
    }
    return db;
}

/* Each thread keeps one connection to the app's database: opening one parses the schema and starts with a
 * cold page cache, which cost about 3 ms per request. A nested open while it is in use gets a fresh connection.
 * One-off databases (workspace snapshot copies have no bare_db) always close, folding their WAL into the file. */
typedef struct {
    sqlite3 *db;
    char *path;
    bool busy;
} CachedDb;
static pthread_key_t cached_db;
static pthread_once_t cached_db_once = PTHREAD_ONCE_INIT;

static void cached_db_free(void *value)
{
    CachedDb *cached = value;
    if (cached->db) sqlite3_close_v2(cached->db);
    free(cached->path);
    free(cached);
}

static void cached_db_init(void)
{
    if (pthread_key_create(&cached_db, cached_db_free)) abort();
}

sqlite3 *chat_db(const app_state *app)
{
    pthread_once(&cached_db_once, cached_db_init);
    CachedDb *cached = pthread_getspecific(cached_db);
    if (cached && cached->db && !cached->busy && !strcmp(cached->path, app->database_path)) {
        cached->busy = true;
        return cached->db;
    }
    sqlite3 *db = open_db(app);
    if (db && app->db && !cached && (cached = calloc(1, sizeof(*cached)))) {
        cached->path = strdup(app->database_path);
        if (!cached->path || pthread_setspecific(cached_db, cached)) {
            free(cached->path);
            free(cached);
            cached = NULL;
        }
    }
    if (db && cached && !cached->db && !strcmp(cached->path, app->database_path)) {
        cached->db = db;
        cached->busy = true;
    }
    return db;
}

/* Release a connection from chat_db. The thread's cached one is kept only as a fresh connection would be:
 * no open transaction and no live statements, so it never pins a WAL snapshot between requests. */
void chat_close(sqlite3 *db)
{
    if (!db) return;
    CachedDb *cached = pthread_getspecific(cached_db);
    if (cached && cached->db == db) {
        /* FTS5 keeps its own prepared statements here, reset between uses. Only a statement still
         * stepping means the caller isn't done: let it finish on a connection that closes after it. */
        bool stepping = false;
        for (sqlite3_stmt *stmt = NULL; !stepping && (stmt = sqlite3_next_stmt(db, stmt));) stepping = sqlite3_stmt_busy(stmt);
        if (!stepping) {
            if (!sqlite3_get_autocommit(db)) sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
            cached->busy = false;
            return;
        }
        cached->db = NULL;
        cached->busy = false;
    }
    sqlite3_close_v2(db);
}

static sqlite3_stmt *prepare(sqlite3 *db, const char *statement, const char *types, va_list args)
{
    sqlite3_stmt *stmt = NULL;
    if (!db)
        return NULL;
    if (sqlite3_prepare_v2(db, statement, -1, &stmt, NULL) != SQLITE_OK) {
        fprintf(stderr, "chat sqlite prepare: %s\n", sqlite3_errmsg(db));
        return NULL;
    }
    if (strlen(types) != (size_t)sqlite3_bind_parameter_count(stmt)) {
        fprintf(stderr, "chat sqlite binding mismatch: %s\n", statement);
        sqlite3_finalize(stmt);
        return NULL;
    }
    for (int i = 1; types[i - 1]; i++) {
        int rc = SQLITE_MISUSE;
        switch (types[i - 1]) {
        case 'i':
            rc = sqlite3_bind_int64(stmt, i, va_arg(args, Id));
            break;
        case 's':
            rc = sqlite3_bind_text(stmt, i, va_arg(args, const char *), -1, SQLITE_TRANSIENT);
            break;
        case 'n':
            rc = sqlite3_bind_null(stmt, i);
            break;
        case 'b': {
            const bare_str bytes = va_arg(args, bare_str);
            rc = sqlite3_bind_blob64(stmt, i, bytes.data, bytes.len, SQLITE_STATIC);
            break;
        }
        }
        if (rc != SQLITE_OK) {
            sqlite3_finalize(stmt);
            return NULL;
        }
    }
    return stmt;
}

sqlite3_stmt *sql(sqlite3 *db, const char *statement, const char *types, ...)
{
    va_list args;
    va_start(args, types);
    sqlite3_stmt *stmt = prepare(db, statement, types, args);
    va_end(args);
    return stmt;
}

bool run_sql(sqlite3 *db, const char *statement, const char *types, ...)
{
    va_list args;
    va_start(args, types);
    sqlite3_stmt *stmt = prepare(db, statement, types, args);
    va_end(args);
    if (!stmt)
        return false;
    int result = sqlite3_step(stmt);
    if (result != SQLITE_DONE && result != SQLITE_CONSTRAINT)
        fprintf(stderr, "chat sqlite write: %s\n", sqlite3_errmsg(db));
    sqlite3_finalize(stmt);
    return result == SQLITE_DONE;
}

Id number(sqlite3 *db, const char *statement, const char *types, ...)
{
    va_list args;
    va_start(args, types);
    sqlite3_stmt *stmt = prepare(db, statement, types, args);
    va_end(args);
    Id result = stmt && sqlite3_step(stmt) == SQLITE_ROW ? sqlite3_column_int64(stmt, 0) : 0;
    sqlite3_finalize(stmt);
    return result;
}

const char *col(sqlite3_stmt *stmt, int column)
{
    const unsigned char *value = sqlite3_column_text(stmt, column);
    return value ? (const char *)value : "";
}

Json *rows(sqlite3 *db, const char *statement, const char *types, ...)
{
    Json *result = json_object_new_array();
    va_list args;
    va_start(args, types);
    sqlite3_stmt *stmt = prepare(db, statement, types, args);
    va_end(args);
    while (stmt && sqlite3_step(stmt) == SQLITE_ROW) {
        Json *row = json_object_new_object();
        for (int i = 0; i < sqlite3_column_count(stmt); i++) {
            const char *key = sqlite3_column_name(stmt, i);
            switch (sqlite3_column_type(stmt, i)) {
            case SQLITE_INTEGER:
                add_int(row, key, sqlite3_column_int64(stmt, i));
                break;
            case SQLITE_FLOAT:
                add(row, key, json_object_new_double(sqlite3_column_double(stmt, i)));
                break;
            case SQLITE_TEXT:
                add_text(row, key, col(stmt, i));
                break;
            default:
                add(row, key, NULL);
            }
        }
        json_object_array_add(result, row);
    }
    sqlite3_finalize(stmt);
    return result;
}

void add(Json *j, const char *key, Json *v) { json_object_object_add(j, key, v); }
void add_text(Json *j, const char *key, const char *v) { add(j, key, json_object_new_string(v ? v : "")); }
void add_int(Json *j, const char *key, Id v) { add(j, key, json_object_new_int64(v)); }
Json *item(Json *j, const char *key)
{
    Json *v = NULL;
    json_object_object_get_ex(j, key, &v);
    return v;
}
const char *str(Json *j, const char *key)
{
    Json *v = item(j, key);
    if (!json_object_is_type(v, json_type_string))
        return "";
    const char *value = json_object_get_string(v);
    return strlen(value) == (size_t)json_object_get_string_len(v) ? value : "";
}
Id val(Json *j, const char *key)
{
    return json_object_is_type(item(j, key), json_type_int) ? json_object_get_int64(item(j, key)) : 0;
}
bool flag(Json *j, const char *key) { return json_object_get_boolean(item(j, key)); }

static bool valid_utf8(bare_str text)
{
    const unsigned char *cursor = (const unsigned char *)text.data;
    const unsigned char *end = cursor + text.len;
    while (cursor < end) {
        unsigned lead = *cursor++;
        if (lead < 0x80) continue;
        if (lead < 0xc2 || lead > 0xf4) return false;
        size_t remaining = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        if ((size_t)(end - cursor) < remaining) return false;
        unsigned low = lead == 0xe0 ? 0xa0 : lead == 0xf0 ? 0x90 : 0x80;
        unsigned high = lead == 0xed ? 0x9f : lead == 0xf4 ? 0x8f : 0xbf;
        if (*cursor < low || *cursor > high) return false;
        for (size_t i = 1; i < remaining; ++i)
            if (cursor[i] < 0x80 || cursor[i] > 0xbf) return false;
        cursor += remaining;
    }
    return true;
}

Json *read_json(bare_str b)
{
    if (!b.data || !b.len || b.len > 64 * 1024 * 1024 || !valid_utf8(b))
        return NULL;
    json_tokener *parser = json_tokener_new_ex(32);
    if (!parser) return NULL;
    // Validate Unicode scalar values before parsing because json-c accepts some invalid encodings.
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT);
    Json *v = json_tokener_parse_ex(parser, b.data, (int)b.len);
    if (json_tokener_get_error(parser) != json_tokener_success) {
        json_object_put(v);
        v = NULL;
    }
    json_tokener_free(parser);
    return v;
}

char *request_string(bare_request *r, bare_str raw)
{
    if (!raw.data || memchr(raw.data, 0, raw.len))
        return "";
    char *s = bare_request_alloc(r, raw.len + 1);
    if (!s)
        return "";
    memcpy(s, raw.data, raw.len);
    s[raw.len] = 0;
    return s;
}

const char *param(bare_request *r, const char *name) { return request_string(r, bare_request_param(r, name)); }

static int hex(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

const char *query(bare_request *r, const char *name)
{
    bare_str input = bare_request_query(r);
    if (!input.len)
        return "";
    const char *end = input.data + input.len;
    size_t key = strlen(name);
    for (const char *p = input.data; p < end;) {
        const char *next = memchr(p, '&', (size_t)(end - p));
        if (!next)
            next = end;
        if ((size_t)(next - p) > key && p[key] == '=' && !memcmp(p, name, key)) {
            p += key + 1;
            char *text = bare_request_alloc(r, (size_t)(next - p) + 1);
            if (!text)
                return "";
            size_t out = 0;
            while (p < next) {
                char c = *p++;
                if (c == '+')
                    c = ' ';
                else if (c == '%') {
                    if (next - p < 2 || hex(p[0]) < 0 || hex(p[1]) < 0)
                        return "";
                    c = (char)(hex(p[0]) * 16 + hex(p[1]));
                    p += 2;
                    if (!c)
                        return "";
                }
                text[out++] = c;
            }
            text[out] = 0;
            return text;
        }
        p = next < end ? next + 1 : end;
    }
    return "";
}

Id integer(const char *s)
{
    if (!*s || strspn(s, "0123456789") != strlen(s) || strlen(s) > 18)
        return 0;
    return strtoll(s, NULL, 10);
}

bool matching(bare_str text, const char *s)
{
    return text.len == strlen(s) && (!text.len || !memcmp(text.data, s, text.len));
}

static void to_hex(const unsigned char *bytes, size_t len, char *output)
{
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        output[i * 2] = digits[bytes[i] >> 4];
        output[i * 2 + 1] = digits[bytes[i] & 15];
    }
    output[len * 2] = 0;
}

bool random_hex(char *out, size_t count)
{
    unsigned char bytes[32];
    if (!count || count > sizeof(bytes) || RAND_bytes(bytes, (int)count) != 1)
        return false;
    to_hex(bytes, count, out);
    return true;
}

void sha(const char *s, char *out)
{
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256((const unsigned char *)s, strlen(s), digest);
    to_hex(digest, sizeof(digest), out);
}

bool name_ok(const char *s, size_t max)
{
    size_t len = strlen(s);
    return len && len <= max && strspn(s, " \t\r\n") != len && !strpbrk(s, "\r\n");
}
bool slug_ok(const char *s)
{
    size_t len = strlen(s);
    return len && len <= 80 && isalnum((unsigned char)*s) &&
           strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789-_") == len;
}

void buf(Buffer *b, const char *fmt, ...)
{
    if (b->failed)
        return;
    va_list args, copy;
    va_start(args, fmt);
    va_copy(copy, args);
    int amount = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (amount < 0 || b->len + (size_t)amount > 32 * 1024 * 1024) {
        b->failed = true;
        va_end(args);
        return;
    }
    size_t need = b->len + (size_t)amount + 1;
    if (need > b->cap) {
        size_t cap = need * 2 + 256;
        char *mem = realloc(b->data, cap);
        if (!mem) {
            b->failed = true;
            va_end(args);
            return;
        }
        b->data = mem;
        b->cap = cap;
    }
    vsnprintf(b->data + b->len, b->cap - b->len, fmt, args);
    va_end(args);
    b->len += (size_t)amount;
}

void escape(Buffer *b, const char *s)
{
    const char *p = s;
    while (*p) {
        const char *mark = p + strcspn(p, "&<>\"'");
        if (mark > p)
            buf(b, "%.*s", (int)(mark - p), p);
        p = mark;
        if (!*p)
            break;
        switch (*p++) {
        case '&':
            buf(b, "&amp;");
            break;
        case '<':
            buf(b, "&lt;");
            break;
        case '>':
            buf(b, "&gt;");
            break;
        case '"':
            buf(b, "&quot;");
            break;
        default:
            buf(b, "&#39;");
            break;
        }
    }
}

void clear(Buffer *b)
{
    free(b->data);
    *b = (Buffer){0};
}

bare_response *html(bare_request *r, Buffer *b, int status)
{
    bare_response *response =
        b->failed ? bare_error(r, BARE_INTERNAL)
                  : bare_reply(r, status, "text/html; charset=utf-8", (bare_str){b->data, b->len});
    clear(b);
    return response;
}

bare_response *reply(bare_request *r, Json *j, int status)
{
    const char *result = json_object_to_json_string_ext(j, JSON_C_TO_STRING_PLAIN);
    bare_response *response =
        bare_reply(r, status, "application/json; charset=utf-8", (bare_str){result, strlen(result)});
    json_object_put(j);
    return response;
}
bare_response *problem(bare_request *r, int status, const char *message)
{
#ifdef APP_HTML
    if (document_requested(r)) return view_error_page(r, status);
#endif
    Json *j = json_object_new_object();
    add_text(j, "error", message);
    return reply(r, j, status);
}
bare_response *ok(bare_request *r)
{
    Json *j = json_object_new_object();
    add(j, "ok", json_object_new_boolean(true));
    return reply(r, j, 200);
}

bool channel_access(sqlite3 *db, Id channel, Id user, Id *workspace, const char **role)
{
    sqlite3_stmt *stmt =
        sql(db,
            "SELECT c.workspace_id,m.role FROM channels c JOIN members m ON m.workspace_id=c.workspace_id "
            "AND m.user_id=? LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=m.user_id "
            "WHERE c.id=? AND (cm.user_id IS NOT NULL OR (c.kind='public' AND m.role<>'guest') OR "
            "(c.kind='private' AND c.members_only=0 AND m.role IN ('owner','admin')))",
            "ii", user, channel);
    bool allowed = stmt && sqlite3_step(stmt) == SQLITE_ROW;
    if (allowed) {
        if (workspace)
            *workspace = sqlite3_column_int64(stmt, 0);
        if (role) {
            const char *r = col(stmt, 1);
            *role = !strcmp(r, "owner")   ? "owner"
                    : !strcmp(r, "admin") ? "admin"
                    : !strcmp(r, "guest") ? "guest"
                                          : "member";
        }
    }
    sqlite3_finalize(stmt);
    return allowed;
}

bool channel_joined(sqlite3 *db, Id channel, Id user)
{
    return number(db,"SELECT 1 FROM channel_members WHERE channel_id=? AND user_id=?","ii",channel,user)>0;
}

void workspace_url_key(sqlite3 *db, Id id, char out[11])
{
    sqlite3_stmt *stmt = sql(db, "SELECT url_key FROM workspaces WHERE id=?", "i", id);
    if (stmt && sqlite3_step(stmt) == SQLITE_ROW) snprintf(out, 11, "%s", col(stmt, 0));
    sqlite3_finalize(stmt);
}

/* Resolves the actor's role in the request's channel or workspace on c->db. */
static bool context_check(Context *c)
{
    if (c->channel) {
        Id scope;
        if (!channel_access(c->db, c->channel, c->actor->id, &scope, &c->role) ||
            (c->workspace && scope != c->workspace))
            return false;
        c->workspace = scope;
    } else if (c->workspace) {
        c->role = NULL;
        sqlite3_stmt *stmt = sql(c->db, "SELECT m.role,w.url_key FROM members m JOIN workspaces w ON w.id=m.workspace_id "
                                 "WHERE m.workspace_id=? AND m.user_id=?", "ii",
                                 c->workspace, c->actor->id);
        if (stmt && sqlite3_step(stmt) == SQLITE_ROW) {
            const char *role = col(stmt, 0);
            snprintf(c->workspace_key, sizeof(c->workspace_key), "%s", col(stmt, 1));
            c->role = !strcmp(role, "owner")   ? "owner"
                      : !strcmp(role, "admin") ? "admin"
                      : !strcmp(role, "guest") ? "guest"
                                               : "member";
        }
        sqlite3_finalize(stmt);
        if (!c->role)
            return false;
    }
    return true;
}

bool context_open(Context *c, bare_request *r, bool write)
{
    *c = (Context){.req = r, .actor = bare_request_actor(r)};
    if (!c->actor || !(c->db = chat_db(bare_request_app_context(r))))
        return false;
    bare_str workspace_id = bare_request_param(r, "workspace"), channel_id = bare_request_param(r, "channel");
    c->workspace = integer(request_string(r, workspace_id));
    c->channel = integer(request_string(r, channel_id));
    if ((workspace_id.data && !c->workspace) || (channel_id.data && !c->channel) ||
        (write && !run_sql(c->db, "BEGIN IMMEDIATE", "")) || !context_check(c)) {
        chat_close(c->db);
        c->db = NULL;
        return false;
    }
    return true;
}

/* Upgrade a read context opened earlier: access may have changed since, so check it again under the lock. */
bool context_write(Context *c)
{
    return run_sql(c->db, "BEGIN IMMEDIATE", "") && context_check(c);
}

Id preference_workspace(const Context *c)
{
    return c->workspace ? c->workspace :
        number(c->db,"SELECT workspace_id FROM members WHERE user_id=? ORDER BY workspace_id LIMIT 1","i",c->actor->id);
}

bool admin(const Context *c) { return c->role && (!strcmp(c->role, "owner") || !strcmp(c->role, "admin")); }
bool channel_manage(const Context *c)
{
    return admin(c) || number(c->db, "SELECT manager FROM channel_members WHERE channel_id=? AND user_id=?",
                              "ii", c->channel, c->actor->id);
}
void audit(sqlite3 *db, Id ws, Id actor, const char *event, const char *detail)
{
    run_sql(db, "INSERT INTO audit(workspace_id,actor,action,detail) VALUES(?,nullif(?,0),?,?)", "iiss", ws,
            actor, event, detail);
}
/* Runs outside any transaction: each chunk is its own short write, since FTS delete triggers fire per row. */
void retention(sqlite3 *db, Id ws)
{
    Id days = number(db, "SELECT retention FROM workspaces WHERE id=?", "i", ws), total = 0, deleted = 1000;
    if (days <= 0)
        return;
    Id cutoff = (Id)time(NULL) - days * 86400;
    while (deleted == 1000 && run_sql(db, "BEGIN IMMEDIATE", "")) {
        deleted = run_sql(db, "DELETE FROM messages WHERE id IN(SELECT m.id FROM channels c JOIN messages m "
                              "ON m.channel_id=c.id WHERE c.workspace_id=? AND m.created<? LIMIT 1000)",
                          "ii", ws, cutoff) ? sqlite3_changes(db) : -1;
        if (deleted < 0 || !run_sql(db, "COMMIT", "")) {
            run_sql(db, "ROLLBACK", "");
            break;
        }
        total += deleted;
    }
    if (!total)
        return;
    char detail[80];
    snprintf(detail, sizeof(detail), "%lld expired messages", total);
    audit(db, ws, 0, "retention.applied", detail);
}

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

int temporary_file(const app_state *app)
{
    const char *dir=app->spool_directory ? app->spool_directory : "uploads";
    int parent=open(dir,O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if (parent<0) return -1;
    int anonymous=openat(parent,".",O_TMPFILE|O_RDWR|O_CLOEXEC,0600);
    close(parent);
    if (anonymous>=0 || app->s3_only) return anonymous;
    char *path = NULL;
    if (asprintf(&path, "%s/chat.XXXXXX", dir) < 0)
        return -1;
    int fd = mkostemp(path, O_CLOEXEC);
    if (fd >= 0 && unlink(path)) {
        close(fd);
        fd = -1;
    }
    free(path);
    return fd;
}

bool write_bytes(int fd, const char *bytes, size_t len)
{
    while (len) {
        ssize_t count = write(fd, bytes, len);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            return false;
        bytes += count;
        len -= (size_t)count;
    }
    return true;
}

size_t upload_limit(const app_state *app)
{
    return app->upload_max ? app->upload_max : DEFAULT_UPLOAD_BYTES;
}
