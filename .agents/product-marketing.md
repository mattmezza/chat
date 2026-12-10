# Super Simple Chat product marketing context

Updated December 10, 2026.

## Product

Super Simple Chat is free, open-source team chat for organizations and communities that want to run it on infrastructure they choose. Core chat ships as one Linux executable with SQLite and can also run in Docker. Members use the browser or install the progressive web app. The project is built by Merola Software & Services in Zürich, Switzerland.

The self-hosted software is MIT-licensed. Operators cover infrastructure, upgrades, and backups. Managed hosting and Slack migration assistance are quoted individually. A separate free hosted workspace offering is planned.

## Audience

| Audience | Job to be done | What they need to see |
| --- | --- | --- |
| Small team lead | Keep decisions, files, and handoffs accessible as people join and leave | Searchable history, familiar channels and threads, and no per-seat software fee |
| Community organizer | Give members a home and control how they join | Signup links or invitations, groups, and a browser-based app members can install |
| Technical operator | Choose where data sits and restore it after a failure | Deployment docs, SQLite, disk or S3-compatible media, retention controls, and restore drills |
| Slack workspace admin | Move conversations and verify integrations before cutover | A JSON ZIP import, an explicit list of what carries over, and supported API methods |

## Positioning

The everyday work is familiar. Teams have channels, threads, DMs, search, files, and scheduled messages. Operators choose the host and backup location, set retention, and can export content. Prospects may be weighing managed chat, another open-source server, a forum, or an existing group chat. Describe the concrete changes in cost, access, and upkeep when a team chooses to self-host. Avoid unsupported vendor comparisons and legal or compliance claims.

Use concrete situations to explain the stakes. A seat price changes at renewal, a new teammate needs the decision behind a change, or a provider changes its backup regions while a team works across borders. These are illustrative scenarios. Customer quotations, adoption numbers, and conversion baselines are currently unverified.

## Switching questions

| Question | Grounded answer |
| --- | --- |
| Can we keep our Slack history? | Import the Slack JSON ZIP available to the team. Scope depends on the export. Supported messages retain author, timestamp, and thread context. Linked files retain original access rules. |
| Will our bots work? | Self-hosted Slack SDK bots can use a new base URL and token for supported methods. Check the integration guide before cutover. |
| Can we use it on phones? | The browser app is installable today. On iOS, add it to the Home Screen to use Web Push. Native iOS and Android apps are planned. |
| What does it take to operate? | Core chat uses one executable and SQLite. Attachments can use private local disk or S3-compatible storage. Live calls, screen sharing, and recordings use the separate Videocalls service. |

Teams that require a full Slack Marketplace, turnkey enterprise governance features, or native mobile clients may need a different fit today. Link to the migration and operations guides for the current coverage.

## Language and evidence

Write plainly about costs, history, and data placement. Prefer “choose where your data lives,” “no per-seat software fee,” and “bring the Slack history your export contains.” Keep “free” tied to the self-hosted software. Describe providers such as RustFS and MinIO as S3-compatible storage examples and distinguish the public community from an independently hosted workspace.

Use the MIT license, install guide, supported integration matrix, backup guide, and published benchmark methodology for proof. Identify screenshots from Studio North as a demo. Qualify any benchmark figure with its test context.

## Conversion and discovery

The primary public website action is [Join the community](https://app.supersimple.chat/login?join=d6311514e6). The signup flow joins the public Super Simple Chat workspace. The secondary path is the Linux and Docker install guide.

Lead with self-hosted team chat on the homepage. Give Slack migration, mobile use, hosting, and operations clear routes. Keep pricing, contact details, and product status consistent between the rendered site and plain-text crawler files.
