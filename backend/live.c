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
    char topic[24];
    /* Guards composing*, which the socket's message callback writes and the worker reads. */
    pthread_mutex_t lock;
    /* The newest frames the worker could not publish yet; only the worker touches them. */
    char frame[512], typing_frame[768];
    Id composing, composing_channel, composing_until;
    Id main_count, main_user, thread_count, thread_user, typing_channel, typing_thread;
    bool typing_allowed;
    Id channel, workspace_version, user_version, expires, meeting_cursor, meeting_revision;
    char cursor[17], role[8];
    bool denied;
    /* The user's own state, reloaded by refresh() only when the user's version, the watched
     * channel or the workspace's channel access rules (Space.access) change. */
    WorkspaceUpdate update;
    struct { Id channel, last_id, manager; } *joined;
    size_t joined_count, joined_capacity;
    uint64_t access;
    Id refreshes;
} LivePeer;

/* Channel rows every member of a workspace shares at one live_workspace_versions value. */
typedef struct {
    Id id, revision;
    uint64_t stamp;
    bool archived;
    char room[65];
} SpaceChannel;

typedef struct {
    Id workspace, version, profile, minutes;
    uint64_t access;
    SpaceChannel *channels;
    size_t count;
} Space;

typedef struct {
    Id workspace, channel, thread, user;
} Typist;

/* State of the database worker between passes. db is the pass's read transaction. */
typedef struct {
    sqlite3 *db;
    sqlite3_stmt *versions;
    Space *spaces;
    size_t space_count, space_capacity;
    Typist *typists;
    size_t typist_capacity;
} Worker;

struct live_updates {
    const app_state *app;
    pthread_t worker;
    _Atomic(LivePeer *) pending;
    _Atomic(bare_server *) server;
    atomic_ullong topics;
    pthread_mutex_t lock;
    pthread_cond_t changed;
    bool woken, stopping;
};

typedef struct {
    LiveUpdates *live;
    Id workspace, user;
    char session[65], meeting[33];
    LivePeer *peer;
    time_t next_heartbeat;
} LiveSocket;

/* Commits, new sockets and socket commands wake the worker. Signals during a pass make one more pass. */
static void wake(LiveUpdates *live)
{
    pthread_mutex_lock(&live->lock);
    live->woken=true;
    pthread_cond_signal(&live->changed);
    pthread_mutex_unlock(&live->lock);
}

void live_committed(void *context)
{
    const app_state *app=context;
    if (app->live) wake(app->live);
}

void live_serve(app_state *app, bare_server *server)
{
    if (app->live) atomic_store(&app->live->server,server);
}

static void send_frame(bare_ws *socket, bare_str frame)
{
    if (bare_ws_send(socket, BARE_WS_TEXT, frame) != BARE_OK)
        (void)bare_ws_close(socket, 1013);
}

static LivePeer *peer_new(Id workspace, Id user, const char *session, const char *meeting)
{
    LivePeer *peer=calloc(1,sizeof(*peer));
    if (!peer || pthread_mutex_init(&peer->lock,NULL)) {
        free(peer);
        return NULL;
    }
    peer->workspace=workspace;
    peer->user=user;
    snprintf(peer->session,sizeof(peer->session),"%s",session);
    snprintf(peer->meeting,sizeof(peer->meeting),"%s",meeting);
    peer->meeting_cursor=-1;
    peer->meeting_revision=-1;
    peer->channel=-1;
    atomic_init(&peer->watch,-1);
    atomic_init(&peer->thread,0);
    atomic_init(&peer->closed,false);
    return peer;
}

