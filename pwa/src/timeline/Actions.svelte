<script>
  let { message, page, call } = $props();
  const root = $derived(!message.thread_id);
  const own = $derived(page.me === message.user_id);
  const deleted = $derived(Boolean(message.deleted_at));
  const editable = $derived(!deleted && !call && page.joined && page.can_post && own && message.edit_deadline > Date.now() / 1000);
  const replyLabel = $derived(message.thread_locked || !page.can_post ? 'View thread' : 'Reply in thread');
  const pinLabel = $derived((message.pinned ? 'Unpin from ' : 'Pin to ') + (message.direct ? 'conversation' : 'channel'));
</script>

{#snippet item(action, icon, label, marked = false)}
  <button type="button" class:marked class:message-delete={action === 'delete'} data-action={action}>
    <i class={'icon i-' + icon} aria-hidden="true"></i><span>{label}</span>
  </button>
{/snippet}

{#if !deleted || (root && (message.replies || message.thread_locked))}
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
      <button type="button" class="icon-button message-reply-action" data-action="thread" title={replyLabel}>
        <i class="icon i-chat" aria-hidden="true"></i><span class="reply-action-label">{replyLabel}</span>
      </button>
    {/if}
    {#if editable}
      <button type="button" class="icon-button message-edit-action" data-action="edit" data-edit-deadline={message.edit_deadline}
        aria-label="Edit message" title="Edit message"><i class="icon i-edit" aria-hidden="true"></i></button>
    {/if}
    <button type="button" class="icon-button message-more" data-action="more" title="More message actions"
      aria-label="More message actions" aria-expanded="false"><i class="icon i-ellipsis" aria-hidden="true"></i></button>
  </div>
  <div class="message-menu" popover="manual" role="group" aria-label="More message actions">
    {#if !deleted}
      {#if page.joined}
        {@render item('react', 'smile', 'Add reaction')}
        {#if page.can_post}{@render item('quote', 'quote', 'Quote message')}{/if}
      {/if}
      {@render item('save', 'bookmark', message.saved ? 'Remove from saved' : 'Save message', Boolean(message.saved))}
      {#if page.joined && message.pinnable}
        {@render item(message.pinned ? 'unpin' : 'pin', 'pin', pinLabel, Boolean(message.pinned))}
      {/if}
    {/if}
    {#if page.joined && root}
      {@render item(message.followed ? 'unfollow' : 'follow', 'bell', message.followed ? 'Unfollow thread' : 'Follow thread', Boolean(message.followed))}
    {/if}
    {#if root && page.admin && message.pinnable}
      {@render item(message.thread_locked ? 'unlock' : 'lock', 'lock', message.thread_locked ? 'Unlock thread' : 'Lock thread')}
    {/if}
    {#if !deleted && !call && page.joined && (own || page.manage)}
      {@render item('delete', 'trash', 'Delete message')}
    {/if}
  </div>
{/if}
