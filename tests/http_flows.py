"""Exercise Chat over a real socket and disposable SQLite database."""
from base64 import b64decode
import hashlib
import io
import json
import os
from pathlib import Path
import re
import socket
import sqlite3
import struct
import subprocess
from tempfile import TemporaryDirectory
import time
from urllib import error, request, parse
from http.cookiejar import CookieJar
import zipfile
import zlib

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

def image_fixture():
    def chunk(name, contents):
        return struct.pack(">I",len(contents))+name+contents+struct.pack(">I",zlib.crc32(name+contents))

    pixel=bytes((40,160,216,255))
    png=b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",36,12,8,6,0,0,0))
    png+=chunk(b"IDAT",zlib.compress((b"\x00"+pixel*36)*12))+chunk(b"IEND",b"")
    return png

def attachment_previews(owner, member, outsider, ws, database):
    workspace=f"/w/{ws}"
    channel=owner.settings(ws,"channel",{"name":"private-image-previews","private":True})["id"]
    path=workspace+f"/c/{channel}"
    png=image_fixture()
    jpeg=b64decode("/9j/4AAQSkZJRgABAQAAAQABAAD/4QAiRXhpZgAATU0AKgAAAAgAAQESAAMAAAABAAYAAAAAAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIsIxwcKDcpLDAxNDQ0Hyc5PTgyPC4zNDL/2wBDAQkJCQwLDBgNDRgyIRwhMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjL/wAARCAALABMDASIAAhEBAxEB/8QAFQABAQAAAAAAAAAAAAAAAAAAAAL/xAAUEAEAAAAAAAAAAAAAAAAAAAAA/8QAFQEBAQAAAAAAAAAAAAAAAAAAAAb/xAAUEQEAAAAAAAAAAAAAAAAAAAAA/9oADAMBAAIRAxEAPwCwFWhQAH//2Q==")
    gif=b64decode("R0lGODlhEwALAIEAACig2AAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQABQAAACwAAAAAEwALAAAIGQABCBxIsKDBgwgTKlzIsKHDhxAjSpw4MSAAIfkEAQUAAQAsAAAAABMACwCB2CigAAAAAAAAAAAACBkAAQgcSLCgwYMIEypcyLChw4cQI0qcODEgADs=")
    webp=b64decode("UklGRtYAAABXRUJQVlA4WAoAAAACAAAAEgAACgAAQU5JTQYAAAAAAAAAAABBTk1GUAAAAAAAAAAAABIAAAoAADIAAAJWUDggOAAAABADAJ0BKhMACwA+bSySRaQioZgEAEAGxKAHYA/AABC+AACb//+We8xu903//00jxpHjSPmKkAAAQU5NRlIAAAAAAAAAAAASAAAKAAAyAAAAVlA4IDoAAACUAgCdASoTAAsAPm0skkWDAIAAANiUAXZdAAEGgAD+6Wkf1difCiCX/7B3/6Dv/0Hf6pn+AkQXoAAA")
    def get_file(message, thread=0):
        data=owner.call(path+f"/timeline?data=1&thread={thread}")
        return next(m for m in data["messages"] if m["id"]==message)["files"][0]

    url=path+"/media?name=private-color.png&nonce=image-preview-fixture"
    root=owner.call(url,png,mime="image/png",code=201)["id"]
    assert owner.call(url,png,mime="image/png",code=201)["id"]==root
    kind="multipart/form-data; boundary=image-fixture"
    body=(b'--image-fixture\r\nContent-Disposition: form-data; name="file"; filename="rotated.jpg"\r\n'
          b'Content-Type: image/jpeg\r\n\r\n'+jpeg+b'\r\n--image-fixture--\r\n')
    reply=owner.call(path+f"/media?thread={root}",body,mime=kind,code=201)["id"]
    png_file=get_file(root)
    jpeg_file=get_file(reply,root)
    assert (png_file["image_width"],png_file["image_height"])==(36,12)
    assert (jpeg_file["image_width"],jpeg_file["image_height"])==(11,19)
    deadline=time.monotonic()+12
    while png_file["image_color"] is None or jpeg_file["image_color"] is None:
        assert time.monotonic()<deadline, (png_file,jpeg_file)
        time.sleep(.2)
        png_file,jpeg_file=get_file(root),get_file(reply,root)
    assert png_file["image_color"]==0x28a0d8
    assert all(abs((jpeg_file["image_color"]>>shift&255)-expected)<=4 for shift,expected in zip([16,8,0],[40,160,216]))
    for extension,mime,data,expected in [("gif","image/gif",gif,(19,11)),("webp","image/webp",webp,(19,11)),
                                         ("png","image/png",b"\x89PNG\r\n\x1a\n",(0,0))]:
        item=get_file(owner.call(path+f"/media?name=preview.{extension}",data,mime=mime,code=201)["id"])
        assert (item["image_width"],item["image_height"])==expected and item["image_color"] is None
    private_url="/files/"+png_file["public_id"]
    outsider.call(private_url,code=401)
    member.call(private_url,code=404)
    member.call(path+"/timeline?data=1",code=404)
    assert not any(row["public_id"]==png_file["public_id"] for row in member.call(workspace+"/files?data=1&filter=all"))
    assert any(row["image_color"]==0x28a0d8 for row in owner.call(workspace+"/files?data=1&filter=mine&q=private-color"))
    with sqlite3.connect(database) as conn:
        conn.execute("UPDATE files SET image_width=0,image_height=0,image_color=NULL WHERE public_id=?",(png_file["public_id"],))
    legacy=get_file(root)
    assert (legacy["image_width"],legacy["image_height"],legacy["image_color"])==(0,0,None)
    assert owner.call(private_url)==png

def thread_directory(owner, member, guest, outsider, ws, general, dm, other, database):
    endpoint=f"/w/{ws}"
    feed=endpoint+"/insights/threads"
    actor=owner.call("/state")["me"]["id"]
    member_id=member.call("/state")["me"]["id"]

    def pair(channel, title, client=owner):
        route=endpoint+f"/c/{channel}/messages/send"
        root=client.call(route,{"body":title})["id"]
        reply=client.call(route,{"body":"First reply","thread":root})["id"]
        return root,reply

    def ids(client, query=""):
        return {row["id"] for row in client.call(feed+query)["messages"]}

    public=owner.settings(ws,"channel",{"name":"thread-directory"})["id"]
    restricted=owner.settings(ws,"channel",{"name":"thread-directory-private"})["id"]
    restricted_path=endpoint+f"/c/{restricted}"
    owner.call(restricted_path+"/details/make-private",{})
    owner.call(restricted_path+"/details/add",{"user":member_id})
    owner.call(restricted_path+"/details/leave",{})
    chat=endpoint+f"/c/{public}"
    root,first=pair(public,"Public thread")
    sibling,_=pair(public,"Separate thread")
    secret,secret_reply=pair(restricted,"Member-only thread",member)
    direct,_=pair(dm,"Direct thread")
    outsider.call(feed,code=401)
    member.call(other+"/insights/threads",code=403)
    assert {root,sibling,direct} <= ids(member,"?filter=unread")
    dm_name=member.call(endpoint+f"/state?conversation={dm}")[0]["name"]
    assert next(row for row in member.call(feed)["messages"] if row["id"]==direct)["channel"]==dm_name
    assert secret in ids(member,"?filter=read") and secret not in ids(owner)
    assert not {root,sibling,direct,secret} & ids(guest)
    owner.call(endpoint+f"/c/{restricted}/thread-read",{"thread":secret,"through":secret_reply},code=404)
    member.call(chat+"/thread-read",{"thread":root,"through":secret_reply},code=404)
    assert b'class="thread-row unread"' in member.call(feed+"?filter=unread&fragment=1")

    member.call(chat+"/timeline")
    member.call(chat+f"/timeline?thread={root}&read=0")
    assert root in ids(member,"?filter=unread")
    member.call(chat+f"/timeline?thread={root}")
    assert root in ids(member,"?filter=read") and sibling in ids(member,"?filter=unread")
    second=owner.call(chat+"/messages/send",{"body":"A later reply","thread":root})["id"]
    assert member.call(feed)["messages"][0]["id"]==root
    member.call(chat+"/thread-read",{"thread":root,"through":first})
    assert root in ids(member,"?filter=unread")
    member.call(endpoint+"/account/reading",{"mark_read":False})
    member.call(chat+f"/timeline?thread={root}")
    assert root in ids(member,"?filter=unread")
    member.call(chat+"/thread-read",{"thread":root,"through":second})
    assert root in ids(member,"?filter=read")
    member.call(endpoint+"/account/reading",{"mark_read":True})
    owner.call(chat+"/messages/delete",{"id":second})
    restored=next(row for row in member.call(feed)["messages"] if row["id"]==root)
    assert restored["latest_reply"]==first and restored["replies"]==2
    owner.call(chat+"/messages/delete",{"id":first})
    assert root not in ids(member)

    legacy,legacy_reply=pair(public,"Legacy thread")
    with sqlite3.connect(database) as conn:
        conn.execute("UPDATE workspaces SET thread_read_cutoff=? WHERE id=?",(legacy_reply,ws))
    assert legacy in ids(member,"?filter=read")
    with sqlite3.connect(database) as conn:
        conn.execute("INSERT INTO activity(user_id,message_id,reason) VALUES(?,?,2)",(member_id,legacy_reply))
    assert legacy in ids(member,"?filter=unread")
    member.call(chat+f"/timeline?thread={legacy}")
    assert legacy in ids(member,"?filter=read")

    created=[]
    replies=[]
    with sqlite3.connect(database) as conn:
        for i in range(81):
            root=conn.execute("INSERT INTO messages(channel_id,user_id,body) VALUES(?,?,?)",
                              (general,actor,f"Thread page {i}")).lastrowid
            replies.append(conn.execute("INSERT INTO messages(channel_id,user_id,body,thread_id) VALUES(?,?,?,?)",
                                       (general,actor,"Page reply",root)).lastrowid)
            created.append(root)
    first_page=member.call(feed+"?filter=unread")
    assert [row["id"] for row in first_page["messages"]]==created[:40:-1]
    assert first_page["next"]==replies[41] and first_page["through"]==replies[-1]
    owner.call(endpoint+f"/c/{general}/messages/send",{"body":"Newest reply on the oldest thread","thread":created[0]})
    assert member.call(feed+"?filter=unread")["messages"][0]["id"]==created[0]
    page=feed+f'?filter=unread&through={first_page["through"]}'
    following=member.call(page+f'&before={first_page["next"]}')
    assert [row["id"] for row in following["messages"]]==created[40:0:-1]
    final_page=member.call(page+f'&before={following["next"]}')
    assert final_page["messages"][0]["id"]==created[0] and not final_page["next"]
    assert member.call(page+f'&after={final_page["previous"]}')==following
    assert member.call(page+f'&after={following["previous"]}')==first_page

