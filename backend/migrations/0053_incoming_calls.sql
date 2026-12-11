ALTER TABLE user_preferences ADD COLUMN incoming_calls INTEGER NOT NULL DEFAULT 1 CHECK(incoming_calls IN (0,1));
CREATE UNIQUE INDEX signal_decline_once ON signals(room_id,sender) WHERE kind='declined';
