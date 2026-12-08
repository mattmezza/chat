ALTER TABLE rooms ADD COLUMN message_id INTEGER REFERENCES messages ON DELETE SET NULL;
ALTER TABLE rooms ADD COLUMN recording_by INTEGER REFERENCES users ON DELETE SET NULL;
ALTER TABLE rooms ADD COLUMN recording_ticket TEXT;
ALTER TABLE rooms ADD COLUMN recording_until INTEGER NOT NULL DEFAULT 0;
CREATE UNIQUE INDEX rooms_message ON rooms(message_id) WHERE message_id IS NOT NULL;
CREATE INDEX rooms_recording_expiry ON rooms(recording_until) WHERE recording_ticket IS NOT NULL;

CREATE TRIGGER call_history_changed AFTER UPDATE OF ended ON rooms
WHEN new.ended IS NOT old.ended AND new.message_id IS NOT NULL BEGIN
    UPDATE channels SET revision=revision+1 WHERE id=new.channel_id;
END;
