#include "chat.h"
#include "contracts.gen.h"
#ifdef APP_HTML
#include "views.h"
#endif
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool mention_population(sqlite3 *db, Id channel, Id actor, Id message, Id reason,
                               const char *filter, Id target)
{
    Buffer statement = {0};
    buf(&statement, "INSERT INTO activity(user_id,message_id,reason) SELECT m.user_id,?1,?2 FROM channels c "
        "JOIN members m ON m.workspace_id=c.workspace_id LEFT JOIN channel_members cm "
        "ON cm.channel_id=c.id AND cm.user_id=m.user_id WHERE c.id=?3 AND m.user_id<>?4 AND "
        CHAT_CHANNEL_READER("c","cm","m.role") " AND (%s) "
        "ON CONFLICT(user_id,message_id) DO UPDATE SET reason=max(activity.reason,excluded.reason)", filter);
    bool saved = !statement.failed && run_sql(db, statement.data, target ? "iiiii" : "iiii",
        message,reason,channel,actor,target);
    clear(&statement);
    return saved;
}

static bool individual(sqlite3 *db, Id channel, Id sender, Id message, Id recipient)
{
    return mention_population(db,channel,sender,message,6,"m.user_id=?5",recipient);
}

static bool group_mention(sqlite3 *db, Id channel, Id sender, Id message, Id group)
{
    return mention_population(db,channel,sender,message,5,
        "EXISTS(SELECT 1 FROM group_members gm JOIN user_groups g ON g.id=gm.group_id "
        "WHERE gm.group_id=?5 AND gm.user_id=m.user_id AND g.workspace_id=c.workspace_id)",group);
}

#define VISIBLE_CONTACT "(?3=0 OR u.id=?4 OR EXISTS(SELECT 1 FROM channel_members mine " \
    "JOIN channels shared ON shared.id=mine.channel_id JOIN channel_members theirs " \
    "ON theirs.channel_id=shared.id AND theirs.user_id=u.id WHERE mine.user_id=?4 AND shared.workspace_id=?1))"

/* A visible mentioned user's name as a new reference, or NULL; c->mentions caches answers for one request. */
Json *mention_name(const Context *c, Id user, bool prefer)
{
    char key[32];
    snprintf(key,sizeof(key),"%lld:%d",user,prefer);
    Json *name=NULL;
    if (c->mentions && json_object_object_get_ex(c->mentions,key,&name)) return json_object_get(name);
    sqlite3_stmt *s=sql(c->db,"SELECT " CHAT_USER_NAME("u","?5") " FROM workspace_people u "
        "WHERE u.workspace_id=?1 AND u.id=?2 AND " VISIBLE_CONTACT,
        "iiiii",c->workspace,user,(Id)!strcmp(c->role,"guest"),c->actor->id,(Id)prefer);
    if (s && sqlite3_step(s)==SQLITE_ROW) name=json_object_new_string(col(s,0));
    sqlite3_finalize(s);
    if (c->mentions) json_object_object_add(c->mentions,key,json_object_get(name));
    return name;
}

static Id named_recipient(sqlite3 *db, Id ws, const char *name, Id actor, bool guest)
{
    return number(db, "SELECT CASE WHEN count(*)=1 THEN max(u.id) ELSE 0 END FROM "
        "(SELECT id FROM users WHERE name=?2 COLLATE NOCASE UNION "
        "SELECT id FROM users WHERE display_name=?2 COLLATE NOCASE AND display_name<>'' UNION "
        "SELECT user_id FROM workspace_profiles WHERE workspace_id=?1 AND name=?2 COLLATE NOCASE UNION "
        "SELECT user_id FROM workspace_profiles WHERE workspace_id=?1 AND display_name=?2 COLLATE NOCASE) matches "
        "JOIN workspace_people u ON u.workspace_id=?1 AND u.id=matches.id "
        "WHERE (u.name=?2 COLLATE NOCASE OR (u.display_name<>'' AND u.display_name=?2 COLLATE NOCASE)) AND " VISIBLE_CONTACT,
        "isii", ws, name, (Id)guest, actor);
}

const char *mention_end(const char *start, const char **label_end)
{
    if (strncmp(start,"@[",2)) return NULL;
    for (const char *end=start+2; *end && *end!='\n' && *end!='\r' && end-start<=170; end++) {
        if (end[0]!=']' || end[1]!='(' || (end>start+2 && end[-1]=='\\')) continue;
        const char *key=end+2;
        size_t width=!strncmp(key,"user:",5)?5:!strncmp(key,"group:",6)?6:0;
        if (!width) continue;
        const char *digits=key+width, *stop=digits+strspn(digits,"0123456789");
        if (stop==digits || stop-digits>=20 || *stop!=')') continue;
        *label_end=end;
        return stop+1;
    }
    return NULL;
}

void mention_text_preview(Json *row,const char *field,const Context *c,bool prefer)
{
    const char *text=str(row,field);
    if (!strstr(text,"@[")) return;
    Buffer b={0};
    unsigned lookups=0;
    while (*text) {
        const char *label_end=NULL, *end=mention_end(text,&label_end);
        if (end) {
            /* Same cap as resolve_mentions: later tokens show their stored label without a query. */
            Id id=!strncmp(label_end+2,"user:",5) && lookups++<64 ? strtoll(label_end+7,NULL,10) : 0;
            Json *name=id ? mention_name(c,id,prefer) : NULL;
            if (name) buf(&b,"@%s",json_object_get_string(name));
            else buf(&b,"@%.*s",(int)(label_end-text-2),text+2);
            json_object_put(name);
            text=end;
        } else {
            const char *next=strchr(text+1,'@');
            if (!next) next=text+strlen(text);
            buf(&b,"%.*s",(int)(next-text),text);
            text=next;
        }
    }
    if (!b.failed && b.data) add_text(row,field,b.data);
    clear(&b);
}

