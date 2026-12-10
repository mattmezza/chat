<script>
  import DialogFrame from "./DialogFrame.svelte";
  import Icon from "./Icon.svelte";
  import { untrack } from "svelte";
  let { view, args = {}, data = {}, submit, action } = $props();
  let record = $derived(data.record || {});
  let builtin = $derived(data.builtin || "");
  let mode = $state(untrack(() => data.record?.mode || "invite"));
  let posting = $state(untrack(() => data.record?.posting || "everyone"));
  let kind = $state(untrack(() => data.bookmark?.kind || "link"));
  let integrationKind = $state("inbound");
  let duration = $state("1800");
  let title = $derived({
    "new-workspace": "Create workspace", "new-channel": "Create a channel", "edit-channel": "Edit channel",
    "convert-dm": "Convert to a private channel", "new-bot": "Create bot", "signup-policy": "Signup rules",
    "signup-link-create": "Create signup link",
    integration: "Add integration", invite: args.invitation ? "Edit invitation" : "Invite to " + data.workspace?.name,
    "group-form": args.target ? "Rename user group" : "Create user group",
    "section-form": builtin ? (builtin === "channels" ? "Channel section options" : "Direct message section options") :
      args.target ? "Edit section" : "Create section",
    "move-channel": "Move conversation", bookmark: args.id ? "Edit bookmark" : "Add to bookmarks",
    snooze: "Snooze notifications",
  }[view]);
  let label = $derived({
    "new-workspace": "Create workspace", "new-channel": "Create channel", "edit-channel": "Save changes",
    "convert-dm": "Convert to private channel", "new-bot": "Create bot", "signup-policy": "Save signup rules",
    "signup-link-create": "Create link",
    integration: "Create integration", invite: args.invitation ? "Save and replace link" : "Create invitation",
    "group-form": args.target ? "Save name" : "Create group",
    "section-form": args.target || builtin ? "Save section" : "Create section",
    "move-channel": "Move", bookmark: "Save", snooze: "Snooze",
  }[view]);
  const slug = "[a-z0-9][a-z0-9_\\-]*";
</script>

