#include "relay.h"
#include "embedded.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool contains(bare_str body, const char *needle)
{
    return body.data && memmem(body.data, body.len, needle, strlen(needle)) != NULL;
}

int main(void)
{
    char path[] = "/tmp/relay-test.XXXXXX";
    int file = mkstemp(path);
    assert(file >= 0);
    close(file);
    app_state state = {.database_path = path};
    assert(bare_db_open(&(bare_db_options){.path = path}, &state.db) == BARE_OK);
    assert(bare_db_migrate(state.db, app_migrations, app_migration_count, BARE_MIGRATE_APPLY, NULL, NULL) ==
           BARE_OK);
    assert(relay_seed(&state) == BARE_OK);
    assert(relay_seed(&state) == BARE_OK);
    const bare_app app = app_routes(&state);
    assert(bare_app_check(&app) == BARE_OK);
    bare_test_response out;
    bare_test_input input = {.method = BARE_GET, .target = "/health/ready"};
    assert(bare_test_request(&app, &input, &out) == BARE_OK && out.code == 200 && contains(out.body, "ready"));
    bare_test_response_destroy(&out);

    input.target = "/w/1/state";
    assert(bare_test_request(&app, &input, &out) == BARE_OK && out.code == 401);
    bare_test_response_destroy(&out);
#ifdef APP_HTML
    input.target = "/login";
    assert(bare_test_request(&app, &input, &out) == BARE_OK && out.code == 200 &&
           contains(out.body, "Welcome back."));
    bare_test_response_destroy(&out);
    assert(setenv("RELAY_DEMO", "1", 1) == 0);
    input.target = "/";
    assert(bare_test_request(&app, &input, &out) == BARE_OK && out.code == 303);
    bare_str cookie = bare_test_header(&out, "Set-Cookie");
    assert(cookie.len >= 70 && contains(cookie, "relay="));
    char session[71];
    snprintf(session, sizeof(session), "%.*s", 70, cookie.data);
    bare_test_response_destroy(&out);
    const bare_header headers[] = {{"Cookie", session}};
    input.headers = headers;
    input.header_count = 1;
    assert(bare_test_request(&app, &input, &out) == BARE_OK && out.code == 200 &&
           contains(out.body, "csrf-token"));
    bare_test_response_destroy(&out);
    input.target = "/w/1/state";
    assert(bare_test_request(&app, &input, &out) == BARE_OK && out.code == 200 &&
           contains(out.body, "design-team"));
    bare_test_response_destroy(&out);
    input.target = "/w/1/c/1/messages/send";
    input.method = BARE_POST;
    input.body = BARE_STR("{\"body\":\"CSRF must be present\"}");
    assert(bare_test_request(&app, &input, &out) == BARE_OK && out.code == 403);
    bare_test_response_destroy(&out);
#endif
    assert(bare_db_close(state.db) == BARE_OK);
    unlink(path);
    return 0;
}
