import { createHash } from "node:crypto";
import { cp, mkdir, readFile, rename, rm, writeFile } from "node:fs/promises";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { Marked } from "marked";
import { about, community, dpaEmail, description, escape, founding, freeHostingPlan, home, icon, notFound, origin, pricing, questions, repo, shell, story, studio, version } from "./site.mjs";
import { benchmarkSummary, benchmarkTitle, benchmarks } from "./benchmarks.mjs";
import { comparisonPages } from "./comparisons.mjs";
import { features, featuresSummary, featuresTitle } from "./features.mjs";

const base = dirname(fileURLToPath(import.meta.url));
const dist = join(base, "dist");
const assets = {};
const texts = [];
const rawBenchmarks = Object.fromEntries(await Promise.all(
  [["workspace", "benchmark"], ["writes", "write-benchmark"]].map(async ([key, name]) =>
    [key, await readFile(join(base, "../docs", `${name}.json`), "utf8")]),
));
const benchmarkPage = benchmarks(JSON.parse(rawBenchmarks.workspace), JSON.parse(rawBenchmarks.writes));

const docs = [
  ["", "Documentation", "The installation and operations guide for Super Simple Chat."],
  ["install", "Install Super Simple Chat", "Install Super Simple Chat on Linux or Docker, create the first account, and update an existing installation."],
  ["configure", "Production configuration", "Put Super Simple Chat behind HTTPS and configure SQLite, disk or S3 storage, upload limits, and readiness checks."],
  ["backups", "Backups and restore", "Back up SQLite and attachments. Set up continuous replication with Litestream and test a point-in-time restore."],
  ["workspaces", "Workspaces and regions", "Place a workspace in a dedicated SQLite database with one writable home and its own storage, backup, and HTTPS hostname."],
  ["calls", "Voice and video calls", "Deploy Videocalls and connect it to Super Simple Chat for calls, screen sharing, and recordings."],
  ["identity-notifications", "Sign-in and notifications", "Configure OIDC through a broker, browser Web Push, and daily email digests."],
  ["slack", "Move from Slack", "Plan a Slack JSON import, test what carries over, and check coverage for the tools your team uses."],
  ["bots", "Bots and webhooks", "Give bots channel access and use the native API, supported Slack Web API methods, signed events, and slash commands."],
  ["operations", "Operations and performance", "Monitor readiness, troubleshoot production, and reproduce the Super Simple Chat memory and latency benchmarks."],
];

const legal = [
  ["privacy", "Privacy notice", "How Merola Software & Services handles personal data for supersimple.chat and service inquiries."],
  ["datenschutz", "Datenschutzerklärung", "Wie Merola Software & Services Personendaten auf supersimple.chat und bei Anfragen bearbeitet.", "de"],
  ["terms", "Website and service terms", "Terms for this website, the open-source software, and separately agreed services."],
  ["dpa", "Data processing agreement", "The proposed terms and schedules for processing customer workspace data in a managed service."],
];

function markdown(source) {
  const headings = [];
  const headingIds = new Map();
  const renderer = {
    heading({ depth, tokens }) {
      const title = this.parser.parseInline(tokens, this.parser.textRenderer);
      const id = title.normalize("NFKD").replace(/[\u0300-\u036f]/g, "").toLowerCase()
        .replace(/[^a-z0-9]+/g, "-").replace(/^-|-$/g, "");
      const stem = id || "section";
      const count = (headingIds.get(stem) ?? 0) + 1;
      headingIds.set(stem, count);
      const unique = count === 1 ? stem : `${stem}-${count}`;
      headings.push({ id: unique, title, depth });
      return `<h${depth} id="${unique}"><a href="#${unique}">${this.parser.parseInline(tokens)}</a></h${depth}>\n`;
    },
    code({ text, lang }) {
      return `<div class="code-block"><pre><code${lang ? ` class="language-${escape(lang)}"` : ""}>${escape(text)}</code></pre><button type="button" data-copy aria-label="Copy code" hidden>${icon("copy")}<span>Copy</span></button></div>\n`;
    },
  };
  const parsed = new Marked({ renderer, gfm: true }).parse(source)
    .replaceAll("<table>", '<div class="table-scroll" tabindex="0" role="region" aria-label="Scrollable table"><table>')
    .replaceAll("</table>", "</table></div>");
  return { parsed, headings };
}

function subpath(directory, slug) {
  return `/${directory}/${slug ? `${slug}/` : ""}`;
}

function navigation(pages, directory, current) {
  return pages.map(([slug, title, , language]) =>
    `<a href="${subpath(directory, slug)}"${current === slug ? ' aria-current="page"' : ""}${language ? ` lang="${language}"` : ""}>${escape(title)}</a>`).join("");
}

async function emit(url, page) {
  const file = join(dist, url.slice(1), url.endsWith("/") ? "index.html" : "");
  await mkdir(dirname(file), { recursive: true });
  await writeFile(file, shell({ ...page, url, assets }));
}

