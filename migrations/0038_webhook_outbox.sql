CREATE TABLE bare_webhook_deliveries (
    id TEXT PRIMARY KEY,
    subscription TEXT NOT NULL,
    topic TEXT NOT NULL,
    body TEXT NOT NULL,
    reference TEXT NOT NULL DEFAULT '',
    status TEXT NOT NULL DEFAULT 'pending' CHECK (status IN ('pending', 'delivered', 'failed')),
    attempts INTEGER NOT NULL DEFAULT 0,
    last_status INTEGER NOT NULL DEFAULT 0,
    created_at INTEGER NOT NULL,
    delivered_at INTEGER
) STRICT;

CREATE INDEX bare_webhook_deliveries_subscription ON bare_webhook_deliveries(subscription, status);
CREATE INDEX bare_webhook_deliveries_reference ON bare_webhook_deliveries(reference) WHERE reference <> '';

-- Keep the history behind the admin counts. A success set next to its time plus 15<<tries.
INSERT INTO bare_webhook_deliveries(id,subscription,topic,body,reference,status,attempts,created_at,delivered_at)
SELECT lower(hex(randomblob(32))),'integration:'||d.integration_id,
  CASE i.protocol WHEN 'slack' THEN 'slack.event_callback' ELSE 'message.created' END,
  d.payload,'message:'||d.message_id,
  CASE WHEN d.status IN ('delivered','failed') THEN d.status ELSE 'pending' END,d.tries,m.created,
  CASE d.status WHEN 'delivered' THEN d.next-(15<<d.tries) END
FROM deliveries d JOIN integrations i ON i.id=d.integration_id JOIN messages m ON m.id=d.message_id;

-- Pending deliveries keep their next attempt time and get a fresh set of attempts.
INSERT INTO bare_jobs(kind,payload,locale,available_at,max_attempts)
SELECT 'bare_webhook_delivery',w.id,'en',d.next,13
FROM bare_webhook_deliveries w JOIN deliveries d
  ON w.reference<>'' AND w.reference='message:'||d.message_id AND w.subscription='integration:'||d.integration_id
WHERE w.status='pending' ORDER BY d.next,d.id;

DROP TRIGGER purge_deleted_message;
CREATE TRIGGER purge_deleted_message AFTER UPDATE OF deleted_at ON messages
WHEN old.deleted_at IS NULL AND new.deleted_at IS NOT NULL BEGIN
  DELETE FROM files WHERE message_id=new.id;
  DELETE FROM reactions WHERE message_id=new.id;
  DELETE FROM pinned_messages WHERE message_id=new.id;
  DELETE FROM saved WHERE message_id=new.id;
  DELETE FROM message_links WHERE message_id=new.id;
  DELETE FROM activity WHERE message_id=new.id;
  DELETE FROM bare_webhook_deliveries WHERE reference<>'' AND reference='message:'||new.id;
END;

-- Delivery rows carry the message text and have no foreign keys: they go with their message or integration.
CREATE TRIGGER message_webhook_deliveries AFTER DELETE ON messages BEGIN
  DELETE FROM bare_webhook_deliveries WHERE reference<>'' AND reference='message:'||old.id;
END;
CREATE TRIGGER integration_webhook_deliveries AFTER DELETE ON integrations BEGIN
  DELETE FROM bare_webhook_deliveries WHERE subscription='integration:'||old.id;
END;

DROP TABLE deliveries;
