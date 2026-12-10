CREATE TABLE signup_rules(
  workspace_id INTEGER PRIMARY KEY REFERENCES workspaces ON DELETE CASCADE,
  mode TEXT NOT NULL CHECK(mode IN ('invite','domain','list')),
  domain TEXT NOT NULL DEFAULT ''
);
CREATE TABLE signup_emails(
  workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
  email TEXT NOT NULL COLLATE NOCASE,
  PRIMARY KEY(workspace_id,email)
) WITHOUT ROWID;

CREATE TABLE account_tokens(
  token TEXT PRIMARY KEY,
  kind TEXT NOT NULL CHECK(kind IN ('join','reset')),
  email TEXT NOT NULL COLLATE NOCASE,
  workspace_id INTEGER REFERENCES workspaces ON DELETE CASCADE,
  expires INTEGER NOT NULL,
  CHECK((kind='join') = (workspace_id IS NOT NULL))
);
CREATE INDEX account_tokens_expiry ON account_tokens(expires);
CREATE INDEX account_tokens_address ON account_tokens(kind,email,workspace_id);
CREATE TABLE account_mail_requests(
  id TEXT PRIMARY KEY,
  kind TEXT NOT NULL CHECK(kind IN ('join','reset')),
  email TEXT NOT NULL COLLATE NOCASE,
  workspace_id INTEGER REFERENCES workspaces ON DELETE CASCADE,
  created INTEGER NOT NULL DEFAULT (unixepoch()),
  CHECK((kind='join') = (workspace_id IS NOT NULL))
);
CREATE INDEX account_mail_expiry ON account_mail_requests(created);

ALTER TABLE invitations ADD COLUMN invite_id TEXT;
ALTER TABLE invitations ADD COLUMN mail_status TEXT NOT NULL DEFAULT '';
UPDATE invitations SET invite_id=lower(hex(randomblob(16)));
CREATE UNIQUE INDEX invitations_manage ON invitations(invite_id);
