#include "chat.h"
#ifdef APP_HTML
#include "views.h"
#endif
#include "contracts.gen.h"
#include "embedded.h"
#include "bare_middleware.h"
#include <stdio.h>
#include <string.h>

#ifdef APP_HTML
#ifdef BARE_DEV
#include "dev.h"

app_dev_settings app_dev_config(const bare_request *r)
{
    const app_state *app = bare_request_app_context(r);
    return (app_dev_settings){.directory = app->dev_directory, .secret = app->dev_secret};
}
#endif
static bare_response *asset(bare_request *r)
{
    const char *name = param(r, "asset");
    bare_str path = bare_request_path(r);
    if (matching(path, "/sw.js"))
        name = "sw.js";
    if (matching(path, "/manifest.webmanifest"))
        name = "manifest.webmanifest";
    if (matching(path, "/offline"))
        name = "offline.html";
    const char *build = param(r, "build");
    bool versioned = *build != '\0';
    if (versioned && (strcmp(build, app_asset_build) || !strcmp(name, "sw.js")))
        return problem(r, 404, "This asset belongs to a different release.");
    /* Esbuild chunk names also identify their bytes on the older URL scheme. */
    bool immutable = versioned || !strncmp(name, "chunk-", 6);
    for (size_t i = 0; i < app_asset_count; i++) {
        if (strcmp(name, app_assets[i].name)) continue;
        bare_response *response = bare_asset_reply(r, &app_assets[i].asset, immutable);
        if (!strcmp(name, "background-segmenter.mjs"))
            bare_response_header(response, "Content-Security-Policy",
                                 "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; connect-src 'self'");
        return response;
    }
    return problem(r, 404, "Asset unavailable.");
}

static bare_response *css(bare_request *r)
{
#ifdef BARE_DEV
    bare_str content = app_dev_css(r);
    return bare_reply(r, 200, "text/css; charset=utf-8", content);
#else
    return bare_asset_reply(r, &app_css_asset, false);
#endif
}
#endif

static bare_response *before(bare_request *r, void *unused)
{
    (void)unused;
#ifdef APP_HTML
    if (!bare_request_route(r) && document_requested(r)) {
        const char *path = request_string(r, bare_request_path(r));
        const char *const service_paths[] = {"/api/", "/hooks/", "/w/", "/assets/", "/health/", "/auth/",
            "/authenticate/", "/account/", "/notifications/", "/profile/avatar"};
        bool service = false;
        for (size_t i = 0; i < sizeof(service_paths) / sizeof(*service_paths); ++i)
            if (!strncmp(path, service_paths[i], strlen(service_paths[i]))) service = true;
        if (!service) return view_error_page(r, 404);
    }
#endif
    /* Public authentication transitions use JSON with an Origin or a trusted broker. */
    if (bare_request_method(r) == BARE_POST &&
        matching(bare_request_header(r, "Sec-Fetch-Site"), "cross-site") &&
        !matching(bare_request_path(r), "/hooks/messages"))
        return problem(r, 403, "Cross-site form submission denied.");
    if (bare_request_cancelled(r))
        return problem(r, 503, "The request was cancelled.");
    return NULL;
}

/* Attachment previews open in a same-origin frame; every other response refuses framing. */
static bool framed_file(bare_request *r)
{
    bare_str path=bare_request_path(r);
    return path.len>7 && !memcmp(path.data,"/files/",7) && !strcmp(query(r,"preview"),"1");
}

#define CSP_HEAD "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; " \
    "img-src 'self' data: blob:; media-src 'self' blob:; object-src 'none'; frame-ancestors "
#define CSP_TAIL "; base-uri 'none'; form-action 'self'; worker-src 'self'"

static bool content_policy(bare_request *r, char *buffer, size_t capacity, void *unused)
{
    (void)unused;
    const char *frames=framed_file(r) ? "'self'" : "'none'";
    bare_str host=bare_request_header(r,"Host");
    const char *host_chars="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:[]";
    const app_state *app=bare_request_app_context(r);
    const char *call_signal=app->call_signal ? app->call_signal : "";
    int length;
    /* Some browsers require the WebSocket scheme explicitly even for this host. */
    if (host.len && host.len<=261 && !memchr(host.data,0,host.len) &&
        strspn(request_string(r,host),host_chars)==host.len)
        length=snprintf(buffer,capacity,CSP_HEAD "%s" CSP_TAIL "; connect-src 'self' ws://%.*s wss://%.*s %s",
                        frames,(int)host.len,host.data,(int)host.len,host.data,call_signal);
    else length=snprintf(buffer,capacity,CSP_HEAD "%s" CSP_TAIL,frames);
    return length>0 && (size_t)length<capacity;
}

