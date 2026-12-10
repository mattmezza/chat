#include "chat.h"
#include "contracts.gen.h"
#include <arpa/inet.h>
#include "bare_identity.h"
#include "bare_mail.h"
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
static bool google_issuer(const char *issuer)
{
    return !strcmp(issuer,"https://accounts.google.com") || !strcmp(issuer,"accounts.google.com");
}

/* A loopback TCP peer, or none in the in-process test harness. */
static bool loopback_peer(const bare_request *r)
{
    bare_str peer=bare_request_peer(r);
    return !peer.len || (peer.len==9 && !memcmp(peer.data,"127.0.0.1",9)) || (peer.len==3 && !memcmp(peer.data,"::1",3));
}

static bool local_demo(bare_request *r)
{
    bare_str host=bare_request_header(r,"Host");
    const char *name=request_string(r,host);
    size_t len=name[0]=='[' && !strncmp(name,"[::1]",5) ? 5 : strcspn(name,":");
    if (name[len] && (name[len]!=':' || !name[len+1] || name[len+1+strspn(name+len+1,"0123456789")])) return false;
    return enabled("CHAT_DEMO") && bare_request_peer(r).len && loopback_peer(r) && ((len==9 && !memcmp(name,"127.0.0.1",9)) ||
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
        chat_close(db);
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
    chat_close(db);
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
    if (stored && !sqlite3_get_autocommit(db)) stored = run_sql(db,"COMMIT","");
    bare_response *response =
        stored ? (redirect ? bare_redirect(r, redirect) : ok(r)) : problem(r, 500, "Session could not be created.");
    if (stored) {
        bare_response_cookie(response, "chat", ticket.token, 2592000, secure(r));
        bare_response_header(response, "Cache-Control", "private, no-store");
    }
    bare_session_clear(&ticket);
    return response;
}

static bare_response *joined_session(bare_request *r, sqlite3 *db, Id user, Id workspace)
{
    bare_response *response = session(r,db,user,NULL);
    if (workspace) {
        char key[11], redirect[32];
        workspace_url_key(db,workspace,key);
        if (*key) {
            snprintf(redirect,sizeof(redirect),"/app/%s",key);
            bare_response_header(response,"X-Chat-Joined",redirect);
        }
    }
    return response;
}

static bool join_key(const char *key)
{
    return strlen(key) == 10 && strspn(key,"0123456789abcdef") == 10;
}

static bool token_digest(const char *token, char digest[65])
{
    return bare_secret_digest((bare_str){token,strlen(token)},digest);
}

/* The email and copyable codes identify one invitation. Both stop working
 * when it is accepted, replaced or revoked. */
#define INVITATION_TOKEN "(i.token=?1 OR i.invite_id=(SELECT invite_id FROM invitation_mail_links WHERE digest=?1))"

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
    chat_close(c.db);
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
    /* An optional-session route: bare ran chat_authorize and continues without an actor when signed out. */
    if (!bare_request_actor(r)) {
#ifdef APP_HTML
        if (*key && !strcmp(screen,"preferences") && bare_htmx_fragment(r))
            return problem(r,401,"Please sign in.");
#endif
        bare_str query = bare_request_query(r);
        if (query.len > 2048 || (query.len && (memchr(query.data, '\n', query.len) || memchr(query.data, '\r', query.len) ||
            memchr(query.data, '\\', query.len))))
            query.len = 0;
        bare_str path = bare_request_path(r);
        char page[2306] = "/";
        if (path.len <= 256)
            snprintf(page, sizeof(page), "%.*s%s%.*s", (int)path.len, path.data, query.len ? "?" : "",
                     (int)query.len, query.data ? query.data : "");
        /* Demo sign-in hands out the seeded owner's session, so keep it on loopback like local_demo. */
        if (!enabled("CHAT_DEMO") || !loopback_peer(r))
            return bare_redirect(r, login_redirect(r, page));
        sqlite3 *db = chat_db(bare_request_app_context(r));
        Id demo = number(db, "SELECT id FROM users WHERE email='maya@studio.example' AND password IS NULL", "");
        bare_response *out = demo ? session(r, db, demo, page) : bare_redirect(r, login_redirect(r, page));
        chat_close(db);
        return out;
    }
    const Actor *a = bare_request_actor(r);
#ifdef APP_HTML
    if (*key) {
        int status = workspace_page_status(r, a, key, screen, selection);
        if (status != 200) return problem(r, status, status == 403 ? "This page requires permission." : "Page unavailable.");
        if (!strcmp(screen,"preferences") && bare_htmx_fragment(r)) {
            bare_response *fragment = preferences_view(r);
            bare_htmx_vary(fragment);
            return fragment;
        }
    }
    bare_html_field fields[] = {
        {.name = "csrf", .value = {a->csrf, 64}},
        social_preview(r),
        {.name = "reload", .trusted_html = true},
    };
    bare_response *page = render_page(r, "home", fields, sizeof(fields)/sizeof(*fields));
    if (*key && !strcmp(screen,"preferences")) bare_htmx_vary(page);
    return page;
#else
    (void)a;
    return ok(r);
#endif
}

