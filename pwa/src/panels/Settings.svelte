<script>
  import { onMount } from "svelte";
  import Icon from "./Icon.svelte";
  import DataBox from "./DataBox.svelte";
  import DataTable from "./DataTable.svelte";
  import MemberBrowser from "./MemberBrowser.svelte";
  import { date } from "./presentation.js";
  import { palettes } from "./palettes.js";

  let { tab, data, read, base, key, show, action, memberAction, toast } = $props();
  let config = $derived(data.workspace[0] || {});
  let initials = $derived(config.name?.trim().split(/\s+/).slice(0,2).map(word => Array.from(word)[0]?.toUpperCase()).join("") || "·");
  let invites = $state(), permissions = $state(), importInput = $state();
  let saving = $state(false);
  let audit = $state([]);
  let next = $state(0);
  let page = $state(0);
  let cursors = [0];
  let auditBusy = $state(false);

  async function loadAudit(index = 0, cursor = cursors[index]) {
    auditBusy = true;
    try {
      const result = await read(base + "/insights/audit", { before: cursor });
      audit = result.events;
      next = result.next;
      cursors[index] = cursor;
      page = index;
    } catch (error) { toast(error.message); }
    finally { auditBusy = false; }
  }

  onMount(() => { if (tab === "audit") void loadAudit(); });

  async function submit(event, type) {
    event.preventDefault();
    const fields = new FormData(event.currentTarget);
    saving = true;
    try { await action(type, fields); }
    finally { saving = false; }
  }

  async function upload(event, type) {
    const field = event.currentTarget;
    const file = field.files[0];
    if (!file) return;
    field.disabled = true;
    try { await action(type, file); }
    finally { field.disabled = false; field.value = ""; }
  }

  function members(type, row, element) {
    return memberAction(type, row, element, async () => {
      if (type.startsWith("invite")) await invites?.reload();
      else await permissions?.reload();
    });
  }
