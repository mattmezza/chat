#include "chat.h"
#include "embedded.h"
#include "bare_contract.h"
#include "bare_drivers.h"
#include "bare_image.h"
#include "bare_websocket.h"

#include <openssl/crypto.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <unistd.h>

/* Keep the existing operator and integration environment compatible.
 * Explicit SSC_ settings take precedence over their CHAT_ equivalents. */
static bool import_settings(void)
{
    extern char **environ;
    for (size_t i=0; environ[i]; i++) {
        const char *setting=environ[i], *equals=strchr(setting,'=');
        if (!equals || strncmp(setting,"SSC_",4)) continue;
        char key[128];
        size_t length=(size_t)(equals-setting)-4;
        if (length+6>sizeof(key)) continue;
        snprintf(key,sizeof(key),"CHAT_%.*s",(int)length,setting+4);
        if (setenv(key,equals+1,1)) return false;
    }
    return true;
}

static const char *setting(const char *name, const char *fallback)
{
    const char *value = getenv(name);
    return value && *value ? value : fallback;
}

static int print_schema(const bare_app *app, int argc, char **argv)
{
    size_t length = 0;
    char *document = NULL;
    if (argc == 2 && !strcmp(argv[1], "openapi")) document = bare_openapi(app, APP_STARTER, &length);
    if (argc == 6 && !strcmp(argv[1], "explain") && !strcmp(argv[2], "route") && !strcmp(argv[5], "--json")) {
        for (bare_method method = BARE_GET; method <= BARE_OPTIONS; ++method) {
            if (!strcmp(argv[3], bare_method_name(method))) {
                document = bare_explain_route(app, method, argv[4], &length);
                break;
            }
        }
    }
    if (!document) {
        fputs("Route or document unavailable. Use the declared route pattern.\n", stderr);
        return 1;
    }
    puts(document);
    free(document);
    return 0;
}

static const char *bool_json_text(bool value)
{
    return value ? "true" : "false";
}

static void print_version(void)
{
    printf("{\"product\":\"Super Simple Chat\",\"supersimplechat\":\"%s\",\"chat\":\"%s\",\"bare\":\"%s\",\"starter\":\"%s\",\"libevent\":\"%s\",\"sqlite\":\"%s\","
           "\"yyjson\":\"%s\",\"openssl\":\"%s\",\"wslay\":\"%s\","
           "\"tls\":%s,\"network\":%s,\"images\":%s,\"test_provider\":false,",
           CHAT_VERSION, CHAT_VERSION, BARE_VERSION, APP_STARTER, bare_http_version(), bare_db_version(),
           bare_json_version(), OpenSSL_version(OPENSSL_VERSION), bare_websocket_version(),
           bool_json_text(bare_http_tls_enabled()), bool_json_text(bare_curl_version() != NULL),
           bool_json_text(bare_png_version() != NULL));
#ifdef APP_HTML
    printf("\"html\":true,\"tailwind\":\"4.1.18\",\"svelte\":\"%s\",", CHAT_SVELTE_VERSION);
#else
    printf("\"html\":false,");
#endif
#ifdef BARE_DEV
    puts("\"dev_reload\":true}");
#else
    puts("\"dev_reload\":false}");
#endif
}

