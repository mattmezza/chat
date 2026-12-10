<script>
  let { message, page, call } = $props();
  const root = $derived(!message.thread_id);
  const own = $derived(page.me === message.user_id);
  const deleted = $derived(Boolean(message.deleted_at));
  const pinLabel = $derived((message.pinned ? 'Unpin from ' : 'Pin to ') + (message.direct ? 'conversation' : 'channel'));
</script>

{#snippet item(action, icon, label, marked = false)}
  <button type="button" class:marked class:message-delete={action === 'delete'} data-action={action}
    data-edit-deadline={action === 'edit' ? message.edit_deadline : undefined}>
    <i class={'icon i-' + icon} aria-hidden="true"></i><span>{label}</span>
  </button>
{/snippet}

{#if !deleted || (root && page.joined && message.replies)}
  <div class="message-actions" role="group" aria-label="Message actions">
    {#if !deleted && page.joined && page.quick_reactions.length}
      <div class="quick-reactions" role="group" aria-label="Quick reactions">
        {#each page.quick_reactions as emoji}
          {@const mine = message.reactions.some(r => r.emoji === emoji && r.mine)}
          <button type="button" class="icon-button quick-reaction" class:mine data-action="reaction"
            aria-pressed={mine} data-emoji={emoji}><span>{emoji}</span></button>
        {/each}
      </div>
    {/if}
    {#if root}
      <button type="button" class="icon-button message-reply-action" data-action="thread" title="Reply in thread">
        <i class="icon i-chat" aria-hidden="true"></i><span class="reply-action-label">Reply in thread</span>
      </button>
    {/if}
    <button type="button" class="icon-button message-more" data-action="more" title="More message actions"
      aria-label="More message actions" aria-expanded="false"><i class="icon i-ellipsis" aria-hidden="true"></i></button>
  </div>
  <div class="message-menu" popover="manual" role="group" aria-label="More message actions">
    {#if !deleted}
      {#if page.joined}
        {@render item('react', 'smile', 'Add reaction')}
        {@render item('quote', 'quote', 'Quote message')}
      {/if}
      {@render item('save', 'bookmark', message.saved ? 'Remove from saved' : 'Save message', Boolean(message.saved))}
      {#if !call && page.joined}
        {#if own && message.edit_deadline > Date.now() / 1000}
          {@render item('edit', 'edit', 'Edit message')}
        {/if}
        {#if own || page.manage}{@render item('delete', 'trash', 'Delete message')}{/if}
      {/if}
      {#if page.joined && message.pinnable}
        {@render item(message.pinned ? 'unpin' : 'pin', 'pin', pinLabel, Boolean(message.pinned))}
      {/if}
    {/if}
    {#if page.joined && root}
      {@render item(message.followed ? 'unfollow' : 'follow', 'bell', message.followed ? 'Unfollow thread' : 'Follow thread', Boolean(message.followed))}
    {/if}
  </div>
{/if}