static bool boundary(unsigned char c)
{
    return !c || isspace(c) || strchr(",.!?;:)]}",c);
}

static bool mention_start(const char *text, const char *p)
{
    return *p=='@' && (p==text || isspace((unsigned char)p[-1]) || strchr("([{",p[-1]));
}

typedef struct { bool fenced, inline_code; } MentionCode;

static bool in_code(MentionCode *code, const char *text, const char **at)
{
    const char *p = *at;
    if (*p == '\n') code->inline_code = false;
    if (*p == '`') {
        if ((p == text || p[-1] == '\n') && !strncmp(p,"```",3)) {
            const char *end = p + strcspn(p,"\n");
            size_t language;
            if (markup_fence(p,end,&language) && (!code->fenced || !language)) {
                code->fenced = !code->fenced;
                code->inline_code = false;
                *at = end-1;
                return true;
            }
        }
        if (!code->fenced) code->inline_code = !code->inline_code;
    }
    return code->fenced || code->inline_code;
}

static bool broadcast(const char *name, size_t len)
{
    return (len==3 && !strncasecmp(name,"all",3)) || (len==4 && !strncasecmp(name,"here",4));
}

static Id token_id(const char *label_end, bool *user)
{
    const char *key=label_end+2;
    *user=!strncmp(key,"user:",5);
    return strtoll(key+(*user?5:6),NULL,10);
}

static void mention_token(Buffer *out, const char *label, size_t length, bool user, Id id)
{
    buf(out,"@[");
    /* Keep the token delimiter unambiguous even when a name contains markup. */
    for (size_t i=0; i<length; i++) {
        if ((label[i]==']' && i+1<length && label[i+1]=='(') ||
            (label[i]=='\\' && i+1==length))
            buf(out," ");
        else
            buf(out,"%.*s",1,label+i);
    }
    buf(out,"](%s:%lld)",user?"user":"group",id);
}

static size_t name_lengths(const char *name, size_t lengths[8])
{
    size_t length=0, count=0;
    while (length<=160) {
        unsigned char ch=(unsigned char)name[length];
        if (boundary(ch) && length && !isspace((unsigned char)name[length-1]))
            lengths[count++]=length;
        if (!ch || count==8 || ch=='\n' || ch=='\r' || strchr("@<>`",ch)) break;
        length++;
    }
    return count;
}

bool resolve_mentions(sqlite3 *db, Id ws, Id actor, const char *text, Buffer *out)
{
    if (!strchr(text,'@')) return true;
    bool guest=actor && number(db,"SELECT 1 FROM members WHERE workspace_id=? AND user_id=? AND role='guest'",
        "ii",ws,actor);
    MentionCode code={0};
    const char *copy=text;
    unsigned handled=0;
    for (const char *p=text; *p && handled<64; p++) {
        if (in_code(&code,text,&p) || !mention_start(text,p)) continue;
        ++handled;
        const char *name=p+1, *label_end=NULL, *end=mention_end(p,&label_end);
        if (end) {
            bool user;
            Id target=token_id(label_end,&user);
            if (target<=0) continue;
            sqlite3_stmt *s=user ? sql(db,"SELECT u.name,u.display_name FROM workspace_people u "
                    "WHERE u.workspace_id=?1 AND u.id=?2 AND " VISIBLE_CONTACT,"iiii",ws,target,(Id)guest,actor)
                : guest ? NULL : sql(db,"SELECT name,'' FROM user_groups WHERE workspace_id=? AND id=?","ii",ws,target);
            buf(out,"%.*s",(int)(p-copy),copy);
            if (s && sqlite3_step(s)==SQLITE_ROW) {
                size_t length=(size_t)(label_end-p-2);
                const char *full=col(s,0), *display=col(s,1);
                const char *label=strlen(full)==length && !strncasecmp(full,p+2,length) ? full : *display ? display : full;
                mention_token(out,label,strlen(label),user,target);
            } else
                buf(out,"@%.*s",(int)(label_end-p-2),p+2);
            sqlite3_finalize(s);
            copy=end;
            p=end-1;
            continue;
        }
        size_t first=strcspn(name," \t\r\n.,!?;:)]}");
        if (broadcast(name,first)) continue;
        size_t lengths[8], count=name_lengths(name,lengths), length=0;
        Id target=0;
        while (count && !target) {
            length=lengths[--count];
            char candidate[161];
            memcpy(candidate,name,length);
            candidate[length]=0;
            target=named_recipient(db,ws,candidate,actor,guest);
        }
        bool user=target!=0;
        if (!user && !guest && first && first<=80) {
            char slug[81];
            memcpy(slug,name,first);
            slug[first]=0;
            target=number(db,"SELECT id FROM user_groups WHERE workspace_id=? AND name=? COLLATE NOCASE","is",ws,slug);
            length=first;
        }
        if (!target) continue;
        buf(out,"%.*s",(int)(p-copy),copy);
        mention_token(out,name,length,user,target);
        copy=name+length;
        p=copy-1;
    }
    if (copy!=text) buf(out,"%s",copy);
    return !out->failed;
}

