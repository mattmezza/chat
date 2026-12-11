import { bindMentions, configurePush, forgetMentions, mentionPayload, preparePush, restoreMentionPayload } from "../panels/account.js";
import { resizePanels } from "./layout.js";
import { liveUpdates } from "./live.js";
import { messageSoundsInBackground } from "./message-sound.js";
import { unlockNotificationAudio } from "../media/notification-sounds.js";
import { incomingCalls } from "./incoming-calls.js";
import { readLocation, returnLocation, screenLocation } from "../navigation.js";
import { afterExit } from "../motion.js";
import {
  bindMarkup, destroyMarkup, formatMarkup, highlightBlocks, markupInput, markupLineBreak,
  markupSelection, replaceMarkup, setMarkupPlaceholder, syncMarkup,
} from "/assets/chat/markup.js";
import { dismissReadNotifications, observeActivity } from "./read-activity.js";
import { createReactions } from "./reactions.js";
import { canPost, clockOptions } from "./presentation.js";
import { loadAttachmentImages } from "../timeline/image-preview.js";
import { bindSlashCommands, isSlashCommand, watchSlashReplies } from "./slash-commands.js";

export function startWorkspace({
  update, updateMini, createPanels, mountRecent, mountPending, mountThread, mountAttachment,
  mountScheduleFields, mountPopup, mountPromptFields, mountNotice, mountPlaceholder, dayDivider,
  timelineFragment, reactionFragment, navigateUpdate,
}) {
const $ = (selector, root = document) => root.querySelector(selector);
const csrf = $("meta[name=csrf-token]").content;
observeActivity(document.body, ids => api("/activity", { ids }));
const grid = $("#body-grid");
const drawer = $("#drawer");
const detailsBody = $("#drawer-body");
const threadScroll = () => $(".thread-reader",detailsBody);
const scroller = $("#chat-scroll");
const mobileThread = matchMedia("(max-width: 620px), (max-width: 920px) and (pointer: coarse)");
const mobileSidebar = matchMedia("(max-width: 620px)");
const touchKeyboard = matchMedia("(pointer: coarse)");
const timeline = $("#timeline");
history.scrollRestoration = "manual";
let lastBottom;
function followNewest() {
  scroller.scrollTop = scroller.scrollHeight;
  lastBottom = scroller.scrollTop;
}
// Images, web fonts and the surrounding panels can finish laying out after the messages arrive.
const timelineResize = new ResizeObserver(() => {
  if (lastBottom === undefined || !scroller.clientHeight) return;
  const previous = Math.min(lastBottom, scroller.scrollHeight - scroller.clientHeight);
  if (scroller.scrollTop >= previous - 1) followNewest();
  else lastBottom = undefined;
});
timelineResize.observe(timeline);
timelineResize.observe(scroller);
const composer = $("#message-body");
const dialog = $("#dialog");
const dialogBody = $("#dialog-body");
const updateNotes = $("#app-update-notes");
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
unlockNotificationAudio();
const notifyMessage = messageSoundsInBackground(local);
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
const workspace = () =>
  state.data?.workspaces?.find((w) => w.id === state.workspace);
const selected = () =>
  state.data?.channels?.find((c) => c.id === state.channel);
const path = (channel = state.channel, ws = state.workspace) =>
  `/w/${ws}/c/${channel}`;
const workspacePath = () => `/w/${state.workspace}`;
const callInvites = incomingCalls({
  update, toast,
  join: (call) => runMeeting("join", call.room, call),
  decline: (call) => api(path(call.channel, call.workspace) + "/meeting/decline", { room: call.room }),
});
function syncIncomingCalls() {
  if (!navigator.onLine || !state.workspace || state.data.me.incoming_calls === 0) return callInvites.clear();
  callInvites.sync(state.workspace, state.data.incoming_calls, state.data.me.call_sound);
}
const recentLimit = 12;
const recentKey = () => `chat-recent-${state.data.me.id}`;
let toastTimer, installPrompt, focused, refreshTask, viewEpoch = 0;
let selectedGeneration = 0,
  workspaceNavigation = 0;
let initialized = false;
let modalOptions = {};
let detailRequest, channelDetails;
let dmSession;
let closeSlashSuggestions;
let collapsed = new Set();
let scheduleVersion;
const scheduledEdits = new WeakMap();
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
  update({ toast: text, toastVisible: true });
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => update({ toastVisible: false }), 3850);
}
function showError(error) {
  toast(error.message || "Something went wrong.");
}
const relativeTime = new Intl.RelativeTimeFormat(undefined, { numeric: "auto", style: "long" });
const compactRelativeTime = new Intl.RelativeTimeFormat(undefined, { numeric: "auto", style: "short" });
const englishCompactTime = /^en(?:-|$)/.test(compactRelativeTime.resolvedOptions().locale);
const compactTimestamps = matchMedia("(max-width: 620px)");
compactTimestamps.addEventListener("change", () => messageTimes(document));
function messageTimes(target) {
  const now = Math.floor(Date.now() / 1000);
  const relative = state.data?.me?.message_time === "relative";
  document.documentElement.dataset.messageTime = relative ? "relative" : "clock";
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
  const previewsWereHidden = root.dataset.previews === "false";
  setTheme(me.theme && me.theme !== "device" ? me.theme : "light");
  root.dataset.accent = me.accent && me.accent !== "workspace" ? me.accent : workspace()?.color || "harbor";
  root.dataset.font = me.font || "default";
  root.dataset.radius = me.corner_radius || "medium";
  root.dataset.clock = me.clock || "locale";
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
    ["compactMobileOnly", "compact_mobile_only", false],
    ["messageAvatars", "show_message_avatars", true],
    ["hideAvatarsOnMobile", "hide_message_avatars_on_mobile", false],
    ["previews", "previews", true], ["unreadOnly", "unread_only", false],
    ["linkPreviews", "link_previews", true],
    ["railLabels", "rail_labels", true], ["motion", "reduced_motion", false],
    ["contrast", "high_contrast", false],
  ]) root.dataset[attr] = String(me[key] == null ? fallback : Boolean(me[key]));
  if (previewsWereHidden && root.dataset.previews === "true") loadAttachmentImages(document);
  const key = workspace()?.url_key;
  if (key) {
    local.set("chat-active-workspace", key);
    const { themeChoice, accent, font, radius, gradient, motion } = root.dataset;
    local.set("chat-workspace-preferences:" + key, JSON.stringify({ themeChoice, accent, font, radius, gradient, motion }));
  }
  for (const toggle of document.querySelectorAll("[data-do=toggle-format]"))
    toggle.setAttribute("aria-pressed", root.dataset.format);
  update({ hideComposerHint: touchKeyboard.matches, sendWithEnter: me.send_enter !== 0 });
  if (["clock", "message_time"].some((key) => lastClock[key] !== me[key])) {
    lastClock = { clock: me.clock, message_time: me.message_time };
    messageTimes(document);
  }
}
let lastClock = {};
touchKeyboard.addEventListener("change", () => update({ hideComposerHint: touchKeyboard.matches }));

function updateActivity(count = 0, snoozing = false) {
  update({ unread: count, snoozing });
  if (!count) void dismissReadNotifications();
  if (navigator.setAppBadge && count && !snoozing) navigator.setAppBadge(count).catch(() => {});
  else if (navigator.clearAppBadge) navigator.clearAppBadge().catch(() => {});
}

function updateWorkspaceUnread() {
  update({ data: state.data });
}

let editTimer, nextEditDeadline = Infinity;
function scheduleEditExpiry(target) {
  const now = Date.now();
  let next = nextEditDeadline;
  for (const edit of target.querySelectorAll(".message-edit-action:not([hidden])")) {
    const deadline = +edit.dataset.editDeadline * 1000;
    if (deadline <= now) {
      if (document.activeElement === edit) $(".message-more", edit.parentElement)?.focus({ preventScroll: true });
      edit.hidden = true;
    } else next = Math.min(next, deadline);
  }
  if (next >= nextEditDeadline) return;
  clearTimeout(editTimer);
  nextEditDeadline = next;
  editTimer = setTimeout(() => {
    nextEditDeadline = Infinity;
    scheduleEditExpiry(document);
  }, Math.min(next - now, 2147483647));
}

function syncCallHistoryButtons(target) {
  for (const button of target.querySelectorAll("[data-do=join-history-call]"))
    button.disabled = !navigator.onLine;
}

function prepareTimeline(target) {
  reactions.prepare(target);
  messageTimes(target);
  loadAttachmentImages(target);
  highlightBlocks(target);
  scheduleEditExpiry(target);
  syncCallHistoryButtons(target);
}

