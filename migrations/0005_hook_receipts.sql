CREATE TABLE hook_receipts(
  integration_id INTEGER NOT NULL REFERENCES integrations ON DELETE CASCADE,
  nonce TEXT NOT NULL, message_id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE,
  created INTEGER NOT NULL,
  PRIMARY KEY(integration_id,nonce)
);
CREATE INDEX hook_receipts_message ON hook_receipts(message_id);
