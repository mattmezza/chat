<script>
  import { avatarStatus } from "./presentation.js";

  let { person = {}, presence = "", now } = $props();

  const colors = ["lavender", "pink", "violet", "teal", "peach", "blue", "green"];
  const color = $derived(colors.includes(person.color) ? person.color : colors[0]);
  const user = $derived(person.avatar_user || person.id);
  const image = $derived(user && person.avatar_version
    ? `${person.profile_ws ? "/w/" + person.profile_ws : ""}/avatars/${user}?v=${person.avatar_version}`
    : "");
  const status = $derived(avatarStatus(person, now));
</script>

<span class="avatar-wrap">
  <span class="avatar {color}" title={person.name}>
    {#if image}<img src={image} alt="" loading="lazy">{:else}{person.initials || "?"}{/if}
  </span>
  {#if presence}<span class="presence-indicator {presence}" title={presence} aria-label={presence} role="img"></span>{/if}
  {#if status.emoji}
    <span class="avatar-status-badge" title={status.text || status.emoji} role="img" aria-label={status.text || status.emoji}
      data-status-until={status.until || undefined}>{status.emoji}</span>
  {/if}
</span>
