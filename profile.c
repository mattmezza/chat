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
#include <unistd.h>

const char *const chat_palettes[][2] = {
    {"harbor", "Harbor"}, {"violet", "Violet"}, {"ocean", "Ocean"}, {"rose", "Rose"}, {"forest", "Forest"},
    {"plum", "Plum"}, {"teal", "Teal"}, {"amber", "Amber"}, {"slate", "Slate"},
};
const size_t chat_palette_count = sizeof(chat_palettes) / sizeof(*chat_palettes);

bool valid_palette(const char *name)
{
    for (size_t i = 0; i < chat_palette_count; i++)
        if (!strcmp(name, chat_palettes[i][0])) return true;
    return false;
}

bool prefers_display_names(const Context *c)
{
    return number(c->db,"SELECT show_display FROM user_preferences WHERE user_id=? AND workspace_id=?",
        "ii",c->actor->id,c->workspace) != 0;
}

const char *person_name(Json *person, bool display)
{
    const char *alias=str(person,"display_name");
    return display && *alias ? alias : str(person,"name");
}

const char *person_alternate(Json *person, bool display)
{
    const char *alias=str(person,"display_name"), *full=str(person,"name");
    return *alias && strcmp(alias,full) ? display ? full : alias : "";
}

Json *account_profile(sqlite3 *db, Id user, Id workspace)
{
    Json *list = rows(db, "SELECT u.id,coalesce(w.name,u.name) name,u.email,coalesce(w.initials,u.initials) initials,"
        "u.color,coalesce(w.first_name,u.first_name) first_name,coalesce(w.last_name,u.last_name) last_name,"
        "coalesce(w.display_name,u.display_name) display_name,coalesce(w.job_title,u.job_title) job_title,u.profile_key,"
        "coalesce(w.pronouns,u.pronouns) pronouns,coalesce(w.location,u.location) location,coalesce(w.bio,u.bio) bio,"
        "coalesce(w.status_text,u.status_text) status_text,coalesce(w.status_emoji,u.status_emoji) status_emoji,"
        "CASE WHEN w.status_text IS NULL THEN u.status_until ELSE w.status_until END status_until,"
        "coalesce(w.status_snooze,u.status_snooze) status_snooze,coalesce(w.presence,u.presence) presence,"
        "coalesce(nullif(p.timezone,''),u.timezone) timezone,u.timezone detected_timezone,"
        "coalesce(p.timezone<>'',0) timezone_manual,"
        "coalesce(nullif(p.digest_timezone,''),nullif(p.timezone,''),u.timezone) digest_timezone,"
        "coalesce(w.avatar_version,u.avatar_version) avatar_version,m.workspace_id profile_ws,coalesce(m.seen,0) seen,"
        "p.theme,p.font,coalesce(p.accent,'workspace') accent,p.show_display,p.format_toolbar,p.compact,p.previews,"
        "coalesce(p.corner_radius,'medium') corner_radius,coalesce(p.link_previews,1) link_previews,"
        "coalesce(p.gradient,0) gradient,p.unread_only,p.rail_labels,p.clock,"
        "p.reduced_motion,p.high_contrast,p.mark_read,p.call_mode,p.send_enter,p.timezone_warning,"
        "coalesce(p.call_status,'In a call') call_status,coalesce(p.call_emoji,'📞') call_emoji,"
        "(SELECT cs.status_text FROM active_call_status cs WHERE cs.workspace_id=?2 AND cs.user_id=u.id) live_call_status,"
        "(SELECT cs.status_emoji FROM active_call_status cs WHERE cs.workspace_id=?2 AND cs.user_id=u.id) live_call_emoji,"
        "p.message_size,p.message_time,p.quick_reactions,p.reaction_1,p.reaction_2,p.reaction_3,"
        "p.notify,p.push,p.email_digest,p.digest_time,p.paused_until,p.show_preview,"
        "max(coalesce(p.paused_until,0),CASE WHEN coalesce(w.status_snooze,u.status_snooze) "
        "THEN coalesce(CASE WHEN w.status_text IS NULL THEN u.status_until ELSE w.status_until END,0) ELSE 0 END) snoozed_until "
        "FROM users u LEFT JOIN workspace_profiles w ON w.user_id=u.id AND w.workspace_id=?2 "
        "LEFT JOIN members m ON m.user_id=u.id AND m.workspace_id=?2 "
        "LEFT JOIN user_preferences p ON p.user_id=u.id AND p.workspace_id=?2 WHERE u.id=?1", "ii", user,workspace);
    Json *profile = json_object_get(json_object_array_get_idx(list, 0));
    json_object_put(list);
    return profile;
}

const char *person_presence(Json *p, const char *seen)
{
    const char *state = str(p, "presence");
    if (!strcmp(state, "online") || !strcmp(state, "away") || !strcmp(state, "busy") || !strcmp(state, "offline"))
        return state;
    Id elapsed = (Id)time(NULL) - val(p, seen);
    return elapsed < 180 ? "online" : elapsed < 900 ? "away" : "offline";
}

static bool optional_text(const char *s, size_t limit)
{
    return strlen(s) <= limit && !strpbrk(s, "\r\n\t");
}

static bool one_of(const char *s, const char *const *list)
{
    for (; *list; list++)
        if (!strcmp(s, *list)) return true;
    return false;
}

static bool digest_clock(const char *clock)
{
    return strlen(clock)==5 && clock[2]==':' && isdigit((unsigned char)clock[0]) &&
        isdigit((unsigned char)clock[1]) && isdigit((unsigned char)clock[3]) &&
        isdigit((unsigned char)clock[4]) && atoi(clock)<24 && atoi(clock+3)<60;
}