/* @all and @here insert one activity row per reader: in large channels only admins and channel managers may. */
#define BROADCAST_MEMBERS 100
static bool may_broadcast(sqlite3 *db, Id ws, Id channel, Id actor)
{
    return number(db,"SELECT count(*)<=? FROM (SELECT 1 FROM channel_members WHERE channel_id=? LIMIT ?)","iii",
            (Id)BROADCAST_MEMBERS,channel,(Id)BROADCAST_MEMBERS+1) ||
        number(db,"SELECT 1 FROM members WHERE workspace_id=? AND user_id=? AND role IN('owner','admin')","ii",ws,actor) ||
        number(db,"SELECT manager FROM channel_members WHERE channel_id=? AND user_id=?","ii",channel,actor);
}

static bool mention_text(sqlite3 *db, Id ws, Id channel, Id actor, Id message, const char *body)
{
    if (!strchr(body,'@')) return true;
    bool guest=actor && number(db,"SELECT 1 FROM members WHERE workspace_id=? AND user_id=? AND role='guest'",
        "ii",ws,actor);
    int broadcast_allowed=guest ? 0 : -1; /* -1 until the first @all or @here asks. */
    bool everyone=false, here=false;
    MentionCode code={0};
    unsigned handled=0;
    for (const char *p=body; *p && handled<64; p++) {
        if (in_code(&code,body,&p) || !mention_start(body,p)) continue;
        ++handled;
        const char *label_end=NULL, *end=mention_end(p,&label_end);
        if (end) {
            bool user;
            Id target=token_id(label_end,&user);
            if (target>0 && ((user && !individual(db,channel,actor,message,target)) ||
                (!user && !guest && !group_mention(db,channel,actor,message,target)))) return false;
            p=end-1;
        } else {
            const char *name=p+1;
            size_t length=strcspn(name," \t\r\n.,!?;:)]}");
            if (!broadcast(name,length) || everyone || (length!=3 && here)) continue;
            if (broadcast_allowed<0) broadcast_allowed=may_broadcast(db,ws,channel,actor);
            if (!broadcast_allowed) continue;
            if (length==3) everyone=true; else here=true;
            if (!mention_population(db,channel,actor,message,4,
                length==4 ? "cm.user_id IS NOT NULL AND EXISTS(SELECT 1 FROM workspace_people u "
                    "WHERE u.workspace_id=c.workspace_id AND u.id=m.user_id AND "
                    "(u.presence='online' OR (u.presence='automatic' AND m.seen>=unixepoch()-180)))"
                    : "cm.user_id IS NOT NULL",0)) return false;
        }
    }
    return true;
}

bool activity_message(sqlite3 *db, Id ws, Id message, bool edited)
{
    sqlite3_stmt *s = sql(db,"SELECT m.channel_id,coalesce(m.user_id,0),m.body,coalesce(m.thread_id,0),c.kind "
        "FROM messages m JOIN channels c ON c.id=m.channel_id WHERE m.id=?","i",message);
    if (!s || sqlite3_step(s)!=SQLITE_ROW) {
        sqlite3_finalize(s);
        return false;
    }
    Id channel=sqlite3_column_int64(s,0), actor=sqlite3_column_int64(s,1), thread=sqlite3_column_int64(s,3);
    char *body=strdup(col(s,2));
    bool dm=!strcmp(col(s,4),"dm");
    sqlite3_finalize(s);
    if (!body) return false;
    bool success=true;
    if (!edited && dm)
        success=mention_population(db,channel,actor,message,3,"cm.user_id IS NOT NULL",0);
    if (!edited && thread && success) {
        if (actor) success=run_sql(db,"INSERT OR IGNORE INTO thread_followers VALUES(?,?,1)","ii",thread,actor);
        success=success && mention_population(db,channel,actor,message,2,
            "coalesce((SELECT enabled FROM thread_followers WHERE message_id=?5 AND user_id=m.user_id),"
            "EXISTS(SELECT 1 FROM messages WHERE id=?5 AND user_id=m.user_id))",thread);
    }
    if (!edited && !dm && success)
        success=run_sql(db,"INSERT OR IGNORE INTO activity(user_id,message_id,reason) "
            "SELECT p.user_id,?1,1 FROM user_preferences p JOIN channel_members cm ON cm.user_id=p.user_id "
            "AND cm.channel_id=?2 JOIN members m ON m.user_id=p.user_id AND m.workspace_id=?3 "
            "WHERE p.workspace_id=?3 AND p.notify='all' AND p.user_id<>?4","iiii",message,channel,ws,actor);
    success=success && mention_text(db,ws,channel,actor,message,body);
    free(body);
    return success;
}

static const char *const activity_join =
    " FROM activity a JOIN messages msg ON msg.id=a.message_id JOIN channels c ON c.id=msg.channel_id "
    "JOIN members m ON m.workspace_id=c.workspace_id AND m.user_id=a.user_id LEFT JOIN channel_members cm "
    "ON cm.channel_id=c.id AND cm.user_id=m.user_id LEFT JOIN users u ON u.id=msg.user_id "
    "LEFT JOIN workspace_profiles author_profile ON author_profile.workspace_id=c.workspace_id AND author_profile.user_id=msg.user_id "
    "JOIN users recipient_user ON recipient_user.id=a.user_id "
    "LEFT JOIN workspace_profiles recipient ON recipient.workspace_id=c.workspace_id AND recipient.user_id=a.user_id "
    "LEFT JOIN user_preferences p ON p.workspace_id=c.workspace_id AND p.user_id=a.user_id "
    "WHERE a.user_id=?1 AND " CHAT_CHANNEL_READER("c","cm","m.role");

