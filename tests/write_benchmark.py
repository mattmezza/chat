"""Compare a quiet workspace on a shared database and a dedicated one."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import math
import os
from pathlib import Path
import platform
import sqlite3
import subprocess
from tempfile import TemporaryDirectory
from threading import Event
import time
from urllib import error, request

from websockets.sync.client import connect

from http_flows import Client, app
from s3_flows import running
from workspace_placement import login


def summarize(samples):
    values = sorted(samples)
    return {field: round(values[math.ceil(len(values) * fraction) - 1], 2)
            for field, fraction in (("p50_ms", .5), ("p95_ms", .95), ("p99_ms", .99))}


def identity(client):
    workspace = client.call("/state")["workspaces"][0]
    channel = client.call(f"/w/{workspace['id']}/state")["channels"][0]["id"]
    return workspace, channel


def session_headers(client):
    cookies = [cookie for handler in client.http.handlers if hasattr(handler, "cookiejar") for cookie in handler.cookiejar]
    return {"Cookie": "; ".join(f"{c.name}={c.value}" for c in cookies), "X-CSRF-Token": client.csrf,
            "Origin": client.base, "Content-Type": "application/json"}


def send_message(url, headers, body):
    req = request.Request(url, data=json.dumps({"body": body}).encode(), headers=headers)
    with request.urlopen(req, timeout=12) as response:
        return json.load(response)["id"]


def endpoint(client, workspace, channel):
    return client.base + f"/w/{workspace['id']}/c/{channel}/messages/send"


def cookie_client(client, workspace):
    return connect(client.base.replace("http://", "ws://") + f"/w/{workspace['id']}/live", origin=client.base,
                   additional_headers={"Cookie": session_headers(client)["Cookie"]})


def probe_lock(database, ready, stop):
    samples, busy = [], 0
    with sqlite3.connect(database, isolation_level=None, timeout=1) as db:
        ready.wait(timeout=10)
        while not stop.is_set():
            start = time.perf_counter()
            try:
                db.execute("BEGIN IMMEDIATE")
                samples.append((time.perf_counter() - start) * 1000)
                db.execute("ROLLBACK")
            except sqlite3.OperationalError as failure:
                if failure.sqlite_errorcode != sqlite3.SQLITE_BUSY:
                    raise
                busy += 1
            stop.wait(.05)
    return {"samples": len(samples), "busy": busy, **(summarize(samples) if samples else {})}


def measure(quiet, hot, config, quiet_db, load):
    workspace, channel = identity(quiet)
    quiet_url, quiet_headers = endpoint(quiet, workspace, channel), session_headers(quiet)
    hot_scope, hot_channel = identity(hot)
    hot_url, hot_headers = endpoint(hot, hot_scope, hot_channel), session_headers(hot)
    do_load, stop = Event(), Event()

    def flood():
        samples, http_errors = [], {}
        do_load.wait(timeout=10)
        while not stop.is_set():
            start = time.perf_counter()
            try:
                send_message(hot_url, hot_headers, "@all Benchmark concurrent write and notification fan-out")
                samples.append((time.perf_counter() - start) * 1000)
            except error.HTTPError as failure:
                http_errors[failure.code] = http_errors.get(failure.code, 0) + 1
                failure.close()
        return samples, http_errors

    sends, deliveries = [], []
    with cookie_client(quiet, workspace) as ws, ThreadPoolExecutor(max_workers=config.writers+1) as pool:
        ws.send(str(channel))
        revision = json.loads(ws.recv(timeout=10))["channel_revision"]
        workers = [pool.submit(flood) for _ in range(config.writers)] if load else []
        lock = pool.submit(probe_lock, quiet_db, do_load, stop)
        started = time.perf_counter()
        do_load.set()
        try:
            for index in range(config.probes):
                start = time.perf_counter()
                send_message(quiet_url, quiet_headers, f"Quiet workspace write probe {index}")
                sends.append((time.perf_counter() - start) * 1000)
                while True:
                    changed = json.loads(ws.recv(timeout=10))["channel_revision"]
                    if changed > revision:
                        revision = changed
                        break
                deliveries.append((time.perf_counter() - start) * 1000)
        finally:
            stop.set()
    elapsed = time.perf_counter() - started
    lengths, errors = [], {}
    for worker in workers:
        samples, codes = worker.result()
        lengths.extend(samples)
        for code, count in codes.items():
            errors[code] = errors.get(code, 0) + count
    return {"quiet_send": summarize(sends), "quiet_send_to_websocket": summarize(deliveries),
            "quiet_writer_lock_probe": lock.result(), "hot_completed": len(lengths), "hot_http_errors": errors,
            "hot_sends_per_second": round(len(lengths) / elapsed, 1),
            "hot_send": summarize(lengths) if lengths else {}}


def run(config, folder):
    source = folder / "shared.db"
    shared = dict(os.environ, BARE_DB=str(source), CHAT_UPLOAD_DIR=str(folder / "spool"),
                  CHAT_BLOB_DIR=str(folder / "objects"), CHAT_OPEN_SIGNUP="1", CHAT_LINK_FETCH="0")
    with running(shared) as base:
        quiet, hot = Client(base), Client(base)
        quiet.register("quiet@example.test", "Quiet Owner")
        hot.register("hot@example.test", "Hot Owner")
        quiet_workspace, quiet_channel = identity(quiet)
        hot_workspace, hot_channel = identity(hot)
        with sqlite3.connect(source) as db:
            db.executemany("INSERT INTO users(email,name,initials) VALUES(?,?,'BM')",
                           ((f"person{i}@example.test", f"Benchmark member {i}") for i in range(config.members)))
            db.execute("INSERT INTO members SELECT ?,id,'member',0 FROM users WHERE id>2", (hot_workspace["id"],))
            for channel in (quiet_channel, hot_channel):
                db.executemany("INSERT INTO messages(channel_id,user_id,body) VALUES(?,?,'Benchmark message history')",
                               ((channel, 1 if channel == quiet_channel else 2) for _ in range(config.history)))
        pinned = {}
        for workspace, label in ((quiet_workspace, "quiet"), (hot_workspace, "hot")):
            database = folder / f"{label}.db"
            subprocess.run([app, "workspace", "snapshot", workspace["url_key"], database], env=shared, check=True)
            pinned[label] = dict(shared, BARE_DB=str(database), CHAT_WORKSPACE_KEY=workspace["url_key"])
        idle = measure(quiet, hot, config, source, False)
        contended = measure(quiet, hot, config, source, True)
    with running(pinned["quiet"]) as quiet_base, running(pinned["hot"]) as hot_base:
        quiet, hot = login(quiet_base, "quiet@example.test"), login(hot_base, "hot@example.test")
        isolated = measure(quiet, hot, config, pinned["quiet"]["BARE_DB"], True)
    release = json.loads(subprocess.check_output([app, "version", "--json"]))["supersimplechat"]
    print(json.dumps({"release": release,
                      "fixture": {"history_per_workspace": config.history, "hot_channel_other_members": config.members,
                                  "hot_concurrent_senders": config.writers, "quiet_probes": config.probes,
                                  "platform": platform.machine(), "kernel": platform.release()},
                      "shared_idle": idle, "shared_under_load": contended, "dedicated_under_load": isolated}, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--history", type=int, default=10_000)
    parser.add_argument("--members", type=int, default=128)
    parser.add_argument("--probes", type=int, default=40)
    parser.add_argument("--writers", type=int, default=6)
    config = parser.parse_args()
    if config.history < 0 or config.members < 1 or config.probes < 1 or config.writers < 1:
        parser.error("history must be nonnegative and members, probes, and writers must be positive")
    with TemporaryDirectory(prefix="chat-writes-") as temporary:
        run(config, Path(temporary))