def cached_image(client, route, image):
    with client.http.open(client.base + route, timeout=15) as response:
        assert response.headers["Cache-Control"] == "private, no-cache"
        assert response.headers["Vary"] == "Cookie, Authorization"
        assert response.read() == image
        tag = response.headers["ETag"]
        assert tag and tag.startswith('"') and tag.endswith('"')
    headers = {"If-None-Match": tag}
    assert client.call(route, headers=headers, code=304) == b""
    return headers

def fixture(owner_email, guest_email):
    contents = {
        "users.json":[{"id":"U123","real_name":"Owner","profile":{"email":owner_email}},
                      {"id":"U456","real_name":"Guest","profile":{"email":guest_email}},
                      {"id":"U789","real_name":"Member","profile":{"email":"member@example.test"}}],
        "channels.json":[{"id":"C001","name":"imported","topic":{"value":"Migration sample"}}],
        "groups.json":[{"id":"G123","name":"imported-private","members":["U123"]}],
        "dms.json":[{"id":"D001","members":["U123","U456"]},{"id":"D002","members":["U123","U555"]},
                    {"id":"D003","members":["U456","U789"]}],
        "D003/2025-01-02.json":[{"type":"message","user":"U456","ts":"4102444800.1","text":"Planted in their DM"}],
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

def rollups_consistent(database):
    """0036's denormalized columns must match a recount after every kind of write."""
    with sqlite3.connect(database) as conn:
        assert conn.execute("SELECT count(*) FROM channels c WHERE last_message_id<>coalesce((SELECT max(id) FROM messages "
            "WHERE channel_id=c.id),0) OR last_activity IS NOT (SELECT max(created) FROM messages WHERE channel_id=c.id)").fetchone()==(0,)
        assert conn.execute("SELECT count(*) FROM messages m WHERE reply_count<>"
            "(SELECT count(*) FROM messages r WHERE r.thread_id=m.id)").fetchone()==(0,)

def untrusted_markup(owner, database, ws):
    """Names, topics, messages, files, bots and link previews render as text, and script URLs go nowhere."""
    hostile='<img src=x onerror=alert(1)>"\'&'
    escaped=b'&lt;img src=x onerror=alert(1)&gt;&quot;&#39;&amp;'
    endpoint=f"/w/{ws}"
    me=owner.call("/state")["me"]["id"]
    owner.call(endpoint+"/account/profile",{"first_name":"Owner","last_name":"One","display_name":hostile,"job_title":hostile})
    lab=owner.settings(ws,"channel",{"name":"markup-lab","topic":hostile})["id"]
    chat=f"{endpoint}/c/{lab}"
    message=owner.call(chat+"/messages/send",{"body":hostile+" [x](javascript:alert(1))"})["id"]
    owner.call(chat+"/media?"+parse.urlencode({"name":hostile+".png"}),b"\x89PNG",mime="image/png",code=201)
    owner.call(endpoint+"/bots",{"action":"create","name":hostile[:40]})
    with sqlite3.connect(database) as conn:
        conn.execute("INSERT INTO link_cards(id,url,host,title,description,due) VALUES(9001,'javascript:alert(1)//',?,?,?,NULL)",
                     (hostile,hostile,hostile))
        conn.execute("INSERT INTO message_links VALUES(?,9001)",(message,))
        conn.execute("INSERT INTO channel_bookmarks(channel_id,kind,title,link_id,position) VALUES(?,'link',?,9001,1)",(lab,hostile))
    pages={"timeline":chat+"/timeline","profile":f"{endpoint}/profiles/{me}","people":endpoint+"/members/permissions?fragment=1",
           "directory":endpoint+"/channels?q=markup-lab","details":chat+"/details/details?fragment=1","files":endpoint+"/files?filter=mine",
           "bots":endpoint+"/bots?fragment=1","bookmarks":chat+"/resources","sidebar":endpoint+"/state?fragment=1"}
    for name,route in pages.items():
        page=owner.call(route,headers={"HX-Request":"true"})
        assert b"<img src=x" not in page and b'href="javascript:' not in page, (name,page[:600])
        assert escaped in page or name=="sidebar", (name,str(page)[:600])
    timeline=owner.call(chat+"/timeline")
    structured = owner.call(chat+"/timeline?data=1")
    body = next(m for m in structured["messages"] if m["id"] == message)
    assert body["body"].startswith(hostile) and escaped in body["body_html"].encode()
    assert b'href="about:invalid"' in timeline and b"[x](javascript:alert(1))" in timeline
    assert b'href="about:invalid"' in owner.call(chat+"/resources")

def moderation(owner, member, ws, database, bot, outsider):
    base=f"/w/{ws}"
    channel=owner.settings(ws,"channel",{"name":"moderation-test"})["id"]
    route=f"{base}/c/{channel}"
    person=member.call(base+"/state")["me"]["id"]
    member.call(route+"/details/join",{})
    root=owner.call(route+"/messages/send",{"body":"Moderated thread"})["id"]
    member.call(route+"/messages/lock",{"id":root},code=403)
    owner.call(route+"/details/manager",{"user":person,"manager":True})
    member.call(route+"/messages/lock",{"id":root},code=403)
    owner.call(route+"/details/manager",{"user":person,"manager":False})
    reply=member.call(route+"/messages/send",{"body":"Before locking","thread":root,"nonce":"existing-reply"})["id"]
    owner.call(route+"/messages/lock",{"id":reply},code=404)
    owner.call(route+"/messages/lock",{"id":root})
    page=member.call(route+f"/timeline?thread={root}&data=1")
    assert page["thread_locked"] and not page["admin"] and any(row["id"]==reply for row in page["messages"])
    assert member.call(route+"/messages/send",{"body":"Before locking","thread":root,"nonce":"existing-reply"})["id"]==reply
    member.call(route+"/messages/send",{"body":"Blocked","thread":root},code=409)
    owner.call(route+"/messages/send",{"body":"Blocked admin reply","thread":root},code=409)
    member.call(route+f"/media?thread={root}&name=reply.txt",b"upload",mime="application/octet-stream",code=409)
    scheduled={"body":"Restricted scheduled reply","thread":root,"due":int(time.time())+600,"nonce":"restricted-schedule"}
    member.call(route+"/scheduled",scheduled,code=409)
    owner.call(base+"/bots",{"action":"grant","id":bot["id"],"channel":channel})
    bot_route=f"/api/v1/workspaces/{ws}/channels/{channel}/messages"
    bearer={"Authorization":"Bearer "+bot["token"]}
    outsider.call(bot_route,{"text":"Blocked bot reply","thread":root},headers=bearer,code=409)
    root_created=next(row["created"] for row in page["messages"] if row["id"]==root)
    slack={"channel":f"C{channel}","thread_ts":f"{root_created}.{root:06d}","text":"Blocked Slack reply"}
    assert outsider.call("/api/chat.postMessage",slack,headers=bearer)["error"]=="thread_locked"
    owner.call(route+"/messages/unlock",{"id":root})
    assert outsider.call("/api/chat.postMessage",slack,headers=bearer)["ok"]
    scheduled["due"]=int(time.time())+4
    queued=member.call(route+"/scheduled",scheduled,code=201)["id"]
    owner.call(route+"/messages/lock",{"id":root})

    topic="<tag> A channel description"
    edit={"name":"moderation-updated","topic":topic,"posting":"selected"}
    member.call(route+"/details/update",edit,code=403)
    for _ in range(2):
        owner.call(route+"/details/update",edit)
    timeline=member.call(route+"/timeline?data=1")
    system=[row for row in timeline["messages"] if row["system_event"].startswith("channel_")]
    assert [row["system_event"] for row in system]==["channel_renamed","channel_description_changed"]
    assert "#moderation-test" in system[0]["body"] and "#moderation-updated" in system[0]["body"]
    assert topic in system[1]["body"] and b"&lt;tag&gt;" in member.call(route+"/timeline")
    member.call(route+"/messages/send",{"body":"Read-only member"},code=403)
    member.call(route+"/media?name=restricted.txt",b"upload",mime="application/octet-stream",code=403)
    member.call(route+"/scheduled",{**scheduled,"nonce":"denied-scheduling","due":int(time.time())+600},code=403)
    outsider.call(bot_route,{"text":"Restricted bot"},headers=bearer,code=403)
    assert outsider.call("/api/chat.postMessage",{"channel":f"C{channel}","text":"Restricted app"},headers=bearer)["error"]=="restricted_action"
    hook=owner.settings(ws,"integration",{"name":"Restricted Webhook","kind":"inbound","channel":channel})["token"]
    outsider.call("/hooks/messages",{"text":"Blocked webhook"},headers={"Authorization":"Bearer "+hook},code=403)
    assert outsider.call("/hooks/slack/"+hook,{"text":"Blocked webhook"},code=403)==b"action_prohibited"
    assert not member.call(base+f"/state?conversation={channel}")[0]["can_post"]
    owner.call(route+"/details/member-posting",{"user":person,"may_post":True})
    assert member.call(base+f"/state?conversation={channel}")[0]["can_post"]
    granted=member.call(route+"/messages/send",{"body":"Allowed selected member"})["id"]
    owner.call(route+"/details/update",{"posting":"managers"})
    member.call(route+"/messages/edit",{"id":granted,"body":"Unavailable edit"},code=403)
    owner.call(route+"/details/manager",{"user":person,"manager":True})
    member.call(route+"/messages/send",{"body":"Allowed channel manager"})
    owner.call(route+"/details/update",{"topic":""})
    assert b"Cleared the channel description." in member.call(route+"/timeline")

    expires=time.monotonic()+15
    while True:
        state=next(row["state"] for row in member.call(route+f"/scheduled?thread={root}") if row["id"]==queued)
        if state=="failed":
            break
        assert time.monotonic()<expires, "Locked scheduled reply did not enter failed state"
        time.sleep(0.2)
    with sqlite3.connect(database) as conn:
        assert not conn.execute("SELECT id FROM messages WHERE channel_id=? AND body=?",(channel,scheduled["body"])).fetchone()
        count=conn.execute("SELECT count(*) FROM audit WHERE workspace_id=?",(ws,)).fetchone()[0]
        # An exactly full final page must not offer an empty next page.
        conn.executemany("INSERT INTO audit(workspace_id,action,detail) VALUES(?,'test.audit','Pagination fixture')",
                         [(ws,)]*(60-(count%60)+60))
        expected=[row[0] for row in conn.execute("SELECT id FROM audit WHERE workspace_id=? ORDER BY id DESC",(ws,))]
    seen, cursor=[], 0
    while True:
        result=owner.call(base+f"/insights/audit?before={cursor}")
        assert len(result["events"])==60
        seen.extend(row["id"] for row in result["events"])
        cursor=result["next"]
        if not cursor:
            break
    assert seen==expected
    member.call(base+"/insights/audit",code=403)


def run(base, database):
    owner, member, guest, sso, outsider = (Client(base) for _ in range(5))
    assert owner.call("/health/ready") == {"status":"ready"}
    owner.register("owner@example.test", "Owner One")
    root = owner.call("/state")
    ws = root["workspaces"][0]["id"]
    workspace_key = root["workspaces"][0]["url_key"]
    assert re.fullmatch(r"[a-f0-9]{10}",workspace_key)
    assert b'meta name="csrf-token"' in owner.call(f"/app/{workspace_key}/preferences/appearance")
    owner.call("/app/0000000000/people",code=404)
    endpoint = f"/w/{ws}"
    general = owner.call(endpoint+"/state")["channels"][0]["id"]
    recent = owner.call("/recent-chats?" + parse.urlencode({"channels": json.dumps([general]), "data": 1}))
    assert [(row["url_key"], row["channel"]["id"]) for row in recent] == [(workspace_key, general)]
    update_path = endpoint+f"/changes?channel={general}"
    initial = owner.call(update_path)
    assert initial["workspace"] == owner.call(endpoint+"/state")["sync_stamp"]
    assert owner.call(update_path+"&known="+initial["cursor"],code=204)==b""
    outsider.call(update_path,code=401)
    private = owner.settings(ws,"channel",{"name":"private","topic":"Restricted","private":True})["id"]
    invitation = owner.settings(ws,"invite",{"email":"member@example.test","role":"member"})["url"]
    token = parse.parse_qs(parse.urlsplit(invitation).query)["invite"][0]
    member.register("member@example.test","Member Two",token)
    mid = member.call("/state")["me"]["id"]
    with sqlite3.connect(database) as db:
        db.execute("UPDATE members SET seen=0 WHERE workspace_id=? AND user_id=?", (ws,mid))
    assert member.call(endpoint+"/state?presence=0")["role"] == "member"
    with sqlite3.connect(database) as db:
        assert db.execute("SELECT seen FROM members WHERE workspace_id=? AND user_id=?", (ws,mid)).fetchone() == (0,)
    member.call(endpoint+"/state")
    with sqlite3.connect(database) as db:
        assert db.execute("SELECT seen>0 FROM members WHERE workspace_id=? AND user_id=?", (ws,mid)).fetchone() == (1,)
    invitation = owner.settings(ws,"invite",{"email":"guest@example.test","role":"guest","channel":general})["url"]
    guest.register("guest@example.test","Guest Three",parse.parse_qs(parse.urlsplit(invitation).query)["invite"][0])
    gid = guest.call("/state")["me"]["id"]
    assert len(guest.call(endpoint+"/state")["channels"]) == 1
    general_notices=guest.call(f"{endpoint}/c/{general}/timeline?data=1")["messages"]
    assert [(row["user_id"],row["body"]) for row in general_notices if row["system_event"]=="member_joined"] == [
        (mid,"Joined #general."),(gid,"Joined #general.")]
    guest.call(f"{endpoint}/c/{private}/timeline",code=404)
    member.call(f"{endpoint}/c/{private}/timeline",code=404)
    guest.call(f"{endpoint}/c/{private}/timeline?data=1",code=404)
    outsider.call(f"{endpoint}/c/{private}/timeline?data=1",code=401)
    assert b"Restricted" not in member.call(endpoint+"/channels?filter=private")
    assert b"Restricted" in owner.call(endpoint+"/channels?q=Restricted")
    outsider.call(endpoint+"/state",code=401)
    member.settings(ws,"retention",{"days":1},code=403)
    member.settings(ws,"edit-window",{"minutes":30},code=403)
    assert owner.call(endpoint+"/state")["message_edit_minutes"]==120
    lab = member.settings(ws,"channel",{"name":"member-lab","topic":""})["id"]
    assert {"general","random"} <= {row["name"] for row in member.call(endpoint+"/state")["channels"]}
    assert lab not in {row["id"] for row in owner.call(endpoint+"/state")["channels"]}
    assert f'data-channel="{lab}"'.encode() in owner.call(endpoint+"/channels")
    lab_url=f"{endpoint}/c/{lab}"
    assert b"Join channel" in owner.call(lab_url+"/details/details?fragment=1")
    owner.call(lab_url+"/messages/send",{"body":"Not joined"},code=403)
    owner.call(lab_url+"/details/join",{},csrf=False,code=403)
    member.call(lab_url+"/details/make-private",{},code=403)
    owner.call(lab_url+"/details/join",{})
    assert lab in {row["id"] for row in owner.call(endpoint+"/state")["channels"]}
    owner.call(lab_url+"/details/leave",{})
    assert lab not in {row["id"] for row in owner.call(endpoint+"/state")["channels"]}
    owner.call(lab_url+"/details/join",{})
    owner.call(lab_url+"/details/join",{})
    lab_notices=member.call(lab_url+"/timeline?data=1")["messages"]
    assert [(row["user_id"],row["body"]) for row in lab_notices if row["system_event"]=="member_joined"] == [
        (root["me"]["id"],"Joined #member-lab.")]*2
    guest.settings(ws,"channel",{"name":"guest-lab"},code=403)
    private_url=f"{endpoint}/c/{private}"
    for _ in range(2):
        owner.call(private_url+"/details/add",{"user":mid})
    owner.call(private_url+"/details/manager",{"user":mid,"manager":True})
    [added]=member.call(private_url+"/timeline?data=1")["messages"]
    assert (added["system_event"],added["user_id"],added["body"],added["edit_deadline"]) == (
        "member_added",root["me"]["id"],"Added Member Two to #private.",0)
    assert b"Added Member Two to #private." in member.call(private_url+"/timeline")
    owner.call(private_url+"/messages/edit",{"id":added["id"],"body":"Changed membership notice"},code=409)
    member.call(f"{endpoint}/c/{private}/insights/channel")
    assert "channels" not in member.call(f"{endpoint}/c/{private}/insights/channel")
    group_id=owner.settings(ws,"group",{"name":"team"})["id"]
    onboarding_private=owner.settings(ws,"channel",{"name":"onboarding-private","private":True})["id"]
    onboarding_public=owner.settings(ws,"channel",{"name":"onboarding-public"})["id"]
    assert not {onboarding_private,onboarding_public} & {row["id"] for row in member.call(endpoint+"/state")["channels"]}
    for joined in [onboarding_private,onboarding_public]:
        owner.settings(ws,"group-channel",{"id":group_id,"channel":joined})
    group_channels=endpoint+f"/groups/{group_id}/channels"
    current=owner.call(group_channels+"/current")
    assert b"onboarding-private" in current and b"Private channel" in current
    assert b"onboarding-public" in current and b"Public channel" in current
    assert b"onboarding" not in owner.call(group_channels+"/available")
    member.call(group_channels+"/current",code=403)
    owner.call(endpoint+f"/groups/{group_id+9000}/channels/available",code=403)
    owner.settings(ws,"group-member",{"id":group_id,"user":mid})
    assert {onboarding_private,onboarding_public} <= {row["id"] for row in member.call(endpoint+"/state")["channels"]}
    [auto_joined]=member.call(f"{endpoint}/c/{onboarding_private}/timeline?data=1")["messages"]
    assert (auto_joined["system_event"],auto_joined["user_id"]) == ("member_joined",mid)
    owner.call(f"{endpoint}/c/{onboarding_public}/details/make-private",{})
    assert owner.call(f"{endpoint}/c/{onboarding_public}/details/details?fragment=1")
    assert any(row["kind"]=="private" and row["id"]==onboarding_public for row in member.call(endpoint+"/state")["channels"])
    section=owner.settings(ws,"section",{"name":"Projects"})["id"]
    owner.settings(ws,"place",{"id":section,"channel":general})
    owner.settings(ws,"section",{"section":"channels","sort":"alphabetical","unread_first":True})
    assert owner.call(endpoint+"/state")["sidebar_orders"]==[
        {"section":"channels","sort":"alphabetical","unread_first":1}]
    sidebar = owner.call(endpoint+"/state?fragment=1")
    assert sidebar.index(f'data-channel="{lab}"'.encode()) < sidebar.index(f'data-channel="{private}"'.encode())
    assert not member.call(endpoint+"/state")["sidebar_orders"]
    member.settings(ws,"section",{"id":section,"name":"Other user","sort":"recent"},code=422)
    assert owner.call(endpoint+"/state")["placements"] == [{"section_id":section,"channel_id":general}]
    dm=owner.settings(ws,"dm",{"user":mid})["id"]
    guest.call(f"{endpoint}/c/{dm}/timeline",code=404)
    member.call(f"{endpoint}/c/{dm}/timeline")
    recents="/recent-chats?"+parse.urlencode({"channels":json.dumps([dm,private,general])})
    assert [int(i) for i in re.findall(rb'data-channel="(\d+)"', owner.call(recents))] == [dm,private,general]
    assert [int(i) for i in re.findall(rb'data-channel="(\d+)"', guest.call(recents))] == [general]
    assert [int(i) for i in re.findall(rb'data-channel="(\d+)"', guest.call(endpoint+"/channels"))] == [general]
    assert f'data-channel="{dm}"'.encode() not in owner.call(endpoint+"/channels")
    outsider.call(recents,code=401)
    owner.call("/recent-chats?channels=broken",code=400)

    chat=f"{endpoint}/c/{general}"
    owner.call(chat+"/messages/send",{"body":"Should fail CSRF"},csrf=False,code=403)
    original=owner.call(chat+"/messages/send",{"body":"First **formatted** message https://example.test","nonce":"example"})["id"]
    changed = owner.call(update_path+"&known="+initial["cursor"])
    assert changed["channel_revision"] > initial["channel_revision"]
    assert changed["cursor"] != initial["cursor"]
    assert owner.call(chat+"/messages/send",{"body":"First **formatted** message https://example.test","nonce":"example"})["id"]==original
    quote=member.call(chat+"/messages/send",{"body":"Quoting this", "quote":original})["id"]
    member.call(chat+"/messages/send",{"body":"Reply in thread","thread":original})
    reaction={"id":original,"emoji":"🔥"}
    assert owner.call(chat+"/messages/reaction",reaction)["reacted"] is True
    repeated=owner.call(chat+"/messages/reaction",{**reaction,"reacted":True})
    assert repeated["reaction_count"]==1
    assert owner.call(chat+"/messages/reaction",{**reaction,"reacted":True})==repeated
    assert member.call(chat+"/messages/reaction",{**reaction,"reacted":True})["reaction_count"]==2
    people="?"+parse.urlencode(reaction)
    names=owner.call(chat+"/reactions"+people)
    assert b"<li>Owner One</li>" in names and b"<li>Member Two</li>" in names
    owner.call(f"{endpoint}/c/{private}/reactions"+people,code=404)
    outsider.call(chat+"/reactions"+people,code=401)
    removed=owner.call(chat+"/messages/reaction",{**reaction,"reacted":False})
    assert removed["reaction_count"]==1 and removed["reacted"] is False
    owner.call(chat+"/messages/save",{"id":quote})
    assert owner.call(endpoint+"/insights/saved")["messages"][0]["id"]==quote
    assert owner.call(endpoint+"/insights/threads")["messages"][0]["id"]==original
    timeline=owner.call(chat+"/timeline")
    assert b"<strong>formatted</strong>" in timeline and b"<blockquote>" in timeline and b"1 reply" in timeline
    assert b"Reply in thread" in owner.call(chat+f"/timeline?thread={original}")
    assert owner.call(endpoint+"/insights/search?q=formatted")["messages"][0]["id"]==original
    member.call(chat+"/messages/edit",{"id":original,"body":"Not allowed"},code=403)
    old=owner.call(chat+"/messages/send",{"body":"Age-limited test message"})["id"]
    with sqlite3.connect(database) as conn:
        conn.execute("UPDATE messages SET created=unixepoch()-7201 WHERE id=?",(old,))
    owner.call(chat+"/messages/edit",{"id":old,"body":"Outside two hours"},code=409)
    owner.settings(ws,"edit-window",{"minutes":180})
    owner.call(chat+"/messages/edit",{"id":old,"body":"Still inside three hours"})
    owner.settings(ws,"edit-window",{"minutes":120})

    channel_media=owner.call(chat+"/media?name=sample.webm&caption=Voice",b"recording-data",mime="audio/webm",code=201)["id"]
    file_url = re.search(rb'<audio[^>]*src="(/files/[a-f0-9]{32})"', owner.call(chat+"/timeline"))[1].decode()
    assert file_url.encode() in owner.call(endpoint+"/files?filter=all")
    output=owner.call(endpoint+"/export")
    with zipfile.ZipFile(io.BytesIO(output)) as exported:
        assert "manifest.json" in exported.namelist()
        manifest=json.loads(exported.read("manifest.json"))
        assert manifest["format"]=="chat-export-v1"
        files=json.loads(exported.read(f"channels/{general}/attachments.json"))
        asset=next(file for file in files if file["message_id"]==channel_media)
        assert exported.read(f"attachments/{asset['id']}")==b"recording-data"
    assert guest.call(file_url,headers={"Range":"bytes=0-8"},code=206)==b"recording"
    # Only an attachment preview may be framed, and only by the app itself.
    for url,frames in [(file_url+("&" if "?" in file_url else "?")+"preview=1","'self'"),(file_url,"'none'")]:
        with guest.http.open(request.Request(base+url),timeout=15) as response:
            assert response.headers.get_all("X-Frame-Options")==["SAMEORIGIN" if frames=="'self'" else "DENY"]
            assert f"frame-ancestors {frames};" in response.headers["Content-Security-Policy"]
            assert response.headers.get_all("X-Content-Type-Options")==["nosniff"]
    Client(base).call(file_url,code=401)
    guest.call(f"/files/{asset['id']}",code=404)
    private_chat=f"{endpoint}/c/{private}"
    restricted=owner.call(private_chat+"/media?name=restricted.webm&caption=Erased%20sample",
        b"private-file",mime="audio/webm",code=201)["id"]
    private_file=re.search(rb'<audio[^>]*src="(/files/[a-f0-9]{32})"',owner.call(private_chat+"/timeline"))[1].decode()
    assert member.call(private_file)==b"private-file"
    guest.call(private_file,code=404)
    member.call(private_chat+"/messages/send",{"body":"Reply survives moderation","thread":restricted})
    member.call(private_chat+"/messages/pin",{"id":restricted})
    member.call(private_chat+"/messages/delete",{"id":restricted})
    member.call(private_file,code=404)
    deleted_page=owner.call(private_chat+f"/timeline?data=1&thread={restricted}")
    tombstone=next(m for m in deleted_page["messages"] if m["id"]==restricted)
    assert tombstone["deleted_at"] and not {"body","files","links","reactions"}.intersection(tombstone)
    deleted_thread=owner.call(private_chat+f"/timeline?thread={restricted}")
    assert b"Message deleted" in deleted_thread and b"deleted this message." in deleted_thread
    assert b"Reply survives moderation" in deleted_thread and b"Erased sample" not in deleted_thread
    assert b"No pinned messages yet" in owner.call(private_chat+"/resources?view=pins")
    assert not owner.call(endpoint+"/insights/search?q=Erased")["messages"]
    member.call(private_chat+"/messages/reaction",{"id":restricted,"emoji":"🔥"},code=404)
    with sqlite3.connect(database) as conn:
        assert conn.execute("SELECT deleted_by,body FROM messages WHERE id=?",(restricted,)).fetchone()==(mid,"")
    assert b"Owner One" in timeline
    # Reply counts and channel activity are kept by triggers through replies, deletes, moves and hard deletes.
    rollup=member.call(private_chat+"/messages/send",{"body":"Rollup root"})["id"]
    replies=[member.call(private_chat+"/messages/send",{"body":f"Rollup reply {i}","thread":rollup})["id"] for i in range(2)]
    member.call(private_chat+"/messages/delete",{"id":replies[0]})
    assert b"2 replies" in owner.call(private_chat+"/timeline")
    rollups_consistent(database)
    with sqlite3.connect(database) as conn:
        conn.execute("PRAGMA foreign_keys=ON")
        conn.execute("UPDATE messages SET thread_id=NULL WHERE id=?",(replies[1],))
        assert conn.execute("SELECT reply_count FROM messages WHERE id=?",(rollup,)).fetchone()==(1,)
        conn.execute("UPDATE messages SET channel_id=? WHERE id=?",(general,replies[1]))
        conn.execute("DELETE FROM messages WHERE id=?",(rollup,))
    rollups_consistent(database)

    inbound=owner.settings(ws,"integration",{"name":"Automation","kind":"inbound","channel":general})
    hook_post={"text":"From an automation","nonce":"retry-test"}
    headers={"Authorization":"Bearer "+inbound["token"]}
    sent=owner.call("/hooks/messages",hook_post,headers=headers,code=201)
    assert owner.call("/hooks/messages",hook_post,headers=headers,code=201)==sent
    assert outsider.call("/hooks/messages",hook_post,headers=headers,code=201,origin=False)==sent
    owner.settings(ws,"integration-toggle",{"id":inbound["id"],"enabled":False})
    # Loopback endpoints are refused before connecting, so each command fails fast until the member's limit.
    owner.settings(ws,"integration",{"name":"Limited","kind":"slack-command","channel":general,
                                     "endpoint":"https://127.0.0.1:9/slash","command":"/limited"})
    for _ in range(10):
        owner.call(chat+"/command",{"text":"/limited now"},code=502)
    owner.call(chat+"/command",{"text":"/limited now"},code=429)
    owner.call("/hooks/messages",{"text":"Should fail"},headers={"Authorization":"Bearer "+inbound["token"]},code=401)

    with sqlite3.connect(database) as conn:
        pair=conn.execute("INSERT INTO channels(workspace_id,name,kind) VALUES(?,?,'dm')",
                          (ws,f"{min(mid,gid)}-{max(mid,gid)}")).lastrowid
        conn.executemany("INSERT INTO channel_members(channel_id,user_id) VALUES(?,?)",[(pair,mid),(pair,gid)])
    imported=owner.call(endpoint+"/import",fixture("owner@example.test","guest@example.test"),mime="application/zip")
    assert imported == {"messages":5,"skipped":1}, imported
    # An admin import must not write into a DM the admin can't open, nor date messages in the future.
    assert b"Planted in their DM" not in member.call(f"{endpoint}/c/{pair}/timeline")
    with sqlite3.connect(database) as conn:
        copy,name,created=conn.execute("SELECT c.id,c.name,m.created FROM messages m JOIN channels c ON c.id=m.channel_id "
                                       "WHERE m.body='Planted in their DM'").fetchone()
    assert name=="slack-D003" and created<=time.time(), (name,created)
    assert b"Imported</small>" in member.call(f"{endpoint}/c/{copy}/timeline")
    with sqlite3.connect(database) as conn:  # as if the import stopped after a batch, before its thread pass
        conn.execute("UPDATE messages SET thread_id=NULL WHERE body='Imported reply'")
    again=owner.call(endpoint+"/import",fixture("owner@example.test","guest@example.test"),mime="application/zip")
    assert again["messages"]==0, again
    channels=owner.call(endpoint+"/state")["channels"]
    imported_id=next(c["id"] for c in channels if c["name"]=="imported")
    assert b"Imported root" in owner.call(f"{endpoint}/c/{imported_id}/timeline")
    assert b"1 reply" in owner.call(f"{endpoint}/c/{imported_id}/timeline")
    rollups_consistent(database)
    dm_id=next(c["id"] for c in channels if c["kind"]=="dm" and c["name"]=="Guest Three")
    assert b"Imported DM" in guest.call(f"{endpoint}/c/{dm_id}/timeline")
    member.call(f"{endpoint}/c/{dm_id}/timeline",code=404)

    history=[]
    for i in range(62):
        sent=owner.call(chat+"/messages/send",{"body":f"History entry {i}"})
        history.append(sent["id"])
    latest=owner.call(chat+"/timeline")
    before=re.search(rb'data-before="(\d+)"',latest)
    assert before and b"History entry 0<" not in latest
    window=owner.call(chat+"/timeline?data=1&read=0")
    edge=window["before"]
    assert len(window["messages"])==40 and edge["id"]==window["messages"][0]["id"]
    previous=owner.call(chat+f"/timeline?data=1&before={edge['id']}&before_at={edge['created']}&read=0")
    assert previous["messages"][-1]["id"] < edge["id"]
    older=owner.call(chat+"/timeline?before="+before.group(1).decode())
    assert b"History entry 0<" in older
    around=owner.call(chat+f"/timeline?around={history[30]}")
    before=re.search(rb'data-before="(\d+)"',around)
    after=re.search(rb'data-after="(\d+)"',around)
    assert before and after and f'data-focus-message="{history[30]}"'.encode() in around
    assert around.index(b"History entry 29<") < around.index(b"History entry 30<") < around.index(b"History entry 31<")
    assert b"History entry 61<" in owner.call(chat+"/timeline?after="+after.group(1).decode())
    assert b'data-focus-message="' in owner.call(chat+"/timeline?day=1")
    assert owner.call(endpoint+"/insights/workspace")["summary"][0]["bytes"] == len(b"recording-data")
    assert owner.call(endpoint+"/insights/organization")["workspaces"][0]["seats"] == 2
    assert owner.call(endpoint+f"/members/group?target={group_id}")["members"][0]["id"]==mid
    guest.call(endpoint+"/insights/audit",code=403)
    assert any(row["action"]=="slack.imported" for row in owner.call(endpoint+"/insights/audit")["events"])
    second=owner.settings(ws,"workspace",{"name":"Second workspace"})["id"]
    assert second != ws
    member.call(f"/w/{second}/state",code=403)
    second_key = next(work["url_key"] for work in owner.call("/state")["workspaces"] if work["id"] == second)
    member.call(f"/app/{second_key}/people",code=404)
    owner.call(f"/w/{second}/account/appearance",{"theme":"dark","font":"geist","accent":"teal"})
    assert owner.call(f"/w/{second}/state")["me"]["accent"]=="teal"
    assert owner.call(endpoint+"/state")["me"]["accent"]=="workspace"
    owner.call(f"/w/{second}/account/notifications",{"notify":"nothing","email_digest":False,"push":False,
        "digest_time":"18:00","timezone":"Europe/Zurich","paused_until":0})
    assert owner.call(f"/w/{second}/state")["me"]["digest_timezone"]=="Europe/Zurich"
    assert not owner.call(endpoint+"/state")["me"]["notify"]
    member.call(f"/w/{second}/account/appearance",{"theme":"dark","font":"geist"},code=403)
    other = f"/w/{second}"
    owner_id = root["me"]["id"]
    alias = {"first_name":"Alternate","last_name":"Owner","display_name":"Workshop","job_title":"Builder"}
    owner.call(other+"/account/profile",alias)
    owner.call(other+"/account/presence",{"presence":"busy"})
    owner.call(other+"/account/home",{"unread_only":True})
    owner.call(other+"/account/navigation",{"rail_labels":False})
    other_now = int(time.time())
    owner.call(other+"/account/status",{"status":"Focus","emoji":"🎧","until":other_now+600,"snooze":True})
    original, scoped = owner.call(endpoint+"/state")["me"], owner.call(other+"/state")["me"]
    assert (original["name"], original["presence"], original["snoozed_until"]) == ("Owner One","automatic",0)
    assert (scoped["name"], scoped["presence"], scoped["snoozed_until"]) == ("Alternate Owner","busy",other_now+600)
    assert (scoped["unread_only"], scoped["rail_labels"]) == (1,0)
    assert b"Alternate Owner" in owner.call(other+f"/profiles/{owner_id}")
    assert b"Alternate Owner" not in owner.call(endpoint+f"/profiles/{owner_id}")
    other_channel = owner.call(other+"/state")["channels"][0]["id"]
    other_chat = other+f"/c/{other_channel}"
    other_body = {"body":"Scoped author test","nonce":"scoped-own-message"}
    assert owner.call(other_chat+"/messages/send",other_body)==owner.call(other_chat+"/messages/send",other_body)
    other_timeline = owner.call(other_chat+"/timeline")
    assert b"Alternate Owner" in other_timeline and b'data-message-nonce="scoped-own-message"' in other_timeline
    assert owner.call(other+"/insights/search?q=from:Workshop")["messages"][0]["author"]=="Alternate Owner"
    assert b"Workshop" in owner.call(other_chat+"/mentions?q=Work")

    with sqlite3.connect(database) as conn:
        conn.executemany("INSERT INTO channels(workspace_id,name,kind) VALUES(?,?,'public')",
                         ((second,f"pagination-{index}") for index in range(275)))
        conn.execute("INSERT OR IGNORE INTO channel_members(channel_id,user_id) SELECT id,? FROM channels WHERE workspace_id=?",
                     (root["me"]["id"],second))
    initial=owner.call(f"/w/{second}/state")
    assert len(initial["channels"])==250 and initial["next_channel"]
    remainder=owner.call(f"/w/{second}/state?channels=1&after={initial['next_channel']}")
    assert len(remainder["channels"])==27 and not remainder["next_channel"]

    owner.settings(ws,"invite",{"email":"sso@example.test","role":"member"})
    sso.call("/auth/sso",code=401)
    headers={"X-Chat-Broker-Key":key,"X-Chat-SSO-Email":"sso@example.test","X-Chat-SSO-Subject":"dex-user-stable"}
    sso.call("/auth/sso",headers=headers,code=403)
    # An unverified broker email must not link the owner's password account either.
    sso.call("/auth/sso",headers=dict(headers,**{"X-Chat-SSO-Email":"owner@example.test",
        "X-Chat-SSO-Email-Verified":"false"}),code=403)
    headers["X-Chat-SSO-Email-Verified"]="true"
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
    [group_added]=owner.call(group_url+"/timeline?data=1")["messages"]
    assert (group_added["system_event"],group_added["user_id"],group_added["body"]) == (
        "member_added",mid,"Added Owner One and sso to the conversation.")
    with sqlite3.connect(database) as db:
        assert not db.execute("SELECT 1 FROM activity WHERE message_id IN (?,?)", (added["id"],group_added["id"])).fetchone()
    owner.call(group_url+"/messages/send",{"body":"Private group fixture"})
    owner.call(group_url+"/details/hide",{})
    assert all(row["id"]!=group_dm for row in owner.call(endpoint+"/state")["channels"])
    assert any(row["id"]==group_dm for row in member.call(endpoint+"/state")["channels"])
    assert owner.settings(ws,"dm",{"users":[sso_id,mid]})["id"]==group_dm
    assert b"Private group fixture" in owner.call(group_url+"/timeline")
    owner.call(group_url+"/details/hide",{})
    member.call(group_url+"/messages/send",{"body":"Incoming group message"})
    assert any(row["id"]==group_dm for row in owner.call(endpoint+"/state")["channels"])
    details=sso.call(group_url+"/details/details")
    assert details["member_count"]==3 and details["can_convert"]
    guest.call(group_url+"/timeline",code=404)
    sso.call(group_url+"/details/convert",{"name":"planning-group"})
    assert b"Private group fixture" in member.call(group_url+"/timeline")
    assert b"Converted to a private channel" in member.call(group_url+"/timeline")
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
    assert b"planning-group" not in unrelated_admin.call(endpoint+"/channels?filter=private")


    owner.call(chat+"/meeting/start",{"mode":"voice"},code=503)
    outsider.call(chat+"/meeting/start",{"mode":"voice"},code=401)

    bulk=io.BytesIO()  # spans several import batches and retention chunks
    with zipfile.ZipFile(bulk,"w") as archive:
        archive.writestr("users.json",json.dumps([{"id":"U123","profile":{"email":"owner@example.test"}}]))
        archive.writestr("imported/2025-01-04.json",json.dumps([{"type":"message","user":"U123","ts":f"1735950000.{i}",
                                                                   "text":f"Bulk import {i}"} for i in range(1200)]))
    assert owner.call(endpoint+"/import",bulk.getvalue(),mime="application/zip")=={"messages":1200,"skipped":0}
    owner.settings(ws,"retention",{"days":1})
    assert b"Imported root" not in owner.call(f"{endpoint}/c/{imported_id}/timeline")
    assert any(row["action"]=="retention.applied" for row in owner.call(endpoint+"/insights/audit")["events"])
    rollups_consistent(database)
    with sqlite3.connect(database) as conn:
        assert not conn.execute("SELECT count(*) FROM messages WHERE body LIKE 'Bulk import %'").fetchone()[0]
        expired=sum(int(detail.split()[0]) for detail, in conn.execute("SELECT detail FROM audit WHERE action='retention.applied'"))
    assert expired>=1200, expired
    with sqlite3.connect(database) as conn:
        conn.execute("INSERT INTO users(email,name,initials) VALUES('last@example.test','Zola Zebra','ZZ')")
        last=conn.execute("SELECT max(id) FROM users").fetchone()[0]
        conn.executemany("INSERT INTO users(email,name,initials) VALUES(?,?,'TM')",
                         ((f"bulk-{i}@example.test", f"Bulk Member {i:04d}") for i in range(1200)))
        conn.execute("INSERT INTO members(workspace_id,user_id,role) SELECT ?,id,'member' FROM users WHERE id>=?",(ws,last))
        conn.execute("INSERT OR IGNORE INTO channel_members(channel_id,user_id) SELECT ?,user_id FROM members WHERE workspace_id=? AND user_id>=?",(general,ws,last))
        conn.execute("INSERT INTO group_members(group_id,user_id) SELECT ?,user_id FROM members WHERE workspace_id=? AND user_id>=?",(group_id,ws,last))
        conn.executemany("INSERT INTO channels(workspace_id,name,topic,kind) VALUES(?,?,'Directory batch','public')",
                         ((ws, f"directory-{i:02d}") for i in range(41)))
    channel_directory=endpoint+"/channels?q=Directory+batch&filter=public"
    first=owner.call(channel_directory)
    assert len(re.findall(rb'data-channel="(\d+)"', first))==40
    cursor=int(re.search(rb'data-next="(\d+)"', first)[1])
    assert cursor and b"directory-40" in owner.call(channel_directory+f"&after={cursor}")
    assert b"No matching channels." in owner.call(endpoint+"/channels?q=Directory+batch&filter=joined")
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
    admin_members=endpoint+"/members/permissions?data=1&q=BULK-1199@example.test"
    assert owner.call(admin_members)["members"][0]["name"]=="Bulk Member 1199"
    member.call(admin_members,code=403)
    member.call(endpoint+"/members/invites?data=1",code=403)
    assert not owner.call(endpoint+f"/members/channel-add?target={general}&q=zola")["members"]
    assert not owner.call(endpoint+f"/members/group-add?target={group_id}&q=zola")["members"]
    group_fragment=endpoint+f"/members/group?target={group_id}&fragment=1"
    first=owner.call(group_fragment)
    assert len(re.findall(rb'data-group-action="(\d+)"', first))==40
    cursor=int(re.search(rb'data-next="(\d+)"', first)[1])
    assert cursor and f'data-group-action="{last}"'.encode() in owner.call(group_fragment+"&q=zola")
    assert not set(re.findall(rb'data-group-action="(\d+)"', first)) & set(
        re.findall(rb'data-group-action="(\d+)"', owner.call(group_fragment+f"&after={cursor}")))
    selection=group_channels+"/available?q=directory"
    first=owner.call(selection)
    cursor=int(re.search(rb'data-next="(\d+)"', first)[1])
    assert cursor and len(re.findall(rb'data-group-action="(\d+)"', first))==40
    assert b"directory-40" in owner.call(selection+f"&after={cursor}")
    assert b"Sign in to continue" in Client(base).call("/activity",code=401,headers={"Accept":"text/html"})
    assert Client(base).call("/activity?fragment=1",code=401,headers={"Accept":"text/html"})["error"]
    assert "email" not in member.call(endpoint+"/members/people")["members"][0] or not member.call(endpoint+"/members/people")["members"][0]["email"]
    assert not guest.call(endpoint+"/members/dm")["members"]
    guest.call(endpoint+"/members/permissions",code=403)
    guest.call(endpoint+"/members/permissions?fragment=1",code=403)
    guest.call(endpoint+"/insights/settings?fragment=1&tab=people",code=403)
    guest.call(endpoint+"/dialogs/invite?fragment=1",code=403)
    guest.call(endpoint+"/dialogs/new-channel?data=1",code=403)
    member.call(endpoint+f"/dialogs/group-members?target={group_id}&data=1",code=403)
    member.call(endpoint+f"/dialogs/group-unknown?target={group_id}&data=1",code=404)
    assert owner.call(endpoint+f"/dialogs/group-members?target={group_id}&data=1")["record"]["name"]
    assert b'data-slot="sidebar-groups"' in owner.call(endpoint+"/state?fragment=1")
    assert b'id="new-dm"' in owner.call(endpoint+"/panels/dm?fragment=1")
    assert b"Channels</h1>" in owner.call(endpoint+"/panels/channels")
    assert b"People</h1>" in owner.call(endpoint+"/panels/people")
    assert b'data-member-page' in owner.call(endpoint+"/members/permissions?fragment=1")
    assert b'data-slot="drawer-body"' in owner.call(f"{endpoint}/c/{general}/details/details?fragment=1")
    member.call(endpoint+f"/members/group?target={group_id}",code=403)
    # Profile settings, delivery scopes and lifecycle via the same entry points as the PWA.
    profile=member.call("/account/profile",{"first_name":"Member","last_name":"Two","display_name":"Atlas","job_title":"Engineer",
        "pronouns":"they/them","location":"New York",
        "bio":"I build chat tools.\nAsk @Owner One or visit https://example.test/playbook. <script>ignored</script>"})
    assert profile["display_name"]=="Atlas" and profile["name"]=="Member Two"
    assert member.call(endpoint+"/preferences/profile")["account"]["bio"]==profile["bio"]
    assert b"Owner One" in member.call(endpoint+"/mentions?q=Owner")
    assert b'data-mention="@all"' not in member.call(endpoint+"/mentions")
    member.call("/account/profile",{"first_name":"Member","bio":"🙂"*301},code=422)
    assert {"id":"teal","label":"Teal"} in member.call("/preferences/appearance")["palettes"]
    assert member.call("/account/appearance",{"theme":"dark","font":"geist","accent":"ocean"})["accent"]=="ocean"
    appearance=member.call("/account/appearance",{"theme":"dark","font":"geist","accent":"plum","gradient":True})
    assert appearance["accent"]=="plum" and appearance["gradient"]==1
    assert member.call("/account/appearance",{"theme":"light","font":"geist"})["gradient"]==1
    assert member.call("/state")["me"]["accent"]=="plum"
    assert owner.call("/state")["me"]["gradient"]==0
    assert owner.call("/state")["me"]["accent"]=="workspace"
    member.call("/account/messages",{"show_display":True,"previews":True})
    member.call("/account/presence",{"presence":"away"})
    member.call("/account/status",{"emoji":"☕","status":"Break","until":int(time.time())+600})
    assert member.call("/state")["me"]["status_text"]=="Break"
    now=int(time.time())
    member.call("/account/status",{"status":"Vacation","until":0,"snooze":True},code=422)
    assert member.call("/account/status",{"status":"Vacation","until":now+604800,"snooze":True})["snoozed_until"]==now+604800
    assert member.call("/account/snooze",{"until":now+600})["snoozed_until"]==now+604800
    assert member.call("/account/status",{"status":"","until":0})["snoozed_until"]==now+600
    assert member.call("/account/snooze",{"until":0})["snoozed_until"]==0
    assert member.call("/account/status",{"emoji":"☕","status":"Break","until":now+600})["snoozed_until"]==0
    member.call("/account/region",{"timezone":"America/New_York","clock":"24","auto_timezone":False})
    member.call("/account/detect-zone",{"timezone":"Europe/Zurich"})
    assert member.call("/state")["me"]["timezone"]=="America/New_York"
    png=b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMB/6XBrXcAAAAASUVORK5CYII=")
    member.call(endpoint+"/icon",png,mime="image/png",code=403)
    owner.call(endpoint+"/icon",png,mime="image/png")
    icon = cached_image(member, endpoint+"/icon", png)
    assert f'{endpoint}/icon?v='.encode() in member.call(endpoint+"/state?fragment=1")
    owner.settings(ws,"icon-remove",{})
    member.call(endpoint+"/icon",headers=icon,code=404)
    member.call("/profile/avatar",png,mime="image/png")
    cached_image(owner, f"/avatars/{mid}", png)
    member.call("/profile/avatar",b'<svg xmlns="http://www.w3.org/2000/svg"/>',mime="image/svg+xml",code=422)
    owner.call(other+"/profile/avatar",png,mime="image/png")
    private_avatar = cached_image(owner, other+f"/avatars/{owner_id}", png)
    assert f"{other}/avatars/{owner_id}?v=".encode() in owner.call(other+"/state?fragment=1")
    owner.call(endpoint+f"/avatars/{owner_id}",code=404)
    member.call(other+f"/avatars/{owner_id}",headers=private_avatar,code=403)
    owner.call(other+"/account/avatar-remove",{})
    owner.call(other+f"/avatars/{owner_id}",headers=private_avatar,code=404)

    owner.call(chat+"/details/add",{"user":mid})
    guest.call("/account/presence",{"presence":"online"})
    def send(body, **extra):
        return owner.call(chat+"/messages/send",{"body":body,**extra})["id"]
    def activity(client, message):
        return next((row for row in client.call("/activity") if row["message_id"]==message),None)
    direct=send("Hello @Atlas, meet the team")
    full=send("Good morning @Member Two")
    canonical=send(f"Hello @[Atlas](user:{mid})")
    assert all(activity(member, msg)["reason"]==6 for msg in [direct,full,canonical])
    full_name_timeline=owner.call(chat+f"/timeline?around={direct}")
    assert b'data-do="mention-profile"' in full_name_timeline and b'@Member Two</button>' in full_name_timeline
    owner.call("/account/messages",{"show_display":True,"previews":True})
    assert b'@Atlas</button>' in owner.call(chat+f"/timeline?around={direct}")
    dm_alias=owner.settings(ws,"dm",{"users":[mid]})["id"]
    dm_summary=owner.call(endpoint+f"/state?conversation={dm_alias}")[0]
    assert (dm_summary["name"],dm_summary["alternate_name"])==("Atlas","Member Two")
    assert b'Atlas <span class="alternate-name">(Member Two)' in owner.call(endpoint+f"/members/channel?target={general}&fragment=1")
    assert b'Atlas <span class="alternate-name">(Member Two)' in owner.call(chat+"/details/details?fragment=1")
    contact_channel=owner.settings(ws,"channel",{"name":"contact-share","private":True})["id"]
    stranger_chat=f"{endpoint}/c/{contact_channel}"
    assert b"Atlas" in owner.call(stranger_chat+"/mentions?q=Atlas")
    assert all(text in owner.call(f"{endpoint}/profiles/{mid}") for text in (b"Atlas",b"Engineer",b"Message"))
    card=owner.call(f"{endpoint}/profiles/{profile['profile_key']}?screen=1")
    assert all(fragment in card for fragment in (b'<h1 tabindex="-1">Atlas</h1>',b'they/them',b'New York',b'I build chat tools.',
        f'/app/{workspace_key}/people'.encode()))
    assert b'data-do="mention-profile"' in card and b'@Owner One</button>' in card
    assert b'href="https://example.test/playbook"' in card and b'&lt;script&gt;ignored&lt;/script&gt;' in card
    private_mention=owner.call(stranger_chat+"/messages/send",{"body":"Contact @Atlas."})["id"]
    assert b'data-do="mention-profile"' in owner.call(stranger_chat+f"/timeline?around={private_mention}")
    assert not activity(member,private_mention)
    group_msg=send("Project update for @team.")
    assert activity(member,group_msg)["reason"]==5 and not activity(guest,group_msg)
    active=send("Ready for @here?")
    assert activity(guest,active)["reason"]==4 and not activity(member,active)
    all_msg=send("Morning @all!")
    assert activity(member,all_msg)["reason"]==4 and activity(guest,all_msg)["reason"]==4
    # Past 100 members only admins and channel managers fan out @all.
    with sqlite3.connect(database) as conn:
        first=conn.execute("SELECT coalesce(max(id),0)+1 FROM users").fetchone()[0]
        conn.executemany("INSERT INTO users(email,name,initials) VALUES(?,?,'CR')",
                         ((f"crowd{i}@example.test",f"Crowd {i}") for i in range(100)))
        conn.execute("INSERT INTO members(workspace_id,user_id,role) SELECT ?,id,'member' FROM users WHERE id>=?",(ws,first))
        conn.execute("INSERT OR IGNORE INTO channel_members(channel_id,user_id) SELECT ?,id FROM users WHERE id>=?",(general,first))
    crowded=member.call(chat+"/messages/send",{"body":"Crowd @all"})["id"]
    with sqlite3.connect(database) as conn:
        assert conn.execute("SELECT count(*) FROM activity WHERE message_id=? AND reason=4",(crowded,)).fetchone()==(0,)
    assert activity(member,send("Admin @all"))["reason"]==4
    with sqlite3.connect(database) as conn:
        conn.execute("PRAGMA foreign_keys=ON")
        conn.execute("DELETE FROM channel_members WHERE user_id>=?",(first,))
        conn.execute("DELETE FROM members WHERE user_id>=?",(first,))
    example=send('```json\n{"notice": "literal ` @all @Atlas"}\n```')
    assert not activity(member,example) and not activity(guest,example)
    assert b'literal ` @all @Atlas' in owner.call(chat+f"/timeline?around={example}")
    root_message=send("Subscribe to this discussion")
    member.call(chat+"/messages/follow",{"id":root_message})
    reply=send("This is a followed reply",thread=root_message)
    assert activity(member,reply)["reason"]==2
    member.call(chat+"/messages/unfollow",{"id":root_message})
    assert not activity(member,send("Another reply",thread=root_message))
    member.call("/activity",{"id":0})
    assert member.call("/state")["activity_unread"]==0
    assert b'@Atlas' in owner.call(chat+f"/timeline?around={canonical}")
    assert any(row["id"]==direct for row in owner.call(endpoint+"/insights/search?"+parse.urlencode(
        {"q":"Hello from:owner in:#general"}))["messages"])

    bot=owner.call(endpoint+"/bots",{"action":"create","name":"Build Agent"})
    member.call(endpoint+"/bots",code=403)
    bot_base=f"/api/v1/workspaces/{ws}/channels"
    bearer={"Authorization":"Bearer "+bot["token"]}
    assert not owner.call(bot_base,headers=bearer)["channels"]
    owner.call(endpoint+"/bots",{"action":"grant","id":bot["id"],"channel":general})
    assert owner.call(bot_base,headers=bearer)["channels"][0]["id"]==general
    bot_route=f"{bot_base}/{general}/messages"
    bot_post={"text":"Build finished","nonce":"build-15"}
    posted=owner.call(bot_route,bot_post,headers=bearer,code=201)["id"]
    assert owner.call(bot_route,bot_post,headers=bearer,code=201)["id"]==posted
    assert owner.call(bot_route,headers=bearer)["messages"][0]["author"]=="Build Agent"
    owner.call(f"{bot_base}/{private}/messages",headers=bearer,code=404)
    web_api=lambda method, data=None, **kwargs: outsider.call("/api/"+method,data,headers=bearer,**kwargs)
    assert web_api("auth.test")["team_id"]==f"T{ws}"
    assert web_api("conversations.list")["channels"][0]["id"]==f"C{general}"
    assert web_api(f"conversations.info?channel=C{private}")["error"]=="channel_not_found"
    form=parse.urlencode({"channel":f"C{general}","text":"*Slack-compatible* message","unfurl_links":"false"}).encode()
    slack_post=web_api("chat.postMessage",form,mime="application/x-www-form-urlencoded")
    assert slack_post["ok"], slack_post
    ts=slack_post["ts"]
    assert b"<strong>Slack-compatible</strong>" in owner.call(chat+"/timeline")
    slack_reply=web_api("chat.postMessage",{"channel":f"C{general}","thread_ts":ts,
        "blocks":[{"type":"section","text":{"type":"mrkdwn","text":"Block Kit text"}}]})
    assert slack_reply["ok"] and slack_reply["message"]["thread_ts"]==ts
    rep=web_api(f"conversations.replies?channel=C{general}&ts={ts}")
    assert rep["ok"] and [m["ts"] for m in rep["messages"]]==[ts,slack_reply["ts"]]
    assert web_api("reactions.add",{"channel":f"C{general}","timestamp":ts,"name":"thumbsup"})["ok"]
    assert web_api("reactions.remove",{"channel":f"C{general}","timestamp":ts,"name":"thumbsup"})["ok"]
    assert web_api("chat.update",{"channel":f"C{general}","ts":ts,"text":"Edited by Web API"})["ok"]
    owner.settings(ws,"edit-window",{"minutes":0})
    assert web_api("chat.update",{"channel":f"C{general}","ts":ts,"text":"Editing disabled"})["error"]=="cant_update_message"
    owner.settings(ws,"edit-window",{"minutes":120})
    assert web_api("chat.delete",{"channel":f"C{general}","ts":slack_reply["ts"]})["ok"]
    deleted_reply=web_api(f"conversations.replies?channel=C{general}&ts={ts}")["messages"][1]
    assert deleted_reply["text"]=="Message deleted" and "blocks" not in deleted_reply
    webhook=owner.settings(ws,"integration",{"name":"Slack Webhook","kind":"inbound","channel":general})
    assert outsider.call("/hooks/slack/"+webhook["token"],{"text":"Hello from compatible webhook"})==b"ok"
    # Integrations send neither a cookie nor an Origin, and need no proxy rule to add one.
    assert Client(base).call("/hooks/slack/"+webhook["token"],{"text":"Hello without an Origin"},origin=False)==b"ok"
    assert Client(base).call("/hooks/messages",{"text":"Hook without an Origin"},origin=False,
                             headers={"Authorization":"Bearer "+webhook["token"]},code=201)
    assert b"Hello from compatible webhook" in owner.call(chat+"/timeline")
    # Slack-style form posts bind through a contract that skips fields Chat ignores.
    extra=parse.urlencode({"channel":f"C{general}","text":"Form with extras","team_id":"T1","as_user":"true",
        "mrkdwn":"true","icon_emoji":":robot_face:","blocks":json.dumps([{"type":"section",
        "text":{"type":"mrkdwn","text":"Form *blocks*"}}])}).encode()
    form_post=web_api("chat.postMessage",extra,mime="application/x-www-form-urlencoded")
    assert form_post["ok"] and form_post["message"]["blocks"][0]["text"]["text"]=="Form *blocks*", form_post
    duplicate=parse.urlencode([("channel",f"C{general}"),("text","a"),("text","b")]).encode()
    dup=web_api("chat.postMessage",duplicate,mime="application/x-www-form-urlencoded"); assert dup.get("error")=="invalid_arguments", dup
    hook_form=parse.urlencode({"text":"Hook form with extras","username":"ci","icon_url":"https://example.test/i.png"}).encode()
    assert outsider.call("/hooks/slack/"+webhook["token"],hook_form,mime="application/x-www-form-urlencoded")==b"ok"
    assert b"Hook form with extras" in owner.call(chat+"/timeline")
    # Contract-bound writes reject malformed input with each handler's existing message.
    assert owner.call(chat+"/command",{"text":None},code=422)["error"]=="Enter a slash command."
    assert owner.call(chat+"/command",{"text":"/x","extra":1},code=422)["error"]=="Enter a slash command."
    member.call("/activity",{"id":"1"},code=422)
    late={"body":"Contract check","due":int(time.time())+600,"nonce":"contract-check"}
    schedule_error="Choose a future send time within one year and enter a message."
    assert owner.call(chat+"/scheduled",{**late,"extra":True},code=422)["error"]==schedule_error
    assert owner.call(chat+"/scheduled",{**late,"body":"x"*32001},code=422)["error"]==schedule_error
    assert owner.call(chat+"/scheduled",{**late,"nonce":None},code=422)["error"]==schedule_error
    assert owner.call(chat+"/scheduled",{**late,"due":"soon"},code=422)["error"]==schedule_error
    owner.call(endpoint+"/bots",{"action":"promote","id":bot["id"]},code=422)
    owner.call(chat+"/resources",{"action":"move","id":1,"direction":5},code=422)
    owner.call(chat+"/resources",{"action":"save","kind":"folder","title":"Null link","url":None})
    owner.call("/notifications/push",{"endpoint":"https://fcm.googleapis.com/fcm/send/x",
        "keys":{"p256dh":"a","auth":"b"*23}},code=422)
    assert owner.call(chat+"/details/update",{"name":"n"*81},code=422)["error"].startswith("Start the channel name")
    owner.settings(ws,"dm",{"users":list(range(1,10))},code=422)
    owner.settings(ws,"dm",{"users":["2"]},code=422)
    owner.settings(ws,"edit-window",{"minutes":120,"ignored":"form field"})
    owner.call("/account/appearance",{"theme":"device","font":"default","gradient":"yes"},code=422)
    assert Client(base).call("/authenticate/login",{"email":"owner@example.test","password":"p"*257},
                             code=422)["error"].startswith("Enter a valid email and password")
    assert owner.call(chat+"/command",{"text":"/unconfigured command"})["handled"] is False
    assert owner.call("/account/appearance",{"theme":"device","font":"default","corner_radius":"full"})["corner_radius"]=="full"
    member.call(chat+"/messages/pin",{"id":root_message})
    assert b"Subscribe to this discussion" in owner.call(chat+"/resources?view=pins")
    member.call(chat+"/messages/unpin",{"id":root_message})
    assert b"No pinned messages yet" in owner.call(chat+"/resources?view=pins")
    member.call(chat+"/resources",{"action":"save","kind":"folder","title":"Project links"})
    with sqlite3.connect(database) as conn:
        folder=conn.execute("SELECT id FROM channel_bookmarks WHERE title='Project links'").fetchone()[0]
    member.call(chat+"/resources",{"action":"save","kind":"link","url":"https://example.com/docs","title":"A handbook","parent":folder})
    assert b"A handbook" in owner.call(chat+"/resources")
    guest.call(f"{endpoint}/c/{onboarding_private}/resources",code=404)
    assert b"Files" in member.call(endpoint+"/files")
    moderation(owner,member,ws,database,bot,outsider)
    owner.call(endpoint+"/bots",{"action":"disable","id":bot["id"]})
    owner.call(bot_route,headers=bearer,code=401)
    assert web_api("auth.test")["error"]=="invalid_auth"

    owner_change=owner.call(update_path)
    member_change=member.call(update_path)
    due=int(time.time())+5
    payload={"body":"Durable scheduled message\nSecond line","due":due,"nonce":"schedule-http"}
    queued=owner.call(chat+"/scheduled",payload,code=201)["id"]
    queued_change=owner.call(update_path+"&known="+owner_change["cursor"])
    assert queued_change["scheduled"]!=owner_change["scheduled"]
    assert queued_change["channel_revision"]==owner_change["channel_revision"]
    assert member.call(update_path+"&known="+member_change["cursor"],code=204)==b""
    assert owner.call(chat+"/scheduled",payload,code=201)["id"]==queued
    assert owner.call(endpoint+"/scheduled")[0]["id"]==queued
    fragment=owner.call(chat+"/scheduled?fragment=1")
    assert b'class="message scheduled-message"' in fragment and b'>Scheduled</span>' in fragment and b'>Edit</button>' in fragment
    assert b"Durable scheduled message" in owner.call(endpoint+f"/scheduled/{queued}")
    assert not member.call(chat+"/scheduled")
    member.call(endpoint+f"/scheduled/{queued}",code=404)
    edited={"id":queued,"generation":1,"body":"Edited durable scheduled message","due":due+4}
    assert owner.call(chat+"/scheduled",edited)["id"]==queued
    assert owner.call(update_path+"&known="+queued_change["cursor"])["scheduled"]!=queued_change["scheduled"]
    assert owner.call(chat+"/scheduled",edited)["id"]==queued
    owner.call(chat+"/scheduled",dict(edited,body="Stale scheduled edit"),code=409)
    owner.call(endpoint+"/scheduled",{"id":queued,"generation":1},code=404)
    cancelled=owner.call(chat+"/scheduled",dict(payload,body="Cancelled message",nonce="cancel-http"),code=201)["id"]
    owner.call(endpoint+"/scheduled",{"id":cancelled})
    scheduled_reply=owner.call(chat+"/scheduled",dict(payload,body="Queued thread reply",nonce="scheduled-reply",
        due=due+120,thread=root_message),code=201)["id"]
    assert b"Queued thread reply" not in owner.call(chat+"/scheduled?fragment=1")
    assert b"Queued thread reply" in owner.call(chat+f"/scheduled?fragment=1&thread={root_message}")
    owner.call(endpoint+"/scheduled",{"id":scheduled_reply,"generation":1})
    expired=time.monotonic()+16
    while time.time()<due+2:
        assert b"Edited durable scheduled message" not in owner.call(chat+"/timeline")
        time.sleep(.25)
    while b"Edited durable scheduled message" not in owner.call(chat+"/timeline"):
        assert time.monotonic()<expired, "bare worker missed the scheduled job"
        time.sleep(.25)
    assert b"Cancelled message" not in owner.call(chat+"/timeline")
    assert not owner.call(endpoint+"/scheduled")
    owner.call(f"{endpoint}/c/{dm}/details/hide",{})
    assert dm not in [r["id"] for r in owner.call(endpoint+"/state")["channels"]]
    assert b"Closed direct message" in owner.call(endpoint+"/panels/archived?fragment=1")
    assert owner.settings(ws,"dm",{"user":mid})["id"]==dm
    lifecycle=owner.settings(ws,"channel",{"name":"lifecycle"})["id"]
    target=f"{endpoint}/c/{lifecycle}"
    owner.call(target+"/messages/send",{"body":"Archive retains this text"})
    owner.call(target+"/details/archive",{})
    assert lifecycle not in [r["id"] for r in owner.call(endpoint+"/state")["channels"]]
    assert b"Archive retains this text" in owner.call(target+"/timeline")
    owner.call(target+"/messages/send",{"body":"Closed"},code=409)
    owner.call(target+"/details/restore",{})
    owner.call(target+"/messages/send",{"body":"Restored"})
    owner.call(target+"/details/archive",{})
    owner.call(target+"/details/delete",{})
    owner.call(target+"/timeline",code=404)
    # Behind a proxy every peer is loopback: a full network bucket must not block other accounts.
    bucket=int(time.time())//300
    network=hashlib.sha256(b"password:network:127.0.0.1").hexdigest()
    with sqlite3.connect(database) as conn:
        conn.executemany("INSERT OR REPLACE INTO sign_in_limits(key,bucket,attempts) VALUES(?,?,250)",
                         [(network,bucket),(network,bucket+1)])
    flood=Client(base)
    for _ in range(14):
        flood.call("/authenticate/login",{"email":"nobody@example.test","password":"wrong-password"},code=401)
    flood.call("/authenticate/login",{"email":"nobody@example.test","password":"wrong-password"},code=429)
    Client(base).call("/authenticate/login",{"email":"owner@example.test","password":"chat-test-pwd"})
    # The loopback proxy is trusted by default: a forwarded visitor's full bucket blocks only that visitor.
    visitor=hashlib.sha256(b"password:network:203.0.113.9").hexdigest()
    with sqlite3.connect(database) as conn:
        conn.executemany("INSERT OR REPLACE INTO sign_in_limits(key,bucket,attempts) VALUES(?,?,250)",
                         [(visitor,bucket),(visitor,bucket+1)])
    owner_login={"email":"owner@example.test","password":"chat-test-pwd"}
    Client(base).call("/authenticate/login",owner_login,headers={"X-Forwarded-For":"203.0.113.9"},code=429)
    Client(base).call("/authenticate/login",owner_login,headers={"X-Forwarded-For":"198.51.100.4"})
    thread_directory(owner,member,guest,outsider,ws,general,dm,other,database)
    attachment_previews(owner,member,outsider,ws,database)
    with sqlite3.connect(database) as conn:
        assert conn.execute("PRAGMA integrity_check").fetchone()==("ok",)
        assert conn.execute("PRAGMA foreign_key_check").fetchall()==[]
    rollups_consistent(database)
    untrusted_markup(owner, database, ws)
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
