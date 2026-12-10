<script>
  import ConversationBadge from "./ConversationBadge.svelte";
  import { screenLocation } from "../navigation.js";
  let { recent } = $props();
  const now = Date.now() / 1000;
</script>

<div class="recent-chats" aria-live="polite" aria-busy={!$recent.items && !$recent.error}>
{#if $recent.items?.length}
  <ul class="recent-list" role="list">
    {#each $recent.items as { channel, workspace, workspace_name, url_key } (channel.id)}
      <li><a class="recent-link" href={screenLocation(url_key, "chat", channel, {})}
         data-channel={channel.id} data-recent-workspace={workspace}>
        <span class="channel-badge" aria-hidden="true"><ConversationBadge {channel} {now} /></span>
        <span class="recent-label"><strong>{channel.name}</strong><small>{workspace_name}</small></span>
        <i class="icon i-chevron-right" aria-hidden="true"></i>
      </a></li>
    {/each}
  </ul>
{:else}
  <p class="recent-status">{$recent.error || ($recent.items ? "Other conversations you open will appear here." : "Loading recent chats…")}</p>
{/if}
</div>
