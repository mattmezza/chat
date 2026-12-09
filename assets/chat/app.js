import htmx from "/assets/htmx.js";
import { createPanels } from "/assets/chat/panels.js?v=15";
import { bindMentions, configurePush, forgetMentions, localDateTime, mentionPayload, preparePush, restoreMentionPayload } from "/assets/chat/account.js?v=4";
import { resizePanels } from "/assets/chat/layout.js?v=3";
import { liveUpdates } from "/assets/chat/live.js?v=3";
import { readLocation, returnLocation, screenLocation } from "/assets/chat/navigation.js";
import {
  bindMarkup, destroyMarkup, formatMarkup, highlightBlocks, markupInput, markupLineBreak,
  markupSelection, previewMessageMarkup, replaceMarkup, setMarkupPlaceholder, syncMarkup,
} from "/assets/chat/markup.js?v=16";
import { recordClip } from "/assets/chat/recorder.js?v=1";
import { createReactions } from "/assets/chat/reactions.js";

const $ = (selector, root = document) => root.querySelector(selector);
const csrf = $("meta[name=csrf-token]").content;
const esc = (value) =>
  String(value ?? "").replace(
    /[&<>"']/g,
    (char) =>
      ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[
        char
      ],
  );
const icon = (name) => `<i class="icon i-${name}" aria-hidden="true"></i>`;
const avatar = ({ initials, color, name, id, avatar_user, avatar_version, profile_ws } = {}, presence = false) => {
  const style = [
    "lavender",
    "pink",
    "violet",
    "teal",
    "peach",
    "blue",
    "green",
  ].includes(color)
    ? color
    : "lavender";
  const user = Number(avatar_user || id), version = Number(avatar_version), ws = Number(profile_ws);
  const inside = user > 0 && version > 0
    ? `<img src="${ws > 0 ? "/w/" + ws : ""}/avatars/${user}?v=${version}" alt="" loading="lazy">`
    : esc(initials || "?");
  return `<span class="avatar-wrap"><span class="avatar ${style}" title="${esc(name)}">${inside}</span>${presence ? '<span class="presence-indicator"></span>' : ""}</span>`;
};
const chat = $("#conversation");
const grid = $("#body-grid");
const detailsBody = $("#drawer-body");
const threadScroll = () => $(".thread-reader",detailsBody);
const scroller = $("#chat-scroll");
const mobileThread = matchMedia("(max-width: 620px), (max-width: 920px) and (pointer: coarse)");
const touchKeyboard = matchMedia("(pointer: coarse)");
const timeline = $("#timeline");
const composer = $("#message-body");
const dialog = $("#dialog");
const dialogBody = $("#dialog-body");
const attachmentViewer = $("#attachment-viewer");
const local = {
  get(key, fallback = "") {
    try {
      return localStorage.getItem(key) ?? fallback;
    } catch {
      return fallback;
    }
  },
  set(key, value) {
    try {
      localStorage.setItem(key, value);
    } catch {}
  },
  remove(key) {
    try {
      localStorage.removeItem(key);
    } catch {}
  },
};
const state = {
  workspace: 0,
  channel: 0,
  thread: 0,
  quote: null,
  editing: 0,
  data: null,
  canManageChannel: false,
  view: "chat",
  timelineVersion: null,
};
const preferenceScope = () => `${state.data?.me.id || 0}-${state.workspace}`;
const drawerPreference = () => "chat-drawer-" + preferenceScope();
const fitPanels = resizePanels(grid, local, preferenceScope);
const isAdmin = () => ["owner", "admin"].includes(state.data?.role);
const workspace = () =>
  state.data?.workspaces?.find((w) => w.id === state.workspace);
const selected = () =>
  state.data?.channels?.find((c) => c.id === state.channel);
const path = (channel = state.channel, ws = state.workspace) =>
  `/w/${ws}/c/${channel}`;
const workspacePath = () => `/w/${state.workspace}`;
const onlineLabel = $("#network");
const recentLimit = 12;
const recentKey = () => `chat-recent-${state.data.me.id}`;
let toastTimer, installPrompt, focused, refreshTask, viewEpoch = 0;
let selectedGeneration = 0,
  workspaceNavigation = 0;
let initialized = false;
let modalOptions = {};
let sidebarSignature, sidebarRequest, detailRequest, channelFragments;
let scheduleVersion, scheduleRequest;
let updateTarget, updateCursor, pendingUpdate, applyingUpdate = false, catchingUp = false;
const live = liveUpdates(queueUpdate, checkUpdates, updateTyping);

async function api(url, data, options = {}) {
  const method = options.method || (data === undefined ? "GET" : "POST");
  const headers = new Headers(options.headers);
  if (method !== "GET" && method !== "HEAD") headers.set("X-CSRF-Token", csrf);
  const raw = data instanceof Blob,
    form = data instanceof FormData;
  if (data !== undefined && !form)
    headers.set(
      "Content-Type",
      raw ? data.type || "application/octet-stream" : "application/json",
    );
  const response = await fetch(url, {
    method,
    headers,
    body:
      data === undefined
        ? undefined
        : raw || form
          ? data
          : JSON.stringify(data),
    signal: options.signal,
    keepalive: options.keepalive || false,
  });
  if (response.status === 204) return {};
  let result;
  try {
    result = await response.json();
  } catch {
    result = {};
  }
  if (!response.ok) {
    if (response.status === 401) location.href = "/login?" + new URLSearchParams({ next: location.pathname + location.search });
    const error = Error(result.error || `Request failed (${response.status}).`);
    error.status = response.status;
    throw error;
  }
  return result;
}

function toast(text) {
  const el = $("#toast");
  el.textContent = text;
  el.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => {
    el.hidden = true;
  }, 3850);
}
function showError(error) {
  toast(error.message || "Something went wrong.");
}
async function fragment(url, signal) {
  const slot = document.createElement("div");
  const response = document.createDocumentFragment();
  let status = 0;
  slot.hidden = true;
  slot.addEventListener("htmx:after:request", (event) => {
    status = event.detail.ctx.response.status;
  });
  document.body.append(slot);
  try {
    await htmx.ajax("GET", url, {
      source: slot, target: slot, swap: "innerHTML",
      ...(signal ? { fetch: (input, request) => fetch(input, { ...request, signal }) } : {}),
    });
    if (status === 401) location.href = "/login?" + new URLSearchParams({ next: location.pathname + location.search });
    if (!status || status >= 400) {
      const error = Error(status === 403 ? "This view requires permission." : "The view could not be loaded.");
      error.status = status;
      throw error;
    }
    for (const el of slot.querySelectorAll("[data-local-time]")) {
      const date = new Date(+el.dataset.localTime * 1000);
      el.dateTime = date.toISOString();
      el.textContent = date.toLocaleString(undefined, {
        month: "short", day: "numeric",
        ...(el.hasAttribute("data-clock") ? { hour: "numeric", minute: "2-digit", ...clockOptions() } : {}),
      });
    }
    response.append(...slot.childNodes);
    return response;
  } finally {
    slot.remove();
  }
}

function clockOptions() {
  const clock = state.data?.me?.clock;
  return clock === "12" || clock === "24" ? { hour12: clock === "12" } : {};
}

function fillProfileTime(target) {
  const clock = $("[data-profile-zone]",target);
  if (!clock) return;
  try {
    clock.textContent = new Intl.DateTimeFormat(undefined, {
      timeZone: clock.dataset.profileZone, hour: "numeric", minute: "2-digit", timeZoneName: "short",
      ...clockOptions(),
    }).format();
  } catch { /* Leave the named timezone visible. */ }
}

const relativeTime = new Intl.RelativeTimeFormat(undefined, { numeric: "auto", style: "long" });
const compactRelativeTime = new Intl.RelativeTimeFormat(undefined, { numeric: "auto", style: "short" });
const englishCompactTime = /^en(?:-|$)/.test(compactRelativeTime.resolvedOptions().locale);
const compactTimestamps = matchMedia("(max-width: 620px)");
compactTimestamps.addEventListener("change", () => messageTimes(document));
function messageTimes(target) {
  const now = Math.floor(Date.now() / 1000);
  const relative = state.data?.me?.message_time === "relative";
  const formatter = compactTimestamps.matches ? compactRelativeTime : relativeTime;
  const clock = new Intl.DateTimeFormat(undefined, { hour: "numeric", minute: "2-digit", ...clockOptions() });
  for (const el of target.querySelectorAll("[data-time]")) {
    const timestamp = +el.dataset.time;
    if (!timestamp) continue;
    const date = new Date(timestamp * 1000), exact = clock.format(date);
    const seconds = timestamp - now, age = Math.abs(seconds);
    const [unit, span] = age >= 86400 ? ["day",86400] : age >= 3600 ? ["hour",3600] : ["minute",60];
    let label = !relative ? exact : age < 60 ? formatter.format(0,"second") :
      formatter.format(Math.trunc(seconds / span),unit);
    if (relative && compactTimestamps.matches && englishCompactTime) label = label.replace(/\. (?=ago\b)/, " ");
    if (el.textContent !== label) el.textContent = label;
    el.dateTime = date.toISOString();
    el.title = date.toLocaleDateString(undefined, { dateStyle: "medium" }) + " · " + exact;
  }
}

function invalidateTimeline() {
  if (state.timelineVersion?.anchored) state.timelineVersion.revision = null;
  else state.timelineVersion = null;
}

function applyPreferences(me = {}) {
  const root = document.documentElement;
  setTheme(me.theme && me.theme !== "device" ? me.theme : "light");
  root.dataset.accent = me.accent && me.accent !== "workspace" ? me.accent : workspace()?.color || "harbor";
  root.dataset.font = me.font || "default";
  root.dataset.radius = me.corner_radius || "medium";
  root.dataset.messageSize = me.message_size || "standard";
  const displayNames = String(Boolean(me.show_display));
  if (root.dataset.displayNames !== displayNames) {
    root.dataset.displayNames = displayNames;
    invalidateTimeline();
    if (!state.timelineVersion?.anchored)
      timeline.querySelectorAll("[data-older]").forEach((page) => page.remove());
  }
  for (const [attr, key, fallback] of [
    ["gradient", "gradient", false],
    ["format", "format_toolbar", true], ["compact", "compact", false],
    ["previews", "previews", true], ["unreadOnly", "unread_only", false],
    ["linkPreviews", "link_previews", true],
    ["railLabels", "rail_labels", true], ["motion", "reduced_motion", false],
    ["contrast", "high_contrast", false],
  ]) root.dataset[attr] = String(me[key] == null ? fallback : Boolean(me[key]));
  const key = workspace()?.url_key;
  if (key) {
    local.set("chat-active-workspace", key);
    const { themeChoice, accent, font, radius, gradient } = root.dataset;
    local.set("chat-workspace-preferences:" + key, JSON.stringify({ themeChoice, accent, font, radius, gradient }));
  }
  for (const toggle of document.querySelectorAll("[data-do=toggle-format]"))
    toggle.setAttribute("aria-pressed", root.dataset.format);
  $(".composer-hint").hidden = me.send_enter === 0 || touchKeyboard.matches;
  if (["clock", "message_time"].some((key) => lastClock[key] !== me[key])) {
    lastClock = { clock: me.clock, message_time: me.message_time };
    messageTimes(document);
  }
}
let lastClock = {};

function updateActivity(count = 0, snoozing = false) {
  const button = $("#activity-button"), badge = $("[data-activity-count]", button);
  badge.hidden = !count;
  badge.textContent = count > 99 ? "99+" : String(count);
  const label = count ? `Activity, ${badge.textContent} unread` : "Activity";
  button.classList.toggle("snoozed", snoozing);
  button.setAttribute("aria-label", snoozing ? `${label}, notifications snoozed` : label);
  button.title = snoozing ? "Activity · Notifications snoozed" : "Activity";
  if (navigator.setAppBadge && count && !snoozing) navigator.setAppBadge(count).catch(() => {});
  else if (navigator.clearAppBadge) navigator.clearAppBadge().catch(() => {});
}

const unreadLabel = (count) => count > 99 ? "99+" : String(count);
function updateWorkspaceMenu(root) {
  const counts = new Map((state.data.unread_by_workspace || []).map(({ workspace, unread }) => [workspace, unread]));
  for (const row of root.querySelectorAll("[data-switch]")) {
    const count = counts.get(+row.dataset.switch) || 0;
    const badge = $("[data-workspace-unread]", row), label = $("[data-workspace-unread-label]", row);
    badge.hidden = label.hidden = !count;
    badge.textContent = count ? unreadLabel(count) : "";
    label.textContent = count ? `, ${unreadLabel(count)} unread notifications` : "";
  }
}
function updateWorkspaceUnread() {
  const count = (state.data.unread_by_workspace || []).reduce((total, row) =>
    total + (row.workspace === state.workspace ? 0 : row.unread), 0);
  const description = count ? `, ${unreadLabel(count)} unread in other workspaces` : "";
  for (const dot of document.querySelectorAll("[data-other-workspace-unread]")) dot.hidden = !count;
  const trigger = $("#rail-workspace");
  trigger.title = "Switch workspace" + description;
  trigger.setAttribute("aria-label", trigger.title);
  const mobile = $("#mobile-workspace-unread-label");
  mobile.hidden = !count;
  mobile.textContent = description;
  updateWorkspaceMenu($("#workspace-menu"));
}

function prepareTimeline(target) {
  reactions.prepare(target);
  messageTimes(target);
  highlightBlocks(target);
  labelDates(target);
}
function labelDates(target) {
  const now = new Date(),
    yesterday = new Date();
  yesterday.setDate(yesterday.getDate() - 1);
  for (const el of target.querySelectorAll("[data-day]:empty")) {
    const date = new Date(+el.dataset.day * 1000);
    el.title = "Jump to date";
    el.textContent =
      date.toDateString() === now.toDateString()
        ? "Today"
        : date.toDateString() === yesterday.toDateString()
          ? "Yesterday"
          : date.toLocaleDateString(undefined, {
              weekday: "long",
              month: "short",
              day: "numeric",
              year:
                date.getFullYear() !== now.getFullYear()
                  ? "numeric"
                  : undefined,
            });
  }
}

