<script>
  import DayDivider from './DayDivider.svelte';
  import EmptyState from '../panels/EmptyState.svelte';
  import Message from './Message.svelte';
  let { page, thread, showEmpty, preview = false } = $props();
</script>

<div class="message-page" data-latest={page.latest} data-revision={page.revision}
    data-focus-message={page.focus} data-first-unread={page.unread}
    data-can-post={page.can_post} data-thread-locked={page.thread_locked}>
  {#if !preview && page.before}
    <button class="older timeline-edge" type="button" data-before={page.before.id}
      data-before-time={page.before.created}>Load earlier messages</button>
  {/if}
  {#each page.messages as message, index (message.id)}
    {#if !thread && (!index || Math.floor(page.messages[index - 1].created / 86400) !== Math.floor(message.created / 86400))}
      <DayDivider day={message.created} {preview} />
    {/if}
    <Message {message} {page} {preview} />
  {:else}
    {#if showEmpty}
      <EmptyState class="empty-thread" heading="h3" icon={thread ? 'exclamation-circle' : 'chat-bubble-left-right'}
        title={thread ? 'This message is unavailable' : 'A new conversation'}
        message={thread ? 'It may have been deleted or expired.' : 'Be the first to say hello.'} />
    {/if}
  {/each}
  {#if !preview && page.after}
    <button class="older timeline-edge" type="button" data-after={page.after.id}
      data-after-time={page.after.created}>Load newer messages</button>
  {/if}
</div>
