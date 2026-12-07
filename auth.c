#include "chat.h"
#include "bare_identity.h"
#ifdef APP_HTML
#include "views.h"
#endif
#ifdef BARE_DEV
#include "dev.h"
#endif
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *get(const char *name)
{
    const char *s = getenv(name);
    return s ? s : "";
}
static bool enabled(const char *name) { return !strcmp(get(name), "1"); }

static bool local_demo(bare_request *r)
{
    bare_str peer=bare_request_peer(r), host=bare_request_header(r,"Host");
    const char *name=request_string(r,host);
    size_t len=name[0]=='[' && !strncmp(name,"[::1]",5) ? 5 : strcspn(name,":");
    if (name[len] && (name[len]!=':' || !name[len+1] || name[len+1+strspn(name+len+1,"0123456789")])) return false;
    bool loopback=(peer.len==9 && !memcmp(peer.data,"127.0.0.1",9)) || (peer.len==3 && !memcmp(peer.data,"::1",3));
    return enabled("CHAT_DEMO") && loopback && ((len==9 && !memcmp(name,"127.0.0.1",9)) ||
        (len==9 && !memcmp(name,"localhost",9)) || (len==5 && !memcmp(name,"[::1]",5)));
}

static Id demo_member(sqlite3 *db)
{
    return number(db,"SELECT u.id FROM users u JOIN members m ON m.user_id=u.id JOIN workspaces w ON w.id=m.workspace_id "
        "WHERE u.email='olivia@studio.example' AND u.password IS NULL AND w.slug='studio-north' AND m.role='member'","");
}
static bool secure(const bare_request *r)
{
    const app_state *app = bare_request_app_context(r);
    return app->origin && !strncmp(app->origin, "https://", 8);
}

bare_status chat_authorize(bare_request *r, bare_access access)
{
    (void)access;
    sqlite3 *db = chat_db(bare_request_app_context(r));
    if (!db)
        return BARE_INTERNAL;
    Actor *a = bare_request_alloc(r, sizeof(*a));
    if (!a) {
        sqlite3_close(db);
        return BARE_INTERNAL;
    }
    *a = (Actor){0};
    char digest[65];
    bare_str cookie = bare_request_cookie(r, "chat");
    if (bare_secret_digest(cookie, digest)) {
        sqlite3_stmt *s =
            sql(db, "SELECT user_id,csrf FROM sessions WHERE token=? AND expires>unixepoch()", "s", digest);
        if (s && sqlite3_step(s) == SQLITE_ROW) {
            a->id = sqlite3_column_int64(s, 0);
            snprintf(a->csrf, sizeof(a->csrf), "%s", col(s, 1));
        }
        sqlite3_finalize(s);
    }
    a->demo = a->id && enabled("CHAT_DEMO") &&
              number(db, "SELECT id FROM users WHERE id=? AND email='maya@studio.example' AND password IS NULL",
                     "i", a->id);
    sqlite3_close(db);
    if (!a->id || bare_request_set_csrf(r, (bare_str){a->csrf, 64}) != BARE_OK)
        return BARE_UNAUTHENTICATED;
    bare_request_set_actor(r, a);
    return BARE_OK;
}

bare_response *chat_error(bare_request *r, bare_status status)
{
    int code = status == BARE_UNAUTHENTICATED ? 401
               : status == BARE_FORBIDDEN     ? 403
               : status == BARE_BAD_INPUT     ? 400
               : status == BARE_NOT_FOUND     ? 404
               : status == BARE_CONFLICT      ? 409
               : status == BARE_TOO_LARGE     ? 413
               : status == BARE_BUSY          ? 503
               : status == BARE_DEADLINE      ? 504
                                              : 500;
    return problem(r, code,
                   code == 401   ? "Sign in to continue."
                   : code == 403 ? "This action requires permission."
                   : code == 404 ? "This page could not be found."
                   : code == 413 ? "This upload exceeds the request limit."
                   : code == 400 ? "Check the request fields and try again."
                                 : "The request could not be completed.");
}

