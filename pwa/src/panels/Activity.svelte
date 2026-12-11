<script>
  import EmptyState from "./EmptyState.svelte";
  import { onDestroy, tick, untrack } from "svelte";
  import Icon from "./Icon.svelte";
  import Avatar from "../workspace/Avatar.svelte";
  import { conversation, date, modified } from "./presentation.js";
  let { initial, unread, read, base, toggle, snooze, mark, jump, toast, container, register } = $props();
  let data = $state(untrack(() => initial));
  let busy = $state(false);
  let loadBusy = $state(false);
  let feed, request, requestedVersion;
  let cursor = $derived(data.rows.length > 40 ? data.rows[39].id : 0);
  let moreCursor = $derived(data.extended ? data.next : cursor);
  let snoozed = $derived(data.snoozed_until > Date.now() / 1000);
  const reasons = ["posted in a channel", "posted in a channel", "replied in a thread you follow",
    "sent a direct message", "mentioned the channel", "mentioned your group", "mentioned you"];

  async function sync(version) {
    if (!feed || feed.dataset.activityFeed === version || (request && requestedVersion === version)) return;
    request?.abort();
    const current = new AbortController();
    request = current;
    requestedVersion = version;
    try {
      const next = await read(base + "/activity", { unread: +unread }, current.signal);
      if (current.signal.aborted) return;
      const active = feed.contains(document.activeElement) ? document.activeElement : null;
      const scroll = container.scrollTop;
      const anchor = active || (scroll ? [...feed.querySelectorAll("[data-activity-id]")]
        .find(link => link.getBoundingClientRect().bottom > container.getBoundingClientRect().top) : null);
      const before = anchor?.getBoundingClientRect().top;
      data = next;
      await tick();
      const replacement = anchor?.dataset.activityId && feed.querySelector(`[data-activity-id="${Number(anchor.dataset.activityId)}"]`);
      if (replacement && scroll) container.scrollTop += replacement.getBoundingClientRect().top - before;
      else container.scrollTop = scroll;
      if (active) (replacement || container.querySelector("[data-activity-filter][aria-pressed=true]"))?.focus({ preventScroll: true });
    } catch {
      // Keep the current activity visible during a refresh failure.
    } finally {
      if (request === current) request = undefined;
    }
  }
  const unregister = untrack(() => register(sync));
  onDestroy(() => { request?.abort(); unregister(); });

  async function more() {
    if (loadBusy) return;
    loadBusy = true;
    try {
      const next = await read(base + "/activity", { unread: +unread, before: moreCursor });
      data = { ...data, rows: [...data.rows.slice(0, -1), ...next.rows], next: next.rows.length > 40 ? next.rows[39].id : 0, extended: true };
    } catch (error) { toast(error.message); }
    finally { loadBusy = false; }
  }

  async function open(event, row) {
    if (modified(event)) return;
    event.preventDefault();
    const before = row.read_at;
    row.read_at = Date.now() / 1000;
    void mark(row.id).catch((error) => { row.read_at = before; toast(error.message); });
    try { await jump(event.currentTarget.dataset); } catch (error) { toast(error.message); }
  }

  async function markAll() {
    const unreadRows = data.rows.filter(row => !row.read_at);
    for (const row of unreadRows) row.read_at = Date.now() / 1000;
    busy = true;
    try { await mark(0); }
    catch (error) {
      for (const row of unreadRows) row.read_at = null;
      toast(error.message);
    } finally { busy = false; }
  }
</script>

<div class="wide-page activity-page">
  <header class="page-head activity-heading"><h1 tabindex="-1">Activity</h1>
    <div class="activity-actions">
      <button type="button" class="secondary" data-activity-snooze data-snoozed={snoozed ? "" : undefined} onclick={() => snooze(snoozed)}>
        <Icon name={snoozed ? "bell" : "clock"}/><span>{snoozed ? "Resume notifications" : "Snooze notifications"}</span>
      </button>
      <button type="button" class="secondary" data-activity-read="0" disabled={busy} onclick={markAll}><Icon name="check"/><span>Mark all as read</span></button>
    </div>
  </header>
  <div class="directory-card">
    {#if snoozed}<div class="activity-snoozed"><Icon name="clock"/><span>Push and email are snoozed until <time data-local-time={data.snoozed_until} data-clock>{date(data.snoozed_until, true)}</time>.</span></div>{/if}
    <div class="feature-filter">
      <button type="button" class="secondary" aria-pressed={!unread} data-activity-filter="0" onclick={() => toggle(false)}>All activity</button>
      <button type="button" class="secondary" aria-pressed={unread} data-activity-filter="1" onclick={() => toggle(true)}>Unread</button>
    </div>
    <div class="feature-list" data-activity-feed={data.latest + ':' + data.unread_count} data-unread-only={+unread} bind:this={feed}>
      {#each (data.extended ? data.rows.slice(0, data.next ? -1 : undefined) : data.rows.slice(0, 40)) as row (row.id)}
        <article class="activity-row" class:unread={!row.read_at}>
          <a href={conversation(row.workspace_key, row.kind, row.channel_id, row.slug) + '?m=' + row.message_id + '&t=' + (row.thread_id || 0)}
            data-activity-id={row.id} data-workspace={row.workspace_id} data-chat={row.channel_id} data-result={row.message_id} data-thread={row.thread_id || 0}
            onclick={(event) => open(event, row)}>
            <Avatar person={{ ...row, name: row.author }}/><div class="activity-event"><span><strong>{row.author}</strong> {reasons[row.reason] || reasons[0]}</span>
              <small>{row.workspace} · {row.conversation}</small><p>{row.preview}</p></div><time data-local-time={row.created} data-clock>{date(row.created, true)}</time>
          </a>
        </article>
      {:else}<EmptyState icon="bell" message={unread ? "You’re all caught up." : "New activity will appear here."} />
      {/each}
    </div>
    {#if moreCursor}<nav class="directory-pagination" aria-label="Activity pages"><button type="button" class="secondary"
      data-activity-more={moreCursor} disabled={loadBusy} onclick={more}>Load more</button></nav>{/if}
  </div>
</div>
