CREATE INDEX members_user ON members(user_id,workspace_id);
CREATE INDEX channels_workspace ON channels(workspace_id,kind);
CREATE INDEX workspace_organization ON workspaces(org_id);
CREATE INDEX files_member ON files(user_id);
CREATE INDEX participants_heartbeat ON participants(room_id,heartbeat);
CREATE INDEX rooms_channel_time ON rooms(channel_id,created);
CREATE INDEX invites_email ON invitations(email,expires);
CREATE INDEX integrations_channel ON integrations(channel_id,enabled);
