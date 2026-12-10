export const origin = "https://supersimple.chat";
export const app = "https://app.supersimple.chat";
const community = `${app}/login?join=d6311514e6`;
export const repo = "https://github.com/mattmezza/supersimple.chat";
export const version = process.env.SSC_SITE_VERSION ?? "v0.12.0";
if (!/^v[0-9]+\.[0-9]+\.[0-9]+$/.test(version)) throw new Error("SSC_SITE_VERSION must be a stable release tag");
export const install = "curl -fsSL https://supersimple.chat/install.sh | sudo sh";
export const mailbox = "info@supersimple.chat";
export const operator = "Merola Software &amp; Services";
export const studio = "https://matteo.merola.co/software";
export const description = "Free, open-source team chat for the server you choose. Install on Linux or Docker, bring over Slack history, and keep your data.";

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
  check: '<path d="m4 12 5 5L20 6"/>',
  lock: '<rect x="5" y="10" width="14" height="11" rx="2"/><path d="M8 10V7a4 4 0 0 1 8 0v3m-4 4v3"/>',
  cloud: '<path d="M7 18a4 4 0 0 1-.6-8A6 6 0 0 1 18 9a4.5 4.5 0 0 1-.5 9H7Z"/>',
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

function command(value, className = "") {
  return `<div class="command ${className}"><span aria-hidden="true">$</span><code>${escape(value)}</code><button type="button" data-copy aria-label="Copy command" hidden>${icon("copy")}<span>Copy</span></button></div>`;
}

export const freeHostingPlan = "We’re planning free hosted workspaces on Contabo servers, with uploads stored in Contabo’s S3-compatible Object Storage.";
export const mobileRoadmap = "Native iOS and Android apps are on the roadmap.";
export const story = [
  ["Keep the way your team works.", "Channels, DMs, and threads will feel familiar from the first day. Bring your Slack export and repoint bots that use supported Slack API methods.", "/docs/slack/", "See what moves from Slack", "box"],
  ["Give the server less to do.", "Core chat ships in one executable with SQLite. Start it on Linux or Docker, and back up your messages alongside your files.", "/benchmarks/", "See the benchmarks", "server"],
  ["Keep control of the conversation.", "Choose where to run it, how long to retain messages, and when to upgrade. The software is free under the MIT license, with no plan cap on history.", "/docs/backups/", "Read the backup guide", "lock"],
];

export const questions = [
  ["What is Super Simple Chat?", "Super Simple Chat is a free, MIT-licensed team chat app for work and communities. The core app runs as one Linux executable with SQLite. It includes channels, threads, DMs, full-text search, file sharing, scheduled messages, and browser notifications."],
  ["How much does Super Simple Chat cost?", 'Self-hosting is free, with no per-seat software fee or plan limits on channels or history. You cover your infrastructure. Managed hosting and migration are quoted by email. <a href="/pricing/">See hosting options</a>.'],
  ["Can I bring our Slack history and bots?", 'Import the Slack JSON ZIP your workspace can export. Supported messages, authors, timestamps, and threads come across, and file links keep their original access rules. Self-hosted Slack SDK bots can use a new base URL and token for supported methods. <a href="/docs/slack/">Check what carries over</a>.'],
  ["Do calls run in the same executable?", 'Voice and video calls, screen sharing, and meeting recordings use a separate <a href="/docs/calls/">Videocalls service</a>. Voice and video messages work in the core app.'],
  ["Does it work on phones?", `Yes. Use it in your browser or install it as a web app today. On iOS, add it to your Home Screen for Web Push. ${mobileRoadmap} <a href="/docs/identity-notifications/#notifications">Set up notifications</a>.`],
  ["Where can I host it?", 'Self-host it wherever you can run Linux or Docker. For managed hosting, we can discuss Europe, the US, or another region. <a href="/pricing/#free-hosted">See plans for free hosted workspaces</a>.'],
];

function europe() {
  return '<span class="made-in-europe"><img src="/assets/europe.png" alt="" width="21" height="14">Made in Europe</span>';
}

