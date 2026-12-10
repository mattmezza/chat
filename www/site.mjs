export const origin = "https://supersimple.chat";
export const app = "https://app.supersimple.chat";
export const community = `${app}/login?join=d6311514e6`;
export const repo = "https://github.com/mattmezza/supersimple.chat";
export const version = process.env.SSC_SITE_VERSION ?? "v0.14.0";
if (!/^v[0-9]+\.[0-9]+\.[0-9]+$/.test(version)) throw new Error("SSC_SITE_VERSION must be a stable release tag");
export const install = "curl -fsSL https://supersimple.chat/install.sh | sudo sh";
export const mailbox = "info@supersimple.chat";
export const operator = "Merola Software &amp; Services";
export const studio = "https://matteo.merola.co/software";
export const description = "Free, open-source team chat for teams and communities. Self-host on Linux or Docker, import your Slack history, and choose where your messages and files live.";

export function escape(value) {
  return String(value).replace(/[&<>"']/g, (character) => ({
    "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;",
  })[character]);
}

const paths = {
  arrow: '<path d="M4 12h15m-6-6 6 6-6 6"/>',
  corner: '<path d="M6 18 18 6M8 6h10v10"/>',
  copy: '<rect x="8" y="8" width="12" height="12" rx="2"/><path d="M16 8V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v8a2 2 0 0 0 2 2h2"/>',
  server: '<rect x="3" y="4" width="18" height="7" rx="2"/><rect x="3" y="13" width="18" height="7" rx="2"/><path d="M7 7.5h.01M7 16.5h.01m5-9h5m-5 9h5"/>',
  chat: '<path d="M20 11.5a6.5 6.5 0 0 1-6.5 6.5H9l-5 3v-5.5A6.5 6.5 0 0 1 8.5 5h5a6.5 6.5 0 0 1 6.5 6.5ZM8 11.5h.01m4 0h.01m4 0h.01"/>',
  box: '<path d="m3 7 9-4 9 4v10l-9 4-9-4V7Zm0 0 9 4 9-4m-9 4v10m-4.5-16 9 4"/>',
  menu: '<path d="M4 7h16M4 12h16M4 17h16"/>',
  people: '<circle cx="9" cy="7" r="3"/><path d="M3 20v-2a4 4 0 0 1 4-4h4a4 4 0 0 1 4 4v2M16 4a3 3 0 0 1 0 6m5 10v-2a4 4 0 0 0-3-4"/>',
  history: '<path d="M3 12a9 9 0 1 1 2.6 6.4M3 5v7h7m2-5v5l3 2"/>',
  globe: '<circle cx="12" cy="12" r="9"/><ellipse cx="12" cy="12" rx="4" ry="9"/><path d="M3 12h18"/>',
};

export function icon(name) {
  return `<svg aria-hidden="true" width="19" height="19" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.65" stroke-linecap="round" stroke-linejoin="round">${paths[name]}</svg>`;
}

export function brand() {
  return '<a class="brand" href="/"><img src="/assets/brand-mark.png" alt="" width="29" height="29">Super Simple Chat</a>';
}

export function link(label, url, style = "", glyph = "arrow") {
  return `<a class="${style}" href="${escape(url)}">${label} ${glyph ? icon(glyph) : ""}</a>`;
}

export function email(subject, lines = []) {
  const body = ["Hi Super Simple Chat team,", "", ...lines, "", "Thanks!"].join("\r\n");
  return `mailto:${mailbox}?subject=${encodeURIComponent(subject)}&body=${encodeURIComponent(body)}`;
}

const hostingEmail = email("Super Simple Chat hosting inquiry", [
  "I'd like to discuss a managed Super Simple Chat workspace.",
  "", "Team size:", "Preferred region (Europe, US, or another location):",
  "Features we need (for example, calls or single sign-on):",
]);

const freeHostingEmail = email("Super Simple Chat free hosting inquiry", [
  "I'd like to hear when free hosted workspaces are available.",
  "", "Team size:", "How we plan to use it:",
]);