static Json *read_activity(sqlite3 *db, Id user, Id workspace, Id before, Id after, bool unread, Id limit, Id push_at)
{
    Buffer sqlbuf={0};
    buf(&sqlbuf,"SELECT a.id,a.message_id,a.reason,a.created,a.read_at,c.workspace_id,c.id channel_id,"
        "coalesce(msg.thread_id,0) thread_id,coalesce(msg.original_author,"
            CHAT_SCOPED_NAME("u","author_profile","p.show_display") ",'Super Simple Chat') author,"
        "CASE WHEN c.kind='dm' THEN 'Direct message' ELSE '#'||c.name END conversation,"
        "(SELECT name FROM workspaces WHERE id=c.workspace_id) workspace,"
        "(SELECT url_key FROM workspaces WHERE id=c.workspace_id) workspace_key,c.kind,c.name slug,"
        "substr(msg.body,1,240) preview,u.id avatar_user,coalesce(author_profile.avatar_version,u.avatar_version) avatar_version,author_profile.workspace_id profile_ws,u.color,coalesce(author_profile.initials,u.initials) initials,m.role viewer_role,"
        "coalesce(p.show_display,0) show_display,coalesce(p.show_preview,0) show_preview "
        "%s AND a.id<?2 AND a.id>?3 AND (?4=0 OR a.read_at IS NULL) AND (?6=0 OR c.workspace_id=?6) "
        "AND (?7=0 OR (" CHAT_PUSH_ACTIVITY_ALLOWED("?7") ")) ORDER BY a.id DESC LIMIT ?5",
        activity_join);
    Json *result=sqlbuf.failed ? json_object_new_array() :
        rows(db,sqlbuf.data,"iiiiiii",user,before>0 ? before : 9223372036854775807LL,after,(Id)unread,limit,workspace,push_at);
    clear(&sqlbuf);
    Actor actor={.id=user};
    Context c={.db=db,.actor=&actor};
    for (size_t i=0;i<json_object_array_length(result);i++) {
        Json *row=json_object_array_get_idx(result,i);
        c.workspace=val(row,"workspace_id");
        c.role=str(row,"viewer_role");
        mention_text_preview(row,"preview",&c,flag(row,"show_display"));
        json_object_object_del(row,"show_display");
        json_object_object_del(row,"viewer_role");
    }
    return result;
}

Json *activity_rows(sqlite3 *db, Id user, Id workspace, Id before, Id after, bool unread, Id limit)
{
    return read_activity(db,user,workspace,before,after,unread,limit,0);
}

Json *push_activity_rows(sqlite3 *db, Id user, Id after, Id now)
{
    return read_activity(db,user,0,0,after,true,101,now);
}

Id activity_count(sqlite3 *db, Id user)
{
    Buffer b={0};
    buf(&b,"SELECT count(*) FROM (SELECT a.id %s AND a.read_at IS NULL LIMIT 100)",activity_join);
    Id count=b.failed ? 0 : number(db,b.data,"i",user);
    clear(&b);
    return count;
}

Id digest_activity_count(sqlite3 *db, Id user, Id workspace, bool all)
{
    Buffer statement={0};
    buf(&statement,"SELECT count(*) FROM (SELECT 1 %s AND c.workspace_id=?2 AND a.read_at IS NULL "
        "AND (?3 OR a.reason>1) LIMIT 101)",activity_join);
    sqlite3_stmt *s=statement.failed ? NULL : sql(db,statement.data,"iii",user,workspace,(Id)all);
    Id count=s && sqlite3_step(s)==SQLITE_ROW ? sqlite3_column_int64(s,0) : -1;
    sqlite3_finalize(s);
    clear(&statement);
    return count;
}

Id activity_latest(sqlite3 *db, Id user)
{
    Buffer b={0};
    buf(&b,"SELECT a.id %s ORDER BY a.id DESC LIMIT 1",activity_join);
    Id latest=b.failed ? 0 : number(db,b.data,"i",user);
    clear(&b);
    return latest;
}

Id activity_sound(sqlite3 *db, Id user, char sound[17])
{
    Buffer b={0};
    buf(&b,"SELECT a.id,p.message_sound %s AND p.message_sound<>'off' AND p.notify<>'nothing' "
        "AND (a.reason>1 OR p.notify='all') AND p.paused_until<=unixepoch() AND c.archived IS NULL "
        "AND (coalesce(recipient.status_snooze,recipient_user.status_snooze,0)=0 OR "
        "coalesce(CASE WHEN recipient.status_text IS NULL THEN recipient_user.status_until ELSE recipient.status_until END,0)<=unixepoch()) "
        "AND msg.user_id IS NOT a.user_id AND msg.system_event='' AND msg.deleted_at IS NULL "
        "AND a.read_at IS NULL AND a.created>unixepoch()-60 ORDER BY a.id DESC LIMIT 1",activity_join);
    sqlite3_stmt *s=b.failed ? NULL : sql(db,b.data,"i",user);
    Id latest=0;
    *sound=0;
    if (s && sqlite3_step(s)==SQLITE_ROW) {
        latest=sqlite3_column_int64(s,0);
        snprintf(sound,17,"%s",col(s,1));
    }
    sqlite3_finalize(s);
    clear(&b);
    return latest;
}

