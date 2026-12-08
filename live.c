#include "chat.h"
#include "bare_websocket.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct live_peer {
    struct live_peer *next;
    Id workspace, user;
    char session[65], meeting[33];
    atomic_llong watch, thread;
    atomic_bool closed;
    pthread_mutex_t mailbox;
    char frame[512], typing_frame[768];
    Id composing, composing_channel, composing_until;
    Id main_count, main_user, thread_count, thread_user, typing_channel, typing_thread;
    bool typing_allowed;
    Id channel, workspace_version, user_version, data_version, expires, meeting_cursor, meeting_revision;
    char cursor[17];
    bool denied;
} LivePeer;

struct live_updates {
    const app_state *app;
    pthread_t worker;
    _Atomic(LivePeer *) pending;
    atomic_bool stopping;
};

typedef struct {
    LiveUpdates *live;
    Id workspace, user;
    char session[65], meeting[33];
    LivePeer *peer;
    time_t next_heartbeat;
} LiveSocket;

static void send_frame(bare_ws *socket, bare_str frame)
{
    if (bare_ws_send(socket, BARE_WS_TEXT, frame) != BARE_OK)
        (void)bare_ws_close(socket, 1013);
}

static void socket_open(bare_ws *socket, void *context)
{
    LiveSocket *client=context;
    LivePeer *peer=calloc(1,sizeof(*peer));
    if (!peer || pthread_mutex_init(&peer->mailbox,NULL)) {
        free(peer);
        (void)bare_ws_close(socket,1013);
        return;
    }
    peer->workspace=client->workspace;
    peer->user=client->user;
    memcpy(peer->session,client->session,sizeof(peer->session));
    memcpy(peer->meeting,client->meeting,sizeof(peer->meeting));
    peer->meeting_cursor=-1;
    peer->meeting_revision=-1;
    peer->channel=-1;
    atomic_init(&peer->watch,-1);
    atomic_init(&peer->thread,0);
    atomic_init(&peer->closed,false);
    client->peer=peer;
    peer->next=atomic_load(&client->live->pending);
    while (!atomic_compare_exchange_weak(&client->live->pending,&peer->next,peer)) {}
}

static void socket_message(bare_ws *socket, void *context, bare_ws_message_type type, bare_str message)
{
    const LiveSocket *client=context;
    if (!client->peer) return;
    if (type==BARE_WS_TEXT && matching(message,"ping")) {
        send_frame(socket,BARE_STR("pong"));
        return;
    }
    if (*client->meeting) {
        (void)bare_ws_close(socket,1008);
        return;
    }
    char id[22];
    if (type!=BARE_WS_TEXT || !message.len || message.len>=sizeof(id)) {
        (void)bare_ws_close(socket,1008);
        return;
    }
    memcpy(id,message.data,message.len);
    id[message.len]=0;
    char command=*id;
    const char *digits=(command=='t' || command=='v') ? id+1 : id;
    if (!*digits || strspn(digits,"0123456789")!=strlen(digits)) {
        (void)bare_ws_close(socket,1008);
        return;
    }
    Id value=integer(digits);
    if (!value && strcmp(digits,"0")) {
        (void)bare_ws_close(socket,1008);
        return;
    }
    LivePeer *peer=client->peer;
    if (command=='t') {
        pthread_mutex_lock(&peer->mailbox);
        peer->composing_channel=atomic_load(&peer->watch);
        peer->composing=value ? value-1 : 0;
        peer->composing_until=value ? time(NULL)+6 : 0;
        pthread_mutex_unlock(&peer->mailbox);
    } else if (command=='v') atomic_store(&peer->thread,value);
    else {
        atomic_store(&peer->thread,0);
        atomic_store(&peer->watch,value);
        pthread_mutex_lock(&peer->mailbox);
        peer->composing_until=0;
        pthread_mutex_unlock(&peer->mailbox);
    }
}

