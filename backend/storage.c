#include "chat.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

#define TMPFS_MAGIC 0x01021994

static const char *value(const char *name)
{
    const char *text = getenv(name);
    return text && *text ? text : NULL;
}

bool storage_check(const app_state *app)
{
    if (app->s3_only && (!value("CHAT_S3_ENDPOINT") || value("CHAT_BLOB_DIR"))) {
        fputs("SSC_S3_ONLY requires an S3 endpoint and SSC_BLOB_DIR to be unset.\n",stderr);
        return false;
    }
    const char *dir=app->spool_directory;
    if (mkdir(dir,0700) && errno!=EEXIST) {
        perror("Create private transfer directory");
        return false;
    }
    int fd=open(dir,O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    struct stat access;
    struct statfs fs;
    bool valid=fd>=0 && !fstat(fd,&access) && access.st_uid==geteuid() && !(access.st_mode&0077) &&
        (!app->s3_only || (!fstatfs(fd,&fs) && fs.f_type==TMPFS_MAGIC));
    if (valid && app->s3_only) {
        int probe=openat(fd,".",O_TMPFILE|O_RDWR|O_CLOEXEC,0600);
        valid=probe>=0;
        if (probe>=0) close(probe);
    }
    if (fd>=0) close(fd);
    if (!valid)
        fputs(app->s3_only ? "SSC_S3_ONLY requires a private tmpfs transfer directory with anonymous file support.\n"
                           : "The transfer directory must be private and owned by the service user.\n",stderr);
    return valid;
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

/* Attachments from before object storage live in files.data, up to 32 MiB. bare caps SQL values at 4 MiB, so
 * they are copied with SQLite's incremental blob API instead of read as a column. */
static bool legacy_copy(sqlite3 *db, Id file, int fd, size_t size)
{
    sqlite3_blob *blob = NULL;
    bool copied = sqlite3_blob_open(db, "main", "files", "data", file, 0, &blob) == SQLITE_OK &&
                  (size_t)sqlite3_blob_bytes(blob) == size;
    char chunk[65536];
    for (size_t at = 0; copied && at < size; at += sizeof(chunk)) {
        int n = size - at < sizeof(chunk) ? (int)(size - at) : (int)sizeof(chunk);
        copied = sqlite3_blob_read(blob, chunk, n, (int)at) == SQLITE_OK && write_bytes(fd, chunk, (size_t)n);
    }
    sqlite3_blob_close(blob);
    return copied;
}

int storage_read(const app_state *app, bare_request *r, const char *key, Id backend,
                 size_t size, sqlite3 *db, Id file)
{
    int fd = -1;
    bare_str object = {key, strlen(key)};
    bool loaded;
    if (backend == 1) {
        loaded = app->local_blobs && bare_local_blob_open(app->local_blobs, object, &fd) == BARE_OK;
    } else {
        if (app->s3_only && backend!=2) return -1;
        fd = temporary_file(app);
        loaded = fd >= 0 && (backend == 2
            ? bare_blob_get(&app->s3, r, object, write_blob, &fd) == BARE_OK
            : legacy_copy(db, file, fd, size));
    }
    struct stat info;
    if (loaded && !fstat(fd, &info) && info.st_size == (off_t)size)
        return fd;
    if (fd >= 0)
        close(fd);
    return -1;
}

/* The caller must check the current actor and image metadata before revalidation. */
bare_response *storage_image_reply(bare_request *r, const char *key, Id backend, size_t size,
                                   const char *mime, const char *unavailable)
{
    const app_state *app=bare_request_app_context(r);
    char digest[65], etag[67];
    sha(key,digest);
    snprintf(etag,sizeof(etag),"\"%s\"",digest);
    if (backend==1) {
        int fd=storage_read(app,r,key,backend,size,NULL,0);
        return fd<0 ? problem(r,503,unavailable) : bare_file_reply(r,fd,&(bare_file_options){
            .content_type=mime,.etag=etag,.private_revalidate=true
        });
    }
    if (backend!=2) return problem(r,503,unavailable);
    bare_response *response=bare_blob_reply(r,&app->s3,(bare_str){key,strlen(key)},&(bare_blob_reply_options){
        .size=size,.content_type=mime,.etag=etag,.max_window=size,.private_revalidate=true
    });
    int status=bare_response_status(response);
    return status==404 || status>=500 ? problem(r,503,unavailable) : response;
}

bare_response *workspace_icon_upload(bare_request *r)
{
    const app_state *app=bare_request_app_context(r);
    size_t size=bare_upload_size(r);
    if (!size || size>1024*1024 || size>upload_limit(app))
        return problem(r,413,"Choose an image up to 1 MiB and within the server upload limit.");
    const char *mime=upload_image_type(r);
    if (!mime) return problem(r,422,"Choose a PNG, JPEG or WebP image.");
    Context c;
    if (!context_open(&c,r,false)) return problem(r,403,"Workspace access is required.");
    char key[65];
    /* The cleanup entry commits before the upload, so an abandoned object is still collected. */
    bool allowed=admin(&c), staged=allowed && context_write(&c) && admin(&c) &&
        storage_stage(c.db,app->storage,key) && context_commit(&c);
    context_close(&c);
    if (!allowed) return problem(r,403,"A workspace admin is required.");
    if (!staged || !storage_publish(r,NULL,key)) return problem(r,503,"Workspace image storage is temporarily unavailable.");
    if (!context_open(&c,r,true)) return problem(r,403,"Workspace access is required.");
    allowed=admin(&c);
    bool saved=allowed && run_sql(c.db,"UPDATE workspaces SET icon_key=?,icon_storage=?,icon_mime=?,icon_bytes=?,"
        "icon_version=max(icon_version+1,unixepoch()) WHERE id=?","sisii",key,(Id)app->storage,mime,(Id)size,c.workspace) &&
        run_sql(c.db,"DELETE FROM blob_gc WHERE object_key=?","s",key);
    if (saved) audit(c.db,c.workspace,c.actor->id,"workspace.icon-uploaded","");
    saved=saved && context_commit(&c);
    context_close(&c);
    if (!allowed) return problem(r,403,"A workspace admin is required.");
    return saved ? ok(r) : problem(r,503,"The workspace image could not be saved.");
}

bare_response *workspace_icon_read(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,false)) return problem(r,403,"Workspace access is required.");
    sqlite3_stmt *s=sql(c.db,"SELECT icon_key,icon_storage,icon_mime,icon_bytes FROM workspaces "
        "WHERE id=? AND icon_key<>''","i",c.workspace);
    char key[65]="", mime[16]="";
    Id backend=0;
    size_t size=0;
    if (s && sqlite3_step(s)==SQLITE_ROW) {
        snprintf(key,sizeof(key),"%s",col(s,0));
        snprintf(mime,sizeof(mime),"%s",col(s,2));
        backend=sqlite3_column_int64(s,1);
        size=(size_t)sqlite3_column_int64(s,3);
    }
    sqlite3_finalize(s);
    context_close(&c);
    if (!*key) return problem(r,404,"Workspace image unavailable.");
    return storage_image_reply(r,key,backend,size,mime,"Workspace image storage is temporarily unavailable.");
}

