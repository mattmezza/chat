ALTER TABLE digest_due ADD COLUMN mail_job_id INTEGER REFERENCES bare_jobs(id) ON DELETE SET NULL;
CREATE UNIQUE INDEX digest_due_mail_job ON digest_due(mail_job_id) WHERE mail_job_id IS NOT NULL;
DROP INDEX digest_due_order;
CREATE INDEX digest_due_order ON digest_due(due,workspace_id,user_id) WHERE mail_job_id IS NULL;

-- Release the digest after Bare exhausts this batch of attempts, even when the
-- last worker lost its lease. Keep it eligible for a later pass.
CREATE TRIGGER digest_mail_failed AFTER UPDATE OF state ON bare_jobs
WHEN NEW.kind='digest_mail' AND NEW.state='failed' AND OLD.state<>'failed'
BEGIN
  UPDATE digest_due SET mail_job_id=NULL,failures=min(failures+1,7),
    due=max(due,unixepoch()+(60 << min(failures+1,7))) WHERE mail_job_id=NEW.id;
END;

UPDATE bare_jobs SET max_attempts=CASE WHEN kind='invitation_mail' THEN 13 ELSE 9 END,
  available_at=CASE WHEN available_at=0 THEN unixepoch() ELSE available_at END
WHERE kind IN ('invitation_mail','account_mail') AND state IN ('pending','running') AND max_attempts=3;

DROP TRIGGER invitations_queue_mail;
CREATE TRIGGER invitations_queue_mail AFTER INSERT ON invitations WHEN NEW.mail_status='queued'
BEGIN
  INSERT INTO bare_jobs(kind,payload,locale,available_at,max_attempts)
  VALUES('invitation_mail',NEW.invite_id,'en',unixepoch(),13);
END;

DROP TRIGGER invitations_replace_mail;
CREATE TRIGGER invitations_replace_mail BEFORE UPDATE OF invite_id ON invitations WHEN OLD.invite_id IS NOT NEW.invite_id
BEGIN
  DELETE FROM invitation_mail_links WHERE invite_id=OLD.invite_id;
  INSERT INTO bare_jobs(kind,payload,locale,available_at,max_attempts)
  SELECT 'invitation_mail',NEW.invite_id,'en',unixepoch(),13 WHERE NEW.mail_status='queued';
END;
