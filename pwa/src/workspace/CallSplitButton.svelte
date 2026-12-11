<script>
  import CallIcon from "./CallIcon.svelte";

  let { mode, online } = $props();
  const otherMode = $derived(mode === "voice" ? "video" : "voice");
  const label = (value) => value === "voice" ? "Start audio call" : "Start video call";
  let open = $state(false);
  let group, trigger;

  $effect(() => {
    if (!online) open = false;
  });

  function dismiss(event) {
    if (open && !group.contains(event.target)) open = false;
  }

  function escape(event) {
    if (!open || event.key !== "Escape") return;
    event.preventDefault();
    event.stopPropagation();
    open = false;
    trigger.focus();
  }
</script>

<svelte:window onpointerdown={dismiss} onfocusin={dismiss} onkeydowncapture={escape} />

<div class="call-split" role="group" aria-label="Start a call" bind:this={group}>
  <button class="call-button call-main" type="button" data-do="start-call" data-mode={mode}
    disabled={!online} aria-label={label(mode)} title={online ? label(mode) : "Calls are unavailable offline"}
    onclick={() => open = false}><CallIcon {mode} /></button>
  <button class="call-button call-options-trigger" type="button" disabled={!online} aria-label="Call options"
    title={online ? "Call options" : "Calls are unavailable offline"} aria-controls="call-options"
    aria-expanded={open && online} bind:this={trigger} onclick={() => open = !open}>
    <i class="icon i-chevron-down" aria-hidden="true"></i>
  </button>
  <div class="pop-menu align-right call-options" id="call-options" hidden={!open || !online} inert={!open || !online}>
    <button type="button" data-do="start-call" data-mode={otherMode} disabled={!online}
      onclick={() => { open = false; trigger.focus(); }}><CallIcon mode={otherMode} />{label(otherMode)}</button>
  </div>
</div>
