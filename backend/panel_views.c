#include "views.h"
#include "embedded.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

bool fragment_requested(bare_request *r)
{
    return !strcmp(query(r, "fragment"), "1");
}

bool document_requested(bare_request *r)
{
    bare_method method = bare_request_method(r);
    if (method != BARE_GET && method != BARE_HEAD) return false;
    const bare_route *route = bare_request_route(r);
    bare_str dest = bare_request_header(r, "Sec-Fetch-Dest");
    if ((route && route->api) || (dest.len && !matching(dest, "document") && !matching(dest, "empty")) ||
        bare_request_header(r, "HX-Request").len || fragment_requested(r)) return false;
    if (!strstr(request_string(r, bare_request_header(r, "Accept")), "text/html")) return false;
    const char *path = request_string(r, bare_request_path(r));
    return strncmp(path, "/api/", 5) && strncmp(path, "/hooks/", 7);
}

bare_response *view_error_page(bare_request *r, int status)
{
    static const struct { int status; const char *title, *description; } pages[] = {
        {400, "Invalid request", "Check the link and try again."},
        {401, "Sign in to continue", "Your session may have expired. Sign in to open Super Simple Chat."},
        {403, "Access denied", "Ask a workspace admin if you need access."},
        {404, "Page not found", "This link may be out of date, or you may need an invitation to open it."},
        {405, "Action unavailable", "Open the workspace and try the action again."},
        {409, "Something changed", "Return to the workspace and try again."},
        {410, "This link has expired", "Ask for a new link if you still need access."},
        {413, "File too large", "Choose a smaller file or ask a workspace admin about the upload limit."},
        {422, "Check your request", "Review the link or return to the workspace and try again."},
        {429, "Too many requests", "Wait a moment and try again."},
        {500, "Something went wrong", "Super Simple Chat hit an unexpected error. Try again in a moment."},
        {503, "Super Simple Chat is temporarily unavailable", "Give it a moment, then try again."},
        {504, "This is taking too long", "The request timed out. Try again in a moment."},
    };
    const char *title = "This page is unavailable", *description = "Return to Super Simple Chat and try again.";
    for (size_t i = 0; i < sizeof(pages) / sizeof(*pages); ++i)
        if (pages[i].status == status) {
            title = pages[i].title;
            description = pages[i].description;
            break;
        }
    bool retry = status >= 500 || status == 429;
    const char *action = status == 401 ? "Sign in" : retry ? "Try again" : "Go to Super Simple Chat";
    const char *destination = status == 401 ? "/login" : retry ? "" : "/";
    char code[16];
    snprintf(code, sizeof(code), "%d", status);
    const bare_html_field fields[] = {
        {.name="asset_build",.value={app_asset_build,strlen(app_asset_build)}},
        {.name = "status", .value = {code, strlen(code)}},
        {.name = "title", .value = {title, strlen(title)}},
        {.name = "description", .value = {description, strlen(description)}},
        {.name = "action", .value = {action, strlen(action)}},
        {.name = "destination", .value = {destination, strlen(destination)}},
    };
    extern const bare_templates app_templates;
    bare_response *response = bare_html(r, status, &app_templates, "error", fields, sizeof(fields) / sizeof(*fields));
    bare_response_header(response, "Cache-Control", "private, no-store");
    return response;
}

size_t view_count(Json *array) { return array ? json_object_array_length(array) : 0; }
Json *view_row(Json *array, size_t i) { return array ? json_object_array_get_idx(array, i) : NULL; }

void view_icon(Buffer *b, const char *name)
{
    bare_html_format(b, "<i class=\"icon i-%s\" aria-hidden=\"true\"></i>", name);
}

void view_button(Buffer *b, const char *attribute, const char *action,
                 const char *style, const char *icon, const char *label)
{
    bare_html_format(b, "<button type=\"button\" class=\"%s\" %s=\"%s\">", style, attribute, action);
    if (icon)
        view_icon(b, icon);
    bare_html_format(b, "%s</button>", label);
}

void view_option(Buffer *b, const char *value, const char *label, bool selected)
{
    bare_html_format(b, "<option value=\"%s\"%s>%s</option>", value, selected ? " selected" : "", label);
}

void view_page(Buffer *b, const char *title, const char *extra)
{
    bare_html_format(b, "<div class=\"page-head\"><h1 tabindex=\"-1\">%s</h1>", title);
    html_raw(b, extra); /* Trusted markup: callers pass literal buttons. */
    bare_html_raw(b, BARE_STR("</div>"));
}

static void caption(Buffer *b, const char *text)
{
    bare_html_format(b, "<p class=\"form-caption\">%s</p>", text);
}

static void table_head(Buffer *b, const char *const *headers, size_t count)
{
    bare_html_format(b, "<div class=\"table-scroll\"><table><thead><tr>");
    for (size_t i = 0; i < count; i++) {
        bare_html_format(b, "<th scope=\"col\">%s</th>", headers[i]);
    }
    bare_html_format(b, "</tr></thead><tbody>");
}

static void td(Buffer *b, const char *text)
{
    bare_html_format(b, "<td>%s</td>", text);
}

static void numeric(Buffer *b, Id n)
{
    bare_html_format(b, "<td>%lld</td>", n);
}

