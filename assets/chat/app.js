import htmx from "/assets/htmx.js";
import { createPanels } from "/assets/chat/panels.js";
import { createMeeting } from "/assets/chat/meeting.js";
import { resizePanels } from "/assets/chat/layout.js";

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
const avatar = ({ initials, color, name } = {}, presence = false) => {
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
  return `<span class="avatar-wrap"><span class="avatar ${style}" title="${esc(name)}">${esc(initials || "?")}</span>${presence ? '<span class="presence-indicator"></span>' : ""}</span>`;
};
const online = (value) => Number(value) > Date.now() / 1000 - 180;
const chat = $("#conversation");
const grid = $("#body-grid");
const drawer = $("#drawer");
const detailsBody = $("#drawer-body");
const scroller = $("#chat-scroll");
const timeline = $("#timeline");
const composer = $("#message-body");
const dialog = $("#dialog");
const dialogBody = $("#dialog-body");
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
const fitPanels = resizePanels(grid, local);
const state = {
  workspace: 0,
  channel: 0,
  thread: 0,
  quote: null,
  editing: 0,
  data: null,
  details: null,
  view: "chat",
  timelineVersion: null,
};
const isAdmin = () => ["owner", "admin"].includes(state.data?.role);
const workspace = () =>
  state.data?.workspaces?.find((w) => w.id === state.workspace);
const selected = () =>
  state.data?.channels?.find((c) => c.id === state.channel);
const path = (channel = state.channel, ws = state.workspace) =>
  `/w/${ws}/c/${channel}`;
const workspacePath = () => `/w/${state.workspace}`;
const defined = (input, fallback = []) => input ?? fallback;
const onlineLabel = $("#network");
let toastTimer, installPrompt, focused, refreshTask;
let selectedGeneration = 0,
  workspaceNavigation = 0;
