CREATE TABLE users(
  id INTEGER PRIMARY KEY, email TEXT NOT NULL UNIQUE COLLATE NOCASE, name TEXT NOT NULL,
  initials TEXT NOT NULL, color TEXT NOT NULL DEFAULT 'violet', password TEXT,
  issuer TEXT, subject TEXT, created INTEGER NOT NULL DEFAULT (unixepoch()),
  UNIQUE(issuer,subject)
);
CREATE TABLE sessions(
  token TEXT PRIMARY KEY, user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
  csrf TEXT NOT NULL, expires INTEGER NOT NULL
);
CREATE TABLE organizations(id INTEGER PRIMARY KEY, name TEXT NOT NULL);
CREATE TABLE workspaces(
  id INTEGER PRIMARY KEY, org_id INTEGER NOT NULL REFERENCES organizations,
  name TEXT NOT NULL, slug TEXT NOT NULL UNIQUE, retention INTEGER NOT NULL DEFAULT 0,
  color TEXT NOT NULL DEFAULT 'violet', created INTEGER NOT NULL DEFAULT (unixepoch())
);
CREATE TABLE members(
  workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
  user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
  role TEXT NOT NULL CHECK(role IN ('owner','admin','member','guest')),
  seen INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(workspace_id,user_id)
);
CREATE TABLE channels(
  id INTEGER PRIMARY KEY, workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
  name TEXT NOT NULL, topic TEXT NOT NULL DEFAULT '', kind TEXT NOT NULL
    CHECK(kind IN ('public','private','dm')), created_by INTEGER REFERENCES users,
  created INTEGER NOT NULL DEFAULT (unixepoch()), UNIQUE(workspace_id,kind,name)
);
CREATE TABLE channel_members(
  channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
  user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
  manager INTEGER NOT NULL DEFAULT 0 CHECK(manager IN (0,1)),
  PRIMARY KEY(channel_id,user_id)
);
CREATE TABLE channel_reads(
  channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
  user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
  last_id INTEGER NOT NULL, PRIMARY KEY(channel_id,user_id)
);
CREATE TABLE sections(
  id INTEGER PRIMARY KEY, workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
  user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE, name TEXT NOT NULL,
  UNIQUE(workspace_id,user_id,name)
);
CREATE TABLE section_channels(
  section_id INTEGER NOT NULL REFERENCES sections ON DELETE CASCADE,
  channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
  PRIMARY KEY(section_id,channel_id)
);
CREATE TABLE messages(
  id INTEGER PRIMARY KEY AUTOINCREMENT, channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
  user_id INTEGER REFERENCES users ON DELETE SET NULL, original_author TEXT,
  body TEXT NOT NULL DEFAULT '', quote_id INTEGER REFERENCES messages ON DELETE SET NULL,
  thread_id INTEGER REFERENCES messages ON DELETE SET NULL, nonce TEXT,
  slack_ts TEXT, created INTEGER NOT NULL DEFAULT (unixepoch()),
  edited INTEGER, UNIQUE(channel_id,slack_ts), UNIQUE(channel_id,user_id,nonce)
);
CREATE INDEX messages_channel_order ON messages(channel_id,id DESC);
CREATE INDEX messages_channel_time ON messages(channel_id,created);
CREATE INDEX messages_thread ON messages(thread_id,id);
CREATE INDEX messages_quote ON messages(quote_id);
CREATE TABLE reactions(
  message_id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE,
  user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
  emoji TEXT NOT NULL, PRIMARY KEY(message_id,user_id,emoji)
);
CREATE TABLE saved(
  message_id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE,
  user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
  PRIMARY KEY(message_id,user_id)
);
CREATE TABLE files(
  id INTEGER PRIMARY KEY AUTOINCREMENT, message_id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE,
  user_id INTEGER REFERENCES users ON DELETE SET NULL, name TEXT NOT NULL, mime TEXT NOT NULL,
  size INTEGER NOT NULL, data BLOB NOT NULL
);
CREATE INDEX files_message ON files(message_id);
CREATE TABLE invitations(
  token TEXT PRIMARY KEY, workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
  email TEXT NOT NULL COLLATE NOCASE, role TEXT NOT NULL CHECK(role IN ('admin','member','guest')),
  channel_id INTEGER REFERENCES channels ON DELETE SET NULL,
  expires INTEGER NOT NULL, accepted INTEGER
);
CREATE TABLE user_groups(
  id INTEGER PRIMARY KEY, workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
  name TEXT NOT NULL, UNIQUE(workspace_id,name)
);
CREATE TABLE group_members(
  group_id INTEGER NOT NULL REFERENCES user_groups ON DELETE CASCADE,
  user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
  PRIMARY KEY(group_id,user_id)
);
CREATE TABLE audit(
  id INTEGER PRIMARY KEY, workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
  actor INTEGER REFERENCES users ON DELETE SET NULL, action TEXT NOT NULL,
  detail TEXT NOT NULL DEFAULT '', created INTEGER NOT NULL DEFAULT (unixepoch())
);
CREATE INDEX audit_workspace ON audit(workspace_id,id DESC);
CREATE TABLE rooms(
  id TEXT PRIMARY KEY, channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
  host INTEGER NOT NULL REFERENCES users, mode TEXT NOT NULL CHECK(mode IN ('voice','video')),
  created INTEGER NOT NULL DEFAULT (unixepoch()), ended INTEGER
);
CREATE UNIQUE INDEX room_active_channel ON rooms(channel_id) WHERE ended IS NULL;
CREATE TABLE participants(
  room_id TEXT NOT NULL REFERENCES rooms ON DELETE CASCADE, peer TEXT NOT NULL,
  user_id INTEGER NOT NULL REFERENCES users, joined INTEGER NOT NULL DEFAULT (unixepoch()),
  heartbeat INTEGER NOT NULL DEFAULT (unixepoch()), left_at INTEGER, PRIMARY KEY(room_id,peer)
);
CREATE TABLE signals(
  id INTEGER PRIMARY KEY AUTOINCREMENT, room_id TEXT NOT NULL REFERENCES rooms ON DELETE CASCADE,
  sender TEXT NOT NULL, target TEXT NOT NULL, kind TEXT NOT NULL, payload TEXT NOT NULL,
  created INTEGER NOT NULL DEFAULT (unixepoch())
);
CREATE INDEX signal_delivery ON signals(room_id,target,id);
CREATE TABLE integrations(
  id INTEGER PRIMARY KEY, workspace_id INTEGER NOT NULL REFERENCES workspaces ON DELETE CASCADE,
  channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
  created_by INTEGER NOT NULL REFERENCES users, name TEXT NOT NULL,
  kind TEXT NOT NULL CHECK(kind IN ('inbound','outbound')), token TEXT NOT NULL UNIQUE,
  endpoint TEXT NOT NULL DEFAULT '', enabled INTEGER NOT NULL DEFAULT 1,
  created INTEGER NOT NULL DEFAULT (unixepoch())
);
CREATE TABLE deliveries(
  id INTEGER PRIMARY KEY, integration_id INTEGER NOT NULL REFERENCES integrations ON DELETE CASCADE,
  message_id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE, payload TEXT NOT NULL,
  tries INTEGER NOT NULL DEFAULT 0, next INTEGER NOT NULL DEFAULT (unixepoch()),
  status TEXT NOT NULL DEFAULT 'pending', UNIQUE(integration_id,message_id)
);
CREATE INDEX deliveries_due ON deliveries(status,next);