function openDialog(content, options = {}) {
  if (!dialog.open) focused = document.activeElement;
  /* The previous dialog's cleanup, also when its close event is still queued: it was closed and reopened at once. */
  modalOptions.close?.();
  modalOptions = options;
  destroyMarkup(dialogBody);
  dialogBody.replaceChildren(content);
  const heading = $("h2", dialogBody);
  if (heading) {
    heading.id ||= "dialog-heading";
    dialog.setAttribute("aria-labelledby", heading.id);
  } else dialog.removeAttribute("aria-labelledby");
  if (!dialog.open) dialog.showModal();
  const focus = dialogBody.querySelector("[data-focus]");
  if (focus) focus.focus({ preventScroll: true });
  return dialogBody;
}
function template(name) {
  return document.getElementById(`template-${name}`).content.cloneNode(true);
}
function popup(title, content, options) {
  const layout = template("dialog");
  $("h2", layout).textContent = title;
  $(".dialog-content", layout).append(content);
  return openDialog(layout, options);
}
function loadingPlaceholder(host, label, skeleton = false) {
  const placeholder = template(skeleton ? "timeline-loading" : "loading").firstElementChild;
  const text = $("[data-loading-label]", placeholder);
  if (text) text.textContent = label;
  const timer = setTimeout(() => {
    if (host.isConnected && !host.childElementCount) host.append(placeholder);
  }, 180);
  return () => {
    clearTimeout(timer);
    placeholder.remove();
  };
}
let progressToken, progressFocus, progressTimer;
function pageProgress(label) {
  const status = $("#page-progress"), shell = $("#shell"), token = Symbol();
  if (!progressToken) progressFocus = document.activeElement;
  progressToken = token;
  status.querySelector(".loading-status span:last-child").textContent = label;
  clearTimeout(progressTimer);
  const show = () => {
    status.hidden = false;
    if (!dialog.open) status.focus({ preventScroll: true });
  };
  if (status.hidden) progressTimer = setTimeout(show, 180);
  shell.inert = true;
  $("#meeting-mini").inert = true;
  return () => {
    if (progressToken !== token) return;
    progressToken = null;
    clearTimeout(progressTimer);
    shell.inert = false;
    $("#meeting-mini").inert = false;
    if ((document.activeElement === status || document.activeElement === document.body) && !dialog.open &&
        !document.querySelector("#attachment-viewer[open], #meeting[open]")) {
      const target = progressFocus?.isConnected && progressFocus.getClientRects().length
        ? progressFocus : $("#panel-page:not([hidden]) h1") || timeline.closest("[tabindex]");
      target?.focus({ preventScroll: true });
    }
    status.hidden = true;
    progressFocus = null;
  };
}
function buttonPending(button, active) {
  button.disabled = active;
  if (active) button.setAttribute("aria-busy", "true");
  else button.removeAttribute("aria-busy");
}
function modalForm(title, fields, label, submit) {
  const content = template("dialog-form");
  $("[data-form-fields]", content).replaceWith(fields);
  $(".primary", content).textContent = label;
  const box = popup(title, content);
  bindForm(box, submit);
  return box;
}
function bindForm(box, submit) {
  $("form", box).addEventListener("submit", async (event) => {
    event.preventDefault();
    const form = event.currentTarget,
      button = form.querySelector(".primary"),
      error = form.querySelector(".form-error");
    buttonPending(button, true);
    error.hidden = true;
    try {
      if ((await submit(new FormData(form))) !== false && form.isConnected && dialog.open)
        dialog.close();
    } catch (reason) {
      error.textContent = reason.message;
      error.hidden = false;
    } finally {
      buttonPending(button, false);
    }
  });
  return box;
}
dialog.addEventListener("cancel", (event) => {
  event.preventDefault();
  dialog.close();
});
dialog.addEventListener("close", () => {
  if (dialog.open) return;
  modalOptions.close?.();
  modalOptions = {};
  destroyMarkup(dialogBody);
  focused?.focus?.();
});
let backdropPointer;
dialog.addEventListener("pointerdown", (event) => {
  backdropPointer = event.target === dialog;
});
dialog.addEventListener("click", (event) => {
  if (event.target.closest("[data-close-dialog]") ||
      (backdropPointer && event.target === dialog)) dialog.close();
  backdropPointer = false;
});
function confirmAction(title, body, label, callback) {
  const fields = template("confirm");
  $("p", fields).textContent = body;
  return modalForm(title, fields, label, callback);
}

function setTheme(choice) {
  document.documentElement.dataset.themeChoice = choice;
  const theme =
    choice === "system"
      ? matchMedia("(prefers-color-scheme: dark)").matches
        ? "dark"
        : "light"
      : choice;
  document.documentElement.dataset.theme = theme;
  for (const glyph of document.querySelectorAll("[data-do=theme] .icon"))
    glyph.className = `icon i-${theme === "dark" ? "sun" : "moon"}`;
}
matchMedia("(prefers-color-scheme: dark)").addEventListener("change", () => {
  if (document.documentElement.dataset.themeChoice === "system") setTheme("system");
});

function applySlots(content, include = () => true) {
  for (const part of content.querySelectorAll("template[data-slot]")) {
    const id = part.dataset.slot;
    if (!include(id)) continue;
    const target = document.getElementById(id);
    if (!target) continue;
    if (id === "workspace-menu") updateWorkspaceMenu(part.content);
    if (["rail-workspace-icon", "mobile-workspace-icon", "workspace-menu"].includes(id) &&
      target.childNodes.length === part.content.childNodes.length &&
      [...part.content.childNodes].every((child, index) => child.isEqualNode(target.childNodes[index]))) continue;
    const profileSlot = id === "profile-toggle";
    const status = (node) => node ? node.textContent.trim() + node.title : "";
    const beforeStatus = profileSlot ? status($(".profile-status-badge",target)) : "";
    if (target === detailsBody) destroyMarkup(target);
    const expanded = id === "channel-resources"
      ? [...target.querySelectorAll("details[open]")].map((folder) => folder.dataset.bookmark) : [];
    target.replaceChildren(part.content.cloneNode(true));
    if (profileSlot) {
      const after = $(".profile-status-badge",target);
      if (beforeStatus !== status(after) && !matchMedia("(prefers-reduced-motion: reduce)").matches &&
          document.documentElement.dataset.motion !== "true")
        (after || target.closest(".top-profile") || $(".top-profile"))?.animate(
          [{ transform: "scale(0.86)" }, { transform: "scale(1.24)", offset: 0.38 }, { transform: "scale(1)" }],
          { duration: 360, easing: "ease-out" });
    }
    for (const folder of expanded)
      target.querySelector(`details[data-bookmark="${Number(folder)}"]`)?.setAttribute("open", "");
  }
}

function toggleSection(toggle, collapsed) {
  toggle.setAttribute("aria-expanded", String(!collapsed));
  toggle.closest(".side-section").lastElementChild.hidden = collapsed;
  $(".icon", toggle).classList.toggle("i-chevron-down", !collapsed);
  $(".icon", toggle).classList.toggle("i-chevron-right", collapsed);
}

function collapseKey(toggle) {
  return `chat-collapse-${state.data.me.id}-${state.workspace}-${toggle.dataset.collapse}`;
}

function highlightChannel() {
  const root = $("#sidebar-groups");
  const previous = $(".on", root);
  previous?.classList.remove("on");
  previous?.removeAttribute("aria-current");
  if (state.view !== "chat") return;
  const active = $(`[data-channel="${state.channel}"]`, root);
  active?.classList.add("on");
  active?.setAttribute("aria-current", "page");
}

async function syncSidebar() {
  const data = state.data;
  const ws = state.workspace;
  const work = workspace();
  const now = Date.now() / 1000;
  const snoozing = data.me.snoozed_until > now;
  applyPreferences(data.me);
  updateActivity(data.activity_unread, snoozing);
  updateWorkspaceUnread();
  const name = work?.name || "Super Simple Chat";
  $(".workspace-title span").textContent = name;
  $("#mobile-workspace-name").textContent = name;
  $("#top-search span").textContent = `Search in ${name}`;
  $("[data-do=analytics].rail-button").hidden = !isAdmin();
  $("[data-do=settings].rail-button").hidden = !isAdmin();
  const statusActive = !data.me.status_until || data.me.status_until > now;
  const chronological = [...(data.sections || []), ...(data.sidebar_orders || [])].some(({ sort }) => sort === "recent" || sort === "oldest");
  const signature = JSON.stringify([ws, data.me, statusActive, snoozing, data.workspaces, data.role, data.sections, data.placements, data.sidebar_orders,
    data.channels?.filter(channel => channel.joined && !channel.pinnedConversation)
      .map(({ id, name, alternate_name, kind, initials, color, online, unread, presence, avatar_version, status_emoji, status_text, status_until, activity_at }) =>
      [id, name, alternate_name, kind, initials, color, online > now - 180 ? "online" : online > now - 900 ? "away" : "offline",
        unread, presence, avatar_version, chronological ? activity_at : 0, !status_until || status_until > now ? [status_emoji, status_text] : null])]);
  if (signature === sidebarSignature) {
    if (sidebarRequest?.signature !== signature) sidebarRequest?.abort();
    return;
  }
  if (sidebarRequest?.signature === signature) return sidebarRequest.result;
  sidebarRequest?.abort();
  const request = new AbortController();
  request.signature = signature;
  request.result = (async () => {
    try {
      const content = await fragment((ws ? `/w/${ws}` : "") + "/state?fragment=1", request.signal);
      if (request.signal.aborted || ws !== state.workspace) return;
      applySlots(content);
      $("#sidebar-groups").removeAttribute("aria-busy");
      for (const toggle of document.querySelectorAll("#sidebar-groups [data-collapse]"))
        toggleSection(toggle, local.get(collapseKey(toggle)) === "1");
      highlightChannel();
      sidebarSignature = signature;
    } catch (reason) {
      if (!request.signal.aborted) {
        const sidebar = $("#sidebar-groups");
        if (sidebar.hasAttribute("aria-busy")) {
          sidebar.removeAttribute("aria-busy");
          sidebar.textContent = "Could not load conversations.";
        }
        throw reason;
      }
    } finally {
      if (sidebarRequest === request) sidebarRequest = undefined;
    }
  })();
  sidebarRequest = request;
  return request.result;
}

function refreshHeader() {
  const channel = selected();
  if (!channel) return;
  const dm = channel.kind === "dm";
  $("#composer-area").hidden = !channel.joined || !!channel.archived;
  if ($("#thread-form")) $("#thread-form").hidden = !channel.joined || !!channel.archived;
  $("#archived-notice").hidden = !channel.archived;
  $("#call-button").hidden = !channel.joined || !!channel.archived;
  const warning = $("#timezone-notice");
  warning.hidden = true;
  if (dm && state.data.me.timezone_warning !== 0) {
    const recipients = channel.group_dm ? JSON.parse(channel.recipient_times || "[]") :
      [{ name: channel.name, zone: channel.timezone }];
    const unusual = [];
    const now = new Date();
    for (const { name, zone } of recipients) {
      if (!zone) continue;
      try {
        const hour = +new Intl.DateTimeFormat("en-US", { timeZone: zone, hour: "numeric", hourCycle: "h23" }).format(now);
        if (hour < 8 || hour >= 19) {
          const local = new Intl.DateTimeFormat(undefined, {
            timeZone: zone, hour: "numeric", minute: "2-digit", ...clockOptions(),
          }).format(now);
          unusual.push(`${local} for ${name}`);
        }
      } catch {}
    }
    if (unusual.length) {
      warning.textContent = `It’s ${new Intl.ListFormat().format(unusual.slice(0, 3))}${unusual.length > 3 ? " and outside working hours for others" : ""}. You can schedule this message for later.`;
      warning.hidden = false;
    }
  }
  $("#channel-name").textContent = channel.name;
  $("#channel-topic").textContent =
    (dm ? (channel.group_dm ? "Group message" :
      channel.alternate_name ? `(${channel.alternate_name}) · Direct message` : "Direct message") : channel.topic) || "Channel conversation";
  $("#channel-name").title = dm && !channel.group_dm && channel.alternate_name ? `(${channel.alternate_name})` : "";
  updateComposerContext();
  const callLabel = channel.room ? "Join call" : "Start call";
  $("#call-button span").textContent = callLabel;
  $("#call-button").setAttribute("aria-label", callLabel);
  $("#call-banner").hidden = !channel.joined || !channel.room;
  for (const card of document.querySelectorAll(".call-history:has([data-do=join-history-call])")) {
    if (card.dataset.callRoom === channel.room && !channel.archived) continue;
    if (!timeline.contains(card) && !detailsBody.contains(card)) continue;
    $("[data-do=join-history-call]", card)?.remove();
    const id = Number(card.dataset.message), thread = detailsBody.contains(card) ? id : 0;
    fragment(path() + "/timeline?" + new URLSearchParams({ around: id, thread, read: "0" })).then((content) => {
      const summary = $(`[data-message="${id}"]`,content);
      if (summary && card.isConnected) {
        prepareTimeline(content);
        card.replaceWith(summary);
      }
    }).catch(() => {});
  }
  if (state.view === "chat")
    document.title = `${dm ? "" : "#"}${channel.name}${workspace()?.name ? " · " + workspace().name : ""} · Super Simple Chat`;
}
function sidebarOpen(open) {
  grid.classList.toggle("side-open", open);
  $("#mobile-sidebar").setAttribute("aria-expanded", String(open));
  if (!open) window.dispatchEvent(new Event("chat-close-workspace"));
}
function drawerOpen(open) {
  grid.classList.toggle("thread-open", open && !!state.thread);
  grid.classList.toggle("no-drawer", !open);
  labelDrawerClose();
  fitPanels();
  $(".details-button").classList.toggle("selected", open);
  $(".details-button").setAttribute("aria-expanded", String(open));
  $("#channel-title").setAttribute("aria-expanded", String(open));
}
function labelDrawerClose() {
  const thread = grid.classList.contains("thread-open");
  $(".drawer-close").setAttribute("aria-label",
    thread ? (mobileThread.matches ? "Back to conversation" : "Close thread") : "Close details");
}
mobileThread.addEventListener("change", labelDrawerClose);
function renderDetails() {
  if (!state.thread && channelFragments) {
    applySlots(channelFragments, (id) => id.startsWith("drawer-"));
    $("#drawer").setAttribute("aria-label", "Channel details");
    $("#thread-conversation").hidden = true;
  }
}

async function loadDetails() {
  if (!state.channel) return;
  detailRequest?.abort();
  const request = new AbortController();
  detailRequest = request;
  const channel = state.channel;
  const generation = selectedGeneration;
  const clean = !channelFragments && !state.thread && !grid.classList.contains("no-drawer")
    ? loadingPlaceholder(detailsBody, "Loading channel details…") : undefined;
  try {
    const content = await fragment(path(channel) + "/details/details?fragment=1", request.signal);
    if (request.signal.aborted || generation !== selectedGeneration) return;
    state.canManageChannel = !!$("[data-can-manage]", content);
    channelFragments = content;
    applySlots(content, (id) => !id.startsWith("drawer-"));
    renderDetails();
  } catch (reason) {
    if (!request.signal.aborted && generation === selectedGeneration) throw reason;
  } finally {
    clean?.();
    if (detailRequest === request) detailRequest = undefined;
  }
}

