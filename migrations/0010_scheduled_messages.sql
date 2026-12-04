CREATE TABLE bare_jobs (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    kind TEXT NOT NULL,
    payload TEXT NOT NULL,
    locale TEXT NOT NULL,
    available_at INTEGER NOT NULL,
    max_attempts INTEGER NOT NULL CHECK (max_attempts BETWEEN 1 AND 30),
    attempts INTEGER NOT NULL DEFAULT 0,
    lease_until INTEGER NOT NULL DEFAULT 0,
    state TEXT NOT NULL DEFAULT 'pending' CHECK (state IN ('pending', 'running', 'done', 'failed'))
) STRICT;

CREATE INDEX jobs_pending ON bare_jobs(available_at, id) WHERE state = 'pending';
CREATE INDEX jobs_running ON bare_jobs(lease_until, id) WHERE state = 'running';
CREATE TABLE bare_schedules (
    name TEXT PRIMARY KEY NOT NULL,
    interval_seconds INTEGER NOT NULL CHECK (interval_seconds BETWEEN 1 AND 31622400),
    offset_seconds INTEGER NOT NULL CHECK (offset_seconds >= 0 AND offset_seconds < interval_seconds),
    next_at INTEGER NOT NULL CHECK (next_at >= 0),
    last_scheduled_at INTEGER,
    missed_runs INTEGER NOT NULL DEFAULT 0 CHECK (missed_runs >= 0)
) STRICT;
ALTER TABLE bare_jobs ADD COLUMN schedule_name TEXT REFERENCES bare_schedules(name);
ALTER TABLE bare_schedules ADD COLUMN overlap_skips INTEGER NOT NULL DEFAULT 0 CHECK (overlap_skips >= 0);
CREATE UNIQUE INDEX bare_jobs_one_active_occurrence ON bare_jobs(schedule_name)
    WHERE schedule_name IS NOT NULL AND state IN ('pending','running');

ALTER TABLE channels ADD COLUMN archived INTEGER;
CREATE TABLE hidden_dms (
    channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
    user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
    last_message INTEGER NOT NULL,
    PRIMARY KEY(channel_id,user_id)
);
CREATE TABLE scheduled_messages (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
    user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
    body TEXT NOT NULL,
    thread_id INTEGER,
    quote_id INTEGER,
    due INTEGER NOT NULL,
    nonce TEXT NOT NULL,
    state TEXT NOT NULL DEFAULT 'pending' CHECK(state IN ('pending','sent','failed')),
    UNIQUE(user_id,nonce)
);
CREATE INDEX scheduled_by_author ON scheduled_messages(user_id,state,due,id);
CREATE INDEX scheduled_by_channel ON scheduled_messages(channel_id);
