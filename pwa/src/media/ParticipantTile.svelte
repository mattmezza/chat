<script>
  import Avatar from "../workspace/Avatar.svelte";
  let { peer, user, self, removable, view } = $props();
</script>

<div class="meeting-tile" data-peer={peer} data-connection={$view.connection}>
  <Avatar person={user} />
  <video autoplay playsinline muted={self} hidden={!$view.camera}></video>
  <span class="label">{user.name}{self ? " (you)" : ""}</span>
  {#if removable}
    <button type="button" class="icon-button meeting-remove" data-call="remove" data-user={user.id}
      aria-label="Remove {user.name} from call">Remove</button>
  {/if}
</div>
