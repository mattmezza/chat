"""Verify the actual HTTPS authorization-code flow through Dex, OAuth2 Proxy and Caddy."""
import base64
from contextlib import ExitStack
from html.parser import HTMLParser
from http.cookiejar import CookieJar
import json
import os
from pathlib import Path
import re
import secrets
import socket
import sqlite3
import ssl
import subprocess
from tempfile import TemporaryDirectory
import time
from urllib import error, parse, request

APP = Path(os.environ.get("CHAT_TEST_APP","build/app")).resolve()
DEX = "ghcr.io/dexidp/dex:v2.46.1"
PROXY = "quay.io/oauth2-proxy/oauth2-proxy:v7.15.6"
CADDY = "caddy:2.11.9-alpine"

def ports(num):
    with ExitStack() as stack:
        sockets=[stack.enter_context(socket.socket()) for _ in range(num)]
        for sock in sockets:
            sock.bind(("127.0.0.1",0))
        return [sock.getsockname()[1] for sock in sockets]

def run_container(stack,path,image,args,environment=None):
    env=dict(os.environ,**(environment or {}))
    command=["docker","run","--rm","-d","--network","host","--user",f"{os.getuid()}:{os.getgid()}",
             "--mount",f"type=bind,src={path},dst=/fixture","--cap-drop=ALL"]
    for name in environment or {}:
        command+=["-e",name]
    container=subprocess.check_output(command+[image,*args],env=env,timeout=60,text=True).strip()
    stack.callback(subprocess.run,["docker","stop","--time","3",container],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=10)
    return container

def wait_for(url,context=None,container=None):
    opener=request.build_opener(request.HTTPSHandler(context=context))
    deadline=time.monotonic()+20
    while time.monotonic()<deadline:
        try:
            with opener.open(url,timeout=1) as response:
                return response.read()
        except OSError:
            time.sleep(.2)
    if container:
        subprocess.run(["docker","logs","--tail","30",container],check=False)
    raise RuntimeError(f"Service at {url} did not start")

class DexLogin(HTMLParser):
    def __init__(self):
        super().__init__()
        self.current=None
        self.fields=None
    def handle_starttag(self,tag,attrs):
        attributes=dict(attrs)
        if tag=="form" and attributes.get("method","").lower()=="post":
            self.current=(attributes.get("action",""),{})
        if tag=="input" and self.current and attributes.get("name"):
            self.current[1][attributes["name"]]=attributes.get("value","")
    def handle_endtag(self,tag):
        if tag=="form" and self.current:
            if {"login","password"}<=self.current[1].keys():
                self.fields=self.current
            self.current=None