// Timeline rows are static snapshots, including older pages held in the scroll window.
function observeStatusExpiry() {
  const selector = ".avatar-status-badge";
  let timer, next = Infinity;
  function check(badges) {
    const now = Date.now();
    let earliest = next;
    for (const badge of badges) {
      if (!badge.isConnected) continue;
      const expires = Number(badge.dataset.statusUntil) * 1000;
      const expired = expires > 0 && expires <= now;
      if (badge.hidden !== expired) badge.hidden = expired;
      if (expires > now) earliest = Math.min(earliest, expires);
    }
    if (earliest >= next) return;
    clearTimeout(timer);
    next = earliest;
    timer = setTimeout(refresh, Math.min(next - now, 2147483647));
  }
  function refresh() {
    clearTimeout(timer);
    next = Infinity;
    update({ now: Date.now() / 1000 });
    check(document.querySelectorAll(`${selector}[data-status-until]`));
  }
  new MutationObserver(records => {
    const badges = new Set();
    for (const record of records) {
      if (record.type === "attributes") badges.add(record.target);
      for (const node of record.addedNodes) {
        if (!(node instanceof Element)) continue;
        if (node.matches(selector)) badges.add(node);
        for (const badge of node.querySelectorAll(`${selector}[data-status-until]`)) badges.add(badge);
      }
    }
    check(badges);
  }).observe(document.body, { subtree: true, childList: true, attributes: true, attributeFilter: ["data-status-until"] });
  document.addEventListener("visibilitychange", () => { if (!document.hidden) refresh(); });
  refresh();
}
observeStatusExpiry();

