<script>
  import EmptyState from "./EmptyState.svelte";
  import { untrack } from "svelte";
  import Icon from "./Icon.svelte";
  import DialogFrame from "./DialogFrame.svelte";
  import { date } from "./presentation.js";
  let { data, load, unpin, jump, toast } = $props();
  let pins = $state(untrack(() => data.slice(0, 20)));
  let next = $state(untrack(() => data.length > 20 ? data[19].message_id : 0));
  let busy = $state(false);
  async function remove(id) {
    busy = true;
    try {
      await unpin(id);
      pins = pins.filter(pin => pin.message_id !== id);
      if (!pins.length && next) await more();
    } catch (error) { toast(error.message); }
    finally { busy = false; }
  }
  async function more() {
    busy = true;
    try {
      const rows = await load(next);
      pins = [...pins, ...rows.slice(0, 20)];
      next = rows.length > 20 ? rows[19].message_id : 0;
    } catch (error) { toast(error.message); }
    finally { busy = false; }
  }
</script>

<DialogFrame title="Pinned messages">
  <div class="pin-list">
    {#each pins as pin (pin.message_id)}
      <article class="pin-row"><div><strong>{pin.author}</strong><small><time data-local-time={pin.created} data-clock>{date(pin.created, true)}</time></small>
        <div class="message-body pin-text">{@html pin.body_html}</div></div>
        <div class="pin-actions">
          <button type="button" class="secondary" data-pin-jump={pin.message_id} data-thread={pin.thread_id || 0} onclick={() => jump(pin)}>View message</button>
          <button type="button" class="icon-button" data-unpin={pin.message_id} title="Unpin message" aria-label="Unpin message"
            disabled={busy} onclick={() => remove(pin.message_id)}><Icon name="x"/></button>
        </div>
      </article>
    {:else}<EmptyState icon="bookmark-square" message="No pinned messages yet." />{/each}
    {#if next}<button type="button" class="secondary" data-more-pins={next} disabled={busy} onclick={more}>Load more pins</button>{/if}
  </div>
</DialogFrame>
