ALTER TABLE signup_rules RENAME TO previous_signup_rules;
CREATE TABLE signup_rules(
    workspace_id INTEGER PRIMARY KEY REFERENCES workspaces ON DELETE CASCADE,
    mode TEXT NOT NULL CHECK(mode IN ('invite','domain','list','public')),
    domain TEXT NOT NULL DEFAULT ''
);
INSERT INTO signup_rules SELECT workspace_id,mode,domain FROM previous_signup_rules;
DROP TABLE previous_signup_rules;

ALTER TABLE workspaces ADD COLUMN inactive_member_days INTEGER NOT NULL DEFAULT 0
    CHECK(inactive_member_days BETWEEN 0 AND 36500);
ALTER TABLE workspaces ADD COLUMN inactive_member_since INTEGER NOT NULL DEFAULT 0;
CREATE INDEX members_inactivity ON members(workspace_id,seen) WHERE role IN ('member','guest');
