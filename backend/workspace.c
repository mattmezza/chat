#include "chat.h"
#include "contracts.gen.h"
#ifdef APP_HTML
#include "views.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void workspace_initials(const char *name, char initials[9])
{
    size_t used=0;
    const char *word=name;
    for (size_t i=0;i<2;++i) {
        word+=strspn(word," \t");
        if (!*word) break;
        size_t length=1;
        while (((unsigned char)word[length] & 0xc0)==0x80 && length<4) ++length;
        memcpy(initials+used,word,length);
        if (initials[used]>='a' && initials[used]<='z') initials[used]-='a'-'A';
        used+=length;
        word+=strcspn(word," \t");
    }
    initials[used]='\0';
}

static const char channel_name_error[] =
    "Start the channel name with a lowercase letter or number. Use up to 80 lowercase letters, numbers, hyphens, or underscores.";

static bool name_rejected(const bare_validation *errors)
{
    return errors->count && errors->issues[0].field && !strcmp(errors->issues[0].field, "name");
}

static Id member(Context *c, Id id)
{
    return number(c->db, "SELECT user_id FROM members WHERE workspace_id=? AND user_id=?", "ii", c->workspace,
                  id);
}
static bool is_guest(const Context *c) { return !strcmp(c->role, "guest"); }
static bool editable_role(const char *role)
{
    return !strcmp(role, "admin") || !strcmp(role, "member") || !strcmp(role, "guest");
}
static bool choice(const char *action, const char *a, const char *b)
{
    return !strcmp(action, a) || !strcmp(action, b);
}

static int compare_ids(const void *left, const void *right)
{
    Id a = *(const Id *)left, b = *(const Id *)right;
    return (a > b) - (a < b);
}

static bool channel_target(Context *c, Id channel)
{
    Id scope = 0;
    return channel_access(c->db, channel, c->actor->id, &scope, NULL) && scope == c->workspace &&
           number(c->db, "SELECT 1 FROM channels WHERE id=? AND kind<>'dm'", "i", channel);
}

static bool manage_invitation(Context *c, const workspace_action_input *p, Json *out, const char *action,
                              bool *denied)
{
    const char *role = request_string(c->req,p->role), *email = request_string(c->req,p->email),
               *existing = request_string(c->req,p->invite_id);
    Id channel=p->channel;
    bool create=!strcmp(action,"invite"), revoke=!strcmp(action,"invite-revoke"), owner=!strcmp(c->role,"owner");
    *denied=!admin(c) || (!owner && !revoke && !strcmp(role,"admin"));
    if (*denied) return false;
    if (!create) {
        Json *records=rows(c->db,"SELECT role FROM invitations WHERE workspace_id=? AND invite_id=? "
            "AND accepted IS NULL AND expires>unixepoch()","is",c->workspace,existing);
        Json *record=json_object_array_get_idx(records,0);
        *denied=record && !owner && !strcmp(str(record,"role"),"admin");
        bool available=record!=NULL;
        json_object_put(records);
        if (!available || *denied) return false;
        if (revoke)
            return run_sql(c->db,"DELETE FROM invitations WHERE workspace_id=? AND invite_id=?","is",c->workspace,existing);
    }
    if (!account_email(email) || !editable_role(role) || (!channel && !strcmp(role,"guest")) ||
        (channel && (!channel_target(c,channel) || number(c->db,"SELECT archived FROM channels WHERE id=?","i",channel))))
        return false;
    char token[65], digest[65], invite_id[33];
    if (!random_hex(token,32) || !random_hex(invite_id,16)) return false;
    sha(token,digest);
    bool send=p->send_mail;
    const char *status=!send ? "" : account_mail_ready(bare_request_app_context(c->req)) ? "queued" : "failed";
    Json *actor=rows(c->db,"SELECT name FROM workspace_people WHERE workspace_id=? AND id=?","ii",
                     c->workspace,c->actor->id);
    const char *inviter=str(json_object_array_get_idx(actor,0),"name");
    bool saved=create ?
        run_sql(c->db,"INSERT INTO invitations(token,workspace_id,email,role,channel_id,expires,invite_id,mail_status,mail_inviter) "
            "VALUES(?,?,?,?,nullif(?,0),unixepoch()+604800,?,?,?)","sississs",
            digest,c->workspace,email,role,channel,invite_id,status,inviter) :
        run_sql(c->db,"UPDATE invitations SET token=?,email=?,role=?,channel_id=nullif(?,0),expires=unixepoch()+604800,"
            "invite_id=?,mail_status=?,mail_inviter=? WHERE workspace_id=? AND invite_id=?","sssisssis",
            digest,email,role,channel,invite_id,status,inviter,c->workspace,existing);
    json_object_put(actor);
    if (saved) {
        char url[96];
        snprintf(url,sizeof(url),"/login?invite=%s",token);
        add_text(out,"url",url);
        if (send) add_text(out,"mail_status",status);
    }
    return saved;
}

static bool group_dm_membership_notice(const Context *c, Id channel)
{
    return run_sql(c->db,
        "INSERT INTO messages(channel_id,user_id,body,source_body,system_event) "
        "SELECT ?1,?2,'Added '||group_concat(name,CASE WHEN position=total THEN ' and ' ELSE ', ' END)||"
        "' to the conversation.','','member_added' FROM ("
        "SELECT p.name,row_number() OVER (ORDER BY p.id) position,count(*) OVER () total "
        "FROM channel_members cm JOIN workspace_people p ON p.id=cm.user_id AND p.workspace_id=?3 "
        "WHERE cm.channel_id=?1 AND cm.user_id<>?2 ORDER BY p.id)",
        "iii", channel, c->actor->id, c->workspace);
}