let startLocation = location.pathname + location.search;
try {
  const redirect = sessionStorage.getItem("chat-signin-return");
  sessionStorage.removeItem("chat-signin-return");
  if (startLocation === "/" && redirect) startLocation = returnLocation(redirect);
} catch {}
function recentChannels() {
  try {
    const ids = JSON.parse(local.get(recentKey(), "[]"));
    return Array.isArray(ids)
      ? ids.filter((id) => Number.isSafeInteger(id) && id > 0).slice(0, recentLimit)
      : [];
  } catch {
    return [];
  }
}

function rememberConversation(id) {
  const visited = recentChannels();
  if (visited[0] === id) return;
  const updated = [id, ...visited.filter((other) => other !== id)].slice(0, recentLimit);
  local.set(recentKey(), JSON.stringify(updated));
}

async function showRecent(trigger) {
  const request = new AbortController();
  const options = { signal: request.signal };
  const body = popup("Recent chats", template("recent"), { close: () => {
    request.abort();
    trigger.setAttribute("aria-expanded", "false");
    for (const name of ["--recent-left", "--recent-top", "--recent-height", "--recent-width"])
      dialog.style.removeProperty(name);
  } });
  focused = trigger;
  trigger.setAttribute("aria-expanded", "true");
  function position() {
    const bounds = trigger.getBoundingClientRect();
    const { offsetLeft = 0, offsetTop = 0, width = innerWidth, height = innerHeight } = window.visualViewport || {};
    const gutter = 8, panelWidth = Math.min(380, width - 2 * gutter);
    const below = offsetTop + height - bounds.bottom - 2 * gutter;
    const above = bounds.top - offsetTop - 2 * gutter;
    const placeAbove = below < 260 && above > below;
    const panelHeight = Math.max(gutter, placeAbove ? above : below);
    dialog.style.setProperty("--recent-width", `${panelWidth}px`);
    dialog.style.setProperty("--recent-height", `${panelHeight}px`);
    dialog.style.setProperty("--recent-left", `${Math.max(offsetLeft + gutter, Math.min(bounds.left, offsetLeft + width - gutter - panelWidth))}px`);
    const top = placeAbove ? bounds.top - dialog.offsetHeight : bounds.bottom;
    dialog.style.setProperty("--recent-top", `${top + (placeAbove ? -gutter : gutter)}px`);
  }
  position();
  window.addEventListener("resize", position, options);
  window.visualViewport?.addEventListener("resize", position, options);
  const list = $(".recent-chats", body);
  const ids = recentChannels().filter((id) => state.view !== "chat" || id !== state.channel);
  try {
    if (!navigator.onLine) throw Error("Reconnect to load recent chats.");
    const content = await fragment(`/recent-chats?${new URLSearchParams({ channels: JSON.stringify(ids) })}`, request.signal);
    if (!request.signal.aborted) {
      list.replaceChildren(content);
      position();
    }
  } catch (error) {
    if (!request.signal.aborted) $(".recent-status", list).textContent = error.message;
  } finally {
    list.removeAttribute("aria-busy");
  }
}

function setUrl(push = true, extra = {}) {
  if (push === null) return;
  const dm = state.view === "dms";
  const target = screenLocation(workspace()?.url_key, state.view, selected(), extra);
  const current = location.pathname + location.search;
  if (target !== current) {
    const previousThread = new URLSearchParams(location.search).get("t");
    const threadEntry = extra.t && (push ? +previousThread !== extra.t : history.state?.threadEntry);
    history[push ? "pushState" : "replaceState"]({ chat: true, dmFromChat: dm && (push || history.state?.dmFromChat), threadEntry }, "", target);
  }
}

async function loadTimeline({ scroll = false, jump = 0, day = 0, section = 0, latest = false, unread = false, live = false } = {}) {
  if (!state.channel || !navigator.onLine) return;
  const generation = selectedGeneration;
  const route = path() + "/timeline";
  const slot = section ? $("#thread-timeline") : timeline;
  if (!slot || (!section && state.timelineVersion?.anchored && !jump && !day && !latest && !unread)) return;
  const first = !slot.querySelector(".message-page");
  const order = Symbol();
  slot.chatOrder = order;
  slot.chatLoading = order;
  const nearBottom =
    scroller.scrollHeight - scroller.scrollTop - scroller.clientHeight < 90;
  const scrollBefore = scroller.scrollTop;
  const args = new URLSearchParams();
  const background = document.hidden;
  if (background) args.set("read", "0");
  if (section) args.set("thread", section);
  if (jump) args.set("around", jump);
  if (day) args.set("day", day);
  if (unread) args.set("unread", "1");
  const clean = first ? loadingPlaceholder(slot, "Loading messages…", true) : undefined;
  if (first) slot.setAttribute("aria-busy", "true");
  const threadBox = section ? threadScroll() : null;
  const threadAtBottom = threadBox && threadBox.scrollHeight - threadBox.scrollTop - threadBox.clientHeight < 100;
  let result;
  try {
    result = await fragment(route + "?" + args);
  } finally {
    clean?.();
    if (slot.chatOrder === order) slot.removeAttribute("aria-busy");
    if (slot.chatLoading === order) slot.chatLoading = null;
  }
  const page = result.firstElementChild;
  if (generation !== selectedGeneration || slot.chatOrder !== order ||
      !page?.classList.contains("message-page")) return;
  /* A live update would replace the rows under an open message menu; it catches up when the menu closes. */
  if (live && openMessageMenu && slot.contains(openMessageMenu.menu)) {
    timelineDeferred = true;
    return;
  }
  prepareTimeline(page);
  if (!section) {
    const focus = Number(page.dataset.focusMessage) || jump;
    if (!jump && !day && !latest && !unread && slot.querySelector(".message-page[data-older]")) {
      const previous = slot.querySelector(".message-page:not([data-older])");
      const overlap = new Set(
        [...page.querySelectorAll("[data-message]")].map(
          (el) => el.dataset.message,
        ),
      );
      const keep = [...(previous?.children || [])].filter(
        (el) => el.dataset.message && !overlap.has(el.dataset.message),
      );
      if (
        keep.length &&
        previous?.querySelectorAll("[data-message]").length === 40
      ) {
        const olderBatch = document.createElement("div");
        olderBatch.className = "message-page";
        olderBatch.dataset.older = "1";
        olderBatch.append(...keep);
        previous.before(olderBatch);
      }
      previous?.replaceWith(page);
      page.querySelector("[data-before]")?.remove();
    } else slot.replaceChildren(page);
    state.timelineVersion = {
      latest: Number(page.dataset.latest),
      revision: Number(page.dataset.revision),
      anchored: !!focus,
      unseen: background && !!Number(page.dataset.latest),
    };
    if (jump || day || latest || unread) {
      timeline.style.removeProperty("padding-top");
      timeline.style.removeProperty("padding-bottom");
    }
    $("#timeline-latest").hidden = !state.timelineVersion.anchored;
    renderPending();
    if (focus) reveal(focus);
    else if (scroll || first || nearBottom)
      scroller.scrollTop = scroller.scrollHeight;
    else scroller.scrollTop = scrollBefore;
  } else {
    slot.replaceChildren(page);
    renderPending(section);
    if (jump) reveal(jump, slot);
    else if (threadAtBottom && threadBox) threadBox.scrollTop = threadBox.scrollHeight;
  }
}
function normalizeDates() {
  let date;
  for (const page of timeline.querySelectorAll(".message-page")) {
    for (const rule of page.querySelectorAll(".date-rule")) rule.remove();
    for (const message of page.querySelectorAll(":scope > article:is([data-message],[data-pending-message])")) {
      const time = $("time[data-time]",message)?.dataset.time;
      if (!time) continue;
      const key = new Date(Number(time) * 1000).toDateString();
      if (date === key) continue;
      date = key;
      const marker = template("timeline-date");
      $("[data-day]",marker).dataset.day = time;
      message.before(marker);
    }
  }
  labelDates(timeline);
}
function reveal(id, scope = timeline) {
  const message = scope.querySelector(`[data-message="${Number(id)}"]`);
  if (message) {
    const reader = scope === timeline ? scroller : threadScroll();
    if (reader) {
      const box = message.getBoundingClientRect();
      let top = reader.scrollTop + box.top - reader.getBoundingClientRect().top + box.height / 2 - reader.clientHeight / 2;
      if (scope === timeline && top < 0 && !$("[data-before]",timeline)) {
        timeline.style.paddingTop = Math.ceil(-top) + "px";
        top = 0;
      }
      const height = reader.scrollHeight - reader.clientHeight;
      if (scope === timeline && top > height && !$("[data-after]",timeline))
        timeline.style.paddingBottom = Math.ceil(top - height) + "px";
      reader.scrollTop = top;
    }
    message.classList.add("highlight");
    setTimeout(() => message.classList.remove("highlight"), 2300);
  } else toast("The message could not be displayed. It may have expired.");
}
async function paginate(button) {
  const host = button.parentElement;
  const generation = selectedGeneration;
  const scope = host.parentElement;
  /* A full load replaces this window: a page added meanwhile would move the reader, then vanish. */
  if (scope.chatLoading) return;
  const order = scope.chatOrder;
  const thread = scope.id === "thread-timeline" ? state.thread : 0;
  const here = thread ? threadScroll() : scroller;
  const isNewer = !!button.dataset.after;
  const edge = isNewer ? "after" : "before";
  const anchor = [...scope.querySelectorAll("article[data-message]")].find((item) =>
    item.getBoundingClientRect().bottom > here.getBoundingClientRect().top + 8);
  const before = anchor?.getBoundingClientRect().top;
  const args = new URLSearchParams({
    [edge]: button.dataset[edge], [edge + "_at"]: button.dataset[edge + "Time"] || 0,
  });
  if (thread) args.set("thread", thread);
  buttonPending(button, true);
  try {
    const result = await fragment(path() + "/timeline?" + args);
    const page = result.firstElementChild;
    if (generation !== selectedGeneration || !host.isConnected || scope.chatOrder !== order ||
        !page?.classList.contains("message-page")) return;
    prepareTimeline(page);
    if (isNewer) host.after(page);
    else {
      page.dataset.older = "1";
      host.before(page);
    }
    button.remove();
    renderPending(thread);
    if (anchor?.isConnected) here.scrollTop += anchor.getBoundingClientRect().top - before;
  } finally {
    buttonPending(button, false);
  }
}
scroller.addEventListener("scroll", () => {
  const closeToTop = scroller.scrollTop < 180;
  const closeToBottom = scroller.scrollHeight - scroller.scrollTop - scroller.clientHeight < 180;
  const edge = (closeToTop && $("[data-before]:not(:disabled)",timeline)) ||
    (closeToBottom && $("[data-after]:not(:disabled)",timeline));
  if (edge) paginate(edge).catch(showError);
}, { passive: true });

function jumpToDate(when) {
  const layout = template("jump-date");
  const input = $("input", layout);
  const shortcuts = $(".jump-date-options", layout);
  const today = new Date();
  const weekday = new Intl.DateTimeFormat(undefined, { weekday: "long" });
  input.value = localDateTime(when).slice(0, 10);
  input.max = localDateTime(+today / 1000).slice(0, 10);
  for (let offset = 0; offset <= 7; offset++) {
    const date = new Date(today.getFullYear(), today.getMonth(), today.getDate() - offset, 12);
    const option = template("jump-date-option");
    const button = $("button", option);
    button.dataset.quickDate = localDateTime(+date / 1000).slice(0, 10);
    button.textContent = offset === 0 ? "Today" : offset === 1 ? "Yesterday" : `Last ${weekday.format(date)}`;
    shortcuts.append(option);
  }
  shortcuts.onclick = (event) => {
    const button = event.target.closest("[data-quick-date]");
    if (button && !$(".primary", input.form).disabled) {
      input.value = button.dataset.quickDate;
      input.form.requestSubmit();
    }
  };
  modalForm("Jump to date", layout, "Jump", async (values) => {
    const day = new Date(values.get("day") + "T00:00:00");
    if (Number.isNaN(+day)) throw Error("Choose a date.");
    await loadTimeline({ day: Math.floor(+day / 1000) });
    focused = scroller;
    const target = Number($(".message-page[data-focus-message]",timeline)?.dataset.focusMessage);
    setUrl(true, { m: target });
  });
}
function updateComposerContext() {
  const box = $("#composer-context");
  const channel = selected();
  const label = channel ? (channel.kind === "dm" ? channel.name : "#" + channel.name) : "";
  setMarkupPlaceholder(composer, state.editing ? "Edit message" : label ? `Message ${label}` : "Write a message");
  box.hidden = !(state.quote || state.editing);
  if (box.hidden) return;
  $("[data-compose-context-icon]", box).className = state.editing ? "icon i-edit" : "icon i-quote";
  $("[data-compose-context-title]", box).textContent = state.editing ? "Editing message" : "Quoting " + state.quote.author;
  const preview = $("[data-compose-context-preview]", box);
  preview.textContent = state.quote?.snippet || "";
  preview.hidden = !preview.textContent;
}
const draftKey = () =>
  `chat-draft-${state.data?.me?.id}-${state.workspace}-${state.channel}`;
