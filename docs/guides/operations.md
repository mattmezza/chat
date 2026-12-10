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

The [benchmark page](/benchmarks/) shows measured memory, page latency, and the effect of giving a busy workspace its own database and process. Each chart uses the published results from the synthetic runs. Download the [workspace data](/benchmarks/workspace.json) and [write contention data](/benchmarks/writes.json) for the full measurements.

To reproduce a published measurement, check out its release tag and set `CHAT_TEST_APP` to the downloaded Linux executable. The fixtures create a temporary database. Set `TMPDIR` to a tmpfs directory to match the published storage setup. Without `CHAT_TEST_APP`, the scripts use the local `build/app` executable. [Source and releases](https://github.com/mattmezza/supersimple.chat/releases)

```sh
export CHAT_TEST_APP=/absolute/path/to/supersimplechat-linux-amd64
python3 tests/benchmark.py
uv run --no-project --with websockets python tests/write_benchmark.py
```
