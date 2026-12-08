const SHELL = "supersimplechat-shell-v7";
const appPath = /^\/app\/[a-f0-9]{10}(?:\/|$)/;
const files = [
  "/offline",
  "/manifest.webmanifest",
  "/assets/app.css",
  "/assets/htmx.js",
  "/assets/alpine.js",
  "/assets/chat/theme.js",
  "/assets/chat/app.js?v=23",
  "/assets/chat/reactions.js",
  "/assets/chat/live.js?v=3",
  "/assets/chat/layout.js?v=3",
  "/assets/chat/panels.js?v=14",
  "/assets/chat/markup.js?v=16",
  "/assets/chat/recorder.js?v=1",
  "/assets/chat/code-highlight.js?v=13",
  "/assets/chat/navigation.js",
  "/assets/chat/account.js?v=4",
  "/assets/chat/meeting.js?v=8",
  "/assets/chat/emoji.js",
  "/assets/chat/emoji-catalog.json",
  "/assets/chat/geist.woff2",
  "/assets/chat/geist-mono.woff2",
  "/assets/chat/register.js",
  "/assets/chat/login.css",
  "/assets/chat/login.js?v=2",
  "/assets/chat/icon-192.png",
  "/assets/chat/notification-badge.png",
  "/assets/chat/icon-512.png",
  "/assets/chat/icon-maskable.png",
  "/assets/chat/brand-mark.png",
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
            .filter((key) => (key.startsWith("supersimplechat-shell-") || key.startsWith("chat-shell-") || key.startsWith("relay-shell-")) && key !== SHELL)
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
    (url.pathname === "/" || url.pathname === "/login" || appPath.test(url.pathname))
  ) {
    event.respondWith(fetch(request).catch(() => caches.match("/offline")));
  } else if (files.includes(url.pathname + url.search)) {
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

self.addEventListener("push", (event) => {
  const data = event.data?.json() || {};
  const count = Number(data.count) || 0;
  event.waitUntil(Promise.all([
    self.registration.showNotification(data.title || "Super Simple Chat", {
      body: data.body || "You have unread activity.",
      icon: "/assets/chat/icon-192.png", badge: "/assets/chat/notification-badge.png",
      tag: "chat-activity", renotify: false, data: { workspace: data.workspace },
    }),
    count && self.navigator.setAppBadge ? self.navigator.setAppBadge(count).catch(() => {}) : Promise.resolve(),
  ]));
});
self.addEventListener("notificationclick", (event) => {
  event.notification.close();
  const workspace = event.notification.data?.workspace;
  const url = new URL(/^[a-f0-9]{10}$/.test(workspace) ? `/app/${workspace}/activity` : "/?view=activity", self.location.origin).href;
  event.waitUntil((async () => {
    for (const client of await self.clients.matchAll({ type: "window", includeUncontrolled: true })) {
      const existing = new URL(client.url);
      if (existing.origin === self.location.origin && (existing.pathname === "/" || appPath.test(existing.pathname))) {
        client.postMessage({ type: "chat-open-activity", workspace });
        return client.focus();
      }
    }
    return self.clients.openWindow(url);
  })());
});
