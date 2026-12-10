#include "chat.h"
#include "contracts.gen.h"
#ifdef APP_HTML
#include "views.h"
#endif
#include <stdio.h>
#include <string.h>

static Id bot_actor(sqlite3 *db, bare_request *r, Id workspace)
{
    bare_str auth=bare_request_header(r,"Authorization");
    char digest[65];
    if (auth.len!=71 || memcmp(auth.data,"Bearer ",7) ||
        !bare_secret_digest((bare_str){auth.data+7,64},digest)) return 0;
    return number(db,"SELECT user_id FROM bots WHERE token_hash=? AND workspace_id=? AND enabled=1",
        "si",digest,workspace);
}

bare_response *bot_channels(bare_request *r)
{
    sqlite3 *db=request_db(r,false);
    if (!db) return problem(r,503,"Bot API temporarily unavailable.");
    Id ws=integer(param(r,"workspace")), user=bot_actor(db,r,ws);
    if (!user) {
        request_close(r);
        return problem(r,401,"A valid workspace bot token is required.");
    }
    Id after=integer(query(r,"after"));
    Json *out=json_object_new_object();
    add(out,"channels",rows(db,"SELECT c.id,c.name,c.topic,c.kind,c.archived FROM bots b JOIN bot_channels bc ON "
        "bc.bot_id=b.id JOIN channels c ON c.id=bc.channel_id WHERE b.user_id=? AND c.workspace_id=? "
        "AND c.id>? ORDER BY c.id LIMIT 100","iii",user,ws,after));
    request_close(r);
    return reply(r,out,200);
}

bare_response *bot_messages(bare_request *r)
{
    bool write=bare_request_method(r)==BARE_POST;
    sqlite3 *db=request_db(r,write);
    if (!db) return problem(r,503,"Bot API temporarily unavailable.");
    Id ws=integer(param(r,"workspace")), channel=integer(param(r,"channel")), user=bot_actor(db,r,ws);
    if (!user) {
        request_close(r);
        return problem(r,401,"A valid workspace bot token is required.");
    }
    if (!number(db,"SELECT 1 FROM bots b JOIN bot_channels bc ON bc.bot_id=b.id JOIN channels c ON c.id=bc.channel_id "
        "WHERE b.user_id=? AND c.id=? AND c.workspace_id=? AND c.kind<>'dm'","iii",user,channel,ws)) {
        request_close(r);
        return problem(r,404,"This bot has no access to the conversation.");
    }
    if (!write) {
        Id after=integer(query(r,"after")), before=integer(query(r,"before"));
        Json *out=json_object_new_object();
        const char *base="SELECT m.id,CASE WHEN m.deleted_at IS NOT NULL THEN 'Message deleted' "
            "ELSE coalesce(nullif(m.source_body,''),m.body) END body,m.created,m.user_id,m.thread_id,m.quote_id,"
            "coalesce(m.original_author,nullif(u.display_name,''),u.name,'Former teammate') author "
            "FROM messages m LEFT JOIN users u ON u.id=m.user_id "
            "WHERE m.channel_id=? AND m.id>? AND m.id<? ORDER BY m.id %s LIMIT 100";
        char statement[512];
        snprintf(statement,sizeof(statement),base,after?"ASC":"DESC");
        add(out,"messages",rows(db,statement,"iii",channel,after,before>0?before:9223372036854775807LL));
        request_close(r);
        return reply(r,out,200);
    }
    bot_post_input p;
    if (bot_post_input_bind(r,&p)!=BARE_OK) {
        request_close(r);
        return problem(r,422,"Check the message fields.");
    }
    Actor actor={.id=user};
    Context c={.db=db,.req=r,.actor=&actor,.workspace=ws,.channel=channel};
    const char *body=request_string(r,p.text), *nonce=request_string(r,p.nonce);
    Id id=insert_message(&c,body,p.quote,p.thread,nonce);
    bool allowed=id || channel_post_allowed(db,channel,user);
    bool locked=!id && thread_locked(db,channel,p.thread);
    bool sent=id && request_commit(r);
    request_close(r);
    if (!allowed) return problem(r,403,"This bot does not have permission to post in this channel.");
    if (locked) return problem(r,409,"This thread is locked.");
    if (!sent) return problem(r,422,"The message could not be posted.");
    Json *out=json_object_new_object();
    add_int(out,"id",id);
    return reply(r,out,201);
}