void view_size(Buffer *b, Id n)
{
    const char *units[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB"};
    double count = n;
    size_t unit = 0;
    while (count >= 1024 && unit + 1 < sizeof(units) / sizeof(*units)) {
        count /= 1024;
        ++unit;
    }
    if (unit && (Id)count != count)
        bare_html_format(b, "%.1f %s", count, units[unit]);
    else
        bare_html_format(b, "%lld %s", (Id)count, units[unit]);
}

static void size_cell(Buffer *b, Id n)
{
    bare_html_format(b, "<td>");
    view_size(b, n);
    bare_html_format(b, "</td>");
}

static void local_time(Buffer *b, Id stamp, bool clock)
{
    char date[32] = "";
    time_t secs = (time_t)stamp;
    struct tm utc;
    if (gmtime_r(&secs, &utc))
        strftime(date, sizeof(date), clock ? "%b %e, %H:%M UTC" : "%b %e", &utc);
    bare_html_format(b, "<time data-local-time=\"%lld\"%s>%s</time>", stamp, clock ? " data-clock" : "", date);
}

static void box(Buffer *b, const char *title)
{
    bare_html_format(b, "<section class=\"data-box\"><div class=\"box-head\"><h2>%s</h2>", title);
}

static void browser_controls(Buffer *b, const char *label, bool channels)
{
    bare_html_format(b, "<div class=\"%s\"><div class=\"dialog-search\">", channels ? "directory-filters" : "member-filters");
    view_icon(b, "search");
    bare_html_format(b, "<input type=\"search\" maxlength=\"80\" data-focus aria-label=\"%s\" placeholder=\"%s\"></div>", label, label);
    if (channels) {
        bare_html_format(b, "<select aria-label=\"Filter channels\" data-directory-filter>");
        view_option(b, "all", "All channels", true);
        view_option(b, "joined", "My channels", false);
        view_option(b, "public", "Public channels", false);
        view_option(b, "private", "Private channels", false);
        bare_html_format(b, "</select>");
    }
    bare_html_format(b, "</div><div data-member-results aria-live=\"polite\"></div>"
           "<div class=\"member-pagination\" hidden><button class=\"secondary\" type=\"button\" "
           "data-member-prev>Previous</button><span data-member-page-label></span><button class=\"secondary\" "
           "type=\"button\" data-member-next>Next</button></div></div>");
}

void view_browser(Buffer *b, const Context *c, const char *view, Id target, const char *label)
{
    bool channels = !strcmp(view, "channels");
    if (channels) bare_html_format(b, "<div data-browser=\"/w/%lld/channels\">", c->workspace);
    else bare_html_format(b, "<div data-browser=\"/w/%lld/members/%s\" data-target=\"%lld\">", c->workspace, view, target);
    browser_controls(b, label, channels);
}

static void person_button(Buffer *b, const Context *c, Json *p, const char *action, const char *icon, bool display)
{
    const char *presence = person_presence(p,"seen");
    const Id id = val(p,"id");
    bool profile = !strcmp(action,"person");
    if (profile)
        bare_html_format(b, "<a class=\"people-row\" href=\"/app/%s/profile/%s\" data-do=\"profile\" "
               "data-user=\"%lld\" data-person=\"%lld\" data-name=\"", c->workspace_key,str(p,"profile_key"),id,id);
    else
        bare_html_format(b, "<button class=\"people-row\" type=\"button\" data-%s=\"%lld\" data-name=\"", action,id);
    bare_html_format(b, "%s\"", person_name(p,display));
    bare_html_attr(b, "aria-pressed", !strcmp(action, "pick") ? "false" : NULL);
    bare_html_raw(b, BARE_STR(">"));
    view_avatar(b, p, presence);
    bare_html_format(b, "<span><b>");
    view_person_name(b,p,display,true);
    bare_html_format(b, "</b><small>");
    const char *title=str(p,"job_title");
    bare_html_text(b, *title ? title : str(p,"role"));
    if (strcmp(presence,"offline")) bare_html_format(b," · %s",presence);
    if (*str(p,"status_text") && (!val(p,"status_until") || val(p,"status_until")>(Id)time(NULL))) {
        bare_html_format(b, " · %s %s", str(p,"status_emoji"), str(p,"status_text"));
    }
    bare_html_format(b, "</small></span>");
    view_icon(b, icon);
    bare_html_format(b, profile ? "</a>" : "</button>");
}

static void named_control(Buffer *b, Json *p, const char *tag, const char *class_name,
                          const char *attribute, const char *label, bool display)
{
    bare_html_format(b, "<%s ", tag);
    if (class_name) bare_html_format(b, "type=\"button\" class=\"%s\"", class_name);
    bare_html_format(b, " %s=\"%lld\" aria-label=\"%s %s\">", attribute, val(p, "id"), label, person_name(p,display));
}

static void group_row_action(Buffer *b, Id id, const char *name, bool add, const char *icon)
{
    const char *label = add ? "Add" : "Remove";
    bare_html_format(b, "<button type=\"button\" class=\"%s\" data-group-action=\"%lld\" data-group-name=\"%s\" aria-label=\"%s %s\">", add ? "secondary" : "group-remove", id, name, label, name);
    view_icon(b, icon);
    bare_html_format(b, "<span>%s</span></button>", label);
}

static void group_people(Buffer *b, Json *page, bool add, bool display)
{
    bare_html_format(b, "<ul class=\"group-rows\">");
    for (size_t i = 0; i < view_count(page); ++i) {
        Json *person = view_row(page, i);
        const char *title = str(person, "job_title"), *role = str(person, "role");
        bare_html_format(b, "<li>");
        view_avatar(b, person, person_presence(person, "seen"));
        bare_html_format(b, "<div class=\"group-row-label\"><b>");
        view_person_name(b, person, display, true);
        bare_html_format(b, "</b><small>%s", *title ? title : !strcmp(role, "guest") ? "Guest" : "Workspace member");
        if (*title && !strcmp(role, "guest")) bare_html_format(b, " · Guest");
        bare_html_format(b, "</small></div>");
        group_row_action(b, val(person, "id"), person_name(person, display), add, add ? "user-plus" : "x");
        bare_html_format(b, "</li>");
    }
    bare_html_format(b, "</ul>");
}

bare_response *view_members(Context *c, Json *page, const char *view, bool manager, bool display, Id next)
{
    const bool people = !strcmp(view, "people"), dm = !strcmp(view, "dm"),
               add = !strcmp(view, "channel-add"), group_add = !strcmp(view, "group-add"),
               channel = !strcmp(view, "channel"), group = !strcmp(view, "group") || group_add,
               invites = !strcmp(view, "invites"), storage = !strcmp(view, "storage");
    size_t count = view_count(page);
    Buffer b = {0};
    bare_html_format(&b, "<div data-member-page data-next=\"%lld\">", next);
    if (!count)
        caption(&b, group && !group_add && !*query(c->req, "q") && !integer(query(c->req, "after"))
                 ? "No one has joined this group yet." :
                 people || dm ? "No teammates found." : add || group_add ? "No eligible teammates found." :
                 invites ? "No matching invitations." : "No matching members.");
    else if (group) group_people(&b, page, group_add, display);
    else if (people || dm || add) {
        for (size_t i = 0; i < count; ++i)
            person_button(&b, c, view_row(page, i), dm ? "pick" : add ? "add-member" : "person",
                          dm || add ? "plus" : "chevron-right",display);
    } else if (channel) {
        bare_html_format(&b,"<ul class=\"channel-member-list\">");
        for (size_t i=0;i<count;i++) {
            Json *p=view_row(page,i);
            bool self=val(p,"id")==c->actor->id, guest=!strcmp(str(p,"role"),"guest");
            bare_html_format(&b,"<li>");
            view_avatar(&b,p,person_presence(p,"seen"));
            bare_html_format(&b,"<span class=\"channel-member-name\"><b>");
            view_person_name(&b,p,display,true);
            bare_html_format(&b, "</b><small>%s</small></span>", self?"You":*str(p,"job_title")?str(p,"job_title"):"Channel member");
            if (manager && !self && !guest) {
                named_control(&b,p,"select",NULL,"data-promote","Role for",display);
                view_option(&b,"member","Member",!flag(p,"manager"));
                view_option(&b,"manager","Manager",flag(p,"manager"));
                bare_html_format(&b,"</select>");
            } else bare_html_format(&b,"<span class=\"member-role\">%s</span>",flag(p,"manager")?"Manager":guest?"Guest":"Member");
            if (manager && !self) {
                named_control(&b,p,"button","icon-button","data-remove","Remove",display);
                view_icon(&b,"x");
                bare_html_format(&b,"</button>");
            }
            bare_html_format(&b,"</li>");
        }
        bare_html_format(&b,"</ul>");
    } else {
        if (invites)
            table_head(&b, (const char *[]){"Email", "Role", "Expires", "Delivery", "Actions"}, 5);
        else if (storage)
            table_head(&b, (const char *[]){"Teammate", "Role", "Messages in history", "Files", "Message text", "Total"}, 6);
        else
            table_head(&b, (const char *[]){"Teammate", "Email", "Role", "Action"}, 4);
        for (size_t i = 0; i < count; ++i) {
            Json *p = view_row(page, i);
            const char *role = str(p, "role");
            bool mine = val(p, "id") == c->actor->id;
            bare_html_format(&b, "<tr>");
            if (invites) td(&b,str(p,"email"));
            else {
                bare_html_format(&b,"<td>");
                view_person_name(&b,p,display,true);
                bare_html_format(&b,"</td>");
            }
            if (invites) {
                bare_html_format(&b, "<td>%s", role);
                if (*str(p,"channel")) { bare_html_format(&b, " · #%s", str(p,"channel")); }
                bare_html_format(&b, "</td><td>");
                local_time(&b, val(p, "expires"), false);
                bare_html_format(&b, "</td>");
                const char *status=str(p,"mail_status"), *id=str(p,"invite_id");
                td(&b,!strcmp(status,"sent") ? "Emailed" : !strcmp(status,"queued") ? "Email queued" :
                      !strcmp(status,"failed") ? "Email failed" : "Share link");
                if (*id && (strcmp(role,"admin") || !strcmp(c->role,"owner"))) {
                    bare_html_format(&b,"<td><div class=\"invite-row-actions\">"
                        "<button type=\"button\" class=\"secondary\" data-setting=\"invite-edit\" data-invitation=\"%s\">Edit</button>"
                        "<button type=\"button\" class=\"secondary\" data-setting=\"invite-revoke\" data-invitation=\"%s\">Revoke</button>"
                        "</div></td>",id,id);
                } else td(&b,"");
            } else if (storage) {
                td(&b, role);
                numeric(&b, val(p, "messages"));
                size_cell(&b, val(p, "bytes"));
                size_cell(&b, val(p, "text_bytes"));
                size_cell(&b, val(p, "bytes") + val(p, "text_bytes"));
            } else {
                bool owner = !strcmp(c->role, "owner");
                bool edit = !mine && strcmp(role, "owner") && (owner || strcmp(role, "admin"));
                td(&b, str(p, "email"));
                if (edit) {
                    bare_html_format(&b, "<td>");
                    named_control(&b, p, "select", NULL, "data-member-role", "Role for",display);
                    if (owner) view_option(&b, "admin", "admin", !strcmp(role, "admin"));
                    view_option(&b, "member", "member", !strcmp(role, "member"));
                    view_option(&b, "guest", "guest", !strcmp(role, "guest"));
                    bare_html_format(&b, "</select></td><td>");
                    named_control(&b, p, "button", "icon-button", "data-remove-member", "Remove",display);
                    view_icon(&b, "trash");
                    bare_html_format(&b, "</button></td>");
                } else {
                    td(&b, role);
                    td(&b, "");
                }
            }
            bare_html_format(&b, "</tr>");
        }
        bare_html_format(&b, "</tbody></table></div>");
    }
    bare_html_format(&b, "</div>");
    json_object_put(page);
    return html(c->req, &b, 200);
}

static void box_end(Buffer *b) { bare_html_format(b, "</section>"); }
static void box_body(Buffer *b) { bare_html_format(b, "</div>"); }
static void table_end(Buffer *b) { bare_html_format(b, "</tbody></table></div>"); }

static void more(Buffer *b, Id id, const char *label)
{
    bare_html_format(b, "<button type=\"button\" class=\"older\" data-more=\"%lld\">%s</button>", id, label);
}

static void results(Buffer *b, Json *data, const char *view, Id cursor, bool has_query)
{
    Json *rows = item(data, "messages");
    size_t count = view_count(rows);
    if (!count && !cursor)
        caption(b, !strcmp(view, "saved") ? "Save a message with the bookmark button to find it here." :
                has_query ? "No matching messages." : "Enter a word or phrase to search conversations you can access.");
    for (size_t i = 0; i < count; i++) {
        Json *r = view_row(rows, i);
        bare_html_format(b, "<button type=\"button\" class=\"result-row\" data-result=\"%lld\" data-chat=\"%lld\" data-thread=\"%lld\">",
            val(r, "id"), val(r, "channel_id"), val(r, "thread_id"));
        view_icon(b, "messages-square");
        bare_html_format(b, "<span><b>%s</b> <small>#%s · ", str(r, "author"), str(r, "channel"));
        local_time(b, val(r, "created"), false);
        bare_html_format(b, "</small><span class=\"result-body\">");
        const char *body = str(r, "body");
        bare_html_format(b, "%s</span></span></button>", *body ? body : "Attachment");
    }
    if (count == 40)
        more(b, val(view_row(rows, count - 1), "id"), !strcmp(view, "search") ? "More results" : "Load more");
}

static void threads_page(Buffer *b, const Context *c, Json *data, bool paginated)
{
    const char *filter=query(c->req,"filter");
    const char *const values[]={"","unread","read"};
    const char *const labels[]={"All threads","Unread","Read"};
    Id previous=val(data,"previous"), next=val(data,"next"), through=val(data,"through");
    Json *list=item(data,"messages");
    if (strcmp(filter,"unread") && strcmp(filter,"read")) filter="";
    bare_html_format(b,"<section class=\"wide-page threads-page\">");
    view_page(b,"Threads",NULL);
    bare_html_format(b,"<div class=\"directory-card\"><div class=\"feature-filter\" role=\"group\" "
        "aria-label=\"Thread read status\">");
    for (size_t i=0;i<sizeof(values)/sizeof(*values);i++)
        bare_html_format(b,"<a class=\"secondary\" href=\"/app/%s/threads?filter=%s\" aria-current=\"%s\">%s</a>",
            c->workspace_key,values[i],!strcmp(filter,values[i]) ? "true" : "false",labels[i]);
    bare_html_format(b,"</div><div id=\"result-feed\" class=\"feature-list\">");
    for (size_t i=0;i<view_count(list);i++) {
        Json *row=view_row(list,i);
        bool unread=flag(row,"unread"), dm=!strcmp(str(row,"kind"),"dm");
        Id root=val(row,"id"), channel=val(row,"channel_id"), replies=val(row,"replies");
        bare_html_format(b,"<article class=\"thread-row%s\"><a class=\"result-row\" href=\"",unread?" unread":"");
        view_conversation_url(b,c->workspace_key,str(row,"kind"),channel,str(row,"slug"));
        bare_html_format(b,"?m=%lld&amp;t=%lld\" data-result=\"%lld\" data-chat=\"%lld\" data-thread=\"%lld\">"
            "<span class=\"directory-channel-icon\">",val(row,"latest_reply"),root,root,channel,root);
        view_icon(b,"messages-square");
        bare_html_format(b,"</span><span><b>%s</b> <small>%s%s · ",str(row,"author"),dm?"":"#",str(row,"channel"));
        local_time(b,val(row,"last_reply_at"),true);
        bare_html_format(b," · %lld %s",replies,replies==1?"reply":"replies");
        if (unread) bare_html_format(b," · <strong class=\"thread-unread-label\">Unread</strong>");
        const char *body=str(row,"body");
        bare_html_format(b,"</small><span class=\"result-body\">%s</span></span></a></article>",*body?body:"Attachment");
    }
    if (!view_count(list)) bare_html_format(b,"<p class=\"feature-empty\">%s</p>",!strcmp(filter,"unread") ? "No unread threads." :
        !strcmp(filter,"read") ? "No read threads." : "Threads appear here after someone replies.");
    bare_html_format(b,"</div>");
    if (previous || next || (paginated && !view_count(list))) {
        bare_html_format(b,"<nav class=\"directory-pagination\" aria-label=\"Threads pages\">");
        if (previous) bare_html_format(b,"<a class=\"secondary\" href=\"/app/%s/threads?filter=%s&amp;after=%lld&amp;through=%lld\">Previous page</a>",
            c->workspace_key,filter,previous,through);
        if (next) bare_html_format(b,"<a class=\"secondary\" href=\"/app/%s/threads?filter=%s&amp;before=%lld&amp;through=%lld\">Next page</a>",
            c->workspace_key,filter,next,through);
        if (!view_count(list)) bare_html_format(b,"<a class=\"secondary\" href=\"/app/%s/threads?filter=%s\">First page</a>",c->workspace_key,filter);
        bare_html_format(b,"</nav>");
    }
    bare_html_format(b,"</div></section>");
}

static void audit_page(Buffer *b, Json *data, Id cursor)
{
    Json *events = item(data, "events");
    size_t count = view_count(events);
    if (count) {
        table_head(b, (const char *[]){"When", "Actor", "Action", "Details"}, 4);
        for (size_t i = 0; i < count; i++) {
            Json *event = view_row(events, i);
            bare_html_format(b, "<tr><td>");
            local_time(b, val(event, "created"), true);
            bare_html_format(b, "</td>");
            td(b, str(event, "actor"));
            td(b, str(event, "action"));
            td(b, str(event, "detail"));
            bare_html_format(b, "</tr>");
        }
        table_end(b);
    } else if (!cursor)
        caption(b, "No events.");
    if (val(data,"next"))
        more(b,val(data,"next"),"Load older events");
}

static void metric(Buffer *b, const char *icon, const char *label, Id n, bool bytes)
{
    bare_html_format(b, "<div class=\"metric\">");
    view_icon(b, icon);
    bare_html_format(b, "<b>");
    if (bytes) view_size(b, n);
    else bare_html_format(b, "%lld", n);
    bare_html_format(b, "</b><span>%s</span></div>", label);
}

static void metrics(Buffer *b, Json *data, const char *view)
{
    bool org = !strcmp(view, "organization"), ws = !strcmp(view, "workspace");
    Json *summary = view_row(item(data, "summary"), 0);
    Id messages = val(summary, "messages"), authors = val(summary, "authors"),
       meetings = val(summary, "meetings"), storage = val(summary, "bytes") + val(summary, "text_bytes");
    if (org) {
        Json *workspaces = item(data, "workspaces");
        for (size_t i = 0; i < view_count(workspaces); ++i) {
            Json *row = view_row(workspaces, i);
            messages += val(row, "messages");
            authors += val(row, "seats");
            meetings += val(row, "meetings");
            storage += val(row, "bytes") + val(row, "text_bytes");
        }
    }
    bare_html_format(b, "<div class=\"metrics\">");
    metric(b, "messages-square", "Messages", messages, false);
    metric(b, "users", org ? "Workspace seats" : "Active authors", authors, false);
    metric(b, "video", "Meetings", meetings, false);
    metric(b, "files", "Content storage", storage, true);
    if (org) {
        Json *totals = view_row(item(data, "totals"), 0);
        metric(b, "layout-grid", "Workspaces", val(totals, "workspaces"), false);
        metric(b, "users", "Unique seats", val(totals, "unique_seats"), false);
        metric(b, "users", "Active authors", val(totals, "active_authors"), false);
    } else {
        metric(b, "chat", "Thread replies", val(summary, "replies"), false);
        metric(b, "smile", "Reactions", val(summary, "reactions"), false);
        metric(b, "file", "Files shared", val(summary, "shared_files"), false);
        metric(b, "headset", "Meeting attendees", val(summary, "attendees"), false);
        metric(b, "clock", "Meeting minutes", (val(summary, "call_seconds") + 30) / 60, false);
    }
    if (ws) {
        Id seats = val(summary, "seats");
        metric(b, "users", "Seats", seats, false);
        metric(b, "shield", "Guests", val(summary, "guests"), false);
        metric(b, "files", "Average storage per seat", seats ? val(data, "seat_bytes") / seats : 0, true);
    }
    bare_html_format(b, "</div>");
}

static void analytics_rows(Buffer *b, Json *rows, const char *view)
{
    bool org = !strcmp(view, "organization"), ws = !strcmp(view, "workspace");
    box(b, org ? "Workspace activity and storage" : ws ? "Channel activity" : "Contributors");
    box_body(b);
    if (!view_count(rows)) caption(b, "No activity during this period.");
    else {
        if (org) table_head(b, (const char *[]){"Workspace", "Seats", "Channels", "Messages", "Active authors", "Meetings", "Content storage"}, 7);
        else if (ws) table_head(b, (const char *[]){"Channel", "Messages", "Authors"}, 3);
        else table_head(b, (const char *[]){"Teammate", "Messages", "Latest activity"}, 3);
        for (size_t i = 0; i < view_count(rows); ++i) {
            Json *r = view_row(rows, i);
            bare_html_format(b, "<tr><td>%s%s</td>", ws ? "#" : "", str(r, "name"));
            if (org) {
                numeric(b, val(r, "seats"));
                numeric(b, val(r, "channels"));
            }
            numeric(b, val(r, "messages"));
            if (org || ws) numeric(b, val(r, "authors"));
            if (org) {
                numeric(b, val(r, "meetings"));
                size_cell(b, val(r, "bytes") + val(r, "text_bytes"));
            }
            if (!org && !ws) {
                bare_html_format(b, "<td>");
                local_time(b, val(r, "last"), true);
                bare_html_format(b, "</td>");
            }
            bare_html_format(b, "</tr>");
        }
        table_end(b);
    }
    box_end(b);
}

static void selected_tab(Buffer *b, const char *prefix, const char *name, const char *label, const char *current)
{
    bool selected = !strcmp(name, current);
    bare_html_format(b, selected ? "<button type=\"button\" data-setting=\"%s-%s\" class=\"current\" aria-current=\"page\">%s</button>"
                                 : "<button type=\"button\" data-setting=\"%s-%s\">%s</button>", prefix, name, label);
}

static void analytics_page(Buffer *b, Context *c, Json *data, const char *view, Id days)
{
    bool org = !strcmp(view, "organization"), ws = !strcmp(view, "workspace");
    const char *title = org ? "Organization insights" : ws ? "Workspace insights" : "Channel insights";
    bare_html_format(b, "<div class=\"page-head\"><h1 tabindex=\"-1\">%s</h1><select aria-label=\"Time range\" data-days>", title);
    view_option(b, "7", "Last 7 days", days == 7);
    view_option(b, "30", "Last 30 days", days == 30);
    view_option(b, "90", "Last 90 days", days == 90);
    bare_html_format(b, "</select></div><div class=\"tabs\">");
    if (admin(c)) {
        selected_tab(b, "insights", "workspace", "Workspace", view);
        selected_tab(b, "insights", "organization", "Organization", view);
    }
    if (!ws && !org) selected_tab(b, "insights", "channel", "Channel", view);
    else if (flag(data, "can_manage_channel")) selected_tab(b, "insights", "channel", "Channel", view);
    bare_html_format(b, "</div>");
    metrics(b, data, view);
    if (org) analytics_rows(b, item(data, "workspaces"), view);
    box(b, org ? "Organization message activity" : "Message activity");
    box_body(b);
    Json *activity = item(data, "activity");
    Id high = 1;
    for (size_t i = 0; i < view_count(activity); ++i) {
        Id n = val(view_row(activity, i), "messages");
        if (n > high) high = n;
    }
    if (view_count(activity)) {
        bare_html_format(b, "<div class=\"chart\">");
        for (size_t i = 0; i < view_count(activity); ++i) {
            Json *row = view_row(activity, i);
            Id n = val(row, "messages");
            bare_html_format(b, "<div class=\"chart-row\"><span>%s"
                                "</span><span><i style=\"--bar-width:%d%%\"></i></span><b>%lld</b></div>", str(row, "day"), (int)(100.0 * n / high), n);
        }
        bare_html_format(b, "</div>");
    } else caption(b, "No messages in this time range.");
    box_end(b);
    if (ws) {
        box(b, "Storage by seat");
        box_body(b);
        view_browser(b, c, "storage", 0, "Find a teammate");
        box_end(b);
    }
    if (!org) analytics_rows(b, item(data, ws ? "channels" : "people"), view);
}

static void field(Buffer *b, const char *name, const char *label, const char *value, const char *attrs)
{
    bare_html_format(b, "<label>%s<input name=\"%s\" ", label, name);
    html_raw(b, attrs); /* Trusted attribute literals from the dialog code. */
    bare_html_format(b, " value=\"%s\"></label>", value);
}

static void form_save(Buffer *b, const char *label)
{
    bare_html_format(b, "<div><button type=\"submit\" class=\"primary\">%s</button></div></form>", label);
}

static Json *one(sqlite3 *db, const char *statement, Id id)
{
    Json *set = rows(db, statement, "i", id);
    Json *row = json_object_get(view_row(set, 0));
    json_object_put(set);
    return row;
}

static void setting_row_button(Buffer *b, Id id, const char *action, const char *label, const char *icon)
{
    bare_html_format(b, "<button type=\"button\" class=\"%s\" data-setting=\"%s\" data-id=\"%lld\"", icon ? "icon-button" : "secondary", action, id);
    if (icon) {
        bare_html_format(b, " aria-label=\"%s\">", label);
        view_icon(b, icon);
    } else {
        bare_html_format(b, ">%s", label);
    }
    bare_html_format(b, "</button>");
}

static void settings_page(Buffer *b, Context *c, Json *data, const char *tab)
{
    if (!strcmp(tab, "people")) tab = "members";
    const char *tabs[][2] = {{"general", "General"}, {"members", "Members and roles"},
        {"invitations", "Invitations"}, {"signup", "Signup links"}, {"apps", "Integrations"},
        {"data", "Data management"}, {"audit", "Audit log"}};
    view_page(b, "Workspace settings", NULL);
    bare_html_format(b, "<nav class=\"tabs\" aria-label=\"Workspace settings\">");
    for (size_t i = 0; i < sizeof(tabs) / sizeof(*tabs); ++i)
        selected_tab(b, "tab", tabs[i][0], tabs[i][1], tab);
    bare_html_format(b, "</nav>");
    Json *config = view_row(item(data, "workspace"), 0);
    if (!strcmp(tab, "members")) {
        box(b, "Members and roles");
        view_button(b, "data-setting", "invite", "primary", "user-plus", "Invite teammate");
        box_body(b);
        view_browser(b, c, "permissions", 0, "Find a teammate");
    } else if (!strcmp(tab, "invitations")) {
        box(b, "Pending invitations");
        view_button(b, "data-setting", "invite", "primary", "user-plus", "Invite teammate");
        box_body(b);
        view_browser(b, c, "invites", 0, "Search invitations");
    } else if (!strcmp(tab, "signup")) {
        const char *mode = str(config, "signup_mode");
        bool enabled = *mode && strcmp(mode, "invite");
        box(b, "Who can sign up");
        view_button(b, "data-setting", "signup-policy", enabled ? "secondary" : "primary", NULL, "Edit signup rules");
        box_body(b);
        if (!strcmp(mode, "domain") && *str(config, "signup_domain"))
            bare_html_format(b, "<p>People with an email address at %s can join after confirming their email.</p>", str(config, "signup_domain"));
        else caption(b, !strcmp(mode, "public") ? "Anyone with an active link can join after confirming their email." :
            enabled ? "People with an approved email address can join after confirming their email." : "New members need an invitation.");
        box_end(b);
        box(b, "Signup links");
        view_button(b, "data-setting", "signup-link-create", "secondary", "plus", "Create link");
        box_body(b);
        Json *links=item(data,"signup_links");
        bare_html_format(b,"<ul class=\"signup-links\">");
        for (size_t i=0;i<view_count(links);i++) {
            Json *link=view_row(links,i);
            bool revoked=val(link,"revoked");
            Id id = val(link, "id");
            bare_html_format(b,"<li><b>%s</b>", str(link,"name"));
            if (revoked || !enabled) bare_html_format(b," <small>%s</small>", revoked ? "Revoked" : "Paused");
            if (!revoked && enabled)
                bare_html_format(b,"<button type=\"button\" class=\"secondary\" data-setting=\"signup-link\" data-url=\"%s\">Copy link</button>",
                    str(link,"url"));
            bare_html_format(b,"<details><summary>Manage %s</summary>", str(link,"name"));
            setting_row_button(b, id, "signup-link-regenerate", revoked ? "Replace revoked link" : "Regenerate link", NULL);
            if (!revoked) setting_row_button(b, id, "signup-link-revoke", "Revoke link", NULL);
            bare_html_format(b,"</details></li>");
        }
        bare_html_format(b,"</ul>");
        if (!view_count(links)) caption(b, enabled ? "Create a link to share with prospective members." :
            "Allow signup to make your first link available.");
    } else if (!strcmp(tab, "apps")) {
        Json *apps = item(data, "integrations");
        box(b, "Connected apps and automations");
        bare_html_format(b, "<div class=\"box-actions\">");
        view_button(b, "data-setting", "integration", "primary", "plus", "Add integration");
        view_button(b, "data-do", "bots", "secondary", "circle-dot", "Manage bots");
        bare_html_format(b, "</div>");
        box_body(b);
        if (!view_count(apps)) caption(b, "No integrations yet.");
        else {
            table_head(b, (const char *[]){"Name", "Type", "Channel", "Delivered", "Failed", "Status"}, 6);
            for (size_t i = 0; i < view_count(apps); ++i) {
                Json *app = view_row(apps, i);
                bool enabled = flag(app, "enabled");
                bare_html_format(b, "<tr>");
                td(b, str(app, "name"));
                td(b,*str(app,"command") ? str(app,"command") :
                    !strcmp(str(app,"protocol"),"slack") ? "Slack events" : str(app,"kind"));
                if (val(app,"channel_id")) bare_html_format(b, "<td>#%s</td>", str(app, "channel"));
                else td(b,"Workspace");
                numeric(b, val(app, "delivered"));
                numeric(b, val(app, "failed"));
                bare_html_format(b, "<td><button type=\"button\" class=\"secondary\" data-setting=\"integration-toggle\" "
                       "data-id=\"%lld\" data-enabled=\"%d\">%s</button></td></tr>", val(app, "id"),
                       enabled, enabled ? "Disable" : "Enable");
            }
            table_end(b);
        }
    } else if (!strcmp(tab, "data")) {
        box(b,"Message editing");
        box_body(b);
        bare_html_format(b,"<form id=\"edit-window\" class=\"form-stack\">");
        char minutes[32];
        snprintf(minutes,sizeof(minutes),"%lld",val(config,"message_edit_minutes"));
        field(b,"minutes","Time allowed to edit a message (minutes)",minutes,
            "type=\"number\" required min=\"0\" max=\"2147483647\" step=\"1\" aria-describedby=\"edit-window-note\"");
        bare_html_format(b,"<p id=\"edit-window-note\">The window starts when the message is sent. Set it to 0 to disable editing.</p>");
        form_save(b,"Save edit window");
        box_end(b);
        box(b, "Retention");
        box_body(b);
        bare_html_format(b, "<form id=\"retention\" class=\"form-stack\">");
        char days[32];
        snprintf(days, sizeof(days), "%lld", val(config, "retention"));
        field(b, "days", "Retain messages for this many days", days, "type=\"number\" required min=\"0\" max=\"36500\"");
        bare_html_format(b, "<p>Use 0 to keep history indefinitely. Applying a shorter period removes expired messages and files.</p>");
        form_save(b, "Save retention");
        box_end(b);
        box(b,"Inactive members");
        box_body(b);
        bare_html_format(b,"<form id=\"inactive-members\" class=\"form-stack\">");
        snprintf(days,sizeof(days),"%lld",val(config,"inactive_member_days"));
        field(b,"days","Remove access after this many days of inactivity",days,
            "type=\"number\" required min=\"0\" max=\"36500\" aria-describedby=\"inactive-members-note\"");
        bare_html_format(b,"<p id=\"inactive-members-note\">Use 0 to turn off automatic removal. This applies to members and "
            "guests in this workspace. Owners, admins, and chat history are kept. Changing the period gives everyone the "
            "new period before removal can start.</p>");
        form_save(b,"Save inactivity period");
        box_end(b);
        box(b, "Move workspace content");
        box_body(b);
        bare_html_format(b, "<p>Import a Slack JSON export or download Super Simple Chat content and files you can access.</p><div class=\"flex flex-wrap gap-2\">");
        view_button(b, "data-setting", "import", "secondary", "import", "Import Slack export");
        bare_html_format(b, "<a class=\"secondary\" href=\"/w/%lld/export\">", c->workspace);
        view_icon(b, "download");
        bare_html_format(b, " Export content</a><input id=\"slack-import\" type=\"file\" accept=\".zip,application/zip\" hidden></div>");
    } else if (!strcmp(tab, "audit")) {
        box(b, "Workspace activity");
        box_body(b);
        bare_html_format(b, "<div id=\"audit-results\"></div>");
    } else {
        box(b, "Workspace appearance");
        box_body(b);
        bare_html_format(b,"<div class=\"workspace-identity\">");
        view_workspace_icon(b,c->workspace,val(config,"icon_version"),str(config,"name"));
        bare_html_format(b,"<div><b>Workspace icon</b><p>PNG, JPEG or WebP up to 1 MiB.</p></div>"
            "<label class=\"secondary photo-upload\">Upload icon<input type=\"file\" data-workspace-icon-upload "
            "accept=\"image/png,image/jpeg,image/webp\"></label>");
        if (val(config,"icon_version"))
            bare_html_format(b,"<button type=\"button\" class=\"secondary\" data-setting=\"icon-remove\">Remove icon</button>");
        bare_html_format(b, "</div><form id=\"workspace-appearance\" class=\"form-stack\">");
        field(b, "name", "Workspace name", str(config, "name"), "required maxlength=\"80\"");
        bare_html_format(b, "<label>Accent color<select name=\"color\">");
        for (size_t i = 0; i < chat_palette_count; ++i)
            view_option(b, chat_palettes[i][0], chat_palettes[i][1], !strcmp(chat_palettes[i][0], str(config, "color")));
        bare_html_format(b, "</select></label>");
        form_save(b, "Save appearance");
        box_end(b);
        box(b, "Single sign-on");
        box_body(b);
        caption(b, flag(data, "sso") ? "The identity broker is configured." :
                "Connect an OIDC identity broker to enable the SSO button on the sign-in page.");
    }
    box_end(b);
}

bare_response *view_insights(Context *c, Json *data, const char *view, Id days)
{
    bare_request *r = c->req;
    Buffer b = {0};
    Id cursor = integer(query(r, "before"));
    if (!strcmp(view,"threads")) threads_page(&b,c,data,cursor || integer(query(r,"after")));
    else if (!strcmp(view,"search") || !strcmp(view,"saved")) {
        bool page = !cursor && !strcmp(view,"saved");
        if (page) {
            view_page(&b, "Saved messages", NULL);
            bare_html_format(&b, "<div class=\"data-box\" id=\"result-feed\">");
        }
        results(&b, data, view, cursor, *query(r, "q") != '\0');
        if (page) bare_html_format(&b, "</div>");
    } else if (!strcmp(view, "audit")) audit_page(&b, data, cursor);
    else if (!strcmp(view, "settings")) settings_page(&b, c, data, query(r, "tab"));
    else analytics_page(&b, c, data, view, days);
    json_object_put(data);
    return html(r, &b, 200);
}

static Json *page_data(Json *list, const char *name)
{
    Json *out=json_object_new_object();
    Id next=0;
    if (view_count(list)>40) {
        next=val(view_row(list,39),"id");
        json_object_array_del_idx(list,40,view_count(list)-40);
    }
    add_int(out,"next",next);
    add(out,name,list);
    return out;
}

bare_response *view_channel_directory(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false)) return problem(r, 403, "Workspace access is required.");
    Id after = integer(query(r, "after"));
    const char *needle = query(r, "q"), *filter = query(r, "filter");
    if (after < 0 || strlen(needle) > 160 ||
        (*filter && strcmp(filter,"all") && strcmp(filter,"joined") && strcmp(filter,"private") && strcmp(filter,"public"))) {
        context_close(&c);
        return problem(r, 422, "Check the channel search fields.");
    }
    Json *list = rows(c.db,
        "SELECT c.id,c.name,c.topic,c.kind,cm.user_id IS NOT NULL AS joined "
        "FROM channels c LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=?1 "
        "WHERE c.workspace_id=?2 AND c.id>?3 AND c.archived IS NULL AND c.kind<>'dm' "
        "AND (cm.user_id IS NOT NULL OR (c.kind='public' AND ?4<>'guest') OR "
            "(c.kind='private' AND c.members_only=0 AND ?4 IN ('owner','admin'))) "
        "AND CASE ?5 WHEN 'joined' THEN cm.user_id IS NOT NULL WHEN 'private' THEN c.kind='private' "
                     "WHEN 'public' THEN c.kind='public' ELSE 1 END "
        "AND (?6='' OR instr(lower(c.name),lower(?6))>0 OR instr(lower(c.topic),lower(?6))>0) "
        "ORDER BY c.id LIMIT 41", "iiisss",c.actor->id,c.workspace,after,c.role,filter,needle);
    context_close(&c);
    if (!strcmp(query(r,"data"),"1")) return reply(r,page_data(list,"members"),200);
    size_t count = view_count(list);
    Buffer b = {0};
    bare_html_format(&b, "<div data-member-page data-next=\"%lld\">", count > 40 ? val(view_row(list,39),"id") : 0);
    if (!count) caption(&b,"No matching channels.");
    for (size_t i = 0; i < count && i < 40; i++) {
        Json *row = view_row(list,i);
        Id id = val(row,"id");
        bool private = !strcmp(str(row,"kind"),"private");
        bare_html_format(&b,"<a class=\"people-row channel-directory-row\" href=\"");
        view_conversation_url(&b,c.workspace_key,str(row,"kind"),id,str(row,"name"));
        bare_html_format(&b,"\" data-channel=\"%lld\"><span class=\"directory-channel-icon\">",id);
        view_icon(&b,private?"lock":"hash");
        bare_html_format(&b, "</span><span><b>%s</b><small>%s</small></span>", str(row,"name"), *str(row,"topic") ? str(row,"topic") : private?"Private channel":"Public channel");
        if (flag(row,"joined")) bare_html_format(&b,"<span class=\"directory-membership\">Joined</span>");
        view_icon(&b,"chevron-right");
        bare_html_format(&b,"</a>");
    }
    bare_html_format(&b,"</div>");
    json_object_put(list);
    return html(r,&b,200);
}