{#snippet channelOptions(optional)}
  <label>{optional ? "Channel (required for guests)" : "Channel"}
    <select name="channel" required={!optional} value={record.channel_id || (optional ? 0 : data.channels[0]?.id)}>
      {#if optional}<option value={0}>No channel</option>{/if}
      {#each data.channels as channel (channel.id)}<option value={channel.id}>#{channel.name}</option>{/each}
    </select>
  </label>
{/snippet}

<DialogFrame {title} {label} {submit} className={view === "section-form" ? "section-form" : ""}>
  {#if view === "new-workspace" || view === "new-bot"}
    <label>{view === "new-workspace" ? "Workspace name" : "Bot name"}<input name="name" data-focus required maxlength="80"/></label>
  {:else if view === "group-form"}
    <label>Group handle<input name="name" value={record.name || ""} data-focus required maxlength="80" pattern={slug}
      title="Use lowercase letters, numbers, hyphens, or underscores. Start with a letter or number."/></label>
  {:else if ["new-channel", "edit-channel", "convert-dm"].includes(view)}
    {#if view === "convert-dm"}<p>Everyone in this conversation will keep access. Anyone added to the channel can read its previous messages and files.</p>{/if}
    <label>Channel name<input name="name" value={record.name || ""} data-focus required maxlength="80" pattern={slug}
      aria-describedby="channel-name-rules" title="Use lowercase letters, numbers, hyphens, or underscores. Start with a letter or number."/></label>
    <p class="setting-note" id="channel-name-rules">Use up to 80 lowercase letters, numbers, hyphens, or underscores. Start with a letter or number. For example, <code>product-design</code>.</p>
    {#if view !== "convert-dm"}<label>Description<input name="topic" value={record.topic || ""} maxlength="300" placeholder="What is this channel about?"/></label>{/if}
    {#if view === "edit-channel"}
      <label>Who can post<select name="posting" bind:value={posting}>
        <option value="everyone">Everyone in the channel</option>
        <option value="managers">Workspace admins and channel managers</option>
        <option value="selected">Admins, managers, and selected members</option>
      </select></label>
      {#if posting === "selected"}<p class="setting-note">Grant posting access under Manage members in the channel details.</p>{/if}
      {#if posting !== "everyone"}<p class="setting-note">Bots and webhooks can post when “Everyone in the channel” is selected.</p>{/if}
    {/if}
    {#if view === "new-channel"}<label class="checkbox"><input type="checkbox" name="private"/> Private channel</label>{/if}
  {:else if view === "invite"}
    {#if args.invitation}<p class="form-caption">Saving creates a new seven-day link and revokes the previous link.</p>{/if}
    <label>Email address<input type="email" name="email" value={record.email || ""} required data-focus maxlength="254"/></label>
    <label>Workspace role<select name="role" value={record.role || "member"}>
      {#if data.owner}<option value="admin">Admin</option>{/if}<option value="member">Member</option><option value="guest">Guest</option>
    </select></label>
    {@render channelOptions(true)}
    <label class="checkbox"><input name="send_mail" type="checkbox" disabled={!data.mail_ready}/><span>Email the invitation</span></label>
    {#if !data.mail_ready}<p class="form-caption">Email delivery requires an SMTP sender. You can still copy the invitation link.</p>{/if}
  {:else if view === "signup-link-create"}
    <label>Link name<input name="name" data-focus required maxlength="80" placeholder="For example, New hires"/></label>
  {:else if view === "signup-policy"}
    <label>Who can sign up<select name="mode" data-focus bind:value={mode}>
      <option value="invite">Invitation only</option><option value="domain">An email domain</option>
      <option value="list">Specific email addresses</option><option value="public">Anyone with a signup link</option>
    </select></label>
    <div data-signup-fields="domain" hidden={mode !== "domain"}><label>Email domain<input name="domain" value={record.domain || ""}
      placeholder="@example.com" maxlength="254" autocomplete="off"/></label></div>
    <div data-signup-fields="list" hidden={mode !== "list"}><label>Approved email addresses<textarea name="emails" rows="6" maxlength="120000"
      placeholder="person@example.com" aria-describedby="signup-list-help" value={data.addresses.map(address => address.email).join("\n")}></textarea></label>
      <p class="caption" id="signup-list-help">Enter one email address per line.</p>
    </div>
    {#if !data.mail_ready}<p class="form-caption">Email confirmation requires a configured SMTP sender.</p>{/if}
  {:else if view === "integration"}
    <label>Integration name<input name="name" data-focus required maxlength="80"/></label>
    <label>Type<select name="kind" bind:value={integrationKind}>
      <option value="inbound">Inbound message webhook</option><option value="outbound">Outbound message webhook</option>
      <option value="slack-events">Slack-compatible message events</option><option value="slack-command">Slack-compatible slash command</option>
    </select></label>
    {#if integrationKind === "slack-command"}
      <label>Available in<select name="channel">
        <option value={0}>Workspace (channels and direct messages)</option>
        {#each data.channels as channel (channel.id)}<option value={channel.id}>#{channel.name}</option>{/each}
      </select></label>
      <label>Slash command<input name="command" required maxlength="81" pattern={"/" + slug} placeholder="/example"/></label>
      <label>Usage hint<input name="command_hint" maxlength="120" placeholder="[arguments]"/></label>
    {:else}
      {@render channelOptions(false)}
    {/if}
    {#if integrationKind !== "inbound"}
      <label>HTTPS endpoint<input type="url" name="endpoint" required maxlength="1024" placeholder="https://…"/></label>
    {/if}
  {:else if view === "section-form"}
    {#if !builtin}<label>Section name<input name="name" value={record.name || ""} required maxlength="50" data-focus/></label>{/if}
    <label>Sort conversations<select name="sort" value={record.sort || "default"}>
      <option value="default">Default order</option><option value="alphabetical">Alphabetical</option>
      <option value="recent">Most recent activity first</option><option value="oldest">Oldest activity first</option>
    </select></label>
    <label class="preference-check"><input type="checkbox" name="unread_first" checked={Boolean(record.unread_first)}/><span>Keep unread conversations at the top</span></label>
    {#if args.target}
      <div class="section-management">
        {#if data.can_move_up}<button type="button" class="secondary" data-setting="up" onclick={() => action("up")}><Icon name="arrow-up-right"/> Move up</button>{/if}
        {#if data.can_move_down}<button type="button" class="secondary" data-setting="down" onclick={() => action("down")}><Icon name="arrow-down"/> Move down</button>{/if}
        <button type="button" class="danger-button" data-setting="delete" onclick={() => action("delete")}><Icon name="trash"/> Delete section</button>
      </div>
    {/if}
  {:else if view === "move-channel"}
    <label>Section<select name="id" value={data.current}><option value={0}>Default location</option>
      {#each data.sections as section (section.id)}<option value={section.id}>{section.name}</option>{/each}
    </select></label>
  {:else if view === "bookmark"}
    <div class="form-stack bookmark-fields">
      <label>Type<select name="kind" disabled={Boolean(args.id)} bind:value={kind}><option value="link">Link</option><option value="folder">Folder</option></select></label>
      {#if args.id}<input type="hidden" name="kind" value={kind}/>{/if}
      <label>Title<input name="title" maxlength="160" value={data.bookmark?.title || ""} required={kind === "folder"} data-focus={kind === "folder" ? "" : undefined}
        placeholder={kind === "folder" ? "Name this folder" : "Use the page title"}/></label>
      <label data-bookmark-link hidden={kind === "folder"}>URL<input name="url" type="url" value={data.bookmark?.url || ""}
        maxlength="2048" placeholder="https://example.com" required={kind !== "folder"} data-focus={kind !== "folder" ? "" : undefined}/></label>
      <label data-bookmark-link hidden={kind === "folder"}>Location<select name="parent" value={data.bookmark?.parent || args.folder || 0}>
        <option value={0}>Bookmark bar</option>{#each data.folders as folder (folder.id)}<option value={folder.id}>{folder.title}</option>{/each}
      </select></label>
      {#if args.id}
        <div class="bookmark-tools"><button type="button" class="secondary" data-bookmark-direction="-1" onclick={() => action(-1, kind)}>Move earlier</button>
          <button type="button" class="secondary" data-bookmark-direction="1" onclick={() => action(1, kind)}>Move later</button>
          <button type="button" class="danger-button" data-bookmark-delete onclick={() => action("delete", kind)}>Remove {kind === "folder" ? "folder" : "bookmark"}</button>
        </div>
      {/if}
    </div>
  {:else if view === "snooze"}
    <p>Pause push notifications and email digests. You can still read everything in Activity.</p>
    <label>Snooze for<select name="duration" data-focus bind:value={duration}>
      <option value="1800">30 minutes</option><option value="3600">1 hour</option><option value="14400">4 hours</option>
      <option value="86400">One day</option><option value="604800">One week</option><option value="custom">Until a custom date and time</option>
    </select></label>
    <label hidden={duration !== "custom"}>Resume at<input type="datetime-local" name="until" required={duration === "custom"} disabled={duration !== "custom"}/></label>
  {/if}
</DialogFrame>
