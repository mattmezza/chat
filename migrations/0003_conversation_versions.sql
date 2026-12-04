ALTER TABLE channels ADD COLUMN revision INTEGER NOT NULL DEFAULT 0;
CREATE INDEX messages_timeline ON messages(channel_id,thread_id,created,id);
CREATE INDEX messages_thread_time ON messages(thread_id,created,id);

CREATE TRIGGER message_added AFTER INSERT ON messages BEGIN
  UPDATE channels SET revision=revision+1 WHERE id=new.channel_id;
END;
CREATE TRIGGER message_changed AFTER UPDATE OF body, quote_id, thread_id, edited ON messages BEGIN
  UPDATE channels SET revision=revision+1 WHERE id=new.channel_id;
END;
CREATE TRIGGER message_removed AFTER DELETE ON messages BEGIN
  UPDATE channels SET revision=revision+1 WHERE id=old.channel_id;
END;
CREATE TRIGGER reaction_added AFTER INSERT ON reactions BEGIN
  UPDATE channels SET revision=revision+1 WHERE id=(SELECT channel_id FROM messages WHERE id=new.message_id);
END;
CREATE TRIGGER reaction_removed AFTER DELETE ON reactions BEGIN
  UPDATE channels SET revision=revision+1 WHERE id=(SELECT channel_id FROM messages WHERE id=old.message_id);
END;
CREATE TRIGGER file_added AFTER INSERT ON files BEGIN
  UPDATE channels SET revision=revision+1 WHERE id=(SELECT channel_id FROM messages WHERE id=new.message_id);
END;
