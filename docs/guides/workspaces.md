## Write and share in conversations

Use the pencil on your message to edit it while the workspace’s edit window is open. Choose **More message actions** to quote, pin, save, or follow a message. The composer shows an excerpt when you quote a message. Start a line with `> ` to format your own block quote, or choose **Block quote** in the formatting toolbar. Open **Pins** or **N pinned** in the conversation header to jump to pinned messages.

Click the keyboard hint below the conversation composer to change what Enter does. Choose Enter to send and Shift+Enter for a new line, or let Enter insert a line and send with Ctrl+Enter (Command+Enter on Mac). The choice is saved in **Preferences → Advanced** for this workspace. On a touch screen, use the Send button.

Open **Threads** to browse conversations with replies, ordered by the latest reply. Use **Unread** or **Read** to filter the list and **Previous page** or **Next page** to browse. With automatic reading disabled in Preferences, use the checkmark to mark a thread as read.

Open a search result or Activity entry to see the message in context. Scroll up or down for more history, or use **Jump to newest** to return to the end of the conversation. Select a date divider for **Today**, **Yesterday**, the preceding weekdays, or a custom date.

In **Workspace settings → Data management**, owners and admins can set how long authors have to edit a message. The default is 120 minutes from when it was sent. Set the window to 0 to disable edits. Deleting a message removes its content and attachments and leaves an attributed note in its place. Existing thread replies stay in the conversation.

Click an attached image or filename to open its preview with the conversation thread alongside it. The same composer controls are available in conversations, threads, and call chat.

Choose **Record voice message** or **Record video message** in the composer. Check the microphone level, choose an input device, and start recording. Review or retake the clip before sending. Clip uploads use the workspace’s [configured file storage](/docs/configure/#attachment-storage).

## Choose a home for each workspace

The default installation has one local SQLite database. If one workspace needs its own region, backup schedule, or independent writer lock, move it to a separate Super Simple Chat process with its own SQLite file and media store. Run its HTTP, WebSocket, and background workers in that region. Use a separate HTTPS hostname and optionally share an OIDC sign-in provider. Each workspace has one writable home. Sessions, activity, and organization analytics are local to each instance.

On a shared installation, use the workspace switcher before opening **Preferences**. Profile details, photo, status, manual availability, and preferences such as notification delivery, Home, Navigation and Appearance apply to the active workspace. Each Preferences tab has a bookmarkable URL. The account email and sign-in credentials are shared. Your browser's push permission applies to the installation, and you can choose separately which workspaces send push notifications.

A status emoji appears on your avatar in message headers and teammate lists until the status expires or you clear it. To check which app release you’re running, open **Preferences → Advanced → About**.

## Move a workspace

1. Back up SQLite and media, stop writes to the original instance, and keep it stopped through extraction. Apply current migrations to the stopped database.
2. Copy the workspace key from its URL. Create a workspace snapshot. Create a remainder database if others will stay on the original host. The commands refuse to overwrite existing paths and require free space for a temporary source backup.
3. Copy the listed objects with the same keys to the new store and verify their byte counts. Keep the old media for rollback.
4. Run the new process on the extracted database with `SSC_WORKSPACE_KEY` set. Set `BARE_HOST` and `BARE_ORIGIN` to its public host. Give each database a distinct backup prefix. Point the old instance at the remainder and back it up under a fresh prefix before accepting writes.
5. Test workspace access and reroute bot and webhook integrations. Ask members to sign in and re-enable push at the new hostname.

```sh
export BARE_DB=/var/lib/supersimplechat/supersimplechat.db
key=abc123def4
mkdir -m 700 /srv/chat-move
supersimplechat migrate apply
supersimplechat workspace snapshot "$key" /srv/chat-move/workspace.db
supersimplechat workspace remainder "$key" /srv/chat-move/remaining.db
BARE_DB=/srv/chat-move/workspace.db supersimplechat workspace objects > /srv/chat-move/objects.tsv
```

The object manifest contains storage backend, key, and size. Conversation URLs keep their paths. Pending scheduled messages and invite records move with the workspace. Add a redirect for that key at the old origin if you want existing bookmarks to keep working.

```caddyfile
@moved_workspace path /app/abc123def4 /app/abc123def4/*
redir @moved_workspace https://chat-eu.example.com{uri} 307
```
