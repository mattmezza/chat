ALTER TABLE messages ADD COLUMN system_event TEXT NOT NULL DEFAULT '';
UPDATE messages SET system_event='dm_converted'
WHERE user_id IS NULL AND original_author='Chat'
  AND body='This group message was converted to a private channel. New members can see its history.';

ALTER TABLE user_preferences ADD COLUMN message_size TEXT NOT NULL DEFAULT 'standard'
  CHECK (message_size IN ('small','standard','large','extra-large'));
ALTER TABLE user_preferences ADD COLUMN message_time TEXT NOT NULL DEFAULT 'clock'
  CHECK (message_time IN ('clock','relative'));
ALTER TABLE user_preferences ADD COLUMN quick_reactions INTEGER NOT NULL DEFAULT 1
  CHECK (quick_reactions IN (0,1));
ALTER TABLE user_preferences ADD COLUMN reaction_1 TEXT NOT NULL DEFAULT '👍';
ALTER TABLE user_preferences ADD COLUMN reaction_2 TEXT NOT NULL DEFAULT '✅';
ALTER TABLE user_preferences ADD COLUMN reaction_3 TEXT NOT NULL DEFAULT '👀';
