-- Older replies start read unless the recipient still has unread activity for them.
ALTER TABLE workspaces ADD COLUMN thread_read_cutoff INTEGER NOT NULL DEFAULT 0;
UPDATE workspaces SET thread_read_cutoff=coalesce((SELECT seq FROM sqlite_sequence WHERE name='messages'),0);

CREATE TABLE thread_reads (
  message_id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE,
  user_id INTEGER NOT NULL REFERENCES users ON DELETE CASCADE,
  last_id INTEGER NOT NULL,
  PRIMARY KEY(message_id,user_id)
);
CREATE INDEX thread_reads_user ON thread_reads(user_id);
CREATE INDEX visible_thread_roots ON messages(channel_id,id DESC) WHERE thread_id IS NULL AND reply_count>0;
CREATE INDEX visible_thread_replies ON messages(thread_id,id DESC) WHERE thread_id IS NOT NULL AND deleted_at IS NULL;
