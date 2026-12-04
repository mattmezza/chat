CREATE TABLE thread_followers (
    message_id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE,
    user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
    enabled INTEGER NOT NULL CHECK(enabled IN (0,1)),
    PRIMARY KEY(message_id,user_id)
);
CREATE INDEX thread_follows_by_user ON thread_followers(user_id,message_id) WHERE enabled=1;

CREATE TABLE activity (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
    message_id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE,
    reason INTEGER NOT NULL CHECK(reason BETWEEN 1 AND 6),
    created INTEGER NOT NULL DEFAULT (unixepoch()),
    read_at INTEGER,
    UNIQUE(user_id,message_id)
);
CREATE INDEX activity_unread ON activity(user_id,id DESC) WHERE read_at IS NULL;
CREATE INDEX activity_message ON activity(message_id);
CREATE INDEX activity_feed ON activity(user_id,id DESC);

CREATE TABLE digest_due (
    user_id INTEGER PRIMARY KEY REFERENCES users ON DELETE CASCADE,
    due INTEGER NOT NULL,
    failures INTEGER NOT NULL DEFAULT 0
);
CREATE INDEX digest_due_order ON digest_due(due,user_id);
CREATE TRIGGER activity_enqueue_digest AFTER INSERT ON activity BEGIN
    INSERT OR IGNORE INTO digest_due(user_id,due) VALUES(new.user_id,unixepoch());
END;

CREATE TABLE push_subscriptions (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
    endpoint TEXT NOT NULL UNIQUE,
    p256dh TEXT NOT NULL,
    auth TEXT NOT NULL,
    last_activity INTEGER NOT NULL DEFAULT 0,
    next_attempt INTEGER NOT NULL DEFAULT 0,
    failures INTEGER NOT NULL DEFAULT 0
);
CREATE INDEX push_users ON push_subscriptions(user_id);
CREATE INDEX preferences_all_users ON user_preferences(notify,user_id) WHERE notify='all';
