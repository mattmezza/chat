ALTER TABLE user_preferences RENAME COLUMN accent TO previous_accent;
ALTER TABLE user_preferences ADD COLUMN accent TEXT NOT NULL DEFAULT 'workspace'
    CHECK(accent IN ('workspace','violet','ocean','rose','forest','plum','teal','amber','slate'));
UPDATE user_preferences SET accent=previous_accent;
ALTER TABLE user_preferences DROP COLUMN previous_accent;

ALTER TABLE user_preferences ADD COLUMN gradient INTEGER NOT NULL DEFAULT 0 CHECK(gradient IN (0,1));

CREATE INDEX channel_directory_workspace ON channels(workspace_id,id) WHERE kind<>'dm' AND archived IS NULL;
