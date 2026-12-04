# Relay

Relay is a self-hosted team chat and meetings PWA. It uses bare 0.7.1 and SQLite on the server, htmx 4.0.2 for conversation fragments, Tailwind CSS 4 for the interface, and Alpine.js for local menus. The executable embeds the app and its browser assets.

## Start locally

Relay builds on Linux with a C17 compiler, GNU Make, Python 3, Node.js, npm, and pkg-config development packages for SQLite, OpenSSL, json-c, libarchive, and libcurl. Place the [bare checkout](https://github.com/mattmezza/bare) beside this directory, or pass its path as `BARE_HOME=/path/to/bare`.

```sh
make -j4
make demo
```

Open [http://127.0.0.1:8080](http://127.0.0.1:8080) to use the separate Studio North demo database. For a clean workspace, stop the demo and run `make run`. Open the same address and create the first account, which becomes workspace owner. Invite teammates from **Settings → Permissions**. Share the invitation link with its intended recipient.

For CLI-driven development, run the compiled app’s `migrate apply` command before starting `bare dev`. Set the same `BARE_DB` value on both commands to select a specific database.

## Using Relay

- **Chat** includes public and private channels, direct messages, paginated history, search, replies, quotes, reactions, saved messages, file attachments, and playable voice and video messages. The default retention setting keeps history indefinitely. The SQLite database and available disk determine capacity.
- **Workspace administration** includes owners, admins, members, guests, channel managers, user groups, invitations, and the audit log. Guests receive access to designated conversations. Create, reorder, and collapse private sidebar sections. Choose light, dark, or system appearance per browser and set a workspace accent.
- **Insights** includes 7-, 30-, and 90-day workspace, channel, and organization views. Storage totals cover UTF-8 message bodies and stored attachment bytes. Seat totals count owner, admin, and member roles. Storage tables also show guest usage and attribute each contribution to its author or uploader.
- **Meetings** use WebRTC for one-to-one and group calls. Select voice or video, share a screen, draw on the shared screen, or record with a visible indicator. Recordings post back to the conversation. Rooms support up to 12 simultaneous connections. Uploads support files up to 32 MiB. Recordings stop before reaching that size.
- **Offline** mode preserves local drafts and queues text messages from an open workspace. The queue retries on reconnect and shows failed entries in Preferences. The PWA provides an offline screen if you open it without an active connection. The service worker caches public app assets.

## Bring content and automations

Under **Settings → Data management**, import a Slack JSON export ZIP of up to 32 MiB. Relay preserves channel messages, authors, timestamps, threads, and file links. Private channels stay private. Direct conversations are imported when every participant is already a workspace member with a matching email address. A standard Slack JSON export supplies links for files. Relay keeps those links, which continue to depend on the source workspace’s access settings. [Slack export formats](https://slack.com/help/articles/220556107-How-to-read-Slack-data-exports)

Workspace and channel exports download a ZIP with a manifest, message batches, reactions, attachment metadata, and original attachment bytes. The export includes conversations the requesting admin or channel manager can access.

Under **Settings → Integrations**, create an inbound or outbound webhook for a channel. Inbound webhooks accept JSON with a `text` field and an optional `nonce` for retry deduplication.

```sh
curl https://relay.example.com/hooks/messages \
  -H "Authorization: Bearer $RELAY_INBOUND_TOKEN" \
  -H 'Content-Type: application/json' \
  -d '{"text":"Nightly build passed","nonce":"nightly-2026-12-04"}'
```

Outbound webhooks receive `message.created` events over HTTPS. Verify `X-Relay-Signature` against the HMAC-SHA256 of the raw body using the provisioned secret. Deduplicate retries using `X-Relay-Delivery`. Delivery receipts and retry state are stored in SQLite. The outgoing connection policy permits public HTTPS destinations. Set `RELAY_WEBHOOK_CA_FILE` to use a specific trusted CA bundle.

## Run behind HTTPS

Keep the SQLite database and private upload directory on writable persistent storage. Set `BARE_DB`, `RELAY_UPLOAD_DIR`, and `BARE_LISTEN` on the server. Set `BARE_HOST` to the browser-facing host and `BARE_ORIGIN` to the exact public HTTPS origin. Keep the Relay HTTP process on loopback behind the HTTPS reverse proxy.

```sh
export BARE_DB=/var/lib/relay/relay.db
export RELAY_UPLOAD_DIR=/var/lib/relay/uploads
export BARE_LISTEN=127.0.0.1:8080
export BARE_HOST=relay.example.com
export BARE_ORIGIN=https://relay.example.com
export BARE_STANDALONE=1
./build/app migrate apply
./build/app serve
```

Keep `RELAY_DEMO` and `RELAY_OPEN_SIGNUP` unset for an invitation-only workspace after the first owner signs up. Run `./build/app backup path/to/new-backup.db` with the same database configuration to back up chat and attachments.

Voice, video, and screen capture require a browser secure context. For internet deployments, configure a TURN relay with `RELAY_TURN` and `RELAY_TURN_SECRET` for short-lived coturn credentials, or provide `RELAY_TURN_USER` and `RELAY_TURN_PASSWORD`. Set `RELAY_STUN` to override the default STUN URL, or use `off` for isolated deployments.

### Single sign-on

The [Caddyfile](deploy/Caddyfile) connects Relay to an OIDC broker via OAuth2 Proxy. Create an OIDC client with redirect URI `https://relay.example.com/oauth2/callback`. Configure OAuth2 Proxy with the [example configuration](deploy/oauth2-proxy.cfg.example), the issuer URL, client ID, client secret, and a secure random cookie secret. Give Caddy and Relay the same random `RELAY_SSO_KEY` of at least 32 characters, and configure `RELAY_SSO_ISSUER` on Relay. Set `RELAY_EDGE_HOST` on Caddy; its default upstreams are Relay on port 8080 and OAuth2 Proxy on 4180. The broker verifies the identity and sends a stable subject and verified email. Invitation matching grants workspace access. [OAuth2 Proxy OIDC configuration](https://oauth2-proxy.github.io/oauth2-proxy/7.13.x/configuration/overview/)

## Verify

```sh
make test
python3 tests/http_flows.py
npm ci
npx playwright install chromium
npm run test:browser
```

The browser suite covers three-party meetings, screen annotations, recording, one-to-one calls, offline queuing, and mobile navigation. On Linux with Xvfb, run the same suite against Chromium’s native screen capture.

```sh
RELAY_NATIVE_SCREEN=1 xvfb-run -a --server-args='-screen 0 1440x900x24' npm run test:browser
```

The optional Docker-backed suites use disposable local services to check SSO and signed outbound HTTPS delivery.

```sh
python3 tests/oidc_flow.py
python3 tests/outbound_flow.py
```
