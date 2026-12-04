export function createPanels(ui) {
  const {
    $, api, fragment, template, toast, popup, openDialog, bindForm, confirmAction,
    showPanel, selectChannel, switchWorkspace, refresh, loadDetails,
    workspacePath, path, getState, getChannel, viewVersion, setTheme, local, queued, queueKey,
  } = ui;
  const panel = $("#panel-page");
  const dialog = $("#dialog");
  const error = (reason) => {
    if (reason.name !== "AbortError") toast(reason.message);
  };
  const wsAction = (action, data, base = workspacePath()) => api(base + "/settings/" + action, data);
  const channelAction = (action, data, base = path()) => api(base + "/details/" + action, data);
  const url = (route, params) => route + "?" + new URLSearchParams({ fragment: "1", ...params });
  const insights = (name, params, base = workspacePath()) => url(base + "/insights/" + name, params);
  let pageRequest, dialogRequest;

  async function page(nav, route, options) {
    pageRequest?.abort();
    const current = new AbortController();
    pageRequest = current;
    const version = viewVersion();
    try {
      const content = await fragment(route, current.signal);
      if (current.signal.aborted || version !== viewVersion()) return false;
      showPanel(nav, content, options);
      panel.onclick = panel.onchange = panel.onsubmit = null;
      return true;
    } catch (reason) {
      if (current.signal.aborted || version !== viewVersion()) return false;
      throw reason;
    }
  }

  async function dialogView(name, args = {}, submit) {
    dialogRequest?.abort();
    const current = new AbortController();
    dialogRequest = current;
    const version = viewVersion();
    try {
      const content = await fragment(url(workspacePath() + "/dialogs/" + name, args), current.signal);
      if (current.signal.aborted || version !== viewVersion()) return;
      const root = openDialog(content);
      if (submit) bindForm(root, submit);
      return root;
    } catch (reason) {
      if (current.signal.aborted || version !== viewVersion()) return;
      throw reason;
    }
  }

  function memberBrowser(root, afterLoad) {
    const field = $("input", root);
    const results = $("[data-member-results]", root);
    const nav = $(".member-pagination", root);
    const prev = $("[data-member-prev]", root);
    const next = $("[data-member-next]", root);
    let cursors = [0], index = 0, nextCursor = 0, pending, timer;

    async function load(page = index) {
      pending?.abort();
      const request = new AbortController();
      pending = request;
      prev.disabled = next.disabled = true;
      try {
        const content = await fragment(url(root.dataset.browser, {
          q: field.value.trim(), after: cursors[page], target: root.dataset.target,
        }), request.signal);
        if (request.signal.aborted || !root.isConnected) return;
        index = page;
        nextCursor = +$("[data-member-page]", content).dataset.next;
        results.replaceChildren(content);
        nav.hidden = !index && !nextCursor;
        prev.disabled = !index;
        next.disabled = !nextCursor;
        $("[data-member-page-label]", root).textContent = `Page ${index + 1}`;
        afterLoad?.();
      } catch (reason) {
        if (!request.signal.aborted && root.isConnected) {
          results.textContent = reason.message;
          prev.disabled = !index;
        }
      }
    }

    field.oninput = () => {
      pending?.abort();
      clearTimeout(timer);
      cursors = [0];
      index = nextCursor = 0;
      results.replaceChildren();
      nav.hidden = true;
      timer = setTimeout(load, 170);
    };
    prev.onclick = () => index && load(index - 1);
    next.onclick = () => {
      if (!nextCursor) return;
      cursors[index + 1] = nextCursor;
      load(index + 1);
    };
    load();
    return { load, results };
  }

  async function openDM(users) {
    const base = workspacePath();
    const version = viewVersion();
    const fromComposer = getState().view === "dms";
    const result = await wsAction("dm", { users }, base);
    if (base !== workspacePath() || version !== viewVersion()) return;
    if (dialog.open) dialog.close();
    await refresh();
    if (base === workspacePath() && version === viewVersion())
      await selectChannel(result.id, { push: !fromComposer });
  }

  async function composeDM(options) {
    if (!await page("dms", url(workspacePath() + "/panels/dm"), options)) return;
    const form = $("#new-dm", panel);
    const picked = new Map();
    const selection = $(".member-selection", form);
    const submit = $("[data-open-dm]", form);
    const sync = () => {
      for (const button of form.querySelectorAll("[data-pick]")) {
        const selected = picked.has(+button.dataset.pick);
        button.setAttribute("aria-pressed", String(selected));
        $(".icon:last-child", button).classList.toggle("i-plus", !selected);
        $(".icon:last-child", button).classList.toggle("i-check", selected);
      }
      submit.disabled = !picked.size;
    };
    memberBrowser($("[data-browser]", form), sync);
    form.onclick = (event) => {
      const chip = event.target.closest("[data-drop-recipient]");
      const entry = event.target.closest("[data-pick]");
      if (!chip && !entry) return;
      const id = +(chip?.dataset.dropRecipient || entry.dataset.pick);
      if (picked.has(id)) {
        picked.get(id).remove();
        picked.delete(id);
        if (chip) ($("[data-drop-recipient]", selection) || $("input", form)).focus();
      } else {
        if (picked.size >= 8) return toast("A group message can have up to nine people.");
        const node = template("recipient");
        const button = $("button", node);
        button.dataset.dropRecipient = id;
        const name = entry.dataset.name;
        $("span", button).textContent = name;
        button.setAttribute("aria-label", `Remove ${name}`);
        selection.append(node);
        picked.set(id, button);
      }
      sync();
    };
    form.onsubmit = async (event) => {
      event.preventDefault();
      if (!picked.size || submit.disabled) return;
      submit.disabled = true;
      try { await openDM([...picked.keys()]); }
      catch (reason) { error(reason); sync(); }
    };
    $("input", form).focus();
  }

  async function people() {
    const root = await dialogView("people");
    if (!root) return;
    const browser = memberBrowser($("[data-browser]", root));
    browser.results.onclick = async (event) => {
      const entry = event.target.closest("[data-person]");
      if (!entry) return;
      entry.disabled = true;
      try { await openDM([+entry.dataset.person]); }
      catch (reason) { error(reason); entry.disabled = false; }
    };
  }

  function followResults(root, type, fetchMore) {
    root.onclick = async (event) => {
      const hit = event.target.closest("[data-result]");
      if (hit) {
        if (dialog.open) dialog.close();
        await selectChannel(+hit.dataset.chat, {
          jump: +hit.dataset.result,
          thread: +hit.dataset.thread || (type === "threads" ? +hit.dataset.result : 0),
        }).catch(error);
      } else {
        const more = event.target.closest("[data-more]");
        if (!more) return;
        more.disabled = true;
        try { await fetchMore(more); }
        catch (reason) { error(reason); }
        finally { more.disabled = false; }
      }
    };
  }

  async function search() {
    if (!getState().workspace) return;
    const root = await dialogView("search");
    if (!root) return;
    const field = $("input", root), results = $("#search-result", root), base = workspacePath();
    let pending, timer;
    async function load(more) {
      pending?.abort();
      const current = new AbortController();
      pending = current;
      const q = field.value.trim();
      const content = await fragment(insights("search", { q, before: more?.dataset.more || 0 }, base), current.signal);
      if (current.signal.aborted || !dialog.open || !results.isConnected || field.value.trim() !== q) return;
      if (more) more.replaceWith(content);
      else results.replaceChildren(content);
    }
    field.oninput = () => {
      pending?.abort();
      clearTimeout(timer);
      timer = setTimeout(() => load().catch(error), 170);
    };
    followResults(results, "search", load);
    await load().catch(error);
  }

  async function resultPage(type) {
    const base = workspacePath();
    if (!await page(type, insights(type, {}, base))) return;
    followResults($("#result-feed"), type, async (more) => {
      more.replaceWith(await fragment(insights(type, { before: more.dataset.more }, base)));
    });
  }

  async function analytics(view = "workspace", days = 30) {
    const base = view === "channel" ? path() : workspacePath();
    if (!await page("analytics", insights(view, { days, channel: getChannel()?.id || 0 }, base))) return;
    const storage = $("[data-browser]", panel);
    if (storage) memberBrowser(storage);
    panel.onchange = (event) => {
      if (event.target.matches("[data-days]")) analytics(view, +event.target.value).catch(error);
    };
    panel.onclick = (event) => {
      const tab = event.target.closest("[data-setting^=insights-]");
      if (tab) analytics(tab.dataset.setting.slice("insights-".length), days).catch(error);
    };
  }

  async function manageMembers(view, params, update) {
    const root = await dialogView(view, params);
    if (!root) return;
    const browsers = [...root.querySelectorAll("[data-browser]")].map((el) => memberBrowser(el));
    async function change(button, action, user, manager) {
      button.disabled = true;
      try { await update(action, user, manager); }
      catch (reason) { error(reason); }
      finally {
        button.disabled = false;
        await Promise.all(browsers.map((browser) => browser.load()));
      }
    }
    for (const { results } of browsers) {
      results.onclick = (event) => {
        const button = event.target.closest("[data-add-member],[data-remove]");
        if (button) change(button, button.dataset.remove ? "remove" : "add", +(button.dataset.remove || button.dataset.addMember));
      };
      results.onchange = (event) => {
        const button = event.target;
        if (button.dataset.promote)
          change(button, "manager", +button.dataset.promote, button.value === "manager");
      };
    }
  }

  function channelForm(edit) {
    const id = edit ? getChannel().id : 0;
    const base = path();
    return dialogView(edit ? "edit-channel" : "new-channel", { channel: id }, async (data) => {
      const payload = { name: data.get("name"), topic: data.get("topic"), private: data.has("private") };
      if (edit) {
        await channelAction("update", payload, base);
        await refresh();
        await loadDetails();
        toast("Channel updated.");
      } else {
        const result = await wsAction("channel", payload);
        await refresh();
        await selectChannel(result.id);
      }
    });
  }

  const sectionForm = (id) => dialogView("section-form", { target: id }, async (data) => {
    await wsAction("section", { id, name: data.get("name") });
    await refresh();
  });

  async function sectionMenu(target) {
    const id = Number(target.dataset.section?.slice("custom-".length));
    const root = await dialogView("section-menu", { target: id });
    if (!root) return;
    $(".form-stack", root).onclick = async (event) => {
      const action = event.target.closest("[data-setting]")?.dataset.setting;
      try {
        if (action === "rename") await sectionForm(id);
        else if (action === "up" || action === "down") {
          await wsAction("section-order", { id, direction: action === "up" ? -1 : 1 });
          await refresh();
          dialog.close();
        } else if (action === "delete")
          confirmAction("Delete section", "The channels will move back to their default lists.", "Delete section", async () => {
            await wsAction("section-delete", { id });
            await refresh();
          });
      } catch (reason) { error(reason); }
    };
  }

  async function preferences() {
    const root = !navigator.onLine ? popup("Preferences", template("offline-preferences")) :
      await dialogView("preferences", {}, async (fields) => {
      await wsAction("profile", { name: fields.get("name") });
      setTheme(fields.get("theme"));
      await refresh();
      toast("Preferences saved.");
    });
    if (!root) return;
    const theme = $("select[name=theme]", root);
    if (theme) theme.value = local.get("chat-theme", "light");
    const outbox = $("[data-outbox]", root);
    function list() {
      const pending = queued();
      outbox.replaceChildren();
      if (!pending.length) return;
      const layout = template("outbox");
      for (const job of pending) {
        const row = template("outbox-row");
        $("[data-job-text]", row).textContent = job.message.body.slice(0, 100) + (job.failed ? " · Needs attention" : "");
        $("[data-copy-job]", row).onclick = () => navigator.clipboard.writeText(job.message.body)
          .then(() => toast("Message copied."), error);
        $("[data-drop-job]", row).onclick = () => {
          local.set(queueKey(), JSON.stringify(queued().filter((item) => item.message.nonce !== job.message.nonce)));
          list();
        };
        $(".data-box", layout).append(row);
      }
      outbox.append(layout);
    }
    list();
  }

  async function settings(tab = "general") {
    const base = workspacePath();
    const write = (action, data) => wsAction(action, data, base);
    if (!await page("settings", insights("settings", { tab }, base))) return;
    const browsers = [...panel.querySelectorAll("[data-browser]")].map((el) => memberBrowser(el));
    const permissions = browsers[0];
    const secret = (title, message, label, value) => {
      const content = template("secret");
      $("p", content).textContent = message;
      $("span", content).textContent = label;
      $("input", content).value = value;
      $("[data-copy-secret]", content).onclick = () => navigator.clipboard.writeText(value)
        .then(() => toast("Copied."), error);
      popup(title, content);
    };
    const groupForm = (id = 0) => dialogView("group-form", { target: id }, async (fields) => {
      await write("group", { id, name: fields.get("name") });
      await settings("groups");
    });
    const actions = {
      invite: () => dialogView("invite", {}, async (fields) => {
        const result = await write("invite", {
          email: fields.get("email"), role: fields.get("role"), channel: +fields.get("channel"),
        });
        await settings("people");
        secret("Invitation ready", "Send this link to the teammate you invited. It expires in seven days.",
          "Invitation link", new URL(result.url, location.href).href);
        return false;
      }),
      "group-new": () => groupForm(),
      "group-rename": (id) => groupForm(id),
      "group-members": (id) => manageMembers("group-members", { target: id }, async (action, user) => {
        await write("group-member", { id, user, remove: action === "remove" });
        await settings("groups");
      }),
      "group-delete": (id) => confirmAction("Delete user group", "This removes the group and its member list.", "Delete group", async () => {
        await write("group-delete", { id });
        await refresh();
        await settings("groups");
      }),
      integration: () => dialogView("integration", {}, async (fields) => {
        const kind = fields.get("kind");
        const result = await write("integration", { kind, name: fields.get("name"),
          channel: +fields.get("channel"), endpoint: fields.get("endpoint") });
        await settings("apps");
        secret("Integration created", (kind === "inbound"
          ? `Send a JSON body with a text field to ${location.origin}/hooks/messages using this token as a Bearer credential.`
          : "Use this signing secret to verify the X-Chat-Signature header on outbound requests.") + " Copy the secret now.",
          "Secret", result.token);
        return false;
      }),
      "integration-toggle": async (id, target) => {
        await write("integration-toggle", { id, enabled: target.dataset.enabled === "0" });
        await settings("apps");
      },
      import: () => $("#slack-import", panel).click(),
    };
    panel.onclick = async (event) => {
      const target = event.target.closest("[data-setting],[data-remove-member],[data-more]");
      if (!target) return;
      const action = target.dataset.setting;
      try {
        if (action?.startsWith("tab-")) await settings(action.slice(4));
        else if (action && actions[action]) await actions[action](+target.dataset.id, target);
        else if (target.dataset.removeMember)
          confirmAction("Remove workspace member", "This member will lose access to the workspace.", "Remove member", async () => {
            await write("remove", { user: +target.dataset.removeMember });
            await refresh();
            await permissions.load();
          });
        else if (target.dataset.more) {
          target.disabled = true;
          try { target.replaceWith(await fragment(insights("audit", { before: target.dataset.more }, base))); }
          finally { target.disabled = false; }
        }
      } catch (reason) { error(reason); }
    };
    panel.onchange = async (event) => {
      const target = event.target;
      if (target.dataset.memberRole) {
        target.disabled = true;
        try {
          await write("role", { user: +target.dataset.memberRole, role: target.value });
          await refresh();
        } catch (reason) { error(reason); }
        await permissions.load();
      } else if (target.id === "slack-import") {
        const file = target.files[0];
        if (!file) return;
        try {
          if (file.size > 32 * 1024 * 1024) return toast("Choose a Slack ZIP up to 32 MiB.");
          toast("Importing Slack messages…");
          const result = await api(base + "/import", file);
          toast(`Imported ${result.messages} messages.${result.skipped ? ` Review ${result.skipped} unmapped conversations in the export.` : ""}`);
          await refresh();
        } catch (reason) { error(reason); }
        finally { target.value = ""; }
      }
    };
    panel.onsubmit = async (event) => {
      event.preventDefault();
      const form = event.target;
      const fields = new FormData(form);
      if (form.id === "workspace-appearance") {
        try {
          await write("appearance", Object.fromEntries(fields));
          await refresh();
          toast("Workspace appearance saved.");
        } catch (reason) { error(reason); }
      } else if (form.id === "retention") {
        const days = +fields.get("days");
        confirmAction("Update retention", days ? `Messages older than ${days} days will be removed.`
          : "New messages will remain in history indefinitely.", "Apply retention", async () => {
          await write("retention", { days });
          toast("Retention updated.");
          await settings("data");
        });
      }
    };
    const audit = $("#audit-results", panel);
    if (audit) audit.replaceChildren(await fragment(insights("audit", {}, base)));
  }

  return {
    composeDM,
    actions: {
      search, people, dms: () => composeDM(),
      saved: () => resultPage("saved"),
      threads: () => resultPage("threads"),
      "new-channel": () => channelForm(false),
      "edit-channel": () => channelForm(true),
      "new-section": () => sectionForm(0),
      "section-menu": sectionMenu,
      "move-channel": () => {
        const channel = getChannel().id;
        return dialogView("move-channel", { channel }, async (data) => {
          await wsAction("place", { channel, id: +data.get("id") });
          await refresh();
        });
      },
      "channel-members": () => {
        const channel = getChannel().id, base = path();
        return manageMembers("channel-members", { channel }, async (action, user, manager) => {
          await channelAction(action, { user, manager }, base);
          await refresh();
          await loadDetails();
        });
      },
      "message-author": (target) => openDM([+target.dataset.user]),
      "convert-dm": () => {
        const channel = getChannel().id, base = path();
        return dialogView("convert-dm", { channel }, async (data) => {
          await channelAction("convert", { name: data.get("name") }, base);
          await refresh();
          await selectChannel(channel, { force: true });
        });
      },
      analytics: () => analytics(),
      "channel-analytics": () => analytics("channel"),
      preferences,
      settings: () => settings(),
      "new-workspace": () => dialogView("new-workspace", {}, async (data) => {
        const result = await wsAction("workspace", { name: data.get("name") });
        await switchWorkspace(result.id);
      }),
    },
  };
}
