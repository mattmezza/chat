#include "chat.h"
#include <ctype.h>
#include <string.h>
#include <time.h>

typedef struct {
    Buffer fts;
    char from[241], channel[241];
    Id after, before;
    bool attachment, saved, thread, dm, used;
} Search;

static Id day(const char *date)
{
    struct tm stamp = {0};
    if (strlen(date) != 10 || date[4]!='-' || date[7]!='-') return 0;
    char *end = strptime(date,"%Y-%m-%d",&stamp);
    if (!end || *end || stamp.tm_year < 70) return 0;
    Id epoch = timegm(&stamp);
    char actual[16];
    strftime(actual,sizeof(actual),"%Y-%m-%d",&stamp);
    return !strcmp(actual,date) ? epoch : 0;
}

static bool read_filter(Search *s, const char *key, const char *value)
{
    if (!strcmp(key,"from")) {
        strcpy(s->from,*value=='@' ? value+1 : value);
    } else if (!strcmp(key,"in")) {
        strcpy(s->channel,*value=='#' ? value+1 : value);
    } else if (!strcmp(key,"before") || !strcmp(key,"after") || !strcmp(key,"on")) {
        Id at = day(value);
        if (!at) return false;
        if (!strcmp(key,"before") || !strcmp(key,"on")) s->before=at+(!strcmp(key,"on") ? 86400 : 0);
        if (!strcmp(key,"after") || !strcmp(key,"on")) s->after=at;
    } else if (!strcmp(key,"has") && (!strcmp(value,"file") || !strcmp(value,"attachment"))) {
        s->attachment=true;
    } else if (!strcmp(key,"is") && !strcmp(value,"saved")) {
        s->saved=true;
    } else if (!strcmp(key,"is") && !strcmp(value,"thread")) {
        s->thread=true;
    } else if (!strcmp(key,"is") && !strcmp(value,"dm")) {
        s->dm=true;
    } else {
        return false;
    }
    s->used=true;
    return true;
}

static void parse(Search *s, const char *input)
{
    while (*input) {
        while (isspace((unsigned char)*input)) input++;
        if (!*input) break;
        char word[241];
        size_t used=0, colon=0;
        bool quoted=false, phrase=false, text=false;
        while (*input && (quoted || !isspace((unsigned char)*input))) {
            if (*input=='"') {
                quoted=!quoted;
                phrase=true;
            } else {
                if (*input==':' && !quoted && !colon) colon=used;
                if ((unsigned char)*input>=128 || isalnum((unsigned char)*input)) text=true;
                word[used++]=*input;
            }
            input++;
        }
        word[used]=0;
        if (!text) continue;
        if (colon && word[colon+1]) {
            word[colon]=0;
            bool filter=read_filter(s,word,word+colon+1);
            word[colon]=':';
            if (filter) continue;
        }
        buf(&s->fts,"%s\"%s\"%s",s->fts.len ? " AND " : "",word,phrase ? "" : "*");
        s->used=true;
    }
}

Json *search_messages(const Context *c, const char *q, Id cursor)
{
    Search search={0};
    bool prefer=prefers_display_names(c);
    if (strlen(q)<=240) parse(&search,q);
    Json *results;
    if (!search.used || search.fts.failed) {
        results=json_object_new_array();
    } else {
        static const char *const projection =
            "SELECT m.id,m.channel_id,m.thread_id,substr(m.body,1,440) body,m.created,"
            "coalesce(m.original_author," CHAT_SCOPED_NAME("u","up","?14") ",'Former teammate') author,"
            "CASE WHEN c.kind='dm' THEN 'Direct message' ELSE c.name END channel ";
        Buffer statement={0};
        buf(&statement,"%s%s",projection,search.fts.len ?
            "FROM message_search JOIN messages m ON m.id=message_search.rowid " : "FROM messages m ");
        buf(&statement,"JOIN channels c ON c.id=m.channel_id LEFT JOIN users u ON u.id=m.user_id "
            "LEFT JOIN workspace_profiles up ON up.workspace_id=c.workspace_id AND up.user_id=m.user_id "
            "LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=?1 "
            "WHERE c.workspace_id=?2 AND m.deleted_at IS NULL AND (cm.user_id IS NOT NULL OR (c.kind='public' AND ?3<>'guest') "
            "OR (c.kind='private' AND c.members_only=0 AND ?3 IN('owner','admin'))) "
            "AND m.id<?4 AND (?5='' OR (?5='me' AND m.user_id=?1) OR "
            "lower(coalesce(nullif(coalesce(up.display_name,u.display_name),''),coalesce(up.name,u.name),m.original_author,''))=lower(ltrim(?5,'@')) OR "
            "lower(coalesce(up.name,u.name))=lower(?5) OR lower(coalesce(up.first_name,u.first_name))=lower(?5) OR "
            "lower(substr(coalesce(up.name,u.name),1,instr(coalesce(up.name,u.name)||' ',' ')-1))=lower(?5) "
            "OR CAST(m.user_id AS TEXT)=?5) AND (?6='' OR c.name=?6 COLLATE NOCASE OR CAST(c.id AS TEXT)=?6) "
            "AND m.created>=?7 AND (?8=0 OR m.created<?8) "
            "AND (?9=0 OR EXISTS(SELECT 1 FROM files f WHERE f.message_id=m.id)) "
            "AND (?10=0 OR EXISTS(SELECT 1 FROM saved s WHERE s.message_id=m.id AND s.user_id=?1)) "
            "AND (?11=0 OR m.thread_id IS NOT NULL) AND (?12=0 OR c.kind='dm') "
            "AND %s ORDER BY m.id DESC LIMIT 40",
            search.fts.len ? "message_search MATCH ?13" : "?13=''");
        results=rows(c->db,statement.data,"iisissiiiiiisi",c->actor->id,c->workspace,c->role,
            cursor>0 ? cursor : 9223372036854775807LL,search.from,search.channel,search.after,search.before,
            (Id)search.attachment,(Id)search.saved,(Id)search.thread,(Id)search.dm,
            search.fts.len ? search.fts.data : "",(Id)prefer);
        clear(&statement);
    }
    clear(&search.fts);
    for (size_t i=0;i<json_object_array_length(results);i++)
        mention_text_preview(json_object_array_get_idx(results,i),"body",c,prefer);
    return results;
}