static bool update_settings(Context *c, const account_input *p, const char *tab)
{
    Id me = c->actor->id, workspace=c->workspace;
    if (!workspace || !run_sql(c->db, "INSERT OR IGNORE INTO user_preferences(user_id,workspace_id) VALUES(?,?)", "ii", me,workspace))
        return false;
    if (!strcmp(tab, "appearance")) {
        const char *theme = request_string(c->req, p->theme), *font = request_string(c->req, p->font),
                   *accent = request_string(c->req, p->accent);
        const char *radius=request_string(c->req,p->corner_radius);
        return one_of(theme, (const char *const[]){"light","dark","system","device",NULL}) &&
            one_of(font, (const char *const[]){"default","geist","classic",NULL}) &&
            (!p->has_accent || !strcmp(accent, "workspace") || valid_palette(accent)) &&
            (!p->has_corner_radius || one_of(radius,(const char *const[]){"square","small","medium","large","full",NULL})) &&
            run_sql(c->db, "UPDATE user_preferences SET theme=?,font=?,accent=coalesce(nullif(?,''),accent),"
                           "gradient=coalesce(nullif(?,-1),gradient),corner_radius=coalesce(nullif(?,''),corner_radius) "
                           "WHERE user_id=? AND workspace_id=?",
                "sssisii",theme,font,accent,p->has_gradient?(Id)p->gradient:(Id)-1,radius,me,workspace);
    }
    if (!strcmp(tab, "messages")) {
        const char *size=request_string(c->req,p->message_size), *format=request_string(c->req,p->message_time);
        const bare_str keys[]={p->reaction_1,p->reaction_2,p->reaction_3};
        const bool present[]={p->has_reaction_1,p->has_reaction_2,p->has_reaction_3};
        const char *emoji[3];
        for (size_t i=0;i<3;i++) {
            emoji[i]=request_string(c->req,keys[i]);
            if (present[i] && (!name_ok(emoji[i],64) || strpbrk(emoji[i]," \t\r\n"))) return false;
            for (size_t j=0;j<i;j++)
                if (*emoji[i] && !strcmp(emoji[i],emoji[j])) return false;
        }
        return (!p->has_message_size || one_of(size,(const char *const[]){"small","standard","large","extra-large",NULL})) &&
            (!p->has_message_time || one_of(format,(const char *const[]){"clock","relative",NULL})) &&
            run_sql(c->db,"UPDATE user_preferences SET show_display=?,compact=?,previews=?,"
                "link_previews=coalesce(nullif(?,-1),link_previews),"
                "message_size=coalesce(nullif(?,''),message_size),message_time=coalesce(nullif(?,''),message_time),"
                "quick_reactions=coalesce(nullif(?,-1),quick_reactions),reaction_1=coalesce(nullif(?,''),reaction_1),"
                "reaction_2=coalesce(nullif(?,''),reaction_2),reaction_3=coalesce(nullif(?,''),reaction_3) "
                "WHERE user_id=? AND workspace_id=?",
                "iiiississsii",(Id)p->show_display,(Id)p->compact,(Id)p->previews,
                p->has_link_previews?(Id)p->link_previews:(Id)-1,size,format,
                p->has_quick_reactions?(Id)p->quick_reactions:(Id)-1,emoji[0],emoji[1],emoji[2],me,workspace);
    }
    if (!strcmp(tab, "home"))
        return run_sql(c->db, "UPDATE user_preferences SET unread_only=? WHERE user_id=? AND workspace_id=?",
            "iii", (Id)p->unread_only, me,workspace);
    if (!strcmp(tab, "navigation"))
        return run_sql(c->db, "UPDATE user_preferences SET rail_labels=? WHERE user_id=? AND workspace_id=?",
            "iii", (Id)p->rail_labels, me,workspace);
    if (!strcmp(tab, "accessibility"))
        return run_sql(c->db, "UPDATE user_preferences SET reduced_motion=?,high_contrast=? WHERE user_id=? AND workspace_id=?",
            "iiii", (Id)p->reduced_motion, (Id)p->high_contrast, me,workspace);
    if (!strcmp(tab, "reading"))
        return run_sql(c->db, "UPDATE user_preferences SET mark_read=? WHERE user_id=? AND workspace_id=?",
            "iii", (Id)p->mark_read, me,workspace);
    if (!strcmp(tab, "calls")) {
        const char *mode = request_string(c->req,p->call_mode);
        const char *status=request_string(c->req,p->call_status), *emoji=request_string(c->req,p->call_emoji);
        return one_of(mode, (const char *const[]){"video","voice",NULL}) && strlen(status)<=120 && strlen(emoji)<=32 &&
            run_sql(c->db,"UPDATE user_preferences SET call_mode=?1,"
                          "call_status=CASE WHEN ?2 IS NULL THEN call_status ELSE coalesce(nullif(trim(?2),''),'In a call') END,"
                          "call_emoji=CASE WHEN ?3 IS NULL THEN call_emoji ELSE coalesce(nullif(trim(?3),''),'📞') END "
                          "WHERE user_id=?4 AND workspace_id=?5",
                    "sssii",mode,p->has_call_status ? status : NULL,p->has_call_emoji ? emoji : NULL,me,workspace) &&
            run_sql(c->db,"INSERT INTO workspace_profile_versions VALUES(?,1) ON CONFLICT(workspace_id) "
                          "DO UPDATE SET version=version+1","i",workspace) &&
            run_sql(c->db,"INSERT INTO live_workspace_versions VALUES(?,1) ON CONFLICT(id) "
                          "DO UPDATE SET version=version+1","i",workspace);
    }
    if (!strcmp(tab, "advanced"))
        return run_sql(c->db, "UPDATE user_preferences SET send_enter=?,format_toolbar=?,timezone_warning=? "
            "WHERE user_id=? AND workspace_id=?",
            "iiiii", (Id)p->send_enter, (Id)p->format_toolbar, (Id)p->timezone_warning, me,workspace);
    if (!strcmp(tab, "region")) {
        const char *zone = request_string(c->req,p->timezone), *clock = request_string(c->req,p->clock);
        int offset;
        return zone_offset(zone, time(NULL), &offset) &&
            one_of(clock, (const char *const[]){"locale","12","24",NULL}) &&
            run_sql(c->db, "UPDATE user_preferences SET clock=?,timezone=? WHERE user_id=? AND workspace_id=?",
                "ssii", clock,p->auto_timezone?"":zone,me,workspace);
    }
    if (!strcmp(tab, "notifications")) {
        const char *notify = request_string(c->req,p->notify), *clock = request_string(c->req,p->digest_time),
                   *zone = request_string(c->req,p->timezone);
        Id now = time(NULL), pause = p->paused_until;
        int offset;
        return one_of(notify, (const char *const[]){"mentions","all","nothing",NULL}) &&
            digest_clock(clock) && zone_offset(zone, now, &offset) && pause >= 0 && pause <= now+366*86400LL &&
            run_sql(c->db, "UPDATE user_preferences SET notify=?,push=?,email_digest=?,digest_time=?,digest_timezone=?,"
                "paused_until=?,show_preview=? WHERE user_id=? AND workspace_id=?", "siissiiii",
                notify, (Id)p->push, (Id)p->email_digest, clock,zone,pause,(Id)p->show_preview,me,workspace);
    }
    return false;
}

