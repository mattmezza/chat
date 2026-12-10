<script>
  import { presence } from "./presentation.js";
  let { person = {}, showPresence = false } = $props();
  const colors = new Set(["lavender", "pink", "violet", "teal", "peach", "blue", "green"]);
  let color = $derived(colors.has(person.color) ? person.color : "lavender");
  let status = $derived(presence(person));
  let user = $derived(person.avatar_user ?? person.id);
  let version = $derived(person.avatar_version);
  let src = $derived((person.profile_ws ? '/w/' + person.profile_ws : '') + '/avatars/' + user + '?v=' + version);
</script>
<span class="avatar-wrap">
  <span class={'avatar ' + color} title={person.name}>
    {#if version && user}<img src={src} alt="" decoding="async" loading="lazy" />{:else}{person.initials || "?"}{/if}
  </span>
  {#if showPresence}<span class={'presence-indicator ' + status} title={status} aria-label={status} role="img"></span>{/if}
</span>