const migrationEmail = email("Super Simple Chat Slack migration inquiry", [
  "I'd like help moving our workspace from Slack.",
  "", "Team size:", "Export available (public channels or broader export):",
  "Bots or webhooks we rely on:", "Ideal cutover date:",
]);

export const dpaEmail = email("Super Simple Chat data processing agreement", [
  "I'd like to review the DPA for a managed workspace.",
  "", "Organisation and country:", "Preferred hosting region:",
  "Any requirements for subprocessors or data transfers:",
]);

function command(value) {
  return `<div class="command"><span aria-hidden="true">$</span><code>${escape(value)}</code><button type="button" data-copy aria-label="Copy command" hidden>${icon("copy")}<span>Copy</span></button></div>`;
}

export const freeHostingPlan = "Free hosted workspaces for your own team are planned. Today you can join the public community workspace or run your own instance.";
export const mobileRoadmap = "Native iOS and Android apps are on the roadmap.";

export const founding = [
  "We liked how Slack made it easy to give each project a channel and keep side discussions in threads. We wanted that same rhythm in a workspace we could run ourselves, with years of decisions within reach and a way to bring the bots that already did useful work.",
  "So we built Super Simple Chat in C around one executable and SQLite. A team can run it on a small VPS, choose where to keep its data, and keep familiar automations running through the Slack API methods we support.",
];

export const story = [
  ["Invite the whole team", "A higher seat price at renewal can change who gets an account. With self-hosting, you can invite the contractor for a launch or the volunteers for an event. The MIT-licensed software has no per-seat fee. You cover infrastructure.", "/pricing/", "See pricing", "people"],
  ["Find the decision six months later", "A new teammate needs the reasoning from a thread last spring. If your current plan limits history, check what its export includes before you move. Import your Slack JSON export, set your own retention, and search the history you keep.", "/docs/slack/", "See what moves from Slack", "history"],
  ["Choose where your data lives", "Your team works across borders and your provider changes which regions it offers for backups. Self-hosting lets you choose where to run chat, put attachments on disk or in a private S3-compatible bucket, and decide where backups go.", "/docs/backups/", "Plan backups and recovery", "globe"],
];

export const questions = [
  ["What is Super Simple Chat?", "Super Simple Chat is free, MIT-licensed team chat for work and communities. Core chat runs as one Linux executable with SQLite and includes channels, threads, DMs, full-text search, file sharing, scheduled messages, and browser notifications."],
  ["How much does Super Simple Chat cost?", 'The self-hosted software is free, with no per-seat software fee or plan limits on channels or history. You cover infrastructure. We quote managed hosting and migration by email. <a href="/pricing/">See pricing and hosting options</a>.'],
  ["Can I bring our Slack history and bots?", 'Import the Slack JSON ZIP your workspace can export. Supported messages retain authors, timestamps, and threads. File links keep their original access rules. Self-hosted Slack SDK bots can use a new base URL and token for supported methods. <a href="/docs/slack/">Check what carries over</a>.'],
  ["Where does Super Simple Chat store messages and files?", 'A self-hosted instance stores messages in SQLite and files on local disk or in a private S3-compatible bucket. You choose where to run the server and where to keep backups. <a href="/docs/configure/#attachment-storage">See attachment storage options</a>.'],
  ["Can people join my community with a link?", 'Yes. Set your workspace to allow anyone with a signup link and configure email delivery so new members can verify their address. <a href="/docs/identity-notifications/#invitations-and-workspace-signup">Set up invitations and signup links</a>.'],
  ["Does it work on iOS and Android?", `Yes. Use it in your browser or install it as a web app today. On iOS, add it to your Home Screen for Web Push. ${mobileRoadmap} <a href="/docs/identity-notifications/#notifications">Set up notifications</a>.`],
  ["Can we make voice and video calls?", 'Yes. Voice and video calls, screen sharing, and meeting recordings use a separate <a href="/docs/calls/">Videocalls service</a>. Voice and video messages work in the core app.'],
];

function europe() {
  return '<span class="made-in-europe"><img src="/assets/europe.png" alt="" width="21" height="14">Made in Europe</span>';
}

