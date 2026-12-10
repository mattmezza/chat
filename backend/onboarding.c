#include "chat.h"
#include "bare_jobs.h"
#include "bare_mail.h"
#include <openssl/crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bare_str bytes(const char *s) { return (bare_str){s, strlen(s)}; }

bool account_email(const char *email)
{
    const char *at = strchr(email,'@');
    return name_ok(email,254) && at && at != email && at[1] && !strchr(at+1,'@') &&
        strcasecmp(at,"@chat.invalid") && !strpbrk(email," \t");
}

static bool domain_name(const char *domain)
{
    if (strlen(domain) > 253 || !strchr(domain, '.')) return false;
    for (const char *label = domain; ; ) {
        size_t length = strcspn(label, ".");
        if (!length || length > 63 || label[0] == '-' || label[length - 1] == '-' ||
            strspn(label,"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-") != length) return false;
        if (!label[length]) return true;
        label += length + 1;
    }
}

bool signup_link_key(const char *token)
{
    size_t length=strlen(token);
    return (length==10 || length==32) && strspn(token,"0123456789abcdef")==length;
}

sqlite3_stmt *signup_link(sqlite3 *db, const char *token)
{
    return signup_link_key(token) ? sql(db,"SELECT l.id,l.workspace_id,w.name,s.mode FROM signup_links l "
        "JOIN workspaces w ON w.id=l.workspace_id JOIN signup_rules s ON s.workspace_id=l.workspace_id "
        "WHERE l.token=? AND l.revoked=0 AND s.mode<>'invite'","s",token) : NULL;
}

Id signup_link_create(Context *c, const char *name)
{
    char token[33];
    if (!name_ok(name,80) || !random_hex(token,16) || !run_sql(c->db,
        "INSERT INTO signup_links(workspace_id,name,token) VALUES(?,trim(?),?)","iss",c->workspace,name,token))
        return 0;
    return sqlite3_last_insert_rowid(c->db);
}

bool signup_link_change(Context *c, Id link, bool regenerate)
{
    char token[33];
    bool changed=regenerate ? random_hex(token,16) && run_sql(c->db,
        "UPDATE signup_links SET token=?,revoked=0 WHERE workspace_id=? AND id=?","sii",token,c->workspace,link) :
        run_sql(c->db,"UPDATE signup_links SET revoked=1 WHERE workspace_id=? AND id=? AND revoked=0","ii",c->workspace,link);
    return changed && sqlite3_changes(c->db)==1 &&
        run_sql(c->db,"DELETE FROM account_tokens WHERE signup_link_id=?","i",link) &&
        run_sql(c->db,"DELETE FROM account_mail_requests WHERE signup_link_id=?","i",link);
}

bool signup_policy_save(Context *c, const char *mode, const char *domain, const char *list)
{
    bool by_domain = !strcmp(mode, "domain"), by_list = !strcmp(mode, "list"), open = !strcmp(mode, "public");
    if (*domain == '@') domain++;
    if ((!by_domain && !by_list && !open && strcmp(mode,"invite")) || (by_domain && !domain_name(domain)) ||
        (by_list && (strlen(list) > 120000 || !*list))) return false;
    bool closing_public=!open && number(c->db,"SELECT 1 FROM signup_rules WHERE workspace_id=? AND mode='public'",
        "i",c->workspace);
    bool saved = run_sql(c->db, "INSERT INTO signup_rules(workspace_id,mode,domain) VALUES(?,?,lower(?)) "
        "ON CONFLICT(workspace_id) DO UPDATE SET mode=excluded.mode,domain=excluded.domain",
        "iss",c->workspace,mode,by_domain ? domain : "") &&
        run_sql(c->db, "DELETE FROM signup_emails WHERE workspace_id=?", "i", c->workspace);
    if (saved && closing_public)
        saved=run_sql(c->db,"DELETE FROM account_tokens WHERE kind='join' AND workspace_id=?","i",c->workspace) &&
            run_sql(c->db,"DELETE FROM account_mail_requests WHERE kind='join' AND workspace_id=?","i",c->workspace);
    if (saved && strcmp(mode,"invite") && !number(c->db,"SELECT 1 FROM signup_links WHERE workspace_id=? LIMIT 1","i",c->workspace))
        saved=signup_link_create(c,"Default signup link")!=0;
    if (!saved || !by_list) return saved;
    char *addresses = strdup(list);
    if (!addresses) return false;
    unsigned count = 0;
    char *iterator = NULL;
    for (char *line = strtok_r(addresses, "\r\n,", &iterator); saved && line; line = strtok_r(NULL, "\r\n,", &iterator)) {
        line += strspn(line, " \t");
        size_t end = strlen(line);
        while (end && (line[end - 1] == ' ' || line[end - 1] == '\t')) line[--end] = '\0';
        if (*line)
            saved = ++count <= 2000 && account_email(line) && bare_mail_address(bytes(line)) &&
                run_sql(c->db,"INSERT OR IGNORE INTO signup_emails(workspace_id,email) VALUES(?,lower(?))","is",c->workspace,line);
    }
    free(addresses);
    return saved && count != 0;
}

