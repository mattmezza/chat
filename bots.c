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
    sqlite3 *db=chat_db(bare_request_app_context(r));
    if (!db) return problem(r,503,"Bot API temporarily unavailable.");
    Id ws=integer(param(r,"workspace")), user=bot_actor(db,r,ws);
    if (!user) {
        sqlite3_close(db);
        return problem(r,401,"A valid workspace bot token is required.");
    }
    Id after=integer(query(r,"after"));
    Json *out=json_object_new_object();
    add(out,"channels",rows(db,"SELECT c.id,c.name,c.topic,c.kind,c.archived FROM bots b JOIN bot_channels bc ON "
        "bc.bot_id=b.id JOIN channels c ON c.id=bc.channel_id WHERE b.user_id=? AND c.workspace_id=? "
        "AND c.id>? ORDER BY c.id LIMIT 100","iii",user,ws,after));
    sqlite3_close(db);
    return reply(r,out,200);
}

bare_response *bot_messages(bare_request *r)
{
    bool write=bare_request_method(r)==BARE_POST;
    sqlite3 *db=chat_db(bare_request_app_context(r));
    if (!db || !run_sql(db,write?"BEGIN IMMEDIATE":"BEGIN","")) {
        sqlite3_close(db);
        return problem(r,503,"Bot API temporarily unavailable.");
    }
    Id ws=integer(param(r,"workspace")), channel=integer(param(r,"channel")), user=bot_actor(db,r,ws);
    if (!user) {
        sqlite3_close(db);
        return problem(r,401,"A valid workspace bot token is required.");
    }
    if (!number(db,"SELECT 1 FROM bots b JOIN bot_channels bc ON bc.bot_id=b.id JOIN channels c ON c.id=bc.channel_id "
        "WHERE b.user_id=? AND c.id=? AND c.workspace_id=? AND c.kind<>'dm'","iii",user,channel,ws)) {
        sqlite3_close(db);
        return problem(r,404,"This bot has no access to the conversation.");
    }
    if (!write) {
        Id after=integer(query(r,"after")), before=integer(query(r,"before"));
        Json *out=json_object_new_object();
        const char *base="SELECT m.id,coalesce(nullif(m.source_body,''),m.body) body,m.created,m.user_id,m.thread_id,m.quote_id,"
            "coalesce(m.original_author,nullif(u.display_name,''),u.name,'Former teammate') author "
            "FROM messages m LEFT JOIN users u ON u.id=m.user_id "
            "WHERE m.channel_id=? AND m.id>? AND m.id<? ORDER BY m.id %s LIMIT 100";
        char statement[420];
        snprintf(statement,sizeof(statement),base,after?"ASC":"DESC");
        add(out,"messages",rows(db,statement,"iii",channel,after,before>0?before:9223372036854775807LL));
        sqlite3_close(db);
        return reply(r,out,200);
    }
    bot_post_input p;
    if (bot_post_input_bind(r,&p)!=BARE_OK) {
        sqlite3_close(db);
        return problem(r,422,"Check the message fields.");
    }
    Actor actor={.id=user};
    Context c={.db=db,.req=r,.actor=&actor,.workspace=ws,.channel=channel};
    const char *body=request_string(r,p.text), *nonce=request_string(r,p.nonce);
    Id id=insert_message(&c,body,p.quote,p.thread,nonce);
    bool sent=id && run_sql(db,"COMMIT","");
    sqlite3_close(db);
    if (!sent) return problem(r,422,"The message could not be posted.");
    Json *out=json_object_new_object();
    add_int(out,"id",id);
    return reply(r,out,201);
}