export function home({ peakRam }) {
  return `
  <section class="hero wrap">
    <div class="hero-copy">
      <p class="eyebrow">Open-source team messaging</p>
      <h1>Team chat you can <em>keep.</em></h1>
      <p>Channels, threads, and DMs in one small program. Bring your Slack history and put it on a server you choose.</p>
      <div class="actions">${link("Install for free", "/docs/install/", "button accent")} ${link("Try the demo", community, "button outline", "corner")} ${link("See hosting options", "/pricing/", "button outline", "")}</div>
      <div class="hero-note">${europe()}<span class="note-divider" aria-hidden="true"></span><span>MIT licensed</span></div>
    </div>
    <figure class="hero-art">
      <img class="hero-bg" src="/media/blue-studio.webp" alt="" width="1344" height="896" fetchpriority="high">
      <a class="app-preview" href="/media/desktop.webp" aria-label="Open the full Super Simple Chat screenshot">
        <img src="/media/desktop.webp" alt="Super Simple Chat showing channels, a design discussion, and conversation details" width="1440" height="900" fetchpriority="high">
      </a>
      <img class="phone-preview" src="/media/mobile.webp" alt="Super Simple Chat running on a phone" width="780" height="1688">
      <figcaption>Studio North demo workspace</figcaption>
    </figure>
  </section>

  <div class="metrics wrap" aria-label="Super Simple Chat by the numbers">
    <div><strong>1</strong><span>Linux executable<br>for core chat</span></div>
    <div><strong>${peakRam} <small>MiB</small></strong><span>Peak RAM in the<br><a href="/benchmarks/">chat benchmark</a></span></div>
    <div><strong>0</strong><span>Per-seat fees<br>when self-hosted</span></div>
  </div>

  <section class="feature-section wrap" id="features">
    <div class="section-intro">
      <div><p class="eyebrow">Why Super Simple Chat</p><h2>Your conversations should be yours.</h2></div>
      <p>Team chat is where decisions are made and work gets handed over. Keeping that history should be as simple as running the chat itself.</p>
    </div>
    <div class="feature-grid">
      ${story.map(([title, summary, href, label, glyph]) => `<article class="feature-card"><span class="glyph">${icon(glyph)}</span><h3>${title}</h3><p>${summary}</p>${link(label, href, "text-link")}</article>`).join("")}
    </div>
  </section>

  <section class="install-band">
    <div class="wrap band-grid">
      <div><h2>One command to get started.</h2><p>The installer checks the release checksum and sets up the service on Linux. There’s also a container for x86-64 and ARM64.</p></div>
      <div class="terminal-card">
        <div class="terminal-head"><span aria-hidden="true"><i></i><i></i><i></i></span> Install on Linux</div>
        ${command(install)}
        <div class="terminal-foot">${link("Linux and Docker guide", "/docs/install/", "text-link")}</div>
      </div>
    </div>
  </section>

  <section class="region wrap">
    <div><p class="eyebrow">${europe()}</p><h2>Run it where you need it.</h2><p>Keep chat on your infrastructure, or have us run it for you. For managed hosting, we can discuss Europe, the US, or another region that works for your team.</p>${link("Explore hosting", "/pricing/", "button outline")}</div>
    <div class="hosting-preview"><span class="glyph">${icon("cloud")}</span><p class="eyebrow">On the roadmap</p><h3>Free hosted workspaces</h3><p>${freeHostingPlan}</p>${link("Ask about availability", freeHostingEmail, "text-link")}</div>
  </section>

  <section class="faq wrap">
    <h2>Common questions</h2>
    <div class="questions">${questions.map(([question, answer]) => `<details><summary>${question}</summary><p>${answer}</p></details>`).join("")}</div>
  </section>

  <section class="wrap final-cta"><div><h2>Ready to bring your team over?</h2><p>Start with a free install or ask us about hosting and migration.</p></div><div class="actions">${link("Install for free", "/docs/install/", "button accent")}${link("Talk about hosting", hostingEmail, "button outline", "")}</div></section>`;
}

export function pricing() {
  return `<section class="wrap page-intro">
    <h1>Free to run yourself.</h1>
    <p>Install Super Simple Chat on your own server, or ask us about running it for you.</p>
  </section>
  <section class="wrap pricing-grid" aria-label="Ways to run Super Simple Chat">
    <article class="price-card primary"><span class="glyph">${icon("server")}</span><h2>Self-hosted</h2><p class="price">Free</p><p>Run the MIT-licensed app on a Linux server or Docker host you control.</p><ul><li>No per-seat software fee</li><li>No plan limits on channels or history</li><li>SQLite with disk or S3-compatible attachment storage</li></ul>${link("Install Super Simple Chat", "/docs/install/", "button accent")}</article>
    <article class="price-card"><span class="glyph">${icon("chat")}</span><h2>Managed hosting</h2><p class="price">By quote</p><p>Tell us what your team needs. We’ll discuss setup, backups, and ongoing care.</p><ul><li>Europe, US, or another agreed region</li><li>Discuss your domain and identity provider</li><li>Review data processing terms before setup</li></ul>${link("Ask about managed hosting", hostingEmail, "button outline")}</article>
  </section>
  <section class="wrap migration-note" id="free-hosted"><div><p class="eyebrow">On the roadmap</p><h2>Free hosted workspaces</h2><p>${freeHostingPlan}</p></div>${link("Ask about availability", freeHostingEmail, "button outline")}</section>
  <section class="wrap migration-note"><div><h2>Moving from Slack?</h2><p>Use the <a href="/docs/slack/">migration guide</a> yourself, or ask us for help with your export, import, and supported integrations.</p></div>${link("Request migration help", migrationEmail, "button outline")}</section>`;
}

