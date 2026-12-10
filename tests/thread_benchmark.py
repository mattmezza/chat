"""Measure the Threads directory on loopback, optionally before and after upgrading one database."""
import argparse
import json
import os
from pathlib import Path
import sqlite3
import subprocess
from tempfile import TemporaryDirectory

from benchmark import benchmark
from http_flows import Client, app
from s3_flows import running


def seed(owner, database, threads):
    owner.register("threads@example.test", "Thread Benchmark")
    state = owner.call("/state")
    user, workspace = state["me"]["id"], state["workspaces"][0]["id"]
    channels = [owner.settings(workspace, "channel", {"name": f"threads-{i}"})["id"] for i in range(8)]
    with sqlite3.connect(database) as db:
        for i in range(threads):
            channel = channels[i % len(channels)]
            root = db.execute("INSERT INTO messages(channel_id,user_id,body) VALUES(?,?,'Thread root')",
                              (channel, user)).lastrowid
            db.execute("INSERT INTO messages(channel_id,user_id,thread_id,body) VALUES(?,?,?,'Reply')",
                       (channel, user if i % 5 else None, root))
            db.execute("INSERT INTO messages(channel_id,user_id,thread_id,body,deleted_at) "
                       "VALUES(?,?,?,'Second reply',CASE WHEN ? THEN unixepoch() END)",
                       (channel, user, root, i % 7 == 0))
    feed = f"/w/{workspace}/insights/threads"
    first = owner.call(feed)
    # Give older threads activity above the anchor to exercise historical lookups.
    with sqlite3.connect(database) as db:
        db.execute("INSERT INTO messages(channel_id,user_id,thread_id,body) "
                   "SELECT channel_id,?,id,'New reply' FROM messages WHERE thread_id IS NULL "
                   "AND id<? ORDER BY id DESC LIMIT 100", (user, first["messages"][-1]["id"]))
    snapshot = feed + f'?through={first["through"]}'
    next_page = snapshot + f'&before={first["next"]}'
    second = owner.call(next_page)
    return {"first": feed, "read": feed + "?filter=read", "unread": feed + "?filter=unread",
            "next": next_page, "previous": snapshot + f'&after={second["previous"]}'}


def measure(owner, routes, requests, workers):
    session = "; ".join(f"{cookie.name}={cookie.value}"
                        for handler in owner.http.handlers if hasattr(handler, "cookiejar")
                        for cookie in handler.cookiejar)
    return {name: benchmark(owner.base, path, session, requests, workers) for name, path in routes.items()}


def run(folder, args):
    database = folder / "threads.db"
    env = dict(os.environ, BARE_DB=str(database), CHAT_UPLOAD_DIR=str(folder / "spool"),
               CHAT_BLOB_DIR=str(folder / "objects"))
    results = {"threads": args.threads, "channels": 8, "requests": args.requests, "workers": args.workers}
    with running(env, executable=args.baseline or app) as base:
        owner = Client(base)
        routes = seed(owner, database, args.threads)
        if args.baseline:
            expected = {name: owner.call(path) for name, path in routes.items()}
            results["baseline"] = measure(owner, routes, args.requests, args.workers)
        else:
            results["current"] = measure(owner, routes, args.requests, args.workers)
    if args.baseline:
        subprocess.run([app, "migrate", "apply"], env=env, check=True, stdout=subprocess.DEVNULL)
        with running(env, executable=app) as base:
            owner.base = base
            assert {name: owner.call(path) for name, path in routes.items()} == expected
            results["current"] = measure(owner, routes, args.requests, args.workers)
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", type=lambda path: Path(path).resolve())
    parser.add_argument("--threads", type=int, default=40_000)
    parser.add_argument("--requests", type=int, default=100)
    parser.add_argument("--workers", type=int, default=4)
    args = parser.parse_args()
    if args.threads < 81 or args.requests < 2 or args.workers < 1:
        parser.error("use at least 81 threads, 2 requests and 1 worker")
    with TemporaryDirectory(prefix="chat-thread-benchmark-") as temporary:
        print(json.dumps(run(Path(temporary), args), indent=2))