static bare_response *session(bare_request *r, sqlite3 *db, Id user, const char *redirect)
{
    bare_session_ticket ticket;
    if (bare_session_prepare(&ticket) != BARE_OK)
        return problem(r, 500, "Session could not be created.");
    bool stored = run_sql(db, "INSERT INTO sessions VALUES(?,?,?,unixepoch()+2592000)", "sis", ticket.digest,
                          user, ticket.csrf);
    bare_response *response =
        stored ? (redirect ? bare_redirect(r, redirect) : ok(r)) : problem(r, 500, "Session could not be created.");
    if (stored) {
        bare_response_cookie(response, "chat", ticket.token, 2592000, secure(r));
        bare_response_header(response, "Cache-Control", "private, no-store");
    }
    bare_session_clear(&ticket);
    return response;
}

#ifdef APP_HTML
static bare_response *render_page(bare_request *r, const char *view, bare_html_field *fields, size_t count)
{
    extern const bare_templates app_templates;
    const bare_templates *templates = &app_templates;
#ifdef BARE_DEV
    templates = app_dev_templates(r);
    fields[count - 1].value = app_dev_injection(r);
#endif
    bare_response *response = bare_html(r, 200, templates, view, fields, count);
#ifdef BARE_DEV
    app_dev_cookie(r, response);
#endif
    bare_response_header(response, "Cache-Control", "private, no-store");
    return response;
}

static bool path_choice(const char *value, const char *const *choices)
{
    for (; *choices; ++choices)
        if (!strcmp(value, *choices)) return true;
    return false;
}

static Id conversation_link(const char *selection, bool dm)
{
    size_t digits = strspn(selection, "0123456789");
    if (!digits || digits > 18) return 0;
    if (selection[digits] && (dm || selection[digits] != '-' || !slug_ok(selection + digits + 1))) return 0;
    return strtoll(selection, NULL, 10);
}

static bool workspace_route_exists(const char *screen, const char *selection)
{
    if (!strcmp(screen, "channel")) return conversation_link(selection, false) > 0;
    if (!strcmp(screen, "dm")) return !*selection || conversation_link(selection, true) > 0;
    if (!strcmp(screen, "profile")) return slug_ok(selection);
    if (!*selection)
        return path_choice(screen, (const char *const[]){"", "people", "channels", "groups", "files", "activity",
            "preferences", "analytics", "settings", "search", "scheduled", "archived", "saved", "threads", NULL});
    if (!strcmp(screen, "preferences")) return preference_tab_exists(selection);
    if (!strcmp(screen, "settings")) return path_choice(selection,
        (const char *const[]){"general", "people", "groups", "apps", "bots", "data", "audit", NULL});
    return !strcmp(screen, "analytics") &&
        path_choice(selection, (const char *const[]){"workspace", "organization", "channel", "storage", NULL});
}

static int workspace_page_status(bare_request *r, const Actor *actor, const char *key,
                                 const char *screen, const char *selection)
{
    Context c = {.req = r, .actor = actor, .db = chat_db(bare_request_app_context(r))};
    if (!c.db) return 503;
    sqlite3_stmt *scope = sql(c.db, "SELECT w.id,m.role FROM workspaces w JOIN members m ON m.workspace_id=w.id "
        "WHERE w.url_key=? AND m.user_id=?", "si", key, actor->id);
    char role[12] = "";
    if (scope && sqlite3_step(scope) == SQLITE_ROW) {
        c.workspace = sqlite3_column_int64(scope, 0);
        snprintf(role, sizeof(role), "%s", col(scope, 1));
    }
    sqlite3_finalize(scope);
    c.role = role;
    int status = c.workspace ? 200 : 404;
    if (status == 200 && *selection && (!strcmp(screen, "channel") || !strcmp(screen, "dm"))) {
        bool dm = !strcmp(screen, "dm");
        Id channel = conversation_link(selection, dm), actual = 0;
        if (!channel_access(c.db, channel, actor->id, &actual, NULL) || actual != c.workspace ||
            !number(c.db, "SELECT 1 FROM channels WHERE id=? AND (kind='dm')=?", "ii", channel, (Id)dm))
            status = 404;
    } else if (status == 200 && !strcmp(screen, "profile") && !profile_link_visible(&c, selection)) {
        status = 404;
    } else if (status == 200 && !strcmp(screen, "analytics") && !strcmp(selection, "channel")) {
        Id actual = 0;
        c.channel = integer(query(r, "c"));
        if (!channel_access(c.db, c.channel, actor->id, &actual, NULL) || actual != c.workspace) status = 404;
        else if (!channel_manage(&c)) status = 403;
    } else if (status == 200 && (!strcmp(screen, "settings") || !strcmp(screen, "analytics")) && !admin(&c)) {
        status = 403;
    }
    sqlite3_close(c.db);
    return status;
}
#endif

