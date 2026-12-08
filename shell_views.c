#include "views.h"
#include <time.h>
#include <stdio.h>
#include <string.h>

void view_avatar(Buffer *b, Json *person, const char *presence)
{
    const char *color = str(person, "color");
    const char *const options[] = {"lavender", "pink", "violet", "teal", "peach", "blue", "green"};
    const char *allowed = options[0];
    for (size_t i = 0; i < sizeof(options) / sizeof(*options); ++i)
        if (!strcmp(color, options[i]))
            allowed = options[i];
    buf(b, "<span class=\"avatar-wrap\"><span class=\"avatar %s\" title=\"", allowed);
    escape(b, str(person, "name"));
    buf(b, "\">");
    const char *initials = str(person, "initials");
    Id avatar_user = val(person,"avatar_user") ? val(person,"avatar_user") : val(person,"id");
    Id version = val(person,"avatar_version");
    if (avatar_user && version) {
        Id workspace = val(person,"profile_ws");
        buf(b,"<img src=\"");
        if (workspace) buf(b,"/w/%lld",workspace);
        buf(b,"/avatars/%lld?v=%lld\" alt=\"\" loading=\"lazy\">",avatar_user,version);
    } else escape(b, *initials ? initials : "?");
    buf(b, "</span>");
    if (presence)
        buf(b, "<span class=\"presence-indicator %s\" title=\"%s\" aria-label=\"%s\" role=\"img\"></span>",
            presence,presence,presence);
    buf(b, "</span>");
}

void view_person_name(Buffer *b, Json *person, bool display, bool alternate)
{
    escape(b,person_name(person,display));
    const char *other=person_alternate(person,display);
    if (alternate && *other) {
        buf(b," <span class=\"alternate-name\">(%s",display || *other=='@' ? "" : "@");
        escape(b,other);
        buf(b,")</span>");
    }
}

static const char *channel_icon(Json *channel)
{
    return !strcmp(str(channel, "kind"), "private") ? "lock" : "hash";
}

static void conversation_badge(Buffer *b, Json *channel)
{
    if (strcmp(str(channel, "kind"), "dm")) view_icon(b, channel_icon(channel));
    else if (flag(channel, "group_dm")) view_icon(b, "users");
    else view_avatar(b, channel, person_presence(channel,"online"));
}

void view_conversation_url(Buffer *b, const char *key, const char *kind, Id id, const char *slug)
{
    bool dm = !strcmp(kind, "dm");
    buf(b, "/app/%s/%s/%lld", key, dm ? "dm" : "channel", id);
    if (!dm && slug_ok(slug)) buf(b, "-%s", slug);
}

static void nav_row(Buffer *b, const char *ws, Json *channel)
{
    Id id = val(channel, "id"), unread = val(channel, "unread");
    bool dm = !strcmp(str(channel, "kind"), "dm"), group = flag(channel, "group_dm");
    Id contact = dm && !group ? val(channel,"avatar_user") : 0;
    if (contact) buf(b,"<div class=\"side-contact-row\">");
    buf(b, "<a href=\"");
    view_conversation_url(b, ws, str(channel,"kind"), id, str(channel,"slug"));
    buf(b, "\" class=\"side-row%s\" data-channel=\"%lld\">", unread ? " unread" : "", id);
    if (contact) buf(b,"<span class=\"side-contact-space\" aria-hidden=\"true\"></span>");
    else if (dm) conversation_badge(b, channel);
    else view_icon(b, channel_icon(channel));
    buf(b, "<span class=\"side-label\"");
    if (contact && *str(channel,"alternate_name")) {
        buf(b," title=\"");
        escape(b,str(channel,"alternate_name"));
        buf(b,"\"");
    }
    buf(b,">");
    escape(b, str(channel, "name"));
    buf(b, "</span>");
    const char *emoji = str(channel, "status_emoji");
    Id until = val(channel, "status_until");
    if (dm && !group && *emoji && (!until || until > (Id)time(NULL))) {
        buf(b, "<span class=\"side-status\" title=\"");
        escape(b, str(channel, "status_text"));
        buf(b, "\">");
        escape(b, emoji);
        buf(b, "</span>");
    }
    if (unread > 99) buf(b, "<span class=\"count\">99+</span>");
    else if (unread) buf(b, "<span class=\"count\">%lld</span>", unread);
    buf(b, "</a>");
    if (contact) {
        buf(b,"<button type=\"button\" class=\"side-contact\" data-do=\"mention-profile\" aria-haspopup=\"dialog\" "
            "data-user=\"%lld\" aria-label=\"View profile for ",contact);
        escape(b,str(channel,"name"));
        buf(b,"\">");
        conversation_badge(b,channel);
        buf(b,"</button></div>");
    }
}

