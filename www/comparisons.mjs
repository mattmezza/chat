import { community, escape, icon, link, origin } from "./site.mjs";

const guides = [
  {
    slug: "slack",
    name: "Slack",
    summary: "Compare Slack and Super Simple Chat on searchable history, seat pricing, exports, and bot compatibility. See what to check with one channel and one bot.",
    question: "What happens to your team’s history as it grows?",
    intro: "Slack runs the service and connects teams across organizations. Super Simple Chat gives a workspace owner control over the server, message retention, and backups. Both let people follow a channel and take a reply into a thread.",
    rows: [
      ["Hosting", "Your Linux server, with an optional Docker image. You choose the backup location.", "Slack operates the service and handles upgrades."],
      ["Message history", "The workspace owner sets retention. Search what the workspace keeps.", "The Free plan offers 90 days of searchable history. Paid plans offer unlimited history, subject to retention settings."],
      ["Integrations", "Bring self-hosted bots that use supported Slack Web API methods, webhooks, or slash commands.", "The Slack Marketplace, Workflow Builder, and Slack Connect support workflows across tools and organizations."],
      ["Cost", "The self-hosted software has no seat charge. Budget for hosting, file storage, backups, and operator time.", "Free and paid plans. Paid subscriptions are priced per user and depend on plan and billing period."],
    ],
    sections: [
      ["A decision from last quarter", "Imagine a new teammate looking up why a release was delayed. Slack Free gives them a 90-day window and deletes content older than a year. With Super Simple Chat, you can keep the decision for as long as your retention policy and storage allow. You also take responsibility for restoring it if a disk fails.", [["Slack history by plan", "https://slack.com/help/articles/115003205446-Slack-plans-and-features-"], ["Backup and restore", "/docs/backups/"]]],
      ["What to price for a growing team", "For a 20-person workspace, multiply Slack’s local monthly seat price by 20, then apply the billing term and any discounts. For Super Simple Chat, price the server, storage, backups, and the time someone will spend operating them. Accounts for occasional volunteers carry the same zero self-hosted license fee as full-time teammates.", [["Slack pricing", "https://slack.com/pricing"], ["Super Simple Chat pricing", "/pricing/"]]],
    ],
    pilotTitle: "Bring one channel and one bot",
    pilot: "Export a representative channel as Slack JSON. Import the ZIP in a test workspace and check authors, threads, and access to linked files. Export scope depends on your Slack plan and approvals. Exercise the exact API methods your bot calls. If your partners rely on Slack Connect or your team relies on Marketplace installation, include those workflows in the decision.",
    pilotSources: [["Slack export permissions", "https://slack.com/help/articles/201658943-Export-your-workspace-data"], ["Slack import guide", "/docs/slack/"], ["Supported bot APIs", "/docs/bots/"]],
  },
  {
    slug: "mattermost",
    name: "Mattermost",
    summary: "Compare Mattermost playbooks and PostgreSQL hosting with Super Simple Chat’s channels and SQLite deployment. Try an incident handoff in both.",
    question: "Does your incident process need a built-in playbook?",
    intro: "Both products offer self-hosted channels, threads, and calls. Mattermost adds structured playbooks for repeatable operations. Super Simple Chat focuses on the conversations themselves and keeps its core server and database small enough to operate together.",
    rows: [
      ["Deployment", "One Linux executable with embedded SQLite. Add the Videocalls service for live media.", "The Mattermost server connects to PostgreSQL. The database can run on the same machine or on a separate service."],
      ["During an incident", "Pin the incident link, discuss updates in a thread, and post alerts with a webhook.", "Playbook runs can track checklists, owners, timelines, and status updates on supported plans."],
      ["Client rollout", "A browser app that teammates can install on desktop or mobile. Native phone apps are planned.", "Desktop, browser, Android, and iOS clients."],
      ["Budget", "MIT-licensed core with no per-seat fee for self-hosting. Managed hosting is quoted separately.", "Compare edition entitlements. Mattermost lists Professional, Enterprise, and Enterprise Advanced with sales-led pricing."],
    ],
    sections: [
      ["Turn a runbook into a practice drill", "If the on-call lead needs to see who owns each task, when a step finished, and which update went to stakeholders, run a Mattermost playbook during a drill. If the checklist already lives in your incident tool, try posting its alerts into a Super Simple Chat channel and keeping the discussion in one thread.", [["Mattermost playbooks", "https://docs.mattermost.com/end-user-guide/workflow-automation/interact-with-playbooks"], ["Bot and webhook guide", "/docs/bots/"]]],
      ["Hand the server to the next operator", "With Mattermost, include the application and PostgreSQL when planning upgrades and restores. In Super Simple Chat, the core backup consists of SQLite and the attachment store. Make a timed restore part of your evaluation, especially if production duty rotates between people.", [["Mattermost database setup", "https://docs.mattermost.com/deployment-guide/server/prepare-database"], ["Mattermost packages", "https://mattermost.com/pricing/"], ["Backup and restore", "/docs/backups/"]]],
    ],
    pilotTitle: "Test a handoff",
    pilot: "Choose a recurring incident, invite the next on-call engineer, and replay its handoff in a test workspace. Check whether channel history and your existing incident tool cover the job or whether you need a playbook inside chat. Plan a separate history migration if your archive is in Mattermost format. The built-in Super Simple Chat importer accepts Slack JSON ZIPs.",
    pilotSources: [["Super Simple Chat import formats", "/docs/slack/"]],
  },
  {
    slug: "rocket-chat",
    name: "Rocket.Chat",
    summary: "Compare Rocket.Chat and Super Simple Chat for a customer support desk or a member community, including agent routing, signup, and self-hosted storage.",
    question: "Is chat for teammates, customers, or both?",
    intro: "Rocket.Chat can route incoming customer conversations to agents as well as host internal discussions. Super Simple Chat gives a team or community its own workspace, including ways to invite members, organize channels, and keep files private.",
    rows: [
      ["Who joins", "Members join through an invitation or a workspace signup link with email confirmation.", "Teammates join a workspace. Omnichannel can also receive conversations from a visitor in a website widget."],
      ["Daily workflow", "Discuss work in channels and DMs, follow unread threads, or bring an incident alert in through a bot.", "Route incoming conversations to agents, track responsibility, and manage business hours with Omnichannel."],
      ["Server", "SQLite with private local disk or S3-compatible attachments. Linux binary and Docker releases.", "Self-managed deployments support Docker Compose or Kubernetes and use MongoDB with a replica set."],
      ["Cost", "No self-hosted seat charge. The operator covers infrastructure and upgrades.", "Cloud and self-managed options. The documented self-managed Starter plan supports up to 50 users. Paid plans cover additional deployment needs."],
    ],
    sections: [
      ["Follow a visitor’s first message", "If a visitor should start a conversation without joining your workspace, have an agent pick it up, and hand it to another shift, test Rocket.Chat’s live chat widget and routing. If volunteers and staff should return to a shared conversation over weeks, try giving them a signup link and a channel in Super Simple Chat.", [["Rocket.Chat Omnichannel", "https://docs.rocket.chat/omnichannel-admins-guide"], ["Workspace signup", "/docs/workspaces/"]]],
      ["Decide who will run the database", "A team already operating MongoDB may be comfortable maintaining a replica set for Rocket.Chat. A team with a single VPS can run the Super Simple Chat core with SQLite, then add separate storage or calling when it needs them. Test a restore with a real attachment before estimating the ongoing work.", [["Rocket.Chat replica sets", "https://docs.rocket.chat/docs/configure-a-replica-set-for-mongodb"], ["Rocket.Chat deployment models", "https://docs.rocket.chat/v1/docs/choose-your-deployment-model"], ["Super Simple Chat installation", "/docs/install/"]]],
    ],
    pilotTitle: "Trace one request end to end",
    pilot: "Replay an internal handoff and a customer support request. Record who needs an account, who can see each message, and where a file ends up. Keep Rocket.Chat’s archive available during a pilot. Super Simple Chat’s built-in historical import format is Slack JSON.",
    pilotSources: [["Import coverage", "/docs/slack/"]],
  },
  {
    slug: "chatto",
    name: "Chatto",
    summary: "Compare Chatto and Super Simple Chat for a self-hosted community. Explore bot permissions, workspace boundaries, licenses, and ongoing operations.",
    question: "What should a community server do for your bots?",
    intro: "Chatto and Super Simple Chat both offer self-hosted rooms or channels, threaded replies, calls, and a web app. The practical differences show up when you add an existing bot, choose how to organize communities, and hand the server to its operator.",
    rows: [
      ["Community model", "One installation can host multiple workspaces, each with its own members, channels, and signup links.", "Each community has an independent Chatto server. Clients connect to communities separately."],
      ["Bots", "Use supported Slack Web API methods for existing bots, signed events, webhooks, and slash commands.", "Bot owners grant permissions and can limit access to individual threads. Chatto documents a public API and MCP integration."],
      ["Licensing", "Super Simple Chat’s core is MIT-licensed.", "Chatto’s repository uses AGPL-3.0-or-later by default, with separate licenses for some components."],
      ["Operating cost", "Free self-hosted software. Budget for the host, storage, backups, and optional Videocalls service.", "Free self-hosting on your hardware. Chatto also describes a separately hosted cloud offering on its site."],
    ],
    sections: [
      ["Give a bot just enough room", "For a community writing a new assistant, Chatto’s documented bot ownership and thread permissions give members a way to inspect what it can access. For a team bringing an existing Slack SDK bot, test it against Super Simple Chat with a new token and base URL. Verify the methods it actually uses before committing to a port.", [["Chatto’s bot model", "https://chatto.run/en"], ["Supported Slack methods", "/docs/bots/"]]],
      ["Choose the boundary between groups", "A school might want separate spaces for staff and volunteers on one installation. Super Simple Chat can host multiple workspaces and can place a workspace in a dedicated database. Chatto gives each community its own server. Try joining two groups and restoring one group’s data to see which operating model suits you.", [["Chatto’s server model", "https://chatto.run/en"], ["Chatto source and licensing", "https://github.com/chattocorp/chatto"], ["Workspace placement", "/docs/workspaces/"]]],
    ],
    pilotTitle: "Invite a moderator and a bot owner",
    pilot: "Ask the moderator to open a group and revoke a signup link. Ask the bot owner to send an alert and reply to a thread. If you already run Chatto, preserve a restorable backup during the pilot. Super Simple Chat documents a Slack JSON importer for historical data.",
    pilotSources: [["Import guide", "/docs/slack/"]],
  },
  {
    slug: "zulip",
    name: "Zulip",
    summary: "Compare Zulip’s topic-based conversations with Super Simple Chat’s channels and threads. Test a week of asynchronous work and compare hosting options.",
    question: "Should each discussion start with a topic?",
    intro: "Zulip organizes channel conversations by topic. Super Simple Chat starts with a channel timeline and lets a message grow into a thread. For a distributed team, that choice changes how someone catches up after a day away.",
    rows: [
      ["Conversation structure", "Post in a channel or DM. Open a thread on any message when the conversation needs its own space.", "Use named topics inside channels to organize parallel discussions and return to them later."],
      ["Catching up", "Filter the Threads page to unread replies, browse the latest channel messages, or search for a decision.", "Browse, follow, or mute individual topics. People can read one conversation through across time zones."],
      ["Hosting", "Self-host one Linux chat executable with SQLite or run its Docker image. Managed hosting is available by quote.", "Zulip offers cloud hosting and self-hosted distributions, including Linux and Docker."],
      ["Price and phones", "No self-hosted per-seat fee. The mobile client is the installable PWA. Native iOS and Android apps are planned.", "Free and paid cloud and self-hosted plans. For self-hosting, mobile push entitlements vary by organization type and plan."],
    ],
    sections: [
      ["Replay a busy afternoon", "Take a channel where a release, a hiring question, and a bug report happen at the same time. In Zulip, give each subject its own topic and ask a teammate arriving later to follow one. In Super Simple Chat, reply to each opening message in a thread and ask that teammate to use the unread filter. Their ability to reconstruct one decision is a useful test of fit.", [["How Zulip topics work", "https://zulip.com/help/introduction-to-topics"], ["Super Simple Chat features", "/features/"]]],
      ["Try the devices your team already uses", "Zulip offers dedicated desktop and phone apps. Super Simple Chat works in the browser and can be installed from it. When evaluating self-hosting, test notifications on a real phone, check any plan requirements, and rehearse an upgrade on your chosen server.", [["Zulip apps", "https://zulip.com/apps/"], ["Zulip plans", "https://zulip.com/plans/"], ["Super Simple Chat notifications", "/docs/identity-notifications/"]]],
    ],
    pilotTitle: "Try a week of asynchronous work",
    pilot: "Invite people in two time zones. Carry one active project into a test workspace and compare how often teammates need to ask for context. If you already have a Zulip archive, keep it accessible. Super Simple Chat’s documented import format is a Slack JSON ZIP.",
    pilotSources: [["Import coverage", "/docs/slack/"]],
  },
];