static const char *login_redirect(bare_request *r, const char *page)
{
    if (!strcmp(page, "/")) return "/login";
    static const char prefix[] = "/login?next=", hex[] = "0123456789ABCDEF";
    size_t len = strlen(page);
    char *url = bare_request_alloc(r, sizeof(prefix) + 3 * len);
    if (!url) return "/login";
    memcpy(url, prefix, sizeof(prefix) - 1);
    char *end = url + sizeof(prefix) - 1;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)page[i];
        *end++ = '%';
        *end++ = hex[c >> 4];
        *end++ = hex[c & 15];
    }
    *end = '\0';
    return url;
}

#ifdef APP_HTML
static bare_html_field social_preview(bare_request *r)
{
    const app_state *app=bare_request_app_context(r);
    const char *origin=app->origin ? app->origin : "";
    char url[512];
    snprintf(url,sizeof(url),"%s/assets/chat/social-preview.jpg",origin);
    const char *value=request_string(r,(bare_str){url,strlen(url)});
    return (bare_html_field){.name="social_preview",.value={value,strlen(value)}};
}
#endif

bare_response *home(bare_request *r)
{
    const char *key = param(r, "key");
    if (*key && (strlen(key) != 10 || strspn(key, "0123456789abcdef") != 10))
        return problem(r, 404, "Workspace unavailable.");
#ifdef APP_HTML
    const char *screen = param(r, "screen"), *selection = param(r, "selection");
    if (*key && !workspace_route_exists(screen, selection)) return problem(r, 404, "Page unavailable.");
#endif
    bare_status access = chat_authorize(r, BARE_SESSION);
    if (access != BARE_OK) {
        if (access != BARE_UNAUTHENTICATED) return problem(r, 503, "Super Simple Chat is temporarily unavailable.");
        bare_str query = bare_request_query(r);
        if (query.len > 2048 || (query.len && (memchr(query.data, '\n', query.len) || memchr(query.data, '\r', query.len) ||
            memchr(query.data, '\\', query.len))))
            query.len = 0;
        bare_str path = bare_request_path(r);
        char page[2306] = "/";
        if (path.len <= 256)
            snprintf(page, sizeof(page), "%.*s%s%.*s", (int)path.len, path.data, query.len ? "?" : "",
                     (int)query.len, query.data ? query.data : "");
        if (!enabled("CHAT_DEMO"))
            return bare_redirect(r, login_redirect(r, page));
        sqlite3 *db = chat_db(bare_request_app_context(r));
        Id demo = number(db, "SELECT id FROM users WHERE email='maya@studio.example' AND password IS NULL", "");
        bare_response *out = demo ? session(r, db, demo, page) : bare_redirect(r, login_redirect(r, page));
        sqlite3_close(db);
        return out;
    }
    const Actor *a = bare_request_actor(r);
#ifdef APP_HTML
    if (*key) {
        int status = workspace_page_status(r, a, key, screen, selection);
        if (status != 200) return problem(r, status, status == 403 ? "This page requires permission." : "Page unavailable.");
    }
    bare_html_field fields[] = {
        {.name = "csrf", .value = {a->csrf, 64}},
        social_preview(r),
        {.name = "reload", .trusted_html = true},
    };
    return render_page(r, "home", fields, sizeof(fields)/sizeof(*fields));
#else
    (void)a;
    return ok(r);
#endif
}

