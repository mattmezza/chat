## Install with systemd

Use a Linux x86-64 or ARM64 host with systemd, `curl`, common shell utilities, and a working CA bundle. Install your distribution’s `tzdata` package so local-time digests and user timezones work. Run the installer in a terminal.

```sh
curl -fsSL https://supersimple.chat/install.sh | sudo sh
```

The installer downloads the release, checks its SHA-256 checksum, installs the executable, and writes the systemd unit. It asks for a hostname, local port, attachment storage, and optional Videocalls settings. Open the printed URL and create the first owner before exposing the reverse proxy. Signups after that are invitation-only. Send invites from **Workspace settings → Permissions**.

To inspect the script before running it or to pin a version:

```sh
curl -fsSL https://supersimple.chat/install.sh -o install.sh
less install.sh
sudo sh install.sh --version {{version}}
```

### Unattended or user installs

Use `--non-interactive` for automation. Configure `SSC_HOSTNAME`, `SSC_PORT`, and any S3 or Videocalls settings in the installer environment. The default binds to loopback on port 8080 with attachments on disk. Use `--no-service` to install as your current user without systemd. The installer prints the command to start the app. For a custom absolute prefix use `--prefix /path/to/prefix`.

## Install with Docker

The multi-architecture image contains the executable, CA certificates, and timezone data. The server runs as UID and GID 65532 and applies migrations at startup.

```sh
docker volume create supersimplechat-data
docker run -d --name supersimplechat --restart unless-stopped --read-only \
  -p 127.0.0.1:8080:8080 \
  -v supersimplechat-data:/data \
  -e SSC_BLOB_DIR=/data/objects \
  ghcr.io/mattmezza/supersimple.chat:{{version}}
```

Open [http://localhost:8080](http://localhost:8080) and create the first owner. If you’re using a bind mount, give UID 65532 write access to the directory. Set `BARE_HOST` and `BARE_ORIGIN` for a public HTTPS proxy, and pass production configuration in an environment file accessible to your deployment user. See [Production configuration](/docs/configure/).

## Upgrade

Back up SQLite, attachments, and configuration first. Read the release notes, then rerun the installer with the new tag. It keeps the current configuration and data. On Docker, recreate the container with the new image tag, the same volume, and the same settings. Never run two writers against the same database file during an upgrade. Migrations run on startup, so keep the pre-upgrade backup before attempting a rollback.

The systemd installer carries forward legacy Chat configuration and drop-ins. The binary still accepts `CHAT_*` settings as aliases, with `SSC_*` taking precedence. Live calls end when the app restarts. [Downloads and release notes](https://github.com/mattmezza/supersimple.chat/releases)
