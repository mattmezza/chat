"""Measure a synthetic workspace on loopback and print JSON results."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import platform
import sqlite3
import subprocess
from tempfile import TemporaryDirectory
from time import perf_counter_ns
from urllib.request import Request, urlopen

from http_flows import Client, app
from s3_flows import running


def memory(pid):
    status = Path(f"/proc/{pid}/status").read_text().splitlines()
    return {key: int(next(line for line in status if line.startswith(key + ":")).split()[1])
            for key in ("VmRSS", "VmHWM")}


def benchmark(base, path, session, requests, workers):
    def one(_):
        start = perf_counter_ns()
        with urlopen(Request(base + path, headers={"Cookie": session}), timeout=15) as response:
            size = len(response.read())
        return ((perf_counter_ns() - start) / 1_000_000, size)
    for _ in range(3):
        one(0)
    with ThreadPoolExecutor(max_workers=workers) as executor:
        result = sorted(executor.map(one, range(requests)))
    return {"p50_ms": round(result[requests // 2][0], 2),
            "p95_ms": round(result[int(requests * .95) - 1][0], 2),
            "max_response_bytes": max(size for _, size in result)}


def run(folder):
    env = dict(os.environ, BARE_DB=str(folder / "bench.db"), CHAT_UPLOAD_DIR=str(folder / "spool"),
               CHAT_BLOB_DIR=str(folder / "objects"))
    with running(env, include_process=True) as (base, process):
        owner = Client(base)
        owner.register("bench@example.test", "Benchmark Owner")
        ws = owner.call("/state")["workspaces"][0]["id"]
        channel = owner.call(f"/w/{ws}/state")["channels"][0]["id"]
        group = owner.settings(ws, "group", {"name": "benchmark"})["id"]
        idle = memory(process.pid)
        with sqlite3.connect(env["BARE_DB"]) as db:
            db.executemany("INSERT INTO users(email,name,initials) VALUES(?,?,'TM')",
                           ((f"teammate{i}@example.test", f"Teammate {i:05d}") for i in range(10_000)))
            db.execute("INSERT INTO members SELECT ?,id,'member',0 FROM users WHERE id>1", (ws,))
            db.execute("INSERT OR IGNORE INTO channel_members(channel_id,user_id) SELECT ?,id FROM users",
                       (channel,))
            db.execute("INSERT INTO group_members SELECT ?,id FROM users", (group,))
            db.executemany("INSERT INTO messages(channel_id,user_id,body) VALUES(?,?,?)",
                           ((channel, 1 + i % 10_001, f"Benchmark message {i} " + "payload " * 12)
                            for i in range(100_000)))
        session = "; ".join(f"{c.name}={c.value}"
                            for handler in owner.http.handlers if hasattr(handler, "cookiejar")
                            for c in handler.cookiejar)
        prefix = f"/w/{ws}"
        changes = prefix + f"/changes?channel={channel}"
        cursor = owner.call(changes)["cursor"]
        routes = {
            "workspace_state": prefix + "/state",
            "workspace_changes": changes,
            "workspace_changes_idle": changes + "&known=" + cursor,
            "people_first_page": prefix + "/members/people",
            "people_search": prefix + "/members/people?q=09999",
            "channel_members": prefix + f"/members/channel?target={channel}",
            "group_members": prefix + f"/members/group?target={group}",
            "group_members_fragment": prefix + f"/members/group?target={group}&fragment=1",
            "group_members_search_fragment": prefix + f"/members/group?target={group}&fragment=1&q=09999",
            "permissions": prefix + "/members/permissions",
            "seat_storage": prefix + "/members/storage",
            "people_fragment": prefix + "/members/people?fragment=1",
            "people_search_fragment": prefix + "/members/people?fragment=1&q=09999",
            "permission_fragment": prefix + "/members/permissions?fragment=1",
            "channel_details": prefix + f"/c/{channel}/details/details",
            "timeline": prefix + f"/c/{channel}/timeline",
            "timeline_json": prefix + f"/c/{channel}/timeline?data=1",
            "message_search": prefix + "/insights/search?q=24583+in%3Ageneral",
            "mention_picker": prefix + f"/c/{channel}/mentions?q=Teammate+09999",
            "activity": "/activity?fragment=1",
        }
        release = json.loads(subprocess.check_output([app, "version", "--json"]))["supersimplechat"]
        print(json.dumps({
            "release": release,
            "fixture": {"users": 10001, "messages": 100000, "requests_per_route": 100,
                        "concurrency": 8, "platform": platform.machine(), "kernel": platform.release()},
            "memory_kib": {"after_owner_setup": idle},
            "latencies": {name: benchmark(base, path, session, 100, 8) for name, path in routes.items()},
            "memory_after_workload_kib": memory(process.pid),
        }, indent=2))


if __name__ == "__main__":
    with TemporaryDirectory(prefix="chat-benchmark-") as temporary:
        run(Path(temporary))