bare_response *login_page(bare_request *r)
{
#ifdef APP_HTML
    sqlite3 *db = chat_db(bare_request_app_context(r));
    if (!db) return problem(r, 503, "Super Simple Chat is temporarily unavailable.");
    bool first = !number(db, "SELECT count(*) FROM members", "");
    bool member_preview = local_demo(r) && demo_member(db);
    sqlite3_close(db);
    const char *invite = query(r, "invite");
    const app_state *app=bare_request_app_context(r);
    bool create = *invite || (!app->dedicated_workspace && (first || enabled("CHAT_OPEN_SIGNUP")));
    const char *title = create ? "Make yourself at home." : "Welcome back.";
    const char *setup = create ? "Create account" : "Sign in";
    const char *mode = create ? "register" : "login";
    const char *name =
        create ? "<label>Full name<input name=\"name\" autocomplete=\"name\" required maxlength=\"80\"></label>"
               : "";
    const char *sso_html =
        *get("CHAT_SSO_KEY")
            ? "<a class=\"login-sso\" href=\"/oauth2/start?rd=%2Fauth%2Fsso\">Continue with SSO</a>"
            : "";
    bare_html_field fields[] = {{.name = "title", .value = {title, strlen(title)}},
                                {.name = "action", .value = {setup, strlen(setup)}},
                                {.name = "intent", .value = {mode, strlen(mode)}},
                                {.name = "invite", .value = {invite, strlen(invite)}},
                                {.name = "name_field", .value = {name, strlen(name)}, .trusted_html = true},
                                {.name = "sso", .value = {sso_html, strlen(sso_html)}, .trusted_html = true},
                                {.name = "demo_member", .value = member_preview ? BARE_STR("<button type=\"button\" class=\"login-sso\" "
                                    "data-demo-member>Try the demo as a workspace member</button>") : BARE_STR(""), .trusted_html = true},
                                social_preview(r),
                                {.name = "reload", .trusted_html = true}};
    return render_page(r, "login", fields, sizeof(fields) / sizeof(*fields));
#else
    return problem(r, 404, "The browser build serves the sign-in page.");
#endif
}

static bool password_hash(const char *password, const char *salt, char out[65])
{
    unsigned char hash[32];
    static const char digits[] = "0123456789abcdef";
    if (PKCS5_PBKDF2_HMAC(password, -1, (const unsigned char *)salt, 32, 310000, EVP_sha256(), 32, hash) != 1)
        return false;
    for (size_t i = 0; i < sizeof(hash); i++) {
        out[2 * i] = digits[hash[i] >> 4];
        out[2 * i + 1] = digits[hash[i] & 15];
    }
    out[64] = 0;
    OPENSSL_cleanse(hash, sizeof(hash));
    return true;
}

static void initials_of(const char *name, char out[3])
{
    out[0] = isalpha((unsigned char)*name) ? (char)toupper((unsigned char)*name) : 'R';
    const char *last = strrchr(name, ' ');
    out[1] = last && isalpha((unsigned char)last[1]) ? (char)toupper((unsigned char)last[1]) : 0;
    out[2] = 0;
}

static bool email_ok(const char *email)
{
    const char *at = strchr(email, '@');
    return name_ok(email, 254) && at && at > email && at[1] && !strchr(at + 1, '@') && !strpbrk(email, " \t");
}