#define GROUP_CHANNEL_VISIBLE "AND (c.kind='public' OR c.members_only=0 OR EXISTS(" \
    "SELECT 1 FROM channel_members WHERE channel_id=c.id AND user_id=?3)) " \
    "AND (?4='' OR instr(lower(c.name),lower(?4))>0) "

bare_response *view_group_channels(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false)) return problem(r, 403, "Workspace access is required.");
    Id group = integer(param(r, "group")), after = integer(query(r, "after"));
    const char *view = param(r, "view"), *needle = query(r, "q");
    bool available = !strcmp(view, "available");
    Json *channels = NULL;
    int status = 200;
    if (!admin(&c) || !number(c.db, "SELECT 1 FROM user_groups WHERE workspace_id=? AND id=?",
                             "ii", c.workspace, group))
        status = 403;
    else if (after < 0 || strlen(needle) > 160 || (!available && strcmp(view, "current")))
        status = 422;
    else if (available)
        channels = rows(c.db,
            "SELECT c.id,c.name,c.kind,c.archived FROM channels c "
            "WHERE c.workspace_id=?1 AND c.id>?2 AND c.kind<>'dm' AND c.archived IS NULL "
            GROUP_CHANNEL_VISIBLE "AND NOT EXISTS(SELECT 1 FROM group_channels "
            "WHERE group_id=?5 AND channel_id=c.id) ORDER BY c.id LIMIT 41",
            "iiisi", c.workspace, after, c.actor->id, needle, group);
    else
        channels = rows(c.db,
            "SELECT c.id,c.name,c.kind,c.archived FROM group_channels gc JOIN channels c ON c.id=gc.channel_id "
            "WHERE c.workspace_id=?1 AND gc.channel_id>?2 AND c.kind<>'dm' AND gc.group_id=?5 "
            GROUP_CHANNEL_VISIBLE "ORDER BY gc.channel_id LIMIT 41",
            "iiisi", c.workspace, after, c.actor->id, needle, group);
    context_close(&c);
    if (status != 200) return problem(r, status, "Cannot load group channels.");
    if (!strcmp(query(r,"data"),"1")) return reply(r,page_data(channels,"members"),200);
    size_t count = view_count(channels);
    Buffer b = {0};
    bare_html_format(&b, "<div data-member-page data-next=\"%lld\">", count > 40 ? val(view_row(channels, 39), "id") : 0);
    if (!count)
        caption(&b, *needle ? "No channels match your search." : available ? "No more channels are available." :
                "No auto-join channels yet. Use Add channels to set one up.");
    else {
        bare_html_format(&b, "<ul class=\"group-rows\">");
        for (size_t i = 0; i < count && i < 40; ++i) {
            Json *ch = view_row(channels, i);
            const char *name = str(ch, "name");
            bool private = !strcmp(str(ch, "kind"), "private"), archived = val(ch, "archived") != 0;
            bare_html_format(&b, "<li><span class=\"directory-channel-icon\">");
            view_icon(&b, private ? "lock" : "hash");
            bare_html_format(&b, "</span><div class=\"group-row-label\"><b>%s</b><small>%s%s</small></div>", name, private ? "Private channel" : "Public channel", archived ? " · Archived, auto-join paused" : "");
            group_row_action(&b, val(ch, "id"), name, available, available ? "plus" : "x");
            bare_html_format(&b, "</li>");
        }
        bare_html_format(&b, "</ul>");
    }
    bare_html_format(&b, "</div>");
    json_object_put(channels);
    return html(r, &b, 200);
}

