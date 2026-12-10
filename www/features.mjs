import { escape, joinCommunity, link, mobileRoadmap } from "./site.mjs";

export const featuresTitle = "Team chat features";
export const featuresSummary = "Explore Super Simple Chat channels, DMs, threads, search, shared files, calls, notifications, workspace controls, and Slack-compatible integrations.";

const sections = [
  {
    id: "conversations",
    label: "Conversations",
    title: "Give each conversation a place",
    description: "Open a channel for a project, make it private when the work calls for it, or send a one-to-one or group DM. Organize your sidebar around the conversations you return to.",
    detail: "Reply in a thread to keep the parent message in view. The Threads page brings together conversations you can access and lets you filter them by read status.",
    image: ["conversations", "Studio North’s design channel with a file attachment and an open thread beside it", 1240, 775],
    link: ["Explore conversations and threads", "/docs/workspaces/#write-and-share-in-conversations"],
  },
  {
    id: "search",
    label: "Search and files",
    title: "Find the file and the decision behind it",
    description: "Search message text, narrow it by channel, author, or date, and jump straight to the result in context. Pin a decision or bookmark a project link for the channel.",
    detail: "Search shared files by name, preview supported files, and jump back to the message they came from. Save a message for your own reference and find it again in Saved.",
    image: ["search-files", "The Studio North Files screen showing onboarding notes from the design channel", 1240, 775],
    link: ["Read the workspace guide", "/docs/workspaces/"],
  },
  {
    id: "calls",
    label: "Calls and screen sharing",
    title: "Show what you’re working on",
    description: "Start a voice or video call from a conversation. Share a screen, annotate it together, or record a meeting when the workspace allows it. Live calls use the separate Videocalls service.",
    detail: "Send a voice or video message in core chat so people can listen or watch on their own time.",
    image: ["calls", "A Studio North call with a shared design slide and the call controls", 1240, 775],
    link: ["Set up calls with Videocalls", "/docs/calls/"],
  },
  {
    id: "mobile",
    label: "Mobile and notifications",
    title: "Catch up when it suits you",
    description: "Open the browser app on your phone or install it to your Home Screen. Get Web Push for the messages you choose, or use a daily email digest to catch up.",
    detail: `Schedule a message for a teammate’s working hours. ${mobileRoadmap}`,
    image: ["mobile-demo", "Studio North’s design channel in the mobile web app in dark mode", 780, 1688],
    link: ["Install the app and configure notifications", "/docs/identity-notifications/#notifications"],
  },
  {
    id: "administration",
    label: "Workspace administration",
    title: "Make room for the right people",
    description: "Invite teammates and guests, or share a signup link for an open community. Use roles and user groups to manage access and enroll members in the right channels.",
    detail: "Choose a retention period, export conversations you can access, and review administrative changes in the audit log. Connect a brokered OIDC provider for single sign-on.",
    image: ["workspace-access", "Studio North’s design user group with its membership controls", 1240, 775],
    link: ["Configure workspace access and retention", "/docs/configure/#workspace-access-and-retention"],
  },
  {
    id: "integrations",
    label: "Migration and integrations",
    title: "Bring history and keep useful automations",
    description: "Import the Slack JSON ZIP your workspace can export. Supported messages preserve authors, timestamps, and threads. File links keep their original access rules.",
    detail: "Point compatible self-hosted Slack SDK bots at a new base URL and give them a Super Simple Chat token. Connect webhooks, slash commands, and supported Slack Web API methods.",
    link: ["Check supported bot methods", "/docs/bots/"],
    extraLink: ["See what moves from Slack", "/docs/slack/"],
  },
  {
    id: "hosting",
    label: "Self-hosting",
    title: "Operate the whole workspace",
    description: "Run core chat as one executable with SQLite on Linux or in Docker. Pick local disk or a private S3-compatible bucket for attachments.",
    detail: "Keep backups on infrastructure you choose. Set up point-in-time recovery with Litestream or move a workspace to a dedicated database and process with its own backups.",
    link: ["Read the Linux and Docker install guide", "/docs/install/"],
    extraLink: ["Plan backups and recovery", "/docs/backups/"],
  },
];

function featureImage(section, assets) {
  if (!section.image) return "";
  const [name, alt, width, height] = section.image;
  const wide = width > height;
  return `<figure class="feature-media${wide ? "" : " feature-media-phone"}">
    <img src="${assets[name]}" alt="${escape(alt)}" width="${width}" height="${height}" loading="lazy" decoding="async">
  </figure>`;
}

function featureRow(section, assets) {
  return `<section class="feature-row${section.image ? "" : " feature-row-text"}" id="${section.id}" data-reveal>
    <div class="feature-row-copy">
      <h2>${section.title}</h2>
      <p>${section.description}</p>
      <p>${section.detail}</p>
      <div class="feature-links">${link(...section.link, "text-link")}${section.extraLink ? link(...section.extraLink, "text-link") : ""}</div>
    </div>
    ${featureImage(section, assets)}
  </section>`;
}

export function features(assets) {
  const index = sections.map(({ id, label }) => link(label, `#${id}`, "feature-index-link", "")).join("");
  const html = `
  <section class="feature-hero"><div class="wrap">
    <h1>Team chat features for work and communities</h1>
    <p>Make decisions in channels, work through the details in threads, and share what’s on your screen. Run the workspace on infrastructure you choose.</p>
    <div class="actions">${joinCommunity()}${link("Read the install guide", "/docs/install/", "button outline", "")}</div>
  </div></section>
  <div class="wrap features-content">
    <nav class="feature-index" aria-label="Feature categories">${index}</nav>
    <p class="features-caption">Screenshots from the Studio North demo workspace</p>
    <div class="feature-rows">${sections.map(section => featureRow(section, assets)).join("")}</div>
  </div>
  <section class="wrap final-cta" data-reveal>
    <div><h2>Try the workspace yourself</h2><p>Open a channel, reply to a thread, and see how Super Simple Chat feels.</p></div>
    <div class="actions">${joinCommunity()}${link("Compare chat apps", "/compare/", "button outline", "")}</div>
  </section>`;
  const text = `## ${featuresTitle}

${featuresSummary}

${sections.map(section => `### ${section.label}

${section.description} ${section.detail}

- [${section.link[0]}](https://supersimple.chat${section.link[1]})
${section.extraLink ? `- [${section.extraLink[0]}](https://supersimple.chat${section.extraLink[1]})\n` : ""}`.trimEnd()).join("\n\n")}`;
  return { html, text };
}
