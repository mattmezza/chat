<script>
  let { label, skeleton } = $props();
</script>

{#if skeleton}
  <div data-pending-placeholder>
    <div class="loading-skeleton timeline-skeleton" aria-hidden="true">
      <div><span></span><span></span><span></span></div><div><span></span><span></span><span></span></div><div><span></span><span></span><span></span></div>
    </div>
    <span class="sr-only" role="status">{label}</span>
  </div>
{:else}
  <div class="loading-status" data-pending-placeholder role="status">
    <span class="loading-spinner" aria-hidden="true"></span><span data-loading-label>{label}</span>
  </div>
{/if}
