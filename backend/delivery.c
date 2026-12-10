#include "chat.h"
#include "bare_mail.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *env(const char *key)
{
    const char *value=getenv(key);
    return value && *value ? value : NULL;
}

static bare_str bytes(const char *s) { return (bare_str){s,strlen(s)}; }

static bool digest_render_send(const app_state *app, Json *profile, Id count, const char *workspace)
{
    const char *from=env("CHAT_MAIL_FROM"), *to=str(profile,"email");
    const bare_curl_endpoint connection={.endpoint=env("CHAT_SMTP_URL"),.username=env("CHAT_SMTP_USER"),
        .password=env("CHAT_SMTP_PASSWORD"),.ca_file=env("CHAT_SMTP_CA_FILE"),.timeout_ms=3000};
    bare_mail_driver driver;
    if (!connection.endpoint || !from || !bare_mail_address(bytes(from)) ||
        !bare_mail_address(bytes(to)) || bare_curl_smtp(&connection,&driver)!=BARE_OK) return false;
    char total[24], url[512];
    if (count>=101) snprintf(total,sizeof(total),"100+");
    else snprintf(total,sizeof(total),"%lld",count);
    int length=snprintf(url,sizeof(url),"%s/app/%s/activity",app->origin && *app->origin ? app->origin : "http://127.0.0.1:8080",workspace);
    if (length<0 || (size_t)length>=sizeof(url)) return false;
    const bare_mail_template template={
        .subject=BARE_STR("Your Super Simple Chat activity digest"),
        .text=BARE_STR("Hi {{name}},\n\nHere’s your daily Super Simple Chat digest. You have {{count}} unread activity items. "
            "Open Super Simple Chat to view your mentions, direct messages and followed threads.\n{{url}}\n\n"
            "You can change your email delivery settings in Preferences → Notifications.\n"),
        .html=BARE_STR("<!doctype html><html lang=\"en\"><meta charset=\"utf-8\"><body style=\"margin:0;background:#f4effb;"
            "font:16px/1.6 system-ui,sans-serif;color:#262034\"><table role=\"presentation\" width=\"100%\"><tr><td align=\"center\" "
            "style=\"padding:32px 12px\"><table role=\"presentation\" width=\"100%\" style=\"max-width:560px;background:white;"
            "border-radius:16px;border:1px solid #e1dbe9\"><tr><td style=\"background:#251641;color:white;padding:18px 28px;"
            "border-radius:16px 16px 0 0;font-size:22px;font-weight:bold\">Super Simple Chat</td></tr><tr><td style=\"padding:24px 28px\">"
            "<h1 style=\"margin:0 0 12px;font-size:27px\">Your daily activity</h1><p>Hi {{name}},</p><p>You have <strong>{{count}}"
            " unread activity items</strong>. Open Super Simple Chat to see your mentions, direct messages and followed threads.</p>"
            "<p style=\"margin:28px 0\"><a href=\"{{url}}\" style=\"padding:12px 18px;color:white;background:#6338b8;border-radius:8px;"
            "text-decoration:none;font-weight:bold\">Open Super Simple Chat</a></p><p style=\"font-size:13px;color:#72697f\">Change your email delivery "
            "settings in Preferences → Notifications.</p></td></tr></table></td></tr></table></body></html>")
    };
    const char *name=str(profile,"first_name");
    const bare_template_field fields[]={{.name="name",.value=bytes(*name?name:str(profile,"name"))},{.name="count",.value=bytes(total)},{.name="url",.value=bytes(url)}};
    bare_mail_content content={0};
    if (bare_mail_render(&template,fields,3,&content)!=BARE_OK) return false;
    const bare_mail mail={.from=bytes(from),.to=bytes(to),.subject=content.subject,.body=content.text,.html=content.html};
    bool sent=bare_mail_send(&driver,NULL,&mail)==BARE_OK;
    bare_mail_content_destroy(&content);
    return sent;
}

static Id digest_slot(const char *zone, Id now, int minute, char date[16], bool *elapsed)
{
    int off=0;
    zone_offset(zone,now,&off);
    time_t local=(time_t)(now+off);
    struct tm parts;
    if (!gmtime_r(&local,&parts)) return now+3600;
    strftime(date,16,"%Y-%m-%d",&parts);
    *elapsed=parts.tm_hour*60+parts.tm_min>=minute;
    if (*elapsed) parts.tm_mday++;
    parts.tm_hour=minute/60;
    parts.tm_min=minute%60;
    parts.tm_sec=0;
    Id naive=(Id)timegm(&parts);
    Id due=naive-off;
    zone_offset(zone,due,&off);
    due=naive-off;
    /* Ambiguous or skipped wall time is rechecked when the worker wakes. */
    return due>now ? due : now+60;
}

