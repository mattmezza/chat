# Super Simple Chat

![Super Simple Chat · Team chat you can host yourself](docs/media/banner.jpg)

Super Simple Chat is a free, MIT-licensed progressive web app for work and communities. It runs on your infrastructure, keeps your workspace in SQLite, and stores attachments in an S3-compatible bucket. The Linux executable bundles the interface, migrations, and server.

[Open the app](https://app.supersimple.chat/) · [supersimple.chat](https://supersimple.chat) · [Installation and operations docs](https://supersimple.chat/docs/) · [Performance benchmarks](https://supersimple.chat/benchmarks/) · [Download Super Simple Chat](https://github.com/mattmezza/supersimple.chat/releases/latest) · [Container image](https://github.com/mattmezza/supersimple.chat/pkgs/container/supersimple.chat)

![Super Simple Chat desktop showing the design channel, a shared file, and channel details in Studio North](docs/media/desktop.webp)

<details>
<summary>Files screen</summary>

![Files screen with filename search and a link to the original message](docs/media/files.webp)

</details>

<details>
<summary>Mobile screenshot</summary>

<img src="docs/media/mobile.webp" alt="Super Simple Chat in dark mode on a phone, with the compact header and conversation" width="390">

</details>

<details>
<summary>New direct message screen</summary>

![Recipient picker with searchable teammates and a dedicated selection area](docs/media/new-dm.webp)

</details>

<details>
<summary>User group administration</summary>

<img src="docs/media/group-members.webp" width="580" alt="Group members dialog with a searchable roster and an Add people tab">

<img src="docs/media/group-auto-join.webp" width="580" alt="Auto-join channels dialog showing which channels new group members will join">

</details>

<details>
<summary>Profiles, contact cards, and scheduled messages</summary>

![Demo profile with a bio, pronouns, location, and the teammate’s local time](docs/media/profile.webp)

<img src="docs/media/contact.webp" alt="Contact card with the teammate’s display name, availability, profile details, and Message button" width="456">

![Scheduled message showing bold text, inline code, a code block, and rescheduling controls](docs/media/scheduled.webp)

</details>

<details>
<summary>Message formatting</summary>

![Composer in light mode showing inline formatting, a list, and highlighted JSON](docs/media/composer.webp)

</details>

## Install on Linux

The [operator documentation](https://supersimple.chat/docs/) covers installation, configuration, backups, and Slack migration.

Run this on a Linux x86-64 or ARM64 machine with systemd.

```sh
curl -fsSL https://raw.githubusercontent.com/mattmezza/supersimple.chat/main/install.sh | sudo sh
```

The installer checks the release checksum, installs the executable and a systemd service, and asks about the hostname, local port, attachment storage, and optional Videocalls connection. It needs `curl`, standard shell utilities, and a working CA bundle. Install your distribution’s `tzdata` package for member timezones and local-time digests. Super Simple Chat applies migrations on startup. Open the URL printed at the end and create the first owner account. Invite teammates from **Workspace settings → Invitations**.

For automation pass `--non-interactive`. Use `--version TAG` to pin the executable, and `--no-service` for a user install without systemd. For a first-time unattended install, set `SSC_HOSTNAME`, `SSC_PORT`, and the S3 variables below in the installer's environment as needed. The default is local-only on port 8080 with attachments on disk. Re-running the installer preserves its settings file and data.

<details>
<summary>Run with Docker</summary>

The scratch image contains the static Super Simple Chat executable, CA certificates, and IANA timezone data. It runs as UID/GID 65532 and applies migrations at startup.

```sh
RELEASE_TAG=v0.6.0
docker volume create supersimplechat-data
docker run -d --name supersimplechat --restart unless-stopped --read-only \
  -p 127.0.0.1:8080:8080 \
  -v supersimplechat-data:/data \
  -e SSC_BLOB_DIR=/data/objects \
  ghcr.io/mattmezza/supersimple.chat:${RELEASE_TAG}
```

Open [http://localhost:8080](http://localhost:8080). If you use a bind mount, give UID/GID 65532 write access to the data directory. For production, pass the S3 settings with `--env-file`. Set `BARE_HOST=chat.example.com` and `BARE_ORIGIN=https://chat.example.com` when using a public reverse proxy. Keep the backend port private.

</details>

### Upgrading an existing Chat installation

Back up the database and attachments before updating. The installer recognizes an existing `chat.env`, copies it to the new configuration directory, and keeps its database and attachments in place. On systemd it switches to `supersimplechat.service` and carries forward existing unit drop-ins. For a user install, stop the old process before starting the new executable. For Docker, attach your existing data volume to the new image and keep the same environment file. The binary opens a legacy `chat.db` in its working directory when a new database and an explicit `BARE_DB` are both absent. Existing `CHAT_*` settings, integration headers, sessions, and exports remain compatible. Any live calls in progress end during the upgrade. New settings use the `SSC_` prefix and take precedence.

## Deploy behind HTTPS

Run Super Simple Chat on loopback behind an HTTPS proxy. Keep the database and upload spool on writable storage. Spooling keeps large transfers off the application heap.

```caddyfile
chat.example.com {
    encode zstd gzip
    # Slack-compatible hook URLs carry their secret in the path.
    @hook_secrets path /hooks/slack/* /hooks/slash/*
    log_skip @hook_secrets
    reverse_proxy 127.0.0.1:8080
}
```

| Setting | Example or purpose |
| --- | --- |
| `BARE_DB` | `/var/lib/supersimplechat/supersimplechat.db` |
| `SSC_TRUSTED_PROXIES` | Proxy addresses whose `X-Forwarded-For` identifies visitors for sign-in limits. Defaults to `127.0.0.1,::1`. |
| `SSC_WORKSPACE_KEY` | Optional startup check for a dedicated workspace database. Set it to the ten-character key in the workspace URL. |
| `SSC_RESTORE_DRILL` | Set to `1` on a private restored instance to pause scheduled work, notification delivery, object cleanup, call reconciliation, and link fetching. |
| `BARE_LISTEN` | `127.0.0.1:8080` |
| `BARE_HOST` | `chat.example.com` |
| `BARE_ORIGIN` | `https://chat.example.com` |
| `BARE_STANDALONE` | `1` when serving a public origin or publishing a container port |
| `SSC_LINK_FETCH` | Set to `0` to disable server-side fetching of link previews and bookmark metadata. Each user can also hide link previews in Preferences. |
| `SSC_UPLOAD_MAX_BYTES` | Maximum request attachment size in bytes. Defaults to `33554432` (32 MiB). Allowed range is `1`–`67100672` (bare reserves 8 KiB for the multipart envelope). Match your proxy limit to the envelope size. |
| `SSC_UPLOAD_DIR` | `/var/lib/supersimplechat/uploads`, a private temporary spool for requests and exports |
| `SSC_BLOB_DIR` | Optional file-based backend for local deployments, or the previous local store when migrating to S3 |

Super Simple Chat defaults to invitation-only signup after the first owner registers. Demo mode only signs in visitors from loopback addresses. Installation, camera, microphone, and screen capture require HTTPS on public hosts.

### S3-compatible attachments

Create a private bucket and give Super Simple Chat credentials with permission to `PutObject`, `GetObject`, and `DeleteObject` inside it. Super Simple Chat uses Signature Version 4 and verifies TLS. Use a dedicated bucket or endpoint path for this installation.

| Setting | Example or purpose |
| --- | --- |
| `SSC_S3_ENDPOINT` | HTTPS bucket URL without a trailing slash, such as `https://s3.example.com/chat-media` |
| `SSC_S3_REGION` | Signing region, defaults to `us-east-1` |
| `SSC_S3_ACCESS_KEY`, `SSC_S3_SECRET_KEY` | Credentials for the private bucket |
| `SSC_S3_CA_FILE` | PEM trust bundle for an endpoint signed by a private CA |
| `SSC_S3_ONLY` | Set to `1` after migrating local media to require S3 and stage transfers on Linux tmpfs |

When S3 is configured, new attachments, voice and video messages, meeting recordings, profile avatars, and workspace icons use the bucket. Attachment links use random IDs and require an active session with access to the conversation. If an old numeric attachment link stops working after an upgrade, open the file from its message or the **Files** screen to get its current link. SQLite records the filename, size, author, and object key. Retention and message deletion schedule object cleanup with retry. On versioned buckets, configure lifecycle rules for noncurrent versions if your retention policy requires physical deletion.

Run `supersimplechat storage-migrate` with the same database, spool, bucket settings, and previous `SSC_BLOB_DIR` to copy local objects and legacy database attachments to S3. The command is safe to rerun. After migration, unset `SSC_BLOB_DIR` and set `SSC_S3_ONLY=1` to require S3 for media and use bounded memory-backed transfer staging. SQLite and its WAL still use the data volume. [S3-only setup and Docker settings](https://supersimple.chat/docs/configure/#transfer-staging-without-persistent-disk)

### Continuous backup and point-in-time restore

Run [Litestream](https://litestream.io/) beside Super Simple Chat to replicate `BARE_DB` to a private S3-compatible backup bucket. Use a distinct backup prefix per database and retain attachment versions for at least as long as you intend to restore database history. SQLite stores attachment references. A point-in-time restore can reference an object deleted after that time, so test media recovery alongside the database.

Copy [the Litestream configuration](deploy/litestream.yml) to `/etc/supersimplechat/litestream.yml`. Set `CHAT_LITESTREAM_URL` to a URL such as `s3://chat-backups/eu/chat.db`. For a compatible provider, set `CHAT_LITESTREAM_ENDPOINT` to its HTTPS service endpoint and `CHAT_LITESTREAM_CA_FILE` to the PEM bundle if it uses a private CA. Supply AWS credentials or an IAM role to Litestream. Keep backup credentials restricted to the backup bucket or prefix.

For the systemd installation, use Litestream 0.5.19 or newer. Put the backup settings and any credentials in `/etc/supersimplechat/litestream.env` with mode `0600`. Install [the systemd drop-in](deploy/litestream.service.conf) in `/etc/systemd/system/supersimplechat.service.d/`, then run `systemctl daemon-reload` and restart `supersimplechat`. The drop-in assumes `/usr/local/bin/supersimplechat` and `/usr/local/bin/litestream`. The wrapper inherits `BARE_DB` and runs under Super Simple Chat's service identity, giving replication access to the database and WAL. With Docker, run Litestream as a sidecar with the same writable data volume and file ownership. [Litestream container setup](https://litestream.io/guides/docker/)

Run a restore drill in a private test directory with access to the backed-up media. Load the Super Simple Chat and Litestream environment files in a shell that can read them. `BARE_DB` in the commands below is the database path in the replication configuration. Omit `-timestamp` to restore the latest replicated state.

```sh
set -a
. /etc/supersimplechat/supersimplechat.env
. /etc/supersimplechat/litestream.env
set +a

restore_dir=$(mktemp -d)
litestream restore -config /etc/supersimplechat/litestream.yml -integrity-check full \
  -timestamp 2026-12-07T08:00:00Z -o "$restore_dir/chat.db" "$BARE_DB"
BARE_DB="$restore_dir/chat.db" supersimplechat migrate status
```

To bring up the restored database for a drill, use a separate private port, spool, and copy of the media storage. Set `SSC_RESTORE_DRILL=1` to pause background delivery and cleanup while you check history, permissions, attachments, and scheduled work. To promote a restore, stop the previous writer, preserve the previous database and sidecars, and point Super Simple Chat at the verified recovery file with the drill setting cleared. Review changes made after the restore point, including revoked access and pending jobs. The replication interval is a target. Monitor the last successful sync and measure both recoverable data age and time to bring Super Simple Chat back during drills. [Litestream restore reference](https://litestream.io/reference/restore/)

### Dedicated workspaces and regional placement

The default installation keeps every workspace in one local SQLite database. To give a workspace an independent writer lock, backup, and home region, move it to a dedicated Super Simple Chat process with its own database and media storage. Run the process and its WebSocket and job workers in the same region as the database. Give each home an HTTPS hostname such as `chat-eu.example.com` or `chat-us.example.com`, set `BARE_HOST` and `BARE_ORIGIN` for that instance, and point its reverse proxy at that Super Simple Chat process. A shared OIDC provider can handle sign-in across hosts. Each instance manages its own Super Simple Chat sessions, activity, and organization analytics.

For a cutover, stop the original Super Simple Chat process and leave it stopped until both new databases are ready. Apply the current migrations to the source. Get the key from the workspace URL, then create a dedicated snapshot and, if other workspaces are staying on the original host, a remainder database. Run the commands against the same stopped source. They create new files and refuse to overwrite an existing path. Allow disk space for a full temporary backup of the source during each extraction.

```sh
export BARE_DB=/var/lib/supersimplechat/supersimplechat.db
key=abc123def4
mkdir -m 700 /srv/chat-move
supersimplechat migrate apply
supersimplechat workspace snapshot "$key" /srv/chat-move/workspace.db
supersimplechat workspace remainder "$key" /srv/chat-move/remaining.db
BARE_DB=/srv/chat-move/workspace.db supersimplechat workspace objects > /srv/chat-move/objects.tsv
```

Each line of `objects.tsv` contains a storage backend, object key, and byte count. Copy the listed objects with the same keys to the dedicated instance's media bucket or local object directory. Verify the sizes and leave the old media in place for rollback. Separate media stores also allow a person who belongs to both installations to change their avatar independently. Point the dedicated process at `workspace.db`, set `SSC_WORKSPACE_KEY` to its key, and give that database a distinct Litestream prefix. Point the original process at `remaining.db` and take a new backup under a fresh prefix. Keep the original database for rollback before opening the new locations to writes. Reconfigure any external bot or webhook URLs that pointed to the old origin.

To keep bookmarks working, add a redirect on the original Caddy host before its fallback proxy handler. Each moved workspace can redirect to its own home.

```caddyfile
@moved_workspace path /app/abc123def4 /app/abc123def4/*
redir @moved_workspace https://chat-eu.example.com{uri} 307
```

The dedicated database preserves conversation URLs under the new hostname, invites, member credentials, and pending scheduled sends. Users sign in again and re-enable browser push on the dedicated host. Past authors who are only present in history retain their display identity. The remainder database keeps existing sessions and the other workspaces. SQLite stays on local disk in each region. This setup assigns one writable home per workspace.

### Audio and video calls

Deploy [Videocalls](https://github.com/mattmezza/videocalls/tree/v0.2.0) as a separate service using its [deployment guide](https://github.com/mattmezza/videocalls/blob/v0.2.0/docs/deployment.md). Set its `origin` to the exact public URL of your Super Simple Chat instance. Configure the public media address, UDP range, and TURN endpoints on Videocalls. Super Simple Chat serves the [v0.2.0 browser SDK](https://github.com/mattmezza/videocalls/blob/v0.2.0/sdk/videocalls.mjs) from its own origin.

| Setting | Example |
| --- | --- |
| `SSC_VIDEOCALLS_URL` | `https://calls.example.com:8443`, the Videocalls control origin |
| `SSC_VIDEOCALLS_API_KEY` | The Videocalls `apiKey`, kept on the server |
| `SSC_VIDEOCALLS_SIGNAL_ORIGIN` | `wss://calls.example.com:8443`, the public origin in the node's `signalingUrl` before `/v1/signal` |
| `SSC_VIDEOCALLS_CA_FILE` | Optional trust bundle for a private control API CA |
| `SSC_CALL_RECORDINGS` | Set to `1` to enable browser recording when S3 storage is configured. Default `0`. |

Browser clients must be able to connect to the configured signaling origin. The integration currently accepts one signaling origin per installation. Keep the control API restricted to the backend. Super Simple Chat checks channel membership before requesting short-lived join credentials. Call hosts and channel managers can end a call or remove participants. Each call posts a system message with its join link and chat thread. When the call ends, the message shows its duration and participant count. Minimize a call into a movable live preview. Customize your temporary call status under **Preferences → Audio & video**. Recording is opt-in and limited to one participant at a time, ten minutes, and the configured upload ceiling. The recording is uploaded to S3 and posted to the call thread. During a video call, open **Devices → Camera background** for portrait or standard blur. Supported browsers fetch the segmentation model on first use and process the camera on the device. Voice and video messages are available on installations with or without Videocalls. [Call and recording documentation](https://supersimple.chat/docs/calls/)

For a loopback demo, run these commands from the Super Simple Chat checkout with the Videocalls executable on your path.

```sh
mkdir -p build
videocalls serve --config deploy/videocalls.dev.json
```

In another terminal, start Super Simple Chat with the matching local settings.

```sh
SSC_VIDEOCALLS_URL=http://127.0.0.1:8443 \
SSC_VIDEOCALLS_API_KEY=development-ssc-control-key-loopback-only \
SSC_VIDEOCALLS_SIGNAL_ORIGIN=ws://127.0.0.1:8443 make demo
```

Open `http://127.0.0.1:8080` in two separate browser profiles. Sign in as different demo users and join the same conversation. The included development keys and cleartext signaling are for loopback only.

### Single sign-on

Super Simple Chat uses a trusted broker such as OAuth2 Proxy for OIDC. Register `https://chat.example.com/oauth2/callback` as the redirect URI and configure the edge and app to share a random broker key. The provider’s stable subject and verified email identify the account. Each workspace admits people through invitations or its configured signup rule. Follow the [Google sign-in setup](https://supersimple.chat/docs/identity-notifications/#sign-in-with-google) or use the [generic OAuth2 Proxy configuration](deploy/oauth2-proxy.oidc.yaml) with [Caddy](deploy/Caddyfile). The broker must forward the provider's `email_verified` claim, as both examples do.

### Invitations, signup, and password recovery

From **Workspace settings → Invitations**, invite teammates by email. Copy the invitation link to share yourself or queue email through the configured SMTP relay. Invitees can choose **Continue with Google** from the invitation link when Google sign-in is configured. Pending invitations show delivery status and can be edited, reissued, or revoked. Administrators can also share a signup link with people whose email domain or address is on the approved list. Signup by email and password reset both use expiring email links. [Identity and notification setup](https://supersimple.chat/docs/identity-notifications/)

## Slack feature coverage

| Area | Super Simple Chat includes | Current gaps and differences |
| --- | --- | --- |
| Messaging | Public and private channels, one-to-one and group DMs, private-channel conversion, scheduled sends, live Markdown styling, channel archiving, thread following, full-text search with modifiers, channel bookmarks and folders, pinned messages, automatic link previews, a shared Files screen, quotes, customizable quick reactions, saved messages, custom sidebar sections, and an offline text queue | A group DM supports up to 9 people including you. Super Simple Chat keeps channels and history without plan limits. Slack Connect, canvases, lists, and native desktop and mobile clients are outside current coverage. |
| Voice and video | Audio and video messages, one-to-one and group calls, screen sharing, live annotations, persistent call chat, and optional recordings | Calls require a separately deployed Videocalls service. Media passes through its WebRTC SFU. Browser recording requires S3 and is limited to ten minutes and the upload ceiling. Transcription, AI notes, dial-in, and large-room conferencing are outside current coverage. |
| Migration | Slack JSON ZIP import for messages, authors, timestamps, threads, and file links. Workspace and channel ZIP export includes Super Simple Chat attachment bytes. | Slack export file links keep their original access rules. Imported DMs require matching workspace accounts for all participants. An admin who isn’t part of an existing DM imports its history as a separate conversation. Imported messages carry an Imported label and are never dated after the import. Slack apps, workflows, and every Slack-specific metadata field are outside ZIP migration coverage. |
| Administration | Workspace roles, guests, managed invitations, email-domain or address-list signup, password reset, user groups with automatic channel enrollment, channel managers, workspace icons, OIDC through a broker, configurable retention, and an audit log | SCIM, custom roles, organization-wide policy enforcement, legal holds, eDiscovery, DLP, and compliance integrations are outside current coverage. |
| Analytics | 7-, 30-, and 90-day workspace, organization, and channel views. Storage totals by workspace and seat, with search and pagination. | Organization figures cover workspaces the requester administers. Slack's read activity, admin analytics API, and enterprise reporting integrations are outside current coverage. |
| Activity and preferences | Personal and group mentions, `@all`, `@here`, activity inbox, Web Push, daily email digest, presence overrides, expiring status, avatars, display names, workspace-specific preferences, personal corner radius, Geist and Geist Mono | Super Simple Chat uses browser Web Push on supported platforms, including installed Home Screen apps on iOS and iPadOS. Preferences and delivery controls cover the Super Simple Chat PWA. |
| Apps and automation | Workspace bot tokens with explicit channel grants, Slack Web API compatibility for common bot operations, incoming webhooks, signed message events, and workspace or channel slash commands | Slack Marketplace installation, OAuth, Socket Mode, full Block Kit interactivity, Workflow Builder, and vendor-hosted Slack-only apps are outside current coverage. |

[Slack plans and features](https://slack.com/help/articles/115003205446-Slack-plans-and-features) · [Slack JSON export format](https://slack.com/help/articles/220556107-How-to-read-Slack-data-exports)

### Sending, searching, and activity

- Use the clock beside **Send** to schedule a text message or thread reply up to one year ahead through bare’s durable job queue. Pick a suggested time such as tomorrow at 9 a.m. or enter a date and time. Formatted previews appear above the composer and in **Profile → Scheduled messages**. Edit, reschedule, or cancel them from either place. Attachments, audio, and video send immediately when uploaded. Super Simple Chat rechecks conversation access at delivery time. A removed parent message or archived channel can make the scheduled message fail.
- **Search** or **Ctrl / ⌘ + K** opens workspace search. Combine words and quoted phrases with `from:`, `in:`, `before:`, `after:`, `on:`, `has:file`, `is:saved`, `is:thread`, and `is:dm`. For example, search for `"launch notes" from:olivia in:general after:2026-01-01`. Dates use UTC boundaries. Search covers text in conversations you can access. Results and activity links open the message in context. Scroll in either direction to load more history, click a date divider for **Today**, **Yesterday**, recent weekdays, or a custom date, and use **Jump to newest** to return to the latest messages. Typing indicators use the workspace WebSocket and clear when people stop typing.
- **Workspace settings → Data management** controls the message edit window. It defaults to 120 minutes from when a message was sent. Set it to 0 to disable editing. Deleting a message removes its content and attachments and leaves a note showing who deleted it. Existing thread replies stay in place.
- **Preferences → Messages & media → Show message avatars** controls avatars in conversations for the current workspace. Drag the thread panel’s edge to widen it. When the resize handle has keyboard focus, press **End** to use the maximum width available.
- The workspace switcher shows unread Activity counts for each workspace. A dot on the workspace icon indicates unread Activity in another workspace.
- Use **People** to find teammates and their profiles. Open **User groups** from People to browse mention handles. Workspace admins can create, rename, and manage group membership there. **Channels** searches channel names and topics and filters joined, public, and private channels. Share a bookmark such as `/app/4502b2ca2a/profile/maya`, `/app/4502b2ca2a/groups`, or `/app/4502b2ca2a/preferences/appearance`. Workspace permissions apply to shared links.
- Click a sidebar section’s name to sort it alphabetically or by recent activity, with an option to keep unread conversations at the top. Use the chevron to collapse or expand the section.
- New non-guest members automatically join **#general** and **#random**. Only joined channels appear in the sidebar. Open another public channel from **Channels**, then use **Join channel** above the conversation. Join and add events appear as system messages in the conversation. Leave through conversation details. Workspace owners and admins can make a public channel private.
- In **People → User groups**, admins can search the current roster or choose **Add people** to find eligible teammates. **Auto-join channels** shows which public and private channels are configured for the group. Use **Add channels** to search for more. New group members get access to those channels and their history. Removing a channel from the list leaves existing channel memberships intact.
- Use the channel’s bookmark bar to add links and folders. Drag a bookmark to the highlighted position or into a highlighted folder. The edit dialog also has move controls. Super Simple Chat looks up page titles and icons automatically. Pin messages from their action bar, and open **Pins** to jump back to them.
- Open **Files** in the sidebar for attachments shared across your channels and DMs. Search by filename, switch to items you shared, or open a file to see its preview and reply in its conversation thread. Super Simple Chat previews links in new and edited messages. Change link previews in **Preferences → Messages & media** and corner radius in **Preferences → Appearance**.
- Select text and use the formatting toolbar to style it in place. Use **Ctrl+B** or **⌘B** for bold. With no selection, a formatting button inserts Markdown and places the caret where you can start typing. Completed formatting hides the delimiters. Conversation, thread, call, and attachment composers share formatting and drag-and-drop attachment controls. On mobile, Enter adds a line and the Send button sends the message.
- Open a channel to start at its first unread message, or at the newest message if you’re caught up. Use **Jump to newest** to catch up quickly. Mobile threads open full screen, and Back returns to the conversation.
- Use the toolbar or type Markdown to create bulleted lists, numbered lists, and code blocks. **Shift+Enter** continues a list. **Enter** adds a line inside a code block. Add a language such as `json`, `python`, or `sql` after the opening backticks to highlight code in drafts, scheduled previews, and sent messages. Unknown language tags display plain code.
- In **Preferences → Messages & media**, choose a message size, clock or relative timestamps, and three quick reactions. Enable **Prefer display names throughout Super Simple Chat** to use aliases in conversations, headers, directories, member lists, and calls. Where there’s room, Super Simple Chat shows the other name in parentheses. Exact times appear when you hover over relative timestamps. Super Simple Chat warns before sending DMs outside a recipient’s local hours, defined as 08:00 through 18:59.
- Type `@` followed by a full name, display name, or group handle. Super Simple Chat resolves unique names when you send. Use suggestions to distinguish teammates with the same name. Click a mention, message author, or a member in conversation details to open their contact card. Use **Message** there to start a DM. Workspace members can share contacts in any conversation. **Preferences → Profile → About me** supports clickable links and teammate mentions without sending notifications. Conversation mention notifications respect access to the original conversation. `@all` targets conversation members, and `@here` targets members who are online. In conversations with more than 100 members, only workspace admins and conversation managers notify everyone with them. Guests can mention people they share a conversation with. Use the bell on a parent message to follow that thread and the bell in the top bar to open Activity.
- Use **Conversation details** to archive a channel or close a DM. Archived channels keep their history and pause new messages and calls. Workspace admins can delete an archived channel and its history. Closing a one-to-one or group DM hides it from your sidebar. Reopen it from **Profile → Archived conversations** or start a DM with the same recipients to resume its history. A new message from someone else reopens it automatically.
- **Preferences → Appearance** offers eight palettes, light and dark modes, and an optional gradient for the workspace header and sidebar. Keep the administrator’s palette by selecting **Workspace default**. Appearance settings follow your account across devices.
- The emoji picker is available for messages, thread replies, reactions, and your profile status. Search by name or aliases such as `:thumbsup:`, browse by category, or press ↓ to move from search into the results. Recent emoji and the selected skin tone are remembered in the browser.

### Notification delivery

Activity works with the default install. Configure SMTP and Web Push on the server to deliver outside Super Simple Chat.

Choose **Snooze notifications** in Activity to pause push notifications and email digests for a set time. Under **Preferences → Status & availability**, set a status that expires and select **Snooze notifications until my status clears**. Activity still collects unread items. Delivery resumes automatically when the snooze ends, or use **Resume notifications** in Activity to end it early.

| Setting | Example or purpose |
| --- | --- |
| `SSC_VAPID_KEY_FILE` | Path to a persistent P-256 private key in PEM format, readable only by the Super Simple Chat service |
| `SSC_PUSH_SUBJECT` | Contact URI for your push sender, such as `mailto:admin@example.com` |
| `SSC_SMTP_URL` | `smtps://smtp.example.com:465` or `smtp://smtp.example.com:587` with mandatory STARTTLS |
| `SSC_MAIL_FROM` | Sender address accepted by your SMTP relay, such as `chat@example.com` |
| `SSC_SMTP_USER`, `SSC_SMTP_PASSWORD` | SMTP credentials when required |
| `SSC_SMTP_CA_FILE` | PEM trust bundle for a private SMTP CA |
| `SSC_ZONEINFO_DIR` | Optional override for `/usr/share/zoneinfo` |

```sh
(umask 077 && supersimplechat push-keygen > chat-vapid.pem)
```

Keep the key stable across restarts. In Docker, mount it read-only at the configured path and give UID 65532 read access. On a systemd install, set the values in the existing Super Simple Chat environment file and restart the service. For public deployments, set the HTTPS `BARE_ORIGIN` so email links open the right site.

From **Preferences → Notifications**, enable push on each device. On iOS and iPadOS, add Super Simple Chat to the Home Screen first. Super Simple Chat batches unread activity, waits briefly before sending, and delivers at most one push per device per 90 seconds after successful delivery. New Super Simple Chat activity replaces the previous system notification. Browser settings and device Focus modes still apply. [Apple’s Home Screen Web Push requirements](https://webkit.org/blog/13878/web-push-for-web-apps-on-ios-and-ipados/)

The daily digest is enabled by default when SMTP is configured. It sends when there is unread activity, at the selected local time and IANA timezone. The default is 09:00 in the detected timezone, falling back to UTC. Messages contain a themed HTML version and a plain-text alternative. Disable the digest or pause delivery in **Preferences → Notifications**.

### Bot API

In **Workspace settings → Apps → Manage bots**, create a bot, copy its token, and grant explicit access to one or more channels. Bots can read and post in those channels. Rotate or disable tokens in the same screen. Bot credentials are independent of user sessions.

| Method | Path | Result |
| --- | --- | --- |
| GET | `/api/v1/workspaces/{workspace}/channels` | Granted channels ordered by ID, up to 100. Pass `after` to paginate. |
| GET | `/api/v1/workspaces/{workspace}/channels/{channel}/messages` | Up to 100 messages. Pass `before` for older history or `after` to poll forward in ascending ID order. |
| POST | `/api/v1/workspaces/{workspace}/channels/{channel}/messages` | Post `text` and optionally `nonce`, `thread`, or `quote`. Returns the message ID. Retry with the same nonce and payload to avoid duplicates. |

```sh
curl -fsS https://chat.example.com/api/v1/workspaces/1/channels/2/messages \
  -H "Authorization: Bearer $SSC_BOT_TOKEN" \
  -H 'Content-Type: application/json' \
  -d '{"text":"Build finished","nonce":"build-214"}'
```

Ids are numeric. The feed includes bot messages, so agents polling it should avoid replying to their own postings. Use outbound webhooks for event-driven integrations.

### Slack-compatible apps and bots

Point a self-hosted Slack SDK client at `https://chat.example.com/api/`, supply the Super Simple Chat bot token, then grant the bot channel access in Super Simple Chat. The proxy example above supplies the expected Origin for machine clients making credential-only API and webhook requests. For direct connections, send an `Origin` header matching the Super Simple Chat URL.

```js
import { WebClient } from "@slack/web-api";

const chat = new WebClient(process.env.SSC_BOT_TOKEN, {
  slackApiUrl: "https://chat.example.com/api/",
  headers: { Origin: "https://chat.example.com" },
});

const { channels } = await chat.conversations.list({ types: "public_channel,private_channel" });
await chat.chat.postMessage({ channel: channels[0].id, text: "*Build complete*" });
```

| Area | Supported Slack methods |
| --- | --- |
| Identity | `auth.test`, `users.info`, `users.list` |
| Conversations | `conversations.list`, `conversations.info`, `conversations.members`, `conversations.history`, `conversations.replies` |
| Messages | `chat.postMessage`, `chat.update`, `chat.delete` |
| Reactions | `reactions.add`, `reactions.remove` |

Responses use Slack-style `ok`, `error`, string IDs, message timestamps, and pagination cursors. Use the IDs Super Simple Chat returns. The API preserves submitted blocks and renders common text, fields, and links in Super Simple Chat. Use a Super Simple Chat bot token even if the client previously used a Slack token. Vendor-hosted apps such as GIPHY and Klipy require vendor support to install against Super Simple Chat. [Slack SDK Web API reference](https://docs.slack.dev/tools/node-slack-sdk/web-api/)

From **Workspace settings → Apps → Add integration**, select **Slack-compatible message events** to receive signed message callbacks for a channel, or **Slack-compatible slash command** to register a command such as `/hello` with a public HTTPS endpoint. Choose workspace or channel scope. Type `/` in the message composer to find commands. Configure the generated signing secret in your app. Slack-style callbacks use `X-Slack-Signature` and `X-Slack-Request-Timestamp`. Commands support private replies and shared replies with `response_type: "in_channel"`. Configure `BARE_ORIGIN` to provide a `response_url` for delayed replies for up to 30 minutes. [Integration guide](https://supersimple.chat/docs/bots/) · [Slack request signing](https://docs.slack.dev/authentication/verifying-requests-from-slack/)

### Webhooks

Create integrations in **Workspace settings → Apps**. An inbound integration gives you a Slack-style webhook URL that accepts JSON and returns plain-text `ok` on success. The same credential works as a bearer token for `/hooks/messages`, which accepts an optional `nonce` for retry deduplication. Outbound webhooks use public HTTPS destinations. Verify `X-Chat-Signature` as HMAC-SHA256 of the exact request body and use `X-Chat-Delivery`, a 64-character hex ID that retries repeat, to deduplicate deliveries. Earlier releases sent a numeric ID. Unanswered deliveries retry 13 times over about 70 minutes, and **Workspace settings → Apps** counts delivered and failed ones per integration. Set `SSC_WEBHOOK_CA_FILE` to use a specific trust bundle.

## Performance

Super Simple Chat uses one server process with eight request workers and dedicated workers for maintenance, live updates, and link metadata. Directory, permission, channel, group, and per-seat storage tables fetch up to 40 rows per page. Conversation details return six member previews and a count. Workspace refreshes carry conversation summaries and omit the full member directory.

Open tabs receive conversation, active call, scheduled message, and Activity updates over an authenticated WebSocket, including in the background. The server sends keepalives. The PWA refreshes the affected conversation or panel when its version changes. When the browser suspends a tab or the network drops, the app catches up on reconnect. Web Push can deliver alerts while the browser suspends the app on supported devices. While the WebSocket is unavailable, the app checks for changes over HTTP every 10 seconds, subject to browser scheduling. Profile and presence data refresh about every 45 seconds while the tab is visible. If you use a reverse proxy, allow WebSocket upgrades on `/w/*/live`. The included Caddy configuration handles them.

Bare serves the Svelte PWA from the chat executable. The browser reads private, session-scoped workspace and message data, while Bare handles authorization, CSRF checks, rich-text escaping, uploads, and WebSocket delivery. CodeMirror powers the composer. Syntax highlighting loads when you open or draft a code block with a language tag. The bundled Videocalls SDK loads when you start or join a call. The emoji picker runs locally and uses bundled [Unicode Emoji 17.0 data](https://www.unicode.org/Public/17.0.0/emoji/emoji-test.txt).

New messages appear in the conversation while they send. If a send fails, retry it from the message using the same delivery ID. Messages composed while offline stay in the local outbox and send when the app reconnects.

The v0.14.0 Linux amd64 release build used **11.6 MiB of resident memory after account setup** and peaked at **24.7 MiB** in the chat workload. The test populated one workspace with 10,001 members and 100,000 messages, then made 100 loopback requests per route with eight concurrent clients. The server and clients ran on an Intel Core Ultra 5 235U with the fixture database on tmpfs.

The first people page took 35.1 ms at p95, a channel timeline JSON response took 64.9 ms, and the message search took 11.7 ms. The memory figures measure the chat process. Budget separately for the operating system, file cache, proxy, and optional calling service. This fixture exercises chat reads and includes no uploads or live calls. [Workspace benchmark results](docs/benchmark.json)

```sh
python3 tests/benchmark.py
```

The write benchmark sent concurrent `@all` messages to 128 teammates in a busy workspace and measured 40 sends in a quiet workspace. Each workspace had 10,000 historical messages. The same host ran both database layouts. The busy workspace completed 108.7 sends per second on the shared database and 131.4 with its own database and process. [Write benchmark results](docs/write-benchmark.json)

| Quiet workspace p95 | Shared, idle | Shared, busy neighbor | Dedicated, busy neighbor |
| --- | ---: | ---: | ---: |
| Send response | 5.8 ms | 152.3 ms | 5.5 ms |
| Writer lock probe | 1.45 ms | 128.90 ms | 1.20 ms |
| Send to WebSocket update | 50.8 ms | 200.7 ms | 50.9 ms |

```sh
uv run --no-project --with websockets python tests/write_benchmark.py
```

## Repository layout

| Directory | Contents |
| --- | --- |
| `backend/` | Bare C application, route contracts, database migrations, and HTML entry points |
| `pwa/` | Svelte browser client, editor, service worker, and installable app assets |
| `www/` | Public website and static site build |
| `docs/` | Operator guides, screenshots, and published benchmark data |
| `android/`, `iOS/` | Reserved for the planned native clients |
| `tests/` | Browser, HTTP, deployment, and performance tests |
| `deploy/` | Production deployment configuration |

The running release appears in **Preferences → Advanced → About Super Simple Chat**. When an open tab detects a new build, a dot appears on the profile button. Choose **Update and reload** from the profile menu to apply it. A checkout built with Make displays `dev-<commit>`. Run `make image` for a local Docker image with the same revision label. Published executables and images display their release tag.

Public PWA assets use a content-derived URL under `/assets/pwa/` and a one-year immutable cache lifetime. The service worker checks the integrity of the new shell before activation. Keep `/sw.js` and `/manifest.webmanifest` revalidated. When using a CDN, let private sessions, API responses, and attachments bypass the shared cache. A normal deployment switches asset URLs automatically.

## Build and test

On Linux install a C17 compiler, CMake, GNU Make, Python 3, Node.js, npm, pkg-config, and development headers for SQLite, OpenSSL, json-c, libarchive, libcurl, libpng, and libjpeg. Super Simple Chat uses [bare 0.9.8](https://github.com/mattmezza/bare/tree/267b967e2d47db87bfa619eba5ffbf6098b8b74e). Clone it beside Super Simple Chat and check out that revision, or set `BARE_HOME`.

```sh
make -j4 test
make demo
```

The demo runs in a separate seeded database. Open [the local demo](http://127.0.0.1:8080/) as Maya Chen, the workspace owner. To try the member view, open [local sign-in](http://127.0.0.1:8080/login) in a private window and select **Try the demo as a workspace member**. This signs you in as Olivia Rhye without a password. The shortcut is available only in local demo mode. To test member access in your own workspace, send an invitation with the **Member** role from **Workspace settings → Invitations**.

Stop the demo and run `make run` for a fresh workspace. For hot reload, run Bare from `backend/` using the same database and blob directory as your development instance. After applying migrations, run `bare dev --watch '../pwa/src/**/*' --watch '../pwa/styles/*' --watch '../pwa/public/*' --watch '../pwa/build.mjs'`. Changes to embedded client code rebuild the executable and restart the development server.

```sh
python3 tests/http_flows.py
python3 tests/onboarding.py
python3 tests/notification_delivery.py
npm ci
npx playwright install chromium
npm run test:browser
python3 tests/s3_flows.py
python3 tests/workspace_placement.py
python3 tests/litestream_restore.py   # requires Docker and Litestream 0.5.19+
python3 tests/oidc_flow.py
python3 tests/outbound_flow.py
```

The S3, SSO, and outbound webhook tests use disposable services in Docker. Set `SSC_TEST_VIDEOCALLS=/path/to/videocalls` for the browser suite to run multi-user call tests against a disposable local media service. Set `SSC_TEST_CALLS_ONLY=1` to run the call scenarios on their own. To verify native screen capture on Linux, run `CHAT_NATIVE_SCREEN=1 xvfb-run -a npm run test:browser`.

## Release

With signed commits pushed to `main` and `gh` authenticated, run `make release name=vX.Y.Z`. It verifies the signed commit, signs and pushes the tag, and creates the GitHub release. The release workflow builds the Linux amd64 and arm64 executables, attaches SHA256 checksums, and publishes matching scratch images at `ghcr.io/mattmezza/supersimple.chat:<tag>`.

For an in-app announcement, add the exact release tag to [release-notes.json](pwa/src/release-notes.json) with a `title`, an optional `summary`, and any of the `new`, `improved`, and `fixed` lists. Each entry has a `title` and can include a `description` and `media`. Leave the tag out for a small update with a single refresh action. Use `make VERSION=vX.Y.Z` to build the same announcement locally.

The profile menu’s **What’s new** entry keeps the latest release notes available after refreshing. A release without an announcement carries forward the most recent notes.

Put announcement assets in `pwa/public/` and refer to them as `/assets/chat/filename`. A release can include a `banner` with `src` and `alt`. An entry’s `media` can have `src`, `alt`, and `caption`. For a video, set `type` to `video` and optionally add a `poster` image and a `captions` WebVTT file.

The public website is in [www](www/README.md). Run `make www-check` to build and verify it, and `make www-release` to deploy it to Cloudflare.

[MIT license](LICENSE) · [Bundled dependency notices](licenses)
