ALTER TABLE channels ADD COLUMN members_only INTEGER NOT NULL DEFAULT 0;
CREATE INDEX messages_member_channel ON messages(user_id,channel_id);
CREATE INDEX channel_members_user ON channel_members(user_id,channel_id);
CREATE INDEX invitations_workspace ON invitations(workspace_id);
