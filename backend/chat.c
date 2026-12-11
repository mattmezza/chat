#include "chat.h"
#include "image_preview.h"
#ifdef APP_HTML
#include "views.h"
#endif
#include "contracts.gen.h"
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef APP_HTML
static const char *const allowed_colors[] = {"lavender", "pink", "teal", "peach", "blue", "violet", "green"};
static const char *color(const char *value)
{
    for (size_t i = 0; i < sizeof(allowed_colors) / sizeof(*allowed_colors); i++)
        if (!strcmp(value, allowed_colors[i]))
            return allowed_colors[i];
    return "lavender";
}

#endif

static void icon(Buffer *b, const char *name)
{
    bare_html_format(b, "<i class=\"icon i-%s\" aria-hidden=\"true\"></i>", name);
}

#ifndef APP_HTML
static void avatar(Buffer *b, const char *initials, const char *background, const char *name)
{
    bare_html_format(b, "<span class=\"avatar %s\" title=\"%s\">%s</span>", color(background), name, initials && *initials ? initials : "?");
}

#endif

static bool web_link(const char *text, size_t len)
{
    return (len > 8 && !strncmp(text, "https://", 8)) || (len > 7 && !strncmp(text, "http://", 7));
}

/* Callers check web_link first, so href is always http: or https:. */
static void link_markup(Buffer *b, const char *href, size_t len, const char *label, size_t label_len)
{
    bare_html_format(b, "<a href=\"%.*s\" target=\"_blank\" rel=\"noopener noreferrer\">%.*s</a>", (int)(len), href, (int)(label_len), label);
}

/* Mention lookups per rendered text. resolve_mentions stores at most 64 tokens. */
#define MARKUP_MENTIONS 64

static void inline_markup(Buffer *b, const char *p, const char *limit, const Context *c, bool prefer, unsigned depth,
                          unsigned *mentions)
{
    static const char *const formats[][2] = {
        {"**", "strong"}, {"__", "strong"}, {"~~", "s"}, {"_", "em"}, {"*", "em"}, {"`", "code"}
    };
    /* Remember the next "](" and closing marks, so a line of unmatched '[' or marks stays linear.
     * A cached hit ahead of p is still the first one after p; a miss stays a miss up to limit. */
    const char *link_at = NULL, *link_url = NULL, *mark_at[sizeof(formats) / sizeof(*formats)] = {0};
    size_t link_len = 0;
    while (p < limit) {
        if (*p == '[') {
            if (!link_at || (link_at < limit && link_at < p)) {
                link_at = memmem(p, (size_t)(limit - p), "](", 2);
                if (!link_at) link_at = limit;
                link_url = link_at < limit ? link_at + 2 : NULL;
                link_len = link_url ? strcspn(link_url, ") \t\r\n<>\"") : 0;
                if (link_url && !(link_url + link_len < limit && link_url[link_len] == ')' && web_link(link_url, link_len)))
                    link_url = NULL;
            }
            if (link_url && link_at > p + 1) {
                link_markup(b, link_url, link_len, p + 1, (size_t)(link_at - p - 1));
                p = link_url + link_len + 1;
                continue;
            }
        } else if (!strncmp(p,"http://",7) || !strncmp(p,"https://",8)) {
            size_t len = strcspn(p, " \t\r\n<>\"]");
            if (len > (size_t)(limit - p)) len = (size_t)(limit - p);
            while (len && strchr(".,;!?)}", p[len - 1]))
                len--;
            if (web_link(p, len)) {
                link_markup(b, p, len, p, len);
                p += len;
                continue;
            }
        }
        const char *mention_label=NULL, *mention_stop=mention_end(p,&mention_label);
        if (mention_stop && mention_stop <= limit) {
            Id user=!strncmp(mention_label+2,"user:",5) && (*mentions)++ < MARKUP_MENTIONS ?
                strtoll(mention_label+7,NULL,10) : 0;
            Json *name=user ? mention_name(c,user,prefer) : NULL;
            bool visible=name!=NULL;
            if (visible)
                bare_html_format(b,"<button type=\"button\" class=\"mention\" data-do=\"mention-profile\" data-user=\"%lld\" aria-haspopup=\"dialog\">@",
                    user);
            else
                bare_html_format(b,"<span class=\"mention\">@");
            if (visible) bare_html_text(b,json_object_get_string(name));
            else bare_html_text_str(b, (bare_str){p+2, (size_t)(mention_label-p-2)});
            json_object_put(name);
            bare_html_format(b,visible ? "</button>" : "</span>");
            p=mention_stop;
            continue;
        }
        if (!strncasecmp(p,"@all",4) || !strncasecmp(p,"@here",5)) {
            size_t n=!strncasecmp(p,"@all",4) ? 4 : 5;
            if ((size_t)(limit-p) >= n && (p+n==limit || strchr(" \t\r\n,.!?;:)]}",p[n]))) {
                bare_html_format(b,"<span class=\"mention\">%.*s</span>",(int)n,p);
                p+=n;
                continue;
            }
        }
        bool markup = false;
        for (size_t i = 0; depth < 8 && i < sizeof(formats) / sizeof(*formats); i++) {
            const char *mark = formats[i][0], *tag = formats[i][1];
            size_t n = strlen(mark);
            if ((size_t)(limit-p) <= 2*n || strncmp(p, mark, n) || isspace((unsigned char)p[n]))
                continue;
            if (!mark_at[i] || (mark_at[i] < limit && mark_at[i] < p + n)) {
                mark_at[i] = memmem(p+n, (size_t)(limit-p-n), mark, n);
                if (!mark_at[i]) mark_at[i] = limit;
            }
            const char *end = mark_at[i];
            if (end == limit || end == p + n || isspace((unsigned char)end[-1]))
                continue;
            bare_html_format(b, "<%s>", tag);
            if (*mark == '`') bare_html_text_str(b, (bare_str){p + n, (size_t)(end - p - n)});
            else inline_markup(b, p+n, end, c, prefer, depth+1, mentions);
            bare_html_format(b, "</%s>", tag);
            p = end + n;
            markup = true;
            break;
        }
        if (markup)
            continue;
        const char *next = p + 1;
        while (next < limit && !strchr("@[h*~_`", *next)) next++;
        bare_html_text_str(b, (bare_str){p, (size_t)(next - p)});
        p = next;
    }
}

void profile_markup(Buffer *b, const char *text, const Context *c, bool prefer)
{
    unsigned mentions=0;
    inline_markup(b,text,text+strlen(text),c,prefer,8,&mentions);
}

static const char *line_end(const char *line)
{
    const char *end = strchr(line, '\n');
    return end ? end : line + strlen(line);
}

static const char *quote_line(const char *line, const char *end)
{
    const char *p = line;
    while (p < end && *p == ' ' && p - line < 3) p++;
    if (p == end || *p++ != '>') return NULL;
    if (p < end && (*p == ' ' || *p == '\t')) p++;
    return p;
}

typedef struct {
    const char *text;
    Id number;
    size_t indent, content_indent;
} ListItem;

static size_t advance_indent(size_t column, char space)
{
    return column + (space == '\t' ? 4 - column % 4 : 1);
}

static ListItem list_item(const char *line, const char *end)
{
    const char *p = line;
    ListItem item = {.number = -1};
    while (p < end && (*p == ' ' || *p == '\t'))
        item.indent = advance_indent(item.indent, *p++);
    if (p == end) return item;
    const char *marker = p;
    if (strchr("-+*", *p)) {
        p++;
    } else {
        const char *digits = p;
        item.number = 0;
        while (p < end && p - digits < 9 && isdigit((unsigned char)*p))
            item.number = item.number * 10 + *p++ - '0';
        if (p == digits || p == end || !strchr(".)", *p)) return item;
        p++;
    }
    if (p == end || !strchr(" \t", *p)) return item;
    size_t marker_end = item.indent + (size_t)(p - marker);
    item.content_indent = marker_end;
    while (p < end && (*p == ' ' || *p == '\t'))
        item.content_indent = advance_indent(item.content_indent, *p++);
    if (item.content_indent - marker_end > 4) item.content_indent = marker_end + 1;
    if (p < end) item.text = p;
    return item;
}

