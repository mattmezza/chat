<script>
  let { choices } = $props();
</script>

{#each choices as choice (choice.token)}
  <button type="button" data-mention={choice.token}><b>{choice.label}</b>{#if choice.detail}<span>{choice.detail}</span>{/if}</button>
{/each}
