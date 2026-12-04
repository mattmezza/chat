const SHELL = "relay-shell-v1";
const files = [
  "/offline",
  "/manifest.webmanifest",
  "/assets/app.css",
  "/assets/htmx.js",
  "/assets/alpine.js",
  "/assets/relay/theme.js",
  "/assets/relay/app.js",
  "/assets/relay/panels.js",
  "/assets/relay/meeting.js",
  "/assets/relay/register.js",
  "/assets/relay/login.js",
  "/assets/relay/icon-192.png",
  "/assets/relay/icon-512.png",
  "/assets/relay/inter.woff2",
  "/assets/relay/manrope.woff2",
  "/assets/relay/icons.woff2",
];
self.addEventListener("install", (event) =>
  event.waitUntil(
    caches
      .open(SHELL)
      .then((cache) => cache.addAll(files))
      .then(() => self.skipWaiting()),
  ),
);
self.addEventListener("activate", (event) =>
  event.waitUntil(
    caches
      .keys()
      .then((keys) =>
        Promise.all(
          keys
            .filter((key) => key.startsWith("relay-shell-") && key !== SHELL)
            .map((key) => caches.delete(key)),
        ),
      )
      .then(() => self.clients.claim()),
  ),
);
self.addEventListener("fetch", (event) => {
  const request = event.request;
  const url = new URL(request.url);
  if (request.method !== "GET" || url.origin !== self.location.origin) return;
  if (
    request.mode === "navigate" &&
    (url.pathname === "/" || url.pathname === "/login")
  ) {
    event.respondWith(fetch(request).catch(() => caches.match("/offline")));
  } else if (files.includes(url.pathname) && !url.search) {
    event.respondWith(
      (async () => {
        try {
          const response = await fetch(request);
          if (response.ok) {
            const cache = await caches.open(SHELL);
            await cache.put(request, response.clone());
          }
          return response;
        } catch {
          return (await caches.match(request)) || Response.error();
        }
      })(),
    );
  }
});
