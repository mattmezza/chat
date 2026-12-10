-- Workspace commands have no home channel. Preserve integration IDs, hook receipts,
-- and active response URLs while extending the existing integration tables.
CREATE TABLE integrations_new(
  id INTEGER PRIMARY KEY, workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
  channel_id INTEGER REFERENCES channels ON DELETE CASCADE,
  created_by INTEGER NOT NULL REFERENCES users, name TEXT NOT NULL,
  kind TEXT NOT NULL CHECK(kind IN ('inbound','outbound')), token TEXT NOT NULL UNIQUE,
  endpoint TEXT NOT NULL DEFAULT '', enabled INTEGER NOT NULL DEFAULT 1,
  created INTEGER NOT NULL DEFAULT (unixepoch()),
  protocol TEXT NOT NULL DEFAULT 'chat' CHECK(protocol IN ('chat','slack')),
  CHECK(channel_id IS NOT NULL OR (kind='outbound' AND protocol='slack'))
);
INSERT INTO integrations_new SELECT id,workspace_id,channel_id,created_by,name,kind,token,endpoint,enabled,created,protocol
FROM integrations;

CREATE TABLE hook_receipts_new(
  integration_id INTEGER NOT NULL REFERENCES integrations_new ON DELETE CASCADE,
  nonce TEXT NOT NULL, message_id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE,
  created INTEGER NOT NULL, PRIMARY KEY(integration_id,nonce)
);
INSERT INTO hook_receipts_new SELECT integration_id,nonce,message_id,created FROM hook_receipts;

CREATE TABLE slash_commands_new(
  integration_id INTEGER PRIMARY KEY REFERENCES integrations_new ON DELETE CASCADE,
  workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
  channel_id INTEGER REFERENCES channels ON DELETE CASCADE,
  command TEXT NOT NULL, hint TEXT NOT NULL DEFAULT '', UNIQUE(channel_id,command)
);
INSERT INTO slash_commands_new(integration_id,workspace_id,channel_id,command)
SELECT sc.integration_id,i.workspace_id,sc.channel_id,sc.command FROM slash_commands sc JOIN integrations i ON i.id=sc.integration_id;

CREATE TABLE slash_responses_new(
  token_hash TEXT PRIMARY KEY, integration_id INTEGER NOT NULL REFERENCES integrations_new ON DELETE CASCADE,
  channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
  user_id INTEGER REFERENCES users ON DELETE CASCADE, receipt TEXT UNIQUE,
  expires INTEGER NOT NULL, remaining INTEGER NOT NULL DEFAULT 5,
  replies TEXT NOT NULL DEFAULT '[]'
);
INSERT INTO slash_responses_new(token_hash,integration_id,channel_id,expires,remaining)
SELECT s.token_hash,s.integration_id,i.channel_id,s.expires,s.remaining
FROM slash_responses s JOIN integrations i ON i.id=s.integration_id;

DROP TABLE slash_responses;
DROP TABLE slash_commands;
DROP TABLE hook_receipts;
DROP TRIGGER integration_webhook_deliveries;
DROP TABLE integrations;
ALTER TABLE integrations_new RENAME TO integrations;
ALTER TABLE hook_receipts_new RENAME TO hook_receipts;
ALTER TABLE slash_commands_new RENAME TO slash_commands;
ALTER TABLE slash_responses_new RENAME TO slash_responses;

CREATE INDEX integrations_channel ON integrations(channel_id,enabled);
CREATE INDEX hook_receipts_message ON hook_receipts(message_id);
CREATE UNIQUE INDEX slash_workspace_command ON slash_commands(workspace_id,command) WHERE channel_id IS NULL;
CREATE INDEX slash_expiry ON slash_responses(expires);
CREATE INDEX slash_responses_integration ON slash_responses(integration_id);
CREATE TRIGGER integration_webhook_deliveries AFTER DELETE ON integrations BEGIN
  DELETE FROM bare_webhook_deliveries WHERE subscription='integration:'||old.id;
END;
