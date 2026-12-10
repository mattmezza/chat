import { flushSync, mount, unmount } from "svelte";
import Suggestions from "./Suggestions.svelte";
import { mapOutsideCode, markupInCode, markupInput, markupSelection, replaceMarkup } from "/assets/chat/markup.js?v=16";

const dateField = (date) => {
  const local = new Date(date.getTime() - date.getTimezoneOffset() * 60000);
  return local.toISOString().slice(0, 16);
};

export function localDateTime(timestamp) {
  return dateField(new Date(timestamp * 1000));
}

export async function preparePush(api) {
  if (!("serviceWorker" in navigator) || !("PushManager" in window) || !("Notification" in window))
    throw Error("Push requires a supported browser. On iPhone or iPad, open Super Simple Chat from your Home Screen.");
  const [registration, { key }] = await Promise.all([navigator.serviceWorker.getRegistration(), api("/notifications/push")]);
  if (!registration?.active) throw Error("Reload Super Simple Chat after its service worker finishes installing.");
  const subscription = await registration.pushManager.getSubscription();
  const bytes = key ? Uint8Array.from(atob(key.replaceAll("-", "+").replaceAll("_", "/") + "=".repeat((4 - key.length % 4) % 4)),
    (character) => character.charCodeAt(0)) : null;
  return { manager: registration.pushManager, bytes, subscription };
}

export async function configurePush(api, enabled, device) {
  const { manager, bytes, subscription } = device;
  if (!enabled) {
    if (subscription) {
      await api("/notifications/push", { endpoint: subscription.endpoint, remove: true });
      await subscription.unsubscribe();
      device.subscription = null;
    }
    return;
  }
  if (!bytes) throw Error("The Super Simple Chat administrator has not configured Web Push.");
  if (Notification.permission === "denied")
    throw Error("Allow Super Simple Chat notifications in your browser or device settings.");
  const existingKey = subscription && new Uint8Array(subscription.options.applicationServerKey);
  if (existingKey && (existingKey.length !== bytes.length || existingKey.some((byte, i) => byte !== bytes[i]))) {
    await configurePush(api, false, device);
    throw Error("This server has a new push key. Select Enable push here again to reconnect this device.");
  }
  // Safari requires subscribe() to be called directly from the user gesture.
  device.subscription = subscription ?? await manager.subscribe({ userVisibleOnly: true, applicationServerKey: bytes });
  await api("/notifications/push", device.subscription.toJSON());
}

const mentions = new WeakMap();
export const forgetMentions = (field) => mentions.delete(field);
const mentionToken = /@\[([^\r\n]+?)\]\((?:user|group):\d+\)/gu;

export function restoreMentionPayload(field, body) {
  const picks = new Map();
  field.value = mapOutsideCode(body, prose => prose.replace(mentionToken, (token, label) => {
    picks.set(label, token);
    return "@" + label;
  }));
  mentions.set(field, picks);
}

export function mentionPayload(field, body = field.value) {
  const recorded = mentions.get(field);
  if (!recorded?.size) return body;
  const choices = [...recorded].sort(([left], [right]) => right.length - left.length);
  return mapOutsideCode(body, prose => prose.replace(/(^|[\s([{])@([^@\r\n]{1,160})/gu, (text, prefix, label) => {
    for (const [name, token] of choices) {
      if (label.startsWith(name) && (!label[name.length] || /[\s,.!?;:)\]}]/u.test(label[name.length])))
        return prefix + token + label.slice(name.length);
    }
    return text;
  }));
}

export function bindMentions(field, region, load, current) {
  const input = markupInput(field);
  const menu = document.createElement("div");
  menu.className = "mention-menu";
  menu.hidden = true;
  menu.setAttribute("aria-label", "Mention suggestions");
  region.append(menu);
  let timer, request, from, suggestions, active = -1;
  const close = () => {
    clearTimeout(timer);
    request?.abort();
    menu.hidden = true;
  };
  const choose = (button) => {
    if (!button) return;
    const token = button.dataset.mention;
    const label = token.match(/^@\[(.*)\]\((?:user|group):\d+\)$/u)?.[1];
    const end = markupSelection(field)[0];
    const insert = (label ? "@" + label : token) + " ";
    if (field.maxLength >= 0 && field.value.length - (end - from) + insert.length > field.maxLength)
      return close();
    if (label) {
      const picks = mentions.get(field) || new Map();
      picks.set(label, token);
      mentions.set(field, picks);
    }
    replaceMarkup(field, insert, from, end);
    close();
  };
  menu.addEventListener("mousedown", (event) => event.preventDefault());
  menu.addEventListener("click", (event) => {
    const button = event.target.closest("[data-mention]");
    if (button) choose(button);
  });
  field.addEventListener("input", () => {
    close();
    const [caret] = markupSelection(field);
    if (markupInCode(field, caret)) return;
    const match = field.value.slice(0, caret).match(/(?:^|[\s([{])@([^@\r\n]{0,50})$/u);
    if (!match || /[.,!?;:)\]}]/u.test(match[1])) return;
    from = caret - match[1].length - 1;
    const scope = current();
    timer = setTimeout(async () => {
      const pending = new AbortController();
      request = pending;
      try {
        const choices = await load(scope + "/mentions?" + new URLSearchParams({ q: match[1], data: "1" }),
          undefined, { signal: pending.signal });
        if (!pending.signal.aborted && current() === scope && input === document.activeElement) {
          active = -1;
          if (suggestions) void unmount(suggestions);
          suggestions = flushSync(() => mount(Suggestions, { target: menu, props: { choices } }));
          menu.hidden = !choices.length;
        }
      } catch {}
    }, 150);
  });
  input.addEventListener("blur", () => setTimeout(close, 100));
  input.addEventListener("keydown", (event) => {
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
  return () => {
    close();
    if (suggestions) void unmount(suggestions);
    menu.remove();
  };
}
