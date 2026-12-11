const appPath = /^\/app\/[a-f0-9]{10}(?:\/|$)/;
const immutablePath = /^\/assets\/pwa\/[a-f0-9]{24}\//;
const cached = (path) => caches.match(path, { cacheName: SHELL });

async function publicAsset(url) {
  const response = await fetch(url, {
    cache: immutablePath.test(url) ? "default" : "no-cache",
    credentials: "omit", redirect: "error", integrity: ASSET_INTEGRITY[url],
  });
  if (!response.ok || /\b(?:private|no-store)\b/i.test(response.headers.get("Cache-Control") || ""))
    throw Error(`Unable to cache public asset ${url}`);
  return response;
}

async function installShell() {
  // Everything beyond the offline screen can be fetched and cached when used.
  const urls = ["/offline", "/assets/app.css", "/assets/chat/theme.js", "/assets/chat/brand-mark.png"];
  const assets = await Promise.all(urls.map(async url => [url, await publicAsset(url)]));
  const cache = await caches.open(SHELL);
  try {
    await Promise.all(assets.map(([url, response]) => cache.put(url, response)));
  } catch (error) {
    await caches.delete(SHELL);
    throw error;
  }
}

self.addEventListener("install", (event) => event.waitUntil(installShell()));
self.addEventListener("message", (event) => {
  if (event.data?.type === "chat-check-build")
    event.source?.postMessage({ type: "chat-worker-build", build: PWA_BUILD, release: PWA_RELEASE });
  if (event.data?.type === "chat-activate-update") event.waitUntil(self.skipWaiting());
});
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
    if (immutablePath.test(url.pathname))
      event.respondWith((async () => {
        const hit = await cached(url.pathname);
        if (hit) return hit;
        const response = await publicAsset(url.pathname);
        const cache = await caches.open(SHELL);
        await cache.put(url.pathname, response.clone());
        return response;
      })());
    else
      event.respondWith(fetch(request).catch(async () => await cached(url.pathname) || Response.error()));
  }
});

const notificationIcons = {
  icon: "/assets/chat/icon-192.png", badge: "/assets/chat/notification-badge.png",
};

self.addEventListener("push", (event) => {
  const data = event.data?.json() || {};
  if (data.test === true) {
    event.waitUntil(self.registration.showNotification(data.title, {
      ...notificationIcons, body: data.body, tag: "chat-push-test",
      data: { test: true },
    }));
    return;
  }
  const count = Number(data.count) || 0;
  const canReply = data.reply === true && Number.isSafeInteger(data.activity) && data.activity > 0 &&
    self.Notification?.maxActions > 0 && self.NotificationEvent && "reply" in self.NotificationEvent.prototype;
  const replyNonce = canReply ? `push-${crypto.randomUUID()}` : undefined;
  event.waitUntil(Promise.all([
    self.registration.showNotification(data.title || "Super Simple Chat", {
      ...notificationIcons,
      body: data.body || "You have unread activity.",
      tag: "chat-activity", renotify: false,
      actions: canReply ? [{ action: "reply", type: "text", title: "Reply in thread" }] : [],
      data: { workspace: data.workspace, activity: data.activity, replyNonce },
    }),
    count && self.navigator.setAppBadge ? self.navigator.setAppBadge(count).catch(() => {}) : Promise.resolve(),
  ]));
});

async function sendNotificationReply({ workspace, activity, replyNonce }, body) {
  const url = `/notifications/push/reply/${activity}`;
  const request = { credentials: "same-origin", cache: "no-store", redirect: "error" };
  try {
    const session = await fetch(url, request);
    if (!session.ok) throw Error("Reply unavailable");
    const { csrf } = await session.json();
    const sent = await fetch(url, {
      ...request,
      method: "POST",
      headers: { "Content-Type": "application/json", "X-CSRF-Token": csrf },
      body: JSON.stringify({ body, nonce: replyNonce }),
    });
    if (!sent.ok) throw Error("Reply unavailable");
  } catch {
    await self.registration.showNotification("Couldn’t confirm your reply", {
      ...notificationIcons,
      body: "Open Activity to check the conversation.",
      tag: "chat-reply-failed", data: { workspace },
    });
  }
}

self.addEventListener("notificationclick", (event) => {
  event.notification.close();
  const data = event.notification.data;
  if (event.action === "reply" && data?.replyNonce && typeof event.reply === "string" && event.reply.trim()) {
    event.waitUntil(sendNotificationReply(data, event.reply.trim()));
    return;
  }
  const workspace = data?.workspace;
  const url = new URL(/^[a-f0-9]{10}$/.test(workspace) ? `/app/${workspace}/activity` : "/?view=activity", self.location.origin).href;
  event.waitUntil((async () => {
    for (const client of await self.clients.matchAll({ type: "window", includeUncontrolled: true })) {
      const existing = new URL(client.url);
      if (existing.origin === self.location.origin && (existing.pathname === "/" || appPath.test(existing.pathname))) {
        if (!data?.test) client.postMessage({ type: "chat-open-activity", workspace });
        return client.focus();
      }
    }
    return self.clients.openWindow(data?.test ? "/" : url);
  })());
});