static void socket_open(bare_ws *socket, void *context)
{
    LiveSocket *client=context;
    LivePeer *peer=peer_new(client->workspace,client->user,client->session,client->meeting);
    /* A topic per socket, never reused: a frame still queued for a closed socket reaches no one else. */
    if (peer) snprintf(peer->topic,sizeof(peer->topic),"live:%llu",atomic_fetch_add(&client->live->topics,1));
    if (!peer || bare_ws_subscribe(socket,(bare_str){peer->topic,strlen(peer->topic)})!=BARE_OK) {
        if (peer) pthread_mutex_destroy(&peer->lock);
        free(peer);
        (void)bare_ws_close(socket,1013);
        return;
    }
    client->peer=peer;
    peer->next=atomic_load(&client->live->pending);
    while (!atomic_compare_exchange_weak(&client->live->pending,&peer->next,peer)) {}
    wake(client->live);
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
        pthread_mutex_lock(&peer->lock);
        peer->composing_channel=atomic_load(&peer->watch);
        peer->composing=value ? value-1 : 0;
        peer->composing_until=value ? time(NULL)+6 : 0;
        pthread_mutex_unlock(&peer->lock);
    } else if (command=='v') atomic_store(&peer->thread,value);
    else {
        atomic_store(&peer->thread,0);
        atomic_store(&peer->watch,value);
        pthread_mutex_lock(&peer->lock);
        peer->composing_until=0;
        pthread_mutex_unlock(&peer->lock);
    }
    wake(client->live);
}

static void socket_tick(bare_ws *socket, void *context)
{
    LiveSocket *client=context;
    /* The browser can answer socket events even when it throttles background timers. */
    struct timespec now;
    if (client->peer && !*client->meeting && !clock_gettime(CLOCK_MONOTONIC,&now) &&
        now.tv_sec>=client->next_heartbeat) {
        if (client->next_heartbeat) send_frame(socket,BARE_STR("{\"heartbeat\":true}"));
        client->next_heartbeat=now.tv_sec+25;
    }
}

static void socket_close(void *context, uint16_t code)
{
    (void)code;
    const LiveSocket *client=context;
    if (!client->peer) return;
    atomic_store(&client->peer->closed,true);
    wake(client->live); /* Its typing indicator ends now, not at the fallback pass. */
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
        context_close(&c);
        return problem(request,403,"Meeting access is required.");
    }
    context_close(&c);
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

/* The database worker owns the peer list. A frame waits in the peer until flush() publishes it;
 * a newer snapshot replaces one that has not gone out yet. */
static void publish(LivePeer *peer, const char *frame)
{
    snprintf(peer->frame,sizeof(peer->frame),"%s",frame);
}

static bool grow(void **items, size_t *capacity, size_t count, size_t size)
{
    if (count<*capacity) return true;
    size_t next=*capacity ? *capacity*2 : 32;
    void *larger=realloc(*items,next*size);
    if (!larger) return false;
    *items=larger;
    *capacity=next;
    return true;
}

/* ponytail: loads every channel of the workspace once per version, DMs included; restrict it
 * to channels joined by connected peers if workspaces reach hundreds of thousands of DMs. */
static Space *load_space(Worker *w, Id workspace, Id version)
{
    Space *space=NULL;
    for (size_t i=0;i<w->space_count && !space;i++)
        if (w->spaces[i].workspace==workspace) space=&w->spaces[i];
    if (space && space->version==version) return space;
    sqlite3_stmt *s=sql(w->db,"SELECT c.id,c.revision,c.kind,c.name,c.topic,c.archived IS NOT NULL,c.members_only,"
        "coalesce(r.id,'') FROM channels c LEFT JOIN rooms r ON r.channel_id=c.id AND r.ended IS NULL AND r.ready=1 "
        "WHERE c.workspace_id=? ORDER BY c.id","i",workspace);
    SpaceChannel *rows=NULL;
    size_t count=0, capacity=0;
    uint64_t access=0;
    int status=s ? SQLITE_ROW : SQLITE_ERROR;
    while (s && (status=sqlite3_step(s))==SQLITE_ROW) {
        if (!grow((void **)&rows,&capacity,count,sizeof(*rows))) break;
        SpaceChannel *row=&rows[count++];
        row->id=sqlite3_column_int64(s,0);
        row->revision=sqlite3_column_int64(s,1);
        row->archived=sqlite3_column_int(s,5);
        row->stamp=channel_stamp(row->id,row->revision,col(s,2),col(s,3),col(s,4));
        snprintf(row->room,sizeof(row->room),"%s",col(s,7));
        /* What decides a user's access, joined list and activity, not revisions or names. */
        access=joined_stamp(access,channel_stamp(row->id,row->archived*2+sqlite3_column_int(s,6),col(s,2),"",""),0,0);
    }
    sqlite3_finalize(s);
    if (status!=SQLITE_DONE || (!space && !grow((void **)&w->spaces,&w->space_capacity,w->space_count,sizeof(*space)))) {
        free(rows);
        return NULL;
    }
    if (!space) space=&w->spaces[w->space_count++];
    else free(space->channels);
    *space=(Space){.workspace=workspace,.version=version,.access=access,.channels=rows,.count=count,
        .profile=number(w->db,"SELECT version FROM workspace_profile_versions WHERE workspace_id=?","i",workspace),
        .minutes=number(w->db,"SELECT message_edit_minutes FROM workspaces WHERE id=?","i",workspace)};
    return space;
}

