-- Keep workspace choices ahead of inherited names when resolving old duplicates.
WITH ranked AS (
    SELECT u.workspace_id,u.id,trim(u.display_name) display_name,
           row_number() OVER (
               PARTITION BY u.workspace_id,trim(u.display_name) COLLATE NOCASE
               ORDER BY p.display_name IS NULL,u.id
           ) AS name_rank
    FROM workspace_people u
    LEFT JOIN workspace_profiles p ON p.workspace_id=u.workspace_id AND p.user_id=u.id
    WHERE u.display_name<>''
)
INSERT INTO workspace_profiles(workspace_id,user_id,display_name)
SELECT workspace_id,id,CASE WHEN name_rank=1 THEN display_name ELSE '' END FROM ranked WHERE true
ON CONFLICT(workspace_id,user_id) DO UPDATE SET display_name=excluded.display_name
WHERE workspace_profiles.display_name IS NOT excluded.display_name;

CREATE UNIQUE INDEX workspace_display_name_unique
ON workspace_profiles(workspace_id,display_name COLLATE NOCASE) WHERE display_name<>'';

-- A legacy account can join another workspace even if its old name is taken there.
CREATE TRIGGER inherit_workspace_display_name AFTER INSERT ON members BEGIN
    INSERT INTO workspace_profiles(workspace_id,user_id,display_name)
    SELECT new.workspace_id,new.user_id,
           CASE WHEN EXISTS (
               SELECT 1 FROM workspace_profiles p WHERE p.workspace_id=new.workspace_id AND p.display_name<>''
               AND p.display_name=trim(u.display_name) COLLATE NOCASE
           ) THEN '' ELSE trim(u.display_name) END
    FROM users u WHERE u.id=new.user_id AND u.display_name<>'';
END;