static bool ensure_workspace_profile(const Context *c)
{
    return c->workspace && run_sql(c->db,"INSERT OR IGNORE INTO workspace_profiles(workspace_id,user_id) VALUES(?,?)",
        "ii",c->workspace,c->actor->id);
}

static size_t profile_bio_length(const char *bio, Buffer *plain)
{
    size_t length=0;
    for (const char *start=bio; *start;) {
        const char *label_end=NULL, *token_end=mention_end(start,&label_end);
        const char *end=token_end ? label_end : start+strcspn(start+1,"@")+1;
        const char *text=token_end ? start+2 : start;
        if (token_end) {
            length++;
            if (plain) buf(plain,"@");
        }
        /* Match the textarea's UTF-16 length limit, ignoring mention token metadata. */
        for (const unsigned char *p=(const unsigned char *)text; p<(const unsigned char *)end; p++)
            if ((*p & 0xc0)!=0x80) length+=*p>=0xf0?2:1;
        if (plain) buf(plain,"%.*s",(int)(end-text),text);
        start=token_end ? token_end : end;
    }
    return length;
}

#ifdef APP_HTML
static bare_response *render_preferences(bare_request *r, const char *tab);

static bare_response *preference_write_view(bare_request *r)
{
    const char *tab = query(r,"preferences");
    return bare_htmx_request(r) && preference_tab_exists(tab) ? render_preferences(r,tab) : NULL;
}
#endif

