![Chat · Self-hosted team chat](docs/media/banner.jpg)

Chat is a free, MIT-licensed progressive web app for work and communities. It runs on your infrastructure, keeps your workspace in SQLite, and stores attachments in an S3-compatible bucket. The Linux executable bundles the interface, migrations, and server.

[Download Chat](https://github.com/mattmezza/chat/releases/latest) · [Container image](https://github.com/mattmezza/chat/pkgs/container/chat)

![Chat desktop showing the Studio North design channel in light mode](docs/media/desktop.webp)

<details>
<summary>Mobile screenshot</summary>

<img src="docs/media/mobile.webp" alt="Chat in dark mode on a phone, with the compact header and conversation" width="390">

</details>

## Install on Linux

Run this on a Linux x86-64 or ARM64 machine with systemd.

```sh
curl -fsSL https://raw.githubusercontent.com/mattmezza/chat/v0.2.0/install.sh | sudo sh
```

The installer checks the release checksum, installs the executable and a systemd service, and asks about the hostname, local port, and attachment storage. It needs `curl`, standard shell utilities, and a working CA bundle. Chat applies migrations on startup. Open the URL printed at the end and create the first owner account. Invite teammates from **Workspace settings → Permissions**.

For automation pass `--non-interactive`. Use `--version v0.2.0` to pin the executable, and `--no-service` for a user install without systemd. For a first-time unattended install, set `CHAT_HOSTNAME`, `CHAT_PORT`, and the S3 variables below in the installer's environment as needed. The default is local-only on port 8080 with attachments on disk. Re-running the installer preserves its settings file and data.

<details>
<summary>Run with Docker</summary>

The scratch image contains the static Chat executable and CA certificates. It runs as UID/GID 65532 and applies migrations at startup.

```sh
docker volume create chat-data
docker run -d --name chat --restart unless-stopped --read-only \
  -p 127.0.0.1:8080:8080 \
  -v chat-data:/data \
  -e CHAT_BLOB_DIR=/data/objects \
  ghcr.io/mattmezza/chat:v0.2.0
```

Open [http://localhost:8080](http://localhost:8080). If you use a bind mount, give UID/GID 65532 write access to the data directory. For production, pass the S3 settings with `--env-file`. Set `BARE_HOST=chat.example.com` and `BARE_ORIGIN=https://chat.example.com` when using a public reverse proxy. Keep the backend port private.

</details>

## Deploy behind HTTPS

Run Chat on loopback behind an HTTPS proxy. Keep the database and upload spool on writable storage. Spooling keeps large transfers off the application heap.

```caddyfile
chat.example.com {
    reverse_proxy 127.0.0.1:8080
}
```

| Setting | Example or purpose |
| --- | --- |
| `BARE_DB` | `/var/lib/chat/chat.db` |
| `BARE_LISTEN` | `127.0.0.1:8080` |
| `BARE_HOST` | `chat.example.com` |
| `BARE_ORIGIN` | `https://chat.example.com` |
| `BARE_STANDALONE` | `1` when serving a public origin or publishing a container port |
| `CHAT_UPLOAD_DIR` | `/var/lib/chat/uploads`, a private temporary spool for requests and exports |
| `CHAT_BLOB_DIR` | Optional file-based backend for local deployments, or the previous local store when migrating to S3 |

Chat defaults to invitation-only signup after the first owner registers. Keep demo mode on loopback. Voice, video, installation, and screen capture need HTTPS outside localhost. For calls across restricted networks, configure coturn with `CHAT_TURN` and `CHAT_TURN_SECRET`, or set `CHAT_TURN_USER` and `CHAT_TURN_PASSWORD` with `CHAT_TURN`. Use `CHAT_STUN` to change the STUN URL or set it to `off` for isolated deployments.

### S3-compatible attachments

Create a private bucket and give Chat credentials with permission to `PutObject`, `GetObject`, and `DeleteObject` inside it. Chat uses Signature Version 4 and verifies TLS. Use a dedicated bucket or endpoint path for this installation.

| Setting | Example or purpose |
| --- | --- |
| `CHAT_S3_ENDPOINT` | HTTPS bucket URL without a trailing slash, such as `https://s3.example.com/chat-media` |
| `CHAT_S3_REGION` | Signing region, defaults to `us-east-1` |
| `CHAT_S3_ACCESS_KEY`, `CHAT_S3_SECRET_KEY` | Credentials for the private bucket |
| `CHAT_S3_CA_FILE` | PEM trust bundle for an endpoint signed by a private CA |

When S3 is configured, new attachments, voice and video messages, and meeting recordings use the bucket. Chat checks conversation access before serving each download. SQLite records the filename, size, author, and object key. Retention and message deletion schedule object cleanup with retry. On versioned buckets, configure lifecycle rules for noncurrent versions if your retention policy requires physical deletion.

Run `chat storage-migrate` with the same database, spool, bucket settings, and previous `CHAT_BLOB_DIR` to copy old disk objects and legacy database attachments to S3. The command is safe to rerun. Back up both SQLite and the bucket, or the local object directory. `chat backup /path/to/backup.db` snapshots SQLite. A workspace ZIP export includes the original files accessible to the exporting account.

### Single sign-on

The example [Caddyfile](deploy/Caddyfile) connects Chat to an OIDC provider through OAuth2 Proxy. Register `https://chat.example.com/oauth2/callback` as the redirect URI. Set `CHAT_SSO_KEY` to the same random value of at least 32 characters on Chat and Caddy, set `CHAT_SSO_ISSUER` on Chat, and set `CHAT_EDGE_HOST` on Caddy. Configure the broker using the [OAuth2 Proxy example](deploy/oauth2-proxy.cfg.example). Chat uses the provider's stable subject and verified email, then applies invitation-based membership.

## Slack feature coverage

| Area | Chat includes | Current gaps and differences |
| --- | --- | --- |
| Messaging | Public and private channels, one-to-one and group DMs, private-channel conversion, threads, quotes, search, reactions, saved messages, custom sidebar sections, light and dark appearance, offline text queue | A group DM supports up to 9 people including you. Chat keeps channels and history without plan limits. Slack Connect, canvases, lists, scheduled sending, and native desktop and mobile clients are outside current coverage. |
| Voice and video | Audio and video messages, one-to-one and group calls, screen sharing, live annotations, and recordings posted to the conversation | Calls use WebRTC mesh with up to 12 simultaneous connections. Uploads and recordings are capped at 32 MiB. Transcription, AI notes, dial-in, and large-room conferencing are outside current coverage. |
| Migration | Slack JSON ZIP import for messages, authors, timestamps, threads, and file links. Workspace and channel ZIP export includes Chat attachment bytes. | Slack export file links keep their original access rules. Imported DMs require matching workspace accounts for all participants. Slack apps, workflows, and every Slack-specific metadata field are outside ZIP migration coverage. |
| Administration | Workspace roles, guests, user groups, channel managers, OIDC through a broker, configurable retention, and an audit log | SCIM, custom roles, organization-wide policy enforcement, legal holds, eDiscovery, DLP, and compliance integrations are outside current coverage. |
| Analytics | 7-, 30-, and 90-day workspace, organization, and channel views. Storage totals by workspace and seat, with search and pagination. | Organization figures cover workspaces the requester administers. Slack's read activity, admin analytics API, and enterprise reporting integrations are outside current coverage. |
| Apps and automation | Any number of incoming message webhooks and signed outbound `message.created` webhooks with retries and delivery receipts | Slack's app marketplace, bot API, interactive blocks, and Workflow Builder are outside current coverage. |

[Slack plans and features](https://slack.com/help/articles/115003205446-Slack-plans-and-features) · [Slack JSON export format](https://slack.com/help/articles/220556107-How-to-read-Slack-data-exports)

### Webhooks

Create integrations in **Workspace settings → Integrations**. Send incoming messages by posting JSON to `/hooks/messages` with `Authorization: Bearer <token>` and an optional `nonce` for retry deduplication. Outbound webhooks use public HTTPS destinations. Verify `X-Chat-Signature` as HMAC-SHA256 of the exact request body and use `X-Chat-Delivery` to deduplicate deliveries. Set `CHAT_WEBHOOK_CA_FILE` to use a specific trust bundle.

## Performance

Chat uses one server process with eight request workers and one maintenance worker. Directory, permission, channel, group, and per-seat storage tables fetch up to 40 rows per page. Conversation details return six member previews and a count. Workspace refreshes carry conversation summaries and omit the full member directory.

Chat renders timelines, the sidebar, directory pages, settings, and analytics in C and swaps the HTML fragments with htmx. JavaScript handles media, browser interaction, and the offline send queue. The browser loads the WebRTC module when you start or join a call.

The loopback benchmark uses one workspace with 10,001 members, a 10,001-member channel and group, and 100,000 messages. It runs 100 requests per endpoint at eight concurrent clients on an Intel Core Ultra 5 235U Linux host. The server used 16.3 MiB RSS after initial owner setup and peaked at 32.8 MiB. Directory and permissions HTML pages took 30 and 33 ms at p95. A substring search for one member out of 10,001 took 130 ms at p95. The tests exercise a synthetic fixture without calls or uploads. Call bandwidth depends on participants and TURN, and full-history searches and exports depend on SQLite, disk, and bucket performance. [Benchmark results](docs/benchmark.json)

```sh
python3 tests/benchmark.py
```

## Build and test

On Linux install a C17 compiler, CMake, GNU Make, Python 3, Node.js, npm, pkg-config, and development headers for SQLite, OpenSSL, json-c, libarchive, and libcurl. Chat uses the [bare framework revision with Alpine CSP support](https://github.com/mattmezza/bare/tree/e19a30915ee937e39eaf66e78021f151d43d9514). Clone it beside Chat and check out that revision, or set `BARE_HOME`.

```sh
make -j4 test
make demo
```

The demo runs at [http://127.0.0.1:8080](http://127.0.0.1:8080) in a separate seeded database. Stop it and run `make run` for a fresh workspace. For hot reload with `bare dev`, apply migrations first and set `CHAT_BLOB_DIR` to an available local directory.

```sh
python3 tests/http_flows.py
npm ci
npx playwright install chromium
npm run test:browser
python3 tests/s3_flows.py
python3 tests/oidc_flow.py
python3 tests/outbound_flow.py
```

The S3, SSO, and outbound webhook tests use disposable services in Docker. To verify native screen capture on Linux, run `CHAT_NATIVE_SCREEN=1 xvfb-run -a npm run test:browser`.

## Release

With signed commits pushed to `main` and `gh` authenticated, run `make release name=v0.2.0`. It verifies the signed commit, signs and pushes the tag, and creates the GitHub release. The release workflow builds the Linux amd64 and arm64 executables, attaches SHA256 checksums, and publishes matching scratch images at `ghcr.io/mattmezza/chat:<tag>`.

[MIT license](LICENSE) · [Bundled dependency notices](licenses)
