-- Existing calls used browser-to-browser signaling. Keep their history and start new sessions with Videocalls.
UPDATE rooms SET ended=unixepoch() WHERE ended IS NULL;
UPDATE participants SET left_at=unixepoch() WHERE left_at IS NULL;
DELETE FROM signals;
ALTER TABLE rooms ADD COLUMN ready INTEGER NOT NULL DEFAULT 1;
ALTER TABLE rooms ADD COLUMN remote_closed INTEGER NOT NULL DEFAULT 1;
ALTER TABLE rooms ADD COLUMN checked INTEGER NOT NULL DEFAULT 0;
ALTER TABLE rooms ADD COLUMN occupied_at INTEGER NOT NULL DEFAULT 0;
CREATE INDEX rooms_remote_check ON rooms(checked) WHERE remote_closed=0;
ALTER TABLE participants ADD COLUMN recording INTEGER NOT NULL DEFAULT 0;

CREATE TABLE meeting_remote_closures (
    id TEXT PRIMARY KEY,
    checked INTEGER NOT NULL DEFAULT 0
);
CREATE TRIGGER queue_deleted_remote_room AFTER DELETE ON rooms
WHEN old.remote_closed=0 BEGIN
    INSERT OR IGNORE INTO meeting_remote_closures(id) VALUES(old.id);
END;

-- A pending reservation stays invisible until the media service accepts it.
CREATE TRIGGER live_rooms_ready AFTER UPDATE OF ready ON rooms
WHEN new.ready<>old.ready BEGIN
    INSERT INTO live_workspace_versions SELECT workspace_id,1 FROM channels WHERE id=new.channel_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;
