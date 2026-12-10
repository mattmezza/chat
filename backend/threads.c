#include "chat.h"
#include "contracts.gen.h"

#define THREAD_UNREAD(root, channel, latest, cutoff) \
    "EXISTS(SELECT 1 FROM messages reply WHERE reply.thread_id=" root " AND reply.channel_id=" channel " " \
    "AND reply.deleted_at IS NULL AND reply.user_id IS NOT ?1 AND reply.id BETWEEN " \
    "coalesce((SELECT last_id FROM thread_reads WHERE message_id=" root " AND user_id=?1),0)+1 AND " latest " " \
    "AND (reply.id>" cutoff " OR EXISTS(SELECT 1 FROM activity a WHERE a.message_id=reply.id " \
    "AND a.user_id=?1 AND a.read_at IS NULL)))"
#define THREAD_FILTER(root, channel, latest, cutoff) \
    "CASE WHEN ?5 IN ('unread','read') THEN (?5='unread')=" THREAD_UNREAD(root,channel,latest,cutoff) " ELSE 1 END"

/* The global page cannot include a cached reply past the first ?7 matches in its channel. */
#define THREAD_CHANNEL_SLICE(direction) \
    "SELECT c.id,reply.value,c.read_cutoff FROM readable_channels c CROSS JOIN json_each((" \
    "  SELECT json_group_array(latest_reply_id) FROM (" \
    "    SELECT m.latest_reply_id FROM messages m WHERE m.channel_id=c.id AND m.thread_id IS NULL " \
    "    AND m.latest_reply_id>?9 AND m.latest_reply_id<?4 AND m.latest_reply_id<=?8 " \
    "    AND " THREAD_FILTER("m.id","c.id","m.latest_reply_id","c.read_cutoff") \
    "    ORDER BY m.latest_reply_id " direction " LIMIT ?7" \
    "  ))) reply"

void workspace_threads(const Context *c, Json *out, Id before, Id after, Id through, const char *filter)
{
    enum { page_size = 40 };
    bool display = prefers_display_names(c);
    if (before) after=0;
    const char *order = after ? "ASC" : "DESC";
    const char *details =
        "SELECT m.id,m.channel_id,m.thread_id,m.created,p.latest_reply,latest.created last_reply_at,"
        "m.reply_count replies,c.kind,c.name slug,"
        "CASE WHEN m.deleted_at IS NULL THEN substr(m.body,1,440) ELSE 'Message deleted' END body,"
        "coalesce(m.original_author," CHAT_SCOPED_NAME("u","up","?6") ",'Former teammate') author,"
        CHAT_CONVERSATION_NAME("c","?1","?6",
            "(SELECT " CHAT_SCOPED_NAME("peer","profile","?6") " FROM channel_members x JOIN users peer ON peer.id=x.user_id "
            "LEFT JOIN workspace_profiles profile ON profile.workspace_id=c.workspace_id AND profile.user_id=peer.id "
            "WHERE x.channel_id=c.id AND x.user_id<>?1 ORDER BY x.user_id LIMIT 1)") " channel,"
        "CASE ?5 WHEN 'unread' THEN 1 WHEN 'read' THEN 0 ELSE " THREAD_UNREAD("m.id","c.id","p.latest_reply","p.read_cutoff")
        " END unread "
        "FROM page p JOIN messages latest ON latest.id=p.latest_reply JOIN messages m ON m.id=latest.thread_id "
        "JOIN channels c ON c.id=p.channel_id "
        "LEFT JOIN users u ON u.id=m.user_id "
        "LEFT JOIN workspace_profiles up ON up.workspace_id=c.workspace_id AND up.user_id=m.user_id";
    char *statement = sqlite3_mprintf(
        "WITH readable_channels AS MATERIALIZED ("
        "  SELECT c.id,w.thread_read_cutoff read_cutoff FROM channels c JOIN workspaces w ON w.id=c.workspace_id "
        "  LEFT JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=?1 "
        "  WHERE c.workspace_id=?2 AND " CHAT_CHANNEL_READER("c","cm","?3") "),"
        // Only threads with activity newer than the snapshot need a historical lookup.
        "history(id,channel_id,latest_reply,read_cutoff) AS MATERIALIZED ("
        "  SELECT m.id,m.channel_id,(SELECT reply.id FROM messages reply WHERE reply.thread_id=m.id "
        "    AND reply.channel_id=c.id AND reply.deleted_at IS NULL AND reply.id<=?8 ORDER BY reply.id DESC LIMIT 1),"
        "    c.read_cutoff FROM readable_channels c CROSS JOIN messages m "
        "    ON m.channel_id=c.id AND m.thread_id IS NULL "
        "  WHERE m.latest_reply_id>?8 AND ?8>?9"
        "),candidates(channel_id,latest_reply,read_cutoff) AS ("
           THREAD_CHANNEL_SLICE("%s") " UNION ALL "
        "  SELECT h.channel_id,h.latest_reply,h.read_cutoff FROM history h WHERE h.latest_reply<?4 AND h.latest_reply>?9 "
        "  AND " THREAD_FILTER("h.id","h.channel_id","h.latest_reply","h.read_cutoff")
        "),page AS MATERIALIZED ("
        "  SELECT n.* FROM candidates n "
        "  ORDER BY n.latest_reply %s LIMIT ?7"
        ") %s ORDER BY p.latest_reply %s",order,order,details,order);
    Json *list = statement ? rows(c->db,statement,
        "iisisiiii",c->actor->id,c->workspace,c->role,before ? before : 9223372036854775807LL,
        filter,(Id)display,(Id)page_size+1,through ? through : 9223372036854775807LL,after) : json_object_new_array();
    sqlite3_free(statement);
    size_t count = json_object_array_length(list);
    bool more=count>page_size;
    if (more) {
        json_object_array_del_idx(list,page_size,count-page_size);
        count=page_size;
    }
    if (after) {
        Json *reversed=json_object_new_array_ext((int)count);
        for (size_t i=count;i>0;i--) json_object_array_add(reversed,json_object_get(json_object_array_get_idx(list,i-1)));
        json_object_put(list);
        list=reversed;
    }
    Id first=count ? val(json_object_array_get_idx(list,0),"latest_reply") : 0;
    Id last=count ? val(json_object_array_get_idx(list,count-1),"latest_reply") : 0;
    for (size_t i=0;i<count;i++)
        mention_text_preview(json_object_array_get_idx(list,i),"body",c,display);
    add_int(out,"previous",before || (after && more) ? first : 0);
    add_int(out,"next",after || more ? last : 0);
    add_int(out,"through",through ? through : first);
    add(out,"messages",list);
}

