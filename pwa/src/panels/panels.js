import { flushSync, mount, unmount } from "svelte";
import Activity from "./Activity.svelte";
import Analytics from "./Analytics.svelte";
import Archived from "./Archived.svelte";
import Bots from "./Bots.svelte";
import ChannelResources from "./ChannelResources.svelte";
import Directory from "./Directory.svelte";
import Drawer from "./Drawer.svelte";
import Files from "./Files.svelte";
import Groups from "./Groups.svelte";
import MembersDialog from "./MembersDialog.svelte";
import Pins from "./Pins.svelte";
import Preferences from "./Preferences.svelte";
import Profile from "./Profile.svelte";
import ResultPage from "./ResultPage.svelte";
import Scheduled from "./Scheduled.svelte";
import Secret from "./Secret.svelte";
import Settings from "./Settings.svelte";
import WorkspaceDialog from "./WorkspaceDialog.svelte";

function render(component, target, props) {
  const instance = flushSync(() => mount(component, { target, props }));
  return () => { void unmount(instance); };
}

function slot() {
  const target = document.createElement("div");
  target.className = "contents";
  return target;
}

export function createPanels(ui) {
  const {
    $, api, confirmAction, discardJob, getChannel, getState, jumpToActivity, loadDetails, loadTimeline, nonce, prepareTimeline,
    openDialog, pageProgress, path, queued, refresh, selectChannel, setAccount, setViewUrl,
    showPanel, switchWorkspace, toast, viewVersion, workspacePath,
  } = ui;
  const panel = $("#panel-page"), dialog = $("#dialog"), drawer = $("#drawer-body"), resources = $("#channel-resources");
  let pendingPage, pendingDialog, panelContent, dialogContent, drawerContent, resourceContent;
  let activityVersion, refreshActivity;
  const key = () => getState().data?.workspaces.find(workspace => workspace.id === getState().workspace)?.url_key;
  const accountBase = () => getState().workspace ? workspacePath() : "";
  const read = (route, params, signal) => api(route + "?" + new URLSearchParams({ data: "1", ...params }), undefined, { signal });
  const write = (base, action, data) => api(base + "/settings/" + action, data);
  const error = (reason) => { if (reason.name !== "AbortError") toast(reason.message); };
  const safely = (fn) => async (...args) => {
    try { return await fn(...args); } catch (reason) { error(reason); }
  };

  function clear() {
    pendingPage?.abort();
    panelContent?.();
    panelContent = undefined;
  }

  function clearDialog() {
    pendingDialog?.abort();
    dialogContent?.();
    dialogContent = undefined;
  }

  function clearDrawer() {
    drawerContent?.();
    drawerContent = undefined;
  }

  function clearDetails() {
    clearDrawer();
    resourceContent?.();
    resourceContent = undefined;
  }

  function renderDetails(data, { drawer: display = true } = {}) {
    const expanded = [...resources.querySelectorAll("details[open]")].map(folder => folder.dataset.bookmark);
    resourceContent?.();
    resourceContent = render(ChannelResources, resources, { data });
    for (const id of expanded) resources.querySelector(`details[data-bookmark="${Number(id)}"]`)?.setAttribute("open", "");
    if (display && data.channel) {
      clearDrawer();
      drawerContent = render(Drawer, drawer, { data, base: path() });
    }
  }

  async function page(nav, component, request, options, props, after) {
    pendingPage?.abort();
    const controller = new AbortController();
    pendingPage = controller;
    const version = viewVersion();
    const done = pageProgress("Loading view…");
    try {
      const data = request ? await request(controller.signal) : {};
      if (controller.signal.aborted || version !== viewVersion()) return;
      panelContent?.();
      const target = slot();
      panelContent = render(component, target, { ...props, ...(typeof props === "function" ? props(data) : {}), data });
      const params = nav === "profile" ? { profile: data.profile_key }
        : nav === "preferences" ? { tab: data.tab } : options?.params;
      showPanel(nav, target, { ...options, params });
    } catch (reason) {
      if (!controller.signal.aborted && version === viewVersion()) error(reason);
    } finally {
      if (pendingPage === controller) pendingPage = undefined;
      done();
    }
    if (!controller.signal.aborted && viewVersion() === version + 1) after?.();
  }

  function localDialog(component, props) {
    const target = slot();
    const close = render(component, target, props);
    openDialog(target);
    dialogContent = close;
  }

  async function remoteDialog(request, component, props) {
    pendingDialog?.abort();
    const controller = new AbortController();
    pendingDialog = controller;
    const version = viewVersion();
    const done = dialog.open ? undefined : pageProgress("Loading…");
    try {
      const data = await request(controller.signal);
      if (!controller.signal.aborted && version === viewVersion())
        localDialog(component, { ...props, ...(typeof props === "function" ? props(data) : {}), data });
    } catch (reason) {
      if (!controller.signal.aborted && version === viewVersion()) error(reason);
    } finally {
      if (pendingDialog === controller) pendingDialog = undefined;
      done?.();
    }
  }

  const dialogView = (view, args, submit, action) =>
    remoteDialog(signal => read(workspacePath() + "/dialogs/" + view, args, signal),
      WorkspaceDialog, { view, args, submit, action });
  const secret = (title, message, label, value, link) => localDialog(Secret, { title, message, label, value, link });

  async function openDM(users) {
    const base = workspacePath(), version = viewVersion(), composer = getState().view === "dms";
    const result = await write(base, "dm", { users });
    if (base !== workspacePath() || version !== viewVersion()) return;
    if (dialog.open) dialog.close();
    await selectChannel(result.id, { push: !composer, force: true });
    await refresh();
  }

  function directory(view, filters = {}, options) {
    const base = workspacePath();
    return page(view, Directory, signal => read(base + "/panels/" + view, {}, signal), { ...options, params: filters },
      data => ({ view, read, base, key: key(), role: data.role, filters, setUrl: setViewUrl }));
  }

  function composeDM(options) {
    const base = workspacePath();
    const route = base + "/direct-messages";
    const findDM = async (users, signal) => {
      const { id } = await api(route + "/lookup", { users }, { signal });
      if (!id || signal.aborted) return null;
      return read(base + "/c/" + id + "/timeline", { read: "0" }, signal);
    };
    const sendDM = async (users, body, key) => {
      const version = viewVersion();
      const { id } = await api(route + "/send", { users, body, nonce: key });
      if (base !== workspacePath() || version !== viewVersion()) return;
      await selectChannel(id, { push: false, force: true });
      await refresh();
    };
    return page("dms", Directory, signal => read(base + "/panels/dm", {}, signal), options,
      data => ({ view: "dm", read, base, key: key(), role: data.role, openDM, findDM, sendDM, nonce, prepareTimeline, toast,
        sendOnEnter: getState().data.me.send_enter !== 0 }),
      () => panel.querySelector("input[type=search]")?.focus());
  }

  const profilePath = (user) => workspacePath() + "/profiles/" + encodeURIComponent(user);
  function profile(user, options) {
    if (dialog.open) dialog.close();
    return page("profile", Profile, signal => read(profilePath(user), {}, signal), options, data => ({ person: data, screen: true }));
  }
  function contact(user) {
    return remoteDialog(signal => read(profilePath(user), {}, signal), Profile, data => ({ person: data }));
  }

  const jump = safely((row, view) => selectChannel(row.channel_id, {
    jump: row.id, thread: row.thread_id || (view === "threads" ? row.id : 0),
  }));

  function search(initial = "", options) {
    if (!getState().workspace) return;
    const base = workspacePath();
    return page("search", ResultPage, signal => read(base + "/panels/search", {}, signal), { ...options, params: { q: initial } },
      { view: "search", read, base, initial, setUrl: setViewUrl, jump, toast },
      () => panel.querySelector("input[type=search]")?.focus());
  }
  function resultPage(view, options) {
    const base = workspacePath();
    return page(view, ResultPage, signal => read(base + "/insights/" + view, {}, signal), options, { view, read, base, jump, toast });
  }

  function syncActivity(version = activityVersion) {
    activityVersion = version;
    return version && refreshActivity?.(version);
  }

  function activity(unread = false, options) {
    const base = accountBase();
    const toggle = (filter) => activity(filter);
    const mark = async (id) => {
      await api("/activity", { id });
      if (id) return;
      await refresh();
      if (getState().view === "activity" && unread) await activity(true, { history: false });
    };
    const snooze = safely((resume) => {
      const current = viewVersion();
      const save = async (until) => {
        setAccount(await api(base + "/account/snooze", { until }));
        await refresh();
        if (viewVersion() === current) await activity(unread, { history: false });
        toast(until ? "Notifications snoozed." : "Notifications resumed.");
      };
      if (resume) return save(0);
      localDialog(WorkspaceDialog, { view: "snooze", submit: (fields) => save(Math.round(fields.get("duration") === "custom"
        ? new Date(fields.get("until")).getTime() / 1000 : Date.now() / 1000 + Number(fields.get("duration")))) });
    });
    const register = (callback) => {
      refreshActivity = callback;
      return () => { if (refreshActivity === callback) refreshActivity = undefined; };
    };
    return page("activity", Activity, signal => read(base + "/activity", { unread: +unread }, signal),
      { ...options, params: { unread: +unread } }, initial => ({
        initial, unread, read, base, toggle, snooze, mark, jump: jumpToActivity, toast, container: panel, register,
      }), () => { void syncActivity(); });
  }

  function archived(options) {
    const route = workspacePath() + "/panels/archived";
    const open = safely(async (entry) => {
      if (entry.kind === "dm") await api(path(entry.id) + "/details/restore", {});
      await selectChannel(entry.id, { force: true });
      await refresh();
    });
    return page("archived", Archived, signal => read(route, {}, signal), options, initial => ({
      initial, open, toast, load: after => read(route, { after }),
    }));
  }

  const scheduled = (options) => page("scheduled", Scheduled,
    signal => read(workspacePath() + "/scheduled", {}, signal), options, rows => ({ rows }));
  const scheduledContent = (target, rows) => render(Scheduled, target, { rows, inline: true });

  function preferences(tab = "profile", options) {
    const base = accountBase(), workspaceId = getState().workspace;
    const route = base + "/preferences/" + encodeURIComponent(tab);
    const onSave = async (action, data) => {
      const account = await api(base + "/account/" + action, data);
      if (workspaceId === getState().workspace) {
        setAccount(account);
        void refresh().catch(error);
      }
      toast("Preferences saved.");
      return account;
    };
    const onUpload = async (file) => {
      const { identityImage } = await import("./identity-image.js");
      await api(base + "/profile/avatar", await identityImage(file, 4 * 1024 * 1024));
      const { account } = await read(route);
      if (workspaceId === getState().workspace) {
        setAccount(account);
        void refresh().catch(error);
      }
      toast("Preferences saved.");
      return account;
    };
    return page("preferences", Preferences, signal => read(route, {}, signal), options, {
      api, base, onTab: preferences, onSave, onUpload, toast, queued, discardJob, workspaceId,
    });
  }

  function files(filters = {}, options) {
    const base = workspacePath();
    return page("files", Files, signal => read(base + "/files", filters, signal),
      { ...options, params: filters }, rows => ({
        rows, filters, key: key(), load: files,
        jump: safely(file => selectChannel(file.channel, { jump: file.message, thread: file.thread_id || 0 })),
      }));
  }

  function analytics(view = "workspace", days = 30, options) {
    if (view === "channel" && !getChannel()) return;
    const base = workspacePath();
    const route = (view === "channel" ? path() : base) + "/insights/" + view;
    return page("analytics", Analytics, signal => read(route, { days, channel: getChannel()?.id || 0 }, signal),
      { ...options, params: { scope: view, days } }, { view, days, show: analytics, read, base, key: key() });
  }

  function groups(after = 0, options) {
    const base = workspacePath(), workspaceKey = key();
    const reload = () => groups(after, { history: false });
    const groupForm = (id) => dialogView("group-form", { target: id }, async fields => {
      await write(base, "group", { id, name: fields.get("name") });
      await reload();
    });
    const action = safely((kind, id) => {
      if (kind === "group-new" || kind === "group-rename") return groupForm(id);
      if (kind === "group-delete") return confirmAction("Delete user group", "This removes the group and its member list.", "Delete group", async () => {
        await write(base, "group-delete", { id });
        await refresh();
        await reload();
      });
      return remoteDialog(signal => read(base + "/dialogs/" + kind, { target: id }, signal), MembersDialog, {
        view: kind, args: { target: id }, base, key: workspaceKey, read, toast,
        onAction: async (method, row) => {
          const channels = kind === "group-channels";
          const result = await write(base, channels ? "group-channel" : "group-member",
            { id, [channels ? "channel" : "user"]: row.id, remove: method === "remove" });
          if (!channels && base === workspacePath()) {
            const count = panel.querySelector(`[data-group-size="${id}"]`);
            if (count) count.textContent = `${result.members} ${result.members === 1 ? "member" : "members"}`;
          }
        },
      });
    });
    return page("groups", Groups, signal => read(base + "/panels/groups", { after }, signal),
      { ...options, params: { after } }, { key: workspaceKey, after, show: groups, action });
  }

  function bots(id = 0, after = 0, options) {
    const route = workspacePath() + "/bots";
    const change = async (action, fields) => {
      const version = viewVersion();
      const result = await api(route, { action, ...fields });
      if (version === viewVersion()) await bots(result.id, after, { history: action === "create" });
      if (result.token) secret("Bot token", "Copy this token now. Super Simple Chat only stores its hash.", "Bot bearer token", result.token);
    };
    const action = safely((method, id, channel) => {
      if (method === "new") return dialogView("new-bot", {}, fields => change("create", { name: fields.get("name") }));
      if (method === "grant" || method === "revoke") return change(method, { id, channel });
      const rotate = method === "rotate";
      return confirmAction(rotate ? "Rotate bot token" : "Disable bot token", "The current token will immediately stop working.",
        rotate ? "Rotate token" : "Disable token", () => change(method, { id }));
    });
    return page("bots", Bots, signal => read(route, { bot: id, after }, signal),
      { ...options, params: { bot: id, after } }, { key: key(), id, after, action, show: bots });
  }

  function settings(tab = "general", options) {
    if (tab === "groups") return groups(0, { ...options, history: false });
    const base = workspacePath();
    const save = (action, payload) => write(base, action, payload);
    const invitations = (id, reload) => dialogView("invite", id ? { invitation: id } : {}, async fields => {
      const result = await save(id ? "invite-edit" : "invite", {
        invite_id: id, email: fields.get("email"), role: fields.get("role"), channel: +fields.get("channel"), send_mail: fields.has("send_mail"),
      });
      await reload?.();
      const link = new URL(result.url, location.href);
      const description = result.mail_status === "queued" ? "The invitation is queued for email. You can also share it yourself." :
        result.mail_status === "failed" ? "The email could not be sent. Copy the code or link to share the invitation." :
        "Send this code or link to the teammate you invited. It expires in seven days.";
      secret("Invitation ready", description, "Invitation code", link.searchParams.get("invite"), link.href);
      return false;
    });
    const memberAction = safely(async (method, row, element, reload) => {
      const invitation = row.invite_id;
      if (method === "invite-edit") {
        void invitations(invitation, reload);
        return false;
      }
      if (method === "invite-revoke") {
        confirmAction("Revoke this invitation?", "The invitation link stops working immediately. Existing members keep their access.",
          "Revoke invitation", async () => { await save(method, { invite_id: invitation }); await reload(); toast("Invitation revoked."); });
        return false;
      }
      if (method === "remove-member") {
        confirmAction("Remove workspace member", "This member will lose access to the workspace.", "Remove member", async () => {
          await save("remove", { user: row.id });
          await refresh();
          await reload();
        });
        return false;
      }
      try { await save("role", { user: row.id, role: element.value }); await refresh(); }
      catch (reason) { error(reason); }
    });
    const actions = {
      invite: (reload) => invitations("", reload),
      "signup-policy": () => dialogView("signup-policy", {}, async fields => {
        await save("signup-policy", Object.fromEntries(fields));
        await settings("people");
        toast("Signup rules saved.");
      }),
      "signup-link": (url) => secret("Workspace signup", "Share this link to let people sign up for this workspace.",
        "Signup link", new URL(url, location.href).href),
      "signup-link-create": async fields => {
        await save("signup-link-create", { name: fields.get("name") });
        await settings("people");
        toast("Signup link created.");
      },
      "signup-link-regenerate": (link) => confirmAction(`Regenerate ${link.name}?`,
        "The current URL and any outstanding email confirmations from it will expire immediately.", "Regenerate link", async () => {
          await save("signup-link-regenerate", { id: link.id });
          await settings("people");
          toast("Signup link regenerated.");
        }),
      "signup-link-revoke": (link) => confirmAction(`Revoke ${link.name}?`,
        "This URL and any outstanding email confirmations from it will expire immediately.", "Revoke link", async () => {
          await save("signup-link-revoke", { id: link.id });
          await settings("people");
          toast("Signup link revoked.");
        }),
      integration: () => dialogView("integration", {}, async fields => {
        const kind = fields.get("kind");
        const result = await save("integration", { kind, name: fields.get("name"),
          channel: +fields.get("channel"), endpoint: fields.get("endpoint"), command: fields.get("command") });
        await settings("apps");
        if (kind === "inbound") secret("Integration created", "Send a JSON message to this URL. Copy it now so you can configure your app.",
          "Incoming webhook URL", `${location.origin}/hooks/slack/${result.token}`);
        else secret("Integration created", kind.startsWith("slack-")
          ? "Use this signing secret with your Slack SDK to verify requests from Super Simple Chat."
          : "Use this signing secret to verify the X-Chat-Signature header on outbound requests.", "Signing secret", result.token);
        return false;
      }),
      "integration-toggle": async app => {
        await save("integration-toggle", { id: app.id, enabled: !app.enabled });
        await settings("apps");
      },
      appearance: async fields => {
        await save("appearance", Object.fromEntries(fields));
        await refresh();
        toast("Workspace appearance saved.");
      },
      "edit-window": async fields => {
        await save("edit-window", { minutes: Number(fields.get("minutes")) });
        toast("Message edit window saved.");
      },
      retention: fields => {
        const days = +fields.get("days");
        confirmAction("Update retention", days ? `Messages older than ${days} days will be removed.`
          : "New messages will remain in history indefinitely.", "Apply retention", async () => {
          await save("retention", { days });
          toast("Retention updated.");
          await settings("data");
        });
      },
      "inactive-members": async fields => {
        await save("inactive-members", { days: Number(fields.get("days")) });
        await settings("data");
        toast("Inactivity period saved.");
      },
      icon: async file => {
        const { identityImage } = await import("./identity-image.js");
        await api(base + "/icon", await identityImage(file, 1024 * 1024));
        await refresh();
        if (base === workspacePath()) await settings("general", { history: false });
      },
      "icon-remove": async () => {
        await save("icon-remove", {});
        await refresh();
        if (base === workspacePath()) await settings("general", { history: false });
      },
      import: async file => {
        if (file.size > 32 * 1024 * 1024) return toast("Choose a Slack ZIP up to 32 MiB.");
        toast("Importing Slack messages…");
        const result = await api(base + "/import", file);
        toast(`Imported ${result.messages} messages.${result.skipped ? ` Review ${result.skipped} unmapped conversations in the export.` : ""}`);
        await refresh();
      },
    };
    return page("settings", Settings, signal => read(base + "/insights/settings", { tab }, signal),
      { ...options, params: { tab } }, { tab, base, key: key(), read, toast, show: settings, memberAction,
        action: safely((type, data) => actions[type]?.(data)) });
  }

  function channelForm(edit) {
    const id = edit ? getChannel().id : 0, base = workspacePath(), channel = path();
    return dialogView(edit ? "edit-channel" : "new-channel", { channel: id }, async fields => {
      const payload = { name: fields.get("name"), topic: fields.get("topic"), private: fields.has("private") };
      if (edit) {
        payload.posting = fields.get("posting");
        await api(channel + "/details/update", payload);
        await refresh();
        await loadDetails();
        toast("Channel updated.");
      } else {
        const result = await write(base, "channel", payload);
        await refresh();
        await selectChannel(result.id);
      }
    });
  }

  function sectionForm(id, section = "") {
    const base = workspacePath();
    const action = safely(async (kind) => {
      if (kind === "delete")
        return confirmAction("Delete section", "The channels will move back to their default lists.", "Delete section", async () => {
          await write(base, "section-delete", { id });
          await refresh();
        });
      await write(base, "section-order", { id, direction: kind === "up" ? -1 : 1 });
      await refresh();
      dialog.close();
    });
    return dialogView("section-form", { target: id, section }, async fields => {
      await write(base, "section", { id, section, name: fields.get("name") || "", sort: fields.get("sort"), unread_first: fields.has("unread_first") });
      await refresh();
    }, action);
  }

  function sectionMenu(target) {
    const section = target.dataset.section;
    const custom = section.startsWith("custom-");
    return sectionForm(custom ? Number(section.slice("custom-".length)) : 0, custom ? "" : section);
  }

  function channelMembers() {
    const base = workspacePath(), route = path(), channel = getChannel().id;
    return remoteDialog(signal => read(base + "/dialogs/channel-members", { channel }, signal), MembersDialog, {
      view: "channel-members", args: { channel }, base, read, key: key(), toast,
      onAction: async (method, row, element) => {
        const payload = { user: row.id };
        if (method === "manager") payload.manager = element.value === "manager";
        if (method === "member-posting") payload.may_post = element.checked;
        await api(route + "/details/" + method, payload);
        await refresh();
        await loadDetails();
      },
    });
  }

  function bookmark(id, folder) {
    const route = path() + "/resources";
    const update = () => { if (route === path() + "/resources") return loadDetails(); };
    return remoteDialog(signal => read(route, { view: "edit", id, folder }, signal), WorkspaceDialog, data => ({
      view: "bookmark", args: { id, folder },
      submit: async fields => {
        const kind = fields.get("kind");
        await api(route, { action: "save", id, kind, title: fields.get("title"), url: fields.get("url"),
          parent: kind === "folder" ? 0 : +fields.get("parent") });
        await update();
      },
      action: safely(async (action, kind) => {
        if (action === "delete") return confirmAction(kind === "folder" ? "Remove folder" : "Remove bookmark",
          kind === "folder" ? "Its links will move to the bookmark bar." : "This will remove the link from the channel.", "Remove", async () => {
            await api(route, { action: "delete", id });
            await update();
          });
        await api(route, { action: "move", id, parent: data.bookmark?.parent || 0, direction: action });
        await update();
      }),
    }));
  }

  function pins() {
    const route = path(), channel = getChannel().id;
    const load = (before, signal) => read(route + "/resources", { view: "pins", before }, signal);
    return remoteDialog(signal => load(0, signal), Pins, {
      toast, load,
      unpin: async id => {
        await api(route + "/messages/unpin", { id });
        if (path() === route) await Promise.all([loadDetails(), loadTimeline()]);
      },
      jump: safely(async pin => {
        dialog.close();
        await selectChannel(channel, { jump: pin.message_id, thread: pin.thread_id || 0 });
      }),
    });
  }

  return {
    clear, clearDetails, clearDialog, clearDrawer, renderDetails, scheduledContent,
    composeDM, search, preferences, activity, syncActivity, archived, scheduled, directory, groups, files, profile, contact,
    resultPage, analytics, settings, bots, bookmark, pins,
    actions: {
      search: () => search(), activity: () => activity(), archived: () => archived(), scheduled: () => scheduled(),
      people: () => directory("people"), groups: () => groups(), channels: () => directory("channels"), files: () => files(),
      profile: target => profile(+target.dataset.user),
      dms: () => composeDM(), saved: () => resultPage("saved"), threads: () => resultPage("threads"),
      "new-channel": () => channelForm(false), "edit-channel": () => channelForm(true),
      "new-section": () => sectionForm(0), "section-menu": sectionMenu,
      "move-channel": () => {
        const channel = getChannel().id, base = workspacePath();
        return dialogView("move-channel", { channel }, async fields => {
          await write(base, "place", { channel, id: +fields.get("id") });
          await refresh();
        });
      },
      "channel-members": channelMembers,
      "message-author": target => openDM([+target.dataset.user]),
      "convert-dm": () => {
        const channel = getChannel().id, route = path();
        return dialogView("convert-dm", { channel }, async fields => {
          await api(route + "/details/convert", { name: fields.get("name") });
          await refresh();
          await selectChannel(channel, { force: true });
        });
      },
      analytics: () => analytics(), "channel-analytics": () => analytics("channel"),
      preferences: () => preferences(), status: () => preferences("status"), settings: () => settings(),
      "workspace-integrations": () => settings("apps"), bots: () => bots(),
      "new-workspace": () => {
        const base = workspacePath();
        return dialogView("new-workspace", {}, async fields => {
          const result = await write(base, "workspace", { name: fields.get("name") });
          await switchWorkspace(result.id);
        });
      },
    },
  };
}