const business = {
  "@type": "Organization",
  "@id": `${origin}/about/#business`,
  name: "Merola Software & Services",
  url: studio,
  email: "info@supersimple.chat",
};

await rm(dist, { recursive: true, force: true });
await cp(join(base, "static"), dist, { recursive: true });
await cp(join(base, "../install.sh"), join(dist, "install.sh"));
await cp(join(base, "../pwa/public/brand-mark.png"), join(dist, "assets/brand-mark.png"));
await mkdir(join(dist, "benchmarks"), { recursive: true });
for (const [key, source] of Object.entries(rawBenchmarks)) {
  await writeFile(join(dist, `benchmarks/${key}.json`), source);
}
for (const type of ["css", "js"]) {
  const original = join(dist, "assets", `site.${type}`);
  const content = await readFile(original, "utf8");
  const source = type === "css" ? `${content}\n${await readFile(join(base, "comparisons.css"), "utf8")}` : content;
  if (type === "css") await writeFile(original, source);
  const hash = createHash("sha256").update(source).digest("hex").slice(0, 16);
  assets[type] = `/assets/site.${hash}.${type}`;
  await rename(original, join(dist, assets[type].slice(1)));
}

for (const [type, names] of [
  ["jpg", ["social", "benchmark-social"]],
  ["webp", ["conversations", "search-files", "calls", "mobile-demo", "workspace-access"]],
]) {
  for (const name of names) {
    const original = join(dist, "media", `${name}.${type}`);
    const hash = createHash("sha256").update(await readFile(original)).digest("hex").slice(0, 16);
    assets[name] = `/media/${name}.${hash}.${type}`;
    if (type === "jpg") await cp(original, join(dist, assets[name].slice(1)));
    else await rename(original, join(dist, assets[name].slice(1)));
  }
}

const productPages = [{ url: "/features/", title: featuresTitle, summary: featuresSummary, ...features(assets) }, ...comparisonPages()];
await emit("/", {
  title: "Open-source self-hosted team chat | Super Simple Chat",
  summary: description,
  html: home(benchmarkPage, assets),
  schema: {
    "@context": "https://schema.org",
    "@graph": [{
      "@type": "WebSite", "@id": `${origin}/#site`, name: "Super Simple Chat", url: origin,
      description, publisher: { "@id": business["@id"] },
    }, {
      "@type": "SoftwareApplication",
      "@id": `${origin}/#app`,
      name: "Super Simple Chat", alternateName: "supersimple.chat", url: origin,
      image: origin + assets.social, description, operatingSystem: "Linux",
      applicationCategory: "CommunicationApplication", softwareVersion: version,
      installUrl: `${origin}/docs/install/`, sameAs: repo,
      license: `${repo}/blob/main/LICENSE`, publisher: { "@id": business["@id"] },
      offers: { "@type": "Offer", price: 0, priceCurrency: "EUR", url: `${origin}/pricing/` },
    }, business],
  },
});
for (const page of productPages) await emit(page.url, page);
await emit("/pricing/", { title: "Self-hosted pricing and managed hosting", summary: "Self-host Super Simple Chat for free, with no per-seat software fees. See planned free hosted workspaces and request a quote for managed hosting or Slack migration.", html: pricing() });
await emit("/about/", { title: "Why we built Super Simple Chat", summary: "Merola Software & Services in Zürich builds open-source chat so teams and communities can keep their conversations and run it on infrastructure they choose.", html: about(), schema: { "@context": "https://schema.org", ...business } });
await emit("/benchmarks/", { title: benchmarkTitle, summary: benchmarkSummary, html: benchmarkPage.html, preview: "benchmark-social" });
await emit("/404.html", { title: "Page not found", summary: "This page could not be found.", html: notFound(), noindex: true });

for (const [slug, title, summary] of docs) {
  const source = (await readFile(join(base, "../docs/guides", `${slug || "index"}.md`), "utf8")).replaceAll("{{version}}", version);
  texts.push([title, summary, subpath("docs", slug), source]);
  const { parsed, headings } = markdown(source);
  const nav = navigation(docs, "docs", slug);
  const toc = headings.filter(({ depth }) => depth === 2)
    .map(({ id, title }) => `<a href="#${id}">${escape(title)}</a>`).join("");
  await emit(subpath("docs", slug), {
    title, summary, type: "article",
    html: `<div class="wrap doc-shell">
    <aside class="doc-side"><strong>Documentation</strong><nav aria-label="Documentation">${nav}</nav></aside>
    <details class="doc-mobile"><summary>Documentation</summary><nav aria-label="Documentation">${nav}</nav></details>
    <article class="article"><div class="eyebrow">Super Simple Chat • ${version}</div><h1>${escape(title)}</h1><p class="lead">${escape(summary)}</p>${parsed}
    <div class="doc-references"><a href="${repo}/releases">Release notes</a> · <a href="${repo}/issues">Report a documentation issue</a></div></article>
    ${toc ? `<aside class="doc-toc"><strong>On this page</strong><nav aria-label="On this page">${toc}</nav></aside>` : ""}
    </div>`,
  });
}

