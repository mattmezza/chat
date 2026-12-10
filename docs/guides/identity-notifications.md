## Invitations and workspace signup

Workspaces are invitation-only by default. In **Workspace settings → Invitations**, invite a teammate by email address and choose a role. A guest invitation also needs a channel. Copy the invitation code or link to share it yourself or check **Email the invitation** to queue it for your configured SMTP relay. Invitees can paste a code under **Sign up or join a workspace**. With Google sign-in configured, they can follow the invitation link and choose **Continue with Google**. Pending invitations expire after seven days. The pending list shows delivery status and lets you revoke an invitation or edit it and generate a fresh link.

Under **Workspace settings → Signup links → Edit signup rules**, allow an exact email domain such as `@example.com` or enter an approved address per line. Use **Copy link** to share a signup link. Signup sends a 60-minute confirmation link, checks the current rule again when the recipient uses it and adds them as a member. An exact domain only includes addresses at that domain. A Google or OIDC identity that the broker has verified can also join through the workspace signup link. Verified Gmail sign-in recognizes dots and plus tags that map to the same Gmail inbox when checking invitation and approved email addresses.

For a public community, choose **Anyone with a signup link**. Each applicant opens a confirmation link sent via SMTP before creating an account or signing in to join. The same email confirmation is required for Google and OIDC sign-in in this mode. Changing the rule to **Invitation only** closes public signup, including outstanding confirmation links. Existing members keep their access. An expired membership can sign up again while the public rule is active.

Use **Create link** to give different audiences their own named links. All links follow the workspace’s signup rules. In a link’s menu, **Revoke link** closes the link and **Regenerate link** gives it a new URL. Both actions cancel outstanding email confirmations from that link. **Replace revoked link** makes a link available again with a new URL. Existing shared URLs appear as **Original signup link**.