bool markup_fence(const char *line, const char *end, size_t *language)
{
    if (end - line < 3 || strncmp(line, "```", 3)) return false;
    const char *name = line + 3;
    *language = strspn(name,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_+#-");
    const char *rest = name + *language;
    while (rest < end && strchr(" \t\r", *rest)) rest++;
    return rest == end && *language <= 24;
}

/* *unclosed marks a fence with no closing fence after it, so later fences skip the same scan. */
static const char *code_block(Buffer *b, const char *line, const char *end, const char **unclosed)
{
    size_t language, closing;
    if (!*end || (*unclosed && line > *unclosed) || !markup_fence(line, end, &language)) return NULL;
    const char *name = line + 3;
    const char *close = end + 1;
    while (*close) {
        const char *next = line_end(close);
        if (markup_fence(close, next, &closing) && !closing) {
            bare_html_format(b, "<div class=\"message-code\">");
            if (language) {
                bare_html_format(b, "<small>%.*s</small><pre><code data-language=\"%.*s\">", (int)(language), name, (int)language, name);
            } else bare_html_format(b, "<pre><code>");
            if (close > end + 1) bare_html_text_str(b, (bare_str){end + 1, (size_t)(close - end - 2)});
            bare_html_format(b, "</code></pre></div>");
            return *next ? next + 1 : next;
        }
        close = *next ? next + 1 : next;
    }
    *unclosed = line;
    return NULL;
}

static const char *next_list_item(const char *line, ListItem *item)
{
    const char *end = line_end(line);
    while (*end && strspn(line, " \t\r") == (size_t)(end - line)) {
        line = end + 1;
        end = line_end(line);
    }
    *item = list_item(line, end);
    return line;
}

static bool list_at(ListItem item, size_t min, size_t max)
{
    return item.text && item.indent >= min && item.indent <= max;
}

static const char *list_markup(Buffer *b, const char *line, const Context *c, bool prefer,
                              unsigned *mentions, ListItem item, size_t min, size_t max, unsigned depth)
{
    const bool ordered = item.number >= 0;
    if (ordered) bare_html_format(b, "<ol start=\"%lld\">", (long long)item.number);
    else bare_html_format(b, "<ul>");
    for (;;) {
        const char *end = line_end(line);
        bare_html_format(b, "<li>");
        inline_markup(b, item.text, end, c, prefer, 0, mentions);
        /* Accept two-space nesting as well as alignment with the parent's text. */
        const size_t child_min = item.indent + 2, child_max = item.content_indent + 3;
        line = *end ? end + 1 : end;
        const char *next = next_list_item(line, &item);
        while (depth < 32 && list_at(item, child_min, child_max)) {
            line = list_markup(b, next, c, prefer, mentions, item, child_min, child_max, depth + 1);
            next = next_list_item(line, &item);
        }
        bare_html_format(b, "</li>");
        if (!list_at(item, min, max) || (item.number >= 0) != ordered) break;
        line = next;
    }
    bare_html_format(b, ordered ? "</ol>" : "</ul>");
    return line;
}

void message_markup(Buffer *b,const char *text,const Context *c,bool prefer)
{
    const char *line = text, *unclosed = NULL;
    unsigned mentions = 0;
    while (*line) {
        const char *end = line_end(line), *after = code_block(b, line, end, &unclosed);
        if (after) {
            line = after;
            continue;
        }
        const char *quote = quote_line(line, end);
        if (quote) {
            bare_html_format(b, "<blockquote class=\"manual-quote\">");
            do {
                inline_markup(b, quote, end, c, prefer, 0, &mentions);
                line = *end ? end + 1 : end;
                end = line_end(line);
                quote = quote_line(line, end);
                if (quote) bare_html_format(b, "\n");
            } while (quote);
            bare_html_format(b, "</blockquote>");
            continue;
        }
        ListItem item = list_item(line, end);
        if (item.text && item.indent <= 3) {
            line = list_markup(b, line, c, prefer, &mentions, item, 0, 3, 1);
        } else {
            inline_markup(b, line, end, c, prefer, 0, &mentions);
            if (*end) bare_html_format(b, "\n");
            line = *end ? end + 1 : end;
        }
    }
}

static Json *channel_rows(const Context *c, Id after, Id only, Id limit)
{
    Id a = c->actor->id;
    return rows(
            c->db,
            "SELECT c.id,c.kind,c.topic,c.created_by,c.revision,c.archived,c.auto_join,c.name slug,"
            "coalesce(c.last_activity,c.created) activity_at,"
            CHAT_CONVERSATION_NAME("c","cm.user_id","?6",CHAT_SCOPED_NAME("u","up","?6")) " AS name,"
            "CASE WHEN coalesce(up.display_name,u.display_name)<>'' AND coalesce(up.display_name,u.display_name)<>coalesce(up.name,u.name) "
            "THEN CASE WHEN ?6 THEN coalesce(up.name,u.name) ELSE '@'||coalesce(up.display_name,u.display_name) END ELSE '' END alternate_name,"
            "c.group_dm,"
            "coalesce(up.initials,u.initials,'') initials,coalesce(u.color,'lavender') color,coalesce(m2.seen,0) online,"
            "coalesce(up.presence,u.presence) presence,u.id avatar_user,c.workspace_id profile_ws,coalesce(up.avatar_version,u.avatar_version) avatar_version,coalesce(nullif(p.timezone,''),u.timezone) timezone,"
            "coalesce((SELECT a.status_text FROM active_call_status a WHERE a.workspace_id=c.workspace_id AND a.user_id=u.id),"
            "up.status_text,u.status_text) status_text,"
            "coalesce((SELECT a.status_emoji FROM active_call_status a WHERE a.workspace_id=c.workspace_id AND a.user_id=u.id),"
            "up.status_emoji,u.status_emoji) status_emoji,"
            "CASE WHEN EXISTS(SELECT 1 FROM active_call_status a WHERE a.workspace_id=c.workspace_id AND a.user_id=u.id)"
            " THEN NULL WHEN up.status_text IS NULL THEN u.status_until ELSE up.status_until END status_until,"
            "CASE WHEN c.group_dm "
            "THEN (SELECT json_group_array(json_object('name',name,'zone',timezone)) FROM (SELECT " CHAT_USER_NAME("u2","?6") " name,"
            "coalesce(nullif(p2.timezone,''),u2.timezone) timezone FROM channel_members x JOIN workspace_people u2 ON u2.id=x.user_id AND u2.workspace_id=c.workspace_id "
            "LEFT JOIN user_preferences p2 ON p2.workspace_id=c.workspace_id AND p2.user_id=u2.id "
            "WHERE x.channel_id=c.id AND x.user_id<>cm.user_id AND coalesce(nullif(p2.timezone,''),u2.timezone)<>'' "
            "ORDER BY x.user_id LIMIT 8)) ELSE '[]' END recipient_times,"
            "coalesce(cm.manager,0) manager,coalesce(cm.user_id,0) joined,"
            "(cm.user_id IS NOT NULL AND c.archived IS NULL AND "
            CHAT_POSTING_ALLOWED("c","cm","?5") ") can_post,"
            /* ponytail: unread stops at 100 because the sidebar shows 99+; keep per-user counters if exact counts matter. */
            "CASE WHEN ?1=0 THEN (SELECT count(*) FROM (SELECT 1 FROM messages x WHERE x.channel_id=c.id AND x.thread_id IS NULL AND "
            "x.id>coalesce(cr.last_id,0) AND x.user_id IS NOT ?2 LIMIT 100)) ELSE 0 END unread,"
            "c.last_message_id latest,rr.id room,rr.mode room_mode "
            "FROM (SELECT *," CHAT_GROUP_DM("channels") " group_dm FROM channels) c "
            "LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=?2 "
            "LEFT JOIN channel_reads cr ON cr.channel_id=c.id AND cr.user_id=?2 "
            "LEFT JOIN rooms rr ON rr.channel_id=c.id AND rr.ended IS NULL AND rr.ready=1 "
            "LEFT JOIN channel_members other ON c.kind='dm' AND other.channel_id=c.id AND "
            "other.user_id=(SELECT min(user_id) FROM channel_members WHERE channel_id=c.id AND user_id<>?2) "
            "LEFT JOIN users u ON u.id=other.user_id LEFT JOIN workspace_profiles up ON up.workspace_id=c.workspace_id AND up.user_id=u.id "
            "LEFT JOIN members m2 ON m2.workspace_id=c.workspace_id "
            "AND m2.user_id=u.id LEFT JOIN user_preferences p ON p.workspace_id=c.workspace_id AND p.user_id=u.id "
            "WHERE c.workspace_id=?3 AND c.id>?4 AND (?1=0 OR c.id=?1) AND "
            "(?1<>0 OR (c.archived IS NULL AND NOT EXISTS(SELECT 1 FROM hidden_dms h WHERE h.channel_id=c.id AND h.user_id=cm.user_id))) "
            "AND (cm.user_id IS NOT NULL OR (?1<>0 AND ((c.kind='public' AND ?5<>'guest') OR "
            "(c.kind='private' AND c.members_only=0 AND ?5 IN('owner','admin'))))) ORDER BY c.id LIMIT ?7",
            "iiiisii",only,a,c->workspace,after,c->role,(Id)prefers_display_names(c),limit);
}

static uint64_t change_number(uint64_t stamp, Id value)
{
    return (stamp ^ (uint64_t)value) * UINT64_C(1099511628211);
}

static uint64_t change_text(uint64_t stamp, const char *text)
{
    for (const unsigned char *p=(const unsigned char *)text; *p; p++)
        stamp=change_number(stamp,*p);
    return change_number(stamp,0);
}

static Id activity_counts(const Context *c, Json *out, bool detailed)
{
    Json *groups=activity_unread_workspaces(c->db,c->actor->id);
    uint64_t stamp=UINT64_C(14695981039346656037);
    Id total=0;
    for (size_t i=0;i<json_object_array_length(groups);i++) {
        Json *row=json_object_array_get_idx(groups,i);
        Id unread=val(row,"unread");
        stamp=change_number(change_number(stamp,val(row,"workspace")),unread);
        total+=unread;
    }
    char version[17];
    snprintf(version,sizeof(version),"%016llx",(unsigned long long)stamp);
    add_text(out,"activity_counts_version",version);
    if (detailed) add(out,"unread_by_workspace",groups);
    else json_object_put(groups);
    return total>100 ? 100 : total;
}

static Id profile_version(const Context *c)
{
    return number(c->db,"SELECT version FROM workspace_profile_versions WHERE workspace_id=?","i",c->workspace);
}

/* The sidebar stamp folds each joined channel's own stamp, so the live worker computes
 * channel stamps once per workspace version and folds them per user without SQL. */
uint64_t channel_stamp(Id id, Id revision, const char *kind, const char *name, const char *topic)
{
    uint64_t stamp=change_number(change_number(UINT64_C(14695981039346656037),id),revision);
    return change_text(change_text(change_text(stamp,kind),name),topic);
}

uint64_t sidebar_stamp(const char *role, Id profile, Id minutes)
{
    return change_number(change_number(change_text(UINT64_C(14695981039346656037),role),profile),minutes);
}

uint64_t joined_stamp(uint64_t stamp, uint64_t channel, Id last_id, Id manager)
{
    return change_number(change_number(change_number(stamp,(Id)channel),last_id),manager);
}

/* id, last read, manager, revision, kind, name, topic of the user's visible joined channels. */
sqlite3_stmt *joined_channels(sqlite3 *db, Id user, Id workspace)
{
    return sql(db,"SELECT c.id,cr.last_id,cm.manager,c.revision,c.kind,c.name,c.topic FROM channel_members cm "
        "JOIN channels c ON c.id=cm.channel_id LEFT JOIN hidden_dms h ON h.channel_id=c.id AND h.user_id=?1 "
        "LEFT JOIN channel_reads cr ON cr.channel_id=c.id AND cr.user_id=?1 "
        "WHERE cm.user_id=?1 AND c.workspace_id=?2 AND c.archived IS NULL AND h.user_id IS NULL ORDER BY cm.channel_id",
        "ii",user,workspace);
}

static bool workspace_stamp(const Context *c, char out[17])
{
    sqlite3_stmt *s=joined_channels(c->db,c->actor->id,c->workspace);
    if (!s) return false;
    uint64_t stamp=sidebar_stamp(c->role,profile_version(c),
        number(c->db,"SELECT message_edit_minutes FROM workspaces WHERE id=?","i",c->workspace));
    int status;
    while ((status=sqlite3_step(s))==SQLITE_ROW)
        stamp=joined_stamp(stamp,channel_stamp(sqlite3_column_int64(s,0),sqlite3_column_int64(s,3),
            col(s,4),col(s,5),col(s,6)),sqlite3_column_int64(s,1),sqlite3_column_int64(s,2));
    sqlite3_finalize(s);
    snprintf(out,17,"%016llx",(unsigned long long)stamp);
    return status==SQLITE_DONE;
}

/* The user's own part of an update: access to and scheduled messages in u->channel, and activity. */
void workspace_personal(const Context *c, WorkspaceUpdate *u)
{
    Id scope=0;
    u->available=u->channel && channel_access(c->db,u->channel,c->actor->id,&scope,NULL) && scope==c->workspace;
    u->scheduled=0;
    sqlite3_stmt *s=u->available ? sql(c->db,"SELECT id,generation,state FROM scheduled_messages "
        "WHERE user_id=? AND channel_id=? AND state<>'sent' ORDER BY id","ii",c->actor->id,u->channel) : NULL;
    while (s && sqlite3_step(s)==SQLITE_ROW) {
        u->scheduled=change_number(u->scheduled,sqlite3_column_int64(s,0));
        u->scheduled=change_number(u->scheduled,sqlite3_column_int64(s,1));
        u->scheduled=change_text(u->scheduled,col(s,2));
    }
    sqlite3_finalize(s);
    Json *counts=json_object_new_object();
    u->unread=activity_counts(c,counts,false);
    snprintf(u->counts,sizeof(u->counts),"%s",str(counts,"activity_counts_version"));
    json_object_put(counts);
    u->activity=activity_latest(c->db,c->actor->id);
    u->sound_activity=activity_sound(c->db,c->actor->id,u->message_sound);
}

void workspace_cursor(WorkspaceUpdate *u)
{
    uint64_t stamp=change_text(change_text(u->scheduled,u->workspace),u->room);
    stamp=change_number(change_number(change_number(change_number(stamp,u->channel),u->revision),u->unread),u->available);
    stamp=change_number(stamp,u->activity);
    stamp=change_text(stamp,u->counts);
    stamp=change_text(change_number(stamp,u->sound_activity),u->message_sound);
    snprintf(u->cursor,sizeof(u->cursor),"%016llx",(unsigned long long)stamp);
}

Json *workspace_json(const WorkspaceUpdate *u)
{
    char schedule[17];
    snprintf(schedule,sizeof(schedule),"%016llx",(unsigned long long)u->scheduled);
    Json *out=json_object_new_object();
    add_text(out,"activity_counts_version",u->counts);
    add_text(out,"cursor",u->cursor);
    add_text(out,"workspace",u->workspace);
    add_int(out,"channel",u->channel);
    add(out,"channel_available",json_object_new_boolean(u->available));
    add_int(out,"channel_revision",u->revision);
    add_text(out,"room",u->room);
    add_text(out,"scheduled",schedule);
    add_int(out,"unread",u->unread);
    add_int(out,"activity",u->activity);
    add_int(out,"sound_activity",u->sound_activity);
    add_text(out,"message_sound",u->message_sound);
    return out;
}

static Json *workspace_update(const Context *c, Id channel)
{
    WorkspaceUpdate u={.channel=channel};
    if (!workspace_stamp(c,u.workspace)) return NULL;
    workspace_personal(c,&u);
    if (u.available) {
        u.revision=number(c->db,"SELECT revision FROM channels WHERE id=?","i",channel);
        sqlite3_stmt *active=sql(c->db,"SELECT id FROM rooms WHERE channel_id=? AND ended IS NULL AND ready=1","i",channel);
        if (active && sqlite3_step(active)==SQLITE_ROW) snprintf(u.room,sizeof(u.room),"%s",col(active,0));
        sqlite3_finalize(active);
    }
    workspace_cursor(&u);
    return workspace_json(&u);
}

bare_response *workspace_changes(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,false)) return problem(r,403,"Workspace access is required.");
    Json *out=workspace_update(&c,integer(query(r,"channel")));
    context_close(&c);
    if (!out) return problem(r,503,"Workspace changes are temporarily unavailable.");
    if (strcmp(str(out,"cursor"),query(r,"known"))) return reply(r,out,200);
    json_object_put(out);
    return bare_reply(r,204,"text/plain",BARE_STR(""));
}