bare_response *account_write(bare_request *r)
{
    account_input p;
    if (account_input_bind(r, &p) != BARE_OK) return problem(r, 422, "Check the settings and try again.");
    Context c;
    if (!context_open(&c, r, true)) return problem(r, 403, "Please sign in.");
    c.workspace=preference_workspace(&c);
    const char *tab = param(r, "tab");
    Id me = c.actor->id;
    bool success = false;
    if (!strcmp(tab, "profile")) {
        const char *first = request_string(r,p.first_name), *last = request_string(r,p.last_name),
            *display = request_string(r,p.display_name), *title = request_string(r,p.job_title),
            *pronouns = request_string(r,p.pronouns), *location = request_string(r,p.location), *bio = request_string(r,p.bio);
        if (name_ok(first,80) && optional_text(first,80) && optional_text(last,80) &&
            optional_text(display,80) && optional_text(title,100) && optional_text(pronouns,48) &&
            optional_text(location,100) && strlen(bio)<=4096 && !strchr(bio,'\r') &&
            profile_bio_length(bio,NULL)<=PROFILE_BIO_LIMIT) {
            char initials[3] = {'?', 0, 0};
            Buffer resolved={0};
            bool bio_ready=resolve_mentions(c.db,c.workspace,me,bio,&resolved);
            const char *stored_bio=resolved.data ? resolved.data : bio;
            if (isalpha((unsigned char)*first)) initials[0] = (char)toupper((unsigned char)*first);
            if (isalpha((unsigned char)*last)) initials[1] = (char)toupper((unsigned char)*last);
            success = bio_ready && profile_bio_length(stored_bio,NULL)<=PROFILE_BIO_LIMIT &&
                ensure_workspace_profile(&c) && run_sql(c.db,
                "UPDATE workspace_profiles SET first_name=trim(?1),last_name=trim(?2),name=trim(trim(?1)||' '||trim(?2)),"
                "display_name=trim(?3),job_title=trim(?4),initials=?5,"
                "pronouns=CASE WHEN ?6 THEN trim(?7) ELSE coalesce(pronouns,(SELECT pronouns FROM users WHERE id=?12)) END,"
                "location=CASE WHEN ?8 THEN trim(?9) ELSE coalesce(location,(SELECT location FROM users WHERE id=?12)) END,"
                "bio=CASE WHEN ?10 THEN trim(?11) ELSE coalesce(bio,(SELECT bio FROM users WHERE id=?12)) END WHERE user_id=?12 AND workspace_id=?13",
                "sssssisisisii", first,last,display,title,initials,(Id)p.has_pronouns,pronouns,
                (Id)p.has_location,location,(Id)p.has_bio,stored_bio,me,c.workspace);
            clear(&resolved);
        }
    } else if (!strcmp(tab, "status")) {
        const char *emoji = request_string(r,p.emoji), *status = request_string(r,p.status);
        Id now = time(NULL), until = p.until;
        bool has_status = strspn(status," ") != strlen(status) || strspn(emoji," ") != strlen(emoji);
        bool snooze = p.snooze;
        success = optional_text(emoji,64) && optional_text(status,120) &&
            (!until || (until>now && until<=now+366*86400LL)) &&
            (!snooze || (has_status && until>now)) &&
            ensure_workspace_profile(&c) &&
            run_sql(c.db, "UPDATE workspace_profiles SET status_emoji=trim(?1),status_text=trim(?2),status_until=nullif(?3,0),"
                "status_snooze=CASE WHEN ?3=0 THEN 0 WHEN ?4<0 THEN coalesce(status_snooze,"
                "(SELECT status_snooze FROM users WHERE id=?5)) ELSE ?4 END WHERE user_id=?5 AND workspace_id=?6",
                "ssiiii", emoji,status,has_status?until:0,p.has_snooze?(Id)snooze:-1,me,c.workspace);
    } else if (!strcmp(tab,"snooze")) {
        Id now=time(NULL), until=p.until;
        success=p.has_until && !p.until_null &&
            (!until || (until>now && until<=now+366*86400LL)) &&
            run_sql(c.db,"INSERT INTO user_preferences(workspace_id,user_id,paused_until) VALUES(?,?,?) "
                "ON CONFLICT(workspace_id,user_id) DO UPDATE SET paused_until=excluded.paused_until","iii",c.workspace,me,until) &&
            (until || (ensure_workspace_profile(&c) && run_sql(c.db,
                "UPDATE workspace_profiles SET status_snooze=0 WHERE user_id=? AND workspace_id=?","ii",me,c.workspace)));
    } else if (!strcmp(tab, "presence")) {
        const char *presence = request_string(r,p.presence);
        success = one_of(presence,(const char *const[]){"automatic","online","away","busy","offline",NULL}) &&
            ensure_workspace_profile(&c) &&
            run_sql(c.db,"UPDATE workspace_profiles SET presence=? WHERE user_id=? AND workspace_id=?","sii",presence,me,c.workspace);
    } else if (!strcmp(tab, "detect-zone")) {
        const char *zone = request_string(r,p.timezone);
        int offset;
        success = zone_offset(zone,time(NULL),&offset) &&
            run_sql(c.db,"UPDATE users SET timezone=? WHERE id=? AND timezone_manual=0 AND timezone<>?","sis",zone,me,zone);
    } else if (!strcmp(tab, "avatar-remove")) {
        success = ensure_workspace_profile(&c) && run_sql(c.db,
            "UPDATE workspace_profiles SET avatar_key='',avatar_storage=0,avatar_mime='',avatar_bytes=0,avatar_version=0 "
            "WHERE user_id=? AND workspace_id=?", "ii", me,c.workspace);
    } else {
        success = update_settings(&c, &p, tab);
    }
    if (success && (!strcmp(tab,"notifications") || !strcmp(tab,"region") || !strcmp(tab,"detect-zone") ||
                    !strcmp(tab,"status") || !strcmp(tab,"snooze")))
        success=run_sql(c.db,"INSERT INTO digest_due(workspace_id,user_id,due) "
            "SELECT DISTINCT c.workspace_id,?1,unixepoch() FROM activity a JOIN messages m ON m.id=a.message_id "
            "JOIN channels c ON c.id=m.channel_id JOIN members mb ON mb.workspace_id=c.workspace_id AND mb.user_id=?1 "
            "WHERE a.user_id=?1 AND a.read_at IS NULL AND (?2=0 OR c.workspace_id=?2) "
            "ON CONFLICT(workspace_id,user_id) DO UPDATE SET due=excluded.due,failures=0","ii",me,
            !strcmp(tab,"detect-zone") ? 0 : c.workspace);
    success = success && context_commit(&c);
    Json *out = success ? account_profile(c.db,me,c.workspace) : NULL;
    context_close(&c);
#ifdef APP_HTML
    bare_response *view = success ? preference_write_view(r) : NULL;
    if (view) {
        json_object_put(out);
        return view;
    }
#endif
    return success ? reply(r,out,200) : problem(r,422,"Check the settings and try again.");
}

const char *upload_image_type(bare_request *r)
{
    char magic[16];
    size_t n = 0;
    if (bare_upload_read(r,0,magic,sizeof(magic),&n)!=BARE_OK || n<12) return NULL;
    if (!memcmp(magic,"\x89PNG\r\n\x1a\n",8)) return "image/png";
    if (!memcmp(magic,"\xff\xd8\xff",3)) return "image/jpeg";
    if (!memcmp(magic,"RIFF",4) && !memcmp(magic+8,"WEBP",4)) return "image/webp";
    return NULL;
}

