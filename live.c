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
    atomic_llong watch;
    atomic_bool closed;
    pthread_mutex_t mailbox;
    char frame[512];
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
    char id[20];
    if (type!=BARE_WS_TEXT || !message.len || message.len>=sizeof(id)) {
        (void)bare_ws_close(socket,1008);
        return;
    }
    memcpy(id,message.data,message.len);
    id[message.len]=0;
    Id channel=integer(id);
    if ((size_t)strspn(id,"0123456789")!=message.len || (!channel && strcmp(id,"0"))) {
        (void)bare_ws_close(socket,1008);
        return;
    }
    atomic_store(&client->peer->watch,channel);
}

static void socket_tick(bare_ws *socket, void *context)
{
    LivePeer *peer=((const LiveSocket *)context)->peer;
    if (!peer || pthread_mutex_trylock(&peer->mailbox)) return;
    char frame[sizeof(peer->frame)];
    size_t length=strlen(peer->frame);
    memcpy(frame,peer->frame,length);
    peer->frame[0]=0;
    pthread_mutex_unlock(&peer->mailbox);
    if (length) send_frame(socket,(bare_str){frame,length});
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

static void *live_worker(void *context)
{
    LiveUpdates *live=context;
    sqlite3 *db=NULL;
    sqlite3_stmt *versions=NULL;
    LivePeer *peers=NULL;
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
        }
        nanosleep(&(struct timespec){.tv_nsec=200000000},NULL);
    }
    accept_peers(live,&peers);
    purge(&peers,true);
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