</script>
<div class="page-head"><h1 tabindex="-1">Workspace settings</h1></div>
<div class="tabs">
  {#each [["general","General"],["people","Permissions"],["apps","Integrations"],["data","Data management"],["audit","Audit log"]] as [id,label]}
    <button type="button" data-setting={'tab-' + id} class:current={tab === id} aria-current={tab === id ? "page" : undefined}
      onclick={() => show(id)}>{label}</button>
  {/each}
</div>
{#if tab === "people"}
  <DataBox title="Members and roles">
    {#snippet actions()}<button type="button" data-setting="invite" class="primary"
      onclick={() => action("invite", () => invites?.reload())}><Icon name="user-plus"/> Invite teammate</button>{/snippet}
    <MemberBrowser {read} {base} {key} view="permissions" label="Find a teammate" onAction={members} bind:this={permissions}/>
  </DataBox>
  <DataBox title="Workspace signup">
    {#snippet actions()}<button type="button" class="secondary" data-setting="signup-policy" onclick={() => action("signup-policy")}>Edit signup rules</button>{/snippet}
    <p class="form-caption">{config.signup_mode === "public" ? "Anyone with an active signup link can join after confirming their email."
      : data.signup_enabled ? "Signup is open to addresses covered by your rules." : "New members join by invitation."}</p>
    {#if data.signup_links?.length}
      <DataTable headers={["Link", "Status", "Actions"]}>
        {#each data.signup_links as link (link.id)}
          <tr><td>{link.name}</td><td>{link.revoked ? "Revoked" : data.signup_enabled ? "Active" : "Paused"}</td><td>
            <div class="box-actions">
              {#if !link.revoked && data.signup_enabled}<button type="button" class="secondary" data-setting="signup-link"
                data-url={link.url} onclick={() => action("signup-link", link.url)}>Copy signup link</button>{/if}
              <button type="button" class="secondary" data-setting="signup-link-regenerate"
                onclick={() => action("signup-link-regenerate", link)}>Regenerate</button>
              {#if !link.revoked}<button type="button" class="secondary" data-setting="signup-link-revoke"
                onclick={() => action("signup-link-revoke", link)}>Revoke</button>{/if}
            </div>
          </td></tr>
        {/each}
      </DataTable>
    {/if}
    <form class="form-stack" onsubmit={(event) => submit(event, "signup-link-create")}>
      <label>Link name<input name="name" required maxlength="80"></label>
      <button type="submit" class="secondary" data-setting="signup-link-create" disabled={saving}>Create signup link</button>
    </form>
  </DataBox>
  <DataBox title="Pending invitations">
    <MemberBrowser {read} {base} {key} view="invites" label="Search invitations" onAction={members} bind:this={invites}/>
  </DataBox>
{:else if tab === "apps"}
  <DataBox title="Connected apps and automations">
    {#snippet actions()}<div class="box-actions">
      <button type="button" class="primary" data-setting="integration" onclick={() => action("integration")}><Icon name="plus"/> Add integration</button>
      <button type="button" class="secondary" data-do="bots"><Icon name="circle-dot"/> Manage bots</button>
    </div>{/snippet}
    {#if data.integrations?.length}
      <DataTable headers={["Name","Type","Channel","Delivered","Failed","Status"]}>
        {#each data.integrations as app (app.id)}
          <tr><td>{app.name}</td><td>{app.command || (app.protocol === "slack" ? "Slack events" : app.kind)}</td>
            <td>#{app.channel}</td><td>{app.delivered}</td><td>{app.failed}</td>
            <td><button type="button" class="secondary" data-setting="integration-toggle" data-id={app.id} data-enabled={+app.enabled}
              onclick={() => action("integration-toggle", app)}>{app.enabled ? "Disable" : "Enable"}</button></td>
          </tr>
        {/each}
      </DataTable>
    {:else}<p class="form-caption">No integrations yet.</p>{/if}
  </DataBox>
{:else if tab === "data"}
  <DataBox title="Message editing">
    <form id="edit-window" class="form-stack" onsubmit={(event) => submit(event, "edit-window")}>
      <label>Time allowed to edit a message (minutes)<input name="minutes" value={config.message_edit_minutes} type="number"
        required min="0" max="2147483647" step="1" aria-describedby="edit-window-note"/></label>
      <p id="edit-window-note">The window starts when the message is sent. Set it to 0 to disable editing.</p>
      <button type="submit" class="primary" disabled={saving}>Save edit window</button>
    </form>
  </DataBox>
  <DataBox title="Retention">
    <form id="retention" class="form-stack" onsubmit={(event) => submit(event, "retention")}>
      <label>Retain messages for this many days<input name="days" value={config.retention} type="number" required min="0" max="36500"/></label>
      <p>Use 0 to keep history indefinitely. Applying a shorter period removes expired messages and files.</p>
      <button type="submit" class="primary" disabled={saving}>Save retention</button>
    </form>
  </DataBox>
  <DataBox title="Inactive members">
    <form id="inactive-members" class="form-stack" onsubmit={(event) => submit(event, "inactive-members")}>
      <label>Remove access after this many days of inactivity<input name="days" value={config.inactive_member_days}
        type="number" required min="0" max="36500" aria-describedby="inactive-members-note"/></label>
      <p id="inactive-members-note">Use 0 to turn off automatic removal. This applies to members and guests in this workspace. Owners, admins, and chat history are kept. Changing the period gives everyone the new period before removal can start.</p>
      <button type="submit" class="primary" disabled={saving}>Save inactivity period</button>
    </form>
  </DataBox>
  <DataBox title="Move workspace content">
    <p>Import a Slack JSON export or download Super Simple Chat content and files you can access.</p>
    <div class="flex flex-wrap gap-2">
      <button type="button" class="secondary" data-setting="import" onclick={() => importInput.click()}><Icon name="import"/> Import Slack export</button>
      <a class="secondary" href={base + '/export'}><Icon name="download"/> Export content</a>
      <input id="slack-import" type="file" accept=".zip,application/zip" hidden bind:this={importInput} onchange={(event) => upload(event, "import")}/>
    </div>
  </DataBox>
{:else if tab === "audit"}
  <DataBox title="Workspace activity">
    <div id="audit-results" aria-busy={auditBusy ? "true" : undefined}>
      {#if audit.length}
        <DataTable headers={["When","Actor","Action","Details"]}>
          {#each audit as row (row.id)}<tr><td><time>{date(row.created, true)}</time></td><td>{row.actor}</td><td>{row.action}</td><td>{row.detail}</td></tr>{/each}
        </DataTable>
      {:else if !auditBusy}<p class="form-caption">No events.</p>{/if}
      {#if page || next}
        <div class="member-pagination">
          <button type="button" class="secondary" disabled={auditBusy || !page} onclick={() => loadAudit(page - 1)}>Newer events</button>
          <span>Page {page + 1}</span>
          <button type="button" class="secondary" data-more={next || undefined} disabled={auditBusy || !next} onclick={() => loadAudit(page + 1, next)}>Older events</button>
        </div>
      {/if}
    </div>
  </DataBox>
{:else}
  <DataBox title="Workspace appearance">
    <div class="workspace-identity">
      <span class="workspace-icon" aria-hidden="true">
        {#if config.icon_version}<img src={base + '/icon?v=' + config.icon_version} alt=""/>{:else}{initials}{/if}
      </span>
      <div><b>Workspace icon</b><p>PNG, JPEG or WebP up to 1 MiB.</p></div>
      <label class="secondary photo-upload">Upload icon<input type="file" data-workspace-icon-upload
        accept="image/png,image/jpeg,image/webp" onchange={(event) => upload(event, "icon")}/></label>
      {#if config.icon_version}<button type="button" class="secondary" data-setting="icon-remove" onclick={() => action("icon-remove")}>Remove icon</button>{/if}
    </div>
    <form id="workspace-appearance" class="form-stack" onsubmit={(event) => submit(event, "appearance")}>
      <label>Workspace name<input name="name" value={config.name} required maxlength="80"/></label>
      <label>Accent color<select name="color" value={config.color}>
        {#each palettes as [value,label]}<option {value}>{label}</option>{/each}
      </select></label>
      <button type="submit" class="primary" disabled={saving}>Save appearance</button>
    </form>
  </DataBox>
  <DataBox title="Single sign-on"><p class="form-caption">{data.sso ? "The identity broker is configured."
    : "Connect an OIDC identity broker to enable the SSO button on the sign-in page."}</p></DataBox>
{/if}
