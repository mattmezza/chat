-- Relevant commits advance a scope's version. Presence, job and call heartbeats do not.
CREATE TABLE live_workspace_versions (
    id INTEGER PRIMARY KEY REFERENCES workspaces ON DELETE CASCADE,
    version INTEGER NOT NULL
);
CREATE TABLE live_user_versions (
    id INTEGER PRIMARY KEY REFERENCES users ON DELETE CASCADE,
    version INTEGER NOT NULL
);

CREATE TRIGGER live_channels_insert AFTER INSERT ON channels BEGIN
    INSERT INTO live_workspace_versions SELECT id,1 FROM workspaces WHERE id=new.workspace_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_channels_update AFTER UPDATE ON channels BEGIN
    INSERT INTO live_workspace_versions SELECT id,1 FROM workspaces WHERE id=new.workspace_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_channels_delete AFTER DELETE ON channels BEGIN
    INSERT INTO live_workspace_versions SELECT id,1 FROM workspaces WHERE id=old.workspace_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_rooms_insert AFTER INSERT ON rooms BEGIN
    INSERT INTO live_workspace_versions SELECT id,1 FROM workspaces WHERE id=(SELECT workspace_id FROM channels WHERE id=new.channel_id)
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_rooms_update AFTER UPDATE OF ended ON rooms BEGIN
    INSERT INTO live_workspace_versions SELECT id,1 FROM workspaces WHERE id=(SELECT workspace_id FROM channels WHERE id=new.channel_id)
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_rooms_delete AFTER DELETE ON rooms BEGIN
    INSERT INTO live_workspace_versions SELECT id,1 FROM workspaces WHERE id=(SELECT workspace_id FROM channels WHERE id=old.channel_id)
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_members_insert AFTER INSERT ON members BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=new.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_members_update AFTER UPDATE OF role ON members BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=new.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_members_delete AFTER DELETE ON members BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=old.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_channel_members_insert AFTER INSERT ON channel_members BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=new.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_channel_members_update AFTER UPDATE OF manager ON channel_members BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=new.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_channel_members_delete AFTER DELETE ON channel_members BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=old.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_channel_reads_insert AFTER INSERT ON channel_reads BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=new.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_channel_reads_update AFTER UPDATE OF last_id ON channel_reads BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=new.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_channel_reads_delete AFTER DELETE ON channel_reads BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=old.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_hidden_dms_insert AFTER INSERT ON hidden_dms BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=new.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_hidden_dms_delete AFTER DELETE ON hidden_dms BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=old.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_scheduled_messages_insert AFTER INSERT ON scheduled_messages BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=new.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_scheduled_messages_update AFTER UPDATE OF generation, state ON scheduled_messages BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=new.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_scheduled_messages_delete AFTER DELETE ON scheduled_messages BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=old.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_activity_insert AFTER INSERT ON activity BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=new.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_activity_update AFTER UPDATE OF read_at ON activity BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=new.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_activity_delete AFTER DELETE ON activity BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=old.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

CREATE TRIGGER live_sessions_delete AFTER DELETE ON sessions BEGIN
    INSERT INTO live_user_versions SELECT id,1 FROM users WHERE id=old.user_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;