static void socket_tick(bare_ws *socket, void *context)
{
    LiveSocket *client=context;
    LivePeer *peer=client->peer;
    /* The browser can answer socket events even when it throttles background timers. */
    struct timespec now;
    if (peer && !*client->meeting && !clock_gettime(CLOCK_MONOTONIC,&now) &&
        now.tv_sec>=client->next_heartbeat) {
        if (client->next_heartbeat) send_frame(socket,BARE_STR("{\"heartbeat\":true}"));
        client->next_heartbeat=now.tv_sec+25;
    }
    if (!peer || pthread_mutex_trylock(&peer->mailbox)) return;
    char frame[sizeof(peer->frame)], typing[sizeof(peer->typing_frame)];
    size_t length=strlen(peer->frame), typing_length=strlen(peer->typing_frame);
    memcpy(frame,peer->frame,length);
    memcpy(typing,peer->typing_frame,typing_length);
    peer->frame[0]=peer->typing_frame[0]=0;
    pthread_mutex_unlock(&peer->mailbox);
    if (length) send_frame(socket,(bare_str){frame,length});
    if (typing_length) send_frame(socket,(bare_str){typing,typing_length});
}

static void socket_close(void *context, uint16_t code)
{
    (void)code;
    LivePeer *peer=((const LiveSocket *)context)->peer;
    if (peer) atomic_store(&peer->closed,true);
}

bare_response *live_connect(bare_request *request)
{
    const app_state *app=bare_request_app_context(request);
    if (!app->live) return problem(request,503,"Live updates are temporarily unavailable.");
    Context c;
    if (!context_open(&c,request,false)) return problem(request,403,"Workspace access is required.");
    const char *meeting=query(request,"meeting");
    if (*meeting && (strlen(meeting)!=32 || strspn(meeting,"0123456789abcdef")!=32 ||
        !number(c.db,"SELECT 1 FROM rooms r JOIN channels c ON c.id=r.channel_id "
            "JOIN participants p ON p.room_id=r.id JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=p.user_id "
            "WHERE r.id=? AND c.workspace_id=? AND p.user_id=? AND p.left_at IS NULL AND r.ended IS NULL "
            "AND r.ready=1 AND c.archived IS NULL","sii",meeting,c.workspace,c.actor->id))) {
        sqlite3_close(c.db);
        return problem(request,403,"Meeting access is required.");
    }
    sqlite3_close(c.db);
    LiveSocket *client=bare_request_alloc(request,sizeof(*client));
    if (!client) return bare_error(request,BARE_INTERNAL);
    *client=(LiveSocket){.live=app->live,.workspace=c.workspace,.user=c.actor->id};
    snprintf(client->meeting,sizeof(client->meeting),"%s",meeting);
    if (!bare_secret_digest(bare_request_cookie(request,"chat"),client->session))
        return bare_error(request,BARE_UNAUTHENTICATED);
    return bare_websocket(request,&(bare_websocket_options){
        .context=client,.message_bytes=32,.open=socket_open,.message=socket_message,
        .tick=socket_tick,.close=socket_close,
    });
}

/* The database worker owns the peer list and never calls a reactor API. Each
 * mailbox retains only the newest snapshot while its socket is catching up. */
static void publish(LivePeer *peer, const char *frame)
{
    pthread_mutex_lock(&peer->mailbox);
    snprintf(peer->frame,sizeof(peer->frame),"%s",frame);
    pthread_mutex_unlock(&peer->mailbox);
}