static Json *group_directory(const Context *c, Id after)
{
    return rows(c->db,"SELECT g.id,g.name,(SELECT count(*) FROM group_members gm WHERE gm.group_id=g.id) members "
        "FROM user_groups g WHERE g.workspace_id=? AND g.id>? ORDER BY g.id LIMIT 41","ii",c->workspace,after);
}

static void groups_page(Buffer *b, const Context *c, Id after)
{
    bool manage=admin(c);
    Json *groups=group_directory(c,after);
    bare_html_format(b,"<div class=\"wide-page directory-page\"><a href=\"/app/%s/people\" class=\"profile-directory-link\" data-do=\"people\">",
        c->workspace_key);
    view_icon(b,"arrow-left");
    bare_html_format(b," People</a>");
    view_page(b,"User groups",manage?"<button type=\"button\" class=\"primary\" data-setting=\"group-new\">"
        "<i class=\"icon i-plus\" aria-hidden=\"true\"></i> New group</button>":NULL);
    bare_html_format(b,"<div class=\"feature-list group-directory\">");
    if (!view_count(groups)) caption(b,"No user groups on this page.");
    for (size_t i=0;i<view_count(groups) && i<40;i++) {
        Json *group=view_row(groups,i);
        Id id=val(group,"id"), count=val(group,"members");
        bare_html_format(b,"<article class=\"feature-row\"><span class=\"directory-channel-icon\">");
        view_icon(b,"users");
        bare_html_format(b, "</span><div class=\"group-title\"><strong>@%s"
                            "</strong><small data-group-size=\"%lld\">%lld %s</small></div>", str(group,"name"), id, count, count==1?"member":"members");
        if (manage) {
            bare_html_format(b,"<div class=\"group-row-actions\">");
            setting_row_button(b,id,"group-members","Manage members",NULL);
            setting_row_button(b,id,"group-channels","Auto-join channels","hash");
            setting_row_button(b,id,"group-rename","Rename group","edit");
            setting_row_button(b,id,"group-delete","Delete group","trash");
            bare_html_format(b,"</div>");
        }
        bare_html_format(b,"</article>");
    }
    bare_html_format(b,"</div>");
    if (after || view_count(groups)>40) {
        bare_html_format(b,"<nav class=\"directory-pagination\" aria-label=\"User group pages\">");
        if (after) bare_html_format(b,"<button class=\"secondary\" data-group-page=\"0\">First page</button>");
        if (view_count(groups)>40) bare_html_format(b,"<button class=\"secondary\" data-group-page=\"%lld\">Next page</button>",
            val(view_row(groups,39),"id"));
        bare_html_format(b,"</nav>");
    }
    bare_html_format(b,"</div>");
    json_object_put(groups);
}