/* Claims commit first; each target then reads, sends and records its outcome in separate transactions. */
static void dispatch_digest(const app_state *app, Id now)
{
    if (!env("CHAT_SMTP_URL") || !env("CHAT_MAIL_FROM")) return;
    bare_tx *tx;
    sqlite3 *db=db_begin(app,true,&tx);
    if (!db) return;
    Json *targets=rows(db,"SELECT workspace_id,user_id,failures FROM digest_due WHERE due<=? "
        "ORDER BY due,workspace_id,user_id LIMIT 4","i",now);
    for (size_t i=0;i<json_object_array_length(targets);i++) {
        Json *row=json_object_array_get_idx(targets,i);
        run_sql(db,"UPDATE digest_due SET due=? WHERE workspace_id=? AND user_id=?","iii",
            now+120,val(row,"workspace_id"),val(row,"user_id"));
    }
    if (!db_end(tx,true)) { json_object_put(targets); return; }
    for (size_t i=0;i<json_object_array_length(targets);i++) {
        Json *row=json_object_array_get_idx(targets,i);
        Id user=val(row,"user_id"), scope=val(row,"workspace_id"), failures=val(row,"failures");
        if (!(db=db_begin(app,false,&tx))) break;
        Json *p=account_profile(db,user,scope);
        Json *unread=activity_rows(db,user,scope,0,0,true,101);
        Id count=0;
        char workspace[11]="";
        bool all=!strcmp(str(p,"notify"),"all");
        for (size_t j=0;j<json_object_array_length(unread);j++) {
            Json *activity=json_object_array_get_idx(unread,j);
            if (!all && val(activity,"reason")<=1) continue;
            if (!count) snprintf(workspace,sizeof(workspace),"%s",str(activity,"workspace_key"));
            count++;
        }
        json_object_put(unread);
        bool skip=!p || (item(p,"email_digest") && !flag(p,"email_digest")) || !strcmp(str(p,"notify"),"nothing");
        const char *clock=str(p,"digest_time"), *zone=str(p,"digest_timezone");
        int minute=strlen(clock)==5 ? 60*atoi(clock)+atoi(clock+3) : 540;
        char today[16]="";
        bool elapsed=false;
        Id next=skip || !count ? 0 : digest_slot(zone,now,minute,today,&elapsed);
        Id paused=val(p,"snoozed_until");
        bool due=next && elapsed && paused<=now && !number(db,
            "SELECT 1 FROM user_preferences WHERE workspace_id=? AND user_id=? AND digest_day=?","iis",scope,user,today);
        db_end(tx,false);
        bool sent=due && digest_render_send(app,p,count,workspace);
        if (!(db=db_begin(app,true,&tx))) {
            json_object_put(p);
            break;
        }
        if (skip) {
            run_sql(db,"DELETE FROM digest_due WHERE workspace_id=? AND user_id=? AND due=?","iii",scope,user,now+120);
        } else if (!count) {
            run_sql(db,"DELETE FROM digest_due WHERE workspace_id=?1 AND user_id=?2 AND due=?3 AND NOT EXISTS("
                "SELECT 1 FROM activity a JOIN messages m ON m.id=a.message_id JOIN channels c ON c.id=m.channel_id "
                "WHERE c.workspace_id=?1 AND a.user_id=?2 AND a.read_at IS NULL AND (a.reason>1 OR ?4))",
                "iiii",scope,user,now+120,(Id)all);
            run_sql(db,"UPDATE digest_due SET due=? WHERE workspace_id=? AND user_id=? AND due=?","iiii",
                now+3600,scope,user,now+120);
        } else {
            if (sent) {
                run_sql(db,"INSERT INTO user_preferences(workspace_id,user_id,digest_day) VALUES(?,?,?) "
                    "ON CONFLICT(workspace_id,user_id) DO UPDATE SET digest_day=excluded.digest_day","iis",scope,user,today);
                failures=0;
            } else if (due) {
                ++failures;
                Id delay=60LL << (failures>7 ? 7 : failures);
                fprintf(stderr,"Super Simple Chat digest delivery failed for user %lld\n",user);
                if (now+delay<next) next=now+delay;
            } else if (paused>now && paused<next) {
                next=paused;
            }
            run_sql(db,"UPDATE digest_due SET due=?,failures=? WHERE workspace_id=? AND user_id=? AND due=?",
                "iiiii",next,failures,scope,user,now+120);
        }
        db_end(tx,true);
        json_object_put(p);
    }
    json_object_put(targets);
}