static bool accept_invite(sqlite3 *db, Id user, const char *email, const char *token)
{
    char digest[65];
    if (!bare_secret_digest((bare_str){token, strlen(token)}, digest))
        return false;
    sqlite3_stmt *s = sql(db,
                          "SELECT workspace_id,role,coalesce(channel_id,0) FROM invitations "
                          "WHERE token=? AND email=? AND expires>unixepoch() AND accepted IS NULL",
                          "ss", digest, email);
    bool found = s && sqlite3_step(s) == SQLITE_ROW;
    if (!found) {
        sqlite3_finalize(s);
        return false;
    }
    Id ws = sqlite3_column_int64(s, 0), channel = sqlite3_column_int64(s, 2);
    char role[16];
    snprintf(role, sizeof(role), "%s", col(s, 1));
    sqlite3_finalize(s);
    bool result =
        run_sql(db, "INSERT OR IGNORE INTO members(workspace_id,user_id,role) VALUES(?,?,?)", "iis", ws, user,
                role) &&
        (!channel || run_sql(db, "INSERT OR IGNORE INTO channel_members(channel_id,user_id) VALUES(?,?)", "ii",
                             channel, user)) &&
        run_sql(db, "UPDATE invitations SET accepted=unixepoch() WHERE token=?", "s", digest);
    if (result)
        audit(db, ws, user, "member.joined", email);
    return result;
}

static bool onboarding(sqlite3 *db, Id user, const char *name)
{
    char slug[17];
    if (!random_hex(slug, 8))
        return false;
    if (!run_sql(db, "INSERT INTO organizations(name) VALUES(?)", "s", name))
        return false;
    Id org = sqlite3_last_insert_rowid(db);
    if (!run_sql(db, "INSERT INTO workspaces(org_id,name,slug,color) VALUES(?,?,?,'harbor')", "iss", org, name, slug))
        return false;
    Id ws = sqlite3_last_insert_rowid(db);
    bool result =
        run_sql(db, "INSERT INTO members(workspace_id,user_id,role) VALUES(?,?,'owner')", "ii", ws, user) &&
        run_sql(db,
                "INSERT INTO channels(workspace_id,name,topic,kind,created_by,auto_join) VALUES"
                "(?1,'general','A place for everyone.','public',?2,1),"
                "(?1,'random','Off-topic conversations and everything in between.','public',?2,2)",
                "ii", ws, user);
    if (result)
        audit(db, ws, user, "workspace.created", name);
    return result;
}

static bool count_attempt(sqlite3 *db, bare_request *r, const char *email)
{
    char normalized[255], account[65], network[65];
    size_t len = strlen(email);
    for (size_t i = 0; i < len; i++)
        normalized[i] = (char)tolower((unsigned char)email[i]);
    normalized[len] = 0;
    sha(normalized, account);
    sha(request_string(r, bare_request_peer(r)), network);
    if (!run_sql(db, "BEGIN IMMEDIATE", ""))
        return false;
    bool allowed = number(db, "SELECT attempts FROM sign_in_limits WHERE key=? AND bucket=unixepoch()/300", "s",
                          account) < 14 &&
                   number(db, "SELECT attempts FROM sign_in_limits WHERE key=? AND bucket=unixepoch()/300", "s",
                          network) < 250;
    if (allowed)
        allowed =
            run_sql(db,
                    "INSERT INTO sign_in_limits(key,bucket) VALUES(?,unixepoch()/300),(?,unixepoch()/300) "
                    "ON CONFLICT(key,bucket) DO UPDATE SET attempts=attempts+1",
                    "ss", account, network) &&
            run_sql(db, "COMMIT", "");
    if (!allowed)
        run_sql(db, "ROLLBACK", "");
    return allowed;
}