bare_response *view_panel(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false) || !c.workspace)
        return problem(r, 403, "Workspace access is required.");
    Buffer b = {0};
    const char *view = param(r,"view");
    const bool ui_data=!strcmp(query(r,"data"),"1");
    if (ui_data && (!strcmp(view,"people") || !strcmp(view,"channels") || !strcmp(view,"dm") || !strcmp(view,"search"))) {
        Json *out=json_object_new_object();
        add_text(out,"role",c.role);
        context_close(&c);
        return reply(r,out,200);
    }
    if (!strcmp(view,"groups")) {
        if (!strcmp(c.role,"guest")) {
            context_close(&c);
            return problem(r,403,"User groups require workspace membership.");
        }
        if (!strcmp(query(r,"data"),"1")) {
            Json *out=page_data(group_directory(&c,integer(query(r,"after"))),"groups");
            add_int(out,"can_manage",admin(&c));
            context_close(&c);
            return reply(r,out,200);
        }
        groups_page(&b,&c,integer(query(r,"after")));
    } else if (!strcmp(view,"people") || !strcmp(view,"channels")) {
        bool channels = !strcmp(view,"channels");
        bare_html_format(&b,"<div class=\"wide-page %s-directory\">",view);
        view_page(&b,channels ? "Channels" : "People",
            channels && strcmp(c.role,"guest") ?
            "<button type=\"button\" class=\"primary\" data-do=\"new-channel\"><i class=\"icon i-plus\" aria-hidden=\"true\"></i> Create channel</button>" :
            !channels && strcmp(c.role,"guest") ? "<button type=\"button\" class=\"secondary\" data-do=\"groups\">"
            "<i class=\"icon i-users\" aria-hidden=\"true\"></i> User groups</button>" : NULL);
        bare_html_format(&b, "<div class=\"directory-card\">");
        view_browser(&b,&c,view,0,channels?"Search by channel name or topic":"Search by name or display name");
        bare_html_format(&b, "</div></div>");
    } else if (!strcmp(view, "dm")) {
        bare_html_format(&b,"<div class=\"wide-page dm-page\">");
        view_page(&b, "New direct message", "<button type=\"button\" class=\"secondary\" data-do=\"cancel-dm\">Cancel</button>");
        bare_html_format(&b, "<form id=\"new-dm\" class=\"dm-composer\"><div class=\"dm-card\"><div class=\"dm-intro\"><span>");
        view_icon(&b,"messages-square");
        bare_html_format(&b,"</span><div><h2>Choose recipients</h2><p>Send a private message to one teammate or start a conversation with a group.</p></div></div>"
            "<div class=\"dm-recipient-field\"><strong>To</strong><div class=\"member-selection\" aria-label=\"Selected recipients\"></div>"
            "<span data-pick-count aria-live=\"polite\">No recipients selected</span></div>");
        view_browser(&b, &c, "dm", 0, "Find a teammate");
        bare_html_format(&b, "<div class=\"dm-footer\"><span>Choose up to 8 teammates</span><button type=\"submit\" class=\"primary\" data-open-dm disabled>"
                "Open conversation ");
        view_icon(&b,"arrow-right");
        bare_html_format(&b,"</button></div></div></form></div>");
    } else if (!strcmp(param(r,"view"),"search")) {
        bare_html_format(&b,"<div class=\"wide-page search-page\">");
        view_page(&b,"Search messages",NULL);
        bare_html_format(&b,"<form class=\"search-page-form\"><label class=\"dialog-search\">");
        view_icon(&b,"search");
        bare_html_format(&b,"<input type=\"search\" aria-label=\"Search query\" placeholder=\"Search this workspace…\" maxlength=\"240\">"
            "</label><button class=\"primary\">Search</button></form><div class=\"search-filters\">");
        const char *filters[]={"from:","in:","after:","before:","has:file","is:saved","is:thread",NULL};
        for (size_t i=0;filters[i];i++) bare_html_format(&b,"<button type=\"button\" data-search-filter=\"%s\">%s</button>",filters[i],filters[i]);
        bare_html_format(&b,"</div><div id=\"search-result\" class=\"feature-list\" aria-live=\"polite\"></div></div>");
    } else if (!strcmp(param(r,"view"),"archived")) {
        Id actor=c.actor->id, cursor=integer(query(r,"after"));
        Json *list=rows(c.db,"SELECT c.id,c.name,c.archived,c.kind FROM channels c LEFT JOIN channel_members cm "
            "ON cm.channel_id=c.id AND cm.user_id=?1 LEFT JOIN hidden_dms dm ON dm.channel_id=c.id AND dm.user_id=?1 "
            "WHERE c.workspace_id=?2 AND c.id>?3 AND (c.archived IS NOT NULL OR dm.user_id IS NOT NULL) "
            "AND (cm.user_id IS NOT NULL OR (c.kind='public' AND ?4<>'guest') OR "
            "(c.kind='private' AND c.members_only=0 AND ?4 IN('owner','admin'))) ORDER BY c.id LIMIT 41",
            "iiis",actor,c.workspace,cursor,c.role);
        if (ui_data) {
            Json *entries=json_object_new_array();
            Id next=view_count(list)>40 ? val(view_row(list,39),"id") : 0;
            for (size_t i=0;i<view_count(list) && i<40;i++) {
                Context channel=c;
                channel.channel=val(view_row(list,i),"id");
                json_object_array_add(entries,view_channel(&channel));
            }
            json_object_put(list);
            context_close(&c);
            Json *out=json_object_new_object();
            add(out,"rows",entries);
            add_int(out,"next",next);
            return reply(r,out,200);
        }
        if (!cursor) {
            bare_html_format(&b,"<div class=\"wide-page\">");
            view_page(&b,"Archived conversations",NULL);
            bare_html_format(&b,"<div class=\"feature-list\">");
        }
        for (size_t i=0;i<view_count(list) && i<40;i++) {
            Id id=val(view_row(list,i),"id");
            Context channel=c;
            channel.channel=id;
            Json *entry=view_channel(&channel);
            bare_html_format(&b, "<article class=\"feature-row\"><div><strong>%s", str(entry,"name"));
            bool dm = !strcmp(str(entry,"kind"),"dm");
            bare_html_format(&b,"</strong><small>%s</small></div><button class=\"secondary\" type=\"button\" data-archived-open=\"%lld\"%s>%s</button></article>",
                dm ? "Closed direct message" : "Archived channel", id, dm ? " data-reopen-dm" : "", dm ? "Reopen" : "Open");
            json_object_put(entry);
        }
        if (!view_count(list) && !cursor) bare_html_format(&b,"<p class=\"feature-empty\">No archived channels or closed direct messages.</p>");
        if (view_count(list)>40) bare_html_format(&b,"<button class=\"secondary\" data-archive-after=\"%lld\">Load more</button>",
            val(view_row(list,39),"id"));
        if (!cursor) bare_html_format(&b,"</div></div>");
        json_object_put(list);
    } else {
        context_close(&c);
        return problem(r, 404, "Panel unavailable.");
    }
    context_close(&c);
    return html(r, &b, 200);
}

