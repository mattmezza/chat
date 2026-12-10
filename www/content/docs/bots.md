## Create a bot and grant access

Go to **Workspace settings → Apps → Manage bots**. Create a bot, copy its token, and explicitly grant access to each channel it needs. Tokens are independent of user sessions. Use the same screen to rotate or disable them.

## Native Bot API

| Method | Path | Purpose |
| --- | --- | --- |
| GET | `/api/v1/workspaces/{workspace}/channels` | Granted channels, up to 100. Pass `after` for the next page. |
| GET | `/api/v1/workspaces/{workspace}/channels/{channel}/messages` | History, up to 100 messages. Use `before` for older history or `after` to read forward. |
| POST | `/api/v1/workspaces/{workspace}/channels/{channel}/messages` | Post `text`, optionally with `nonce`, `thread`, or `quote`. |

Native IDs are numeric. Retry with the same nonce and body to avoid duplicate posts. When reading the feed, ignore the bot’s own messages to avoid reply loops.

```sh
curl -fsS https://chat.example.com/api/v1/workspaces/1/channels/2/messages \
  -H "Authorization: Bearer $SSC_BOT_TOKEN" \
  -H 'Origin: https://chat.example.com' \
  -H 'Content-Type: application/json' \
  -d '{"text":"Build finished","nonce":"build-214"}'
```

## Slack SDK compatibility

Set your client’s base URL to the workspace origin followed by `/api/`, and use the Super Simple Chat bot token. For direct POST requests, send the matching `Origin`. The [reverse proxy example](/docs/configure/#https-and-the-reverse-proxy) can set this header for credential-only clients.

```js
import { WebClient } from "@slack/web-api";

const chat = new WebClient(process.env.SSC_BOT_TOKEN, {
  slackApiUrl: "https://chat.example.com/api/",
  headers: { Origin: "https://chat.example.com" },
});
await chat.auth.test();
const { channels } = await chat.conversations.list({
  types: "public_channel,private_channel",
});
if (channels.length > 0) {
  await chat.chat.postMessage({ channel: channels[0].id, text: "*Build complete*" });
}
```

| Area | Supported methods |
| --- | --- |
| Identity | `auth.test`, `users.info`, `users.list` |
| Conversations | `conversations.list`, `conversations.info`, `conversations.members`, `conversations.history`, `conversations.replies` |
| Messages | `chat.postMessage`, `chat.update`, `chat.delete` |
| Reactions | `reactions.add`, `reactions.remove` |

Use the string IDs, timestamps, and cursors Super Simple Chat returns for Slack-compatible methods. Common text blocks, fields, and links render in the app. Vendor-hosted apps require vendor support to point at a different service.

## Events, slash commands, and webhooks

Create integrations from **Workspace settings → Apps**. Slack-compatible message events require a public HTTPS receiver. Verify `X-Slack-Signature` and `X-Slack-Request-Timestamp` using the generated signing secret. Native outbound hooks use `X-Chat-Signature` (HMAC-SHA256 of the exact request body) and `X-Chat-Delivery`, a 64-character hex delivery ID that stays the same across retries. Store it with your side effect and answer 2xx to an ID you have already processed. Earlier releases sent a numeric ID, so widen any column that stores it. A receiver that does not answer 2xx within 5 seconds is retried with growing delays, 13 attempts over about 70 minutes. Deliveries queued for an integration that is then disabled are marked failed. Use `SSC_WEBHOOK_CA_FILE` for a custom trust bundle.

Slash commands register per channel. Replies can be private or public with `response_type: "in_channel"`. Set `BARE_ORIGIN` for the generated `response_url`, which accepts delayed in-channel replies for up to 30 minutes. The command endpoint must answer within 3 seconds, so post slower work through `response_url`. Each member can run 10 slash commands a minute, and the server sends at most two at a time; extra commands get an error to retry.

Incoming webhook URLs accept JSON with a `text` field and return plain-text `ok`. The same token works as a bearer credential on `/hooks/messages`, where you can pass a nonce to deduplicate retries. Keep bot and integration tokens in your secret store.
