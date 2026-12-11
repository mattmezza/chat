import { flushSync, mount, unmount } from "svelte";
import { writable } from "svelte/store";
import { startWorkspace } from "./controller.js";
import { watchAppUpdate } from "./app-update.js";
import { createPanels } from "../panels/panels.js";
import { timelineFragment, reactionFragment } from "../timeline/read.js";
import DayDivider from "../timeline/DayDivider.svelte";
import Loading from "./Loading.svelte";
import Notice from "./Notice.svelte";
import Popup from "./Popup.svelte";
import PromptFields from "./PromptFields.svelte";
import Attachment from "./Attachment.svelte";
import PendingMessage from "./PendingMessage.svelte";
import Recent from "./Recent.svelte";
import ScheduleFields from "./ScheduleFields.svelte";
import Thread from "./Thread.svelte";
import Workspace from "./Workspace.svelte";

let meeting = {};
const ui = writable({
  meeting,
  online: navigator.onLine,
  view: "chat",
  drawerOpen: true,
  collapsed: new Set(),
  now: Date.now() / 1000,
});

function update(fields) {
  flushSync(() => ui.update((current) => ({ ...current, ...fields })));
}

function mountRecent() {
  const recent = writable({});
  const { content, close } = fragment(Recent, { recent });
  return {
    update: (value) => flushSync(() => recent.set(value)),
    content,
    close,
  };
}

function view(target, component, props) {
  const instance = flushSync(() => mount(component, { target, props }));
  return () => unmount(instance);
}

function fragment(component, props) {
  const content = document.createDocumentFragment();
  const close = view(content, component, props);
  return { content, close };
}

function dayDivider(day) {
  const { content, close } = fragment(DayDivider, { day });
  const divider = content.firstElementChild.cloneNode(true);
  close();
  return divider;
}

function mountPending(props) {
  const target = document.createDocumentFragment();
  const delivery = writable({ state: "queued" });
  const close = view(target, PendingMessage, { ...props, delivery });
  return {
    card: target.querySelector("article"),
    update: (value) => flushSync(() => delivery.set(value)),
    close,
  };
}

const workspace = flushSync(() => mount(Workspace, { target: document.body, props: { ui, changelog: PWA_CHANGELOG } }));
watchAppUpdate(new URL(import.meta.url).pathname, (appUpdate) => update({ appUpdate }));
startWorkspace({
  update, createPanels, mountRecent, mountPending, timelineFragment, reactionFragment,
  navigateUpdate: workspace.navigateUpdate,
  updateMini(fields) {
    meeting = { ...meeting, ...fields };
    update({ meeting });
  },
  mountThread: (target, props) => view(target, Thread, props),
  mountScheduleFields: (props) => fragment(ScheduleFields, props),
  mountPopup: (props) => fragment(Popup, props),
  mountPromptFields: (props) => fragment(PromptFields, props),
  mountNotice: (kind) => fragment(Notice, { kind }),
  mountPlaceholder: (target, props) => view(target, Loading, props),
  dayDivider,
  mountAttachment: (target, props) => view(target, Attachment, props),
});
