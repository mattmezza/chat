"""Exercise Chat over a real socket and disposable SQLite database."""
import io
import json
import os
from pathlib import Path
import re
import socket
import sqlite3
import subprocess
from tempfile import TemporaryDirectory
import time
from urllib import error, request, parse
from http.cookiejar import CookieJar
import zipfile

app = Path(os.environ.get("CHAT_TEST_APP", "build/app")).resolve()
key = "chat-fixture-key-with-more-than-32-characters"

class Client:
    def __init__(self, base):
        self.base = base
        self.csrf = None
        self.http = request.build_opener(request.HTTPCookieProcessor(CookieJar()))

    def call(self, route, data=None, *, code=200, mime="application/json", headers=None, csrf=True, origin=True):
        merged = dict(headers or {})
        if data is not None:
            merged["Content-Type"] = mime
            if origin:
                merged["Origin"] = self.base
            if csrf and self.csrf:
                merged["X-CSRF-Token"] = self.csrf
            if not isinstance(data, bytes):
                data = json.dumps(data).encode()
        req = request.Request(self.base+route, data=data, headers=merged)
        try:
            response = self.http.open(req, timeout=15)
        except error.HTTPError as failure:
            response = failure
        with response:
            body = response.read()
            assert response.status == code, (route, response.status, code, body[:1200])
            if response.headers.get_content_type() == "application/json":
                return json.loads(body)
            return body

    def session(self):
        html = self.call("/")
        match = re.search(rb'<meta name="csrf-token" content="([a-f0-9]{64})">', html)
        assert match, html[:450]
        self.csrf = match.group(1).decode()

    def register(self, email, name, invite=""):
        self.call("/authenticate/register", {"email":email, "name":name, "password":"chat-test-pwd", "invite":invite})
        self.session()

    def settings(self, ws, action, data, **kwargs):
        return self.call(f"/w/{ws}/settings/{action}", data, **kwargs)

def fixture(owner_email, guest_email):
    contents = {
        "users.json":[{"id":"U123","real_name":"Owner","profile":{"email":owner_email}},
                      {"id":"U456","real_name":"Guest","profile":{"email":guest_email}}],
        "channels.json":[{"id":"C001","name":"imported","topic":{"value":"Migration sample"}}],
        "groups.json":[{"id":"G123","name":"imported-private","members":["U123"]}],
        "dms.json":[{"id":"D001","members":["U123","U456"]},{"id":"D002","members":["U123","U555"]}],
        "D001/2025-01-02.json":[{"type":"message","user":"U123","ts":"1735780983.1","text":"Imported DM"}],
        "D002/2025-01-02.json":[{"type":"message","user":"U123","ts":"1735780999.1","text":"Unmapped and skipped"}],
        "G123/2025-01-02.json":[{"type":"message","user":"U123","ts":"1735781000.1","text":"Private import"}],
        "imported/2025-01-03.json":[{"type":"message","user":"U456","ts":"1735867383.1","thread_ts":"1735780983.1","text":"Imported reply"}],
        "imported/2025-01-02.json":[{"type":"message","user":"U123","ts":"1735780983.1","text":"Imported root <https://example.test|Link>",
                                    "files":[{"name":"Attachment","permalink":"https://example.test/attachment"}]}],
    }
    result = io.BytesIO()
    with zipfile.ZipFile(result,"w",compression=zipfile.ZIP_DEFLATED) as archive:
        for name,data in contents.items():
            archive.writestr(name,json.dumps(data))
    return result.getvalue()