static void dialog_head(Buffer *b, const char *title, const char *prefix)
{
    bare_html_format(b, "<div class=\"dialog-head\"><h2>");
    if (prefix) bare_html_text(b, prefix);
    bare_html_format(b, "%s</h2><button type=\"button\" class=\"icon-button\" data-close-dialog aria-label=\"Close\">", title);
    view_icon(b, "x");
    bare_html_format(b, "</button></div><div class=\"dialog-content\">");
}

static void dialog_form(Buffer *b, const char *title)
{
    dialog_head(b, title, NULL);
    bare_html_format(b, "<form>");
}

static void dialog_submit(Buffer *b, const char *label)
{
    bare_html_format(b, "<p class=\"form-error\" role=\"alert\" hidden></p><div class=\"dialog-buttons\">"
           "<button type=\"button\" class=\"secondary\" data-close-dialog>Cancel</button>"
           "<button type=\"submit\" class=\"primary\">%s</button></div></form>", label);
}

static void group_dialog(Buffer *b, const Context *c, Id group, const char *name, bool channels)
{
    dialog_head(b, channels ? "Auto-join channels" : "Group members", NULL);
    bare_html_format(b, "<div class=\"group-settings\" data-group-settings><div class=\"group-settings-intro\">"
           "<span class=\"group-settings-icon\">");
    view_icon(b, channels ? "hash" : "users");
    bare_html_format(b, "</span><div><strong>@%s</strong>", name);
    caption(b, channels ? "New group members automatically join the channels listed here. Private channels "
            "give new members access to their history. Changes apply to future group members." :
            "Members can be mentioned together using this group’s handle.");
    bare_html_format(b, "</div></div><div class=\"group-settings-modes\" role=\"group\" aria-label=\"%s\">"
           "<button type=\"button\" data-group-mode=\"current\" aria-controls=\"group-current\" aria-pressed=\"true\">",
        channels ? "Channel lists" : "Member lists");
    view_icon(b, channels ? "check" : "users");
    bare_html_format(b, "<span>%s</span></button>"
           "<button type=\"button\" data-group-mode=\"available\" aria-controls=\"group-available\" aria-pressed=\"false\">",
        channels ? "Auto-join list" : "Current members");
    view_icon(b, channels ? "plus" : "user-plus");
    bare_html_format(b, "<span>%s</span></button></div>", channels ? "Add channels" : "Add people");

    for (size_t i = 0; i < 2; ++i) {
        const char *mode = i ? "available" : "current";
        const char *label = channels ? (i ? "Find a channel" : "Search auto-join channels")
                                     : (i ? "Find someone to add" : "Search group members");
        bare_html_format(b, "<div id=\"group-%s\" data-group-list=\"%s\"%s>", mode, mode, i ? " hidden" : "");
        if (channels) {
            bare_html_format(b, "<div data-browser=\"/w/%lld/groups/%lld/channels/%s\">", c->workspace, group, mode);
            browser_controls(b, label, false);
        } else view_browser(b, c, i ? "group-add" : "group", group, label);
        bare_html_format(b, "</div>");
    }
    bare_html_format(b, "<div class=\"group-feedback\"><div role=\"status\" data-group-feedback></div>"
           "<div role=\"alert\" data-group-error></div></div></div>");
}

static Json *available_channels(Context *c)
{
    return rows(c->db, "SELECT c.id,c.name FROM channels c WHERE c.workspace_id=? AND c.kind<>'dm' AND c.archived IS NULL "
                         "AND (c.members_only=0 OR EXISTS(SELECT 1 FROM channel_members cm WHERE cm.channel_id=c.id "
                         "AND cm.user_id=?)) ORDER BY c.name,c.id", "ii", c->workspace, c->actor->id);
}

static void channel_options(Buffer *b, Context *c, bool optional, Id selected)
{
    Json *channels = available_channels(c);
    bare_html_format(b, "<label>%s<select name=\"channel\"%s>", optional ? "Channel (required for guests)" : "Channel", optional ? "" : " required");
    if (optional) view_option(b, "0", "No channel", !selected);
    for (size_t i = 0; i < view_count(channels); ++i) {
        Json *ch = view_row(channels, i);
        bare_html_format(b, "<option value=\"%lld\"%s>#%s</option>", val(ch, "id"), selected==val(ch,"id") ? " selected" : "", str(ch, "name"));
    }
    bare_html_format(b, "</select></label>");
    json_object_put(channels);
}

