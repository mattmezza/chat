import { markupInput, replaceMarkup } from "/assets/chat/markup.js";

export const isSlashCommand = body => /^\/[a-z0-9][a-z0-9_-]{0,79}(?:[ \t\r\n]|$)/.test(body);

export function bindSlashCommands(field, api, currentPath) {
  const input = markupInput(field);
  const menu = document.createElement("div");
  menu.id = "slash-command-suggestions";
  menu.className = "mention-menu";
  menu.setAttribute("role", "listbox");
  menu.setAttribute("aria-label", "Slash commands");
  menu.hidden = true;
  field.form.append(menu);
  let timer, request, active = -1;
  const close = () => {
    clearTimeout(timer);
    request?.abort();
    menu.hidden = true;
    input.removeAttribute("aria-controls");
    input.removeAttribute("aria-activedescendant");
  };
  const choose = (button) => {
    close();
    replaceMarkup(field, button.dataset.command + " ", 0, field.value.length);
  };
  const refresh = () => {
    close();
    const prefix = field.value, route = currentPath();
    if (!route || !navigator.onLine || !/^\/[a-z0-9_-]{0,80}$/.test(prefix)) return;
    timer = setTimeout(async () => {
      const pending = request = new AbortController();
      try {
        const options = await api(route + "/commands?" + new URLSearchParams({ q: prefix }),
          undefined, { signal: pending.signal });
        if (pending.signal.aborted || route !== currentPath() || field.value !== prefix ||
            input !== document.activeElement || !options.length) return;
        active = -1;
        menu.replaceChildren(...options.map(({ command, name, hint }, index) => {
          const button = document.createElement("button");
          button.id = menu.id + "-" + index;
          button.type = "button";
          button.tabIndex = -1;
          button.dataset.command = command;
          button.setAttribute("role", "option");
          button.setAttribute("aria-selected", "false");
          const label = document.createElement("strong");
          label.textContent = command + (hint ? " " + hint : "");
          const app = document.createElement("span");
          app.textContent = name;
          button.append(label, app);
          return button;
        }));
        input.setAttribute("aria-controls", menu.id);
        menu.hidden = false;
      } catch {}
    }, 150);
  };
  menu.addEventListener("mousedown", event => event.preventDefault());
  menu.addEventListener("click", event => {
    const button = event.target.closest("[data-command]");
    if (button) choose(button);
  });
  field.addEventListener("input", refresh);
  field.form.addEventListener("submit", close, { capture: true });
  input.addEventListener("focus", refresh);
  input.addEventListener("blur", close);
  input.addEventListener("keydown", event => {
    if (menu.hidden || event.defaultPrevented || event.isComposing ||
        event.ctrlKey || event.metaKey || event.altKey || event.shiftKey) return;
    const buttons = Array.from(menu.children);
    if (event.key === "Escape") {
      close();
    } else if (event.key === "ArrowDown" || event.key === "ArrowUp") {
      event.preventDefault();
      const last = buttons.length - 1;
      active = event.key === "ArrowDown" ? (active === last ? 0 : active + 1) : (active <= 0 ? last : active - 1);
      buttons.forEach((button, index) => {
        button.setAttribute("aria-selected", String(active === index));
        button.classList.toggle("selected", active === index);
      });
      input.setAttribute("aria-activedescendant", buttons[active].id);
      buttons[active].scrollIntoView({ block: "nearest" });
    } else if (event.key === "Tab" || (event.key === "Enter" && active >= 0)) {
      event.preventDefault();
      event.stopImmediatePropagation();
      choose(buttons[Math.max(0, active)]);
    }
  }, true);
  return close;
}

export function watchSlashReplies(api, route, receipt, active, show) {
  const until = Date.now() + 30 * 60_000;
  let seen = 0, delay = 750;
  async function poll() {
    if (!active() || Date.now() >= until) return;
    try {
      if (navigator.onLine) {
        const result = await api(route + "/command-replies/" + receipt);
        if (!active()) return;
        if (result.replies.length > seen) show(result.replies.slice(seen));
        seen = result.replies.length;
        if (result.done) return;
      }
    } catch (error) {
      if (error.status === 404 || error.status === 401 || error.status === 403) return;
    }
    delay = Math.min(delay * 2, 15_000);
    setTimeout(poll, delay);
  }
  setTimeout(poll, delay);
}
