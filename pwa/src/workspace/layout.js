export function resizePanels(grid, local, scope) {
  const limits = { sidebar: [168, 540], drawer: [208, 560] };
  const threadMax = 900;
  const key = (name) => `chat-panel-width-${name}`;
  const scopedKey = (name) => key(name) + "-" + scope();
  const handles = [...grid.querySelectorAll("[data-resize]")];
  const current = {};
  const clamp = (value, low, high) => Math.min(high, Math.max(low, value));

  function layout(name, value) {
    const width = grid.clientWidth;
    const small = width <= 620;
    const desktop = width > 920;
    const large = width > 1170;
    const drawerOpen = !grid.classList.contains("no-drawer");
    const threadOpen = grid.classList.contains("thread-open");
    const rail = small ? 59 : desktop ? (large ? 72 : 66) : 60;
    const defaults = { sidebar: small ? 245 : large ? 247 : desktop ? 221 : 197,
      drawer: desktop ? (large ? 356 : 318) : 340 };
    const available = width - rail - 290;
    const sideMax = small ? width - rail - 24 : available;
    const drawerMax = desktop ? available : width - 32;
    const bounds = { sidebar: [limits.sidebar[0], Math.min(limits.sidebar[1], sideMax)],
      drawer: [limits.drawer[0], Math.min(threadOpen ? threadMax : limits.drawer[1], drawerMax)] };
    for (const panel of Object.keys(bounds)) {
      const range = bounds[panel];
      range[0] = Math.max(0, Math.min(range[0], range[1]));
      range[1] = Math.max(range[0], range[1]);
      const saved = Number(local.get(scopedKey(panel), local.get(key(panel))));
      current[panel] = clamp(saved || defaults[panel], ...range);
    }
    if (desktop && drawerOpen) {
      const first = name === "drawer" ? "sidebar" : "drawer";
      const other = first === "drawer" ? "sidebar" : "drawer";
      current[first] = Math.min(current[first], available - bounds[other][0]);
      current[other] = Math.min(current[other], available - current[first]);
      for (const panel of Object.keys(bounds)) {
        const opposite = panel === "drawer" ? "sidebar" : "drawer";
        bounds[panel][1] = Math.min(bounds[panel][1], available - current[opposite]);
      }
    }
    if (name) current[name] = clamp(value, ...bounds[name]);
    for (const handle of handles) {
      const panel = handle.dataset.resize;
      grid.style.setProperty(`--${panel}-width`, `${current[panel]}px`);
      handle.setAttribute("aria-valuemin", bounds[panel][0]);
      handle.setAttribute("aria-valuemax", bounds[panel][1]);
      handle.setAttribute("aria-valuenow", current[panel]);
    }
  }

  function remember(name) {
    local.set(scopedKey(name), String(current[name]));
  }

  for (const handle of handles) {
    const name = handle.dataset.resize;
    const direction = name === "drawer" ? -1 : 1;
    let drag;
    handle.addEventListener("pointerdown", (event) => {
      if (drag || event.button !== 0) return;
      handle.focus();
      handle.setPointerCapture(event.pointerId);
      drag = { id: event.pointerId, x: event.clientX, width: current[name] };
      handle.dataset.dragging = "";
      grid.classList.add("panel-dragging");
    });
    handle.addEventListener("pointermove", (event) => {
      if (event.pointerId === drag?.id)
        layout(name, drag.width + (event.clientX - drag.x) * direction);
    });
    handle.addEventListener("lostpointercapture", (event) => {
      if (event.pointerId !== drag?.id) return;
      drag = undefined;
      delete handle.dataset.dragging;
      grid.classList.remove("panel-dragging");
      remember(name);
    });
    handle.addEventListener("keydown", (event) => {
      const step = event.shiftKey ? 32 : 8;
      const widths = { ArrowLeft: current[name] - direction * step,
        ArrowRight: current[name] + direction * step, Home: 0, End: Infinity };
      if (!Object.hasOwn(widths, event.key)) return;
      event.preventDefault();
      layout(name, widths[event.key]);
      remember(name);
    });
  }
  new ResizeObserver(() => layout()).observe(grid);
  return () => layout();
}
