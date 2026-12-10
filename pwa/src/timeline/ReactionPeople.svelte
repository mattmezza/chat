<script>
  let { page } = $props();
</script>

<ul class="reaction-people-list">
  {#each page.people as name}<li>{name}</li>
  {:else}<li>No reactions yet.</li>{/each}
</ul>
{#if page.after}
  <button type="button" class="text-button" data-reaction-after={page.after}>Show more</button>
{/if}
