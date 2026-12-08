CREATE TABLE invitation_mail_links(
  digest TEXT PRIMARY KEY,
  invite_id TEXT NOT NULL REFERENCES invitations(invite_id) ON DELETE CASCADE
) WITHOUT ROWID;
CREATE INDEX invitation_mail_links_invite ON invitation_mail_links(invite_id);

ALTER TABLE invitations ADD COLUMN mail_inviter TEXT NOT NULL DEFAULT '';

-- The invitation and its Bare job share the same write transaction.
CREATE TRIGGER invitations_queue_mail AFTER INSERT ON invitations WHEN NEW.mail_status='queued'
BEGIN
  INSERT INTO bare_jobs(kind,payload,locale,available_at,max_attempts)
  VALUES('invitation_mail',NEW.invite_id,'en',unixepoch(),3);
END;

CREATE TRIGGER invitations_replace_mail BEFORE UPDATE OF invite_id ON invitations WHEN OLD.invite_id IS NOT NEW.invite_id
BEGIN
  DELETE FROM invitation_mail_links WHERE invite_id=OLD.invite_id;
  INSERT INTO bare_jobs(kind,payload,locale,available_at,max_attempts)
  SELECT 'invitation_mail',NEW.invite_id,'en',unixepoch(),3 WHERE NEW.mail_status='queued';
END;

CREATE TRIGGER invitations_consume_mail AFTER UPDATE OF accepted ON invitations WHEN NEW.accepted IS NOT NULL
BEGIN
  DELETE FROM invitation_mail_links WHERE invite_id=NEW.invite_id;
END;

CREATE TRIGGER invitations_fail_mail AFTER UPDATE OF state ON bare_jobs
WHEN NEW.kind='invitation_mail' AND NEW.state='failed' AND OLD.state<>'failed'
BEGIN
  UPDATE invitations SET mail_status='failed' WHERE invite_id=NEW.payload AND mail_status='queued';
END;
