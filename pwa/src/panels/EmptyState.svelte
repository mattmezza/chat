<script>
  import { icons } from "./empty-state-icons.js";

  let { icon, title, message, heading = "h2", compact = false, class: extra = "", hidden = false, role } = $props();
</script>

<div class="empty-state {extra}" class:compact {hidden} {role}>
  <span class="empty-state-icon" aria-hidden="true">
    <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.5"
      stroke-linecap="round" stroke-linejoin="round">
      {#each icons[icon] as path}<path d={path}/>{/each}
    </svg>
  </span>
  {#if title}<svelte:element this={heading} class="empty-state-title">{title}</svelte:element>{/if}
  {#if message}<p>{message}</p>{/if}
</div>
