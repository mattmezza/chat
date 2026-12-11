<script>
  import { onMount, tick, untrack } from "svelte";
  import Avatar from "../workspace/Avatar.svelte";
  import EmptyState from "./EmptyState.svelte";
  import Icon from "./Icon.svelte";
  import { alternate, conversation, date, name, presence, size } from "./presentation.js";

  let { read, base, key, view, target = 0, label, filters, setUrl, picked = [], onPick, onAction } = $props();
  let channels = $derived(view === "channels");
  let workspaceMembers = $derived(view === "permissions");
  let settingsList = $derived(workspaceMembers || view === "invites");
  let recipients = $derived(view === "dm");
  let pickerOpen = $state(false);
  let activeRecipient = $state(null);
  const pickerId = "dm-recipient-results";
  let groupChannels = $derived(view === "group-channels-current" || view === "group-channels-available");
  let group = $derived(view === "group" || view === "group-add" || groupChannels);
  let add = $derived(view === "group-add" || view === "group-channels-available");
  let endpoint = $derived(channels ? base + "/channels" : groupChannels
    ? base + "/groups/" + target + "/channels/" + view.slice("group-channels-".length) : base + "/members/" + view);
  let q = $state(untrack(() => filters?.q ?? ""));
  let filter = $state(untrack(() => filters?.filter || "all"));
  const first = untrack(() => Number(filters?.after || 0));
  let cursor = first ? [0, first] : [0];
  let index = $state(first ? 1 : 0);
  let rows = $state([]);
  let data = $state({});
  let pending = $state(true);
  let message = $state("");
  let availableRecipients = $derived(message ? [] : rows.filter(row => !picked.some(person => person.id === row.id)));
  let actionPending = $state(false);
  let field = $state();
  let request, timer, results, browser;
  const missing = () => groupChannels ? q ? "No channels match your search." : add ? "No more channels are available."
    : "No auto-join channels yet. Use Add channels to set one up."
    : view === "group" && !q && !index ? "No one has joined this group yet."
    : channels ? "No matching channels."
    : view === "people" ? "No teammates found."
    : view === "channel-add" || add ? "No eligible teammates found."
    : view === "invites" ? "No matching invitations." : "No matching members.";

  export async function reload(page = index, push = false, backIfEmpty = false) {
    clearTimeout(timer);
    request?.abort();
    const current = new AbortController();
    request = current;
    pending = true;
    message = "";
    const params = { q: q.trim(), after: cursor[page], ...(target && !groupChannels ? { target } : {}), ...(channels ? { filter } : {}) };
    try {
      const next = await read(endpoint, params, current.signal);
      if (current.signal.aborted) return;
      if (backIfEmpty && page && !next.members.length) return reload(page - 1, false, true);
      data = next;
      rows = next.members;
      activeRecipient = null;
      index = page;
      if (filters) setUrl?.(push, { q: params.q, after: params.after, filter: channels && filter !== "all" ? filter : undefined });
      if (push) results.scrollTop = 0;
    } catch (reason) {
      if (!current.signal.aborted) message = reason.message;
    } finally {
      if (request === current) pending = false;
    }
  }

  function reset() {
    request?.abort();
    clearTimeout(timer);
    cursor = [0];
    index = 0;
    data = {};
    rows = [];
    activeRecipient = null;
    pending = true;
    timer = setTimeout(reload, 170);
  }

  function nextPage() {
    cursor[index + 1] = data.next;
    changePage(index + 1);
  }

  function changePage(page) {
    if (recipients) field.focus({ preventScroll: true });
    void reload(page, true);
  }

  function pickRecipient(id, label) {
    if (onPick(id, label) === false) return;
    field.focus({ preventScroll: true });
    dismissPicker();
    if (q) {
      q = "";
      reset();
    }
  }

  function dismissPicker() {
    pickerOpen = false;
    activeRecipient = null;
  }

  function closePicker(event) {
    if (recipients && !browser?.contains(event.target)) dismissPicker();
  }

  function recipientKeys(event) {
    if (event.isComposing) return;
    if (event.key === "Escape" && pickerOpen) {
      event.preventDefault();
      event.stopPropagation();
      if (event.target !== field) field.focus({ preventScroll: true });
      dismissPicker();
    } else if (event.target === field && (event.key === "ArrowDown" || event.key === "ArrowUp")) {
      event.preventDefault();
      pickerOpen = true;
      if (!availableRecipients.length) return;
      const last = availableRecipients.length - 1;
      const position = availableRecipients.findIndex(row => row.id === activeRecipient);
      const next = event.key === "ArrowDown" ? Math.min(last, position + 1) : position < 0 ? last : Math.max(0, position - 1);
      activeRecipient = availableRecipients[next].id;
      tick().then(() => document.getElementById(pickerId + "-" + activeRecipient)?.scrollIntoView({ block: "nearest" }));
    } else if (event.target === field && event.key === "Enter") {
      event.preventDefault();
      if (pickerOpen) {
        const row = availableRecipients.find(row => row.id === activeRecipient) || availableRecipients[0];
        if (row) pickRecipient(row.id, name(row, data.show_display));
      } else pickerOpen = true;
    }
  }

  async function action(event, key, row) {
    const element = event.currentTarget;
    const position = rows.indexOf(row);
    const restore = document.activeElement === element;
    actionPending = true;
    try {
      const outcome = await onAction?.(key, row, element);
      if (outcome !== false) await reload(index, false, group);
      if (restore && group) {
        await tick();
        const buttons = results.querySelectorAll("[data-group-action]");
        if (document.activeElement === document.body) (buttons[Math.min(position, buttons.length - 1)] || field)?.focus();
      }
    } finally {
      actionPending = false;
    }
  }

  onMount(() => {
    void reload();
    return () => { clearTimeout(timer); request?.abort(); };
  });
