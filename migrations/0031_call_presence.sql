ALTER TABLE user_preferences ADD COLUMN call_status TEXT NOT NULL DEFAULT 'In a call';
ALTER TABLE user_preferences ADD COLUMN call_emoji TEXT NOT NULL DEFAULT '📞';

CREATE INDEX participants_active_user ON participants(user_id,room_id) WHERE left_at IS NULL;

CREATE VIEW active_call_status AS
SELECT DISTINCT c.workspace_id,p.user_id,coalesce(u.call_status,'In a call') status_text,
       coalesce(u.call_emoji,'📞') status_emoji
FROM participants p JOIN rooms r ON r.id=p.room_id
JOIN channels c ON c.id=r.channel_id
JOIN channel_members cm ON cm.channel_id=c.id AND cm.user_id=p.user_id
LEFT JOIN user_preferences u ON u.workspace_id=c.workspace_id AND u.user_id=p.user_id
WHERE p.left_at IS NULL AND r.ended IS NULL AND r.ready=1 AND c.archived IS NULL;

CREATE TRIGGER call_presence_joined AFTER INSERT ON participants WHEN new.left_at IS NULL BEGIN
    INSERT INTO workspace_profile_versions SELECT c.workspace_id,1 FROM rooms r JOIN channels c ON c.id=r.channel_id WHERE r.id=new.room_id
    ON CONFLICT(workspace_id) DO UPDATE SET version=version+1;
    INSERT INTO live_workspace_versions SELECT c.workspace_id,1 FROM rooms r JOIN channels c ON c.id=r.channel_id WHERE r.id=new.room_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;
CREATE TRIGGER call_presence_changed AFTER UPDATE OF left_at ON participants WHEN old.left_at IS NOT new.left_at BEGIN
    INSERT INTO workspace_profile_versions SELECT c.workspace_id,1 FROM rooms r JOIN channels c ON c.id=r.channel_id WHERE r.id=new.room_id
    ON CONFLICT(workspace_id) DO UPDATE SET version=version+1;
    INSERT INTO live_workspace_versions SELECT c.workspace_id,1 FROM rooms r JOIN channels c ON c.id=r.channel_id WHERE r.id=new.room_id
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;

DROP VIEW workspace_people;
CREATE VIEW workspace_people AS
SELECT m.workspace_id,m.role,m.seen,m.user_id id,u.email,u.color,u.profile_key,u.timezone,
       coalesce(p.first_name,u.first_name) first_name,coalesce(p.last_name,u.last_name) last_name,
       coalesce(p.name,u.name) name,coalesce(p.display_name,u.display_name) display_name,
       coalesce(p.initials,u.initials) initials,coalesce(p.job_title,u.job_title) job_title,
       coalesce(p.pronouns,u.pronouns) pronouns,coalesce(p.location,u.location) location,coalesce(p.bio,u.bio) bio,
       coalesce((SELECT a.status_text FROM active_call_status a WHERE a.workspace_id=m.workspace_id AND a.user_id=m.user_id),
                p.status_text,u.status_text) status_text,
       coalesce((SELECT a.status_emoji FROM active_call_status a WHERE a.workspace_id=m.workspace_id AND a.user_id=m.user_id),
                p.status_emoji,u.status_emoji) status_emoji,
       CASE WHEN EXISTS(SELECT 1 FROM active_call_status a WHERE a.workspace_id=m.workspace_id AND a.user_id=m.user_id)
            THEN NULL WHEN p.status_text IS NULL THEN u.status_until ELSE p.status_until END status_until,
       coalesce(p.status_snooze,u.status_snooze) status_snooze,coalesce(p.presence,u.presence) presence,
       coalesce(p.avatar_key,u.avatar_key) avatar_key,coalesce(p.avatar_mime,u.avatar_mime) avatar_mime,
       coalesce(p.avatar_bytes,u.avatar_bytes) avatar_bytes,coalesce(p.avatar_storage,u.avatar_storage) avatar_storage,
       coalesce(p.avatar_version,u.avatar_version) avatar_version
FROM members m JOIN users u ON u.id=m.user_id
LEFT JOIN workspace_profiles p ON p.workspace_id=m.workspace_id AND p.user_id=m.user_id;

