ALTER TABLE user_preferences ADD COLUMN show_message_avatars INTEGER NOT NULL DEFAULT 1
  CHECK (show_message_avatars IN (0,1));