Json *activity_unread_workspaces(sqlite3 *db, Id user)
{
    Buffer b={0};
    buf(&b,"SELECT c.workspace_id workspace,count(*) unread %s AND a.read_at IS NULL "
        "GROUP BY c.workspace_id ORDER BY c.workspace_id",activity_join);
    Json *counts=b.failed ? json_object_new_array() : rows(db,b.data,"i",user);
    clear(&b);
    return counts;
}

static const char *reason_name(Id reason)
{
    switch (reason) {
    case 6: return "mentioned you";
    case 5: return "mentioned your group";
    case 4: return "mentioned the channel";
    case 3: return "sent a direct message";
    case 2: return "replied in a thread you follow";
    default: return "posted in a channel";
    }
}

bare_response *activity_feed(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,false)) return problem(r,403,"Please sign in.");
    bool unread=!strcmp(query(r,"unread"),"1");
    Id cursor=integer(query(r,"before"));
    bool fragment=!strcmp(query(r,"fragment"),"1");
    bool data=!strcmp(query(r,"data"),"1");
    Id latest=(fragment || data) && !cursor ? activity_latest(c.db,c.actor->id) : 0;
    Id total=(fragment || data) && !cursor ? activity_count(c.db,c.actor->id) : 0;
    Json *list=activity_rows(c.db,c.actor->id,0,cursor,0,unread,41);
    Json *me=(fragment || data) && !cursor ? account_profile(c.db,c.actor->id,preference_workspace(&c)) : NULL;
    context_close(&c);
    if (data) {
        Json *out=json_object_new_object();
        add(out,"rows",list);
        add_int(out,"latest",latest);
        add_int(out,"unread_count",total);
        add_int(out,"snoozed_until",val(me,"snoozed_until"));
        json_object_put(me);
        return reply(r,out,200);
    }
    if (!fragment) return reply(r,list,200);
    Buffer b={0};
    size_t count=json_object_array_length(list);
    if (!cursor) {
        Id until=val(me,"snoozed_until");
        bool snoozed=until>(Id)time(NULL);
        bare_html_format(&b,"<div class=\"wide-page activity-page\"><header class=\"page-head activity-heading\"><h1 tabindex=\"-1\">Activity</h1>"
            "<div class=\"activity-actions\">"
            "<button type=\"button\" class=\"secondary\" data-activity-snooze%s>"
            "<i class=\"icon i-%s\" aria-hidden=\"true\"></i><span>%s</span></button>"
            "<button class=\"secondary\" data-activity-read=\"0\"><i class=\"icon i-check\" aria-hidden=\"true\"></i><span>Mark all as read</span></button></div></header>"
            "<div class=\"directory-card\">",
            snoozed?" data-snoozed":"",snoozed?"bell":"clock",snoozed?"Resume notifications":"Snooze notifications");
        if (snoozed) bare_html_format(&b,"<div class=\"activity-snoozed\"><i class=\"icon i-clock\" aria-hidden=\"true\"></i>"
            "<span>Push and email are snoozed until <time data-local-time=\"%lld\" data-clock></time>.</span></div>",until);
        bare_html_format(&b,"<div class=\"feature-filter\"><button class=\"secondary\" aria-pressed=\"%s\" data-activity-filter=\"0\">All activity</button>"
            "<button class=\"secondary\" aria-pressed=\"%s\" data-activity-filter=\"1\">Unread</button></div>"
            "<div class=\"feature-list\" data-activity-feed=\"%lld:%lld\" data-unread-only=\"%d\">",
            unread?"false":"true", unread?"true":"false",latest,total,unread);
    }
    for (size_t i=0;i<count && i<40;i++) {
        Json *p=json_object_array_get_idx(list,i);
        bare_html_format(&b,"<article class=\"activity-row%s\"><a href=\"",val(p,"read_at")?"":" unread");
#ifdef APP_HTML
        view_conversation_url(&b,str(p,"workspace_key"),str(p,"kind"),val(p,"channel_id"),str(p,"slug"));
#else
        bare_html_format(&b,"/?w=%lld&amp;c=%lld",val(p,"workspace_id"),val(p,"channel_id"));
#endif
        bare_html_format(&b,
#ifdef APP_HTML
            "?"
#else
            "&amp;"
#endif
            "m=%lld&amp;t=%lld\" data-activity-id=\"%lld\" data-workspace=\"%lld\" data-chat=\"%lld\" "
            "data-result=\"%lld\" data-thread=\"%lld\">",
            val(p,"message_id"),val(p,"thread_id"),val(p,"id"),val(p,"workspace_id"),val(p,"channel_id"),
            val(p,"message_id"),val(p,"thread_id"));
#ifdef APP_HTML
        view_avatar(&b,p,NULL);
#endif
        bare_html_format(&b,"<div class=\"activity-event\"><span><strong>");
        bare_html_format(&b, "%s</strong> %s</span><small>%s · %s</small><p>%s"
                             "</p></div><time data-local-time=\"%lld\" data-clock></time></a></article>", str(p,"author"), reason_name(val(p,"reason")), str(p,"workspace"), str(p,"conversation"), str(p,"preview"), val(p,"created"));
    }
    if (count>40) bare_html_format(&b,"<button class=\"secondary\" data-activity-more=\"%lld\">Load more</button>",
        val(json_object_array_get_idx(list,39),"id"));
    if (!count && !cursor) bare_html_format(&b,"<p class=\"feature-empty\">%s</p>",
        unread?"You’re all caught up.":"New activity will appear here.");
    if (!cursor) bare_html_format(&b,"</div></div></div>");
    json_object_put(me);
    json_object_put(list);
    return html(r,&b,200);
}

