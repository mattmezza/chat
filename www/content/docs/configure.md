## HTTPS and the reverse proxy

Run Super Simple Chat on loopback and proxy it over HTTPS. Public HTTPS is required for web app installation, Web Push, and browser camera, microphone, or screen capture. Forward WebSocket upgrades on `/w/*/live`. Caddy does this by default. A fresh server lets the first visitor create the owner, so set up the owner privately before publishing the origin. Keep demo mode on loopback.

```caddyfile
chat.example.com {
    @integration_client {
        method POST
        path /api/* /hooks/*
        header !Origin
        header !Cookie
    }
    handle @integration_client {
        reverse_proxy 127.0.0.1:8080 {
            header_up Origin https://chat.example.com
        }
    }
    reverse_proxy 127.0.0.1:8080
}
```

Only add the machine-client Origin rule on endpoints that require an independent bot or webhook credential. The rule above doesn’t change requests containing a browser Origin or session cookie.

| Setting | Purpose |
| --- | --- |
| `BARE_LISTEN` | Bind address, for example `127.0.0.1:8080`. |
| `BARE_HOST` | Public hostname, such as `chat.example.com`. |
| `BARE_ORIGIN` | Exact public origin, such as `https://chat.example.com`. |
| `BARE_STANDALONE` | Set to `1` for a public origin or when publishing a container port. |
| `BARE_DB` | Writable SQLite path, such as `/var/lib/supersimplechat/supersimplechat.db`. Keep SQLite and its sidecars on local storage. |
| `SSC_UPLOAD_DIR` | Private writable spool for uploads and exports. |
| `SSC_UPLOAD_MAX_BYTES` | Defaults to 32 MiB (`33554432`). Allowed range is `1` to `67100672` bytes. Allow another 8 KiB in the proxy for the multipart envelope. |
| `SSC_LINK_FETCH` | Set to `0` to disable server-side link preview and bookmark metadata lookups. |

For a systemd install, edit `/etc/supersimplechat/supersimplechat.env`. Keep secrets readable only by the deployment and service identities. Restart the service and check `/health/ready`. For Docker, recreate the container with the updated environment and existing volume.

## Attachment storage

Choose a writable disk directory using `SSC_BLOB_DIR`, or use a private S3-compatible bucket. Voice and video messages, recordings, avatars, and file uploads use the configured backend. The server checks conversation access when serving files.

| Setting | Purpose |
| --- | --- |
| `SSC_S3_ENDPOINT` | HTTPS bucket URL without a trailing slash, such as `https://s3.example.com/chat-media`. |
| `SSC_S3_REGION` | Signing region. Defaults to `us-east-1`. |
| `SSC_S3_ACCESS_KEY`, `SSC_S3_SECRET_KEY` | Scoped credentials for GetObject, PutObject, and DeleteObject. |
| `SSC_S3_CA_FILE` | Optional PEM trust bundle for a private CA. |

With the previous `SSC_BLOB_DIR`, current SQLite path and spool, and new S3 settings in the environment, run `supersimplechat storage-migrate` to copy existing attachments and avatars. The command can be rerun. Test downloads and preserve a backup before retiring the old store. Align bucket lifecycle rules for noncurrent object versions with your [backup and retention policies](/docs/backups/).

## Workspace access and retention

Open **Workspace settings → Permissions** to invite teammates or guests and review their roles. Use **People → User groups** to assign groups and set up automatic channel enrollment. Joining a private channel through a group gives the new member access to that channel’s history.

Set message retention from **Workspace settings → Data management**. Enter `0` to keep history indefinitely. A shorter period removes expired messages and schedules attachment cleanup. Back up and check your retention settings before reducing the period. Review administrative changes in **Workspace settings → Audit log**.
