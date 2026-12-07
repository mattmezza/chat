CREATE TABLE workspace_placement (
    singleton INTEGER PRIMARY KEY CHECK(singleton=1),
    workspace_id INTEGER NOT NULL REFERENCES workspaces(id) ON DELETE RESTRICT
) STRICT;

CREATE TRIGGER workspace_placement_insert BEFORE INSERT ON workspaces
WHEN EXISTS(SELECT 1 FROM workspace_placement)
BEGIN
    SELECT RAISE(ABORT,'This database is dedicated to one workspace');
END;