static int compare_number(Id a, Id b) { return (a > b) - (a < b); }

static int compare_sidebar(const void *left, const void *right)
{
    Json *a = *(Json *const *)left, *b = *(Json *const *)right;
    if (flag(a,"section_unread")) {
        int order = compare_number(flag(b,"unread"), flag(a,"unread"));
        if (order) return order;
    }
    const char *sort = str(a,"section_sort");
    int order = !strcmp(sort,"alphabetical") ? strcasecmp(str(a,"name"),str(b,"name")) :
        !strcmp(sort,"recent") ? compare_number(val(b,"activity_at"),val(a,"activity_at")) :
        !strcmp(sort,"oldest") ? compare_number(val(a,"activity_at"),val(b,"activity_at")) : 0;
    return order ? order : compare_number(val(a,"id"),val(b,"id"));
}

static void section(Buffer *b, const char *ws, const char *name, const char *key, Json *channels, Json *options,
                    const char *op, const char *label)
{
    bool custom = !strncmp(key, "custom-", 7), dm = !strcmp(key, "direct");
    buf(b, "<section class=\"side-section\"><div class=\"side-heading\"><button type=\"button\" class=\"section-toggle icon-button\" "
           "data-collapse=\"%s\" aria-controls=\"list-%s\" aria-expanded=\"true\" aria-label=\"Toggle ", key,key);
    escape(b,name);
    buf(b, "\">");
    view_icon(b, "chevron-down");
    buf(b, "</button><button type=\"button\" class=\"section-name\" data-do=\"section-menu\" data-section=\"%s\" aria-haspopup=\"dialog\"",key);
    if (!custom) buf(b," aria-label=\"%s\"",dm?"Direct message section options":"Channel section options");
    buf(b,">");
    escape(b, name);
    buf(b, "</button>");
    if (op) {
        buf(b, "<button type=\"button\" class=\"icon-button\" data-do=\"%s\" aria-label=\"",op);
        escape(b, label);
        buf(b, "\">");
        view_icon(b, custom ? "ellipsis" : "plus");
        buf(b, "</button>");
    }
    buf(b, "</div><div id=\"list-%s\">",key);
    const char *sort = str(options,"sort");
    if (view_count(channels) > 1 && (flag(options,"unread_first") || (*sort && strcmp(sort,"default")))) {
        for (size_t i = 0; i < view_count(channels); ++i) {
            Json *channel = view_row(channels,i);
            add_int(channel,"section_unread",flag(options,"unread_first"));
            add_text(channel,"section_sort",sort);
        }
        json_object_array_sort(channels,compare_sidebar);
    }
    for (size_t i = 0; i < view_count(channels); ++i)
        nav_row(b, ws, view_row(channels, i));
    if (custom && !view_count(channels))
        buf(b, "<small class=\"loading-label\">Move a channel here from its details.</small>");
    if (dm) view_button(b, "data-do", op, "side-add", "plus", "New message");
    buf(b, "</div></section>");
}

static void number_key(char key[32], Id id) { snprintf(key, 32, "%lld", id); }

void view_workspace_icon(Buffer *b, Id workspace, Id version, const char *name)
{
    buf(b,"<span class=\"workspace-icon\" aria-hidden=\"true\">");
    if (version)
        buf(b,"<img src=\"/w/%lld/icon?v=%lld\" alt=\"\" width=\"48\" height=\"48\">",workspace,version);
    else {
        char initials[9]={0};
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
        escape(b,*initials?initials:"·");
    }
    buf(b,"</span>");
}