static bool open_dm(Context *c, const Id *users, size_t count, bool create, Id *id, bool *denied)
{
    Id participants[9] = {c->actor->id};
    if (!count || count > 8)
        return false;
    bool restricted = is_guest(c);
    for (size_t i = 0; i < count; ++i) {
        Id user = users[i];
        if (user < 1 || !member(c, user))
            return false;
        for (size_t j = 0; j <= i; ++j)
            if (participants[j] == user)
                return false;
        participants[i + 1] = user;
        restricted |= number(c->db, "SELECT 1 FROM members WHERE workspace_id=? AND user_id=? AND role='guest'",
                             "ii", c->workspace, user) != 0;
    }
    ++count;
    qsort(participants, count, sizeof(*participants), compare_ids);
    char key[72];
    if (count == 2) {
        snprintf(key, sizeof(key), "%lld-%lld", participants[0], participants[1]);
    } else {
        char membership[190], *tail = membership;
        for (size_t i = 0; i < count; ++i)
            tail += snprintf(tail, (size_t)(membership + sizeof(membership) - tail), "%lld,", participants[i]);
        memcpy(key, "group-", 6);
        sha(membership, key + 6);
    }
    Json *set = json_object_new_array();
    for (size_t i = 0; i < count; ++i)
        json_object_array_add(set, json_object_new_int64(participants[i]));
    *id = number(c->db,
        "SELECT c.id FROM channel_members mine JOIN channels c ON c.id=mine.channel_id "
        "WHERE mine.user_id=?1 AND c.workspace_id=?2 AND c.kind='dm' AND c.name NOT LIKE 'retired-%' "
        "AND (SELECT count(*) FROM channel_members WHERE channel_id=c.id)=?3 AND NOT EXISTS("
        "SELECT 1 FROM json_each(?4) p WHERE NOT EXISTS("
        "SELECT 1 FROM channel_members cm WHERE cm.channel_id=c.id AND cm.user_id=p.value)) "
        "ORDER BY (c.name=?5 AND c.last_message_id>0) DESC, c.last_message_id DESC, c.id LIMIT 1",
        "iiiss", c->actor->id, c->workspace, (Id)count,
        json_object_to_json_string_ext(set, JSON_C_TO_STRING_PLAIN), key);
    json_object_put(set);
    if (restricted) {
        if (*id && count == 2 &&
            channel_access(c->db, *id, participants[0], NULL, NULL) &&
            channel_access(c->db, *id, participants[1], NULL, NULL))
            return true;
        *denied = true;
        return false;
    }
    if (!create || *id) return true;
    /* A re-invited member can rejoin their deterministic one-to-one conversation. */
    if (count == 2)
        *id = number(c->db, "SELECT id FROM channels WHERE workspace_id=? AND kind='dm' AND name=?",
                     "is", c->workspace, key);
    bool creating = !*id;
    if (creating) {
        if (!run_sql(c->db, "INSERT INTO channels(workspace_id,name,kind,created_by) VALUES(?,?,'dm',?)",
                     "isi", c->workspace, key, c->actor->id))
            return false;
        *id = sqlite3_last_insert_rowid(c->db);
    }
    bool group_notice = creating && count > 2;
    for (size_t i = 0; i < count; ++i) {
        Id actor = group_notice || (creating && participants[i] == c->actor->id) ? 0 : c->actor->id;
        if (!run_sql(c->db, "INSERT OR IGNORE INTO channel_members(channel_id,user_id,joined_by) VALUES(?,?,nullif(?,0))",
                     "iii", *id, participants[i], actor))
            return false;
    }
    return !group_notice || group_dm_membership_notice(c,*id);
}

bare_response *direct_message(bare_request *r)
{
    direct_message_input p;
    if (direct_message_input_bind(r, &p) != BARE_OK)
        return problem(r, 422, "Check the recipients and message.");
    const bool send = !strcmp(param(r, "action"), "send");
    if (send && (!p.has_body || !p.has_nonce))
        return problem(r, 422, "A message is required.");
    Context c;
    if (!context_open(&c, r, send) || !c.workspace)
        return problem(r, 403, "Workspace access is required.");
    Id users[8], id = 0;
    for (size_t i = 0; i < p.users.count; ++i) users[i] = p.users.items[i];
    bool denied = false;
    bool success = open_dm(&c, users, p.users.count, send, &id, &denied);
    if (success && send) {
        c.channel = id;
        success = insert_message(&c, request_string(r, p.body), 0, 0, request_string(r, p.nonce)) &&
            run_sql(c.db, "DELETE FROM hidden_dms WHERE channel_id=? AND user_id=?", "ii", id, c.actor->id) &&
            context_commit(&c);
    }
    context_close(&c);
    if (!success)
        return problem(r, denied ? 403 : 422, denied ? "These teammates cannot start a direct conversation." :
                       "Check the recipients and message.");
    Json *out = json_object_new_object();
    add_int(out, "id", id);
    return reply(r, out, 200);
}

static bool retire_group_dms(Context *c, Id user)
{
    return run_sql(c->db, "UPDATE channels SET name='retired-'||id WHERE workspace_id=? AND kind='dm' "
                          "AND name LIKE 'group-%' AND id IN(SELECT channel_id FROM channel_members WHERE user_id=?)",
                   "ii", c->workspace, user);
}

static bool remove_workspace_member(Context *c, Id user)
{
    return retire_group_dms(c,user) &&
        run_sql(c->db,"DELETE FROM channel_members WHERE user_id=? AND channel_id IN "
            "(SELECT id FROM channels WHERE workspace_id=?)","ii",user,c->workspace) &&
        run_sql(c->db,"DELETE FROM group_members WHERE user_id=? AND group_id IN "
            "(SELECT id FROM user_groups WHERE workspace_id=?)","ii",user,c->workspace) &&
        run_sql(c->db,"DELETE FROM members WHERE workspace_id=? AND user_id=?","ii",c->workspace,user) &&
        sqlite3_changes(c->db)>0;
}

void remove_inactive_members(const app_state *app)
{
    bare_tx *tx;
    sqlite3 *db=db_begin(app,true,&tx);
    if (!db) return;
    Json *expired=rows(db,"SELECT w.id workspace_id,m.user_id FROM workspaces w JOIN members m ON m.workspace_id=w.id "
        "WHERE w.inactive_member_days>0 AND w.inactive_member_since<=unixepoch()-w.inactive_member_days*86400 "
        "AND m.role IN ('member','guest') AND m.seen<=unixepoch()-w.inactive_member_days*86400 LIMIT 50", "");
    bool success=expired!=NULL;
    for (size_t i=0; success && i<json_object_array_length(expired); i++) {
        Json *row=json_object_array_get_idx(expired,i);
        Context c={.db=db,.workspace=val(row,"workspace_id")};
        Id user=val(row,"user_id");
        success=remove_workspace_member(&c,user) && run_sql(db,
            "INSERT INTO audit(workspace_id,action,detail) VALUES(?,'member.inactive_removed','Reference '||?)",
            "ii",c.workspace,user);
    }
    json_object_put(expired);
    db_end(tx,success);
}

