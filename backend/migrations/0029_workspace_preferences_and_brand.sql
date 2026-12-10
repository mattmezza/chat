ALTER TABLE user_preferences RENAME TO previous_preferences;
CREATE TABLE user_preferences (
    workspace_id INTEGER NOT NULL,
    user_id INTEGER NOT NULL,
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
    notify TEXT NOT NULL DEFAULT 'mentions' CHECK(notify IN ('mentions','all','nothing')),
    push INTEGER NOT NULL DEFAULT 1,
    email_digest INTEGER NOT NULL DEFAULT 1,
    digest_time TEXT NOT NULL DEFAULT '09:00',
    digest_day TEXT NOT NULL DEFAULT '',
    paused_until INTEGER NOT NULL DEFAULT 0,
    show_preview INTEGER NOT NULL DEFAULT 0,
    gradient INTEGER NOT NULL DEFAULT 0 CHECK(gradient IN (0,1)),
    message_size TEXT NOT NULL DEFAULT 'standard' CHECK(message_size IN ('small','standard','large','extra-large')),
    message_time TEXT NOT NULL DEFAULT 'clock' CHECK(message_time IN ('clock','relative')),
    quick_reactions INTEGER NOT NULL DEFAULT 1 CHECK(quick_reactions IN (0,1)),
    reaction_1 TEXT NOT NULL DEFAULT '👍',
    reaction_2 TEXT NOT NULL DEFAULT '✅',
    reaction_3 TEXT NOT NULL DEFAULT '👀',
    corner_radius TEXT NOT NULL DEFAULT 'medium' CHECK(corner_radius IN ('square','small','medium','large','full')),
    link_previews INTEGER NOT NULL DEFAULT 1 CHECK(link_previews IN (0,1)),
    accent TEXT NOT NULL DEFAULT 'workspace'
        CHECK(accent IN ('workspace','harbor','violet','ocean','rose','forest','plum','teal','amber','slate')),
    timezone TEXT NOT NULL DEFAULT '',
    digest_timezone TEXT NOT NULL DEFAULT '',
    PRIMARY KEY(workspace_id,user_id),
    FOREIGN KEY(workspace_id,user_id) REFERENCES members ON DELETE CASCADE
);
INSERT INTO user_preferences
SELECT m.workspace_id,p.user_id,p.theme,p.font,p.show_display,p.format_toolbar,p.compact,p.previews,
    p.unread_only,p.rail_labels,p.clock,p.reduced_motion,p.high_contrast,p.mark_read,p.call_mode,
    p.send_enter,p.timezone_warning,p.notify,p.push,p.email_digest,p.digest_time,p.digest_day,
    p.paused_until,p.show_preview,p.gradient,p.message_size,p.message_time,p.quick_reactions,
    p.reaction_1,p.reaction_2,p.reaction_3,p.corner_radius,p.link_previews,p.accent,
    CASE WHEN u.timezone_manual THEN u.timezone ELSE '' END,''
FROM previous_preferences p JOIN members m ON m.user_id=p.user_id JOIN users u ON u.id=p.user_id;
UPDATE users SET timezone_manual=0;
DROP TABLE previous_preferences;
CREATE INDEX preferences_all_users ON user_preferences(workspace_id,user_id) WHERE notify='all';

DROP TRIGGER activity_enqueue_digest;
ALTER TABLE digest_due RENAME TO previous_digest_due;
CREATE TABLE digest_due (
    workspace_id INTEGER NOT NULL,
    user_id INTEGER NOT NULL,
    due INTEGER NOT NULL,
    failures INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY(workspace_id,user_id),
    FOREIGN KEY(workspace_id,user_id) REFERENCES members ON DELETE CASCADE
);
INSERT INTO digest_due
SELECT DISTINCT c.workspace_id,a.user_id,coalesce(d.due,unixepoch()),coalesce(d.failures,0)
FROM activity a JOIN messages m ON m.id=a.message_id JOIN channels c ON c.id=m.channel_id
JOIN members u ON u.workspace_id=c.workspace_id AND u.user_id=a.user_id
LEFT JOIN previous_digest_due d ON d.user_id=a.user_id WHERE a.read_at IS NULL;
DROP TABLE previous_digest_due;
CREATE INDEX digest_due_order ON digest_due(due,workspace_id,user_id);
CREATE TRIGGER activity_enqueue_digest AFTER INSERT ON activity BEGIN
    INSERT OR IGNORE INTO digest_due(workspace_id,user_id,due)
    SELECT c.workspace_id,new.user_id,unixepoch()
    FROM messages m JOIN channels c ON c.id=m.channel_id
    JOIN members u ON u.workspace_id=c.workspace_id AND u.user_id=new.user_id
    WHERE m.id=new.message_id;
END;

ALTER TABLE workspaces ADD COLUMN icon_key TEXT NOT NULL DEFAULT '';
ALTER TABLE workspaces ADD COLUMN icon_storage INTEGER NOT NULL DEFAULT 0;
ALTER TABLE workspaces ADD COLUMN icon_mime TEXT NOT NULL DEFAULT '';
ALTER TABLE workspaces ADD COLUMN icon_bytes INTEGER NOT NULL DEFAULT 0;
ALTER TABLE workspaces ADD COLUMN icon_version INTEGER NOT NULL DEFAULT 0;
CREATE TRIGGER workspace_icon_replaced AFTER UPDATE OF icon_key ON workspaces
WHEN old.icon_key<>'' AND old.icon_key<>new.icon_key BEGIN
    INSERT OR IGNORE INTO blob_gc(object_key,storage,ready) VALUES(old.icon_key,old.icon_storage,unixepoch()+120);
END;
CREATE TRIGGER workspace_icon_deleted AFTER DELETE ON workspaces WHEN old.icon_key<>'' BEGIN
    INSERT OR IGNORE INTO blob_gc(object_key,storage,ready) VALUES(old.icon_key,old.icon_storage,unixepoch()+120);
END;
CREATE TRIGGER live_workspace_appearance AFTER UPDATE OF icon_version,color,name ON workspaces
WHEN new.icon_version<>old.icon_version OR new.color<>old.color OR new.name<>old.name BEGIN
    INSERT INTO live_workspace_versions VALUES(new.id,1)
    ON CONFLICT(id) DO UPDATE SET version=version+1;
END;