bare_response *avatar_upload(bare_request *r)
{
    const app_state *app = bare_request_app_context(r);
    const size_t size = bare_upload_size(r);
    if (!size || size>4*1024*1024 || size>upload_limit(app))
        return problem(r,413,"Choose an image under 4 MiB and within the server upload limit.");
    const char *mime = upload_image_type(r);
    if (!mime) return problem(r,422,"Choose a PNG, JPEG or WebP image.");
    Context c;
    if (!context_open(&c,r,true)) return problem(r,403,"Please sign in.");
    char key[65];
    /* The cleanup entry commits before the upload, so an abandoned object is still collected. */
    bool staged = storage_stage(c.db,app->storage,key) && context_commit(&c);
    context_close(&c);
    if (!staged || !storage_publish(r,NULL,key) || !context_open(&c,r,true))
        return problem(r,503,"Avatar storage is temporarily unavailable.");
    bool saved = c.workspace ?
        ensure_workspace_profile(&c) && run_sql(c.db,"UPDATE workspace_profiles SET avatar_key=?,avatar_storage=?,"
            "avatar_mime=?,avatar_bytes=?,avatar_version=max(coalesce(avatar_version,0)+1,unixepoch()) "
            "WHERE user_id=? AND workspace_id=?","sisiii",key,(Id)app->storage,mime,(Id)size,c.actor->id,c.workspace) :
        run_sql(c.db, "UPDATE users SET avatar_key=?,avatar_storage=?,avatar_mime=?,"
            "avatar_bytes=?,avatar_version=max(avatar_version+1,unixepoch()) WHERE id=?",
            "sisii",key,(Id)app->storage,mime,(Id)size,c.actor->id);
    saved = saved && run_sql(c.db,"DELETE FROM blob_gc WHERE object_key=?","s",key) && context_commit(&c);
    context_close(&c);
#ifdef APP_HTML
    bare_response *view = saved ? preference_write_view(r) : NULL;
    if (view) return view;
#endif
    return saved ? ok(r) : problem(r,503,"The avatar could not be saved.");
}

bare_response *avatar_read(bare_request *r)
{
    Context c;
    if (!context_open(&c,r,false)) return problem(r,403,"Please sign in.");
    Id id = integer(param(r,"user"));
    sqlite3_stmt *s = c.workspace ?
        sql(c.db,"SELECT avatar_key,avatar_storage,avatar_mime,avatar_bytes FROM workspace_people "
            "WHERE id=? AND workspace_id=? AND avatar_key<>''","ii",id,c.workspace) :
        sql(c.db,"SELECT avatar_key,avatar_storage,avatar_mime,avatar_bytes FROM users u "
        "WHERE u.id=?1 AND avatar_key<>'' AND (u.id=?2 OR EXISTS(SELECT 1 FROM members other JOIN members me "
        "ON me.workspace_id=other.workspace_id AND me.user_id=?2 WHERE other.user_id=u.id))",
        "ii",id,c.actor->id);
    char key[65]="", mime[16]="";
    Id backend=0;
    size_t size=0;
    if (s && sqlite3_step(s)==SQLITE_ROW) {
        snprintf(key,sizeof(key),"%s",col(s,0));
        snprintf(mime,sizeof(mime),"%s",col(s,2));
        backend=sqlite3_column_int64(s,1);
        size=(size_t)sqlite3_column_int64(s,3);
    }
    sqlite3_finalize(s);
    context_close(&c);
    if (!*key) return problem(r,404,"Avatar unavailable.");
    int fd=storage_read(bare_request_app_context(r),r,key,backend,size,NULL,0);
    if (fd<0) return problem(r,503,"Avatar storage temporarily unavailable.");
    const bare_file_options options={.content_type=mime};
    return bare_file_reply(r,fd,&options);
}

#ifdef APP_HTML
typedef struct {
    const char *id, *label, *intro;
} PreferenceTab;

static const PreferenceTab tabs[] = {
    {"profile","Profile","Choose how teammates see you in this workspace."},
    {"status","Status & availability","Share what you’re doing and set when you’re available."},
    {"notifications","Notifications","Choose which conversations can interrupt you and when."},
    {"home","Home","Choose which conversations appear in your sidebar."},
    {"navigation","Navigation","Adjust the workspace navigation rail."},
    {"appearance","Appearance","Choose the colors and typography you use across devices."},
    {"messages","Messages & media","Adjust how messages and attachments are displayed."},
    {"region","Language & region","Set your local time and how Super Simple Chat displays timestamps."},
    {"accessibility","Accessibility","Adjust the interface for readability and comfort."},
    {"reading","Mark as read","Control when conversations are marked as read."},
    {"calls","Audio & video","Choose the default for new calls."},
    {"advanced","Advanced","Adjust keyboard behavior and the message composer."}
};

bool preference_tab_exists(const char *name)
{
    for (size_t i = 0; i < sizeof(tabs) / sizeof(*tabs); ++i)
        if (!strcmp(name, tabs[i].id)) return true;
    return false;
}

static void field(Buffer *b, const char *label, const char *name, const char *value, const char *attrs)
{
    bare_html_format(b, "<label>%s<input name=\"%s\" value=\"%s\" ", label, name, value);
    html_raw(b, attrs); /* Trusted attribute literals from render_preferences. */
    bare_html_raw(b, BARE_STR("></label>"));
}

static void check(Buffer *b, const char *key, const char *label, Json *p, bool initial)
{
    bool on = item(p,key) ? flag(p,key) : initial;
    bare_html_format(b,"<label class=\"preference-check\"><input name=\"%s\" type=\"checkbox\"%s><span>%s</span></label>",
        key,on ? " checked" : "",label);
}

static void choices(Buffer *b, const char *name, const char *label, const char *value,
                    const char *const *items)
{
    bare_html_format(b,"<label>%s<select name=\"%s\" aria-label=\"%s\">",label,name,label);
    for (size_t i=0;items[i];i+=2)
        view_option(b,items[i],items[i+1], *value ? !strcmp(value,items[i]) : i==0);
    bare_html_format(b,"</select></label>");
}

