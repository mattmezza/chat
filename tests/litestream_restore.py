"""Verify continuous S3 replication, current and point-in-time recovery, and media."""
from datetime import datetime, timezone
import os
from pathlib import Path
import sqlite3
import subprocess
from tempfile import TemporaryDirectory
import time

from http_flows import Client, app
from s3_flows import bucket, minio, running
from workspace_placement import login


def run(folder, endpoint, access, secret, cert, curl):
    source = folder / "source.db"
    replica = folder / "workspace.db"
    handle = folder / "litestream.sock"
    config = folder / "litestream.yml"
    template = (Path(__file__).resolve().parents[1] / "deploy/litestream.yml").read_text()
    config.write_text(template + f'\nsocket:\n  enabled: true\n  path: "{handle}"\n')
    for name in ("chat-media", "chat-backup"):
        bucket(curl, f"{endpoint}/{name}")
    env = dict(os.environ, BARE_DB=str(source), CHAT_UPLOAD_DIR=str(folder / "spool"),
               CHAT_S3_ENDPOINT=f"{endpoint}/chat-media", CHAT_S3_ACCESS_KEY=access, CHAT_S3_SECRET_KEY=secret,
               CHAT_S3_CA_FILE=str(cert), CHAT_LINK_FETCH="0")
    email = "backup@example.test"
    audio = b"recording stored outside the SQLite database"
    with running(env) as base:
        owner = Client(base)
        owner.register(email, "Backup Owner")
        workspace = owner.call("/state")["workspaces"][0]
        channel = owner.call(f"/w/{workspace['id']}/state")["channels"][0]["id"]
        route = f"/w/{workspace['id']}/c/{channel}"
        owner.call(route + "/media?name=backup.webm", audio, code=201, mime="audio/webm")
        owner.call(route + "/scheduled", {"body": "Awaiting recovery promotion", "due": int(time.time()) + 300,
                   "nonce": "recovery"}, code=201)
    subprocess.run([app, "workspace", "snapshot", workspace["url_key"], replica], env=env, check=True)
    env.update(BARE_DB=str(replica), CHAT_WORKSPACE_KEY=workspace["url_key"], AWS_ACCESS_KEY_ID=access,
               AWS_SECRET_ACCESS_KEY=secret, CHAT_LITESTREAM_URL="s3://chat-backup/workspace.db",
               CHAT_LITESTREAM_ENDPOINT=endpoint, CHAT_LITESTREAM_CA_FILE=str(cert))
    litestream = os.environ.get("LITESTREAM", "litestream")
    command = [litestream, "replicate", "-config", config]
    with running(env) as base, (folder / "replicator.log").open("w+") as log:
        replicator = subprocess.Popen(command, env=env, stdout=log, stderr=log)
        try:
            until = time.monotonic() + 15
            while not handle.exists() and time.monotonic() < until and replicator.poll() is None:
                time.sleep(.1)
            log.seek(0)
            assert handle.exists(), log.read()
            sync = [litestream, "sync", "-socket", handle, "-wait", replica]
            subprocess.run(sync, env=env, check=True, timeout=20)
            cutoff = datetime.now(timezone.utc).isoformat(timespec="microseconds").replace("+00:00", "Z")
            time.sleep(1.1)
            owner = login(base, email)
            owner.call(route + "/messages/send", {"body": "A message sent after the restore point"})
            start = time.monotonic()
            subprocess.run(sync, env=env, check=True, timeout=20)
            sync_seconds = time.monotonic() - start
        finally:
            replicator.terminate()
            replicator.wait(timeout=35)
    assert replicator.returncode == 0

    restore = [litestream, "restore", "-config", config, "-integrity-check", "full"]
    latest, earlier = folder / "latest.db", folder / "earlier.db"
    start = time.monotonic()
    subprocess.run(restore + ["-o", latest, replica], env=env, check=True)
    restore_seconds = time.monotonic() - start
    subprocess.run(restore + ["-o", earlier, "-timestamp", cutoff, replica], env=env, check=True)
    with sqlite3.connect(latest) as db:
        assert db.execute("SELECT count(*) FROM messages WHERE body LIKE 'A message sent%'").fetchone() == (1,)
    with sqlite3.connect(earlier) as db:
        assert db.execute("SELECT count(*) FROM messages WHERE body LIKE 'A message sent%'").fetchone() == (0,)
        file_id, = db.execute("SELECT public_id FROM files").fetchone()
        db.execute("UPDATE scheduled_messages SET due=unixepoch()-1")
        db.execute("UPDATE bare_jobs SET available_at=unixepoch()-1 WHERE kind='scheduled_message'")
    with running(dict(env, BARE_DB=str(earlier), CHAT_RESTORE_DRILL="1")) as base:
        owner = login(base, email)
        assert owner.call(f"/files/{file_id}") == audio
        assert b"A message sent after the restore point" not in owner.call(route + "/timeline")
        time.sleep(1.1)
        assert owner.call(f"/w/{workspace['id']}/scheduled")[0]["body"] == "Awaiting recovery promotion"
    print(f"S3 restore drill passed. Forced sync {sync_seconds:.2f}s, latest SQLite restore {restore_seconds:.2f}s.")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="chat-litestream-") as temporary:
        folder = Path(temporary)
        with minio(folder) as settings:
            run(folder, *settings)