Id latest_thread_reply(const Context *c, Id thread)
{
    return number(c->db,"SELECT latest_reply_id FROM messages WHERE channel_id=? AND id=?","ii",c->channel,thread);
}

static bool save_thread_read(const Context *c, Id thread, Id through)
{
    return run_sql(c->db,"INSERT INTO thread_reads VALUES(?,?,?) ON CONFLICT(message_id,user_id) DO UPDATE "
        "SET last_id=excluded.last_id WHERE thread_reads.last_id<excluded.last_id","iii",thread,c->actor->id,through);
}

void mark_thread_seen(Context *c, Id thread, Id through)
{
    if (number(c->db,"SELECT coalesce((SELECT last_id FROM thread_reads WHERE message_id=? AND user_id=?),0)<?",
        "iii",thread,c->actor->id,through) && context_write(c) &&
        number(c->db,"SELECT 1 FROM messages WHERE id=? AND channel_id=? AND thread_id IS NULL","ii",thread,c->channel) &&
        save_thread_read(c,thread,through)) context_commit(c);
}

bare_response *thread_read(bare_request *r)
{
    thread_read_input p;
    if (thread_read_input_bind(r,&p)!=BARE_OK) return problem(r,422,"Choose a thread to mark as read.");
    Context c;
    if (!context_open(&c,r,true) || !c.channel) return problem(r,404,"Channel unavailable.");
    bool exists=number(c.db,"SELECT 1 FROM messages root JOIN messages reply ON reply.thread_id=root.id "
        "AND reply.channel_id=root.channel_id WHERE root.id=? AND root.channel_id=? AND root.thread_id IS NULL AND reply.id=?",
        "iii",p.thread,c.channel,p.through)>0;
    bool saved=exists && save_thread_read(&c,p.thread,p.through) && context_commit(&c);
    context_close(&c);
    return saved ? ok(r) : problem(r,exists ? 503 : 404,exists ? "Could not mark the thread as read." : "Thread unavailable.");
}