def run(base, database):
    owner, member, guest, sso, outsider = (Client(base) for _ in range(5))
    assert owner.call("/health/ready") == {"status":"ready"}
    owner.register("owner@example.test", "Owner One")
    root = owner.call("/state")
    ws = root["workspaces"][0]["id"]
    endpoint = f"/w/{ws}"
    general = owner.call(endpoint+"/state")["channels"][0]["id"]
    private = owner.settings(ws,"channel",{"name":"private","topic":"Restricted","private":True})["id"]
    invitation = owner.settings(ws,"invite",{"email":"member@example.test","role":"member"})["url"]
    token = parse.parse_qs(parse.urlsplit(invitation).query)["invite"][0]
    member.register("member@example.test","Member Two",token)
    mid = member.call("/state")["me"]["id"]
    invitation = owner.settings(ws,"invite",{"email":"guest@example.test","role":"guest","channel":general})["url"]
    guest.register("guest@example.test","Guest Three",parse.parse_qs(parse.urlsplit(invitation).query)["invite"][0])
    gid = guest.call("/state")["me"]["id"]
    assert len(guest.call(endpoint+"/state")["channels"]) == 1
    guest.call(f"{endpoint}/c/{private}/timeline",code=404)
    member.call(f"{endpoint}/c/{private}/timeline",code=404)
    outsider.call(endpoint+"/state",code=401)
    member.settings(ws,"retention",{"days":1},code=403)
    member.settings(ws,"channel",{"name":"member-lab","topic":""})
    guest.settings(ws,"channel",{"name":"guest-lab"},code=403)
    owner.call(f"{endpoint}/c/{private}/details/add",{"user":mid})
    owner.call(f"{endpoint}/c/{private}/details/manager",{"user":mid,"manager":True})
    member.call(f"{endpoint}/c/{private}/insights/channel")
    assert "channels" not in member.call(f"{endpoint}/c/{private}/insights/channel")
    group_id=owner.settings(ws,"group",{"name":"team"})["id"]
    owner.settings(ws,"group-member",{"id":group_id,"user":mid})
    section=owner.settings(ws,"section",{"name":"Projects"})["id"]
    owner.settings(ws,"place",{"id":section,"channel":general})
    assert owner.call(endpoint+"/state")["placements"] == [{"section_id":section,"channel_id":general}]
    dm=owner.settings(ws,"dm",{"user":mid})["id"]
    guest.call(f"{endpoint}/c/{dm}/timeline",code=404)
    member.call(f"{endpoint}/c/{dm}/timeline")
    recents="/recent-chats?"+parse.urlencode({"channels":json.dumps([dm,private,general])})
    assert [int(i) for i in re.findall(rb'data-channel="(\d+)"', owner.call(recents))] == [dm,private,general]
    assert [int(i) for i in re.findall(rb'data-channel="(\d+)"', guest.call(recents))] == [general]
    outsider.call(recents,code=401)
    owner.call("/recent-chats?channels=broken",code=400)

    chat=f"{endpoint}/c/{general}"
    owner.call(chat+"/messages/send",{"body":"Should fail CSRF"},csrf=False,code=403)
    original=owner.call(chat+"/messages/send",{"body":"First **formatted** message https://example.test","nonce":"example"})["id"]
    assert owner.call(chat+"/messages/send",{"body":"First **formatted** message https://example.test","nonce":"example"})["id"]==original
    quote=member.call(chat+"/messages/send",{"body":"Quoting this", "quote":original})["id"]
    member.call(chat+"/messages/send",{"body":"Reply in thread","thread":original})
    owner.call(chat+"/messages/reaction",{"id":original,"emoji":"🔥"})
    owner.call(chat+"/messages/save",{"id":quote})
    assert owner.call(endpoint+"/insights/saved")["messages"][0]["id"]==quote
    assert owner.call(endpoint+"/insights/threads")["messages"][0]["id"]==original
    timeline=owner.call(chat+"/timeline")
    assert b"<strong>formatted</strong>" in timeline and b"<blockquote>" in timeline and b"1 reply" in timeline
    assert b"Reply in thread" in owner.call(chat+f"/timeline?thread={original}")
    assert owner.call(endpoint+"/insights/search?q=formatted")["messages"][0]["id"]==original
    member.call(chat+"/messages/edit",{"id":original,"body":"Not allowed"},code=403)

    channel_media=owner.call(chat+"/media?name=sample.webm&caption=Voice",b"recording-data",mime="audio/webm",code=201)["id"]
    assert b"<audio" in owner.call(chat+"/timeline")
    output=owner.call(endpoint+"/export")
    with zipfile.ZipFile(io.BytesIO(output)) as exported:
        assert "manifest.json" in exported.namelist()
        manifest=json.loads(exported.read("manifest.json"))
        assert manifest["format"]=="chat-export-v1"
        files=json.loads(exported.read(f"channels/{general}/attachments.json"))
        asset=next(file for file in files if file["message_id"]==channel_media)
        assert exported.read(f"attachments/{asset['id']}")==b"recording-data"
    assert guest.call(f"/files/{asset['id']}",headers={"Range":"bytes=0-8"},code=206)==b"recording"
    assert b"Owner One" in timeline

    inbound=owner.settings(ws,"integration",{"name":"Automation","kind":"inbound","channel":general})
    hook_post={"text":"From an automation","nonce":"retry-test"}
    headers={"Authorization":"Bearer "+inbound["token"]}
    sent=owner.call("/hooks/messages",hook_post,headers=headers,code=201)
    assert owner.call("/hooks/messages",hook_post,headers=headers,code=201)==sent
    assert outsider.call("/hooks/messages",hook_post,headers=headers,code=201,origin=False)==sent
    owner.settings(ws,"integration-toggle",{"id":inbound["id"],"enabled":False})
    owner.call("/hooks/messages",{"text":"Should fail"},headers={"Authorization":"Bearer "+inbound["token"]},code=401)

    imported=owner.call(endpoint+"/import",fixture("owner@example.test","guest@example.test"),mime="application/zip")
    assert imported == {"messages":4,"skipped":1}, imported
    again=owner.call(endpoint+"/import",fixture("owner@example.test","guest@example.test"),mime="application/zip")
    assert again["messages"]==0, again
    channels=owner.call(endpoint+"/state")["channels"]
    imported_id=next(c["id"] for c in channels if c["name"]=="imported")
    assert b"Imported root" in owner.call(f"{endpoint}/c/{imported_id}/timeline")
    assert b"1 reply" in owner.call(f"{endpoint}/c/{imported_id}/timeline")
    dm_id=next(c["id"] for c in channels if c["kind"]=="dm" and c["name"]=="Guest Three")
    assert b"Imported DM" in guest.call(f"{endpoint}/c/{dm_id}/timeline")
    member.call(f"{endpoint}/c/{dm_id}/timeline",code=404)

    for i in range(43):
        owner.call(chat+"/messages/send",{"body":f"History entry {i}"})
    latest=owner.call(chat+"/timeline")
    before=re.search(rb'data-before="(\d+)"',latest)
    assert before and b"History entry 0<" not in latest
    older=owner.call(chat+"/timeline?before="+before.group(1).decode())
    assert b"History entry 0<" in older
    assert owner.call(endpoint+"/insights/workspace")["summary"][0]["bytes"] == len(b"recording-data")
    assert owner.call(endpoint+"/insights/organization")["workspaces"][0]["seats"] == 2
    assert owner.call(endpoint+f"/members/group?target={group_id}")["members"][0]["id"]==mid
    guest.call(endpoint+"/insights/audit",code=403)
    assert any(row["action"]=="slack.imported" for row in owner.call(endpoint+"/insights/audit")["events"])
    second=owner.settings(ws,"workspace",{"name":"Second workspace"})["id"]
    assert second != ws
    member.call(f"/w/{second}/state",code=403)

    with sqlite3.connect(database) as conn:
        conn.executemany("INSERT INTO channels(workspace_id,name,kind) VALUES(?,?,'public')",
                         ((second,f"pagination-{index}") for index in range(275)))
    initial=owner.call(f"/w/{second}/state")
    assert len(initial["channels"])==250 and initial["next_channel"]
    remainder=owner.call(f"/w/{second}/state?channels=1&after={initial['next_channel']}")
    assert len(remainder["channels"])==26 and not remainder["next_channel"]

    owner.settings(ws,"invite",{"email":"sso@example.test","role":"member"})
    sso.call("/auth/sso",code=401)
    headers={"X-Chat-Broker-Key":key,"X-Chat-SSO-Email":"sso@example.test","X-Chat-SSO-Subject":"dex-user-stable"}
    sso.call("/auth/sso",headers=headers)
    sso.session()
    sso_id=sso.call("/state")["me"]["id"]
    assert sso.call("/state")["me"]["email"]=="sso@example.test"
    owner_id=root["me"]["id"]
    group_dm=member.settings(ws,"dm",{"users":[owner_id,sso_id]})["id"]
    assert owner.settings(ws,"dm",{"users":[sso_id,mid]})["id"]==group_dm
    assert owner.settings(ws,"dm",{"users":[mid,sso_id]})["id"]==group_dm
    owner.settings(ws,"dm",{"users":[sso_id,sso_id]},code=422)
    owner.settings(ws,"dm",{"users":[mid,gid]},code=403)
    group_url=f"{endpoint}/c/{group_dm}"
    owner.call(group_url+"/messages/send",{"body":"Private group fixture"})
    details=sso.call(group_url+"/details/details")
    assert details["member_count"]==3 and details["can_convert"]
    guest.call(group_url+"/timeline",code=404)
    sso.call(group_url+"/details/convert",{"name":"planning-group"})
    assert b"Private group fixture" in member.call(group_url+"/timeline")
    assert b"converted to a private channel" in member.call(group_url+"/timeline")
    assert owner.settings(ws,"dm",{"users":[mid,sso_id]})["id"]!=group_dm
    browser_dm=next(c for c in member.call(endpoint+"/state")["channels"] if c["id"]==group_dm)
    assert browser_dm["kind"]=="private" and browser_dm["name"]=="planning-group"
    admin_invite=owner.settings(ws,"invite",{"email":"admin@example.test","role":"admin"})["url"]
    unrelated_admin=Client(base)
    unrelated_admin.register("admin@example.test","Unrelated admin",parse.parse_qs(parse.urlsplit(admin_invite).query)["invite"][0])
    unrelated_admin.call(group_url+"/timeline",code=404)
    unrelated_admin.settings(ws,"integration",{"channel":group_dm,"name":"Outside integration","kind":"inbound"},code=403)
    assert all(row["id"]!=group_dm for row in unrelated_admin.call(endpoint+"/insights/workspace")["channels"])
    assert not unrelated_admin.call(endpoint+"/insights/search?q=Private%20group%20fixture")["messages"]
    assert all(row["id"]!=group_dm for row in unrelated_admin.call(endpoint+"/state")["channels"])


    room=owner.call(chat+"/meeting/start",{"peer":"a"*32,"mode":"voice"})["room"]
    member.call(chat+"/meeting/join",{"room":room,"peer":"b"*32})
    member.call(chat+"/meeting/signal",{"room":room,"peer":"b"*32,"kind":"stroke","target":"*","payload":{"screen":"b"*32,"points":[0,0,1,1]}})
    data=owner.call(chat+f"/meeting/poll?room={room}&peer={'a'*32}&after=0")
    assert len(data["peers"])==1 and data["signals"][0]["kind"]=="stroke"
    guest.call(chat+f"/meeting/poll?room={room}&peer={'a'*32}",code=404)
    owner.call(chat+"/meeting/end",{"room":room,"peer":"a"*32})
    assert member.call(chat+f"/meeting/poll?room={room}&peer={'b'*32}")["active"]==0

    owner.settings(ws,"retention",{"days":1})
    assert b"Imported root" not in owner.call(f"{endpoint}/c/{imported_id}/timeline")
    assert any(row["action"]=="retention.applied" for row in owner.call(endpoint+"/insights/audit")["events"])
    with sqlite3.connect(database) as conn:
        conn.execute("INSERT INTO users(email,name,initials) VALUES('last@example.test','Zola Zebra','ZZ')")
        last=conn.execute("SELECT max(id) FROM users").fetchone()[0]
        conn.executemany("INSERT INTO users(email,name,initials) VALUES(?,?,'TM')",
                         ((f"bulk-{i}@example.test", f"Bulk Member {i:04d}") for i in range(1200)))
        conn.execute("INSERT INTO members(workspace_id,user_id,role) SELECT ?,id,'member' FROM users WHERE id>=?",(ws,last))
        conn.execute("INSERT INTO channel_members(channel_id,user_id) SELECT ?,user_id FROM members WHERE workspace_id=? AND user_id>=?",(general,ws,last))
        conn.execute("INSERT INTO group_members(group_id,user_id) SELECT ?,user_id FROM members WHERE workspace_id=? AND user_id>=?",(group_id,ws,last))
    state=owner.call(endpoint+"/state")
    assert "people" not in state
    base_settings=owner.call(endpoint+"/insights/settings")
    assert not ({"members","groups","invitations"} & base_settings.keys())
    assert len(owner.call(chat+"/details/details")["members"])<=6
    for view in ("people","dm","permissions","storage","channel","group"):
        target=general if view=="channel" else group_id
        route=endpoint+f"/members/{view}?target={target}"
        first=owner.call(route)
        assert len(first["members"])==40 and first["next"]
        following=owner.call(route+f"&after={first['next']}")
        assert following["members"][0]["id"]>first["members"][-1]["id"]
        assert owner.call(route+"&q=zola")["members"][0]["id"]==last
    assert not owner.call(endpoint+f"/members/channel-add?target={general}&q=zola")["members"]
    assert not owner.call(endpoint+f"/members/group-add?target={group_id}&q=zola")["members"]
    assert "email" not in member.call(endpoint+"/members/people")["members"][0] or not member.call(endpoint+"/members/people")["members"][0]["email"]
    assert not guest.call(endpoint+"/members/dm")["members"]
    guest.call(endpoint+"/members/permissions",code=403)
    guest.call(endpoint+"/members/permissions?fragment=1",code=403)
    guest.call(endpoint+"/insights/settings?fragment=1&tab=people",code=403)
    guest.call(endpoint+"/dialogs/invite?fragment=1",code=403)
    assert b'data-slot="sidebar-groups"' in owner.call(endpoint+"/state?fragment=1")
    assert b'id="new-dm"' in owner.call(endpoint+"/panels/dm?fragment=1")
    assert b'data-member-page' in owner.call(endpoint+"/members/permissions?fragment=1")
    assert b'data-slot="drawer-body"' in owner.call(f"{endpoint}/c/{general}/details/details?fragment=1")
    member.call(endpoint+f"/members/group?target={group_id}",code=403)
    with sqlite3.connect(database) as conn:
        assert conn.execute("PRAGMA integrity_check").fetchone()==("ok",)
        assert conn.execute("PRAGMA foreign_key_check").fetchall()==[]
    print("HTTP workflows passed")

