ALTER TABLE invitations ADD COLUMN gmail_mailbox TEXT GENERATED ALWAYS AS (
  CASE WHEN lower(substr(email,-10))='@gmail.com' THEN replace(lower(
    substr(email,1,instr(substr(email,1,instr(email,'@')-1)||'+','+')-1)),'.','') END
) VIRTUAL;
CREATE INDEX invitations_gmail ON invitations(gmail_mailbox) WHERE gmail_mailbox IS NOT NULL;
ALTER TABLE signup_emails ADD COLUMN gmail_mailbox TEXT GENERATED ALWAYS AS (
  CASE WHEN lower(substr(email,-10))='@gmail.com' THEN replace(lower(
    substr(email,1,instr(substr(email,1,instr(email,'@')-1)||'+','+')-1)),'.','') END
) VIRTUAL;
CREATE INDEX signup_emails_gmail ON signup_emails(workspace_id,gmail_mailbox) WHERE gmail_mailbox IS NOT NULL;
