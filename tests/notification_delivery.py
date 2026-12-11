"""Verify bare's digest job over verified TLS and the Web Push setup surface."""
from base64 import b64decode, urlsafe_b64encode
from email import policy
from email.parser import BytesParser
import os
import re
from pathlib import Path
from queue import Empty, Queue
import socket
import socketserver
import sqlite3
import ssl
import subprocess
from tempfile import TemporaryDirectory
from threading import Thread
import time
from urllib.parse import parse_qs, urlsplit

from http_flows import Client, app


class SMTPFixture(socketserver.StreamRequestHandler):
    def handle(self):
        self.wfile.write(b"220 localhost Chat fixture\r\n")
        while line := self.rfile.readline():
            command = line.split(None, 1)[0].upper()
            if command in (b"EHLO", b"HELO"):
                self.wfile.write(b"250 localhost\r\n")
            elif command in (b"MAIL", b"RCPT"):
                self.wfile.write(b"250 OK\r\n")
            elif command == b"DATA":
                self.wfile.write(b"354 Finish with a period\r\n")
                content = bytearray()
                while row := self.rfile.readline(65536):
                    if row == b".\r\n":
                        break
                    content.extend(row[1:] if row.startswith(b"..") else row)
                try:
                    self.server.reject_next.get_nowait()
                except Empty:
                    self.server.captured.put(bytes(content))
                    self.wfile.write(b"250 OK\r\n")
                else:
                    self.server.rejected.put(bytes(content))
                    self.wfile.write(b"451 Temporary failure\r\n")
            elif command == b"QUIT":
                self.wfile.write(b"221 bye\r\n")
                return
            else:
                self.wfile.write(b"502 unsupported\r\n")


class TLSFixture(socketserver.TCPServer):
    def __init__(self, certificate, key):
        self.captured = Queue()
        self.rejected = Queue()
        self.reject_next = Queue()
        self.tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.tls.load_cert_chain(certificate, key)
        super().__init__(("127.0.0.1", 0), SMTPFixture)

    def get_request(self):
        unencrypted, address = super().get_request()
        return self.tls.wrap_socket(unencrypted, server_side=True), address


def verify_push_reply(owner, member, route, mid, database):
    def reply_route(message):
        activity = next(row["id"] for row in member.call("/activity") if row["message_id"] == message)
        return activity, f"/notifications/push/reply/{activity}"

    mention = f"@[Tess](user:{mid})"
    root = owner.call(route+"/messages/send", {"body": f"Push reply source {mention}"})["id"]
    activity, target = reply_route(root)
    payload = {"body": "Reply from the notification", "nonce": "push-fixture-root"}
    assert member.call(target) == {"csrf": member.csrf}
    owner.call(target, code=404)
    owner.call(target, payload, code=404)
    member.call(target, payload, csrf=False, code=403)
    member.call(target, dict(payload, body=" \t"), code=422)
    result = member.call(target, payload)
    assert member.call(target, payload) == result
    with sqlite3.connect(database) as db:
        assert db.execute("SELECT id,thread_id,user_id FROM messages WHERE nonce=?", (payload["nonce"],)).fetchall() == [
            (result["id"], root, mid)]
        assert db.execute("SELECT read_at IS NOT NULL FROM activity WHERE id=?", (activity,)).fetchone() == (1,)

    incoming = owner.call(route+"/messages/send", {"body": f"Thread message {mention}", "thread": root})["id"]
    _, thread_target = reply_route(incoming)
    thread_payload = {"body": "Reply to an existing thread", "nonce": "push-fixture-thread"}
    owner.call(route+"/messages/lock", {"id": root})
    member.call(thread_target, thread_payload, code=404)
    owner.call(route+"/messages/unlock", {"id": root})
    thread_result = member.call(thread_target, thread_payload)
    with sqlite3.connect(database) as db:
        assert db.execute("SELECT thread_id,user_id FROM messages WHERE id=?", (thread_result["id"],)).fetchone() == (root, mid)
    owner.call(route+"/messages/delete", {"id": incoming})
    member.call(thread_target, thread_payload, code=404)


