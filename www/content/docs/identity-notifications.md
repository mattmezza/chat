## Single sign-on

Super Simple Chat uses an OIDC broker such as OAuth2 Proxy. Register the callback `https://chat.example.com/oauth2/callback` with your identity provider. Set `SSC_SSO_KEY` on Super Simple Chat and `CHAT_SSO_KEY` in the provided Caddy configuration to the same random value of at least 32 characters. Set `SSC_SSO_ISSUER` on the app and `CHAT_EDGE_HOST` on Caddy. The stable subject and verified email identify the member. Workspace access is still invitation-based.

Use the [Caddy configuration](https://github.com/mattmezza/supersimple.chat/blob/main/deploy/Caddyfile) and [OAuth2 Proxy example](https://github.com/mattmezza/supersimple.chat/blob/main/deploy/oauth2-proxy.cfg.example) together. Test with an invited member and a user who has no invitation.

## Notifications

Activity works in the default install. Push and email require server configuration. `@all` targets conversation members. `@here` targets members currently online. Person and group mentions respect the recipient’s access to the conversation. Members can follow threads or snooze push and email from Activity. Snoozing leaves Activity unread counts available.

| Setting | Purpose |
| --- | --- |
| `SSC_VAPID_KEY_FILE` | Persistent Web Push private key (P-256 PEM). |
| `SSC_PUSH_SUBJECT` | Sender contact URI such as `mailto:admin@example.com`. |
| `SSC_SMTP_URL` | `smtps://smtp.example.com:465` or `smtp://smtp.example.com:587` with mandatory STARTTLS. |
| `SSC_MAIL_FROM` | Sender address accepted by the mail relay. |
| `SSC_SMTP_USER`, `SSC_SMTP_PASSWORD` | Credentials if required by the relay. |
| `SSC_SMTP_CA_FILE` | Optional PEM trust bundle for a private SMTP CA. |
| `SSC_ZONEINFO_DIR` | Optional override for `/usr/share/zoneinfo`. |

### Web Push

```sh
(umask 077 && supersimplechat push-keygen > chat-vapid.pem)
```

Keep the same key across updates. Store it where the service can read it. With Docker, use a read-only mount that UID 65532 can read. Set a public HTTPS `BARE_ORIGIN`. Each person can enable push per device in **Preferences → Notifications**. On iPhone and iPad, add the web app to the Home Screen first. Delivery batches unread activity and sends at most one successful push per device every 90 seconds. Device permissions and focus settings still apply. [Web Push on iOS and iPadOS](https://webkit.org/blog/13878/web-push-for-web-apps-on-ios-and-ipados/)

### Email digests

When SMTP is configured, the daily digest is enabled by default. It sends only when there is unread activity. The default delivery time is 09:00 in the detected timezone, or UTC when unavailable. Members can change the time and timezone, turn the digest off, or pause it. Each email includes HTML and plain-text versions.