function clearContext(reset = false) {
  state.quote = null;
  state.editing = 0;
  if (reset) composer.value = local.get(draftKey());
  syncMarkup(composer);
  forgetMentions(composer);
  updateComposerContext();
}
function showChat() {
  ++viewEpoch;
  state.view = "chat";
  chat.hidden = false;
  const panel = $("#panel-page");
  panel.hidden = true;
  panel.replaceChildren();
  document
    .querySelectorAll(".rail-button.active")
    .forEach((el) => el.classList.remove("active"));
  $(".rail-button[data-do=chat]").classList.add("active");
  $(".side-primary [aria-current]")?.removeAttribute("aria-current");
  highlightChannel();
  watchLive();
}
function showPanel(nav, content, { history: updateHistory = true, params } = {}) {
  ++viewEpoch;
  state.view = nav;
  chat.hidden = true;
  const panel = $("#panel-page");
  panel.hidden = false;
  if (content) {
    highlightBlocks(content);
    panel.replaceChildren(content);
  }
  panel.scrollTop = 0;
  sidebarOpen(false);
  drawerOpen(false);
  document
    .querySelectorAll(".rail-button.active")
    .forEach((el) => el.classList.remove("active"));
  $(`.rail-button[data-do="${nav === "bots" ? "settings" : nav}"]`)?.classList.add("active");
  if (nav !== "chat") setUrl(updateHistory, params);
  for (const link of document.querySelectorAll(".side-primary [data-do]")) {
    if (link.dataset.do === nav) link.setAttribute("aria-current", "page");
    else link.removeAttribute("aria-current");
  }
  const heading = $("h1", panel);
  if (heading) {
    document.title = `${heading.textContent}${workspace()?.name ? " · " + workspace().name : ""} · Super Simple Chat`;
    if (progressToken) progressFocus = heading;
    else heading.focus();
  }
  highlightChannel();
  watchLive();
}
async function selectChannel(
  id,
  { push = true, jump = 0, thread = 0, force = false } = {},
) {
  if (!state.data.channels?.some((channel) => channel.id === id)) {
    const ws = state.workspace;
    const done = pageProgress("Opening conversation…");
    let channel;
    try {
      [channel] = await api(`/w/${ws}/state?conversation=${id}`);
    } finally {
      done();
    }
    if (ws !== state.workspace || !channel) return;
    if (!state.data.channels.some((entry) => entry.id === id))
      state.data.channels.push({ ...channel, pinnedConversation: true });
  }
  const returning = state.view !== "chat";
  const leavingThread = state.thread && !thread;
  const change = id !== state.channel || force;
  if (change) {
    stopTyping();
    selectedGeneration++;
    state.channel = id;
    state.thread = 0;
    state.canManageChannel = false;
    channelFragments = null;
    $("#channel-badge").replaceChildren();
    $("#face-stack").replaceChildren();
    $("#command-reply").hidden = true;
    $("#channel-preview").replaceChildren();
    $("#channel-resources").replaceChildren();
    state.timelineVersion = null;
    timeline.replaceChildren();
    timeline.style.removeProperty("padding-top");
    timeline.style.removeProperty("padding-bottom");
    $("#timeline-latest").hidden = true;
    const pending = $("#conversation-scheduled");
    pending.hidden = true;
    pending.replaceChildren();
    scheduleVersion = undefined;
    clearContext(true);
  }
  showChat();
  sidebarOpen(false);
  if (push !== null) rememberConversation(id);
  setUrl(push, { m: jump, t: thread });
  refreshHeader();
  renderPending();
  const revealDetails = innerWidth > 920 && local.get(drawerPreference(), local.get("chat-drawer", "1")) === "1";
  const unread = !thread && !jump && !leavingThread && !!selected()?.unread;
  if (!change && !jump && !thread) {
    if (leavingThread) {
      stopTyping();
      state.thread = 0;
      renderDetails();
      watchTyping();
      if (!channelFragments) await loadDetails();
    }
    if (returning || leavingThread) drawerOpen(revealDetails);
    if (returning && revealDetails) await loadDetails();
    if (!state.timelineVersion || state.timelineVersion.anchored || unread)
      await loadTimeline({ scroll: true, latest: !unread, unread });
    else {
      if (returning) await refreshTimelines();
      scroller.scrollTop = scroller.scrollHeight;
    }
    return;
  }
  drawerOpen(revealDetails);
  if (revealDetails) {
    destroyMarkup(detailsBody);
    detailsBody.replaceChildren();
  }
  if (thread) openThread(thread, jump).catch(showError);
  highlightChannel();
  await Promise.all([
    loadTimeline({ scroll: true, jump: thread || jump, latest: !thread && !jump && !unread, unread }),
    loadDetails(),
    loadScheduled(),
  ]);
}
async function collectChannels(id, data) {
  let next = data.next_channel;
  while (next) {
    const page = await api(`/w/${id}/state?channels=1&after=${next}`);
    data.channels.push(...page.channels);
    next = page.next_channel;
  }
  return data;
}
async function switchWorkspace(id, target = 0, push = true) {
  const navigation = ++workspaceNavigation;
  const done = pageProgress("Opening workspace…");
  let dataset;
  try {
    dataset = await collectChannels(id, await api(`/w/${id}/state`));
  } finally {
    done();
  }
  if (navigation !== workspaceNavigation) return;
  state.data = dataset;
  state.workspace = id;
  if (target && !dataset.channels.some((row) => row.id === target)) {
    try {
      const [channel] = await api(`/w/${id}/state?conversation=${target}`);
      if (channel) dataset.channels.push({ ...channel, pinnedConversation: true });
    } catch (reason) { if (reason.status !== 404) throw reason; }
    if (navigation !== workspaceNavigation) return;
  }
  const channel = dataset.channels.find((row) => row.id === target) || dataset.channels[0];
  const navigationReady = syncSidebar();
  if (channel) await selectChannel(channel.id, { push, force: true });
  else {
    state.channel = 0;
    drawerOpen(false);
    showPanel("chat", template("empty-workspace"));
    setUrl(push);
  }
  await navigationReady;
}
async function refreshState() {
  if (!state.workspace || !navigator.onLine) return;
  if (refreshTask) {
    await refreshTask.catch(() => {});
  }
  const ws = state.workspace;
  const requested = refreshWorkspace(ws);
  refreshTask = requested;
  try {
    await requested;
  } finally {
    if (refreshTask === requested) refreshTask = undefined;
  }
}
/* Account writes return the new account; a state request that started before one must not undo it. */
let accountWrites = 0;
function setAccount(me) {
  state.data.me = me;
  accountWrites++;
}
async function refreshWorkspace(ws) {
  const writes = accountWrites;
  const fresh = await collectChannels(ws, await api(`/w/${ws}/state`));
  if (ws !== state.workspace) return;
  const previous = selected();
  if (previous && !fresh.channels.some((row) => row.id === previous.id) && state.view === "chat") {
    try {
      const [channel] = await api(`/w/${ws}/state?conversation=${previous.id}`);
      if (channel) fresh.channels.push({ ...channel, pinnedConversation: true });
    } catch (reason) { if (reason.status !== 404) throw reason; }
  }
  if (ws !== state.workspace) return;
  const profilesChanged = state.data.profile_version !== fresh.profile_version;
  const editWindowChanged = state.data.message_edit_minutes !== fresh.message_edit_minutes;
  if (profilesChanged || editWindowChanged || ["show_display","link_previews","quick_reactions","reaction_1","reaction_2","reaction_3"].some(
    (key) => state.data.me[key] !== fresh.me[key])) invalidateTimeline();
  if (writes !== accountWrites) fresh.me = state.data.me;
  state.data = fresh;
  await syncSidebar();
  if (ws !== state.workspace) return;
  if (state.view === "chat" && state.channel && !selected()) {
    if (fresh.channels.length) await selectChannel(fresh.channels[0].id, { force: true });
    else {
      ++selectedGeneration;
      state.channel = 0;
      state.thread = 0;
      timeline.replaceChildren();
      showPanel("chat", template("empty-workspace"));
      setUrl(false);
    }
    return;
  }
  refreshHeader();
  if (state.view === "chat" && state.channel && selected()) await loadDetails();
  if ((profilesChanged || editWindowChanged) && state.view === "chat" && state.thread)
    await loadTimeline({ section: state.thread });
  await refreshTimelines();
}

let timelineDeferred = false;
async function refreshTimelines() {
  if (state.view !== "chat" || !state.channel) return;
  if (openMessageMenu) {
    timelineDeferred = true;
    return;
  }
  const revision = selected()?.revision;
  const nearBottom = scroller.scrollHeight - scroller.scrollTop - scroller.clientHeight < 170;
  const needsRead = state.timelineVersion?.unseen && !document.hidden;
  if (nearBottom && !state.timelineVersion?.anchored && (needsRead || revision !== state.timelineVersion?.revision) &&
      ![...timeline.querySelectorAll("audio,video")].some((el) => !el.paused))
    await loadTimeline({ live: true });
  if (state.thread && !$("#thread-form textarea")?.value &&
      Number($("#thread-timeline .message-page")?.dataset.revision) !== selected()?.revision)
    await loadTimeline({ section: state.thread, live: true });
}

const liveChannel = () => state.view === "chat" ? state.channel : 0;
const currentScope = (ws, channel) => ws === state.workspace && channel === liveChannel();

let typingForm, typingThread = 0, typingTime = 0, typingTimer, secondaryTyping;
function displayTyping(node, info) {
  if (!node) return;
  const count = info?.count || 0;
  const text = count === 1 ? `${info.name || "Someone"} is typing…` : count ? `${count} people are typing…` : "";
  if (node.textContent === text && node.hidden === !count) return;
  const reader = node.id === "conversation-typing" ? scroller
    : node.closest("#drawer-body") ? threadScroll()
    : $(".meeting-chat-messages", node.closest("aside"));
  const atBottom = reader && reader.scrollHeight - reader.scrollTop - reader.clientHeight < 100;
  node.textContent = text;
  node.hidden = !count;
  if (atBottom) reader.scrollTop = reader.scrollHeight;
}
function updateTyping(update) {
  displayTyping($("#conversation-typing"),update?.main);
  for (const form of document.querySelectorAll("form[data-reply-composer]")) {
    if (form === secondaryTyping?.form) continue;
    const target = composerInfo(form);
    const same = target.workspace === state.workspace && target.channel === update?.channel && target.thread === update?.thread;
    displayTyping(form.previousElementSibling, same ? update.replies : null);
  }
}
function watchTyping(form = $("#attachment-viewer[open] form[data-reply-composer], #meeting[open] .meeting-chat:not([hidden]) form[data-reply-composer]") ||
  (state.view === "chat" && state.thread ? $("#thread-form[data-reply-composer]:not([hidden])") : null)) {
  const scope = form ? composerInfo(form) : state;
  const primary = scope.workspace === state.workspace && scope.channel === liveChannel();
  const secondary = form && scope.thread && !primary;
  if (secondary && secondaryTyping?.form !== form) {
    secondaryTyping?.connection.stop();
    let revision, cursor;
    const update = (ws, channel, data) => {
      if (data.access || !data.channel_available) return;
      if (revision !== undefined && data.channel_revision !== revision) conversationChanged(ws,channel);
      revision = data.channel_revision;
      cursor = data.cursor;
    };
    const connection = liveUpdates(update, async (ws, channel, active) => {
      const result = await api(`/w/${ws}/changes?` + new URLSearchParams({ channel, known: cursor || "" }));
      if (active() && result.cursor) update(ws,channel,result);
    }, (data) => displayTyping(form.previousElementSibling, data?.replies));
    secondaryTyping = { form, connection };
    connection.thread(scope.thread);
  } else if (!secondary && secondaryTyping) {
    secondaryTyping.connection.stop();
    displayTyping(secondaryTyping.form.previousElementSibling, null);
    secondaryTyping = undefined;
  }
  if (secondary) secondaryTyping.connection.watch(scope.workspace,scope.channel);
  const id = primary ? scope.thread || 0 : 0;
  if (typingThread === id) return;
  typingThread = id;
  updateTyping();
  live.thread(id);
}
function typingConnection(form) {
  return secondaryTyping?.form === form ? secondaryTyping.connection : live;
}
function stopTyping(form = typingForm) {
  if (!form || typingForm !== form) return;
  clearTimeout(typingTimer);
  const scope = composerInfo(form);
  typingConnection(form).typing(scope.workspace,scope.channel,null);
  typingForm = undefined;
  typingTime = 0;
}
function signalTyping(form) {
  if (!form.elements.body.value.trim()) return stopTyping(form);
  if (typingForm && typingForm !== form) stopTyping();
  const scope = composerInfo(form), now = Date.now();
  if (now - typingTime >= 1900) {
    if (!typingConnection(form).typing(scope.workspace,scope.channel,scope.thread)) return;
    typingTime = now;
    typingForm = form;
  }
  if (typingForm === form) {
    clearTimeout(typingTimer);
    typingTimer = setTimeout(() => stopTyping(form), 4200);
  }
}
function conversationChanged(workspace, channel) {
  window.dispatchEvent(new CustomEvent("chat-conversation-change", { detail: { workspace, channel } }));
}
function watchLive() {
  if (!initialized) return;
  const ws = state.workspace, channel = liveChannel();
  const target = `/w/${ws}/changes?channel=${channel}`;
  if (target !== updateTarget) {
    updateTyping();
    updateTarget = target;
    updateCursor = "";
  }
  live.watch(ws, channel);
  watchTyping();
}

async function checkUpdates(ws, channel, fallback) {
  if (catchingUp || !currentScope(ws, channel)) return;
  catchingUp = true;
  try {
    const update = await api(updateTarget + (updateCursor ? "&known=" + updateCursor : ""));
    if (fallback() && currentScope(ws, channel)) queueUpdate(ws, channel, update);
  } catch (error) {
    if (error.status === 403 && fallback()) queueUpdate(ws, channel, { access: 403 });
  } finally {
    catchingUp = false;
  }
}

async function handleLiveUpdate(ws, channel, update) {
  if (!currentScope(ws, channel)) return;
  if (update.access === 401) {
    location.href = "/login?" + new URLSearchParams({ next: location.pathname + location.search });
    return;
  }
  if (update.access === 403) {
    const root = await api("/state");
    if (ws !== state.workspace || root.workspaces.some(({ id }) => id === ws)) return;
    state.data = root;
    if (root.workspaces.length) await switchWorkspace(root.workspaces[0].id, 0, false);
    else {
      state.workspace = state.channel = state.thread = 0;
      await syncSidebar();
      showPanel("chat", template("no-workspaces"));
      history.replaceState(null, "", "/");
    }
    return;
  }
  if (!update.cursor) {
    await refreshTimelines();
    return;
  }
  if (update.activity != null) void panels.syncActivity(`${update.activity}:${update.unread}`);
  const current = selected();
  if (channel && update.channel_revision !== current?.revision) conversationChanged(ws,channel);
  if (update.workspace !== state.data.sync_stamp ||
      (channel && (update.channel_available === false || update.channel_revision !== current?.revision ||
        update.room !== (current?.room || ""))))
    await refreshState();
  if (!currentScope(ws, channel)) return;
  if (update.activity_counts_version && update.activity_counts_version !== state.data.activity_counts_version) {
    const counts = await api("/state?activity_counts=1");
    if (!currentScope(ws, channel)) return;
    Object.assign(state.data, counts);
    updateWorkspaceUnread();
    updateActivity(counts.activity_unread, state.data.me.snoozed_until > Date.now() / 1000);
  } else if (update.unread !== state.data.activity_unread) {
    state.data.activity_unread = update.unread;
    updateActivity(update.unread, state.data.me.snoozed_until > Date.now() / 1000);
  }
  if (channel && scheduleVersion !== update.scheduled) {
    scheduleVersion = update.scheduled;
    await loadScheduled();
    if (scheduleVersion === undefined) return;
  }
  if (currentScope(ws, channel)) updateCursor = update.cursor;
}

