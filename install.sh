#!/bin/sh
set -eu

die() { printf '%s\n' "$*" >&2; exit 1; }
log() { printf '%s\n' "$*" >&2; }
need() { command -v "$1" >/dev/null 2>&1 || die "Install $1 and run the installer again."; }

interactive=1
service=1
version=${CHAT_VERSION:-latest}
prefix=
while [ "$#" -gt 0 ]; do
    case "$1" in
        --non-interactive) interactive=0 ;;
        --no-service) service=0 ;;
        --version)
            [ "$#" -gt 1 ] || die 'Supply a release tag after --version.'
            shift; version=$1 ;;
        --prefix)
            [ "$#" -gt 1 ] || die 'Supply an absolute directory after --prefix.'
            shift; prefix=$1 ;;
        -h|--help)
            cat <<'HELP'
Install Chat on Linux x86-64 or ARM64.
  --non-interactive  Read settings from the environment and use defaults.
  --no-service       Install for the calling user and print a start command.
  --version TAG      Download a specific release (default: latest).
  --prefix PATH      Override the binary prefix (the executable goes in PATH/bin).

A systemd install requires root. The portable mode requires a writable prefix.
Set CHAT_HOSTNAME for a public HTTPS reverse proxy and CHAT_PORT for the local
port. For S3, supply CHAT_S3_ENDPOINT, CHAT_S3_ACCESS_KEY, CHAT_S3_SECRET_KEY,
and optionally CHAT_S3_REGION and CHAT_S3_CA_FILE.
HELP
            exit 0 ;;
        *) die "Unknown option $1. Run with --help for usage." ;;
    esac
    shift
done
case "$(uname -s):$(uname -m)" in
    Linux:x86_64|Linux:amd64) arch=amd64 ;;
    Linux:aarch64|Linux:arm64) arch=arm64 ;;
    *) die 'Chat release executables support Linux on x86-64 and ARM64.' ;;
esac
for program in curl sha256sum mktemp install awk grep sed mv; do need "$program"; done
if [ "$service" = 1 ]; then
    [ "$(id -u)" = 0 ] || die 'Run this installer with sudo or use --no-service for a user install.'
    need systemctl
    [ -d /run/systemd/system ] || die 'A running systemd is required. Use --no-service on this system.'
    prefix=${prefix:-/usr/local}
    config_dir=/etc/chat
    data_dir=/var/lib/chat
else
    prefix=${prefix:-$HOME/.local}
    config_dir=${XDG_CONFIG_HOME:-$HOME/.config}/chat
    data_dir=${XDG_STATE_HOME:-$HOME/.local/state}/chat
fi
for path in "$prefix" "$config_dir" "$data_dir"; do
    case "$path" in /*) ;; *) die 'Installation paths must be absolute.' ;; esac
    case "$path" in *[!a-zA-Z0-9_./-]*) die "Unsupported characters in path $path." ;; esac
done
if [ "$interactive" = 1 ]; then
    if ! ( : </dev/tty ) 2>/dev/null; then
        die 'An interactive terminal is required. Use --non-interactive in automation.'
    fi
    exec 3</dev/tty
fi

prompt() {
    description=$1 default=$2
    if [ "$interactive" = 0 ]; then printf '%s' "$default"; return; fi
    printf '%s [%s] ' "$description" "$default" >/dev/tty
    IFS= read -r answer <&3 || die 'Installation cancelled.'
    printf '%s' "${answer:-$default}"
}

secret() (
    description=$1 default=$2
    if [ "$interactive" = 0 ] || [ -n "$default" ]; then printf '%s' "$default"; exit; fi
    settings=$(stty -g <&3)
    trap 'stty "$settings" <&3' EXIT
    trap 'exit 1' HUP INT TERM
    printf '%s ' "$description" >/dev/tty
    stty -echo <&3
    IFS= read -r answer <&3 || die 'Installation cancelled.'
    printf '\n' >/dev/tty
    printf '%s' "$answer"
)

config="$config_dir/chat.env"
new_config=0
if [ ! -f "$config" ]; then
    new_config=1
    log 'Chat requires persistent state. Use an S3-compatible bucket for shared or production storage.'
    host=$(prompt 'Public hostname (enter localhost for local use)' "${CHAT_HOSTNAME:-localhost}")
    case "$host" in ""|*[!a-zA-Z0-9.-]*) die 'Enter a hostname without the scheme, path, or port.' ;; esac
    port=$(prompt 'Local HTTP port' "${CHAT_PORT:-8080}")
    case "$port" in ""|*[!0-9]*) die 'Enter a port from 1024 to 65535.' ;; esac
    [ "${#port}" -le 5 ] && [ "$port" -ge 1024 ] && [ "$port" -le 65535 ] ||
        die 'Enter a port from 1024 to 65535.'
    default_storage=local
    [ -z "${CHAT_S3_ENDPOINT:-}" ] || default_storage=s3
    storage=$(prompt 'Attachment storage (local or s3)' "$default_storage")
    case "$storage" in
        s3)
            endpoint=$(prompt 'HTTPS bucket URL (no trailing slash)' "${CHAT_S3_ENDPOINT:-}")
            case "$endpoint" in https://?*) ;; *) die 'An HTTPS bucket URL is required.' ;; esac
            case "$endpoint" in */) die 'Remove the trailing slash from the bucket URL.' ;; esac
            region=$(prompt 'S3 region' "${CHAT_S3_REGION:-us-east-1}")
            key=$(secret 'S3 access key' "${CHAT_S3_ACCESS_KEY:-}")
            value=$(secret 'S3 secret key' "${CHAT_S3_SECRET_KEY:-}")
            [ -n "$key" ] && [ -n "$value" ] || die 'S3 credentials are required.'
            ;;
        local) ;;
        *) die 'Choose local or s3 storage.' ;;
    esac