bare_response *workspace_action(bare_request *r)
{
    const char *action = param(r, "action");
    workspace_action_input p;
    bare_validation errors;
    if (workspace_action_input_bind_checked(r, &p, &errors) != BARE_OK)
        return problem(r, 422, !strcmp(action, "channel") && name_rejected(&errors) ? channel_name_error
                               : "Check the fields. The name or entry may already exist.");
    Context c;
    if (!context_open(&c, r, true))
        return problem(r, 403, "Workspace access is required.");
    if (!c.workspace) {
        context_close(&c);
        return problem(r, 404, "Workspace unavailable.");
    }
    Json *out = json_object_new_object();
    const char *name = request_string(r, p.name), *role = request_string(r, p.role), *color = request_string(r, p.color);
    const char *topic = request_string(r, p.topic);
    Id ws = c.workspace, actor = c.actor->id, id = p.id, user = p.user,
       channel = p.channel;
    bool success = false, denied = false;
    if (!strcmp(action, "channel")) {
        const char *kind = p.private ? "private" : "public";
        denied = is_guest(&c);
        if (!denied && slug_ok(name) && strlen(topic) <= 300 &&
            run_sql(c.db, "INSERT INTO channels(workspace_id,name,topic,kind,created_by) VALUES(?,?,?,?,?)",
                    "isssi", ws, name, topic, kind, actor)) {
            id = sqlite3_last_insert_rowid(c.db);
            success = run_sql(c.db, "INSERT INTO channel_members(channel_id,user_id,manager) VALUES(?,?,1)",
                              "ii", id, actor);
        }
    } else if (!strcmp(action, "dm")) {
        Id users[8] = {p.user};
        size_t count = p.has_users ? p.users.count : 1;
        for (size_t i = 0; p.has_users && i < count; ++i) users[i] = p.users.items[i];
        success = open_dm(&c, users, count, true, &id, &denied);
    } else if (!strcmp(action, "section")) {
        const char *sort = request_string(r, p.sort), *builtin = request_string(r, p.section);
        Id unread = p.unread_first;
        bool valid_sort = !*sort || !strcmp(sort, "default") || !strcmp(sort, "alphabetical") ||
            !strcmp(sort, "recent") || !strcmp(sort, "oldest");
        if (valid_sort && !id && (!strcmp(builtin,"channels") || !strcmp(builtin,"direct"))) {
            success = run_sql(c.db, "INSERT INTO sidebar_orders VALUES(?,?,?,?,?) "
                "ON CONFLICT(workspace_id,user_id,section) DO UPDATE SET sort=excluded.sort,unread_first=excluded.unread_first",
                "iissi", ws, actor, builtin, *sort ? sort : "default", unread);
        } else if (valid_sort && !*builtin && name_ok(name, 50)) {
            if (id)
                success =
                    run_sql(c.db, "UPDATE sections SET name=?,sort=coalesce(nullif(?,''),sort),"
                            "unread_first=coalesce(nullif(?,-1),unread_first) WHERE id=? AND workspace_id=? AND user_id=?",
                            "ssiiii", name, sort, p.has_unread_first ? unread : -1, id, ws, actor) &&
                    sqlite3_changes(c.db) > 0;
            else if (run_sql(c.db,
                             "INSERT INTO sections(workspace_id,user_id,name,sort,unread_first,position) "
                             "SELECT ?,?,?,?,?,coalesce(max(position),0)+1 FROM sections WHERE workspace_id=? AND "
                             "user_id=?",
                             "iissiii", ws, actor, name, *sort ? sort : "default", unread, ws, actor)) {
                id = sqlite3_last_insert_rowid(c.db);
                success = true;
            }
        }
    } else if (!strcmp(action, "section-order")) {
        Id direction = p.direction;
        Id current = number(c.db, "SELECT position FROM sections WHERE id=? AND workspace_id=? AND user_id=?",
                            "iii", id, ws, actor);
        if (current > 0 && (direction == -1 || direction == 1)) {
            const char *neighbor = direction < 0 ? "SELECT id,position FROM sections WHERE workspace_id=? AND "
                                                   "user_id=? AND position<? ORDER BY position DESC LIMIT 1"
                                                 : "SELECT id,position FROM sections WHERE workspace_id=? AND "
                                                   "user_id=? AND position>? ORDER BY position LIMIT 1";
            sqlite3_stmt *target = sql(c.db, neighbor, "iii", ws, actor, current);
            if (target && sqlite3_step(target) == SQLITE_ROW) {
                Id other = sqlite3_column_int64(target, 0), next = sqlite3_column_int64(target, 1);
                sqlite3_finalize(target);
                target = NULL;
                success = run_sql(
                    c.db, "UPDATE sections SET position=CASE WHEN id=? THEN ? ELSE ? END WHERE id IN (?,?)",
                    "iiiii", id, next, current, id, other);
            }
            sqlite3_finalize(target);
        }
    } else if (!strcmp(action, "section-delete")) {
        success = run_sql(c.db, "DELETE FROM sections WHERE id=? AND workspace_id=? AND user_id=?", "iii", id,
                          ws, actor) &&
                  sqlite3_changes(c.db) > 0;
    } else if (!strcmp(action, "place")) {
        Id scope = 0;
        if (channel_access(c.db, channel, actor, &scope, NULL) && scope == ws &&
            (!id || number(c.db, "SELECT id FROM sections WHERE id=? AND workspace_id=? AND user_id=?", "iii",
                           id, ws, actor))) {
            success = run_sql(c.db,
                              "DELETE FROM section_channels WHERE channel_id=? AND section_id IN "
                              "(SELECT id FROM sections WHERE workspace_id=? AND user_id=?)",
                              "iii", channel, ws, actor) &&
                      (!id || run_sql(c.db, "INSERT INTO section_channels VALUES(?,?)", "ii", id, channel));
        }
    } else if (!strcmp(action, "profile")) {
        if (name_ok(name, 80))
            success = run_sql(c.db,"INSERT INTO workspace_profiles(workspace_id,user_id,name,first_name,last_name) "
                "VALUES(?3,?2,trim(?1),substr(trim(?1),1,instr(trim(?1)||' ',' ')-1),"
                "trim(substr(trim(?1),instr(trim(?1)||' ',' ')+1))) ON CONFLICT(workspace_id,user_id) DO UPDATE SET "
                "name=excluded.name,first_name=excluded.first_name,last_name=excluded.last_name","sii",name,actor,ws);
    } else if (choice(action,"invite","invite-edit") || !strcmp(action,"invite-revoke")) {
        success=manage_invitation(&c,&p,out,action,&denied);
    } else if (!strcmp(action,"signup-policy")) {
        denied=!admin(&c);
        if (!denied) success=signup_policy_save(&c,request_string(r,p.mode),request_string(r,p.domain),
                                                   request_string(r,p.emails));
    } else if (!strcmp(action,"signup-link-create")) {
        denied=!admin(&c);
        if (!denied) success=(id=signup_link_create(&c,name))>0;
    } else if (choice(action,"signup-link-revoke","signup-link-regenerate")) {
        denied=!admin(&c);
        if (!denied) success=signup_link_change(&c,id,!strcmp(action,"signup-link-regenerate"));
    } else if (choice(action, "role", "remove")) {
        Id target = member(&c, user);
        Id owner =
            number(c.db, "SELECT user_id FROM members WHERE workspace_id=? AND user_id=? AND role='owner'",
                   "ii", ws, user);
        Id target_admin =
            number(c.db, "SELECT user_id FROM members WHERE workspace_id=? AND user_id=? AND role='admin'",
                   "ii", ws, user);
        denied = !admin(&c) || owner || user == actor ||
                 ((target_admin || !strcmp(role, "admin")) && strcmp(c.role, "owner"));
        if (!denied && target) {
            if (!strcmp(action, "role") && editable_role(role)) {
                success = run_sql(c.db, "UPDATE members SET role=? WHERE workspace_id=? AND user_id=?", "sii",
                                  role, ws, user);
                if (success && !strcmp(role, "guest"))
                    success = retire_group_dms(&c, user) && run_sql(c.db,
                                      "DELETE FROM channel_members WHERE user_id=? AND channel_id IN "
                                      "(SELECT id FROM channels WHERE workspace_id=? AND kind='dm')",
                                      "ii", user, ws) &&
                              run_sql(c.db,
                                      "UPDATE channel_members SET manager=0 WHERE user_id=? AND channel_id IN "
                                      "(SELECT id FROM channels WHERE workspace_id=?)",
                                      "ii", user, ws);
            } else if (!strcmp(action, "remove")) {
                success=remove_workspace_member(&c,user);
            }
        }
    } else if (choice(action, "group", "group-delete") || choice(action, "group-member", "group-channel")) {
        denied = !admin(&c);
        if (!denied) {
            if (!strcmp(action, "group") && slug_ok(name)) {
                if (id)
                    success = run_sql(c.db, "UPDATE user_groups SET name=? WHERE id=? AND workspace_id=?",
                                      "sii", name, id, ws) &&
                              sqlite3_changes(c.db) > 0;
                else if (run_sql(c.db, "INSERT INTO user_groups(workspace_id,name) VALUES(?,?)", "is", ws,
                                 name)) {
                    id = sqlite3_last_insert_rowid(c.db);
                    success = true;
                }
            } else if (!strcmp(action, "group-delete")) {
                success =
                    run_sql(c.db, "DELETE FROM user_groups WHERE id=? AND workspace_id=?", "ii", id, ws) &&
                    sqlite3_changes(c.db) > 0;
            } else if (!strcmp(action, "group-channel") &&
                       number(c.db,"SELECT 1 FROM user_groups WHERE workspace_id=? AND id=?","ii",ws,id)) {
                if (p.remove)
                    success=run_sql(c.db,"DELETE FROM group_channels WHERE group_id=? AND channel_id=?","ii",id,channel);
                else if (channel_target(&c,channel) && number(c.db,
                    "SELECT 1 FROM channels WHERE id=? AND kind<>'dm' AND archived IS NULL","i",channel))
                    success=run_sql(c.db,"INSERT OR IGNORE INTO group_channels VALUES(?,?)","ii",id,channel);
            } else if (!strcmp(action, "group-member") && member(&c, user) &&
                       number(c.db, "SELECT id FROM user_groups WHERE workspace_id=? AND id=?", "ii", ws, id)) {
                success = run_sql(c.db,
                                  p.remove ? "DELETE FROM group_members WHERE group_id=? AND user_id=?"
                                                    : "INSERT OR IGNORE INTO group_members VALUES(?,?)",
                                  "ii", id, user);
                if (success)
                    add_int(out, "members", number(c.db, "SELECT count(*) FROM group_members WHERE group_id=?", "i", id));
            }
        }
    } else if (!strcmp(action,"edit-window")) {
        Id minutes=p.minutes;
        denied=!admin(&c);
        if (!denied && p.has_minutes && minutes>=0 && minutes<=2147483647)
            success=run_sql(c.db,"UPDATE workspaces SET message_edit_minutes=? WHERE id=?","ii",minutes,ws);
    } else if (!strcmp(action,"inactive-members")) {
        denied=!admin(&c);
        if (!denied && p.has_days)
            success=run_sql(c.db,"UPDATE workspaces SET inactive_member_days=?1, inactive_member_since=CASE "
                "WHEN ?1=0 THEN 0 WHEN inactive_member_days<>?1 THEN unixepoch() ELSE inactive_member_since END "
                "WHERE id=?2","ii",(Id)p.days,ws);
    } else if (!strcmp(action, "retention")) {
        Id days = p.days;
        denied = !admin(&c);
        if (!denied && p.has_days && days >= 0 && days <= 36500)
            success = run_sql(c.db, "UPDATE workspaces SET retention=? WHERE id=?", "ii", days, ws);
    } else if (!strcmp(action, "appearance")) {
        denied = !admin(&c);
        if (!denied && valid_palette(color) && name_ok(name, 80))
            success = run_sql(c.db, "UPDATE workspaces SET name=?,color=? WHERE id=?", "ssi", name, color, ws);
    } else if (!strcmp(action, "icon-remove")) {
        denied = !admin(&c);
        if (!denied)
            success = run_sql(c.db,"UPDATE workspaces SET icon_key='',icon_storage=0,icon_mime='',icon_bytes=0,icon_version=0 "
                "WHERE id=?","i",ws);
    } else if (!strcmp(action, "workspace")) {
        const app_state *app=bare_request_app_context(r);
        denied = app->dedicated_workspace || strcmp(c.role, "owner") != 0;
        char slug[17];
        if (!denied && name_ok(name, 80) && random_hex(slug, 8) &&
            run_sql(c.db,
                    "INSERT INTO workspaces(org_id,name,slug,color) SELECT org_id,?,?,'harbor' FROM workspaces WHERE id=?",
                    "ssi", name, slug, ws)) {
            id = sqlite3_last_insert_rowid(c.db);
            success = run_sql(c.db, "INSERT INTO members(workspace_id,user_id,role) VALUES(?,?,'owner')", "ii",
                              id, actor) &&
                      run_sql(c.db,
                              "INSERT INTO channels(workspace_id,name,topic,kind,created_by,auto_join) VALUES"
                              "(?1,'general','A place for everyone.','public',?2,1),"
                              "(?1,'random','Off-topic conversations and everything in between.','public',?2,2)",
                              "ii", id, actor);
            if (success)
                audit(c.db, id, actor, "workspace.created", name);
        }
    } else if (!strcmp(action, "integration")) {
        const char *kind = request_string(r, p.kind), *endpoint = request_string(r, p.endpoint);
        bool slash=!strcmp(kind,"slack-command"), slack=!strcmp(kind,"slack-events"), inbound=!strcmp(kind,"inbound");
        const char *command=request_string(r,p.command);
        bool workspace_command=slash && !channel;
        denied = !admin(&c) || (!workspace_command && !channel_target(&c, channel));
        if (!denied && name_ok(name, 80) &&
            (!slash || (*command=='/' && slug_ok(command+1))) &&
            (inbound || ((slash || slack || !strcmp(kind, "outbound")) && strlen(endpoint)<=1024 &&
                !strncmp(endpoint,"https://",8) && public_url(endpoint)))) {
            char token[65], digest[65];
            if (random_hex(token, 32)) {
                sha(token, digest);
                success = run_sql(
                    c.db,
                    "INSERT INTO integrations(workspace_id,channel_id,created_by,name,kind,token,endpoint,protocol) "
                    "VALUES(?,nullif(?,0),?,?,?,?,?,?)",
                    "iiisssss",ws,channel,actor,name,inbound?"inbound":"outbound",inbound?digest:token,
                    inbound?"":endpoint,slash || slack?"slack":"chat");
                if (success) {
                    id = sqlite3_last_insert_rowid(c.db);
                    success=!slash || run_sql(c.db,
                        "INSERT INTO slash_commands(integration_id,workspace_id,channel_id,command,hint) "
                        "VALUES(?,?,nullif(?,0),?,?)","iiiss",id,ws,channel,command,request_string(r,p.command_hint));
                    if (success) add_text(out, "token", token);
                }
            }
        }
    } else if (!strcmp(action, "integration-toggle")) {
        Id scope=number(c.db,"SELECT coalesce(channel_id,-1) FROM integrations WHERE id=? AND workspace_id=?",
            "ii",id,ws);
        denied = !admin(&c) || !scope || (scope>0 && !channel_target(&c,scope));
        if (!denied)
            success = run_sql(c.db, "UPDATE integrations SET enabled=? WHERE id=? AND workspace_id=?", "iii",
                              (Id)p.enabled, id, ws) &&
                      sqlite3_changes(c.db) > 0 && (p.enabled ||
                          run_sql(c.db,"DELETE FROM slash_responses WHERE integration_id=?","i",id));
    }
    if (success && !strcmp(action,"dm"))
        success=run_sql(c.db,"DELETE FROM hidden_dms WHERE channel_id=? AND user_id=?","ii",id,actor);
    if (success && strcmp(action, "dm") && strcmp(action, "profile") && strcmp(action, "place") &&
        strncmp(action, "section", 7)) {
        char event[80], detail[120];
        snprintf(event, sizeof(event), "workspace.%s", action);
        snprintf(detail, sizeof(detail), "%s%lld", *name ? name : "Reference ",
                 *name ? (Id)0 : (user ? user : id));
        if (*name)
            snprintf(detail, sizeof(detail), "%s", name);
        if (!strcmp(action, "invite"))
            snprintf(detail, sizeof(detail), "Invitation for %s", request_string(r, p.email));
        else if (choice(action,"retention","inactive-members"))
            snprintf(detail, sizeof(detail), "%lld days", (Id)p.days);
        else if (!strcmp(action,"edit-window"))
            snprintf(detail,sizeof(detail),"%lld minutes",(Id)p.minutes);
        audit(c.db, ws, actor, event, detail);
    }
    success = success && context_commit(&c);
    context_close(&c);
    if (success && !strcmp(action, "retention"))
        retention(bare_request_app_context(r), ws);
    bool invalid_name = !strcmp(action,"channel") && !slug_ok(name);
    if (!success) {
        json_object_put(out);
        return problem(r, denied ? 403 : 422,
                       denied ? "Your role does not allow this action."
                       : invalid_name ? channel_name_error : "Check the fields. The name or entry may already exist.");
    }
    add_int(out, "id", id);
    return reply(r, out, 200);
}