async function queueUpdate(ws, channel, update) {
  if (!currentScope(ws, channel)) return;
  pendingUpdate = { ws, channel, update };
  if (applyingUpdate) return;
  applyingUpdate = true;
  try {
    while (pendingUpdate) {
      const next = pendingUpdate;
      pendingUpdate = undefined;
      await handleLiveUpdate(next.ws, next.channel, next.update).catch(() => {});
    }
  } finally {
    applyingUpdate = false;
  }
}
async function openThread(id, jump = 0) {
  stopTyping();
  state.thread = id;
  drawerOpen(true);
  $("#drawer-title").textContent = "Thread";
  $("#drawer").setAttribute("aria-label", "Thread");
  const conversation = $("#thread-conversation");
  const channel = selected();
  conversation.textContent = channel ? (channel.kind === "dm" ? "" : "#") + channel.name : "";
  conversation.hidden = !conversation.textContent;
  destroyMarkup(detailsBody);
  detailsBody.replaceChildren(template("thread"));
  const threadForm = $("#thread-form");
  threadForm.hidden = !channel?.joined || !!channel?.archived;
  bindReplyComposer(threadForm, () => ({ channel: state.channel, workspace: state.workspace, thread: id }), {
    scroll: threadScroll(),
    placeholder: conversation.textContent ? `Reply in ${conversation.textContent}` : "Reply in thread",
  });
  watchTyping();
  if (mobileThread.matches) $(".drawer-close").focus({ preventScroll: true });
  threadScroll().addEventListener("scroll", (event) => {
    const box = event.currentTarget;
    const edge = (box.scrollTop < 120 && $("[data-before]:not(:disabled)",box)) ||
      (box.scrollHeight - box.scrollTop - box.clientHeight < 120 && $("[data-after]:not(:disabled)",box));
    if (edge) paginate(edge).catch(showError);
  }, { passive: true });
  renderPending(id);
  await Promise.all([loadTimeline({ section: id, jump }), loadScheduled()]);
}
function closeDrawer() {
  const thread = state.thread;
  if (thread && mobileThread.matches && history.state?.threadEntry) {
    history.back();
    return;
  }
  stopTyping();
  state.thread = 0;
  watchTyping();
  drawerOpen(false);
  local.set(drawerPreference(), "0");
  renderDetails();
  if (thread) {
    setUrl(false);
    $("#channel-title").focus({ preventScroll: true });
  }
}
function nonce() {
  return Array.from(crypto.getRandomValues(new Uint8Array(16)), (byte) =>
    byte.toString(16).padStart(2, "0"),
  ).join("");
}
async function afterWrite(channel = state.channel) {
  if (state.channel !== channel || state.view !== "chat") return;
  await loadTimeline({ scroll: true });
  if (state.thread) await loadTimeline({ section: state.thread });
}
async function upload(file, options = {}) {
  if (!file?.size) return;
  if (file.size > state.data.upload_max) throw Error(`The upload limit is ${(state.data.upload_max / 1048576).toFixed(1)} MiB.`);
  const channel = options.channel || state.channel;
  const args = new URLSearchParams({ nonce: options.nonce || nonce() });
  const form = new FormData();
  form.append("file", file, options.name || file.name || "Attachment");
  const draft = options.caption ?? mentionPayload(composer).trim();
  const quote = state.quote?.id;
  const active = () => channel === state.channel && (!options.workspace || options.workspace === state.workspace);
  let caption = draft;
  const encoder = new TextEncoder();
  while (encoder.encode(caption).length > 3500)
    caption = caption.slice(0, Math.floor(caption.length * 0.84));
  if (caption) form.append("caption", caption);
  if (options.thread) args.set("thread", options.thread);
  if (options.recording) {
    args.set("recording", options.recording.room);
    args.set("thread", options.recording.thread);
  }
  if (quote && !options.recording && !options.keepDraft && active())
    args.set("quote", quote);
  const result = await api(
    path(channel, options.workspace || state.workspace) + "/media?" + args,
    form,
    options.recording ? { headers: { "X-Recording-Ticket": options.recording.ticket } } : {},
  );
  if (!options.recording && !options.keepDraft && active() && state.quote?.id === quote &&
      mentionPayload(composer).trim() === draft) {
    composer.value = "";
    local.remove(draftKey());
    clearContext();
  }
  if (active()) await afterWrite(channel);
  await options.refresh?.();
  return result;
}

function queueKey() {
  return `chat-outbox-${state.data?.me?.id}`;
}
function queued() {
  try {
    return JSON.parse(local.get(queueKey(), "[]"));
  } catch {
    return [];
  }
}
const sending = new Set();
const jobNonce = (job) => job.message.nonce;
function changeQueue(edit, required = false) {
  const serialized = JSON.stringify(edit(queued()));
  local.set(queueKey(), serialized);
  if (required && local.get(queueKey()) !== serialized)
    throw Error("Device storage is full. Your draft is still in the composer.");
}
function replaceJob(job, fields) {
  changeQueue((jobs) => jobs.map((item) =>
    jobNonce(item) === jobNonce(job) ? { ...item, ...fields } : item));
}
function discardJob(key) {
  changeQueue((jobs) => jobs.filter((job) => jobNonce(job) !== key));
  refreshPending();
}
function refreshPending() {
  renderPending();
  if (state.thread) renderPending(state.thread);
  window.dispatchEvent(new Event("chat-outbox"));
}
function renderPending(thread = 0) {
  const messages = thread ? $("#thread-timeline") : timeline;
  renderOutbox(messages, state.workspace, state.channel, thread);
  if (!thread) normalizeDates();
}
function renderOutbox(messages, ws, channel, thread) {
  const me = state.data?.me;
  if (!messages || !me) return;
  const jobs = queued().filter((job) => job.workspace === ws &&
    job.channel === channel && (job.message.thread || 0) === thread);
  const delivered = new Set([...messages.querySelectorAll("[data-message-nonce]")].map((row) => row.dataset.messageNonce));
  for (const job of jobs)
    if (job.sent && messages.querySelector(`[data-message="${Number(job.sent)}"]`)) delivered.add(jobNonce(job));
  if (jobs.some((job) => delivered.has(jobNonce(job))))
    changeQueue((records) => records.filter((job) => !delivered.has(jobNonce(job))));
  const host = [...messages.children].findLast((node) => node.classList.contains("message-page")) || messages;
  const previous = new Map([...messages.querySelectorAll("[data-pending-message]")]
    .map((card) => [card.dataset.pendingMessage, card]));
  for (const job of jobs) {
    const key = jobNonce(job);
    if (delivered.has(key)) continue;
    const reused = previous.get(key);
    previous.delete(key);
    const card = reused || template("pending-message").firstElementChild;
    const busy = sending.has(key);
    card.dataset.pendingMessage = key;
    card.dataset.delivery = busy ? "sending" : job.sent ? "sent" : job.failed ? "failed" : "queued";
    if (!reused) {
      const person = job.author || me, name = personLabel(person);
      const photo = $("[data-pending-avatar]", card), author = $("[data-pending-author]", card);
      photo.innerHTML = avatar(person);
      photo.dataset.user = author.dataset.user = person.id || me.id;
      photo.setAttribute("aria-label", `View profile for ${name}`);
      author.textContent = name;
      $("time", card).dataset.time = job.created || Math.floor(Date.now() / 1000);
      const status = $(".author-status", card);
      status.textContent = person.status_emoji || "";
      status.title = person.status_text || "";
      status.hidden = !status.textContent || (person.status_until && person.status_until < Date.now() / 1000);
      const quote = $("[data-pending-quote]",card);
      $("b",quote).textContent = job.quoteAuthor || "";
      $("span",quote).textContent = job.preview || "";
      quote.hidden = !job.preview;
      previewMessageMarkup($("[data-pending-body]",card), job.message.body);
      prepareTimeline(card);
    }
    $("[data-pending-status]",card).textContent = {
      sending: "Sending…", sent: "Sent", failed: "Failed to send", queued: "Waiting for connection",
    }[card.dataset.delivery];
    const actions = $(".pending-actions",card);
    actions.hidden = busy || !!job.sent || (!job.failed && !job.retryOnConnect);
    $("[data-pending-error]",card).textContent = job.failure || "";
    if (card.parentElement !== host) host.append(card);
  }
  for (const card of previous.values()) card.remove();
}
function personLabel(person) {
  return person.show_display && person.display_name ? person.display_name : person.name;
}
function enqueueMessage(message, quote, scope = state, author = state.data.me) {
  const { name, initials, color, display_name, show_display, id, avatar_version, profile_ws,
    status_emoji, status_text, status_until } = author;
  const job = { channel: scope.channel, workspace: scope.workspace, message,
    created: Math.floor(Date.now() / 1000), preview: quote?.snippet, quoteAuthor: quote?.author,
    author: { name, initials, color, display_name, show_display, id, avatar_version, profile_ws,
      status_emoji, status_text, status_until } };
  if (queued().length >= 40) throw Error("The outbox is full. Retry or discard a message before sending.");
  changeQueue((jobs) => [...jobs, job], true);
  const delivery = sendQueued(job);
  if (job.channel === state.channel && job.workspace === state.workspace &&
      (!message.thread || message.thread === state.thread)) {
    const scroll = message.thread ? threadScroll() : scroller;
    if (!message.thread && state.timelineVersion?.anchored) loadTimeline({ latest: true, scroll: true }).catch(showError);
    if (scroll) scroll.scrollTop = scroll.scrollHeight;
  }
  return delivery;
}
async function sendQueued(job) {
  const key = jobNonce(job), thread = job.message.thread || 0;
  if (sending.has(key) || job.sent) return;
  const current = () => job.workspace === state.workspace && job.channel === state.channel;
  const update = refreshPending;
  if (!navigator.onLine) {
    replaceJob(job, { failed: false, retryOnConnect: true, failure: "" });
    update();
    return;
  }
  sending.add(key);
  update();
  const request = new AbortController();
  const deadline = setTimeout(() => request.abort(), 20000);
  try {
    const { id } = await api(path(job.channel, job.workspace) + "/messages/send", job.message,
      { signal: request.signal });
    replaceJob(job, { sent: id, failed: false, retryOnConnect: false });
  } catch (reason) {
    replaceJob(job, {
      failed: true,
      retryOnConnect: false,
      failure: reason.status ? reason.message : "The connection was interrupted.",
    });
    return;
  } finally {
    clearTimeout(deadline);
    sending.delete(key);
    update();
  }
  window.dispatchEvent(new CustomEvent("chat-outbox-delivered", { detail: job }));
  if (current() && state.view === "chat") {
    const loads = [loadTimeline({ scroll: !thread })];
    if (thread && thread === state.thread) loads.push(loadTimeline({ section: thread }));
    await Promise.allSettled(loads);
  }
  return true;
}
function recoverOutbox() {
  changeQueue((jobs) => jobs.map((job) =>
    job.sent || job.failed || job.retryOnConnect || sending.has(jobNonce(job)) ? job
      : { ...job, failed: true, failure: "Ready to retry." }));
  refreshPending();
}
$("#composer").addEventListener("submit", async (event) => {
  event.preventDefault();
  const body = mentionPayload(composer).trim();
  if (!body || !state.channel) return;
  const current = {
    channel: state.channel,
    workspace: state.workspace,
    id: state.editing,
  };
  const message = { body, quote: state.quote?.id || 0, nonce: nonce() };
  const button = $(".send-button", event.currentTarget);
  if (button.disabled) return;
  const sameConversation = () => state.channel === current.channel && state.workspace === current.workspace;
  const finish = () => {
    local.remove(draftKey());
    composer.value = "";
    clearContext();
    markupInput(composer).focus();
  };
  const command = !current.id && navigator.onLine && /^\/[\da-z_-]+(?:\s|$)/.test(body);
  try {
    if (current.id || command) buttonPending(button, true);
    if (command) {
      const result = await api(path() + "/command", { text: body });
      if (!sameConversation()) return;
      if (result.handled) {
        const reply = $("#command-reply");
        $("p", reply).textContent = result.text || "";
        reply.hidden = !result.text;
        finish();
        await afterWrite(current.channel);
        return;
      }
    }
    if (current.id) {
      await api(path() + "/messages/edit", { id: current.id, body });
      if (!sameConversation()) return;
      finish();
      await afterWrite(current.channel);
    } else {
      enqueueMessage(message, state.quote);
      finish();
    }
  } catch (error) {
    showError(error);
  } finally {
    if (current.id || command) buttonPending(button, false);
  }
});
const composerScopes = new WeakMap();
const composerInfo = (form) => composerScopes.get(form)?.scope() ||
  { channel: state.channel, workspace: state.workspace, thread: 0 };
function bindComposer(form, scope, refresh) {
  const field = form.elements.body;
  composerScopes.set(form, { scope, refresh });
  $("[data-do=toggle-format]",form).setAttribute("aria-pressed", document.documentElement.dataset.format);
  bindMarkup(field);
  bindMentions(field, form, fragment, () => {
    const { channel, workspace } = scope();
    return path(channel, workspace);
  });
  const input = markupInput(field);
  input.addEventListener("keydown", (event) => composerKey(event, field), true);
  input.addEventListener("paste", (event) => {
    const files = [...(event.clipboardData?.files || [])];
    if (!files.length) return;
    event.preventDefault();
    uploadAttachments(form, files).catch(showError);
  }, true);
  const hasFiles = (event) => event.dataTransfer?.types.includes("Files");
  form.addEventListener("dragover", (event) => {
    if (!hasFiles(event)) return;
    event.preventDefault();
    const busy = $(".attach-button", form).disabled;
    event.dataTransfer.dropEffect = busy ? "none" : "copy";
    if (!busy) form.dataset.fileDrop = "";
  }, true);
  form.addEventListener("dragleave", (event) => {
    if (!form.contains(event.relatedTarget)) delete form.dataset.fileDrop;
  });
  form.addEventListener("drop", (event) => {
    delete form.dataset.fileDrop;
    if (!hasFiles(event)) return;
    event.preventDefault();
    event.stopPropagation();
    uploadAttachments(form, [...event.dataTransfer.files]).catch(showError);
  }, true);
  form.elements.attachment.addEventListener("change", (event) => {
    const picker = event.currentTarget;
    const files = [...picker.files];
    picker.value = "";
    uploadAttachments(form, files).catch(showError);
  });
  input.addEventListener("focus", () => { if (form.id !== "composer") watchTyping(form); });
  field.addEventListener("input", () => signalTyping(form));
  input.addEventListener("blur", () => stopTyping(form));
  form.addEventListener("submit", () => stopTyping(form), { capture: true });
}
function bindReplyComposer(form, scope, { scroll, refresh, author, placeholder } = {}) {
  form.dataset.replyComposer = "";
  const indicator = document.createElement("p");
  indicator.className = "typing-notice";
  indicator.setAttribute("role","status");
  indicator.hidden = true;
  form.before(indicator);
  if (placeholder) setMarkupPlaceholder(form.elements.body, placeholder);
  bindComposer(form, scope, refresh);
  form.addEventListener("submit", (event) => {
    event.preventDefault();
    const field = form.elements.body, target = scope();
    const body = mentionPayload(field).trim();
    if (!body || !target.thread) return;
    try {
      enqueueMessage({ body, thread: target.thread, nonce: nonce() }, null, target, author?.() || state.data.me);
      field.value = "";
      syncMarkup(field);
      forgetMentions(field);
      if (scroll) scroll.scrollTop = scroll.scrollHeight;
    } catch (reason) { showError(reason); }
  });
}
bindComposer($("#composer"), () => ({ channel: state.channel, workspace: state.workspace, thread: 0 }));
composer.addEventListener("input", () => {
  if (!state.editing) local.set(draftKey(), composer.value);
});
function composerKey(event, field) {
  if (event.key !== "Enter" || event.isComposing || event.defaultPrevented || field.disabled) return;
  const lineBreak = event.shiftKey || touchKeyboard.matches || state.data?.me?.send_enter === 0;
  if (!(event.ctrlKey || event.metaKey)) {
    if (markupLineBreak(field, lineBreak)) {
      event.preventDefault();
      return;
    }
    if (lineBreak) return;
  }
  event.preventDefault();
  field.form.requestSubmit();
}