static int by_id(const void *key, const void *row)
{
    Id id=*(const Id *)key, other=((const SpaceChannel *)row)->id;
    return id<other ? -1 : id>other;
}

/* Reloads everything that belongs to this user, starting with the session itself. */
static bool refresh(sqlite3 *db, LivePeer *peer, const Space *space, Id channel, Id now)
{
    sqlite3_stmt *session=sql(db,
        "SELECT s.expires,m.role FROM sessions s LEFT JOIN members m ON m.workspace_id=? AND m.user_id=s.user_id "
        "WHERE s.token=? AND s.user_id=? AND s.expires>?",
        "isii",peer->workspace,peer->session,peer->user,now);
    int found=session ? sqlite3_step(session) : SQLITE_ERROR;
    bool done=false;
    if (found==SQLITE_DONE || (found==SQLITE_ROW && !*col(session,1))) {
        publish(peer,found==SQLITE_DONE ? "{\"access\":401}" : "{\"access\":403}");
        peer->denied=true;
        done=true;
    } else if (found==SQLITE_ROW) {
        snprintf(peer->role,sizeof(peer->role),"%s",col(session,1));
        sqlite3_stmt *s=joined_channels(db,peer->user,peer->workspace);
        size_t count=0;
        int status=s ? SQLITE_ROW : SQLITE_ERROR;
        while (s && (status=sqlite3_step(s))==SQLITE_ROW) {
            if (!grow((void **)&peer->joined,&peer->joined_capacity,count,sizeof(*peer->joined))) break;
            peer->joined[count].channel=sqlite3_column_int64(s,0);
            peer->joined[count].last_id=sqlite3_column_int64(s,1);
            peer->joined[count++].manager=sqlite3_column_int64(s,2);
        }
        sqlite3_finalize(s);
        if (status==SQLITE_DONE) {
            const Actor actor={.id=peer->user};
            const Context c={.db=db,.actor=&actor,.workspace=peer->workspace,.role=peer->role};
            peer->joined_count=count;
            peer->update.channel=channel;
            workspace_personal(&c,&peer->update);
            peer->typing_allowed=peer->update.available && number(db,
                "SELECT 1 FROM channel_members cm JOIN channels c ON c.id=cm.channel_id "
                "WHERE cm.channel_id=? AND cm.user_id=? AND c.archived IS NULL","ii",channel,peer->user);
            peer->expires=sqlite3_column_int64(session,0);
            peer->access=space->access;
            peer->refreshes++;
            done=true;
        }
    }
    sqlite3_finalize(session);
    return done;
}

/* Folds the shared channel stamps into the user's update in memory and publishes it if it moved. */
static void compose(LivePeer *peer, const Space *space, Id channel)
{
    WorkspaceUpdate *u=&peer->update;
    uint64_t stamp=sidebar_stamp(peer->role,space->profile,space->minutes);
    for (size_t i=0,at=0;i<peer->joined_count;i++) {
        while (at<space->count && space->channels[at].id<peer->joined[i].channel) at++;
        if (at<space->count && space->channels[at].id==peer->joined[i].channel && !space->channels[at].archived)
            stamp=joined_stamp(stamp,space->channels[at].stamp,peer->joined[i].last_id,peer->joined[i].manager);
    }
    snprintf(u->workspace,sizeof(u->workspace),"%016llx",(unsigned long long)stamp);
    const SpaceChannel *row=u->available ? bsearch(&channel,space->channels,space->count,sizeof(*row),by_id) : NULL;
    u->revision=row ? row->revision : 0;
    snprintf(u->room,sizeof(u->room),"%s",row ? row->room : "");
    workspace_cursor(u);
    if (peer->channel!=channel || strcmp(peer->cursor,u->cursor)) {
        Json *frame=workspace_json(u);
        publish(peer,json_object_to_json_string_ext(frame,JSON_C_TO_STRING_PLAIN));
        json_object_put(frame);
        memcpy(peer->cursor,u->cursor,sizeof(peer->cursor));
    }
    peer->channel=channel;
}

