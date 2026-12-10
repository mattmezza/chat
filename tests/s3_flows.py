"""Exercise real SigV4 storage against a disposable MinIO bucket over HTTPS."""
from contextlib import contextmanager
from base64 import b64decode
import io
import os
from pathlib import Path
import socket
import sqlite3
import subprocess
from tempfile import TemporaryDirectory
import time
import zipfile

from http_flows import Client, app, cached_image, image_fixture


@contextmanager
def running(env, include_process=False, executable=app):
    with socket.socket() as handle:
        handle.bind(("127.0.0.1", 0))
        address = f"127.0.0.1:{handle.getsockname()[1]}"
    base = "http://" + address
    args = dict(env, BARE_LISTEN=address, BARE_HOST=address, BARE_ORIGIN=base, BARE_STANDALONE="1")
    proc = subprocess.Popen([executable, "start"], stdout=subprocess.PIPE, env=args)
    try:
        while b"listening" not in (line := proc.stdout.readline()):
            assert line, f"Chat exited with status {proc.poll()}"
        yield (base, proc) if include_process else base
    finally:
        proc.terminate()
        proc.wait(timeout=40)


@contextmanager
def minio(folder):
    certs = folder / "certs"
    certs.mkdir()
    cert = certs / "public.crt"
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
                    "-subj", "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1",
                    "-keyout", certs / "private.key", "-out", cert],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    access, secret = "chat-test-key", "chat-fixture-password"
    cid = subprocess.check_output([
        "docker", "run", "--detach", "--rm", "--publish", "127.0.0.1::9000",
        "--volume", f"{certs}:/certs:ro", "--env", f"MINIO_ROOT_USER={access}",
        "--env", f"MINIO_ROOT_PASSWORD={secret}", "minio/minio:RELEASE.2025-09-07T16-13-09Z",
        "server", "--certs-dir", "/certs", "/data"], text=True).strip()
    try:
        address = subprocess.check_output(["docker", "port", cid, "9000/tcp"], text=True).strip()
        endpoint = f"https://{address}"
        curl = ["curl", "--silent", "--show-error", "--fail", "--cacert", cert,
                "--aws-sigv4", "aws:amz:us-east-1:s3", "--user", f"{access}:{secret}"]
        yield endpoint, access, secret, cert, curl
    finally:
        subprocess.run(["docker", "stop", "--time", "3", cid], check=False, stdout=subprocess.DEVNULL)


def bucket(curl, endpoint):
    subprocess.run(curl + ["--retry", "12", "--retry-all-errors", "--retry-delay", "1",
                           "--request", "PUT", endpoint], check=True)


def run(folder):
    with minio(folder) as (endpoint, access, secret, cert, curl):
        endpoint += "/chat-media"
        bucket(curl, endpoint)
        env = dict(os.environ, BARE_DB=str(folder / "chat.db"), CHAT_UPLOAD_DIR=str(folder / "spool"),
                   CHAT_BLOB_DIR=str(folder / "objects"))
        local = b"audio originally stored on disk"
        remote = b"video bytes stored in the S3-compatible bucket"
        avatar = b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMB/6XBrXcAAAAASUVORK5CYII=")
        with running(env) as base:
            owner = Client(base)
            owner.register("owner@example.test", "Storage Owner")
            ws = owner.call("/state")["workspaces"][0]["id"]
            channel = owner.call(f"/w/{ws}/state")["channels"][0]["id"]
            chat = f"/w/{ws}/c/{channel}"
            owner.call(chat + "/media?name=old.webm", local, code=201, mime="audio/webm")
            user = owner.call("/state")["me"]["id"]
            owner.call("/profile/avatar", avatar, mime="image/png")
            owner.call(f"/w/{ws}/profile/avatar", avatar, mime="image/png")
            owner.call(f"/w/{ws}/icon", avatar, mime="image/png")
        env.update(CHAT_S3_ENDPOINT=endpoint, CHAT_S3_ACCESS_KEY=access, CHAT_S3_SECRET_KEY=secret,
                   CHAT_S3_CA_FILE=str(cert))
        subprocess.run([app, "storage-migrate"], check=True, env=env)
        strict = dict(env, CHAT_S3_ONLY="1")
        del strict["CHAT_BLOB_DIR"]
        if subprocess.check_output(["stat","-f","-c","%T",app.parent],text=True).strip() != "tmpfs":
            with TemporaryDirectory(prefix="ssc-disk-",dir=app.parent) as disk:
                rejected = subprocess.run([app,"doctor"],env=dict(strict,CHAT_UPLOAD_DIR=disk),capture_output=True)
                assert rejected.returncode != 0 and b"private tmpfs" in rejected.stderr, rejected.stderr
        with TemporaryDirectory(prefix="ssc-s3-only-",dir="/dev/shm") as memory:
            strict["CHAT_UPLOAD_DIR"] = memory
            test_remote_storage(strict, endpoint, curl, ws, channel, chat, user, local, remote, avatar)
            assert not list(Path(memory).iterdir())