bare_response *activity_write(bare_request *r)
{
    activity_read_input p;
    if (activity_read_input_bind(r,&p)!=BARE_OK) return problem(r,422,"Activity could not be updated.");
    Context c;
    if (!context_open(&c,r,true)) return problem(r,403,"Please sign in.");
    Id id=p.id;
    bool saved=true;
    if (p.has_ids) {
        for (size_t i=0;saved && i<p.ids.count;i++)
            saved=run_sql(c.db,"UPDATE activity SET read_at=unixepoch() WHERE user_id=? AND id=? AND read_at IS NULL",
                "ii",c.actor->id,(Id)p.ids.items[i]);
    } else {
        saved=run_sql(c.db,"UPDATE activity SET read_at=unixepoch() WHERE user_id=?1 AND read_at IS NULL AND (?2=0 OR id=?2)",
            "ii",c.actor->id,id);
    }
    saved=saved && context_commit(&c);
    context_close(&c);
    return saved ? ok(r) : problem(r,503,"Activity could not be updated.");
}

bare_response *mention_picker(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,false)) return problem(r,404,"Mention suggestions unavailable.");
    const char *q=query(r,"q");
    if (strlen(q)>80) {
        context_close(&c);
        return problem(r,422,"Mention search is too long.");
    }
    const bool guest=!strcmp(c.role,"guest");
    Json *people;
    if (*q) {
        char pattern[162];
        size_t length=0;
        for (const char *p=q;*p;p++) {
            if (strchr("\\_%",*p)) pattern[length++]='\\';
            pattern[length++]=*p;
        }
        pattern[length++]='%';
        pattern[length]=0;
        people=rows(c.db,"WITH matches AS MATERIALIZED (SELECT id FROM users WHERE name LIKE ?2 ESCAPE '\\' "
            "UNION SELECT id FROM users WHERE display_name<>'' AND display_name LIKE ?2 ESCAPE '\\' "
            "UNION SELECT user_id FROM workspace_profiles WHERE workspace_id=?1 AND name LIKE ?2 ESCAPE '\\' "
            "UNION SELECT user_id FROM workspace_profiles WHERE workspace_id=?1 AND display_name LIKE ?2 ESCAPE '\\') "
            "SELECT u.id,u.name,u.display_name FROM matches q JOIN workspace_people u ON u.id=q.id AND u.workspace_id=?1 "
            "WHERE (u.name LIKE ?2 ESCAPE '\\' OR u.display_name LIKE ?2 ESCAPE '\\') AND " VISIBLE_CONTACT
            " ORDER BY u.id LIMIT 8","isii",c.workspace,pattern,(Id)guest,c.actor->id);
    } else {
        people=rows(c.db,"SELECT u.id,u.name,u.display_name "
            "FROM workspace_people u WHERE u.workspace_id=?1 AND ?2='' AND "
            VISIBLE_CONTACT " ORDER BY u.id LIMIT 8","isii",c.workspace,"",(Id)guest,c.actor->id);
    }
    const bool conversation=c.channel && !guest;
    Json *groups=!conversation ? json_object_new_array() : rows(c.db,"SELECT id,name FROM user_groups WHERE workspace_id=? "
        "AND (?2='' OR instr(lower(name),lower(?2))=1) ORDER BY name LIMIT 5","is",c.workspace,q);
    bool prefer=prefers_display_names(&c);
    context_close(&c);
    if (!strcmp(query(r,"data"),"1")) {
        Json *choices=json_object_new_array();
        const struct { const char *name, *description; } broadcast[]={
            {"@all","Everyone in this conversation"}, {"@here","People online in this conversation"}
        };
        for (size_t i=0; conversation && i<sizeof(broadcast)/sizeof(*broadcast); i++) {
            if (strncasecmp(broadcast[i].name+1,q,strlen(q))) continue;
            Json *entry=json_object_new_object();
            add_text(entry,"token",broadcast[i].name);
            add_text(entry,"label",broadcast[i].name);
            add_text(entry,"detail",broadcast[i].description);
            json_object_array_add(choices,entry);
        }
        for (size_t kind=0; kind<2; kind++) {
            Json *list=kind ? people : groups;
            for (size_t i=0; i<json_object_array_length(list); i++) {
                Json *row=json_object_array_get_idx(list,i), *entry=json_object_new_object();
                const char *name=person_name(row,prefer && kind), *alternate=kind ? person_alternate(row,prefer) : "";
                Buffer token={0}, detail={0};
                buf(&token,"@[%s](%s:%lld)",name,kind ? "user" : "group",val(row,"id"));
                if (*alternate) buf(&detail,"(%s%s)",prefer || *alternate=='@' ? "" : "@",alternate);
                add_text(entry,"token",token.data ? token.data : "");
                add_text(entry,"label",name);
                add_text(entry,"detail",kind ? detail.data ? detail.data : "" : "User group");
                if (!kind) {
                    Buffer label={0};
                    buf(&label,"@%s",name);
                    add_text(entry,"label",label.data ? label.data : "");
                    clear(&label);
                }
                clear(&token);
                clear(&detail);
                json_object_array_add(choices,entry);
            }
        }
        json_object_put(people);
        json_object_put(groups);
        return reply(r,choices,200);
    }
    Buffer b={0};
    if (conversation && !strncasecmp("all",q,strlen(q))) bare_html_format(&b,"<button type=\"button\" data-mention=\"@all\"><b>@all</b><span>Everyone in this conversation</span></button>");
    if (conversation && !strncasecmp("here",q,strlen(q))) bare_html_format(&b,"<button type=\"button\" data-mention=\"@here\"><b>@here</b><span>People online in this conversation</span></button>");
    for (size_t i=0;i<json_object_array_length(groups);i++) {
        Json *row=json_object_array_get_idx(groups,i);
        bare_html_format(&b, "<button type=\"button\" data-mention=\"@[%s](group:%lld)\"><b>@%s"
                             "</b><span>User group</span></button>", str(row,"name"), val(row,"id"), str(row,"name"));
    }
    for (size_t i=0;i<json_object_array_length(people);i++) {
        Json *row=json_object_array_get_idx(people,i);
        const char *name=person_name(row,prefer), *alternate=person_alternate(row,prefer);
        bare_html_format(&b, "<button type=\"button\" data-mention=\"@[%s](user:%lld)\"><b>%s</b>", name, val(row,"id"), name);
        if (*alternate) {
            bare_html_format(&b, "<span>(%s%s)</span>", prefer || *alternate=='@' ? "" : "@", alternate);
        }
        bare_html_format(&b,"</button>");
    }
    json_object_put(people);
    json_object_put(groups);
    return html(r,&b,200);
}