#ifdef APP_HTML
Json *view_channel(const Context *c)
{
    Json *rows = channel_rows(c, c->channel - 1, c->channel, 1);
    Json *channel = json_object_get(view_row(rows, 0));
    json_object_put(rows);
    return channel;
}
#endif

bare_response *state_view(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false))
        return problem(r, 403, "Workspace access is required.");
    Id a = c.actor->id, w = c.workspace;
    Id requested = integer(query(r,"conversation")), scope=0;
    if (w && requested) {
        Json *out = channel_access(c.db,requested,a,&scope,NULL) && scope==w
            ? channel_rows(&c,requested-1,requested,1) : NULL;
        context_close(&c);
        return out ? reply(r,out,200) : problem(r,404,"Conversation unavailable.");
    }
    Json *out = json_object_new_object();
    bool fragment = false;
#ifdef APP_HTML
    fragment = fragment_requested(r);
#endif
    bool page_only = w && !fragment && !strcmp(query(r, "channels"), "1");
    if (!fragment && !strcmp(query(r,"activity_counts"),"1")) {
        add_int(out,"activity_unread",activity_counts(&c,out,true));
        context_close(&c);
        return reply(r,out,200);
    }
    if (!page_only) {
        add(out, "me", account_profile(c.db,a,preference_workspace(&c)));
        if (!fragment) add_int(out,"activity_unread",activity_counts(&c,out,true));
        add_int(out,"profile_version",profile_version(&c));
        add_int(out, "demo", c.actor->demo);
        const app_state *app=bare_request_app_context(r);
        add_int(out,"dedicated_workspace",app->dedicated_workspace);
        add(out,"calls",json_object_new_boolean(app->call_control!=NULL));
        add_int(out, "upload_max", (Id)upload_limit(bare_request_app_context(r)));
        add(out, "workspaces",
            rows(c.db,
                 "SELECT w.id,w.org_id,w.name,w.color,w.url_key,m.role,w.icon_version FROM workspaces w "
                 "JOIN members m ON m.workspace_id=w.id WHERE m.user_id=? ORDER BY w.id",
                 "i", a));
    }
    if (w) {
        add_text(out, "role", c.role);
        char stamp[17];
        if (!page_only && !fragment) {
            if (workspace_stamp(&c,stamp)) add_text(out,"sync_stamp",stamp);
            add_int(out,"message_edit_minutes",number(c.db,"SELECT message_edit_minutes FROM workspaces WHERE id=?","i",w));
            const app_state *app=bare_request_app_context(r);
            if (app->call_control) add(out,"incoming_calls",meeting_invitations(&c));
        }
        Id after = fragment ? 0 : integer(query(r, "after"));
        Json *channels = channel_rows(&c, after, 0, 251);
#ifdef APP_HTML
        if (fragment) {
            Id loaded = (Id)view_count(channels);
            while (loaded == 251) {
                after = val(view_row(channels, view_count(channels) - 1), "id");
                Json *next = channel_rows(&c, after, 0, 251);
                loaded = (Id)view_count(next);
                for (size_t i = 0; i < view_count(next); ++i)
                    json_object_array_add(channels, json_object_get(view_row(next, i)));
                json_object_put(next);
            }
        }
#endif
        Id next = 0;
        if (!fragment && json_object_array_length(channels) > 250) {
            next = val(json_object_array_get_idx(channels, 249), "id");
            json_object_array_del_idx(channels, 250, 1);
        }
        add(out, "channels", channels);
        add_int(out, "next_channel", next);
        if (page_only) {
            context_close(&c);
            return reply(r, out, 200);
        }
        Id scheduled=integer(query(r,"scheduled_for"));
        if (scheduled)
            add(out,"schedule_version",rows(c.db,"SELECT id,generation,state FROM scheduled_messages "
                "WHERE channel_id=? AND user_id=? AND state<>'sent' AND "
                "EXISTS(SELECT 1 FROM channels WHERE id=channel_id AND workspace_id=?) ORDER BY due,id LIMIT 200",
                "iii",scheduled,a,w));
        add(out, "sections",
            rows(c.db, "SELECT id,name,sort,unread_first FROM sections WHERE workspace_id=? AND user_id=? ORDER BY position,id",
                 "ii", w, a));
        add(out, "sidebar_orders", rows(c.db, "SELECT section,sort,unread_first FROM sidebar_orders "
            "WHERE workspace_id=? AND user_id=? ORDER BY section", "ii", w, a));
        add(out, "placements",
            rows(c.db,
                 "SELECT sc.section_id,sc.channel_id FROM section_channels sc JOIN sections s ON "
                 "s.id=sc.section_id "
                 "WHERE s.workspace_id=? AND s.user_id=?",
                 "ii", w, a));
        add(out, "groups",
            rows(c.db,
                 "SELECT g.id,g.name,(SELECT count(*) FROM group_members m WHERE m.group_id=g.id) members FROM "
                 "user_groups g "
                 "WHERE g.workspace_id=? AND ?<>'guest' ORDER BY g.name",
                 "is", w, c.role));
        /* A background browser refresh does not count as a visit. */
        if (!fragment && strcmp(query(r,"presence"),"0") &&
            number(c.db, "SELECT 1 FROM members WHERE workspace_id=? AND user_id=? AND seen<unixepoch()-60",
                                "ii", w, a) && context_write(&c)) {
            run_sql(c.db,
                    "UPDATE members SET seen=unixepoch() WHERE workspace_id=? AND user_id=? AND seen<unixepoch()-60",
                    "ii", w, a);
            context_commit(&c);
        }
    }
#ifdef APP_HTML
    if (fragment) {
        context_close(&c);
        return view_sidebar(&c, out);
    }
#endif
    context_close(&c);
    return reply(r, out, 200);
}

static bool membership_notice(Json *message)
{
    const char *event = str(message,"system_event");
    return !strcmp(event,"member_joined") || !strcmp(event,"member_added");
}

#define UNEDITABLE_NOTICE_EVENTS "('channel_renamed','channel_description_changed','member_joined','member_added')"

static const char *const projection =
    "SELECT "
    "m.id,m.body,m.source_body IS NULL AS legacy_body,m.created,m.edited,m.user_id,m.thread_id,m.quote_id,m.system_event,m.deleted_at,m.thread_locked,"
    "CASE WHEN w.message_edit_minutes>0 AND m.system_event NOT IN " UNEDITABLE_NOTICE_EVENTS " "
    "THEN m.created+60*w.message_edit_minutes ELSE 0 END edit_deadline,"
    "CASE WHEN m.deleted_at IS NOT NULL THEN coalesce(" CHAT_SCOPED_NAME("du","dp","?1") ",'A former teammate') END deleter,"
    "scope.revision reaction_revision,"
    "CASE WHEN m.user_id=?2 THEN m.nonce END nonce,coalesce(m.original_author,"
    CHAT_SCOPED_NAME("u","up","?1") ",'Former teammate') name,"
    "coalesce(up.initials,u.initials,'?') initials,coalesce(u.color,'lavender') color,u.id avatar_user,coalesce(up.avatar_version,u.avatar_version) avatar_version,up.workspace_id profile_ws,"
    "coalesce((SELECT a.status_emoji FROM active_call_status a WHERE a.workspace_id=scope.workspace_id AND a.user_id=u.id),"
    "up.status_emoji,u.status_emoji) status_emoji,"
    "coalesce((SELECT a.status_text FROM active_call_status a WHERE a.workspace_id=scope.workspace_id AND a.user_id=u.id),"
    "up.status_text,u.status_text) status_text,"
    "CASE WHEN EXISTS(SELECT 1 FROM active_call_status a WHERE a.workspace_id=scope.workspace_id AND a.user_id=u.id)"
    " THEN NULL WHEN up.status_text IS NULL THEN u.status_until ELSE up.status_until END status_until,"
    "EXISTS(SELECT 1 FROM bots WHERE user_id=u.id) bot,m.slack_ts IS NOT NULL imported,"
    "EXISTS(SELECT 1 FROM members wm WHERE wm.user_id=u.id AND wm.workspace_id=scope.workspace_id) workspace_member,"
    "(SELECT id FROM activity WHERE user_id=?2 AND message_id=m.id AND read_at IS NULL) unread_activity,"
    "coalesce((SELECT enabled FROM thread_followers WHERE message_id=m.id AND user_id=?2),m.user_id=?2) followed,"
    "CASE WHEN q.channel_id<>m.channel_id THEN '' WHEN q.deleted_at IS NOT NULL THEN 'Message deleted' "
    "ELSE substr(q.body,1,512) END quote_body,"
    "CASE WHEN q.channel_id=m.channel_id THEN coalesce(q.original_author," CHAT_SCOPED_NAME("qu","qp","?1") ",'Former teammate') ELSE '' "
    "END quote_name,"
    "m.reply_count replies,"
    "EXISTS(SELECT 1 FROM saved s WHERE s.message_id=m.id AND s.user_id=?2) saved,"
    "EXISTS(SELECT 1 FROM pinned_messages p WHERE p.message_id=m.id) pinned,"
    "scope.archived IS NULL pinnable,scope.kind='dm' direct,"
    "cr.id call_room,cr.ready call_ready,cr.ended call_ended,cr.created call_created,cr.mode call_mode,"
    "(SELECT count(DISTINCT user_id) FROM participants WHERE room_id=cr.id) call_people "
    "FROM messages m JOIN channels scope ON scope.id=m.channel_id JOIN workspaces w ON w.id=scope.workspace_id "
    "LEFT JOIN users u ON u.id=m.user_id "
    "LEFT JOIN workspace_profiles up ON up.workspace_id=scope.workspace_id AND up.user_id=m.user_id "
    "LEFT JOIN users du ON du.id=m.deleted_by "
    "LEFT JOIN workspace_profiles dp ON dp.workspace_id=scope.workspace_id AND dp.user_id=m.deleted_by "
    "LEFT JOIN messages q ON q.id=m.quote_id "
    "LEFT JOIN users qu ON qu.id=q.user_id "
    "LEFT JOIN workspace_profiles qp ON qp.workspace_id=scope.workspace_id AND qp.user_id=q.user_id "
    "LEFT JOIN rooms cr ON cr.message_id=m.id ";