bool signup_allowed_identity(sqlite3 *db, Id workspace, const char *email, const char *mailbox)
{
    const char *at = strrchr(email, '@');
    if (!workspace || !at) return false;
    return number(db,"SELECT 1 FROM signup_rules s WHERE s.workspace_id=?1 AND "
        "((s.mode='domain' AND s.domain=?2 COLLATE NOCASE) OR (s.mode='list' AND EXISTS "
        "(SELECT 1 FROM signup_emails a WHERE a.workspace_id=s.workspace_id AND a.email=?3)))",
        "iss",workspace,at + 1,email) ||
        (*mailbox && number(db,"SELECT 1 FROM signup_emails a JOIN signup_rules s "
            "ON s.workspace_id=a.workspace_id WHERE a.workspace_id=? AND s.mode='list' AND a.gmail_mailbox=?",
            "is",workspace,mailbox));
}

bool signup_allowed(sqlite3 *db, Id workspace, const char *email)
{
    return (workspace && account_email(email) && number(db,
        "SELECT 1 FROM signup_rules WHERE workspace_id=? AND mode='public'","i",workspace)) ||
        signup_allowed_identity(db,workspace,email,"");
}

bool account_mail_ready(const app_state *app)
{
    const char *from = getenv("CHAT_MAIL_FROM"), *smtp = getenv("CHAT_SMTP_URL");
    const char *origin = app->origin ? app->origin : "";
    size_t scheme = !strncmp(origin,"https://",8) ? 8 : !strncmp(origin,"http://",7) ? 7 : 0;
    return smtp && *smtp && from && bare_mail_address(bytes(from)) && scheme && origin[scheme] &&
        !strpbrk(origin + scheme, "/?#@, \t\r\n") && strlen(origin) < 280;
}

static const char *accent(const char *color)
{
    const char *const colors[][2] = {{"violet","#5e32b1"},{"ocean","#224d91"},{"rose","#8f2e65"},{"forest","#1d6044"},
        {"plum","#65337e"},{"teal","#155f66"},{"amber","#753e13"},{"slate","#3b4b70"}};
    for (size_t i = 0; i < sizeof(colors)/sizeof(*colors); i++)
        if (!strcmp(color,colors[i][0])) return colors[i][1];
    return "#2044b0";
}

