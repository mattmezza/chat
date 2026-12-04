ALTER TABLE user_preferences ADD COLUMN accent TEXT NOT NULL DEFAULT 'workspace'
    CHECK(accent IN ('workspace','violet','ocean','rose','forest'));

ALTER TABLE scheduled_messages ADD COLUMN generation INTEGER NOT NULL DEFAULT 1;

ALTER TABLE messages ADD COLUMN source_body TEXT;

CREATE INDEX scheduled_by_conversation ON scheduled_messages(channel_id,user_id,due,id)
    WHERE state<>'sent';

DELETE FROM hidden_dms AS hidden WHERE EXISTS (
    SELECT 1 FROM messages m WHERE m.channel_id=hidden.channel_id
        AND m.id>hidden.last_message AND m.user_id IS NOT hidden.user_id
);

CREATE TRIGGER dm_reopen_on_message AFTER INSERT ON messages BEGIN
    DELETE FROM hidden_dms WHERE channel_id=new.channel_id AND user_id IS NOT new.user_id;
END;
