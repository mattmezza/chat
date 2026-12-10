export const unreadLabel = (count) => count > 99 ? "99+" : String(count);

export function canPost(channel) {
  return Boolean(channel && (channel.can_post ?? (channel.joined && !channel.archived)));
}

export function presence(person, seen, now) {
  if (["online", "away", "busy", "offline"].includes(person.presence)) return person.presence;
  const elapsed = now - (person[seen] || 0);
  return elapsed < 180 ? "online" : elapsed < 900 ? "away" : "offline";
}

export function displayName(person, useDisplay) {
  return (useDisplay && person.display_name) || person.name || "";
}
