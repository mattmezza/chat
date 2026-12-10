<script>
  import Icon from "./Icon.svelte";
  let { title, children, submit, label, className = "" } = $props();
  let busy = $state(false);
  let error = $state("");
  async function save(event) {
    event.preventDefault();
    const form = event.currentTarget;
    if (busy) return;
    busy = true;
    error = "";
    try {
      if (await submit(new FormData(form)) !== false && form.isConnected) form.closest("dialog").close();
    } catch (reason) {
      error = reason.message;
    } finally {
      busy = false;
    }
  }
</script>

<div class="dialog-head"><h2>{title}</h2><button type="button" class="icon-button" data-close-dialog aria-label="Close"><Icon name="x"/></button></div>
<div class="dialog-content">
  {#if submit}
    <form class={className} onsubmit={save}>
      {@render children?.()}
      <p class="form-error" role="alert" hidden={!error}>{error}</p>
      <div class="dialog-buttons">
        <button type="button" class="secondary" data-close-dialog>Cancel</button>
        <button type="submit" class="primary" disabled={busy} aria-busy={busy ? "true" : undefined}>{label}</button>
      </div>
    </form>
  {:else}
    {@render children?.()}
  {/if}
</div>
