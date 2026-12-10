import assert from "node:assert/strict";
import { readFile, readdir, stat } from "node:fs/promises";
import { join } from "node:path";
import { version } from "./site.mjs";

const root = new URL("./dist/", import.meta.url);
const generated = await readdir(root, { recursive: true });
const html = new Map(await Promise.all(generated.filter((file) => file.endsWith(".html")).map(async (file) => [
  file, await readFile(new URL(file, root), "utf8"),
])));
const origin = "https://supersimple.chat";
const signup = "https://app.supersimple.chat/login?join=d6311514e6";
const indexable = new Map();

for (const [file, page] of html) {
  assert.equal((page.match(/<h1(?:\s|>)/g) ?? []).length, 1, file);
  for (const container of ["div", "details"]) {
    const name = container === "div" ? "header-actions" : "mobile-menu";
    const navigation = page.match(new RegExp(`<${container} class="${name}">.*?</${container}>`, "s"))?.[0];
    assert.ok(navigation?.includes('href="https://app.supersimple.chat"'), `Missing sign-in link in ${name} on ${file}`);
    assert.ok(navigation?.includes(`href="${signup}"`), `Missing community signup in ${name} on ${file}`);
  }
  const description = page.match(/<meta name="description" content="([^"]+)">/)?.[1];
  assert.ok(description, `Missing description on ${file}`);
  if (file === "404.html") {
    assert.match(page, /<meta name="robots" content="noindex">/);
  } else {
    const path = "/" + file.slice(0, -"index.html".length);
    assert.ok(page.includes(`<link rel="canonical" href="${origin}${path}">`), file);
    assert.doesNotMatch(page, /<meta name="robots"[^>]*noindex/);
    indexable.set(origin + path, {
      title: page.match(/<title>([^<]+)<\/title>/)?.[1],
      description,
    });
  }
  const metadata = new Map([...page.matchAll(/<meta (?:property|name)="([^"]+)" content="([^"]*)">/g)]
    .map(([, key, value]) => [key, value]));
  for (const property of ["title", "description", "image", "image:alt"]) {
    assert.ok(metadata.get(`og:${property}`), `Missing Open Graph ${property} in ${file}`);
    assert.equal(metadata.get(`twitter:${property}`), metadata.get(`og:${property}`), file);
  }
  const image = new URL(metadata.get("og:image"));
  assert.equal(image.origin, origin, file);
  assert.match(image.pathname, /^\/media\/(?:benchmark-)?social\.[a-f0-9]{16}\.jpg$/);
  assert.ok((await stat(new URL(image.pathname.slice(1), root))).size > 10_000);
  assert.equal(image.pathname.includes("benchmark-social"), file === "benchmarks/index.html", file);
  const ids = [...page.matchAll(/\bid="([^"]+)"/g)].map(([, id]) => id);
  assert.equal(new Set(ids).size, ids.length, `Duplicate ID in ${file}`);
  for (const [, link] of page.matchAll(/\b(?:src|href)="([^"]+)"/g)) {
    const value = link.replaceAll("&amp;", "&");
    if (value.startsWith("#")) {
      assert.ok(ids.includes(value.slice(1)), `Missing ${value} in ${file}`);
    } else if (value.startsWith("mailto:") && value.includes("?")) {
      const mail = new URL(value);
      assert.equal(mail.pathname, "info@supersimple.chat");
      assert.ok(mail.searchParams.get("subject"), `Missing email subject in ${file}`);
      assert.ok(mail.searchParams.get("body")?.startsWith("Hi Super Simple Chat team,"), `Missing email body in ${file}`);
    } else if (value.startsWith("/") || value.startsWith(origin + "/")) {
      const url = new URL(value, origin);
      const target = join(url.pathname.slice(1), url.pathname.endsWith("/") ? "index.html" : "");
      assert.ok((await stat(new URL(target, root))).isFile(), `Broken local link ${value} in ${file}`);
      if (url.hash) assert.ok(html.get(target)?.includes(`id="${url.hash.slice(1)}"`), `Missing ${value} in ${file}`);
    }
  }
}
for (const property of ["title", "description"]) {
  const values = [...indexable.values()].map((page) => page[property]);
  assert.ok(values.every(Boolean));
  assert.equal(new Set(values).size, values.length, `Duplicate ${property}`);
}
const sitemap = await readFile(new URL("sitemap.xml", root), "utf8");
assert.deepEqual(new Set([...sitemap.matchAll(/<loc>([^<]+)<\/loc>/g)].map(([, url]) => url)), new Set(indexable.keys()));
const robots = await readFile(new URL("robots.txt", root), "utf8");
assert.match(robots, /^User-agent: \*\nAllow: \/\n/);
assert.ok(robots.includes(`Sitemap: ${origin}/sitemap.xml`));

