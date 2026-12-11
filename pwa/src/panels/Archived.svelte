<script>
  import EmptyState from "./EmptyState.svelte";
  import { untrack } from "svelte";
  let { initial, load, open, toast } = $props();
  let rows = $state(untrack(() => initial.rows));
  let next = $state(untrack(() => initial.next));
  let busy = $state(false);
  async function more() {
    busy = true;
    try {
      const data = await load(next);
      rows = [...rows, ...data.rows];
      next = data.next;
    } catch (error) { toast(error.message); }
    finally { busy = false; }
  }
</script>
<div class="wide-page">
  <div class="page-head"><h1 tabindex="-1">Archived conversations</h1></div>
  <div class="feature-list">
    {#each rows as row (row.id)}
      {@const dm = row.kind === "dm"}
      <article class="feature-row"><div><strong>{row.name}</strong><small>{dm ? "Closed direct message" : "Archived channel"}</small></div>
        <button type="button" class="secondary" data-archived-open={row.id} data-reopen-dm={dm ? "" : undefined}
          onclick={() => open(row)}>{dm ? "Reopen" : "Open"}</button></article>
    {:else}<EmptyState icon="archive-box" message="No archived channels or closed direct messages." />{/each}
    {#if next}<button type="button" class="secondary" data-archive-after={next} disabled={busy} onclick={more}>Load more</button>{/if}
  </div>
</div>