#ifdef APP_HTML
bool profile_link_visible(const Context *c, const char *key)
{
    return number(c->db,
        "SELECT u.id FROM users u JOIN members m ON m.user_id=u.id WHERE m.workspace_id=?1 "
        "AND u.profile_key=?2 AND u.profile_key<>'' AND " VISIBLE_CONTACT,
        "isii", c->workspace, key, (Id)!strcmp(c->role, "guest"), c->actor->id) > 0;
}

static void profile_actions(Buffer *b, bool self, bool direct, Id id)
{
    if (self) view_button(b,"data-do","edit-own-profile","primary","square-pen","Edit profile");
    else if (direct) {
        bare_html_format(b,"<button type=\"button\" class=\"primary\" data-do=\"message-author\" data-user=\"%lld\">",id);
        view_icon(b,"messages-square");
        bare_html_format(b," Message</button>");
    }
}

static void profile_detail(Buffer *b, const char *icon, const char *label, const char *value)
{
    if (!*value) return;
    bare_html_format(b,"<div><dt>"); view_icon(b,icon); bare_html_format(b, "%s</dt><dd>%s</dd></div>", label, value);
}

static void profile_details(Buffer *b, Json *person)
{
    profile_detail(b,"users","Pronouns",str(person,"pronouns"));
    profile_detail(b,"globe","Location",str(person,"location"));
    const char *zone=str(person,"timezone");
    if (*zone) {
        bare_html_format(b,"<div><dt>"); view_icon(b,"clock"); bare_html_format(b, "Local time</dt><dd><time data-profile-zone=\"%s\">%s</time></dd></div>", zone, zone);
    }
    const char *role=str(person,"role");
    profile_detail(b,"users","Workspace role",!strcmp(role,"owner")?"Owner":!strcmp(role,"admin")?"Admin":
        !strcmp(role,"guest")?"Guest":"Member");
}