export function joinCommunity(style = "button accent") {
  return link("Join the community", community, style, "arrow");
}

export function home({ peakRam, setupRam, scope, benchmarkVersion }, assets) {
  return `
  <section class="home-hero"><div class="hero wrap">
    <div class="hero-copy">
      <h1>Self-hosted team chat.<br><em>Yours to keep.</em></h1>
      <p>Give your team or community a place to talk, share files, and find old decisions. Run it on a server you choose, with no per-seat software fees.</p>
      <div class="actions">${joinCommunity()} ${link("Self-host on Linux or Docker", "/docs/install/", "button outline", "")}</div>
      <p class="hero-note">Join our public workspace to try the app.</p>
    </div>
    <figure class="hero-art">
      <img class="app-preview" src="${assets.conversations}" alt="Studio North’s design channel shows a shared file and an open thread" width="1240" height="775" fetchpriority="high">
      <figcaption>Studio North demo workspace</figcaption>
    </figure>
  </div></section>

  <section class="feature-section wrap" id="features" aria-labelledby="why-built">
    <div class="founding" data-reveal>
      <h2 id="why-built">Why we built<br>Super Simple Chat</h2>
      <div>${founding.map(paragraph => `<p>${paragraph}</p>`).join("")}
      ${link("Compare team chat platforms", "/compare/", "text-link")}</div>
    </div>
    <div class="section-intro">
      <h3>What you control when you self-host</h3>
    </div>
    <div class="feature-grid">
      ${story.map(([title, summary, href, label, glyph]) => `<article class="feature-card" data-reveal><span class="glyph">${icon(glyph)}</span><h4>${title}</h4><p>${summary}</p>${link(label, href, "text-link")}</article>`).join("")}
    </div>
  </section>

  <section class="install-band" id="self-hosting"><div class="wrap">
    <div class="band-grid" data-reveal>
      <div><h2>Team chat on a small VPS</h2>
        <p>Core chat ships as one Linux executable with the web app and SQLite built in. The installer verifies the release checksum and sets up the systemd service. Docker images are available for x86-64 and ARM64.</p>
        <p>${link("Back up and restore a workspace", "/docs/backups/", "text-link")}</p></div>
      <div class="terminal-card">
        <div class="terminal-head"><span aria-hidden="true"><i></i><i></i><i></i></span> Install on Linux</div>
        ${command(install)}
        <div class="terminal-foot">${link("Linux and Docker guide", "/docs/install/", "text-link")}</div>
      </div>
    </div>
    <div class="footprint" data-reveal>
      <dl>
        <div><dt>Peak resident memory</dt><dd>${peakRam} <small>MiB</small></dd></div>
        <div><dt>Resident memory after owner setup</dt><dd>${setupRam} <small>MiB</small></dd></div>
      </dl>
      <div class="footprint-copy"><h3>Published core-chat benchmark</h3><p>Measured on ${benchmarkVersion}. ${scope}</p>
      ${link("See the benchmark and methodology", "/benchmarks/#methodology", "text-link")}</div>
    </div>
  </div></section>

  <section class="wrap everyday" aria-labelledby="everyday-title" data-reveal>
    <figure class="mobile-art">
      <img src="${assets["mobile-demo"]}" alt="Super Simple Chat in dark mode on a phone, with channel messages and the composer" width="780" height="1688" loading="lazy" decoding="async">
    </figure>
    <div class="everyday-copy">
      <h2 id="everyday-title">Pick up the thread on any screen</h2>
      <p>Give each project a channel, keep replies in threads, and send a DM when you need one person. Search across messages and files to find what you missed.</p>
      <p>Use Super Simple Chat in your browser or install the web app on your phone today. ${mobileRoadmap}</p>
      ${link("Explore team chat features", "/features/", "button outline")}
    </div>
  </section>

  <section class="faq wrap" data-reveal>
    <h2>Common questions</h2>
    <div class="questions">${questions.map(([question, answer]) => `<details><summary>${question}</summary><p>${answer}</p></details>`).join("")}</div>
  </section>

  <section class="wrap final-cta" data-reveal><div><h2>Come say hello</h2><p>Meet the people building Super Simple Chat and try the app in our public workspace.</p></div><div class="actions">${joinCommunity()}${link("Read the install guide", "/docs/install/", "button outline", "")}</div></section>`;
}

