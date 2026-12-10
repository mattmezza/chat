## HTTPS and the reverse proxy

Run Super Simple Chat on loopback and proxy it over HTTPS. Public HTTPS is required for web app installation, Web Push, and browser camera, microphone, or screen capture. Forward WebSocket upgrades on `/w/*/live`. Caddy does this by default. A fresh server lets the first visitor create the owner, so set up the owner privately before publishing the origin. Demo mode only signs in visitors from loopback addresses.

```caddyfile
chat.example.com {
    encode zstd gzip
    # Slack-compatible hook URLs carry their secret in the path.
    @hook_secrets path /hooks/slack/* /hooks/slash/*
    log_skip @hook_secrets
    reverse_proxy 127.0.0.1:8080
}
```

Bots and webhooks need no proxy rule: their routes accept requests without an Origin or cookie and check the integration token. `encode` compresses pages, styles and scripts. If you enable access logs, keep `log_skip`, because Slack-compatible hook URLs carry their token in the path. On nginx, turn on `gzip` for `text/css`, `application/javascript` and `application/json`, set `access_log off` for `/hooks/slack/` and `/hooks/slash/`, and send `proxy_set_header X-Forwarded-For $remote_addr;`.

| Setting | Purpose |
| --- | --- |
| `BARE_LISTEN` | Bind address, for example `127.0.0.1:8080`. |
| `BARE_HOST` | Public hostname, such as `chat.example.com`. |
| `BARE_ORIGIN` | Exact public origin, such as `https://chat.example.com`. |
| `BARE_STANDALONE` | Set to `1` for a public origin or when publishing a container port. |
| `SSC_TRUSTED_PROXIES` | Comma-separated proxy addresses whose `X-Forwarded-For` gives the visitor's address for sign-in limits. Defaults to `127.0.0.1,::1`. List the proxy's numeric address when it runs on another host or container. Without it, attempts through that proxy are limited per account only. |
| `BARE_DB` | Writable SQLite path, such as `/var/lib/supersimplechat/supersimplechat.db`. Keep SQLite and its sidecars on local storage. |
| `SSC_UPLOAD_DIR` | Private writable transfer directory. S3-only mode requires tmpfs and defaults to `/dev/shm/supersimplechat-<uid>`. |
| `SSC_UPLOAD_MAX_BYTES` | Defaults to 32 MiB (`33554432`). Allowed range is `1` to `67100672` bytes. Allow another 8 KiB in the proxy for the multipart envelope. |
| `SSC_LINK_FETCH` | Set to `0` to disable server-side link preview and bookmark metadata lookups. |

For a systemd install, edit `/etc/supersimplechat/supersimplechat.env`. Keep secrets readable only by the deployment and service identities. Restart the service and check `/health/ready`. For Docker, recreate the container with the updated environment and existing volume.

## Attachment storage

Choose a writable disk directory using `SSC_BLOB_DIR`, or use a private S3-compatible bucket for file uploads, voice and video messages, recordings, avatars, and workspace icons. Attachment URLs use random IDs. Every request requires a signed-in user with access to the conversation. Open older attachments from their messages or the **Files** screen to get their current links.

For self-hosted object storage, options include [RustFS](https://docs.rustfs.com/en/) and [MinIO](https://github.com/minio/minio). Super Simple Chat uses AWS Signature Version 4 and verifies TLS. Create a private bucket and scope the app’s credentials to that bucket.

| Setting | Purpose |
| --- | --- |
| `SSC_S3_ENDPOINT` | HTTPS bucket URL without a trailing slash, such as `https://s3.example.com/chat-media`. |
| `SSC_S3_REGION` | Signing region. Defaults to `us-east-1`. |
| `SSC_S3_ACCESS_KEY`, `SSC_S3_SECRET_KEY` | Scoped credentials for GetObject, PutObject, and DeleteObject. |
| `SSC_S3_CA_FILE` | Optional PEM trust bundle for a private CA. |
| `SSC_S3_ONLY` | Set to `1` to require S3 for all media and tmpfs for transfer staging. Remove `SSC_BLOB_DIR` and migrate existing media before enabling. |

With the previous `SSC_BLOB_DIR`, current SQLite path and spool, and new S3 settings in the environment, run `supersimplechat storage-migrate` to copy existing attachments, avatars, and workspace icons. The command can be rerun. Test downloads and preserve a backup before retiring the old store. Align bucket lifecycle rules for noncurrent object versions with your [backup and retention policies](/docs/backups/).

### Transfer staging without persistent disk

On Docker, set `shm_size: 256m` on the app service, remove the existing `SSC_UPLOAD_DIR` if it points to the data volume, and set `SSC_S3_ONLY=1`. For `docker run`, use `--shm-size=256m`. Budget that capacity against the container memory limit and increase it if you raise the upload limit or expect many overlapping transfers. A custom `SSC_UPLOAD_DIR` must be on Linux tmpfs, owned by the service user, with mode `0700`.

Uploads, downloads, and export staging use anonymous files on tmpfs. ZIP imports read the staged request in chunks. Exports in this mode are capped at 128 MiB compressed. Export individual channels when a workspace export exceeds that cap. Transfer buffers disappear when the enclosing request ends. Host swap policy governs whether tmpfs pages can be swapped to disk. SQLite, its WAL and shared-memory files, plus operator-initiated backups and restore drills still use their configured paths on disk.

## Workspace access and retention

Open **Workspace settings → Invitations** to invite teammates or guests, and **Members and roles** to review access. Use **People → User groups** to assign groups and set up automatic channel enrollment. Joining a private channel through a group gives the new member access to that channel’s history.

For a community workspace, choose **Anyone with a signup link** under **Workspace settings → Signup links → Edit signup rules**. New members confirm their address through the configured SMTP relay. Use **Copy link** to share a link from the same tab. Workspaces start with invitation-only access. [Invitations and workspace signup](/docs/identity-notifications/#invitations-and-workspace-signup)

Under **Workspace settings → Data management → Inactive members**, set the number of days of inactivity before a member or guest loses access to that workspace. Visiting the workspace in a visible tab or using a feature that saves a change counts as activity. Enabling cleanup or changing the period gives existing members the full period before removals begin. Set `0` to disable cleanup, which is the default. Owners and admins are exempt. Accounts, chat history, and memberships in other workspaces are preserved. Each removal appears in the workspace audit log.

Set message retention from **Workspace settings → Data management**. Enter `0` to keep history indefinitely. A shorter period removes expired messages and schedules attachment cleanup. Back up and check your retention settings before reducing the period. Review administrative changes in **Workspace settings → Audit log**.
