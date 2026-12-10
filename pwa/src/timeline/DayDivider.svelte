<script>
  let { day, preview = false } = $props();

  function label(timestamp) {
    const now = new Date();
    const yesterday = new Date();
    yesterday.setDate(yesterday.getDate() - 1);
    const date = new Date(Number(timestamp) * 1000);
    if (date.toDateString() === now.toDateString()) return "Today";
    if (date.toDateString() === yesterday.toDateString()) return "Yesterday";
    return date.toLocaleDateString(undefined, {
      weekday: "long", month: "short", day: "numeric",
      year: date.getFullYear() !== now.getFullYear() ? "numeric" : undefined,
    });
  }
</script>

<div class="date-rule">
  {#if preview}<span>{label(day)}</span>
  {:else}<button type="button" data-do="jump-date" title="Jump to date" data-day={day}>{label(day)}</button>{/if}
</div>
