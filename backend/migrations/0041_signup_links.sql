CREATE TABLE signup_links(
    id INTEGER PRIMARY KEY,
    workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
    name TEXT NOT NULL,
    token TEXT NOT NULL UNIQUE,
    revoked INTEGER NOT NULL DEFAULT 0 CHECK(revoked IN (0,1))
);
CREATE INDEX signup_links_workspace ON signup_links(workspace_id);

-- Keep shared workspace-key URLs and their outstanding confirmations valid on upgrade.
INSERT INTO signup_links(workspace_id,name,token)
SELECT id,'Original signup link',url_key FROM workspaces;

ALTER TABLE account_tokens ADD COLUMN signup_link_id INTEGER REFERENCES signup_links ON DELETE CASCADE;
ALTER TABLE account_mail_requests ADD COLUMN signup_link_id INTEGER REFERENCES signup_links ON DELETE CASCADE;
UPDATE account_tokens SET signup_link_id=(SELECT id FROM signup_links WHERE workspace_id=account_tokens.workspace_id)
WHERE kind='join';
UPDATE account_mail_requests SET signup_link_id=(SELECT id FROM signup_links WHERE workspace_id=account_mail_requests.workspace_id)
WHERE kind='join';
CREATE INDEX account_tokens_signup_link ON account_tokens(signup_link_id) WHERE signup_link_id IS NOT NULL;
CREATE INDEX account_mail_signup_link ON account_mail_requests(signup_link_id) WHERE signup_link_id IS NOT NULL;
