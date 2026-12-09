-- Denormalized for the sidebar and timeline. Soft deletion keeps the row, so like the queries these replace,
-- deleted messages still count; only INSERT, DELETE and moves change the values.
ALTER TABLE channels ADD COLUMN last_message_id INTEGER NOT NULL DEFAULT 0;
ALTER TABLE channels ADD COLUMN last_activity INTEGER;
ALTER TABLE messages ADD COLUMN reply_count INTEGER NOT NULL DEFAULT 0;

UPDATE channels SET last_message_id=coalesce((SELECT max(id) FROM messages WHERE channel_id=channels.id),0),
  last_activity=(SELECT max(created) FROM messages WHERE channel_id=channels.id);
UPDATE messages SET reply_count=r.total
FROM (SELECT thread_id,count(*) total FROM messages WHERE thread_id IS NOT NULL GROUP BY thread_id) r
WHERE messages.id=r.thread_id;

-- One UPDATE of channels per message as before, so live_channels_update still fires once.
DROP TRIGGER message_added;
CREATE TRIGGER message_added AFTER INSERT ON messages BEGIN
  UPDATE channels SET revision=revision+1,last_message_id=max(last_message_id,new.id),
    last_activity=max(coalesce(last_activity,new.created),new.created) WHERE id=new.channel_id;
  UPDATE messages SET reply_count=reply_count+1 WHERE id=new.thread_id;
END;

-- Retention deletes oldest first, so the recounts below rarely run.
DROP TRIGGER message_removed;
CREATE TRIGGER message_removed AFTER DELETE ON messages BEGIN
  UPDATE channels SET revision=revision+1,
    last_message_id=CASE WHEN last_message_id=old.id
      THEN coalesce((SELECT max(id) FROM messages WHERE channel_id=old.channel_id),0) ELSE last_message_id END,
    last_activity=CASE WHEN last_activity<=old.created
      THEN (SELECT max(created) FROM messages WHERE channel_id=old.channel_id) ELSE last_activity END
  WHERE id=old.channel_id;
  UPDATE messages SET reply_count=reply_count-1 WHERE id=old.thread_id;
END;

-- Also covers ON DELETE SET NULL when a root is removed: the root row is already gone.
CREATE TRIGGER message_thread_moved AFTER UPDATE OF thread_id ON messages
WHEN old.thread_id IS NOT new.thread_id BEGIN
  UPDATE messages SET reply_count=reply_count-1 WHERE id=old.thread_id;
  UPDATE messages SET reply_count=reply_count+1 WHERE id=new.thread_id;
END;

CREATE TRIGGER message_channel_moved AFTER UPDATE OF channel_id, created ON messages
WHEN old.channel_id<>new.channel_id OR old.created<>new.created BEGIN
  UPDATE channels SET last_message_id=coalesce((SELECT max(id) FROM messages WHERE channel_id=channels.id),0),
    last_activity=(SELECT max(created) FROM messages WHERE channel_id=channels.id)
  WHERE id IN (old.channel_id,new.channel_id);
END;
