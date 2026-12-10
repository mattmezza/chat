<script>
  let { workspace } = $props();
  const initials = $derived((workspace?.name || "").split(/[ \t]+/).filter(Boolean).slice(0, 2)
    .map((word) => [...word][0].replace(/[a-z]/, (letter) => letter.toUpperCase())).join("") || "·");
</script>

<span class="workspace-icon" aria-hidden="true">
  {#if workspace?.icon_version}
    <img src="/w/{workspace.id}/icon?v={workspace.icon_version}" alt="" width="48" height="48">
  {:else}{initials}{/if}
</span>
