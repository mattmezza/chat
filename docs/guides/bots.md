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

## Slash commands

1. In **Workspace settings → Apps → Add integration**, choose **Slack-compatible slash command**. Enter the app name, a command such as `/deploy`, an optional usage hint, and its public HTTPS endpoint. Choose the whole workspace or one channel. An enabled channel command takes precedence over a workspace command with the same name.
2. Copy the signing secret into your app or bot. Verify `X-Slack-Signature` and `X-Slack-Request-Timestamp` against the raw form-encoded POST before using `command`, `text`, or the caller and conversation IDs. A DM has a `D` ID and the name `directmessage`. [Slack request signing](https://docs.slack.dev/authentication/verifying-requests-from-slack/)
3. Type `/` in the main composer and pick a command or enter its name. Members can invoke workspace commands in their joined channels, DMs, and group DMs where they can post. Start a message with a space before `/` to send it as ordinary text.

Return an empty 2xx acknowledgement, plain text, or a JSON message within three seconds. Plain text and JSON with the default `ephemeral` visibility appear only to the caller. An immediate JSON response with `response_type: "in_channel"` publishes the caller's command, including its arguments, and the app's reply to the conversation. An immediate response containing only `response_type: "in_channel"` publishes the command alone. The destination's posting rules apply. [Slack slash command responses](https://docs.slack.dev/interactivity/implementing-slash-commands/)

Set `BARE_ORIGIN` to the app's public origin to include a `response_url`. POST JSON to it up to five times within 30 minutes. A delayed `in_channel` reply goes to the original conversation and publishes only the reply. Delayed private replies appear for the caller while they stay in that conversation. Disabling the command revokes its outstanding response URLs. Each member can run up to ten commands a minute, with two outbound command requests at a time across the server. [Slack interaction responses](https://docs.slack.dev/interactivity/handling-user-interaction/)

Commands run through HTTPS from the main composer. Compatibility covers signed form requests, text replies, and visible text from supported blocks. Threads, modal triggers, interactive blocks, and response updates or deletion are outside this surface. A command's response URL allows replies only to its invocation. Bot tokens still need explicit channel grants, and the bot API has no DM access.

## Events and webhooks

Create integrations from **Workspace settings → Apps**. Slack-compatible message events require a public HTTPS receiver. Verify `X-Slack-Signature` and `X-Slack-Request-Timestamp` using the generated signing secret. Native outbound hooks use `X-Chat-Signature` (HMAC-SHA256 of the exact request body) and `X-Chat-Delivery`, a 64-character hex delivery ID that stays the same across retries. Store it with your side effect and answer 2xx to an ID you have already processed. Earlier releases sent a numeric ID, so widen any column that stores it. A receiver that does not answer 2xx within 5 seconds is retried with growing delays, 13 attempts over about 70 minutes. Deliveries queued for an integration that is then disabled are marked failed. Use `SSC_WEBHOOK_CA_FILE` for a custom trust bundle.

Incoming webhook URLs accept JSON with a `text` field and return plain-text `ok`. The same token works as a bearer credential on `/hooks/messages`, where you can pass a nonce to deduplicate retries. Keep bot and integration tokens in your secret store.