function fitComposerViewport() {
  const viewport = window.visualViewport;
  if (!viewport) return;
  const root = document.documentElement;
  let frame, fullHeight = viewport.height, previousWidth = viewport.width;
  let geometry = "";
  function resize() {
    cancelAnimationFrame(frame);
    frame = requestAnimationFrame(() => {
      const visible = viewport.height, width = viewport.width;
      const editing = document.activeElement?.closest(".composer-input");
      if (Math.abs(width - previousWidth) > 30) fullHeight = visible;
      previousWidth = width;
      if (!editing) fullHeight = visible;
      else fullHeight = Math.max(fullHeight, visible);
      const keyboard = touchKeyboard.matches && !!editing && viewport.scale === 1 &&
        Math.max(fullHeight, window.innerHeight) - visible > 90;
      const height = Math.round(visible), top = Math.round(viewport.offsetTop);
      const next = keyboard ? `${height}:${top}` : "";
      if (next === geometry) return;
      const readers = [scroller, threadScroll(), $("#attachment-viewer[open] .meeting-chat-messages"),
        $("#meeting[open] .meeting-chat:not([hidden]) .meeting-chat-messages")];
      const stuck = readers.filter(reader => reader && reader.scrollHeight - reader.scrollTop - reader.clientHeight < 100);
      root.toggleAttribute("data-chat-keyboard", keyboard);
      root.style.setProperty("--chat-viewport-height", `${height}px`);
      root.style.setProperty("--chat-viewport-top", `${top}px`);
      geometry = next;
      for (const reader of stuck) reader.scrollTop = reader.scrollHeight;
    });
  }
  viewport.addEventListener("resize", resize);
  viewport.addEventListener("scroll", resize);
  document.addEventListener("focusin", resize);
  document.addEventListener("focusout", resize);
}
fitComposerViewport();

async function uploadAttachments(form, files) {
  const button = $(".attach-button", form);
  const uploads = files.filter((file) => file.size);
  if (!uploads.length || button.disabled) return;
  const target = composerInfo(form), field = form.elements.body;
  const reply = form.id !== "composer";
  if (!target.channel || (reply && !target.thread)) return;
  const caption = mentionPayload(field).trim();
  buttonPending(button, true);
  try {
    const refresh = composerScopes.get(form)?.refresh;
    for (const [index, file] of uploads.entries()) {
      await upload(file, { ...target, caption: index ? "" : caption, keepDraft: reply || index > 0, refresh });
      if (!index && reply && field.isConnected && mentionPayload(field).trim() === caption) {
        field.value = "";
        syncMarkup(field);
        forgetMentions(field);
      }
    }
  } finally {
    buttonPending(button, false);
  }
}
function format(type, field = composer) {
  const [from, to] = markupSelection(field);
  if (type === "link" && from !== to) {
    const fields = template("link-fields");
    $("[name=label]", fields).value = field.value.slice(from, to);
    modalForm(
      "Insert link",
      fields,
      "Insert",
      (data) => {
        const url = new URL(data.get("url"));
        if (!["http:", "https:"].includes(url.protocol))
          throw Error("Use an HTTP or HTTPS URL.");
        replaceMarkup(
          field,
          data.get("label") ? `[${data.get("label")}](${url.href})` : url.href,
          from,
          to,
        );
      },
    );
    return;
  }
  formatMarkup(field, type);
}
const reactions = createReactions({ api, fragment, showError });
async function emojiPicker({ reactionMessage, field = composer, status = false, onPick } = {}) {
  const box = popup(reactionMessage ? "Add reaction" : status ? "Choose status emoji" : "Insert emoji", template("emoji"));
  const root = $(".emoji-picker", box);
  const { mountEmojiPicker } = await import("/assets/chat/emoji.js");
  await mountEmojiPicker(root, local, async (emoji) => {
    dialog.close();
    try {
      if (onPick) onPick(emoji);
      else if (reactionMessage) reactions.toggle(reactionMessage, emoji);
      else if (status) field.value = emoji;
      else if (field.isConnected) replaceMarkup(field, emoji, ...markupSelection(field));
    } catch (error) {
      showError(error);
    }
  });
}
let attachmentSession;
function previewAttachment(target) {
  const { mime, name, thread, chat: channel } = target.dataset;
  const source = target.getAttribute("href");
  if (!/^\/files\/[a-f0-9]{32}$/.test(source) || !Number(channel) || !Number(thread)) return;
  const layout = template("attachment-viewer");
  const stage = $(".attachment-preview",layout), fallback = $("[data-attachment-fallback]",stage);
  $("#attachment-title",layout).textContent = name;
  $("[data-attachment-download]",layout).href = source + "?download=1";
  let media;
  if (mime.startsWith("image/")) {
    media = document.createElement("img");
    media.alt = name;
  } else if (mime.startsWith("video/") || mime.startsWith("audio/")) {
    media = document.createElement(mime.split("/")[0]);
    media.controls = true;
    media.playsInline = true;
    media.preload = "metadata";
  } else if (mime === "application/pdf") {
    media = document.createElement("iframe");
    media.title = name;
  }
  fallback.hidden = !!media;
  if (media) {
    media.addEventListener("error", () => { media.remove(); fallback.hidden = false; }, { once: true });
    stage.append(media);
    media.src = source + (media.tagName === "IFRAME" ? "?preview=1" : "");
  }
  attachmentSession?.abort();
  destroyMarkup(attachmentViewer);
  attachmentViewer.replaceChildren(layout);
  if (!attachmentViewer.open) attachmentViewer.showModal();
  const controller = new AbortController();
  attachmentSession = controller;
  const scope = { channel: +channel, thread: +thread, workspace: +(target.dataset.workspace || state.workspace) };
  const host = $(".attachment-thread-feed",attachmentViewer), scroller = host.parentElement;
  const form = $("form",attachmentViewer);
  let request;
  const render = () => renderOutbox(host, scope.workspace, scope.channel, scope.thread);
  async function load() {
    request?.abort();
    request = new AbortController();
    const active = request, signal = active.signal;
    const finish = loadingPlaceholder(host, "Loading attachment thread…", true);
    const stick = scroller.scrollHeight - scroller.scrollTop - scroller.clientHeight < 90;
    try {
      const [content, [conversation]] = await Promise.all([
        fragment(path(scope.channel,scope.workspace) + "/timeline?" + new URLSearchParams({ thread: scope.thread, read: "0" }),signal),
        api(`/w/${scope.workspace}/state?conversation=${scope.channel}`,undefined,{ signal }),
      ]);
      if (signal.aborted || controller.signal.aborted) return;
      const replies = [...content.querySelectorAll("article[data-message]")].filter((message) => +message.dataset.message !== scope.thread);
      for (const reply of replies) reply.removeAttribute("id");
      prepareTimeline(content);
      if (replies.length) host.replaceChildren(...replies);
      else {
        const empty = document.createElement("p");
        empty.className = "meeting-chat-empty";
        empty.textContent = "No replies yet.";
        host.replaceChildren(empty);
      }
      form.hidden = !conversation?.joined || !!conversation?.archived;
      render();
      if (stick) scroller.scrollTop = scroller.scrollHeight;
    } catch (reason) {
      if (!signal.aborted && !controller.signal.aborted) {
        host.textContent = reason.message;
        form.hidden = true;
      }
    } finally { finish(); }
  }
  form.hidden = true;
  bindReplyComposer(form, () => scope, { scroll: scroller, refresh: load });
  watchTyping(form);
  const listen = { signal: controller.signal };
  window.addEventListener("chat-outbox", render, listen);
  window.addEventListener("chat-outbox-delivered", ({ detail: job }) => {
    if (job.channel === scope.channel && job.workspace === scope.workspace && job.message.thread === scope.thread)
      load();
  }, listen);
  window.addEventListener("chat-conversation-change", ({ detail }) => {
    if (detail.channel === scope.channel && detail.workspace === scope.workspace) load();
  }, listen);
  controller.signal.addEventListener("abort", () => request?.abort(), { once: true });
  load();
}
let attachmentBackdrop;
attachmentViewer.addEventListener("pointerdown", (event) => {
  attachmentBackdrop = event.target === attachmentViewer;
});
attachmentViewer.addEventListener("click", (event) => {
  if (event.target.closest("[data-attachment-close]") ||
      (attachmentBackdrop && event.target === attachmentViewer)) attachmentViewer.close();
  attachmentBackdrop = false;
});
attachmentViewer.addEventListener("close", () => {
  if (attachmentViewer.open) return;
  attachmentSession?.abort();
  destroyMarkup(attachmentViewer);
  attachmentViewer.replaceChildren();
  watchTyping();
});

function recordMessage(mode, form) {
  if (!navigator.mediaDevices?.getUserMedia || !window.MediaRecorder)
    throw Error("Microphone and camera require HTTPS or localhost.");
  const video = mode === "video";
  const target = composerInfo(form);
  if (!target.channel || (form.id !== "composer" && !target.thread)) return;
  const content = template("record");
  let cleanup;
  const box = popup(video ? "Record a video message" : "Record a voice message", content, {
    close: () => cleanup?.(),
  });
  cleanup = recordClip($(".clip-recorder", box), {
    video,
    maxBytes: state.data.upload_max,
    send: (clip, name) => upload(clip, { ...target, name, caption: "", keepDraft: true,
      refresh: composerScopes.get(form)?.refresh }),
    close: () => dialog.close(),
  });
}

let meeting;
async function runMeeting(action, value) {
  const version = selectedGeneration;
  meeting ??= import("/assets/chat/meeting.js?v=8").then(({ createMeeting }) =>
    createMeeting({ api, path, upload, toast, esc, avatar, getState: () => state, refresh: refreshState,
      template, fragment, prepareTimeline, nonce, renderOutbox, bindReplyComposer, loadingPlaceholder, watchTyping,
      openThread: async (ws, channel, thread) => {
        if (ws !== state.workspace) await switchWorkspace(ws, channel);
        if (state.workspace === ws) await selectChannel(channel, { thread });
      } }),
  ).catch((reason) => {
    meeting = undefined;
    throw reason;
  });
  const controller = await meeting;
  if (version === selectedGeneration) await controller[action](value);
}
const panels = createPanels({
  $,
  api,
  toast,
  popup,
  openDialog,
  bindForm,
  fragment,
  loadingPlaceholder,
  pageProgress,
  buttonPending,
  template,
  confirmAction,
  showPanel,
  selectChannel,
  switchWorkspace,
  refresh: refreshState,
  loadDetails,
  workspacePath,
  path,
  getState: () => state,
  setAccount,
  getChannel: selected,
  viewVersion: () => viewEpoch,
  setViewUrl: setUrl,
  modalForm,
  fillProfileTime,
  csrf,
  jumpToActivity,
  queued,
  discardJob,
});

async function jumpToActivity(data) {
  if (+data.workspace !== state.workspace)
    await switchWorkspace(+data.workspace, +data.chat);
  await selectChannel(+data.chat, { jump: +data.result, thread: +data.thread });
  await refreshState();
}

async function loadScheduled() {
  if (!state.channel || state.view !== "chat" || !navigator.onLine) return;
  scheduleRequest?.abort();
  const request = new AbortController();
  scheduleRequest = request;
  const route = path() + "/scheduled?fragment=1";
  const scopes = [[0, $("#conversation-scheduled")]];
  if (state.thread) scopes.push([state.thread, $("#thread-scheduled")]);
  try {
    await Promise.all(scopes.filter(([, slot]) => slot).map(async ([thread, slot]) => {
      const content = await fragment(route + "&thread=" + thread, request.signal);
      if (request.signal.aborted || !slot.isConnected) return;
      highlightBlocks(content);
      slot.hidden = !$(".scheduled-card", content);
      slot.replaceChildren(content);
    }));
  } catch {
    if (!request.signal.aborted) scheduleVersion = undefined;
  } finally {
    if (scheduleRequest === request) scheduleRequest = undefined;
  }
}

async function bookmarkDialog(target, editing = false) {
  const route = path() + "/resources", generation = selectedGeneration;
  const id = editing ? +target.dataset.bookmarkId : 0;
  const fields = await fragment(route + "?" + new URLSearchParams({
    view: "edit", id, folder: target.dataset.folder || 0,
  }));
  if (generation !== selectedGeneration) return;
  const box = modalForm(editing ? "Edit bookmark" : "Add to bookmarks", fields, "Save", async (data) => {
    const kind = data.get("kind");
    await api(route, { action: "save", id, kind, title: data.get("title"), url: data.get("url"),
      parent: kind === "folder" ? 0 : +data.get("parent") });
    if (generation === selectedGeneration) await loadDetails();
  });
  const form = $("form", box);
  const kind = $("select[name=kind]", form);
  function update() {
    const folder = kind.value === "folder";
    for (const entry of form.querySelectorAll("[data-bookmark-link]")) entry.hidden = folder;
    form.elements.url.required = !folder;
    form.elements.title.required = folder;
    form.elements.title.placeholder = folder ? "Name this folder" : "Use the page title";
  }
  kind.addEventListener("change", update);
  update();
  (kind.value === "folder" ? form.elements.title : form.elements.url).focus();
  form.addEventListener("click", async (event) => {
    if (event.target.closest("[data-bookmark-delete]"))
      return confirmAction(kind.value === "folder" ? "Remove folder" : "Remove bookmark",
        kind.value === "folder" ? "Its links will move to the bookmark bar." : "This will remove the link from the channel.",
        "Remove", async () => {
          await api(route, { action: "delete", id });
          if (generation === selectedGeneration) await loadDetails();
        });
    const direction = +event.target.closest("[data-bookmark-direction]")?.dataset.bookmarkDirection;
    if (!direction) return;
    try {
      const original = +$("select[name=parent] option[selected]", form)?.value || 0;
      await api(route, { action: "move", id, parent: original, direction });
      if (generation === selectedGeneration) await loadDetails();
    } catch (reason) { showError(reason); }
  });
}