static void signup_policy_dialog(Buffer *b, Context *c)
{
    Json *settings=rows(c->db,"SELECT mode,domain FROM signup_rules WHERE workspace_id=?","i",c->workspace);
    Json *setting=view_row(settings,0);
    const char *mode=str(setting,"mode");
    bool domain=!strcmp(mode,"domain"), list=!strcmp(mode,"list"), public_signup=!strcmp(mode,"public");
    dialog_form(b,"Signup rules");
    bare_html_format(b,"<label>Who can sign up<select name=\"mode\" data-focus>");
    view_option(b,"invite","Invitation only",!domain && !list && !public_signup);
    view_option(b,"domain","An email domain",domain);
    view_option(b,"list","Specific email addresses",list);
    view_option(b,"public","Anyone with a signup link",public_signup);
    bare_html_format(b,"</select></label><div data-signup-fields=\"domain\"%s>",domain ? "" : " hidden");
    field(b,"domain","Email domain",str(setting,"domain"),"placeholder=\"@example.com\" maxlength=\"254\" autocomplete=\"off\"");
    bare_html_format(b,"</div><div data-signup-fields=\"list\"%s><label>Approved email addresses"
        "<textarea name=\"emails\" rows=\"6\" maxlength=\"120000\" placeholder=\"person@example.com\" "
        "aria-describedby=\"signup-list-help\">",list ? "" : " hidden");
    Json *addresses=rows(c->db,"SELECT email FROM signup_emails WHERE workspace_id=? ORDER BY email","i",c->workspace);
    for (size_t i=0; i<view_count(addresses); ++i) {
        if (i) bare_html_format(b,"\n");
        bare_html_text(b,str(view_row(addresses,i),"email"));
    }
    bare_html_format(b,"</textarea></label><p class=\"caption\" id=\"signup-list-help\">Enter one email address per line.</p></div>");
    if (!account_mail_ready(bare_request_app_context(c->req)))
        caption(b,"Email confirmation requires a configured SMTP sender.");
    dialog_submit(b,"Save signup rules");
    json_object_put(addresses);
    json_object_put(settings);
}

static void dialog_sections(Buffer *b, Context *c, const char *view, Id target, Id channel, Json *section,
                            const char *builtin)
{
    if (!strcmp(view, "move-channel")) {
        dialog_form(b, "Move conversation");
        Id current = number(c->db, "SELECT sc.section_id FROM section_channels sc JOIN sections s ON s.id=sc.section_id "
                           "WHERE s.workspace_id=? AND s.user_id=? AND sc.channel_id=?", "iii",
                           c->workspace, c->actor->id, channel);
        Json *sections = rows(c->db, "SELECT id,name FROM sections WHERE workspace_id=? AND user_id=? ORDER BY position,id",
                             "ii", c->workspace, c->actor->id);
        bare_html_format(b, "<label>Section<select name=\"id\">");
        view_option(b, "0", "Default location", !current);
        for (size_t i = 0; i < view_count(sections); ++i) {
            Json *s = view_row(sections, i);
            char choice[32];
            snprintf(choice, sizeof(choice), "%lld", val(s, "id"));
            view_option(b, choice, str(s, "name"), val(s, "id") == current);
        }
        json_object_put(sections);
        bare_html_format(b, "</select></label>");
        dialog_submit(b, "Move");
    } else {
        dialog_head(b, *builtin ? (!strcmp(builtin,"channels") ? "Channel section options" : "Direct message section options") :
            target ? "Edit section" : "Create section",NULL);
        bare_html_format(b,"<form class=\"section-form\">");
        if (!*builtin) field(b, "name", "Section name", str(section, "name"), "required maxlength=\"50\" data-focus");
        bare_html_format(b,"<label>Sort conversations<select name=\"sort\">");
        const char *keys[]={"default","alphabetical","recent","oldest"};
        const char *labels[]={"Default order","Alphabetical","Most recent activity first","Oldest activity first"};
        for (size_t i=0;i<4;i++) view_option(b,keys[i],labels[i],!strcmp(str(section,"sort"),keys[i]));
        bare_html_format(b,"</select></label><label class=\"preference-check\"><input type=\"checkbox\" name=\"unread_first\"%s>"
            "<span>Keep unread conversations at the top</span></label>",flag(section,"unread_first")?" checked":"");
    if (target) {
            Id pos = val(section,"position");
            bare_html_format(b,"<div class=\"section-management\">");
            if (number(c->db,"SELECT 1 FROM sections WHERE workspace_id=? AND user_id=? AND (position,id)<(?,?) LIMIT 1",
                       "iiii",c->workspace,c->actor->id,pos,target))
                view_button(b,"data-setting","up","secondary","arrow-up-right","Move up");
            if (number(c->db,"SELECT 1 FROM sections WHERE workspace_id=? AND user_id=? AND (position,id)>(?,?) LIMIT 1",
                       "iiii",c->workspace,c->actor->id,pos,target))
                view_button(b,"data-setting","down","secondary","arrow-down","Move down");
            view_button(b,"data-setting","delete","danger-button","trash","Delete section");
            bare_html_format(b,"</div>");
        }
        dialog_submit(b, target || *builtin ? "Save section" : "Create section");
    }
}

static bare_response *dialog_data(Context *c, const char *view, Id target, Id channel, bool guest, bool owner)
{
    bare_request *r=c->req;
    const app_state *app=bare_request_app_context(r);
    Json *out=json_object_new_object();
    int status=200;
    add_int(out,"owner",owner);
    if (!strcmp(view,"invite")) {
        const char *id=query(r,"invitation");
        Json *list=rows(c->db,"SELECT email,role,channel_id FROM invitations WHERE invite_id=? AND workspace_id=? "
            "AND accepted IS NULL AND expires>unixepoch()","si",id,c->workspace);
        Json *invite=view_row(list,0);
        if (*id && (!invite || (!owner && !strcmp(str(invite,"role"),"admin")))) status=404;
        else {
            add(out,"record",json_object_get(invite));
            add(out,"channels",available_channels(c));
            add_int(out,"mail_ready",account_mail_ready(app));
            add(out,"workspace",one(c->db,"SELECT name FROM workspaces WHERE id=?",c->workspace));
        }
        json_object_put(list);
    } else if (!strcmp(view,"signup-policy")) {
        add(out,"record",one(c->db,"SELECT mode,domain FROM signup_rules WHERE workspace_id=?",c->workspace));
        add(out,"addresses",rows(c->db,"SELECT email FROM signup_emails WHERE workspace_id=? ORDER BY email","i",c->workspace));
        add_int(out,"mail_ready",account_mail_ready(app));
    } else if (!strcmp(view,"integration")) {
        add(out,"channels",available_channels(c));
    } else if (!strcmp(view,"group-form") || !strcmp(view,"group-members") || !strcmp(view,"group-channels")) {
        Json *list=rows(c->db,"SELECT name FROM user_groups WHERE id=? AND workspace_id=?","ii",target,c->workspace);
        if ((!target && !strcmp(view,"group-form")) || view_count(list))
            add(out,"record",json_object_get(view_row(list,0)));
        else status=404;
        json_object_put(list);
    } else if (!strcmp(view,"move-channel")) {
        add_int(out,"current",number(c->db,"SELECT sc.section_id FROM section_channels sc JOIN sections s ON s.id=sc.section_id "
            "WHERE s.workspace_id=? AND s.user_id=? AND sc.channel_id=?","iii",c->workspace,c->actor->id,channel));
        add(out,"sections",rows(c->db,"SELECT id,name FROM sections WHERE workspace_id=? AND user_id=? ORDER BY position,id",
            "ii",c->workspace,c->actor->id));
    } else if (!strcmp(view,"section-form") || !strcmp(view,"section-menu")) {
        const char *builtin=query(r,"section");
        Json *list=NULL;
        if (target) {
            list=rows(c->db,"SELECT name,position,sort,unread_first FROM sections WHERE id=? AND workspace_id=? AND user_id=?",
                "iii",target,c->workspace,c->actor->id);
            Json *record=view_row(list,0);
            if (!record) status=404;
            else {
                Id position=val(record,"position");
                add_int(out,"can_move_up",number(c->db,"SELECT 1 FROM sections WHERE workspace_id=? AND user_id=? "
                    "AND (position,id)<(?,?) LIMIT 1","iiii",c->workspace,c->actor->id,position,target));
                add_int(out,"can_move_down",number(c->db,"SELECT 1 FROM sections WHERE workspace_id=? AND user_id=? "
                    "AND (position,id)>(?,?) LIMIT 1","iiii",c->workspace,c->actor->id,position,target));
            }
        } else if (!strcmp(builtin,"channels") || !strcmp(builtin,"direct")) {
            list=rows(c->db,"SELECT sort,unread_first FROM sidebar_orders WHERE workspace_id=? AND user_id=? AND section=?",
                "iis",c->workspace,c->actor->id,builtin);
            add_text(out,"builtin",builtin);
        } else if (!strcmp(view,"section-menu")) status=404;
        add(out,"record",json_object_get(view_row(list,0)));
        json_object_put(list);
    } else if (!strcmp(view,"edit-channel") || !strcmp(view,"convert-dm") || !strcmp(view,"channel-members")) {
        Json *record=one(c->db,"SELECT kind,name,topic,posting FROM channels WHERE id=?",channel);
        bool dm=!strcmp(str(record,"kind"),"dm"), manage=!dm && channel_manage(c);
        Id count=number(c->db,"SELECT count(*) FROM channel_members WHERE channel_id=?","i",channel);
        add_int(out,"can_manage",manage);
        add_int(out,"count",count);
        add(out,"record",record);
        if ((!strcmp(view,"edit-channel") && !manage) || (!strcmp(view,"convert-dm") && (!dm || guest || count<3)))
            status=403;
    } else if (!strcmp(view,"new-channel")) {
        if (guest) status=403;
    } else if ((!strcmp(view,"new-workspace") && owner && !app->dedicated_workspace) || !strcmp(view,"new-bot")) {
        /* These dialogs have no dynamic fields. */
    } else status=404;
    context_close(c);
    if (status==200) return reply(r,out,200);
    json_object_put(out);
    return problem(r,status,"Dialog unavailable.");
}