let initialized = false;
let modalOptions = {};
let lastSide = "";
let activityPolls = 0;
let lastFullChannelRefresh = 0;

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
  });
  let result;
  try {
    result = await response.json();
  } catch {
    result = {};
  }
  if (!response.ok) {
    if (response.status === 401) location.href = "/login";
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
function time(seconds, format) {
  return new Date(seconds * 1000).toLocaleString(undefined, format);
}

function prepareTimeline(target) {
  for (const el of target.querySelectorAll("[data-time]:empty")) {
    const date = new Date(+el.dataset.time * 1000);
    el.textContent = date.toLocaleTimeString(undefined, {
      hour: "numeric",
      minute: "2-digit",
    });
    el.dateTime = date.toISOString();
  }
  const now = new Date(),
    yesterday = new Date();
  yesterday.setDate(yesterday.getDate() - 1);
  for (const el of target.querySelectorAll("[data-day]:empty")) {
    const date = new Date(+el.dataset.day * 1000);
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

function popup(title, content, options = {}) {
  if (!dialog.open) focused = document.activeElement;
  modalOptions = options;
  dialogBody.innerHTML = `<div class="dialog-head"><h2>${esc(title)}</h2><button class="icon-button" data-close-dialog aria-label="Close">${icon("x")}</button></div><div class="dialog-content">${content}</div>`;
  if (!dialog.open) dialog.showModal();
  queueMicrotask(() => dialogBody.querySelector("[data-focus]")?.focus());
  return dialogBody;
}
const actions = (label = "Save") =>
  `<p class="form-error" role="alert" hidden></p><div class="dialog-buttons"><button type="button" class="secondary" data-close-dialog>Cancel</button><button type="submit" class="primary">${esc(label)}</button></div>`;
function modalForm(title, fields, label, submit) {
  const box = popup(title, `<form>${fields}${actions(label)}</form>`);
  $("form", box).addEventListener("submit", async (event) => {
    event.preventDefault();
    const form = event.currentTarget,
      button = form.querySelector(".primary"),
      error = form.querySelector(".form-error");
    button.disabled = true;
    error.hidden = true;
    try {
      if ((await submit(new FormData(form))) !== false && dialog.open)
        dialog.close();
    } catch (reason) {
      error.textContent = reason.message;
      error.hidden = false;
    } finally {
      button.disabled = false;
    }
  });
  return box;
}
dialog.addEventListener("cancel", (event) => {
  event.preventDefault();
  dialog.close();
});
dialog.addEventListener("close", () => {
  modalOptions.close?.();
  modalOptions = {};
  focused?.focus?.();
});
dialog.addEventListener("click", (event) => {
  if (event.target.closest("[data-close-dialog]")) dialog.close();
});
function confirmAction(title, body, label, callback) {
  return modalForm(title, `<p>${esc(body)}</p>`, label, callback);
}

function setTheme(choice) {
  local.set("chat-theme", choice);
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
  if (local.get("chat-theme") === "system") setTheme("system");
});
setTheme(local.get("chat-theme", "light"));

function initials(name) {
  return name
    .trim()
    .split(/\s+/)
    .slice(0, 2)
    .map((word) => word[0])
    .join("")
    .toUpperCase();
}
function sidebarRow(channel) {
  const active = channel.id === state.channel && state.view === "chat";
  const symbol =
    channel.kind === "dm"
      ? avatar(channel, online(channel.online))
      : icon(channel.kind === "private" ? "lock" : "hash");
  return `<a href="/?w=${state.workspace}&amp;c=${channel.id}" class="side-row ${active ? "on" : ""} ${channel.unread ? "unread" : ""}" data-channel="${channel.id}" ${active ? 'aria-current="page"' : ""}>${symbol}<span>${esc(channel.name)}</span>${channel.unread && !active ? `<span class="count">${channel.unread > 99 ? "99+" : channel.unread}</span>` : ""}</a>`;
}
function section(title, key, body, addOp, label) {
  const collapsed =
    local.get(
      `chat-collapse-${state.data.me.id}-${state.workspace}-${key}`,
    ) === "1";
  return `<section class="side-section"><div class="side-heading"><button class="section-toggle" data-collapse="${key}" aria-expanded="${!collapsed}">${icon(collapsed ? "chevron-right" : "chevron-down")}<span>${esc(title)}</span></button>
        ${addOp ? `<button class="icon-button" data-do="${addOp}" data-section="${key}" aria-label="${esc(label)}" title="${esc(label)}">${icon(key.startsWith("custom-") ? "ellipsis" : "plus")}</button>` : ""}</div><div ${collapsed ? "hidden" : ""}>${body}</div></section>`;
}
function sidebar() {
  if (!state.data) return;
  const work = workspace();
  const name = work?.name || "Chat";
  const me = state.data.me;
  document.documentElement.dataset.accent = work?.color || "violet";
  $(".workspace-title span").textContent = name;
  $("#rail-workspace").textContent = initials(name);
  $("#top-search span").textContent = `Search in ${name}`;
  $("#profile-toggle").innerHTML = avatar(me, true);
  $("#profile-label").innerHTML =
    `<b>${esc(me.name)}</b><small>${esc(me.email)}</small>`;
  $("#workspace-menu").innerHTML =
    `<div class="pop-profile"><b>Workspaces</b></div>${state.data.workspaces
      .map(
        (w) =>
          `<button data-switch="${w.id}">${icon(w.id === state.workspace ? "check" : "layout-grid")}${esc(w.name)}</button>`,
      )
      .join("")}
        ${work?.role === "owner" ? `<button data-do="new-workspace">${icon("plus")} Create workspace</button>` : ""}`;
  const channels = defined(state.data.channels);
  const placements = defined(state.data.placements);
  const guest = state.data.role === "guest";
  const markup =
    defined(state.data.sections)
      .map((s) =>
        section(
          s.name,
          `custom-${s.id}`,
          channels
            .filter((c) =>
              placements.some(
                (place) =>
                  place.section_id === s.id && place.channel_id === c.id,
              ),
            )
            .map(sidebarRow)
            .join("") ||
            '<small class="loading-label">Move a channel here from its details.</small>',
          "section-menu",
          `Manage ${s.name}`,
        ),
      )
      .join("") +
    section(
      "Channels",
      "channels",
      channels
        .filter(
          (c) =>
            c.kind !== "dm" && !placements.some((p) => p.channel_id === c.id),
        )
        .map(sidebarRow)
        .join("") +
        (!guest
          ? `<button data-do="new-channel" class="side-add">${icon("plus")} Add channels</button>`
          : ""),
      !guest ? "new-channel" : "",
      "Create channel",
    ) +
    section(
      "Direct messages",
      "direct",
      channels
        .filter(
          (c) =>
            c.kind === "dm" && !placements.some((p) => p.channel_id === c.id),
        )
        .map(sidebarRow)
        .join("") +
        `<button data-do="dms" class="side-add">${icon("plus")} New message</button>`,
      "dms",
      "New direct message",
    ) +
    `<button data-do="new-section" class="side-add">${icon("plus")} Create section</button>`;
  if (String(markup) !== lastSide) {
    $("#sidebar-groups").innerHTML = markup;
    lastSide = markup;
  }
  $("[data-do=analytics].rail-button").hidden = !isAdmin();
  $("[data-do=settings].rail-button").hidden = !isAdmin();
}
function refreshHeader() {
  const channel = selected();
  if (!channel) return;
  const dm = channel.kind === "dm";
  $("#channel-badge").innerHTML = dm
    ? avatar(channel, online(channel.online))
    : icon(channel.kind === "private" ? "lock" : "hash");
  $("#channel-title").textContent = channel.name;
  $("#channel-topic").textContent =
    (dm ? (channel.group_dm ? "Group message" : "Direct message") : channel.topic) || "Channel conversation";
  composer.placeholder = `Message ${dm ? channel.name : "#" + channel.name}`;
  const people = defined(state.details?.members);
  $("#face-stack").innerHTML =
    people
      .slice(0, 3)
      .map((p) => avatar(p))
      .join("") +
    (state.details?.member_count ? `<span class="face-count">${state.details.member_count}</span>` : "");
  $("#call-button span").textContent = channel.room
    ? "Join call"
    : "Start call";
  $("#call-banner").hidden = !channel.room;
  document.title = `${dm ? "" : "#"}${channel.name} · ${workspace()?.name || "Chat"}`;
}
function drawerOpen(open) {
  grid.classList.toggle("no-drawer", !open);
  fitPanels();
  $(".details-button").classList.toggle("selected", open);
  $(".details-button").setAttribute("aria-expanded", String(open));
  $("#channel-title").setAttribute("aria-expanded", String(open));
}
function renderDetails() {
  if (state.thread || !selected()) return;
  const channel = selected(),
    detail = state.details || {};
  const dm = channel.kind === "dm",
    people = defined(detail.members);
  const guest = state.data.role === "guest";
  const mainIcon = dm
    ? "messages-square"
    : channel.kind === "private"
      ? "lock"
      : "hash";
  $("#drawer-title").textContent = dm
    ? "Conversation details"
    : "Channel details";
  detailsBody.innerHTML = `<div class="drawer-cover"><span class="channel-badge">${icon(mainIcon)}</span><h3>${dm ? "" : "#"}${esc(channel.name)}</h3>
        <p>${esc(dm ? "" : channel.topic || "No topic has been added.")}</p>
        <div class="drawer-meta">${icon(dm ? "messages-square" : channel.kind === "private" ? "lock" : "globe")} ${dm ? (channel.group_dm ? "Group message" : "Direct message") : channel.kind === "private" ? "Private channel" : "Public channel"}</div></div>
        <section class="drawer-block"><h3>Members <small>${detail.member_count || 0}</small></h3>${
          people.length
            ? people
                .slice(0, 6)
                .map(
                  (p) =>
                    `<div class="drawer-user">${avatar(p, online(p.seen))}<b>${esc(p.name)}${p.id === state.data.me.id ? " (you)" : ""}</b><small>${p.manager ? "Manager" : p.role === "guest" ? "Guest" : ""}</small></div>`,
                )
                .join("")
            : '<p class="form-caption">No members yet.</p>'
        }
        ${
          detail.can_manage && !dm
            ? `<button class="drawer-link" data-do="channel-members">${icon("users")} <span>Manage members</span>${icon("chevron-right")}</button>`
            : !dm && !guest && !channel.joined
              ? `<button class="drawer-link" data-do="join-channel">${icon("plus")} <span>Join channel</span></button>`
              : (detail.member_count || 0) > people.length
                ? `<button class="drawer-link" data-do="channel-members">${icon("users")} <span>View members</span>${icon("chevron-right")}</button>`
                : ""
        }</section>
        <section class="drawer-block"><h3>Conversation</h3>
        <button class="drawer-link" data-do="move-channel">${icon("folder-open")} <span>Move to section</span>${icon("chevron-right")}</button>
        ${
          detail.can_manage
            ? `<button class="drawer-link" data-do="channel-analytics">${icon("chart-no-axes-column")} <span>Channel insights</span>${icon("chevron-right")}</button>
        <a class="drawer-link" href="${path()}/export">${icon("download")} <span>Export conversation</span>${icon("chevron-right")}</a>`
            : ""
        }
        ${detail.can_convert ? `<button class="drawer-link" data-do="convert-dm">${icon("lock")} <span>Convert to private channel</span>${icon("chevron-right")}</button>` : ""}
        ${detail.can_manage && !dm ? `<button class="drawer-link" data-do="edit-channel">${icon("square-pen")} <span>Edit channel</span>${icon("chevron-right")}</button>` : ""}
        </section>
        ${detail.recordings?.length ? `<section class="drawer-block"><h3>Meeting recordings</h3>${detail.recordings.map((f) => `<a class="drawer-link" href="/files/${f.id}" target="_blank" rel="noopener">${icon("video")} <span>${esc(f.name)}</span>${icon("external-link")}</a>`).join("")}</section>` : ""}`;
}
async function loadDetails() {
  const channel = state.channel;
  if (!channel) return;
  const detail = await api(path(channel) + "/details/details");
  if (channel !== state.channel) return;
  state.details = detail;
  refreshHeader();
  renderDetails();
}

const openAt = new URLSearchParams(location.search);
function setUrl(push = true) {
  const params = new URLSearchParams({ w: state.workspace, c: state.channel });
  const target = `/?${params}`;
  if (target !== location.pathname + location.search)
    history[push ? "pushState" : "replaceState"]({ chat: true }, "", target);
}

async function loadTimeline({ scroll = false, jump = 0, section = 0 } = {}) {
  if (!state.channel || !navigator.onLine) return;
  const generation = selectedGeneration;
  const route = path() + "/timeline";
  const placeholder = document.createElement("div");
  const slot = section ? $("#thread-timeline") : timeline;
  if (!slot) return;
  const first = !slot.childElementCount;
  const order = Symbol();
  slot.chatOrder = order;
  const nearBottom =
    scroller.scrollHeight - scroller.scrollTop - scroller.clientHeight < 90;
  const scrollBefore = scroller.scrollTop;
  const args = new URLSearchParams();
  if (section) args.set("thread", section);
  if (jump) args.set("around", jump);
  const req = new URL(route, location.href);
  req.search = args.toString();
  placeholder.hidden = true;
  document.body.append(placeholder);
  try {
    await htmx.ajax("GET", req.pathname + req.search, {
      target: placeholder,
      swap: "innerHTML",
    });
    if (
      generation !== selectedGeneration ||
      slot.chatOrder !== order ||
      !placeholder.querySelector(".message-page")
    )
      return;
    const page = placeholder.firstElementChild;
    prepareTimeline(page);
    if (!section) {
      if (!jump && slot.querySelector(".message-page[data-older]")) {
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
        anchored: !!jump,
      };
      if (jump) reveal(jump);
      else if (scroll || first || nearBottom)
        scroller.scrollTop = scroller.scrollHeight;
      else scroller.scrollTop = scrollBefore;
    } else {
      slot.replaceChildren(page);
      if (jump) reveal(jump, slot);
    }
  } finally {
    placeholder.remove();
  }
}
function reveal(id, scope = timeline) {
  const message = scope.querySelector(`[data-message="${Number(id)}"]`);
  if (message) {
    message.scrollIntoView({ block: "center" });
    message.classList.add("highlight");
    setTimeout(() => message.classList.remove("highlight"), 2300);
  } else toast("The message could not be displayed. It may have expired.");
}
async function older(button) {
  const host = button.parentElement;
  const generation = selectedGeneration;
  const scope = host.parentElement;
  const thread = scope.id === "thread-timeline" ? state.thread : 0;
  const here = thread ? detailsBody : scroller;
  const before = here.scrollHeight,
    offset = here.scrollTop;
  const slot = document.createElement("div");
  slot.hidden = true;
  document.body.append(slot);
  button.disabled = true;
  try {
    await htmx.ajax(
      "GET",
      path() +
        `/timeline?before=${button.dataset.before}&before_at=${button.dataset.beforeTime || 0}${thread ? "&thread=" + thread : ""}`,
      { target: slot, swap: "innerHTML" },
    );
    if (
      generation === selectedGeneration &&
      slot.firstElementChild?.classList.contains("message-page")
    ) {
      const page = slot.firstElementChild;
      page.dataset.older = "1";
      prepareTimeline(page);
      host.before(page);
      button.remove();
      here.scrollTop = offset + (here.scrollHeight - before);
    }
  } finally {
    button.disabled = false;
    slot.remove();
  }
}
function updateComposerContext() {
  const box = $("#composer-context");
  box.hidden = !(state.quote || state.editing);
  if (state.quote || state.editing)
    box.innerHTML = `<span>${state.editing ? "Editing message" : "Quoting " + esc(state.quote.author)}</span>
        <button class="icon-button" type="button" data-do="cancel-context" aria-label="Cancel">${icon("x")}</button>`;
}
const draftKey = () =>
  `chat-draft-${state.data?.me?.id}-${state.workspace}-${state.channel}`;
function clearContext(reset = false) {
  state.quote = null;
  state.editing = 0;
  if (reset) composer.value = local.get(draftKey());
  updateComposerContext();
}
function showChat() {
  state.view = "chat";
  chat.hidden = false;
  $("#panel-page").hidden = true;
  document
    .querySelectorAll(".rail-button.active")
    .forEach((el) => el.classList.remove("active"));
  $(".rail-button[data-do=chat]").classList.add("active");
  sidebar();
}
function showPanel(nav, title, content) {
  state.view = nav;
  chat.hidden = true;
  $("#panel-page").hidden = false;
  $("#panel-page").innerHTML =
    `<div class="page-head"><div><h1>${esc(title)}</h1></div></div>${content}`;
  drawerOpen(false);
  document
    .querySelectorAll(".rail-button.active")
    .forEach((el) => el.classList.remove("active"));
  $(`.rail-button[data-do="${nav}"]`)?.classList.add("active");
  sidebar();
}
async function selectChannel(
  id,
  { push = true, jump = 0, thread = 0, force = false } = {},
) {
  if (!state.data.channels?.some((channel) => channel.id === id)) return;
  const change = id !== state.channel || force;
  if (change) {
    selectedGeneration++;
    state.channel = id;
    state.thread = 0;
    state.details = null;
    state.timelineVersion = null;
    timeline.replaceChildren();
    clearContext(true);
  }
  showChat();
  grid.classList.remove("side-open");
  setUrl(push);
  refreshHeader();
  if (!change && !jump && !thread) return;
  const revealDetails = innerWidth > 920 && local.get("chat-drawer", "1") === "1";
  drawerOpen(revealDetails);
  if (revealDetails)
    detailsBody.innerHTML =
      '<div class="drawer-loading">Loading channel details…</div>';
  if (thread) openThread(thread, jump).catch(showError);
  const channel = selected();
  channel.unread = 0;
  sidebar();
  await Promise.all([
    loadTimeline({ scroll: true, jump: thread ? 0 : jump }),
    loadDetails(),
  ]);
}
async function collectChannels(id, data) {
  let next = data.next_channel;
  while (next) {
    const page = await api(`/w/${id}/state?channels=1&after=${next}`);
    data.channels.push(...page.channels);
    next = page.next_channel;
  }
  lastFullChannelRefresh = Date.now();
  return data;
}
async function switchWorkspace(id, target = 0, push = true) {
  const navigation = ++workspaceNavigation;
  const dataset = await collectChannels(id, await api(`/w/${id}/state`));
  if (navigation !== workspaceNavigation) return;
  state.data = dataset;
  state.workspace = id;
  const channel =
    dataset.channels.find((row) => row.id === target) || dataset.channels[0];
  sidebar();
  if (channel) await selectChannel(channel.id, { push, force: true });
  else {
    state.channel = 0;
    drawerOpen(false);
    showPanel(
      "chat",
      "Your workspace",
      '<div class="empty-thread"><h3>No conversations yet</h3><p>Ask your workspace admin to add you to a channel.</p></div>',
    );
  }
}
async function refreshState(full = true) {
  if (!state.workspace || !navigator.onLine) return;
  if (refreshTask) {
    if (!full) return refreshTask;
    await refreshTask.catch(() => {});
  }
  const ws = state.workspace;
  const requested = refreshWorkspace(ws, full);
  refreshTask = requested;
  try {
    await requested;
  } finally {
    if (refreshTask === requested) refreshTask = undefined;
  }
}
async function refreshWorkspace(ws, full) {
  const fresh = await api(`/w/${ws}/state`);
  if (ws !== state.workspace) return;
  if (fresh.next_channel) {
    if (full || Date.now() - lastFullChannelRefresh > 12000)
      await collectChannels(ws, fresh);
    else
      fresh.channels.push(
        ...state.data.channels.filter(
          (channel) => channel.id > fresh.next_channel,
        ),
      );
  }
  if (ws !== state.workspace) return;
  state.data = fresh;
  if (state.channel && !selected() && fresh.channels.length) {
    await selectChannel(fresh.channels[0].id, { force: true });
    return;
  }
  sidebar();
  refreshHeader();
  const nearBottom =
    scroller.scrollHeight - scroller.scrollTop - scroller.clientHeight < 170;
  if (
    state.view === "chat" &&
    state.channel &&
    nearBottom &&
    !state.timelineVersion?.anchored &&
    selected()?.revision !== state.timelineVersion?.revision &&
    ![...timeline.querySelectorAll("audio,video")].some((el) => !el.paused)
  )
    await loadTimeline();
  if (
    state.view === "chat" &&
    state.channel &&
    ++activityPolls % 8 === 0 &&
    !grid.classList.contains("no-drawer")
  ) {
    await loadDetails();
    if (state.thread && !$("#thread-form input")?.value)
      await loadTimeline({ section: state.thread });
  }
}
async function openThread(id, jump = 0) {
  state.thread = id;
  drawerOpen(true);
  $("#drawer-title").textContent = "Thread";
  detailsBody.innerHTML = `<div id="thread-timeline"></div><form class="thread-compose" id="thread-form"><input name="body" type="text" aria-label="Reply in thread" placeholder="Reply…" required maxlength="32000"><button class="send-button" type="submit" aria-label="Send reply">${icon("send")}</button></form>`;
  $("#thread-form").addEventListener("submit", async (event) => {
    event.preventDefault();
    const input = event.currentTarget.elements.body;
    const body = input.value.trim(),
      thread = state.thread;
    if (!body) return;
    input.disabled = true;
    try {
      await api(path() + "/messages/send", { body, thread, nonce: nonce() });
      input.value = "";
      await Promise.all([loadTimeline({ section: thread }), loadTimeline()]);
      detailsBody.scrollTop = detailsBody.scrollHeight;
    } catch (error) {
      showError(error);
    } finally {
      input.disabled = false;
      input.focus();
    }
  });
  await loadTimeline({ section: id, jump });
}
function closeDrawer() {
  state.thread = 0;
  drawerOpen(false);
  local.set("chat-drawer", "0");
  renderDetails();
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
  if (file.size > 32 * 1024 * 1024) throw Error("This file is over 32 MiB.");
  const channel = options.channel || state.channel;
  const args = new URLSearchParams({ nonce: nonce() });
  const form = new FormData();
  form.append("file", file, options.name || file.name || "Attachment");
  let caption = options.caption ?? composer.value.trim();
  const encoder = new TextEncoder();
  while (encoder.encode(caption).length > 3500)
    caption = caption.slice(0, Math.floor(caption.length * 0.84));
  if (caption) form.append("caption", caption);
  if (options.recording) args.set("recording", "1");
  if (state.quote && !options.recording && channel === state.channel)
    args.set("quote", state.quote.id);
  const result = await api(
    path(channel, options.workspace || state.workspace) + "/media?" + args,
    form,
  );
  if (!options.recording && state.channel === channel) {
    composer.value = "";
    local.remove(draftKey());
    clearContext();
  }
  await afterWrite(channel);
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
let flushing = false;
async function flushQueue() {
  if (flushing || !initialized || !navigator.onLine) return;
  flushing = true;
  try {
    const rows = queued();
    for (const job of rows) {
      try {
        await api(
          path(job.channel, job.workspace) + "/messages/send",
          job.message,
        );
        local.set(
          queueKey(),
          JSON.stringify(
            queued().filter((item) => item.message.nonce !== job.message.nonce),
          ),
        );
        await afterWrite(job.channel);
      } catch (reason) {
        if (!reason.status || reason.status >= 500) break;
        local.set(
          queueKey(),
          JSON.stringify(
            queued().map((item) =>
              item.message.nonce === job.message.nonce
                ? { ...item, failed: true }
                : item,
            ),
          ),
        );
        if (!job.failed)
          toast(
            "A queued message needs attention. Open Preferences to copy or discard it.",
          );
      }
    }
  } finally {
    flushing = false;
  }
}
$("#composer").addEventListener("submit", async (event) => {
  event.preventDefault();
  const body = composer.value.trim();
  if (!body || !state.channel) return;
  const current = {
    channel: state.channel,
    workspace: state.workspace,
    id: state.editing,
  };
  const message = { body, quote: state.quote?.id || 0, nonce: nonce() };
  const button = $(".send-button", event.currentTarget);
  button.disabled = true;
  try {
    if (current.id)
      await api(path() + "/messages/edit", { id: current.id, body });
    else {
      try {
        await api(path() + "/messages/send", message);
      } catch (error) {
        if (error.status || (navigator.onLine && !(error instanceof TypeError)))
          throw error;
        const records = queued();
        if (records.length >= 40) throw Error("The offline queue is full.");
        const updated = JSON.stringify([...records, { ...current, message }]);
        local.set(queueKey(), updated);
        if (local.get(queueKey()) !== updated)
          throw Error(
            "Device storage is full. Your draft is still in the composer.",
          );
        toast("Message queued. Chat will send it when you reconnect.");
      }
    }
    if (state.channel === current.channel) {
      local.remove(draftKey());
      composer.value = "";
      composer.style.height = "";
      clearContext();
      await afterWrite(current.channel);
      composer.focus();
    }
  } catch (error) {
    showError(error);
  } finally {
    button.disabled = false;
  }
});
composer.addEventListener("input", () => {
  if (!state.editing) local.set(draftKey(), composer.value);
  composer.style.height = "";
  composer.style.height =
    Math.min(170, Math.max(58, composer.scrollHeight)) + "px";
});
composer.addEventListener("keydown", (event) => {
  if (event.key === "Enter" && !event.shiftKey && !event.isComposing) {
    event.preventDefault();
    $("#composer").requestSubmit();
  }
});
$("#attachment").addEventListener("change", async (event) => {
  const input = event.target;
  try {
    await upload(input.files[0]);
  } catch (error) {
    showError(error);
  } finally {
    input.value = "";
  }
});
composer.addEventListener("paste", (event) => {
  const file = event.clipboardData?.files[0];
  if (file) {
    event.preventDefault();
    upload(file).catch(showError);
  }
});
function insertText(
  value,
  from = composer.selectionStart,
  to = composer.selectionEnd,
) {
  composer.setRangeText(value, from, to, "end");
  composer.dispatchEvent(new Event("input"));
  composer.focus();
}
function format(type) {
  const text = composer.value.slice(
    composer.selectionStart,
    composer.selectionEnd,
  );
  if (type === "link") {
    const from = composer.selectionStart,
      to = composer.selectionEnd;
    modalForm(
      "Insert link",
      '<label>Link text<input name="label" data-focus value="' +
        esc(text) +
        '"></label><label>URL<input type="url" name="url" required placeholder="https://"></label>',
      "Insert",
      (data) => {
        const url = new URL(data.get("url"));
        if (!["http:", "https:"].includes(url.protocol))
          throw Error("Use an HTTP or HTTPS URL.");
        insertText(
          data.get("label") ? `[${data.get("label")}](${url.href})` : url.href,
          from,
          to,
        );
      },
    );
    return;
  }
  const wraps = {
    bold: ["**", "**", "bold text"],
    italic: ["_", "_", "italic text"],
    strike: ["~~", "~~", "text"],
    code: ["`", "`", "code"],
    list: ["• ", "", "list item"],
  };
  const [left, right, fallback] = wraps[type];
  insertText(left + (text || fallback) + right);
}
const emojis = Array.from(
  "😀😄😁😂🥹😍🤩😊🙂😎🤔🤝👍👎🙌👏👌✨🔥💡🎉✅🚀❤️",
  (char) => char,
)
  .join("")
  .match(/\p{Extended_Pictographic}\uFE0F?/gu);
function emojiPicker(id) {
  const box = popup(
    id ? "Add reaction" : "Insert emoji",
    `<div class="emoji-grid">${emojis.map((e) => `<button type="button" data-emoji="${e}">${e}</button>`).join("")}</div>`,
  );
  $(".emoji-grid", box).addEventListener("click", async function pick(event) {
    const option = event.target.closest("[data-emoji]");
    if (!option || !box.contains(option)) return;
    dialog.close();
    try {
      if (id) {
        await api(path() + "/messages/reaction", {
          id,
          emoji: option.dataset.emoji,
        });
        await afterWrite();
      } else insertText(option.dataset.emoji);
    } catch (error) {
      showError(error);
    }
  });
}
async function recordMessage(mode) {
  if (!navigator.mediaDevices?.getUserMedia || !window.MediaRecorder)
    throw Error("Microphone and camera require HTTPS or localhost.");
  const disclosure = mode === "video" ? "video" : "voice";
  const box = popup(
    `Record a ${disclosure} message`,
    `
        <div class="record-preview" ${mode === "voice" ? "hidden" : ""}><video playsinline muted autoplay></video></div>
        <p data-record-status>Allow access to begin.</p><div class="dialog-buttons"><button type="button" class="secondary" data-close-dialog>Cancel</button><button class="primary" type="button" data-stop disabled>Stop</button></div>`,
  );
  let stream, recorder;
  const buffers = [];
  let cancelled = false;
  const startedChannel = state.channel,
    startedWorkspace = state.workspace;
  modalOptions.close = () => {
    cancelled = true;
    stream?.getTracks().forEach((track) => track.stop());
    if (recorder?.state === "recording") recorder.stop();
  };
  try {
    stream = await navigator.mediaDevices.getUserMedia({
      audio: true,
      video: mode === "video",
    });
    if (cancelled) {
      stream.getTracks().forEach((track) => track.stop());
      return;
    }
    const preview = $("video", box);
    if (mode === "video") preview.srcObject = stream;
    const types =
      mode === "video"
        ? ["video/webm;codecs=vp8,opus", "video/mp4"]
        : ["audio/webm;codecs=opus", "audio/mp4", "audio/ogg"];
    const mimeType = types.find((type) => MediaRecorder.isTypeSupported(type));
    recorder = new MediaRecorder(stream, {
      ...(mimeType ? { mimeType } : {}),
      videoBitsPerSecond: 900000,
      audioBitsPerSecond: 48000,
    });
    let bytes = 0;
    recorder.ondataavailable = ({ data }) => {
      if (data.size) {
        buffers.push(data);
        bytes += data.size;
      }
      if (bytes > 30 * 1024 * 1024 && recorder.state === "recording")
        recorder.stop();
    };
    const stop = $("[data-stop]", box);
    stop.disabled = false;
    stop.onclick = () => {
      if (recorder.state === "recording") recorder.stop();
    };
    recorder.onstop = () => {
      stream.getTracks().forEach((track) => track.stop());
      if (cancelled) return;
      const recording = new Blob(buffers, {
        type: recorder.mimeType || buffers[0]?.type,
      });
      const extension = recording.type.includes("mp4")
        ? "mp4"
        : recording.type.includes("ogg")
          ? "ogg"
          : "webm";
      const url = URL.createObjectURL(recording);
      modalOptions.close = () => URL.revokeObjectURL(url);
      const status = $("[data-record-status]", box);
      status.innerHTML = "";
      const player = document.createElement(
        mode === "video" ? "video" : "audio",
      );
      player.controls = true;
      player.src = url;
      player.className = "message-media";
      status.append(player);
      $(".record-preview", box).hidden = true;
      stop.textContent = "Send recording";
      stop.disabled = false;
      stop.onclick = async () => {
        stop.disabled = true;
        try {
          await upload(recording, {
            channel: startedChannel,
            workspace: startedWorkspace,
            name: `${disclosure === "video" ? "Video" : "Voice"} message.${extension}`,
            caption: "",
          });
          dialog.close();
        } catch (error) {
          showError(error);
          stop.disabled = false;
        }
      };
    };
    $("[data-record-status]", box).textContent = "Recording…";
    recorder.start(1000);
  } catch (reason) {
    stream?.getTracks().forEach((track) => track.stop());
    if (!cancelled) $("[data-record-status]", box).textContent = reason.message;
  }
}

const meeting = createMeeting({
  api,
  path,
  upload,
  toast,
  icon,
  esc,
  avatar,
  getState: () => state,
  refresh: refreshState,
});
const panels = createPanels({
  $,
  api,
  esc,
  icon,
  avatar,
  online,
  toast,
  time,
  popup,
  modalForm,
  actions,
  confirmAction,
  showPanel,
  selectChannel,
  switchWorkspace,
  refresh: refreshState,
  loadDetails,
  workspacePath,
  path,
  getState: () => state,
  getChannel: selected,
  workspace,
  admin: isAdmin,
  setTheme,
  local,
  queued,
  queueKey,
});

const operations = {
  sidebar: () => grid.classList.toggle("side-open"),
  back: () => history.back(),
  forward: () => history.forward(),
  theme: () =>
    setTheme(
      document.documentElement.dataset.theme === "dark" ? "light" : "dark",
    ),
  chat: () => state.channel && selectChannel(state.channel, { push: false }),
  help: () =>
    popup(
      "Using Chat",
      `<p><strong>⌘ / Ctrl + K</strong> searches your workspace. <strong>Enter</strong> sends a message and <strong>Shift + Enter</strong> adds a line.</p>
        <p>Use the controls on a message to quote, react, reply in a thread, or save it. Open a call to share your screen.</p>`,
    ),
  details: () => {
    if (!grid.classList.contains("no-drawer")) closeDrawer();
    else {
      local.set("chat-drawer", "1");
      drawerOpen(true);
      renderDetails();
    }
  },
  "close-drawer": closeDrawer,
  latest: () => loadTimeline({ scroll: true }),
  "cancel-context": () => clearContext(!!state.editing),
  attach: () => $("#attachment").click(),
  emoji: () => emojiPicker(),
  "record-voice": () => recordMessage("voice"),
  "record-video": () => recordMessage("video"),
  call: () =>
    selected().room
      ? meeting.join(selected().room)
      : modalForm(
          "Start a call",
          '<label>Meeting type<select name="mode"><option value="video">Video call</option><option value="voice">Voice call</option></select></label>',
          "Start call",
          async (data) => {
            dialog.close();
            await meeting.start(data.get("mode"));
            return false;
          },
        ),
  "join-call": () => selected().room && meeting.join(selected().room),
  "join-channel": async () => {
    await api(path() + "/details/join", {});
    await refreshState();
    await loadDetails();
    toast("You joined the channel.");
  },
  install: async () => {
    if (installPrompt) {
      await installPrompt.prompt();
      installPrompt = null;
    } else
      popup(
        "Install Chat",
        "<p>Use your browser’s Install app or Add to Home Screen command. Chat opens in its own window when installed.</p>",
      );
  },
  signout: async () => {
    await api("/auth/signout", {});
    location.replace("/login");
  },
  ...panels.actions,
};
window.addEventListener("beforeinstallprompt", (event) => {
  event.preventDefault();
  installPrompt = event;
});
document.addEventListener("click", async (event) => {
  const target = event.target.closest("button,a");
  if (!target || event.defaultPrevented || event.button !== 0) return;
  const data = target.dataset;
  try {
    if (data.channel) {
      if (event.metaKey || event.ctrlKey || event.shiftKey) return;
      event.preventDefault();
      await selectChannel(+data.channel);
      return;
    }
    if (data.switch) {
      await switchWorkspace(+data.switch);
      return;
    }
    if (data.collapse) {
      const key = `chat-collapse-${state.data.me.id}-${state.workspace}-${data.collapse}`;
      local.set(key, local.get(key) === "1" ? "0" : "1");
      sidebar();
      return;
    }
    if (data.before) {
      await older(target);
      return;
    }
    if (data.format) {
      format(data.format);
      return;
    }
    if (data.do && operations[data.do]) {
      await operations[data.do](target);
      return;
    }
    if (data.action && target.closest(".message")) {
      const article = target.closest(".message"),
        id = +article.dataset.message;
      if (data.action === "thread") return void (await openThread(id));
      if (data.action === "react") return void emojiPicker(id);
      if (data.action === "quote") {
        state.quote = { id, author: article.dataset.author };
        state.editing = 0;
        updateComposerContext();
        composer.focus();
        return;
      }
      if (data.action === "edit") {
        const body = $(".message-body", article);
        state.editing = id;
        state.quote = null;
        composer.value = body.dataset.source ?? body.textContent;
        updateComposerContext();
        composer.focus();
        return;
      }
      if (data.action === "delete")
        return void confirmAction(
          "Delete message",
          "This removes the message and its attachments.",
          "Delete",
          async () => {
            await api(path() + "/messages/delete", { id });
            await afterWrite();
            toast("Message deleted.");
          },
        );
      await api(path() + "/messages/" + data.action, { id, emoji: data.emoji });
      await afterWrite();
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
  if (event.key === "Escape") {
    if (dialog.open) {
      event.preventDefault();
      dialog.close();
    }
    window.dispatchEvent(new Event("chat-close-profile"));
    window.dispatchEvent(new Event("chat-close-workspace"));
  }
  if ((event.metaKey || event.ctrlKey) && event.key.toLowerCase() === "k") {
    event.preventDefault();
    operations.search();
  }
});
window.addEventListener("popstate", () => {
  if (!initialized) return;
  const params = new URLSearchParams(location.search);
  const w = Number(params.get("w")) || state.workspace,
    c = Number(params.get("c")) || state.channel;
  (w === state.workspace
    ? selectChannel(c, { push: false })
    : switchWorkspace(w, c, false)
  ).catch(showError);
});
function connectivity() {
  onlineLabel.hidden = navigator.onLine;
  $("#sidebar-network").textContent = navigator.onLine ? "Workspace online" : "Working offline";
  if (navigator.onLine) {
    flushQueue().catch(showError);
    refreshState().catch(() => {});
  }
}
window.addEventListener("online", connectivity);
window.addEventListener("offline", connectivity);
async function boot() {
  const root = await api("/state");
  state.data = root;
  const ws =
    root.workspaces.find((w) => w.id === Number(openAt.get("w"))) ||
    root.workspaces[0];
  if (ws) await switchWorkspace(ws.id, Number(openAt.get("c")), false);
  else {
    sidebar();
    showPanel(
      "chat",
      "Your workspace",
      "<p>You have not joined a workspace. Ask an administrator for an invitation.</p>",
    );
  }
  initialized = true;
  connectivity();
  setInterval(() => {
    if (!document.hidden) {
      refreshState(false).catch(() => {});
      flushQueue().catch(() => {});
    }
  }, 2200);
}
boot().catch(showError);
