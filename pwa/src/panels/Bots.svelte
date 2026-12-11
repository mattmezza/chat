<script>
  import EmptyState from "./EmptyState.svelte";
  import Icon from "./Icon.svelte";
  import { modified } from "./presentation.js";
  let { data, key, id, after, show, action } = $props();
  let busy = $state(false);
  function navigate(event, selection) {
    if (modified(event)) return;
    event.preventDefault();
    void show(selection, after);
  }
  async function grant(event) {
    event.preventDefault();
    busy = true;
    try { await action("grant", id, +new FormData(event.currentTarget).get("channel")); }
    finally { busy = false; }
  }
</script>

<section class="wide-page bots-page">
  {#if !id}
    <a href={'/app/' + key + '/settings/apps'} class="profile-directory-link" data-do="workspace-integrations"><Icon name="arrow-left"/> Integrations</a>
    <header class="panel-heading"><h1 tabindex="-1">Workspace bots</h1>
      <button type="button" class="primary" data-bot-action="new" onclick={() => action("new")}><Icon name="plus"/> Create bot</button>
    </header>
    <div class="feature-list">
      {#each data.bots as bot (bot.id)}
        <article class="feature-row"><span class="directory-channel-icon"><Icon name="circle-dot"/></span><div class="bot-name">
          <strong>{bot.name}</strong><small>{bot.enabled ? "Enabled" : "Disabled"}</small></div>
          <a class="secondary" href={'/app/' + key + '/settings/bots?bot=' + bot.id + (after ? '&after=' + after : '')}
            data-bot-select={bot.id} onclick={(event) => navigate(event, bot.id)}>Manage</a>
        </article>
      {:else}<EmptyState icon="cpu-chip" message="No bots on this page." />{/each}
      {#if after}<button type="button" class="secondary" data-bot-after="0" onclick={() => show(0, 0)}>First page</button>{/if}
      {#if data.bots.length === 100}<button type="button" class="secondary" data-bot-after={data.bots[99].id} onclick={() => show(0, data.bots[99].id)}>Next page</button>{/if}
    </div>
  {:else}
    <a href={'/app/' + key + '/settings/bots' + (after ? '?after=' + after : '')} class="profile-directory-link" data-bot-select="0"
      onclick={(event) => navigate(event, 0)}><Icon name="arrow-left"/> Workspace bots</a>
    <header class="panel-heading"><h1 tabindex="-1">{data.selected.name}</h1></header>
    <section class="preference-card bot-detail"><h2>Bot token</h2>
      <p>{data.selected.enabled ? "Enabled. The token can read and send messages in the channels below." : "Disabled. Create a new token to restore access."}</p>
      <div class="bot-actions">
        <button type="button" class="secondary" data-bot-action="rotate" data-bot-id={id} onclick={() => action("rotate", id)}>{data.selected.enabled ? "Rotate token" : "Create new token"}</button>
        {#if data.selected.enabled}<button type="button" class="danger-button" data-bot-action="disable" data-bot-id={id} onclick={() => action("disable", id)}>Disable token</button>{/if}
      </div>
    </section>
    <section class="preference-card bot-detail"><h2>Channel access</h2>
      {#if data.channels?.length}
        <form class="bot-grant form-stack" data-bot-form="grant" data-bot-id={id} onsubmit={grant}>
          <label>Channel<select name="channel" aria-label="Channel" required><option value="">Choose a channel</option>
            {#each data.channels as channel (channel.id)}<option value={channel.id}>#{channel.name}</option>{/each}
          </select></label><button class="primary" disabled={busy}>Grant access</button>
        </form>
      {:else}<EmptyState compact icon="hashtag" message="No additional channels available to grant." />{/if}
      <div class="feature-list">
        {#each data.grants as channel (channel.channel)}
          <article class="feature-row"><strong>#{channel.name}</strong>
            <button type="button" class="secondary" data-bot-action="revoke" data-bot-id={id} data-bot-channel={channel.channel}
              onclick={() => action("revoke", id, channel.channel)}>Revoke</button></article>
        {:else}<EmptyState compact icon="hashtag" message="No channels granted." />{/each}
      </div>
    </section>
  {/if}
</section>