def run(temp):
    directory = Path(temp)
    cert, tls_key, vapid_key = (directory / name for name in ("cert.pem", "smtp.pem", "vapid.pem"))
    subprocess.run(["openssl", "req", "-newkey", "rsa:2048", "-nodes", "-x509", "-days", "1",
                    "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost",
                    "-out", cert, "-keyout", tls_key], check=True, capture_output=True)
    with vapid_key.open("wb") as stream:
        subprocess.run([app, "push-keygen"], stdout=stream, check=True)
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        address = f"127.0.0.1:{listener.getsockname()[1]}"
    base = "http://" + address
    with TLSFixture(cert, tls_key) as smtp:
        Thread(target=smtp.serve_forever, daemon=True).start()
        env = dict(os.environ, BARE_DB=str(directory/"chat.db"), BARE_LISTEN=address,
                   BARE_HOST=address, BARE_ORIGIN=base, BARE_STANDALONE="1",
                   CHAT_UPLOAD_DIR=str(directory/"uploads"), CHAT_BLOB_DIR=str(directory/"objects"),
                   CHAT_UPLOAD_MAX_BYTES="1024", CHAT_VAPID_KEY_FILE=str(vapid_key),
                   CHAT_SMTP_URL=f"smtps://localhost:{smtp.server_address[1]}",
                   CHAT_SMTP_CA_FILE=str(cert), CHAT_MAIL_FROM="notifications@example.test")
        env.pop("CHAT_DEMO", None)
        proc = subprocess.Popen([app, "start"], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            while line := proc.stdout.readline():
                if b"listening" in line:
                    break
            else:
                raise RuntimeError(proc.stderr.read().decode())
            owner, member = Client(base), Client(base)
            owner.register("owner@example.test", "Notification Owner")
            root = owner.call("/state")
            ws = root["workspaces"][0]["id"]
            assert root["upload_max"] == 1024
            name="Design & Research"
            owner.settings(ws,"appearance",{"name":name,"color":"ocean"})
            logo=b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMB/6XBrXcAAAAASUVORK5CYII=")
            owner.call(f"/w/{ws}/icon",logo,mime="image/png")
            channel = owner.call(f"/w/{ws}/state")["channels"][0]["id"]
            route = f"/w/{ws}/c/{channel}"
            owner.call(route+"/media?name=ok.bin",b"x"*1024,mime="application/octet-stream",code=201)
            owner.call(route+"/media?name=large.bin",b"x"*1025,mime="application/octet-stream",code=413)
            invite = owner.settings(ws,"invite",{"email":"member@example.test","role":"member"})["url"]
            member.register("member@example.test", "Tess Member", parse_qs(urlsplit(invite).query)["invite"][0])
            mid = member.call("/state")["me"]["id"]
            key = member.call("/notifications/push")["key"]
            assert len(key) == 87
            secret = urlsafe_b64encode(os.urandom(16)).decode().rstrip("=")
            record = {"endpoint": "https://fcm.googleapis.com/fcm/send/fixture",
                      "keys": {"p256dh": key, "auth": secret}}
            member.call("/notifications/push", dict(record, endpoint="https://fcm.googleapis.com.attacker.invalid/"), code=422)
            member.call("/notifications/push", record)
            test = {"endpoint": record["endpoint"]}
            owner.call("/notifications/push/test", test, code=404)
            member.call("/notifications/push/test", test, csrf=False, code=403)
            with sqlite3.connect(directory/"chat.db") as db:
                db.execute("UPDATE push_subscriptions SET last_test=unixepoch() WHERE user_id=?", (mid,))
            member.call("/notifications/push/test", test, code=429)
            member.call("/notifications/push", {"remove": True, "endpoint": record["endpoint"]})
            member.call("/notifications/push/test", test, code=404)
            helium_endpoint = "https://push.helium.computer/wpush/v2/fixture"
            member.call("/notifications/push", dict(record, endpoint="https://push.helium.computer.attacker.invalid/"), code=422)
            member.call("/notifications/push", dict(record, endpoint=helium_endpoint))
            member.call("/notifications/push", {"remove": True, "endpoint": helium_endpoint})
            member.call("/account/notifications", {"notify":"mentions","email_digest":True,"push":True,
                "digest_time":"00:00","timezone":"UTC","paused_until":0})
            until = int(time.time()) + 35
            member.call("/account/status", {"emoji":"🌴","status":"On vacation","until":until,"snooze":True})
            message = owner.call(route+"/messages/send",{"body":f"Hello @[Tess](user:{mid})"})["id"]
            assert any(row["message_id"] == message for row in member.call("/activity"))
            with sqlite3.connect(directory/"chat.db") as db:
                deadline = time.monotonic() + 35
                while time.monotonic() < deadline:
                    if db.execute("SELECT due FROM digest_due WHERE user_id=?", (mid,)).fetchone() == (until,):
                        break
                    time.sleep(0.25)
                else:
                    raise AssertionError("Digest worker did not defer delivery to the status expiry")
            assert smtp.captured.empty()
            smtp.reject_next.put(True)
            rejected = BytesParser(policy=policy.default).parsebytes(smtp.rejected.get(timeout=50))
            mail = BytesParser(policy=policy.default).parsebytes(smtp.captured.get(timeout=50))
            assert time.time() >= until
            assert mail["To"] == rejected["To"] == "member@example.test"
            assert mail["Subject"] == name+" activity digest"
            assert mail.get_content_type() == "multipart/alternative"
            plain = mail.get_body(preferencelist=("plain",)).get_content()
            html = mail.get_body(preferencelist=("html",)).get_content()
            assert name in plain and "Design &amp; Research" in html
            images={part["Content-ID"]:part.get_payload(decode=True) for part in mail.walk() if part.get_content_maintype()=="image"}
            product_id=re.search(r'src="cid:(product-[0-9a-f]{32}@supersimple.chat)"', html)[1]
            workspace_id=re.search(r'src="cid:(workspace-[0-9a-f]{32}@supersimple.chat)"', html)[1]
            assert images[f"<{workspace_id}>"] == logo
            assert images[f"<{product_id}>"] == (Path(__file__).resolve().parents[1]/"pwa/public/icon-192.png").read_bytes()
            assert {p["Content-ID"] for p in rejected.walk() if p["Content-ID"]}.isdisjoint(images)
            activity = base+f"/app/{root['workspaces'][0]['url_key']}/activity"
            assert "Hi Tess" in plain and "Open Super Simple Chat" in plain and activity in plain
            assert f'href="{activity}"' in html and ">Open Super Simple Chat</a>" in html
            with sqlite3.connect(directory/"chat.db") as db:
                # The earlier snooze check completes a job without delivery. The actual digest retries in place.
                digest = "SELECT id,state,attempts FROM bare_jobs WHERE kind='digest_mail' ORDER BY id DESC LIMIT 1"
                until_row(db, digest, lambda row: row and row[1:] == ("done", 2))
                job_id = db.execute(digest).fetchone()[0]
                db.execute("UPDATE bare_jobs SET state='running',lease_until=0 WHERE id=?", (job_id,))
                db.commit()
                until_row(db, digest, lambda row: row == (job_id, "done", 3))
                assert db.execute("SELECT mail_job_id FROM digest_due WHERE user_id=?", (mid,)).fetchone() == (None,)
            assert smtp.captured.empty()
            verify_push_reply(owner, member, route, mid, directory/"chat.db")
            print("Configured upload limit, Web Push registration and inline replies, and durable TLS digest retries passed")
        finally:
            proc.terminate()
            proc.wait(timeout=10)
            errors = proc.stderr.read().decode()
            if errors:
                print(errors)
            smtp.shutdown()


def until_row(db, statement, predicate, timeout=10):
    deadline = time.monotonic() + timeout
    while True:
        row = db.execute(statement).fetchone()
        if predicate(row):
            return row
        assert time.monotonic() < deadline, row
        time.sleep(.05)


if __name__ == "__main__":
    with TemporaryDirectory(prefix="chat-notifications-") as temp:
        run(temp)
