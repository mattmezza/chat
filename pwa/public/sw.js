const appPath = /^\/app\/[a-f0-9]{10}(?:\/|$)/;
const chunkPath = /^\/assets\/chat\/chunk-[A-Z0-9]+\.js$/;
const cached = (path) => caches.match(path, { cacheName: SHELL });

async function installShell() {
  const assets = await Promise.all(Object.entries(ASSET_INTEGRITY).map(async ([url, integrity]) => {
    const response = await fetch(url, { cache: "no-store", credentials: "omit", redirect: "error", integrity });
    if (!response.ok || /\b(?:private|no-store)\b/i.test(response.headers.get("Cache-Control") || ""))
      throw Error(`Unable to cache public asset ${url}`);
    return [url, response];
  }));
  const cache = await caches.open(SHELL);
  try {
    await Promise.all(assets.map(([url, response]) => cache.put(url, response)));
  } catch (error) {
    await caches.delete(SHELL);
    throw error;
  }
}

self.addEventListener("install", (event) => event.waitUntil(installShell()));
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
    event.respondWith(fetch(request).catch(async () => await cached("/offline") || Response.error()));
  } else if (Object.hasOwn(ASSET_INTEGRITY, url.pathname)) {
    // Chunk names identify their contents. Stable URLs check the server for updates.
    if (chunkPath.test(url.pathname))
      event.respondWith(cached(url.pathname).then((response) => response || fetch(request)));
    else
      event.respondWith(fetch(request).catch(async () => await cached(url.pathname) || Response.error()));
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
