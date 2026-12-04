"""Verify durable signed delivery against an isolated HTTPS receiver."""
from contextlib import ExitStack
import hashlib
import hmac
import json
import os
from pathlib import Path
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
    ip="203.0.113.15"
    subprocess.run(["docker","network","create","--internal","--subnet","203.0.113.0/24",network],check=True,stdout=subprocess.DEVNULL)
    stack.callback(subprocess.run,["docker","network","rm",network],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    cert=folder/"cert.pem"
    private=folder/"key.pem"
    subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj",f"/CN={ip}",
                    "-addext",f"subjectAltName=IP:{ip}","-keyout",private,"-out",cert],
                   check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    (folder/"receive.py").write_text(dedent("""
        import json
        from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
        import ssl

        class Receiver(BaseHTTPRequestHandler):
            def do_POST(self):
                body = self.rfile.read(int(self.headers["Content-Length"])).decode()
                with open("/fixture/deliveries.jsonl", "a") as output:
                    output.write(json.dumps({
                        "body": body, "signature": self.headers["X-Chat-Signature"],
                        "id": self.headers["X-Chat-Delivery"], "path": self.path
                    }) + "\\n")
                self.send_response(503 if self.path == "/retry" else 202)
                self.send_header("Content-Length", "0")
                self.end_headers()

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
    sent=client.call(f"/w/{ws}/c/{ch}/messages/send",{"body":"Signed local fixture"})["id"]
    deadline=time.monotonic()+18
    with sqlite3.connect(db) as conn:
        while time.monotonic() < deadline:
            receipts=conn.execute("SELECT integration_id,status,tries,next>unixepoch() FROM deliveries ORDER BY integration_id").fetchall()
            if len(receipts)==2 and receipts[0][1]=="delivered" and receipts[1][2]==1:
                break
            time.sleep(.2)
    assert receipts==[(hook["id"],"delivered",1,1),(retry["id"],"pending",1,1)],(receipts,(folder/"chat.log").read_text())
    result=next(json.loads(line) for line in (folder/"deliveries.jsonl").read_text().splitlines() if json.loads(line)["path"]=="/ok")
    expected=hmac.new(hook["token"].encode(),result["body"].encode(),hashlib.sha256).hexdigest()
    assert hmac.compare_digest(result["signature"],"sha256="+expected)
    message=json.loads(result["body"])
    assert (message["type"],message["id"],message["text"])==("message.created",sent,"Signed local fixture")
    print("Outbound HTTPS signatures, delivery receipts, and retry scheduling passed")