bare_response *view_sidebar(Context *c, Json *state)
{
    Buffer b = {0};
    Json *me = item(state, "me"), *ws = item(state, "workspaces");
    buf(&b, "<template data-slot=\"profile-toggle\">");
    view_avatar(&b, me, person_presence(me,"seen"));
    const bool on_call=*str(me,"live_call_status");
    const char *status=str(me,on_call ? "live_call_status" : "status_text");
    const char *emoji=str(me,on_call ? "live_call_emoji" : "status_emoji");
    Id expiry = on_call ? 0 : val(me, "status_until");
    bool active_status = !expiry || expiry > (Id)time(NULL);
    if (active_status && *emoji) {
        buf(&b, "<span class=\"profile-status-badge\" title=\"");
        escape(&b,status);
        buf(&b, "\">");
        escape(&b,emoji);
        buf(&b, "</span>");
    }
    buf(&b, "</template><template data-slot=\"profile-label\"><div class=\"account-summary\">");
    view_avatar(&b,me,person_presence(me,"seen"));
    buf(&b,"<div><b>");
    view_person_name(&b,me,flag(me,"show_display"),true);
    buf(&b, "</b><small>");
    escape(&b, str(me, "email"));
    buf(&b, "</small></div></div>");
    if ((active_status && (*status || *emoji)) || val(me,"snoozed_until")>(Id)time(NULL))
        buf(&b,"<div class=\"account-statuses\">");
    if (active_status && (*status || *emoji)) {
        buf(&b,"<span class=\"account-status\">");
        escape(&b,emoji);
        buf(&b," ");
        escape(&b,status);
        buf(&b,"</span>");
    }
    if (val(me,"snoozed_until")>(Id)time(NULL))
        buf(&b,"<span class=\"account-status account-snoozed\"><i class=\"icon i-clock\" aria-hidden=\"true\"></i> Notifications snoozed</span>");
    if ((active_status && (*status || *emoji)) || val(me,"snoozed_until")>(Id)time(NULL))
        buf(&b,"</div>");
    buf(&b, "</template><template data-slot=\"rail-workspace-icon\">");
    Json *current=NULL;
    for (size_t i=0;i<view_count(ws);++i)
        if (val(view_row(ws,i),"id")==c->workspace) current=view_row(ws,i);
    view_workspace_icon(&b,c->workspace,val(current,"icon_version"),str(current,"name"));
    buf(&b, "</template><template data-slot=\"mobile-workspace-icon\">");
    if (val(current,"icon_version"))
        view_workspace_icon(&b,c->workspace,val(current,"icon_version"),str(current,"name"));
    buf(&b, "</template><template data-slot=\"workspace-menu\"><div class=\"pop-profile\"><b>Workspaces</b></div>");
    for (size_t i = 0; i < view_count(ws); ++i) {
        Json *work = view_row(ws, i);
        Id id = val(work, "id");
        buf(&b, "<button type=\"button\" data-switch=\"%lld\"%s>", id,
            id==c->workspace?" aria-current=\"true\"":"");
        view_workspace_icon(&b,id,val(work,"icon_version"),str(work,"name"));
        buf(&b,"<span class=\"workspace-menu-name\">");
        escape(&b, str(work, "name"));
        buf(&b,"</span><span class=\"workspace-unread-count\" data-workspace-unread hidden aria-hidden=\"true\"></span>"
            "<span class=\"sr-only\" data-workspace-unread-label hidden></span>");
        if (id==c->workspace) view_icon(&b,"check");
        buf(&b, "</button>");
    }
    const app_state *app=bare_request_app_context(c->req);
    if (!app->dedicated_workspace && c->workspace && !strcmp(c->role, "owner"))
        view_button(&b, "data-do", "new-workspace", "", "plus", "Create workspace");
    buf(&b, "</template><template data-slot=\"sidebar-groups\">");
    if (c->workspace) {
        Json *channels = item(state, "channels"), *sections = item(state, "sections"),
             *placements = item(state, "placements"), *orders = item(state,"sidebar_orders");
        Json *channel_order = NULL, *dm_order = NULL;
        for (size_t i = 0; i < view_count(orders); ++i) {
            Json *order = view_row(orders,i);
            if (!strcmp(str(order,"section"),"channels")) channel_order = order;
            else dm_order = order;
        }
        Json *buckets = json_object_new_object(), *by_channel = json_object_new_object();
        Json *direct = json_object_new_array(), *regular = json_object_new_array();
        for (size_t i = 0; i < view_count(placements); i++) {
            Json *placement = view_row(placements, i);
            char key[32];
            number_key(key, val(placement, "channel_id"));
            add_int(by_channel, key, val(placement, "section_id"));
        }
        for (size_t i = 0; i < view_count(channels); i++) {
            Json *channel = view_row(channels, i);
            char key[32];
            number_key(key, val(channel, "id"));
            Id id = val(by_channel, key);
            Json *bucket = !strcmp(str(channel, "kind"), "dm") ? direct : regular;
            if (id) {
                number_key(key, id);
                bucket = item(buckets, key);
                if (!bucket) {
                    bucket = json_object_new_array();
                    add(buckets, key, bucket);
                }
            }
            json_object_array_add(bucket, json_object_get(channel));
        }
        for (size_t i = 0; i < view_count(sections); i++) {
            Json *s = view_row(sections, i);
            char key[32], item_key[48];
            number_key(key, val(s, "id"));
            snprintf(item_key, sizeof(item_key), "custom-%s", key);
            section(&b, c->workspace_key, str(s, "name"), item_key, item(buckets, key), s, NULL, NULL);
        }
        bool guest = !strcmp(c->role, "guest");
        section(&b, c->workspace_key, "Channels", "channels", regular, channel_order, guest ? NULL : "new-channel", "Create channel");
        section(&b, c->workspace_key, "Direct messages", "direct", direct, dm_order, "dms", "New direct message");
        view_button(&b, "data-do", "new-section", "side-add", "plus", "Create section");
        json_object_put(regular);
        json_object_put(direct);
        json_object_put(by_channel);
        json_object_put(buckets);
    }
    buf(&b, "</template>");
    json_object_put(state);
    return html(c->req, &b, 200);
}