static bool send_account_mail(const app_state *app, const char *to, const char *workspace, const char *color,
                              const char *inviter, const char *kind, const char *token)
{
    if (!account_mail_ready(app) || !account_email(to) || !bare_mail_address(bytes(to))) return false;
    const bare_curl_endpoint connection = {.endpoint=getenv("CHAT_SMTP_URL"),.username=getenv("CHAT_SMTP_USER"),
        .password=getenv("CHAT_SMTP_PASSWORD"),.ca_file=getenv("CHAT_SMTP_CA_FILE"),.timeout_ms=3500};
    bare_mail_driver driver;
    if (bare_curl_smtp(&connection,&driver) != BARE_OK) return false;
    bool reset = !strcmp(kind,"reset"), invited = !strcmp(kind,"invite");
    char url[430];
    snprintf(url,sizeof(url),"%s/login?%s=%s", app->origin, !strcmp(kind,"join") ? "verify" : kind, token);
    const bare_mail_template template = {
        .subject=reset ? BARE_STR("Reset your Super Simple Chat password") :
            invited ? BARE_STR("{{inviter}} invited you to {{workspace}}") : BARE_STR("Confirm your email for {{workspace}}"),
        .text=BARE_STR("{{heading}}\n\n{{why}}\n\n{{action}}\n{{url}}\n\n{{expiry}}\n{{ignore}}\n\n"
            "Open Super Simple Chat\n{{origin}}/\n\nThis email was sent to {{email}} by Super Simple Chat.\n"),
        .html=BARE_STR("<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
            "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\"><title>{{heading}}</title></head>"
            "<body style=\"margin:0;background:#f0f3f9;color:#1b2b47;font:16px/1.6 Arial,sans-serif\">"
            "<table role=\"presentation\" width=\"100%\" cellspacing=\"0\"><tr><td align=\"center\" style=\"padding:32px 12px\">"
            "<table role=\"presentation\" width=\"100%\" cellspacing=\"0\" style=\"max-width:560px;background:#fff;"
            "border:1px solid #dfe6f3;border-radius:20px\"><tr><td style=\"border-radius:19px 19px 0 0;background:{{accent}};"
            "color:#fff;padding:22px 28px;font-size:17px;font-weight:bold\">{{workspace}}</td></tr>"
            "<tr><td style=\"padding:24px 28px 30px\"><h1 style=\"font-size:27px;line-height:1.2;margin:0 0 16px\">{{heading}}</h1>"
            "<p>{{why}}</p><table role=\"presentation\" cellspacing=\"0\"><tr><td bgcolor=\"{{accent}}\" "
            "style=\"border-radius:9px\"><a href=\"{{url}}\" style=\"display:inline-block;color:white;padding:11px 20px;"
            "text-decoration:none;font-weight:bold\">{{action}}</a></td></tr></table><p>{{expiry}} {{ignore}}</p>"
            "<p style=\"font-size:13px;border-top:1px solid #dfe6f3;padding-top:16px;color:#51627a\">"
            "<a href=\"{{origin}}/\" style=\"color:{{accent}};font-weight:bold\">Open Super Simple Chat</a><br>"
            "This email was sent to {{email}} by Super Simple Chat.</p></td></tr></table></td></tr></table></body></html>")
    };
    char explanation[400];
    if (invited) snprintf(explanation, sizeof(explanation), "%s invited you to join %s on Super Simple Chat.", inviter, workspace);
    else if (reset) snprintf(explanation, sizeof(explanation), "Someone requested a password reset for your account.");
    else snprintf(explanation, sizeof(explanation), "Confirm that this email address belongs to you to join %s.", workspace);
    const bare_template_field fields[] = {
        {.name="heading",.value=bytes(reset?"Set a new password":invited?"You’re invited":"Confirm your email")},
        {.name="workspace",.value=bytes(workspace)}, {.name="inviter",.value=bytes(inviter)},
        {.name="accent",.value=bytes(accent(color))}, {.name="url",.value=bytes(url)}, {.name="why",.value=bytes(explanation)},
        {.name="action",.value=bytes(reset?"Reset password":invited?"Accept invitation":"Continue to signup")},
        {.name="expiry",.value=bytes(reset?"The link expires in 30 minutes.":invited?"The invitation expires in seven days.":
            "The link expires in 60 minutes.")},
        {.name="ignore",.value=bytes(invited?"If this invitation was unexpected, you can ignore it.":
            "If you didn’t request this email, you can ignore it.")},
        {.name="email",.value=bytes(to)}, {.name="origin",.value=bytes(app->origin)}
    };
    bare_mail_content content = {0};
    if (bare_mail_render(&template,fields,sizeof(fields)/sizeof(*fields),&content) != BARE_OK) return false;
    const bare_mail mail = {.from=bytes(getenv("CHAT_MAIL_FROM")),.to=bytes(to),.subject=content.subject,
        .body=content.text,.html=content.html};
    bool sent = bare_mail_send(&driver,NULL,&mail) == BARE_OK;
    bare_mail_content_destroy(&content);
    return sent;
}

bool invitation_mail_deliver(const app_state *app, const char *id)
{
    bare_tx *tx;
    sqlite3 *db=db_begin(app,true,&tx);
    if (!db) return false;
    Json *details=rows(db,"SELECT i.email,i.mail_inviter,w.name,w.color FROM invitations i "
        "JOIN workspaces w ON w.id=i.workspace_id WHERE i.invite_id=? AND i.mail_status='queued' "
        "AND i.accepted IS NULL AND i.expires>unixepoch() AND (i.role<>'guest' OR i.channel_id IS NOT NULL)","s",id);
    Json *row=json_object_array_get_idx(details,0);
    bool delivered=!row, linked=false;
    char token[65], digest[65];
    if (row && random_hex(token,32)) {
        /* A relay retry can mint another delivery link. All links are invalidated
         * together when the invitation is accepted, replaced, revoked or expires. */
        sha(token,digest);
        delivered=run_sql(db,"INSERT INTO invitation_mail_links(digest,invite_id) SELECT ?,invite_id FROM invitations "
            "WHERE invite_id=? AND mail_status='queued' AND accepted IS NULL AND expires>unixepoch()","ss",digest,id);
        linked=delivered && sqlite3_changes(db)>0;
        delivered=db_end(tx,delivered);
    } else db_end(tx,false);
    /* The link commits before the mail goes out, and the status is recorded after it. */
    if (delivered && linked)
        delivered=send_account_mail(app,str(row,"email"),str(row,"name"),str(row,"color"),str(row,"mail_inviter"),"invite",token) &&
            (db=db_begin(app,true,&tx)) &&
            db_end(tx,run_sql(db,"UPDATE invitations SET mail_status='sent' WHERE invite_id=? AND mail_status='queued'","s",id));
    OPENSSL_cleanse(token,sizeof(token));
    json_object_put(details);
    return delivered;
}