bare_response *bot_manage(bare_request *r)
{
    Context c;
    bool write=bare_request_method(r)==BARE_POST;
    if (!context_open(&c,r,write)) return problem(r,403,"Workspace administration is required.");
    if (!admin(&c)) {
        sqlite3_close(c.db);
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
#ifdef APP_HTML
        if (!strcmp(query(r,"fragment"),"1")) {
            Buffer b={0};
            Id selected=integer(query(r,"bot")), cursor=integer(query(r,"after"));
            Json *bots=item(out,"bots"), *grants=item(out,"grants");
            buf(&b,"<section class=\"wide-page\"><a href=\"/?w=%lld&amp;view=settings&amp;tab=apps\" class=\"profile-directory-link\" "
                "data-do=\"workspace-integrations\"><i class=\"icon i-arrow-left\" aria-hidden=\"true\"></i> Integrations</a>"
                "<header class=\"panel-heading\"><h1 tabindex=\"-1\">Workspace bots</h1></header>"
                "<section class=\"preference-card\"><form class=\"form-stack\" data-bot-form=\"create\">"
                "<label>Bot name<input name=\"name\" maxlength=\"80\" required></label>"
                "<div class=\"preference-actions\"><button class=\"primary\">Create bot</button></div></form></section>"
                "<div class=\"feature-list\">",c.workspace);
            for (size_t i=0;i<view_count(bots);i++) {
                Json *bot=view_row(bots,i);
                Id id=val(bot,"id");
                buf(&b,"<article class=\"feature-row\"><div><strong>");
                escape(&b,str(bot,"name"));
                buf(&b,"</strong><small>%s</small></div><button class=\"secondary\" data-bot-select=\"%lld\">Manage</button></article>",
                    flag(bot,"enabled")?"Enabled":"Disabled",id);
            }
            if (!view_count(bots)) buf(&b,"<p class=\"feature-empty\">No bots on this page.</p>");
            if (cursor) buf(&b,"<button class=\"secondary\" data-bot-after=\"0\">First page</button>");
            if (view_count(bots)==100) buf(&b,"<button class=\"secondary\" data-bot-after=\"%lld\">Next page</button>",
                val(view_row(bots,99),"id"));
            buf(&b,"</div>");
            if (selected && number(c.db,"SELECT id FROM bots WHERE workspace_id=? AND id=?","ii",c.workspace,selected)) {
                Json *bot=rows(c.db,"SELECT u.name FROM bots b JOIN users u ON u.id=b.user_id WHERE b.id=?","i",selected);
                buf(&b,"<section class=\"preference-card bot-detail\"><h2>");
                escape(&b,str(view_row(bot,0),"name"));
                json_object_put(bot);
                buf(&b,"</h2><p>Bots can read and send messages in channels you grant below.</p>"
                    "<div class=\"preference-actions\"><button type=\"button\" class=\"secondary\" data-bot-action=\"rotate\" data-bot-id=\"%lld\">Rotate token</button>"
                    "<button type=\"button\" class=\"secondary\" data-bot-action=\"disable\" data-bot-id=\"%lld\">Disable token</button></div>"
                    "<form class=\"form-stack\" data-bot-form=\"grant\" data-bot-id=\"%lld\"><label>Channel<select name=\"channel\" required>"
                    "<option value=\"\">Choose a channel</option>",selected,selected,selected);
                Json *channels=rows(c.db,"SELECT c.id,c.name FROM channels c LEFT JOIN channel_members cm "
                    "ON cm.channel_id=c.id AND cm.user_id=? WHERE c.workspace_id=? AND c.kind<>'dm' AND c.archived IS NULL "
                    "AND (c.members_only=0 OR cm.user_id IS NOT NULL) ORDER BY c.name","ii",c.actor->id,c.workspace);
                for (size_t i=0;i<view_count(channels);i++) {
                    Json *ch=view_row(channels,i);
                    buf(&b,"<option value=\"%lld\">#",val(ch,"id"));
                    escape(&b,str(ch,"name"));
                    buf(&b,"</option>");
                }
                json_object_put(channels);
                buf(&b,"</select></label><div class=\"preference-actions\"><button class=\"primary\">Grant access</button></div></form>"
                    "<div class=\"feature-list\">");
                for (size_t i=0;i<view_count(grants);i++) {
                    Json *ch=view_row(grants,i);
                    buf(&b,"<article class=\"feature-row\"><strong>#");
                    escape(&b,str(ch,"name"));
                    buf(&b,"</strong><button class=\"secondary\" data-bot-action=\"revoke\" data-bot-id=\"%lld\" data-bot-channel=\"%lld\">Revoke</button></article>",
                        selected,val(ch,"channel"));
                }
                if (!view_count(grants)) buf(&b,"<p class=\"feature-empty\">No channels granted.</p>");
                buf(&b,"</div></section>");
            }
            buf(&b,"</section>");
            sqlite3_close(c.db);
            json_object_put(out);
            return html(r,&b,200);
        }
#endif
        sqlite3_close(c.db);
        return reply(r,out,200);
    }
    Json *p=read_json(bare_request_body(r));
    Id bot=val(p,"id"), channel=val(p,"channel"), ws=c.workspace, actual=0;
    const char *action=str(p,"action"), *name=str(p,"name");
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
        success=run_sql(c.db,"COMMIT","");
    }
    json_object_put(p);
    sqlite3_close(c.db);
    if (!success) return problem(r,422,"The bot action could not be applied.");
    Json *out=json_object_new_object();
    add_int(out,"id",bot);
    if (*token) add_text(out,"token",token);
    return reply(r,out,200);
}
