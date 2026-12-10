import { readFile } from 'node:fs/promises';
import { dirname } from 'node:path';
import { build } from 'esbuild';
import { compile } from 'svelte/compiler';

const outdir = process.argv[2];
if (!outdir) throw new Error('Usage: node pwa/build.mjs OUTPUT_DIRECTORY');

await build({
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
  format: 'esm',
  conditions: ['browser'],
  platform: 'browser',
  target: 'es2022',
  external: ['/assets/chat/*'],
  minify: true,
  outdir,
  plugins: [{
    name: 'svelte',
    setup(builder) {
      builder.onLoad({ filter: /\.svelte$/ }, async ({ path }) => {
        const result = compile(await readFile(path, 'utf8'), {
          filename: path,
          generate: 'client',
          css: 'injected',
        });
        return { contents: result.js.code, resolveDir: dirname(path) };
      });
    },
  }],
});