bare_response *bot_manage(bare_request *r)
{
    Context c;
    bool write=bare_request_method(r)==BARE_POST;
    bot_action_input p;
    if (write && bot_action_input_bind(r,&p)!=BARE_OK) return problem(r,422,"The bot action could not be applied.");
    if (!context_open(&c,r,write)) return problem(r,403,"Workspace administration is required.");
    if (!admin(&c)) {
        context_close(&c);
        return problem(r,403,"Workspace administration is required.");
    }
    if (!write) {
        Json *out=json_object_new_object();
        add(out,"bots",rows(c.db,"SELECT b.id,u.name,b.enabled,b.created FROM bots b JOIN users u ON u.id=b.user_id "
            "WHERE b.workspace_id=? AND b.id>? ORDER BY b.id LIMIT 100","ii",c.workspace,integer(query(r,"after"))));
        add(out,"grants",rows(c.db,"SELECT b.id bot,c.id channel,c.name FROM bots b JOIN bot_channels bc ON bc.bot_id=b.id "
            "JOIN channels c ON c.id=bc.channel_id JOIN members m ON m.workspace_id=c.workspace_id AND m.user_id=? "
            "LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=m.user_id WHERE b.workspace_id=? "
            "AND b.id=? AND (cm.user_id IS NOT NULL OR c.kind='public' OR c.members_only=0) "
            "ORDER BY c.id LIMIT 100","iii",c.actor->id,c.workspace,integer(query(r,"bot"))));
        if (!strcmp(query(r,"data"),"1")) {
            Id id=integer(query(r,"bot"));
            if (id) {
                Json *bots=rows(c.db,"SELECT u.name,b.enabled FROM bots b JOIN users u ON u.id=b.user_id "
                    "WHERE b.workspace_id=? AND b.id=?","ii",c.workspace,id);
                Json *selected=json_object_array_get_idx(bots,0);
                if (!selected) {
                    json_object_put(bots);
                    json_object_put(out);
                    context_close(&c);
                    return problem(r,404,"Bot unavailable.");
                }
                add(out,"selected",json_object_get(selected));
                json_object_put(bots);
                add(out,"channels",rows(c.db,"SELECT c.id,c.name FROM channels c LEFT JOIN channel_members cm "
                    "ON cm.channel_id=c.id AND cm.user_id=? WHERE c.workspace_id=? AND c.kind<>'dm' AND c.archived IS NULL "
                    "AND (c.members_only=0 OR cm.user_id IS NOT NULL) AND NOT EXISTS "
                    "(SELECT 1 FROM bot_channels WHERE bot_id=? AND channel_id=c.id) ORDER BY c.name",
                    "iii",c.actor->id,c.workspace,id));
            }
        }
#ifdef APP_HTML
        if (!strcmp(query(r,"fragment"),"1")) {
            Buffer b={0};
            Id selected=integer(query(r,"bot")), cursor=integer(query(r,"after"));
            Json *bots=item(out,"bots"), *grants=item(out,"grants");
            bare_html_format(&b,"<section class=\"wide-page bots-page\">");
            if (!selected) {
                bare_html_format(&b,"<a href=\"/app/%s/settings/apps\" class=\"profile-directory-link\" "
                    "data-do=\"workspace-integrations\"><i class=\"icon i-arrow-left\" aria-hidden=\"true\"></i> Integrations</a>"
                    "<header class=\"panel-heading\"><h1 tabindex=\"-1\">Workspace bots</h1>"
                    "<button type=\"button\" class=\"primary\" data-bot-action=\"new\"><i class=\"icon i-plus\" aria-hidden=\"true\"></i>"
                    " Create bot</button></header><div class=\"feature-list\">",c.workspace_key);
                for (size_t i=0;i<view_count(bots);i++) {
                    Json *bot=view_row(bots,i);
                    Id id=val(bot,"id");
                    bare_html_format(&b,"<article class=\"feature-row\"><span class=\"directory-channel-icon\">");
                    view_icon(&b,"circle-dot");
                    bare_html_format(&b, "</span><div class=\"bot-name\"><strong>%s"
                                         "</strong><small>%s</small></div><a class=\"secondary\" href=\"/app/%s/settings/bots?bot=%lld", str(bot,"name"), flag(bot,"enabled")?"Enabled":"Disabled", c.workspace_key, id);
                    if (cursor) bare_html_format(&b,"&amp;after=%lld",cursor);
                    bare_html_format(&b,"\" data-bot-select=\"%lld\">Manage</a></article>",id);
                }
                if (!view_count(bots)) bare_html_format(&b,"<p class=\"feature-empty\">No bots on this page.</p>");
                if (cursor) bare_html_format(&b,"<button class=\"secondary\" data-bot-after=\"0\">First page</button>");
                if (view_count(bots)==100) bare_html_format(&b,"<button class=\"secondary\" data-bot-after=\"%lld\">Next page</button>",
                    val(view_row(bots,99),"id"));
                bare_html_format(&b,"</div>");
            } else {
                Json *bot=rows(c.db,"SELECT u.name,b.enabled FROM bots b JOIN users u ON u.id=b.user_id "
                    "WHERE b.workspace_id=? AND b.id=?","ii",c.workspace,selected);
                Json *entry=view_row(bot,0);
                if (!entry) {
                    json_object_put(bot);
                    context_close(&c);
                    json_object_put(out);
                    clear(&b);
                    return problem(r,404,"Bot unavailable.");
                }
                bool enabled=flag(entry,"enabled");
                bare_html_format(&b,"<a href=\"/app/%s/settings/bots",c.workspace_key);
                if (cursor) bare_html_format(&b,"?after=%lld",cursor);
                bare_html_format(&b,"\" class=\"profile-directory-link\" data-bot-select=\"0\">");
                view_icon(&b,"arrow-left");
                bare_html_format(&b, " Workspace bots</a><header class=\"panel-heading\"><h1 tabindex=\"-1\">%s", str(entry,"name"));
                json_object_put(bot);
                bare_html_format(&b,"</h1></header><section class=\"preference-card bot-detail\"><h2>Bot token</h2>"
                    "<p>%s</p><div class=\"bot-actions\"><button type=\"button\" class=\"secondary\" data-bot-action=\"rotate\" "
                    "data-bot-id=\"%lld\">%s</button>",enabled?"Enabled. The token can read and send messages in the channels below.":
                    "Disabled. Create a new token to restore access.",selected,enabled?"Rotate token":"Create new token");
                if (enabled) bare_html_format(&b,"<button type=\"button\" class=\"danger-button\" data-bot-action=\"disable\" data-bot-id=\"%lld\">Disable token</button>",selected);
                bare_html_format(&b,"</div></section><section class=\"preference-card bot-detail\"><h2>Channel access</h2>");
                Json *channels=rows(c.db,"SELECT c.id,c.name FROM channels c LEFT JOIN channel_members cm "
                    "ON cm.channel_id=c.id AND cm.user_id=? WHERE c.workspace_id=? AND c.kind<>'dm' AND c.archived IS NULL "
                    "AND (c.members_only=0 OR cm.user_id IS NOT NULL) AND NOT EXISTS "
                    "(SELECT 1 FROM bot_channels WHERE bot_id=? AND channel_id=c.id) ORDER BY c.name",
                    "iii",c.actor->id,c.workspace,selected);
                if (view_count(channels)) {
                    bare_html_format(&b,"<form class=\"bot-grant form-stack\" data-bot-form=\"grant\" data-bot-id=\"%lld\">"
                        "<label>Channel<select name=\"channel\" aria-label=\"Channel\" required><option value=\"\">Choose a channel</option>",selected);
                    for (size_t i=0;i<view_count(channels);i++) {
                        Json *ch=view_row(channels,i);
                        bare_html_format(&b, "<option value=\"%lld\">#%s</option>", val(ch,"id"), str(ch,"name"));
                    }
                    bare_html_format(&b,"</select></label><button class=\"primary\">Grant access</button></form>");
                } else bare_html_format(&b,"<p>No additional channels available to grant.</p>");
                json_object_put(channels);
                bare_html_format(&b,"<div class=\"feature-list\">");
                for (size_t i=0;i<view_count(grants);i++) {
                    Json *ch=view_row(grants,i);
                    bare_html_format(&b, "<article class=\"feature-row\"><strong>#%s"
                                         "</strong><button class=\"secondary\" data-bot-action=\"revoke\" data-bot-id=\"%lld\" data-bot-channel=\"%lld\">Revoke</button></article>", str(ch,"name"), selected, val(ch,"channel"));
                }
                if (!view_count(grants)) bare_html_format(&b,"<p class=\"feature-empty\">No channels granted.</p>");
                bare_html_format(&b,"</div></section>");
            }
            bare_html_format(&b,"</section>");
            context_close(&c);
            json_object_put(out);
            return html(r,&b,200);
        }
#endif
        context_close(&c);
        return reply(r,out,200);
    }
    Id bot=p.id, channel=p.channel, ws=c.workspace, actual=0;
    const char *action=request_string(r,p.action), *name=request_string(r,p.name);
    bool success=false;
    char token[65]="", digest[65], email[96];
    if (!strcmp(action,"create") && name_ok(name,80) && !strpbrk(name,"\r\n") && random_hex(token,32)) {
        sha(token,digest);
        snprintf(email,sizeof(email),"bot-%s@chat.invalid",digest);
        if (run_sql(c.db,"INSERT INTO users(email,name,initials) VALUES(?,?,'BOT')","ss",email,name)) {
            Id user=sqlite3_last_insert_rowid(c.db);
            success=run_sql(c.db,"INSERT INTO bots(workspace_id,user_id,token_hash) VALUES(?,?,?)","iis",ws,user,digest);
            if (success) bot=sqlite3_last_insert_rowid(c.db);
        }
    } else if (number(c.db,"SELECT id FROM bots WHERE workspace_id=? AND id=?","ii",ws,bot)) {
        if (!strcmp(action,"rotate") && random_hex(token,32)) {
            sha(token,digest);
            success=run_sql(c.db,"UPDATE bots SET token_hash=?,enabled=1 WHERE id=?","si",digest,bot);
        } else if (!strcmp(action,"disable")) {
            success=run_sql(c.db,"UPDATE bots SET enabled=0 WHERE id=?","i",bot);
        } else if (channel_access(c.db,channel,c.actor->id,&actual,NULL) && actual==ws &&
            number(c.db,"SELECT 1 FROM channels WHERE id=? AND kind<>'dm'","i",channel)) {
            if (!strcmp(action,"grant"))
                success=run_sql(c.db,"INSERT OR IGNORE INTO bot_channels VALUES(?,?)","ii",bot,channel);
            else if (!strcmp(action,"revoke"))
                success=run_sql(c.db,"DELETE FROM bot_channels WHERE bot_id=? AND channel_id=?","ii",bot,channel);
        }
    }
    if (success) {
        char detail[100];
        snprintf(detail,sizeof(detail),"Bot %lld · %s · channel %lld",bot,action,channel);
        audit(c.db,ws,c.actor->id,"bot.changed",detail);
        success=context_commit(&c);
    }
    context_close(&c);
    if (!success) return problem(r,422,"The bot action could not be applied.");
    Json *out=json_object_new_object();
    add_int(out,"id",bot);
    if (*token) add_text(out,"token",token);
    return reply(r,out,200);
}
