<script>
  import Message from './Message.svelte';
  let { page, thread, showEmpty } = $props();
</script>

<div class="message-page" data-latest={page.latest} data-revision={page.revision}
    data-focus-message={page.focus} data-first-unread={page.unread}>
  {#if page.before}
    <button class="older timeline-edge" type="button" data-before={page.before.id}
      data-before-time={page.before.created}>Load earlier messages</button>
  {/if}
  {#each page.messages as message, index (message.id)}
    {#if !thread && (!index || Math.floor(page.messages[index - 1].created / 86400) !== Math.floor(message.created / 86400))}
      <div class="date-rule"><button type="button" data-do="jump-date" aria-label="Jump to date" data-day={message.created}></button></div>
    {/if}
    <Message {message} {page} />
  {:else}
    {#if showEmpty}
      <div class="empty-thread"><span><i class="icon i-chat" aria-hidden="true"></i></span>
        <h3>{thread ? 'This message is unavailable' : 'A new conversation'}</h3>
        <p>{thread ? 'It may have been deleted or expired.' : 'Be the first to say hello.'}</p>
      </div>
    {/if}
  {/each}
  {#if page.after}
    <button class="older timeline-edge" type="button" data-after={page.after.id}
      data-after-time={page.after.created}>Load newer messages</button>
  {/if}
</div>
