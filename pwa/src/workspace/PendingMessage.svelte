<script>
  import { previewMessageMarkup } from "/assets/chat/markup.js";
  import { icons } from "../panels/empty-state-icons.js";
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
</script>

<article class="message group pending-message" data-mine="1" data-pending-message={key} data-delivery={$delivery.state}>
  <button type="button" class="author-avatar" data-pending-avatar data-do="mention-profile" data-user={person.id}
    aria-haspopup="dialog" aria-label="View profile for {name}"><Avatar {person} /></button>
  <div class="message-content">
    <div class="message-byline">
      <button type="button" class="author-name" data-pending-author data-do="mention-profile"
        data-user={person.id} aria-haspopup="dialog">{name}</button>
      <time data-time={created}></time>
      {#if !$delivery.actions}<small class="pending-status">{labels[$delivery.state]}</small>{/if}
    </div>
    {#if job.preview}<blockquote data-pending-quote><b>{job.quoteAuthor || ""}</b><span>{job.preview}</span></blockquote>{/if}
    <div class="message-body" data-pending-body use:previewMessageMarkup={job.message.body}></div>
    {#if $delivery.actions}
      <div class="pending-recovery">
        <div class="pending-diagnostic" role="status">
          <span class="pending-symbol" aria-hidden="true">
            {#if $delivery.state === "failed"}
              <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.5"
                stroke-linecap="round" stroke-linejoin="round">
                {#each icons["exclamation-circle"] as path}<path d={path}/>{/each}
              </svg>
            {:else}<i class="icon i-wifi-off"></i>{/if}
          </span>
          <div>
            <strong>{labels[$delivery.state]}</strong>
            {#if $delivery.failure}<p>{$delivery.failure}</p>{/if}
          </div>
        </div>
        <div class="pending-actions" role="group" aria-label="Message delivery actions">
          <button type="button" class="primary" data-do="retry-message"><i class="icon i-rotate-ccw" aria-hidden="true"></i> Retry</button>
          <button type="button" class="secondary" data-do="discard-message"><i class="icon i-trash" aria-hidden="true"></i> Discard</button>
        </div>
      </div>
    {/if}
  </div>
</article>