static bool update_channel(Context *c, const channel_action_input *p)
{
    Json *list=rows(c->db,"SELECT name,topic,posting FROM channels WHERE id=?","i",c->channel);
    Json *old=json_object_array_get_idx(list,0);
    const char *name=p->has_name ? request_string(c->req,p->name) : str(old,"name");
    const char *topic=p->has_topic ? request_string(c->req,p->topic) : str(old,"topic");
    const char *posting=p->has_posting ? request_string(c->req,p->posting) : str(old,"posting");
    bool renamed=strcmp(name,str(old,"name")), described=strcmp(topic,str(old,"topic"));
    bool changed=renamed || described || strcmp(posting,str(old,"posting"));
    bool saved=old && slug_ok(name) && (!changed || run_sql(c->db,
        "UPDATE channels SET name=?,topic=?,posting=?,revision=revision+1 WHERE id=?","sssi",name,topic,posting,c->channel));
    const char *notice="INSERT INTO messages(channel_id,user_id,body,source_body,system_event) VALUES(?,?,?,'',?)";
    if (saved && renamed) {
        char body[220];
        snprintf(body,sizeof(body),"Renamed #%s to #%s.",str(old,"name"),name);
        saved=run_sql(c->db,notice,"iiss",c->channel,c->actor->id,body,"channel_renamed");
    }
    if (saved && described) {
        char body[360];
        if (*topic) snprintf(body,sizeof(body),"Changed the channel description to “%s”.",topic);
        else snprintf(body,sizeof(body),"Cleared the channel description.");
        saved=run_sql(c->db,notice,"iiss",c->channel,c->actor->id,body,"channel_description_changed");
    }
    json_object_put(list);
    return saved;
}

