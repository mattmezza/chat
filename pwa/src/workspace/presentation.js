export const unreadLabel = (count) => count > 99 ? "99+" : String(count);

export function clockOptions(clock = document.documentElement.dataset.clock) {
  return clock === "12" || clock === "24" ? { hour12: clock === "12" } : {};
}

export function canPost(channel) {
  return Boolean(channel && (channel.can_post ?? (channel.joined && !channel.archived)));
}

export function presence(person, seen, now) {
  if (["online", "away", "busy", "offline"].includes(person.presence)) return person.presence;
  const elapsed = now - (person[seen] || 0);
  return elapsed < 180 ? "online" : elapsed < 900 ? "away" : "offline";
}

export function avatarStatus(person, now = Date.now() / 1000) {
  if (!person) return {};
  if (person.live_call_status)
    return { text: person.live_call_status, emoji: person.live_call_emoji };
  const until = person.status_until;
  return until && until <= now ? {} : { text: person.status_text, emoji: person.status_emoji, until };
}

export function displayName(person, useDisplay) {
  return (useDisplay && person.display_name) || person.name || "";
}
