const workspaceRoute = /^\/app\/([a-f0-9]{10})(?:\/([a-z-]+)(?:\/([a-z0-9_-]+))?)?$/;

export function returnLocation(value) {
  if (typeof value !== "string" || /[\\\r\n]/.test(value)) return "/";
  const path = value.split("?", 1)[0];
  return path === "/" || workspaceRoute.test(path) ? value : "/";
}

export function readLocation(value, workspaces) {
  const url = new URL(returnLocation(value), location.origin);
  const params = url.searchParams;
  const match = workspaceRoute.exec(url.pathname);
  if (!match) return params;
  const [, key, screen, selection] = match;
  const workspace = workspaces.find((work) => work.url_key === key);
  for (const name of ["w", "view", "tab", "user", "profile", "scope"]) params.delete(name);
  if (screen !== "analytics" || selection !== "channel") params.delete("c");
  if (workspace) params.set("w", workspace.id);
  if (screen === "channel" || (screen === "dm" && selection)) {
    params.set("c", selection?.split("-", 1)[0] || "0");
  } else if (screen === "settings" && selection === "bots") {
    params.set("view", "bots");
  } else if (screen) {
    params.set("view", screen);
    if (selection && screen === "profile") params.set("profile", selection);
    if (selection && ["preferences", "settings"].includes(screen)) params.set("tab", selection);
    if (selection && screen === "analytics") params.set("scope", selection);
  }
  return params;
}

export function screenLocation(key, view, channel, extra) {
  const params = new URLSearchParams();
  let path = key ? `/app/${key}` : "/";
  const { tab, profile, scope, ...filters } = extra;
  if (key) {
    if (view === "chat" && channel) {
      const slug = /^[a-z0-9][a-z0-9_-]{0,79}$/.test(channel.slug) ? `-${channel.slug}` : "";
      path += channel.kind === "dm" ? `/dm/${channel.id}` : `/channel/${channel.id}${slug}`;
    } else if (view === "bots") {
      path += "/settings/bots";
    } else if (view !== "chat") {
      path += `/${view === "dms" ? "dm" : view}`;
      if (view === "profile" && profile) path += `/${profile}`;
      if (["settings", "preferences"].includes(view) && tab) path += `/${tab}`;
      if (view === "analytics" && scope) {
        path += `/${scope}`;
        if (scope === "channel" && channel) params.set("c", channel.id);
      }
    }
  } else if (view !== "chat") {
    params.set("view", view);
    if (tab) params.set("tab", tab);
  }
  for (const [name, value] of Object.entries(filters)) if (value) params.set(name, value);
  return path + (params.size ? `?${params}` : "");
}
