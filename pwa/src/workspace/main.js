import { flushSync, mount, unmount } from "svelte";
import { writable } from "svelte/store";
import { startWorkspace } from "../../../assets/chat/app.js";
import "../../../assets/chat/register.js";
import { createPanels } from "../panels/panels.js";
import { timelineFragment, reactionFragment } from "../timeline/read.js";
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

function mountRecent(target) {
  const recent = writable({});
  const component = mount(Recent, { target, props: { recent } });
  return {
    update: (value) => flushSync(() => recent.set(value)),
    clear: () => unmount(component),
  };
}

function view(target, component, props) {
  const instance = flushSync(() => mount(component, { target, props }));
  return () => unmount(instance);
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

flushSync(() => mount(Workspace, { target: document.body, props: { ui } }));
startWorkspace({
  update, createPanels, mountRecent, mountPending, timelineFragment, reactionFragment,
  updateMini(fields) {
    meeting = { ...meeting, ...fields };
    update({ meeting });
  },
  mountThread: (target, props) => view(target, Thread, props),
  mountScheduleFields: (target, props) => view(target, ScheduleFields, props),
  mountAttachment: (target, props) => view(target, Attachment, props),
});