const comparedOn = "10 December 2026";
const urlFor = guide => `/compare/${guide.slug}/`;
const sourceLinks = links => links.map(([label, url]) => link(escape(label), url, "", "")).join(" · ");
const textLinks = links => links.map(([label, url]) => `[${label}](${new URL(url, origin).href})`).join(" · ");

function guidePage(guide) {
  const title = `Super Simple Chat vs ${guide.name}`;
  const heads = ["Decision", "Super Simple Chat", guide.name];
  const html = `<article class="wrap comparison-page">
    <header class="comparison-header"><a class="comparison-back" href="/compare/">← All comparisons</a>
      <h1>${escape(title)}</h1><p>${escape(guide.intro)}</p></header>
    <section class="comparison-matrix"><h2>At a glance</h2>
      <div class="comparison-scroll" role="region" aria-label="${escape(title)} comparison table" tabindex="0">
        <table><thead><tr>${heads.map(h => `<th scope="col">${escape(h)}</th>`).join("")}</tr></thead>
        <tbody>${guide.rows.map(([dimension, first, second]) => `<tr><th scope="row">${escape(dimension)}</th><td>${escape(first)}</td><td>${escape(second)}</td></tr>`).join("")}</tbody></table>
      </div></section>
    <div class="comparison-notes">${guide.sections.map(([heading, body, sources]) => `<section><h2>${escape(heading)}</h2><p>${escape(body)}</p><p class="comparison-sources">${sourceLinks(sources)}</p></section>`).join("")}</div>
    <section class="comparison-pilot"><div><h2>${escape(guide.pilotTitle)}</h2><p>${escape(guide.pilot)}</p><p class="comparison-sources">${sourceLinks(guide.pilotSources)}</p></div>
      <div class="actions">${link("Join the community", community, "button accent")}${link("Explore the features", "/features/", "button outline", "")}</div></section>
    <p class="comparison-date">Compared on <time datetime="2026-12-10">${comparedOn}</time>.</p></article>`;
  const text = [`## ${title}`, guide.intro, ...guide.rows.map(([topic, ssc, other]) => `**${topic}**\n\nSuper Simple Chat — ${ssc}\n\n${guide.name} — ${other}`),
    ...guide.sections.map(([heading, body, refs]) => `### ${heading}\n\n${body}\n\n${textLinks(refs)}`),
    `### ${guide.pilotTitle}\n\n${guide.pilot}\n\n${textLinks(guide.pilotSources)}`, `Compared on ${comparedOn}.`].join("\n\n");
  return { url: urlFor(guide), title, summary: guide.summary, html, text };
}

export function comparisonPages() {
  const title = "Compare team chat platforms";
  const summary = "Compare Super Simple Chat with Slack, Mattermost, Rocket.Chat, Chatto, and Zulip. See how each handles everyday conversations, hosting, and migration.";
  const html = `<div class="wrap comparison-page"><header class="comparison-header"><h1>Compare team chat platforms</h1>
    <p>Choose a question your team needs to answer. Each guide compares the day-to-day experience, the work of running the service, and a way to try it with your own team.</p></header>
    <nav class="comparison-index" aria-label="Platform comparisons">${guides.map(guide => `<a href="${urlFor(guide)}"><h2>${escape(guide.name)}</h2><p>${escape(guide.question)}</p>${icon("arrow")}</a>`).join("")}</nav>
    <div class="actions comparison-index-cta">${link("Join the community", community, "button accent")}${link("Explore the features", "/features/", "button outline", "")}</div></div>`;
  const text = `## ${title}\n\n${summary}\n\n${guides.map(guide => `- [${guide.name}](${origin}${urlFor(guide)}) — ${guide.question}`).join("\n")}`;
  return [{ url: "/compare/", title, summary, html, text }, ...guides.map(guidePage)];
}
