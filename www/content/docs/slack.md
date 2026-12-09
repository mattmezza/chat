## Import your export

Use a Slack **JSON ZIP** export. Slack’s plan and export permissions determine which channels and messages the export contains. Keep a copy of the original export. If you require private channels or DMs, check export access before picking a cutover date. [Slack export instructions](https://slack.com/help/articles/201658943-Export-your-workspace-data)

1. Review the ZIP and import it into a private test workspace first. In **Workspace settings → Data management**, select **Import Slack export**.
2. Make sure all participants have matching workspace accounts if you want to import DMs. Review authors, timestamps, threads, and channel visibility after import.
3. Check representative file links. The import carries over links, and their original Slack access rules still apply. If you need a standalone archive of files, arrange to retrieve those files from Slack before closing access.
4. Verify bots, webhooks, and slash commands with the [integration guide](/docs/bots/). During cutover, pause writes to your original workspace, take the final export, and retain your rollback copy until the team verifies history and access.

The upload ceiling applies to the ZIP. See [Production configuration](/docs/configure/#https-and-the-reverse-proxy) for the supported range. To get your data out of Super Simple Chat, use **Export content** under **Data management**. The ZIP includes original attachment bytes accessible to the exporting account. You can also export an individual channel.

## What carries over

| Area | Super Simple Chat supports | Check before switching |
| --- | --- | --- |
| Everyday chat | Channels, threads, DMs, formatting, search, files, scheduled sends, pins, bookmarks, mentions, and reactions | Group DMs hold up to nine people. Clients run in the browser and install as a PWA. |
| History | Slack JSON messages, authors, timestamps, threads, and file links | Scope depends on the export. Imported DMs need matching accounts for everyone. An admin who isn’t part of an existing DM imports its history as a separate conversation. Imported messages carry an Imported label and are never dated after the import. File links keep their original permissions. |
| Calls | One-to-one and group calls, screen sharing, annotations, and recordings with Videocalls | Videocalls is a separate service. Large conferences, dial-in, and AI call notes are outside current coverage. |
| Administration | Workspace roles, guests, groups, retention, audit log, and brokered OIDC single sign-on | SCIM, eDiscovery, legal holds, DLP, and Slack Connect are outside current coverage. |
| Apps | Supported Slack Web API methods, signed message events, webhooks, and slash commands | Check SDK methods before cutover. Slack Marketplace installation, OAuth, Socket Mode, Workflow Builder, and full interactive Block Kit are outside current coverage. |
