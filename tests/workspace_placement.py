"""Move a populated workspace to its own database and verify both copies."""
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
from tempfile import TemporaryDirectory
import time
from urllib.parse import parse_qs, urlparse

from http_flows import Client, app
from s3_flows import running


def login(base, email):
    client = Client(base)
    client.call("/authenticate/login", {"email": email, "password": "chat-test-pwd"})
    client.session()
    return client


def invite(owner, workspace, email):
    url = owner.settings(workspace, "invite", {"email": email, "role": "member"})["url"]
    return parse_qs(urlparse(url).query)["invite"][0]


def run(folder):
    env = dict(os.environ, BARE_DB=str(folder / "source.db"), CHAT_UPLOAD_DIR=str(folder / "spool"),
               CHAT_BLOB_DIR=str(folder / "objects"), CHAT_OPEN_SIGNUP="1", CHAT_LINK_FETCH="0")
    destination = folder / "dedicated.db"
    remainder = folder / "remaining.db"
    sample = b"attachment from the selected workspace"
    with running(env, executable=os.environ.get("CHAT_TEST_PREVIOUS_APP", app)) as base:
        owner = Client(base)
        owner.register("owner@example.test", "Owner One")
        original = owner.call("/state")["workspaces"][0]
        other = owner.settings(original["id"], "workspace", {"name": "Other workspace"})["id"]
        channel = owner.call(f"/w/{original['id']}/state")["channels"][0]["id"]
        other_channel = owner.call(f"/w/{other}/state")["channels"][0]["id"]
        chat, other_chat = f"/w/{original['id']}/c/{channel}", f"/w/{other}/c/{other_channel}"
        old_member = Client(base)
        old_member.register("former@example.test", "Former Writer", invite(owner, original["id"], "former@example.test"))
        former_id = old_member.call("/state")["me"]["id"]
        old_member.call(chat + "/messages/send", {"body": "Preserved searchable history"})
        owner.settings(original["id"], "remove", {"user": former_id})
        outsider = Client(base)
        outsider.register("other@example.test", "Other Writer", invite(owner, other, "other@example.test"))
        outsider.call(other_chat + "/messages/send", {"body": "Other workspace private marker"})
        owner.call(chat + "/media?name=sample.webm", sample, mime="audio/webm", code=201)
        owner.call(other_chat + "/media?name=other.webm", b"other object", mime="audio/webm", code=201)
        due = int(time.time()) + 600
        queued = owner.call(chat + "/scheduled", {"body": "Migrated scheduled send", "due": due, "nonce": "keep"}, code=201)["id"]
        owner.call(other_chat + "/scheduled", {"body": "Other scheduled send", "due": due, "nonce": "drop"}, code=201)
        token = invite(owner, original["id"], "new@example.test")
        cookie = next(cookie.value for handler in owner.http.handlers if hasattr(handler, "cookiejar")
                      for cookie in handler.cookiejar if cookie.name == "chat")

        assert b"Other workspace private marker" in owner.call(other_chat + "/timeline")

    subprocess.run([app, "migrate", "apply"], env=env, check=True, stdout=subprocess.DEVNULL)
    with sqlite3.connect(env["BARE_DB"]) as db:
        db.execute("INSERT INTO workspace_profiles(workspace_id,user_id,display_name) "
                   "SELECT workspace_id,user_id,CASE workspace_id WHEN ? THEN 'Scoped owner' ELSE 'Other owner' END "
                   "FROM members WHERE role='owner'", (original["id"],))
        pending, hooks = {}, {}
        # Each workspace has an outbound integration with a delivered and a queued webhook delivery.
        for workspace, target in ((original["id"], channel), (other, other_channel)):
            hook = db.execute("INSERT INTO integrations(workspace_id,channel_id,created_by,name,kind,token,endpoint) "
                              "SELECT ?,?,user_id,'Hook','outbound',hex(randomblob(32)),'https://192.0.2.1/hook' "
                              "FROM members WHERE workspace_id=? AND role='owner'", (workspace, target, workspace)).lastrowid
            message = db.execute("SELECT max(id) FROM messages WHERE channel_id=?", (target,)).fetchone()[0]
            for status in ("delivered", "pending"):
                delivery = f"{hook:02x}{len(status):x}".ljust(64, "0")
                db.execute("INSERT INTO bare_webhook_deliveries(id,subscription,topic,body,reference,status,created_at) "
                           "VALUES(?,?,'message.created','{}',?,?,unixepoch())",
                           (delivery, f"integration:{hook}", f"message:{message}", status))
            db.execute("INSERT INTO bare_jobs(kind,payload,locale,available_at,max_attempts) "
                       "VALUES('bare_webhook_delivery',?,'en',unixepoch()+600,13)", (delivery,))
            pending[workspace], hooks[workspace] = delivery, f"integration:{hook}"
    snapshot = [app, "workspace", "snapshot"]
    key = original["url_key"]
    failed = subprocess.run(snapshot + ["0000000000", destination], env=env, capture_output=True)
    assert failed.returncode and not destination.exists()
    subprocess.run(snapshot + [key, destination], env=env, check=True)
    assert destination.stat().st_mode & 0o777 == 0o600
    duplicate = subprocess.run(snapshot + [key, destination], env=env, capture_output=True)
    assert duplicate.returncode and not list(folder.glob(".chat-workspace-*"))
    subprocess.run([app, "workspace", "remainder", key, remainder], env=env, check=True)

    with sqlite3.connect(destination) as db:
        assert db.execute("SELECT id FROM workspaces").fetchall() == [(original["id"],)]
        assert db.execute("SELECT display_name FROM workspace_profiles").fetchall() == [("Scoped owner",)]
        assert db.execute("SELECT name,password,issuer,email FROM users WHERE id=?", (former_id,)).fetchone()[:3] == (
            "Former Writer", None, None)
        assert db.execute("SELECT 1 FROM users WHERE email IN ('other@example.test','former@example.test')").fetchone() is None
        assert db.execute("SELECT kind,payload FROM bare_jobs ORDER BY kind DESC").fetchall() == [
            ("scheduled_message", f"{queued}:1"), ("bare_webhook_delivery", pending[original["id"]])]
        assert db.execute("SELECT subscription,status FROM bare_webhook_deliveries ORDER BY status").fetchall() == [
            (hooks[original["id"]], "delivered"), (hooks[original["id"]], "pending")]
        assert db.execute("PRAGMA foreign_key_check").fetchall() == []
        assert db.execute("SELECT count(*) FROM sessions").fetchone() == (0,)
        assert db.execute("SELECT count(*) FROM blob_gc").fetchone() == (0,)
        file_id, = db.execute("SELECT public_id FROM files").fetchone()
        db.execute("UPDATE scheduled_messages SET due=unixepoch()+1")
        db.execute("UPDATE bare_jobs SET available_at=unixepoch()+1")

    with sqlite3.connect(env["BARE_DB"]) as db:
        assert db.execute("SELECT count(*) FROM workspaces").fetchone() == (2,)
        assert db.execute("SELECT count(*) FROM files").fetchone() == (2,)
    with sqlite3.connect(remainder) as db:
        assert db.execute("SELECT display_name FROM workspace_profiles").fetchall() == [("Other owner",)]
        assert db.execute("SELECT DISTINCT subscription FROM bare_webhook_deliveries").fetchall() == [(hooks[other],)]
    assert b"Other workspace private marker" not in destination.read_bytes()
    env.update(BARE_DB=str(destination), CHAT_WORKSPACE_KEY=key)
    inventory = subprocess.check_output([app, "workspace", "objects"], env=env, text=True).splitlines()
    assert len(inventory) == 1
    backend, blob_key, length = inventory[0].split("\t")
    assert backend == "local" and int(length) == len(sample)
    independent = folder / "isolated-objects"
    independent.mkdir()
    shutil.copyfile(Path(env["CHAT_BLOB_DIR"]) / blob_key, independent / blob_key)
    wrong = dict(env, CHAT_WORKSPACE_KEY="0000000000")
    assert subprocess.run([app, "doctor"], env=wrong, capture_output=True).returncode
    with running(dict(env, CHAT_BLOB_DIR=str(independent))) as base:
        Client(base).call("/state", headers={"Cookie": f"chat={cookie}"}, code=401)
        owner = login(base, "owner@example.test")
        owner.settings(original["id"], "workspace", {"name": "Denied"}, code=403)
        owner.call(f"/w/{other}/state", code=403)
        assert owner.call(f"/files/{file_id}") == sample
        assert "Preserved searchable history" in str(owner.call(f"/w/{original['id']}/insights/search?q=searchable"))
        Client(base).call("/authenticate/login", {"email": "other@example.test", "password": "chat-test-pwd"}, code=401)
        Client(base).call("/authenticate/register", {"email": "bad@example.test", "name": "Bad",
                    "password": "chat-test-pwd"}, code=422)
        Client(base).register("new@example.test", "New Member", token)
        until = time.monotonic() + 8
        while b"Migrated scheduled send" not in owner.call(chat + "/timeline"):
            assert time.monotonic() < until
            time.sleep(.25)
        assert b"Other scheduled send" not in owner.call(chat + "/timeline")
    remaining = dict(env, BARE_DB=str(remainder))
    del remaining["CHAT_WORKSPACE_KEY"]
    with running(remaining) as base:
        authenticated = Client(base).call("/state", headers={"Cookie": f"chat={cookie}"})
        assert [w["id"] for w in authenticated["workspaces"]] == [other]
        owner = login(base, "owner@example.test")
        assert b"Other workspace private marker" in owner.call(other_chat + "/timeline")
        owner.call(f"/w/{original['id']}/state", code=403)
        owner.call(f"/files/{file_id}", code=404)
    with sqlite3.connect(remainder) as db:
        assert db.execute("SELECT payload FROM bare_jobs WHERE kind='scheduled_message'").fetchall() == [("2:1",)]
        assert db.execute("SELECT count(*) FROM blob_gc").fetchone() == (0,)
    with sqlite3.connect(folder / "source.db") as db:
        db.execute("CREATE TABLE unclassified_data(secret TEXT)")
    blocked = folder / "blocked.db"
    rejected = subprocess.run(snapshot + [key, blocked], env=dict(env, BARE_DB=str(folder / "source.db")),
                              capture_output=True)
    assert rejected.returncode and b"unclassified_data" in rejected.stderr and not blocked.exists()
    print("Dedicated workspace snapshot, isolation, authentication, search, attachment and durable send verified")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="chat-workspace-") as temporary:
        run(Path(temporary))