const homepage = html.get("index.html");
const hero = homepage.match(/<section class="home-hero">.*?<\/section>/s)?.[0];
assert.ok(hero?.includes(`class="button accent" href="${signup}">Join the community`));
assert.match(hero, /<img class="app-preview" src="\/media\/conversations\.[a-f0-9]{16}\.webp" alt="[^"]+"/);
assert.doesNotMatch(hero, /href="\/media\//);
assert.match(homepage, /Why we built<br>Super Simple Chat/);
assert.match(homepage, /Calls and uploads were outside the fixture/);
const schema = JSON.parse(homepage.match(/<script type="application\/ld\+json">(.+?)<\/script>/s)[1]);
assert.equal(schema["@graph"].find((entity) => entity["@type"] === "SoftwareApplication")?.softwareVersion, version);
const installGuide = html.get("docs/install/index.html");
assert.ok(installGuide.includes(`sudo sh install.sh --version ${version}`));
assert.ok(installGuide.includes(`ghcr.io/mattmezza/supersimple.chat:${version}`));
const shippedInstaller = await readFile(new URL("install.sh", root));
const sourceInstaller = await readFile(new URL("../install.sh", import.meta.url));
assert.ok(shippedInstaller.equals(sourceInstaller), "The website must serve the current repository installer.");
const brand = await readFile(new URL("assets/brand-mark.png", root));
assert.ok(brand.equals(await readFile(new URL("../pwa/public/brand-mark.png", import.meta.url))));
const llms = await readFile(new URL("llms.txt", root), "utf8");
const fullText = await readFile(new URL("llms-full.txt", root), "utf8");
const features = html.get("features/index.html");
assert.match(features, /<h1>Team chat features for work and communities<\/h1>/);
assert.equal((features.match(/<nav class="feature-index"[^>]+>.*?<\/nav>/s)?.[0].match(/href="#/g) ?? []).length, 7);
assert.equal((features.match(/<img src="\/media\/[^"]+\.[a-f0-9]{16}\.webp" alt="[^"]+" width="\d+" height="\d+" loading="lazy"/g) ?? []).length, 5);
assert.ok(features.includes(`href="${signup}"`));
for (const page of [homepage, features, html.get("compare/slack/index.html")]) {
  for (const route of ["/features/", "/compare/"]) {
    assert.match(page, new RegExp(`<nav class="desktop-nav".*?href="${route}".*?</nav>`, "s"));
    assert.match(page, new RegExp(`<details class="mobile-menu".*?href="${route}".*?</details>`, "s"));
  }
}
for (const path of ["features/", "compare/", ...["slack", "mattermost", "rocket-chat", "chatto", "zulip"].map((slug) => `compare/${slug}/`)]) {
  assert.ok(html.has(path + "index.html"), `Missing first-render HTML for /${path}`);
  assert.ok(llms.includes(`(${origin}/${path})`), `Missing crawler link to /${path}`);
}
for (const title of ["Team chat features", "Compare team chat platforms", "Super Simple Chat vs Slack", "Super Simple Chat vs Mattermost", "Super Simple Chat vs Rocket.Chat", "Super Simple Chat vs Chatto", "Super Simple Chat vs Zulip"]) {
  assert.ok(fullText.includes(`## ${title}\n`), `Missing crawler text for ${title}`);
}
assert.match(llms, /https:\/\/supersimple\.chat\/benchmarks\//);
assert.match(fullText, /Native iOS and Android apps are on the roadmap/);
assert.match(fullText, /## Production configuration/);
assert.match(fullText, /## Data processing agreement/);
assert.ok(llms.includes(signup));
assert.ok(fullText.includes(signup));
const pricingText = await readFile(new URL("pricing.md", root), "utf8");
for (const document of [pricingText, html.get("pricing/index.html"), fullText]) {
  assert.match(document, /Free hosted workspaces for your own team are planned/);
}
for (const document of [html.get("docs/configure/index.html"), llms, fullText]) {
  assert.match(document, /S3-compatible/);
  assert.match(document, /RustFS.*MinIO/);
}
assert.equal(await readFile(new URL("llm.txt", root), "utf8"), llms);
assert.equal(await readFile(new URL("llm-full.txt", root), "utf8"), fullText);
const benchmark = html.get("benchmarks/index.html");
assert.match(benchmark, /<meter /);
const measurement = JSON.parse(await readFile(new URL("benchmarks/workspace.json", root), "utf8"));
const measuredRelease = measurement.release;
assert.match(measuredRelease, /^v\d+\.\d+\.\d+$/);
assert.ok(benchmark.includes(`Published results · ${measuredRelease}`));
assert.ok(homepage.includes(`Measured on ${measuredRelease}.`));
assert.ok(benchmark.includes(`<strong>${Math.round(measurement.latencies.timeline_json.p95_ms)} <small>ms</small></strong>`));
for (const kib of [measurement.memory_kib.after_owner_setup.VmRSS, measurement.memory_after_workload_kib.VmHWM]) {
  const mib = (kib / 1024).toFixed(1);
  assert.ok(homepage.includes(`<dd>${mib} <small>MiB</small></dd>`));
}
for (const quantity of [measurement.fixture.users, measurement.fixture.messages]) {
  assert.ok(homepage.includes(quantity.toLocaleString("en-US")));
}
assert.equal((benchmark.match(/<figure class="chart">/g) ?? []).length, 3);
for (const [key, name] of [["workspace", "benchmark"], ["writes", "write-benchmark"]]) {
  const original = await readFile(new URL(`../docs/${name}.json`, import.meta.url));
  assert.ok(original.equals(await readFile(new URL(`benchmarks/${key}.json`, root))));
}
console.log(`Checked ${html.size} pages, links, metadata, previews, benchmark data, crawler files, shared logo, and installer.`);
