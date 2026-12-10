-- The directory orders by the highest visible reply ID in the parent's channel.
ALTER TABLE messages ADD COLUMN latest_reply_id INTEGER;

UPDATE messages SET latest_reply_id=latest.id
FROM (
  SELECT r.thread_id,max(r.id) id FROM messages r JOIN messages parent ON parent.id=r.thread_id
  WHERE r.thread_id IS NOT NULL AND r.deleted_at IS NULL AND r.channel_id=parent.channel_id
  GROUP BY r.thread_id
) latest WHERE messages.id=latest.thread_id;

DROP INDEX visible_thread_roots;
CREATE INDEX visible_thread_roots ON messages(channel_id,latest_reply_id DESC)
WHERE thread_id IS NULL AND latest_reply_id IS NOT NULL;

CREATE TRIGGER thread_latest_reply_insert AFTER INSERT ON messages
WHEN new.thread_id IS NOT NULL AND new.deleted_at IS NULL BEGIN
  UPDATE messages SET latest_reply_id=new.id WHERE id=new.thread_id AND channel_id=new.channel_id
    AND (latest_reply_id IS NULL OR latest_reply_id<new.id);
END;

CREATE TRIGGER thread_latest_reply_delete AFTER DELETE ON messages
WHEN old.thread_id IS NOT NULL AND old.deleted_at IS NULL BEGIN
  UPDATE messages SET latest_reply_id=(SELECT r.id FROM messages r WHERE r.thread_id=messages.id
    AND r.channel_id=messages.channel_id AND r.deleted_at IS NULL ORDER BY r.id DESC LIMIT 1)
  WHERE id=old.thread_id AND latest_reply_id=old.id;
END;

CREATE TRIGGER thread_latest_reply_update AFTER UPDATE OF id,thread_id,channel_id,deleted_at ON messages
WHEN old.id<>new.id OR old.thread_id IS NOT new.thread_id OR old.channel_id<>new.channel_id
  OR (old.deleted_at IS NULL)<>(new.deleted_at IS NULL) BEGIN
  UPDATE messages SET latest_reply_id=(SELECT r.id FROM messages r WHERE r.thread_id=messages.id
    AND r.channel_id=messages.channel_id AND r.deleted_at IS NULL ORDER BY r.id DESC LIMIT 1)
  WHERE (id=old.thread_id AND latest_reply_id=old.id) OR (id=new.id AND old.channel_id<>new.channel_id);
  UPDATE messages SET latest_reply_id=new.id WHERE new.deleted_at IS NULL
    AND id=new.thread_id AND channel_id=new.channel_id AND (latest_reply_id IS NULL OR latest_reply_id<new.id);
END;
