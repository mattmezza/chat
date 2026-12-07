## What to back up

Back up the SQLite database, the object bucket or disk attachment directory, and a protected copy of the service configuration. If you use push notifications, back up the VAPID private key separately with restricted access. SQLite stores attachment references, so restoring only the database can leave messages pointing at files that are no longer present.

Use the app’s SQLite backup command for a consistent snapshot while it runs. Load the same environment as your service so the command opens the right database. Store the snapshot off-host.

```sh
supersimplechat backup /path/to/backup.db
```

A workspace ZIP export is useful for portability. For recovery, use the database snapshot and corresponding media backup.

## Continuous backups with Litestream

Run Litestream 0.5.19 or newer alongside Super Simple Chat. Use a different backup prefix per database and restrict replication credentials to that prefix. Retain object versions for at least the period you intend to restore. Confirm availability and retention separately for the primary and backup stores.

1. Copy the [Litestream configuration](https://github.com/mattmezza/supersimple.chat/blob/main/deploy/litestream.yml) to `/etc/supersimplechat/litestream.yml`.
2. Set `CHAT_LITESTREAM_URL` to a private destination such as `s3://chat-backups/eu/chat.db`. Supply AWS credentials or an IAM role. Use `CHAT_LITESTREAM_ENDPOINT` and `CHAT_LITESTREAM_CA_FILE` for a compatible endpoint when needed.
3. Save the settings in `/etc/supersimplechat/litestream.env` with mode `0600`. Install the [systemd drop-in](https://github.com/mattmezza/supersimple.chat/blob/main/deploy/litestream.service.conf) in `/etc/systemd/system/supersimplechat.service.d/`. Run `systemctl daemon-reload`, then restart Super Simple Chat. The drop-in assumes the binaries are in `/usr/local/bin`.
4. For Docker, run Litestream as a sidecar with access to the same writable volume and effective file permissions. [Litestream Docker guide](https://litestream.io/guides/docker/)

## Restore and verify

Run a drill in a private test environment. Load the existing Super Simple Chat and Litestream settings in a shell that can read them. Restore to a new path, then inspect migration status. To get the latest replicated state, omit `-timestamp`.

```sh
set -a
. /etc/supersimplechat/supersimplechat.env
. /etc/supersimplechat/litestream.env
set +a
restore_dir=$(mktemp -d)
litestream restore -config /etc/supersimplechat/litestream.yml -integrity-check full \
  -timestamp 2026-12-07T08:00:00Z -o "$restore_dir/chat.db" "$BARE_DB"
BARE_DB="$restore_dir/chat.db" supersimplechat migrate status
```

Start the drill instance on its own private port and spool with a copy of the media. Set `SSC_RESTORE_DRILL=1` to pause scheduled work, outgoing delivery, cleanup, call reconciliation, and link fetching. Verify timeline history, role and channel permissions, attachments, and pending work.

To promote a recovery, stop the current writer, preserve the previous database and sidecars, and point the service at the verified recovery file with drill mode cleared. Review access changes and jobs that happened after the restore point. Measure the age of the newest recoverable data and the time the drill takes. [Litestream restore reference](https://litestream.io/reference/restore/)