bare_response *channel_action(bare_request *r)
{
    const char *action = param(r, "action");
    bool read = !strcmp(action, "details");
    if (!read && bare_request_method(r)!=BARE_POST)
        return problem(r,405,"Use POST to change a channel.");
    channel_action_input p;
    bare_validation errors;
    if (!read && channel_action_input_bind_checked(r, &p, &errors) != BARE_OK)
        return problem(r, 422, (!strcmp(action,"update") || !strcmp(action,"convert")) && name_rejected(&errors)
                               ? channel_name_error : "Check the channel details.");
    Context c;
    if (!context_open(&c, r, !read) || !c.channel)
        return problem(r, 404, "Channel unavailable.");
    if (read) {
        Json *out = json_object_new_object();
        add(out, "members",
            rows(c.db,
                 "SELECT u.id,u.name,u.display_name,u.initials,u.color,u.presence,u.avatar_version,u.job_title,u.profile_key,u.role,u.seen,"
                 "u.status_emoji,u.status_text,u.status_until,u.workspace_id profile_ws,cm.manager FROM channel_members cm JOIN "
                 "workspace_people u ON u.id=cm.user_id AND u.workspace_id=? WHERE cm.channel_id=? ORDER BY "
                 "cm.manager DESC,cm.user_id LIMIT 6",
                 "ii", c.workspace, c.channel));
        add_int(out, "member_count", number(c.db, "SELECT count(*) FROM channel_members WHERE channel_id=?", "i", c.channel));
        add_int(out, "can_convert", !is_guest(&c) && number(c.db,
            "SELECT 1 FROM channels WHERE id=? AND kind='dm' "
            "AND (SELECT count(*) FROM channel_members WHERE channel_id=?)>=3", "ii", c.channel, c.channel));
        add(out, "active",
            rows(c.db, "SELECT id,mode,host,created FROM rooms WHERE channel_id=? AND ended IS NULL AND ready=1", "i",
                 c.channel));
        add(out, "recordings",
            rows(c.db,
                 "SELECT f.id,f.public_id,f.name,m.created FROM files f CROSS JOIN messages m ON m.id=f.message_id "
                 "WHERE f.name GLOB 'Meeting recording *' AND m.channel_id=? ORDER BY f.id DESC LIMIT 20",
                 "i", c.channel));
        add_int(out, "can_manage", channel_manage(&c));
#ifdef APP_HTML
        if (!strcmp(query(r, "data"), "1")) {
            Json *channel = view_channel(&c);
            add_int(out, "show_display", prefers_display_names(&c));
            add_int(out, "can_admin", admin(&c));
            add_text(out, "role", c.role);
            add_int(out, "viewer", c.actor->id);
            workspace_url_key(c.db, c.workspace, c.workspace_key);
            add_text(out, "workspace_key", c.workspace_key);
            add(out, "channel", channel);
            if (flag(channel, "joined") && !flag(channel, "archived")) {
                add(out, "resources", channel_resource_data(&c));
            }
        }
        if (fragment_requested(r)) {
            Json *channel = view_channel(&c);
            add_int(out,"show_display",prefers_display_names(&c));
            workspace_url_key(c.db, c.workspace, c.workspace_key);
            bare_response *response=view_details(&c, channel, out);
            context_close(&c);
            return response;
        }
#endif
        context_close(&c);
        return reply(r, out, 200);
    }
    Id user = p.user, actor = c.actor->id, ch = c.channel;
    const char *name = request_string(r, p.name);
    bool success = false, denied = false;
    bool regular = number(c.db, "SELECT id FROM channels WHERE id=? AND kind<>'dm'", "i", ch) > 0;
    bool archived = number(c.db, "SELECT archived FROM channels WHERE id=?", "i", ch) != 0;
    Id default_channel=number(c.db,"SELECT auto_join FROM channels WHERE id=?","i",ch);
    if (!strcmp(action,"mark-read")) {
        success=run_sql(c.db,"INSERT INTO channel_reads SELECT ?,?,coalesce(max(id),0) FROM messages WHERE channel_id=? "
            "ON CONFLICT(channel_id,user_id) DO UPDATE SET last_id=max(last_id,excluded.last_id)","iii",ch,actor,ch) &&
            run_sql(c.db,"UPDATE activity SET read_at=unixepoch() WHERE user_id=? AND read_at IS NULL "
                "AND message_id IN (SELECT id FROM messages WHERE channel_id=?)","ii",actor,ch);
    } else if ((!strcmp(action, "hide") || !strcmp(action, "restore")) && !regular) {
        success = !strcmp(action, "restore")
            ? run_sql(c.db, "DELETE FROM hidden_dms WHERE channel_id=? AND user_id=?", "ii", ch, actor)
            : run_sql(c.db, "INSERT OR REPLACE INTO hidden_dms SELECT ?,?,coalesce(max(id),0) "
                      "FROM messages WHERE channel_id=?", "iii", ch, actor);
    } else if (!strcmp(action, "archive") || !strcmp(action, "restore") || !strcmp(action, "delete")) {
        denied = !regular || !channel_manage(&c) || (!strcmp(action, "delete") && !admin(&c)) ||
                 (default_channel==1 && strcmp(action,"restore"));
        if (!denied) {
            if (!strcmp(action, "delete"))
                success = archived && run_sql(c.db, "DELETE FROM channels WHERE id=?", "i", ch);
            else
                success = run_sql(c.db, "UPDATE channels SET archived=CASE WHEN ? THEN unixepoch() ELSE NULL END,"
                                  "revision=revision+1 WHERE id=?", "ii", (Id)!strcmp(action, "archive"), ch) &&
                    (strcmp(action,"archive") || run_sql(c.db,"UPDATE rooms SET ended=unixepoch() "
                        "WHERE channel_id=? AND ended IS NULL","i",ch));
        }
    } else if (archived) {
        context_close(&c);
        return problem(r, 409, "Restore the channel before changing it.");
    } else if (!strcmp(action, "convert")) {
        denied = regular || is_guest(&c) ||
                 number(c.db, "SELECT count(*) FROM channel_members WHERE channel_id=?", "i", ch) < 3;
        const char *notice = "This group message was converted to a private channel. New members can see its history.";
        if (!denied && slug_ok(name))
            success = run_sql(c.db,
                              "UPDATE channels SET kind='private',members_only=1,name=?,topic='',created_by=? "
                              "WHERE id=?", "sii", name, actor, ch) &&
                      run_sql(c.db, "UPDATE channel_members SET manager=1 WHERE channel_id=? AND user_id=?",
                              "ii", ch, actor) &&
                      run_sql(c.db, "INSERT INTO messages(channel_id,body,original_author,system_event) "
                                    "VALUES(?,?,'Super Simple Chat','dm_converted')",
                              "is", ch, notice);
    } else if (!strcmp(action, "join")) {
        denied=is_guest(&c) || !number(c.db,"SELECT 1 FROM channels WHERE id=? AND kind='public'","i",ch);
        if (!denied) success=run_sql(c.db,"INSERT OR IGNORE INTO channel_members(channel_id,user_id,joined_by) "
            "VALUES(?,?2,?2)","ii",ch,actor);
    } else if (!strcmp(action,"leave")) {
        denied=!regular || default_channel==1;
        if (!denied) success=run_sql(c.db,"DELETE FROM channel_members WHERE channel_id=? AND user_id=?","ii",ch,actor);
    } else if (!strcmp(action,"make-private")) {
        denied=!admin(&c) || default_channel==1 ||
            !number(c.db,"SELECT 1 FROM channels WHERE id=? AND kind='public'","i",ch);
        if (!denied) success=run_sql(c.db,"UPDATE channels SET kind='private',members_only=1,auto_join=0,"
            "revision=revision+1 WHERE id=?","i",ch) &&
            run_sql(c.db,"INSERT OR IGNORE INTO channel_members(channel_id,user_id,manager,joined_by) "
                "VALUES(?,?2,1,?2)","ii",ch,actor);
    } else {
        denied = !regular || !channel_manage(&c);
        if (!denied && !strcmp(action, "update") && (p.has_name || p.has_topic || p.has_posting)) {
            success = update_channel(&c,&p);
        } else if (!denied && !strcmp(action,"member-posting") && p.has_may_post) {
            success=run_sql(c.db,"UPDATE channel_members SET may_post=? WHERE channel_id=? AND user_id=? "
                "AND EXISTS(SELECT 1 FROM members WHERE workspace_id=? AND user_id=?)",
                "iiiii",(Id)p.may_post,ch,user,c.workspace,user) && sqlite3_changes(c.db)>0;
        } else if (!denied && !strcmp(action, "add") && member(&c, user)) {
            success = run_sql(c.db, "INSERT OR IGNORE INTO channel_members(channel_id,user_id,joined_by) VALUES(?,?,?)",
                              "iii", ch, user, actor);
        } else if (!denied && !strcmp(action, "manager") &&
                   number(c.db,
                          "SELECT user_id FROM members WHERE workspace_id=? AND user_id=? AND role<>'guest'",
                          "ii", c.workspace, user)) {
            success = run_sql(c.db,
                              "INSERT INTO channel_members(channel_id,user_id,manager,joined_by) VALUES(?,?,?,?) "
                              "ON CONFLICT(channel_id,user_id) DO UPDATE SET manager=excluded.manager",
                              "iiii", ch, user, (Id)p.manager, actor);
        } else if (!denied && !strcmp(action, "remove") && user != actor && default_channel!=1) {
            success =
                run_sql(c.db, "DELETE FROM channel_members WHERE channel_id=? AND user_id=?", "ii", ch, user);
        }
    }
    if (success && strcmp(action,"mark-read") && strcmp(action,"hide")) {
        char event[64], detail[100];
        snprintf(event, sizeof(event), "channel.%s", action);
        snprintf(detail, sizeof(detail), "Channel %lld; member %lld", ch, user);
        audit(c.db, c.workspace, actor, event, detail);
    }
    bool invalid_name = ((!strcmp(action,"update") && p.has_name) || !strcmp(action,"convert")) && !slug_ok(name);
    success = success && context_commit(&c);
    context_close(&c);
    return success ? ok(r)
                   : problem(r, denied ? 403 : 422,
                             denied ? "You cannot make this change to the channel."
                             : invalid_name ? channel_name_error : "Check the channel details.");
}

