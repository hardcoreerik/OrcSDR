// Bundles the server (server.ts and everything it imports, express and ws
// included) into one ESM file, so a release package needs only `node` and no
// node_modules. The UI is built separately by `vite build` into dist/.
//
//   node tools/bundle-server.mjs [outdir]     (default: build/app)

import { build } from 'esbuild';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, '..');
const outdir = path.resolve(process.argv[2] ?? path.join(root, 'build', 'app'));

await build({
  entryPoints: [path.join(root, 'server.ts')],
  outfile: path.join(outdir, 'server.mjs'),
  bundle: true,
  platform: 'node',
  format: 'esm',
  target: 'node22',
  // vite is only imported in development mode; a package always runs production.
  external: ['vite'],
  // Some CommonJS dependencies call require(); give the ESM bundle one.
  banner: {
    js: [
      "import { createRequire as __orcCreateRequire } from 'node:module';",
      'const require = __orcCreateRequire(import.meta.url);',
      "process.env.NODE_ENV = process.env.NODE_ENV || 'production';",
    ].join('\n'),
  },
  legalComments: 'linked',
  logLevel: 'warning',
});
console.log(`bundled ${path.relative(process.cwd(), path.join(outdir, 'server.mjs'))}`);