static bool snapshot(sqlite3 *db, LivePeer *peer, Id channel, Id now)
{
    sqlite3_stmt *session=sql(db,
        "SELECT s.expires,m.role FROM sessions s LEFT JOIN members m ON m.workspace_id=? AND m.user_id=s.user_id "
        "WHERE s.token=? AND s.user_id=? AND s.expires>?",
        "isii",peer->workspace,peer->session,peer->user,now);
    int found=session ? sqlite3_step(session) : SQLITE_ERROR;
    bool published=false;
    if (found==SQLITE_DONE || (found==SQLITE_ROW && !*col(session,1))) {
        publish(peer,found==SQLITE_DONE ? "{\"access\":401}" : "{\"access\":403}");
        peer->denied=true;
        published=true;
    } else if (found==SQLITE_ROW) {
        const Actor actor={.id=peer->user};
        const Context c={.db=db,.actor=&actor,.workspace=peer->workspace,.role=col(session,1)};
        Json *update=workspace_update(&c,channel);
        if (update) {
            const char *cursor=str(update,"cursor");
            if (peer->channel!=channel || strcmp(peer->cursor,cursor)) {
                publish(peer,json_object_to_json_string_ext(update,JSON_C_TO_STRING_PLAIN));
                snprintf(peer->cursor,sizeof(peer->cursor),"%s",cursor);
            }
            peer->typing_allowed=flag(update,"channel_available") && number(db,
                "SELECT 1 FROM channel_members cm JOIN channels c ON c.id=cm.channel_id "
                "WHERE cm.channel_id=? AND cm.user_id=? AND c.archived IS NULL","ii",channel,peer->user);
            peer->expires=sqlite3_column_int64(session,0);
            peer->channel=channel;
            json_object_put(update);
            published=true;
        }
    }
    sqlite3_finalize(session);
    return published;
}

static void advance_meeting(sqlite3 *db, LivePeer *peer, Id now)
{
    sqlite3_stmt *stmt=sql(db,"SELECT (SELECT coalesce(max(id),0) FROM signals WHERE room_id=r.id),s.expires,c.revision "
        "FROM rooms r JOIN channels c ON c.id=r.channel_id "
        "JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=?1 "
        "JOIN members m ON m.workspace_id=c.workspace_id AND m.user_id=cm.user_id "
        "JOIN participants p ON p.room_id=r.id AND p.user_id=cm.user_id AND p.left_at IS NULL "
        "JOIN sessions s ON s.user_id=cm.user_id AND s.token=?4 AND s.expires>?5 "
        "WHERE r.id=?2 AND c.workspace_id=?3 AND r.ended IS NULL AND r.ready=1 AND c.archived IS NULL",
        "isisi",peer->user,peer->meeting,peer->workspace,peer->session,now);
    int state=stmt ? sqlite3_step(stmt) : SQLITE_ERROR;
    if (state==SQLITE_ROW) {
        Id cursor=sqlite3_column_int64(stmt,0);
        Id revision=sqlite3_column_int64(stmt,2);
        peer->expires=sqlite3_column_int64(stmt,1);
        if (peer->meeting_cursor!=cursor || peer->meeting_revision!=revision) {
            char event[100];
            snprintf(event,sizeof(event),"{\"events\":%lld,\"revision\":%lld}",cursor,revision);
            publish(peer,event);
            peer->meeting_cursor=cursor;
            peer->meeting_revision=revision;
        }
    } else if (state==SQLITE_DONE) {
        publish(peer,"{\"ended\":true}");
        peer->denied=true;
    }
    sqlite3_finalize(stmt);
}

static void advance(sqlite3_stmt *versions, LivePeer *peer, Id now, Id current)
{
    if (peer->denied) return;
    if (*peer->meeting) {
        if (current!=peer->data_version || now>=peer->expires) {
            advance_meeting(sqlite3_db_handle(versions),peer,now);
            peer->data_version=current;
        }
        return;
    }
    Id channel=atomic_load(&peer->watch);
    if (channel<0 || (channel==peer->channel && current && current==peer->data_version && now<peer->expires))
        return;
    sqlite3_bind_int64(versions,1,peer->workspace);
    sqlite3_bind_int64(versions,2,peer->user);
    if (sqlite3_step(versions)==SQLITE_ROW) {
        Id workspace=sqlite3_column_int64(versions,0), user=sqlite3_column_int64(versions,1);
        bool dirty=channel!=peer->channel || now>=peer->expires ||
            workspace!=peer->workspace_version || user!=peer->user_version;
        if (!dirty || snapshot(sqlite3_db_handle(versions),peer,channel,now)) {
            peer->workspace_version=workspace;
            peer->user_version=user;
            peer->data_version=current;
        }
    }
    sqlite3_reset(versions);
}

