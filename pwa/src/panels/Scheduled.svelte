<script>
  import EmptyState from "./EmptyState.svelte";
  import Icon from "./Icon.svelte";
  import { date } from "./presentation.js";
  let { rows, inline = false } = $props();
</script>

{#snippet list()}
  <div class="scheduled-list">
    {#each rows as row (row.id)}
      {@const failed = row.state === "failed"}
      <article class="message scheduled-message" class:schedule-failed={failed}>
        <span class="scheduled-icon" aria-hidden="true"><Icon name={failed ? "circle-dot" : "clock"}/></span>
        <div class="message-content">
          <div class="message-byline">
            {#if !inline}<b>{row.channel}{row.thread_id ? " · Thread reply" : ""}</b>{/if}
            <span class="scheduled-status">{failed ? "Failed to send" : "Scheduled"}</span>
            {#if !failed}<time data-local-time={row.due} data-clock>{date(row.due, true)}</time>{/if}
            <div class="scheduled-actions">
              <button type="button" data-do="edit-scheduled" data-schedule-id={row.id}>Edit</button>
              <button type="button" data-do="cancel-scheduled" data-schedule-id={row.id} data-generation={row.generation}>Cancel</button>
            </div>
          </div>
          {#if failed}<small class="scheduled-failure">Check that the conversation and parent message are still available.</small>{/if}
          <div class="message-body">{#if row.body_html != null}{@html row.body_html}{:else}{row.snippet}…{/if}</div>
        </div>
      </article>
    {:else}
      {#if !inline}<EmptyState icon="calendar-days" message="No messages are scheduled." />{/if}
    {/each}
  </div>
{/snippet}
{#if inline}{@render list()}{:else}
  <div class="wide-page"><header class="panel-heading"><h1 tabindex="-1">Scheduled messages</h1></header>{@render list()}</div>
{/if}
