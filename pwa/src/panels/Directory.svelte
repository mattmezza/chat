<script>
  import Icon from "./Icon.svelte";
  import MemberBrowser from "./MemberBrowser.svelte";
  let { view, read, base, key, role, filters, setUrl, toast, openDM } = $props();
  let picked = $state([]);
  let sending = $state(false);
  let form = $state();
  function toggle(id, name, chip = false) {
    if (picked.some(person => person.id === id)) {
      picked = picked.filter(person => person.id !== id);
      if (chip) queueMicrotask(() => form.querySelector("[data-drop-recipient], input[type=search]")?.focus());
    } else if (picked.length >= 8) {
      toast("A group message can have up to nine people.");
    } else picked = [...picked, { id, name }];
  }
  async function send(event) {
    event.preventDefault();
    if (sending || !picked.length) return;
    sending = true;
    try { await openDM(picked.map(person => person.id)); }
    catch (error) { toast(error.message); }
    finally { sending = false; }
  }
</script>
{#if view === "dm"}
  <div class="wide-page dm-page">
    <div class="page-head"><h1 tabindex="-1">New direct message</h1><button type="button" class="secondary" data-do="cancel-dm">Cancel</button></div>
    <form id="new-dm" class="dm-composer" bind:this={form} onsubmit={send}><div class="dm-card">
      <div class="dm-intro"><span><Icon name="messages-square"/></span><div><h2>Choose recipients</h2><p>Send a private message to one teammate or start a conversation with a group.</p></div></div>
      <div class="dm-recipient-field"><strong>To</strong><div class="member-selection" aria-label="Selected recipients">
        {#each picked as person (person.id)}
          <button type="button" class="secondary" data-drop-recipient={person.id} aria-label={'Remove ' + person.name}
            onclick={() => toggle(person.id, person.name, true)}><span>{person.name}</span><Icon name="x"/></button>
        {/each}
      </div><span data-pick-count aria-live="polite">{picked.length ? picked.length + " selected" : "No recipients selected"}</span></div>
      <MemberBrowser {read} {base} {key} view="dm" label="Find a teammate" {picked} onPick={toggle}/>
      <div class="dm-footer"><span>Choose up to 8 teammates</span><button type="submit" class="primary" data-open-dm disabled={sending || !picked.length}>Open conversation <Icon name="arrow-right"/></button></div>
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