static void purge(LivePeer **head, bool all)
{
    for (LivePeer **link=head; *link;) {
        LivePeer *peer=*link;
        if (all || atomic_load(&peer->closed)) {
            *link=peer->next;
            pthread_mutex_destroy(&peer->mailbox);
            free(peer);
        } else link=&peer->next;
    }
}

static void accept_peers(LiveUpdates *live, LivePeer **head)
{
    LivePeer *pending=atomic_exchange(&live->pending,NULL);
    while (pending) {
        LivePeer *next=pending->next;
        pending->next=*head;
        *head=pending;
        pending=next;
    }
}

typedef struct {
    Id workspace, channel, thread, user;
} Typist;

static int typing_order(const void *right,const void *left)
{
    const Typist *a=right,*b=left;
    if (a->workspace!=b->workspace) return a->workspace<b->workspace ? -1 : 1;
    if (a->channel!=b->channel) return a->channel<b->channel ? -1 : 1;
    if (a->thread!=b->thread) return a->thread<b->thread ? -1 : 1;
    return a->user==b->user ? 0 : a->user<b->user ? -1 : 1;
}

static size_t typing_index(const Typist *items,size_t count,const Typist *key)
{
    size_t at=0;
    while (at<count) {
        size_t mid=at+(count-at)/2;
        if (typing_order(&items[mid],key)<0) at=mid+1;
        else count=mid;
    }
    return at;
}

static void typing_group(const Typist *items,size_t count,LivePeer *peer,Id thread,Id *amount,Id *single)
{
    Typist key={peer->workspace,peer->channel,thread,0};
    size_t first=typing_index(items,count,&key);
    key.user=peer->user;
    size_t mine=typing_index(items,count,&key);
    bool included=mine<count && !typing_order(&items[mine],&key);
    key.user=9223372036854775807LL;
    size_t end=typing_index(items,count,&key);
    *amount=(Id)(end-first)-(Id)included;
    *single=*amount==1 ? items[first+(included && mine==first)].user : 0;
}

static void typing_json(sqlite3 *db,Json *body,const char *label,LivePeer *peer,Id count,Id user)
{
    Json *info=json_object_new_object();
    add_int(info,"count",count);
    if (user) {
        sqlite3_stmt *name=sql(db,"SELECT " CHAT_USER_NAME("u","coalesce(p.show_display,0)") " FROM workspace_people u "
            "LEFT JOIN user_preferences p ON p.workspace_id=u.workspace_id AND p.user_id=?3 "
            "WHERE u.workspace_id=?1 AND u.id=?2","iii",peer->workspace,user,peer->user);
        if (name && sqlite3_step(name)==SQLITE_ROW) add_text(info,"name",col(name,0));
        sqlite3_finalize(name);
    }
    add(body,label,info);
}