/* Removes objects with no transaction open, then records each outcome in a short write. */
void storage_collect(const app_state *app)
{
    bare_tx *tx;
    sqlite3 *db = db_begin(app, false, &tx);
    if (!db) return;
    Json *due = rows(db,"SELECT object_key,storage FROM blob_gc WHERE ready<=unixepoch() AND (storage=2 OR ?) "
        "ORDER BY ready LIMIT 3","i",(Id)(app->local_blobs!=NULL));
    db_end(tx, false);
    for (size_t i = 0; i < json_object_array_length(due); ++i) {
        Json *entry = json_object_array_get_idx(due, i);
        const char *key = str(entry, "object_key");
        const bare_blob_driver *store = driver(app, val(entry, "storage"));
        bare_status result = bare_blob_remove(store, NULL, (bare_str){key, strlen(key)});
        if (!(db = db_begin(app, true, &tx))) break;
        if (result == BARE_OK || result == BARE_NOT_FOUND)
            run_sql(db, "DELETE FROM blob_gc WHERE object_key=?", "s", key);
        else
            run_sql(db, "UPDATE blob_gc SET ready=unixepoch()+60 WHERE object_key=?", "s", key);
        db_end(tx, true);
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

/* Each object is read, staged, uploaded and switched in its own steps; no transaction is open during uploads. */
static bare_status migrate_objects(app_state *app, const char *select, const char *update, Id *migrated)
{
    Id cursor=0;
    for (;;) {
        bare_tx *tx;
        sqlite3 *db=db_begin(app,true,&tx);
        if (!db) return BARE_IO;
        sqlite3_stmt *stmt=sql(db,select,"i",cursor);
        int step=stmt ? sqlite3_step(stmt) : SQLITE_ERROR;
        if (step!=SQLITE_ROW) {
            sqlite3_finalize(stmt);
            db_end(tx,false);
            return step==SQLITE_DONE ? BARE_OK : BARE_IO;
        }
        cursor=sqlite3_column_int64(stmt,0);
        Id backend=sqlite3_column_int64(stmt,2);
        size_t size=(size_t)sqlite3_column_int64(stmt,3);
        char old_key[65], key[65];
        snprintf(old_key,sizeof(old_key),"%s",col(stmt,1));
        sqlite3_finalize(stmt);
        int fd=storage_read(app,NULL,old_key,backend,size,db,cursor);
        bool staged=fd>=0 && storage_stage(db,2,key);
        if (!db_end(tx,staged) || lseek(fd,0,SEEK_SET)<0 ||
            bare_blob_put(&app->s3,NULL,(bare_str){key,strlen(key)},size,from_file,&fd)!=BARE_OK) {
            if (fd>=0) close(fd);
            return BARE_IO;
        }
        close(fd);
        if (!(db=db_begin(app,true,&tx))) return BARE_IO;
        bool saved=run_sql(db,update,"siis",key,cursor,backend,old_key);
        bool changed=saved && sqlite3_changes(db)==1;
        saved=saved && (!changed || run_sql(db,"DELETE FROM blob_gc WHERE object_key=?","s",key));
        if (!db_end(tx,saved)) return BARE_IO;
        *migrated+=changed;
    }
}

bare_status storage_migrate(app_state *app)
{
    if (app->storage!=2) return BARE_INVALID;
    Id attachments=0, avatars=0, workspace_avatars=0, icons=0;
    bare_status result=migrate_objects(app,
        "SELECT id,object_key,storage,size,NULL FROM files WHERE storage<>2 AND id>? ORDER BY id LIMIT 1",
        "UPDATE files SET data=X'',object_key=?,storage=2 WHERE id=? AND storage=? AND coalesce(object_key,'') IS ?",
        &attachments);
    if (result==BARE_OK) result=migrate_objects(app,
        "SELECT rowid,avatar_key,avatar_storage,avatar_bytes,NULL FROM workspace_profiles "
        "WHERE avatar_storage=1 AND avatar_key<>'' AND rowid>? ORDER BY rowid LIMIT 1",
        "UPDATE workspace_profiles SET avatar_key=?,avatar_storage=2 WHERE rowid=? AND avatar_storage=? AND avatar_key IS ?",
        &workspace_avatars);
    if (result==BARE_OK) result=migrate_objects(app,
        "SELECT id,avatar_key,avatar_storage,avatar_bytes,NULL FROM users "
        "WHERE avatar_storage=1 AND avatar_key<>'' AND id>? ORDER BY id LIMIT 1",
        "UPDATE users SET avatar_key=?,avatar_storage=2 WHERE id=? AND avatar_storage=? AND avatar_key IS ?",
        &avatars);
    if (result==BARE_OK) result=migrate_objects(app,
        "SELECT id,icon_key,icon_storage,icon_bytes,NULL FROM workspaces "
        "WHERE icon_storage=1 AND icon_key<>'' AND id>? ORDER BY id LIMIT 1",
        "UPDATE workspaces SET icon_key=?,icon_storage=2 WHERE id=? AND icon_storage=? AND icon_key IS ?",
        &icons);
    printf("Migrated %lld attachment(s) to S3.\n",attachments);
    printf("Migrated %lld avatar(s) to S3.\n",avatars);
    printf("Migrated %lld workspace avatar(s) to S3.\n",workspace_avatars);
    printf("Migrated %lld workspace icon(s) to S3.\n",icons);
    return result;
}
