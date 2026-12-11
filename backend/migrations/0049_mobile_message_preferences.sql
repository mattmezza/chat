ALTER TABLE user_preferences ADD COLUMN hide_message_avatars_on_mobile INTEGER NOT NULL DEFAULT 0
  CHECK (hide_message_avatars_on_mobile IN (0,1));
ALTER TABLE user_preferences ADD COLUMN compact_mobile_only INTEGER NOT NULL DEFAULT 0
  CHECK (compact_mobile_only IN (0,1));