static void reaction_button(Buffer *b, const char *emoji, const char *css, bool mine, Id total, bool allowed)
{
    bare_html_format(b, "<button type=\"button\" class=\"%s%s\" data-action=\"reaction\" aria-pressed=\"%s\" data-emoji=\"%s\"",
                     css, mine?" mine":"", mine?"true":"false", emoji);
    bare_html_attr(b, "aria-disabled", allowed ? NULL : "true");
    bare_html_format(b, "><span>%s</span>", emoji);
    if (total) bare_html_format(b,"<span class=\"reaction-count\">%lld</span>",total);
    bare_html_format(b,"</button>");
}

static void message_reactions(Buffer *b, Json *react, bool joined)
{
    if (json_object_array_length(react)) {
        bare_html_format(b, "<div class=\"reactions\">");
        for (size_t i = 0; i < json_object_array_length(react); i++) {
            Json *rx = json_object_array_get_idx(react, i);
            reaction_button(b,str(rx,"emoji"),"reaction",flag(rx,"mine"),val(rx,"total"),joined);
        }
        bare_html_format(b, "</div>");
    }
}

static void reaction_scope(Buffer *b, const Context *c, Json *message)
{
    bare_html_format(b," data-reaction-scope=\"/w/%lld/c/%lld\" data-reaction-revision=\"%lld\"",
        c->workspace,c->channel,val(message,"reaction_revision"));
}

static void quick_reactions(Buffer *b, Json *prefs, Json *react)
{
    const char *keys[] = {"reaction_1", "reaction_2", "reaction_3"};
    const char *defaults[] = {"👍", "✅", "👀"};
    bare_html_format(b,"<div class=\"quick-reactions\" role=\"group\" aria-label=\"Quick reactions\">");
    for (size_t i = 0; i < 3; i++) {
        const char *emoji = str(prefs,keys[i]);
        if (!*emoji) emoji = defaults[i];
        bool mine = false;
        for (size_t j = 0; j < json_object_array_length(react); j++) {
            Json *rx = json_object_array_get_idx(react,j);
            if (!strcmp(emoji,str(rx,"emoji"))) mine = flag(rx,"mine");
        }
        reaction_button(b,emoji,"icon-button quick-reaction",mine,0,true);
    }
    bare_html_format(b,"</div>");
}

static void message_actions(Buffer *b, Json *m, const Context *c, Json *prefs, bool joined, bool manage, bool call_summary,
                            Json *react)
{
    bool deleted=val(m,"deleted_at")>0;
    bool quick = !deleted && joined && (!item(prefs,"quick_reactions") || flag(prefs,"quick_reactions"));
    bool root = !val(m,"thread_id");
    bool locked=flag(m,"thread_locked"), can_post=flag(prefs,"can_post");
    bool moderate=root && admin(c) && flag(m,"pinnable");
    if (deleted && (!root || (!locked && !val(m,"replies")))) return;
    bare_html_format(b,"<div class=\"message-actions\" role=\"group\" aria-label=\"Message actions\">");
    if (quick) quick_reactions(b,prefs,react);
    if (root) {
        const char *label=locked || !can_post ? "View thread" : "Reply in thread";
        bare_html_format(b,"<button type=\"button\" class=\"icon-button message-reply-action\" data-action=\"thread\" title=\"%s\">",label);
        icon(b,"chat");
        bare_html_format(b,"<span class=\"reply-action-label\">%s</span></button>",label);
    }
    bare_html_format(b,"<button type=\"button\" class=\"icon-button message-more\" data-action=\"more\" "
        "title=\"More message actions\" aria-label=\"More message actions\" aria-expanded=\"false\">");
    icon(b,"ellipsis");
    bare_html_format(b,"</button></div><div class=\"message-menu\" popover=\"manual\" role=\"group\" aria-label=\"More message actions\">");
    static const char *const actions[][3] = {
        {"react", "smile", "Add reaction"},   {"quote", "quote", "Quote message"},
        {"save", "bookmark", "Save message"}, {"edit", "edit", "Edit message"}};
    Id author = val(m, "user_id");
    Id deadline=val(m,"edit_deadline");
    for (size_t i = 0; !deleted && i < sizeof(actions) / sizeof(*actions); i++) {
        if ((!joined && i != 2) || (i >= 3 && call_summary) ||
            ((i == 1 || i == 3) && !can_post) ||
            (i == 3 && (author != c->actor->id || deadline<=time(NULL))))
            continue;
        bool saved = i == 2 && val(m, "saved");
        bare_html_format(b, "<button type=\"button\" class=\"%s\" data-action=\"%s\"",
            saved ? "marked" : "", actions[i][0]);
        if (i==3) bare_html_format(b," data-edit-deadline=\"%lld\"",deadline);
        bare_html_format(b,">");
        icon(b, actions[i][1]);
        bare_html_format(b, "<span>%s</span></button>", saved ? "Remove from saved" : actions[i][2]);
    }
    if (!deleted && joined && flag(m,"pinnable")) {
        bool pinned = flag(m,"pinned");
        const char *label = flag(m,"direct") ? (pinned ? "Unpin from conversation" : "Pin to conversation") :
            (pinned ? "Unpin from channel" : "Pin to channel");
        bare_html_format(b,"<button type=\"button\" class=\"%s\" data-action=\"%s\">",
            pinned ? "marked" : "", pinned ? "unpin" : "pin");
        icon(b,"pin");
        bare_html_format(b,"<span>%s</span></button>",label);
    }
    if (joined && !val(m,"thread_id")) {
        bool following=flag(m,"followed");
        const char *label=following?"Unfollow thread":"Follow thread";
        bare_html_format(b,"<button type=\"button\" class=\"%s\" data-action=\"%s\">",
            following ? "marked" : "", following ? "unfollow" : "follow");
        icon(b,"bell");
        bare_html_format(b,"<span>%s</span></button>",label);
    }
    if (moderate) {
        bare_html_format(b,"<button type=\"button\" data-action=\"%s\">",locked ? "unlock" : "lock");
        icon(b,"lock");
        bare_html_format(b,"<span>%s</span></button>",locked ? "Unlock thread" : "Lock thread");
    }
    if (!deleted && joined && !call_summary && (author == c->actor->id || manage)) {
        bare_html_format(b,"<button type=\"button\" class=\"message-delete\" data-action=\"delete\">");
        icon(b,"trash");
        bare_html_format(b,"<span>Delete message</span></button>");
    }
    bare_html_format(b,"</div>");
}

static void call_card(Buffer *b, Json *message, const Context *c, Json *prefs, bool joined, bool manage)
{
    const app_state *app=bare_request_app_context(c->req);
    const char *room=str(message,"call_room");
    bool active=*room && flag(message,"call_ready") && !val(message,"call_ended") && flag(message,"pinnable");
    Id id=val(message,"id"), replies=val(message,"replies");
    bool voice=!strcmp(str(message,"call_mode"),"voice") || !strcmp(str(message,"body"),"Voice call started");
    bare_html_format(b, "<article class=\"message system-message call-history\" id=\"message-%lld\" data-message=\"%lld\" data-call-room=\"%s\" data-author=\"%s\"", id, id, room, str(message,"name"));
    reaction_scope(b,c,message);
    bare_html_format(b,"><span class=\"system-message-icon\" aria-hidden=\"true\">");
    icon(b,voice ? "mic" : "video");
    bare_html_format(b,"</span><div class=\"message-content\"><div class=\"message-byline\"><b data-call-status>%s call %s</b>"
          "<time data-time=\"%lld\"></time>",
          voice ? "Voice" : "Video",active ? "started" : "ended",val(message,"created"));
    if (flag(message,"pinned"))
        bare_html_format(b,"<small class=\"pinned-label\"><i class=\"icon i-pin\" aria-hidden=\"true\"></i> Pinned</small>");
    bare_html_format(b,"</div><div class=\"message-body call-history-meta\">");
    if (active) {
        bare_html_format(b, "Started by %s", str(message,"name"));
    } else {
        Id seconds=val(message,"call_ended")-val(message,"call_created");
        Id people=val(message,"call_people");
        if (seconds<60) bare_html_format(b,"Less than a minute");
        else if (seconds>=3600) bare_html_format(b,"%lld hr %lld min",seconds/3600,seconds%3600/60);
        else bare_html_format(b,"%lld min",seconds/60);
        bare_html_format(b," <span aria-hidden=\"true\">·</span> %lld %s",people,people==1 ? "participant" : "participants");
    }
    bare_html_format(b,"</div><div class=\"call-history-actions\">");
    if (replies || active) {
        bare_html_format(b,"<button type=\"button\" class=\"replies\" data-do=\"open-call-thread\" data-thread=\"%lld\">",id);
        icon(b,"chat");
        if (replies) bare_html_format(b,"<span>%lld %s</span>",replies,replies==1 ? "reply" : "replies");
        else bare_html_format(b,"<span>Call chat</span>");
        bare_html_format(b,"</button>");
    }
    if (active && joined && app->call_control) {
        bare_html_format(b,"<button type=\"button\" class=\"replies call-history-join\" data-do=\"join-history-call\" data-room=\"%s\">",room);
        icon(b,"video");
        bare_html_format(b,"<span>Join call</span></button>");
    }
    bare_html_format(b,"</div>");
    Json *react = item(message,"reactions");
    message_reactions(b,react,joined);
    bare_html_format(b,"</div>");
    message_actions(b,message,c,prefs,joined,manage,true,react);
    bare_html_format(b,"</article>");
}

static void reply_count(Buffer *b, Id replies)
{
    if (!replies) return;
    bare_html_format(b,"<button class=\"replies\" data-action=\"thread\" type=\"button\">");
    icon(b,"chat");
    bare_html_format(b,"<span>%lld %s</span></button>",replies,replies==1 ? "reply" : "replies");
}