static void counts(Json *out, Context *c, Id since)
{
    Id ws = c->workspace, ch = c->channel;
    add(out, "summary",
        rows(c->db,
             "SELECT (SELECT count(*) FROM messages m JOIN channels c ON c.id=m.channel_id WHERE "
             "c.workspace_id=?1 AND (?2=0 OR c.id=?2) AND m.created>=?3) messages,"
             "(SELECT count(*) FROM messages m JOIN channels c ON c.id=m.channel_id WHERE c.workspace_id=?1 "
             "AND (?2=0 OR c.id=?2) AND m.thread_id IS NOT NULL AND m.created>=?3) replies,"
             "(SELECT count(*) FROM reactions rx JOIN messages m ON m.id=rx.message_id JOIN channels c ON "
             "c.id=m.channel_id WHERE c.workspace_id=?1 AND (?2=0 OR c.id=?2) AND m.created>=?3) reactions,"
             "(SELECT count(*) FROM files f JOIN messages m ON m.id=f.message_id JOIN channels c ON "
             "c.id=m.channel_id WHERE c.workspace_id=?1 AND (?2=0 OR c.id=?2) AND m.created>=?3) shared_files,"
             "(SELECT count(DISTINCT p.user_id) FROM participants p JOIN rooms r ON r.id=p.room_id JOIN "
             "channels c ON c.id=r.channel_id WHERE c.workspace_id=?1 AND (?2=0 OR c.id=?2) AND p.joined>=?3) "
             "attendees,"
             "(SELECT coalesce(sum(r.ended-r.created),0) FROM rooms r JOIN channels c ON c.id=r.channel_id "
             "WHERE c.workspace_id=?1 AND (?2=0 OR c.id=?2) AND r.created>=?3 AND r.ended IS NOT NULL) "
             "call_seconds,"
             "(SELECT count(DISTINCT m.user_id) FROM messages m JOIN channels c ON c.id=m.channel_id WHERE "
             "c.workspace_id=?1 AND (?2=0 OR c.id=?2) AND m.created>=?3) authors,"
             "(SELECT count(*) FROM channels WHERE workspace_id=?1 AND kind<>'dm') channels,"
             "(SELECT count(*) FROM members WHERE workspace_id=?1 AND role<>'guest') seats,"
             "(SELECT count(*) FROM members WHERE workspace_id=?1 AND role='guest') guests,"
             "(SELECT count(*) FROM rooms r JOIN channels c ON c.id=r.channel_id WHERE c.workspace_id=?1 AND "
             "(?2=0 OR c.id=?2) AND r.created>=?3) meetings,"
             "(SELECT coalesce(sum(f.size),0) FROM files f JOIN messages m ON m.id=f.message_id JOIN channels "
             "c ON c.id=m.channel_id WHERE c.workspace_id=?1 AND (?2=0 OR c.id=?2)) bytes,"
             "(SELECT coalesce(sum(length(CAST(m.body AS BLOB))),0) FROM messages m JOIN channels c ON "
             "c.id=m.channel_id WHERE c.workspace_id=?1 AND (?2=0 OR c.id=?2)) text_bytes",
             "iii", ws, ch, since));
    add(out, "activity",
        rows(c->db,
             "SELECT date(m.created,'unixepoch') day,count(*) messages,count(DISTINCT m.user_id) authors "
             "FROM messages m JOIN channels c ON c.id=m.channel_id WHERE c.workspace_id=? AND (?=0 OR c.id=?) "
             "AND m.created>=? "
             "GROUP BY day ORDER BY day",
             "iiii", ws, ch, ch, since));
    if (!ch)
        add(out, "channels",
            rows(c->db,
                 "SELECT c.id,c.name,c.kind,count(m.id) messages,count(DISTINCT m.user_id) authors FROM "
                 "channels c "
                 "LEFT JOIN messages m ON m.channel_id=c.id AND m.created>=? WHERE c.workspace_id=? AND "
                 "c.kind<>'dm' AND (c.members_only=0 OR EXISTS(SELECT 1 FROM channel_members cm WHERE "
                 "cm.channel_id=c.id AND cm.user_id=?)) GROUP BY c.id ORDER BY messages DESC,c.name LIMIT 20",
                 "iii", since, ws, c->actor->id));
    if (ch)
        add(out, "people",
            rows(c->db,
                 "SELECT coalesce(m.original_author," CHAT_USER_NAME("u","?3") ",'Former teammate') name,count(*) "
                 "messages,max(m.created) last "
                 "FROM messages m LEFT JOIN users u ON u.id=m.user_id WHERE m.channel_id=?1 AND m.created>=?2 "
                 "GROUP BY u.id,m.original_author "
                 "ORDER BY messages DESC,name LIMIT 20",
                 "iii", ch, since,(Id)prefers_display_names(c)));
}

