#include "chat.h"
#ifdef APP_HTML
#include "views.h"
#endif
#include <stdio.h>
#include <string.h>

#define MEMBER_PAGE 40

#define MEMBER_FIELDS \
    "u.id,u.name,u.initials,u.color,u.presence,u.avatar_version,u.display_name,u.job_title," \
    "u.profile_key,u.status_emoji,u.status_text,u.status_until,u.role,u.seen,u.workspace_id profile_ws,"
#define MEMBER_SEARCH \
    "(?3='' OR instr(lower(u.name),lower(?3))>0 OR instr(lower(u.display_name),lower(?3))>0"

static const char *const member_query =
    "SELECT " MEMBER_FIELDS
    "CASE WHEN ?7='permissions' THEN u.email ELSE '' END email,coalesce(cm.manager,0) manager,"
    "CASE WHEN ?7='channel' THEN coalesce(cm.may_post,0) ELSE 0 END may_post "
    "FROM workspace_people u "
    "LEFT JOIN channel_members cm ON cm.channel_id=?5 AND cm.user_id=u.id "
    "WHERE u.workspace_id=?1 AND u.id>?2 "
    "AND " MEMBER_SEARCH " OR "
    "(?7='permissions' AND instr(lower(u.email),lower(?3))>0)) "
    "AND CASE ?7 "
    "WHEN 'channel' THEN cm.user_id IS NOT NULL "
    "WHEN 'channel-add' THEN cm.user_id IS NULL "
    "WHEN 'group-add' THEN NOT EXISTS(SELECT 1 FROM group_members gm WHERE gm.group_id=?5 AND gm.user_id=u.id) "
    "WHEN 'people' THEN (u.id<>?4 AND (?6<>'guest' OR EXISTS(SELECT 1 FROM channel_members mine "
    "JOIN channels c ON c.id=mine.channel_id JOIN channel_members other ON other.channel_id=c.id "
    "AND other.user_id=u.id WHERE mine.user_id=?4 AND c.workspace_id=?1))) "
    "WHEN 'dm' THEN (u.id<>?4 AND u.role<>'guest' AND ?6<>'guest') "
    "ELSE 1 END "
    "ORDER BY u.id LIMIT 41";

static const char *const group_query =
    "SELECT " MEMBER_FIELDS "'' email,0 manager "
    "FROM group_members gm JOIN workspace_people u ON u.workspace_id=?1 AND u.id=gm.user_id WHERE gm.group_id=?4 AND gm.user_id>?2 AND " MEMBER_SEARCH ") "
    "ORDER BY gm.user_id LIMIT 41";

static void storage_usage(sqlite3 *db, Id workspace, Json *page)
{
    for (size_t i = 0; i < json_object_array_length(page); ++i) {
        Json *person = json_object_array_get_idx(page, i);
        Id user = val(person, "id");
        sqlite3_stmt *stmt = sql(db,
            "SELECT count(*),coalesce(sum(length(CAST(m.body AS BLOB))),0) FROM messages m JOIN "
            "channels c ON c.id=m.channel_id WHERE m.user_id=? AND c.workspace_id=?", "ii", user, workspace);
        if (stmt && sqlite3_step(stmt) == SQLITE_ROW) {
            add_int(person, "messages", sqlite3_column_int64(stmt, 0));
            add_int(person, "text_bytes", sqlite3_column_int64(stmt, 1));
        }
        sqlite3_finalize(stmt);
        add_int(person, "bytes", number(db,
            "SELECT coalesce(sum(f.size),0) FROM files f JOIN messages m ON m.id=f.message_id JOIN "
            "channels c ON c.id=m.channel_id WHERE f.user_id=? AND c.workspace_id=?", "ii", user, workspace));
    }
}

bare_response *member_list(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false))
        return problem(r, 403, "Workspace access is required.");
    const char *view = param(r, "view"), *needle = query(r, "q");
    Id target = integer(query(r, "target")), after = integer(query(r, "after")), workspace = c.workspace;
    bool allowed;
    if (!strcmp(view, "people") || !strcmp(view, "dm"))
        allowed = true;
    else if (!strcmp(view, "channel") || !strcmp(view, "channel-add")) {
        Id actual = 0;
        c.channel = target;
        allowed = channel_access(c.db, target, c.actor->id, &actual, NULL) && workspace == actual &&
                  (!strcmp(view, "channel") || (channel_manage(&c) &&
                   number(c.db, "SELECT 1 FROM channels WHERE id=? AND kind<>'dm'", "i", target)));
    } else if (!strcmp(view, "group") || !strcmp(view, "group-add"))
        allowed = admin(&c) && number(c.db, "SELECT 1 FROM user_groups WHERE workspace_id=? AND id=?",
                                      "ii", workspace, target);
    else
        allowed = admin(&c) && (!strcmp(view, "permissions") || !strcmp(view, "invites") || !strcmp(view, "storage"));
    if (!allowed) {
        context_close(&c);
        return problem(r, 403, "This member list requires permission.");
    }
    if (strlen(needle) > 160 || after < 0) {
        context_close(&c);
        return problem(r, 422, "Check the search fields.");
    }
    Json *page;
    if (!strcmp(view, "invites")) {
        page = rows(c.db, "SELECT i.rowid id,i.email,i.role,i.expires,i.invite_id,i.mail_status,c.name channel "
                          "FROM invitations i LEFT JOIN channels c ON c.id=i.channel_id WHERE i.workspace_id=? AND "
                          "i.expires>unixepoch() AND i.accepted IS NULL AND i.rowid>? AND "
                          "(?='' OR instr(lower(i.email),lower(?))>0) ORDER BY i.rowid LIMIT 41",
                    "iiss", workspace, after, needle, needle);
    } else if (!strcmp(view, "group")) {
        page = rows(c.db, group_query, "iisi", workspace, after, needle, target);
    } else {
        page = rows(c.db, member_query, "iisiiss", workspace, after, needle, c.actor->id, target, c.role, view);
    }
    Id next = 0;
    if (json_object_array_length(page) > MEMBER_PAGE) {
        next = val(json_object_array_get_idx(page, MEMBER_PAGE - 1), "id");
        json_object_array_del_idx(page, MEMBER_PAGE, 1);
    }
    if (!strcmp(view, "storage"))
        storage_usage(c.db, workspace, page);
#ifdef APP_HTML
    if (fragment_requested(r)) {
        bool manager = !strcmp(view, "channel") && channel_manage(&c) &&
                       number(c.db, "SELECT 1 FROM channels WHERE id=? AND kind<>'dm'", "i", target);
        bool display = prefers_display_names(&c);
        context_close(&c);
        return view_members(&c, page, view, manager, display, next);
    }
#endif
    Json *out = json_object_new_object();
    if (!strcmp(query(r, "data"), "1")) {
        bool managing=!strcmp(view,"channel") && channel_manage(&c);
        add_int(out, "show_display", prefers_display_names(&c));
        add_int(out, "can_manage", managing &&
                number(c.db, "SELECT 1 FROM channels WHERE id=? AND kind<>'dm'", "i", target));
        add_int(out,"can_grant_posting",managing && number(c.db,
            "SELECT 1 FROM channels WHERE id=? AND kind<>'dm' AND archived IS NULL AND posting='selected'","i",target));
        add_int(out, "viewer", c.actor->id);
        add_text(out, "role", c.role);
    }
    context_close(&c);
    add(out, "members", page);
    add_int(out, "next", next);
    return reply(r, out, 200);
}
