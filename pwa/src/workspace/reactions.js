import { afterExit } from "../motion.js";

const messageSelector = "article[data-reaction-scope]";
const pillSelector = "button.reaction[data-emoji]";
const reactionButtons = (message, emoji) => [...message.querySelectorAll("button[data-emoji]")]
  .filter((button) => button.dataset.emoji === emoji);
const reactorKey = (message, emoji) => JSON.stringify([message.dataset.reactionScope, message.dataset.message, emoji]);

export function createReactions({ api, fragment, showError }) {
  const changes = new Map();
  const snapshots = new WeakMap();
  let tooltip;

  function snapshot(message, emoji) {
    if (!snapshots.has(message)) snapshots.set(message, new Map());
    const saved = snapshots.get(message);
    if (!saved.has(emoji)) {
      const buttons = reactionButtons(message, emoji);
      const pill = buttons.find((button) => button.matches(pillSelector));
      saved.set(emoji, {
        count: Number(pill?.querySelector(".reaction-count").textContent || 0),
        mine: (pill || buttons[0])?.getAttribute("aria-pressed") === "true",
        revision: Number(message.dataset.reactionRevision),
      });
    }
    return saved.get(emoji);
  }

  function paint(message, change) {
    const { emoji, confirmed, desired, writing } = change;
    const known = snapshot(message, emoji);
    const base = known.revision > confirmed.revision ? known : confirmed;
    const mine = writing ? desired : base.mine;
    const count = Math.max(0, base.count + Number(mine) - Number(base.mine));
    const buttons = reactionButtons(message, emoji);
    let pill = buttons.find((button) => button.matches(pillSelector));
    let list = message.querySelector(".reactions");
    if (count && !pill) {
      if (!list) {
        list = document.createElement("div");
        list.className = "reactions";
        const body = message.querySelector(".message-content");
        body.insertBefore(list, body.querySelector(":scope > .replies"));
      }
      pill = document.createElement("button");
      pill.type = "button";
      pill.className = "reaction";
      if (message.isConnected) pill.classList.add("motion-reaction");
      pill.dataset.action = "reaction";
      pill.dataset.emoji = emoji;
      const symbol = document.createElement("span");
      symbol.textContent = emoji;
      const total = document.createElement("span");
      total.className = "reaction-count";
      pill.append(symbol, total);
      list.append(pill);
      buttons.push(pill);
    }
    if (count) pill.querySelector(".reaction-count").textContent = count;
    else {
      pill?.remove();
      if (!list?.childElementCount) list?.remove();
    }
    for (const button of buttons) {
      button.classList.toggle("mine", mine);
      button.setAttribute("aria-pressed", String(mine));
    }
  }

  function copies({ scope, id }) {
    return [...document.querySelectorAll(`${messageSelector}[data-message="${id}"]`)]
      .filter((message) => message.dataset.reactionScope === scope);
  }

  function repaint(change) {
    for (const message of copies(change)) paint(message, change);
  }

  async function commit(change) {
    change.writing = true;
    repaint(change);
    try {
      while (change.desired !== change.confirmed.mine) {
        const { reaction_count, reacted, revision } = await api(change.scope + "/messages/reaction", {
          id: change.id, emoji: change.emoji, reacted: change.desired,
        });
        change.confirmed = { count: reaction_count, mine: reacted, revision };
        repaint(change);
      }
    } catch (reason) {
      showError(reason);
    } finally {
      change.writing = false;
      repaint(change);
      // Keep recently confirmed writes until already-started timeline requests can settle.
      if (changes.size > 128) {
        for (const [key, value] of changes) {
          if (!value.writing) changes.delete(key);
          if (changes.size <= 128) break;
        }
      }
    }
  }

  function toggle(message, emoji) {
    const scope = message.dataset.reactionScope, id = Number(message.dataset.message);
    if (!scope || !id || !emoji) return;
    closeTooltip();
    const key = reactorKey(message, emoji);
    const previous = changes.get(key);
    if (previous?.writing) {
      previous.desired = !previous.desired;
      repaint(previous);
      return;
    }
    const shown = message.isConnected ? message : copies({ scope, id })[0] || message;
    const visible = snapshot(shown, emoji);
    const confirmed = previous?.confirmed.revision >= visible.revision ? previous.confirmed : visible;
    const change = { scope, id, emoji, desired: !confirmed.mine, confirmed };
    changes.delete(key);
    changes.set(key, change);
    void commit(change);
  }

  function prepare(root) {
    if (!changes.size) return;
    for (const message of root.querySelectorAll(messageSelector)) {
      for (const change of changes.values()) {
        if (change.scope === message.dataset.reactionScope && change.id === Number(message.dataset.message))
          paint(message, change);
      }
    }
  }

  function closeTooltip() {
    if (!tooltip) return;
    const { button, box, controller, showTimer, hideTimer } = tooltip;
    tooltip = undefined;
    controller.abort();
    clearTimeout(showTimer);
    clearTimeout(hideTimer);
    button.removeAttribute("aria-describedby");
    if (box) {
      box.inert = true;
      box.querySelector("ul").removeAttribute("id");
      if (box.matches(":popover-open")) box.hidePopover();
      afterExit(box, () => box.remove());
    }
  }

  function placeTooltip({ button, box }) {
    if (!button.isConnected || !button.getClientRects().length) return closeTooltip();
    const anchor = button.getBoundingClientRect();
    const { offsetLeft = 0, offsetTop = 0, width = innerWidth, height = innerHeight } = window.visualViewport || {};
    const below = anchor.bottom + 6;
    const placeBelow = below + box.offsetHeight <= offsetTop + height - 8;
    box.dataset.placement = placeBelow ? "below" : "above";
    box.style.left = `${Math.max(offsetLeft + 8, Math.min(anchor.left, offsetLeft + width - box.offsetWidth - 8))}px`;
    box.style.top = `${placeBelow ? below : Math.max(offsetTop + 8, anchor.top - box.offsetHeight - 6)}px`;
  }

  async function loadPeople(current, more) {
    const { button, message, controller } = current, { signal } = controller;
    const query = new URLSearchParams({ id: message.dataset.message, emoji: button.dataset.emoji });
    if (more) query.set("after", more.dataset.reactionAfter);
    try {
      const content = await fragment(message.dataset.reactionScope + "/reactions?" + query, signal);
      if (signal.aborted) return;
      if (!button.isConnected) return closeTooltip();
      if (more) {
        current.box.querySelector("ul").append(...content.querySelectorAll("li"));
        const next = content.querySelector("[data-reaction-after]");
        if (next) more.dataset.reactionAfter = next.dataset.reactionAfter;
        else more.remove();
        return placeTooltip(current);
      }
      const box = document.createElement("div");
      box.className = "reaction-people";
      box.popover = "manual";
      box.append(content);
      const list = box.querySelector("ul");
      list.id = "reaction-people";
      list.setAttribute("role", "tooltip");
      button.setAttribute("aria-describedby", list.id);
      message.append(box);
      current.box = box;
      box.showPopover({ source: button });
      placeTooltip(current);
      box.addEventListener("click", (event) => {
        const next = event.target.closest("[data-reaction-after]");
        if (!next || next.disabled) return;
        next.disabled = true;
        void loadPeople(current, next).finally(() => { next.disabled = false; });
      }, { signal });
      box.addEventListener("toggle", () => {
        if (!box.matches(":popover-open")) closeTooltip();
      }, { signal });
      document.addEventListener("scroll", (event) => {
        if (event.target !== box) placeTooltip(current);
      }, { signal, capture: true });
      window.visualViewport?.addEventListener("resize", () => placeTooltip(current), { signal });
    } catch (reason) {
      if (signal.aborted) return;
      if (more) showError(reason);
      else closeTooltip();
    }
  }

  function enter(element, keyboard) {
    if (tooltip?.box?.contains(element) || tooltip?.button.contains(element)) {
      clearTimeout(tooltip.hideTimer);
      return;
    }
    const button = element.closest(pillSelector);
    if (!button || (keyboard && !button.matches(":focus-visible"))) return;
    const message = button.closest(messageSelector);
    if (!message) return;
    closeTooltip();
    const current = { button, message, controller: new AbortController() };
    tooltip = current;
    current.showTimer = setTimeout(() => loadPeople(current), 210);
  }

  function leave(element, to) {
    if (!tooltip || !(tooltip.button.contains(element) || tooltip.box?.contains(element))) return;
    if (tooltip.button.contains(to) || tooltip.box?.contains(to)) return;
    if (!tooltip.box) return closeTooltip();
    clearTimeout(tooltip.hideTimer);
    tooltip.hideTimer = setTimeout(closeTooltip, 160);
  }

  document.addEventListener("pointerover", (event) => {
    if (event.pointerType !== "touch") enter(event.target, false);
  });
  document.addEventListener("pointerout", (event) => {
    if (event.pointerType !== "touch") leave(event.target, event.relatedTarget);
  });
  document.addEventListener("focusin", (event) => enter(event.target, true));
  document.addEventListener("focusout", (event) => leave(event.target, event.relatedTarget));
  document.addEventListener("pointerdown", (event) => {
    if (!tooltip?.box?.contains(event.target) && !tooltip?.button.contains(event.target)) closeTooltip();
  });
  document.addEventListener("keydown", (event) => {
    if (event.key !== "Escape" || !tooltip) return;
    if (tooltip.box?.contains(document.activeElement)) tooltip.button.focus();
    closeTooltip();
    event.preventDefault();
    event.stopImmediatePropagation();
  }, { capture: true });

  return { prepare, toggle };
}
