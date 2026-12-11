<script>
  import EmptyState from "../panels/EmptyState.svelte";
  import ConversationBadge from "./ConversationBadge.svelte";
  import Loading from "./Loading.svelte";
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
{:else if $recent.error}
  <p class="recent-status">{$recent.error}</p>
{:else if $recent.items}
  <EmptyState icon="clock" compact title="No recent chats" message="Other conversations you open will appear here." />
{:else}
  <Loading label="Loading recent chats…" />
{/if}
</div>
