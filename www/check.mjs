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

for (const [file, page] of html) {
  assert.equal((page.match(/<h1(?:\s|>)/g) ?? []).length, 1, file);
  assert.match(page, /<meta name="description" content="[^"]+"/, file);
  for (const container of ["div", "details"]) {
    const name = container === "div" ? "header-actions" : "mobile-menu";
    const navigation = page.match(new RegExp(`<${container} class="${name}">.*?</${container}>`, "s"))?.[0];
    assert.ok(navigation?.includes('href="https://app.supersimple.chat"'), `Missing app link in ${name} on ${file}`);
  }
  if (file !== "404.html") {
    const path = "/" + file.slice(0, -"index.html".length);
    assert.ok(page.includes(`<link rel="canonical" href="${origin}${path}">`), file);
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
assert.match(html.get("index.html"), /href="https:\/\/app\.supersimple\.chat\/login\?join=d6311514e6"[^>]*>Try the demo/);
assert.ok(html.get("index.html").includes(`"softwareVersion":"${version}"`));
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
assert.match(llms, /https:\/\/supersimple\.chat\/benchmarks\//);
assert.match(fullText, /Native iOS and Android apps are on the roadmap/);
assert.match(fullText, /## Production configuration/);
assert.match(fullText, /## Data processing agreement/);
assert.equal(await readFile(new URL("llm.txt", root), "utf8"), llms);
assert.equal(await readFile(new URL("llm-full.txt", root), "utf8"), fullText);
const benchmark = html.get("benchmarks/index.html");
assert.match(benchmark, /<meter /);
assert.ok(benchmark.includes("Published results · v0.9.0"));
assert.equal((benchmark.match(/<figure class="chart">/g) ?? []).length, 3);
for (const [key, name] of [["workspace", "benchmark"], ["writes", "write-benchmark"]]) {
  const original = await readFile(new URL(`../docs/${name}.json`, import.meta.url));
  assert.ok(original.equals(await readFile(new URL(`benchmarks/${key}.json`, root))));
}
console.log(`Checked ${html.size} pages, links, emails, previews, benchmark data, crawler files, shared logo, and installer.`);
