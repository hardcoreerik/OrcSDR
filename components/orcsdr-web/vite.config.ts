import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';
import tailwindcss from '@tailwindcss/vite';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

// Anchored to this file, not to the working directory: the server is started from
// components/orcsdr-web and may be started from anywhere.
const HERE = path.dirname(fileURLToPath(import.meta.url));

export default defineConfig({
  root: path.join(HERE, 'web'),
  plugins: [react(), tailwindcss()],
  server: {
    hmr: false,
  },
  build: {
    outDir: path.join(HERE, 'dist'),
    emptyOutDir: true,
  },
});
