const dateField = (date) => {
  const local = new Date(date.getTime() - date.getTimezoneOffset() * 60000);
  return local.toISOString().slice(0, 16);
};

export function localDateTime(timestamp) {
  return dateField(new Date(timestamp * 1000));
}

export async function configurePush(api, enabled) {
  if (!("serviceWorker" in navigator) || !("PushManager" in window) || !("Notification" in window))
    throw Error("Push requires a supported browser. On iPhone or iPad, open Chat from your Home Screen.");
  if (enabled && await Notification.requestPermission() !== "granted")
    throw Error("Allow Chat notifications in your browser or device settings.");
  const registration = await navigator.serviceWorker.getRegistration();
  if (!registration?.active) throw Error("Reload Chat after its service worker finishes installing.");
  let sub = await registration.pushManager.getSubscription();
  if (!enabled) {
    if (sub) {
      await api("/notifications/push", { endpoint: sub.endpoint, remove: true });
      await sub.unsubscribe();
    }
    return;
  }
  const { key } = await api("/notifications/push");
  if (!key) throw Error("The Chat administrator has not configured Web Push.");
  const bytes = Uint8Array.from(atob(key.replaceAll("-", "+").replaceAll("_", "/") + "=".repeat((4 - key.length % 4) % 4)),
    (character) => character.charCodeAt(0));
  if (sub && new Uint8Array(sub.options.applicationServerKey).some((byte, i) => byte !== bytes[i])) {
    await api("/notifications/push", { endpoint: sub.endpoint, remove: true });
    await sub.unsubscribe();
    sub = null;
  }
  sub ||= await registration.pushManager.subscribe({ userVisibleOnly: true, applicationServerKey: bytes });
  await api("/notifications/push", sub.toJSON());
}

const mentions = new WeakMap();
export const forgetMentions = (field) => mentions.delete(field);
const mentionToken = /@\[([^\r\n]+?)\]\((?:user|group):\d+\)/gu;

export function restoreMentionPayload(field, body) {
  const picks = new Map();
  field.value = body.replace(mentionToken, (token, label) => {
    picks.set(label, token);
    return "@" + label;
  });
  mentions.set(field, picks);
}

export function mentionPayload(field, body = field.value) {
  const recorded = mentions.get(field);
  if (!recorded?.size) return body;
  const choices = [...recorded].sort(([left], [right]) => right.length - left.length);
  return body.replace(/`[^`\r\n]*`|(^|[\s([{])@([^@\r\n]{1,160})/gu, (text, prefix, label) => {
    if (label === undefined) return text;
    for (const [name, token] of choices) {
      if (label.startsWith(name) && (!label[name.length] || /[\s,.!?;:)\]}]/u.test(label[name.length])))
        return prefix + token + label.slice(name.length);
    }
    return text;
  });
}

export function bindMentions(field, region, load, current) {
  const menu = document.createElement("div");
  menu.className = "mention-menu";
  menu.hidden = true;
  menu.setAttribute("aria-label", "Mention suggestions");
  region.append(menu);
  let timer, request, from, active = -1;
  const close = () => {
    clearTimeout(timer);
    request?.abort();
    menu.hidden = true;
  };
  const choose = (button) => {
    const token = button.dataset.mention;
    const label = token.match(/^@\[(.*)\]\((?:user|group):\d+\)$/u)?.[1];
    if (label) {
      const picks = mentions.get(field) || new Map();
      picks.set(label, token);
      mentions.set(field, picks);
    }
    field.setRangeText((label ? "@" + label : token) + " ", from, field.selectionStart, "end");
    close();
    field.focus();
    field.dispatchEvent(new Event("input"));
    close();
  };
  menu.addEventListener("mousedown", (event) => event.preventDefault());
  menu.addEventListener("click", (event) => {
    const button = event.target.closest("[data-mention]");
    if (button) choose(button);
  });
  field.addEventListener("input", () => {
    close();
    const caret = field.selectionStart;
    const match = field.value.slice(0, caret).match(/(?:^|[\s([{])@([^@\r\n]{0,50})$/u);
    if (!match || /[.,!?;:)\]}]/u.test(match[1])) return;
    from = caret - match[1].length - 1;
    const scope = current();
    timer = setTimeout(async () => {
      const pending = new AbortController();
      request = pending;
      try {
        const view = await load(scope + "/mentions?" + new URLSearchParams({ q: match[1] }), pending.signal);
        if (!pending.signal.aborted && current() === scope && field.isConnected && field === document.activeElement) {
          active = -1;
          menu.replaceChildren(view);
          menu.hidden = !menu.firstElementChild;
        }
      } catch {}
    }, 150);
  });
  field.addEventListener("blur", () => setTimeout(close, 100));
  field.addEventListener("keydown", (event) => {
    if (menu.hidden) return;
    const buttons = [...menu.querySelectorAll("button")];
    if (event.key === "Escape") close();
    else if (event.key === "ArrowDown" || event.key === "ArrowUp") {
      event.preventDefault();
      active = (active + (event.key === "ArrowDown" ? 1 : -1) + buttons.length) % buttons.length;
      buttons.forEach((button, index) => button.classList.toggle("selected", index === active));
      buttons[active]?.scrollIntoView({ block: "nearest" });
    } else if ((event.key === "Enter" && active >= 0) || event.key === "Tab") {
      event.preventDefault();
      event.stopImmediatePropagation();
      choose(buttons[Math.max(active, 0)]);
    }
  }, true);
}
