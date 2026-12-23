// SPDX-License-Identifier: MPL-2.0
import { defineConfig, type Plugin } from "vite";
import react from "@vitejs/plugin-react";

/** The reverse proxy of `make dev`, with the backend and the downloads behind it. */
const server = "http://127.0.0.1:8080";
/**
 * Forwarding to it keeps the browser's `Host` (Vite's shorthand would change it), which the
 * backend checks against the `Origin` of every change.
 */
const proxy = { target: server, changeOrigin: false };
/** The values the server fills into `index.html`: meta tag names and their placeholders. */
const filled = [["entrylens-title", "%ENTRYLENS_TITLE%"]];

/**
 * In development, fills in the site's name like the server does, taken from the page the running
 * backend serves.
 */
function serverValues(): Plugin {
  return {
    name: "entrylens-values",
    apply: "serve",
    async transformIndexHtml(html) {
      try {
        const page = await (await fetch(`${server}/`)).text();
        for (const [name, placeholder] of filled) {
          const value = new RegExp(
            `<meta name="${name}" content="([^"]*)"`,
          ).exec(page)?.[1];
          if (value && value !== placeholder)
            html = html.replaceAll(placeholder, value);
        }
        return html;
      } catch {
        return html;
      }
    },
  };
}

export default defineConfig({
  plugins: [react(), serverValues()],
  // Served from the LAN and cached by browsers; one bundle is fine.
  build: { chunkSizeWarningLimit: 2000 },
  server: {
    // Reachable from the LAN; it forwards all but the frontend.
    host: true,
    proxy: {
      "/api": proxy,
      "/livez": proxy,
      "/readyz": proxy,
      "/app/": proxy,
      "/firmware/": proxy,
    },
  },
});
