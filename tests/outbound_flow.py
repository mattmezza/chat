"""Verify durable signed delivery against an isolated HTTPS receiver."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
import hashlib
import hmac
import json
import os
from pathlib import Path
import re
from urllib.parse import parse_qs, urlsplit
import secrets
import socket
import ssl
import sqlite3
import subprocess
from tempfile import TemporaryDirectory
from textwrap import dedent
import time

from http_flows import Client, app

with TemporaryDirectory(prefix="chat-hooks-") as temp, ExitStack() as stack:
    folder=Path(temp)
    network="chat-hooks-"+secrets.token_hex(5)
    # Link previews refuse documentation and private ranges, so the isolated fixture network takes a global
    # block that is not announced on the public Internet. --internal keeps it to this host for the test.
    ip="6.88.0.15"
    subprocess.run(["docker","network","create","--internal","--subnet","6.88.0.0/24",network],check=True,stdout=subprocess.DEVNULL)
    stack.callback(subprocess.run,["docker","network","rm",network],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    cert=folder/"cert.pem"
    private=folder/"key.pem"
    subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj",f"/CN={ip}",
                    "-addext",f"subjectAltName=IP:{ip}","-keyout",private,"-out",cert],
                   check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    (folder/"receive.py").write_text(dedent("""
        from base64 import b64decode
        import json
        from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
        import ssl
        from threading import Thread
        import time

        attempts = {}

        class Receiver(BaseHTTPRequestHandler):
            def do_GET(self):
                icon = self.path == "/favicon.png"
                payload = b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMB/6HLy6sAAAAASUVORK5CYII=") if icon else (
                    b'<html><head><title>Fallback title</title>'
                    b'<meta content="Chat &amp; Docs" property="og:title">'
                    b'<meta name="description" content="Preview from a public page.">'
                    b'<link rel="icon" href="/favicon.png"></head></html>')
                self.send_response(200)
                self.send_header("Content-Type", "image/png" if icon else "text/html")
                self.send_header("Content-Length", str(len(payload)))
                self.end_headers()
                self.wfile.write(payload)

            def do_POST(self):
                body = self.rfile.read(int(self.headers["Content-Length"])).decode()
                if self.path == "/slow":
                    time.sleep(2)
                with open("/fixture/deliveries.jsonl", "a") as output:
                    output.write(json.dumps({
                        "body": body, "signature": self.headers["X-Chat-Signature"],
                        "slack_signature": self.headers["X-Slack-Signature"], "timestamp": self.headers["X-Slack-Request-Timestamp"],
                        "id": self.headers["X-Chat-Delivery"], "path": self.path
                    }) + "\\n")
                result = {
                    "/slash": b'{"response_type":"in_channel","text":"The slash fixture replied."}',
                    "/private": b'{"text":"Only the caller receives this."}',
                    "/public-empty": b'{"response_type":"in_channel"}',
                    "/group": b'{"response_type":"in_channel","text":"Shared group DM reply."}',
                }.get(self.path, b'')
                if self.path == "/group" and "membership-race" in body:
                    time.sleep(1)
                if self.path == "/redirect":
                    self.send_response(307)
                    self.send_header("Location", "https://" + self.headers["Host"] + "/redirect-target")
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                attempts[self.path] = attempts.get(self.path, 0) + 1
                # /flaky* endpoints refuse their first delivery, so the second attempt succeeds.
                failed = self.path == "/retry" or (self.path.startswith("/flaky") and attempts[self.path] == 1)
                self.send_response(503 if failed else 202)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(result)))
                self.end_headers()
                self.wfile.write(result)

        http = ThreadingHTTPServer(("0.0.0.0", 80), Receiver)
        Thread(target=http.serve_forever, daemon=True).start()
        server = ThreadingHTTPServer(("0.0.0.0", 8443), Receiver)
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.load_cert_chain("/fixture/cert.pem", "/fixture/key.pem")
        server.socket = tls.wrap_socket(server.socket, server_side=True)
        server.serve_forever()
    """))
    container = subprocess.check_output(["docker","run","--rm","-d","--network",network,"--ip",ip,"--cap-drop=ALL",
        "--user",f"{os.getuid()}:{os.getgid()}","--mount",f"type=bind,src={temp},dst=/fixture",
        "python:3.14-slim","python","/fixture/receive.py"],text=True,timeout=25).strip()
    stack.callback(subprocess.run,["docker","stop","--time","3",container],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=10)
    tls=ssl.create_default_context(cafile=cert)
    limit=time.monotonic()+8
    while True:
        try:
            with socket.create_connection((ip,8443),timeout=1) as raw:
                with tls.wrap_socket(raw,server_hostname=ip):
                    break
        except OSError as reason:
            if time.monotonic()>limit:
                subprocess.run(["docker","logs","--tail","20",container],check=False)
                raise RuntimeError(f"HTTPS test receiver is unreachable: {reason}") from reason
            time.sleep(.3)
    with socket.socket() as listener:
        listener.bind(("127.0.0.1",0))
        address=f"127.0.0.1:{listener.getsockname()[1]}"
    db=folder/"chat.db"
    env=dict(os.environ,BARE_DB=str(db),CHAT_UPLOAD_DIR=str(folder/"uploads"),CHAT_BLOB_DIR=str(folder/"objects"),BARE_LISTEN=address,CHAT_WEBHOOK_CA_FILE=str(cert))
    for name in ["BARE_ORIGIN","BARE_HOST","BARE_STANDALONE","CHAT_DEMO","CHAT_OPEN_SIGNUP"]:
        env.pop(name,None)
    env["BARE_ORIGIN"]="http://"+address
    env.pop("CHAT_LINK_FETCH",None)
    subprocess.run([app,"migrate","apply"],env=env,check=True,stdout=subprocess.DEVNULL)
    with (folder/"chat.log").open("wb") as log:
        proc=subprocess.Popen([app,"serve"],env=env,stdout=subprocess.PIPE,stderr=log)
        assert b"listening" in proc.stdout.readline()
    def stop():
        proc.terminate(); proc.wait(timeout=30)
    stack.callback(stop)
    client=Client("http://"+address)
    client.register("owner@hooks.example","Webhook Owner")
    ws=client.call("/state")["workspaces"][0]["id"]
    ch=client.call(f"/w/{ws}/state")["channels"][0]["id"]
    hook=client.settings(ws,"integration",{"name":"Receiver","kind":"outbound","channel":ch,"endpoint":f"https://{ip}:8443/ok"})
    retry=client.settings(ws,"integration",{"name":"Retry","kind":"outbound","channel":ch,"endpoint":f"https://{ip}:8443/retry"})
    slack=client.settings(ws,"integration",{"name":"Slack events","kind":"slack-events","channel":ch,"endpoint":f"https://{ip}:8443/events"})
    slash=client.settings(ws,"integration",{"name":"Slash","kind":"slack-command","channel":ch,"endpoint":f"https://{ip}:8443/slash","command":"/hello"})
    flaky=client.settings(ws,"integration",{"name":"Flaky","kind":"outbound","channel":ch,"endpoint":f"https://{ip}:8443/flaky"})
    sent=client.call(f"/w/{ws}/c/{ch}/messages/send",{"body":"Signed local fixture"})["id"]
    def records(path):
        return [record for line in (folder/"deliveries.jsonl").read_text().splitlines() if (record:=json.loads(line))["path"]==path]
    def outbox(message):
        with sqlite3.connect(db) as conn:
            return {row[0]:row[1:] for row in conn.execute("SELECT subscription,status,attempts,last_status,id "
                "FROM bare_webhook_deliveries WHERE reference=?",(f"message:{message}",))}
    def wait(ready,seconds=18):
        deadline=time.monotonic()+seconds
        while not (found:=ready()) and time.monotonic()<deadline:
            time.sleep(.2)
        return found
    key=lambda integration:f"integration:{integration['id']}"
    wait(lambda:(rows:=outbox(sent)) and rows[key(flaky)][0]=="delivered" and rows[key(retry)][1]>=2)
    receipts=outbox(sent)
    assert {name:row[:2] for name,row in receipts.items() if name!=key(retry)}=={
        key(hook):("delivered",1),key(slack):("delivered",1),key(flaky):("delivered",2)},(receipts,(folder/"chat.log").read_text())
    assert receipts[key(retry)][0]=="pending" and receipts[key(retry)][2]==503,receipts
    result=records("/ok")[0]
    expected=hmac.new(hook["token"].encode(),result["body"].encode(),hashlib.sha256).hexdigest()
    assert hmac.compare_digest(result["signature"],"sha256="+expected)
    # X-Chat-Delivery is bare's 64-hex delivery ID, and a retry resends the same one.
    assert result["id"]==receipts[key(hook)][3] and re.fullmatch("[0-9a-f]{64}",result["id"])
    assert [record["id"] for record in records("/flaky")]==[receipts[key(flaky)][3]]*2
    assert len({record["id"] for record in records("/retry")})==1
    message=json.loads(result["body"])
    assert (message["type"],message["id"],message["text"])==("message.created",sent,"Signed local fixture")
    def slack_delivery(path,token,attempt=0):
        result=records(path)[attempt]
        signed=f"v0:{result['timestamp']}:{result['body']}"
        expected=hmac.new(token.encode(),signed.encode(),hashlib.sha256).hexdigest()
        assert hmac.compare_digest(result["slack_signature"],"v0="+expected)
        return result["body"]
    event=json.loads(slack_delivery("/events",slack["token"]))
    assert event["type"]=="event_callback" and event["event"]["channel"]==f"C{ch}"
    assert records("/events")[0]["id"] is None
    # A Web API edit rewrites a delivery that has not gone out yet; a delete cancels it.
    edited=client.settings(ws,"integration",{"name":"Flaky events","kind":"slack-events","channel":ch,"endpoint":f"https://{ip}:8443/flaky-events"})
    bot=client.call(f"/w/{ws}/bots",{"action":"create","name":"Hook Agent"})
    client.call(f"/w/{ws}/bots",{"action":"grant","id":bot["id"],"channel":ch})
    web_api=lambda method,data:client.call("/api/"+method,data,headers={"Authorization":"Bearer "+bot["token"]})
    ts=web_api("chat.postMessage",{"channel":f"C{ch}","text":"Before the edit"})["ts"]
    assert web_api("chat.update",{"channel":f"C{ch}","ts":ts,"text":"Edited before delivery"})["ok"]
    assert wait(lambda:len(records("/flaky-events"))==2),records("/flaky-events")
    assert json.loads(slack_delivery("/flaky-events",edited["token"],1))["event"]["text"]=="Edited before delivery"
    doomed=web_api("chat.postMessage",{"channel":f"C{ch}","text":"Deleted before delivery"})["ts"]
    assert outbox(int(doomed.split(".")[1]))[key(retry)][0]=="pending"
    assert web_api("chat.delete",{"channel":f"C{ch}","ts":doomed})["ok"]
    assert outbox(int(doomed.split(".")[1]))=={}
    # Disabling an integration fails its queued deliveries; the admin page counts outcomes per integration.
    client.settings(ws,"integration-toggle",{"id":retry["id"],"enabled":False})
    assert wait(lambda:outbox(sent)[key(retry)][0]=="failed",40),outbox(sent)
    counts={row["id"]:(row["delivered"],row["failed"]) for row in client.call(f"/w/{ws}/insights/settings")["integrations"]}
    assert counts[hook["id"]][0]>=2 and counts[hook["id"]][1]==0 and counts[retry["id"]][1]>=1,counts
    assert counts[flaky["id"]][0]>=2 and counts[edited["id"]]==(1,0),counts
    room=f"/w/{ws}/c/{ch}"
    assert client.call(room+"/command",{"text":"/hello teammates"})["handled"]
    command=parse_qs(slack_delivery("/slash",slash["token"]))
    assert command["text"]==["teammates"] and command["channel_id"]==[f"C{ch}"]
    assert b"The slash fixture replied." in client.call(room+"/timeline")
    with sqlite3.connect(db) as conn:
        assert conn.execute("SELECT user_id,body FROM messages WHERE channel_id=? ORDER BY id DESC LIMIT 2",(ch,)).fetchall()==[
            (None,"The slash fixture replied."),(client.call("/state")["me"]["id"],"/hello teammates")]
    client.settings(ws,"integration",{"name":"Slow","kind":"slack-command","channel":ch,"endpoint":f"https://{ip}:8443/slow","command":"/slow"})
    def slow(_):
        try:
            client.call(room+"/command",{"text":"/slow"})
            return 200
        except AssertionError as failure:
            return failure.args[0][1]
    with ThreadPoolExecutor(3) as pool:  # a third concurrent outbound command is turned away
        statuses=sorted(pool.map(slow,range(3)))
    assert statuses==[200,200,503],statuses
    callback=command["response_url"][0].removeprefix(client.base)
    anonymous=Client(client.base)
    assert anonymous.call(callback,{"response_type":"in_channel","text":"A delayed slash response."},origin=False)==b"ok"
    assert b"A delayed slash response." in client.call(room+"/timeline")
    with sqlite3.connect(db) as conn:
        assert conn.execute("SELECT count(*) FROM messages WHERE channel_id=? AND body='/hello teammates'",(ch,)).fetchone()==(1,)

    endpoint=f"https://{ip}:8443"
    wide=client.settings(ws,"integration",{"name":"Workspace app","kind":"slack-command",
        "endpoint":endpoint+"/private","command":"/hello","command_hint":"[name]"})
    client.settings(ws,"integration",{"name":"Duplicate","kind":"slack-command",
        "endpoint":endpoint+"/private","command":"/hello"},code=422)
    echo=client.settings(ws,"integration",{"name":"Workspace echo","kind":"slack-command",
        "endpoint":endpoint+"/public-empty","command":"/echo"})
    assert client.call(room+"/commands?q=%2Fhel")==[{"command":"/hello","name":"Slash","hint":""}]
    member=Client(client.base)
    invitation=client.settings(ws,"invite",{"email":"peer@hooks.example","role":"member"})["url"]
    member.register("peer@hooks.example","Slash Peer",parse_qs(urlsplit(invitation).query)["invite"][0])
    peer=member.call("/state")["me"]["id"]
    outsider=Client(client.base)
    invitation=client.settings(ws,"invite",{"email":"other@hooks.example","role":"member"})["url"]
    outsider.register("other@hooks.example","Slash Outsider",parse_qs(urlsplit(invitation).query)["invite"][0])
    dm=client.settings(ws,"dm",{"users":[peer]})["id"]
    direct=f"/w/{ws}/c/{dm}"
    owner=client.call("/state")["me"]["id"]
    assert client.call(direct+"/commands?q=%2Fhel")==[{"command":"/hello","name":"Workspace app","hint":"[name]"}]
    outsider.call(direct+"/commands",code=404)
    outsider.call(direct+"/command",{"text":"/hello outsider"},code=404)
    client.call(direct+"/command",{"text":"/hello no csrf"},csrf=False,code=403)
    result=client.call(direct+"/command",{"text":"/hello team & café"})
    assert result["text"]=="Only the caller receives this."
    form=parse_qs(slack_delivery("/private",wide["token"]))
    assert form["channel_id"]==[f"D{dm}"] and form["channel_name"]==["directmessage"]
    assert form["user_id"]==[f"U{owner}"] and form["text"]==["team & café"]
    assert b"/hello team" not in member.call(direct+"/timeline")
    receipt=direct+"/command-replies/"+result["receipt"]
    delayed=urlsplit(form["response_url"][0]).path
    member.call(receipt,code=404)
    assert anonymous.call(delayed,{"text":"Just for the caller."},origin=False)==b"ok"
    assert client.call(receipt)=={"replies":["Just for the caller."],"done":False}
    assert b"Just for the caller." not in member.call(direct+"/timeline")
    assert anonymous.call(delayed,{"response_type":"in_channel","channel":f"C{ch}",
        "text":"A reply shared with the DM."},origin=False)==b"ok"
    assert b"A reply shared with the DM." in member.call(direct+"/timeline")
    assert b"A reply shared with the DM." not in client.call(room+"/timeline")
    assert b"/hello team" not in member.call(direct+"/timeline")
    assert client.call(direct+"/command",{"text":"/echo the invocation alone"})["handled"]
    assert b"/echo the invocation alone" in member.call(direct+"/timeline")
    assert parse_qs(slack_delivery("/public-empty",echo["token"]))["channel_id"]==[f"D{dm}"]
    group_app=client.settings(ws,"integration",{"name":"Group app","kind":"slack-command",
        "endpoint":endpoint+"/group","command":"/group"})
    other=outsider.call("/state")["me"]["id"]
    group=client.settings(ws,"dm",{"users":[peer,other]})["id"]
    group_room=f"/w/{ws}/c/{group}"
    assert client.call(group_room+"/command",{"text":"/group shared arguments"})["handled"]
    group_form=parse_qs(slack_delivery("/group",group_app["token"]))
    assert group_form["channel_id"]==[f"D{group}"] and group_form["channel_name"]==["directmessage"]
    timeline=member.call(group_room+"/timeline")
    assert b"/group shared arguments" in timeline and b"Shared group DM reply." in timeline
    with ThreadPoolExecutor(1) as pool:
        pending=pool.submit(client.call,group_room+"/command",{"text":"/group membership-race"},code=502)
        assert wait(lambda:len(records("/group"))==2,3)
        with sqlite3.connect(db) as conn:
            conn.execute("DELETE FROM channel_members WHERE channel_id=? AND user_id=?",(group,owner))
        pending.result()
    with sqlite3.connect(db) as conn:
        assert conn.execute("SELECT count(*) FROM messages WHERE channel_id=? AND body IN "
            "('/group membership-race','Shared group DM reply.')",(group,)).fetchone()==(1,)
    assert anonymous.call(urlsplit(group_form["response_url"][0]).path,
        {"response_type":"in_channel","text":"Caller left"},origin=False,code=404)==b"expired"
    client.settings(ws,"integration-toggle",{"id":wide["id"],"enabled":False})
    client.settings(ws,"integration-toggle",{"id":wide["id"],"enabled":True})
    anonymous.call(delayed,{"response_type":"in_channel","text":"Revoked reply"},origin=False,code=404)
    client.call(receipt,code=404)
    client.settings(ws,"integration",{"name":"Redirect","kind":"slack-command",
        "endpoint":endpoint+"/redirect","command":"/redirect"})
    client.call(room+"/command",{"text":"/redirect"},code=502)
    assert records("/redirect") and not records("/redirect-target")
    client.call(room+"/messages/send",{"body":f"Visit http://{ip}/docs for the documentation."})
    client.call(room+"/resources",{"action":"save","kind":"link","url":f"http://{ip}/docs","title":""})
    deadline=time.monotonic()+15
    while time.monotonic()<deadline:
        timeline=client.call(room+"/timeline")
        if b"Preview from a public page." in timeline:
            break
        time.sleep(.2)
    assert b"Chat &amp; Docs" in timeline and b"Preview from a public page." in timeline,timeline
    assert b"Chat &amp; Docs" in client.call(room+"/resources")
    assert b"\x89PNG" in client.call(re.search(rb'/link-icons/\d+',timeline)[0].decode())
    client.call("/account/messages",{"link_previews":False})
    assert b"Preview from a public page." not in client.call(room+"/timeline")
    # Loopback deployments get no Origin from integrations: the hook routes accept them without a proxy rule.
    inbound=client.settings(ws,"integration",{"name":"Inbound","kind":"inbound","channel":ch})
    anonymous=Client("http://"+address)
    assert anonymous.call("/hooks/slack/"+inbound["token"],{"text":"Loopback hook"},origin=False)==b"ok"
    anonymous.call("/hooks/slack/"+inbound["token"],{"text":"Cookie without Origin"},origin=False,
                   headers={"Cookie":"session=x"},code=403)
    print("Signed Chat and Slack delivery, slash responses, and link metadata passed")
