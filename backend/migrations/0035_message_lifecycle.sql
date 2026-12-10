ALTER TABLE workspaces ADD COLUMN message_edit_minutes INTEGER NOT NULL DEFAULT 120
  CHECK(message_edit_minutes BETWEEN 0 AND 2147483647);
ALTER TABLE messages ADD COLUMN deleted_at INTEGER;
ALTER TABLE messages ADD COLUMN deleted_by INTEGER REFERENCES users ON DELETE SET NULL;
CREATE INDEX deliveries_message ON deliveries(message_id);

CREATE TRIGGER live_message_edit_window AFTER UPDATE OF message_edit_minutes ON workspaces
WHEN old.message_edit_minutes<>new.message_edit_minutes BEGIN
  INSERT INTO live_workspace_versions VALUES(new.id,1)
  ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER purge_deleted_message AFTER UPDATE OF deleted_at ON messages
WHEN old.deleted_at IS NULL AND new.deleted_at IS NOT NULL BEGIN
  DELETE FROM files WHERE message_id=new.id;
  DELETE FROM reactions WHERE message_id=new.id;
  DELETE FROM pinned_messages WHERE message_id=new.id;
  DELETE FROM saved WHERE message_id=new.id;
  DELETE FROM message_links WHERE message_id=new.id;
  DELETE FROM activity WHERE message_id=new.id;
  DELETE FROM deliveries WHERE message_id=new.id;
END;
