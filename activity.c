#include "chat.h"
#ifdef APP_HTML
#include "views.h"
#endif
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHANNEL_READER(scope) "(cm.user_id IS NOT NULL OR (" scope ".kind='public' AND " \
    "m.role<>'guest') OR (" scope ".kind='private' AND " scope ".members_only=0 AND m.role IN('owner','admin')))"

static bool mention_population(sqlite3 *db, Id channel, Id actor, Id message, Id reason,
                               const char *filter, Id target)
{
    Buffer statement = {0};
    buf(&statement, "INSERT INTO activity(user_id,message_id,reason) SELECT m.user_id,?1,?2 FROM channels c "
        "JOIN members m ON m.workspace_id=c.workspace_id LEFT JOIN channel_members cm "
        "ON cm.channel_id=c.id AND cm.user_id=m.user_id WHERE c.id=?3 AND m.user_id<>?4 AND "
        CHANNEL_READER("c") " AND (%s) "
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

static Id named_recipient(sqlite3 *db, Id channel, const char *name)
{
    return number(db,"SELECT CASE WHEN count(*)=1 THEN max(u.id) ELSE 0 END FROM "
        "(SELECT id FROM users WHERE name=?2 COLLATE NOCASE UNION "
        "SELECT id FROM users WHERE display_name=?2 COLLATE NOCASE AND display_name<>'') u "
        "JOIN channels c ON c.id=?1 JOIN members m ON m.workspace_id=c.workspace_id AND m.user_id=u.id "
        "LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=m.user_id WHERE "
        CHANNEL_READER("c"),"is",channel,name);
}

const char *mention_end(const char *start, const char **label_end)
{
    if (strncmp(start,"@[",2)) return NULL;
    const char *end=strstr(start+2,"](");
    if (!end || end-start>170 || memchr(start,'\n',(size_t)(end-start))) return NULL;
    const char *key=end+2;
    size_t width=!strncmp(key,"user:",5)?5:!strncmp(key,"group:",6)?6:0;
    if (!width) return NULL;
    const char *digits=key+width, *stop=digits+strspn(digits,"0123456789");
    if (stop==digits || stop-digits>=20 || *stop!=')') return NULL;
    *label_end=end;
    return stop+1;
}

void mention_text_preview(Json *row, const char *field)
{
    const char *text=str(row,field);
    if (!strstr(text,"@[")) return;
    Buffer b={0};
    while (*text) {
        const char *label_end=NULL, *end=mention_end(text,&label_end);
        if (end) {
            buf(&b,"@%.*s",(int)(label_end-text-2),text+2);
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

static bool mention_text(sqlite3 *db, Id ws, Id channel, Id actor, Id message, const char *body)
{
    if (!strchr(body,'@')) return true;
    bool guest = actor && number(db,"SELECT 1 FROM members WHERE workspace_id=? AND user_id=? AND role='guest'",
        "ii",ws,actor);
    bool code=false;
    unsigned handled=0;
    for (const char *p=body;*p && handled<64;p++) {
        if (*p=='`') code=!code;
        if (code || *p!='@' || (p!=body && !isspace((unsigned char)p[-1]) && !strchr("([{",p[-1])))
            continue;
        ++handled;
        const char *name=p+1;
        const char *label_end=NULL, *end=mention_end(p,&label_end);
        if (end) {
            const char *key=label_end+2;
            bool user=!strncmp(key,"user:",5);
            const char *digits=key+(user ? 5 : 6);
            char id[20];
            size_t length=(size_t)(end-digits-1);
            memcpy(id,digits,length);
            id[length]=0;
            Id value=integer(id);
            if (value>0 && ((user && !individual(db,channel,actor,message,value)) ||
                (!user && !guest && !group_mention(db,channel,actor,message,value)))) return false;
            p=end-1;
            continue;
        }
        if ((!strncasecmp(name,"all",3) && boundary((unsigned char)name[3])) ||
            (!strncasecmp(name,"here",4) && boundary((unsigned char)name[4]))) {
            bool here=tolower((unsigned char)*name)=='h';
            if (!guest && !mention_population(db,channel,actor,message,4,
                here ? "cm.user_id IS NOT NULL AND EXISTS(SELECT 1 FROM users u WHERE u.id=m.user_id AND "
                       "(u.presence='online' OR (u.presence='automatic' AND m.seen>=unixepoch()-180)))"
                     : "cm.user_id IS NOT NULL",0)) return false;
            p=name+(here?3:2);
            continue;
        }
        size_t first=strcspn(name," \t\r\n.,!?;:)]}");
        size_t length=0, matches[8], count=0;
        while (name[length] && length<160) {
            unsigned char ch=(unsigned char)name[length];
            if (boundary(ch) && length && !isspace((unsigned char)name[length-1])) {
                matches[count++]=length;
                if (count==8 || ch!=' ') break;
            }
            if (ch=='\n' || ch=='\r' || ch=='@' || ch=='<' || ch=='>') break;
            length++;
        }
        if (count<8 && length && !name[length]) matches[count++]=length;
        Id recipient=0;
        while (count && !recipient) {
            size_t size=matches[--count];
            char candidate[161];
            memcpy(candidate,name,size);
            candidate[size]=0;
            recipient=named_recipient(db,channel,candidate);
            if (recipient) {
                if (!individual(db,channel,actor,message,recipient)) return false;
                p=name+size-1;
            }
        }
        if (!recipient && !guest && first && first<=80) {
            char slug[81];
            memcpy(slug,name,first);
            slug[first]=0;
            Id group=number(db,"SELECT id FROM user_groups WHERE workspace_id=? AND name=? COLLATE NOCASE","is",ws,slug);
            if (group && !group_mention(db,channel,actor,message,group)) return false;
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
            "WHERE p.notify='all' AND p.user_id<>?4","iiii",message,channel,ws,actor);
    success=success && mention_text(db,ws,channel,actor,message,body);
    free(body);
    return success;
}

static const char *const activity_join =
    " FROM activity a JOIN messages msg ON msg.id=a.message_id JOIN channels c ON c.id=msg.channel_id "
    "JOIN members m ON m.workspace_id=c.workspace_id AND m.user_id=a.user_id LEFT JOIN channel_members cm "
    "ON cm.channel_id=c.id AND cm.user_id=m.user_id LEFT JOIN users u ON u.id=msg.user_id "
    "WHERE a.user_id=?1 AND " CHANNEL_READER("c");

Json *activity_rows(sqlite3 *db, Id user, Id before, Id after, bool unread, Id limit)
{
    Buffer sqlbuf={0};
    buf(&sqlbuf,"SELECT a.id,a.message_id,a.reason,a.created,a.read_at,c.workspace_id,c.id channel_id,"
        "coalesce(msg.thread_id,0) thread_id,coalesce(msg.original_author,nullif(u.display_name,''),u.name,'Chat') author,"
        "CASE WHEN c.kind='dm' THEN 'Direct message' ELSE '#'||c.name END conversation,"
        "(SELECT name FROM workspaces WHERE id=c.workspace_id) workspace,"
        "substr(msg.body,1,240) preview,u.id avatar_user,u.avatar_version,u.color,u.initials "
        "%s AND a.id<?2 AND a.id>?3 AND (?4=0 OR a.read_at IS NULL) ORDER BY a.id DESC LIMIT ?5",
        activity_join);
    Json *result=sqlbuf.failed ? json_object_new_array() :
        rows(db,sqlbuf.data,"iiiii",user,before>0 ? before : 9223372036854775807LL,after,(Id)unread,limit);
    clear(&sqlbuf);
    for (size_t i=0;i<json_object_array_length(result);i++)
        mention_text_preview(json_object_array_get_idx(result,i),"preview");
    return result;
}

Id activity_count(sqlite3 *db, Id user)
{
    Buffer b={0};
    buf(&b,"SELECT count(*) FROM (SELECT a.id %s AND a.read_at IS NULL LIMIT 100)",activity_join);
    Id count=b.failed ? 0 : number(db,b.data,"i",user);
    clear(&b);
    return count;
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
    Json *list=activity_rows(c.db,c.actor->id,cursor,0,unread,41);
    sqlite3_close(c.db);
    if (strcmp(query(r,"fragment"),"1")) return reply(r,list,200);
    Buffer b={0};
    size_t count=json_object_array_length(list);
    if (!cursor) {
        buf(&b,"<div class=\"wide-page\"><header class=\"panel-heading activity-heading\"><div><h1 tabindex=\"-1\">Activity</h1>"
            "<p>Mentions, direct messages, and conversations you follow.</p></div>"
            "<button class=\"secondary\" data-activity-read=\"0\">Mark all as read</button></header>"
            "<div class=\"feature-filter\"><button class=\"secondary\" aria-pressed=\"%s\" data-activity-filter=\"0\">All activity</button>"
            "<button class=\"secondary\" aria-pressed=\"%s\" data-activity-filter=\"1\">Unread</button></div><div class=\"feature-list\">",
            unread?"false":"true", unread?"true":"false");
    }
    for (size_t i=0;i<count && i<40;i++) {
        Json *p=json_object_array_get_idx(list,i);
        buf(&b,"<article class=\"activity-row%s\"><a href=\"/?w=%lld&amp;c=%lld&amp;m=%lld&amp;t=%lld\" "
            "data-activity-id=\"%lld\" data-workspace=\"%lld\" data-chat=\"%lld\" data-result=\"%lld\" data-thread=\"%lld\">",
            val(p,"read_at")?"":" unread",val(p,"workspace_id"),val(p,"channel_id"),val(p,"message_id"),
            val(p,"thread_id"),val(p,"id"),val(p,"workspace_id"),val(p,"channel_id"),val(p,"message_id"),val(p,"thread_id"));
#ifdef APP_HTML
        view_avatar(&b,p,NULL);
#endif
        buf(&b,"<span><span><strong>");
        escape(&b,str(p,"author"));
        buf(&b,"</strong> %s</span><small>",reason_name(val(p,"reason")));
        escape(&b,str(p,"workspace"));
        buf(&b," · ");
        escape(&b,str(p,"conversation"));
        buf(&b,"</small><p>");
        escape(&b,str(p,"preview"));
        buf(&b,"</p></span><time data-local-time=\"%lld\" data-clock></time></a></article>",val(p,"created"));
    }
    if (count>40) buf(&b,"<button class=\"secondary\" data-activity-more=\"%lld\">Load more</button>",
        val(json_object_array_get_idx(list,39),"id"));
    if (!count && !cursor) buf(&b,"<p class=\"feature-empty\">%s</p>",
        unread?"You’re all caught up.":"New activity will appear here.");
    if (!cursor) buf(&b,"</div></div>");
    json_object_put(list);
    return html(r,&b,200);
}

bare_response *activity_write(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,true)) return problem(r,403,"Please sign in.");
    Json *p=read_json(bare_request_body(r));
    Id id=val(p,"id");
    bool saved=run_sql(c.db,"UPDATE activity SET read_at=unixepoch() WHERE user_id=?1 AND read_at IS NULL AND (?2=0 OR id=?2)",
        "ii",c.actor->id,id) && run_sql(c.db,"COMMIT","");
    json_object_put(p);
    sqlite3_close(c.db);
    return saved ? ok(r) : problem(r,503,"Activity could not be updated.");
}

bare_response *mention_picker(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,false) || !c.channel) return problem(r,404,"Conversation unavailable.");
    const char *q=query(r,"q");
    if (strlen(q)>80) {
        sqlite3_close(c.db);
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
            "UNION SELECT id FROM users WHERE display_name<>'' AND display_name LIKE ?2 ESCAPE '\\') "
            "SELECT u.id,u.name,u.display_name FROM matches q CROSS JOIN users u ON u.id=q.id "
            "CROSS JOIN channels c ON c.id=?1 CROSS JOIN members m ON m.workspace_id=c.workspace_id AND m.user_id=u.id "
            "LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=m.user_id WHERE "
            CHANNEL_READER("c") " ORDER BY m.user_id LIMIT 8","is",c.channel,pattern);
    } else {
        people=rows(c.db,"SELECT u.id,u.name,u.display_name "
            "FROM channels c JOIN members m ON m.workspace_id=c.workspace_id JOIN users u ON u.id=m.user_id "
            "LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=m.user_id WHERE c.id=? AND "
            CHANNEL_READER("c") " ORDER BY m.user_id LIMIT 8","i",c.channel);
    }
    Json *groups=guest ? json_object_new_array() : rows(c.db,"SELECT id,name FROM user_groups WHERE workspace_id=? "
        "AND (?2='' OR instr(lower(name),lower(?2))=1) ORDER BY name LIMIT 5","is",c.workspace,q);
    sqlite3_close(c.db);
    Buffer b={0};
    if (!guest && !strncasecmp("all",q,strlen(q))) buf(&b,"<button type=\"button\" data-mention=\"@all\"><b>@all</b><span>Everyone in this conversation</span></button>");
    if (!guest && !strncasecmp("here",q,strlen(q))) buf(&b,"<button type=\"button\" data-mention=\"@here\"><b>@here</b><span>People online in this conversation</span></button>");
    for (size_t i=0;i<json_object_array_length(groups);i++) {
        Json *row=json_object_array_get_idx(groups,i);
        buf(&b,"<button type=\"button\" data-mention=\"@[");
        escape(&b,str(row,"name"));
        buf(&b,"](group:%lld)\"><b>@",val(row,"id"));
        escape(&b,str(row,"name"));
        buf(&b,"</b><span>User group</span></button>");
    }
    for (size_t i=0;i<json_object_array_length(people);i++) {
        Json *row=json_object_array_get_idx(people,i);
        const char *display=str(row,"display_name"), *name=str(row,"name");
        buf(&b,"<button type=\"button\" data-mention=\"@[");
        escape(&b,*display?display:name);
        buf(&b,"](user:%lld)\"><b>",val(row,"id"));
        escape(&b,*display?display:name);
        buf(&b,"</b>");
        if (*display) {
            buf(&b,"<span>");
            escape(&b,name);
            buf(&b,"</span>");
        }
        buf(&b,"</button>");
    }
    json_object_put(people);
    json_object_put(groups);
    return html(r,&b,200);
}
