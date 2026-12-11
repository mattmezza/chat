<script>
  import EmptyState from "./EmptyState.svelte";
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
  let canLeave = $derived(!dm && !archived && !locked && channel.joined);
  let canArchive = $derived(!dm && manage && !archived && !locked);
  let canDelete = $derived(!dm && manage && archived && data.can_admin);
  let canMakePrivate = $derived(!dm && !privateChannel && !archived && !locked && data.can_admin);
  let icon = $derived(dm ? "messages-square" : privateChannel ? "lock" : "hash");
  let kind = $derived(dm ? channel.group_dm ? "Group message" : "Direct message" : privateChannel ? "Private channel" : "Public channel");
</script>

{#snippet link(symbol, label, action)}
  <button type="button" class="drawer-link" data-do={action}><Icon name={symbol}/><span>{label}</span><Icon name="chevron-right"/></button>
{/snippet}

{#snippet conversationAction(symbol, label, action, dialog = true)}
  <button type="button" class="conversation-action" data-do={action} aria-haspopup={dialog ? "dialog" : undefined}>
    <Icon name={symbol}/><span>{label}</span>
  </button>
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
    <EmptyState compact icon="users" message="No members yet." />
  {/each}
  {#if manage && !dm}
    {@render link("users", "Manage members", "channel-members")}
  {:else if !dm && !privateChannel && !guest && !channel.joined && !archived}
    {@render link("plus", "Join channel", "join-channel")}
  {:else if count > members.length}
    {@render link("users", "View members", "channel-members")}
  {/if}
</section>
<section class="drawer-block conversation-settings" aria-labelledby="conversation-settings-title">
  <h3 id="conversation-settings-title">Conversation</h3>
  <div class="conversation-shortcuts">
    {#if !archived && channel.joined}{@render conversationAction("folder-open", "Move to section", "move-channel")}{/if}
    {@render conversationAction("circle-check", "Mark as read", "mark-read", false)}
  </div>
  {#if manage || data.can_convert || canMakePrivate}
    <div class="conversation-settings-list">
      {#if manage && !dm}{@render conversationAction("square-pen", "Edit channel", "edit-channel")}{/if}
      {#if canMakePrivate}{@render conversationAction("lock", "Make channel private", "make-channel-private")}{/if}
      {#if data.can_convert}{@render conversationAction("lock", "Convert to private channel", "convert-dm")}{/if}
      {#if !dm && manage && archived}{@render conversationAction("rotate-ccw", "Restore channel", "restore-chat")}{/if}
      {#if manage}
        {@render conversationAction("chart-no-axes-column", "Channel insights", "channel-analytics", false)}
        <a class="conversation-action" href={base + "/export"}><Icon name="download"/><span>Export conversation</span></a>
      {/if}
    </div>
  {/if}
  {#if dm || canArchive || canLeave || canDelete}
    <div class="conversation-settings-list conversation-exits">
      {#if dm}{@render conversationAction("x", "Close direct message", "hide-chat")}{/if}
      {#if canArchive}{@render conversationAction("folder-open", "Archive channel", "archive-chat")}{/if}
      {#if canLeave}{@render conversationAction("log-out", "Leave channel", "leave-channel")}{/if}
      {#if canDelete}{@render conversationAction("trash", "Delete channel", "delete-chat")}{/if}
    </div>
  {/if}
</section>
{#if recordings.length}
  <section class="drawer-block">
    <h3>Meeting recordings</h3>
    {#each recordings as file (file.id)}
      <a class="drawer-link" href={'/files/' + file.public_id} target="_blank" rel="noopener"><Icon name="video"/><span>{file.name}</span><Icon name="external-link"/></a>
    {/each}
  </section>
{/if}
