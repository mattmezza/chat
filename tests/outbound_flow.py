"""Verify durable signed delivery against an isolated HTTPS receiver."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
import hashlib
import hmac
import json
import os
from pathlib import Path
import re
from urllib.parse import parse_qs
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
                result = b'{"response_type":"in_channel","text":"The slash fixture replied."}' if self.path == "/slash" else b''
                self.send_response(503 if self.path == "/retry" else 202)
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
    sent=client.call(f"/w/{ws}/c/{ch}/messages/send",{"body":"Signed local fixture"})["id"]
    deadline=time.monotonic()+18
    with sqlite3.connect(db) as conn:
        while time.monotonic() < deadline:
            receipts=conn.execute("SELECT integration_id,status,tries,next>unixepoch() FROM deliveries ORDER BY integration_id").fetchall()
            if len(receipts)==3 and receipts[0][1]=="delivered" and receipts[1][2]==1 and receipts[2][1]=="delivered":
                break
            time.sleep(.2)
    assert receipts==[(hook["id"],"delivered",1,1),(retry["id"],"pending",1,1),(slack["id"],"delivered",1,1)],(receipts,(folder/"chat.log").read_text())
    result=next(json.loads(line) for line in (folder/"deliveries.jsonl").read_text().splitlines() if json.loads(line)["path"]=="/ok")
    expected=hmac.new(hook["token"].encode(),result["body"].encode(),hashlib.sha256).hexdigest()
    assert hmac.compare_digest(result["signature"],"sha256="+expected)
    message=json.loads(result["body"])
    assert (message["type"],message["id"],message["text"])==("message.created",sent,"Signed local fixture")
    def slack_delivery(path,token):
        result=next(record for line in (folder/"deliveries.jsonl").read_text().splitlines()
                    if (record:=json.loads(line))["path"]==path)
        signed=f"v0:{result['timestamp']}:{result['body']}"
        expected=hmac.new(token.encode(),signed.encode(),hashlib.sha256).hexdigest()
        assert hmac.compare_digest(result["slack_signature"],"v0="+expected)
        return result["body"]
    event=json.loads(slack_delivery("/events",slack["token"]))
    assert event["type"]=="event_callback" and event["event"]["channel"]==f"C{ch}"
    room=f"/w/{ws}/c/{ch}"
    assert client.call(room+"/command",{"text":"/hello teammates"})["handled"]
    command=parse_qs(slack_delivery("/slash",slash["token"]))
    assert command["text"]==["teammates"] and command["channel_id"]==[f"C{ch}"]
    assert b"The slash fixture replied." in client.call(room+"/timeline")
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
    assert client.call(callback,{"response_type":"in_channel","text":"A delayed slash response."})==b"ok"
    assert b"A delayed slash response." in client.call(room+"/timeline")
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