</script>

{#snippet pagination()}
  <div class="member-pagination" class:settings-pagination={settingsList} hidden={!index && !data.next}>
    <button class="secondary" type="button" data-member-prev disabled={pending || !index}
      onclick={() => changePage(index - 1)} onkeydown={recipients ? recipientKeys : undefined}>{first && index === 1 ? "First page" : "Previous"}</button>
    <span data-member-page-label>{filters ? (settingsList ? `${rows.length} shown` : "") : "Page " + (index + 1)}</span>
    <button class="secondary" type="button" data-member-next disabled={pending || !data.next} onclick={nextPage}
      onkeydown={recipients ? recipientKeys : undefined}>Next</button>
  </div>
{/snippet}

<svelte:window onpointerdown={closePicker} onfocusin={closePicker} />

{#snippet personName(person)}
  {name(person, data.show_display)}{#if alternate(person, data.show_display)}{" "}<span class="alternate-name">({alternate(person, data.show_display)})</span>{/if}
{/snippet}
{#snippet personDetails(person)}
  {@const status = presence(person)}
  <Avatar {person} presence={status}/>
  <span><b>{@render personName(person)}</b><small>{person.job_title || person.role}{status === "offline" ? "" : " · " + status}
    {#if person.status_text && (!person.status_until || person.status_until > Date.now() / 1000)} · {person.status_emoji} {person.status_text}{/if}
  </small></span>
{/snippet}

<div data-browser={endpoint} data-target={target || undefined} class:recipient-browser={recipients} bind:this={browser}>
  <div class={recipients ? "dm-recipient-field" : channels ? "directory-filters" : "member-filters"}>
    {#if recipients}
      <label for="dm-recipient-search">To</label>
      <div class="dm-recipient-input">
        {#each picked as person (person.id)}
          <button type="button" class="recipient-chip" data-drop-recipient={person.id} aria-label={'Remove ' + person.name}
            onclick={() => pickRecipient(person.id, person.name)}><span>{person.name}</span><Icon name="x"/></button>
        {/each}
        <div class="dm-recipient-search"><Icon name="search"/>
          <input id="dm-recipient-search" role="combobox" type="text" maxlength="80" autocomplete="off" enterkeyhint="search"
            aria-label={'To, ' + label} placeholder={picked.length ? "Add people" : label}
            aria-autocomplete="list" aria-controls={pickerId} aria-expanded={pickerOpen}
            aria-activedescendant={pickerOpen && activeRecipient !== null ? pickerId + "-" + activeRecipient : undefined}
            bind:this={field} bind:value={q} onfocus={() => pickerOpen = true} onclick={() => pickerOpen = true} onkeydown={recipientKeys}
            oninput={() => { pickerOpen = true; reset(); }} />
        </div>
      </div>
    {:else}
      <div class="dialog-search"><Icon name="search"/><input type="search" maxlength="80" data-focus aria-label={label} placeholder={label}
        bind:this={field} bind:value={q} oninput={reset} /></div>
    {/if}
    {#if channels}
      <select aria-label="Filter channels" data-directory-filter bind:value={filter} onchange={reset}>
        <option value="all">All channels</option><option value="joined">My channels</option>
        <option value="public">Public channels</option><option value="private">Private channels</option>
      </select>
    {/if}
  </div>
  <div class:recipient-results={recipients} hidden={recipients && !pickerOpen}>
  {#if settingsList}{@render pagination()}{/if}
  <div data-member-results aria-live="polite" aria-busy={pending ? "true" : undefined} bind:this={results}>
    <div data-member-page data-next={data.next || 0}>
      {#if recipients}
        {#if message || !availableRecipients.length}
          {#if pending || message}
            <p class="caption" data-pending-placeholder={pending ? "" : undefined}>{pending ? "Loading results…" : message}</p>
          {:else}
            <EmptyState icon="users" compact message={q.trim() ? "No matching teammates to add." : "No teammates to add."} />
          {/if}
        {/if}
        <div id={pickerId} role="listbox" aria-label="Teammates">
          {#each availableRecipients as row (row.id)}
            {@const label = name(row, data.show_display)}
            <button type="button" role="option" tabindex="-1" id={pickerId + "-" + row.id} class="people-row"
              data-pick={row.id} data-name={label} aria-selected={activeRecipient === row.id}
              onmousedown={(event) => event.preventDefault()} onclick={() => pickRecipient(row.id, label)}>
              {@render personDetails(row)}<Icon name="plus"/>
            </button>
          {/each}
        </div>
      {:else if message}
        <p class="caption">{message}</p>
      {:else if !rows.length}
        {#if pending}
          <p class="caption" data-pending-placeholder>Loading results…</p>
        {:else}
          {@const directory = channels || view === "people"}
          <EmptyState icon={channels || groupChannels ? "hashtag" : view === "invites" ? "envelope" : "users"}
            compact={!directory} title={directory ? missing() : undefined}
            message={directory ? q.trim() ? (channels ? "Try a different channel name or topic." : "Try a different name or display name.")
              : channels ? "Try changing the channel filter." : "Teammates will appear here when they join the workspace." : missing()} />
        {/if}
      {:else if group}
        <ul class="group-rows">
          {#each rows as row (row.id)}
            {@const label = name(row, data.show_display)}
            {@const privateChannel = row.kind === "private"}
            <li>
              {#if groupChannels}
                <span class="directory-channel-icon"><Icon name={privateChannel ? "lock" : "hash"}/></span>
                <div class="group-row-label"><b>{label}</b><small>{privateChannel ? "Private channel" : "Public channel"}{row.archived ? " · Archived, auto-join paused" : ""}</small></div>
              {:else}
                <Avatar person={row} presence={presence(row)}/><div class="group-row-label"><b>{@render personName(row)}</b><small>{row.job_title ? row.job_title + (row.role === "guest" ? " · Guest" : "") : row.role === "guest" ? "Guest" : "Workspace member"}</small></div>
              {/if}
              <button type="button" class={add ? "secondary" : "group-remove"} data-group-action={row.id} data-group-name={label}
                aria-label={(add ? "Add " : "Remove ") + label} disabled={actionPending} onclick={(event) => action(event, add ? "add" : "remove", row)}>
                <Icon name={add ? groupChannels ? "plus" : "user-plus" : "x"}/><span>{add ? "Add" : "Remove"}</span>
              </button>
            </li>
          {/each}
        </ul>
      {:else if channels || view === "people" || view === "channel-add"}
        {#each rows as row (row.id)}
          {@const label = name(row, data.show_display)}
          {#if channels}
            {@const privateChannel = row.kind === "private"}
            <a class="people-row channel-directory-row" href={conversation(key, row.kind, row.id, row.name)} data-channel={row.id}>
              <span class="directory-channel-icon"><Icon name={privateChannel ? "lock" : "hash"}/></span>
              <span><b>{row.name}</b><small>{row.topic || (privateChannel ? "Private channel" : "Public channel")}</small></span>
              {#if row.joined}<span class="directory-membership">Joined</span>{/if}<Icon name="chevron-right"/>
            </a>
          {:else if view === "people"}
            <a class="people-row" href={'/app/' + key + '/profile/' + row.profile_key} data-do="profile" data-user={row.id} data-person={row.id} data-name={label}>
              {@render personDetails(row)}<Icon name="chevron-right"/>
            </a>
          {:else}
            <button type="button" class="people-row" data-add-member={row.id} data-name={label} disabled={actionPending}
              onclick={(event) => action(event, "add", row)}>{@render personDetails(row)}<Icon name="plus"/></button>
          {/if}
        {/each}
      {:else if view === "channel"}
        <ul class="channel-member-list">
          {#each rows as row (row.id)}
            {@const self = row.id === data.viewer}
            {@const guest = row.role === "guest"}
            {@const label = name(row, data.show_display)}
            <li><Avatar person={row} presence={presence(row)}/>
              <span class="channel-member-name"><b>{@render personName(row)}</b><small>{self ? "You" : row.job_title || "Channel member"}</small></span>
              {#if data.can_manage && !self && !guest}
                <select data-promote={row.id} aria-label={'Role for ' + label} value={row.manager ? "manager" : "member"}
                  disabled={actionPending} onchange={(event) => action(event, "manager", row)}>
                  <option value="member">Member</option><option value="manager">Manager</option>
                </select>
              {:else}<span class="member-role">{row.manager ? "Manager" : guest ? "Guest" : "Member"}</span>{/if}
              {#if data.can_grant_posting && !row.manager && !["admin", "owner"].includes(row.role)}
                <label class="checkbox"><input type="checkbox" aria-label={'Allow ' + label + ' to post'}
                  checked={Boolean(row.may_post)} disabled={actionPending}
                  onchange={(event) => action(event, "member-posting", row)}/> Can post</label>
              {/if}
              {#if data.can_manage && !self}<button type="button" class="icon-button" data-remove={row.id} aria-label={'Remove ' + label}
                disabled={actionPending} onclick={(event) => action(event, "remove", row)}><Icon name="x"/></button>{/if}
            </li>
          {/each}
        </ul>
      {:else if workspaceMembers}
        <ul class="workspace-members">
          {#each rows as row (row.id)}
            {@const label = name(row, data.show_display)}
            {@const editable = row.id !== data.viewer && row.role !== "owner" && (data.role === "owner" || row.role !== "admin")}
            <li>
              <Avatar person={row} presence={presence(row)}/>
              <div class="workspace-member-name"><b>{@render personName(row)}</b><small>{row.email}</small></div>
              {#if editable}
                <select aria-label={'Role for ' + label} data-member-role={row.id} value={row.role}
                  disabled={actionPending} onchange={(event) => action(event, "role", row)}>
                  {#if data.role === "owner"}<option value="admin">Admin</option>{/if}
                  <option value="member">Member</option><option value="guest">Guest</option>
                </select>
                <button type="button" class="icon-button" data-remove-member={row.id} aria-label={'Remove ' + label}
                  disabled={actionPending} onclick={(event) => action(event, "remove-member", row)}><Icon name="trash"/></button>
              {:else}
                <span class="workspace-member-role">{row.role}</span>
              {/if}
            </li>
          {/each}
        </ul>
      {:else}
        {@const headers = view === "invites" ? ["Email", "Role", "Expires", "Delivery", "Actions"] :
          ["Teammate", "Role", "Messages in history", "Files", "Message text", "Total"]}
        <div class="table-scroll"><table class:workspace-invitations={view === "invites"}><thead><tr>{#each headers as header}<th scope="col">{header}</th>{/each}</tr></thead>
          <tbody>
            {#each rows as row (row.id)}
              <tr>
                {#if view === "invites"}
                  <td>{row.email}</td><td>{row.role}{row.channel ? " · #" + row.channel : ""}</td><td><time>{date(row.expires)}</time></td>
                  <td>{{ sent: "Emailed", queued: "Email queued", failed: "Email failed" }[row.mail_status] || "Share link"}</td>
                  <td>{#if row.invite_id && (row.role !== "admin" || data.role === "owner")}
                    <div class="invite-row-actions">
                      <button type="button" class="secondary" data-setting="invite-edit" data-invitation={row.invite_id} onclick={(event) => action(event, "invite-edit", row)}>Edit</button>
                      <button type="button" class="secondary" data-setting="invite-revoke" data-invitation={row.invite_id} onclick={(event) => action(event, "invite-revoke", row)}>Revoke</button>
                    </div>
                  {/if}</td>
                {:else}
                  <td>{@render personName(row)}</td><td>{row.role}</td><td class="numeric">{row.messages}</td>
                  <td class="numeric">{size(row.bytes)}</td><td class="numeric">{size(row.text_bytes)}</td><td class="numeric">{size(row.bytes + row.text_bytes)}</td>
                {/if}
              </tr>
            {/each}
          </tbody>
        </table></div>
      {/if}
    </div>
  </div>
  {#if !settingsList}{@render pagination()}{/if}
  </div>
</div>

<style>
  .workspace-members {
    list-style: none;
    padding: 0;
    margin: 0;
  }
  .workspace-members li {
    display: grid;
    grid-template-columns: auto minmax(0, 1fr) auto 34px;
    align-items: center;
    gap: 10px;
    padding-block: 8px;
  }
  .workspace-members li:not(:last-child) { border-bottom: 1px solid var(--line); }
  .workspace-invitations tbody tr:last-child td { border-bottom: 0; }
  .workspace-member-name { display: grid; overflow-wrap: anywhere; }
  .workspace-member-name small, .workspace-member-role { color: var(--muted); }
  .workspace-member-role { text-transform: capitalize; }
  .workspace-members select { min-height: 36px; }
  .settings-pagination { margin-block: 8px; }
  @media (max-width: 420px) {
    .workspace-members li { gap: 6px; }
    .workspace-members select { max-width: 100px; }
    .settings-pagination button { min-height: 40px; }
  }
</style>
