#include "chat.h"
#include "embedded.h"
#include "bare_jobs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>
#include <unistd.h>

static const char *env(const char *key)
{
    const char *value=getenv(key);
    return value && *value ? value : NULL;
}

static bare_str bytes(const char *s) { return (bare_str){s,strlen(s)}; }

static bare_curl_endpoint smtp_connection(void)
{
    return (bare_curl_endpoint){.endpoint=env("CHAT_SMTP_URL"),.username=env("CHAT_SMTP_USER"),
        .password=env("CHAT_SMTP_PASSWORD"),.ca_file=env("CHAT_SMTP_CA_FILE"),.timeout_ms=3500};
}

bool smtp_mail_configured(void)
{
    const char *from=env("CHAT_MAIL_FROM");
    const bare_curl_endpoint connection=smtp_connection();
    bare_mail_driver driver;
    return from && bare_mail_address(bytes(from)) && bare_curl_smtp(&connection,&driver)==BARE_OK;
}

// Workspace icons remain private objects. Mail readers get a bounded inline
// copy, with the same initials as the workspace switcher when unavailable.
static void *mail_workspace_icon(const app_state *app, Json *workspace, size_t *size)
{
    Id length=val(workspace,"icon_bytes"), storage=val(workspace,"icon_storage");
    const char *mime=str(workspace,"icon_mime"), *key=str(workspace,"icon_key");
    if (length<=0 || length>1024*1024 || !*key || (storage!=1 && storage!=2) ||
        (strcmp(mime,"image/png") && strcmp(mime,"image/jpeg") && strcmp(mime,"image/webp"))) return MAP_FAILED;
    int fd=storage_read(app,NULL,key,storage,(size_t)length,NULL,0);
    if (fd<0) return MAP_FAILED;
    *size=(size_t)length;
    void *data=mmap(NULL,*size,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    return data;
}

static bool smtp_rendered_mail(const app_state *app, const char *recipient, Json *workspace, const bare_mail_content *content)
{
    const char *from=env("CHAT_MAIL_FROM");
    const bare_curl_endpoint connection=smtp_connection();
    bare_mail_driver driver;
    char nonce[33], workspace_id[64];
    if (!from || bare_curl_smtp(&connection,&driver)!=BARE_OK || !random_hex(nonce,16)) return false;
    snprintf(workspace_id,sizeof(workspace_id),"workspace-%s@supersimple.chat",nonce);

    Buffer html={0};
    bare_mail_inline images[2];
    size_t count=0, size=0;
    void *icon=MAP_FAILED;
    bare_html_format(&html,"<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\"></head>"
        "<body style=\"margin:0;background:#f3f4fa;color:#202239;font:16px/1.6 Arial,sans-serif\">"
        "<table role=\"presentation\" width=\"100%%\" cellspacing=\"0\"><tr><td align=\"center\" style=\"padding:26px 10px\">"
        "<table role=\"presentation\" cellspacing=\"0\" width=\"100%%\" style=\"max-width:560px;background:#fff;"
        "border:1px solid #dce1ec;border-radius:14px;text-align:left\"><tr><td style=\"padding:20px 24px;"
        "border-bottom:1px solid #dce1ec;font-weight:bold;font-size:17px\">");
#ifdef APP_HTML
    char product_id[64];
    snprintf(product_id,sizeof(product_id),"product-%s@supersimple.chat",nonce);
    for (size_t i=0;i<app_asset_count;i++) if (!strcmp(app_assets[i].name,"icon-192.png")) {
        images[count++]=(bare_mail_inline){.content_id=bytes(product_id),
            .content_type=BARE_STR("image/png"),.data=app_assets[i].asset.data};
        bare_html_format(&html,"<img src=\"cid:%s\" alt=\"\" width=\"32\" height=\"32\" "
            "style=\"vertical-align:middle;margin-right:10px\">",product_id);
        break;
    }
#endif
    bare_html_format(&html,"Super Simple Chat</td></tr><tr><td style=\"padding:24px\">");
    if (workspace) {
        bare_html_format(&html,"<table role=\"presentation\" cellspacing=\"0\" style=\"margin-bottom:20px\"><tr>"
            "<td align=\"center\" width=\"44\" height=\"44\" style=\"background:#e9edfa;border-radius:8px;color:#334a81;font-weight:bold\">");
        icon=mail_workspace_icon(app,workspace,&size);
        if (icon!=MAP_FAILED) {
            images[count++]=(bare_mail_inline){.content_id=bytes(workspace_id),
                .content_type=bytes(str(workspace,"icon_mime")),.data=(bare_str){icon,size}};
            bare_html_format(&html,"<img src=\"cid:%s\" alt=\"\" width=\"44\" height=\"44\" "
                "style=\"display:block;object-fit:contain;border-radius:8px\">",workspace_id);
        } else {
            char initials[9];
            workspace_initials(str(workspace,"name"),initials);
            bare_html_text(&html,*initials?initials:"·");
        }
        bare_html_format(&html,"</td><td style=\"padding-left:10px;line-height:1.35\"><small>Workspace</small><br>"
            "<strong>%s</strong></td></tr></table>",str(workspace,"name"));
    }
    // bare_mail_render escaped every template field before framing this fragment.
    bare_html_raw(&html,content->html);
    bare_html_format(&html,"</td></tr></table></td></tr></table></body></html>");
    const bare_mail mail={.from=bytes(from),.to=bytes(recipient),.subject=content->subject,.body=content->text,
        .html=(bare_str){html.data,html.len},.inline_parts=images,.inline_count=count};
    bool sent=!html.failed && bare_mail_send(&driver,NULL,&mail)==BARE_OK;
    if (icon!=MAP_FAILED) munmap(icon,size);
    clear(&html);
    return sent;
}

bool smtp_workspace_mail(const app_state *app, const char *recipient, Json *workspace, const bare_mail_template *view,
                         const bare_template_field *fields, size_t count)
{
    bare_mail_content content={0};
    if (bare_mail_render(view,fields,count,&content)!=BARE_OK) return false;
    bool sent=smtp_rendered_mail(app,recipient,workspace,&content);
    bare_mail_content_destroy(&content);
    return sent;
}

bool mail_job_active(sqlite3 *db, const bare_job *job)
{
    return number(db,"SELECT 1 FROM bare_jobs WHERE id=? AND attempts=? AND state='running' AND lease_until>unixepoch()",
        "ii",(Id)job->id,(Id)job->attempt)!=0;
}

static bool digest_render_send(const app_state *app, Json *profile, Id count, const char *key, Json *workspace)
{
    char total[24], url[512];
    if (count>=101) snprintf(total,sizeof(total),"100+");
    else snprintf(total,sizeof(total),"%lld",count);
    int length=snprintf(url,sizeof(url),"%s/app/%s/activity",app->origin && *app->origin ? app->origin : "http://127.0.0.1:8080",key);
    if (length<0 || (size_t)length>=sizeof(url)) return false;
    const bare_mail_template template={
        .subject=BARE_STR("{{workspace}} activity digest"),
        .text=BARE_STR("Hi {{name}},\n\nHere’s your daily activity in {{workspace}}. You have {{count}} unread activity items. "
            "Open Super Simple Chat to view your mentions, direct messages and followed threads.\n{{url}}\n\n"
            "You can change your email delivery settings in Preferences → Notifications.\n"),
        .html=BARE_STR("<h1 style=\"margin:0 0 12px;font-size:27px\">Your daily activity</h1><p>Hi {{name}},</p><p>You have <strong>{{count}}"
            " unread activity items</strong>. Open Super Simple Chat to see your mentions, direct messages and followed threads.</p>"
            "<p style=\"margin:28px 0\"><a href=\"{{url}}\" style=\"padding:12px 18px;color:white;background:#6338b8;border-radius:8px;"
            "text-decoration:none;font-weight:bold\">Open Super Simple Chat</a></p><p style=\"font-size:13px;color:#72697f\">Change your email delivery "
            "settings in Preferences → Notifications.</p>")
    };
    const char *name=str(profile,"first_name");
    const bare_template_field fields[]={{.name="name",.value=bytes(*name?name:str(profile,"name"))},{.name="count",.value=bytes(total)},{.name="url",.value=bytes(url)},
        {.name="workspace",.value=bytes(str(workspace,"name"))}};
    return smtp_workspace_mail(app,str(profile,"email"),workspace,&template,fields,sizeof(fields)/sizeof(*fields));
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

void queue_due_digests(const app_state *app, Id now)
{
    if (!smtp_mail_configured()) return;
    bare_tx *tx;
    sqlite3 *db=db_begin(app,false,&tx);
    if (!db) return;
    bool due=number(db,"SELECT 1 FROM digest_due WHERE mail_job_id IS NULL AND due<=? LIMIT 1","i",now)!=0;
    db_end(tx,false);
    if (!due || !(db=db_begin(app,true,&tx))) return;
    Json *targets=rows(db,"SELECT workspace_id,user_id FROM digest_due WHERE mail_job_id IS NULL AND due<=? "
        "ORDER BY due,workspace_id,user_id LIMIT 32","i",now);
    const bare_job_input job={.kind=BARE_STR("digest_mail"),.payload=BARE_STR("{}"),
        .locale=BARE_STR("en"),.available_at=now,.max_attempts=9};
    bool queued=true;
    for (size_t i=0;queued && i<json_object_array_length(targets);i++) {
        Json *target=json_object_array_get_idx(targets,i);
        queued=bare_job_enqueue(tx,&job)==BARE_OK &&
            run_sql(db,"UPDATE digest_due SET mail_job_id=last_insert_rowid() WHERE workspace_id=? AND user_id=?",
                "ii",val(target,"workspace_id"),val(target,"user_id"));
    }
    db_end(tx,queued);
    json_object_put(targets);
}

bool digest_mail_deliver(const app_state *app, const bare_job *job)
{
    bare_tx *tx;
    sqlite3 *db=db_begin(app,true,&tx);
    if (!db) return false;
    if (!mail_job_active(db,job)) return db_end(tx,false);
    sqlite3_stmt *target=sql(db,"SELECT d.workspace_id,d.user_id,d.due,w.url_key,p.digest_day FROM digest_due d "
        "JOIN workspaces w ON w.id=d.workspace_id LEFT JOIN user_preferences p "
        "ON p.workspace_id=d.workspace_id AND p.user_id=d.user_id WHERE d.mail_job_id=?","i",(Id)job->id);
    int found=target ? sqlite3_step(target) : SQLITE_ERROR;
    if (found!=SQLITE_ROW) {
        sqlite3_finalize(target);
        db_end(tx,false);
        return found==SQLITE_DONE;
    }
    Id scope=sqlite3_column_int64(target,0), user=sqlite3_column_int64(target,1), due=sqlite3_column_int64(target,2);
    char workspace[11], last_day[16];
    snprintf(workspace,sizeof(workspace),"%s",col(target,3));
    snprintf(last_day,sizeof(last_day),"%s",col(target,4));
    sqlite3_finalize(target);
    Json *profile=account_profile(db,user,scope);
    const char *notify=str(profile,"notify"), *recipient=str(profile,"email");
    bool skip=strcmp(notify,"nothing")==0 || (item(profile,"email_digest") && !flag(profile,"email_digest")) ||
        !account_email(recipient) || !bare_mail_address(bytes(recipient));
    Id count=skip ? 0 : digest_activity_count(db,user,scope,strcmp(notify,"all")==0);
    Id now=time(NULL), paused=val(profile,"snoozed_until");
    const char *clock=str(profile,"digest_time");
    int minute=strlen(clock)==5 ? 60*atoi(clock)+atoi(clock+3) : 540;
    char today[16]="";
    bool elapsed=false;
    Id next=digest_slot(str(profile,"digest_timezone"),now,minute,today,&elapsed);
    bool send=count>0 && elapsed && paused<=now && strcmp(today,last_day);
    bool completed;
    if (count<0 || !profile) {
        completed=db_end(tx,false);
    } else if (!count) {
        completed=db_end(tx,run_sql(db,"DELETE FROM digest_due WHERE mail_job_id=?","i",(Id)job->id));
    } else if (!send) {
        if (paused>now && paused<next) next=paused;
        completed=db_end(tx,run_sql(db,"UPDATE digest_due SET due=?,mail_job_id=NULL WHERE mail_job_id=?",
            "ii",next,(Id)job->id));
    } else {
        /* Record acceptance in the same transaction that releases this digest.
         * If Bare redelivers before its separate ack, there is no target left. */
        Json *branding=rows(db,"SELECT " MAIL_WORKSPACE_FIELDS " FROM workspaces w WHERE w.id=?","i",scope);
        Json *details=json_object_array_get_idx(branding,0);
        db_end(tx,false);
        completed=details && smtp_mail_configured() && digest_render_send(app,profile,count,workspace,details) &&
            (db=db_begin(app,true,&tx)) && db_end(tx,mail_job_active(db,job) &&
                run_sql(db,"INSERT INTO user_preferences(workspace_id,user_id,digest_day) "
                    "SELECT workspace_id,user_id,? FROM digest_due WHERE mail_job_id=? "
                    "ON CONFLICT(workspace_id,user_id) DO UPDATE SET digest_day=excluded.digest_day","si",today,(Id)job->id) &&
                run_sql(db,"UPDATE digest_due SET due=CASE WHEN due=? THEN ? ELSE due END,failures=0,mail_job_id=NULL "
                    "WHERE mail_job_id=?","iii",due,next,(Id)job->id));
        json_object_put(branding);
        if (!completed) fprintf(stderr,"Super Simple Chat digest delivery failed for job %lld\n",(Id)job->id);
    }
    json_object_put(profile);
    return completed;
}

void dispatch_push(const app_state *app, Id now)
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
            bool has_preview=preview.data && !preview.failed;
            add_text(payload,"body",has_preview ? preview.data : summary);
            clear(&preview);
            if (count==1) add_int(payload,"activity",highest);
            add_int(payload,"count",activity_count(db,user));
            if (has_preview && push_can_reply(db,user,highest))
                add(payload,"reply",json_object_new_boolean(true));
            if (strlen(json_object_to_json_string_ext(payload,JSON_C_TO_STRING_PLAIN))>1400) {
                add_text(payload,"body",summary);
                json_object_object_del(payload,"reply");
            }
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