function releaseDialog() {
  destroyMarkup(dialogBody);
  modalOptions.close?.();
  panels.clearDialog?.();
}
function openDialog(content, options = {}) {
  if (!dialog.open) focused = document.activeElement;
  /* Release the previous view if the dialog reopened during its exit. */
  panels.cancelDialogRequest();
  modalOptions.dismiss?.();
  releaseDialog();
  modalOptions = options;
  dialog.inert = false;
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
function popup(title, fields, options, form) {
  const { content, close } = mountPopup({ title, content: fields?.content, ...form });
  return openDialog(content, {
    dismiss: options?.dismiss,
    close() {
      options?.close?.();
      fields?.close?.();
      close();
    },
  });
}
function loadingPlaceholder(host, label, skeleton = false) {
  let dispose;
  const timer = setTimeout(() => {
    if (host.isConnected && !host.childElementCount)
      dispose = mountPlaceholder(host, { label, skeleton });
  }, 180);
  return () => {
    clearTimeout(timer);
    dispose?.();
  };
}
let progressToken, progressFocus, progressTimer;
function pageProgress(label) {
  const status = $("#page-progress"), token = Symbol();
  if (!progressToken) progressFocus = document.activeElement;
  progressToken = token;
  update({ progressLabel: label, progressing: true });
  clearTimeout(progressTimer);
  const show = () => {
    update({ progressVisible: true });
    if (!dialog.open) status.focus({ preventScroll: true });
  };
  if (status.hidden) progressTimer = setTimeout(show, 180);
  return () => {
    if (progressToken !== token) return;
    progressToken = null;
    clearTimeout(progressTimer);
    update({ progressing: false, progressVisible: false });
    if ((document.activeElement === status || document.activeElement === document.body) && !dialog.open &&
        !document.querySelector("#attachment-viewer[open], #meeting[open]")) {
      const target = progressFocus?.isConnected && progressFocus.getClientRects().length
        ? progressFocus : $("#panel-page:not([hidden]) h1") || timeline.closest("[tabindex]");
      target?.focus({ preventScroll: true });
    }
    progressFocus = null;
  };
}
function buttonPending(button, active) {
  button.disabled = active;
  if (active) button.setAttribute("aria-busy", "true");
  else button.removeAttribute("aria-busy");
}
function modalForm(title, fields, label, submit, intro) {
  return popup(title, fields, undefined, {
    label, submit, intro, onSuccess: () => { if (dialog.open) dialog.close(); },
  });
}
dialog.addEventListener("cancel", (event) => {
  event.preventDefault();
  dialog.close();
});
dialog.addEventListener("close", () => {
  if (dialog.open) return;
  dialog.inert = true;
  panels.cancelDialogRequest();
  const closing = modalOptions;
  closing.dismiss?.();
  delete closing.dismiss;
  focused?.focus?.();
  afterExit(dialog, () => {
    if (modalOptions !== closing || dialog.open) return;
    releaseDialog();
    modalOptions = {};
  });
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
  return modalForm(title, mountPromptFields({ kind: "confirm", value: body }), label, callback);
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

function collapseKey(section) {
  return `chat-collapse-${state.data.me.id}-${state.workspace}-${section}`;
}

function syncSidebar() {
  const { data } = state;
  const now = Date.now() / 1000;
  applyPreferences(data.me);
  updateActivity(data.activity_unread, data.me.snoozed_until > now);
  const sections = ["channels", "direct", ...(data.sections || []).map(({ id }) => `custom-${id}`)];
  collapsed = new Set(sections.filter((key) => local.get(collapseKey(key)) === "1"));
  update({ data, workspace: workspace(), now, collapsed });
}

function refreshHeader() {
  const channel = selected();
  if (!channel) return;
  const dm = channel.kind === "dm";
  updateThreadPosting(channel);
  let timezone = "";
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
      timezone = `It’s ${new Intl.ListFormat().format(unusual.slice(0, 3))}${unusual.length > 3 ? " and outside working hours for others" : ""}. You can schedule this message for later.`;
    }
  }
  update({ channel, timezone });
  updateComposerContext();
  for (const card of document.querySelectorAll(".call-history:has([data-do=join-history-call])")) {
    if (card.dataset.callRoom === channel.room && !channel.archived) continue;
    if (!timeline.contains(card) && !detailsBody.contains(card)) continue;
    $("[data-do=join-history-call]", card)?.remove();
    const id = Number(card.dataset.message), thread = detailsBody.contains(card) ? id : 0;
    timelineFragment(path() + "/timeline?" + new URLSearchParams({ around: id, thread, read: "0" })).then((content) => {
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
  update({ sideOpen: open });
  if (!open) window.dispatchEvent(new Event("chat-close-workspace"));
}
function drawerOpen(open) {
  if (!open && grid.clientWidth > 920 && !grid.classList.contains("no-drawer"))
    drawer.style.setProperty("--closing-drawer-width", `${drawer.offsetWidth}px`);
  update({ drawerOpen: open, ...(open && { drawerThread: state.thread }) });
  fitPanels();
}
function updateMobileLayout() {
  update({ mobileThread: mobileThread.matches, mobileSidebar: mobileSidebar.matches });
}
mobileThread.addEventListener("change", updateMobileLayout);
mobileSidebar.addEventListener("change", updateMobileLayout);
updateMobileLayout();
function renderDetails() {
  if (!state.thread && channelDetails) {
    if (clearThread && grid.classList.contains("no-drawer")) {
      const closing = clearThread;
      panels.renderDetails(channelDetails, { drawer: false });
      afterExit(drawer, () => {
        if (clearThread === closing && !state.thread && grid.classList.contains("no-drawer")) disposeThread();
      });
      return;
    }
    disposeThread();
    if (!grid.classList.contains("no-drawer")) update({ drawerThread: 0 });
    panels.renderDetails(channelDetails);
  }
}

async function loadDetails() {
  if (!state.channel) return;
  detailRequest?.abort();
  const request = new AbortController();
  detailRequest = request;
  const channel = state.channel;
  const generation = selectedGeneration;
  if (!channelDetails) update({ resourcesLoading: true });
  const clean = !channelDetails && !state.thread && !grid.classList.contains("no-drawer")
    ? loadingPlaceholder(detailsBody, "Loading channel details…") : undefined;
  try {
    const content = await api(path(channel) + "/details/details?data=1", undefined, { signal: request.signal });
    if (request.signal.aborted || generation !== selectedGeneration) return;
    state.canManageChannel = !!content.can_manage;
    channelDetails = content;
    update({ details: channelDetails });
    if (state.thread) panels.renderDetails(channelDetails, { drawer: false });
    else renderDetails();
  } catch (reason) {
    if (!request.signal.aborted && generation === selectedGeneration) throw reason;
  } finally {
    clean?.();
    if (detailRequest === request) {
      detailRequest = undefined;
      if (generation === selectedGeneration) update({ resourcesLoading: false });
    }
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
  const recent = mountRecent();
  popup("Recent chats", recent, {
    dismiss: () => {
      request.abort();
      trigger.setAttribute("aria-expanded", "false");
    },
    close: () => {
      for (const name of ["--recent-left", "--recent-top", "--recent-height", "--recent-width", "--recent-motion-y"])
        dialog.style.removeProperty(name);
    },
  });
  focused = trigger;
  trigger.setAttribute("aria-expanded", "true");
  function position() {
    const bounds = trigger.getBoundingClientRect();
    const { offsetLeft = 0, offsetTop = 0, width = innerWidth, height = innerHeight } = window.visualViewport || {};
    const gutter = 8, preferredHeight = 360, panelWidth = Math.min(380, width - 2 * gutter);
    const below = offsetTop + height - bounds.bottom - 2 * gutter;
    const above = bounds.top - offsetTop - 2 * gutter;
    const placeAbove = below < preferredHeight && above > below;
    dialog.style.setProperty("--recent-motion-y", placeAbove ? "6px" : "-6px");
    const panelHeight = Math.max(gutter, Math.min(preferredHeight, placeAbove ? above : below));
    dialog.style.setProperty("--recent-width", `${panelWidth}px`);
    dialog.style.setProperty("--recent-height", `${panelHeight}px`);
    dialog.style.setProperty("--recent-left", `${Math.max(offsetLeft + gutter, Math.min(bounds.left, offsetLeft + width - gutter - panelWidth))}px`);
    const top = placeAbove ? bounds.top - panelHeight : bounds.bottom;
    dialog.style.setProperty("--recent-top", `${top + (placeAbove ? -gutter : gutter)}px`);
  }
  position();
  window.addEventListener("resize", position, options);
  window.visualViewport?.addEventListener("resize", position, options);
  const ids = recentChannels().filter((id) => state.view !== "chat" || id !== state.channel);
  try {
    if (!navigator.onLine) throw Error("Reconnect to load recent chats.");
    const params = new URLSearchParams({ channels: JSON.stringify(ids), data: "1" });
    const items = await api("/recent-chats?" + params, undefined, { signal: request.signal });
    if (!request.signal.aborted) recent.update({ items });
  } catch (error) {
    if (!request.signal.aborted) recent.update({ error: error.message });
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

async function loadTimeline({ scroll = false, jump = 0, day = 0, section = 0, latest = false, live = false } = {}) {
  if (!state.channel || !navigator.onLine) return;
  const generation = selectedGeneration;
  const route = path() + "/timeline";
  const slot = section ? $("#thread-timeline") : timeline;
  if (!slot || (!section && state.timelineVersion?.anchored && !jump && !day && !latest)) return;
  const first = !slot.querySelector(".message-page");
  const order = Symbol();
  slot.chatOrder = order;
  slot.chatLoading = order;
  const args = new URLSearchParams();
  const markRead = !document.hidden && !dmSession;
  if (!markRead) args.set("read", "0");
  if (section) args.set("thread", section);
  if (jump) args.set("around", jump);
  if (day) args.set("day", day);
  const clean = first && section ? loadingPlaceholder(slot, "Loading messages…") : undefined;
  if (first && !section) update({ timelineLoading: true });
  if (first) slot.setAttribute("aria-busy", "true");
  const threadBox = section ? threadScroll() : null;
  const threadAtBottom = threadBox && threadBox.scrollHeight - threadBox.scrollTop - threadBox.clientHeight < 100;
  let result;
  try {
    result = await timelineFragment(route + "?" + args);
  } finally {
    clean?.();
    if (slot.chatOrder === order) {
      slot.removeAttribute("aria-busy");
      if (first && !section && generation === selectedGeneration) update({ timelineLoading: false });
    }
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
  if (first && !section && !jump && !day) page.classList.add("motion-page");
  const following = section ? threadAtBottom : scroller.scrollHeight - scroller.scrollTop - scroller.clientHeight < 90;
  if (live && !first && following) {
    const lastMessage = slot.querySelector(".message-page:not([data-older]) > article[data-message]:last-of-type");
    const newest = page.querySelector(":scope > article[data-message]:last-of-type");
    if (newest && (!lastMessage || +newest.dataset.message > +lastMessage.dataset.message) &&
        !pendingViews.get(slot)?.has(newest.dataset.messageNonce)) newest.classList.add("motion-new-message");
  }
  if (!section) {
    const scrollBefore = scroller.scrollTop;
    const nearBottom = scroller.scrollHeight - scrollBefore - scroller.clientHeight < 90;
    const focus = Number(page.dataset.focusMessage) || jump;
    if (!jump && !day && !latest && slot.querySelector(".message-page[data-older]")) {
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
      unseen: !markRead && !!Number(page.dataset.latest),
    };
    if (jump || day || latest) {
      timeline.style.removeProperty("padding-top");
      timeline.style.removeProperty("padding-bottom");
    }
    update({ anchored: state.timelineVersion.anchored });
    renderPending();
    if (focus) reveal(focus);
    else if (scroll || first || nearBottom)
      followNewest();
    else scroller.scrollTop = scrollBefore;
  } else {
    slot.replaceChildren(page);
    if (section === state.thread) updateThreadPosting(selected());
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
      message.before(dayDivider(time));
    }
  }
}
function reveal(id, scope = timeline) {
  if (scope === timeline) lastBottom = undefined;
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
  if (dmSession) args.set("read", "0");
  if (thread) args.set("thread", thread);
  buttonPending(button, true);
  try {
    const result = await timelineFragment(path() + "/timeline?" + args);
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
  if (!scroller.clientHeight) return;
  if (!state.timelineVersion?.anchored && scroller.scrollHeight - scroller.scrollTop - scroller.clientHeight <= 1)
    lastBottom = scroller.scrollTop;
  else if (lastBottom !== undefined && scroller.scrollTop < lastBottom - 1)
    lastBottom = undefined;
  const closeToTop = scroller.scrollTop < 180;
  const closeToBottom = scroller.scrollHeight - scroller.scrollTop - scroller.clientHeight < 180;
  const edge = (closeToTop && $("[data-before]:not(:disabled)",timeline)) ||
    (closeToBottom && $("[data-after]:not(:disabled)",timeline));
  if (edge) paginate(edge).catch(showError);
}, { passive: true });

function jumpToDate(when) {
  const fields = mountPromptFields({ kind: "date", value: when });
  modalForm("Jump to date", fields, "Jump", async (values) => {
    const day = new Date(values.get("day") + "T00:00:00");
    if (Number.isNaN(+day)) throw Error("Choose a date.");
    await loadTimeline({ day: Math.floor(+day / 1000) });
    focused = scroller;
    const target = Number($(".message-page[data-focus-message]",timeline)?.dataset.focusMessage);
    setUrl(true, { m: target });
  });
}
function updateComposerContext() {
  const channel = selected();
  const label = channel ? (channel.kind === "dm" ? channel.name : "#" + channel.name) : "";
  setMarkupPlaceholder(composer, state.editing ? "Edit message" : label ? `Message ${label}` : "Write a message");
  update({ editing: state.editing, quote: state.quote });
}
const draftKey = () =>
  `chat-draft-${state.data?.me?.id}-${state.workspace}-${state.channel || "dm-" + (dmSession?.draft?.signature || "")}`;
function clearContext(reset = false) {
  clearScheduledEdit(composer.form, false);
  closeSlashSuggestions?.();
  state.quote = null;
  state.editing = 0;
  if (reset) composer.value = local.get(draftKey());
  syncMarkup(composer);
  forgetMentions(composer);
  updateComposerContext();
}
let closeEmpty;
function clearEmpty() {
  closeEmpty?.();
  closeEmpty = null;
}
function showEmptyWorkspace(kind) {
  panels.clear();
  const { content, close } = mountNotice(kind);
  showPanel("chat", content);
  closeEmpty = close;
}
function showChat() {
  clearEmpty();
  clearDM();
  ++viewEpoch;
  state.view = "chat";
  update({ panel: false, view: state.view });
  panels.clear?.();
  $("#panel-page").replaceChildren();
  watchLive();
}
function showPanel(nav, content, { history: updateHistory = true, params } = {}) {
  clearEmpty();
  const previous = clearDM();
  if (previous !== undefined) resetConversation(previous);
  ++viewEpoch;
  const panel = $("#panel-page");
  const opening = panel.hidden || state.view !== nav;
  state.view = nav;
  update({ panel: true, view: nav });
  if (content) {
    if (nav === "preferences") {
      $(".preference-content", content)?.classList.add("motion-page");
    } else if (opening) {
      for (const element of content.children) element.classList.add("motion-page");
    }
    highlightBlocks(content);
    panel.replaceChildren(content);
  }
  panel.scrollTop = 0;
  sidebarOpen(false);
  drawerOpen(false);
  if (nav !== "chat") setUrl(updateHistory, params);
  const heading = $("h1", panel);
  if (heading) {
    document.title = `${heading.textContent}${workspace()?.name ? " · " + workspace().name : ""} · Super Simple Chat`;
    if (progressToken) progressFocus = heading;
    else heading.focus();
  }
  watchLive();
}
function clearDM() {
  const session = dmSession;
  if (!session) return;
  session.draft?.request?.abort();
  dmSession = undefined;
  update({ dm: null });
  return session.workspace === state.workspace ? session.previous : 0;
}

function resetConversation(id) {
  stopTyping();
  lastBottom = undefined;
  selectedGeneration++;
  state.channel = id;
  state.thread = 0;
  state.canManageChannel = false;
  channelDetails = null;
  update({ channel: null, timezone: "", details: null, commandReply: "", anchored: false, typing: "", timelineLoading: false, resourcesLoading: false });
  closeMessageMenu();
  disposeThread();
  panels.clearDetails();
  state.timelineVersion = null;
  clearOutbox(timeline);
  timeline.replaceChildren();
  timeline.style.removeProperty("padding-top");
  timeline.style.removeProperty("padding-bottom");
  clearScheduled($("#conversation-scheduled"));
  scheduleVersion = undefined;
  clearContext(true);
}

async function fetchConversation(id, ws, signal) {
  const [channel] = await api(`/w/${ws}/state?conversation=${id}`, undefined, { signal });
  if (ws !== state.workspace || signal?.aborted || !channel) return;
  if (!state.data.channels.some((entry) => entry.id === id))
    state.data.channels.push({ ...channel, pinnedConversation: true });
  return channel;
}

async function composeDM({ history: push = true } = {}) {
  if (!state.workspace) return;
  if (!dmSession) {
    clearEmpty();
    panels.clear();
    $("#panel-page").replaceChildren();
    dmSession = { workspace: state.workspace, previous: state.channel };
    ++viewEpoch;
    state.view = "dms";
    resetConversation(0);
    update({ panel: false, view: state.view });
    renderDM([]);
    drawerOpen(false);
    document.title = `New direct message · ${workspace().name} · Super Simple Chat`;
    setUrl(push);
    watchLive();
  }
  sidebarOpen(false);
  const session = dmSession;
  if (!session.browser) {
    const { default: Browser } = await import("../panels/MemberBrowser.svelte");
    if (session !== dmSession) return;
    session.browser = Browser;
    renderDM([]);
  }
  $("#dm-recipient-search").focus({ preventScroll: true });
}

function readDMRecipients(route, filters, signal) {
  return api(route + "?" + new URLSearchParams({ data: "1", ...filters }), undefined, { signal });
}

function renderDM(recipients, status) {
  update({ dm: { recipients, browser: dmSession.browser, read: readDMRecipients, pick: pickDMRecipient, ...status } });
}

function pickDMRecipient(id, name) {
  const session = dmSession;
  if (!session) return false;
  const picked = session.draft?.recipients || [];
  if (picked.length === 8 && !picked.some(person => person.id === id)) {
    toast("A group message can have up to nine people.");
    return false;
  }
  const recipients = picked.some(person => person.id === id) ? picked.filter(person => person.id !== id) : [...picked, { id, name }];
  void lookupDM(session, recipients);
}

async function lookupDM(session, recipients) {
  session.draft?.request?.abort();
  const users = recipients.map(person => person.id).sort((a, b) => a - b);
  const request = new AbortController();
  const draft = { recipients, users, signature: users.join(","), request };
  session.draft = draft;
  resetConversation(0);
  drawerOpen(false);
  renderDM(recipients, { pending: Boolean(users.length) });
  watchLive();
  if (!users.length) return;
  try {
    const { id } = await api(`/w/${session.workspace}/direct-messages/lookup`, { users }, { signal: request.signal });
    if (id && !state.data.channels.some(channel => channel.id === id))
      await fetchConversation(id, session.workspace, request.signal);
    if (request.signal.aborted) return;
    if (id) resetConversation(id);
    draft.ready = true;
    renderDM(recipients, { ready: true, existing: Boolean(id) });
    if (id) {
      refreshHeader();
      watchLive();
      renderPending();
      await Promise.all([loadTimeline({ scroll: true }), loadDetails()]);
    }
  } catch (error) {
    if (request.signal.aborted) return;
    if (draft.ready) showError(error);
    else renderDM(recipients, { error: error.message });
  }
}

async function dmTarget(draft, ws) {
  if (!draft?.ready || dmSession?.draft !== draft || ws !== state.workspace) return;
  if (state.channel && !selected()?.pinnedConversation) return state.channel;
  if (!draft.opening) {
    draft.opening = api(`/w/${ws}/settings/dm`, { users: draft.users }).then(async ({ id }) => {
      if (dmSession?.draft !== draft || ws !== state.workspace) return;
      if (!state.data.channels.some(channel => channel.id === id)) await fetchConversation(id, ws, draft.request.signal);
      if (draft.request.signal.aborted) return;
      if (id !== state.channel) {
        const previous = draftKey();
        state.channel = id;
        if (composer.value) local.set(draftKey(), composer.value);
        local.remove(previous);
        refreshHeader();
        watchLive();
      }
      return id;
    }).finally(() => { draft.opening = null; });
  }
  return draft.opening;
}

async function finishDM(draft, id) {
  if (!draft || dmSession?.draft !== draft || state.channel !== id) return;
  await selectChannel(id, { push: false });
  await refreshState();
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
      channel = await fetchConversation(id, ws);
    } finally {
      done();
    }
    if (ws !== state.workspace || !channel) return;
  }
  const returning = state.view !== "chat";
  const leavingThread = state.thread && !thread;
  const change = id !== state.channel || force;
  if (change) resetConversation(id);
  showChat();
  sidebarOpen(false);
  if (push !== null) rememberConversation(id);
  setUrl(push, { m: jump, t: thread });
  refreshHeader();
  renderPending();
  const revealDetails = innerWidth > 920 && local.get(drawerPreference(), local.get("chat-drawer", "1")) === "1";
  if (!change && !jump && !thread) {
    if (leavingThread) state.thread = 0;
    if (returning || leavingThread) drawerOpen(revealDetails);
    if (leavingThread) {
      stopTyping();
      renderDetails();
      watchTyping();
      if (!channelDetails) await loadDetails();
    }
    if (returning && revealDetails) await loadDetails();
    if (!state.timelineVersion || state.timelineVersion.anchored)
      await loadTimeline({ scroll: true, latest: true });
    else {
      if (returning) await refreshTimelines();
      followNewest();
    }
    return;
  }
  drawerOpen(revealDetails);
  if (revealDetails) {
    destroyMarkup(detailsBody);
    detailsBody.replaceChildren();
  }
  await Promise.all([
    thread && openThread(thread, jump).catch(showError),
    loadTimeline({ scroll: true, jump: jump ? thread || jump : 0, latest: !jump }),
    loadDetails(),
  ]);
}
async function loadWorkspace(id) {
  const query = document.hidden ? "?presence=0" : "";
  const data = await api(`/w/${id}/state${query}`);
  let next = data.next_channel;
  while (next) {
    const page = await api(`/w/${id}/state?channels=1&after=${next}`);
    data.channels.push(...page.channels);
    next = page.next_channel;
  }
  return data;
}
async function switchWorkspace(id, target = 0, push = true, initial = {}) {
  const navigation = ++workspaceNavigation;
  const done = pageProgress("Opening workspace…");
  let dataset;
  try {
    dataset = initial.data ?? await loadWorkspace(id);
  } finally {
    done();
  }
  if (navigation !== workspaceNavigation) return;
  state.data = dataset;
  state.workspace = id;
  syncIncomingCalls();
  if (target && !dataset.channels.some((row) => row.id === target)) {
    try {
      const [channel] = await api(`/w/${id}/state?conversation=${target}`);
      if (channel) dataset.channels.push({ ...channel, pinnedConversation: true });
    } catch (reason) { if (reason.status !== 404) throw reason; }
    if (navigation !== workspaceNavigation) return;
  }
  const channel = dataset.channels.find((row) => row.id === target) || dataset.channels[0];
  syncSidebar();
  if (channel) await selectChannel(channel.id, { push, force: true, jump: initial.jump, thread: initial.thread });
  else {
    state.channel = 0;
    drawerOpen(false);
    showEmptyWorkspace("empty-workspace");
    setUrl(push);
  }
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
  syncIncomingCalls();
}
async function refreshWorkspace(ws) {
  const writes = accountWrites;
  const fresh = await loadWorkspace(ws);
  if (ws !== state.workspace) return;
  const previous = selected();
  if (previous && !fresh.channels.some((row) => row.id === previous.id) && conversationVisible()) {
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
  syncIncomingCalls();
  await syncSidebar();
  if (ws !== state.workspace) return;
  if (dmSession?.draft && state.channel && !selected()) {
    await lookupDM(dmSession, dmSession.draft.recipients);
    return;
  }
  if (state.view === "chat" && state.channel && !selected()) {
    if (fresh.channels.length) await selectChannel(fresh.channels[0].id, { force: true });
    else {
      ++selectedGeneration;
      state.channel = 0;
      state.thread = 0;
      clearOutbox(timeline);
      timeline.replaceChildren();
      showEmptyWorkspace("empty-workspace");
      setUrl(false);
    }
    return;
  }
  refreshHeader();
  if (conversationVisible() && state.channel && selected()) await loadDetails();
  if ((profilesChanged || editWindowChanged) && conversationVisible() && state.thread)
    await loadTimeline({ section: state.thread });
  await refreshTimelines();
}

let timelineDeferred = false;
const conversationVisible = () => state.view === "chat" || state.view === "dms";
async function refreshTimelines() {
  if (!conversationVisible() || !state.channel) return;
  if (openMessageMenu) {
    timelineDeferred = true;
    return;
  }
  const revision = selected()?.revision;
  const nearBottom = scroller.scrollHeight - scroller.scrollTop - scroller.clientHeight < 170;
  const needsRead = state.timelineVersion?.unseen && !document.hidden && !dmSession;
  if (nearBottom && !state.timelineVersion?.anchored && (needsRead || revision !== state.timelineVersion?.revision) &&
      ![...timeline.querySelectorAll("audio,video")].some((el) => !el.paused))
    await loadTimeline({ live: true });
  if (state.thread && Number($("#thread-timeline .message-page")?.dataset.revision) !== selected()?.revision)
    await loadTimeline({ section: state.thread, live: true });
}

const liveChannel = () => conversationVisible() ? state.channel : 0;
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
  if (node.id === "conversation-typing") update({ typing: text });
  else {
    node.textContent = text;
    node.hidden = !count;
  }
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
  if (scheduledEdits.has(form) || !form.elements.body.value.trim()) return stopTyping(form);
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
      syncIncomingCalls();
      await syncSidebar();
      showEmptyWorkspace("no-workspaces");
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
  notifyMessage(state.data.me.id, update.sound_activity, update.message_sound);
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
let clearThread;
function updateThreadPosting(channel) {
  const form = $("#thread-form");
  if (!form) return;
  const page = $("#thread-timeline .message-page");
  const locked = page?.dataset.threadLocked === "1";
  const status = $("#thread-posting-notice");
  form.hidden = !page || locked || !canPost(channel);
  status.textContent = locked ? "This thread is locked." :
    channel?.joined && !channel.archived && !canPost(channel) ? "Posting is restricted in this channel." : "";
  status.hidden = !status.textContent;
}
function disposeThread() {
  if (!clearThread) return;
  destroyMarkup(detailsBody);
  clearScheduled($("#thread-scheduled"));
  clearOutbox($("#thread-timeline"));
  clearThread();
  clearThread = null;
}

async function openThread(id, jump = 0) {
  stopTyping();
  state.thread = id;
  drawerOpen(true);
  const conversation = $("#thread-conversation").textContent;
  disposeThread();
  panels.clearDrawer?.();
  detailsBody.replaceChildren();
  clearThread = mountThread(detailsBody, { disabled: true });
  const threadForm = $("#thread-form");
  bindReplyComposer(threadForm, () => ({ channel: state.channel, workspace: state.workspace, thread: id }), {
    scroll: threadScroll(),
    placeholder: conversation ? `Reply in ${conversation}` : "Reply in thread",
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
  await Promise.all([loadTimeline({ section: id, jump }), loadScheduled({ threadOnly: true })]);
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
  if (state.channel !== channel || !conversationVisible()) return;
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
const pendingViews = new WeakMap();
function clearOutbox(messages) {
  for (const row of pendingViews.get(messages)?.values() || []) row.close();
  pendingViews.delete(messages);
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
  const rendered = pendingViews.get(messages) || new Map();
  pendingViews.set(messages, rendered);
  const visible = new Set();
  for (const job of jobs) {
    const key = jobNonce(job);
    if (delivered.has(key)) continue;
    visible.add(key);
    let row = rendered.get(key);
    const fresh = !row;
    if (!row) {
      const person = job.author || me;
      row = mountPending({ job, key, person: { ...person, id: person.id || me.id } });
      row.card.classList.add("motion-new-message");
      rendered.set(key, row);
    }
    const busy = sending.has(key);
    row.update({
      state: busy ? "sending" : job.sent ? "sent" : job.failed ? "failed" : "queued",
      actions: !busy && !job.sent && (!!job.failed || !!job.retryOnConnect),
      failure: job.failure,
    });
    if (row.card.parentElement !== host) host.append(row.card);
    if (fresh) prepareTimeline(row.card);
  }
  for (const [key, row] of rendered) {
    if (visible.has(key)) continue;
    row.close();
    rendered.delete(key);
  }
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
  if (current() && conversationVisible()) {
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
  const form = event.currentTarget;
  if (scheduledEdits.has(form)) return saveScheduledEdit(form);
  const body = mentionPayload(composer).trim();
  if (!body) return;
  const draft = dmSession?.draft;
  const source = composer.value;
  const generation = selectedGeneration;
  const current = {
    channel: state.channel,
    workspace: state.workspace,
    id: state.editing,
  };
  const message = { body, quote: state.quote?.id || 0, nonce: nonce() };
  const button = $(".send-button", event.currentTarget);
  if (button.disabled) return;
  const sameConversation = () => state.channel === current.channel && state.workspace === current.workspace &&
    (!draft || dmSession?.draft === draft);
  const finish = () => {
    local.remove(draftKey());
    composer.value = "";
    clearContext();
    markupInput(composer).focus();
  };
  const command = !current.id && isSlashCommand(source);
  try {
    if (command && !navigator.onLine) throw Error("Go online to run a slash command.");
    if (draft || current.id || command) buttonPending(button, true);
    if (draft && !current.id) current.channel = await dmTarget(draft, current.workspace);
    if (!current.channel || !sameConversation()) return;
    if (command) {
      const route = path();
      const result = await api(route + "/command", { text: source.trimEnd() });
      const active = () => selectedGeneration === generation && route === path() && conversationVisible();
      if (!active() || !sameConversation()) return;
      if (!result.handled) throw Error("This slash command is unavailable in this conversation.");
      update({ commandReply: result.text || "" });
      if (composer.value === source && !state.editing) finish();
      if (result.receipt) watchSlashReplies(api, route, result.receipt, active, replies => {
        const previous = $("#command-reply:not([hidden]) p")?.textContent;
        update({ commandReply: [previous, ...replies].filter(Boolean).join("\n\n") });
      });
      await afterWrite(current.channel);
      await finishDM(draft, current.channel);
      return;
    }
    if (current.id) {
      await api(path() + "/messages/edit", { id: current.id, body });
      if (!sameConversation()) return;
      finish();
      await afterWrite(current.channel);
    } else {
      enqueueMessage(message, state.quote);
      finish();
      await finishDM(draft, current.channel);
    }
  } catch (error) {
    showError(error);
  } finally {
    if (draft || current.id || command) buttonPending(button, false);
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
  bindMentions(field, form, api, () => {
    const { channel, workspace } = scope();
    return channel ? path(channel, workspace) : `/w/${workspace}`;
  });
  const input = markupInput(field);
  if (field === composer) closeSlashSuggestions = bindSlashCommands(field, api,
    () => state.channel && !state.editing && !scheduledEdits.has(form) && canPost(selected()) ? path() : null);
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
    const busy = scheduledEdits.has(form) || $(".attach-button", form).disabled;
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
    if (scheduledEdits.has(form)) return saveScheduledEdit(form);
    if ($(".send-button", form).disabled) return;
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
  if (!state.editing && !scheduledEdits.has(composer.form)) local.set(draftKey(), composer.value);
});
function composerKey(event, field) {
  if (event.key !== "Enter" || event.isComposing || event.keyCode === 229 || event.defaultPrevented || field.disabled) return;
  const lineBreak = event.shiftKey || touchKeyboard.matches || state.data?.me?.send_enter === 0;
  if (event.shiftKey || !(event.ctrlKey || event.metaKey)) {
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
      const editing = document.activeElement?.closest(".composer-input, #dm-recipient-search");
      if (Math.abs(width - previousWidth) > 30) fullHeight = visible;
      previousWidth = width;
      if (!editing) fullHeight = visible;
      else fullHeight = Math.max(fullHeight, visible);
      const keyboard = touchKeyboard.matches && !!editing && viewport.scale === 1 &&
        Math.max(fullHeight, window.innerHeight) - visible > 90;
      const height = Math.round(visible), top = Math.round(viewport.offsetTop);
      const next = keyboard ? `${height}:${top}` : "";
      if (next === geometry) return;
      const readers = [scroller, threadScroll(), $("#attachment-viewer[open] .attachment-thread-scroll"),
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
  if (!uploads.length || button.disabled || scheduledEdits.has(form)) return;
  const target = composerInfo(form), field = form.elements.body;
  const reply = form.id !== "composer";
  const draft = !reply ? dmSession?.draft : undefined;
  if ((!target.channel && !draft?.ready) || (reply && !target.thread)) return;
  const caption = mentionPayload(field).trim();
  buttonPending(button, true);
  try {
    if (draft) target.channel = await dmTarget(draft, target.workspace);
    if (!target.channel) return;
    const refresh = composerScopes.get(form)?.refresh;
    for (const [index, file] of uploads.entries()) {
      await upload(file, { ...target, caption: index ? "" : caption, keepDraft: reply || index > 0, refresh });
      if (!index && reply && field.isConnected && mentionPayload(field).trim() === caption) {
        field.value = "";
        syncMarkup(field);
        forgetMentions(field);
      }
    }
    await finishDM(draft, target.channel);
  } finally {
    buttonPending(button, false);
  }
}
function format(type, field = composer) {
  const [from, to] = markupSelection(field);
  if (type === "link" && from !== to) {
    const fields = mountPromptFields({ kind: "link", value: field.value.slice(from, to) });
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
const reactions = createReactions({ api, fragment: reactionFragment, showError });
async function emojiPicker({ reactionMessage, field = composer, status = false, onPick } = {}) {
  let canceled = false, cleanup;
  const box = popup(reactionMessage ? "Add reaction" : status ? "Choose status emoji" : "Insert emoji",
    undefined, {
      close: () => {
        canceled = true;
        cleanup?.();
      },
    });
  const { mountEmojiPicker } = await import("/assets/chat/emoji.js");
  if (canceled || !dialog.open) return;
  cleanup = mountEmojiPicker($(".dialog-content", box), local, (emoji) => {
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
let attachmentSession, clearAttachment;
function previewAttachment(target) {
  const { mime, name, thread, chat: channel } = target.dataset;
  const source = target.getAttribute("href");
  if (!/^\/files\/[a-f0-9]{32}$/.test(source) || !Number(channel) || !Number(thread)) return;
  attachmentSession?.abort();
  destroyMarkup(attachmentViewer);
  clearOutbox($(".attachment-thread-feed", attachmentViewer));
  clearAttachment?.();
  const color = target.dataset.imageColor;
  clearAttachment = mountAttachment(attachmentViewer, { name, url: source, mime, color: color == null ? undefined : +color });
  if (!attachmentViewer.open) attachmentViewer.showModal();
  $("[data-attachment-close]", attachmentViewer).focus({ preventScroll: true });
  const controller = new AbortController();
  attachmentSession = controller;
  const scope = { channel: +channel, thread: +thread, workspace: +(target.dataset.workspace || state.workspace) };
  const host = $(".attachment-thread-feed",attachmentViewer), scroller = host.parentElement;
  const form = $("form",attachmentViewer);
  const status = $(".attachment-posting-notice",attachmentViewer);
  let request;
  const render = () => renderOutbox(host, scope.workspace, scope.channel, scope.thread);
  async function load() {
    request?.abort();
    request = new AbortController();
    const active = request, signal = active.signal;
    const finish = loadingPlaceholder(host, "Loading attachment thread…", true);
    const stick = scroller.scrollHeight - scroller.scrollTop - scroller.clientHeight < 90;
    try {
      const content = await timelineFragment(path(scope.channel,scope.workspace) + "/timeline?" +
        new URLSearchParams({ thread: scope.thread, read: "0" }),signal);
      if (signal.aborted || controller.signal.aborted) return;
      const replies = [...content.querySelectorAll("article[data-message]")].filter((message) => +message.dataset.message !== scope.thread);
      for (const reply of replies) reply.removeAttribute("id");
      prepareTimeline(content);
      host.replaceChildren(...replies);
      const page = content.querySelector(".message-page");
      const locked = page?.dataset.threadLocked === "1";
      form.hidden = locked || page?.dataset.canPost !== "1";
      status.textContent = locked ? "This thread is locked." : "Posting is unavailable in this thread.";
      status.hidden = !form.hidden;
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
  status.hidden = true;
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
  const closing = attachmentSession;
  closing?.abort();
  watchTyping();
  afterExit(attachmentViewer, () => {
    if (attachmentSession !== closing || attachmentViewer.open) return;
    destroyMarkup(attachmentViewer);
    clearOutbox($(".attachment-thread-feed", attachmentViewer));
    clearAttachment?.();
    clearAttachment = null;
  });
});

async function recordMessage(mode, form) {
  if (!navigator.mediaDevices?.getUserMedia || !window.MediaRecorder)
    throw Error("Microphone and camera require HTTPS or localhost.");
  const video = mode === "video";
  const target = composerInfo(form);
  const draft = form.id === "composer" ? dmSession?.draft : undefined;
  if ((!target.channel && !draft?.ready) || (form.id !== "composer" && !target.thread)) return;
  let canceled = false, cleanup;
  const box = popup(video ? "Record a video message" : "Record a voice message", undefined, {
    dismiss: () => {
      canceled = true;
      cleanup?.();
    },
  });
  const { recordClip } = await import("/assets/chat/recorder.js");
  if (canceled || !dialog.open) return;
  cleanup = recordClip($(".dialog-content", box), {
    video,
    maxBytes: state.data.upload_max,
    async send(clip, name) {
      if (draft) target.channel = await dmTarget(draft, target.workspace);
      if (!target.channel) throw Error("Choose a recipient again.");
      await upload(clip, { ...target, name, caption: "", keepDraft: true, refresh: composerScopes.get(form)?.refresh });
      await finishDM(draft, target.channel);
    },
    close: () => dialog.close(),
  });
}

let meeting;
async function runMeeting(action, value, target) {
  if (!navigator.onLine) {
    if (target) throw Error("Calls are unavailable offline.");
    return;
  }
  const version = selectedGeneration;
  meeting ??= import("/assets/chat/meeting.js").then(({ createMeeting }) =>
    createMeeting({ api, path, upload, toast, updateMini, getState: () => state, refresh: refreshState,
      fragment: timelineFragment, prepareTimeline, nonce, renderOutbox, clearOutbox, bindReplyComposer, loadingPlaceholder, watchTyping,
      openThread: async (ws, channel, thread) => {
        if (ws !== state.workspace) await switchWorkspace(ws, channel);
        if (state.workspace === ws) await selectChannel(channel, { thread });
      } }),
  ).catch((reason) => {
    meeting = undefined;
    throw reason;
  });
  const controller = await meeting;
  if (target && target.workspace !== state.workspace) throw Error("Open the call’s workspace and try again.");
  if (navigator.onLine && (target || version === selectedGeneration)) await controller[action](value, target);
}

const advancedWrites = new Set();
async function toggleAdvanced(target, preference) {
  const navigation = workspaceNavigation, key = `${state.workspace}:${preference}`;
  if (advancedWrites.has(key)) return;
  advancedWrites.add(key);
  target.setAttribute("aria-busy", "true");
  try {
    const saved = await api(workspacePath() + "/account/advanced", { [preference]: state.data.me[preference] === 0 });
    if (navigation !== workspaceNavigation) return;
    const me = { ...state.data.me, [preference]: saved[preference] };
    setAccount(me);
    applyPreferences(me);
  } finally {
    target.removeAttribute("aria-busy");
    advancedWrites.delete(key);
  }
}
const panels = createPanels({
  $,
  api,
  toast,
  openDialog,
  pageProgress,
  confirmAction,
  showPanel,
  selectChannel,
  switchWorkspace,
  refresh: refreshState,
  loadDetails,
  workspacePath,
  path,
  loadTimeline,
  nonce,
  getState: () => state,
  setAccount,
  getChannel: selected,
  viewVersion: () => viewEpoch,
  setViewUrl: setUrl,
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

const scheduledContents = new WeakMap();
const scheduledRequests = new WeakMap();
const emptyScheduleVersion = "0000000000000000";
function clearScheduled(slot) {
  if (!slot) return;
  scheduledRequests.get(slot)?.abort();
  scheduledRequests.delete(slot);
  scheduledContents.get(slot)?.();
  scheduledContents.delete(slot);
  slot.hidden = true;
}

async function loadScheduled({ force = false, threadOnly = false } = {}) {
  if (!state.channel || !conversationVisible() || !navigator.onLine) return;
  if (!force && scheduleVersion === undefined) return;
  const route = path() + "/scheduled?data=1";
  const scopes = threadOnly ? [] : [[0, $("#conversation-scheduled")]];
  if (state.thread) scopes.push([state.thread, $("#thread-scheduled")]);
  if (!force && scheduleVersion === emptyScheduleVersion) {
    for (const [, slot] of scopes) clearScheduled(slot);
    return;
  }
  await Promise.all(scopes.filter(([, slot]) => slot).map(async ([thread, slot]) => {
    scheduledRequests.get(slot)?.abort();
    const request = new AbortController();
    scheduledRequests.set(slot, request);
    try {
      const content = await api(route + "&thread=" + thread, undefined, { signal: request.signal });
      if (request.signal.aborted || !slot.isConnected) return;
      scheduledRequests.delete(slot);
      clearScheduled(slot);
      if (content.length) {
        slot.hidden = false;
        scheduledContents.set(slot, panels.scheduledContent(slot, content));
        highlightBlocks(slot);
      }
    } catch {
      if (!request.signal.aborted) scheduleVersion = undefined;
    } finally {
      if (scheduledRequests.get(slot) === request) scheduledRequests.delete(slot);
    }
  }));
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

const scheduleAttempts = new WeakMap();

function scheduleForm(title, fields, label, submit) {
  return modalForm(title, fields, label, (data) => {
    const date = new Date(`${data.get("send_date")}T${data.get("send_time")}`);
    return submit(Math.round(date.getTime() / 1000));
  }, { icon: "calendar", description: "Your message will send even if you’re offline.", focusHeading: true });
}

function schedule(form, due) {
  const field = form.elements.body, send = $(".send-button", form), trigger = $(".schedule-trigger", form);
  if (send.disabled || scheduledEdits.has(form)) return;
  const target = composerInfo(form), thread = target.thread;
  const draft = field === composer ? dmSession?.draft : undefined;
  if (field !== composer && !thread) return;
  if (state.editing && !thread) return toast("Finish editing before scheduling a message.");
  const body = mentionPayload(field).trim();
  if (!body) return toast("Write a message first.");
  const quote = thread ? 0 : state.quote?.id || 0;
  const generation = selectedGeneration, source = field.value;
  const submit = async (due) => {
    if (send.disabled) return false;
    buttonPending(send, true);
    trigger.setAttribute("aria-disabled", "true");
    try {
      if (draft) target.channel = await dmTarget(draft, target.workspace);
      if (!target.channel) throw Error("Choose a recipient again.");
      const route = path(target.channel, target.workspace);
      const message = { body, quote, thread, due };
      const signature = JSON.stringify([route, message]);
      let attempt = scheduleAttempts.get(form);
      if (attempt?.signature !== signature) {
        attempt = { signature, nonce: nonce() };
        scheduleAttempts.set(form, attempt);
      }
      await api(route + "/scheduled", { ...message, nonce: attempt.nonce });
      scheduleAttempts.delete(form);
      const current = field.isConnected && (field !== composer ||
        (generation === selectedGeneration && path() === route && (!draft || dmSession?.draft === draft)));
      if (current) {
        if (field.value === source && (thread || (!state.editing && quote === (state.quote?.id || 0)))) {
          field.value = "";
          syncMarkup(field);
          forgetMentions(field);
          if (!thread) {
            local.remove(draftKey());
            clearContext();
          }
        }
        if (path() === route) await loadScheduled({ force: true, threadOnly: !!thread });
        await composerScopes.get(form)?.refresh?.();
      }
      await finishDM(draft, target.channel);
      toast("Message scheduled.");
    } finally {
      buttonPending(send, false);
      trigger.removeAttribute("aria-disabled");
    }
  };
  if (due !== undefined) return submit(Number(due));
  const fields = mountScheduleFields({ clockOptions: clockOptions() });
  return scheduleForm("Schedule message", fields, "Schedule send", submit);
}

async function refreshScheduledView() {
  if (state.view === "scheduled") await panels.scheduled({ history: false });
  else await loadScheduled({ force: true });
}

function updateScheduledEdit(form, edit) {
  form.toggleAttribute("data-scheduled-edit", !!edit);
  const context = $(".scheduled-edit", form);
  context.hidden = !edit;
  const send = $(".send-button", form);
  send.title = edit ? "Save scheduled message" : "Send message";
  send.setAttribute("aria-label", send.title);
  $(".send-options", form).setAttribute("aria-label", send.title);
  if (edit) {
    const format = new Intl.DateTimeFormat(undefined, { dateStyle: "medium", timeStyle: "short", ...clockOptions() });
    $("p", context).textContent = edit.due > Date.now() / 1000
      ? `Sends ${format.format(edit.due * 1000)}` : "Choose a new send time.";
  }
}

function clearScheduledEdit(form, restore = true) {
  const edit = scheduledEdits.get(form);
  if (!edit) return;
  scheduledEdits.delete(form);
  updateScheduledEdit(form);
  if (!restore) return;
  restoreMentionPayload(form.elements.body, edit.draft);
  syncMarkup(form.elements.body);
  if (form.elements.body === composer) {
    state.quote = edit.quote;
    state.editing = edit.editing;
    updateComposerContext();
  }
}

let scheduledEditRequest = 0;
async function editScheduled(target) {
  const workspace = state.workspace, version = viewEpoch, id = +target.dataset.scheduleId;
  const request = ++scheduledEditRequest;
  const message = await api(`/w/${workspace}/scheduled/${id}?data=1`);
  if (version !== viewEpoch || request !== scheduledEditRequest) return;
  const { channel_id: channel, thread_id: thread } = message;
  if (state.view !== "chat" || channel !== state.channel || (thread ? thread !== state.thread : state.thread && mobileThread.matches))
    await selectChannel(channel, { thread });
  if (request !== scheduledEditRequest || state.view !== "chat" || workspace !== state.workspace ||
      channel !== state.channel || (thread && thread !== state.thread)) return;
  const form = thread ? $("#thread-form") : composer.form;
  if (!form?.getClientRects().length || form.closest("[inert]")) throw Error("This conversation is unavailable for editing.");
  if ($(".send-button", form).disabled || $(".attach-button", form).disabled) return;
  const field = form.elements.body;
  if (scheduledEdits.get(form)?.id !== id) {
    clearScheduledEdit(form);
    const edit = { ...message, route: path(channel, workspace) + "/scheduled", draft: mentionPayload(field) };
    if (!thread) {
      edit.quote = state.quote;
      edit.editing = state.editing;
      state.quote = null;
      state.editing = 0;
      closeSlashSuggestions?.();
      updateComposerContext();
    }
    scheduledEdits.set(form, edit);
    updateScheduledEdit(form, edit);
    restoreMentionPayload(field, message.body);
    syncMarkup(field);
  }
  markupInput(field).focus();
}

function rescheduleEdit(form) {
  const edit = scheduledEdits.get(form);
  if (!edit || $(".send-button", form).disabled) return;
  const fields = mountScheduleFields({ due: edit.due, clockOptions: clockOptions() });
  scheduleForm("Change send time", fields, "Use this time", (due) => {
    if (due <= Date.now() / 1000 || due > Date.now() / 1000 + 366 * 86400)
      throw Error("Choose a future send time within one year.");
    if (scheduledEdits.get(form) !== edit || !form.isConnected) return;
    edit.due = due;
    updateScheduledEdit(form, edit);
    focused = markupInput(form.elements.body);
  });
}

async function saveScheduledEdit(form) {
  const send = $(".send-button", form), field = form.elements.body;
  if (send.disabled) return;
  const body = mentionPayload(field).trim();
  if (!body) return toast("Write a message first.");
  const edit = scheduledEdits.get(form);
  const { id, generation, due, route } = edit;
  if (due <= Date.now() / 1000) return rescheduleEdit(form);
  const controls = form.querySelectorAll(".scheduled-edit-actions button");
  for (const control of controls) control.disabled = true;
  buttonPending(send, true);
  try {
    await api(route, { id, generation, due, body });
    if (form.isConnected && scheduledEdits.get(form) === edit) {
      if (mentionPayload(field).trim() === body) {
        clearScheduledEdit(form);
        if (form.getClientRects().length) markupInput(field).focus();
      } else edit.generation++;
    }
    await refreshScheduledView();
    toast("Scheduled message updated.");
  } catch (error) {
    showError(error);
  } finally {
    for (const control of controls) control.disabled = false;
    buttonPending(send, false);
  }
}

function cancelScheduled(target) {
  const route = workspacePath() + "/scheduled";
  return confirmAction("Cancel scheduled message", "The message will be removed from the queue.", "Cancel message", async () => {
    const id = +target.dataset.scheduleId;
    await api(route, { id, generation: +target.dataset.generation });
    for (const form of [composer.form, $("#thread-form")]) {
      if (scheduledEdits.get(form)?.id === id) clearScheduledEdit(form);
    }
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
        clearOutbox(timeline);
        timeline.replaceChildren();
        showEmptyWorkspace("empty-workspace");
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
  "mention-profile": (target) => panels.contact(Number(target.dataset.user)),
  "edit-own-profile": () => {
    dialog.close();
    return panels.preferences("profile");
  },
  "own-profile": () => panels.profile(state.data.me.id),
  "toggle-format": (target) => toggleAdvanced(target, "format_toolbar"),
  "toggle-send-enter": (target) => toggleAdvanced(target, "send_enter"),
  schedule: (target) => schedule(target.form, target.dataset.due),
  "edit-scheduled": editScheduled,
  "reschedule-edit": (target) => rescheduleEdit(target.form),
  "dismiss-scheduled-edit": (target) => {
    clearScheduledEdit(target.form);
    markupInput(target.form.elements.body).focus();
  },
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
  "bookmark-add": (target) => panels.bookmark(0, Number(target.dataset.folder) || 0),
  "bookmark-edit": (target) => panels.bookmark(Number(target.dataset.bookmarkId), Number(target.dataset.folder) || 0),
  "channel-pins": () => panels.pins(),
  "dismiss-command": () => update({ commandReply: "" }),
  chat: () => {
    const id = dmSession?.previous ?? state.channel;
    if (id) return selectChannel(id);
  },
  dms: () => composeDM(),
  "open-dm": async () => {
    const draft = dmSession?.draft;
    const id = await dmTarget(draft, state.workspace);
    if (!id) return;
    await finishDM(draft, id);
    if (state.view === "chat" && state.channel === id) $("#channel-title").focus({ preventScroll: true });
  },
  "cancel-dm": () => {
    if (history.state?.dmFromChat) history.back();
    else if (dmSession?.previous) return selectChannel(dmSession.previous, { push: false });
    else {
      showEmptyWorkspace("empty-workspace");
      setUrl(false);
    }
  },
  help: () => popup("Using Super Simple Chat", mountNotice("help")),
  details: () => {
    if (!grid.classList.contains("no-drawer")) closeDrawer();
    else {
      local.set(drawerPreference(), "1");
      drawerOpen(true);
      if (channelDetails) renderDetails();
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
  "start-call": (target) => {
    const channel = selected();
    if (!navigator.onLine || !canPost(channel)) return;
    if (!state.data.calls) return popup("Calls aren’t configured", mountNotice("calls-unavailable"));
    return channel.room ? runMeeting("join", channel.room) : runMeeting("start", target.dataset.mode);
  },
  "join-call": () => {
    const channel = selected();
    if (channel?.joined && !channel.archived && channel.room) return runMeeting("join", channel.room);
  },
  "join-history-call": (target) => runMeeting("join", target.dataset.room),
  "open-call-thread": (target) => {
    const thread = +target.dataset.thread;
    if (dmSession) return selectChannel(state.channel, { push: false, thread });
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
    popup("Install Super Simple Chat", mountNotice("install"));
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
  menu.inert = true;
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
    menu.dataset.placement = below <= maxY ? "below" : "above";
    menu.style.top = `${Math.max(offsetTop + gutter, below <= maxY ? below : above)}px`;
    menu.style.left = `${Math.max(offsetLeft + gutter, Math.min(anchor.right, offsetLeft + width - gutter) - menu.offsetWidth)}px`;
  }
  menu.inert = false;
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
    if (target.matches("button.attachment-image")) {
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
      const section = data.collapse, key = collapseKey(section);
      if (collapsed.has(section)) collapsed.delete(section);
      else collapsed.add(section);
      local.set(key, collapsed.has(section) ? "1" : "0");
      update({ collapsed: new Set(collapsed) });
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
        if (dmSession) return void (await selectChannel(state.channel, { push: false, thread: id }));
        setUrl(true, { t: id });
        return void (await openThread(id));
      }
      if (data.action === "react") return void (await emojiPicker({ reactionMessage: article }));
      if (data.action === "reaction") {
        if (target.getAttribute("aria-disabled") !== "true") reactions.toggle(article, data.emoji);
        return;
      }
      if (data.action === "quote") {
        clearScheduledEdit(composer.form);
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
        if (+data.editDeadline * 1000 <= Date.now()) {
          target.hidden = true;
          return toast("The editing window for this message has closed.");
        }
        const body = $(".message-body", article);
        if (state.thread && mobileThread.matches) await selectChannel(state.channel, { push: false });
        clearScheduledEdit(composer.form);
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
      if (data.action === "lock" || data.action === "unlock") {
        conversationChanged(state.workspace,state.channel);
        await Promise.all([
          loadTimeline(state.timelineVersion?.anchored && timeline.contains(article) ? { jump: id } : {}),
          state.thread && loadTimeline({ section: state.thread }),
        ]);
        toast(data.action === "lock" ? "Thread locked." : "Thread unlocked.");
      } else if (data.action === "pin" || data.action === "unpin") {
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
  if (progressToken || updateNotes.open) return;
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
  if (view === "dm") await composeDM(options);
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
  else if (view === "saved") await panels.resultPage(view, options);
  else if (view === "threads") await panels.threads({
    filter: params.get("filter") || "", before: +params.get("before") || 0,
    after: +params.get("after") || 0, through: +params.get("through") || 0,
  }, options);
  else if (view === "settings") await panels.settings(params.get("tab") || "general", {
    ...options, filters: { q: params.get("q") || "", after: +params.get("after") || 0 },
  });
  else if (view === "bots") await panels.bots(+params.get("bot") || 0, +params.get("after") || 0, options);
  else if (view === "analytics") await panels.analytics(params.get("scope") || "workspace", +params.get("days") || 30, options);
  else if (!c) {
    const id = dmSession?.previous ?? state.channel;
    if (id) await selectChannel(id, { push: false });
    else if (dmSession) showEmptyWorkspace("empty-workspace");
  }
}
window.addEventListener("popstate", (event) => {
  if (!navigateUpdate(event.state) && initialized)
    openLocation(readLocation(location.pathname + location.search, state.data.workspaces)).catch(showError);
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
  update({ online: navigator.onLine });
  syncIncomingCalls();
  syncCallHistoryButtons(document);
  watchLive();
  if (navigator.onLine && (!document.hidden || event?.type === "online" || event?.type === "resume")) {
    live.wake();
    secondaryTyping?.connection.wake();
    void panels.syncActivity();
    if (!document.hidden && (event?.type === "visibilitychange" || event?.persisted))
      refreshState().catch(() => {});
    if (state.timelineVersion?.unseen) refreshTimelines().catch(() => {});
  }
  retryOfflineQueue().catch(showError);
}
window.addEventListener("online", connectivity);
window.addEventListener("offline", connectivity);
window.addEventListener("pagehide", () => {
  callInvites.clear();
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
  const hint = Number($("meta[name=workspace-id]")?.content);
  const initialData = hint ? await loadWorkspace(hint).catch(reason => {
    if (reason.status !== 403) throw reason;
    return null;
  }) : null;
  const initialState = initialData ?? await api("/state");
  state.data = initialState;
  const openAt = readLocation(startLocation, initialState.workspaces);
  const view = openAt.get("view"), channel = Number(openAt.get("c"));
  const jump = Number(openAt.get("m")) || 0, thread = Number(openAt.get("t")) || 0;
  const ws =
    initialState.workspaces.find((w) => w.id === Number(openAt.get("w"))) ||
    initialState.workspaces[0];
  if (ws) await switchWorkspace(ws.id, channel, null, {
    data: ws.id === hint ? initialData : null,
    jump: view ? 0 : jump,
    thread: view ? 0 : thread,
  });
  else {
    await syncSidebar();
    showEmptyWorkspace("no-workspaces");
  }
  const detected = Intl.DateTimeFormat().resolvedOptions().timeZone;
  if (detected && detected !== initialState.me.detected_timezone) {
    const base = state.workspace ? workspacePath() : "";
    const me = await api(base + "/account/detect-zone", { timezone: detected }).catch(() => null);
    if (me) setAccount(me);
  }
  if ((!channel || channel === state.channel) && !view) {
    if (state.view === "chat") setUrl(false, { m: jump, t: thread });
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

}