bare_response *view_dialog(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false) || !c.workspace)
        return problem(r, 403, "Workspace access is required.");
    const app_state *app=bare_request_app_context(r);
    const char *view = param(r, "view");
    Id target = integer(query(r, "target"));
    Id channel = integer(query(r, "channel")), actual = 0;
    bool guest = !strcmp(c.role, "guest"), owner = !strcmp(c.role, "owner");
    bool channel_view = !strcmp(view, "edit-channel") || !strcmp(view, "channel-members") ||
                        !strcmp(view, "move-channel") || !strcmp(view, "convert-dm");
    bool admin_view = !strcmp(view, "invite") || !strcmp(view,"signup-policy") || !strcmp(view, "integration") || !strcmp(view,"new-bot") ||
                      !strcmp(view, "group-form") || !strcmp(view, "group-members") || !strcmp(view,"group-channels");
    if ((admin_view && !admin(&c)) || (channel_view &&
        (!channel_access(c.db, channel, c.actor->id, &actual, NULL) || actual != c.workspace))) {
        context_close(&c);
        return problem(r, 403, "This dialog requires permission.");
    }
    c.channel = channel;
    if (!strcmp(query(r,"data"),"1")) return dialog_data(&c,view,target,channel,guest,owner);
    Json *record = NULL;
    Buffer b = {0};
    int status = 200;
    const char *slug = "data-focus required maxlength=\"80\" pattern=\"[a-z0-9][a-z0-9_\\-]*\" "
        "aria-describedby=\"channel-name-rules\" title=\"Use lowercase letters, numbers, hyphens, or underscores. Start with a letter or number.\"";
    const char *slug_help = "<p class=\"setting-note\" id=\"channel-name-rules\">Use up to 80 lowercase letters, numbers, hyphens, or underscores. "
        "Start with a letter or number. For example, <code>product-design</code>.</p>";
    if (!strcmp(view, "search")) {
        dialog_head(&b, "Search workspace", NULL);
        bare_html_format(&b, "<div class=\"dialog-search\">");
        view_icon(&b, "search");
        bare_html_format(&b, "<input type=\"search\" data-focus aria-label=\"Search query\" placeholder=\"Search messages or teammates\">"
               "</div><div id=\"search-result\" aria-live=\"polite\"></div>");
    } else if (!strcmp(view, "new-workspace") && owner && !app->dedicated_workspace) {
        dialog_form(&b, "Create workspace");
        field(&b, "name", "Workspace name", "", "data-focus maxlength=\"80\" required");
        dialog_submit(&b, "Create workspace");
    } else if (!strcmp(view, "preferences")) {
        record = account_profile(c.db,c.actor->id,c.workspace);
        dialog_form(&b, "Preferences");
        field(&b, "name", "Display name", str(record, "name"), "data-focus required maxlength=\"80\"");
        bare_html_format(&b, "<label>Appearance<select name=\"theme\">");
        view_option(&b, "light", "Light", true);
        view_option(&b, "dark", "Dark", false);
        view_option(&b, "system", "System", false);
        bare_html_format(&b, "</select></label><div data-outbox></div>");
        dialog_submit(&b, "Save preferences");
    } else if (!strcmp(view, "invite")) {
        const char *id=query(r,"invitation");
        Json *invites=rows(c.db,"SELECT email,role,channel_id FROM invitations WHERE invite_id=? AND workspace_id=? "
            "AND accepted IS NULL AND expires>unixepoch()","si",id,c.workspace);
        Json *invite=view_row(invites,0);
        const char *role=str(invite,"role");
        if (*id && (!invite || (!owner && !strcmp(role,"admin")))) {
            status=404;
        } else {
            record=one(c.db,"SELECT name FROM workspaces WHERE id=?",c.workspace);
            dialog_head(&b,*id ? "Edit invitation" : str(record,"name"),*id ? NULL : "Invite to ");
            bare_html_format(&b,"<form>");
            if (*id) caption(&b,"Saving creates a new seven-day link and revokes the previous link.");
            field(&b,"email","Email address",str(invite,"email"),"type=\"email\" required data-focus maxlength=\"254\"");
            bare_html_format(&b,"<label>Workspace role<select name=\"role\">");
            if (owner) view_option(&b,"admin","Admin",!strcmp(role,"admin"));
            view_option(&b,"member","Member",!*role || !strcmp(role,"member"));
            view_option(&b,"guest","Guest",!strcmp(role,"guest"));
            bare_html_format(&b,"</select></label>");
            channel_options(&b,&c,true,val(invite,"channel_id"));
            bool mail=account_mail_ready(app);
            bare_html_format(&b,"<label class=\"checkbox\"><input name=\"send_mail\" type=\"checkbox\"%s>"
                "<span>Email the invitation</span></label>",mail ? "" : " disabled");
            if (!mail) caption(&b,"Email delivery requires an SMTP sender. You can still copy the invitation link.");
            dialog_submit(&b,*id ? "Save and replace link" : "Create invitation");
        }
        json_object_put(invites);
    } else if (!strcmp(view,"signup-policy")) {
        signup_policy_dialog(&b,&c);
    } else if (!strcmp(view,"new-bot")) {
        dialog_form(&b,"Create bot");
        field(&b,"name","Bot name","","data-focus required maxlength=\"80\"");
        dialog_submit(&b,"Create bot");
    } else if (!strcmp(view, "integration")) {
        dialog_form(&b, "Add integration");
        field(&b, "name", "Integration name", "", "data-focus required maxlength=\"80\"");
        bare_html_format(&b, "<label>Type<select name=\"kind\">");
        view_option(&b, "inbound", "Inbound message webhook", true);
        view_option(&b, "outbound", "Outbound message webhook", false);
        view_option(&b, "slack-events", "Slack-compatible message events", false);
        view_option(&b, "slack-command", "Slack-compatible slash command", false);
        bare_html_format(&b, "</select></label>");
        channel_options(&b, &c, false, 0);
        field(&b, "endpoint", "HTTPS endpoint for outbound webhooks", "", "type=\"url\" maxlength=\"1024\" placeholder=\"https://…\"");
        field(&b, "command", "Slash command (if applicable)", "", "maxlength=\"81\" placeholder=\"/example\"");
        dialog_submit(&b, "Create integration");
    } else if (!strcmp(view, "group-form") || !strcmp(view, "group-members") || !strcmp(view,"group-channels")) {
        Json *list = rows(c.db, "SELECT name FROM user_groups WHERE id=? AND workspace_id=?", "ii", target, c.workspace);
        record = json_object_get(view_row(list, 0));
        json_object_put(list);
        if (!strcmp(view, "group-form") && (!target || record)) {
            dialog_form(&b, target ? "Rename user group" : "Create user group");
            field(&b, "name", "Group handle", str(record, "name"), slug);
            dialog_submit(&b, target ? "Save name" : "Create group");
        } else if (record) {
            group_dialog(&b, &c, target, str(record, "name"), !strcmp(view, "group-channels"));
        } else status = 404;
    } else if (!strcmp(view, "section-form") || !strcmp(view, "section-menu") || !strcmp(view, "move-channel")) {
        const char *builtin=query(r,"section");
        if (target) {
            Json *list = rows(c.db, "SELECT name,position,sort,unread_first FROM sections WHERE id=? AND workspace_id=? AND user_id=?",
                             "iii", target, c.workspace, c.actor->id);
            record = json_object_get(view_row(list, 0));
            json_object_put(list);
        } else if (!strcmp(builtin,"channels") || !strcmp(builtin,"direct")) {
            Json *list=rows(c.db,"SELECT sort,unread_first FROM sidebar_orders WHERE workspace_id=? AND user_id=? AND section=?",
                "iis",c.workspace,c.actor->id,builtin);
            record=json_object_get(view_row(list,0));
            json_object_put(list);
        } else {
            builtin="";
        }
        if ((target && !record) || (!target && !*builtin && !strcmp(view, "section-menu"))) status = 404;
        else dialog_sections(&b, &c, view, target, channel, record, builtin);
    } else if (channel_view || !strcmp(view, "new-channel")) {
        bool create = !strcmp(view, "new-channel"), edit = !strcmp(view, "edit-channel");
        if (!create) record = one(c.db, "SELECT kind,name,topic,posting FROM channels WHERE id=?", channel);
        bool dm = !strcmp(str(record, "kind"), "dm"), manage = !create && !dm && channel_manage(&c);
        if (!strcmp(view, "channel-members")) {
            dialog_head(&b, "Channel members", NULL);
            bare_html_format(&b,"<section class=\"membership-current\"><h3>In this conversation <span>%lld</span></h3>",
                number(c.db,"SELECT count(*) FROM channel_members WHERE channel_id=?","i",channel));
            view_browser(&b, &c, "channel", channel, "Search members");
            bare_html_format(&b,"</section>");
            if (manage) {
                bare_html_format(&b,"<details class=\"membership-add\"><summary>");
                view_icon(&b,"user-plus");
                bare_html_format(&b,"<span>Add teammates</span>");
                view_icon(&b,"chevron-down");
                bare_html_format(&b,"</summary>");
                view_browser(&b,&c,"channel-add",channel,"Find someone to add");
                bare_html_format(&b,"</details>");
            }
        } else if (!strcmp(view, "convert-dm") && dm && !guest &&
                   number(c.db, "SELECT count(*) FROM channel_members WHERE channel_id=?", "i", channel) >= 3) {
            dialog_form(&b, "Convert to a private channel");
            bare_html_format(&b, "<p>Everyone in this conversation will keep access. Anyone added to the channel can read its previous messages and files.</p>");
            field(&b, "name", "Channel name", "", slug);
            html_raw(&b,slug_help);
            dialog_submit(&b, "Convert to private channel");
        } else if ((create && !guest) || (edit && manage)) {
            dialog_form(&b, edit ? "Edit channel" : "Create a channel");
            field(&b, "name", "Channel name", str(record, "name"), slug);
            html_raw(&b,slug_help);
            field(&b, "topic", "Description", str(record, "topic"), "maxlength=\"300\" placeholder=\"What is this channel about?\"");
            if (edit) {
                const char *posting=str(record,"posting");
                bare_html_format(&b,"<label>Who can post<select name=\"posting\">");
                view_option(&b,"everyone","Everyone in the channel",!strcmp(posting,"everyone"));
                view_option(&b,"managers","Workspace admins and channel managers",!strcmp(posting,"managers"));
                view_option(&b,"selected","Admins, managers, and selected members",!strcmp(posting,"selected"));
                bare_html_format(&b,"</select></label>");
            }
            if (create) bare_html_format(&b, "<label class=\"checkbox\"><input type=\"checkbox\" name=\"private\"> Private channel</label>");
            dialog_submit(&b, edit ? "Save changes" : "Create channel");
        } else status = 403;
    } else status = 404;
    json_object_put(record);
    context_close(&c);
    if (status != 200) {
        clear(&b);
        return problem(r, status, "Dialog unavailable.");
    }
    bare_html_format(&b, "</div>");
    return html(r, &b, 200);
}
