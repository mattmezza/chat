import assert from "node:assert/strict";
import { readFile, readdir, stat } from "node:fs/promises";
import { join } from "node:path";

const root = new URL("./dist/", import.meta.url);
const generated = await readdir(root, { recursive: true });
const html = new Map(await Promise.all(generated.filter((file) => file.endsWith(".html")).map(async (file) => [
  file, await readFile(new URL(file, root), "utf8"),
])));
const origin = "https://supersimple.chat";

for (const [file, page] of html) {
  assert.equal((page.match(/<h1(?:\s|>)/g) ?? []).length, 1, file);
  assert.match(page, /<meta name="description" content="[^"]+"/, file);
  if (file !== "404.html") {
    const path = "/" + file.slice(0, -"index.html".length);
    assert.ok(page.includes(`<link rel="canonical" href="${origin}${path}">`), file);
  }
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
      assert.ok(mail.searchParams.get("body")?.startsWith("Hi Matteo,"), `Missing email body in ${file}`);
    } else if (value.startsWith("/") || value.startsWith(origin + "/")) {
      const url = new URL(value, origin);
      const target = join(url.pathname.slice(1), url.pathname.endsWith("/") ? "index.html" : "");
      assert.ok((await stat(new URL(target, root))).isFile(), `Broken local link ${value} in ${file}`);
      if (url.hash) assert.ok(html.get(target)?.includes(`id="${url.hash.slice(1)}"`), `Missing ${value} in ${file}`);
    }
  }
}
const shippedInstaller = await readFile(new URL("install.sh", root));
const sourceInstaller = await readFile(new URL("../install.sh", import.meta.url));
assert.ok(shippedInstaller.equals(sourceInstaller), "The website must serve the current repository installer.");
assert.ok((await stat(new URL("media/social.jpg", root))).isFile(), "The social image is missing.");
console.log(`Checked ${html.size} pages, local links, email CTAs, social image, and installer.`);
