ALTER TABLE workspaces ADD COLUMN url_key TEXT NOT NULL DEFAULT '';
UPDATE workspaces SET url_key=lower(hex(randomblob(5)));
CREATE UNIQUE INDEX workspace_url_key ON workspaces(url_key) WHERE url_key<>'';
CREATE TRIGGER workspace_url_key_insert AFTER INSERT ON workspaces WHEN new.url_key='' BEGIN
  UPDATE workspaces SET url_key=lower(hex(randomblob(5))) WHERE id=new.id;
END;

ALTER TABLE users ADD COLUMN profile_key TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN pronouns TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN location TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN bio TEXT NOT NULL DEFAULT '';
ALTER TABLE users ADD COLUMN status_snooze INTEGER NOT NULL DEFAULT 0 CHECK(status_snooze IN (0,1));
CREATE UNIQUE INDEX user_profile_key ON users(profile_key) WHERE profile_key<>'';
UPDATE users SET profile_key='person_'||lower(hex(randomblob(6)));
WITH names AS (
  SELECT id,lower(replace(trim(coalesce(nullif(display_name,''),name)),' ','-')) key FROM users
)
UPDATE OR IGNORE users SET profile_key=(SELECT key FROM names WHERE id=users.id)
WHERE id IN (SELECT id FROM names WHERE key GLOB '[a-z]*' AND key NOT GLOB '*[^a-z0-9-]*');
CREATE TRIGGER user_profile_key_insert AFTER INSERT ON users WHEN new.profile_key='' BEGIN
  UPDATE users SET profile_key='person_'||lower(hex(randomblob(6))) WHERE id=new.id;
  UPDATE OR IGNORE users SET profile_key=lower(replace(trim(name),' ','-')) WHERE id=new.id
    AND lower(trim(name)) GLOB '[a-z]*' AND lower(replace(trim(name),' ','-')) NOT GLOB '*[^a-z0-9-]*';
END;

ALTER TABLE sections ADD COLUMN sort TEXT NOT NULL DEFAULT 'default' CHECK(sort IN ('default','alphabetical','recent','oldest'));
ALTER TABLE sections ADD COLUMN unread_first INTEGER NOT NULL DEFAULT 0 CHECK(unread_first IN (0,1));
CREATE TABLE sidebar_orders (
  workspace_id INTEGER NOT NULL,
  user_id INTEGER NOT NULL,
  section TEXT NOT NULL CHECK(section IN ('channels','direct')),
  sort TEXT NOT NULL CHECK(sort IN ('default','alphabetical','recent','oldest')),
  unread_first INTEGER NOT NULL CHECK(unread_first IN (0,1)),
  PRIMARY KEY(workspace_id,user_id,section),
  FOREIGN KEY(workspace_id,user_id) REFERENCES members ON DELETE CASCADE
);
