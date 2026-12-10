<script>
  import DialogFrame from "./DialogFrame.svelte";
  import MemberBrowser from "./MemberBrowser.svelte";
  import Icon from "./Icon.svelte";

  let { view, args, data, read, base, key, onAction, toast } = $props();
  let mode = $state("current");
  let status = $state("");
  let error = $state("");
  let expanded = $state(false);
  let showAvailable = $state(false);
  let current = $state(), available = $state();
  let channels = $derived(view === "group-channels");

  async function select(next) {
    if (mode === next) return;
    mode = next;
    if (next === "available" && !showAvailable) {
      showAvailable = true;
      return;
    }
    await (next === "current" ? current : available)?.reload();
  }

  async function updateChannel(action, row, element) {
    try {
      await onAction(action, row, element);
    } catch (reason) { toast(reason.message); }
    await Promise.all([current?.reload(), available?.reload()]);
    return false;
  }
  async function updateGroup(action, row, element) {
    status = error = "";
    try {
      await onAction(action, row, element);
      status = (action === "remove" ? "Removed " : "Added ") + element.dataset.groupName + ".";
    } catch (reason) { error = reason.message; return false; }
  }
</script>

{#if view === "channel-members"}
  <DialogFrame title="Channel members">
    <section class="membership-current">
      <h3>In this conversation <span>{data.count}</span></h3>
      <MemberBrowser {read} {base} {key} view="channel" target={args.channel} label="Search members" onAction={updateChannel} bind:this={current}/>
    </section>
    {#if data.can_manage}
      <details class="membership-add" data-loaded={expanded ? "" : undefined} ontoggle={(event) => { expanded ||= event.currentTarget.open; }}>
        <summary><Icon name="user-plus"/><span>Add teammates</span><Icon name="chevron-down"/></summary>
        {#if expanded}<MemberBrowser {read} {base} {key} view="channel-add" target={args.channel} label="Find someone to add" onAction={updateChannel} bind:this={available}/>{/if}
      </details>
    {/if}
  </DialogFrame>
{:else}
  <DialogFrame title={channels ? "Auto-join channels" : "Group members"}>
    <div class="group-settings" data-group-settings>
      <div class="group-settings-intro"><span class="group-settings-icon"><Icon name={channels ? "hash" : "users"}/></span>
        <div><strong>@{data.record.name}</strong><p class="form-caption">{channels
          ? "New group members automatically join the channels listed here. Private channels give new members access to their history. Changes apply to future group members."
          : "Members can be mentioned together using this group’s handle."}</p></div>
      </div>
      <div class="group-settings-modes" role="group" aria-label={channels ? "Channel lists" : "Member lists"}>
        <button type="button" data-group-mode="current" aria-controls="group-current" aria-pressed={mode === "current"}
          onclick={() => select("current")}><Icon name={channels ? "check" : "users"}/><span>{channels ? "Auto-join list" : "Current members"}</span></button>
        <button type="button" data-group-mode="available" aria-controls="group-available" aria-pressed={mode === "available"}
          onclick={() => select("available")}><Icon name={channels ? "plus" : "user-plus"}/><span>{channels ? "Add channels" : "Add people"}</span></button>
      </div>
      <div id="group-current" data-group-list="current" hidden={mode !== "current"}>
        <MemberBrowser {read} {base} {key} view={channels ? "group-channels-current" : "group"} target={args.target}
          label={channels ? "Search auto-join channels" : "Search group members"} onAction={updateGroup} bind:this={current}/>
      </div>
      <div id="group-available" data-group-list="available" hidden={mode !== "available"}>
        {#if showAvailable}<MemberBrowser {read} {base} {key} view={channels ? "group-channels-available" : "group-add"} target={args.target}
          label={channels ? "Find a channel" : "Find someone to add"} onAction={updateGroup} bind:this={available}/>{/if}
      </div>
      <div class="group-feedback"><div role="status" data-group-feedback>{status}</div><div role="alert" data-group-error>{error}</div></div>
    </div>
  </DialogFrame>
{/if}
