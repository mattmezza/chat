ALTER TABLE channels ADD COLUMN auto_join INTEGER NOT NULL DEFAULT 0 CHECK(auto_join IN (0,1,2));
CREATE INDEX workspace_default_channels ON channels(workspace_id) WHERE auto_join<>0;

UPDATE channels SET auto_join=CASE name WHEN 'general' THEN 1 ELSE 2 END
WHERE kind='public' AND name IN ('general','random');
INSERT INTO channels(workspace_id,name,topic,kind,auto_join)
SELECT id,'random','Off-topic conversations and everything in between.','public',2 FROM workspaces w
WHERE NOT EXISTS(SELECT 1 FROM channels WHERE workspace_id=w.id AND name='random' AND kind<>'dm');
INSERT OR IGNORE INTO channel_members(channel_id,user_id)
SELECT c.id,m.user_id FROM channels c JOIN members m ON m.workspace_id=c.workspace_id
WHERE c.auto_join<>0 AND c.archived IS NULL AND m.role<>'guest';

CREATE TRIGGER join_defaults_on_member AFTER INSERT ON members WHEN new.role<>'guest' BEGIN
  INSERT OR IGNORE INTO channel_members(channel_id,user_id)
  SELECT id,new.user_id FROM channels
  WHERE workspace_id=new.workspace_id AND kind='public' AND auto_join<>0 AND archived IS NULL;
END;
CREATE TRIGGER join_defaults_on_promotion AFTER UPDATE OF role ON members
WHEN old.role='guest' AND new.role<>'guest' BEGIN
  INSERT OR IGNORE INTO channel_members(channel_id,user_id)
  SELECT id,new.user_id FROM channels
  WHERE workspace_id=new.workspace_id AND kind='public' AND auto_join<>0 AND archived IS NULL;
END;
CREATE TRIGGER join_members_on_default_channel AFTER INSERT ON channels
WHEN new.auto_join<>0 AND new.kind='public' AND new.archived IS NULL BEGIN
  INSERT OR IGNORE INTO channel_members(channel_id,user_id,manager)
  SELECT new.id,user_id,user_id IS new.created_by FROM members
  WHERE workspace_id=new.workspace_id AND role<>'guest';
END;

CREATE TABLE group_channels (
  group_id INTEGER NOT NULL REFERENCES user_groups ON DELETE CASCADE,
  channel_id INTEGER NOT NULL REFERENCES channels ON DELETE CASCADE,
  PRIMARY KEY(group_id,channel_id)
);
CREATE TRIGGER join_group_channels AFTER INSERT ON group_members BEGIN
  INSERT OR IGNORE INTO channel_members(channel_id,user_id)
  SELECT c.id,new.user_id FROM group_channels gc JOIN channels c ON c.id=gc.channel_id
  JOIN user_groups g ON g.id=gc.group_id AND g.workspace_id=c.workspace_id
  JOIN members m ON m.workspace_id=g.workspace_id AND m.user_id=new.user_id
  WHERE gc.group_id=new.group_id AND c.archived IS NULL AND c.kind<>'dm';
END;
