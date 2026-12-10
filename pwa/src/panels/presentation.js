export const name = (person, display) => display && person.display_name || person.name || "";
export const alternate = (person, display) => {
  const alias = person.display_name;
  return alias && alias !== person.name ? (display ? person.name : alias.startsWith("@") ? alias : "@" + alias) : "";
};
export const presence = (person) => person.effective_presence || (person.presence && person.presence !== "automatic"
  ? person.presence : Date.now() / 1000 - Number(person.seen ?? 0) < 180 ? "online" : Date.now() / 1000 - Number(person.seen ?? 0) < 900 ? "away" : "offline");
export const conversation = (key, kind, id, slug) => `/app/${key}/${kind === "dm" ? "dm/" + id : "channel/" + id + (/^[a-z0-9][a-z0-9_-]*$/.test(slug) ? "-" + slug : "")}`;
export const date = (seconds, clock = false) => seconds ? new Intl.DateTimeFormat(undefined, clock ?
  { dateStyle: "medium", timeStyle: "short" } : { dateStyle: "medium" }).format(new Date(seconds * 1000)) : "";
export function size(bytes) {
  let value = Number(bytes) || 0;
  for (const unit of ["B", "KiB", "MiB", "GiB", "TiB", "PiB"]) {
    if (Math.abs(value) < 1024 || unit === "PiB") return `${Number.isInteger(value) ? value : value.toFixed(1)} ${unit}`;
    value /= 1024;
  }
}
export const modified = (event) => event.shiftKey || event.metaKey || event.ctrlKey || event.altKey || event.button > 0;