static void preference_form(Buffer *b, const char *base, const char *tab, const char *action)
{
    bare_html_format(b,"<form class=\"form-stack\" data-account=\"%s\" hx-post=\"%s/account/%s?preferences=%s\">",
        action,base,action,tab);
}

static void status_editor(Buffer *b, Json *p, const char *base)
{
    Id now=(Id)time(NULL), until=val(p,"status_until");
    bool current=until>now, active=!until || current;
    bare_html_format(b,"<section class=\"preference-card\"><h3>Custom status</h3>");
    preference_form(b,base,"status","status");
    bare_html_format(b,"<div class=\"status-fields\">");
    field(b,"Emoji","emoji",active?str(p,"status_emoji"):"","maxlength=\"32\" placeholder=\"☕\"");
    field(b,"Status","status",active?str(p,"status_text"):"","maxlength=\"120\" placeholder=\"What are you up to?\"");
    bare_html_format(b,"</div><div class=\"status-suggestions\" aria-label=\"Suggested status emoji\">");
    const char *emoji[]={"💬","📅","☕","🎧","🌴","🏠","🤒"};
    const char *labels[]={"Available","In a meeting","On a break","Focusing","On vacation","Working remotely","Out sick"};
    for (size_t i=0;i<sizeof(emoji)/sizeof(*emoji);i++)
        bare_html_format(b,"<button type=\"button\" class=\"secondary\" aria-label=\"%s\" data-status-emoji=\"%s\">%s</button>",
            labels[i],emoji[i],emoji[i]);
    view_button(b,"data-do","status-emoji","secondary","smile","Browse emoji");
    bare_html_format(b,"</div>");
    choices(b,"expiry","Clear after",current?"custom":"0", (const char *const[]){"0","Never","1800","30 minutes","3600","1 hour",
        "14400","4 hours","86400","Tomorrow","604800","One week","custom","Custom date and time",NULL});
    bare_html_format(b, "<label data-status-expiration%s>Custom expiration<input name=\"expires\" type=\"datetime-local\" data-date-value=\"%lld\" %s></label>"
                        "<label class=\"preference-check\"><input name=\"snooze\" type=\"checkbox\"%s%s>"
                        "<span>Snooze notifications until my status clears</span></label>"
                        "<p class=\"setting-note\">Choose when your status clears to pause push notifications and email digests. Activity stays visible.</p>"
                        "<div class=\"preference-actions\"><button class=\"secondary\" type=\"button\" data-clear-status "
                        "hx-post=\"%s/account/status?preferences=status\">Clear status</button>"
                        "<button class=\"primary\" type=\"submit\">Save status</button></div></form></section>"
                        "<section class=\"preference-card\"><h3>Availability</h3>", current?"":" hidden", current?until:0, current?"required":"disabled", current && flag(p,"status_snooze")?" checked":"", current?"":" disabled", base);
    preference_form(b,base,"status","presence");
    choices(b,"presence","Availability",str(p,"presence"),(const char *const[]){"automatic","Automatic",
        "online","Online","away","Away","busy","Busy","offline","Appear offline",NULL});
    bare_html_format(b,"<button class=\"secondary\" type=\"submit\">Update availability</button></form></section>");
}

bare_response *preferences_view(bare_request *r)
{
    return render_preferences(r,*param(r,"key") ? param(r,"selection") : param(r,"tab"));
}