for (const [slug, title, summary, language = "en"] of legal) {
  const source = (await readFile(join(base, "content/legal", `${slug}.md`), "utf8")).replaceAll("{{dpa-email}}", dpaEmail);
  texts.push([title, summary, subpath("legal", slug), source]);
  const { parsed } = markdown(source);
  const nav = navigation(legal, "legal", slug);
  const alternate = ["privacy", "datenschutz"].includes(slug) ?
    `<link rel="alternate" hreflang="en" href="${origin}/legal/privacy/"><link rel="alternate" hreflang="de" href="${origin}/legal/datenschutz/">` : "";
  await emit(subpath("legal", slug), {
    title, summary, alternate, language,
    html: `<div class="wrap legal-shell">
    <aside class="doc-side"><strong>Legal</strong><nav aria-label="Legal">${nav}</nav></aside>
    <details class="doc-mobile"><summary>Legal</summary><nav aria-label="Legal">${nav}</nav></details>
    <article lang="${language}" class="article"><p class="eyebrow">${language === "de" ? "7. Dezember 2026" : "7 December 2026"}</p><h1>${escape(title)}</h1><p class="lead">${escape(summary)}</p>${parsed}</article></div>`,
  });
}

const urls = ["/", ...productPages.map(({ url }) => url), "/pricing/", "/about/", "/benchmarks/", ...docs.map(([slug]) => subpath("docs", slug)), ...legal.map(([slug]) => subpath("legal", slug))];
await writeFile(join(dist, "sitemap.xml"), `<?xml version="1.0" encoding="UTF-8"?>
<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">
${urls.map((url) => `  <url><loc>${origin}${url}</loc></url>`).join("\n")}
</urlset>
`);
await writeFile(join(dist, "robots.txt"), `User-agent: *\nAllow: /\nSitemap: ${origin}/sitemap.xml\n`);
const introduction = `# Super Simple Chat

> Free, MIT-licensed, self-hosted chat for teams and communities. Core chat runs as one executable with SQLite on Linux or in Docker. Live calls use a separate Videocalls service.

Merola Software & Services builds Super Simple Chat in Zürich, Switzerland. Self-host on a server you choose, set retention, and store files on disk or in private S3-compatible storage such as RustFS or MinIO.

The browser app is installable today. [Join the public Super Simple Chat community workspace](${community}) to try it.`;
const llmsIndex = `${introduction}

## Product
- [Overview](${origin}/): What Super Simple Chat does and why we built it.
${productPages.map(({ url, title, summary }) => `- [${title}](${origin}${url}): ${summary}`).join("\n")}
- [Pricing](${origin}/pricing/): Free self-hosting, planned free hosted workspaces, and managed hosting and migration quotes.
- [Pricing in plain text](${origin}/pricing.md): Self-hosted and hosted options, with contact information.
- [Performance benchmarks](${origin}/benchmarks/): Memory, response times, workspace isolation, and raw results.
- [About](${origin}/about/): About Super Simple Chat and Merola Software & Services.

## Documentation
${docs.map(([slug, title, summary]) => `- [${title}](${origin}${subpath("docs", slug)}): ${summary}`).join("\n")}

## Optional
${legal.map(([slug, title]) => `- [${title}](${origin}${subpath("legal", slug)})`).join("\n")}
- [Full plain-text reference](${origin}/llms-full.txt): Installation, operations, benchmarks, and policies in one file.
`;

function absoluteLinks(source) {
  return source.replaceAll(/\]\(\/(?!\/)([^)]+)\)/g, `](${origin}/$1)`);
}

const fullText = `${introduction}

## Why Super Simple Chat

${founding.join("\n\n")}

${story.map(([title, summary, href, label]) => `### ${title}\n\n${summary} [${label}](${origin}${href}).`).join("\n\n")}

## Pricing and hosting

Self-hosting is free under the MIT license. Managed hosting and Slack migration are quoted by email. ${freeHostingPlan}
[Pricing and hosting](${origin}/pricing/)

## Common questions

${questions.map(([question, answer]) => `### ${question}\n\n${absoluteLinks(answer.replaceAll(/<a href="([^"]+)">([^<]+)<\/a>/g, "[$2]($1)"))}`).join("\n\n")}

${benchmarkPage.text}

${productPages.map(({ text }) => text).join("\n\n---\n\n")}

${texts.map(([title, summary, path, source]) => `---\n\n## ${title}\n\n${summary}\n\nSource: <${origin}${path}>\n\n${absoluteLinks(source.trim()).replaceAll(/^(#{2,5}) /gm, "#$1 ")}`).join("\n\n")}
`;
for (const name of ["llms", "llm"]) {
  await writeFile(join(dist, `${name}.txt`), llmsIndex);
  await writeFile(join(dist, `${name}-full.txt`), fullText);
}
