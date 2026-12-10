ALTER TABLE sections ADD COLUMN position INTEGER NOT NULL DEFAULT 0;
UPDATE sections SET position=id;
CREATE INDEX section_order ON sections(workspace_id,user_id,position,id);
