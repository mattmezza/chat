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
      <article class="scheduled-card" class:schedule-failed={failed}>
        <div class="scheduled-card-head"><span class="scheduled-icon" aria-hidden="true"><Icon name={failed ? "circle-dot" : "clock"}/></span>
          <div><strong>{inline ? failed ? "Failed to send" : "Scheduled message" : row.channel + (row.thread_id ? " · Thread reply" : "")}</strong>
            {#if failed}<small>Could not send. Check that the conversation and parent message are still available.</small>
            {:else}<small>Sends <time data-local-time={row.due} data-clock>{date(row.due, true)}</time></small>{/if}
          </div>
        </div>
        <div class="message-body scheduled-body">{#if row.body_html != null}{@html row.body_html}{:else}{row.snippet}…{/if}</div>
        <div class="scheduled-actions">
          <button type="button" class="secondary" data-do="edit-scheduled" data-schedule-id={row.id}>Edit or reschedule</button>
          <button type="button" class="secondary" data-do="cancel-scheduled" data-schedule-id={row.id} data-generation={row.generation}>Cancel</button>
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
