#include "chat.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *value(const char *name)
{
    const char *text = getenv(name);
    return text && *text ? text : NULL;
}

bool storage_open(app_state *app)
{
    if (bare_curl_init() != BARE_OK)
        return false;
    const char *endpoint = value("CHAT_S3_ENDPOINT"), *local = value("CHAT_BLOB_DIR");
    if (local && ((mkdir(local, 0700) && errno != EEXIST) ||
                  bare_local_blobs_open(local, MAX_UPLOAD_BYTES, &app->local_blobs) != BARE_OK))
        goto bad;
    if (app->local_blobs)
        app->local = bare_local_blobs_interface(app->local_blobs);
    if (endpoint) {
        const char *region = value("CHAT_S3_REGION");
        app->s3_options = (bare_s3_options){
            .connection = {.endpoint = endpoint, .username = value("CHAT_S3_ACCESS_KEY"),
                           .password = value("CHAT_S3_SECRET_KEY"), .ca_file = value("CHAT_S3_CA_FILE"),
                           .timeout_ms = 15000},
            .region = region ? region : "us-east-1",
            .max_bytes = MAX_UPLOAD_BYTES,
        };
        if (endpoint[strlen(endpoint) - 1] == '/' || bare_curl_s3(&app->s3_options, &app->s3) != BARE_OK)
            goto bad;
        app->storage = 2;
    } else if (app->local_blobs) {
        app->storage = 1;
    } else {
        goto bad;
    }
    return true;
bad:
    fputs("Configure an HTTPS S3 bucket and credentials using CHAT_S3_* or set CHAT_BLOB_DIR for local storage.\n",
          stderr);
    storage_close(app);
    return false;
}

void storage_close(app_state *app)
{
    if (app->local_blobs)
        bare_local_blobs_close(app->local_blobs);
    bare_curl_cleanup();
}

static const bare_blob_driver *driver(const app_state *app, Id backend)
{
    return backend == 2 ? &app->s3 : &app->local;
}

bool storage_stage(sqlite3 *db, Id backend, char key[65])
{
    return random_hex(key, 32) &&
           run_sql(db, "INSERT INTO blob_gc(object_key,storage,ready) VALUES(?,?,unixepoch()+600)",
                   "si", key, backend);
}

bool storage_publish(bare_request *r, const bare_part *part, const char *key)
{
    const app_state *app = bare_request_app_context(r);
    const bare_blob_driver *store = driver(app, app->storage);
    bare_str object = {key, strlen(key)};
    bare_status result = part ? bare_part_to_blob(part, store, object) : bare_upload_to_blob(r, store, object);
    return result == BARE_OK;
}

static bare_status write_blob(void *context, bare_str bytes)
{
    return write_bytes(*(int *)context, bytes.data, bytes.len) ? BARE_OK : BARE_IO;
}

int storage_read(const app_state *app, bare_request *r, const char *key, Id backend,
                 size_t size, const void *legacy)
{
    int fd = -1;
    bare_str object = {key, strlen(key)};
    bool loaded;
    if (backend == 1) {
        loaded = app->local_blobs && bare_local_blob_open(app->local_blobs, object, &fd) == BARE_OK;
    } else {
        fd = temporary_file();
        loaded = fd >= 0 && (backend == 2
            ? bare_blob_get(&app->s3, r, object, write_blob, &fd) == BARE_OK
            : write_bytes(fd, legacy, size));
    }
    struct stat info;
    if (loaded && !fstat(fd, &info) && info.st_size == (off_t)size)
        return fd;
    if (fd >= 0)
        close(fd);
    return -1;
}

