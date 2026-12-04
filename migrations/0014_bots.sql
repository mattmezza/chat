CREATE TABLE bots (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
    user_id INTEGER NOT NULL UNIQUE REFERENCES users ON DELETE CASCADE,
    token_hash TEXT NOT NULL UNIQUE,
    enabled INTEGER NOT NULL DEFAULT 1 CHECK(enabled IN(0,1)),
    created INTEGER NOT NULL DEFAULT (unixepoch())
);
CREATE INDEX bots_workspace ON bots(workspace_id,id);
CREATE TABLE bot_channels (
    bot_id INTEGER NOT NULL REFERENCES bots ON DELETE CASCADE,
    channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
    PRIMARY KEY(bot_id,channel_id)
);
CREATE INDEX bot_channels_channel ON bot_channels(channel_id);
