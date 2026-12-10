<script>
  import { previewMessageMarkup } from "/assets/chat/markup.js?v=16";
  import Avatar from "./Avatar.svelte";
  import { displayName } from "./presentation.js";

  let { job, key, person, delivery } = $props();
  const fallback = Math.floor(Date.now() / 1000);
  const created = $derived(job.created || fallback);
  const name = $derived(displayName(person, person.show_display));
  const labels = {
    sending: "Sending…",
    sent: "Sent",
    failed: "Failed to send",
    queued: "Waiting for connection",
  };
  const activeStatus = $derived(person.status_emoji && (!person.status_until || person.status_until > Date.now() / 1000));
</script>

<article class="message group pending-message" data-mine="1" data-pending-message={key} data-delivery={$delivery.state}>
  <button type="button" class="author-avatar" data-pending-avatar data-do="mention-profile" data-user={person.id}
    aria-haspopup="dialog" aria-label="View profile for {name}"><Avatar {person} /></button>
  <div class="message-content">
    <div class="message-byline">
      <button type="button" class="author-name" data-pending-author data-do="mention-profile"
        data-user={person.id} aria-haspopup="dialog">{name}</button>
      <time data-time={created}></time>
      {#if activeStatus}<span class="author-status" title={person.status_text}>{person.status_emoji}</span>{/if}
      <small class="pending-status" data-pending-status>{labels[$delivery.state]}</small>
    </div>
    {#if job.preview}<blockquote data-pending-quote><b>{job.quoteAuthor || ""}</b><span>{job.preview}</span></blockquote>{/if}
    <div class="message-body" data-pending-body use:previewMessageMarkup={job.message.body}></div>
    <div class="pending-actions" hidden={!$delivery.actions}>
      <span data-pending-error>{$delivery.failure || ""}</span>
      <button type="button" class="secondary" data-do="retry-message">Retry</button>
      <button type="button" class="secondary" data-do="discard-message">Discard</button>
    </div>
  </div>
</article>