export function pricing() {
  return `<section class="wrap page-intro marketing-intro">
    <h1>Free to self-host</h1>
    <p>Run Super Simple Chat on your own Linux or Docker host, or ask us to run a workspace for you.</p>
  </section>
  <section class="wrap pricing-grid" aria-label="Ways to run Super Simple Chat">
    <article class="price-card primary"><span class="glyph">${icon("server")}</span><h2>Self-hosted</h2><p class="price">Free</p><p>You cover infrastructure and manage updates and backups.</p><ul><li>MIT-licensed, with no per-seat software fee</li><li>Set your own channel access and history retention</li><li>SQLite with local disk or S3-compatible attachment storage</li></ul>${link("Install Super Simple Chat", "/docs/install/", "button accent")}</article>
    <article class="price-card"><span class="glyph">${icon("chat")}</span><h2>Managed hosting</h2><p class="price">By quote</p><p>Tell us how your team works and where you need to host it.</p><ul><li>Europe, the US, or another agreed region</li><li>Discuss your domain, identity provider, and backups</li><li>Review <a href="/legal/dpa/">data processing terms</a> before setup</li></ul>${link("Ask about managed hosting", hostingEmail, "button outline")}</article>
  </section>
  <section class="wrap migration-note" id="free-hosted"><div><h2>Free hosted workspaces</h2><p>${freeHostingPlan}</p></div>${link("Ask about availability", freeHostingEmail, "button outline")}</section>
  <section class="wrap migration-note"><div><h2>Moving from Slack?</h2><p>The <a href="/docs/slack/">migration guide</a> explains what your JSON export can bring over. Ask us for help with your export, import, and supported integrations.</p></div>${link("Request migration help", migrationEmail, "button outline")}</section>`;
}

export function about() {
  return `<section class="wrap page-intro marketing-intro">
    <p class="eyebrow">${europe()}</p><h1>Why we built Super Simple Chat</h1>
    <p>We wanted teams and communities to be able to run their own chat and take its history with them. We build Super Simple Chat at ${operator} in Zürich, Switzerland.</p>
  </section>
  <section class="wrap about-grid">
    <div><h2>Chat is part of the work</h2><p>Someone asks why you dropped a feature. The answer is in a thread from last spring, with a link to the design and a note from the contractor who worked on it. That thread is part of what the team learned, and the people who join next should be able to find it.</p><p>We built an app you can install on your own server, with searchable history, export tools, and a Slack importer. SQLite keeps the core setup small. The source is available under the MIT license.</p>${link("Explore the source code", repo, "text-link", "corner")}</div>
    <div class="hosting-preview"><h2>Meet us in the community</h2><p>Try the app, ask a question about self-hosting, or tell us what your team needs.</p><div class="actions">${joinCommunity()}${link("Contact us", email("Super Simple Chat inquiry", ["I'd like to ask about Super Simple Chat."]), "text-link")}</div></div>
  </section>`;
}

export function notFound() {
  return `<section class="wrap page-intro not-found"><p class="eyebrow">404</p><h1>Page not found.</h1><p>Find your way back to Super Simple Chat or go straight to the docs.</p><div class="actions">${link("Go home", "/", "button accent")}${link("Read the docs", "/docs/", "button outline")}</div></section>`;
}