export function about() {
  return `<section class="wrap page-intro">
    <p class="eyebrow">${europe()}</p><h1>We build chat you can run yourself.</h1>
    <p>Super Simple Chat is a product by ${operator}. We make it easier for teams to keep their conversations, move their history, and run chat on infrastructure they choose.</p>
  </section>
  <section class="wrap about-grid">
    <div><h2>Why we built it</h2><p>Team chat holds the decisions and context that keep work moving. Switching tools can leave that history behind. Self-hosting can mean taking on a stack of services.</p><p>We built Super Simple Chat to make both easier. Core chat is one Linux program, there’s a Slack importer for your history, and the source is available under the MIT license.</p>${link("Explore the source code", repo, "text-link", "corner")}</div>
    <div class="hosting-preview"><h2>Work with us</h2><p>We can help you plan a Slack migration or arrange hosting where your team needs it.</p><div class="actions">${link("Contact us", email("Super Simple Chat inquiry", ["I'd like to ask about Super Simple Chat."]), "button accent")}${link(operator, studio, "text-link", "corner")}</div></div>
  </section>`;
}

export function notFound() {
  return `<section class="wrap page-intro not-found"><p class="eyebrow">404</p><h1>Page not found.</h1><p>Find your way back to Super Simple Chat or go straight to the docs.</p><div class="actions">${link("Go home", "/", "button accent")}${link("Read the docs", "/docs/", "button outline")}</div></section>`;
}

export function shell({ title, summary, url, html, assets, type = "website", noindex = false, preview = "social", alternate = "", language = "en", schema = null }) {
  const section = url.split("/")[1];
  const menu = [
    ["Features", "/#features", ""],
    ["Benchmarks", "/benchmarks/", "benchmarks"],
    ["Docs", "/docs/", "docs"],
    ["Pricing", "/pricing/", "pricing"],
    ["About", "/about/", "about"],
  ];
  const nav = menu.map(([label, href, active]) => `<a href="${href}"${active && active === section ? ' aria-current="page"' : ""}>${label}</a>`).join("");
  const github = link("GitHub", repo, "nav-github", "corner");
  const openApp = link("Open app", app, "button dark small", "");
  const installApp = link("Install", "/docs/install/", "button outline small", "");
  const canonical = origin + url;
  const image = origin + assets[preview];
  const imageAlt = preview === "benchmark-social" ? "Super Simple Chat benchmark results" : "Super Simple Chat team messaging on desktop and mobile";
  const fullTitle = url === "/" ? title : `${title} | Super Simple Chat`;
  return `<!doctype html>
<html lang="${language}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>${escape(fullTitle)}</title>
<meta name="description" content="${escape(summary)}">
<meta name="theme-color" content="#f7f8fc">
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
<div class="header-actions">${github}${installApp}${openApp}</div>
<details class="mobile-menu"><summary aria-label="Open navigation">${icon("menu")}</summary><nav aria-label="Main">${nav}${installApp}${openApp}${github}</nav></details>
</div></header>
<main id="main">${html}</main>
<footer class="site-footer"><div class="wrap">
<div class="footer-grid">
<div>${brand()}<p>${europe()}</p></div>
<nav aria-label="Product"><strong>Product</strong><a href="${app}">Open app</a><a href="/docs/install/">Install</a><a href="/docs/">Documentation</a><a href="/pricing/">Pricing</a><a href="/benchmarks/">Benchmarks</a><a href="${repo}">Source code</a></nav>
<nav aria-label="Company"><strong>Company</strong><a href="/about/">About</a><a href="/legal/privacy/">Privacy</a><a href="/legal/datenschutz/" lang="de">Datenschutz</a><a href="/legal/terms/">Terms</a><a href="/legal/dpa/">Data processing agreement</a></nav>
<div class="footer-contact"><strong>Contact</strong><a href="mailto:${mailbox}">${mailbox}</a><a href="${studio}">${operator}</a></div>
</div>
<div class="footer-base"><span>Super Simple Chat is available under the <a href="${repo}/blob/main/LICENSE">MIT license</a>.</span></div>
</div></footer></body></html>`;
}
