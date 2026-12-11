import { execFile } from 'node:child_process';
import { createHash } from 'node:crypto';
import { appendFile, mkdtemp, readdir, readFile, rename, rm, writeFile } from 'node:fs/promises';
import { basename, dirname, join } from 'node:path';
import { pathToFileURL } from 'node:url';
import { promisify } from 'node:util';
import { build } from 'esbuild';
import { compile } from 'svelte/compiler';

const [output, css, embedder, python, ...pythonArgs] = process.argv.slice(2);
if (!python) throw new Error('Usage: node pwa/build.mjs OUTPUT_C CSS EMBED_PY PYTHON');
const run = promisify(execFile);
const publicDirectory = 'pwa/public';
const publicPaths = new Map([
  ['manifest.webmanifest', '/manifest.webmanifest'],
  ['offline.html', '/offline'],
]);
const integrity = (bytes) => 'sha256-' + createHash('sha256').update(bytes).digest('base64');

function svelte(generate) {
  return {
    name: 'svelte',
    setup(builder) {
      builder.onLoad({ filter: /\.svelte$/ }, async ({ path }) => {
        const result = compile(await readFile(path, 'utf8'), {
          filename: path,
          generate,
          css: 'injected',
        });
        return { contents: result.js.code, resolveDir: dirname(path) };
      });
    },
  };
}

const options = {
  entryPoints: {
    workspace: 'pwa/src/workspace/main.js',
    auth: 'pwa/src/auth/main.js',
    markup: 'pwa/src/editor/markup.js',
    meeting: 'pwa/src/media/meeting.js',
    recorder: 'pwa/src/media/recorder.js',
    emoji: 'pwa/src/media/emoji.js',
    'code-highlight': 'pwa/src/editor/code-highlight.js',
  },
  bundle: true,
  splitting: true,
  chunkNames: 'chunk-[hash]',
  write: false,
  format: 'esm',
  conditions: ['browser'],
  platform: 'browser',
  target: 'es2022',
  external: ['/assets/chat/*'],
  minify: true,
  plugins: [svelte('client')],
};

async function renderOffline(temp) {
  const entry = join(temp, 'offline-render.mjs');
  await build({
    stdin: {
      contents: `import { render } from 'svelte/server';
import Offline from './pwa/src/offline/Offline.svelte';
export default render(Offline);`,
      resolveDir: process.cwd(),
    },
    bundle: true,
    outfile: entry,
    format: 'esm',
    platform: 'node',
    plugins: [svelte('server')],
  });
  const { default: { head, body } } = await import(pathToFileURL(entry));
  return `<!doctype html>\n<html lang="en">\n<head>${head}</head>\n<body class="offline-screen">${body}</body>\n</html>\n`;
}

const temp = await mkdtemp(join(dirname(output), '.pwa-'));
try {
  const version = (await readFile(join(dirname(output), 'pwa.version'), 'utf8')).trim();
  const releases = JSON.parse(await readFile(new URL('./src/release-notes.json', import.meta.url), 'utf8'));
  const notesFor = tag => Object.hasOwn(releases, tag) && releases[tag] ? { ...releases[tag], version: tag } : null;
  const release = notesFor(version);
  const releaseTag = /^v\d+\.\d+\.\d+$/;
  const compareTags = new Intl.Collator('en', { numeric: true }).compare;
  const changelogTag = Object.keys(releases)
    .filter(tag => releaseTag.test(tag) && releases[tag] && (!releaseTag.test(version) || compareTags(tag, version) <= 0))
    .sort(compareTags).at(-1);
  const [{ outputFiles }, offline] = await Promise.all([
    build({ ...options, outdir: temp, define: { PWA_CHANGELOG: JSON.stringify(release ?? notesFor(changelogTag)) } }),
    renderOffline(temp),
  ]);
  const publicNames = (await readdir(publicDirectory, { withFileTypes: true }))
    .filter(entry => entry.isFile() && !entry.name.startsWith('.') && entry.name !== 'sw.js')
    .map(entry => entry.name).sort();
  const assets = [
    ...outputFiles.map(file => ({ name: basename(file.path), contents: file.contents })),
    ...await Promise.all(publicNames.map(async name => ({ name, contents: await readFile(join(publicDirectory, name)) }))),
    { name: 'app.css', contents: await readFile(css) },
    { name: 'offline.html', contents: Buffer.from(offline) },
  ];
  // Hash the complete input graph before expanding its self-references.
  const buildHash = createHash('sha256').update(await readFile(new URL(import.meta.url)));
  const workerSource = await readFile(join(publicDirectory, 'sw.js'), 'utf8');
  const releaseJson = JSON.stringify(release);
  buildHash.update(workerSource).update('\0').update(version).update('\0').update(releaseJson);
  for (const asset of assets.slice().sort((a, b) => a.name.localeCompare(b.name, 'en')))
    buildHash.update(asset.name).update('\0').update(integrity(asset.contents)).update('\n');
  const buildId = buildHash.digest('hex').slice(0, 24);
  const prefix = '/assets/pwa/' + buildId + '/';
  const rewrite = text => text.replaceAll('/assets/chat/', prefix).replaceAll('/assets/app.css', prefix + 'app.css');
  const integrityByUrl = {};
  for (const asset of assets) {
    if (/\.(?:js|mjs|css|html|webmanifest)$/.test(asset.name))
      asset.contents = Buffer.from(rewrite(Buffer.from(asset.contents).toString()));
    const url = publicPaths.get(asset.name) || prefix + asset.name;
    integrityByUrl[url] = integrity(asset.contents);
    await writeFile(join(temp, asset.name), asset.contents);
  }
  const worker = rewrite(workerSource);
  const manifest = JSON.stringify(integrityByUrl, Object.keys(integrityByUrl).sort());
  const cacheVersion = createHash('sha256').update(manifest).update(worker).digest('hex').slice(0, 24);
  const workerPath = join(temp, 'sw.js');
  await writeFile(workerPath, `const SHELL = "supersimplechat-shell-${cacheVersion}";\nconst ASSET_INTEGRITY = ${manifest};\nconst PWA_BUILD = "${buildId}";\nconst PWA_RELEASE = ${rewrite(releaseJson)};\n${worker}`);
  const embedded = join(temp, 'chat.assets.c');
  await run(python, [...pythonArgs, embedder, embedded, '--assets', ...assets.map(asset => join(temp, asset.name)), workerPath]);
  await appendFile(embedded, `\nconst char app_asset_build[] = "${buildId}";\n`);
  await rename(embedded, output);
} finally {
  await rm(temp, { recursive: true, force: true });
}