/* m carries its page-wide "reactions", "files" and "links" rows (see page_rows). */
static void message_card(Buffer *b, sqlite3 *db, Json *m, const Context *c, Json *prefs, bool joined, bool manage)
{
    Id id=val(m,"id");
    if (val(m,"deleted_at")) {
        bare_html_format(b,"<article class=\"message group system-message\" id=\"message-%lld\" data-message=\"%lld\" data-message-deleted>"
              "<span class=\"system-message-icon\" aria-hidden=\"true\">",id,id);
        icon(b,"trash");
        bare_html_format(b, "</span><div class=\"message-content\"><div class=\"message-byline\"><b>Message deleted</b>"
                            "<time data-time=\"%lld\"></time></div><div class=\"message-body\">%s deleted this message.</div>", val(m,"created"), str(m,"deleter"));
        reply_count(b,val(m,"replies"));
        bare_html_format(b,"</div>");
        message_actions(b,m,c,prefs,joined,manage,false,NULL);
        bare_html_format(b,"</article>");
        return;
    }
    if (!strcmp(str(m,"system_event"),"call_started")) {
        call_card(b,m,c,prefs,joined,manage);
        return;
    }
    const char *who = str(m, "name"), *body = str(m, "body");
    Buffer resolved = {0};
    if (flag(m,"legacy_body") && resolve_mentions(db,c->workspace,val(m,"user_id"),body,&resolved) && resolved.data)
        body=resolved.data;
    bool conversion = !strcmp(str(m,"system_event"),"dm_converted");
    bool recording = !strcmp(str(m,"system_event"),"call_recording");
    bool channel_notice = !strcmp(str(m,"system_event"),"channel_renamed") ||
                          !strcmp(str(m,"system_event"),"channel_description_changed");
    bool membership = membership_notice(m);
    bool system = conversion || recording || channel_notice || membership;
    bare_html_format(b, "<article class=\"message group%s\" id=\"message-%lld\" data-message=\"%lld\" data-author=\"%s"
                        "\" data-mine=\"%d\"", system?" system-message":"", id, id, who, val(m, "user_id") == c->actor->id);
    reaction_scope(b,c,m);
    if (*str(m,"nonce")) {
        bare_html_format(b, " data-message-nonce=\"%s\"", str(m,"nonce"));
    }
    bare_html_format(b,">");
    Id author = val(m, "user_id");
    bool contact = !system && author && flag(m,"workspace_member");
    if (contact) {
        bare_html_format(b, "<button type=\"button\" class=\"author-avatar\" data-do=\"mention-profile\" aria-haspopup=\"dialog\" data-user=\"%lld\" aria-label=\"View profile for %s\">", author, who);
    }
    if (system) {
        bare_html_format(b,"<span class=\"system-message-icon\" aria-hidden=\"true\">");
        icon(b,conversion ? "lock" : membership ? "user-plus" : "circle-dot");
        bare_html_format(b,"</span>");
    } else {
#ifdef APP_HTML
        view_avatar(b,m,NULL);
#else
        avatar(b, str(m, "initials"), str(m, "color"), who);
#endif
    }
    if (contact)
        bare_html_format(b, "</button>");
    bare_html_format(b, "<div class=\"message-content\"><div class=\"message-byline\">");
    if (contact)
        bare_html_format(b, "<button type=\"button\" class=\"author-name\" data-do=\"mention-profile\" aria-haspopup=\"dialog\" data-user=\"%lld\">", author);
    else
        bare_html_format(b, "<b>");
    bare_html_text(b, conversion ? "Converted to a private channel" : recording ? "Call recording" : who);
    bare_html_format(b, contact ? "</button><time data-time=\"%lld\"></time>" : "</b><time data-time=\"%lld\"></time>", val(m, "created"));
    if (flag(m,"bot")) bare_html_format(b, "<small class=\"author-bot\">Bot</small>");
    if (flag(m,"imported")) bare_html_format(b, "<small class=\"author-bot\" title=\"Imported from a Slack archive\">Imported</small>");
    if (val(m, "edited"))
        bare_html_format(b, "<small>(edited)</small>");
    if (flag(m,"pinned"))
        bare_html_format(b,"<small class=\"pinned-label\"><i class=\"icon i-pin\" aria-hidden=\"true\"></i> Pinned</small>");
    bare_html_format(b, "</div>");
    if (*str(m, "quote_name")) {
        bare_html_format(b, "<blockquote><b>%s</b><span>", str(m, "quote_name"));
        mention_text_preview(m,"quote_body",c,flag(prefs,"show_display"));
        bare_html_format(b, "%s</span></blockquote>", str(m, "quote_body"));
    }
    bare_html_format(b, "<div class=\"message-body\" data-source=\"%s\">", body);
    if (channel_notice || membership) {
        bare_html_text(b,body);
    } else if (recording) {
        bare_html_format(b, "Saved by %s", who);
    } else message_markup(b,conversion ? "New members can see the conversation’s history." : body,c,flag(prefs,"show_display"));
    clear(&resolved);
    bare_html_format(b, "</div>");
    render_link_cards(b,item(m,"links"));
    Json *files = item(m,"files");
    for (size_t i = 0; i < json_object_array_length(files); i++) {
        Json *file = json_object_array_get_idx(files, i);
        const char *f = str(file, "public_id");
        const char *mime = str(file, "mime");
        if (!strncmp(mime, "audio/", 6) || !strncmp(mime, "video/", 6)) {
            const char *tag = !strncmp(mime, "audio/", 6) ? "audio" : "video";
            bare_html_format(b, "<%s class=\"message-media\" controls preload=\"metadata\" src=\"/files/%s\"></%s>", tag,
                f, tag);
        }
        Id thread=val(m,"thread_id");
        if (!thread) thread=id;
        if (!strncmp(mime, "image/", 6)) {
            bare_html_format(b, "<button type=\"button\" class=\"attachment-image\">"
                                "<img class=\"message-image\" src=\"/files/%s\" loading=\"lazy\" alt=\"Preview %s\"", f, str(file,"name"));
            Id width=val(file,"image_width"), height=val(file,"image_height");
            if (width && height) bare_html_format(b," width=\"%lld\" height=\"%lld\"",width,height);
            bare_html_format(b, "></button>");
        }
        bare_html_format(b, "<div class=\"file-card\"><a class=\"attachment-open\" href=\"/files/%s\" data-do=\"open-attachment\" "
                            "data-chat=\"%lld\" data-workspace=\"%lld\" data-thread=\"%lld\" data-mime=\"%s\" data-name=\"%s"
                            "\"><span class=\"file-icon\">", f, c->channel, c->workspace, thread, mime, str(file,"name"));
        icon(b, "file");
        bare_html_format(b, "</span><span><strong>%s</strong><small>", str(file, "name"));
        Id amount = val(file, "size");
        if (amount < 1024)
            bare_html_format(b, "%lld B", amount);
        else if (amount < 1024 * 1024)
            bare_html_format(b, "%.1f KB", (double)amount / 1024);
        else
            bare_html_format(b, "%.1f MB", (double)amount / (1024 * 1024));
        bare_html_format(b,"</small></span></a><a class=\"icon-button attachment-download\" href=\"/files/%s?download=1\" "
              "download aria-label=\"Download attachment\">",f);
        icon(b,"download");
        bare_html_format(b,"</a></div>");
    }
    Json *react = item(m,"reactions");
    message_reactions(b,react,joined);
    reply_count(b,val(m,"replies"));
    bare_html_format(b, "</div>");
    message_actions(b,m,c,prefs,joined,manage,false,react);
    bare_html_format(b, "</article>");
}

static Json *timeline_rows(const Context *c, Id thread, Id display, Id created, Id id,
                           bool ascending, int limit)
{
    Buffer statement={0};
    buf(&statement,"%s WHERE m.channel_id=? AND ",projection);
    buf(&statement,thread ? "(m.thread_id=? OR m.id=?) " : "m.thread_id IS NULL ");
    buf(&statement,"AND (m.created,m.id)%s(?,?) ORDER BY m.created %s,m.id %s LIMIT %d",
        ascending ? ">" : "<",ascending ? "ASC" : "DESC",ascending ? "ASC" : "DESC",limit);
    Json *result=thread ? rows(c->db,statement.data,"iiiiiii",display,c->actor->id,c->channel,thread,thread,created,id)
                        : rows(c->db,statement.data,"iiiii",display,c->actor->id,c->channel,created,id);
    clear(&statement);
    return result;
}

/* Hand each message on the page its rows of one page-wide query under key, in query order. */
static void page_rows(Json *pages[2], const char *key, Json *found)
{
    for (size_t side=0;side<2;side++)
        for (size_t i=0;pages[side] && i<json_object_array_length(pages[side]);i++) {
            Json *m=json_object_array_get_idx(pages[side],i), *list=json_object_new_array();
            /* ponytail: messages x rows scan; a page holds at most 82 messages. */
            for (size_t j=0;j<json_object_array_length(found);j++) {
                Json *row=json_object_array_get_idx(found,j);
                if (val(row,"message_id")==val(m,"id")) json_object_array_add(list,json_object_get(row));
            }
            add(m,key,list);
        }
    json_object_put(found);
}

static void timeline_cursor(Buffer *b, Json *message, bool newer)
{
    const char *direction=newer ? "after" : "before";
    bare_html_format(b,"<button class=\"older timeline-edge\" type=\"button\" data-%s=\"%lld\" data-%s-time=\"%lld\">Load %s messages</button>",
        direction,val(message,"id"),direction,val(message,"created"),newer ? "newer" : "earlier");
}

static bare_response *timeline_html(Context *context, Json *pages[2], Json *prefs, bool joined, bool manage,
                                    bool anchored, Id latest, Id revision, Id around, Id first_unread,
                                    Id thread, Id before, Id after)
{
    Buffer b={0}, cards[2][40]={0};
    size_t count[2]={0}, payload=0, cap=anchored ? 20 : 40;
    bool more[2]={false};
    for (size_t side=0;side<2;side++) {
        if (!pages[side]) continue;
        size_t total=json_object_array_length(pages[side]);
        for (; count[side]<total && count[side]<cap; count[side]++) {
            Buffer *card=&cards[side][count[side]];
            message_card(card,context->db,json_object_array_get_idx(pages[side],count[side]),context,prefs,joined,manage);
            if (card->failed || payload+card->len>(anchored ? 350000u*(side+1) : 740000u))
                break;
            payload+=card->len;
        }
        more[side]=total>count[side];
    }
    bare_html_format(&b,"<div class=\"message-page\" data-latest=\"%lld\" data-revision=\"%lld\" data-focus-message=\"%lld\" "
         "data-first-unread=\"%lld\" data-can-post=\"%d\" data-thread-locked=\"%d\">",
         latest,revision,anchored ? around : (Id)0,first_unread,flag(prefs,"can_post"),flag(prefs,"thread_locked"));
    if (more[0] && count[0]) timeline_cursor(&b,json_object_array_get_idx(pages[0],count[0]-1),false);
    if (!count[0] && !count[1] && !before && !after) {
        bare_html_format(&b,"<div class=\"empty-state empty-thread\"><span class=\"empty-state-icon\" aria-hidden=\"true\">");
        icon(&b,"chat");
        bare_html_format(&b,"</span><h3 class=\"empty-state-title\">%s</h3><p>%s</p></div>",thread ? "This message is unavailable" : "A new conversation",
            thread ? "It may have been deleted or expired." : "Be the first to say hello.");
    }
    for (size_t side=0;side<2;side++) {
        Id date=-1;
        for (size_t i=0;i<count[side];i++) {
            size_t index=side ? i : count[side]-i-1;
            Json *message=json_object_array_get_idx(pages[side],index);
            Id when=val(message,"created");
            if (!thread && when/86400!=date) {
                bare_html_format(&b,"<div class=\"date-rule\"><button type=\"button\" data-do=\"jump-date\" data-day=\"%lld\"></button></div>",when);
                date=when/86400;
            }
            html_raw(&b,cards[side][index].data); /* message_card output */
        }
        for (size_t i=0;i<40;i++) clear(&cards[side][i]);
        if (side && more[1] && count[1]) timeline_cursor(&b,json_object_array_get_idx(pages[1],count[1]-1),true);
    }
    bare_html_format(&b,"</div>");
    return html(context->req,&b,200);
}