bare_response *view_recent_chats(bare_request *r)
{
    enum { limit = 12 };
    const char *ids = query(r, "channels");
    size_t size = strlen(ids);
    Json *requested = size <= limit * 21 + 2 ? read_json((bare_str){.data = ids, .len = size}) : NULL;
    if (!json_object_is_type(requested, json_type_array) || view_count(requested) > limit) {
        json_object_put(requested);
        return problem(r, 400, "Invalid recent conversations.");
    }
    Context c;
    if (!context_open(&c, r, false)) {
        json_object_put(requested);
        return problem(r, 503, "Recent chats are unavailable.");
    }
    Buffer b = {0};
    for (size_t i = 0; i < view_count(requested); ++i) {
        Json *id = view_row(requested, i);
        if (!json_object_is_type(id, json_type_int)) continue;
        c.channel = json_object_get_int64(id);
        if (c.channel <= 0 || !channel_access(c.db, c.channel, c.actor->id, &c.workspace, &c.role)) continue;
        Json *channel = view_channel(&c);
        if (!channel) continue;
        sqlite3_stmt *work = sql(c.db, "SELECT name,url_key FROM workspaces WHERE id=?", "i", c.workspace);
        const char *name = work && sqlite3_step(work) == SQLITE_ROW ? col(work, 0) : "";
        if (!b.len) buf(&b, "<ul class=\"recent-list\" role=\"list\">");
        buf(&b, "<li><a class=\"recent-link\" href=\"");
        view_conversation_url(&b,col(work,1),str(channel,"kind"),c.channel,str(channel,"slug"));
        buf(&b, "\" data-channel=\"%lld\" data-recent-workspace=\"%lld\"><span class=\"channel-badge\" aria-hidden=\"true\">",
            c.channel, c.workspace);
        conversation_badge(&b, channel);
        buf(&b, "</span><span class=\"recent-label\"><strong>");
        escape(&b, str(channel, "name"));
        buf(&b, "</strong><small>");
        escape(&b, name);
        buf(&b, "</small></span>");
        view_icon(&b, "chevron-right");
        buf(&b, "</a></li>");
        sqlite3_finalize(work);
        json_object_put(channel);
    }
    if (b.len) buf(&b, "</ul>");
    else buf(&b, "<p class=\"recent-status\">Other conversations you open will appear here.</p>");
    sqlite3_close(c.db);
    json_object_put(requested);
    return html(r, &b, 200);
}

