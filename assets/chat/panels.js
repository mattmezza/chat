import htmx from "/assets/htmx.js";
import { bindMentions, configurePush, localDateTime, mentionPayload, preparePush, restoreMentionPayload } from "/assets/chat/account.js?v=4";

export function createPanels(ui) {
  const {
    $, api, fragment, template, toast, popup, openDialog, bindForm, confirmAction,
    showPanel, selectChannel, switchWorkspace, refresh, loadDetails, loadingPlaceholder, pageProgress, buttonPending,
    workspacePath, path, getState, setAccount, getChannel, viewVersion, queued, discardJob, setViewUrl, jumpToActivity, modalForm, fillProfileTime, csrf,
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
  let pageRequest, dialogRequest, preferenceRequest, activityRequest, activityVersion;
  dialog.addEventListener("close", () => {
    if (!dialog.open && dialogRequest?.fromDialog) dialogRequest.abort();
  });

  async function page(nav, route, options) {
    preferenceRequest?.request.abort();
    pageRequest?.abort();
    const current = new AbortController();
    pageRequest = current;
    const version = viewVersion();
    const done = pageProgress("Loading view…");
    try {
      const content = await fragment(route, current.signal);
      if (current.signal.aborted || version !== viewVersion()) return false;
      if (nav === "profile") options = { ...options, params: { profile: $("[data-profile-key]",content).dataset.profileKey } };
      showPanel(nav, content, options);
      panel.onclick = panel.onchange = panel.onsubmit = null;
      return true;
    } catch (reason) {
      if (current.signal.aborted || version !== viewVersion()) return false;
      throw reason;
    } finally {
      done();
    }
  }

  async function dialogView(name, args = {}, submit) {
    dialogRequest?.abort();
    const current = new AbortController();
    current.fromDialog = dialog.open;
    dialogRequest = current;
    const version = viewVersion();
    const pending = dialog.open ? document.activeElement?.closest("button") : null;
    const done = dialog.open ? null : pageProgress("Loading…");
    if (pending && !pending.disabled) buttonPending(pending, true);
    try {
      const content = await fragment(url(workspacePath() + "/dialogs/" + name, args), current.signal);
      if (current.signal.aborted || version !== viewVersion()) return;
      const root = openDialog(content);
      if (submit) bindForm(root, submit);
      return root;
    } catch (reason) {
      if (current.signal.aborted || version !== viewVersion()) return;
      throw reason;
    } finally {
      done?.();
      if (pending?.getAttribute("aria-busy") === "true") buttonPending(pending, false);
    }
  }

  function memberBrowser(root, afterLoad, location) {
    const field = $("input", root);
    const filter = $("[data-directory-filter]", root);
    const results = $("[data-member-results]", root);
    const nav = $(".member-pagination", root);
    const prev = $("[data-member-prev]", root);
    const next = $("[data-member-next]", root);
    const firstCursor = location?.after || 0;
    let cursors = firstCursor ? [0, firstCursor] : [0];
    let index = firstCursor ? 1 : 0, nextCursor = 0, pending, timer;
    if (location) {
      field.value = location.q || "";
      if (filter && [...filter.options].some((option) => option.value === location.filter))
        filter.value = location.filter;
    }

    async function load(page = index, push = false, backIfEmpty = false) {
      clearTimeout(timer);
      pending?.abort();
      const request = new AbortController();
      pending = request;
      prev.disabled = next.disabled = true;
      results.setAttribute("aria-busy", "true");
      const clean = (!results.firstChild || $("[data-pending-placeholder]", results))
        ? loadingPlaceholder(results, "Loading results…") : undefined;
      try {
        const params = { q: field.value.trim(), after: cursors[page] };
        if (root.dataset.target) params.target = root.dataset.target;
        if (filter) params.filter = filter.value;
        const content = await fragment(url(root.dataset.browser, params), request.signal);
        if (request.signal.aborted || !root.isConnected) return;
        if (backIfEmpty && page && !content.querySelector("[data-group-action]"))
          return load(page - 1, false, true);
        if (location) setViewUrl(push, { ...params, filter: filter?.value === "all" ? "" : filter?.value });
        index = page;
        nextCursor = +$("[data-member-page]", content).dataset.next;
        results.replaceChildren(content);
        nav.hidden = !index && !nextCursor;
        prev.disabled = !index;
        prev.textContent = firstCursor && index === 1 ? "First page" : "Previous";
        next.disabled = !nextCursor;
        $("[data-member-page-label]", root).textContent = location ? "" : `Page ${index + 1}`;
        if (push) results.scrollTop = 0;
        afterLoad?.();
      } catch (reason) {
        if (!request.signal.aborted && root.isConnected) {
          results.textContent = reason.message;
          prev.disabled = !index;
        }
      } finally {
        clean?.();
        if (pending === request) results.removeAttribute("aria-busy");
      }
    }

    const reset = () => {
      pending?.abort();
      clearTimeout(timer);
      cursors = [0];
      index = nextCursor = 0;
      results.replaceChildren();
      nav.hidden = true;
      timer = setTimeout(load, 170);
    };
    field.oninput = reset;
    if (filter) filter.onchange = reset;
    prev.onclick = () => index && load(index - 1, true);
    next.onclick = () => {
      if (!nextCursor) return;
      cursors[index + 1] = nextCursor;
      load(index + 1, true);
    };
    load();
    return { load, results };
  }

  async function manageGroup(view, id, base) {
    const root = await dialogView(view, { target: id });
    if (!root) return;
    const section = $("[data-group-settings]", root);
    const modes = [...section.querySelectorAll("[data-group-mode]")];
    const lists = [...section.querySelectorAll("[data-group-list]")];
    const status = $("[data-group-feedback]", section), feedback = $("[data-group-error]", section);
    const browsers = new Map();
    const channels = view === "group-channels";
    let current, saving = false;

    function show(mode) {
      current = mode;
      for (const button of modes) button.setAttribute("aria-pressed", String(button.dataset.groupMode === mode));
      for (const list of lists) list.hidden = list.dataset.groupList !== mode;
      const browser = browsers.get(mode);
      if (browser) browser.load();
      else browsers.set(mode, memberBrowser($(`[data-group-list="${mode}"] [data-browser]`, section)));
    }
    show("current");

    section.onclick = async (event) => {
      const mode = event.target.closest("[data-group-mode]");
      if (mode) {
        if (current !== mode.dataset.groupMode) show(mode.dataset.groupMode);
        return;
      }
      const button = event.target.closest("[data-group-action]");
      if (!button || saving) return;
      const source = current, remove = source === "current";
      const name = button.dataset.groupName, target = +button.dataset.groupAction;
      const key = channels ? "channel" : "user";
      const position = [...browsers.get(source).results.querySelectorAll("[data-group-action]")].indexOf(button);
      status.textContent = feedback.textContent = "";
      saving = button.disabled = true;
      try {
        const result = await wsAction(channels ? "group-channel" : "group-member", { id, [key]: target, remove }, base);
        const count = $(`[data-group-size="${id}"]`, panel);
        if (!channels && count && base === workspacePath())
          count.textContent = `${result.members} ${result.members === 1 ? "member" : "members"}`;
        if (!section.isConnected || !dialog.open) return;
        status.textContent = `${remove ? "Removed" : "Added"} ${name}.`;
        const active = browsers.get(current);
        await active.load(undefined, false, true);
        if (source === current && document.activeElement === document.body && section.isConnected && dialog.open) {
          const remaining = active.results.querySelectorAll("[data-group-action]");
          (remaining[Math.min(position, remaining.length - 1)] || $("input", lists.find((list) => !list.hidden))).focus();
        }
      } catch (reason) {
        feedback.textContent = reason.message;
      } finally {
        saving = button.disabled = false;
      }
    };
  }

  async function openDM(users) {
    const base = workspacePath();
    const version = viewVersion();
    const fromComposer = getState().view === "dms";
    const result = await wsAction("dm", { users }, base);
    if (base !== workspacePath() || version !== viewVersion()) return;
    if (dialog.open) dialog.close();
    await selectChannel(result.id, { push: !fromComposer, force: true });
    await refresh();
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
      $("[data-pick-count]", form).textContent = picked.size ? `${picked.size} selected` : "No recipients selected";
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

  async function directory(type, filters = {}, options) {
    if (!await page(type, url(workspacePath() + "/panels/" + type), { ...options, params: filters })) return;
    memberBrowser($("[data-browser]", panel), undefined, filters);
  }

  async function profile(user, options) {
    if (dialog.open) dialog.close();
    if (!await page("profile", url(workspacePath() + "/profiles/" + encodeURIComponent(user), { screen: "1" }), options)) return;
    fillProfileTime(panel);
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

  async function search(initial = "", options) {
    if (!getState().workspace) return;
    const base = workspacePath();
    if (!await page("search", url(base + "/panels/search"), { ...options, params: { q: initial } })) return;
    const field = $("input[type=search]", panel), results = $("#search-result", panel);
    field.value = initial;
    field.focus();
    let pending, timer;
    async function load(more) {
      pending?.abort();
      const current = new AbortController();
      pending = current;
      const q = field.value.trim();
      if (!more) setViewUrl(false, { q });
      results.setAttribute("aria-busy", "true");
      const clean = (!results.firstChild || $("[data-pending-placeholder]", results))
        ? loadingPlaceholder(results, "Searching…") : undefined;
      try {
        const content = await fragment(insights("search", { q, before: more?.dataset.more || 0 }, base), current.signal);
        if (current.signal.aborted || !results.isConnected || field.value.trim() !== q) return;
        if (more) more.replaceWith(content);
        else results.replaceChildren(content);
      } finally {
        clean?.();
        if (pending === current) results.removeAttribute("aria-busy");
      }
    }
    field.oninput = () => {
      pending?.abort();
      clearTimeout(timer);
      timer = setTimeout(() => load().catch(error), 170);
    };
    panel.onsubmit = (event) => {
      event.preventDefault();
      clearTimeout(timer);
      load().catch(error);
    };
    panel.onclick = (event) => {
      const chip = event.target.closest("[data-search-filter]");
      if (!chip) return;
      field.value = (field.value.trim() ? field.value.trim() + " " : "") + chip.dataset.searchFilter;
      field.focus();
      field.dispatchEvent(new Event("input"));
    };
    followResults(results, "search", load);
    await load().catch(error);
  }

  async function syncActivity(version = activityVersion) {
    activityVersion = version;
    const feed = $("[data-activity-feed]", panel);
    if (!version || !feed || feed.dataset.activityFeed === version ||
        (activityRequest?.feed === feed && activityRequest.version === version)) return;
    activityRequest?.abort();
    const request = new AbortController();
    activityRequest = Object.assign(request, { feed, version });
    try {
      const base = getState().workspace ? workspacePath() : "";
      const content = await fragment(url(base + "/activity", { unread: feed.dataset.unreadOnly }), request.signal);
      const replacement = $("[data-activity-feed]", content);
      if (!replacement || request.signal.aborted || !feed.isConnected) return;
      const scroll = panel.scrollTop;
      const active = feed.contains(document.activeElement) ? document.activeElement : null;
      const row = active?.dataset.activityId || (scroll ? [...feed.querySelectorAll("[data-activity-id]")]
        .find((link) => link.getBoundingClientRect().bottom > panel.getBoundingClientRect().top)?.dataset.activityId : null);
      const anchor = row && $(`[data-activity-id="${row}"]`, feed);
      const next = row && $(`[data-activity-id="${row}"]`, replacement);
      const before = anchor?.getBoundingClientRect().top;
      feed.replaceWith(replacement);
      if (next && scroll) panel.scrollTop += next.getBoundingClientRect().top - before;
      else panel.scrollTop = scroll;
      if (active) (next || $("[data-activity-filter][aria-pressed=true]", panel))?.focus({ preventScroll: true });
    } catch {
      // Leave the existing feed visible if the connection drops during a refresh.
    } finally {
      if (activityRequest === request) activityRequest = undefined;
    }
  }

  async function activity(unread = false, options) {
    const base = getState().workspace ? workspacePath() : "";
    if (!await page("activity", url(base + "/activity", { unread: +unread }), { ...options, params: { unread: +unread } })) return;
    const version = viewVersion();
    void syncActivity();
    const snooze = async (until) => {
      setAccount(await api(base + "/account/snooze", { until }));
      await refresh();
      if (viewVersion() === version) await activity(unread, { history: false });
      toast(until ? "Notifications snoozed." : "Notifications resumed.");
    };
    panel.onclick = async (event) => {
      const btn = event.target.closest("[data-activity-filter],[data-activity-read],[data-activity-more],[data-activity-id],[data-activity-snooze]");
      if (!btn || event.metaKey || event.ctrlKey || event.shiftKey) return;
      event.preventDefault();
      try {
        if (btn.dataset.activityId) {
          const row = btn.closest(".activity-row.unread");
          row?.classList.remove("unread");
          api("/activity", { id: +btn.dataset.activityId }).catch((reason) => {
            row?.classList.add("unread");
            error(reason);
          });
          await jumpToActivity(btn.dataset);
        } else if ("activityFilter" in btn.dataset) {
          await activity(btn.dataset.activityFilter === "1");
        } else if (btn.hasAttribute("data-activity-snooze")) {
          if (btn.hasAttribute("data-snoozed")) await snooze(0);
          else {
            const fields = template("snooze-fields");
            const duration = $("select",fields), custom = $("[type=datetime-local]",fields);
            duration.onchange = () => {
              custom.disabled = duration.value !== "custom";
              custom.closest("label").hidden = custom.disabled;
              custom.required = !custom.disabled;
            };
            return modalForm("Snooze notifications", fields, "Snooze", async (data) => {
              const until = data.get("duration") === "custom" ? new Date(data.get("until")).getTime() / 1000 :
                Date.now() / 1000 + Number(data.get("duration"));
              await snooze(Math.round(until));
            });
          }
        } else if (btn.dataset.activityMore) {
          btn.replaceWith(await fragment(url("/activity", { unread: +unread, before: btn.dataset.activityMore })));
        } else {
          const rows = [...panel.querySelectorAll(".activity-row.unread")];
          for (const row of rows) row.classList.remove("unread");
          buttonPending(btn, true);
          try {
            await api("/activity", { id: 0 });
          } catch (reason) {
            for (const row of rows) row.classList.add("unread");
            throw reason;
          } finally {
            buttonPending(btn, false);
          }
          await refresh();
          if (viewVersion() === version && unread) await activity(unread, { history: false });
        }
      } catch (reason) { error(reason); }
    };
  }

  const scheduled = (options) => page("scheduled", url(workspacePath() + "/scheduled"), options);

  async function archived(options) {
    const route = workspacePath() + "/panels/archived";
    if (!await page("archived", url(route), options)) return;
    panel.onclick = async (event) => {
      const btn = event.target.closest("[data-archived-open],[data-archive-after]");
      if (!btn) return;
      try {
        if (btn.dataset.archivedOpen) {
          const id = +btn.dataset.archivedOpen;
          if (btn.hasAttribute("data-reopen-dm")) await api(path(id) + "/details/restore", {});
          await selectChannel(id, { force: true });
          await refresh();
        }
        else btn.replaceWith(await fragment(url(route, { after: btn.dataset.archiveAfter })));
      } catch (reason) { error(reason); }
    };
  }

  async function resultPage(type, options) {
    const base = workspacePath();
    if (!await page(type, insights(type, {}, base), options)) return;
    followResults($("#result-feed"), type, async (more) => {
      more.replaceWith(await fragment(insights(type, { before: more.dataset.more }, base)));
    });
  }

  async function analytics(view = "workspace", days = 30, options) {
    if (view === "channel" && !getChannel()) return;
    const base = view === "channel" ? path() : workspacePath();
    if (!await page("analytics", insights(view, { days, channel: getChannel()?.id || 0 }, base),
      { ...options, params: { scope: view, days } })) return;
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
    const browsers = [];
    for (const memberRoot of root.querySelectorAll("[data-browser]")) {
      const details = memberRoot.closest(".membership-add");
      if (details) {
        const load = () => {
          if (!details.open) return;
          browsers.push(memberBrowser(memberRoot));
          details.dataset.loaded = "";
          details.removeEventListener("toggle", load);
        };
        details.addEventListener("toggle", load);
      } else browsers.push(memberBrowser(memberRoot));
    }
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

  const sectionForm = (id, section = "") => dialogView("section-form", { target: id, section }, async (data) => {
    await wsAction("section", { id, section, name: data.get("name") || "", sort: data.get("sort"), unread_first: data.has("unread_first") });
    await refresh();
  });

  async function sectionMenu(target) {
    const key = target.dataset.section;
    const id = key.startsWith("custom-") ? Number(key.slice("custom-".length)) : 0;
    const root = await sectionForm(id, id ? "" : key);
    if (!root) return;
    $("form", root).onclick = async (event) => {
      const action = event.target.closest("[data-setting]")?.dataset.setting;
      try {
        if (action === "up" || action === "down") {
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

  async function preferences(tab = "profile", options) {
    pageRequest?.abort();
    const workspace = getState().data?.workspaces.find((item) => item.id === getState().workspace);
    const base = workspace ? `/app/${workspace.url_key}` : "";
    await htmx.ajax("GET", base + "/preferences/" + tab, {
      source: panel, target: panel, swap: "innerHTML", preference: { history: options?.history },
    });
  }

  window.addEventListener("popstate", () => preferenceRequest?.request.abort());
  document.addEventListener("htmx:before:request", ({ detail: { ctx } }) => {
    const source = ctx.sourceElement;
    if (!ctx.preference && !source.closest("[data-preferences]")) return;
    ctx.preference ??= {};
    const request = ctx.request;
    const write = request.method === "POST";
    if (write) {
      let body;
      if (source.hasAttribute("data-avatar-upload")) {
        body = source.files[0];
        if (!body) {
          request.abort();
          return;
        }
      } else {
        const form = request.form;
        const data = Object.fromEntries(request.body);
        if (source.hasAttribute("data-clear-status")) {
          body = JSON.stringify({ emoji: "", status: "", until: 0 });
        } else {
          if (form) {
            if (form.elements.bio) data.bio = mentionPayload(form.elements.bio);
            for (const input of form.querySelectorAll("input[type=checkbox]")) data[input.name] = input.checked;
            if (form.dataset.account === "status")
              data.until = data.expiry === "custom" ? Math.round(new Date(data.expires).getTime() / 1000) :
                (+data.expiry ? Math.round(Date.now() / 1000) + +data.expiry : 0);
            if (form.dataset.account === "notifications")
              data.paused_until = data.pause ? Math.round(new Date(data.pause).getTime() / 1000) : 0;
          }
          body = JSON.stringify(data);
        }
      }
      request.body = body;
      request.headers["Content-Type"] = typeof body === "string" ? "application/json" : body.type || "application/octet-stream";
      request.headers["X-CSRF-Token"] = csrf;
    }
    preferenceRequest?.request.abort();
    preferenceRequest = ctx;
    Object.assign(ctx.preference, {
      version: viewVersion(), write, workspace: getState().workspace, focused: request.submitter || source,
      done: pageProgress(write ? "Saving preferences…" : "Loading preferences…"),
    });
    panel.setAttribute("aria-busy", "true");
  });
  document.addEventListener("htmx:before:swap", (event) => {
    const { ctx } = event.detail;
    if (ctx.preference && (ctx !== preferenceRequest || ctx.request.signal.aborted ||
        ctx.preference.version !== viewVersion() || ctx.response.status >= 400)) event.preventDefault();
  });
  document.addEventListener("htmx:after:swap", ({ detail: { ctx } }) => {
    if (ctx !== preferenceRequest) return;
    const root = $("[data-preferences]", panel);
    if (!root) return;
    const tab = root.dataset.preferences;
    if (!ctx.preference.write) {
      panel.onsubmit = null;
      showPanel("preferences", null, { history: ctx.preference.history, params: { tab } });
    }
    if (ctx.target === panel) bindPreferences(root, tab);
    if (ctx.preference.write) {
      const field = ctx.preference.focused;
      const next = field.type === "submit" && ctx.request.form?.dataset.account
        ? $(`[data-account="${ctx.request.form.dataset.account}"] button[type=submit]`, root) : null;
      if (next) next.dataset.preferenceRestoreFocus = "";
      toast("Preferences saved.");
      if (getState().workspace === ctx.preference.workspace) refresh().catch(error);
    }
  });
  document.addEventListener("htmx:finally:request", ({ detail: { ctx } }) => {
    if (ctx !== preferenceRequest) return;
    preferenceRequest = undefined;
    panel.removeAttribute("aria-busy");
    ctx.preference.done();
    const focused = $("[data-preference-restore-focus]", panel);
    if (focused) {
      focused.removeAttribute("data-preference-restore-focus");
      focused.focus({ preventScroll: true });
    }
    if (ctx.request.signal.aborted) return;
    if (ctx.response?.status === 401) {
      location.href = "/login?" + new URLSearchParams({ next: location.pathname + location.search });
    } else if (!ctx.response || ctx.response.status >= 400) {
      let message;
      try { message = JSON.parse(ctx.text).error; } catch {}
      toast(message || (ctx.preference.write ? "Preferences could not be saved." : "Preferences could not be loaded."));
    }
  });

  function bindPreferences(root, tab) {
    const nav = $(".preference-tabs", root), selected = $("[aria-current]", nav);
    const tabsBox = nav.getBoundingClientRect(), selectedBox = selected.getBoundingClientRect();
    if (selectedBox.right > tabsBox.right) nav.scrollLeft += selectedBox.right - tabsBox.right + 8;
    let pushDevice;
    const bio = $("textarea[name=bio]", root);
    if (bio) {
      const region = bio.closest(".profile-bio");
      const count = $("[data-bio-count]", region);
      if (bio.dataset.bioTokens) restoreMentionPayload(bio, bio.dataset.bioTokens);
      bio.addEventListener("input", () => { count.textContent = `${bio.value.length} / ${bio.maxLength}`; });
      bindMentions(bio, region, fragment, workspacePath);
    }
    if (tab === "notifications") {
      const notice = $("[data-push-status]", panel);
      const enable = $('[data-push="on"]', panel), disable = $('[data-push="off"]', panel);
      preparePush(api).then((device) => {
        if (!root.isConnected) return;
        pushDevice = device;
        enable.disabled = !device.bytes;
        disable.disabled = !device.subscription;
        notice.textContent = device.bytes
          ? (device.subscription ? "Push is enabled on this device." : "Push is available on this device.")
          : "Web Push needs to be configured by your administrator.";
      }).catch((reason) => {
        if (root.isConnected) notice.textContent = reason.message;
      });
    }
    for (const field of root.querySelectorAll("[data-date-value]"))
      if (+field.dataset.dateValue) field.value = localDateTime(+field.dataset.dateValue);
    root.onclick = async (event) => {
      const btn = event.target.closest("[data-push],[data-status-emoji]");
      if (!btn) return;
      try {
        if (btn.dataset.statusEmoji) btn.form.elements.emoji.value = btn.dataset.statusEmoji;
        else if (btn.dataset.push) {
          if (!pushDevice) return;
          await configurePush(api, btn.dataset.push === "on", pushDevice);
          const disable = $('[data-push="off"]', panel), notice = $("[data-push-status]", panel);
          if (disable) disable.disabled = !pushDevice.subscription;
          if (notice) notice.textContent = pushDevice.subscription
            ? "Push is enabled on this device." : "Push is disabled on this device.";
          toast(btn.dataset.push === "on" ? "Push enabled on this device." : "Push disabled on this device.");
        }
      } catch (reason) { error(reason); }
    };
    root.onchange = (event) => {
      const field = event.target;
      if (field.name === "expiry") {
        const { expires, snooze } = field.form.elements;
        expires.disabled = field.value !== "custom";
        expires.required = !expires.disabled;
        expires.closest("label").hidden = expires.disabled;
        snooze.disabled = field.value === "0";
        if (snooze.disabled) snooze.checked = false;
      }
    };
    const outbox = $("[data-outbox]", panel);
    const workspaceJobs = outbox ? queued().filter((job) => job.workspace === getState().workspace && !job.sent) : [];
    if (workspaceJobs.length) {
      const layout = template("outbox");
      for (const job of workspaceJobs) {
        const row = template("outbox-row");
        $("[data-job-text]", row).textContent = job.message.body.slice(0, 100) + (job.failed ? " · Needs attention" : "");
        $("[data-copy-job]", row).onclick = () => navigator.clipboard.writeText(job.message.body).then(() => toast("Message copied."), error);
        $("[data-drop-job]", row).onclick = (event) => {
          discardJob(job.message.nonce);
          event.currentTarget.closest("p").remove();
        };
        $(".data-box", layout).append(row);
      }
      outbox.append(layout);
    }
  }

  async function bots(selected = 0, after = 0, options) {
    const base = workspacePath() + "/bots";
    if (!await page("bots", url(base, { bot: selected, after }), { ...options, params: { bot: selected, after } })) return;
    async function change(action, data) {
      const version = viewVersion();
      const result = await api(base, { action, ...data });
      if (version === viewVersion()) await bots(result.id, after, { history: action === "create" });
      if (result.token) secret("Bot token", "Copy this token now. Super Simple Chat only stores its hash.", "Bot bearer token", result.token);
    }
    panel.onclick = async (event) => {
      const btn = event.target.closest("[data-bot-select],[data-bot-action],[data-bot-after]");
      if (!btn) return;
      const data = btn.dataset;
      try {
        if ("botSelect" in data) {
          if (event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
          event.preventDefault();
          await bots(+data.botSelect, after);
        }
        else if ("botAfter" in data) await bots(0, +data.botAfter);
        else if (data.botAction === "new") await dialogView("new-bot", {}, (data) => change("create", { name: data.get("name") }));
        else if (data.botAction === "revoke") await change("revoke", { id: +data.botId, channel: +data.botChannel });
        else {
          const rotate = data.botAction === "rotate";
          confirmAction(rotate ? "Rotate bot token" : "Disable bot token", "The current token will immediately stop working.",
            rotate ? "Rotate token" : "Disable token", () => change(data.botAction, { id: +data.botId }));
        }
      } catch (reason) { error(reason); }
    };
    panel.onsubmit = async (event) => {
      const form = event.target;
      if (!form.dataset.botForm) return;
      event.preventDefault();
      const data = new FormData(form);
      const button = $("button[type=submit],button:not([type])",form);
      button.disabled = true;
      try {
        await change("grant", { id: +form.dataset.botId, channel: +data.get("channel") });
      } catch (reason) { error(reason); }
      finally { button.disabled = false; }
    };
  }

  function secret(title, message, label, value, link) {
    const content = template("secret"), button = $("[data-copy-secret]",content);
    const field = $("input",content), feedback = $(".form-error",content);
    const fieldLabel = $("span",content);
    $("p", content).textContent = message;
    fieldLabel.textContent = label;
    field.value = value;
    const copy = async (target, text, labelNode) => {
      feedback.hidden = true;
      try {
        await navigator.clipboard.writeText(text);
        labelNode.textContent = "Copied!";
        $(".icon",target)?.classList.replace("i-link","i-check");
      } catch {
        fieldLabel.textContent = text === link ? "Invitation link" : label;
        field.value = text;
        field.select();
        feedback.textContent = "Copy the selected text with your keyboard or device menu.";
        feedback.hidden = false;
      }
    };
    const primaryLabel = $("span",button);
    button.onclick = () => copy(button, value, primaryLabel);
    if (link) {
      const linkButton = $("[data-copy-secret-link]",content);
      linkButton.hidden = false;
      linkButton.onclick = () => copy(linkButton, link, linkButton);
      primaryLabel.textContent = "Copy code";
    }
    popup(title,content);
  }

  async function files(filters = {}, options) {
    const route = workspacePath() + "/files";
    if (!await page("files", url(route, filters), { ...options, params: filters })) return;
    const form = $(".files-filters", panel);
    form.onsubmit = (event) => {
      event.preventDefault();
      files({ q: form.elements.q.value.trim(), filter: form.elements.filter.value }).catch(error);
    };
    form.elements.filter.onchange = () => form.requestSubmit();
    panel.onclick = (event) => {
      const link = event.target.closest("[data-file-message]");
      if (link && !(event.metaKey || event.ctrlKey || event.shiftKey || event.altKey)) {
        event.preventDefault();
        selectChannel(+link.dataset.chat, { jump: +link.dataset.fileMessage, thread: +link.dataset.thread }).catch(error);
      }
      const cursor = event.target.closest("[data-file-before]");
      if (cursor) files({ ...filters, before: +cursor.dataset.fileBefore }).catch(error);
    };
  }

  async function groups(after = 0, options) {
    const base = workspacePath();
    const write = (action, data) => wsAction(action, data, base);
    if (!await page("groups", url(base + "/panels/groups", { after }), { ...options, params: { after } })) return;
    const reload = () => groups(after, { history: false });
    const groupForm = (id = 0) => dialogView("group-form", { target: id }, async (fields) => {
      await write("group", { id, name: fields.get("name") });
      await reload();
    });
    const actions = {
      "group-new": () => groupForm(),
      "group-rename": (id) => groupForm(id),
      "group-channels": (id) => manageGroup("group-channels", id, base),
      "group-members": (id) => manageGroup("group-members", id, base),
      "group-delete": (id) => confirmAction("Delete user group", "This removes the group and its member list.", "Delete group", async () => {
        await write("group-delete", { id });
        await refresh();
        await reload();
      }),
    };
    panel.onclick = async (event) => {
      const target = event.target.closest("[data-setting],[data-group-page]");
      if (!target) return;
      try {
        if ("groupPage" in target.dataset) await groups(+target.dataset.groupPage);
        else await actions[target.dataset.setting]?.(+target.dataset.id);
      } catch (reason) { error(reason); }
    };
  }

  async function settings(tab = "general", options) {
    if (tab === "groups") return groups(0, { ...options, history: false });
    const base = workspacePath();
    const write = (action, data) => wsAction(action, data, base);
    if (!await page("settings", insights("settings", { tab }, base), { ...options, params: { tab } })) return;
    const browsers = [...panel.querySelectorAll("[data-browser]")].map((el) => memberBrowser(el));
    const permissions = browsers[0];
    const invites = async (inviteId = "") => dialogView("invite", inviteId ? { invitation: inviteId } : {}, async (fields) => {
      const result = await write(inviteId ? "invite-edit" : "invite", {
        invite_id: inviteId, email: fields.get("email"), role: fields.get("role"), channel: +fields.get("channel"),
        send_mail: fields.has("send_mail"),
      });
      await browsers[1]?.load();
      const link = new URL(result.url, location.href);
      const description = result.mail_status === "queued" ? "The invitation is queued for email. You can also share it yourself." :
        result.mail_status === "failed" ? "The email could not be sent. Copy the code or link to share the invitation." :
        "Send this code or link to the teammate you invited. It expires in seven days.";
      secret("Invitation ready", description, "Invitation code", link.searchParams.get("invite"), link.href);
      return false;
    });
    const actions = {
      invite: () => invites(),
      "invite-edit": (_, target) => invites(target.dataset.invitation),
      "invite-revoke": (_, target) => confirmAction("Revoke this invitation?",
        "The invitation link stops working immediately. Existing members keep their access.", "Revoke invitation", async () => {
          await write("invite-revoke", { invite_id: target.dataset.invitation });
          await browsers[1]?.load();
          toast("Invitation revoked.");
        }),
      "signup-policy": async () => {
        const root = await dialogView("signup-policy", {}, async (fields) => {
          await write("signup-policy", Object.fromEntries(fields));
          await settings("people");
          toast("Signup rules saved.");
        });
        if (!root) return;
        const mode = $("select[name=mode]", root);
        mode.addEventListener("change", () => {
          for (const fields of root.querySelectorAll("[data-signup-fields]"))
            fields.hidden = fields.dataset.signupFields !== mode.value;
        });
      },
      "signup-link": (_, target) => secret("Workspace signup", "Share this link with people covered by your signup rules.",
        "Signup link", new URL(target.dataset.url, location.href).href),
      integration: () => dialogView("integration", {}, async (fields) => {
        const kind = fields.get("kind");
        const result = await write("integration", { kind, name: fields.get("name"),
          channel: +fields.get("channel"), endpoint: fields.get("endpoint"), command: fields.get("command") });
        await settings("apps");
        if (kind === "inbound") secret("Integration created",
          "Send a JSON message to this URL. Copy it now so you can configure your app.",
          "Incoming webhook URL", `${location.origin}/hooks/slack/${result.token}`);
        else secret("Integration created", kind.startsWith("slack-")
          ? "Use this signing secret with your Slack SDK to verify requests from Super Simple Chat."
          : "Use this signing secret to verify the X-Chat-Signature header on outbound requests.",
          "Signing secret", result.token);
        return false;
      }),
      "integration-toggle": async (id, target) => {
        await write("integration-toggle", { id, enabled: target.dataset.enabled === "0" });
        await settings("apps");
      },
      "icon-remove": async () => {
        await write("icon-remove", {});
        await refresh();
        if (base === workspacePath()) await settings("general", { history: false });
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
      } else if (target.hasAttribute("data-workspace-icon-upload") && target.files[0]) {
        const file = target.files[0];
        target.disabled = true;
        try {
          await api(base + "/icon", file);
          await refresh();
          if (base === workspacePath()) await settings("general", { history: false });
        } catch (reason) { error(reason); }
        finally { target.disabled = false; target.value = ""; }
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
      } else if (form.id === "edit-window") {
        const button = $("button[type=submit]", form);
        buttonPending(button, true);
        try {
          await write("edit-window", { minutes: Number(fields.get("minutes")) });
          toast("Message edit window saved.");
        } catch (reason) { error(reason); }
        finally { buttonPending(button, false); }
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
    composeDM, search, preferences, activity, syncActivity, archived, scheduled, directory, groups, files, profile, resultPage, analytics, settings, bots,
    actions: {
      search: () => search(), activity: () => activity(), archived: () => archived(), scheduled: () => scheduled(),
      people: () => directory("people"),
      groups: () => groups(),
      channels: () => directory("channels"),
      files: () => files(),
      profile: (target) => profile(+target.dataset.user),
      dms: () => composeDM(),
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
      preferences: () => preferences(),
      status: () => preferences("status"),
      settings: () => settings(),
      "workspace-integrations": () => settings("apps"),
      bots: () => bots(),
      "new-workspace": () => dialogView("new-workspace", {}, async (data) => {
        const result = await wsAction("workspace", { name: data.get("name") });
        await switchWorkspace(result.id);
      }),
    },
  };
}