/* A deleted row has a tombstone, even when its original attachments still exist. */
static Json *message_data(const Context *c, Json *m, bool display)
{
    if (val(m,"deleted_at")) {
        const char *const keys[]={"id","thread_id","created","deleted_at","deleter","replies","followed","thread_locked","pinnable"};
        Json *out=json_object_new_object();
        for (size_t i=0;i<sizeof(keys)/sizeof(*keys);i++)
            add(out,keys[i],json_object_get(item(m,keys[i])));
        return out;
    }
    Buffer resolved={0}, markup={0};
    if (flag(m,"legacy_body") && resolve_mentions(c->db,c->workspace,val(m,"user_id"),str(m,"body"),&resolved) && resolved.data)
        add_text(m,"body",resolved.data);
    clear(&resolved);
    if (membership_notice(m))
        bare_html_text(&markup,str(m,"body"));
    else
        message_markup(&markup,str(m,"body"),c,display);
    add_text(m,"body_html",markup.data);
    clear(&markup);
    if (*str(m,"quote_name")) mention_text_preview(m,"quote_body",c,display);
    return json_object_get(m);
}

static Json *timeline_data(const Context *c, Json *pages[2], Json *prefs, bool joined, bool manage,
                           bool anchored, Id latest, Id revision, Id focus, Id unread)
{
    const app_state *app=bare_request_app_context(c->req);
    Json *out=json_object_new_object(), *messages=json_object_new_array(), *quick=json_object_new_array();
    add_int(out,"workspace",c->workspace);
    add_int(out,"channel",c->channel);
    add_int(out,"me",c->actor->id);
    add_int(out,"joined",joined);
    add_int(out,"manage",manage);
    add_int(out,"admin",admin(c));
    add_int(out,"can_post",flag(prefs,"can_post"));
    add_int(out,"thread_locked",flag(prefs,"thread_locked"));
    add_int(out,"calls",app->call_control!=NULL);
    add_int(out,"latest",latest);
    add_int(out,"revision",revision);
    add_int(out,"focus",focus);
    add_int(out,"auto_read",!item(prefs,"mark_read") || flag(prefs,"mark_read"));
    add_int(out,"unread",unread);
    if (!item(prefs,"quick_reactions") || flag(prefs,"quick_reactions")) {
        const char *const keys[]={"reaction_1","reaction_2","reaction_3"}, *const defaults[]={"👍","✅","👀"};
        for (size_t i=0;i<3;i++) {
            const char *emoji=str(prefs,keys[i]);
            json_object_array_add(quick,json_object_new_string(*emoji ? emoji : defaults[i]));
        }
    }
    add(out,"quick_reactions",quick);
    add(out,"messages",messages);
    for (size_t side=0;side<2;side++) {
        if (!pages[side]) continue;
        size_t total=json_object_array_length(pages[side]), count=0, bytes=0;
        size_t cap=anchored ? 20 : 40;
        Json *selected[40];
        for (;count<total && count<cap;count++) {
            Json *row=message_data(c,json_object_array_get_idx(pages[side],count),flag(prefs,"show_display"));
            size_t size=0;
            json_object_to_json_string_length(row,JSON_C_TO_STRING_PLAIN,&size);
            if (count && bytes+size>(anchored ? 350000u : 740000u)) {
                json_object_put(row);
                break;
            }
            selected[count]=row;
            bytes+=size;
        }
        if (count && count<total) {
            Json *edge=json_object_new_object();
            add_int(edge,"id",val(selected[count-1],"id"));
            add_int(edge,"created",val(selected[count-1],"created"));
            add(out,side ? "after" : "before",edge);
        }
        for (size_t i=0;i<count;i++) json_object_array_add(messages,selected[side ? i : count-1-i]);
    }
    return out;
}

bare_response *timeline(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false) || !c.channel)
        return problem(r, 404, "Channel unavailable.");
    Id thread=integer(query(r,"thread")), before=integer(query(r,"before")), after=integer(query(r,"after")),
       around=integer(query(r,"around")), day=integer(query(r,"day"));
    const Id upper=9223372036854775807LL;
    bool joined=channel_joined(c.db,c.channel,c.actor->id);
    Id first_unread=0;
    if (joined && !thread && !before && !after && !around && !day && !strcmp(query(r,"unread"),"1")) {
        first_unread=number(c.db,"SELECT id FROM messages WHERE channel_id=? AND thread_id IS NULL "
            "AND id>coalesce((SELECT last_id FROM channel_reads WHERE channel_id=? AND user_id=?),0) "
            "AND user_id IS NOT ? ORDER BY id LIMIT 1","iiii",c.channel,c.channel,c.actor->id,c.actor->id);
        around=first_unread;
    }
    if (day && !thread) {
        around=number(c.db,"SELECT id FROM messages WHERE channel_id=? AND thread_id IS NULL AND created>=? "
                           "ORDER BY created,id LIMIT 1","ii",c.channel,day);
        if (!around)
            around=number(c.db,"SELECT id FROM messages WHERE channel_id=? AND thread_id IS NULL "
                               "ORDER BY created DESC,id DESC LIMIT 1","i",c.channel);
    }
    Id bound=before ? before : after ? after : around;
    Id created=bound ? number(c.db,"SELECT created FROM messages WHERE channel_id=? AND id=?","ii",c.channel,bound) : upper;
    if (!created) created=integer(query(r,after ? "after_at" : "before_at"));
    Json *prefs=account_profile(c.db,c.actor->id,c.workspace);
    add_int(prefs,"can_post",joined && !number(c.db,"SELECT archived FROM channels WHERE id=?","i",c.channel) &&
        channel_post_allowed(c.db,c.channel,c.actor->id));
    add_int(prefs,"thread_locked",thread_locked(c.db,c.channel,thread));
    Id display=flag(prefs,"show_display");
    bool anchored=around && !before && !after && created;
    Json *older=after ? NULL : timeline_rows(&c,thread,display,created,anchored ? around+1 : bound ? bound : upper,
                                              false,anchored ? 21 : 41);
    Json *newer=after || anchored ? timeline_rows(&c,thread,display,created,bound,true,anchored ? 21 : 41) : NULL;
    sqlite3_stmt *channel=sql(c.db,"SELECT last_message_id,revision FROM channels WHERE id=?","i",c.channel);
    bool found=channel && sqlite3_step(channel)==SQLITE_ROW;
    Id latest=found ? sqlite3_column_int64(channel,0) : 0, revision=found ? sqlite3_column_int64(channel,1) : 0;
    sqlite3_finalize(channel);
    Buffer ids={0};
    Json *pages[]={older,newer};
    bool auto_read=(!item(prefs,"mark_read") || flag(prefs,"mark_read")) && strcmp(query(r,"read"),"0");
    Id thread_seen=0;
    if (thread && auto_read && !before && !after && !day) {
        if (!bound) thread_seen=latest_thread_reply(&c,thread);
        else {
            Json *focused=older && json_object_array_length(older) ? json_object_array_get_idx(older,0) : NULL;
            if (val(focused,"id")==around && val(focused,"thread_id")==thread) thread_seen=around;
        }
    }
    buf(&ids,"[0");
    for (size_t side=0;side<2;side++)
        for (size_t i=0;pages[side] && i<json_object_array_length(pages[side]);i++)
            buf(&ids,",%lld",val(json_object_array_get_idx(pages[side],i),"id"));
    buf(&ids,"]");
    const char *page=ids.failed ? "[]" : ids.data;
    page_rows(pages,"reactions",rows(c.db,"SELECT message_id,emoji,count(*) total,max(user_id=?) mine FROM reactions "
        "WHERE message_id IN (SELECT value FROM json_each(?)) GROUP BY message_id,emoji ORDER BY message_id,count(*) DESC,emoji",
        "is",c.actor->id,page));
    page_rows(pages,"files",rows(c.db,"SELECT message_id,public_id,name,mime,size,image_width,image_height,image_color FROM files "
        "WHERE message_id IN (SELECT value FROM json_each(?)) ORDER BY id","s",page));
    page_rows(pages,"links",!item(prefs,"link_previews") || flag(prefs,"link_previews") ?
        rows(c.db,"SELECT ml.message_id,p.id,p.url,p.host,p.title,p.description,p.icon IS NOT NULL AS icon FROM message_links ml "
            "JOIN link_cards p ON p.id=ml.link_id WHERE ml.message_id IN (SELECT value FROM json_each(?)) "
            "AND (p.title<>'' OR p.description<>'') ORDER BY ml.rowid","s",page) : json_object_new_array());
    clear(&ids);
    bool manage=channel_manage(&c);
    c.mentions=json_object_new_object();
    bare_response *response;
    if (!strcmp(query(r,"data"),"1"))
        response=reply(r,timeline_data(&c,pages,prefs,joined,manage,anchored,latest,revision,
                                       anchored ? around : 0,first_unread),200);
    else
        response=timeline_html(&c,pages,prefs,joined,manage,anchored,latest,revision,around,first_unread,
                               thread,before,after);
    json_object_put(older);
    json_object_put(newer);
    json_object_put(prefs);
    json_object_put(c.mentions);
    if (thread_seen) mark_thread_seen(&c,thread,thread_seen);
    if (!thread && latest && (!bound || first_unread) && !day && auto_read &&
        number(c.db,"SELECT coalesce((SELECT last_id FROM channel_reads WHERE channel_id=? AND user_id=?),0)<?",
               "iii",c.channel,c.actor->id,latest) && context_write(&c)) {
        run_sql(c.db,"INSERT INTO channel_reads VALUES(?,?,?) ON CONFLICT(channel_id,user_id) DO UPDATE SET "
                     "last_id=max(last_id,excluded.last_id)","iii",c.channel,c.actor->id,latest);
        context_commit(&c);
    }
    context_close(&c);
    return response;
}

static bool belongs(Context *c, Id id)
{
    return id && number(c->db, "SELECT id FROM messages WHERE id=? AND channel_id=?", "ii", id, c->channel);
}

bool message_edit_open(const Context *c, Id id)
{
    return number(c->db,"SELECT 1 FROM messages m JOIN workspaces w ON w.id=?1 "
        "WHERE m.id=?2 AND m.channel_id=?3 AND m.deleted_at IS NULL AND w.message_edit_minutes>0 "
        "AND m.system_event NOT IN " UNEDITABLE_NOTICE_EVENTS " "
        "AND m.created+60*w.message_edit_minutes>unixepoch()","iii",c->workspace,id,c->channel)>0;
}

