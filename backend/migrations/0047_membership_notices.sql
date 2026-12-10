-- Live membership changes supply the actor. Imports and initial channel setup leave it null.
ALTER TABLE channel_members ADD COLUMN joined_by INTEGER REFERENCES users ON DELETE SET NULL;

CREATE TRIGGER channel_membership_notice AFTER INSERT ON channel_members
WHEN new.joined_by IS NOT NULL BEGIN
  INSERT INTO messages(channel_id,user_id,body,source_body,system_event)
  SELECT c.id,new.joined_by,
    (CASE WHEN new.joined_by=new.user_id THEN 'Joined '
          ELSE 'Added '||coalesce(p.name,u.name)||' to ' END)||
    (CASE WHEN c.kind='dm' THEN 'the conversation.' ELSE '#'||c.name||'.' END),
    '',CASE WHEN new.joined_by=new.user_id THEN 'member_joined' ELSE 'member_added' END
  FROM channels c JOIN users u ON u.id=new.user_id
  LEFT JOIN workspace_profiles p ON p.workspace_id=c.workspace_id AND p.user_id=u.id
  WHERE c.id=new.channel_id;
END;

DROP TRIGGER join_defaults_on_member;
CREATE TRIGGER join_defaults_on_member AFTER INSERT ON members WHEN new.role<>'guest' BEGIN
  INSERT OR IGNORE INTO channel_members(channel_id,user_id,joined_by)
  SELECT id,new.user_id,new.user_id FROM channels
  WHERE workspace_id=new.workspace_id AND kind='public' AND auto_join<>0 AND archived IS NULL;
END;

DROP TRIGGER join_defaults_on_promotion;
CREATE TRIGGER join_defaults_on_promotion AFTER UPDATE OF role ON members
WHEN old.role='guest' AND new.role<>'guest' BEGIN
  INSERT OR IGNORE INTO channel_members(channel_id,user_id,joined_by)
  SELECT id,new.user_id,new.user_id FROM channels
  WHERE workspace_id=new.workspace_id AND kind='public' AND auto_join<>0 AND archived IS NULL;
END;

DROP TRIGGER join_group_channels;
CREATE TRIGGER join_group_channels AFTER INSERT ON group_members BEGIN
  INSERT OR IGNORE INTO channel_members(channel_id,user_id,joined_by)
  SELECT c.id,new.user_id,new.user_id FROM group_channels gc JOIN channels c ON c.id=gc.channel_id
  JOIN user_groups g ON g.id=gc.group_id AND g.workspace_id=c.workspace_id
  JOIN members m ON m.workspace_id=g.workspace_id AND m.user_id=new.user_id
  WHERE gc.group_id=new.group_id AND c.archived IS NULL AND c.kind<>'dm';
END;