def test_remote_storage(env, endpoint, curl, ws, channel, chat, user, local, remote, avatar):
    with running(env) as base:
        owner = Client(base)
        owner.call("/authenticate/login", {"email":"owner@example.test", "password":"chat-test-pwd"})
        owner.session()
        with sqlite3.connect(env["BARE_DB"]) as db:
            key, backend = db.execute("SELECT avatar_key,avatar_storage FROM users WHERE id=?", (user,)).fetchone()
        assert backend == 2 and subprocess.check_output(curl + [endpoint + "/" + key]) == avatar
        cached_image(owner, f"/avatars/{user}", avatar)
        cached_image(owner, f"/w/{ws}/avatars/{user}", avatar)
        with sqlite3.connect(env["BARE_DB"]) as db:
            scoped_key, backend = db.execute("SELECT avatar_key,avatar_storage FROM workspace_profiles "
                "WHERE workspace_id=? AND user_id=?", (ws,user)).fetchone()
        assert backend == 2 and scoped_key != key
        assert subprocess.check_output(curl + [endpoint + "/" + scoped_key]) == avatar
        cached_image(owner, f"/w/{ws}/icon", avatar)
        with sqlite3.connect(env["BARE_DB"]) as db:
            icon, backend = db.execute("SELECT icon_key,icon_storage FROM workspaces WHERE id=?", (ws,)).fetchone()
        assert backend == 2 and subprocess.check_output(curl + [endpoint + "/" + icon]) == avatar
        owner.call("/profile/avatar", avatar, mime="image/png")
        with sqlite3.connect(env["BARE_DB"]) as db:
            new_key, backend = db.execute("SELECT avatar_key,avatar_storage FROM users WHERE id=?", (user,)).fetchone()
            assert db.execute("SELECT storage FROM blob_gc WHERE object_key=?", (key,)).fetchone() == (2,)
        assert backend == 2 and new_key != key
        assert subprocess.check_output(curl + [endpoint + "/" + new_key]) == avatar
        post = chat + "/media?name=video.webm&nonce=retry-media"
        message = owner.call(post, remote, code=201, mime="video/webm")
        assert owner.call(post, remote, code=201, mime="video/webm") == message
        with sqlite3.connect(env["BARE_DB"]) as db:
            files = db.execute("SELECT id,object_key,public_id,storage,length(data) FROM files ORDER BY id").fetchall()
        assert len(files) == 2 and all(row[3:] == (2, 0) for row in files)
        for (_, blob, file_id, _, _), data in zip(files, (local, remote)):
            assert len(file_id) == 32 and blob != file_id
            assert subprocess.check_output(curl + [endpoint + "/" + blob]) == data
            assert owner.call(f"/files/{file_id}", headers={"Range":"bytes=3-11"}, code=206) == data[3:12]
            owner.call(f"/files/{file_id}", headers={"If-None-Match":f'"{blob}"'}, code=304)
            Client(base).call(f"/files/{file_id}", code=401)
        with zipfile.ZipFile(io.BytesIO(owner.call(f"/w/{ws}/export"))) as export:
            assert export.read(f"attachments/{files[0][0]}") == local
            assert export.read(f"attachments/{files[1][0]}") == remote
        owner.call(chat + "/messages/delete", {"id":message["id"]})
        owner.call(f"/files/{files[1][2]}", code=404)
        with sqlite3.connect(env["BARE_DB"]) as db:
            assert db.execute("SELECT storage FROM blob_gc WHERE object_key=?", (files[1][1],)).fetchone() == (2,)
            db.execute("UPDATE blob_gc SET ready=0")
        for _ in range(8):
            deleted = subprocess.run(curl + [endpoint + "/" + files[1][1]], capture_output=True)
            if deleted.returncode == 22 and b"404" in deleted.stderr:
                break
            time.sleep(1)
        else:
            raise RuntimeError("Deleted S3 object was never reclaimed")
        private=owner.settings(ws,"channel",{"name":"s3-preview-test","private":True})["id"]
        image_path=f"/w/{ws}/c/{private}"
        image=owner.call(image_path+"/media?name=private-preview.png",image_fixture(),code=201,mime="image/png")
        deadline=time.monotonic()+12
        while True:
            messages=owner.call(image_path+"/timeline?data=1")["messages"]
            attachment=next(row for row in messages if row["id"]==image["id"])["files"][0]
            if attachment["image_color"] is not None:
                break
            assert time.monotonic()<deadline, attachment
            time.sleep(.2)
        assert (attachment["image_width"],attachment["image_height"],attachment["image_color"])==(36,12,0x28a0d8)
        preview_url="/files/"+attachment["public_id"]
        assert owner.call(preview_url)==image_fixture()
        Client(base).call(preview_url,code=401)
    print("S3-only upload, retry deduplication, range playback, migration, export, deletion, and private image preview passed")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="chat-s3-") as temporary:
        run(Path(temporary))