static const bare_security_options security = {
    .content_security_policy = CSP_HEAD "'none'" CSP_TAIL,
    .content_security_policy_for = content_policy,
    .referrer_policy = "same-origin",
    .permissions_policy = "camera=(self), microphone=(self), display-capture=(self), speaker-selection=(self)",
};

/* Runs before the security layer, which keeps the headers set here. bare adds nosniff to every response. */
static void headers(bare_request *r, bare_response *response, void *unused)
{
    (void)unused;
    if (framed_file(r)) bare_response_header(response, "X-Frame-Options", "SAMEORIGIN");
    bare_str path=bare_request_path(r);
    if (bare_request_actor(r) || (path.len>=5 && !memcmp(path.data,"/api/",5)) ||
        (path.len>=7 && !memcmp(path.data,"/hooks/",7)))
        bare_response_header(response, "Cache-Control", "private, no-store");
}

#define ROUTE(verb, url, access_mode, call)                                                                    \
    {.method = verb, .path = url, .access = access_mode, .handler = call, .source = BARE_SOURCE}
/* Bots and webhooks send neither a cookie nor an Origin; their handlers authenticate the token. */
#define MACHINE(verb, url, call)                                                                               \
    {.method = verb, .path = url, .access = BARE_PUBLIC, .handler = call, .source = BARE_SOURCE, .machine = true}