static void advance_meeting(sqlite3 *db, LivePeer *peer, Id now)
{
    sqlite3_stmt *stmt=sql(db,"SELECT (SELECT coalesce(max(id),0) FROM signals WHERE room_id=r.id "
        "AND (kind<>'declined' OR target='u'||?1)),s.expires,c.revision "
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

/* A peer whose versions did not move costs nothing; a workspace write costs one shared
 * channel load per workspace and an in-memory fold per peer; only a user's own writes,
 * a channel switch or a change to channel access rules run that user's queries again. */
static void advance(Worker *w, LivePeer *peer, Id now)
{
    if (peer->denied) return;
    if (*peer->meeting) {
        advance_meeting(w->db,peer,now);
        return;
    }
    Id channel=atomic_load(&peer->watch);
    if (channel<0) return;
    sqlite3_bind_int64(w->versions,1,peer->workspace);
    sqlite3_bind_int64(w->versions,2,peer->user);
    bool found=sqlite3_step(w->versions)==SQLITE_ROW;
    Id workspace=found ? sqlite3_column_int64(w->versions,0) : 0, user=found ? sqlite3_column_int64(w->versions,1) : 0;
    sqlite3_reset(w->versions);
    if (!found) return;
    bool personal=channel!=peer->channel || now>=peer->expires || user!=peer->user_version;
    if (personal || workspace!=peer->workspace_version) {
        Space *space=load_space(w,peer->workspace,workspace);
        if (!space) return;
        if ((personal || space->access!=peer->access) && !refresh(w->db,peer,space,channel,now)) return;
        if (!peer->denied) compose(peer,space,channel);
    }
    peer->workspace_version=workspace;
    peer->user_version=user;
}

static void purge(LivePeer **head, bool all)
{
    for (LivePeer **link=head; *link;) {
        LivePeer *peer=*link;
        if (all || atomic_load(&peer->closed)) {
            *link=peer->next;
            pthread_mutex_destroy(&peer->lock);
            free(peer->joined);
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
        pthread_mutex_lock(&peer->lock);
        Id thread=peer->composing;
        bool active=peer->composing_until>now && peer->composing_channel==peer->channel;
        pthread_mutex_unlock(&peer->lock);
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
        snprintf(peer->typing_frame,sizeof(peer->typing_frame),"%s",json_object_to_json_string_ext(out,JSON_C_TO_STRING_PLAIN));
        json_object_put(out);
    }
}

/* One pass over every peer inside one read snapshot. Statements end with the pass: on a pooled
 * connection they must not outlive the transaction. */
static void live_tick(Worker *w, LivePeer *peers, Id now)
{
    if (!(w->versions=sql(w->db,"SELECT coalesce((SELECT version FROM live_workspace_versions WHERE id=?),0),"
            "coalesce((SELECT version FROM live_user_versions WHERE id=?),0)","ii",(Id)0,(Id)0)))
        return;
    for (LivePeer *peer=peers;peer;peer=peer->next)
        advance(w,peer,now);
    sqlite3_finalize(w->versions);
    w->versions=NULL;
    send_typing(w->db,peers,&w->typists,&w->typist_capacity,now);
    /* ponytail: linear scans, fine for the handful of workspaces one instance serves. */
    for (size_t i=0;i<w->space_count;) {
        bool used=false;
        for (LivePeer *peer=peers;peer && !used;peer=peer->next) used=peer->workspace==w->spaces[i].workspace;
        if (used) i++;
        else {
            free(w->spaces[i].channels);
            w->spaces[i]=w->spaces[--w->space_count];
        }
    }
}

/* Publishes each peer's waiting frames. A full queue keeps them, and the peer's newer snapshots
 * replace them, until the next pass. False means something is still waiting. */
static bool flush(bare_server *server, LivePeer *peers)
{
    for (LivePeer *peer=peers;peer;peer=peer->next) {
        char *frames[]={peer->frame,peer->typing_frame};
        for (size_t i=0;i<2;i++) {
            if (!*frames[i]) continue;
            bare_status status=server ? bare_server_publish(server,(bare_str){peer->topic,strlen(peer->topic)},
                BARE_WS_TEXT,(bare_str){frames[i],strlen(frames[i])}) : BARE_BUSY;
            if (status==BARE_BUSY || status==BARE_CANCELLED) return false;
            *frames[i]=0;
        }
    }
    return true;
}

static bool live_pass(LiveUpdates *live, Worker *w, LivePeer *peers)
{
    bare_tx *tx;
    if (bare_tx_begin_read(live->app->db,NULL,&tx)!=BARE_OK) return false;
    w->db=bare_tx_sqlite(tx);
    live_tick(w,peers,time(NULL));
    w->db=NULL;
    bare_tx_rollback(tx);
    return flush(atomic_load(&live->server),peers);
}

static void worker_close(Worker *w)
{
    for (size_t i=0;i<w->space_count;i++) free(w->spaces[i].channels);
    free(w->spaces);
    free(w->typists);
}

/* Commits on app->db wake the worker. The fallback pass expires typing indicators (6 s),
 * sessions and meetings, and picks up writes from other processes such as the CLI: a second
 * keeps those within the old 200 ms poll's order of magnitude for one cheap pass per second.
 * After a pass the worker waits 50 ms so a burst of commits costs one pass, not one each:
 * at most 20 frames a second per socket, as many passes holding a pooled connection. */
enum { FALLBACK_MS = 1000, COALESCE_MS = 50 };

static void *live_worker(void *context)
{
    LiveUpdates *live=context;
    Worker w={0};
    LivePeer *peers=NULL;
    bool waiting=false;
    pthread_mutex_lock(&live->lock);
    while (!live->stopping) {
        if (!waiting && !live->woken) {
            struct timespec until;
            clock_gettime(CLOCK_MONOTONIC,&until);
            until.tv_sec+=FALLBACK_MS/1000;
            (void)pthread_cond_timedwait(&live->changed,&live->lock,&until);
            if (live->stopping) break;
        }
        live->woken=false;
        pthread_mutex_unlock(&live->lock);
        accept_peers(live,&peers);
        purge(&peers,false);
        waiting=peers && !live_pass(live,&w,peers);
        nanosleep(&(struct timespec){.tv_nsec=COALESCE_MS*1000000L},NULL);
        pthread_mutex_lock(&live->lock);
    }
    pthread_mutex_unlock(&live->lock);
    accept_peers(live,&peers);
    purge(&peers,true);
    worker_close(&w);
    return NULL;
}

bool live_start(app_state *app)
{
    LiveUpdates *live=calloc(1,sizeof(*live));
    if (!live) return false;
    live->app=app;
    atomic_init(&live->pending,NULL);
    atomic_init(&live->server,NULL);
    atomic_init(&live->topics,1);
    pthread_condattr_t monotonic;
    bool ready=!pthread_condattr_init(&monotonic);
    if (ready) {
        ready=!pthread_condattr_setclock(&monotonic,CLOCK_MONOTONIC) && !pthread_cond_init(&live->changed,&monotonic);
        pthread_condattr_destroy(&monotonic);
    }
    if (ready && pthread_mutex_init(&live->lock,NULL)) {
        pthread_cond_destroy(&live->changed);
        ready=false;
    }
    if (ready && pthread_create(&live->worker,NULL,live_worker,live)) {
        pthread_mutex_destroy(&live->lock);
        pthread_cond_destroy(&live->changed);
        ready=false;
    }
    if (!ready) {
        free(live);
        return false;
    }
    app->live=live;
    return true;
}

/* Call after bare_server_stop and before bare_server_destroy: the worker publishes until joined. */
void live_stop(app_state *app)
{
    LiveUpdates *live=app->live;
    if (!live) return;
    pthread_mutex_lock(&live->lock);
    live->stopping=true;
    pthread_cond_signal(&live->changed);
    pthread_mutex_unlock(&live->lock);
    pthread_join(live->worker,NULL);
    pthread_mutex_destroy(&live->lock);
    pthread_cond_destroy(&live->changed);
    free(live);
    app->live=NULL;
}