static void send_typing(sqlite3 *db,LivePeer *peers,Typist **storage,size_t *capacity,Id now)
{
    size_t count=0;
    for (LivePeer *peer=peers;peer;peer=peer->next) {
        if (peer->denied || !peer->typing_allowed || peer->channel!=atomic_load(&peer->watch)) continue;
        pthread_mutex_lock(&peer->mailbox);
        Id thread=peer->composing;
        bool active=peer->composing_until>now && peer->composing_channel==peer->channel;
        pthread_mutex_unlock(&peer->mailbox);
        if (!active) continue;
        if (count==*capacity) {
            size_t next=*capacity ? *capacity*2 : 32;
            Typist *larger=realloc(*storage,next*sizeof(*larger));
            if (!larger) break;
            *storage=larger;
            *capacity=next;
        }
        (*storage)[count++]=(Typist){peer->workspace,peer->channel,thread,peer->user};
    }
    Typist *items=*storage;
    if (count>1) {
        qsort(items,count,sizeof(*items),typing_order);
        size_t unique=1;
        for (size_t i=1;i<count;i++)
            if (typing_order(&items[i],&items[unique-1])) items[unique++]=items[i];
        count=unique;
    }
    for (LivePeer *peer=peers;peer;peer=peer->next) {
        if (peer->denied || *peer->meeting || peer->channel<1 || peer->channel!=atomic_load(&peer->watch)) continue;
        Id main=0, person=0, replies=0, replying=0;
        Id thread=atomic_load(&peer->thread);
        if (peer->typing_allowed && count) {
            typing_group(items,count,peer,0,&main,&person);
            if (thread) typing_group(items,count,peer,thread,&replies,&replying);
        }
        if (peer->typing_channel==peer->channel && peer->typing_thread==thread && peer->main_count==main &&
            peer->main_user==person && peer->thread_count==replies && peer->thread_user==replying) continue;
        bool show=main || replies || (peer->typing_channel==peer->channel && (peer->main_count || peer->thread_count));
        peer->typing_channel=peer->channel;
        peer->typing_thread=thread;
        peer->main_count=main;
        peer->main_user=person;
        peer->thread_count=replies;
        peer->thread_user=replying;
        if (!show) continue;
        Json *out=json_object_new_object();
        add(out,"typing",json_object_new_boolean(true));
        add_int(out,"channel",peer->channel);
        add_int(out,"thread",thread);
        typing_json(db,out,"main",peer,main,person);
        typing_json(db,out,"replies",peer,replies,replying);
        pthread_mutex_lock(&peer->mailbox);
        snprintf(peer->typing_frame,sizeof(peer->typing_frame),"%s",json_object_to_json_string_ext(out,JSON_C_TO_STRING_PLAIN));
        pthread_mutex_unlock(&peer->mailbox);
        json_object_put(out);
    }
}

static void *live_worker(void *context)
{
    LiveUpdates *live=context;
    sqlite3 *db=NULL;
    sqlite3_stmt *versions=NULL;
    LivePeer *peers=NULL;
    Typist *typists=NULL;
    size_t capacity=0;
    while (!atomic_load(&live->stopping)) {
        accept_peers(live,&peers);
        purge(&peers,false);
        if (peers && !versions) {
            db=chat_db(live->app);
            versions=sql(db,"SELECT coalesce((SELECT version FROM live_workspace_versions WHERE id=?),0),"
                "coalesce((SELECT version FROM live_user_versions WHERE id=?),0)","ii",(Id)0,(Id)0);
            if (!versions) {
                sqlite3_close(db);
                db=NULL;
            } else sqlite3_busy_timeout(db,50);
        }
        if (peers && versions) {
            Id current=number(db,"PRAGMA data_version","");
            Id now=time(NULL);
            for (LivePeer *peer=peers;peer;peer=peer->next)
                advance(versions,peer,now,current);
            send_typing(db,peers,&typists,&capacity,now);
        }
        nanosleep(&(struct timespec){.tv_nsec=200000000},NULL);
    }
    accept_peers(live,&peers);
    purge(&peers,true);
    free(typists);
    sqlite3_finalize(versions);
    sqlite3_close(db);
    return NULL;
}

bool live_start(app_state *app)
{
    LiveUpdates *live=calloc(1,sizeof(*live));
    if (!live) return false;
    live->app=app;
    atomic_init(&live->pending,NULL);
    atomic_init(&live->stopping,false);
    if (pthread_create(&live->worker,NULL,live_worker,live)) {
        free(live);
        return false;
    }
    app->live=live;
    return true;
}

void live_stop(app_state *app)
{
    LiveUpdates *live=app->live;
    if (!live) return;
    atomic_store(&live->stopping,true);
    pthread_join(live->worker,NULL);
    free(live);
    app->live=NULL;
}
