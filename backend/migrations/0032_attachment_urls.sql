ALTER TABLE files ADD COLUMN public_id TEXT;
UPDATE files SET public_id=lower(hex(randomblob(16)));
CREATE UNIQUE INDEX files_public_id ON files(public_id);
CREATE TRIGGER files_assign_public_id AFTER INSERT ON files WHEN NEW.public_id IS NULL
BEGIN
  UPDATE files SET public_id=lower(hex(randomblob(16))) WHERE id=NEW.id;
END;
