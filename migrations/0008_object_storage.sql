ALTER TABLE files ADD COLUMN object_key TEXT;
ALTER TABLE files ADD COLUMN storage INTEGER NOT NULL DEFAULT 0 CHECK(storage IN (0,1,2));
CREATE UNIQUE INDEX files_object ON files(object_key) WHERE object_key IS NOT NULL;
CREATE TABLE blob_gc(
  object_key TEXT PRIMARY KEY,
  storage INTEGER NOT NULL CHECK(storage IN (1,2)),
  ready INTEGER NOT NULL
);
CREATE INDEX blob_gc_ready ON blob_gc(ready);
CREATE TRIGGER files_queue_delete AFTER DELETE ON files WHEN OLD.object_key IS NOT NULL
BEGIN
  INSERT OR REPLACE INTO blob_gc(object_key,storage,ready) VALUES(OLD.object_key,OLD.storage,unixepoch()+120);
END;
CREATE TRIGGER files_queue_replacement AFTER UPDATE OF object_key ON files
WHEN OLD.object_key IS NOT NULL AND OLD.object_key IS NOT NEW.object_key
BEGIN
  INSERT OR REPLACE INTO blob_gc(object_key,storage,ready) VALUES(OLD.object_key,OLD.storage,unixepoch()+120);
END;
