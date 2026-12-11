#include "chat.h"
#include "bare_http_client.h"

#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool room_id(const char *value)
{
    return strlen(value)==32 && strspn(value,"0123456789abcdef")==32;
}

static bool origin_valid(const char *value, const char *secure, const char *plain)
{
    size_t tls=strlen(secure), local=strlen(plain), length=strlen(value);
    const char *authority=!strncmp(value,secure,tls) ? value+tls :
        !strncmp(value,plain,local) ? value+local : "";
    if (!*authority || length>270 ||
        strspn(authority,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:[]")!=strlen(authority))
        return false;
    if (!strncmp(value,secure,tls)) return true;
    return !strncmp(authority,"127.0.0.1:",10) || !strcmp(authority,"127.0.0.1") ||
        !strncmp(authority,"localhost:",10) || !strcmp(authority,"localhost") ||
        !strncmp(authority,"[::1]:",6) || !strcmp(authority,"[::1]");
}

bool meeting_configure(app_state *app)
{
    const char *control=getenv("CHAT_VIDEOCALLS_URL"), *key=getenv("CHAT_VIDEOCALLS_API_KEY");
    const char *signal=getenv("CHAT_VIDEOCALLS_SIGNAL_ORIGIN");
    const char *recordings=getenv("CHAT_CALL_RECORDINGS");
    if (recordings && *recordings && strcmp(recordings,"0") && strcmp(recordings,"1")) {
        fputs("Set SSC_CALL_RECORDINGS to 0 or 1.\n",stderr);
        return false;
    }
    app->call_recordings=recordings && !strcmp(recordings,"1");
    if ((!control || !*control) && (!key || !*key) && (!signal || !*signal)) return true;
    if (!control || !key || !signal || !origin_valid(control,"https://","http://") ||
        !origin_valid(signal,"wss://","ws://") || strlen(key)<32 || strlen(key)>256 ||
        strspn(key,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.~+/=")!=strlen(key)) {
        fputs("Set SSC_VIDEOCALLS_URL, SSC_VIDEOCALLS_API_KEY and SSC_VIDEOCALLS_SIGNAL_ORIGIN. Use HTTPS and WSS, or loopback HTTP and WS.\n",stderr);
        return false;
    }
    app->call_control=control;
    app->call_key=key;
    app->call_signal=signal;
    return true;
}

static size_t receive(char *data, size_t size, size_t count, void *context)
{
    Buffer *body=context;
    size_t length=size*count;
    if (length>32768 || body->len>32768-length) return 0;
    if (memchr(data,0,length)) return 0;
    buf(body,"%.*s",(int)length,data);
    return body->failed ? 0 : length;
}

static long videocalls(const app_state *app, const char *method, const char *target, Json *body, Json **reply)
{
    if (reply) *reply=NULL;
    if (!app->call_control) return 0;
    const char *ca=getenv("CHAT_VIDEOCALLS_CA_FILE");
    char auth[290];
    if (!strncmp(app->call_control,"https://",8)) {
        bare_http_client client;
        bare_http_options options={.origin=app->call_control,.ca_file=ca && *ca ? ca : NULL,.timeout_ms=2300};
        if (bare_curl_http(&options,&client)!=BARE_OK) return 0;
        snprintf(auth,sizeof(auth),"Bearer %s",app->call_key);
        const bare_header headers[]={{"Authorization",auth},
                                     { "Content-Type","application/json" }};
        const char *json=body ? json_object_to_json_string_ext(body,JSON_C_TO_STRING_PLAIN) : "";
        bare_http_call call={
            .method=!strcmp(method,"POST") ? BARE_POST : !strcmp(method,"DELETE") ? BARE_DELETE : BARE_GET,
            .target=target,.headers=headers,.header_count=2,.body={json,strlen(json)},
        };
        char response[32768];
        bare_http_result result;
        if (bare_http_send(&client,NULL,&call,(bare_http_buffers){.body=response,.body_capacity=sizeof(response)},
                           &result)!=BARE_OK) return 0;
        if (reply && result.body.len) *reply=read_json(result.body);
        return result.status;
    }
    /* The published Videocalls development server supports plain HTTP on loopback. */
    CURL *curl=curl_easy_init();
    if (!curl) return 0;
    char url[440];
    snprintf(url,sizeof(url),"%s%s",app->call_control,target);
    snprintf(auth,sizeof(auth),"Authorization: Bearer %s",app->call_key);
    struct curl_slist *headers=curl_slist_append(NULL,auth);
    struct curl_slist *with_content=curl_slist_append(headers,"Content-Type: application/json");
    if (!headers || !with_content) {
        curl_slist_free_all(with_content ? with_content : headers);
        curl_easy_cleanup(curl);
        return 0;
    }
    Buffer response={0};
    curl_easy_setopt(curl,CURLOPT_URL,url);
    curl_easy_setopt(curl,CURLOPT_PROTOCOLS_STR,"http");
    curl_easy_setopt(curl,CURLOPT_PROXY,"");
    curl_easy_setopt(curl,CURLOPT_DISALLOW_USERNAME_IN_URL,1L);
    curl_easy_setopt(curl,CURLOPT_HTTPHEADER,headers);
    if (body) curl_easy_setopt(curl,CURLOPT_POSTFIELDS,json_object_to_json_string_ext(body,JSON_C_TO_STRING_PLAIN));
    curl_easy_setopt(curl,CURLOPT_CUSTOMREQUEST,method);
    curl_easy_setopt(curl,CURLOPT_CONNECTTIMEOUT_MS,900L);
    curl_easy_setopt(curl,CURLOPT_TIMEOUT_MS,2300L);
    curl_easy_setopt(curl,CURLOPT_NOSIGNAL,1L);
    curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,receive);
    curl_easy_setopt(curl,CURLOPT_WRITEDATA,&response);
    long status=0;
    if (curl_easy_perform(curl)==CURLE_OK) {
        curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&status);
        if (reply && response.len) *reply=read_json((bare_str){response.data,response.len});
    }
    clear(&response);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return status;
}

static long remote_close(const app_state *app, const char *room, Id user)
{
    char target[100];
    if (user) snprintf(target,sizeof(target),"/v1/rooms/%s/participants/u%lld",room,user);
    else snprintf(target,sizeof(target),"/v1/rooms/%s",room);
    return videocalls(app,"DELETE",target,NULL,NULL);
}

static bool gone(long status)
{
    return status==404 || status==410;
}

static bool complete(long status)
{
    return status>=200 && status<300;
}

static void close_local(sqlite3 *db, const char *room, bool closed)
{
    run_sql(db,"UPDATE rooms SET ended=coalesce(ended,unixepoch()),remote_closed=? WHERE id=?",
            "is",(Id)closed,room);
    run_sql(db,"UPDATE participants SET left_at=unixepoch() WHERE room_id=? AND left_at IS NULL","s",room);
}

static bool publish_call(Context *c, const char *room)
{
    if (!context_write(c)) return false;
    bool published=number(c->db,"SELECT 1 FROM rooms WHERE id=? AND ready=1 AND message_id IS NOT NULL","s",room);
    if (!published && channel_post_allowed(c->db,c->channel,c->actor->id) && run_sql(c->db,
        "INSERT INTO messages(channel_id,user_id,body,source_body,system_event) "
        "SELECT r.channel_id,r.host,CASE r.mode WHEN 'voice' THEN 'Voice call started' ELSE 'Video call started' END,"
        "'','call_started' FROM rooms r JOIN channels ch ON ch.id=r.channel_id "
        "JOIN members m ON m.workspace_id=ch.workspace_id AND m.user_id=? "
        "JOIN channel_members cm ON cm.channel_id=ch.id AND cm.user_id=m.user_id "
        "WHERE r.id=? AND r.ended IS NULL AND r.message_id IS NULL AND ch.archived IS NULL",
        "is",c->actor->id,room) && sqlite3_changes(c->db)) {
        Id message=sqlite3_last_insert_rowid(c->db);
        published=run_sql(c->db,"UPDATE rooms SET ready=1,message_id=? WHERE id=?","is",message,room);
        if (published) audit(c->db,c->workspace,c->actor->id,"meeting.started",room);
    }
    return published && context_commit(c);
}

Json *meeting_invitations(const Context *c)
{
    return rows(c->db,"SELECT r.id room,r.channel_id channel,r.mode,m.created+45 expires,"
        CHAT_USER_NAME("u","p.show_display") " name,u.initials,u.color,u.id avatar_user,u.avatar_version,"
        "u.workspace_id profile_ws," CHAT_GROUP_DM("ch") " group_dm "
        "FROM rooms r JOIN channels ch ON ch.id=r.channel_id JOIN messages m ON m.id=r.message_id "
        "JOIN channel_members cm ON cm.channel_id=ch.id AND cm.user_id=?1 "
        "JOIN workspace_people u ON u.workspace_id=ch.workspace_id AND u.id=r.host "
        "LEFT JOIN user_preferences p ON p.workspace_id=ch.workspace_id AND p.user_id=cm.user_id "
        "WHERE ch.workspace_id=?2 AND ch.kind='dm' AND ch.archived IS NULL "
        "AND r.ready=1 AND r.ended IS NULL AND r.host<>?1 AND m.created>unixepoch()-45 "
        "AND coalesce(p.incoming_calls,1)=1 AND NOT EXISTS(SELECT 1 FROM participants mine "
        "WHERE mine.room_id=r.id AND mine.peer='u'||?1) "
        "AND NOT EXISTS(SELECT 1 FROM signals s WHERE s.room_id=r.id AND s.sender='u'||?1 AND s.kind='declined') "
        "ORDER BY m.id DESC LIMIT 12","ii",c->actor->id,c->workspace);
}

static bool decline_call(Context *c, const char *room, Id host)
{
    if (host==c->actor->id ||
        !number(c->db,"SELECT 1 FROM channels WHERE id=? AND kind='dm'","i",c->channel)) return false;
    if (!run_sql(c->db,"INSERT OR IGNORE INTO signals(room_id,sender,target,kind,payload) "
        "SELECT r.id,'u'||?2,'u'||r.host,'declined',json_object('name',"
        CHAT_USER_NAME("u","p.show_display") ") FROM rooms r JOIN messages m ON m.id=r.message_id "
        "JOIN workspace_people u ON u.workspace_id=?3 AND u.id=?2 "
        "LEFT JOIN user_preferences p ON p.workspace_id=u.workspace_id AND p.user_id=r.host "
        "WHERE r.id=?1 AND m.created>unixepoch()-45 AND NOT EXISTS(SELECT 1 FROM participants p "
        "WHERE p.room_id=r.id AND p.peer='u'||?2)","sii",room,c->actor->id,c->workspace)) return false;
    return (!sqlite3_changes(c->db) ||
        run_sql(c->db,"UPDATE channels SET revision=revision+1 WHERE id=?","i",c->channel)) && context_commit(c);
}

static bare_response *start_call(Context *c, const app_state *app, Json *input)
{
    const char *requested=!strcmp(str(input,"mode"),"voice") ? "voice" : "video";
    char room[33]="";
    Json *current=rows(c->db,"SELECT id,ready,message_id FROM rooms WHERE channel_id=? AND ended IS NULL","i",c->channel);
    Json *existing=json_object_array_get_idx(current,0);
    snprintf(room,sizeof(room),"%s",str(existing,"id"));
    bool ready=val(existing,"ready"), has_message=val(existing,"message_id"), reserved=*room;
    json_object_put(current);
    if (!reserved) {
        reserved=random_hex(room,16) && run_sql(c->db,
            "INSERT INTO rooms(id,channel_id,host,mode,ready,remote_closed,occupied_at) VALUES(?,?,?,?,0,0,unixepoch())",
            "siis",room,c->channel,c->actor->id,requested);
    }
    if (!reserved || !context_commit(c))
        return problem(c->req,503,"Could not reserve the call. Try again.");
    if (!ready) {
        Json *create=json_object_new_object();
        add_text(create,"id",room);
        add_int(create,"expectedParticipants",number(c->db,"SELECT kind='dm' AND name NOT LIKE 'group-%' "
            "AND name NOT LIKE 'slack-%' AND name NOT LIKE 'retired-%' FROM channels WHERE id=?","i",c->channel) ? 2 : 12);
        request_close(c->req);
        long result=videocalls(app,"POST","/v1/rooms",create,NULL);
        c->db=request_db(c->req,false);
        json_object_put(create);
        if (!complete(result))
            return problem(c->req,503,"The call service could not reserve a room. Try again shortly.");
    }
    if (!has_message && !publish_call(c,room))
        return problem(c->req,503,"Could not publish the call. Try again.");
    if (!number(c->db,"SELECT 1 FROM rooms WHERE id=? AND ready=1 AND ended IS NULL","s",room))
        return problem(c->req,409,"This call has ended.");
    Json *out=json_object_new_object();
    add_text(out,"room",room);
    return reply(c->req,out,200);
}

static bare_response *admit(Context *c, const app_state *app, const char *room, const char *mode, bool moderate)
{
    char target[100], participant[24];
    snprintf(target,sizeof(target),"/v1/rooms/%s/join-credentials",room);
    snprintf(participant,sizeof(participant),"u%lld",c->actor->id);
    Json *join=json_object_new_object(), *credentials=NULL;
    add_text(join,"participantId",participant);
    add_int(join,"permissions",7);
    request_close(c->req);
    long result=videocalls(app,"POST",target,join,&credentials);
    json_object_put(join);
    if (!complete(result)) {
        json_object_put(credentials);
        if (gone(result) && context_write(c)) {
            close_local(c->db,room,true);
            context_commit(c);
        }
        return problem(c->req,gone(result) ? 409 : result==403 ? 403 : 503,
            gone(result) ? "This call has ended." : result==403 ? "Your call access was removed." :
            "The call service could not admit you. Try again shortly.");
    }
    const char *url=str(credentials,"signalingUrl");
    size_t length=strlen(app->call_signal);
    if (strncmp(url,app->call_signal,length) || strcmp(url+length,"/v1/signal") ||
        !*str(credentials,"token") || !item(credentials,"iceServers")) {
        json_object_put(credentials);
        return problem(c->req,502,"The call service returned an unexpected signaling address.");
    }
    if (!context_write(c)) {
        json_object_put(credentials);
        return problem(c->req,503,"Could not admit you to the call. Try again.");
    }
    bool allowed=number(c->db,"SELECT 1 FROM rooms r JOIN channels c ON c.id=r.channel_id "
        "JOIN channel_members cm ON cm.channel_id=c.id JOIN members m ON m.workspace_id=c.workspace_id AND m.user_id=cm.user_id "
        "WHERE r.id=? AND r.ended IS NULL AND r.ready=1 AND c.archived IS NULL AND cm.user_id=?","si",room,c->actor->id);
    if (!allowed || !run_sql(c->db,
        "INSERT INTO participants(room_id,peer,user_id) VALUES(?,?,?) "
        "ON CONFLICT(room_id,peer) DO UPDATE SET heartbeat=unixepoch(),left_at=NULL",
        "ssi",room,participant,c->actor->id) ||
        !run_sql(c->db,"UPDATE rooms SET occupied_at=unixepoch() WHERE id=?","s",room) ||
        !context_commit(c)) {
        json_object_put(credentials);
        return problem(c->req,allowed ? 503 : 403,"Could not admit you to this call.");
    }
    add_text(credentials,"mode",mode);
    add_text(credentials,"participant",participant);
    add(credentials,"can_end",json_object_new_boolean(moderate));
    return reply(c->req,credentials,200);
}

static bare_response *call_events(Context *c, const char *room)
{
    Json *out=json_object_new_object();
    add(out,"people",rows(c->db,"SELECT p.peer,u.id," CHAT_USER_NAME("u","?2") " name,u.initials,u.color,"
        "u.id avatar_user,u.avatar_version,u.workspace_id profile_ws,coalesce(r.recording_by=u.id AND r.recording_until>unixepoch(),0) recording "
        "FROM participants p JOIN rooms r ON r.id=p.room_id JOIN channels c ON c.id=r.channel_id "
        "JOIN workspace_people u ON u.id=p.user_id AND u.workspace_id=c.workspace_id "
        "WHERE p.room_id=?1 AND p.left_at IS NULL ORDER BY p.joined LIMIT 24",
        "si",room,(Id)prefers_display_names(c)));
    add(out,"events",rows(c->db,"SELECT id,kind,sender,payload FROM signals WHERE room_id=? AND id>? "
        "AND (kind<>'declined' OR target='u'||?) ORDER BY id LIMIT 200",
        "sii",room,integer(query(c->req,"after")),c->actor->id));
    return reply(c->req,out,200);
}

static bare_response *post_event(Context *c, const char *room, Json *input)
{
    const char *kind=str(input,"kind");
    Json *data=item(input,"payload");
    char peer[24];
    snprintf(peer,sizeof(peer),"u%lld",c->actor->id);
    const char *screen=str(data,"screen");
    Json *points=item(data,"points");
    bool stroke=!strcmp(kind,"stroke"), clear_event=!strcmp(kind,"clear");
    bool valid=(stroke || clear_event) && screen[0]=='u' && integer(screen+1) &&
        number(c->db,"SELECT 1 FROM participants WHERE room_id=? AND peer=? AND left_at IS NULL","ss",room,screen);
    if (stroke) {
        valid=valid && json_object_is_type(points,json_type_array) && json_object_array_length(points)==4;
        for (size_t i=0;valid && i<4;i++) {
            Json *point=json_object_array_get_idx(points,i);
            double coordinate=json_object_get_double(point);
            valid=(json_object_is_type(point,json_type_double) || json_object_is_type(point,json_type_int)) &&
                coordinate>=0 && coordinate<=1;
        }
    }
    const char *encoded=json_object_to_json_string_ext(data,JSON_C_TO_STRING_PLAIN);
    if (!valid || !encoded || strlen(encoded)>240) return problem(c->req,422,"Invalid call event.");
    if (number(c->db,"SELECT count(*) FROM signals WHERE room_id=? AND sender=? AND created>=unixepoch()-1","ss",room,peer)>=80)
        return problem(c->req,429,"Too many call events.");
    if (!run_sql(c->db,"INSERT INTO signals(room_id,sender,target,kind,payload) VALUES(?,?,'*',?,?)",
                 "ssss",room,peer,kind,encoded) || !context_commit(c))
        return problem(c->req,503,"Could not save the call event.");
    return ok(c->req);
}

bool meeting_recordings_enabled(const app_state *app)
{
    return app->call_control && app->call_recordings && app->storage==2;
}

bool meeting_recording_ticket(const Context *c, const char *room, Id thread, const char *ticket)
{
    return thread && room_id(room) && room_id(ticket) &&
        number(c->db,"SELECT 1 FROM rooms WHERE id=? AND channel_id=? AND message_id=? AND recording_by=? "
                     "AND recording_ticket=? AND recording_until>unixepoch()",
               "siiis",room,c->channel,thread,c->actor->id,ticket);
}

static bool recording_signal(sqlite3 *db, const char *room, Id user)
{
    return run_sql(db,"INSERT INTO signals(room_id,sender,target,kind,payload) VALUES(?,printf('u%lld',?),'*','recording','{}')",
                   "si",room,user);
}

static bool release_recording(const Context *c, const char *room, const char *ticket)
{
    return run_sql(c->db,"UPDATE rooms SET recording_by=NULL,recording_ticket=NULL,recording_until=0 "
                         "WHERE id=? AND channel_id=? AND recording_by=? AND recording_ticket=?",
                   "siis",room,c->channel,c->actor->id,ticket) &&
           (!sqlite3_changes(c->db) || recording_signal(c->db,room,c->actor->id));
}

bool meeting_recording_saved(const Context *c, const char *room, Id message, const char *ticket)
{
    return run_sql(c->db,"UPDATE messages SET system_event='call_recording' WHERE id=?","i",message) &&
           release_recording(c,room,ticket);
}

static bare_response *claim_recording(Context *c, const char *room)
{
    char ticket[33];
    if (!random_hex(ticket,16) || !run_sql(c->db,
        "UPDATE rooms SET recording_by=?,recording_ticket=?,recording_until=unixepoch()+720 "
        "WHERE id=? AND message_id IS NOT NULL AND recording_until<=unixepoch()",
        "iss",c->actor->id,ticket,room))
        return problem(c->req,503,"Could not reserve the recording. Try again.");
    if (!sqlite3_changes(c->db))
        return problem(c->req,409,"Another recording is already in progress or being uploaded.");
    if (!recording_signal(c->db,room,c->actor->id) || !context_commit(c))
        return problem(c->req,503,"Could not reserve the recording. Try again.");
    Json *out=json_object_new_object();
    add_text(out,"ticket",ticket);
    return reply(c->req,out,200);
}

bare_response *room_action(bare_request *r)
{
    const app_state *app=bare_request_app_context(r);
    const char *action=param(r,"action");
    bool read=bare_request_method(r)==BARE_GET;
    bool start=!read && !strcmp(action,"start"), event=!read && !strcmp(action,"event");
    bool claim=!read && !strcmp(action,"record"), release=!read && !strcmp(action,"record-release");
    bool leave=!read && !strcmp(action,"leave");
    bool decline=!read && !strcmp(action,"decline");
    Context c;
    if (!context_open(&c,r,start || event || claim || release || leave || decline)) return problem(r,404,"Meeting unavailable.");
    bare_response *response;
    Json *input=read ? NULL : read_json(bare_request_body(r));
    const char *room=read ? query(r,"room") : str(input,"room");
    if (!c.channel || !channel_joined(c.db,c.channel,c.actor->id))
        response=problem(r,403,"Join this conversation to participate in a call.");
    else if (number(c.db,"SELECT archived FROM channels WHERE id=?","i",c.channel))
        response=problem(r,409,"This conversation is archived.");
    else if (!app->call_control)
        response=problem(r,503,"Calls are unavailable. Ask your administrator to configure Videocalls.");
    else if (start && !channel_post_allowed(c.db,c.channel,c.actor->id))
        response=problem(r,403,"You do not have permission to start calls in this channel.");
    else if (start)
        response=start_call(&c,app,input);
    else if (!room_id(room))
        response=problem(r,422,"A valid call ID is required.");
    else if (release)
        response=room_id(str(input,"ticket")) && release_recording(&c,room,str(input,"ticket")) &&
                 context_commit(&c) ? ok(r) : problem(r,422,"Could not release the recording.");
    else {
        Json *records=rows(c.db,"SELECT mode,host,message_id FROM rooms WHERE id=? AND channel_id=? AND ended IS NULL AND ready=1",
                           "si",room,c.channel);
        Json *record=json_object_array_get_idx(records,0);
        bool moderate=val(record,"host")==c.actor->id || channel_manage(&c);
        if (!record)
            response=problem(r,409,"This call has ended.");
        else if (read && !strcmp(action,"info")) {
            Json *info=json_object_new_object();
            add_text(info,"mode",str(record,"mode"));
            add_int(info,"thread",val(record,"message_id"));
            add(info,"can_end",json_object_new_boolean(moderate));
            add(info,"recordings",json_object_new_boolean(meeting_recordings_enabled(app) && val(record,"message_id")));
            response=reply(r,info,200);
        } else if (!read && !strcmp(action,"join"))
            response=admit(&c,app,room,str(record,"mode"),moderate);
        else if (decline)
            response=decline_call(&c,room,val(record,"host")) ? ok(r) : problem(r,422,"Couldn’t decline this call.");
        else if (!read && (!strcmp(action,"end") || !strcmp(action,"remove"))) {
            bool remove=!strcmp(action,"remove");
            Id user=val(input,"user");
            if (!moderate) response=problem(r,403,"Only the host or a channel manager can moderate this call.");
            else if (remove && (!user || user==c.actor->id ||
                !number(c.db,"SELECT 1 FROM participants WHERE room_id=? AND user_id=? AND left_at IS NULL","si",room,user)))
                response=problem(r,404,"That participant is unavailable.");
            else {
                request_close(r);
                long result=remote_close(app,room,remove ? user : 0);
                if ((complete(result) || gone(result)) && context_write(&c)) {
                    if (!remove || gone(result)) close_local(c.db,room,true);
                    if (remove) run_sql(c.db,"UPDATE participants SET left_at=unixepoch() WHERE room_id=? AND user_id=?","si",room,user);
                    audit(c.db,c.workspace,c.actor->id,remove ? "meeting.participant_removed" : "meeting.ended",room);
                    response=context_commit(&c) ? ok(r) : problem(r,503,"Could not update the call. Try again.");
                } else response=problem(r,503,"The call service could not complete this action. Try again.");
            }
        } else if (!number(c.db,"SELECT 1 FROM participants WHERE room_id=? AND user_id=? AND left_at IS NULL","si",room,c.actor->id))
            response=problem(r,403,"Join the call before using its controls.");
        else if (read && !strcmp(action,"events")) response=call_events(&c,room);
        else if (event) response=post_event(&c,room,input);
        else if (claim && !channel_post_allowed(c.db,c.channel,c.actor->id))
            response=problem(r,403,"You do not have permission to post recordings in this channel.");
        else if (claim && thread_locked(c.db,c.channel,val(record,"message_id")))
            response=problem(r,409,"This thread is locked.");
        else if (claim) response=meeting_recordings_enabled(app) ? claim_recording(&c,room) :
            problem(r,403,"Call recording is disabled on this server.");
        else if (leave) response=run_sql(c.db,"UPDATE participants SET left_at=unixepoch() WHERE room_id=? AND user_id=?",
                                "si",room,c.actor->id) &&
            run_sql(c.db,"UPDATE rooms SET ended=unixepoch() WHERE id=? AND NOT EXISTS"
                         "(SELECT 1 FROM participants WHERE room_id=? AND left_at IS NULL)","ss",room,room) &&
            context_commit(&c) ? ok(r) : problem(r,503,"Could not update call presence.");
        else response=problem(r,404,"Call action unavailable.");
        json_object_put(records);
    }
    if (input) json_object_put(input);
    context_close(&c);
    return response;
}

static void close_room(const app_state *app, const char *room)
{
    bare_tx *tx;
    sqlite3 *db=db_begin(app,true,&tx);
    if (!db) return;
    close_local(db,room,true);
    db_end(tx,true);
}

/* Each step commits before it calls the call service, so no write waits on the network. */
static void meeting_reconcile(const app_state *app)
{
    if (!app->call_control) return;
    bare_tx *tx;
    sqlite3 *db=db_begin(app,false,&tx);
    if (!db) return;
    bool expire=number(db,"SELECT 1 FROM rooms WHERE recording_ticket IS NOT NULL AND recording_until<=unixepoch() LIMIT 1","");
    db_end(tx,false);
    if (expire && (db=db_begin(app,true,&tx))) {
        bool expired=run_sql(db,"INSERT INTO signals(room_id,sender,target,kind,payload) "
            "SELECT id,printf('u%lld',recording_by),'*','recording','{}' FROM rooms "
            "WHERE recording_ticket IS NOT NULL AND recording_until<=unixepoch() AND ended IS NULL","") &&
            run_sql(db,"UPDATE rooms SET recording_by=NULL,recording_ticket=NULL,recording_until=0 "
                       "WHERE recording_ticket IS NOT NULL AND recording_until<=unixepoch()","");
        db_end(tx,expired);
    }
    if (!(db=db_begin(app,true,&tx))) return;
    Json *closures=rows(db,"SELECT id FROM meeting_remote_closures WHERE checked<=unixepoch()-8 ORDER BY checked,id LIMIT 1","");
    const char *deleted=str(json_object_array_get_idx(closures,0),"id");
    if (*deleted) {
        bool claimed=db_end(tx,run_sql(db,"UPDATE meeting_remote_closures SET checked=unixepoch() WHERE id=?","s",deleted));
        long status=claimed ? remote_close(app,deleted,0) : 0;
        if ((complete(status) || gone(status)) && (db=db_begin(app,true,&tx)))
            db_end(tx,run_sql(db,"DELETE FROM meeting_remote_closures WHERE id=?","s",deleted));
        json_object_put(closures);
        return;
    }
    json_object_put(closures);
    Json *pending=rows(db,"SELECT id,channel_id,ended,ready,occupied_at FROM rooms "
        "WHERE remote_closed=0 AND checked<=unixepoch()-8 ORDER BY ended IS NULL,checked LIMIT 1","");
    Json *entry=json_object_array_get_idx(pending,0);
    const char *room=str(entry,"id");
    Id channel=val(entry,"channel_id");
    if (!entry || !db_end(tx,run_sql(db,"UPDATE rooms SET checked=unixepoch() WHERE id=?","s",room))) {
        if (!entry) db_end(tx,false);
        json_object_put(pending);
        return;
    }
    if (val(entry,"ended") || (!val(entry,"ready") && val(entry,"occupied_at")+90<time(NULL))) {
        long status=remote_close(app,room,0);
        if (complete(status) || gone(status)) close_room(app,room);
    } else if (val(entry,"ready")) {
        char target[80];
        snprintf(target,sizeof(target),"/v1/rooms/%s/participants",room);
        Json *remote=NULL;
        long status=videocalls(app,"GET",target,NULL,&remote);
        Json *people=item(remote,"participants");
        if (gone(status)) close_room(app,room);
        else if (complete(status) && json_object_is_type(people,json_type_array)) {
            size_t count=json_object_array_length(people), active=0, removals=0;
            Id *removed=calloc(count+1,sizeof(*removed));
            if (removed && (db=db_begin(app,true,&tx))) {
                for (size_t i=0;i<count;i++) {
                    const char *identity=str(json_object_array_get_idx(people,i),"id");
                    Id user=*identity=='u' ? integer(identity+1) : 0;
                    if (user && channel_joined(db,channel,user) && channel_access(db,channel,user,NULL,NULL)) {
                        active++;
                        run_sql(db,"UPDATE participants SET heartbeat=unixepoch(),left_at=NULL WHERE room_id=? AND user_id=? "
                                   "AND left_at IS NULL","si",room,user);
                    }
                    else if (user) removed[removals++]=user;
                }
                db_end(tx,true);
            }
            for (size_t i=0;i<removals;i++)
                if (!complete(remote_close(app,room,removed[i]))) removed[i]=0;
            bool ended=false;
            if (removed && (db=db_begin(app,true,&tx))) {
                for (size_t i=0;i<removals;i++)
                    if (removed[i])
                        run_sql(db,"UPDATE participants SET left_at=unixepoch() WHERE room_id=? AND user_id=?","si",room,removed[i]);
                run_sql(db,"UPDATE participants SET left_at=unixepoch() WHERE room_id=? AND left_at IS NULL "
                           "AND heartbeat<unixepoch()-35","s",room);
                if (active) run_sql(db,"UPDATE rooms SET occupied_at=unixepoch() WHERE id=?","s",room);
                else ended=val(entry,"occupied_at")+75<time(NULL) &&
                    run_sql(db,"UPDATE rooms SET ended=unixepoch() WHERE id=? AND ended IS NULL AND occupied_at=?",
                            "si",room,val(entry,"occupied_at")) && sqlite3_changes(db);
                ended=db_end(tx,true) && ended;
            }
            free(removed);
            if (ended) {
                long closed=remote_close(app,room,0);
                if (complete(closed) || gone(closed)) close_room(app,room);
            }
        }
        json_object_put(remote);
    }
    json_object_put(pending);
}

void meeting_task(void *context, const bare_worker_control *control)
{
    (void)control;
    meeting_reconcile(context);
}