fi

case "$version" in
    latest) url=https://github.com/mattmezza/chat/releases/latest/download ;;
    *)
        printf '%s\n' "$version" | grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+$' || die 'Use a tag such as v0.1.0.'
        url="https://github.com/mattmezza/chat/releases/download/$version" ;;
esac
umask 077
temp=$(mktemp -d)
pending=
cleanup() { rm -rf "$temp"; if [ -n "$pending" ]; then rm -f "$pending"; fi; }
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
binary="chat-linux-$arch"
download() {
    curl --fail --silent --show-error --location --proto '=https' --proto-redir '=https' \
        --retry 3 --connect-timeout 15 "$url/$1" -o "$temp/$1"
}
log "Downloading Chat $version for $arch."
download "$binary"
download SHA256SUMS
awk -v name="$binary" '$2 == name && length($1) == 64 && $1 !~ /[^0-9a-f]/ { print }' \
    "$temp/SHA256SUMS" > "$temp/selected.sum"
[ "$(wc -l < "$temp/selected.sum")" -eq 1 ] || die 'The binary has no unique release checksum.'
(cd "$temp" && sha256sum -c selected.sum)
chmod 0700 "$temp/$binary"
"$temp/$binary" version --json >/dev/null

write_setting() {
    printf '%s="' "$1"
    printf '%s' "$2" | sed 's/[\\"$`]/\\&/g'
    printf '"\n'
}
install -d -m 0700 "$config_dir"
if [ "$service" = 0 ]; then
    install -d -m 0700 "$data_dir"
fi
if [ "$new_config" = 1 ]; then
    if [ "$host" = localhost ]; then
        public_host="localhost:$port"
        origin="http://$public_host"
    else
        public_host=$host
        origin="https://$host"
    fi
    {
        write_setting BARE_DB "$data_dir/chat.db"
        write_setting BARE_LISTEN "127.0.0.1:$port"
        write_setting BARE_HOST "$public_host"
        write_setting BARE_ORIGIN "$origin"
        write_setting BARE_STANDALONE 1
        write_setting CHAT_UPLOAD_DIR "$data_dir/uploads"
        if [ "$storage" = s3 ]; then
            write_setting CHAT_S3_ENDPOINT "$endpoint"
            write_setting CHAT_S3_REGION "$region"
            write_setting CHAT_S3_ACCESS_KEY "$key"
            write_setting CHAT_S3_SECRET_KEY "$value"
            if [ -n "${CHAT_S3_CA_FILE:-}" ]; then write_setting CHAT_S3_CA_FILE "$CHAT_S3_CA_FILE"; fi
        else
            write_setting CHAT_BLOB_DIR "$data_dir/objects"
        fi
    } > "$temp/chat.env"
    install -m 0600 "$temp/chat.env" "$config"
else
    log "Keeping existing settings in $config."
fi

install -d -m 0755 "$prefix/bin"
pending=$(mktemp "$prefix/bin/.chat.XXXXXX")
install -m 0755 "$temp/$binary" "$pending"
mv -f "$pending" "$prefix/bin/chat"
pending=
if [ "$service" = 1 ]; then
    cat > "$temp/chat.service" <<UNIT
[Unit]
Description=Chat workspace server
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
DynamicUser=yes
StateDirectory=chat
StateDirectoryMode=0700
WorkingDirectory=/var/lib/chat
EnvironmentFile=$config
ExecStart=$prefix/bin/chat start
Restart=on-failure
RestartSec=3
NoNewPrivileges=yes
PrivateTmp=yes
ProtectHome=yes
ProtectSystem=strict

[Install]
WantedBy=multi-user.target
UNIT
    install -m 0644 "$temp/chat.service" /etc/systemd/system/chat.service
    systemctl daemon-reload
    systemctl enable chat.service
    systemctl restart chat.service
    log 'Chat is installed. View status with systemctl status chat.'
else
    log "Start Chat with: set -a; . $config; set +a; $prefix/bin/chat start"
fi
if [ "$new_config" = 1 ]; then
    if [ "$host" != localhost ]; then
        log "Point $host to your HTTPS reverse proxy and forward to 127.0.0.1:$port."
        log 'Register the first owner before granting wider access to the site.'
    fi
    log "Open $origin to create the first owner and invite your team."
fi
