import { execFile } from 'node:child_process';
import { createHash } from 'node:crypto';
import { mkdtemp, readdir, readFile, rename, rm, writeFile } from 'node:fs/promises';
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
  const [{ outputFiles }, offline] = await Promise.all([build({ ...options, outdir: temp }), renderOffline(temp)]);
  const generated = [...outputFiles, { path: join(temp, 'offline.html'), contents: offline }];
  const publicFiles = (await readdir(publicDirectory, { withFileTypes: true }))
    .filter((entry) => entry.isFile() && !entry.name.startsWith('.') && entry.name !== 'sw.js')
    .map((entry) => join(publicDirectory, entry.name))
    .sort();
  const [publicAssets, stylesheet, worker] = await Promise.all([
    Promise.all(publicFiles.map(async (path) => ({ path, contents: await readFile(path) }))),
    readFile(css),
    readFile(join(publicDirectory, 'sw.js'), 'utf8'),
  ]);
  const assets = [...generated, ...publicAssets];
  const integrityByUrl = Object.fromEntries(assets.map(({ path, contents }) => {
    const name = basename(path);
    return [publicPaths.get(name) || '/assets/chat/' + name, integrity(contents)];
  }));
  integrityByUrl['/assets/app.css'] = integrity(stylesheet);
  const manifest = JSON.stringify(integrityByUrl, Object.keys(integrityByUrl).sort());
  const cacheVersion = createHash('sha256').update(manifest).update(worker).digest('hex').slice(0, 24);
  const workerPath = join(temp, 'sw.js');
  await Promise.all([
    ...generated.map(({ path, contents }) => writeFile(path, contents)),
    writeFile(workerPath, `const SHELL = "supersimplechat-shell-${cacheVersion}";\nconst ASSET_INTEGRITY = ${manifest};\n${worker}`),
  ]);
  const embedded = join(temp, 'chat.assets.c');
  await run(python, [...pythonArgs, embedder, embedded, '--assets', ...assets.map((asset) => asset.path), workerPath]);
  await rename(embedded, output);
} finally {
  await rm(temp, { recursive: true, force: true });
}
