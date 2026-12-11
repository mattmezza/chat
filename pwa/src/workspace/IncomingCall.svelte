<script>
  import Avatar from "./Avatar.svelte";
  import CallIcon from "./CallIcon.svelte";

  let { call } = $props();
  let popup = $state();
  $effect(() => {
    popup?.showPopover?.();
  });
</script>

<aside class="incoming-call" popover="manual" bind:this={popup} aria-labelledby="incoming-caller">
  <div class="incoming-call-person">
    <div class="incoming-call-avatar">
      <Avatar person={call} />
      <span class="incoming-call-icon"><CallIcon mode={call.mode} /></span>
    </div>
    <div class="incoming-call-description" role="status">
      <span>Incoming {call.mode === "voice" ? "audio" : "video"} call</span>
      <h2 id="incoming-caller">{call.name}</h2>
      <p>{call.group_dm ? "Group chat" : "Direct message"}</p>
    </div>
  </div>
  <div class="incoming-call-actions">
    <button type="button" class="secondary" disabled={call.busy} onclick={() => call.act("ignore")}>Ignore</button>
    <button type="button" class="secondary reject-call" disabled={call.busy} onclick={() => call.act("reject")}>Reject</button>
    <button type="button" class="primary" disabled={call.busy} onclick={() => call.act("accept")}>
      <CallIcon mode={call.mode} /> Accept
    </button>
  </div>
</aside>
