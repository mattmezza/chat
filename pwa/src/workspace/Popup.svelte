<script>
  let { title, intro, content, label, submit, onSuccess } = $props();
  let error = $state("");
  let pending = $state(false);

  function insertContent(node) {
    if (content) node.prepend(content);
  }

  async function send(event) {
    event.preventDefault();
    if (pending) return;
    const form = event.currentTarget;
    pending = true;
    error = "";
    try {
      if ((await submit(new FormData(form))) !== false && form.isConnected) onSuccess();
    } catch (problem) {
      error = problem.message;
    } finally {
      pending = false;
    }
  }
</script>

<div class="dialog-head">
  {#if intro}
    <span class="dialog-intro-icon" aria-hidden="true"><i class="icon i-{intro.icon}"></i></span>
    <div class="dialog-intro">
      <h2 tabindex="-1" data-focus={intro.focusHeading ? "" : undefined}>{title}</h2>
      <p>{intro.description}</p>
    </div>
  {:else}
    <h2>{title}</h2>
  {/if}
  <button type="button" class="icon-button" data-close-dialog aria-label="Close"><i class="icon i-x" aria-hidden="true"></i></button>
</div>
{#if submit}
  <div class="dialog-content">
    <form use:insertContent onsubmit={send}>
      <p class="form-error" role="alert" hidden={!error}>{error}</p>
      <div class="dialog-buttons">
        <button type="button" class="secondary" data-close-dialog>Cancel</button>
        <button type="submit" class="primary" disabled={pending} aria-busy={pending ? "true" : undefined}>{label}</button>
      </div>
    </form>
  </div>
{:else}
  <div class="dialog-content" use:insertContent></div>
{/if}