void storage_collect(const app_state *app, sqlite3 *db)
{
    Json *due = rows(db, "SELECT object_key,storage FROM blob_gc WHERE ready<=unixepoch() ORDER BY ready LIMIT 3", "");
    for (size_t i = 0; i < json_object_array_length(due); ++i) {
        Json *entry = json_object_array_get_idx(due, i);
        const char *key = str(entry, "object_key");
        const bare_blob_driver *store = driver(app, val(entry, "storage"));
        bare_status result = bare_blob_remove(store, NULL, (bare_str){key, strlen(key)});
        if (result == BARE_OK || result == BARE_NOT_FOUND)
            run_sql(db, "DELETE FROM blob_gc WHERE object_key=?", "s", key);
        else
            run_sql(db, "UPDATE blob_gc SET ready=unixepoch()+60 WHERE object_key=?", "s", key);
    }
    json_object_put(due);
}

static bare_status from_file(void *context, char *bytes, size_t capacity, size_t *length)
{
    ssize_t n;
    do {
        n = read(*(int *)context, bytes, capacity);
    } while (n < 0 && errno == EINTR);
    if (n < 0)
        return BARE_IO;
    *length = (size_t)n;
    return BARE_OK;
}

static bare_status migrate_objects(app_state *app, sqlite3 *db, bool avatars, Id *migrated)
{
    Id cursor=0;
    const char *select=avatars
        ? "SELECT id,avatar_key,avatar_storage,avatar_bytes,NULL FROM users "
          "WHERE avatar_storage=1 AND avatar_key<>'' AND id>? ORDER BY id LIMIT 1"
        : "SELECT id,object_key,storage,size,data FROM files WHERE storage<>2 AND id>? ORDER BY id LIMIT 1";
    const char *update=avatars
        ? "UPDATE users SET avatar_key=?,avatar_storage=2 WHERE id=? AND avatar_storage=? AND avatar_key IS ?"
        : "UPDATE files SET data=X'',object_key=?,storage=2 WHERE id=? AND storage=? AND coalesce(object_key,'') IS ?";
    for (;;) {
        sqlite3_stmt *stmt=sql(db,select,"i",cursor);
        int step=stmt ? sqlite3_step(stmt) : SQLITE_ERROR;
        if (step!=SQLITE_ROW) {
            sqlite3_finalize(stmt);
            return step==SQLITE_DONE ? BARE_OK : BARE_IO;
        }
        cursor=sqlite3_column_int64(stmt,0);
        Id backend=sqlite3_column_int64(stmt,2);
        size_t size=(size_t)sqlite3_column_int64(stmt,3);
        char old_key[65], key[65];
        snprintf(old_key,sizeof(old_key),"%s",col(stmt,1));
        int fd=storage_read(app,NULL,old_key,backend,size,sqlite3_column_blob(stmt,4));
        sqlite3_finalize(stmt);
        if (fd<0 || lseek(fd,0,SEEK_SET)<0 || !storage_stage(db,2,key) ||
            bare_blob_put(&app->s3,NULL,(bare_str){key,strlen(key)},size,from_file,&fd)!=BARE_OK) {
            if (fd>=0) close(fd);
            return BARE_IO;
        }
        close(fd);
        bool saved=run_sql(db,"BEGIN IMMEDIATE","") && run_sql(db,update,"siis",key,cursor,backend,old_key);
        bool changed=saved && sqlite3_changes(db)==1;
        saved=saved && (!changed || run_sql(db,"DELETE FROM blob_gc WHERE object_key=?","s",key)) &&
            run_sql(db,"COMMIT","");
        if (!saved) return BARE_IO;
        *migrated+=changed;
    }
}

bare_status storage_migrate(app_state *app)
{
    if (app->storage!=2) return BARE_INVALID;
    sqlite3 *db=chat_db(app);
    if (!db) return BARE_IO;
    Id attachments=0, avatars=0;
    bare_status result=migrate_objects(app,db,false,&attachments);
    if (result==BARE_OK) result=migrate_objects(app,db,true,&avatars);
    sqlite3_close(db);
    printf("Migrated %lld attachment(s) to S3.\n",attachments);
    printf("Migrated %lld avatar(s) to S3.\n",avatars);
    return result;
}
