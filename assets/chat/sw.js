const SHELL = "chat-shell-v2";
const files = [
  "/offline",
  "/manifest.webmanifest",
  "/assets/app.css",
  "/assets/htmx.js",
  "/assets/alpine.js",
  "/assets/chat/theme.js",
  "/assets/chat/app.js",
  "/assets/chat/layout.js",
  "/assets/chat/panels.js",
  "/assets/chat/meeting.js",
  "/assets/chat/register.js",
  "/assets/chat/login.js",
  "/assets/chat/icon-192.png",
  "/assets/chat/icon-512.png",
  "/assets/chat/inter.woff2",
  "/assets/chat/manrope.woff2",
  "/assets/chat/icons.woff2",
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
            .filter((key) => (key.startsWith("chat-shell-") || key.startsWith("relay-shell-")) && key !== SHELL)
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
