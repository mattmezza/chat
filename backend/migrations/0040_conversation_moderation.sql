ALTER TABLE channels ADD COLUMN posting TEXT NOT NULL DEFAULT 'everyone'
  CHECK(posting IN ('everyone','managers','selected'));
ALTER TABLE channel_members ADD COLUMN may_post INTEGER NOT NULL DEFAULT 0 CHECK(may_post IN (0,1));
ALTER TABLE messages ADD COLUMN thread_locked INTEGER NOT NULL DEFAULT 0 CHECK(thread_locked IN (0,1));

CREATE TRIGGER channel_posting_grant AFTER UPDATE OF may_post ON channel_members
WHEN old.may_post<>new.may_post BEGIN
    UPDATE channels SET revision=revision+1 WHERE id=new.channel_id;
END;

CREATE TRIGGER message_thread_lock AFTER UPDATE OF thread_locked ON messages
WHEN old.thread_locked<>new.thread_locked BEGIN
    UPDATE channels SET revision=revision+1 WHERE id=new.channel_id;
END;
