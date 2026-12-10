ALTER TABLE messages ADD COLUMN api_text TEXT;
ALTER TABLE messages ADD COLUMN api_blocks TEXT;
ALTER TABLE messages ADD COLUMN api_attachments TEXT;
ALTER TABLE integrations ADD COLUMN protocol TEXT NOT NULL DEFAULT 'chat' CHECK(protocol IN ('chat','slack'));
CREATE INDEX bot_grant_channel ON bot_channels(channel_id,bot_id);

CREATE TABLE slash_commands (
  integration_id INTEGER PRIMARY KEY REFERENCES integrations ON DELETE CASCADE,
  channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
  command TEXT NOT NULL, UNIQUE(channel_id,command)
);
CREATE TABLE slash_responses (
  token_hash TEXT PRIMARY KEY, integration_id INTEGER NOT NULL REFERENCES integrations ON DELETE CASCADE,
  expires INTEGER NOT NULL, remaining INTEGER NOT NULL DEFAULT 5
);
CREATE INDEX slash_expiry ON slash_responses(expires);
