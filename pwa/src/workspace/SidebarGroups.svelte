<script>
  import ConversationBadge from "./ConversationBadge.svelte";
  import { screenLocation } from "../navigation.js";
  import { unreadLabel } from "./presentation.js";
  let { data, workspace, active, now, collapsed } = $props();
  const directLimit = 8;
  let expandedWorkspace = $state();
  const expanded = $derived(expandedWorkspace === workspace?.id);
  const sections = $derived.by(() => {
    const orders = Object.fromEntries((data?.sidebar_orders || []).map((order) => [order.section, order]));
    const groups = (data?.sections || []).map((section) =>
      ({ ...section, key: `custom-${section.id}`, custom: true, channels: [] }));
    const byId = new Map(groups.map((group) => [group.id, group]));
    const channels = { name: "Channels", key: "channels", channels: [], ...orders.channels };
    const direct = { name: "Direct messages", key: "direct", channels: [], ...orders.direct };
    const placements = new Map((data?.placements || []).map((row) => [row.channel_id, row.section_id]));
    for (const channel of data?.channels || []) {
      if (!channel.joined || channel.pinnedConversation) continue;
      const group = byId.get(placements.get(channel.id)) || (channel.kind === "dm" ? direct : channels);
      group.channels.push(channel);
    }
    direct.channels.sort((a, b) => b.activity_at - a.activity_at || b.latest - a.latest || b.id - a.id);
    return [...groups, channels, direct];
  });

  function ordered(section) {
    const visible = section.key === "direct" && !expanded ? section.channels.slice(0, directLimit) : section.channels;
    if (!section.unread_first && (!section.sort || section.sort === "default")) return visible;
    return [...visible].sort((a, b) => {
      if (section.unread_first && Boolean(a.unread) !== Boolean(b.unread))
        return Number(Boolean(b.unread)) - Number(Boolean(a.unread));
      const aName = a.name.replace(/[A-Z]/g, (letter) => letter.toLowerCase());
      const bName = b.name.replace(/[A-Z]/g, (letter) => letter.toLowerCase());
      const byName = Number(aName > bName) - Number(aName < bName);
      const byActivity = a.activity_at - b.activity_at;
      const result = { alphabetical: byName, recent: -byActivity, oldest: byActivity }[section.sort];
      return result || a.id - b.id;
    });
  }
</script>

{#snippet link(channel, contact)}
  {@const status = channel.kind === "dm" && !channel.group_dm && channel.status_emoji &&
    (!channel.status_until || channel.status_until > now)}
  <a href={screenLocation(workspace.url_key, "chat", channel, {})} class="side-row"
    class:unread={Boolean(channel.unread)} class:on={channel.id === active}
    aria-current={channel.id === active ? "page" : undefined} data-channel={channel.id}>
    {#if contact}<span class="side-contact-space" aria-hidden="true"></span>
    {:else}<ConversationBadge {channel} {now} />{/if}
    <span class="side-label" title={contact ? channel.alternate_name || undefined : undefined}>{channel.name}</span>
    {#if status}<span class="side-status" title={channel.status_text}>{channel.status_emoji}</span>{/if}
    {#if channel.unread}<span class="count">{unreadLabel(channel.unread)}</span>{/if}
  </a>
{/snippet}

<div class="sidebar-groups" id="sidebar-groups" aria-busy={!data ? "true" : undefined}>
  {#if !data}
    <div class="loading-skeleton sidebar-skeleton" aria-hidden="true"><span></span><span></span><span></span><span></span><span></span></div>
    <span class="sr-only" role="status">Loading conversations…</span>
  {:else if workspace}
    {#each sections as section (section.key)}
      {@const hidden = collapsed.has(section.key)}
      <section class="side-section">
        <div class="side-heading">
          <button type="button" class="section-toggle icon-button" data-collapse={section.key}
            aria-controls="list-{section.key}" aria-expanded={!hidden} aria-label="Toggle {section.name}">
            <i class="icon i-chevron-{hidden ? 'right' : 'down'}" aria-hidden="true"></i>
          </button>
          <button type="button" class="section-name" data-do="section-menu" data-section={section.key} aria-haspopup="dialog"
            aria-label={section.custom ? undefined : section.key === "direct" ? "Direct message section options" : "Channel section options"}>{section.name}</button>
          {#if section.key === "direct" || (section.key === "channels" && data.role !== "guest")}
            <button type="button" class="icon-button" data-do={section.key === "direct" ? "dms" : "new-channel"}
              aria-label={section.key === "direct" ? "New direct message" : "Create channel"}><i class="icon i-plus" aria-hidden="true"></i></button>
          {/if}
        </div>
        <div id="list-{section.key}" {hidden}>
          {#each ordered(section) as channel (channel.id)}
            {@const contact = channel.kind === "dm" && !channel.group_dm && channel.avatar_user}
            {#if contact}
              <div class="side-contact-row">
                {@render link(channel, contact)}
                <button type="button" class="side-contact" data-do="mention-profile" aria-haspopup="dialog"
                  data-user={contact} aria-label="View profile for {channel.name}"><ConversationBadge {channel} {now} /></button>
              </div>
            {:else}{@render link(channel, contact)}{/if}
          {:else}
            {#if section.custom}<small class="loading-label">Move a channel here from its details.</small>{/if}
          {/each}
          {#if section.key === "direct" && section.channels.length > directLimit}
            <button class="side-add" type="button" aria-expanded={expanded} aria-controls="list-direct"
              onclick={() => expandedWorkspace = expanded ? undefined : workspace.id}>
              <i class="icon i-chevron-{expanded ? 'up' : 'down'}" aria-hidden="true"></i>{expanded ? "Show less" : "Show more"}
            </button>
          {/if}
        </div>
      </section>
    {/each}
    <button type="button" class="side-add" data-do="new-section"><i class="icon i-plus" aria-hidden="true"></i> Create section</button>
  {/if}
</div>