const resources = $("#channel-resources");
let draggedBookmark, bookmarkMarker;
function markBookmark(node, side) {
  if (bookmarkMarker) delete bookmarkMarker.dataset.bookmarkDrop;
  bookmarkMarker = node;
  if (node) node.dataset.bookmarkDrop = side;
}
resources.addEventListener("dragstart", (event) => {
  const entry = event.target.closest("[data-bookmark]");
  if (!entry) return;
  draggedBookmark = entry;
  event.dataTransfer.effectAllowed = "move";
  event.dataTransfer.setData("text/plain", entry.dataset.bookmark);
  entry.dataset.bookmarkDragging = "";
});
function clearBookmarkDrag() {
  if (draggedBookmark) delete draggedBookmark.dataset.bookmarkDragging;
  draggedBookmark = null;
  markBookmark(null);
}
resources.addEventListener("dragend",clearBookmarkDrag);
resources.addEventListener("dragleave", (event) => {
  if (!resources.contains(event.relatedTarget)) markBookmark(null);
});
function bookmarkDrop(event) {
  const target = event.target, root = target.closest("[data-bookmark-root]");
  if (!draggedBookmark || !root) return;
  const row = target.closest("[data-bookmark]");
  if (row === draggedBookmark) return;
  const folder = target.closest("[data-drop-folder]"), nested = draggedBookmark.classList.contains("bookmark-item");
  if (folder && row === folder.closest("[data-bookmark]") && nested) {
    const { left, width } = folder.getBoundingClientRect();
    const middle = event.clientX > left + width * 0.24 && event.clientX < left + width * 0.76;
    if (folder.tagName !== "SUMMARY" || middle)
      return { parent: +folder.dataset.dropFolder, before: 0, node: folder, side: "inside" };
  }
  if (row && row.dataset.parent !== "0" && !nested) return;
  if (!row) return { parent: 0, before: 0, node: root, side: "end" };
  const rect = row.getBoundingClientRect();
  const after = row.dataset.parent === "0" ? event.clientX > rect.left + rect.width * 0.5 :
    event.clientY > rect.top + rect.height * 0.5;
  let next = row.nextElementSibling;
  while (next && (next === draggedBookmark || !next.dataset.bookmark)) next = next.nextElementSibling;
  return { parent: +row.dataset.parent, before: after ? +(next?.dataset.bookmark || 0) : +row.dataset.bookmark,
    node: row, side: after ? "after" : "before" };
}
resources.addEventListener("dragover", (event) => {
  const destination = bookmarkDrop(event);
  markBookmark(destination?.node, destination?.side);
  if (destination) {
    event.preventDefault();
    event.dataTransfer.dropEffect = "move";
  }
});
resources.addEventListener("drop", async (event) => {
  const destination = bookmarkDrop(event);
  if (!destination) return clearBookmarkDrag();
  event.preventDefault();
  const generation = selectedGeneration, id = +draggedBookmark.dataset.bookmark;
  clearBookmarkDrag();
  try {
    await api(path() + "/resources", { action: "move", id, parent: destination.parent, before: destination.before });
    if (generation === selectedGeneration) await loadDetails();
  } catch (reason) { showError(reason); }
});

async function channelPins() {
  const route = path(), generation = selectedGeneration;
  const load = (before = 0) => fragment(route + "/resources?view=pins&before=" + before);
  const content = await load();
  if (generation !== selectedGeneration) return;
  const box = popup("Pinned messages", content);
  messageTimes(box);
  highlightBlocks(box);
  $(".dialog-content", box).onclick = async (event) => {
    const target = event.target.closest("[data-pin-jump],[data-unpin],[data-more-pins]");
    if (!target) return;
    try {
      if (target.dataset.pinJump) {
        dialog.close();
        await selectChannel(state.channel, { jump: +target.dataset.pinJump, thread: +target.dataset.thread });
      } else if (target.dataset.unpin) {
        await api(route + "/messages/unpin", { id: +target.dataset.unpin });
        target.closest(".pin-row").remove();
        if (!$(".pin-row", box)) $(".dialog-content", box).replaceChildren(await load());
        await Promise.all([loadDetails(), loadTimeline()]);
      } else {
        target.replaceWith(await load(+target.dataset.morePins));
        messageTimes(box);
        highlightBlocks(box);
      }
    } catch (reason) { showError(reason); }
  };
}

function scheduleTime(fields, due) {
  const now = new Date();
  const later = new Date(now.getTime() + 3600000);
  const tomorrow = new Date(now.getFullYear(), now.getMonth(), now.getDate() + 1, 9);
  const monday = new Date(now.getFullYear(), now.getMonth(), now.getDate() + ((8 - now.getDay()) % 7 || 7), 9);
  const sendAt = $("[name=send_at]", fields);
  sendAt.min = localDateTime(now.getTime() / 1000);
  sendAt.value = localDateTime(due || (later.getDate() === now.getDate() ? later : tomorrow).getTime() / 1000);
  const clock = new Intl.DateTimeFormat(undefined, { hour: "numeric", minute: "2-digit", ...clockOptions() });
  const choices = [
    ["later", "Today", later, later.getDate() === now.getDate()],
    ["tomorrow", "Tomorrow", tomorrow, true],
    ["monday", new Intl.DateTimeFormat(undefined, { weekday: "long" }).format(monday), monday, +monday !== +tomorrow],
  ].map(([key, name, date, show]) => {
    const button = $("[data-schedule-preset=" + key + "]", fields);
    const value = localDateTime(date.getTime() / 1000);
    button.textContent = `${name} at ${clock.format(date)}`;
    button.hidden = !show;
    button.onclick = () => {
      sendAt.value = value;
      sync();
    };
    return [button, value];
  });
  function sync() {
    for (const [button, value] of choices)
      button.setAttribute("aria-pressed", String(!button.hidden && sendAt.value === value));
  }
  sendAt.addEventListener("input", sync);
  sync();
}

function schedule(field) {
  const target = composerInfo(field.form), thread = target.thread;
  if (field !== composer && !thread) return;
  if (state.editing && !thread) return toast("Finish editing before scheduling a message.");
  const body = mentionPayload(field).trim();
  if (!body) return toast("Write a message first.");
  const route = path(target.channel, target.workspace), quote = thread ? 0 : state.quote?.id || 0;
  const fields = template("schedule-fields");
  scheduleTime(fields);
  const key = nonce();
  return modalForm("Schedule message", fields, "Schedule send", async (data) => {
    const due = Math.round(new Date(data.get("send_at")).getTime() / 1000);
    await api(route + "/scheduled", { body, quote, thread, nonce: key, due });
    if (field.isConnected) {
      field.value = "";
      syncMarkup(field);
      forgetMentions(field);
      if (!thread) {
        local.remove(draftKey());
        clearContext();
      }
      if (path() === route) await loadScheduled();
      await composerScopes.get(field.form)?.refresh?.();
    }
    toast("Message scheduled.");
  });
}

async function refreshScheduledView() {
  if (state.view === "scheduled") await panels.scheduled({ history: false });
  else await loadScheduled();
}

async function editScheduled(target) {
  const base = workspacePath(), version = viewEpoch, id = +target.dataset.scheduleId;
  const content = await fragment(base + "/scheduled/" + id);
  if (base !== workspacePath() || version !== viewEpoch) return;
  const editor = $("[data-schedule-edit]", content);
  const field = $("textarea", editor);
  const route = base + "/c/" + editor.dataset.channel;
  restoreMentionPayload(field, field.value);
  const fields = template("schedule-fields");
  scheduleTime(fields, +editor.dataset.due);
  $("[data-focus]", fields).removeAttribute("data-focus");
  fields.prepend(editor);
  const box = modalForm("Edit scheduled message", fields, "Save scheduled message", async (data) => {
    const due = Math.round(new Date(data.get("send_at")).getTime() / 1000);
    await api(route + "/scheduled", { id, generation: +editor.dataset.generation, due, body: mentionPayload(field).trim() });
    await refreshScheduledView();
    toast("Scheduled message updated.");
  });
  bindMarkup(field);
  bindMentions(field, $("form", box), fragment, () => route);
}

function cancelScheduled(target) {
  const route = workspacePath() + "/scheduled";
  return confirmAction("Cancel scheduled message", "The message will be removed from the queue.", "Cancel message", async () => {
    await api(route, { id: +target.dataset.scheduleId, generation: +target.dataset.generation });
    await refreshScheduledView();
    toast("Scheduled message canceled.");
  });
}

function conversationAction(action, title, detail) {
  const base = path(), id = state.channel;
  return confirmAction(title, detail, title, async () => {
    await api(base + "/details/" + action, {});
    if (["hide", "delete", "leave"].includes(action)) {
      state.data.channels = state.data.channels.filter((row) => row.id !== id);
      const next = state.data.channels.find((row) => !row.pinnedConversation && !row.archived);
      if (next) await selectChannel(next.id, { force: true });
      else {
        ++selectedGeneration;
        state.channel = 0;
        state.thread = 0;
        timeline.replaceChildren();
        showPanel("chat", template("empty-workspace"));
        setUrl(false);
      }
    }
    await refreshState();
    if (state.channel) await loadDetails();
  });
}

