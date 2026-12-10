<script>
  import Icon from "./Icon.svelte";
  import Avatar from "../workspace/Avatar.svelte";
  import { alternate, name, presence } from "./presentation.js";
  let { data, base } = $props();
  let { channel, members = [], recordings = [], member_count: count } = $derived(data);
  let dm = $derived(channel.kind === "dm");
  let privateChannel = $derived(channel.kind === "private");
  let locked = $derived(channel.auto_join === 1);
  let archived = $derived(Boolean(channel.archived));
  let manage = $derived(Boolean(data.can_manage));
  let guest = $derived(data.role === "guest");
  let icon = $derived(dm ? "messages-square" : privateChannel ? "lock" : "hash");
  let kind = $derived(dm ? channel.group_dm ? "Group message" : "Direct message" : privateChannel ? "Private channel" : "Public channel");
</script>

{#snippet link(symbol, label, action, href = "")}
  {#if href}
    <a class="drawer-link" {href}><Icon name={symbol}/><span>{label}</span><Icon name="chevron-right"/></a>
  {:else}
    <button type="button" class="drawer-link" data-do={action}><Icon name={symbol}/><span>{label}</span><Icon name="chevron-right"/></button>
  {/if}
{/snippet}

<div class="drawer-cover">
  <span class="channel-badge"><Icon name={icon}/></span>
  <h3>{dm ? "" : "#"}{channel.name}</h3>
  <p>{dm ? !channel.group_dm && channel.alternate_name ? '(' + channel.alternate_name + ')' : '' : channel.topic || "No description has been added."}</p>
  <div class="drawer-meta"><Icon name={dm ? icon : privateChannel ? "lock" : "globe"}/> {kind}</div>
</div>
<section class="drawer-block">
  <h3>Members <small>{count}</small></h3>
  {#each members as person (person.id)}
    {@const label = alternate(person, data.show_display)}
    <a class="drawer-user" href={'/app/' + data.workspace_key + '/profile/' + person.profile_key} data-do="mention-profile" aria-haspopup="dialog" data-user={person.id}>
      <Avatar {person} presence={presence(person)}/><b>{name(person,data.show_display)}{#if label}{" "}<span class="alternate-name">({label})</span>{/if}{person.id === data.viewer ? ' (you)' : ''}</b>
      <small>{person.manager ? "Manager" : person.role === "guest" ? "Guest" : ""}</small>
    </a>
  {:else}
    <p class="form-caption">No members yet.</p>
  {/each}
  {#if manage && !dm}
    {@render link("users", "Manage members", "channel-members")}
  {:else if !dm && !privateChannel && !guest && !channel.joined && !archived}
    {@render link("plus", "Join channel", "join-channel")}
  {:else if count > members.length}
    {@render link("users", "View members", "channel-members")}
  {/if}
</section>
<section class="drawer-block">
  <h3>Conversation</h3>
  {#if !archived && channel.joined}{@render link("folder-open", "Move to section", "move-channel")}{/if}
  {@render link("check", "Mark conversation as read", "mark-read")}
  {#if dm}
    {@render link("x", "Close direct message", "hide-chat")}
  {:else if manage && archived}
    {@render link("rotate-ccw", "Restore channel", "restore-chat")}
    {#if data.can_admin}{@render link("trash", "Delete channel", "delete-chat")}{/if}
  {:else if manage && !locked}
    {@render link("folder-open", "Archive channel", "archive-chat")}
  {/if}
  {#if !dm && !archived && !locked && channel.joined}{@render link("x", "Leave channel", "leave-channel")}{/if}
  {#if !dm && !privateChannel && !archived && !locked && data.can_admin}{@render link("lock", "Make channel private", "make-channel-private")}{/if}
  {#if manage}
    {@render link("chart-no-axes-column", "Channel insights", "channel-analytics")}
    {@render link("download", "Export conversation", "", base + "/export")}
  {/if}
  {#if data.can_convert}{@render link("lock", "Convert to private channel", "convert-dm")}{/if}
  {#if manage && !dm}{@render link("square-pen", "Edit channel", "edit-channel")}{/if}
</section>
{#if recordings.length}
  <section class="drawer-block">
    <h3>Meeting recordings</h3>
    {#each recordings as file (file.id)}
      <a class="drawer-link" href={'/files/' + file.public_id} target="_blank" rel="noopener"><Icon name="video"/><span>{file.name}</span><Icon name="external-link"/></a>
    {/each}
  </section>
{/if}