static bare_status serve(const bare_app *app, const bare_server_options *options)
{
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGTERM);
    sigaddset(&signals, SIGINT);
    if (pthread_sigmask(SIG_BLOCK, &signals, NULL)) return BARE_IO;

    bare_server *server;
    if (!live_start(app->context)) fputs("Live updates unavailable. Clients can use HTTP fallback.\n",stderr);
    bare_status status = bare_server_start(app, options, &server);
    if (status != BARE_OK) {
        live_stop(app->context);
        return status;
    }
    live_serve(app->context, server);
    bool drill=!strcmp(setting("CHAT_RESTORE_DRILL","0"),"1");
    if (drill) fputs("Restore drill mode is active. Background work is paused.\n",stderr);
    const app_state *state=app->context;
    bare_worker_task tasks[6] = {
        {"schedule", 2000, chat_schedule}, {"storage-gc", 2000, chat_storage_gc}, {"cleanup", 30000, chat_cleanup},
    };
    size_t task_count=3;
    if (state->call_control) tasks[task_count++]=(bare_worker_task){"meetings", 2000, meeting_task};
    if (strcmp(setting("CHAT_LINK_FETCH","1"),"0")) tasks[task_count++]=(bare_worker_task){"link-previews", 1000, link_task};
    /* SMTP and webhook calls share the job threads with scheduled sends and use bounded network timeouts. */
    const bare_workers_options background = {.context = app->context, .db = state->db,
        .handlers = chat_job_handlers, .handler_count = chat_job_handler_count, .job_threads = 4,
        .lease_seconds = 120, .tasks = tasks, .task_count = task_count};
    bare_workers *workers = NULL;
    bare_status background_status=drill ? BARE_OK : bare_workers_start(&background,&workers);
    int wait_error=0;
    if (background_status!=BARE_OK) {
        fputs("Background work is unavailable.\n", stderr);
    } else {
        printf("listening %s://%s\n", options->tls_certificate ? "https" : "http", bare_server_address(server));
        fflush(stdout);
        int received;
        wait_error=sigwait(&signals,&received);
    }
    /* Running handlers finish their current unit; outbound calls have their own timeouts. */
    while (workers && bare_workers_stop(workers, 5000) == BARE_DEADLINE) {}
    do {
        status = bare_server_stop(server, 5000);
    } while (status == BARE_DEADLINE);
    live_stop(app->context); /* It publishes through the server until joined. */
    if (status == BARE_OK) status = bare_server_destroy(server);
    return background_status!=BARE_OK ? background_status : wait_error ? BARE_IO : status;
}

#ifdef APP_DATABASE
static void migration_line(void *context, const char *id, const char *checksum, bool applied)
{
    if (!applied && context) *(bool *)context = true;
    if (!context) printf("%s\t%s\t%s\n", applied ? "applied" : "pending", id, checksum);
}

static bare_status migrate(bare_db *db, const char *command)
{
    bare_migration_mode mode;
    if (!strcmp(command, "status")) mode = BARE_MIGRATE_STATUS;
    else if (!strcmp(command, "plan")) mode = BARE_MIGRATE_PLAN;
    else if (!strcmp(command, "apply")) mode = BARE_MIGRATE_APPLY;
    else return BARE_INVALID;
    return bare_db_migrate(db, app_migrations, app_migration_count, mode, migration_line, NULL);
}

static bare_status check_migrations(bare_db *db)
{
    bool pending=false;
    bare_status status=bare_db_migrate(db,app_migrations,app_migration_count,
                                      BARE_MIGRATE_STATUS,migration_line,&pending);
    if (status!=BARE_OK) return status;
    if (!pending) return BARE_OK;
    fputs("Pending migrations. Run supersimplechat migrate apply.\n",stderr);
    return BARE_CONFLICT;
}
#endif

static bool valid_runtime(const app_state *state, const bare_server_options *options)
{
    if (options->exposure == BARE_STANDALONE && (!options->host || !options->origin)) {
        fputs("Standalone exposure requires BARE_HOST and BARE_ORIGIN.\n", stderr);
        return false;
    }
#ifdef APP_API_AUTH
    if (!state->api_key || strlen(state->api_key) != 64 || strspn(state->api_key, "0123456789abcdef") != 64) {
        fputs("Set BARE_API_KEY to a 64-character lowercase hexadecimal secret.\n", stderr);
        return false;
    }
#endif
#ifdef BARE_DEV
    if (options->exposure != BARE_LOOPBACK_ONLY || options->tls_certificate ||
        !state->dev_directory || !state->dev_secret || strlen(state->dev_secret) != 64) {
        fputs("Start the development executable through bare dev on loopback.\n", stderr);
        return false;
    }
#endif
    (void)state;
    return true;
}

