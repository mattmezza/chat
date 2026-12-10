#ifndef APP_H
#define APP_H
#include "bare_db.h"
#include "bare_drivers.h"

typedef struct live_updates LiveUpdates;

typedef struct {
    bare_db *db;
    LiveUpdates *live;
    bare_s3_options s3_options;
    bare_blob_driver local, s3;
    bare_local_blobs *local_blobs;
    int storage;
    size_t upload_max;
    const char *spool_directory;
    bool s3_only;
    const char *origin, *database_path;
    const char *call_control, *call_key, *call_signal;
    bool dedicated_workspace, call_recordings;
#ifdef APP_API_AUTH
    const char *api_key;
#endif
#ifdef BARE_DEV
    const char *dev_directory, *dev_secret;
#endif
} app_state;

bare_app app_routes(app_state *state);
bare_response *app_ready(bare_request *request);
bare_response *app_openapi(bare_request *request);

#endif