bare_response *auth_write(bare_request *r)
{
    if (!strcmp(param(r,"intent"),"demo-member")) {
        if (!local_demo(r) || !bare_request_header(r,"Origin").len)
            return problem(r,404,"This sign-in action is unavailable.");
        sqlite3 *db=chat_db(bare_request_app_context(r));
        Id id=demo_member(db);
        bare_response *out=id ? session(r,db,id,NULL) : problem(r,404,"The demo member is unavailable.");
        sqlite3_close(db);
        return out;
    }
    Json *j = read_json(bare_request_body(r));
    const char *email = str(j, "email"), *password = str(j, "password"), *name = str(j, "name"),
               *invite = str(j, "invite");
    const char *intent = param(r, "intent");
    bool signup = !strcmp(intent, "register");
    if (!signup && strcmp(intent, "login")) {
        json_object_put(j);
        return problem(r, 404, "This sign-in action is unavailable.");
    }
    bool valid = email_ok(email) && strlen(password) <= 256 && strlen(password) >= (signup ? 10u : 1u) &&
                 (!signup || name_ok(name, 80));
    if (!valid) {
        json_object_put(j);
        return problem(r, 422, "Enter a valid email and password. New passwords need at least 10 characters.");
    }
    const app_state *app=bare_request_app_context(r);
    if (signup && app->dedicated_workspace && !*invite) {
        json_object_put(j);
        return problem(r,422,"An invitation is required to join this workspace.");
    }
    sqlite3 *db = chat_db(app);
    if (!db) {
        json_object_put(j);
        return problem(r, 503, "Sign-in is temporarily unavailable.");
    }
    if (!count_attempt(db, r, email)) {
        sqlite3_close(db);
        json_object_put(j);
        return problem(r, 429, "Too many sign-in attempts. Try again in a few minutes.");
    }
    char salt[33] = "00000000000000000000000000000000", hash[65], stored[98] = {0}, known[98] = {0};
    Id id = 0;
    if (!signup) {
        sqlite3_stmt *s = sql(db, "SELECT id,password FROM users WHERE email=?", "s", email);
        if (s && sqlite3_step(s) == SQLITE_ROW) {
            id = sqlite3_column_int64(s, 0);
            snprintf(known, sizeof(known), "%s", col(s, 1));
            if (strlen(known) == 97)
                memcpy(salt, known, 32);
        }
        sqlite3_finalize(s);
    } else if (!random_hex(salt, 16))
        valid = false;
    valid = valid && password_hash(password, salt, hash);
    if (valid)
        snprintf(stored, sizeof(stored), "%s:%s", salt, hash);
    if (signup && valid) {
        bool started = run_sql(db, "BEGIN IMMEDIATE", "");
        bool first = !number(db, "SELECT count(*) FROM members", "");
        char initials[3];
        initials_of(name, initials);
        if (started && (first || *invite || enabled("CHAT_OPEN_SIGNUP")) &&
            run_sql(db, "INSERT INTO users(email,name,initials,password) VALUES(?,?,?,?)", "ssss", email, name,
                    initials, stored)) {
            id = sqlite3_last_insert_rowid(db);
            if ((*invite ? accept_invite(db, id, email, invite) : onboarding(db, id, "My workspace")) &&
                run_sql(db, "COMMIT", "")) {
                bare_response *out = session(r, db, id, NULL);
                sqlite3_close(db);
                json_object_put(j);
                return out;
            }
        }
        if (started)
            run_sql(db, "ROLLBACK", "");
    } else if (valid && id && CRYPTO_memcmp(stored, known, 97) == 0) {
        bool accepted = !*invite;
        if (*invite && run_sql(db, "BEGIN IMMEDIATE", "")) {
            accepted = accept_invite(db, id, email, invite) && run_sql(db, "COMMIT", "");
            if (!accepted)
                run_sql(db, "ROLLBACK", "");
        }
        if (accepted) {
            bare_response *out = session(r, db, id, NULL);
            sqlite3_close(db);
            json_object_put(j);
            return out;
        }
    }
    sqlite3_close(db);
    json_object_put(j);
    return problem(r, signup ? 422 : 401,
                   signup ? "Check your invitation and email. You can sign in if you already have an account."
                          : "The email, password or invitation could not be verified.");
}

static bare_status proxy_identity(void *unused, bare_request *r, bare_verified_identity *id)
{
    (void)unused;
    const char *key = get("CHAT_SSO_KEY"), *issuer = get("CHAT_SSO_ISSUER");
    bare_str proof = bare_request_header(r, "X-Chat-Broker-Key");
    if (strlen(key) < 32 || !*issuer || proof.len != strlen(key) || CRYPTO_memcmp(proof.data, key, proof.len))
        return BARE_UNAUTHENTICATED;
    *id = (bare_verified_identity){.issuer = {issuer, strlen(issuer)},
                                   .subject = bare_request_header(r, "X-Chat-SSO-Subject"),
                                   .email = bare_request_header(r, "X-Chat-SSO-Email")};
    return BARE_OK;
}

