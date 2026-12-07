import { copyFile, readFile } from "node:fs/promises";
import { chromium } from "playwright";
import { escape } from "./site.mjs";

const file = (name) => new URL(name, import.meta.url);
const encoded = async (name, type) => `data:${type};base64,${(await readFile(file(name))).toString("base64")}`;
const [font, mono, logo, background, desktop, mobile, report] = await Promise.all([
  encoded("static/assets/geist.woff2", "font/woff2"),
  encoded("static/assets/geist-mono.woff2", "font/woff2"),
  encoded("../assets/chat/brand-mark.png", "image/png"),
  encoded("static/media/blue-studio.webp", "image/webp"),
  encoded("static/media/desktop.webp", "image/webp"),
  encoded("static/media/mobile.webp", "image/webp"),
  readFile(file("../docs/benchmark.json"), "utf8").then(JSON.parse),
]);
const format = new Intl.NumberFormat("en-US");
const { fixture, memory_after_workload_kib: memory } = report;
const mark = `<header><img src="${logo}" width="42" height="42" alt="">Super Simple Chat</header>`;
const snapshot = (title, details, artwork) => `<!doctype html><html lang="en"><meta charset="utf-8">
<style>
@font-face { font-family: Geist; src: url(${font}); font-weight: 100 900; }
@font-face { font-family: 'Geist Mono'; src: url(${mono}); font-weight: 100 900; }
* { box-sizing: border-box; }
body { width: 1200px; height: 630px; margin: 0; overflow: hidden; color: #f0f6ff; background: #132849; font: 25px Geist,sans-serif; }
body::before { content: ""; position: absolute; inset: 0; background: linear-gradient(90deg,#0d1b36 4%,#0d1b36f0 35%,transparent 88%),url(${background}) center / cover; }
main { position: relative; padding: 48px 58px; }
header { display: flex; align-items: center; gap: 12px; font-size: 25px; font-weight: 650; }
h1 { width: 480px; margin: 89px 0 20px; font-size: 63px; font-weight: 655; letter-spacing: -.055em; line-height: 1.02; }
p { max-width: 400px; color: #cad8ef; line-height: 1.45; margin: 0; }
footer { position: absolute; top: 555px; color: #bfd4ff; font: 18px 'Geist Mono',monospace; }
.desktop, .phone { position: absolute; border: 1px solid #97add28c; border-radius: 13px; box-shadow: 0 25px 43px #061322b5; }
.desktop { width: 614px; top: 145px; left: 538px; transform: rotate(-3deg); }
.phone { width: 151px; top: 229px; left: 1000px; border: 5px solid #132849; border-radius: 21px; transform: rotate(7deg); }
.numbers { position: absolute; width: 484px; top: 138px; left: 656px; display: grid; gap: 14px; }
.stat { display: flex; justify-content: space-between; align-items: center; gap: 12px; border: 1px solid #7799d387; border-radius: 13px; padding: 17px 21px; background: #12264bed; font-size: 21px; }
.stat strong { color: #d2e1ff; font: 610 37px 'Geist Mono',monospace; letter-spacing: -.07em; }
</style>
<main>${mark}<h1>${escape(title)}</h1><p>${escape(details)}</p>${artwork}<footer>supersimple.chat</footer></main></html>`;

const stats = [
  ["Peak RAM (MiB)", (memory.VmHWM / 1024).toFixed(1)],
  ["Members", format.format(fixture.users)],
  ["Messages", format.format(fixture.messages)],
];
const cards = [
  ["social", snapshot("Team chat you can keep.", "Free, open-source messaging for the server you choose.",
    `<img class="desktop" src="${desktop}" alt=""><img class="phone" src="${mobile}" alt="">`)],
  ["benchmark-social", snapshot("Performance benchmarks", "Memory, response times, and dedicated workspace databases.",
    `<div class="numbers">${stats.map(([label, value]) => `<div class="stat"><span>${label}</span><strong>${value}</strong></div>`).join("")}</div>`)],
];

const browser = await chromium.launch({ channel: "chromium" });
try {
  const page = await browser.newPage({ viewport: { width: 1200, height: 630 } });
  for (const [name, content] of cards) {
    await page.setContent(content);
    await page.evaluate(() => document.fonts.ready);
    await page.screenshot({ path: file(`static/media/${name}.jpg`).pathname, type: "jpeg", quality: 91 });
  }
} finally {
  await browser.close();
}
await copyFile(file("static/media/social.jpg"), file("../assets/chat/social-preview.jpg"));
await copyFile(file("static/media/social.jpg"), file("../docs/media/banner.jpg"));
