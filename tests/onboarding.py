"""Exercise the workspace signup, invitations, and password reset with a TLS mail relay."""
from contextlib import contextmanager
from email import policy
from email.parser import BytesParser
from hashlib import sha256
import os
from pathlib import Path
import re
import socket
import sqlite3
import subprocess
import time
from tempfile import TemporaryDirectory
from threading import Thread

from http_flows import Client, app
from notification_delivery import TLSFixture, until_row


def signup_links(client, workspace):
    return client.call(f"/w/{workspace}/insights/settings?data=1&tab=signup")["signup_links"]


def link_key(link):
    return link["url"].split("?join=")[1]


@contextmanager
def running(env):
    proc = subprocess.Popen([app,"start"],env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    try:
        while line := proc.stdout.readline():
            if b"listening" in line:
                break
        else:
            raise RuntimeError(proc.stderr.read().decode())
        yield
    finally:
        proc.terminate()
        proc.wait(timeout=10)
        print(proc.stderr.read().decode(),end="")


def exercise(directory):
    certificate, tls_key = (directory / name for name in ("cert.pem", "smtp.pem"))
    subprocess.run(["openssl", "req", "-newkey", "rsa:2048", "-nodes", "-x509", "-days", "1",
                    "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost",
                    "-out", certificate, "-keyout", tls_key], check=True, capture_output=True)
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        address = f"127.0.0.1:{listener.getsockname()[1]}"
    base = "http://" + address
    with TLSFixture(certificate, tls_key) as smtp:
        Thread(target=smtp.serve_forever, daemon=True).start()
        env = dict(os.environ, BARE_DB=str(directory / "chat.db"), BARE_LISTEN=address, BARE_HOST=address,
                   BARE_ORIGIN=base, BARE_STANDALONE="1", CHAT_UPLOAD_DIR=str(directory / "uploads"),
                   CHAT_BLOB_DIR=str(directory / "objects"), CHAT_SMTP_URL=f"smtps://localhost:{smtp.server_address[1]}",
                   CHAT_SMTP_CA_FILE=str(certificate), CHAT_MAIL_FROM="notifications@example.test",
                   CHAT_SSO_ISSUER="https://accounts.google.com", CHAT_SSO_KEY="fixture-broker-key-with-adequate-length")
        for opt in ("CHAT_DEMO", "CHAT_OPEN_SIGNUP", "SSC_DEMO", "SSC_OPEN_SIGNUP"):
            env.pop(opt,None)
        with running(env):
            owner, member, visitor = Client(base), Client(base), Client(base)
            assert b"Create account" in visitor.call("/login")
            owner.register("owner@example.test","Owner")
            workspace = owner.call("/state")["workspaces"][0]
            ws, key = workspace["id"],workspace["url_key"]
            settings = f"/w/{ws}/settings"
            page = visitor.call("/login")
            assert b"Continue with Google" in page
            assert b'data-intent="login"' in page and b'data-can-join="1"' in page
            assert b'data-intent="request-reset"' in visitor.call("/login?view=forgot")
            assert b'data-intent="use-invite"' in visitor.call("/login?view=signup")
            assert b"Signup is closed" in visitor.call(f"/login?join={key}")
            assert b"Paste the invitation" in visitor.call("/login?view=invite")
            owner.settings(ws,"signup-policy",{"mode":"domain","domain":"@EXAMPLE.TEST"})
            assert b"Signup is closed" in visitor.call(f"/login?join={key}")
            key = link_key(signup_links(owner,ws)[0])
            denied = {"email":"intruder@sub.example.test","join":key}
            assert b"Send confirmation link" in visitor.call(f"/login?join={key}")
            smtp.reject_next.put(True)
            assert visitor.call("/authenticate/request-join",denied) == visitor.call(
                "/authenticate/request-join",{"email":"new@example.test","join":key})
            rejected = BytesParser(policy=policy.default).parsebytes(smtp.rejected.get(timeout=10))
            assert rejected["To"] == "new@example.test"
            message = take_mail(smtp,"new@example.test","Confirm your email for My workspace")
            verify = re.search(r"/login\?verify=([a-f0-9]{64})",message)[1]
            assert b"Create account" in member.call(f"/login?verify={verify}")
            member.call("/authenticate/register",{"name":"Someone else","email":"other@example.test",
                    "password":"chat-test-pwd","verify":verify},code=422)
            member.call("/authenticate/register",{"name":"New teammate","email":"new@example.test",
                    "password":"chat-test-pwd","verify":verify})
            member.session()
            assert member.call("/state")["workspaces"][0]["id"] == ws
            assert member.call(f"/w/{ws}/state")["channels"]
            member.call(settings+"/signup-policy",{"mode":"invite"},code=403)

            # A matching rule must still be active when the signup link is redeemed.
            owner.settings(ws,"signup-policy",{"mode":"list","emails":" approved@other.test\n"})
            visitor.call("/authenticate/request-join",{"email":"approved@other.test","join":key})
            message = take_mail(smtp,"approved@other.test","Confirm your email for My workspace")
            obsolete = re.search(r"/login\?verify=([a-f0-9]{64})",message)[1]
            owner.settings(ws,"signup-policy",{"mode":"invite"})
            visitor.call("/authenticate/register",{"name":"Obsolete","email":"approved@other.test",
                "password":"chat-test-pwd","verify":obsolete},code=422)

            smtp.reject_next.put(True)
            invite = owner.settings(ws,"invite",{"email":"old@other.test","role":"member","send_mail":True})
            assert invite["mail_status"] == "queued"
            rejected = BytesParser(policy=policy.default).parsebytes(smtp.rejected.get(timeout=10))
            assert rejected["To"] == "old@other.test"
            message = take_mail(smtp,"old@other.test","Owner invited you to My workspace")
            mailed = "/login?invite=" + re.search(r"/login\?invite=([a-f0-9]{64})",message)[1]
            assert mailed != invite["url"]
            assert b"old@other.test" in visitor.call(mailed)
            with sqlite3.connect(directory / "chat.db") as db:
                original_id = db.execute("SELECT invite_id FROM invitations WHERE email='old@other.test'").fetchone()[0]
                assert db.execute("SELECT payload FROM bare_jobs WHERE kind='invitation_mail'").fetchall() == [(original_id,)]
            deadline = time.monotonic() + 2
            while b"Emailed" not in (permission_page := owner.call(f"/w/{ws}/members/invites?fragment=1")):
                assert time.monotonic() < deadline
                time.sleep(.05)
            assert original_id.encode() in permission_page and b"Emailed" in permission_page
            edited = owner.settings(ws,"invite-edit",{"invite_id":original_id,"email":"edited@other.test","role":"member"})
            assert b"was revoked" in visitor.call(invite["url"])
            assert b"was revoked" in visitor.call(mailed)
            assert b"edited@other.test" in visitor.call(edited["url"])
            with sqlite3.connect(directory / "chat.db") as db:
                new_id = db.execute("SELECT invite_id FROM invitations WHERE email='edited@other.test'").fetchone()[0]
            member.call(settings+"/invite-revoke",{"invite_id":new_id},code=403)
            owner.settings(ws,"invite-revoke",{"invite_id":new_id})
            assert b"was revoked" in visitor.call(edited["url"])

            denied_google = {"X-Chat-Broker-Key":env["CHAT_SSO_KEY"],"X-Chat-SSO-Subject":"stable-subject",
                "X-Chat-SSO-Email":"verified@other.test","X-Chat-SSO-Email-Verified":"true"}
            visitor.call("/auth/sso",headers=denied_google,code=403)
            google_email = "verified@example.test"
            owner.settings(ws,"signup-policy",{"mode":"list","emails":google_email})
            trusted = dict(denied_google, **{"X-Chat-SSO-Email":google_email,"X-Chat-SSO-Hosted-Domain":"example.test"})
            visitor.call(f"/auth/sso?join={key}",headers=dict(trusted,**{"X-Chat-SSO-Email-Verified":"false"}),code=403)
            visitor.call(f"/auth/sso?join={key}",headers=trusted)
            assert visitor.call("/state")["workspaces"][0]["id"] == ws

            gmail = Client(base)
            copied = owner.settings(ws,"invite",{"email":"Invited.Gmail+team@gmail.com","role":"member","send_mail":True})
            message = take_mail(smtp,"Invited.Gmail+team@gmail.com","Owner invited you to My workspace")
            code = re.search(r"/login\?invite=([a-f0-9]{64})",message)[1]
            login = gmail.call(f"/login?invite={code}")
            callback = "/auth/sso?invitation=" + re.search(rb"%3Finvitation%3D([a-f0-9]{32})",login)[1].decode()
            gmail_headers = dict(denied_google, **{"X-Chat-SSO-Subject":"gmail-subject",
                "X-Chat-SSO-Email":"another@gmail.com", "X-Chat-SSO-Email-Verified":"true"})
            gmail.call(callback,headers=gmail_headers,code=403)
            gmail_headers["X-Chat-SSO-Email"] = "invitedgmail@gmail.com"
            gmail.call(callback,headers=gmail_headers)
            assert gmail.call("/state")["workspaces"][0]["id"] == ws
            assert b"was revoked" in Client(base).call(copied["url"])
            assert b"was revoked" in Client(base).call(f"/login?invite={code}")

            gmail_by_rule = Client(base)
            owner.settings(ws,"signup-policy",{"mode":"list","emails":"other.member+team@gmail.com"})
            gmail_by_rule.call(f"/auth/sso?join={key}",headers=dict(gmail_headers,**{
                "X-Chat-SSO-Email":"othermember@gmail.com","X-Chat-SSO-Subject":"other-gmail-subject"}))
            assert gmail_by_rule.call("/state")["workspaces"][0]["id"] == ws

            resetter = Client(base)
            assert resetter.call("/authenticate/request-reset", {"email":"missing@other.test"}) == resetter.call(
                "/authenticate/request-reset", {"email":"new@example.test"})
            message = take_mail(smtp,"new@example.test","Reset your Super Simple Chat password")
            reset = re.search(r"/login\?reset=([a-f0-9]{64})",message)[1]
            assert b"Set a new password" in resetter.call(f"/login?reset={reset}")
            password = "another-test-password"
            fields = {"reset":reset,"password":password,"confirm":password}
            resetter.call("/authenticate/reset",fields)
            resetter.call("/authenticate/reset",fields,code=422)
            member.call("/state",code=401)
            resetter.call("/authenticate/login",{"email":"new@example.test","password":"chat-test-pwd"},code=401)
            resetter.call("/authenticate/login",{"email":"new@example.test","password":password})
            resetter.session()
            public_community(owner,member,base,ws,smtp,denied_google)
            assert smtp.captured.empty()
            print("Workspace signup rules, public verification, MIME invitations, trusted Google claims and password reset passed")
        mail_recovery(env, smtp, owner, ws, base)
        smtp.shutdown()


def mail_recovery(env, smtp, owner, workspace, base):
    jobs = "SELECT id,kind,state,attempts,max_attempts FROM bare_jobs WHERE id IN "
    job_for = "SELECT id FROM bare_jobs WHERE payload=? AND kind=?"
    with running(dict(env, SSC_RESTORE_DRILL="1")), sqlite3.connect(env["BARE_DB"]) as db:
        # Enqueue through HTTP while workers are stopped, then restart with the relay unconfigured.
        for email in ("retry@other.test", "failed@other.test"):
            assert owner.settings(workspace,"invite",{"email":email,"role":"member","send_mail":True})["mail_status"] == "queued"
        Client(base).call("/authenticate/request-reset", {"email":"owner@example.test"})
        request_id, = db.execute("SELECT id FROM account_mail_requests WHERE email='owner@example.test'").fetchone()
        retry_id, failed_id = [db.execute("SELECT invite_id FROM invitations WHERE email=?", (email,)).fetchone()[0]
                               for email in ("retry@other.test", "failed@other.test")]
        account_job, = db.execute(job_for, (request_id, "account_mail")).fetchone()
        retry_job, = db.execute(job_for, (retry_id, "invitation_mail")).fetchone()
        failed_job, = db.execute(job_for, (failed_id, "invitation_mail")).fetchone()
        db.execute("UPDATE bare_jobs SET max_attempts=1 WHERE id=?", (failed_job,))
        tracked = jobs + f"({account_job},{retry_job}) ORDER BY kind"
        assert [row[2:] for row in db.execute(tracked)] == [("pending", 0, 9), ("pending", 0, 13)]
        assert smtp.captured.empty()

    offline = {key: value for key, value in env.items() if key not in ("CHAT_SMTP_URL", "SSC_SMTP_URL")}
    with running(offline), sqlite3.connect(env["BARE_DB"]) as db:
        for job in (account_job, retry_job):
            until_row(db, jobs + f"({job})", lambda row: row and row[2] == "pending" and row[3] >= 1)
        until_row(db, jobs + f"({failed_job})", lambda row: row and row[2:] == ("failed", 1, 1))
        assert db.execute("SELECT mail_status FROM invitations WHERE invite_id=?", (failed_id,)).fetchone() == ("failed",)
        assert db.execute("SELECT 1 FROM account_mail_requests WHERE id=?", (request_id,)).fetchone() == (1,)
        assert smtp.captured.empty()

    with running(env), sqlite3.connect(env["BARE_DB"]) as db:
        visitor = Client(base)
        notices = {"owner@example.test": (r"/login\?reset=[a-f0-9]{64}", b"Set a new password"),
                   "retry@other.test": (r"/login\?invite=[a-f0-9]{64}", b"retry@other.test")}
        for _ in range(len(notices)):
            message = BytesParser(policy=policy.default).parsebytes(smtp.captured.get(timeout=25))
            pattern, expected = notices.pop(str(message["To"]))
            url = re.search(pattern, message.get_body(preferencelist=("plain",)).get_content())[0]
            assert expected in visitor.call(url)
        assert not notices
        for job in (account_job, retry_job):
            _, _, _, attempts, _ = until_row(db, jobs + f"({job})", lambda row: row and row[2] == "done")
            db.execute("UPDATE bare_jobs SET state='running',lease_until=0 WHERE id=?", (job,))
            db.commit()
            until_row(db, jobs + f"({job})", lambda row: row and row[2:4] == ("done", attempts + 1))
        assert smtp.captured.empty()
        print("Invitation and password-reset jobs survive restart, missing SMTP configuration, and lease recovery")


def take_mail(smtp, address, subject):
    message = BytesParser(policy=policy.default).parsebytes(smtp.captured.get(timeout=25))
    assert message["To"] == address
    assert message["Subject"] == subject
    assert message.get_content_type() == "multipart/alternative"
    html = message.get_body(preferencelist=("html",)).get_content()
    plain = message.get_body(preferencelist=("plain",)).get_content()
    assert "Super Simple Chat" in html and "Super Simple Chat" in plain
    product_id=re.search(r'src="cid:(product-[0-9a-f]{32}@supersimple.chat)"', html)[1]
    assert any(part["Content-ID"]==f"<{product_id}>" for part in message.walk())
    if subject.startswith("Reset "):
        assert "<small>Workspace</small>" not in html
    else:
        assert "<small>Workspace</small>" in html
    app_url = re.search(r"Open Super Simple Chat\r?\n(http://127\.0\.0\.1:[0-9]+/)\r?\n",plain)[1]
    assert f'href="{app_url}"' in html and ">Open Super Simple Chat</a>" in html
    return plain


def public_community(owner, member, base, private_ws, smtp, broker):
    community = owner.settings(private_ws,"workspace",{"name":"Community"})["id"]
    endpoint = f"/w/{community}"
    assert owner.call(endpoint+"/insights/settings")["workspace"][0]["inactive_member_days"] == 0
    owner.settings(community,"signup-policy",{"mode":"public"})
    primary = signup_links(owner,community)[0]
    key = link_key(primary)
    secondary_id = owner.settings(community,"signup-link-create",{"name":"Conference"})["id"]
    secondary = signup_links(owner,community)[1]
    assert secondary["id"] == secondary_id and secondary["name"] == "Conference"
    assert link_key(secondary) != key
    assert owner.call(endpoint+"/insights/settings?data=1&tab=people")["signup_links"] == [primary, secondary]
    assert "signup_links" not in owner.call(endpoint+"/insights/settings?data=1&tab=members")
    owner.settings(private_ws,"signup-link-revoke",{"id":secondary_id},code=422)
    owner.settings(community,"inactive-members",{"days":30})
    assert b"Save inactivity period" in owner.call(endpoint+"/insights/settings?fragment=1&tab=data")
    settings = owner.call(endpoint+"/insights/settings?data=1")["workspace"][0]
    assert settings["signup_mode"] == "public" and settings["inactive_member_days"] == 30
    owner.settings(community,"inactive-members",{},code=422)
    owner.settings(community,"inactive-members",{"days":-1},code=422)

    newcomer = Client(base)
    page = newcomer.call(f"/login?join={key}")
    assert b"Send confirmation link" in page and b"Continue with Google" not in page
    email = "visitor@public.test"
    fields = {"name":"New community member","email":email,"password":"chat-test-pwd"}
    newcomer.call("/authenticate/register",fields,code=422)
    newcomer.call("/authenticate/request-join",{"email":email,"join":key})
    mail = take_mail(smtp,email,"Confirm your email for Community")
    verify = re.search(r"/login\?verify=([a-f0-9]{64})",mail)[1]
    assert newcomer.call("/authenticate/register",dict(fields,verify=verify)) == {"ok":True}
    newcomer.session()
    assert [(row["id"],row["role"]) for row in newcomer.call("/state")["workspaces"]] == [(community,"member")]
    newcomer.call(f"/w/{private_ws}/state",code=403)
    newcomer.settings(community,"inactive-members",{"days":0},code=403)
    newcomer.settings(community,"signup-policy",{"mode":"invite"},code=403)
    newcomer.settings(community,"signup-link-create",{"name":"Unauthorized"},code=403)
    newcomer.settings(community,"signup-link-regenerate",{"id":secondary_id},code=403)
    newcomer.call(endpoint+"/insights/settings?data=1&tab=people",code=403)
    newcomer.call(endpoint+"/insights/settings?data=1&tab=signup",code=403)

    google = Client(base)
    gmail = "publicvisitor@gmail.com"
    claims = dict(broker,**{"X-Chat-SSO-Subject":"public-visitor","X-Chat-SSO-Email":gmail})
    google.call(f"/auth/sso?join={key}",headers=claims,code=403)
    google.call("/authenticate/request-join",{"email":gmail,"join":key})
    mail = take_mail(smtp,gmail,"Confirm your email for Community")
    verify = re.search(r"/login\?verify=([a-f0-9]{64})",mail)[1]
    digest = sha256(verify.encode()).hexdigest()
    link = f"/auth/sso?verify={digest}"
    assert ("%3Fverify%3D"+digest).encode() in google.call(f"/login?verify={verify}")
    Client(base).call(link,headers=claims,code=403)
    google.call(link,headers=dict(claims,**{"X-Chat-SSO-Email":"different@gmail.com"}),code=403)
    google.call(link,headers=dict(claims,**{"X-Chat-SSO-Email-Verified":"false"}),code=403)
    google.call(link,headers=claims)
    assert [(row["id"],row["role"]) for row in google.call("/state")["workspaces"]] == [(community,"member")]
    google.call(link,headers=claims,code=403)

    existing_email = "new@example.test"
    member.call("/authenticate/request-join",{"email":existing_email,"join":key})
    mail = take_mail(smtp,existing_email,"Confirm your email for Community")
    verify = re.search(r"/login\?verify=([a-f0-9]{64})",mail)[1]
    owner.settings(community,"signup-policy",{"mode":"invite"})
    assert b"was revoked" in member.call(f"/login?verify={verify}")
    owner.settings(community,"signup-policy",{"mode":"public"})
    member.call("/authenticate/login",{"email":existing_email,"password":"another-test-password","verify":verify},code=401)

    visitor = Client(base)
    suspended = "suspended@public.test"
    retained = "retained@public.test"
    mailed = {}
    for address, link in ((suspended, secondary), (retained, primary)):
        visitor.call("/authenticate/request-join",{"email":address,"join":link_key(link)})
        message = take_mail(smtp,address,"Confirm your email for Community")
        mailed[address] = re.search(r"/login\?verify=([a-f0-9]{64})",message)[1]
    verify_url = f"/login?verify={mailed[suspended]}"
    assert b"Create account" in visitor.call(verify_url)
    owner.settings(community,"signup-link-revoke",{"id":secondary_id})
    assert b"Signup is closed" in visitor.call(secondary["url"])
    assert b"was revoked" in visitor.call(verify_url)
    visitor.call("/authenticate/register",dict(fields,email=suspended,verify=mailed[suspended]),code=422)
    person = Client(base)
    person.call("/authenticate/register",dict(fields,email=retained,verify=mailed[retained]))
    assert newcomer.call("/state")["workspaces"][0]["id"] == community

    owner.settings(community,"signup-link-regenerate",{"id":secondary_id})
    replacement = signup_links(owner,community)[1]
    assert replacement["id"] == secondary_id and replacement["revoked"] == 0 and replacement["url"] != secondary["url"]
    assert b"Send confirmation link" in visitor.call(replacement["url"])
    assert b"Signup is closed" in visitor.call(secondary["url"])
    assert b"was revoked" in visitor.call(verify_url)
    visitor.call("/authenticate/request-join",{"email":suspended,"join":link_key(replacement)})
    mail = take_mail(smtp,suspended,"Confirm your email for Community")
    verify = re.search(r"/login\?verify=([a-f0-9]{64})",mail)[1]
    owner.settings(community,"signup-link-regenerate",{"id":secondary_id})
    assert b"Signup is closed" in visitor.call(replacement["url"])
    assert b"was revoked" in visitor.call(f"/login?verify={verify}")
    assert b"Send confirmation link" in visitor.call(primary["url"])


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ssc-onboarding-") as directory:
        exercise(Path(directory))