/* A signed-in JSON write whose body binds to a contract and appears in OpenAPI. */
#define SESSION_API(url, in, out, call)                                                                        \
    {.method = BARE_POST, .path = url, .access = BARE_SESSION, .api = true, .input = &in##_spec,              \
     .output = &out##_spec, .handler = call, .source = BARE_SOURCE}
#define FILE_UPLOAD(url, call)                                                                                 \
    {.method = BARE_POST,                                                                                      \
     .path = url,                                                                                              \
     .access = BARE_SESSION,                                                                                   \
     .handler = call,                                                                                          \
     .source = BARE_SOURCE,                                                                                    \
     .spool_body = true}
static const bare_route routes[] = {
    {.method = BARE_GET,
     .path = "/health/ready",
     .access = BARE_PUBLIC,
     .api = true,
     .input = &empty_input_spec,
     .output = &health_output_spec,
     .handler = app_ready,
     .source = BARE_SOURCE},
    ROUTE(BARE_GET, "/openapi.json", BARE_PUBLIC, app_openapi),
#ifdef APP_HTML
    ROUTE(BARE_GET, "/", BARE_OPTIONAL_SESSION, home),
    ROUTE(BARE_GET, "/app/{key}", BARE_OPTIONAL_SESSION, home),
    ROUTE(BARE_GET, "/app/{key}/{screen}", BARE_OPTIONAL_SESSION, home),
    ROUTE(BARE_GET, "/app/{key}/{screen}/{selection}", BARE_OPTIONAL_SESSION, home),
    ROUTE(BARE_GET, "/login", BARE_PUBLIC, login_page),
    ROUTE(BARE_GET, "/assets/app.css", BARE_PUBLIC, css),
    ROUTE(BARE_GET, "/assets/pwa/{build}/{asset}", BARE_PUBLIC, asset),
    ROUTE(BARE_GET, "/assets/chat/{asset}", BARE_PUBLIC, asset),
    ROUTE(BARE_GET, "/sw.js", BARE_PUBLIC, asset),
    ROUTE(BARE_GET, "/manifest.webmanifest", BARE_PUBLIC, asset),
    ROUTE(BARE_GET, "/offline", BARE_PUBLIC, asset),
    ROUTE(BARE_GET, "/preferences/{tab}", BARE_SESSION, preferences_view),
    ROUTE(BARE_GET, "/w/{workspace}/preferences/{tab}", BARE_SESSION, preferences_view),
    ROUTE(BARE_GET, "/recent-chats", BARE_SESSION, view_recent_chats),
    ROUTE(BARE_GET, "/w/{workspace}/profiles/{user}", BARE_SESSION, contact_profile),
    ROUTE(BARE_GET, "/w/{workspace}/mentions", BARE_SESSION, mention_picker),
    ROUTE(BARE_GET, "/w/{workspace}/scheduled/{scheduled}", BARE_SESSION, scheduled_edit_fields),
    ROUTE(BARE_GET, "/w/{workspace}/panels/{view}", BARE_SESSION, view_panel),
    ROUTE(BARE_GET, "/w/{workspace}/channels", BARE_SESSION, view_channel_directory),
    ROUTE(BARE_GET, "/w/{workspace}/groups/{group}/channels/{view}", BARE_SESSION, view_group_channels),
    ROUTE(BARE_GET, "/w/{workspace}/files", BARE_SESSION, files_overview),
    ROUTE(BARE_GET, "/w/{workspace}/dialogs/{view}", BARE_SESSION, view_dialog),
#ifdef BARE_DEV
    ROUTE(BARE_GET, "/__bare/reload.js", BARE_PUBLIC, app_dev_script),
    ROUTE(BARE_GET, "/__bare/events", BARE_PUBLIC, app_dev_events),
#endif
#endif
    ROUTE(BARE_GET, "/auth/sso", BARE_PUBLIC, sso),
    ROUTE(BARE_POST, "/auth/signout", BARE_SESSION, signout),
    ROUTE(BARE_POST, "/authenticate/{intent}", BARE_PUBLIC, auth_write),
    ROUTE(BARE_POST, "/account/{tab}", BARE_SESSION, account_write),
    ROUTE(BARE_POST, "/w/{workspace}/account/{tab}", BARE_SESSION, account_write),
    FILE_UPLOAD("/profile/avatar", avatar_upload),
    FILE_UPLOAD("/w/{workspace}/profile/avatar", avatar_upload),
    ROUTE(BARE_GET, "/avatars/{user}", BARE_SESSION, avatar_read),
    ROUTE(BARE_GET, "/w/{workspace}/avatars/{user}", BARE_SESSION, avatar_read),
    ROUTE(BARE_GET, "/w/{workspace}/bots", BARE_SESSION, bot_manage),
    SESSION_API("/w/{workspace}/bots", bot_action_input, bot_action_output, bot_manage),
    ROUTE(BARE_GET, "/api/{method}", BARE_PUBLIC, slack_api),
    MACHINE(BARE_POST, "/api/{method}", slack_api),
    MACHINE(BARE_POST, "/hooks/slack/{token}", slack_hook),
    MACHINE(BARE_POST, "/hooks/slash/{token}", slash_response),
    ROUTE(BARE_GET, "/api/v1/workspaces/{workspace}/channels", BARE_PUBLIC, bot_channels),
    ROUTE(BARE_GET, "/api/v1/workspaces/{workspace}/channels/{channel}/messages", BARE_PUBLIC, bot_messages),
    {.method=BARE_POST, .path="/api/v1/workspaces/{workspace}/channels/{channel}/messages",
     .access=BARE_PUBLIC, .api=true, .input=&bot_post_input_spec, .output=&message_id_output_spec,
     .handler=bot_messages, .source=BARE_SOURCE, .machine=true},
    ROUTE(BARE_GET, "/notifications/push", BARE_SESSION, push_settings),
    SESSION_API("/notifications/push", push_subscription_input, ok_output, push_settings),
    SESSION_API("/notifications/push/test", push_test_input, ok_output, push_test),
    ROUTE(BARE_GET, "/notifications/push/reply/{activity}", BARE_SESSION, push_reply),
    SESSION_API("/notifications/push/reply/{activity}", push_reply_input, message_id_output, push_reply),
    ROUTE(BARE_GET, "/activity", BARE_SESSION, activity_feed),
    ROUTE(BARE_GET, "/w/{workspace}/activity", BARE_SESSION, activity_feed),
    SESSION_API("/activity", activity_read_input, ok_output, activity_write),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/mentions", BARE_SESSION, mention_picker),
    ROUTE(BARE_GET, "/state", BARE_SESSION, state_view),
    ROUTE(BARE_GET, "/w/{workspace}/state", BARE_SESSION, state_view),
    ROUTE(BARE_GET, "/w/{workspace}/changes", BARE_SESSION, workspace_changes),
    ROUTE(BARE_GET, "/w/{workspace}/live", BARE_SESSION, live_connect),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/timeline", BARE_SESSION, timeline),
    SESSION_API("/w/{workspace}/c/{channel}/thread-read", thread_read_input, ok_output, thread_read),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/reactions", BARE_SESSION, reaction_people),
    SESSION_API("/w/{workspace}/c/{channel}/command", command_input, command_output, slash_command),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/commands", BARE_SESSION, slash_commands),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/command-replies/{receipt}", BARE_SESSION, slash_command_replies),
    {.method = BARE_POST,
     .path = "/w/{workspace}/c/{channel}/messages/{action}",
     .access = BARE_SESSION,
     .api = true,
     .input = &message_action_input_spec,
     .output = &message_action_output_spec,
     .handler = message_write,
     .source = BARE_SOURCE},
    FILE_UPLOAD("/w/{workspace}/c/{channel}/media", media_write),
    SESSION_API("/w/{workspace}/c/{channel}/scheduled", scheduled_message_input, message_id_output, scheduled_write),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/scheduled", BARE_SESSION, scheduled_list),
    ROUTE(BARE_GET, "/w/{workspace}/scheduled", BARE_SESSION, scheduled_list),
    SESSION_API("/w/{workspace}/scheduled", scheduled_cancel_input, ok_output, scheduled_write),
    ROUTE(BARE_GET, "/files/{file}", BARE_SESSION, media_read),
    ROUTE(BARE_GET, "/link-icons/{link}", BARE_SESSION, link_icon),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/resources", BARE_SESSION, channel_resources),
    SESSION_API("/w/{workspace}/c/{channel}/resources", bookmark_input, ok_output, channel_resources),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/details/{action}", BARE_SESSION, channel_action),
    ROUTE(BARE_POST, "/w/{workspace}/c/{channel}/details/{action}", BARE_SESSION, channel_action),
    ROUTE(BARE_POST, "/w/{workspace}/settings/{action}", BARE_SESSION, workspace_action),
    ROUTE(BARE_POST, "/w/{workspace}/direct-messages/{action}", BARE_SESSION, direct_message),
    FILE_UPLOAD("/w/{workspace}/icon", workspace_icon_upload),
    ROUTE(BARE_GET, "/w/{workspace}/icon", BARE_SESSION, workspace_icon_read),
    ROUTE(BARE_GET, "/w/{workspace}/members/{view}", BARE_SESSION, member_list),
    ROUTE(BARE_GET, "/w/{workspace}/insights/{view}", BARE_SESSION, insights),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/insights/{view}", BARE_SESSION, insights),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/meeting/{action}", BARE_SESSION, room_action),
    ROUTE(BARE_POST, "/w/{workspace}/c/{channel}/meeting/{action}", BARE_SESSION, room_action),
    FILE_UPLOAD("/w/{workspace}/import", archive_import),
    ROUTE(BARE_GET, "/w/{workspace}/export", BARE_SESSION, archive_export),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/export", BARE_SESSION, archive_export),
    {.method = BARE_POST,
     .path = "/hooks/messages",
     .access = BARE_PUBLIC,
     .api = true,
     .input = &hook_message_input_spec,
     .output = &hook_message_output_spec,
     .handler = webhook,
     .source = BARE_SOURCE,
     .machine = true},
};

bare_app app_routes(app_state *state)
{
    /* After hooks run last layer first: chat's headers, then bare's security headers. */
    static bare_layer layers[2];
    layers[0] = bare_security_headers(&security);
    layers[1] = (bare_layer){.before = before, .after = headers};
    return (bare_app){.routes = routes,
                      .route_count = sizeof(routes) / sizeof(*routes),
                      .context = state,
                      .public_origin = state->origin,
                      .authorize = chat_authorize,
#ifdef BARE_DEV
                      .before = app_dev_prepare,
#endif
                      .on_error = chat_error,
                      .layers = layers,
                      .layer_count = 2,
                      .protect_session_writes = true};
}