bare_response *contact_profile(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,false)) return problem(r,404,"Profile unavailable.");
    const char *subject=param(r,"user");
    Id id=integer(subject);
    const bool guest=!strcmp(c.role,"guest");
    Json *list=rows(c.db,"SELECT u.id,u.name,u.display_name,u.job_title,u.initials,u.color,u.avatar_version,"
        "u.profile_key,u.pronouns,u.location,u.bio,coalesce(nullif(p.timezone,''),u.timezone) timezone,"
        "u.presence,u.status_emoji,u.status_text,u.status_until,u.seen,u.role,u.workspace_id profile_ws FROM workspace_people u "
        "LEFT JOIN user_preferences p ON p.user_id=u.id AND p.workspace_id=u.workspace_id "
        "WHERE u.workspace_id=?1 AND u.id=CASE WHEN ?2>0 THEN ?2 ELSE "
        "(SELECT id FROM users WHERE profile_key=?5 AND profile_key<>'') END AND " VISIBLE_CONTACT,
        "iiiis",c.workspace,id,(Id)guest,c.actor->id,subject);
    Json *person=view_row(list,0);
    if (!person) {
        context_close(&c);
        json_object_put(list);
        return problem(r,404,"Profile unavailable.");
    }
    id=val(person,"id");
    bool self=id==c.actor->id;
    bool restricted=guest || !strcmp(str(person,"role"),"guest");
    bool direct=!restricted || number(c.db,
        "SELECT 1 FROM channel_members a JOIN channel_members b ON b.channel_id=a.channel_id AND b.user_id=?2 "
        "JOIN channels c ON c.id=a.channel_id AND c.workspace_id=?3 AND c.kind='dm' "
        "WHERE a.user_id=?1 AND (SELECT count(*) FROM channel_members WHERE channel_id=c.id)=2 LIMIT 1",
        "iii",c.actor->id,id,c.workspace);
    bool prefer=prefers_display_names(&c);
    Buffer b={0};
    if (!strcmp(query(r,"data"),"1")) {
        Json *out = json_object_get(person);
        Buffer bio = {0};
        profile_markup(&bio, str(person,"bio"), &c, prefer);
        json_object_object_del(out, "bio");
        add_text(out, "bio_html", bio.data ? bio.data : "");
        clear(&bio);
        add_int(out, "self", self);
        add_int(out, "can_message", direct);
        add_int(out, "show_display", prefer);
        add_text(out, "effective_presence", person_presence(person, "seen"));
        add_text(out, "workspace_key", c.workspace_key);
        json_object_put(list);
        context_close(&c);
        return reply(r, out, 200);
    }
    bool screen = !strcmp(query(r,"screen"),"1");
    const char *name=person_name(person,prefer), *alternate=person_alternate(person,prefer);
    const char *at=prefer || *alternate=='@' ? "" : "@";
    const char *presence=person_presence(person,"seen");
    const char *availability=!strcmp(presence,"online")?"Online":!strcmp(presence,"away")?"Away":
        !strcmp(presence,"busy")?"Busy":"Offline";
    Id until=val(person,"status_until");
    const char *emoji=str(person,"status_emoji"), *status=str(person,"status_text");
    bool custom=(!until || until>(Id)time(NULL)) && (*emoji || *status);
    if (screen) {
        bare_html_format(&b, "<div class=\"wide-page profile-page\" data-profile-key=\"%s\"><a href=\"/app/%s/people\" "
                "class=\"profile-directory-link\" data-do=\"people\">", str(person,"profile_key"),c.workspace_key);
        view_icon(&b,"arrow-left");
        bare_html_format(&b," People</a><article class=\"profile-hero\"><div class=\"profile-cover\" aria-hidden=\"true\"></div>"
            "<div class=\"profile-hero-content\"><div class=\"profile-action-row\">");
        view_avatar(&b,person,presence);
        profile_actions(&b,self,direct,id);
        const char *title=str(person,"job_title");
        bare_html_format(&b, "</div><h1 tabindex=\"-1\">%s</h1>", name);
        if (*alternate || *title) {
            bare_html_format(&b,"<p class=\"profile-job\">");
            if (*alternate) {
                bare_html_format(&b, "(%s%s)", at, alternate);
            }
            if (*alternate && *title) bare_html_format(&b," · ");
            bare_html_format(&b, "%s</p>", title);
        }
        bare_html_format(&b,"<div class=\"profile-availability\"><span class=\"profile-presence %s\">%s</span>",presence,availability);
        if (custom) {
            bare_html_format(&b, "<span class=\"profile-current-status\">%s", emoji);
            if (*emoji && *status) bare_html_format(&b," ");
            bare_html_format(&b, "%s</span>", status);
        }
        bare_html_format(&b,"</div></div></article><div class=\"profile-details-grid\">");
        const char *bio=str(person,"bio");
        if (*bio) {
            bare_html_format(&b,"<section class=\"profile-detail-card profile-about\"><h2>About</h2><p>");
            profile_markup(&b,bio,&c,prefer); bare_html_format(&b,"</p></section>");
        }
        bare_html_format(&b,"<section class=\"profile-detail-card\"><h2>Details</h2><dl>");
        profile_details(&b,person);
        bare_html_format(&b,"</dl></section></div></div>");
        context_close(&c);
        json_object_put(list);
        return html(r,&b,200);
    }
    bare_html_format(&b,"<section class=\"contact-card\"><header class=\"contact-header\">"
        "<button type=\"button\" class=\"icon-button contact-close\" data-close-dialog aria-label=\"Close\">");
    view_icon(&b,"x");
    bare_html_format(&b,"</button><div class=\"contact-identity\">");
    view_avatar(&b,person,NULL);
    bare_html_format(&b, "<div class=\"contact-name\"><h2 tabindex=\"-1\" data-focus>%s</h2>", name);
    if (*alternate) {
        bare_html_format(&b, "<p class=\"contact-full-name\">(%s%s)</p>", at, alternate);
    }
    if (*str(person,"job_title")) {
        bare_html_format(&b, "<p class=\"contact-job\">%s</p>", str(person,"job_title"));
    }
    bare_html_format(&b,"</div></div><div class=\"contact-availability\"><span class=\"profile-presence %s\">%s</span>",presence,availability);
    if (custom) {
        bare_html_format(&b,"<span class=\"contact-status\">");
        if (*emoji) {
            bare_html_format(&b, "<span class=\"contact-status-emoji\">%s</span>", emoji);
        }
        bare_html_format(&b, "%s</span>", status);
    }
    bare_html_format(&b,"</div></header><div class=\"contact-body\">");
    if (*str(person,"bio")) {
        bare_html_format(&b,"<section class=\"contact-about\"><h3>About</h3><p>");
        profile_markup(&b,str(person,"bio"),&c,prefer);
        bare_html_format(&b,"</p></section>");
    }
    bare_html_format(&b,"<dl class=\"contact-details\">");
    profile_details(&b,person);
    bare_html_format(&b,"</dl></div><footer class=\"contact-actions\"><a class=\"contact-profile-link\" href=\"/app/%s/profile/%s\" "
           "data-do=\"profile\" data-user=\"%lld\"><span>View profile</span> ",c.workspace_key,str(person,"profile_key"),id);
    view_icon(&b,"arrow-right");
    bare_html_format(&b,"</a>");
    profile_actions(&b,self,direct,id);
    bare_html_format(&b,"</footer></section>");
    context_close(&c);
    json_object_put(list);
    return html(r,&b,200);
}
#endif