bare_response *insights(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false) || !c.workspace)
        return problem(r, 403, "Workspace access is required.");
    const char *view = param(r, "view");
    Id ws = c.workspace, actor = c.actor->id;
    bool permitted = admin(&c);
    Id days = integer(query(r, "days"));
    if (days != 7 && days != 90)
        days = 30;
#ifdef APP_HTML
    bool fragment = fragment_requested(r);
    bool ui_data = !strcmp(query(r, "data"), "1");
#endif
    Json *out = json_object_new_object();
    if (!strcmp(view, "search")) {
        add(out, "messages", search_messages(&c, query(r, "q"), integer(query(r, "before"))));
    } else if (!strcmp(view, "threads")) {
        workspace_threads(&c,out,integer(query(r,"before")),integer(query(r,"after")),
            integer(query(r,"through")),query(r,"filter"));
    } else if (!strcmp(view, "saved")) {
        Id before = integer(query(r, "before"));
        bool display=prefers_display_names(&c);
        Json *messages=rows(c.db,
                 "SELECT "
                 "m.id,m.channel_id,m.thread_id,CASE WHEN m.deleted_at IS NOT NULL THEN 'Message deleted' ELSE m.body END body,"
                 "m.created,coalesce(m.original_author," CHAT_USER_NAME("u","?5")
                 ",'Former teammate') author,"
                 "CASE WHEN c.kind='dm' THEN 'Direct message' ELSE c.name END channel "
                 "FROM messages m JOIN channels c ON c.id=m.channel_id LEFT JOIN users u ON u.id=m.user_id "
                 "LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=?1 WHERE c.workspace_id=?2 "
                 "AND " CHAT_CHANNEL_READER("c","cm","?3") " "
                 "AND EXISTS(SELECT 1 FROM saved s WHERE s.message_id=m.id AND s.user_id=?1) "
                 "AND m.id<?4 ORDER BY m.id DESC LIMIT 40",
                 "iisii", actor, ws, c.role, before ? before : (Id)9223372036854775807LL,(Id)display);
        for (size_t i=0;i<json_object_array_length(messages);i++)
            mention_text_preview(json_object_array_get_idx(messages,i),"body",&c,display);
        add(out,"messages",messages);
    } else if (!strcmp(view, "channel") && c.channel && channel_manage(&c)) {
        counts(out, &c, number(c.db, "SELECT unixepoch()-(?-1)*86400", "i", days));
    } else if (!strcmp(view, "workspace") && permitted) {
        counts(out, &c, number(c.db, "SELECT unixepoch()-(?-1)*86400", "i", days));
#ifdef APP_HTML
        if (fragment || ui_data)
            add_int(out, "seat_bytes", number(c.db,
                "SELECT (SELECT coalesce(sum(length(CAST(m.body AS BLOB))),0) FROM messages m "
                "JOIN channels c ON c.id=m.channel_id JOIN members seat ON seat.workspace_id=c.workspace_id "
                "AND seat.user_id=m.user_id WHERE c.workspace_id=?1 AND seat.role<>'guest') + "
                "(SELECT coalesce(sum(f.size),0) FROM files f JOIN messages m ON m.id=f.message_id "
                "JOIN channels c ON c.id=m.channel_id JOIN members seat ON seat.workspace_id=c.workspace_id "
                "AND seat.user_id=f.user_id WHERE c.workspace_id=?1 AND seat.role<>'guest')", "i", ws));
#endif
    } else if (!strcmp(view, "organization") && permitted) {
        Id org = number(c.db, "SELECT org_id FROM workspaces WHERE id=?", "i", ws);
        Id since = number(c.db, "SELECT unixepoch()-(?-1)*86400", "i", days);
        add(out, "workspaces",
            rows(c.db,
                 "SELECT w.id,w.name,"
                 "(SELECT count(*) FROM members mem WHERE mem.workspace_id=w.id AND mem.role<>'guest') seats,"
                 "(SELECT count(*) FROM channels c WHERE c.workspace_id=w.id AND c.kind<>'dm') channels,"
                 "(SELECT count(*) FROM messages m JOIN channels c ON c.id=m.channel_id WHERE "
                 "c.workspace_id=w.id AND m.created>=?1) messages,"
                 "(SELECT count(DISTINCT m.user_id) FROM messages m JOIN channels c ON c.id=m.channel_id WHERE "
                 "c.workspace_id=w.id AND m.created>=?1) authors,"
                 "(SELECT coalesce(sum(f.size),0) FROM files f JOIN messages m ON m.id=f.message_id JOIN "
                 "channels c ON c.id=m.channel_id WHERE c.workspace_id=w.id) bytes,"
                 "(SELECT coalesce(sum(length(CAST(m.body AS BLOB))),0) FROM messages m JOIN channels c ON "
                 "c.id=m.channel_id WHERE c.workspace_id=w.id) text_bytes,"
                 "(SELECT count(*) FROM rooms r JOIN channels c ON c.id=r.channel_id WHERE c.workspace_id=w.id "
                 "AND r.created>=?1) meetings "
                 "FROM workspaces w JOIN members own ON own.workspace_id=w.id AND own.user_id=?2 AND own.role "
                 "IN('owner','admin') "
                 "WHERE w.org_id=?3 ORDER BY w.name",
                 "iii", since, actor, org));
        add(out, "totals",
            rows(c.db,
                 "WITH scope AS (SELECT w.id FROM workspaces w JOIN members my ON my.workspace_id=w.id WHERE "
                 "w.org_id=?1 AND my.user_id=?2 "
                 "AND my.role IN('owner','admin')), activity AS (SELECT m.user_id,m.created FROM messages m "
                 "JOIN channels c ON c.id=m.channel_id "
                 "JOIN scope s ON s.id=c.workspace_id WHERE m.created>=?3) "
                 "SELECT (SELECT count(*) FROM scope) workspaces,(SELECT count(DISTINCT m.user_id) FROM "
                 "members m JOIN scope s ON s.id=m.workspace_id "
                 "WHERE m.role<>'guest') unique_seats,(SELECT count(DISTINCT user_id) FROM activity) "
                 "active_authors",
                 "iii", org, actor, since));
        add(out, "activity",
            rows(c.db,
                 "SELECT date(m.created,'unixepoch') day,count(*) messages,count(DISTINCT m.user_id) authors "
                 "FROM workspaces w JOIN members own ON own.workspace_id=w.id AND own.user_id=?2 AND own.role "
                 "IN('owner','admin') "
                 "JOIN channels c ON c.workspace_id=w.id JOIN messages m ON m.channel_id=c.id "
                 "WHERE w.org_id=?1 AND m.created>=?3 GROUP BY day ORDER BY day",
                 "iii", org, actor, since));
    } else if (!strcmp(view, "audit") && permitted) {
        Id before = integer(query(r, "before"));
        enum { audit_page_size=60 };
        Json *events=rows(c.db,
            "SELECT a.id,a.created,a.action,a.detail,coalesce(" CHAT_USER_NAME("u","?3") ",'System') actor FROM audit a LEFT "
            "JOIN users u ON u.id=a.actor WHERE a.workspace_id=?1 AND a.id<?2 ORDER BY a.id DESC LIMIT ?4",
            "iiii",ws,before>0 ? before : (Id)9223372036854775807LL,(Id)prefers_display_names(&c),(Id)audit_page_size+1);
        Id next=0;
        if (events && json_object_array_length(events)>audit_page_size) {
            next=val(json_object_array_get_idx(events,audit_page_size-1),"id");
            json_object_array_del_idx(events,audit_page_size,1);
        }
        add(out,"events",events);
        add_int(out,"next",next);
    } else if (!strcmp(view, "settings") && permitted) {
        add(out, "workspace", rows(c.db,
            "SELECT w.id,w.name,w.color,w.retention,w.icon_version,w.message_edit_minutes,w.inactive_member_days,"
            "coalesce(s.mode,'invite') signup_mode,coalesce(s.domain,'') signup_domain "
            "FROM workspaces w LEFT JOIN signup_rules s ON s.workspace_id=w.id "
            "WHERE w.id=?", "i", ws));
#ifdef APP_HTML
        const char *tab = query(r, "tab");
        if ((!fragment && !ui_data) || !*tab || !strcmp(tab, "apps"))
#endif
        add(out, "integrations",
            rows(c.db,
                 "SELECT i.id,i.name,i.kind,i.protocol,i.endpoint,i.enabled,i.channel_id,c.name channel,"
                 "(SELECT command FROM slash_commands WHERE integration_id=i.id) command,"
                 "(SELECT count(*) FROM bare_webhook_deliveries d WHERE d.subscription='integration:'||i.id "
                 "AND d.status='delivered') delivered,"
                 "(SELECT count(*) FROM bare_webhook_deliveries d WHERE d.subscription='integration:'||i.id "
                 "AND d.status='failed') failed "
                 "FROM integrations i LEFT JOIN channels c ON c.id=i.channel_id WHERE i.workspace_id=? AND "
                 "(i.channel_id IS NULL OR c.members_only=0 OR EXISTS(SELECT 1 FROM channel_members cm WHERE cm.channel_id=c.id "
                 "AND cm.user_id=?)) ORDER BY i.id DESC",
                 "ii", ws, actor));
        add_int(out, "sso", getenv("CHAT_SSO_KEY") && strlen(getenv("CHAT_SSO_KEY")) >= 32);
#ifdef APP_HTML
        if ((!fragment && !ui_data) || !*tab || choice(tab, "signup", "people")) {
#endif
        add(out, "signup_links", rows(c.db,
            "SELECT id,name,revoked,CASE WHEN revoked=0 THEN '/login?join='||token END url "
            "FROM signup_links WHERE workspace_id=? ORDER BY id", "i", ws));
#ifdef APP_HTML
            if (ui_data) {
                add_int(out, "signup_enabled", number(c.db,
                    "SELECT 1 FROM signup_rules WHERE workspace_id=? AND mode<>'invite'", "i", ws));
                add_int(out, "signup_mail_ready", account_mail_ready(bare_request_app_context(r)));
            }
        }
#endif
    } else {
        json_object_put(out);
        context_close(&c);
        return problem(r, 403, "This view requires permission.");
    }
#ifdef APP_HTML
    if (fragment || ui_data) {
        add_int(out, "is_admin", permitted);
        if (!c.channel && choice(view, "workspace", "organization")) {
            Id channel = integer(query(r, "channel")), actual = 0;
            if (channel && channel_access(c.db, channel, actor, &actual, NULL) && actual == ws) {
                c.channel = channel;
                add_int(out, "can_manage_channel", channel_manage(&c));
                c.channel = 0;
            }
        }
        if (fragment) {
            bare_response *response = view_insights(&c, out, view, days);
            context_close(&c);
            return response;
        }
    }
#endif
    context_close(&c);
    return reply(r, out, 200);
}
