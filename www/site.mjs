export const origin = "https://supersimple.chat";
export const repo = "https://github.com/mattmezza/supersimple.chat";
export const version = "v0.6.0";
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
  pin: '<path d="M20 10c0 5-8 10-8 10s-8-5-8-10a8 8 0 0 1 16 0Z"/><circle cx="12" cy="10" r="2.4"/>',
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
  const body = ["Hi Matteo,", "", ...lines, "", "Thanks!"].join("\r\n");
  return `mailto:${mailbox}?subject=${encodeURIComponent(subject)}&body=${encodeURIComponent(body)}`;
}

const hostingEmail = email("Super Simple Chat hosting inquiry", [
  "I'd like to discuss a managed Super Simple Chat workspace.",
  "", "Team size:", "Preferred region (Europe, US, or another location):",
  "Features we need (for example, calls or single sign-on):",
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

const questions = [
  ["What is Super Simple Chat?", "Super Simple Chat is a free, MIT-licensed team chat app for work and communities. The core app runs as one Linux executable with SQLite. It includes channels, threads, DMs, full-text search, file sharing, scheduled messages, and browser notifications."],
  ["How much does Super Simple Chat cost?", 'Self-hosting the software is free, with no per-seat fee or plan limits on channels or message history. You cover your infrastructure. Managed hosting and Slack migration are quoted by email. <a href="/pricing/">See your options</a>.'],
  ["Can I bring our Slack history and bots?", 'Import the Slack JSON ZIP your workspace can export. Supported messages, authors, timestamps, and threads come across, and file links keep their original access rules. Self-hosted Slack SDK bots can use a new base URL and token for supported methods. <a href="/docs/slack/">Check what carries over</a>.'],
  ["Do calls run in the same executable?", 'Voice and video calls, screen sharing, and meeting recordings use a separate <a href="/docs/calls/">Videocalls service</a>. Voice and video messages work in the core app.'],
  ["Does it work on phones?", 'Yes. Super Simple Chat runs in a browser and installs as a web app. On iPhone and iPad, add it to the Home Screen for Web Push. <a href="/docs/identity-notifications/#notifications">Set up notification delivery</a>.'],
  ["Where can I host it?", "Run it on your own Linux infrastructure wherever it suits you. For managed hosting, ask about Europe, the United States, or another region. We agree on the location and supporting services before setup."],
];

export function home() {
  return `
  <section class="hero wrap">
    <div class="hero-copy">
      <p class="eyebrow"><span class="live-dot"></span> Open-source team messaging</p>
      <h1>Team chat.<br><em>Super simple.</em></h1>
      <p>Channels, threads, and DMs in one small program you can host yourself. Bring your Slack history and keep it on a server you choose.</p>
      <div class="actions">${link("Install for free", "/docs/install/", "button lime")} ${link("Explore hosting", "/pricing/", "button outline", "")}</div>
      <p class="hero-note">MIT licensed <span>·</span> Linux &amp; Docker <span>·</span> Made in Europe</p>
    </div>
    <figure class="hero-art">
      <img class="hero-bg" src="/media/olive-studio.webp" alt="" width="1250" height="833" fetchpriority="high">
      <a class="app-preview" href="/media/desktop.webp" aria-label="Open the full Super Simple Chat screenshot">
        <img src="/media/desktop.webp" alt="Super Simple Chat showing channels, a design discussion, and conversation details" width="1440" height="900" fetchpriority="high">
      </a>
      <img class="phone-preview" src="/media/mobile.webp" alt="Super Simple Chat on a phone in dark mode" width="739" height="1600">
      <figcaption><span class="live-dot"></span> Studio North <span>·</span> Demo workspace</figcaption>
    </figure>
  </section>

  <div class="metrics wrap" aria-label="Super Simple Chat by the numbers">
    <div><strong>1</strong><span>Linux executable for core chat</span></div>
    <div><strong>36 <small>MiB</small></strong><span>Peak RAM in the <a href="/docs/operations/#benchmark">chat benchmark</a></span></div>
    <div><strong>0</strong><span>Per-seat software fees</span></div>
  </div>

  <section class="feature-section wrap" id="features">
    <div class="section-intro">
      <h2>A place for all<br>your team’s conversations.</h2>
      <p>Talk in channels or DMs, keep discussions tidy in threads, and find decisions later in your full message history.</p>
    </div>
    <div class="feature-grid">
      <article class="feature-card history"><span class="glyph">${icon("chat")}</span><h3>Find the conversation</h3><p>Search by person, channel, or date. Pin decisions, bookmark resources, and find shared files again.</p></article>
      <article class="feature-card move"><span class="glyph">${icon("box")}</span><h3>Bring your Slack history</h3><p>Import the messages, authors, and threads in your Slack export. Repoint bots that use supported Slack API methods.</p>${link("Read the migration guide", "/docs/slack/", "text-link")}</article>
      <article class="feature-card own"><span class="glyph">${icon("server")}</span><h3>Set your own rules</h3><p>Invite members and guests, set retention, and use your identity provider for single sign-on. Back up the SQLite database and media on your terms.</p>${link("Read the operator docs", "/docs/", "text-link")}</article>
    </div>
  </section>

  <section class="install-band">
    <div class="wrap band-grid">
      <div><p class="eyebrow">Self-hosted team chat</p><h2>One command.<br>Your own workspace.</h2><p>The installer checks the release checksum and sets up the service on Linux. You can also run the container on x86-64 or ARM64.</p></div>
      <div class="terminal-card">
        <div class="terminal-head"><span aria-hidden="true"><i></i><i></i><i></i></span> Install on Linux</div>
        ${command(install)}
        <div class="terminal-foot">${link("Linux and Docker guide", "/docs/install/", "text-link")}</div>
      </div>
    </div>
  </section>

  <section class="region wrap">
    <figure><img src="/media/zurich.webp" width="980" height="653" alt="Illustration of the Limmat river and Zürich’s old town" loading="lazy"><figcaption>Zürich, Switzerland · Illustration</figcaption></figure>
    <div><p class="eyebrow">${icon("pin")} Made in Europe</p><h2>Built in Zürich.<br>Host it where you need it.</h2><p>Super Simple Chat is built by <a href="/about/">Matteo Merola</a> in Switzerland. Run it on your own infrastructure anywhere, or ask about managed hosting in Europe, the US, or another region.</p>${link("Ask about hosting", hostingEmail, "button outline")}</div>
  </section>

  <section class="faq wrap">
    <h2>Common questions</h2>
    <div class="questions">${questions.map(([question, answer]) => `<details><summary>${question}</summary><p>${answer}</p></details>`).join("")}</div>
  </section>

  <section class="wrap final-cta"><div><h2>Make it your team’s chat.</h2><p>Start with a free install or send Matteo a note about hosting.</p></div><div class="actions">${link("Install for free", "/docs/install/", "button dark")}${link("Talk about hosting", hostingEmail, "button outline", "")}</div></section>`;
}

export function pricing() {
  return `<section class="wrap page-intro">
    <p class="eyebrow"><span class="live-dot"></span> Pricing</p>
    <h1>Free to run yourself.</h1>
    <p>Install Super Simple Chat on your own server, or ask us about running it for you.</p>
  </section>
  <section class="wrap pricing-grid" aria-label="Ways to run Super Simple Chat">
    <article class="price-card primary"><span class="glyph">${icon("server")}</span><h2>Self-hosted</h2><p class="price">Free</p><p>Run the MIT-licensed app on a Linux server or Docker host you control.</p><ul><li>No per-seat software fee</li><li>No plan limits on channels or history</li><li>SQLite with disk or S3-compatible attachment storage</li></ul>${link("Install Super Simple Chat", "/docs/install/", "button dark")}</article>
    <article class="price-card"><span class="glyph">${icon("chat")}</span><h2>Managed hosting</h2><p class="price">By quote</p><p>Tell us what your team needs. We’ll discuss setup, backups, and ongoing care.</p><ul><li>Europe, US, or another agreed region</li><li>Discuss your domain and identity provider</li><li>Review data processing terms before setup</li></ul>${link("Ask about managed hosting", hostingEmail, "button outline")}</article>
  </section>
  <section class="wrap migration-note"><div><h2>Moving from Slack?</h2><p>Use the <a href="/docs/slack/">migration guide</a> yourself, or ask Matteo for help with export review, import, and supported bots and webhooks.</p></div>${link("Request migration help", migrationEmail, "button outline")}</section>`;
}

export function about() {
  return `<section class="wrap page-intro">
    <p class="eyebrow">${icon("pin")} Zürich, Switzerland</p><h1>Made in Europe.</h1>
    <p>Super Simple Chat is built by Matteo Merola at Merola Software &amp; Services in Zürich, Switzerland.</p>
  </section>
  <section class="wrap about-grid"><figure><img src="/media/zurich.webp" width="980" height="653" alt="Illustration of Zürich’s old town on the Limmat"><figcaption>Zürich, Switzerland · Illustration</figcaption></figure>
  <div><h2>Team chat you can run yourself.</h2><p>A team’s conversations are worth keeping. Super Simple Chat gives you a small Linux program, a database you can back up, and open-source code you can keep using.</p><p>For managed hosting, we agree on a region before setup. We can discuss Europe, the United States, or another location that fits your needs.</p>
  <address><strong>${operator}</strong><br>Wartauweg 19<br>8049 Zürich<br>Switzerland</address>
  <div class="actions">${link("Email Matteo", email("Super Simple Chat inquiry", ["I'd like to ask about Super Simple Chat."]), "button lime")}${link("Merola Software &amp; Services", studio, "text-link", "corner")}</div></div></section>`;
}

export function notFound() {
  return `<section class="wrap page-intro not-found"><p class="eyebrow">404</p><h1>Page not found.</h1><p>Find your way back to Super Simple Chat or go straight to the docs.</p><div class="actions">${link("Go home", "/", "button lime")}${link("Read the docs", "/docs/", "button outline")}</div></section>`;
}

export function shell({ title, summary, url, html, assets, type = "website", noindex = false, alternate = "", language = "en", schema = null }) {
  const section = url.split("/")[1];
  const menu = [
    ["Features", "/#features", ""],
    ["Docs", "/docs/", "docs"],
    ["Pricing", "/pricing/", "pricing"],
    ["About", "/about/", "about"],
  ];
  const nav = menu.map(([label, href, active]) => `<a href="${href}"${active && active === section ? ' aria-current="page"' : ""}>${label}</a>`).join("");
  const github = link("GitHub", repo, "nav-github", "corner");
  const canonical = origin + url;
  const fullTitle = url === "/" ? title : `${title} | Super Simple Chat`;
  return `<!doctype html>
<html lang="${language}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>${escape(fullTitle)}</title>
<meta name="description" content="${escape(summary)}">
<meta name="theme-color" content="#f8f8f0">
${noindex ? '<meta name="robots" content="noindex">' : `<link rel="canonical" href="${canonical}">`}
${alternate}
<link rel="icon" href="/assets/brand-mark.png" type="image/png">
<link rel="preload" href="/assets/geist.woff2" as="font" type="font/woff2" crossorigin>
<link rel="stylesheet" href="${assets.css}">
<meta property="og:type" content="${type}">
<meta property="og:site_name" content="Super Simple Chat">
<meta property="og:title" content="${escape(fullTitle)}">
<meta property="og:description" content="${escape(summary)}">
<meta property="og:url" content="${canonical}">
<meta property="og:image" content="${origin}/media/social.jpg">
<meta property="og:image:width" content="1200">
<meta property="og:image:height" content="630">
<meta property="og:image:alt" content="Super Simple Chat team messaging on desktop and mobile">
<meta name="twitter:card" content="summary_large_image">
${schema ? `<script type="application/ld+json">${JSON.stringify(schema).replaceAll("<", "\\u003c")}</script>` : ""}
<script src="${assets.js}" defer></script>
</head>
<body>
<a class="skip-link" href="#main">Skip to content</a>
<header class="site-header"><div class="wrap header-inner">
${brand()}
<nav class="desktop-nav" aria-label="Main">${nav}</nav>
<div class="header-actions">${github}${link("Install", "/docs/install/", "button dark small")}</div>
<details class="mobile-menu"><summary aria-label="Open navigation">${icon("menu")}</summary><nav aria-label="Main">${nav}${link("Install", "/docs/install/", "button dark small")}${github}</nav></details>
</div></header>
<main id="main">${html}</main>
<footer class="site-footer"><div class="wrap">
<div class="footer-grid">
<div>${brand()}<p>Open-source team chat from Zürich, Switzerland.</p></div>
<nav aria-label="Product"><strong>Product</strong><a href="/docs/install/">Install</a><a href="/docs/">Documentation</a><a href="/pricing/">Pricing</a><a href="${repo}">Source code</a></nav>
<nav aria-label="Company"><strong>Company</strong><a href="/about/">About</a><a href="/legal/privacy/">Privacy</a><a href="/legal/datenschutz/" lang="de">Datenschutz</a><a href="/legal/terms/">Terms</a><a href="/legal/dpa/">Data processing agreement</a></nav>
<div class="footer-contact"><strong>Contact</strong><a href="mailto:${mailbox}">${mailbox}</a><a href="${studio}">${operator}</a><address>Wartauweg 19<br>8049 Zürich, Switzerland</address></div>
</div>
<div class="footer-base"><span>Super Simple Chat is available under the <a href="${repo}/blob/main/LICENSE">MIT license</a>.</span><span>Europe · Switzerland</span></div>
</div></footer></body></html>`;
}