static void drawer_link(Buffer *b, const char *icon, const char *label, const char *action, const char *href)
{
    if (action) buf(b, "<button type=\"button\" class=\"drawer-link\" data-do=\"%s\">", action);
    else buf(b, "<a class=\"drawer-link\" href=\"%s\">", href);
    view_icon(b, icon);
    buf(b, "<span>");
    escape(b, label);
    buf(b, "</span>");
    view_icon(b, "chevron-right");
    buf(b, "%s", action ? "</button>" : "</a>");
}

bare_response *view_details(Context *c, Json *channel, Json *details)
{
    Buffer b = {0};
    bool dm = !strcmp(str(channel, "kind"), "dm"), priv = !strcmp(str(channel, "kind"), "private");
    bool display = flag(details,"show_display");
    bool manage = flag(details, "can_manage"), guest = !strcmp(c->role, "guest");
    bool joined=flag(channel,"joined"), locked=val(channel,"auto_join")==1, archived=val(channel,"archived")!=0;
    const char *icon = dm ? "messages-square" : channel_icon(channel);
    const char *kind = dm ? (flag(channel, "group_dm") ? "Group message" : "Direct message") :
                       priv ? "Private channel" : "Public channel";
    Json *people = item(details, "members"), *recordings = item(details, "recordings");
    Id members = val(details, "member_count");
    buf(&b, "<template data-slot=\"channel-badge\">");
    Id recipient=val(channel,"avatar_user");
    if (dm && recipient) {
        buf(&b,"<button type=\"button\" class=\"header-contact\" data-do=\"mention-profile\" data-user=\"%lld\" "
            "aria-haspopup=\"dialog\" aria-label=\"View profile for ",recipient);
        escape(&b,str(channel,"name"));
        buf(&b,"\">");
    }
    conversation_badge(&b, channel);
    if (dm && recipient) buf(&b,"</button>");
    buf(&b, "</template><template data-slot=\"face-stack\">");
    for (size_t i = 0; i < view_count(people) && i < 3; i++) {
        Json *p = view_row(people,i);
        buf(&b,"<button type=\"button\" class=\"header-contact\" data-do=\"mention-profile\" data-user=\"%lld\" "
            "aria-haspopup=\"dialog\" aria-label=\"View profile for ",val(p,"id"));
        escape(&b,person_name(p,display));
        buf(&b,"\">");
        view_avatar(&b,p,NULL);
        buf(&b,"</button>");
    }
    if (members) buf(&b, "<button type=\"button\" class=\"face-count\" data-do=\"details\" title=\"Channel members\" "
        "aria-label=\"Channel members\">%lld</button>", members);
    buf(&b, "</template><template data-slot=\"channel-preview\">");
    if (!dm && !joined && !archived) {
        buf(&b,"<div class=\"channel-preview-banner\"><span class=\"directory-channel-icon\">");
        view_icon(&b,icon);
        buf(&b,"</span><div><strong>You’re previewing #");
        escape(&b,str(channel,"name"));
        buf(&b,"</strong><p>");
        const char *topic=str(channel,"topic");
        escape(&b,*topic ? topic : "Read the conversation and see if it’s a good fit.");
        buf(&b,"</p><small>%s · %lld %s</small></div>",kind,members,members==1?"member":"members");
        if (!priv && !guest) view_button(&b,"data-do","join-channel","primary","plus","Join channel");
        buf(&b,"</div>");
    }
    buf(&b, "</template><template data-slot=\"channel-resources\">");
    if (joined && !archived) view_channel_resources(&b,c);
    buf(&b, "</template><template data-slot=\"drawer-title\">%s</template>"
           "<template data-slot=\"drawer-body\"%s><div class=\"drawer-cover\"><span class=\"channel-badge\">",
        dm ? "Conversation details" : "Channel details", manage ? " data-can-manage" : "");
    view_icon(&b, icon);
    buf(&b, "</span><h3>%s", dm ? "" : "#");
    escape(&b, str(channel, "name"));
    buf(&b, "</h3><p>");
    const char *topic = str(channel, "topic");
    if (dm && !flag(channel,"group_dm") && *str(channel,"alternate_name")) {
        buf(&b,"(");
        escape(&b,str(channel,"alternate_name"));
        buf(&b,")");
    } else escape(&b, dm ? "" : *topic ? topic : "No topic has been added.");
    buf(&b, "</p><div class=\"drawer-meta\">");
    view_icon(&b, dm ? icon : priv ? "lock" : "globe");
    buf(&b, " %s</div></div><section class=\"drawer-block\"><h3>Members <small>%lld</small></h3>", kind, members);
    for (size_t i = 0; i < view_count(people); i++) {
        Json *p = view_row(people, i);
        Id user = val(p,"id");
        buf(&b, "<a class=\"drawer-user\" href=\"/app/%s/profile/%s\" data-do=\"mention-profile\" aria-haspopup=\"dialog\" data-user=\"%lld\">",
            c->workspace_key,str(p,"profile_key"),user);
        view_avatar(&b, p, person_presence(p,"seen"));
        buf(&b, "<b>");
        view_person_name(&b,p,display,true);
        buf(&b, "%s</b><small>%s</small></a>", user == c->actor->id ? " (you)" : "",
            flag(p, "manager") ? "Manager" : !strcmp(str(p, "role"), "guest") ? "Guest" : "");
    }
    if (!view_count(people)) buf(&b, "<p class=\"form-caption\">No members yet.</p>");
    if (manage && !dm) drawer_link(&b, "users", "Manage members", "channel-members", NULL);
    else if (!dm && !priv && !guest && !joined && !archived) drawer_link(&b, "plus", "Join channel", "join-channel", NULL);
    else if (members > (Id)view_count(people)) drawer_link(&b, "users", "View members", "channel-members", NULL);
    buf(&b, "</section><section class=\"drawer-block\"><h3>Conversation</h3>");
    if (!archived && joined)
        drawer_link(&b, "folder-open", "Move to section", "move-channel", NULL);
    drawer_link(&b, "check", "Mark conversation as read", "mark-read", NULL);
    if (dm) drawer_link(&b,"x","Close direct message","hide-chat",NULL);
    else if (manage && val(channel,"archived")) {
        drawer_link(&b,"rotate-ccw","Restore channel","restore-chat",NULL);
        if (admin(c)) drawer_link(&b,"trash","Delete channel","delete-chat",NULL);
    } else if (manage && !locked) drawer_link(&b,"folder-open","Archive channel","archive-chat",NULL);
    if (!dm && !archived && !locked && joined)
        drawer_link(&b,"x","Leave channel","leave-channel",NULL);
    if (!dm && !priv && !archived && !locked && admin(c))
        drawer_link(&b,"lock","Make channel private","make-channel-private",NULL);
    if (manage) {
        char url[100];
        snprintf(url, sizeof(url), "/w/%lld/c/%lld/export", c->workspace, c->channel);
        drawer_link(&b, "chart-no-axes-column", "Channel insights", "channel-analytics", NULL);
        drawer_link(&b, "download", "Export conversation", NULL, url);
    }
    if (flag(details, "can_convert")) drawer_link(&b, "lock", "Convert to private channel", "convert-dm", NULL);
    if (manage && !dm) drawer_link(&b, "square-pen", "Edit channel", "edit-channel", NULL);
    buf(&b, "</section>");
    if (view_count(recordings)) {
        buf(&b, "<section class=\"drawer-block\"><h3>Meeting recordings</h3>");
        for (size_t i = 0; i < view_count(recordings); ++i) {
            Json *file = view_row(recordings, i);
            buf(&b, "<a class=\"drawer-link\" href=\"/files/%s\" target=\"_blank\" rel=\"noopener\">", str(file, "public_id"));
            view_icon(&b, "video");
            buf(&b, "<span>");
            escape(&b, str(file, "name"));
            buf(&b, "</span>");
            view_icon(&b, "external-link");
            buf(&b, "</a>");
        }
        buf(&b, "</section>");
    }
    buf(&b, "</template>");
    json_object_put(channel);
    json_object_put(details);
    return html(c->req, &b, 200);
}
