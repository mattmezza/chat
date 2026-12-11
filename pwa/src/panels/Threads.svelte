<script>
  import EmptyState from "./EmptyState.svelte";
  import Icon from "./Icon.svelte";
  import { conversation, date, modified } from "./presentation.js";

  let { data, filters, key, load, jump, mark, toast } = $props();
  let marking = $state(0);

  function open(event, row) {
    if (modified(event)) return;
    event.preventDefault();
    void jump(row);
  }

  async function markRead(row) {
    marking = row.id;
    try {
      await mark(row);
      await load(filters, { history: false });
    } catch (error) { toast(error.message); }
    finally { marking = 0; }
  }
</script>

<section class="wide-page threads-page">
  <header class="page-head"><h1 tabindex="-1">Threads</h1></header>
  <div class="directory-card">
    <div class="feature-filter" role="group" aria-label="Thread read status">
      {#each [["", "All threads"], ["unread", "Unread"], ["read", "Read"]] as [filter, label] (filter)}
        <button type="button" class="secondary" aria-pressed={filters.filter === filter}
          onclick={() => load({ filter })}>{label}</button>
      {/each}
    </div>
    <div id="result-feed" class="feature-list">
      {#each data.messages as row (row.id)}
        <article class="thread-row" class:unread={row.unread}>
          <a class="result-row" href={conversation(key, row.kind, row.channel_id, row.slug) + '?m=' + row.latest_reply + '&t=' + row.id}
            data-result={row.id} data-chat={row.channel_id} data-thread={row.id} onclick={(event) => open(event, row)}>
            <span class="directory-channel-icon"><Icon name="messages-square"/></span>
            <span><b>{row.author}</b> <small>{row.kind === "dm" ? row.channel : "#" + row.channel} ·
              <time data-local-time={row.last_reply_at} data-clock>{date(row.last_reply_at, true)}</time> · {row.replies} {row.replies === 1 ? "reply" : "replies"}
              {#if row.unread} · <strong class="thread-unread-label">Unread</strong>{/if}</small>
              <span class="result-body">{row.body || "Attachment"}</span></span>
          </a>
          {#if row.unread}<button type="button" class="icon-button" disabled={marking !== 0}
            aria-label="Mark thread as read" title="Mark thread as read" onclick={() => markRead(row)}><Icon name="check"/></button>{/if}
        </article>
      {:else}
        <EmptyState icon="chat-bubble-left-right" message={filters.filter === "unread" ? "No unread threads." : filters.filter === "read" ? "No read threads." : "Threads appear here after someone replies."} />
      {/each}
    </div>
    {#if data.previous || data.next || ((filters.before || filters.after) && !data.messages.length)}
      <nav class="directory-pagination" aria-label="Threads pages">
        {#if data.previous}<button type="button" class="secondary"
          onclick={() => load({ filter: filters.filter, after: data.previous, through: data.through })}>Previous page</button>{/if}
        {#if data.next}<button type="button" class="secondary"
          onclick={() => load({ filter: filters.filter, before: data.next, through: data.through })}>Next page</button>{/if}
        {#if !data.messages.length}<button type="button" class="secondary" onclick={() => load({ filter: filters.filter })}>First page</button>{/if}
      </nav>
    {/if}
  </div>
</section>