static bare_status run(app_state *state, const bare_app *app, int argc, char **argv)
{
#ifdef APP_DATABASE
    if (argc == 2 && !strcmp(argv[1], "seed")) return chat_seed(state);
    if (argc == 3 && !strcmp(argv[1], "migrate")) return migrate(state->db, argv[2]);
    if (argc == 3 && !strcmp(argv[1], "backup")) return bare_db_backup(state->db, argv[2]);
    if (argc == 3 && !strcmp(argv[1], "workspace") && !strcmp(argv[2], "objects")) {
        bare_status status=workspace_db_check(state,setting("CHAT_WORKSPACE_KEY",NULL));
        return status==BARE_OK ? workspace_db_objects(state) : status;
    }
    if (argc == 5 && !strcmp(argv[1], "workspace") &&
        (!strcmp(argv[2], "snapshot") || !strcmp(argv[2], "remainder"))) {
        bare_status status=check_migrations(state->db);
        if (status!=BARE_OK) return status;
        return workspace_db_snapshot(state,argv[3],argv[4],!strcmp(argv[2],"remainder"));
    }
#endif
    bool start = argc == 2 && !strcmp(argv[1], "start");
    bool move_storage = argc == 2 && !strcmp(argv[1], "storage-migrate");
    bool doctor = argc == 2 && !strcmp(argv[1], "doctor");
    if (!doctor && !start && !move_storage && argc != 1 && (argc != 2 || strcmp(argv[1], "serve"))) {
        fputs("Usage: supersimplechat start | serve | check | openapi | version --json | doctor | push-keygen"
#ifdef APP_DATABASE
              " | migrate status|plan|apply | backup FILE | workspace snapshot|remainder KEY FILE | workspace objects"
              " | seed | storage-migrate"
#endif
              "\n", stderr);
        return BARE_INVALID;
    }
    const char *standalone = setting("BARE_STANDALONE", "0");
    if (strcmp(standalone, "0") && strcmp(standalone, "1")) {
        fputs("Set BARE_STANDALONE to 0 or 1.\n", stderr);
        return BARE_INVALID;
    }
    const char *size = setting("CHAT_UPLOAD_MAX_BYTES", NULL);
    if (size) {
        Id limit = integer(size);
        if (limit < 1 || limit > MAX_UPLOAD_BYTES) {
            fprintf(stderr, "CHAT_UPLOAD_MAX_BYTES must be between 1 and %u.\n", MAX_UPLOAD_BYTES);
            return BARE_INVALID;
        }
        state->upload_max = (size_t)limit;
    }
    const char *s3_only=setting("CHAT_S3_ONLY","0");
    if (strcmp(s3_only,"0") && strcmp(s3_only,"1")) {
        fputs("Set SSC_S3_ONLY to 0 or 1.\n",stderr);
        return BARE_INVALID;
    }
    state->s3_only=!strcmp(s3_only,"1");
    char memory_uploads[80];
    snprintf(memory_uploads,sizeof(memory_uploads),"/dev/shm/supersimplechat-%lu",(unsigned long)geteuid());
    state->spool_directory=setting("CHAT_UPLOAD_DIR",state->s3_only?memory_uploads:"uploads");
    if (state->s3_only && move_storage) {
        fputs("Run storage-migrate with SSC_S3_ONLY=0 before enabling S3-only mode.\n",stderr);
        return BARE_INVALID;
    }
    if (!storage_check(state)) return BARE_INVALID;
    const bare_server_options options = {
        .listen_address = setting("BARE_LISTEN", "127.0.0.1:8080"),
        .host = setting("BARE_HOST", NULL),
        .origin = state->origin,
        .exposure = !strcmp(standalone, "1") ? BARE_STANDALONE : BARE_LOOPBACK_ONLY,
        .trusted_proxies = setting("CHAT_TRUSTED_PROXIES", "127.0.0.1,::1"),
        .tls_certificate = setting("BARE_TLS_CERT", NULL),
        .tls_private_key = setting("BARE_TLS_KEY", NULL),
        .workers = 8, .max_connections = 2048, .max_inflight = 1280, .max_websockets = 1024,
        .max_body = 128 * 1024, .max_response = 1024 * 1024,
        .upload_directory = state->spool_directory, .upload_bytes = upload_limit(state) + 8192, .upload_slots = 4, .file_io = true,
        .timeout_ms = 60000, .handler_ms = 60000, .receive_ms = 60000, .send_ms = 60000,
        /* One live pass publishes at most a state and a typing frame to each of 1024 sockets:
         * 2048 messages, 1.3 MiB with topics. Two such passes fit; a full queue retries in 50 ms. */
        .publish_queue = 4096, .publish_bytes = 4 * 1024 * 1024,
    };
    if (!valid_runtime(state, &options) || !meeting_configure(state)) return BARE_INVALID;
#ifdef APP_DATABASE
    if (start) {
        bare_status updated = migrate(state->db, "apply");
        if (updated != BARE_OK) return updated;
    }
    bare_status status=check_migrations(state->db);
    if (status != BARE_OK) return status;
    status=workspace_db_check(state,setting("CHAT_WORKSPACE_KEY",NULL));
    if (status!=BARE_OK) return status;
    if (state->s3_only) {
        bare_tx *tx;
        sqlite3 *db=db_begin(state,false,&tx);
        Id migrated=number(db,"SELECT NOT (EXISTS(SELECT 1 FROM files WHERE storage<>2) OR "
            "EXISTS(SELECT 1 FROM users WHERE avatar_key<>'' AND avatar_storage<>2) OR "
            "EXISTS(SELECT 1 FROM workspace_profiles WHERE avatar_key<>'' AND avatar_storage<>2) OR "
            "EXISTS(SELECT 1 FROM workspaces WHERE icon_key<>'' AND icon_storage<>2))","");
        if (db) db_end(tx,false);
        if (!migrated) {
            fputs("Migrate existing media to S3 before enabling SSC_S3_ONLY.\n",stderr);
            return BARE_CONFLICT;
        }
    }
#endif
    if (!storage_open(state)) return BARE_INVALID;
    if (move_storage) {
        status = storage_migrate(state);
        storage_close(state);
        return status;
    }
    if (doctor) {
        puts("Configuration and migration checks passed.");
        storage_close(state);
        return BARE_OK;
    }
    status = serve(app, &options);
    storage_close(state);
    return status;
}