#ifdef APP_HTML
static void login_field(Buffer *b, const char *label, const char *name, const char *value, const char *attributes)
{
    bare_html_format(b, "<label><span>%s</span><input name=\"%s\" value=\"%s\" ", label, name, value);
    html_raw(b, attributes); /* Trusted attribute literals from login_page. */
    bare_html_raw(b, BARE_STR("></label>"));
}

static void login_hidden(Buffer *b, const char *name, const char *value)
{
    bare_html_format(b, "<input type=\"hidden\" name=\"%s\" value=\"%s\">", name, value);
}
#endif

bare_response *login_page(bare_request *r)
{
#ifdef APP_HTML
    const app_state *app = bare_request_app_context(r);
    sqlite3 *db = chat_db(app);
    if (!db) return problem(r,503,"Super Simple Chat is temporarily unavailable.");
    bool first = !app->dedicated_workspace && !number(db,"SELECT 1 FROM members LIMIT 1","");
    bool demo = local_demo(r) && demo_member(db);
    const char *view=query(r,"view"), *invite=query(r,"invite"), *join=query(r,"join"),
               *verify=query(r,"verify"), *reset=query(r,"reset");
    bool has_sso = strlen(get("CHAT_SSO_KEY"))>=32 && *get("CHAT_SSO_ISSUER");
    bool mail = account_mail_ready(app), unavailable = false, join_existing = false;
    const char *intent="login", *action="Sign in", *title="Welcome back.",
        *summary="Pick up the conversation where you left off.", *notice="";
    char digest[65], workspace[81]="", email[255]="", accepted_join[11]="", invitation[33]="";
    sqlite3_stmt *record = NULL;
    if (*reset) {
        if (token_digest(reset,digest) && number(db,"SELECT 1 FROM account_tokens WHERE token=? AND kind='reset' "
                "AND expires>unixepoch()","s",digest)) {
            title="Set a new password."; summary="Choose a password with at least 10 characters.";
            intent="reset"; action="Update password";
        } else {
            view="forgot";
            notice="This link expired or was already used. Request a new one below.";
        }
    } else if (*invite || *verify) {
        if (*invite && token_digest(invite,digest)) {
            record = sql(db,"SELECT w.name,i.email,u.id,i.invite_id FROM invitations i JOIN workspaces w ON w.id=i.workspace_id "
                "LEFT JOIN users u ON u.email=i.email WHERE " INVITATION_TOKEN " AND i.accepted IS NULL AND i.expires>unixepoch() "
                "AND (i.role<>'guest' OR i.channel_id IS NOT NULL)", "s",digest);
        } else if (*verify && token_digest(verify,digest)) {
            record = sql(db,"SELECT w.name,t.email,u.id,w.url_key FROM account_tokens t JOIN workspaces w ON w.id=t.workspace_id "
                "LEFT JOIN users u ON u.email=t.email WHERE t.token=? AND t.kind='join' AND t.expires>unixepoch()",
                "s",digest);
        }
        if (record && sqlite3_step(record)==SQLITE_ROW) {
            snprintf(workspace,sizeof(workspace),"%s",col(record,0));
            snprintf(email,sizeof(email),"%s",col(record,1));
            if (*verify) snprintf(accepted_join,sizeof(accepted_join),"%s",col(record,3));
            else snprintf(invitation,sizeof(invitation),"%s",col(record,3));
            join_existing=sqlite3_column_int64(record,2)!=0;
            title="Join your workspace.";
            summary=join_existing ? "Sign in with your existing account to join." : "Create your account to accept and get started.";
            action=join_existing ? "Sign in and join" : "Create account";
            intent=join_existing ? "login" : "register";
        } else {
            notice="This link expired, was revoked, or was already used.";
            summary="Ask a workspace admin for a fresh invitation or signup link.";
            unavailable=true;
        }
    } else if (*join) {
        if (join_key(join))
            record=sql(db,"SELECT w.name FROM workspaces w JOIN signup_rules s ON s.workspace_id=w.id "
                "WHERE w.url_key=? AND s.mode<>'invite'","s",join);
        if (record && sqlite3_step(record)==SQLITE_ROW) {
            snprintf(workspace,sizeof(workspace),"%s",col(record,0));
            if (mail) {
                title="Join your workspace."; summary="Enter your email address and we’ll send you a confirmation link.";
                intent="request-join"; action="Send confirmation link";
            } else if (has_sso) {
                title="Join your workspace."; summary="Sign in with your identity provider to join.";
                intent="sso-only";
            } else {
                notice="Email confirmation is unavailable. Ask a workspace admin for an invitation.";
                unavailable=true;
            }
        } else {
            notice="Signup is closed for this workspace. Ask a workspace admin for an invitation.";
            unavailable=true;
        }
    } else if (first || (!app->dedicated_workspace && enabled("CHAT_OPEN_SIGNUP") && !strcmp(view,"register"))) {
        title="Make yourself at home."; summary="Create an account to set up your first workspace.";
        action="Create account"; intent="register";
    }
    sqlite3_finalize(record);
    chat_close(db);
    if (!strcmp(view,"forgot")) {
        title="Reset your password."; summary="Enter your account email and we’ll send you a reset link.";
        intent="request-reset"; action="Send reset link";
        if (!mail) {
            notice="Password reset by email is unavailable. Contact your workspace administrator.";
            unavailable=true;
        }
    } else if (!strcmp(view,"invite") || !strcmp(view,"signup")) {
        title="Join a workspace.";
        summary="Paste the invitation link, code, or signup link shared by your workspace admin.";
        intent="use-invite"; action="Continue";
    } else if (!strcmp(query(r,"sso"),"invite")) {
        notice="Google or your identity provider returned an account that could not use the invitation. Open the invitation again and choose the account it was sent to, or ask for a new invitation.";
    } else if (!strcmp(query(r,"sso"),"email")) {
        notice="This provider could not verify your email address. If you use Google, choose a Gmail or Google Workspace account. You can also sign in with email.";
    } else if (!strcmp(query(r,"sso"),"access")) {
        notice="This account does not have access yet. Open an invitation or a workspace signup link before signing in.";
    } else if (!strcmp(query(r,"updated"),"1")) {
        notice="Password updated. Sign in with your new password.";
    }
    bool registering=!strcmp(intent,"register"), resetting=!strcmp(intent,"reset"), signing_in=!strcmp(intent,"login");
    bool request_mail=!strncmp(intent,"request-",8), use_invite=!strcmp(intent,"use-invite");
    Buffer body={0}, alternatives={0};
    bool has_form=!unavailable && strcmp(intent,"sso-only");
    if (has_form) {
        bare_html_format(&body,"<form class=\"auth-form\" id=\"login-form\" data-intent=\"%s\">",intent);
        if (*invite) login_hidden(&body,"invite",invite);
        if (*verify) login_hidden(&body,"verify",verify);
        if (*reset && resetting) login_hidden(&body,"reset",reset);
        if (*join && request_mail) login_hidden(&body,"join",join);
        if (use_invite)
            login_field(&body,"Signup link or invitation code","code","","required autocomplete=\"off\" maxlength=\"600\" spellcheck=\"false\"");
        else {
            if (registering)
                login_field(&body,"Full name","name","","required autocomplete=\"name\" maxlength=\"80\"");
            if (!resetting)
                login_field(&body,"Email address","email",email,*email ?
                    "type=\"email\" required readonly autocomplete=\"username\"" :
                    "type=\"email\" required autocomplete=\"username\" inputmode=\"email\" maxlength=\"254\"");
            if (!request_mail) {
                login_field(&body,resetting?"New password":"Password","password","",signing_in ?
                    "type=\"password\" required autocomplete=\"current-password\" maxlength=\"256\"" :
                    "type=\"password\" required autocomplete=\"new-password\" minlength=\"10\" maxlength=\"256\"");
                if (resetting) login_field(&body,"Confirm new password","confirm","",
                    "type=\"password\" required autocomplete=\"new-password\" minlength=\"10\" maxlength=\"256\"");
            }
        }
        if (signing_in)
            bare_html_format(&body,"<div class=\"auth-form-meta\"><a href=\"/login?view=forgot\">Forgot your password?</a></div>");
        bare_html_format(&body,"<p id=\"login-error\" class=\"form-error\" role=\"alert\" hidden></p>"
            "<button type=\"submit\" class=\"primary auth-submit\"><span>%s</span><span class=\"auth-spinner\" aria-hidden=\"true\"></span></button>"
            "</form><p id=\"login-confirmation\" class=\"auth-confirmation\" role=\"status\" hidden></p>",action);
    }

    if (has_sso && !unavailable && !resetting && !use_invite && strcmp(intent,"request-reset")) {
        const char *issuer=get("CHAT_SSO_ISSUER");
        const char *google=google_issuer(issuer) ? "Continue with Google" : "Continue with SSO";
        const char *suffix=*invitation ? invitation : *accepted_join ? accepted_join : join_key(join) ? join : "";
        const char *argument=*invitation?"%3Finvitation%3D":*suffix?"%3Fjoin%3D":"";
        if (has_form) bare_html_format(&alternatives,"<div class=\"auth-divider\"><span>or</span></div>");
        bare_html_format(&alternatives,"<a class=\"login-sso\" href=\"/oauth2/start?rd=%%2Fauth%%2Fsso%s%s\">%s</a>",
            argument,suffix,google);
    }
    if (demo)
        bare_html_format(&alternatives,"<button type=\"button\" class=\"login-sso\" data-demo-member>Try the demo as a workspace member</button>");
    bare_html_format(&alternatives,"<div class=\"auth-links\">");
    if (signing_in && !join_existing && !unavailable) {
        if (!app->dedicated_workspace && enabled("CHAT_OPEN_SIGNUP"))
            bare_html_format(&alternatives,"<a href=\"/login?view=register\">Create an account</a>");
        bare_html_format(&alternatives,"<a href=\"/login?view=signup\">Sign up or join a workspace</a>");
    } else bare_html_format(&alternatives,"<a href=\"/login\">Back to sign in</a>");
    bare_html_format(&alternatives,"</div>");

    const char *label=*workspace ? workspace : "Your workspace";
    bare_html_field fields[] = {{.name="title",.value={title,strlen(title)}},
        {.name="subtitle",.value={summary,strlen(summary)}},{.name="workspace",.value={label,strlen(label)}},
        {.name="notice",.value={notice,strlen(notice)}},
        {.name="form",.value={body.data,body.len},.trusted_html=true},
        {.name="alternatives",.value={alternatives.data,alternatives.len},.trusted_html=true},
        social_preview(r),{.name="reload",.trusted_html=true}};
    bare_response *response = !body.failed && !alternatives.failed ?
        render_page(r,"login",fields,sizeof(fields)/sizeof(*fields)) : problem(r,503,"Sign-in is temporarily unavailable.");
    clear(&body);
    clear(&alternatives);
    return response;
#else
    return problem(r,404,"The browser build serves the sign-in page.");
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

static Id accept_invite(sqlite3 *db, Id user, const char *email, const char *token)
{
    char digest[65];
    if (!token_digest(token,digest)) return 0;
    sqlite3_stmt *s = sql(db,"SELECT workspace_id,role,coalesce(channel_id,0),token FROM invitations i "
        "WHERE " INVITATION_TOKEN " AND email=?2 AND expires>unixepoch() AND accepted IS NULL "
        "AND (role<>'guest' OR channel_id IS NOT NULL)", "ss",digest,email);
    bool found = s && sqlite3_step(s)==SQLITE_ROW;
    if (!found) { sqlite3_finalize(s); return 0; }
    Id ws = sqlite3_column_int64(s,0), channel = sqlite3_column_int64(s,2);
    char role[16], stored[65];
    snprintf(role,sizeof(role),"%s",col(s,1));
    snprintf(stored,sizeof(stored),"%s",col(s,3));
    sqlite3_finalize(s);
    bool result=run_sql(db,"INSERT OR IGNORE INTO members(workspace_id,user_id,role) VALUES(?,?,?)","iis",ws,user,role) &&
        (!channel || run_sql(db,"INSERT OR IGNORE INTO channel_members(channel_id,user_id) VALUES(?,?)","ii",channel,user)) &&
        run_sql(db,"UPDATE invitations SET accepted=unixepoch() WHERE token=?","s",stored);
    if (result) audit(db,ws,user,"member.joined",email);
    return result ? ws : 0;
}

static Id accept_signup(sqlite3 *db, Id user, const char *email, const char *token)
{
    char digest[65];
    if (!token_digest(token,digest)) return 0;
    Id workspace=number(db,"SELECT workspace_id FROM account_tokens WHERE token=? AND kind='join' "
        "AND email=? AND expires>unixepoch()","ss",digest,email);
    if (!signup_allowed(db,workspace,email) || !run_sql(db,
            "INSERT OR IGNORE INTO members(workspace_id,user_id,role) VALUES(?,?,'member')","ii",workspace,user) ||
        !run_sql(db,"DELETE FROM account_tokens WHERE kind='join' AND email=? AND workspace_id=?","si",email,workspace) ||
        !run_sql(db,"DELETE FROM account_mail_requests WHERE kind='join' AND email=? AND workspace_id=?","si",email,workspace))
        return 0;
    audit(db,workspace,user,"member.joined_signup",email);
    return workspace;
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

#define COUNT_ATTEMPT "INSERT INTO sign_in_limits(key,bucket) VALUES(?,unixepoch()/300) " \
    "ON CONFLICT(key,bucket) DO UPDATE SET attempts=attempts+1"

/* A client on loopback or a private network is an internal client or a proxy missing from CHAT_TRUSTED_PROXIES. */
static bool private_client(bare_request *r)
{
    const char *peer=request_string(r,bare_request_client_ip(r));
    unsigned char a[16];
    if (!*peer) return true;
    if (inet_pton(AF_INET,peer,a)==1)
        return a[0]==10 || a[0]==127 || (a[0]==172 && (a[1]&0xf0)==16) || (a[0]==192 && a[1]==168);
    return inet_pton(AF_INET6,peer,a)==1 &&
        ((a[0]&0xfe)==0xfc || !memcmp(a,"\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\1",16));
}

static bool count_attempt(sqlite3 *db, bare_request *r, const char *email, const char *scope)
{
    char normalized[290], account[65], network[65];
    snprintf(normalized,sizeof(normalized),"%s:%s",scope,email);
    for (char *cursor=normalized; *cursor; ++cursor) *cursor=(char)tolower((unsigned char)*cursor);
    sha(normalized,account);
    /* Behind a trusted proxy the client address comes from X-Forwarded-For. An unlisted proxy gives every
     * request its own address, and one shared network bucket would let a single client block every sign-in:
     * count those attempts per account only. */
    bool shared=private_client(r);
    snprintf(normalized,sizeof(normalized),"%s:network:%s",scope,request_string(r,bare_request_client_ip(r)));
    sha(normalized,network);
    if (!run_sql(db,"BEGIN IMMEDIATE","")) return false;
    bool mail=!strcmp(scope,"mail");
    bool allowed=number(db,"SELECT attempts FROM sign_in_limits WHERE key=? AND bucket=unixepoch()/300","s",account) <
            (mail ? 3 : 14) &&
        (shared || number(db,"SELECT attempts FROM sign_in_limits WHERE key=? AND bucket=unixepoch()/300","s",network) <
            250);
    if (allowed)
        allowed=run_sql(db,COUNT_ATTEMPT,"s",account) && (shared || run_sql(db,COUNT_ATTEMPT,"s",network)) &&
            run_sql(db,"COMMIT","");
    if (!allowed) run_sql(db,"ROLLBACK","");
    return allowed;
}

static bare_response *ask_for_account_mail(bare_request *r, const auth_input *j, bool join)
{
    const app_state *app=bare_request_app_context(r);
    const char *email=request_string(r,j->email), *key=request_string(r,j->join);
    if (!account_email(email) || !bare_mail_address((bare_str){email,strlen(email)}) || (join && !join_key(key)))
        return problem(r,422,"Enter a valid email address.");
    if (!account_mail_ready(app)) return problem(r,503,"Email delivery is unavailable. Contact your workspace administrator.");
    sqlite3 *db=chat_db(app);
    if (!db) return problem(r,503,"Sign-in is temporarily unavailable.");
    bool allowed=count_attempt(db,r,email,"mail");
    Id workspace=join ? number(db,"SELECT id FROM workspaces WHERE url_key=?","s",key) : 0;
    chat_close(db);
    if (!allowed) return problem(r,429,"Too many requests. Try again in a few minutes.");
    if ((!join || workspace) && !account_mail_enqueue(app,r,join?"join":"reset",email,workspace))
        return problem(r,503,"Email delivery is temporarily unavailable. Try again shortly.");
    return ok(r);
}

static bool new_password(const char *password, char stored[98])
{
    char salt[33], hash[65];
    if (!random_hex(salt,16) || !password_hash(password,salt,hash)) return false;
    snprintf(stored,98,"%s:%s",salt,hash);
    OPENSSL_cleanse(hash,sizeof(hash));
    return true;
}

static bare_response *reset_password(bare_request *r, const auth_input *j)
{
    const char *password=request_string(r,j->password), *token=request_string(r,j->reset);
    if (strlen(password)<10 || strlen(password)>256 || strcmp(password,request_string(r,j->confirm)))
        return problem(r,422,"Enter matching passwords with at least 10 characters.");
    char digest[65], stored[98];
    if (!token_digest(token,digest)) return problem(r,422,"This password reset link is unavailable.");
    sqlite3 *db=chat_db(bare_request_app_context(r));
    if (!db) return problem(r,503,"Sign-in is temporarily unavailable.");
    bool allowed=count_attempt(db,r,token,"reset");
    Id user=allowed ? number(db,"SELECT u.id FROM users u JOIN account_tokens t ON t.email=u.email "
        "WHERE t.token=? AND t.kind='reset' AND t.expires>unixepoch() AND u.password IS NOT NULL","s",digest) : 0;
    bool changed=user && new_password(password,stored) && run_sql(db,"BEGIN IMMEDIATE","") &&
        run_sql(db,"UPDATE users SET password=? WHERE id=? AND password IS NOT NULL AND "
            "EXISTS(SELECT 1 FROM account_tokens t WHERE t.token=? AND t.kind='reset' "
            "AND t.email=users.email AND t.expires>unixepoch())","sis",stored,user,digest) &&
        sqlite3_changes(db) == 1 &&
        run_sql(db,"DELETE FROM account_tokens WHERE kind='reset' AND email=(SELECT email FROM users WHERE id=?)","i",user) &&
        run_sql(db,"DELETE FROM account_mail_requests WHERE kind='reset' AND email=(SELECT email FROM users WHERE id=?)","i",user) &&
        run_sql(db,"DELETE FROM sessions WHERE user_id=?","i",user) && run_sql(db,"COMMIT","");
    OPENSSL_cleanse(stored,sizeof(stored));
    chat_close(db);
    return changed ? ok(r) : problem(r,allowed ? 422 : 429,allowed ?
        "This password reset link expired or was already used." : "Too many requests. Try again in a few minutes.");
}

static bare_response *login_or_register(bare_request *r, const auth_input *j, bool signup)
{
    const char *email=request_string(r,j->email), *password=request_string(r,j->password),
               *name=request_string(r,j->name), *invite=request_string(r,j->invite), *verify=request_string(r,j->verify);
    if (!account_email(email) || strlen(password)>256 || strlen(password)<(signup?10u:1u) ||
        (signup && !name_ok(name,80)) || (*invite && *verify))
        return problem(r,422,"Enter a valid email and password. New passwords need at least 10 characters.");
    const app_state *app=bare_request_app_context(r);
    if (signup && app->dedicated_workspace && !*invite && !*verify)
        return problem(r,422,"Use an invitation or a workspace signup link.");
    sqlite3 *db=chat_db(app);
    if (!db) return problem(r,503,"Sign-in is temporarily unavailable.");
    if (!count_attempt(db,r,email,"password")) {
        chat_close(db);
        return problem(r,429,"Too many sign-in attempts. Try again in a few minutes.");
    }
    Id user=0, workspace=0;
    char salt[33]="00000000000000000000000000000000", hash[65], stored[98]={0}, known[98]={0};
    bare_response *result=NULL;
    if (signup && new_password(password,stored) && run_sql(db,"BEGIN IMMEDIATE","")) {
        bool first=!number(db,"SELECT 1 FROM members LIMIT 1","");
        char initials[3];
        initials_of(name,initials);
        if ((first || *invite || *verify || enabled("CHAT_OPEN_SIGNUP")) &&
            run_sql(db,"INSERT INTO users(email,name,initials,password) VALUES(?,?,?,?)","ssss",email,name,initials,stored)) {
            user=sqlite3_last_insert_rowid(db);
            if (*invite) workspace=accept_invite(db,user,email,invite);
            else if (*verify) workspace=accept_signup(db,user,email,verify);
            if ((*invite || *verify) ? workspace!=0 : onboarding(db,user,"My workspace"))
                result=joined_session(r,db,user,workspace);
        }
    } else if (!signup) {
        sqlite3_stmt *s=sql(db,"SELECT id,password FROM users WHERE email=?","s",email);
        if (s && sqlite3_step(s)==SQLITE_ROW) {
            user=sqlite3_column_int64(s,0);
            snprintf(known,sizeof(known),"%s",col(s,1));
            if (strlen(known)==97) memcpy(salt,known,32);
        }
        sqlite3_finalize(s);
        if (password_hash(password,salt,hash)) {
            snprintf(stored,sizeof(stored),"%s:%s",salt,hash);
            if (user && CRYPTO_memcmp(stored,known,97)==0 && run_sql(db,"BEGIN IMMEDIATE","") &&
                number(db,"SELECT 1 FROM users WHERE id=? AND password=?","is",user,known)) {
                if (*invite) workspace=accept_invite(db,user,email,invite);
                else if (*verify) workspace=accept_signup(db,user,email,verify);
                if ((!*invite && !*verify) || workspace) result=joined_session(r,db,user,workspace);
            }
        }
    }
    OPENSSL_cleanse(hash,sizeof(hash));
    OPENSSL_cleanse(stored,sizeof(stored));
    OPENSSL_cleanse(known,sizeof(known));
    chat_close(db);
    return result ? result : problem(r,signup ? 422 : 401,signup ?
        "Check your invitation or signup link and email. Sign in if you already have an account." :
        "The email, password or link could not be verified.");
}

bare_response *auth_write(bare_request *r)
{
    const char *intent=param(r,"intent");
    if (!bare_request_header(r,"Origin").len)
        return problem(r,403,"An origin header is required for this sign-in action.");
    if (!strcmp(intent,"demo-member")) {
        if (!local_demo(r)) return problem(r,404,"This sign-in action is unavailable.");
        sqlite3 *db=chat_db(bare_request_app_context(r));
        Id user=demo_member(db);
        bare_response *result=user ? session(r,db,user,NULL) : problem(r,404,"The demo member is unavailable.");
        chat_close(db);
        return result;
    }
    bare_str type=bare_request_header(r,"Content-Type");
    if (type.len<16 || strncasecmp(type.data,"application/json",16) || (type.len>16 && type.data[16]!=';'))
        return problem(r,415,"Use a JSON request for this sign-in action.");
    bool mail=!strncmp(intent,"request-",8), reset=!strcmp(intent,"reset");
    auth_input j;
    if (auth_input_bind(r,&j)!=BARE_OK)
        return problem(r,422,mail ? "Enter a valid email address." : reset ?
            "Enter matching passwords with at least 10 characters." :
            "Enter a valid email and password. New passwords need at least 10 characters.");
    if (!strcmp(intent,"request-reset")) return ask_for_account_mail(r,&j,false);
    if (!strcmp(intent,"request-join")) return ask_for_account_mail(r,&j,true);
    if (reset) return reset_password(r,&j);
    if (!strcmp(intent,"login") || !strcmp(intent,"register")) return login_or_register(r,&j,!strcmp(intent,"register"));
    return problem(r,404,"This sign-in action is unavailable.");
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

static bare_response *sso_denied(bare_request *r, const char *reason, int status, const char *message)
{
#ifdef APP_HTML
    if (document_requested(r)) {
        char location[48];
        snprintf(location,sizeof(location),"/login?sso=%s",reason);
        bare_response *response=bare_redirect(r,location);
        bare_response_header(response,"Cache-Control","private, no-store");
        return response;
    }
#else
    (void)reason;
#endif
    return problem(r,status,message);
}

bare_response *sso(bare_request *r)
{
    bare_verified_identity verified;
    const bare_identity_provider broker = {.get = proxy_identity};
    if (bare_identity_verify(&broker, r, &verified) != BARE_OK)
        return problem(r, 401, "The identity broker did not verify this request.");
    const char *issuer = request_string(r, verified.issuer), *subject = request_string(r, verified.subject),
               *email = request_string(r, verified.email);
    if (!account_email(email))
        return sso_denied(r,"email",422,"Your identity provider must share a verified email.");
    /* The email links and admits accounts, so every issuer must vouch for it, not only Google. */
    bool confirmed=matching(bare_request_header(r,"X-Chat-SSO-Email-Verified"),"true");
    char gmail[255]="";
    if (!confirmed && !google_issuer(issuer))
        return sso_denied(r,"email",403,"Your identity provider must share a verified email.");
    if (google_issuer(issuer)) {
        const char *domain=strrchr(email,'@')+1;
        const char *hosted=request_string(r,bare_request_header(r,"X-Chat-SSO-Hosted-Domain"));
        bool gmail_domain=!strcasecmp(domain,"gmail.com");
        if (!confirmed || (!gmail_domain && (!*hosted || strcasecmp(domain,hosted))))
            return sso_denied(r,"email",403,"Use an account hosted by Gmail or Google Workspace, or sign in with email.");
        /* Gmail routes dotted and plus-tagged addresses to the same mailbox.
         * This rule only applies to admission through a verified Gmail identity. */
        if (gmail_domain) {
            size_t at=0;
            for (const char *p=email;p<domain-1 && *p!='+';p++)
                if (*p!='.') gmail[at++]=(char)tolower((unsigned char)*p);
        }
    }
    sqlite3 *db = chat_db(bare_request_app_context(r));
    if (!db || !run_sql(db, "BEGIN IMMEDIATE", "")) {
        chat_close(db);
        return problem(r, 503, "Sign-in is temporarily unavailable.");
    }
    const char *key=query(r,"join"), *invitation=query(r,"invitation");
    Id workspace=join_key(key) ? number(db,"SELECT id FROM workspaces WHERE url_key=?","s",key) : 0;
    Json *invites = rows(db,
        "SELECT token,role,workspace_id,coalesce(channel_id,0) channel FROM invitations "
        "WHERE (email=?1 OR gmail_mailbox=nullif(?2,'')) AND accepted IS NULL AND expires>unixepoch() "
        "AND (role<>'guest' OR channel_id IS NOT NULL) AND (?3='' OR invite_id=?3) "
        "AND (?4='' OR workspace_id=?5) ORDER BY email=?1 COLLATE NOCASE DESC,expires",
        "ssssi",email,gmail,invitation,key,workspace);
    size_t count = json_object_array_length(invites);
    bool may_join=!*invitation && signup_allowed_identity(db,workspace,email,gmail);
    Id id = number(db, "SELECT id FROM users WHERE issuer=? AND subject=?", "ss", issuer, subject);
    if (!id) {
        run_sql(db, "UPDATE users SET issuer=?,subject=? WHERE email=? AND issuer IS NULL AND NOT EXISTS(SELECT 1 FROM bots WHERE user_id=users.id)", "sss", issuer,
                subject, email);
        id = number(db, "SELECT id FROM users WHERE issuer=? AND subject=?", "ss", issuer, subject);
    }
    if (!id && (count || may_join)) {
        char initials[3], name[81];
        initials_of(email, initials);
        const char *at = strchr(email, '@');
        snprintf(name, sizeof(name), "%.*s", (int)(at - email), email);
        if (run_sql(db, "INSERT INTO users(email,name,initials,issuer,subject) VALUES(?,?,?,?,?)", "sssss",
                    email, name, initials, issuer, subject))
            id = sqlite3_last_insert_rowid(db);
    }
    bool accepted=id>0 && (*invitation ? count>0 : count>0 || may_join ||
        number(db,"SELECT 1 FROM members WHERE user_id=? AND (?='' OR workspace_id=?)","isi",id,key,workspace));
    if (accepted && may_join) {
        accepted=run_sql(db,"INSERT OR IGNORE INTO members(workspace_id,user_id,role) VALUES(?,?,'member')","ii",workspace,id);
        if (accepted && sqlite3_changes(db)) audit(db,workspace,id,"member.joined_sso",email);
    }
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
        if (*invitation) workspace=ws;
    }
    json_object_put(invites);
    char redirect[32]="/";
    if (workspace) {
        char destination[11]="";
        workspace_url_key(db,workspace,destination);
        if (*destination) snprintf(redirect,sizeof(redirect),"/app/%s",destination);
    }
    bare_response *out = accepted ? session(r,db,id,redirect) :
        sso_denied(r,*invitation?"invite":"access",403,*invitation?
            "Open the invitation again and sign in with the email it was sent to.":
            "Ask your workspace admin for an invitation or signup link.");
    chat_close(db);
    return out;
}

bare_response *signout(bare_request *r)
{
    sqlite3 *db = chat_db(bare_request_app_context(r));
    char digest[65];
    if (bare_secret_digest(bare_request_cookie(r, "chat"), digest))
        run_sql(db, "DELETE FROM sessions WHERE token=?", "s", digest);
    chat_close(db);
    bare_response *out = ok(r);
    bare_response_cookie(out, "chat", "", 0, secure(r));
    return out;
}