export function shell({ title, summary, url, html, assets, type = "website", noindex = false, preview = "social", alternate = "", language = "en", schema = null }) {
  const section = url.split("/")[1];
  const menu = [
    ["Features", "/features/", "features"],
    ["Compare", "/compare/", "compare"],
    ["Benchmarks", "/benchmarks/", "benchmarks"],
    ["Docs", "/docs/", "docs"],
    ["Pricing", "/pricing/", "pricing"],
  ];
  const nav = menu.map(([label, href, active]) => `<a href="${href}"${active === section ? ` aria-current="${href === url ? "page" : "true"}"` : ""}>${label}</a>`).join("");
  const login = link("Sign in", app, "nav-login", "");
  const signup = joinCommunity("button accent small");
  const canonical = origin + url;
  const image = origin + assets[preview];
  const imageAlt = preview === "benchmark-social" ? "Super Simple Chat benchmark results" : "Super Simple Chat team messaging on desktop and mobile";
  const fullTitle = title.includes("Super Simple Chat") ? title : `${title} | Super Simple Chat`;
  return `<!doctype html>
<html lang="${language}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>${escape(fullTitle)}</title>
<meta name="description" content="${escape(summary)}">
<meta name="theme-color" content="#f8faff">
${noindex ? '<meta name="robots" content="noindex">' : `<link rel="canonical" href="${canonical}">`}
${alternate}
<link rel="describedby" href="${origin}/llms.txt" type="text/plain">
<link rel="icon" href="/assets/brand-mark.png" type="image/png">
<link rel="preload" href="/assets/geist.woff2" as="font" type="font/woff2" crossorigin>
<link rel="stylesheet" href="${assets.css}">
<meta property="og:type" content="${type}">
<meta property="og:site_name" content="Super Simple Chat">
<meta property="og:title" content="${escape(fullTitle)}">
<meta property="og:description" content="${escape(summary)}">
<meta property="og:url" content="${canonical}">
<meta property="og:locale" content="${language === "de" ? "de_CH" : "en_US"}">
<meta property="og:image" content="${image}">
<meta property="og:image:type" content="image/jpeg">
<meta property="og:image:width" content="1200">
<meta property="og:image:height" content="630">
<meta property="og:image:alt" content="${imageAlt}">
<meta name="twitter:card" content="summary_large_image">
<meta name="twitter:title" content="${escape(fullTitle)}">
<meta name="twitter:description" content="${escape(summary)}">
<meta name="twitter:image" content="${image}">
<meta name="twitter:image:alt" content="${imageAlt}">
${schema ? `<script type="application/ld+json">${JSON.stringify(schema).replaceAll("<", "\\u003c")}</script>` : ""}
<script src="${assets.js}" defer></script>
</head>
<body>
<a class="skip-link" href="#main">Skip to content</a>
<header class="site-header"><div class="wrap header-inner">
${brand()}
<nav class="desktop-nav" aria-label="Main">${nav}</nav>
<div class="header-actions">${login}${signup}</div>
<div class="mobile-actions">
<a class="button accent small" href="${community}" aria-label="Join the community">Join</a>
<details class="mobile-menu"><summary aria-label="Open navigation">${icon("menu")}</summary><nav aria-label="Main">${nav}${login}${signup}</nav></details>
</div>
</div></header>
<main id="main" tabindex="-1">${html}</main>
<footer class="site-footer"><div class="wrap">
<div class="footer-grid">
<div>${brand()}<p>${europe()}</p></div>
<nav aria-label="Product"><strong>Product</strong><a href="${community}">Join the community</a><a href="${app}">Sign in</a><a href="/features/">Features</a><a href="/compare/">Compare</a><a href="/docs/install/">Install</a><a href="/docs/">Documentation</a><a href="/pricing/">Pricing</a><a href="/benchmarks/">Benchmarks</a><a href="${repo}">Source code</a></nav>
<nav aria-label="Company"><strong>Company</strong><a href="/about/">About</a><a href="/legal/privacy/">Privacy</a><a href="/legal/datenschutz/" lang="de">Datenschutz</a><a href="/legal/terms/">Terms</a><a href="/legal/dpa/">Data processing agreement</a></nav>
<div class="footer-contact"><strong>Contact</strong><a href="mailto:${mailbox}">${mailbox}</a><a href="${studio}">${operator}</a></div>
</div>
<div class="footer-base"><span>Super Simple Chat is available under the <a href="${repo}/blob/main/LICENSE">MIT license</a>.</span>
${html.includes("Slack") ? "<span>Slack is a trademark of Salesforce, Inc.</span>" : ""}</div>
</div></footer></body></html>`;
}