with TemporaryDirectory(prefix="chat-oidc-") as folder, ExitStack() as stack:
    temp=Path(folder)
    dex_port,proxy_port,app_port,edge_port=ports(4)
    base=f"https://127.0.0.1:{edge_port}"
    issuer=f"https://127.0.0.1:{dex_port}/dex"
    cert=temp/"cert.pem"
    pkey=temp/"key.pem"
    subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=127.0.0.1",
                    "-addext","subjectAltName=IP:127.0.0.1","-keyout",pkey,"-out",cert],
                   check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    context=ssl.create_default_context(cafile=cert)
    password=secrets.token_hex(20)
    bcrypt=subprocess.check_output(["mkpasswd","--method=bcrypt","--rounds=10","--stdin"],input=password+"\n",text=True).strip()
    oauth_secret=secrets.token_hex(32)
    broker_key=secrets.token_hex(32)
    email="person@example.test"
    (temp/"dex.json").write_text(json.dumps({
        "issuer":issuer,"storage":{"type":"memory"},
        "web":{"https":f"127.0.0.1:{dex_port}","tlsCert":"/fixture/cert.pem","tlsKey":"/fixture/key.pem"},
        "oauth2":{"skipApprovalScreen":True,"responseTypes":["code"]},"enablePasswordDB":True,
        "staticClients":[{"id":"chat-test","name":"Chat fixture","secret":oauth_secret,"redirectURIs":[base+"/oauth2/callback"]}],
        "staticPasswords":[{"email":email,"username":"person","hash":bcrypt,"userID":"chat-fixture-subject"}]
    }))
    dex=run_container(stack,folder,DEX,["dex","serve","/fixture/dex.json"])
    wait_for(issuer+"/.well-known/openid-configuration",context,dex)

    broker_config=Path("deploy/oauth2-proxy.cfg.example").read_text().replace("127.0.0.1:4180",f"127.0.0.1:{proxy_port}").replace("https://chat.example.com",base).replace("example.com","example.test")
    (temp/"oauth2-proxy.cfg").write_text(broker_config)
    proxy_args=["--config=/fixture/oauth2-proxy.cfg",f"--oidc-issuer-url={issuer}",
        "--client-id=chat-test",f"--client-secret={oauth_secret}",
        "--cookie-secret="+base64.urlsafe_b64encode(secrets.token_bytes(32)).decode(),
        "--approval-prompt=auto","--provider-ca-file=/fixture/cert.pem"]
    proxy=run_container(stack,folder,PROXY,proxy_args)
    wait_for(f"http://127.0.0.1:{proxy_port}/ping",container=proxy)
    config=Path("deploy/Caddyfile").read_text()
    config=config.replace("{$CHAT_EDGE_HOST:chat.example.com} {",base+" {\n    tls /fixture/cert.pem /fixture/key.pem")
    (temp/"Caddyfile").write_text("{\n    admin off\n    auto_https disable_redirects\n}\n"+config)
    edge=run_container(stack,folder,CADDY,["caddy","run","--config","/fixture/Caddyfile","--adapter","caddyfile"],{
        "CHAT_BROKER_UPSTREAM":f"127.0.0.1:{proxy_port}","CHAT_WEB_UPSTREAM":f"127.0.0.1:{app_port}","CHAT_SSO_KEY":broker_key
    })

    env=dict(os.environ,BARE_ORIGIN=base,BARE_HOST=parse.urlsplit(base).netloc,BARE_LISTEN=f"127.0.0.1:{app_port}",
             BARE_DB=str(temp/"workspace.db"),CHAT_UPLOAD_DIR=str(temp/"uploads"),CHAT_BLOB_DIR=str(temp/"objects"),CHAT_SSO_KEY=broker_key,CHAT_SSO_ISSUER=issuer)
    for name in ["CHAT_DEMO","CHAT_OPEN_SIGNUP","BARE_STANDALONE","BARE_TLS_CERT","BARE_TLS_KEY"]:
        env.pop(name,None)
    subprocess.run([APP,"migrate","apply"],env=env,check=True,stdout=subprocess.DEVNULL)
    log=stack.enter_context((temp/"chat.log").open("wb"))
    app=subprocess.Popen([APP,"serve"],env=env,stdout=log,stderr=log)
    def stop_app():
        app.terminate()
        app.wait(timeout=15)
    stack.callback(stop_app)
    wait_for(base+"/health/ready",context,edge)

    def browser():
        return request.build_opener(request.HTTPSHandler(context=context),request.HTTPCookieProcessor(CookieJar()))

    def post(client,route,data,csrf=""):
        headers={"Origin":base,"Content-Type":"application/json"}
        if csrf:
            headers["X-CSRF-Token"]=csrf
        with client.open(request.Request(base+route,data=json.dumps(data).encode(),headers=headers),timeout=8) as response:
            return json.load(response)
    owner=browser()
    post(owner,"/authenticate/register",{"name":"OIDC test owner","email":"owner@example.test","password":"local-test-password"})
    with owner.open(base+"/",timeout=8) as response:
        token=re.search(rb'<meta name="csrf-token" content="([a-f0-9]+)">',response.read())[1].decode()
    with owner.open(base+"/state",timeout=8) as response:
        ws=json.load(response)["workspaces"][0]["id"]
    post(owner,f"/w/{ws}/settings/invite",{"email":email,"role":"member"},token)

    try:
        browser().open(request.Request(base+"/auth/sso",headers={
            "X-Chat-Broker-Key":broker_key,"X-Chat-SSO-Email":email,"X-Chat-SSO-Subject":"fake"
        }),timeout=8)
    except error.HTTPError as denied:
        assert denied.code==401
    else:
        raise AssertionError("The edge accepted client-supplied SSO assertions")

    guest=browser()
    with guest.open(base+"/login",timeout=8) as response:
        assert b"/oauth2/start?rd=%2Fauth%2Fsso" in response.read()
    with guest.open(base+"/oauth2/start?rd=%2Fauth%2Fsso",timeout=8) as response:
        form_url=response.geturl()
        assert form_url.startswith(issuer+"/"),form_url
        parser=DexLogin()
        parser.feed(response.read().decode())
    target,fields=parser.fields
    fields.update(login=email,password=password)
    with guest.open(request.Request(parse.urljoin(form_url,target),data=parse.urlencode(fields).encode()),timeout=10) as response:
        page=response.read()
        assert response.geturl()==base+"/", (response.geturl(),re.search(rb"<title>(.*?)</title>",page,re.S))
        assert b"csrf-token" in page
    with guest.open(base+"/state",timeout=8) as response:
        identity=json.load(response)
        assert identity["me"]["email"]==email and identity["workspaces"][0]["role"]=="member"
    with sqlite3.connect(env["BARE_DB"]) as database:
        stored=database.execute("SELECT issuer,subject FROM users WHERE email=?",(email,)).fetchone()
        assert stored[0]==issuer and stored[1] and stored[1] != email,stored
    print("OIDC authorization-code login passed with Dex, OAuth2 Proxy and Caddy")
