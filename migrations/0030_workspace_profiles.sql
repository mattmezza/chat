CREATE TABLE workspace_profiles (
    workspace_id INTEGER NOT NULL,
    user_id INTEGER NOT NULL,
    first_name TEXT, last_name TEXT, name TEXT, display_name TEXT, initials TEXT,
    job_title TEXT, pronouns TEXT, location TEXT, bio TEXT,
    status_text TEXT, status_emoji TEXT, status_until INTEGER, status_snooze INTEGER,
    presence TEXT,
    avatar_key TEXT, avatar_storage INTEGER, avatar_mime TEXT, avatar_bytes INTEGER, avatar_version INTEGER,
    PRIMARY KEY (workspace_id,user_id),
    FOREIGN KEY (workspace_id,user_id) REFERENCES members ON DELETE CASCADE
);
CREATE INDEX workspace_profile_status_expiry ON workspace_profiles(status_until) WHERE status_until IS NOT NULL;
CREATE INDEX workspace_profile_name ON workspace_profiles(workspace_id,name COLLATE NOCASE) WHERE name IS NOT NULL;
CREATE INDEX workspace_profile_display ON workspace_profiles(workspace_id,display_name COLLATE NOCASE) WHERE display_name IS NOT NULL;
CREATE TABLE workspace_profile_versions (
    workspace_id INTEGER PRIMARY KEY REFERENCES workspaces ON DELETE CASCADE,
    version INTEGER NOT NULL
);

CREATE VIEW workspace_people AS
SELECT m.workspace_id,m.role,m.seen,m.user_id id,u.email,u.color,u.profile_key,u.timezone,
       coalesce(p.first_name,u.first_name) first_name,coalesce(p.last_name,u.last_name) last_name,
       coalesce(p.name,u.name) name,coalesce(p.display_name,u.display_name) display_name,
       coalesce(p.initials,u.initials) initials,coalesce(p.job_title,u.job_title) job_title,
       coalesce(p.pronouns,u.pronouns) pronouns,coalesce(p.location,u.location) location,coalesce(p.bio,u.bio) bio,
       coalesce(p.status_text,u.status_text) status_text,coalesce(p.status_emoji,u.status_emoji) status_emoji,
       CASE WHEN p.status_text IS NULL THEN u.status_until ELSE p.status_until END status_until,
       coalesce(p.status_snooze,u.status_snooze) status_snooze,coalesce(p.presence,u.presence) presence,
       coalesce(p.avatar_key,u.avatar_key) avatar_key,coalesce(p.avatar_mime,u.avatar_mime) avatar_mime,
       coalesce(p.avatar_bytes,u.avatar_bytes) avatar_bytes,coalesce(p.avatar_storage,u.avatar_storage) avatar_storage,
       coalesce(p.avatar_version,u.avatar_version) avatar_version
FROM members m JOIN users u ON u.id=m.user_id
LEFT JOIN workspace_profiles p ON p.workspace_id=m.workspace_id AND p.user_id=m.user_id;

CREATE TRIGGER live_workspace_profile_insert AFTER INSERT ON workspace_profiles BEGIN
    INSERT INTO workspace_profile_versions VALUES(new.workspace_id,1)
    ON CONFLICT(workspace_id) DO UPDATE SET version=version+1;
    INSERT INTO live_workspace_versions VALUES(new.workspace_id,1)
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;
CREATE TRIGGER live_workspace_profile_update AFTER UPDATE ON workspace_profiles BEGIN
    INSERT INTO workspace_profile_versions VALUES(new.workspace_id,1)
    ON CONFLICT(workspace_id) DO UPDATE SET version=version+1;
    INSERT INTO live_workspace_versions VALUES(new.workspace_id,1)
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;
CREATE TRIGGER workspace_avatar_replaced AFTER UPDATE OF avatar_key ON workspace_profiles
WHEN old.avatar_key<>'' AND old.avatar_key IS NOT new.avatar_key BEGIN
    INSERT OR IGNORE INTO blob_gc(object_key,storage,ready) VALUES(old.avatar_key,old.avatar_storage,unixepoch()+120);
END;
CREATE TRIGGER workspace_avatar_deleted AFTER DELETE ON workspace_profiles WHEN old.avatar_key<>'' BEGIN
    INSERT OR IGNORE INTO blob_gc(object_key,storage,ready) VALUES(old.avatar_key,old.avatar_storage,unixepoch()+120);
END;