if __name__ == "__main__":
    with TemporaryDirectory(prefix="chat-http-") as temp:
        db=Path(temp,"chat.db")
        uploads=Path(temp,"uploads")
        with socket.socket() as listener:
            listener.bind(("127.0.0.1",0))
            address="127.0.0.1:"+str(listener.getsockname()[1])
        base="http://"+address
        env=dict(os.environ,BARE_DB=str(db),BARE_LISTEN=address,CHAT_UPLOAD_DIR=str(uploads),CHAT_BLOB_DIR=str(Path(temp,"objects")),CHAT_SSO_KEY=key,
                 CHAT_SSO_ISSUER="https://identity.example.test")
        for ignored in ["BARE_ORIGIN","BARE_HOST","BARE_STANDALONE","CHAT_DEMO","CHAT_OPEN_SIGNUP"]:
            env.pop(ignored,None)
        env.update(BARE_ORIGIN=base,BARE_HOST=address,BARE_STANDALONE="1")
        subprocess.run([app,"migrate","apply"],env=env,check=True,stdout=subprocess.DEVNULL)
        with open(Path(temp,"server.log"),"wb+") as log:
            proc=subprocess.Popen([app,"serve"],env=env,stdout=subprocess.PIPE,stderr=log)
            try:
                assert b"listening" in proc.stdout.readline()
                run(base,db)
            except Exception:
                log.seek(0)
                print(log.read().decode(errors="replace"))
                raise
            finally:
                proc.terminate(); proc.wait(timeout=30)
