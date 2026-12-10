## Get a workspace running

[Install Super Simple Chat](/docs/install/) on Linux x86-64 or ARM64, or run the container. A single executable includes the Svelte web app, Bare server, and SQLite migrations. Open the setup URL and register the owner account before exposing a new install. Then invite your team from **Workspace settings → Permissions**.

## Run a production instance

1. [Put the service behind HTTPS](/docs/configure/) and pick an attachment store.
2. [Back up SQLite and your files](/docs/backups/) before the workspace holds anything you need to keep.
3. [Set up sign-in, push notifications, and email](/docs/identity-notifications/) as needed.
4. [Deploy Videocalls](/docs/calls/) if you want live calls, screen sharing, and recording.
5. [Check readiness and plan upgrades](/docs/operations/) before opening the workspace to your team.

## Move a team over

- [Import Slack history](/docs/slack/) and review what carries over before the switch.
- [Connect your own bots and webhooks](/docs/bots/) and check which Slack API methods are supported.
- [Give a workspace its own database and region](/docs/workspaces/) if you need separate backups, media storage, or writer locks.
