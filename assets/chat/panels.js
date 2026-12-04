export function createPanels(ui) {
  const {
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
    confirmAction,
    showPanel,
    selectChannel,
    switchWorkspace,
    refresh,
    loadDetails,
    workspacePath,
    path,
    getState,
    getChannel,
    workspace,
    admin,
    setTheme,
    local,
    queued,
    queueKey,
  } = ui;
  const asList = (value) => value || [];
  const error = (reason) => toast(reason.message);
  const wsAction = (action, data) =>
    api(workspacePath() + "/settings/" + action, data);
  const channelAction = (action, data) =>
    api(path() + "/details/" + action, data);
  const settingsData = () => api(workspacePath() + "/insights/settings");
  const appPanel = $("#panel-page");
  const empty = (text) => `<p class="form-caption">${esc(text)}</p>`;
  const option = (value, text, selected = false) =>
    `<option value="${esc(value)}" ${selected ? "selected" : ""}>${esc(text)}</option>`;
  const input = (name, label, value = "", extra = "") =>
    `<label>${esc(label)}<input name="${name}" value="${esc(value)}" ${extra}></label>`;
  const select = (name, label, options) =>
    `<label>${esc(label)}<select name="${name}">${options}</select></label>`;
  const button = (name, text, logo, classes = "secondary") =>
    `<button type="button" class="${classes}" data-setting="${name}">${logo ? icon(logo) : ""}${esc(text)}</button>`;
  const groups = () => asList(getState().data.groups);
  const channels = () =>
    asList(getState().data.channels).filter((c) => c.kind !== "dm");
  const roles = ["admin", "member", "guest"];
  const channelOptions = (id = 0, none = true) =>
    (none ? option(0, "No channel", id === 0) : "") +
    channels()
      .map((c) => option(c.id, "#" + c.name, c.id === id))
      .join("");
  const formatSize = (bytes) => {
    bytes = Number(bytes) || 0;
    for (const [size, unit] of [
      [1024 ** 3, "GiB"],
      [1024 ** 2, "MiB"],
      [1024, "KiB"],
    ]) {
      if (bytes >= size)
        return `${(bytes / size).toLocaleString(undefined, { maximumFractionDigits: 1 })} ${unit}`;
    }
    return bytes.toLocaleString() + " B";
  };
  const count = (value) => (Number(value) || 0).toLocaleString();
  const table = (headers, rows, none = "No activity during this period.") =>
    rows.length
      ? `<table><thead><tr>${headers.map((label) => `<th scope="col">${esc(label)}</th>`).join("")}</tr></thead><tbody>${rows
          .map(
            (items) =>
              `<tr>${items.map((value) => `<td>${value}</td>`).join("")}</tr>`,
          )
          .join("")}</tbody></table>`
      : `<p>${esc(none)}</p>`;
  const box = (name, content, extra = "") =>
    `<section class="data-box"><div class="box-head"><h2>${esc(name)}</h2>${extra}</div>${content}</section>`;
  const idOf = (element) => Number(element.dataset.id);
  function pageClick(handler) {
    appPanel.onclick = (event) => {
      const element = event.target.closest("[data-setting]");
      if (element) handler(element, event).catch(error);
    };
  }
  function useSearch(root, callback) {
    const field = $("input", root);
    let debounce;
    field.addEventListener("input", () => {
      clearTimeout(debounce);
      debounce = setTimeout(
        () => callback(field.value.trim()).catch(error),
        170,
      );
    });
    callback(field.value.trim()).catch(error);
  }
  const resultHTML = (
    row,
  ) => `<button type="button" class="result-row" data-result="${row.id}" data-chat="${row.channel_id}" data-thread="${row.thread_id || 0}">
        ${icon("messages-square")} <span><b>${esc(row.author)}</b> <small>#${esc(row.channel)} · ${esc(time(row.created, { month: "short", day: "numeric" }))}</small>
        <p>${esc(row.body || "Attachment")}</p></span></button>`;
  function followResults(root, threadAlways = false) {
    root.addEventListener("click", (event) => {
      const hit = event.target.closest("[data-result]");
      if (!hit) return;
      $("#dialog").close();
      Promise.resolve(
        selectChannel(+hit.dataset.chat, {
          jump: +hit.dataset.result,
          thread:
            +hit.dataset.thread || (threadAlways ? +hit.dataset.result : 0),
        }),
      ).catch(error);
    });
  }
  function search() {
    if (!getState().workspace) return;
    const dialog = popup(
      "Search workspace",
      `<div class="dialog-search">${icon("search")}<input type="search" data-focus aria-label="Search query" placeholder="Search messages or teammates"></div><div id="search-result"></div>`,
    );
    const rows = $("#search-result", dialog);
    let generation = 0;
    async function query(needle, before = 0) {
      const turn = ++generation;
      if (!needle) {
        rows.innerHTML = empty(
          "Enter a word or phrase to search conversations you can access.",
        );
        return;
      }
      const response = await api(
        workspacePath() +
          `/insights/search?q=${encodeURIComponent(needle)}&before=${before}`,
      );
      if (turn !== generation) return;
      const batch = asList(response.messages);
      const results = batch.map(resultHTML).join("");
      rows.querySelector("[data-search-more]")?.remove();
      if (before) rows.insertAdjacentHTML("beforeend", results);
      else rows.innerHTML = results || empty("No matching messages.");
      if (batch.length === 40)
        rows.insertAdjacentHTML(
          "beforeend",
          `<button class="older" data-search-more="${batch.at(-1).id}">More results</button>`,
        );
    }
    useSearch(dialog, query);
    followResults(rows);
    rows.onclick = (event) => {
      const more = event.target.closest("[data-search-more]");
      if (more)
        query($("input", dialog).value.trim(), +more.dataset.searchMore).catch(
          error,
        );
    };
  }
  async function resultPage(type, before = 0) {
    const title = type === "saved" ? "Saved messages" : "Threads";
    const set = await api(
      workspacePath() + `/insights/${type}?before=${before}`,
    );
    const rows = asList(set.messages);
    if (!before) {
      showPanel(type, title, '<div class="data-box" id="result-feed"></div>');
      followResults($("#result-feed"), type === "threads");
    }
    const root = $("#result-feed");
    root.querySelector("[data-more]")?.remove();
    root.insertAdjacentHTML(
      "beforeend",
      rows.map(resultHTML).join("") ||
        (!before
          ? empty(
              type === "saved"
                ? "Save a message with the bookmark button to find it here."
                : "Threads you start or reply to appear here.",
            )
          : ""),
    );
    if (rows.length === 40)
      root.insertAdjacentHTML(
        "beforeend",
        `<button class="older" data-more="${rows.at(-1).id}">Load more</button>`,
      );
    root.onclick = (event) => {
      const more = event.target.closest("[data-more]");
      if (more) resultPage(type, +more.dataset.more).catch(error);
    };
  }
  function memberBrowser(root, view, { target = 0, label = "Find a teammate", render }) {
    root.innerHTML = `<div class="dialog-search">${icon("search")}<input type="search" maxlength="80" data-focus aria-label="${esc(label)}" placeholder="${esc(label)}"></div>
        <div data-member-results aria-live="polite"></div><div class="member-pagination" hidden>
          <button class="secondary" type="button" data-member-prev>Previous</button>
          <span data-member-page></span><button class="secondary" type="button" data-member-next>Next</button></div>`;
    const field = $("input", root);
    const results = $("[data-member-results]", root);
    const nav = $(".member-pagination", root);
    const prev = $("[data-member-prev]", root);
    const next = $("[data-member-next]", root);
    const workspace = workspacePath();
    let cursors = [0], page = 0, nextCursor = 0, pending, timer;
    async function load(index = page) {
      pending?.abort();
      const request = new AbortController();
      pending = request;
      prev.disabled = next.disabled = true;
      try {
        const params = new URLSearchParams({ q: field.value.trim(), after: cursors[index], target });
        const data = await api(`${workspace}/members/${view}?${params}`, undefined, {signal: request.signal});
        if (request.signal.aborted || !root.isConnected || workspace !== workspacePath()) return;
        page = index;
        nextCursor = data.next;
        results.innerHTML = render(asList(data.members));
        nav.hidden = !page && !nextCursor;
        prev.disabled = !page;
        next.disabled = !nextCursor;
        $("[data-member-page]", root).textContent = `Page ${page + 1}`;
      } catch (reason) {
        if (!request.signal.aborted) {
          results.textContent = reason.message;
          prev.disabled = !page;
        }
      }
    }
    field.addEventListener("input", () => {
      pending?.abort();
      clearTimeout(timer);
      cursors = [0];
      page = 0;
      nextCursor = 0;
      results.replaceChildren();
      nav.hidden = true;
      timer = setTimeout(load, 170);
    });
    prev.onclick = () => page && load(page - 1);
    next.onclick = () => {
      if (!nextCursor) return;
      cursors[page + 1] = nextCursor;
      load(page + 1);
    };
    load();
    return { load, results };
  }
  const personRow = (person, action, selected = false) =>
    `<button class="people-row" type="button" data-${action}="${person.id}" data-name="${esc(person.name)}" ${action === "pick" ? `aria-pressed="${selected}"` : ""}>
       ${avatar(person, online(person.seen))}<span><b>${esc(person.name)}</b><small>${esc(person.role)}${online(person.seen) ? " · Online" : ""}</small></span>
       ${icon(action === "pick" ? (selected ? "check" : "plus") : "chevron-right")}</button>`;

  async function openDM(users) {
    const result = await wsAction("dm", { users });
    if ($("#dialog").open) $("#dialog").close();
    await refresh();
    await selectChannel(result.id);
  }
  function directory(mode) {
    const compose = mode === "dms";
    const dialog = popup(
      compose ? "New direct message" : "People",
      (compose ? '<div class="member-selection" aria-label="Selected recipients"></div>' : "") +
        '<div class="member-picker"></div>' +
        (compose ? '<div class="dialog-buttons"><button type="button" class="primary" data-open-dm disabled>Open conversation</button></div>' :
          (groups().length ? `<details class="member-picker"><summary>User groups</summary>${groups().map((g) =>
            `<div class="people-row">${icon("users")}<span><b>@${esc(g.name)}</b><small>${g.members} members</small></span></div>`).join("")}</details>` : "")),
    );
    const picked = new Map();
    const browser = memberBrowser($(".member-picker", dialog), compose ? "dm" : "people", {
      render: (rows) => rows.map((p) => personRow(p, compose ? "pick" : "person", picked.has(p.id))).join("") ||
        empty("No teammates found."),
    });
    const selection = $(".member-selection", dialog);
    const submit = $("[data-open-dm]", dialog);
    function sync() {
      selection.innerHTML = [...picked].map(([id, name]) =>
        `<button type="button" class="secondary" data-drop-recipient="${id}" aria-label="Remove ${esc(name)}">${esc(name)} ${icon("x")}</button>`,
      ).join("");
      submit.disabled = !picked.size;
      for (const button of browser.results.querySelectorAll("[data-pick]")) {
        const selected = picked.has(+button.dataset.pick);
        button.setAttribute("aria-pressed", String(selected));
        $(".icon:last-child", button).className = `icon i-${selected ? "check" : "plus"}`;
      }
    }
    browser.results.onclick = async (event) => {
      const entry = event.target.closest("[data-person], [data-pick]");
      if (!entry) return;
      if (!compose) {
        entry.disabled = true;
        try { await openDM([+entry.dataset.person]); }
        catch (reason) { error(reason); entry.disabled = false; }
        return;
      }
      const id = +entry.dataset.pick;
      if (picked.has(id)) picked.delete(id);
      else if (picked.size < 8) picked.set(id, entry.dataset.name);
      else return toast("A group message can have up to nine people.");
      sync();
    };
    if (!compose) return;
    selection.onclick = (event) => {
      const entry = event.target.closest("[data-drop-recipient]");
      if (entry) { picked.delete(+entry.dataset.dropRecipient); sync(); }
    };
    submit.onclick = async () => {
      submit.disabled = true;
      try { await openDM([...picked.keys()]); }
      catch (reason) { error(reason); submit.disabled = false; }
    };
  }

  function convertDM() {
    const id = getChannel().id;
    modalForm(
      "Convert to a private channel",
      "<p>Everyone in this conversation will keep access. Anyone added to the channel can read its previous messages and files.</p>" +
        input("name", "Channel name", "", 'data-focus required maxlength="80" pattern="[a-z0-9][a-z0-9_-]*" placeholder="project-planning"'),
      "Convert to private channel",
      async (fields) => {
        await channelAction("convert", {name: fields.get("name")});
        await refresh();
        await selectChannel(id, {force: true});
      },
    );
  }
  function channelForm(edit) {
    const channel = edit ? getChannel() : null;
    modalForm(
      edit ? "Edit channel" : "Create a channel",
      input(
        "name",
        "Channel name",
        channel?.name,
        'data-focus required maxlength="80" pattern="[a-z0-9][a-z0-9_-]*" placeholder="design-team"',
      ) +
        input(
          "topic",
          "Topic",
          channel?.topic,
          'maxlength="300" placeholder="What is this channel about?"',
        ) +
        (!edit
          ? '<label class="checkbox"><input type="checkbox" name="private"> Private channel</label>'
          : ""),
      edit ? "Save changes" : "Create channel",
      async (data) => {
        const payload = {
          name: data.get("name"),
          topic: data.get("topic"),
          private: data.has("private"),
        };
        if (edit) {
          await channelAction("update", payload);
          await refresh();
          await loadDetails();
          toast("Channel updated.");
        } else {
          const result = await wsAction("channel", payload);
          await refresh();
          await selectChannel(result.id);
        }
      },
    );
  }
  function sectionForm(existing) {
    modalForm(
      existing ? "Rename section" : "Create section",
      input(
        "name",
        "Section name",
        existing?.name,
        'required maxlength="50" data-focus',
      ),
      existing ? "Save name" : "Create section",
      async (data) => {
        await wsAction("section", {
          name: data.get("name"),
          id: existing?.id || 0,
        });
        await refresh();
      },
    );
  }
  function sectionMenu(target) {
    const id = Number(target.dataset.section?.split("-")[1]);
    const found = getState().data.sections.find((section) => section.id === id);
    const all = getState().data.sections,
      current = all.findIndex((section) => section.id === id);
    const element = popup(
      found.name,
      `<div class="form-stack">${button("rename", "Rename section", "square-pen")}
            ${current > 0 ? button("up", "Move up", "arrow-up-right") : ""}${current < all.length - 1 ? button("down", "Move down", "arrow-down") : ""}
            ${button("delete", "Delete section", "trash", "danger-button")}</div>`,
    );
    $(".form-stack", element).onclick = (event) => {
      const action = event.target.closest("[data-setting]")?.dataset.setting;
      if (action === "rename") sectionForm(found);
      if (action === "up" || action === "down")
        wsAction("section-order", { id, direction: action === "up" ? -1 : 1 })
          .then(async () => {
            await refresh();
            $("#dialog").close();
          })
          .catch(error);
      if (action === "delete")
        confirmAction(
          "Delete section",
          "The channels will move back to their default lists.",
          "Delete section",
          async () => {
            await wsAction("section-delete", { id });
            await refresh();
          },
        );
    };
  }
  function move() {
    const channel = getChannel();
    const current = getState().data.placements.find(
      (p) => p.channel_id === channel.id,
    );
    modalForm(
      "Move conversation",
      select(
        "id",
        "Section",
        option(0, "Default location", !current) +
          getState()
            .data.sections.map((s) =>
              option(s.id, s.name, s.id === current?.section_id),
            )
            .join(""),
      ),
      "Move",
      async (data) => {
        await wsAction("place", {
          id: Number(data.get("id")),
          channel: channel.id,
        });
        await refresh();
      },
    );
  }
  function memberManager({title, view, target, writable, update, columns, row, remove, promote}) {
    const root = popup(title,
      (writable ? '<div data-member-add class="member-picker"></div>' : "") +
      '<div data-member-table class="data-box"></div>',
    );
    const roster = memberBrowser($("[data-member-table]", root), view, {
      target, label: "Search members", render: (data) => table(columns, data.map(row), "No matching members."),
    });
    const add = writable ? memberBrowser($("[data-member-add]", root), view + "-add", {
      target, label: "Find someone to add", render: (data) => data.map((p) => personRow(p, "add-member")).join("") || empty("No eligible teammates found."),
    }) : null;
    async function change(button, action, user, role) {
      button.disabled = true;
      try {
        await update(action, user, role);
        await Promise.all([roster.load(), add?.load()]);
      } catch (reason) {
        error(reason);
        roster.load();
        button.disabled = false;
      }
    }
    if (add) add.results.onclick = (event) => {
      const button = event.target.closest("[data-add-member]");
      if (button) change(button, "add", +button.dataset.addMember);
    };
    if (remove) roster.results.onclick = (event) => {
      const button = event.target.closest("[data-remove]");
      if (button) change(button, "remove", +button.dataset.remove);
    };
    if (promote) roster.results.onchange = (event) => {
      const button = event.target;
      if (button.dataset.promote) change(button, "manager", +button.dataset.promote, button.value === "manager");
    };
  }

  function manageChannel() {
    const state = getState();
    const manage = !!state.details?.can_manage && getChannel().kind !== "dm";
    const me = state.data.me.id;
    memberManager({
      title: "Channel members", view: "channel", target: getChannel().id,
      writable: manage, remove: manage, promote: manage,
      columns: ["Teammate", "Channel role", ...(manage ? ["Action"] : [])],
      row: (p) => [
        esc(p.name),
        manage && p.id !== me && p.role !== "guest"
          ? `<select aria-label="Role for ${esc(p.name)}" data-promote="${p.id}">${option("member", "Member", !p.manager)}${option("manager", "Manager", !!p.manager)}</select>`
          : p.manager ? "Manager" : esc(p.role),
        ...(manage ? [p.id === me ? "" : `<button class="icon-button" data-remove="${p.id}" aria-label="Remove ${esc(p.name)}">${icon("x")}</button>`] : []),
      ],
      update: async (action, user, manager) => {
        await channelAction(action, {user, manager});
        await refresh();
        await loadDetails();
      },
    });
  }
  async function analytics(view = "workspace", days = 30) {
    const route =
      view === "channel"
        ? path() + "/insights/channel"
        : workspacePath() + "/insights/" + view;
    const data = await api(route + "?days=" + days);
    const summary = data.summary?.[0] || {};
    const rows = asList(data.workspaces);
    const totals = rows.reduce((result, row) => {
      for (const key of [
        "seats",
        "channels",
        "messages",
        "authors",
        "meetings",
        "bytes",
        "text_bytes",
      ])
        result[key] = (result[key] || 0) + Number(row[key] || 0);
      return result;
    }, {});
    const current = view === "organization" ? totals : summary;
    const metrics = [
      ["messages-square", "Messages", count(current.messages)],
      [
        "users",
        view === "organization" ? "Workspace seats" : "Active authors",
        count(view === "organization" ? current.seats : current.authors),
      ],
      ["video", "Meetings", count(current.meetings)],
      [
        "files",
        "Content storage",
        formatSize((current.bytes || 0) + (current.text_bytes || 0)),
      ],
    ];
    if (view === "organization")
      metrics.push(
        ["layout-grid", "Workspaces", count(data.totals?.[0]?.workspaces)],
        ["users", "Unique seats", count(data.totals?.[0]?.unique_seats)],
        ["users", "Active authors", count(data.totals?.[0]?.active_authors)],
      );
    else
      metrics.push(
        ["chat", "Thread replies", count(summary.replies)],
        ["smile", "Reactions", count(summary.reactions)],
        ["file", "Files shared", count(summary.shared_files)],
        ["headset", "Meeting attendees", count(summary.attendees)],
        [
          "clock",
          "Meeting minutes",
          count(Math.round(summary.call_seconds / 60)),
        ],
      );
    if (view === "workspace")
      metrics.push(
        ["users", "Seats", count(summary.seats)],
        ["shield", "Guests", count(summary.guests)],
        [
          "files",
          "Average storage per seat",
          formatSize(
            asList(data.people)
              .filter((p) => p.role !== "guest")
              .reduce((bytes, row) => bytes + row.bytes + row.text_bytes, 0) /
              Math.max(1, summary.seats),
          ),
        ],
      );
    const activity = asList(data.activity),
      high = Math.max(1, ...activity.map((row) => row.messages));
    const chart = activity.length
      ? `<div class="chart">${activity
          .map(
            (row) => `<div class="chart-row">
            <span>${esc(new Date(row.day + "T00:00:00").toLocaleDateString(undefined, { month: "short", day: "numeric" }))}</span>
            <span><i style="--bar-width:${(row.messages / high) * 100}%"></i></span><b>${row.messages}</b></div>`,
          )
          .join("")}</div>`
      : empty("No messages in this time range.");
    const toolbar = `<div class="tabs">${admin() ? ["workspace", "organization"].map((name) => `<button type="button" data-setting="insights-${name}" class="${view === name ? "current" : ""}">${name === "workspace" ? "Workspace" : "Organization"}</button>`).join("") : ""}
            ${getState().details?.can_manage ? `<button type="button" data-setting="insights-channel" class="${view === "channel" ? "current" : ""}">Channel</button>` : ""}</div>`;
    let breakdown =
      view === "organization"
        ? box(
            "Workspace activity and storage",
            table(
              [
                "Workspace",
                "Seats",
                "Channels",
                "Messages",
                "Active authors",
                "Meetings",
                "Content storage",
              ],
              rows.map((row) => [
                esc(row.name),
                count(row.seats),
                count(row.channels),
                count(row.messages),
                count(row.authors),
                count(row.meetings),
                formatSize(row.bytes + row.text_bytes),
              ]),
            ),
          ) + box("Organization message activity", chart)
        : box("Message activity", chart);
    if (view === "workspace")
      breakdown +=
        box(
          "Storage by seat",
          '<div id="seat-storage"></div>',
        ) +
        box(
          "Channel activity",
          table(
            ["Channel", "Messages", "Authors"],
            asList(data.channels).map((row) => [
              "#" + esc(row.name),
              count(row.messages),
              count(row.authors),
            ]),
          ),
        );
    if (view === "channel")
      breakdown += box(
        "Contributors",
        table(
          ["Teammate", "Messages", "Latest activity"],
          asList(data.people).map((row) => [
            esc(row.name),
            count(row.messages),
            esc(
              time(row.last, {
                month: "short",
                day: "numeric",
                hour: "numeric",
                minute: "2-digit",
              }),
            ),
          ]),
        ),
      );
    showPanel(
      "analytics",
      view === "channel"
        ? "Channel insights"
        : view === "organization"
          ? "Organization insights"
          : "Workspace insights",
      toolbar +
        `<div class="metrics">${metrics.map(([i, name, value]) => `<div class="metric">${icon(i)}<b>${esc(value)}</b><span>${esc(name)}</span></div>`).join("")}</div>` +
        breakdown,
    );
    $(".page-head", appPanel).insertAdjacentHTML(
      "beforeend",
      `<select aria-label="Time range">${[7, 30, 90].map((n) => option(n, "Last " + n + " days", days === n)).join("")}</select>`,
    );
    $(".page-head select", appPanel).onchange = (event) =>
      analytics(view, +event.target.value).catch(error);
    if (view === "workspace")
      memberBrowser($("#seat-storage", appPanel), "storage", {
        render: (rows) => table(
          ["Teammate", "Role", "Messages in history", "Files", "Message text", "Total"],
          rows.map((row) => [esc(row.name), esc(row.role), count(row.messages), formatSize(row.bytes),
            formatSize(row.text_bytes), formatSize((row.bytes || 0) + (row.text_bytes || 0))]),
          "No matching members.",
        ),
      });
    pageClick(async (element) =>
      analytics(element.dataset.setting.split("-")[1], days),
    );
  }
  function preferences() {
    const profile = getState().data.me;
    const pending = queued();
    const dlg = modalForm(
      "Preferences",
      input(
        "name",
        "Display name",
        profile.name,
        'data-focus required maxlength="80"',
      ) +
        select(
          "theme",
          "Appearance",
          ["light", "dark", "system"]
            .map((theme) =>
              option(
                theme,
                theme[0].toUpperCase() + theme.slice(1),
                local.get("chat-theme", "light") === theme,
              ),
            )
            .join(""),
        ) +
        (pending.length
          ? `<div class="data-box"><h3>Queued messages</h3>${pending.map((job, i) => `<p>${esc(job.message.body.slice(0, 100))} ${job.failed ? " · Needs attention" : ""} <button type="button" class="secondary" data-copy-job="${i}">Copy</button> <button type="button" class="secondary" data-drop-job="${i}">Discard</button></p>`).join("")}</div>`
          : ""),
      "Save preferences",
      async (fields) => {
        await wsAction("profile", { name: fields.get("name") });
        setTheme(fields.get("theme"));
        await refresh();
        toast("Preferences saved.");
      },
    );
    const handled = (event) => {
      const button = event.target.closest("[data-copy-job],[data-drop-job]");
      if (!button) return;
      if (button.dataset.copyJob !== undefined)
        navigator.clipboard
          .writeText(pending[+button.dataset.copyJob].message.body)
          .then(() => toast("Message copied."), error);
      else {
        const nonce = pending[+button.dataset.dropJob].message.nonce;
        local.set(
          queueKey(),
          JSON.stringify(queued().filter((job) => job.message.nonce !== nonce)),
        );
        preferences();
      }
    };
    $("form", dlg).addEventListener("click", handled);
  }
  async function settings(tab = "general") {
    if (!admin()) return;
    const data = await settingsData(),
      config = data.workspace?.[0] || {};
    const invite = () =>
      modalForm(
        "Invite to " + workspace().name,
        input(
          "email",
          "Email address",
          "",
          'type="email" required data-focus maxlength="254"',
        ) +
          select(
            "role",
            "Workspace role",
            roles
              .filter(
                (role) => role !== "admin" || getState().data.role === "owner",
              )
              .map((role) => option(role, role, role === "member"))
              .join(""),
          ) +
          select("channel", "Channel for guest access", channelOptions()),
        "Create invitation",
        async (fields) => {
          const result = await wsAction("invite", {
            email: fields.get("email"),
            role: fields.get("role"),
            channel: +fields.get("channel"),
          });
          const absolute = new URL(result.url, location.href).href;
          const dlg = popup(
            "Invitation ready",
            `<p>Send this link to the teammate you invited. It expires in seven days.</p><label>Invitation link<input readonly data-focus value="${esc(absolute)}"></label><div class="dialog-buttons">${button("copy", "Copy link", "link", "primary")}</div>`,
          );
          $("[data-setting=copy]", dlg).onclick = () =>
            navigator.clipboard
              .writeText(absolute)
              .then(() => toast("Invitation copied."), error);
          settings("people").catch(error);
          return false;
        },
      );
    const groupForm = (id = 0, name = "") =>
      modalForm(
        id ? "Rename user group" : "Create user group",
        input(
          "name",
          "Group handle",
          name,
          'data-focus required maxlength="80" pattern="[a-z0-9][a-z0-9_-]*" placeholder="design"',
        ),
        id ? "Save name" : "Create group",
        async (fields) => {
          await wsAction("group", { id, name: fields.get("name") });
          await settings("groups");
        },
      );
    const groupPeople = (id) => {
      const group = groups().find((row) => row.id === id);
      if (!group) return;
      memberManager({
        title: "@" + group.name, view: "group", target: id, writable: true, remove: true,
        columns: ["Member", "Action"],
        row: (p) => [esc(p.name), `<button class="icon-button" type="button" data-remove="${p.id}" aria-label="Remove ${esc(p.name)}">${icon("x")}</button>`],
        update: async (action, user) => {
          await wsAction("group-member", {id, user, remove: action === "remove"});
          await refresh();
          await settings("groups");
        },
      });
    };
    const addIntegration = () =>
      modalForm(
        "Add integration",
        input(
          "name",
          "Integration name",
          "",
          'data-focus required maxlength="80"',
        ) +
          select(
            "kind",
            "Type",
            option("inbound", "Inbound message webhook") +
              option("outbound", "Outbound message webhook"),
          ) +
          select("channel", "Channel", channelOptions(0, false)) +
          input(
            "endpoint",
            "HTTPS endpoint for outbound webhooks",
            "",
            'type="url" maxlength="1024" placeholder="https://…"',
          ),
        "Create integration",
        async (fields) => {
          const kind = fields.get("kind");
          const result = await wsAction("integration", {
            name: fields.get("name"),
            kind,
            channel: +fields.get("channel"),
            endpoint: fields.get("endpoint"),
          });
          popup(
            "Integration created",
            `<p>${kind === "inbound" ? "Send a JSON body with a text field to " + esc(location.origin) + "/hooks/messages using this token as a Bearer credential." : "Use this signing secret to verify the X-Chat-Signature header on outbound requests."}
                    Copy the secret now.</p><label>Secret<input readonly data-focus value="${esc(result.token)}"></label>`,
          );
          await settings("apps");
          return false;
        },
      );
    const tabs = [
      ["general", "General"],
      ["people", "Permissions"],
      ["groups", "User groups"],
      ["apps", "Integrations"],
      ["data", "Data management"],
      ["audit", "Audit log"],
    ];
    const nav = `<div class="tabs">${tabs.map(([name, text]) => `<button type="button" data-setting="tab-${name}" class="${name === tab ? "current" : ""}">${text}</button>`).join("")}</div>`;
    let content = "";
    if (tab === "general")
      content =
        box(
          "Workspace appearance",
          `<form id="workspace-appearance" class="form-stack">${input("name", "Workspace name", config.name, 'required maxlength="80"')}${select("color", "Accent color", ["violet", "ocean", "rose", "forest"].map((c) => option(c, c, c === config.color)).join(""))}<div><button class="primary">Save appearance</button></div></form>`,
        ) +
        box(
          "Single sign-on",
          `<p>${data.sso ? "The identity broker is configured." : "Connect an OIDC identity broker to enable the SSO button on the sign-in page."}</p>`,
        );
    if (tab === "people")
      content =
        box("Members and roles", '<div id="permission-members"></div>', button("invite", "Invite teammate", "user-plus", "primary")) +
        box("Pending invitations", '<div id="pending-invitations"></div>');
    if (tab === "groups")
      content = box(
        "User groups",
        table(
          ["Handle", "Members", "Manage"],
          groups().map((group) => [
            "@" + esc(group.name),
            String(group.members),
            `<button class="secondary" data-setting="group-members" data-id="${group.id}">Members</button>
            <button class="icon-button" data-setting="group-rename" data-id="${group.id}" aria-label="Rename ${esc(group.name)}">${icon("edit")}</button>
            <button class="icon-button" data-setting="group-delete" data-id="${group.id}" aria-label="Delete ${esc(group.name)}">${icon("trash")}</button>`,
          ]),
          "No user groups.",
        ),
        button("group-new", "New group", "plus", "primary"),
      );
    if (tab === "apps")
      content = box(
        "Connected apps and automations",
        table(
          ["Name", "Type", "Channel", "Delivered", "Failed", "Status"],
          asList(data.integrations).map((row) => [
            esc(row.name),
            esc(row.kind),
            "#" + esc(row.channel),
            count(row.delivered),
            count(row.failed),
            `<button class="secondary" data-setting="integration-toggle" data-id="${row.id}" data-enabled="${row.enabled}">${row.enabled ? "Disable" : "Enable"}</button>`,
          ]),
          "No integrations yet.",
        ),
        button("integration", "Add integration", "plus", "primary"),
      );
    if (tab === "data")
      content =
        box(
          "Retention",
          `<form id="retention" class="form-stack">${input("days", "Retain messages for this many days", config.retention, 'type="number" required min="0" max="36500"')}
            <p>Use 0 to keep history indefinitely. Applying a shorter period removes expired messages and files.</p><div><button class="primary">Save retention</button></div></form>`,
        ) +
        box(
          "Move workspace content",
          `<p>Import a Slack JSON export or download Chat content and files you can access.</p><div class="flex flex-wrap gap-2">
                ${button("import", "Import Slack export", "import")}<a class="secondary" href="${workspacePath()}/export">${icon("download")} Export content</a>
                <input id="slack-import" type="file" accept=".zip,application/zip" hidden></div>`,
        );
    if (tab === "audit")
      content = box("Workspace activity", '<div id="audit-results"></div>');
    showPanel("settings", "Workspace settings", nav + content);
    let permissions;
    if (tab === "people") {
      permissions = memberBrowser($("#permission-members", appPanel), "permissions", {
        render: (rows) => table(["Teammate", "Email", "Role", ""], rows.map((p) => {
          const state = getState().data;
          const edit = p.role !== "owner" && p.id !== state.me.id && (p.role !== "admin" || state.role === "owner");
          return [
            esc(p.name), esc(p.email),
            edit ? `<select aria-label="Role for ${esc(p.name)}" data-member-role="${p.id}">${roles
              .filter((role) => role !== "admin" || state.role === "owner")
              .map((role) => option(role, role, role === p.role)).join("")}</select>` : esc(p.role),
            edit ? `<button data-setting="remove-member" data-id="${p.id}" class="icon-button" aria-label="Remove ${esc(p.name)}">${icon("trash")}</button>` : "",
          ];
        }), "No matching members."),
      });
      memberBrowser($("#pending-invitations", appPanel), "invites", {
        label: "Search invitations",
        render: (rows) => table(["Email", "Role", "Expires"], rows.map((p) =>
          [esc(p.email), esc(p.role), esc(time(p.expires, {month: "short", day: "numeric"}))]), "No matching invitations."),
      });
      permissions.results.onchange = async (event) => {
        const element = event.target;
        if (!element.dataset.memberRole) return;
        element.disabled = true;
        try {
          await wsAction("role", {user: +element.dataset.memberRole, role: element.value});
          await refresh();
        } catch (reason) { error(reason); }
        await permissions.load();
      };
    }
    pageClick(async (target) => {
      const action = target.dataset.setting;
      if (action.startsWith("tab-")) return settings(action.slice(4));
      if (action === "invite") return invite();
      if (action === "group-new") return groupForm();
      if (action === "group-members") return groupPeople(idOf(target));
      if (action === "group-rename")
        return groupForm(
          idOf(target),
          groups().find((group) => group.id === idOf(target))?.name || "",
        );
      if (action === "group-delete")
        return confirmAction(
          "Delete user group",
          "This removes the group and its member list.",
          "Delete group",
          async () => {
            await wsAction("group-delete", { id: idOf(target) });
            await refresh();
            await settings("groups");
          },
        );
      if (action === "remove-member")
        return confirmAction(
          "Remove workspace member",
          "This member will lose access to the workspace.",
          "Remove member",
          async () => {
            await wsAction("remove", { user: idOf(target) });
            await refresh();
            await permissions.load();
          },
        );
      if (action === "integration") return addIntegration();
      if (action === "integration-toggle") {
        await wsAction("integration-toggle", {
          id: idOf(target),
          enabled: target.dataset.enabled === "0",
        });
        return settings("apps");
      }
      if (action === "import") return $("#slack-import").click();
      if (action === "audit-more") return auditPage(idOf(target));
    });
    const appearance = $("#workspace-appearance", appPanel);
    if (appearance)
      appearance.onsubmit = async (event) => {
        event.preventDefault();
        const fields = new FormData(appearance);
        try {
          await wsAction("appearance", Object.fromEntries(fields));
          await refresh();
          toast("Workspace appearance saved.");
        } catch (reason) {
          error(reason);
        }
      };
    const retention = $("#retention", appPanel);
    if (retention)
      retention.onsubmit = (event) => {
        event.preventDefault();
        const days = +new FormData(retention).get("days");
        confirmAction(
          "Update retention",
          days === 0
            ? "New messages will remain in history indefinitely."
            : `Messages older than ${days} days will be removed.`,
          "Apply retention",
          async () => {
            await wsAction("retention", { days });
            toast("Retention updated.");
            await settings("data");
          },
        );
      };
    const file = $("#slack-import", appPanel);
    if (file)
      file.onchange = async () => {
        const upload = file.files[0];
        if (!upload) return;
        if (upload.size > 32 * 1024 * 1024) {
          toast("Choose a Slack ZIP up to 32 MiB.");
          file.value = "";
          return;
        }
        toast("Importing Slack messages…");
        try {
          const result = await api(workspacePath() + "/import", upload);
          toast(
            `Imported ${count(result.messages)} messages.${result.skipped ? " Review " + count(result.skipped) + " unmapped conversations in the export." : ""}`,
          );
          await refresh();
        } catch (reason) {
          error(reason);
        } finally {
          file.value = "";
        }
      };
    async function auditPage(before = 0) {
      const response = await api(
        workspacePath() + `/insights/audit?before=${before}`,
      );
      const entries = asList(response.events);
      const root = $("#audit-results");
      if (!root) return;
      root.querySelector("[data-setting=audit-more]")?.remove();
      root.insertAdjacentHTML(
        "beforeend",
        table(
          ["When", "Actor", "Action", "Details"],
          entries.map((row) => [
            esc(
              time(row.created, {
                month: "short",
                day: "numeric",
                hour: "numeric",
                minute: "2-digit",
              }),
            ),
            esc(row.actor),
            esc(row.action),
            esc(row.detail),
          ]),
          "No events.",
        ),
      );
      if (entries.length === 60)
        root.insertAdjacentHTML(
          "beforeend",
          `<button class="older" data-setting="audit-more" data-id="${entries.at(-1).id}">Load older events</button>`,
        );
    }
    if (tab === "audit") await auditPage();
  }
  return {
    actions: {
      search,
      people: () => directory("people"),
      dms: () => directory("dms"),
      saved: () => resultPage("saved"),
      threads: () => resultPage("threads"),
      "new-channel": () => channelForm(false),
      "edit-channel": () => channelForm(true),
      "new-section": () => sectionForm(null),
      "section-menu": sectionMenu,
      "move-channel": move,
      "channel-members": manageChannel,
      "message-author": (target) => openDM([+target.dataset.user]),
      "convert-dm": convertDM,
      analytics: () => analytics(),
      "channel-analytics": () => analytics("channel"),
      preferences,
      settings: () => settings(),
      "new-workspace": () =>
        modalForm(
          "Create workspace",
          input(
            "name",
            "Workspace name",
            "",
            'data-focus maxlength="80" required',
          ),
          "Create workspace",
          async (data) => {
            const result = await wsAction("workspace", {
              name: data.get("name"),
            });
            await switchWorkspace(result.id);
          },
        ),
    },
  };
}
