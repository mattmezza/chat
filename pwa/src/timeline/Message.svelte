<script>
  import Actions from './Actions.svelte';
  import Attachments from './Attachments.svelte';

  let { message: m, page, preview = false } = $props();
  const call = $derived(m.system_event === 'call_started');
  const conversion = $derived(m.system_event === 'dm_converted');
  const recording = $derived(m.system_event === 'call_recording');
  const channelNotice = $derived(['channel_renamed', 'channel_description_changed'].includes(m.system_event));
  const system = $derived(call || conversion || recording || channelNotice || Boolean(m.deleted_at));
  const contact = $derived(!system && m.user_id && m.workspace_member);
  const active = $derived(call && m.call_room && m.call_ready && !m.call_ended && m.pinnable);
  const voice = $derived(m.call_mode === 'voice' || m.body === 'Voice call started');
  const colours = ['lavender', 'pink', 'violet', 'teal', 'peach', 'blue', 'green'];
  function duration(seconds) {
    if (seconds < 60) return 'Less than a minute';
    const minutes = Math.floor(seconds / 60);
    return minutes < 60 ? minutes + ' min' : Math.floor(minutes / 60) + ' hr ' + minutes % 60 + ' min';
  }
</script>

{#snippet avatar()}
  <span class="avatar-wrap"><span class={'avatar ' + (colours.includes(m.color) ? m.color : 'lavender')} title={m.name}>
    {#if m.avatar_version && m.avatar_user}
      <img src={(m.profile_ws ? '/w/' + m.profile_ws : '') + '/avatars/' + m.avatar_user + '?v=' + m.avatar_version} alt="" loading="lazy">
    {:else}{m.initials || '?'}{/if}
  </span></span>
{/snippet}

<article class="message" class:group={!call} class:system-message={system} class:call-history={call}
    data-unread-activity={!preview && page.auto_read && m.unread_activity || undefined}
    id={preview ? undefined : 'message-' + m.id} data-message={preview ? undefined : m.id} data-author={m.name} data-message-deleted={m.deleted_at ? '' : undefined}
    data-call-room={call ? m.call_room || '' : undefined} data-mine={system ? undefined : Number(m.user_id === page.me)}
    data-message-nonce={m.nonce || undefined} data-reaction-scope={'/w/' + page.workspace + '/c/' + page.channel}
    data-reaction-revision={m.reaction_revision}>
  {#if system}
    <span class="system-message-icon" aria-hidden="true"><i class={'icon i-' + (call ? (voice ? 'mic' : 'video') : conversion ? 'lock' : m.deleted_at ? 'trash' : 'circle-dot')}></i></span>
  {:else if contact}
    <button type="button" class="author-avatar" data-do="mention-profile" aria-haspopup="dialog" data-user={m.user_id} aria-label={'View profile for ' + m.name}>{@render avatar()}</button>
  {:else}
    {@render avatar()}
  {/if}
  <div class="message-content">
    <div class="message-byline">
      {#if call}<b data-call-status>{voice ? 'Voice' : 'Video'} call {active ? 'started' : 'ended'}</b>
      {:else if m.deleted_at}<b>Message deleted</b>
      {:else if contact}<button type="button" class="author-name" data-do="mention-profile" aria-haspopup="dialog" data-user={m.user_id}>{m.name}</button>
      {:else}<b>{conversion ? 'Converted to a private channel' : recording ? 'Call recording' : m.name}</b>{/if}
      <time data-time={m.created}></time>
      {#if !call && !m.deleted_at}
        {#if m.bot}<small class="author-bot">Bot</small>{/if}
        {#if m.imported}<small class="author-bot" title="Imported from a Slack archive">Imported</small>{/if}
        {#if m.status_emoji && (!m.status_until || m.status_until > Date.now() / 1000)}
          <span class="author-status" title={m.status_text}>{m.status_emoji}</span>
        {/if}
        {#if m.edited}<small>(edited)</small>{/if}
      {/if}
      {#if m.pinned}<small class="pinned-label"><i class="icon i-pin" aria-hidden="true"></i> Pinned</small>{/if}
      {#if m.thread_locked}<small><i class="icon i-lock" aria-hidden="true"></i> Thread locked</small>{/if}
    </div>
    {#if m.deleted_at}
      <div class="message-body">{m.deleter} deleted this message.</div>
    {:else if call}
      <div class="message-body call-history-meta">
        {#if active}Started by {m.name}
        {:else}{duration(m.call_ended - m.call_created)} <span aria-hidden="true">·</span> {m.call_people} {m.call_people === 1 ? 'participant' : 'participants'}{/if}
      </div>
      {#if !preview}<div class="call-history-actions">
        {#if m.replies || active}
          <button type="button" class="replies" data-do="open-call-thread" data-thread={m.id}><i class="icon i-chat" aria-hidden="true"></i>
            <span>{m.replies ? m.replies + (m.replies === 1 ? ' reply' : ' replies') : 'Call chat'}</span>
          </button>
        {/if}
        {#if active && page.joined && page.calls}
          <button type="button" class="replies call-history-join" data-do="join-history-call" data-room={m.call_room}><i class="icon i-video" aria-hidden="true"></i><span>Join call</span></button>
        {/if}
      </div>{/if}
    {:else}
      {#if m.quote_name}<blockquote><b>{m.quote_name}</b><span>{m.quote_body}</span></blockquote>{/if}
      <div class="message-body" data-source={m.body}>{#if recording}Saved by {m.name}{:else if conversion}New members can see the conversation’s history.{:else if channelNotice}{m.body}{:else}{@html m.body_html}{/if}</div>
      <Attachments message={m} {page} />
    {/if}
    {#if m.reactions?.length}
      <div class="reactions">
        {#each m.reactions as reaction}
          {#if preview}
            <span class="reaction" class:mine={reaction.mine}><span>{reaction.emoji}</span><span class="reaction-count">{reaction.total}</span></span>
          {:else}
            <button type="button" class="reaction" class:mine={reaction.mine} data-action="reaction" aria-pressed={Boolean(reaction.mine)}
              data-emoji={reaction.emoji} aria-disabled={page.joined ? undefined : true}><span>{reaction.emoji}</span><span class="reaction-count">{reaction.total}</span></button>
          {/if}
        {/each}
      </div>
    {/if}
    {#if !preview && !call && m.replies}
      <button class="replies" data-action="thread" type="button"><i class="icon i-chat" aria-hidden="true"></i><span>{m.replies} {m.replies === 1 ? 'reply' : 'replies'}</span></button>
    {/if}
  </div>
  {#if !preview}<Actions message={m} {page} {call} />{/if}
</article>
