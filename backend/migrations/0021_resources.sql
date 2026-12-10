ALTER TABLE user_preferences ADD COLUMN corner_radius TEXT NOT NULL DEFAULT 'medium'
  CHECK(corner_radius IN ('square','small','medium','large','full'));
ALTER TABLE user_preferences ADD COLUMN link_previews INTEGER NOT NULL DEFAULT 1 CHECK(link_previews IN (0,1));

CREATE TABLE link_cards (
  id INTEGER PRIMARY KEY, url TEXT NOT NULL UNIQUE, host TEXT NOT NULL,
  title TEXT NOT NULL DEFAULT '', description TEXT NOT NULL DEFAULT '',
  icon BLOB, icon_type TEXT NOT NULL DEFAULT '',
  due INTEGER DEFAULT (unixepoch()), updated INTEGER NOT NULL DEFAULT 0
);
CREATE INDEX link_cards_due ON link_cards(due) WHERE due IS NOT NULL;
CREATE TABLE message_links (
  message_id INTEGER REFERENCES messages ON DELETE CASCADE,
  link_id INTEGER REFERENCES link_cards ON DELETE CASCADE,
  PRIMARY KEY(message_id,link_id)
);
CREATE INDEX message_links_cache ON message_links(link_id,message_id);

CREATE TABLE channel_bookmarks (
  id INTEGER PRIMARY KEY, channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
  parent_id INTEGER REFERENCES channel_bookmarks ON DELETE CASCADE,
  kind TEXT NOT NULL CHECK(kind IN ('link','folder')),
  title TEXT NOT NULL DEFAULT '', link_id INTEGER REFERENCES link_cards ON DELETE RESTRICT,
  position INTEGER NOT NULL, CHECK((kind='link' AND link_id IS NOT NULL) OR (kind='folder' AND link_id IS NULL))
);
CREATE INDEX bookmarks_position ON channel_bookmarks(channel_id,parent_id,position,id);
CREATE INDEX bookmarks_link ON channel_bookmarks(link_id,channel_id);

CREATE TABLE link_gc (
  link_id INTEGER PRIMARY KEY REFERENCES link_cards ON DELETE CASCADE
);
CREATE TRIGGER dropped_message_link AFTER DELETE ON message_links BEGIN
  INSERT OR IGNORE INTO link_gc VALUES(old.link_id);
END;
CREATE TRIGGER dropped_bookmark_link AFTER DELETE ON channel_bookmarks WHEN old.link_id IS NOT NULL BEGIN
  INSERT OR IGNORE INTO link_gc VALUES(old.link_id);
END;
CREATE TRIGGER changed_bookmark_link AFTER UPDATE OF link_id ON channel_bookmarks
WHEN old.link_id IS NOT NULL AND old.link_id IS NOT new.link_id BEGIN
  INSERT OR IGNORE INTO link_gc VALUES(old.link_id);
END;

CREATE TABLE pinned_messages (
  channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
  message_id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE,
  user_id INTEGER REFERENCES users ON DELETE SET NULL, created INTEGER NOT NULL DEFAULT (unixepoch()),
  PRIMARY KEY(channel_id,message_id)
);
CREATE INDEX pinned_message_id ON pinned_messages(message_id);
CREATE TRIGGER channel_pinned AFTER INSERT ON pinned_messages BEGIN
  UPDATE channels SET revision=revision+1 WHERE id=new.channel_id;
END;
CREATE TRIGGER channel_unpinned AFTER DELETE ON pinned_messages BEGIN
  UPDATE channels SET revision=revision+1 WHERE id=old.channel_id;
END;