int main(int argc, char **argv)
{
    /* SQLite's memory statistics take one process-wide mutex on every allocation, which queued concurrent
     * requests behind each other. Nothing reads them. Must precede any other SQLite call. */
    sqlite3_config(SQLITE_CONFIG_MEMSTATUS, 0);
    if (!import_settings()) return 1;
    const char *default_db=access("supersimplechat.db",F_OK)!=0 && access("chat.db",F_OK)==0 ?
        "chat.db" : "supersimplechat.db";
    app_state state={.origin=setting("BARE_ORIGIN",NULL),.database_path=setting("BARE_DB",default_db)};
#ifdef APP_API_AUTH
    state.api_key = setting("BARE_API_KEY", NULL);
#endif
#ifdef BARE_DEV
    state.dev_directory = setting("BARE_DEV_ROOT", NULL);
    state.dev_secret = setting("BARE_RELOAD_SECRET", NULL);
#endif
    const bare_app app = app_routes(&state);
    if (argc == 2 && !strcmp(argv[1], "--version")) {
        printf("Super Simple Chat %s\n", CHAT_VERSION);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "version") && !strcmp(argv[2], "--json")) {
        print_version();
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "push-keygen")) return push_keygen() ? 0 : 1;
    if (argc >= 2 && (!strcmp(argv[1], "openapi") || !strcmp(argv[1], "explain")))
        return print_schema(&app, argc, argv);
    bare_status status = bare_app_check(&app);
    if (status == BARE_OK && (argc != 2 || strcmp(argv[1], "check"))) {
        umask(0077);
#ifdef APP_DATABASE
        /* A request holds its transaction's connection until it ends, so the pool covers every thread that can hold
         * one at once: 8 server workers, 4 job threads, 5 worker tasks and the live worker, plus 2 spare. A writer
         * waits up to busy_ms for write admission, like the 4.5 s busy timeout of the raw connections: under a
         * burst of writes a request queues briefly instead of failing with 503 after bare's default 150 ms. */
        const bare_db_options database = {.path = state.database_path, .connections = 20, .busy_ms = 4500,
                                          .cache_kib = 512, .committed = live_committed, .commit_context = &state,
                                          /* S3-only hosts keep no local files: temporary tables and sorts stay in memory. */
                                          .memory_temp = !strcmp(setting("CHAT_S3_ONLY", "0"), "1")};
        status = bare_db_open(&database, &state.db);
#endif
        if (status == BARE_OK) status = run(&state, &app, argc, argv);
        if (state.db) {
            bare_status closed = bare_db_close(state.db);
            if (status == BARE_OK) status = closed;
        }
    }
    if (status != BARE_OK) fprintf(stderr, "supersimplechat failed (bare status %d).\n", status);
    return status != BARE_OK;
}