bool delete_message(const Context *c, Id id)
{
    bool changed=run_sql(c->db,"UPDATE messages SET deleted_at=unixepoch(),deleted_by=?,body='',source_body=NULL,"
        "api_text=NULL,api_blocks=NULL,api_attachments=NULL,edited=NULL,quote_id=NULL "
        "WHERE id=? AND channel_id=? AND deleted_at IS NULL","iii",c->actor->id,id,c->channel) &&
        sqlite3_changes(c->db)>0;
    if (changed) audit(c->db,c->workspace,c->actor->id,"message.deleted","");
    return changed;
}

bare_response *reaction_people(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,false))
        return problem(r,404,"Channel unavailable.");
    Id id=integer(query(r,"id")), after=integer(query(r,"after"));
    const char *emoji=query(r,"emoji");
    if (!c.channel || !belongs(&c,id) || !name_ok(emoji,64) || after<0) {
        context_close(&c);
        return problem(r,404,"Reaction unavailable.");
    }
    enum { page_size=100 };
    sqlite3_stmt *people=sql(c.db,
        "SELECT rx.user_id," CHAT_SCOPED_NAME("u","p","?1") " FROM reactions rx JOIN users u ON u.id=rx.user_id "
        "LEFT JOIN workspace_profiles p ON p.workspace_id=?2 AND p.user_id=u.id "
        "WHERE rx.message_id=?3 AND rx.emoji=?4 AND rx.user_id>?5 ORDER BY rx.user_id LIMIT ?6",
        "iiisii",(Id)prefers_display_names(&c),c.workspace,id,emoji,after,(Id)page_size+1);
    bool data=!strcmp(query(r,"data"),"1");
    Json *names=data ? json_object_new_array() : NULL;
    Buffer b={0};
    if (!data) bare_html_format(&b,"<ul class=\"reaction-people-list\">");
    int count=0, step=SQLITE_ERROR;
    while (people && (step=sqlite3_step(people))==SQLITE_ROW && count<page_size) {
        after=sqlite3_column_int64(people,0);
        if (data) json_object_array_add(names,json_object_new_string(col(people,1)));
        else bare_html_format(&b,"<li>%s</li>",col(people,1));
        count++;
    }
    sqlite3_finalize(people);
    context_close(&c);
    if (step!=SQLITE_DONE && step!=SQLITE_ROW) {
        clear(&b);
        json_object_put(names);
        return problem(r,500,"Reaction names unavailable.");
    }
    if (data) {
        Json *out=json_object_new_object();
        add(out,"people",names);
        add_int(out,"after",step==SQLITE_ROW ? after : 0);
        return reply(r,out,200);
    }
    if (!count && !after) bare_html_format(&b,"<li>No reactions yet.</li>");
    bare_html_format(&b,"</ul>");
    if (step==SQLITE_ROW)
        bare_html_format(&b,"<button type=\"button\" class=\"text-button\" data-reaction-after=\"%lld\">Show more</button>",after);
    return html(r,&b,200);
}

/* Mention resolution and link parsing only read, so message_write runs them before it takes the write lock. */
typedef struct {
    const char *mentions;
    char urls[3][2049];
    unsigned links;
} Draft;

static bool draft(Draft *d, const Context *c, const char *body, Buffer *mentions)
{
    d->links = strstr(body, "://") ? message_urls(body, d->urls) : 0;
    bool resolved = resolve_mentions(c->db, c->workspace, c->actor->id, body, mentions);
    d->mentions = mentions->data;
    return resolved;
}

static Id insert_draft(Context *c, const char *body, Draft *d, Id quote, Id thread, const char *nonce)
{
    if (number(c->db, "SELECT archived FROM channels WHERE id=?", "i", c->channel) ||
        (quote && !belongs(c, quote)) ||
        (thread &&
         (!belongs(c, thread) || number(c->db, "SELECT thread_id FROM messages WHERE id=?", "i", thread))))
        return 0;
    if (*nonce) {
        Id existing = number(c->db, "SELECT id FROM messages WHERE channel_id=? AND user_id=? AND nonce=?",
                             "iis", c->channel, c->actor->id, nonce);
        if (existing)
            return number(c->db,
                          "SELECT id FROM messages WHERE id=? AND coalesce(nullif(source_body,''),body)=? AND coalesce(quote_id,0)=? AND "
                          "coalesce(thread_id,0)=? AND deleted_at IS NULL",
                          "isii", existing, body, quote, thread);
    }
    if (!channel_post_allowed(c->db,c->channel,c->actor->id) || thread_locked(c->db,c->channel,thread))
        return 0;
    if (!run_sql(c->db,"INSERT INTO messages(channel_id,user_id,body,quote_id,thread_id,nonce,source_body) "
            "VALUES(?,?,?,nullif(?,0),nullif(?,0),nullif(?,''),?)",
            "iisiiss",c->channel,c->actor->id,d->mentions?d->mentions:body,quote,thread,nonce,d->mentions?body:""))
        return 0;
    Id id = sqlite3_last_insert_rowid(c->db);
    return (!d->links || store_message_links(c->db,id,d->urls,d->links)) &&
        message_delivery(context_tx(c),c->workspace,id) && activity_message(c->db,c->workspace,id,false) ? id : 0;
}

Id insert_message(Context *c, const char *body, Id quote, Id thread, const char *nonce)
{
    Draft d;
    Buffer mentions = {0};
    Id id = draft(&d, c, body, &mentions) ? insert_draft(c, body, &d, quote, thread, nonce) : 0;
    clear(&mentions);
    return id;
}

bare_response *message_write(bare_request *r)
{
    Context c;
    if (!context_open(&c, r, false) || !c.channel)
        return problem(r, 404, "Channel unavailable.");
    message_action_input payload;
    if (message_action_input_bind(r, &payload) != BARE_OK) {
        context_close(&c);
        return problem(r, 422, "Check the message fields and try again.");
    }
    const char *action = request_string(r, payload.action);
    const char *body = request_string(r, payload.body);
    Id id = payload.id, actor = c.actor->id;
    bool send = !strcmp(action, "send"), edit = !strcmp(action, "edit");
    bool lock_action=!strcmp(action,"lock") || !strcmp(action,"unlock");
    Draft d;
    Buffer mentions = {0};
    bool drafted = (send || edit) && strlen(body) <= 32000 && strspn(body, " \r\n\t") != strlen(body) &&
                   draft(&d, &c, body, &mentions);
    if (!context_write(&c)) {
        clear(&mentions);
        context_close(&c);
        return problem(r, 404, "Channel unavailable.");
    }
    if (!lock_action && strcmp(action,"save") && !channel_joined(c.db,c.channel,actor)) {
        clear(&mentions);
        context_close(&c);
        return problem(r,403,"Join this channel to participate.");
    }
    bool success = false;
    message_action_output result = {0};
    int error = 422;
    if ((send || edit || lock_action) && number(c.db, "SELECT archived FROM channels WHERE id=?", "i", c.channel)) {
        clear(&mentions);
        context_close(&c);
        return problem(r, 409, "This channel is archived.");
    }
    if (edit && !channel_post_allowed(c.db,c.channel,actor)) {
        clear(&mentions);
        context_close(&c);
        return problem(r,403,"You do not have permission to post in this channel.");
    }
    if (lock_action) {
        if (!admin(&c)) {
            context_close(&c);
            return problem(r,403,"Only workspace admins can lock or unlock threads.");
        }
        Id locked=!strcmp(action,"lock");
        if (number(c.db,"SELECT 1 FROM messages WHERE id=? AND channel_id=? AND thread_id IS NULL","ii",id,c.channel)) {
            success=run_sql(c.db,"UPDATE messages SET thread_locked=?1 WHERE id=?2 AND thread_locked<>?1","ii",locked,id);
            if (success && sqlite3_changes(c.db)) {
                char detail[96];
                snprintf(detail,sizeof(detail),"Channel %lld, message %lld",c.channel,id);
                audit(c.db,c.workspace,actor,locked ? "thread.locked" : "thread.unlocked",detail);
            }
        } else {
            error=404;
        }
    } else if (send) {
        const char *nonce = request_string(r, payload.nonce);
        if (drafted && strlen(nonce) <= 80) {
            id = insert_draft(&c, body, &d, payload.quote, payload.thread, nonce);
            success = id > 0;
        }
        if (!success) {
            bool allowed=channel_post_allowed(c.db,c.channel,actor);
            if (!allowed || thread_locked(c.db,c.channel,payload.thread)) {
                clear(&mentions);
                context_close(&c);
                return problem(r,allowed ? 409 : 403,allowed ? "This thread is locked." :
                    "You do not have permission to post in this channel.");
            }
        }
    } else if (belongs(&c, id)) {
        Id author = number(c.db, "SELECT user_id FROM messages WHERE id=?", "i", id);
        bool thread_action=!strcmp(action,"follow") || !strcmp(action,"unfollow");
        bool deleted=number(c.db,"SELECT deleted_at FROM messages WHERE id=?","i",id)>0;
        if (deleted && !thread_action) {
            clear(&mentions);
            context_close(&c);
            return problem(r,404,"This message has been deleted.");
        }
        bool call_history=number(c.db,"SELECT 1 FROM rooms WHERE message_id=?","i",id);
        if (edit && !call_history && author == actor && drafted) {
            if (!message_edit_open(&c,id)) {
                clear(&mentions);
                context_close(&c);
                return problem(r,409,"The workspace’s message edit window has closed.");
            }
            success = run_sql(c.db, "UPDATE messages SET body=?,source_body=?,edited=unixepoch() WHERE id=?",
                    "ssi",d.mentions?d.mentions:body,d.mentions?body:"",id) &&
                store_message_links(c.db,id,d.urls,d.links) && activity_message(c.db,c.workspace,id,true);
            if (success)
                audit(c.db, c.workspace, actor, "message.edited", "");
        } else if ((!strcmp(action,"pin") || !strcmp(action,"unpin")) &&
                   number(c.db,"SELECT 1 FROM channels WHERE id=? AND archived IS NULL","i",c.channel)) {
            success=!strcmp(action,"pin") ?
                run_sql(c.db,"INSERT OR IGNORE INTO pinned_messages(channel_id,message_id,user_id) VALUES(?,?,?)","iii",c.channel,id,actor) :
                run_sql(c.db,"DELETE FROM pinned_messages WHERE channel_id=? AND message_id=?","ii",c.channel,id);
        } else if (!strcmp(action, "delete") && !call_history && (author == actor || channel_manage(&c))) {
            success=delete_message(&c,id);
        } else if (!strcmp(action, "reaction")) {
            const char *emoji = request_string(r, payload.emoji);
            if (name_ok(emoji, 64)) {
                bool reacted =
                    number(c.db, "SELECT 1 FROM reactions WHERE message_id=? AND user_id=? AND emoji=?", "iis",
                           id, actor, emoji);
                bool desired=payload.has_reacted ? payload.reacted : !reacted;
                success = reacted==desired || run_sql(c.db,
                    desired ? "INSERT INTO reactions VALUES(?,?,?)" :
                              "DELETE FROM reactions WHERE message_id=? AND user_id=? AND emoji=?",
                    "iis",id,actor,emoji);
                if (success && reacted!=desired)
                    audit(c.db, c.workspace, actor, "message.reaction", "");
                result.has_reaction_count=result.has_reacted=result.has_revision=true;
                result.reacted=desired;
                result.reaction_count=number(c.db,"SELECT count(*) FROM reactions WHERE message_id=? AND emoji=?","is",id,emoji);
                result.revision=number(c.db,"SELECT revision FROM channels WHERE id=?","i",c.channel);
            }
        } else if (thread_action &&
                   !number(c.db,"SELECT thread_id FROM messages WHERE id=?","i",id)) {
            success=run_sql(c.db,"INSERT INTO thread_followers VALUES(?,?,?) ON CONFLICT(message_id,user_id) "
                "DO UPDATE SET enabled=excluded.enabled","iii",id,actor,(Id)!strcmp(action,"follow"));
        } else if (!strcmp(action, "save")) {
            bool exists = number(c.db, "SELECT 1 FROM saved WHERE message_id=? AND user_id=?", "ii", id, actor);
            success = run_sql(c.db,
                              exists ? "DELETE FROM saved WHERE message_id=? AND user_id=?"
                                     : "INSERT INTO saved VALUES(?,?)",
                              "ii", id, actor);
        } else
            error = 403;
    } else
        error = 404;
    success = success && context_commit(&c);
    clear(&mentions);
    context_close(&c);
    if (!success)
        return problem(r, error,
                       error == 403 ? "You cannot modify this message." : "Check the message and try again.");
    result.id=id;
    return bare_json(r, &message_action_output_spec, &result);
}

