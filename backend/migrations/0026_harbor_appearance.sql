ALTER TABLE user_preferences RENAME COLUMN accent TO previous_accent;
ALTER TABLE user_preferences ADD COLUMN accent TEXT NOT NULL DEFAULT 'workspace'
    CHECK(accent IN ('workspace','harbor','violet','ocean','rose','forest','plum','teal','amber','slate'));
UPDATE user_preferences SET accent=previous_accent;
ALTER TABLE user_preferences DROP COLUMN previous_accent;

UPDATE workspaces SET color='harbor'
WHERE color='violet' AND NOT EXISTS (
    SELECT 1 FROM audit WHERE audit.workspace_id=workspaces.id AND action='workspace.appearance'
);