const operations = {
  sidebar: () => sidebarOpen(!grid.classList.contains("side-open")),
  "dismiss-side": () => {
    if (grid.classList.contains("side-open")) sidebarOpen(false);
    else closeDrawer();
  },
  "retry-message": (target) => {
    const key = target.closest("[data-pending-message]").dataset.pendingMessage;
    const job = queued().find((item) => jobNonce(item) === key);
    if (job) return sendQueued(job);
  },
  "discard-message": (target) => discardJob(target.closest("[data-pending-message]").dataset.pendingMessage),
  back: () => history.back(),
  forward: () => history.forward(),
  recent: showRecent,
  "mention-profile": async (target) => {
    const at = viewEpoch, ws = state.workspace;
    const done = pageProgress("Loading profile…");
    try {
      const content = await fragment(`/w/${ws}/profiles/${Number(target.dataset.user)}`);
      if (ws === state.workspace && at === viewEpoch) {
        fillProfileTime(content);
        openDialog(content);
      }
    } finally {
      done();
    }
  },
  "edit-own-profile": () => {
    dialog.close();
    return panels.preferences("profile");
  },
  "own-profile": () => panels.profile(state.data.me.id),
  "toggle-format": async () => {
    const current = state.data.me;
    const me = await api(workspacePath() + "/account/advanced", {
      format_toolbar: current.format_toolbar === 0,
      send_enter: current.send_enter !== 0, timezone_warning: current.timezone_warning !== 0,
    });
    setAccount(me);
    applyPreferences(me);
  },
  schedule: (target) => schedule(target.form.elements.body),
  "schedule-reply": (target) => schedule(target.form.elements.body),
  "edit-scheduled": editScheduled,
  "cancel-scheduled": cancelScheduled,
  "mark-read": async () => {
    await api(path() + "/details/mark-read", {});
    await refreshState();
    toast("Conversation marked as read.");
  },
  "archive-chat": () => conversationAction("archive", "Archive channel", "Members can still search the history. Sending and calls are paused until restored."),
  "restore-chat": () => conversationAction("restore", "Restore channel", "Members will be able to send messages and start calls again."),
  "delete-chat": () => conversationAction("delete", "Delete channel", "Permanently remove the channel, its message history, and its attachments."),
  "hide-chat": () => conversationAction("hide", "Close direct message", "It moves to Archived conversations until you reopen it or someone sends a new message."),
  "leave-channel": () => conversationAction("leave", "Leave channel", "This channel will disappear from your sidebar."),
  "make-channel-private": () => conversationAction("make-private", "Make channel private", "Current members keep access. Other people will need an invitation to see the channel and its history."),
  "open-attachment": previewAttachment,
  "bookmark-add": (target) => bookmarkDialog(target),
  "bookmark-edit": (target) => bookmarkDialog(target, true),
  "channel-pins": channelPins,
  "dismiss-command": () => { $("#command-reply").hidden = true; },
  chat: () => state.channel && selectChannel(state.channel),
  "cancel-dm": () => {
    if (history.state?.dmFromChat) history.back();
    else if (state.channel) return selectChannel(state.channel, { push: false });
    else showPanel("chat", template("empty-workspace"));
  },
  help: () => popup("Using Super Simple Chat", template("help")),
  details: () => {
    if (!grid.classList.contains("no-drawer")) closeDrawer();
    else {
      local.set(drawerPreference(), "1");
      drawerOpen(true);
      if (channelFragments) renderDetails();
      else return loadDetails();
    }
  },
  "close-drawer": closeDrawer,
  latest: async () => {
    await loadTimeline({ scroll: true, latest: true });
    setUrl(true, { t: state.thread });
  },
  "jump-date": (target) => jumpToDate(+target.dataset.day),
  "cancel-context": () => clearContext(!!state.editing),
  attach: (target) => target.form.elements.attachment.click(),
  emoji: (target) => emojiPicker({ field: target.closest("form").elements.body }),
  "status-emoji": (target) => emojiPicker({ field: target.form.elements.emoji, status: true }),
  "preference-emoji": (target) => emojiPicker({ onPick: (emoji) => {
    const name = target.dataset.preferenceEmoji, fields = target.form.elements;
    if (["reaction_1","reaction_2","reaction_3"].some((key) => key !== name && fields[key].value === emoji))
      throw Error("Each quick reaction needs a different emoji.");
    fields[name].value = emoji;
    $("span",target).textContent = emoji;
  } }),
  "record-voice": (target) => recordMessage("voice", target.form),
  "record-video": (target) => recordMessage("video", target.form),
  call: () => {
    if (!state.data.calls) return popup("Calls aren’t configured", template("calls-unavailable"));
    if (selected().room) return runMeeting("join", selected().room);
    const fields = template("call-fields");
    $("select", fields).value = state.data.me.call_mode || "video";
    return modalForm(
          "Start a call",
          fields,
          "Start call",
          async (data) => {
            dialog.close();
            await runMeeting("start", data.get("mode")).catch(showError);
            return false;
          },
        );
  },
  "join-call": () => selected().room && runMeeting("join", selected().room),
  "join-history-call": (target) => runMeeting("join", target.dataset.room),
  "open-call-thread": (target) => {
    const thread = +target.dataset.thread;
    setUrl(true, { t: thread });
    return openThread(thread);
  },
  "join-channel": async () => {
    const generation = selectedGeneration;
    await api(path() + "/details/join", {});
    state.timelineVersion = null;
    await refreshState();
    if (generation === selectedGeneration && !state.timelineVersion) await loadTimeline();
    toast("You joined the channel.");
  },
  install: async () => {
    const prompt = installPrompt;
    installPrompt = null;
    if (prompt) {
      try {
        await prompt.prompt();
        return;
      } catch {}
    }
    popup("Install Super Simple Chat", template("install"));
  },
  signout: async () => {
    await preparePush(api).then((device) => configurePush(api, false, device)).catch(() => {});
    await api("/auth/signout", {});
    location.replace("/login");
  },
  ...panels.actions,
};
window.addEventListener("beforeinstallprompt", (event) => {
  installPrompt = event;
});
window.addEventListener("appinstalled", () => { installPrompt = null; });
document.addEventListener("mousedown", (event) => {
  if (event.button === 0 && event.target.closest(".composer-format [data-format]")) event.preventDefault();
});
let openMessageMenu;
function closeMessageMenu(restoreFocus = false) {
  if (!openMessageMenu) return;
  const { menu, trigger, listeners, moved } = openMessageMenu;
  openMessageMenu = undefined;
  listeners.abort();
  trigger.setAttribute("aria-expanded", "false");
  if (menu.matches(":popover-open")) menu.hidePopover();
  trigger.before(...moved);
  if (restoreFocus && trigger.isConnected) trigger.focus({ preventScroll: true });
  if (timelineDeferred) {
    timelineDeferred = false;
    /* After the caller's action: opening another menu defers the refresh again. */
    queueMicrotask(() => refreshTimelines().catch(() => {}));
  }
}
function showMessageMenu(article, trigger, keyboard) {
  const menu = $(".message-menu", article);
  if (!menu) return;
  if (openMessageMenu?.menu === menu) return closeMessageMenu(true);
  closeMessageMenu();
  const edit = $("[data-edit-deadline]", menu);
  if (edit) edit.hidden = +edit.dataset.editDeadline * 1000 <= Date.now();
  const listeners = new AbortController();
  const options = { signal: listeners.signal };
  const moved = [...trigger.parentElement.querySelectorAll(".quick-reactions, .message-reply-action")]
    .filter((action) => getComputedStyle(action).display === "none");
  menu.prepend(...moved);
  openMessageMenu = { menu, trigger, listeners, moved };
  trigger.setAttribute("aria-expanded", "true");
  function position() {
    if (!menu.isConnected) return closeMessageMenu();
    const anchor = trigger.getBoundingClientRect();
    const { offsetLeft = 0, offsetTop = 0, width = innerWidth, height = innerHeight } = window.visualViewport || {};
    const gutter = 12;
    const below = anchor.bottom + 5;
    const above = anchor.top - menu.offsetHeight - 5;
    const maxY = offsetTop + height - menu.offsetHeight - gutter;
    menu.style.top = `${Math.max(offsetTop + gutter, below <= maxY ? below : above)}px`;
    menu.style.left = `${Math.max(offsetLeft + gutter, Math.min(anchor.right, offsetLeft + width - gutter) - menu.offsetWidth)}px`;
  }
  menu.showPopover({ source: trigger });
  position();
  document.addEventListener("scroll", position, { ...options, capture: true });
  window.visualViewport?.addEventListener("resize", position, options);
  document.addEventListener("pointerdown", (event) => {
    if (!menu.contains(event.target) && !trigger.contains(event.target)) closeMessageMenu();
  }, { ...options, capture: true });
  document.addEventListener("focusin", (event) => {
    if (!menu.contains(event.target) && !trigger.contains(event.target)) closeMessageMenu();
  }, options);
  document.addEventListener("keydown", (event) => {
    if (event.key !== "Escape") return;
    event.preventDefault();
    event.stopPropagation();
    closeMessageMenu(true);
  }, { ...options, capture: true });
  menu.addEventListener("toggle", () => {
    if (!menu.matches(":popover-open")) closeMessageMenu();
  }, options);
  if (keyboard) [...menu.querySelectorAll("button")].find((item) => item.getClientRects().length)?.focus({ preventScroll: true });
}
document.addEventListener("click", async (event) => {
  const target = event.target.closest("button,a");
  if (!target || event.defaultPrevented || event.button !== 0) return;
  const data = target.dataset;
  try {
    if (target.classList.contains("attachment-image")) {
      const attachment = $(".attachment-open",target.nextElementSibling);
      if (attachment) previewAttachment(attachment);
      return;
    }
    if (data.channel) {
      if (event.metaKey || event.ctrlKey || event.shiftKey) return;
      event.preventDefault();
      const recentWorkspace = +data.recentWorkspace;
      if (recentWorkspace && recentWorkspace !== state.workspace) await switchWorkspace(recentWorkspace, +data.channel);
      else await selectChannel(+data.channel);
      if (recentWorkspace && target.isConnected && dialog.open) {
        focused = $("#channel-title");
        dialog.close();
      }
      return;
    }
    if (data.switch) {
      await switchWorkspace(+data.switch);
      return;
    }
    if (data.collapse) {
      const key = collapseKey(target);
      const collapsed = local.get(key) !== "1";
      local.set(key, collapsed ? "1" : "0");
      toggleSection(target, collapsed);
      return;
    }
    if (data.before || data.after) {
      await paginate(target);
      return;
    }
    if (data.format) {
      format(data.format, target.closest("form")?.elements.body || composer);
      return;
    }
    if (data.do && operations[data.do]) {
      if (target.tagName === "A" && (event.metaKey || event.ctrlKey || event.shiftKey || event.altKey)) return;
      if (target.tagName === "A") event.preventDefault();
      await operations[data.do](target);
      return;
    }
    if (data.action && target.closest(".message")) {
      const article = target.closest(".message"),
        id = +article.dataset.message;
      if (data.action === "more") return showMessageMenu(article, target, event.detail === 0);
      if (target.closest(".message-menu")) closeMessageMenu();
      if (data.action === "thread") {
        setUrl(true, { t: id });
        return void (await openThread(id));
      }
      if (data.action === "react") return void (await emojiPicker({ reactionMessage: article }));
      if (data.action === "reaction") {
        if (target.getAttribute("aria-disabled") !== "true") reactions.toggle(article, data.emoji);
        return;
      }
      if (data.action === "quote") {
        const text = ($(".message-body", article)?.innerText || $(".file-card strong", article)?.textContent || "Attachment")
          .trim().replace(/\s+/g, " ");
        const characters = Array.from(text);
        const snippet = characters.length > 200 ? characters.slice(0, 199).join("") + "…" : text;
        state.quote = { id, author: article.dataset.author, snippet };
        state.editing = 0;
        updateComposerContext();
        markupInput(composer).focus();
        return;
      }
      if (data.action === "edit") {
        const body = $(".message-body", article);
        state.editing = id;
        state.quote = null;
        restoreMentionPayload(composer, body.dataset.source ?? body.textContent);
        syncMarkup(composer);
        updateComposerContext();
        markupInput(composer).focus();
        return;
      }
      if (data.action === "delete")
        return void confirmAction(
          "Delete message",
          "This removes the content and attachments. A note will show who deleted the message.",
          "Delete",
          async () => {
            await api(path() + "/messages/delete", { id });
            if (state.timelineVersion?.anchored && timeline.contains(article)) await loadTimeline({ jump: id });
            else await afterWrite();
            toast("Message deleted.");
          },
        );
      await api(path() + "/messages/" + data.action, { id, emoji: data.emoji });
      if (data.action === "pin" || data.action === "unpin") {
        await Promise.all([loadTimeline(), loadDetails()]);
        if (state.thread) await loadTimeline({ section: state.thread });
        toast(data.action === "pin" ? "Message pinned." : "Message unpinned.");
      } else await afterWrite();
      if (data.action === "follow" || data.action === "unfollow")
        toast(data.action === "follow" ? "Following this thread." : "Unfollowed this thread.");
      if (data.action === "save")
        toast(
          target.classList.contains("marked")
            ? "Removed from saved."
            : "Message saved.",
        );
    }
  } catch (error) {
    showError(error);
  }
});
document.addEventListener("keydown", (event) => {
  if (progressToken) return;
  if (event.key === "Escape") {
    if (attachmentViewer.open && !dialog.open) return;
    if (!dialog.open && state.view === "search" && state.channel) {
      event.preventDefault();
      selectChannel(state.channel, { push: false }).catch(showError);
    }
    if (dialog.open) {
      event.preventDefault();
      dialog.close();
    }
    window.dispatchEvent(new Event("chat-close-profile"));
    window.dispatchEvent(new Event("chat-close-workspace"));
    if (grid.classList.contains("side-open")) sidebarOpen(false);
    else if (innerWidth <= 920 && !grid.classList.contains("no-drawer")) closeDrawer();
  }
  if ((event.metaKey || event.ctrlKey) && event.key.toLowerCase() === "k") {
    event.preventDefault();
    operations.search();
  }
});
async function openLocation(params) {
  const view = params.get("view"), m = +params.get("m"), t = +params.get("t");
  const w = +params.get("w") || state.workspace, c = +params.get("c");
  const options = { history: false };
  if (w && w !== state.workspace) await switchWorkspace(w, c, null);
  if (c && (!view || c !== state.channel)) await selectChannel(c, { push: view ? null : false, jump: m, thread: t });
  if (view === "dm") await panels.composeDM(options);
  else if (view === "activity") await panels.activity(params.get("unread") === "1", options);
  else if (view === "preferences") await panels.preferences(params.get("tab") || "profile", options);
  else if (view === "search") await panels.search(params.get("q") || "", options);
  else if (view === "scheduled") await panels.scheduled(options);
  else if (view === "archived") await panels.archived(options);
  else if (view === "people" || view === "channels") await panels.directory(view, {
    q: params.get("q") || "", filter: params.get("filter") || "", after: +params.get("after") || 0,
  }, options);
  else if (view === "groups") await panels.groups(+params.get("after") || 0, options);
  else if (view === "files") await panels.files({
    q: params.get("q") || "", filter: params.get("filter") || "", before: +params.get("before") || 0,
  }, options);
  else if (view === "profile") await panels.profile(params.get("profile") || +params.get("user"), options);
  else if (view === "saved" || view === "threads") await panels.resultPage(view, options);
  else if (view === "settings") await panels.settings(params.get("tab") || "general", options);
  else if (view === "bots") await panels.bots(+params.get("bot") || 0, +params.get("after") || 0, options);
  else if (view === "analytics") await panels.analytics(params.get("scope") || "workspace", +params.get("days") || 30, options);
  else if (!c && state.channel) await selectChannel(state.channel, { push: false });
}
window.addEventListener("popstate", () => {
  if (initialized) openLocation(readLocation(location.pathname + location.search, state.data.workspaces)).catch(showError);
});
let reconnectingOutbox = false;
async function retryOfflineQueue() {
  if (reconnectingOutbox || !initialized || !navigator.onLine || document.hidden) return;
  reconnectingOutbox = true;
  try {
    for (const job of queued()) {
      if (!navigator.onLine) break;
      if (job.retryOnConnect) await sendQueued(job);
    }
  } finally { reconnectingOutbox = false; }
}
function connectivity(event) {
  onlineLabel.hidden = navigator.onLine;
  watchLive();
  if (navigator.onLine && (!document.hidden || event?.type === "online" || event?.type === "resume")) {
    live.wake();
    secondaryTyping?.connection.wake();
    void panels.syncActivity();
    if (state.timelineVersion?.unseen) refreshTimelines().catch(() => {});
  }
  retryOfflineQueue().catch(showError);
}
window.addEventListener("online", connectivity);
window.addEventListener("offline", connectivity);
window.addEventListener("pagehide", () => {
  live.stop();
  secondaryTyping?.connection.stop();
});
window.addEventListener("pageshow", connectivity);
document.addEventListener("visibilitychange", connectivity);
document.addEventListener("resume", connectivity);
let scrollRefresh;
scroller.addEventListener("scroll", () => {
  if (!state.timelineVersion || (selected()?.revision === state.timelineVersion.revision &&
      (document.hidden || !state.timelineVersion.unseen))) return;
  clearTimeout(scrollRefresh);
  scrollRefresh = setTimeout(() => refreshTimelines().catch(() => {}), 180);
}, { passive: true });
async function boot() {
  const root = await api("/state");
  state.data = root;
  const openAt = readLocation(startLocation, root.workspaces);
  const ws =
    root.workspaces.find((w) => w.id === Number(openAt.get("w"))) ||
    root.workspaces[0];
  if (ws) await switchWorkspace(ws.id, Number(openAt.get("c")), null);
  else {
    await syncSidebar();
    showPanel("chat", template("no-workspaces"));
  }
  const detected = Intl.DateTimeFormat().resolvedOptions().timeZone;
  if (detected && detected !== root.me.detected_timezone) {
    const base = state.workspace ? workspacePath() : "";
    const me = await api(base + "/account/detect-zone", { timezone: detected }).catch(() => null);
    if (me) setAccount(me);
  }
  const initialChannel = +openAt.get("c");
  if ((!initialChannel || initialChannel === state.channel) &&
      !openAt.has("view") && !openAt.has("m") && !openAt.has("t")) {
    if (state.view === "chat") setUrl(false);
  } else await openLocation(openAt);
  initialized = true;
  recoverOutbox();
  connectivity();
  setInterval(() => {
    if (!document.hidden && state.data?.me?.message_time === "relative") messageTimes(document);
  }, 15000);
  setInterval(() => {
    if (!document.hidden && navigator.onLine) {
      refreshState().catch(() => {});

    }
  }, 45000);
}
navigator.serviceWorker?.addEventListener("message", (event) => {
  if (event.data?.type === "chat-open-activity") {
    const work = state.data?.workspaces?.find(({ url_key }) => url_key === event.data.workspace);
    const ready = work && work.id !== state.workspace ? switchWorkspace(work.id, 0, null) : Promise.resolve();
    ready.then(() => panels.activity()).catch(showError);
  }
});
boot().catch(showError);