static bare_response *render_preferences(bare_request *r, const char *tab)
{
    Context c;
    if (!context_open(&c,r,false)) return problem(r,403,"Please sign in.");
    size_t selected = 0;
    for (size_t i=0;i<sizeof(tabs)/sizeof(*tabs);i++)
        if (!strcmp(tab,tabs[i].id)) selected=i;
    tab=tabs[selected].id;
    const char *key = param(r,"key");
    Id workspace = *key ?
        number(c.db,"SELECT w.id FROM workspaces w JOIN members m ON m.workspace_id=w.id WHERE w.url_key=? AND m.user_id=?",
            "si",key,c.actor->id) : preference_workspace(&c);
    if (*key && !workspace) {
        context_close(&c);
        return problem(r,403,"This page requires permission.");
    }
    Json *p=account_profile(c.db,c.actor->id,workspace);
    Json *work=rows(c.db,"SELECT name,url_key FROM workspaces WHERE id=?","i",workspace);
    context_close(&c);
    char base[40] = "", path[64] = "";
    if (workspace) {
        snprintf(base,sizeof(base),"/w/%lld",workspace);
        snprintf(path,sizeof(path),"/app/%s",str(view_row(work,0),"url_key"));
    }
    Buffer b={0};
    bare_html_format(&b,"<section class=\"wide-page preferences-page\" data-preferences=\"%s\" hx-target:inherited=\"#panel-page\" "
        "hx-swap:inherited=\"innerHTML\"><header class=\"panel-heading\"><h1 tabindex=\"-1\">Preferences</h1>",tab);
    if (workspace) {
        bare_html_format(&b, "<p>You’re editing preferences for %s.</p>", str(view_row(work,0),"name"));
    }
    json_object_put(work);
    bare_html_format(&b,"</header><div class=\"preferences-layout\"><nav class=\"preference-tabs\" aria-label=\"Preferences sections\">");
    for (size_t i=0;i<sizeof(tabs)/sizeof(*tabs);i++) {
        const char *id = tabs[i].id;
        bare_html_format(&b,"<a href=\"");
        if (*path) bare_html_format(&b,"%s/preferences/%s",path,id);
        else bare_html_format(&b,"/?view=preferences&amp;tab=%s",id);
        bare_html_format(&b,"\" hx-get=\"%s/preferences/%s\" data-preference-tab=\"%s\"",path,id,id);
        bare_html_attr(&b,"aria-current",i==selected?"page":NULL);
        bare_html_format(&b,">%s</a>",tabs[i].label);
    }
    bare_html_format(&b,"</nav><div class=\"preference-content\"><h2>%s</h2><p>%s</p>",tabs[selected].label,tabs[selected].intro);
    if (!strcmp(tab,"profile")) {
        bare_html_format(&b,"<section class=\"preference-card\"><div class=\"profile-photo\">");
        view_avatar(&b,p,person_presence(p,"seen"));
        bare_html_format(&b,"<div><b>Profile photo</b><p>PNG, JPEG or WebP · up to 4 MiB</p></div>"
            "<div class=\"profile-photo-actions\" hx-target:inherited=\"closest .profile-photo\" hx-select:inherited=\".profile-photo\" hx-swap:inherited=\"outerHTML\">"
            "<label class=\"secondary photo-upload\">Upload photo<input data-avatar-upload type=\"file\" "
            "name=\"avatar\" hx-post=\"%s/profile/avatar?preferences=profile\" hx-trigger=\"change\" accept=\"image/png,image/jpeg,image/webp\"></label>",base);
        if (val(p,"avatar_version"))
            bare_html_format(&b,"<button type=\"button\" class=\"secondary\" data-avatar-remove hx-post=\"%s/account/avatar-remove?preferences=profile\">Remove</button>",base);
        bare_html_format(&b,"</div></div>");
        preference_form(&b,base,"profile","profile");
        bare_html_format(&b,"<div class=\"profile-name-fields\">");
        field(&b,"First name","first_name",*str(p,"first_name") ? str(p,"first_name") : str(p,"name"),"required maxlength=\"80\"");
        field(&b,"Last name","last_name",str(p,"last_name"),"maxlength=\"80\"");
        bare_html_format(&b,"</div>");
        field(&b,"Display name","display_name",str(p,"display_name"),"maxlength=\"80\"");
        field(&b,"Job title","job_title",str(p,"job_title"),"maxlength=\"100\"");
        bare_html_format(&b,"<div class=\"profile-name-fields\">");
        field(&b,"Pronouns","pronouns",str(p,"pronouns"),"maxlength=\"48\" placeholder=\"Optional\"");
        field(&b,"Location","location",str(p,"location"),"maxlength=\"100\" placeholder=\"Optional\"");
        const char *bio=str(p,"bio");
        Buffer plain={0};
        size_t bio_length=profile_bio_length(bio,&plain);
        bare_html_format(&b,"</div><div class=\"profile-bio\"><label for=\"profile-bio\">About me</label>"
            "<textarea id=\"profile-bio\" name=\"bio\" rows=\"4\" maxlength=\"%d\" aria-describedby=\"profile-bio-hint\" "
            "placeholder=\"Tell your teammates a little about yourself\"",PROFILE_BIO_LIMIT);
        if (plain.data && strcmp(plain.data,bio)) {
            bare_html_format(&b, " data-bio-tokens=\"%s\"", bio);
        }
        bare_html_format(&b, ">%s", plain.data ? plain.data : bio);
        clear(&plain);
        bare_html_format(&b, "</textarea><div class=\"profile-bio-footer\"><span id=\"profile-bio-hint\">Use @ to mention a teammate.</span>"
                             "<span data-bio-count>%zu / %d</span></div></div>"
                             "<div class=\"preference-actions\"><button class=\"primary\" type=\"submit\">Save profile</button></div></form></section>", bio_length, PROFILE_BIO_LIMIT);
    } else if (!strcmp(tab,"status")) {
        status_editor(&b,p,base);
    } else {
        bare_html_format(&b,"<section class=\"preference-card\">");
        preference_form(&b,base,tab,tab);
        if (!strcmp(tab,"notifications")) {
            choices(&b,"notify","Notify me about",str(p,"notify"),(const char *const[]){"mentions",
                "Direct messages, mentions, and followed threads","all","All messages in conversations I’ve joined","nothing","Nothing",NULL});
            check(&b,"push","Send push notifications to subscribed devices",p,true);
            check(&b,"show_preview","Include message previews in push notifications",p,false);
            check(&b,"email_digest","Send a daily email digest of unread activity",p,true);
            field(&b,"Digest delivery time","digest_time",*str(p,"digest_time") ? str(p,"digest_time") : "09:00","type=\"time\" required");
            field(&b,"Digest timezone (IANA)","timezone",*str(p,"digest_timezone") ? str(p,"digest_timezone") : "UTC","required maxlength=\"96\"");
            bare_html_format(&b,"<label>Pause delivery until<input name=\"pause\" type=\"datetime-local\" data-date-value=\"%lld\"></label>",val(p,"paused_until"));
        } else if (!strcmp(tab,"appearance")) {
            choices(&b,"theme","Color scheme",str(p,"theme"),(const char *const[]){"device","Default","system","Match system","light","Light","dark","Dark",NULL});
            bare_html_format(&b,"<fieldset class=\"palette-field\"><legend>Color palette</legend>"
                    "<label class=\"palette-option\"><input type=\"radio\" name=\"accent\" value=\"workspace\"%s>"
                    "<span class=\"palette-swatch workspace-swatch\"></span>Workspace default</label>",
                !strcmp(str(p,"accent"),"workspace")?" checked":"");
            for (size_t i = 0; i < chat_palette_count; i++)
                bare_html_format(&b, "<label class=\"palette-option\"><input type=\"radio\" name=\"accent\" value=\"%s\"%s>"
                        "<span class=\"palette-swatch\" data-swatch=\"%s\"></span>%s</label>",
                    chat_palettes[i][0], !strcmp(str(p,"accent"),chat_palettes[i][0])?" checked":"",
                    chat_palettes[i][0], chat_palettes[i][1]);
            bare_html_format(&b,"</fieldset>");
            check(&b,"gradient","Add a subtle gradient to the workspace header and sidebar",p,false);
            const char *font = str(p,"font");
            choices(&b,"font","Font",!strcmp(font,"default") ? "geist" : font,
                    (const char *const[]){"geist","Geist and Geist Mono","classic","Inter and Manrope",NULL});
            choices(&b,"corner_radius","Corner radius",str(p,"corner_radius"),(const char *const[]){
                "square","Square","small","Small","medium","Medium","large","Large","full","Fully rounded",NULL});
        } else if (!strcmp(tab,"messages")) {
            choices(&b,"message_size","Message text size",str(p,"message_size"),(const char *const[]){
                "standard","Standard","small","Small","large","Large","extra-large","Extra large",NULL});
            choices(&b,"message_time","Message timestamps",str(p,"message_time"),(const char *const[]){
                "clock","Clock time","relative","Relative time",NULL});
            check(&b,"show_display","Prefer display names throughout Super Simple Chat",p,false);
            check(&b,"compact","Use compact spacing between messages",p,false);
            check(&b,"previews","Show image previews in conversations",p,true);
            check(&b,"link_previews","Automatically preview links in conversations",p,true);
            bare_html_format(&b,"<fieldset class=\"reaction-preferences\"><legend>Quick reactions</legend>");
            check(&b,"quick_reactions","Show three favorite emoji on message actions",p,true);
            bare_html_format(&b,"<div class=\"reaction-preference-options\">");
            const char *keys[]={"reaction_1","reaction_2","reaction_3"}, *defaults[]={"👍","✅","👀"};
            for (size_t i=0;i<3;i++) {
                const char *emoji=str(p,keys[i]);
                if (!*emoji) emoji=defaults[i];
                bare_html_format(&b, "<input type=\"hidden\" name=\"%s\" value=\"%s"
                                     "\"><button class=\"secondary\" type=\"button\" data-do=\"preference-emoji\" data-preference-emoji=\"%s\" "
                                     "aria-label=\"Choose quick reaction %zu\" aria-haspopup=\"dialog\"><span>%s"
                                     "</span><small>Emoji %zu</small></button>", keys[i], emoji, keys[i], i+1, emoji, i+1);
            }
            bare_html_format(&b,"</div></fieldset>");
        } else if (!strcmp(tab,"home")) {
            check(&b,"unread_only","Show only unread conversations and the current conversation",p,false);
        } else if (!strcmp(tab,"navigation")) {
            check(&b,"rail_labels","Show labels in the workspace navigation rail",p,true);
        } else if (!strcmp(tab,"region")) {
            field(&b,"Time zone (IANA)","timezone",*str(p,"timezone") ? str(p,"timezone") : "UTC","required maxlength=\"96\"");
            bare_html_format(&b,"<label class=\"preference-check\"><input name=\"auto_timezone\" type=\"checkbox\"%s><span>Detect time zone automatically</span></label>",
                flag(p,"timezone_manual")?"":" checked");
            choices(&b,"clock","Time format",str(p,"clock"),(const char *const[]){"locale","Browser default","12","12-hour","24","24-hour",NULL});
        } else if (!strcmp(tab,"accessibility")) {
            check(&b,"reduced_motion","Reduce animation",p,false);
            check(&b,"high_contrast","Strengthen interface borders and secondary text",p,false);
        } else if (!strcmp(tab,"reading")) {
            check(&b,"mark_read","Mark conversations as read when I open them",p,true);
        } else if (!strcmp(tab,"calls")) {
            choices(&b,"call_mode","Default call type",str(p,"call_mode"),(const char *const[]){"video","Video","voice","Voice",NULL});
            field(&b,"Status during calls","call_status",str(p,"call_status"),"maxlength=\"120\" placeholder=\"In a call\"");
            field(&b,"Emoji during calls","call_emoji",str(p,"call_emoji"),"maxlength=\"32\" placeholder=\"📞\"");
            bare_html_format(&b,"<p class=\"form-caption\">Your regular status returns when you leave the call.</p>");
        } else {
            check(&b,"send_enter","Press Enter to send messages",p,true);
            check(&b,"format_toolbar","Show the formatting toolbar above message fields",p,true);
            check(&b,"timezone_warning","Warn when it’s outside a direct-message recipient’s local working hours",p,true);
        }
        bare_html_format(&b,"<div class=\"preference-actions\"><button class=\"primary\" type=\"submit\">Save preferences</button></div></form></section>");
        if (!strcmp(tab,"notifications"))
            bare_html_format(&b,"<section class=\"preference-card\"><h3>This device</h3><p>On iPhone or iPad, install Super Simple Chat on your Home Screen first.</p>"
                "<p data-push-status role=\"status\">Checking push availability…</p>"
                "<div class=\"preference-actions\"><button type=\"button\" class=\"secondary\" data-push=\"off\" disabled>Disable push here</button>"
                "<button type=\"button\" class=\"primary\" data-push=\"on\" disabled>Enable push here</button></div></section>");
        if (!strcmp(tab,"advanced")) bare_html_format(&b,"<div data-outbox></div>");
    }
    bare_html_format(&b,"</div></div></section>");
    json_object_put(p);
    return html(r,&b,200);
}
#endif