bare_response *sso(bare_request *r)
{
    bare_verified_identity verified;
    const bare_identity_provider broker = {.get = proxy_identity};
    if (bare_identity_verify(&broker, r, &verified) != BARE_OK)
        return problem(r, 401, "The identity broker did not verify this request.");
    const char *issuer = request_string(r, verified.issuer), *subject = request_string(r, verified.subject),
               *email = request_string(r, verified.email);
    const char *domain = strrchr(email,'@');
    if (!email_ok(email) || (domain && !strcasecmp(domain,"@chat.invalid")))
        return problem(r, 422, "Your identity provider must share a verified email.");
    sqlite3 *db = chat_db(bare_request_app_context(r));
    if (!db || !run_sql(db, "BEGIN IMMEDIATE", "")) {
        sqlite3_close(db);
        return problem(r, 503, "Sign-in is temporarily unavailable.");
    }
    Id id = number(db, "SELECT id FROM users WHERE issuer=? AND subject=?", "ss", issuer, subject);
    if (!id) {
        run_sql(db, "UPDATE users SET issuer=?,subject=? WHERE email=? AND issuer IS NULL AND NOT EXISTS(SELECT 1 FROM bots WHERE user_id=users.id)", "sss", issuer,
                subject, email);
        id = number(db, "SELECT id FROM users WHERE issuer=? AND subject=?", "ss", issuer, subject);
    }
    Json *invites = rows(db,
                         "SELECT token,role,workspace_id,coalesce(channel_id,0) channel FROM invitations "
                         "WHERE email=? AND accepted IS NULL AND expires>unixepoch() ORDER BY expires",
                         "s", email);
    size_t count = json_object_array_length(invites);
    if (!id && count) {
        char initials[3], name[81];
        initials_of(email, initials);
        const char *at = strchr(email, '@');
        snprintf(name, sizeof(name), "%.*s", (int)(at - email), email);
        if (run_sql(db, "INSERT INTO users(email,name,initials,issuer,subject) VALUES(?,?,?,?,?)", "sssss",
                    email, name, initials, issuer, subject))
            id = sqlite3_last_insert_rowid(db);
    }
    bool accepted = id > 0;
    for (size_t i = 0; accepted && i < count; i++) {
        Json *invite = json_object_array_get_idx(invites, i);
        Id ws = val(invite, "workspace_id"), channel = val(invite, "channel");
        accepted =
            run_sql(db, "INSERT OR IGNORE INTO members(workspace_id,user_id,role) VALUES(?,?,?)", "iis", ws, id,
                    str(invite, "role")) &&
            (!channel || run_sql(db, "INSERT OR IGNORE INTO channel_members(channel_id,user_id) VALUES(?,?)",
                                 "ii", channel, id)) &&
            run_sql(db, "UPDATE invitations SET accepted=unixepoch() WHERE token=?", "s", str(invite, "token"));
        if (accepted)
            audit(db, ws, id, "member.joined_sso", email);
    }
    json_object_put(invites);
    bare_response *out = accepted && run_sql(db, "COMMIT", "")
                             ? session(r, db, id, "/")
                             : problem(r, 403, "Ask your workspace admin for an invitation.");
    sqlite3_close(db);
    return out;
}

bare_response *signout(bare_request *r)
{
    sqlite3 *db = chat_db(bare_request_app_context(r));
    char digest[65];
    if (bare_secret_digest(bare_request_cookie(r, "chat"), digest))
        run_sql(db, "DELETE FROM sessions WHERE token=?", "s", digest);
    sqlite3_close(db);
    bare_response *out = ok(r);
    bare_response_cookie(out, "chat", "", 0, secure(r));
    return out;
}