static void dispatch_push(const app_state *app, Id now)
{
    bare_tx *tx;
    sqlite3 *db=push_configured() ? db_begin(app,true,&tx) : NULL;
    if (!db) return;
    Json *targets=rows(db,"SELECT s.* FROM push_subscriptions s JOIN users recipient_user ON recipient_user.id=s.user_id "
        "WHERE s.next_attempt<=?1 "
        "AND EXISTS(SELECT 1 FROM activity a JOIN messages m ON m.id=a.message_id JOIN channels c ON c.id=m.channel_id "
        "LEFT JOIN user_preferences p ON p.workspace_id=c.workspace_id AND p.user_id=s.user_id "
        "LEFT JOIN workspace_profiles recipient ON recipient.workspace_id=c.workspace_id AND recipient.user_id=s.user_id "
        "WHERE a.user_id=s.user_id AND a.read_at IS NULL AND a.id>s.last_activity AND " CHAT_PUSH_ACTIVITY_ALLOWED("?1") ") "
        "ORDER BY s.next_attempt,s.id LIMIT 6","i",now);
    for (size_t i=0;i<json_object_array_length(targets);i++)
        run_sql(db,"UPDATE push_subscriptions SET next_attempt=? WHERE id=?","ii",now+120,
            val(json_object_array_get_idx(targets,i),"id"));
    if (!db_end(tx,true)) { json_object_put(targets); return; }
    for (size_t i=0;i<json_object_array_length(targets);i++) {
        Json *target=json_object_array_get_idx(targets,i);
        Id id=val(target,"id"), user=val(target,"user_id"), cursor=val(target,"last_activity");
        if (!(db=db_begin(app,false,&tx))) break;
        Json *list=push_activity_rows(db,user,cursor,now);
        Id count=(Id)json_object_array_length(list), highest=cursor;
        Json *recent=json_object_array_get_idx(list,0);
        Json *payload=NULL;
        int status=204;
        if (count) {
            highest=val(recent,"id");
            payload=json_object_new_object();
            char summary[120];
            if (count==1) snprintf(summary,sizeof(summary),"You have new activity in Super Simple Chat");
            else snprintf(summary,sizeof(summary),"You have %lld%s new updates",count,count==101?"+":"");
            add_text(payload,"title","Super Simple Chat");
            add_text(payload,"workspace",str(recent,"workspace_key"));
            Buffer preview={0};
            if (count==1 && flag(recent,"show_preview") && *str(recent,"preview"))
                buf(&preview,"%s: %s",str(recent,"author"),str(recent,"preview"));
            add_text(payload,"body",preview.data && !preview.failed ? preview.data : summary);
            clear(&preview);
            if (count==1) add_int(payload,"activity",highest);
            add_int(payload,"count",activity_count(db,user));
            if (strlen(json_object_to_json_string_ext(payload,JSON_C_TO_STRING_PLAIN))>1400) add_text(payload,"body",summary);
        } else {
            highest=number(db,"SELECT coalesce(max(id),?) FROM activity WHERE user_id=?","ii",cursor,user);
        }
        db_end(tx,false);
        if (payload) {
            status=push_send(str(target,"endpoint"),str(target,"p256dh"),str(target,"auth"),
                json_object_to_json_string_ext(payload,JSON_C_TO_STRING_PLAIN));
            json_object_put(payload);
        }
        json_object_put(list);
        if (!(db=db_begin(app,true,&tx))) break;
        if (status==404 || status==410) {
            run_sql(db,"DELETE FROM push_subscriptions WHERE id=? AND user_id=? AND next_attempt=?",
                "iii",id,user,now+120);
        } else if (status>=200 && status<300) {
            run_sql(db,"UPDATE push_subscriptions SET last_activity=?,next_attempt=?,failures=0 "
                "WHERE id=? AND user_id=? AND next_attempt=?","iiiii",highest,now+90,id,user,now+120);
        } else {
            Id failures=val(target,"failures")+1;
            Id backoff=90LL << (failures>6 ? 6 : failures);
            run_sql(db,"UPDATE push_subscriptions SET next_attempt=?,failures=? WHERE id=? AND user_id=? AND next_attempt=?",
                "iiiii",now+backoff,failures,id,user,now+120);
            fprintf(stderr,"Super Simple Chat push delivery failed for subscription %lld (HTTP %d)\n",id,status);
        }
        db_end(tx,true);
    }
    json_object_put(targets);
}

bool dispatch_notifications(const app_state *app)
{
    Id now=time(NULL);
    dispatch_push(app,now);
    dispatch_digest(app,now);
    return true;
}