bool account_mail_enqueue(const app_state *app, bare_request *r, const char *email, const char *key)
{
    char id[33];
    if (!random_hex(id,16)) return false;
    bare_tx *tx = NULL;
    bare_status status = bare_request_tx(r,app->db,true,&tx);
    if (status != BARE_OK) return false;
    Id link=0, workspace=0;
    if (key) {
        sqlite3_stmt *record=signup_link(bare_tx_sqlite(tx),key);
        if (record && sqlite3_step(record)==SQLITE_ROW) {
            link=sqlite3_column_int64(record,0);
            workspace=sqlite3_column_int64(record,1);
        }
        sqlite3_finalize(record);
        if (!link) {
            request_close(r);
            return true;
        }
    }
    const bare_value fields[] = {bare_text(bytes(id)),bare_text(bytes(key?"join":"reset")),bare_text(bytes(email)),
        bare_i64(workspace),bare_i64(link)};
    status = bare_tx_exec(tx,"INSERT INTO account_mail_requests(id,kind,email,workspace_id,signup_link_id) "
        "VALUES(?,?,?,nullif(?,0),nullif(?,0))",
        fields,sizeof(fields)/sizeof(*fields),NULL);
    if (status == BARE_OK) {
        const bare_job_input job = {.kind=BARE_STR("account_mail"),.payload=bytes(id),.locale=BARE_STR("en"),.max_attempts=3};
        status = bare_job_enqueue(tx,&job);
    }
    if (status == BARE_OK) return request_commit(r);
    request_close(r);
    return false;
}

bool account_mail_deliver(const app_state *app, const char *id)
{
    bare_tx *tx;
    sqlite3 *db = db_begin(app,true,&tx);
    if (!db) return false;
    Json *request = rows(db,"SELECT r.kind,r.email,r.workspace_id,r.signup_link_id,w.name,w.color FROM account_mail_requests r "
        "LEFT JOIN workspaces w ON w.id=r.workspace_id LEFT JOIN signup_links l ON l.id=r.signup_link_id "
        "WHERE r.id=? AND r.created>=unixepoch()-900 AND (r.kind='reset' OR (l.workspace_id=r.workspace_id AND l.revoked=0))", "s",id);
    Json *entry = json_object_array_get_idx(request,0);
    const char *email = str(entry,"email");
    const char *kind = str(entry,"kind");
    Id workspace = val(entry,"workspace_id");
    bool reset = !strcmp(kind,"reset");
    bool eligible = entry && account_mail_ready(app) &&
        (reset ? number(db,"SELECT id FROM users WHERE email=? AND password IS NOT NULL","s",email) :
                 signup_allowed(db,workspace,email));
    bool ready=true;
    char token[65], digest[65];
    if (ready && eligible) {
        ready = random_hex(token,32);
        if (ready) {
            sha(token,digest);
            ready = run_sql(db,"INSERT INTO account_tokens(token,kind,email,workspace_id,expires,signup_link_id) "
                "VALUES(?,?,?,nullif(?,0),unixepoch()+?,nullif(?,0))","sssiii",digest,kind,email,workspace,
                reset ? 1800LL : 3600LL,val(entry,"signup_link_id"));
        }
    }
    ready = db_end(tx,ready);
    if (ready && eligible)
        ready = send_account_mail(app,email,reset ? "Super Simple Chat" : str(entry,"name"),str(entry,"color"),"",kind,token);
    if (ready) ready = (db = db_begin(app,true,&tx)) &&
        db_end(tx,run_sql(db,"DELETE FROM account_mail_requests WHERE id=?","s",id));
    else if (eligible) fprintf(stderr,"Account email delivery deferred. Check relay configuration.\n");
    json_object_put(request);
    return ready;
}
