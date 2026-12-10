<script>
  import DialogFrame from "./DialogFrame.svelte";
  import Icon from "./Icon.svelte";
  let { title, message, label, value, link } = $props();
  let field;
  let shown = $state();
  let copied = $state("");
  let fallback = $state(false);
  async function copy(text) {
    fallback = false;
    try {
      await navigator.clipboard.writeText(text);
      copied = text;
    } catch {
      shown = text;
      fallback = true;
      field.value = text;
      field.select();
    }
  }
</script>

<DialogFrame {title}>
  <div class="secret-fields">
    <p>{message}</p>
    <label><span>{shown === link && link ? "Invitation link" : label}</span><input readonly data-focus value={shown ?? value} bind:this={field}/></label>
    <p hidden={!fallback} class="form-error" role="alert">Copy the selected text with your keyboard or device menu.</p>
    <div class="dialog-buttons">
      {#if link}<button type="button" class="secondary" data-copy-secret-link onclick={() => copy(link)}>{copied === link ? "Copied!" : "Copy link"}</button>{/if}
      <button type="button" class="primary" data-copy-secret onclick={() => copy(value)}><Icon name={copied === value ? "check" : "link"}/>
        <span aria-live="polite">{copied === value ? "Copied!" : link ? "Copy code" : "Copy"}</span></button>
    </div>
  </div>
</DialogFrame>
