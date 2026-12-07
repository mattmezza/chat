## Routine checks

- Check `GET /health/ready` through your HTTPS origin. After updates, verify a sign-in, a test message, and file upload and download.
- On systemd, check `systemctl status supersimplechat` and `journalctl -u supersimplechat`. With Docker, use `docker logs supersimplechat`.
- Monitor free space for SQLite, WAL, uploads, and exports. Check the last successful database and object backups.
- Open a conversation in two browsers to verify live delivery. The server sends changes over an authenticated WebSocket. A client that can’t upgrade checks for changes every 10 seconds while retrying. Visible tabs refresh presence and profile data about every 45 seconds. [HTTPS proxy configuration](/docs/configure/)

```sh
curl -fsS https://chat.example.com/health/ready
supersimplechat version --json
```

## Common failures

| Symptom | What to check |
| --- | --- |
| Setup or sign-in redirects to the wrong host | `BARE_HOST`, the exact `BARE_ORIGIN`, and the proxy hostname. |
| Messages update only every few seconds | Whether the HTTPS proxy permits WebSocket upgrades on `/w/*/live`. |
| Uploads fail | The proxy request limit, spool permissions and space, and bucket endpoint and credentials. |
| Calls open but others cannot hear or see you | HTTPS and device permissions, signaling URL, UDP firewall, and TURN reachability. |
| Digests or push are missing | Member preferences and snooze, SMTP or VAPID settings, public origin, and service logs. |
| SQLite writes slow down across workspaces | Check writer contention and storage latency. Consider a dedicated database and process for the busy workspace. |

## Benchmark

In the published {{version}} loopback run, Super Simple Chat used **19.2 MiB RSS after owner setup** and peaked at **36.0 MiB**. The synthetic workspace had **10,001 members and 100,000 messages**. The run used 100 requests per endpoint at eight concurrent clients on an Intel Core Ultra 5 235U Linux host. It excludes live calls and uploads.

| Path | p95 |
| --- | ---: |
| Timeline HTML | 107 ms |
| Group roster HTML | 87 ms |
| Selective full-text search | 97 ms |
| Group roster search fixture | 271 ms |

The numbers describe the published fixture. Disk, history, concurrent writes, and media services affect capacity. [Raw benchmark results](https://github.com/mattmezza/supersimple.chat/blob/{{version}}/docs/benchmark.json)

The write benchmark measured a quiet workspace while a busy workspace was sending concurrent `@all` messages. The quiet workspace’s send-response p95 went from 543 ms with a shared database to 11 ms with a dedicated process and database on the same host. [Write benchmark results](https://github.com/mattmezza/supersimple.chat/blob/{{version}}/docs/write-benchmark.json)

Run the fixtures from a [source checkout](https://github.com/mattmezza/supersimple.chat) after building the executable.

```sh
python3 tests/benchmark.py
uv run --no-project --with websockets python tests/write_benchmark.py
```
