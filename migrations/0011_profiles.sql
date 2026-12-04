ALTER TABLE users ADD COLUMN first_name TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN last_name TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN display_name TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN job_title TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN status_text TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN status_emoji TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN status_until INTEGER;
ALTER TABLE users ADD COLUMN presence TEXT NOT NULL DEFAULT 'automatic'
    CHECK(presence IN ('automatic','online','away','busy','offline'));
ALTER TABLE users ADD COLUMN timezone TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN timezone_manual INTEGER NOT NULL DEFAULT 0;
ALTER TABLE users ADD COLUMN avatar_key TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN avatar_storage INTEGER NOT NULL DEFAULT 0;
ALTER TABLE users ADD COLUMN avatar_mime TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN avatar_bytes INTEGER NOT NULL DEFAULT 0;
ALTER TABLE users ADD COLUMN avatar_version INTEGER NOT NULL DEFAULT 0;

UPDATE users SET first_name=CASE WHEN instr(name,' ')=0 THEN name ELSE substr(name,1,instr(name,' ')-1) END,
    last_name=CASE WHEN instr(name,' ')=0 THEN '' ELSE substr(name,instr(name,' ')+1) END;
CREATE INDEX user_full_name ON users(name COLLATE NOCASE);
CREATE INDEX user_display_name ON users(display_name COLLATE NOCASE) WHERE display_name<>'';
CREATE INDEX user_status_expiry ON users(status_until) WHERE status_until IS NOT NULL;

CREATE TABLE user_preferences (
    user_id INTEGER PRIMARY KEY REFERENCES users ON DELETE CASCADE,
    theme TEXT NOT NULL DEFAULT 'device',
    font TEXT NOT NULL DEFAULT 'default',
    show_display INTEGER NOT NULL DEFAULT 0,
    format_toolbar INTEGER NOT NULL DEFAULT 1,
    compact INTEGER NOT NULL DEFAULT 0,
    previews INTEGER NOT NULL DEFAULT 1,
    unread_only INTEGER NOT NULL DEFAULT 0,
    rail_labels INTEGER NOT NULL DEFAULT 1,
    clock TEXT NOT NULL DEFAULT 'locale',
    reduced_motion INTEGER NOT NULL DEFAULT 0,
    high_contrast INTEGER NOT NULL DEFAULT 0,
    mark_read INTEGER NOT NULL DEFAULT 1,
    call_mode TEXT NOT NULL DEFAULT 'video',
    send_enter INTEGER NOT NULL DEFAULT 1,
    timezone_warning INTEGER NOT NULL DEFAULT 1,
    notify TEXT NOT NULL DEFAULT 'mentions',
    push INTEGER NOT NULL DEFAULT 1,
    email_digest INTEGER NOT NULL DEFAULT 1,
    digest_time TEXT NOT NULL DEFAULT '09:00',
    digest_day TEXT NOT NULL DEFAULT '',
    paused_until INTEGER NOT NULL DEFAULT 0,
    show_preview INTEGER NOT NULL DEFAULT 0
);
CREATE INDEX member_presence ON members(user_id,workspace_id,seen);
CREATE TRIGGER avatar_replaced AFTER UPDATE OF avatar_key ON users
WHEN old.avatar_key<>'' AND old.avatar_key<>new.avatar_key BEGIN
    INSERT OR IGNORE INTO blob_gc(object_key,storage,ready) VALUES(old.avatar_key,old.avatar_storage,unixepoch()+120);
END;
CREATE TRIGGER avatar_deleted AFTER DELETE ON users WHEN old.avatar_key<>'' BEGIN
    INSERT OR IGNORE INTO blob_gc(object_key,storage,ready) VALUES(old.avatar_key,old.avatar_storage,unixepoch()+120);
END;
