<script>
  import { tick } from "svelte";
  import TimelinePage from "../timeline/TimelinePage.svelte";
  import Loading from "../workspace/Loading.svelte";
  import Icon from "./Icon.svelte";
  import MemberBrowser from "./MemberBrowser.svelte";
  let { view, read, base, key, role, filters, setUrl, toast, openDM, findDM, sendDM, nonce, prepareTimeline, sendOnEnter } = $props();
  let picked = $state([]);
  let sending = $state(false);
  let lookup = $state(null);
  let history = $state();
  let form = $state();
  let drafts = $state({});
  const attempts = new Map();
  const users = $derived(picked.map(person => person.id).sort((a, b) => a - b));
  const signature = $derived(users.join(","));
  const matching = $derived(lookup?.signature === signature ? lookup : null);

  $effect(() => {
    if (view !== "dm" || !signature) return;
    const current = signature;
    const controller = new AbortController();
    findDM(users, controller.signal).then(async page => {
      if (controller.signal.aborted) return;
      lookup = { signature: current, page };
      await tick();
      if (controller.signal.aborted || !history) return;
      prepareTimeline(history);
      history.scrollTop = history.scrollHeight;
    }).catch(error => {
      if (!controller.signal.aborted) lookup = { signature: current, error: error.message };
    });
    return () => { lookup = null; controller.abort(); };
  });

  function toggle(id, name, chip = false) {
    if (sending) return;
    if (picked.some(person => person.id === id)) {
      picked = picked.filter(person => person.id !== id);
      if (chip) void tick().then(() => (form.querySelector("[data-drop-recipient]") || form.querySelector("input[type=search]"))?.focus());
    } else if (picked.length >= 8) {
      toast("A group message can have up to nine people.");
    } else picked = [...picked, { id, name }];
  }
  async function send(event) {
    event.preventDefault();
    const body = drafts[signature]?.trim();
    if (sending || !matching || matching.error || !body) return;
    const previous = attempts.get(signature);
    const key = previous?.body === body ? previous.key : nonce();
    attempts.set(signature, { body, key });
    sending = true;
    try { await sendDM(users, body, key); }
    catch (error) { toast(error.message); }
    finally { sending = false; }
  }
  async function openExisting() {
    if (sending || !matching?.page) return;
    sending = true;
    try { await openDM(users); }
    catch (error) { toast(error.message); }
    finally { sending = false; }
  }
  function composerKey(event) {
    if (event.key !== "Enter" || event.isComposing) return;
    if ((event.ctrlKey || event.metaKey) || (sendOnEnter && !event.shiftKey && !matchMedia("(pointer: coarse)").matches)) {
      event.preventDefault();
      form.requestSubmit();
    }
  }
</script>
{#if view === "dm"}
  <div class="wide-page dm-page">
    <div class="page-head"><h1 tabindex="-1">New direct message</h1><button type="button" class="secondary" data-do="cancel-dm">Cancel</button></div>
    <form id="new-dm" class="dm-composer" bind:this={form} onsubmit={send}><div class="dm-card">
      <div class="dm-recipient-field"><strong>To</strong><div class="member-selection" aria-label="Selected recipients">
        {#each picked as person (person.id)}
          <button type="button" class="secondary" data-drop-recipient={person.id} aria-label={'Remove ' + person.name}
            disabled={sending} onclick={() => toggle(person.id, person.name, true)}><span>{person.name}</span><Icon name="x"/></button>
        {/each}
      </div><span data-pick-count aria-live="polite">{picked.length ? picked.length + " selected" : "No recipients selected"}</span></div>
      <div class="dm-layout" class:has-recipients={Boolean(signature)}>
        <div class="dm-picker">
          <MemberBrowser {read} {base} {key} view="dm" label="Find a teammate" {picked} onPick={toggle}/>
          <p class="caption">Choose up to 8 teammates.</p>
        </div>
        {#if signature}
          <section class="dm-conversation" aria-label="Direct conversation" aria-busy={!matching}>
            {#if !matching}
              <Loading label="Looking up conversation…" />
            {:else if matching.error}
              <p role="alert">{matching.error}</p>
            {:else if matching.page}
              <div class="dm-history" tabindex="0" role="region" aria-label="Recent messages" bind:this={history}>
                <TimelinePage page={matching.page} preview showEmpty />
              </div>
            {:else}
              <p>This will start a new conversation.</p>
            {/if}
            <label class="sr-only" for="direct-message-body">Message</label>
            <div class="composer-input dm-message-input">
              <textarea id="direct-message-body" name="body" rows="3" maxlength="32000" placeholder="Write a message"
                bind:value={drafts[signature]} disabled={sending || Boolean(matching?.error)} onkeydown={composerKey}></textarea>
            </div>
            <div class="dm-footer">
              {#if matching?.page}<button type="button" class="secondary" data-open-dm disabled={sending} onclick={openExisting}>Open conversation <Icon name="arrow-right"/></button>{/if}
              <button type="submit" class="primary" disabled={sending || !matching || Boolean(matching.error) || !drafts[signature]?.trim()}
                aria-busy={sending ? 'true' : undefined}>Send message <Icon name="send"/></button>
            </div>
          </section>
        {/if}
      </div>
    </div></form>
  </div>
{:else}
  <div class={'wide-page ' + view + '-directory'}>
    <div class="page-head"><h1 tabindex="-1">{view === "channels" ? "Channels" : "People"}</h1>
      {#if role !== "guest"}
        {#if view === "channels"}<button type="button" class="primary" data-do="new-channel"><Icon name="plus"/> Create channel</button>
        {:else}<button type="button" class="secondary" data-do="groups"><Icon name="users"/> User groups</button>{/if}
      {/if}
    </div>
    <div class="directory-card"><MemberBrowser {read} {base} {key} {view} {filters} {setUrl}
      label={view === "channels" ? "Search by channel name or topic" : "Search by name or display name"}/></div>
  </div>
{/if}