static const char *media_type(const char *input)
{
    static const char *const types[] = {"audio/webm", "audio/ogg",  "audio/mp4", "audio/mpeg",
                                        "audio/wav",  "video/webm", "video/mp4", "image/png",
                                        "image/jpeg", "image/webp", "image/gif", "image/avif",
                                        "image/heic", "image/heif", "application/pdf"};
    size_t len = strcspn(input, ";");
    for (size_t i = 0; i < sizeof(types) / sizeof(*types); i++)
        if (len == strlen(types[i]) && !strncasecmp(input, types[i], len))
            return types[i];
    return "application/octet-stream";
}

static const char *media_caption(bare_request *r, const bare_multipart *parts, bool *valid)
{
    const bare_part *part = bare_multipart_field(parts, "caption");
    if (!part)
        return "";
    size_t len = bare_part_size(part), read = 0;
    if (!len)
        return "";
    char *text = len <= 3500 ? bare_request_alloc(r, len + 1) : NULL;
    if (!text || bare_part_read(part, 0, text, len, &read) != BARE_OK || read != len || memchr(text, 0, len)) {
        *valid = false;
        return "";
    }
    text[len] = 0;
    return text;
}

bare_response *media_write(bare_request *r)
{
    if (!bare_upload_size(r))
        return problem(r, 422, "Choose a file within the server upload limit.");
    const char *header = request_string(r, bare_request_header(r, "Content-Type"));
    const char *name = query(r, "name"), *caption = query(r, "caption"), *nonce = query(r, "nonce"),
               *mime = media_type(header);
    const bare_part *part = NULL;
    bool valid = true;
    if (!strncasecmp(header, "multipart/form-data", 19)) {
        const bare_multipart *parts = NULL;
        if (bare_multipart_parse(r, 2, &parts) != BARE_OK || !(part = bare_multipart_field(parts, "file")))
            return problem(r, 422, "Choose a file to attach.");
        name = request_string(r, bare_part_filename(part));
        mime = media_type(request_string(r, bare_part_content_type(part)));
        caption = media_caption(r, parts, &valid);
    }
    if (!valid || !name_ok(name, 240) || strlen(caption) > 3500 || strlen(nonce) > 80)
        return problem(r, 422, "Check the filename and caption.");
    size_t length = part ? bare_part_size(part) : bare_upload_size(r);
    if (!length || length > upload_limit(bare_request_app_context(r)))
        return problem(r, 413, "This file exceeds the server upload limit.");
    Context c;
    if (!context_open(&c, r, false) || !c.channel)
        return problem(r, 404, "Channel unavailable.");
    if (!channel_joined(c.db,c.channel,c.actor->id)) {
        context_close(&c);
        return problem(r,403,"Join this channel to upload files.");
    }
    if (number(c.db, "SELECT archived FROM channels WHERE id=?", "i", c.channel)) {
        context_close(&c);
        return problem(r, 409, "This channel is archived.");
    }
    Id quote = integer(query(r, "quote")), thread = integer(query(r, "thread"));
    const app_state *app = bare_request_app_context(r);
    const char *room=query(r,"recording");
    bool recording=*room;
    const char *ticket=recording ? request_string(r,bare_request_header(r,"X-Recording-Ticket")) : "";
    if (recording && (!meeting_recordings_enabled(app) || quote || !*nonce ||
                      (strcmp(mime,"video/webm") && strcmp(mime,"video/mp4")))) {
        context_close(&c);
        return problem(r,403,"This call recording cannot be saved.");
    }
    const char *same_upload =
        "SELECT m.id FROM messages m JOIN files f ON f.message_id=m.id WHERE m.channel_id=? AND m.user_id=? "
        "AND m.nonce=? AND m.body=? AND coalesce(m.quote_id,0)=? AND coalesce(m.thread_id,0)=? "
        "AND f.name=? AND f.mime=? AND f.size=? AND (?10='' OR (m.system_event='call_recording' AND "
        "EXISTS (SELECT 1 FROM rooms rr WHERE rr.id=?10 AND rr.message_id=m.thread_id)))";
    Id id = *nonce ? number(c.db, same_upload, "iissiissis",
        c.channel, c.actor->id, nonce, caption, quote, thread, name, mime, (Id)length, room) : 0;
    bool allowed=channel_post_allowed(c.db,c.channel,c.actor->id);
    if (!id && (!allowed || thread_locked(c.db,c.channel,thread))) {
        context_close(&c);
        return problem(r,allowed ? 409 : 403,allowed ? "This thread is locked." : "You do not have permission to post in this channel.");
    }
    if (recording && !id && !meeting_recording_ticket(&c,room,thread,ticket)) {
        context_close(&c);
        return problem(r,409,"The recording reservation has expired or changed.");
    }
    char key[65];
    /* The cleanup entry commits before the upload, so an abandoned object is still collected. */
    bool staged = id || (context_write(&c) && storage_stage(c.db, app->storage, key) && context_commit(&c));
    context_close(&c);
    if (!staged)
        return problem(r, 503, "The upload could not be staged. Try again.");
    if (!id) {
        ImagePreview image=image_preview_probe(r,part,mime,length);
        if (!storage_publish(r, part, key))
            return problem(r, 503, "Attachment storage is unavailable. Try again.");
        if (!context_open(&c, r, true) || !c.channel)
            return problem(r, 404, "Channel unavailable.");
        if (channel_joined(c.db,c.channel,c.actor->id)) {
            if (!recording || meeting_recording_ticket(&c,room,thread,ticket))
                id = insert_message(&c, caption, quote, thread, nonce);
            else
                id = number(c.db, same_upload, "iissiissis",
                    c.channel, c.actor->id, nonce, caption, quote, thread, name, mime, (Id)length, room);
        }
        bool existing = id && number(c.db, "SELECT 1 FROM files WHERE message_id=?", "i", id);
        bool stored = id && (existing
            ? number(c.db, "SELECT 1 FROM files WHERE message_id=? AND name=? AND mime=? AND size=?",
                     "issi", id, name, mime, (Id)length) > 0
            : run_sql(c.db,
                "INSERT INTO files(message_id,user_id,name,mime,size,data,object_key,storage,image_width,image_height) "
                "VALUES(?,?,?,?,?,X'',?,?,?,?)", "iissisiii", id, c.actor->id, name, mime, (Id)length, key,
                (Id)app->storage,(Id)image.width,(Id)image.height)
              && run_sql(c.db, "DELETE FROM blob_gc WHERE object_key=?", "s", key));
        if (stored && !existing && image.sample_color)
            stored=image_preview_enqueue(&c,sqlite3_last_insert_rowid(c.db));
        if (stored && !existing && recording) {
            stored=meeting_recording_saved(&c,room,id,ticket);
            if (stored) audit(c.db,c.workspace,c.actor->id,"meeting.recording_saved",room);
        }
        stored = stored && context_commit(&c);
        if (!stored) {
            allowed=channel_post_allowed(c.db,c.channel,c.actor->id);
            bool locked=thread_locked(c.db,c.channel,thread);
            if (!allowed || locked) {
                context_close(&c);
                return problem(r,allowed ? 409 : 403,allowed ? "This thread is locked." :
                    "You do not have permission to post in this channel.");
            }
        }
        context_close(&c);
        if (!stored)
            return problem(r, 422, "Unable to attach this file.");
    }
    Json *out = json_object_new_object();
    add_int(out, "id", id);
    return reply(r, out, 201);
}

bare_response *media_read(bare_request *r)
{
    const char *id=param(r,"file");
    if (strlen(id)!=32 || strspn(id,"0123456789abcdef")!=32)
        return problem(r,404,"File unavailable.");
    Context c;
    if (!context_open(&c, r, false))
        return problem(r, 404, "File unavailable.");
    sqlite3_stmt *s = sql(c.db,
                          "SELECT f.name,f.mime,f.size,f.object_key,f.storage,f.id,m.channel_id FROM files f "
                          "JOIN messages m ON m.id=f.message_id WHERE f.public_id=?",
                          "s", id);
    if (!s || sqlite3_step(s) != SQLITE_ROW ||
        !channel_access(c.db, sqlite3_column_int64(s, 6), c.actor->id, NULL, NULL)) {
        sqlite3_finalize(s);
        context_close(&c);
        return problem(r, 404, "File unavailable.");
    }
    const char *mime = media_type(col(s, 1));
    const char *key = request_string(r, (bare_str){col(s, 3), strlen(col(s, 3))});
    Id backend = sqlite3_column_int64(s, 4);
    size_t size = (size_t)sqlite3_column_int64(s, 2);
    const char *filename = request_string(r, (bare_str){col(s, 0), strlen(col(s, 0))});
    int fd = backend ? -1 : storage_read(bare_request_app_context(r), r, "", 0, size, c.db, sqlite3_column_int64(s, 5));
    sqlite3_finalize(s);
    context_close(&c);
    bool download =
        *query(r,"download") || !strcmp(mime,"application/octet-stream") ||
        (!strcmp(mime,"application/pdf") && strcmp(query(r,"preview"),"1"));
    const app_state *app = bare_request_app_context(r);
    bare_response *out;
    if (backend == 2) {
        /* S3 objects never change under a key: it is their ETag, and a range fetches only its window. */
        char etag[80];
        snprintf(etag, sizeof(etag), "\"%s\"", key);
        out = bare_blob_reply(r, &app->s3, (bare_str){key, strlen(key)}, &(bare_blob_reply_options){
            .size = size, .content_type = mime, .attachment = download ? filename : NULL, .etag = etag});
    } else {
        if (backend)
            fd = storage_read(app, r, key, backend, size, NULL, 0);
        if (fd < 0)
            return problem(r, 503, "Attachment storage is unavailable. Try again.");
        out = bare_file_reply(r, fd, &(bare_file_options){.content_type = mime, .attachment = download ? filename : NULL});
    }
    bare_response_header(out, "Cache-Control", "private, no-store");
    return out;
}
