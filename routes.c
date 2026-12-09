#include "chat.h"
#ifdef APP_HTML
#include "views.h"
#endif
#include "contracts.gen.h"
#include "embedded.h"
#include <stdio.h>
#include <string.h>

#ifdef APP_HTML
#include "chat_assets.h"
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
    for (size_t i = 0; i < chat_asset_count; i++) {
        if (strcmp(name, chat_assets[i].name))
            continue;
        bare_response *out = bare_reply(r, 200, chat_assets[i].mime, chat_assets[i].data);
        size_t length = strlen(name);
        bool script = length >= 3 && !strcmp(name + length - 3, ".js");
        bare_response_header(out, "Cache-Control", script ? "no-cache" : "public, max-age=3600");
        bare_response_header(out, "X-Content-Type-Options", "nosniff");
        return out;
    }
    return problem(r, 404, "Asset unavailable.");
}

static bare_response *css(bare_request *r)
{
#ifdef BARE_DEV
    bare_str content = app_dev_css(r);
#else
    bare_str content = app_css;
#endif
    return bare_reply(r, 200, "text/css; charset=utf-8", content);
}
static bare_response *htmx(bare_request *r)
{
    return bare_reply(r, 200, "text/javascript; charset=utf-8", app_htmx);
}
static bare_response *alpine(bare_request *r)
{
    return bare_reply(r, 200, "text/javascript; charset=utf-8", app_alpine);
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

static void headers(bare_request *r, bare_response *response, void *unused)
{
    (void)unused;
    bare_response_header(response, "X-Content-Type-Options", "nosniff");
    bare_response_header(response, "Referrer-Policy", "same-origin");
    bare_str path=bare_request_path(r);
    bool framed_file=path.len>7 && !memcmp(path.data,"/files/",7) && !strcmp(query(r,"preview"),"1");
    bare_response_header(response,"X-Frame-Options",framed_file ? "SAMEORIGIN" : "DENY");
    bare_response_header(response, "Permissions-Policy",
                         "camera=(self), microphone=(self), display-capture=(self), speaker-selection=(self)");
    char policy[500];
    snprintf(policy,sizeof(policy),
        "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
        "img-src 'self' data: blob:; media-src 'self' blob:; object-src 'none'; frame-ancestors %s; "
        "base-uri 'none'; form-action 'self'; worker-src 'self'",framed_file ? "'self'" : "'none'");
    const char *csp=policy;
    bare_str host=bare_request_header(r,"Host");
    const char *host_chars="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:[]";
    char socket_policy[1200];
    const app_state *app=bare_request_app_context(r);
    const char *call_signal=app->call_signal ? app->call_signal : "";
    /* Some browsers require the WebSocket scheme explicitly even for this host. */
    if (host.len && host.len<=261 && !memchr(host.data,0,host.len) &&
        strspn(request_string(r,host),host_chars)==host.len) {
        snprintf(socket_policy,sizeof(socket_policy),"%s; connect-src 'self' ws://%.*s wss://%.*s %s",
                 policy,(int)host.len,host.data,(int)host.len,host.data,call_signal);
        csp=socket_policy;
    }
    bare_response_header(response,"Content-Security-Policy",csp);
    if (bare_request_actor(r) || (path.len>=5 && !memcmp(path.data,"/api/",5)) ||
        (path.len>=7 && !memcmp(path.data,"/hooks/",7)))
        bare_response_header(response, "Cache-Control", "private, no-store");
}

#define ROUTE(verb, url, access_mode, call)                                                                    \
    {.method = verb, .path = url, .access = access_mode, .handler = call, .source = BARE_SOURCE}
/* Bots and webhooks send neither a cookie nor an Origin; their handlers authenticate the token. */
#define MACHINE(verb, url, call)                                                                               \
    {.method = verb, .path = url, .access = BARE_PUBLIC, .handler = call, .source = BARE_SOURCE, .machine = true}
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
    ROUTE(BARE_GET, "/", BARE_PUBLIC, home),
    ROUTE(BARE_GET, "/app/{key}", BARE_PUBLIC, home),
    ROUTE(BARE_GET, "/app/{key}/{screen}", BARE_PUBLIC, home),
    ROUTE(BARE_GET, "/app/{key}/{screen}/{selection}", BARE_PUBLIC, home),
    ROUTE(BARE_GET, "/login", BARE_PUBLIC, login_page),
    ROUTE(BARE_GET, "/assets/app.css", BARE_PUBLIC, css),
    ROUTE(BARE_GET, "/assets/htmx.js", BARE_PUBLIC, htmx),
    ROUTE(BARE_GET, "/assets/alpine.js", BARE_PUBLIC, alpine),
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
    ROUTE(BARE_POST, "/w/{workspace}/bots", BARE_SESSION, bot_manage),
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
    ROUTE(BARE_POST, "/notifications/push", BARE_SESSION, push_settings),
    ROUTE(BARE_GET, "/activity", BARE_SESSION, activity_feed),
    ROUTE(BARE_GET, "/w/{workspace}/activity", BARE_SESSION, activity_feed),
    ROUTE(BARE_POST, "/activity", BARE_SESSION, activity_write),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/mentions", BARE_SESSION, mention_picker),
    ROUTE(BARE_GET, "/state", BARE_SESSION, state_view),
    ROUTE(BARE_GET, "/w/{workspace}/state", BARE_SESSION, state_view),
    ROUTE(BARE_GET, "/w/{workspace}/changes", BARE_SESSION, workspace_changes),
    ROUTE(BARE_GET, "/w/{workspace}/live", BARE_SESSION, live_connect),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/timeline", BARE_SESSION, timeline),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/reactions", BARE_SESSION, reaction_people),
    ROUTE(BARE_POST, "/w/{workspace}/c/{channel}/command", BARE_SESSION, slash_command),
    {.method = BARE_POST,
     .path = "/w/{workspace}/c/{channel}/messages/{action}",
     .access = BARE_SESSION,
     .api = true,
     .input = &message_action_input_spec,
     .output = &message_action_output_spec,
     .handler = message_write,
     .source = BARE_SOURCE},
    FILE_UPLOAD("/w/{workspace}/c/{channel}/media", media_write),
    ROUTE(BARE_POST, "/w/{workspace}/c/{channel}/scheduled", BARE_SESSION, scheduled_write),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/scheduled", BARE_SESSION, scheduled_list),
    ROUTE(BARE_GET, "/w/{workspace}/scheduled", BARE_SESSION, scheduled_list),
    ROUTE(BARE_POST, "/w/{workspace}/scheduled", BARE_SESSION, scheduled_write),
    ROUTE(BARE_GET, "/files/{file}", BARE_SESSION, media_read),
    ROUTE(BARE_GET, "/link-icons/{link}", BARE_SESSION, link_icon),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/resources", BARE_SESSION, channel_resources),
    ROUTE(BARE_POST, "/w/{workspace}/c/{channel}/resources", BARE_SESSION, channel_resources),
    ROUTE(BARE_GET, "/w/{workspace}/c/{channel}/details/{action}", BARE_SESSION, channel_action),
    ROUTE(BARE_POST, "/w/{workspace}/c/{channel}/details/{action}", BARE_SESSION, channel_action),
    ROUTE(BARE_POST, "/w/{workspace}/settings/{action}", BARE_SESSION, workspace_action),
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
    static const bare_layer layer = {.before = before, .after = headers};
    return (bare_app){.routes = routes,
                      .route_count = sizeof(routes) / sizeof(*routes),
                      .context = state,
                      .public_origin = state->origin,
                      .authorize = chat_authorize,
#ifdef BARE_DEV
                      .before = app_dev_prepare,
#endif
                      .on_error = chat_error,
                      .layers = &layer,
                      .layer_count = 1,
                      .protect_session_writes = true};
}
