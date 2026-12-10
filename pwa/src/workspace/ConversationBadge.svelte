<script>
  import Avatar from "./Avatar.svelte";
  import { presence } from "./presentation.js";
  let { channel, now } = $props();
</script>

{#if channel?.kind === "dm" && !channel.group_dm}
  <Avatar person={channel} presence={presence(channel, "online", now)} {now} />
{:else}
  <i class="icon i-{channel?.kind === "dm" ? "users" : channel?.kind === "private" ? "lock" : "hash"}" aria-hidden="true"></i>
{/if}
