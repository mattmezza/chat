<script>
  import { onMount, untrack } from "svelte";
  import Icon from "./Icon.svelte";
  import EmptyState from "./EmptyState.svelte";
  import { date } from "./presentation.js";
  let { read, base, view, initial = "", data, setUrl, jump, toast } = $props();
  let q = $state(untrack(() => initial));
  let rows = $state(untrack(() => data?.messages || []));
  let next = $state(untrack(() => rows.length === 40 ? rows.at(-1).id : 0));
  let busy = $state(false);
  let pending, timer;
  let field = $state();
  let search = $derived(view === "search");

  async function load(before = 0, updateUrl = true) {
    clearTimeout(timer);
    pending?.abort();
    const request = new AbortController();
    pending = request;
    busy = true;
    const needle = q.trim();
    if (search && !before && updateUrl) setUrl(false, { q: needle });
    try {
      const result = await read(base + "/insights/" + view, { q: needle, before }, request.signal);
      if (request.signal.aborted || (search && q.trim() !== needle)) return;
      rows = before ? [...rows, ...result.messages] : result.messages;
      next = result.messages.length === 40 ? result.messages.at(-1).id : 0;
    } catch (reason) {
      if (!request.signal.aborted) toast(reason.message);
    } finally {
      if (pending === request) busy = false;
    }
  }

  function queueSearch() {
    pending?.abort();
    clearTimeout(timer);
    timer = setTimeout(load, 170);
  }

  function applyFilter(filter) {
    q = (q.trim() ? q.trim() + " " : "") + filter;
    field.focus();
    queueSearch();
  }

  onMount(() => {
    if (view === "search") void load(0, false);
    return () => { clearTimeout(timer); pending?.abort(); };
  });
</script>

{#snippet results()}
  <div id={search ? "search-result" : "result-feed"} class:data-box={view === "saved" && rows.length > 0} class:feature-list={view !== "saved"} class:saved-empty={view === "saved" && !rows.length} aria-live="polite" aria-busy={busy ? "true" : undefined}>
    {#each rows as row (row.id)}
      <button type="button" class="result-row" data-result={row.id} data-chat={row.channel_id} data-thread={row.thread_id || 0} onclick={() => jump(row)}>
        {#if search}<span class="directory-channel-icon"><Icon name="messages-square"/></span>
        {:else}<Icon name="messages-square"/>{/if}
        <span><b>{row.author}</b> <small>#{row.channel} · <time data-local-time={row.created}>{date(row.created)}</time></small>
          <span class="result-body">{row.body || "Attachment"}</span></span>
      </button>
    {:else}
      {#if view === "saved"}
        <EmptyState icon="bookmark" title="No saved messages yet" message="Choose “Save message” from a message’s menu to keep it here." />
      {:else if busy}
        <p class="form-caption">Searching…</p>
      {:else}
        <EmptyState icon="magnifying-glass" title={q.trim() ? "No matching messages." : undefined}
          message={q.trim() ? "Try different words or remove a filter." : "Enter a word or phrase to search conversations you can access."} />
      {/if}
    {/each}
    {#if next}<button type="button" class="secondary" data-more={next} disabled={busy} onclick={() => load(next)}>{search ? "More results" : "Load more"}</button>{/if}
  </div>
{/snippet}

<div class="wide-page" class:search-page={search} class:saved-page={view === "saved"}>
  <div class="page-head"><h1 tabindex="-1">{search ? "Search messages" : "Saved messages"}</h1></div>
  {#if search}
    <div class="directory-card">
      <form class="search-page-form" onsubmit={(event) => { event.preventDefault(); void load(); }}>
        <label class="dialog-search"><Icon name="search"/><input type="search" aria-label="Search query" placeholder="Search this workspace…"
          maxlength="240" bind:value={q} bind:this={field} oninput={queueSearch}/></label><button class="primary">Search</button>
      </form>
      <div class="search-filters" role="group" aria-label="Search filters">
        {#each ["from:", "in:", "after:", "before:", "has:file", "is:saved", "is:thread"] as filter}
          <button type="button" data-search-filter={filter} onclick={() => applyFilter(filter)}>{filter}</button>
        {/each}
      </div>
      {@render results()}
    </div>
  {:else}
    {@render results()}
  {/if}
</div>