Use the authenticated sender address in `SSC_MAIL_FROM` and set `BARE_ORIGIN` to the public HTTPS address. Confirm it receives an invitation at an external mailbox before sharing a signup link. See the [SMTP settings](#notifications) below.

### Password resets

Choose **Forgot your password?** from the sign-in screen. Password accounts can reset their password with a 30-minute email link when SMTP is configured. A completed reset invalidates existing sessions and outstanding reset links. Accounts that use SSO exclusively recover access with their identity provider.

## Single sign-on

Super Simple Chat uses an OIDC broker such as OAuth2 Proxy. Register the callback `https://chat.example.com/oauth2/callback` with your identity provider. Set `SSC_SSO_KEY` on Super Simple Chat and `CHAT_SSO_KEY` in the provided Caddy configuration to the same random value of at least 32 characters. Set `SSC_SSO_ISSUER` on the app and `CHAT_EDGE_HOST` on Caddy. The stable subject and verified email identify the member. Workspace access is available to existing members, invited users and people covered by a workspace signup rule.

Use the Caddy configuration and OAuth2 Proxy example together. Run the example with `--alpha-config` and the same flags as the Google steps below, with `OIDC_ISSUER_URL`, `OIDC_CLIENT_ID` and `OIDC_CLIENT_SECRET` in the broker environment and your allowed `--email-domain`. The broker must forward the provider's `email_verified` claim: Super Simple Chat refuses SSO sign-in, signup and account linking without a verified email. Test with an invited member and an account outside your workspace admission rules. [Caddy configuration](https://github.com/mattmezza/supersimple.chat/blob/main/deploy/Caddyfile) · [OAuth2 Proxy example](https://github.com/mattmezza/supersimple.chat/blob/main/deploy/oauth2-proxy.oidc.yaml)

### Sign in with Google

1. In Google Cloud, open **Google Auth Platform** and configure **Branding** and **Audience**. Use **External** to invite Gmail users outside your organization. The broker requests only `openid profile email`, which Google exempts from the External test-user requirement. In **Clients**, create a **Web application** and add your public origin followed by `/oauth2/callback` under **Authorized redirect URIs**. [Google audience settings](https://support.google.com/cloud/answer/15549945?hl=en) · [Google OAuth client setup](https://developers.google.com/identity/protocols/oauth2/web-server)
2. Save the Google client ID and secret in a private broker environment file. Set `OAUTH2_PROXY_COOKIE_SECRET` to a separate value from `openssl rand -hex 16`, and set the callback URL. The broker accepts verified Gmail and Google Workspace addresses. Google accounts using third-party mailboxes can sign in to Super Simple Chat with email instead. [Google’s email ownership guidance](https://developers.google.com/identity/gsi/web/guides/verify-google-id-token)

   ```dotenv
   GOOGLE_CLIENT_ID=your-client-id
   GOOGLE_CLIENT_SECRET=your-client-secret
   OAUTH2_PROXY_COOKIE_SECRET=your-32-character-cookie-secret
   OAUTH2_PROXY_REDIRECT_URL=https://app.supersimple.chat/oauth2/callback
   ```

3. Run OAuth2 Proxy on the same host as the edge, bound to loopback. Copy the Google configuration to your operator configuration directory and use the exact OAuth2 Proxy version shown. If your edge runs in a container, adapt the loopback binding and use a private bridge. [Google broker configuration](https://github.com/mattmezza/supersimple.chat/blob/main/deploy/oauth2-proxy.google.yaml) · [OAuth2 Proxy configuration](https://oauth2-proxy.github.io/oauth2-proxy/configuration/alpha-config/)

   ```sh
   docker run -d --name ssc-google --restart unless-stopped --network host \
     --read-only --cap-drop ALL --security-opt no-new-privileges \
     --env-file "$PWD/google.env" \
     --mount "type=bind,src=$PWD/oauth2-proxy.google.yaml,dst=/config.yaml,readonly" \
     quay.io/oauth2-proxy/oauth2-proxy:v7.15.6 \
     --alpha-config=/config.yaml --email-domain='*' --reverse-proxy=true \
     --trusted-proxy-ip=127.0.0.1 --cookie-name=__Host-ssc_oidc \
     --cookie-secure=true --cookie-samesite=lax --skip-provider-button=true --request-logging=false
   ```

4. Generate the app’s separate broker key with `openssl rand -hex 32`. Put it in `SSC_SSO_KEY` in the app environment, set `SSC_SSO_ISSUER=https://accounts.google.com`, then recreate the app service to reload its environment. In Caddy use the supplied configuration. In Nginx include the supplied fragment inside this app's TLS virtual host and adjust the app upstream, host and key. On all ordinary app proxy paths strip client-supplied `X-Chat-Broker-Key` and `X-Chat-SSO-*` headers. The authenticated callback supplies the broker key, subject, verified email and hosted domain over the private connection. Run `nginx -t` before reloading. [Nginx example](https://github.com/mattmezza/supersimple.chat/blob/main/deploy/nginx-oidc.conf.example)
5. In a private browser window, visit the application and choose **Continue with Google**. Start with an invited email address that matches the Google account. Test an uninvited Google account too. It should be refused unless it is an existing member or eligible under the signup rule of a workspace whose signup link it used.

If you installed the Google broker example before v0.7.7, update its YAML and restart the OAuth2 Proxy container. The updated config forwards the stable subject and verified email separately. Then retry using the invitation link.

## Notifications

Activity works in the default install. Push and email require server configuration. `@all` targets conversation members. `@here` targets members currently online. In conversations with more than 100 members, only workspace admins and conversation managers notify everyone with them. Person and group mentions respect the recipient’s access to the conversation. Members can follow threads or snooze push and email from Activity. Snoozing leaves Activity unread counts available.

Invitations, signup confirmations, and digests show the workspace name. These emails carry the workspace logo inline when one is available. Password resets apply to the account across its workspaces.

The workspace switcher shows an unread Activity count next to each workspace with unread notifications. A dot on the workspace icon indicates unread Activity in another workspace. Open tabs receive updates over a WebSocket, including in the background. If the browser suspends the app, it catches up on reconnect. Web Push can still deliver alerts on supported devices.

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

Keep the same key across updates and back it up. Set `SSC_VAPID_KEY_FILE` to the absolute path and `SSC_PUSH_SUBJECT` to a contact URI. With Docker, mount the key read-only and make it readable by the UID that runs the app. Set the exact public HTTPS `BARE_ORIGIN`. Restart the service, or recreate the app container to read the new environment.

On each device, open **Preferences → Notifications**, leave **Send push notifications to subscribed devices** selected, then choose **Enable push here** and grant permission. On iPhone and iPad, add the app to the Home Screen and launch it from there first. To test, put the app in the background and send the recipient a DM from another account. Allow about a minute for the initial delivery. After a successful push, further activity can be batched for 90 seconds. Device permissions and focus settings still apply. [Web Push on iOS and iPadOS](https://webkit.org/blog/13878/web-push-for-web-apps-on-ios-and-ipados/)

Chrome on Android can show **Reply in thread** on a push notification that previews one message. Sending from the notification uses the signed-in session and posts to the message’s thread. Tap the notification to open Activity on devices that offer only a notification tap. [Chrome notification actions](https://web.dev/articles/push-notifications-display-a-notification)

### Email digests

When SMTP is configured, the daily digest is enabled by default for each workspace. It sends only when there is unread activity. The default delivery time is 09:00 in the detected timezone, or UTC when unavailable. Members can change the time and timezone, turn the digest off, or pause it in each workspace. Each email includes HTML and plain-text versions.
