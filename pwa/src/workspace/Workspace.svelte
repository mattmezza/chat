<script>
  import { tick } from "svelte";
  import Avatar from "./Avatar.svelte";
  import CallIcon from "./CallIcon.svelte";
  import CallSplitButton from "./CallSplitButton.svelte";
  import ComposerActions from "./ComposerActions.svelte";
  import ScheduledEdit from "./ScheduledEdit.svelte";
  import ComposerFormat from "./ComposerFormat.svelte";
  import ConversationBadge from "./ConversationBadge.svelte";
  import EmptyState from "../panels/EmptyState.svelte";
  import Loading from "./Loading.svelte";
  import IncomingCall from "./IncomingCall.svelte";
  import SidebarGroups from "./SidebarGroups.svelte";
  import UpdateNotes from "./UpdateNotes.svelte";
  import WorkspaceIcon from "./WorkspaceIcon.svelte";
  import { avatarStatus, canPost, displayName, presence, unreadLabel } from "./presentation.js";

  let { ui, changelog } = $props();
  let profileOpen = $state(false);
  let workspaceOpen = $state(false);
  let updateMenuOpen = $state(false);
  let profileButton = $state();
  let updateButton = $state();
  let refreshButton = $state();
  let updateNotes;
  const work = $derived($ui.workspace);
  const name = $derived(work?.name || ($ui.data ? "Super Simple Chat" : "Workspace"));
  const me = $derived($ui.data?.me);
  const admin = $derived(["owner", "admin"].includes($ui.data?.role));
  const channel = $derived($ui.channel);
  const compose = $derived($ui.dm);
  const RecipientBrowser = $derived(compose?.browser);
  const details = $derived($ui.details);
  const dm = $derived(channel?.kind === "dm");
  const canWrite = $derived(!channel || canPost(channel));
  const status = $derived(avatarStatus(me, $ui.now));
  const alternate = $derived(me?.display_name && me.display_name !== me.name
    ? me.show_display ? me.name : me.display_name.startsWith("@") ? me.display_name : "@" + me.display_name : "");
  const unreadOther = $derived(($ui.data?.unread_by_workspace || []).reduce((sum, row) =>
    sum + (row.workspace === work?.id ? 0 : row.unread), 0));
  const unreadDescription = $derived(unreadOther ? ", " + unreadLabel(unreadOther) + " unread in other workspaces" : "");
  const snoozing = $derived($ui.snoozing);
  const activityLabel = $derived("Activity" + ($ui.unread ? ", " + unreadLabel($ui.unread) + " unread" : "") +
    (snoozing ? ", notifications snoozed" : ""));
  const canJoinCall = $derived(channel?.joined && !channel.archived && channel.room);
  const canStartCall = $derived(canPost(channel));
  const appleKeyboard = /^(mac|ip)/i.test(navigator.userAgentData?.platform || navigator.platform);
  const sendWithEnter = $derived($ui.sendWithEnter !== false);
  const fullThread = $derived(Boolean($ui.mobileThread && $ui.drawerOpen && $ui.drawerThread));
  const navigationHidden = $derived(fullThread || ($ui.mobileSidebar && !$ui.sideOpen));
  const appUpdate = $derived($ui.appUpdate);

  $effect(() => {
    if (!appUpdate || appUpdate.release || navigationHidden) updateMenuOpen = false;
  });

  async function openUpdate() {
    if (appUpdate.release) updateNotes.show(updateButton);
    else {
      updateMenuOpen = !updateMenuOpen;
      if (updateMenuOpen) {
        await tick();
        refreshButton?.focus();
      }
    }
  }

  function openChangelog() {
    profileOpen = false;
    updateNotes.show(profileButton, "changelog");
  }

  function dismissUpdateMenu(event) {
    if (event.key !== "Escape" || !updateMenuOpen) return;
    event.preventDefault();
    event.stopPropagation();
    updateMenuOpen = false;
    updateButton.focus();
  }

  export function navigateUpdate(state) {
    return updateNotes.navigate(state);
  }

  function closeMenus({ target }) {
    if (!(target instanceof Element)) return;
    if (!target.closest("#profile-toggle")) profileOpen = false;
    if (!target.closest("#rail-workspace, #workspace-toggle")) workspaceOpen = false;
    if (!target.closest(".rail-update")) updateMenuOpen = false;
  }
</script>

<svelte:window onclick={closeMenus} onchat-close-profile={() => profileOpen = false}
  onchat-close-workspace={() => workspaceOpen = false} />

<div id="shell" class="shell" inert={$ui.progressing}>
<header class="top" inert={fullThread}>
    <div class="top-left">
    <button id="mobile-sidebar" type="button" data-do="sidebar" aria-controls="workspace-sidebar" aria-expanded={$ui.sideOpen}><i class="icon i-menu" aria-hidden="true"></i><span id="mobile-workspace-icon" aria-hidden="true">{#if work?.icon_version}<WorkspaceIcon workspace={work} />{/if}</span><span id="mobile-workspace-name">{name}</span><span class="workspace-unread-dot" data-other-workspace-unread hidden={!unreadOther} aria-hidden="true"></span><span class="sr-only"> navigation</span><span id="mobile-workspace-unread-label" class="sr-only" hidden={!unreadOther}>{unreadDescription}</span></button>
    <div class="top-nav">
        <button class="icon-button top-button" type="button" data-do="back" title="Go back" aria-label="Go back"><i class="icon i-arrow-left" aria-hidden="true"></i></button>
        <button class="icon-button top-button" type="button" data-do="forward" title="Go forward" aria-label="Go forward"><i class="icon i-arrow-right" aria-hidden="true"></i></button>
        <button class="icon-button top-button recent-trigger" type="button" data-do="recent" title="Recent chats" aria-label="Recent chats" aria-haspopup="dialog" aria-expanded="false"><i class="icon i-clock" aria-hidden="true"></i><span>Recent</span></button>
    </div>
    </div>
    <button id="top-search" class="search-trigger" type="button" data-do="search"><i class="icon i-search" aria-hidden="true"></i><span>Search in {work?.name || "workspace"}</span><kbd>⌘ K</kbd></button>
    <div class="top-right">
        <span class="network" id="network" hidden={$ui.online}><i class="icon i-wifi-off" aria-hidden="true"></i> Offline</span>
        <button class="icon-button mobile-search" type="button" data-do="search" aria-label="Search workspace"><i class="icon i-search" aria-hidden="true"></i></button>
        <button class="icon-button top-button" data-do="help" title="Workspace help" aria-label="Workspace help"><i class="icon i-circle-help" aria-hidden="true"></i></button>
        <button id="activity-button" class="icon-button activity-trigger" type="button" data-do="activity" title={snoozing ? "Activity · Notifications snoozed" : "Activity"} aria-label={activityLabel} class:snoozed={snoozing}><i class="icon i-bell" aria-hidden="true"></i><span data-activity-count hidden={!$ui.unread}>{unreadLabel($ui.unread || 0)}</span></button>
        <div class="profile-wrap">
            <button class="top-profile" type="button" aria-label="Profile menu" bind:this={profileButton} onclick={() => profileOpen = !profileOpen} aria-expanded={profileOpen} id="profile-toggle">
                {#if me}<Avatar person={me} presence={presence(me, "seen", $ui.now)} now={$ui.now} />{:else}<span class="avatar lavender">·</span>{/if}
            </button>
            <div class="pop-menu align-right account-menu" aria-label="Account actions" hidden={!profileOpen} inert={!profileOpen}>
                <div id="profile-label">
                    {#if me}
                        <div class="account-summary"><Avatar person={me} presence={presence(me, "seen", $ui.now)} now={$ui.now} />
                            <div><b>{displayName(me, me.show_display)}{#if alternate} <span class="alternate-name">({alternate})</span>{/if}</b><small>{me.email}</small></div>
                        </div>
                        {#if status.emoji || status.text || snoozing}
                            <div class="account-statuses">
                                {#if status.emoji || status.text}<span class="account-status">{status.emoji} {status.text}</span>{/if}
                                {#if snoozing}<span class="account-status account-snoozed"><i class="icon i-clock" aria-hidden="true"></i> Notifications snoozed</span>{/if}
                            </div>
                        {/if}
                    {/if}
                </div>
                <div class="account-menu-group">
                    <button type="button" data-do="own-profile"><i class="icon i-users" aria-hidden="true"></i> View my profile</button>
                    <button type="button" data-do="status"><i class="icon i-smile" aria-hidden="true"></i> Set status and availability</button>
                    <button type="button" data-do="preferences"><i class="icon i-settings" aria-hidden="true"></i> Preferences</button>
                </div>
                <div class="account-menu-group">
                    <button type="button" data-do="scheduled"><i class="icon i-clock" aria-hidden="true"></i> Scheduled messages</button>
                    <button type="button" data-do="archived"><i class="icon i-folder-open" aria-hidden="true"></i> Archived conversations</button>
                </div>
                <div class="account-menu-group account-menu-footer">
                    <button type="button" onclick={openChangelog} aria-haspopup="dialog" aria-controls="app-update-notes"><i class="icon i-newspaper" aria-hidden="true"></i> What’s new</button>
                    <button type="button" data-do="install"><i class="icon i-download" aria-hidden="true"></i> Install Super Simple Chat</button>
                    <button type="button" data-do="help" class="mobile-profile-action"><i class="icon i-circle-help" aria-hidden="true"></i> Help</button>
                    <button type="button" data-do="signout"><i class="icon i-log-out" aria-hidden="true"></i> Sign out</button>
                </div>
            </div>
        </div>
    </div>
</header>
<main class="body-grid" id="body-grid" class:side-open={$ui.sideOpen} class:thread-open={$ui.drawerOpen && !!$ui.drawerThread}
    class:thread-drawer={!!$ui.drawerThread} class:no-drawer={!$ui.drawerOpen}>
    <nav class="rail" aria-label="Workspace navigation" inert={navigationHidden}>
        <div class="rail-top">
            <button class="rail-workspace" id="rail-workspace" type="button"
              title={"Switch workspace" + unreadDescription} aria-label={"Switch workspace" + unreadDescription}
              onclick={() => workspaceOpen = !workspaceOpen} aria-expanded={workspaceOpen}><span id="rail-workspace-icon" aria-hidden="true"><WorkspaceIcon workspace={work} /></span><span class="workspace-unread-dot" data-other-workspace-unread hidden={!unreadOther} aria-hidden="true"></span></button>
            <div class="rail-rule"></div>
            <button class="rail-button" class:active={$ui.view === "chat"} type="button" data-do="chat" title="Home"><i class="icon i-house" aria-hidden="true"></i><span>Home</span></button>
            <button class="rail-button" class:active={$ui.view === "dms"} type="button" data-do="dms" title="Direct messages"><i class="icon i-messages-square" aria-hidden="true"></i><span>DMs</span></button>
            <button class="rail-button" class:active={$ui.view === "saved"} type="button" data-do="saved" title="Saved messages"><i class="icon i-bookmark" aria-hidden="true"></i><span>Saved</span></button>
            <button class="rail-button" class:active={$ui.view === "analytics"} hidden={!admin} type="button" data-do="analytics" title="Workspace analytics"><i class="icon i-chart-no-axes-column" aria-hidden="true"></i><span>Insights</span></button>
        </div>
        <div class="rail-bottom">
            {#if appUpdate}
                <div class="rail-update" onfocusout={(event) => {
                    if (!event.currentTarget.contains(event.relatedTarget)) updateMenuOpen = false;
                }}>
                    <button class="rail-button" type="button" title="Update available" aria-label="Update available"
                      aria-haspopup={appUpdate.release ? "dialog" : undefined}
                      aria-controls={appUpdate.release ? "app-update-notes" : "app-update-menu"}
                      aria-expanded={appUpdate.release ? undefined : updateMenuOpen} bind:this={updateButton}
                      onclick={openUpdate} onkeydown={dismissUpdateMenu}><i class="icon i-newspaper" aria-hidden="true"></i><span>Updates</span></button>
                    {#if !appUpdate.release}
                        <div class="pop-menu app-update-menu" id="app-update-menu" hidden={!updateMenuOpen} inert={!updateMenuOpen}>
                            <button type="button" bind:this={refreshButton} onclick={() => $ui.online && appUpdate.apply()} onkeydown={dismissUpdateMenu}
                              aria-disabled={!$ui.online}>
                                <i class="icon i-rotate-ccw" aria-hidden="true"></i> {$ui.online ? "Refresh to update now" : "Reconnect to update"}
                            </button>
                        </div>
                    {/if}
                </div>
            {/if}
            <button class="rail-button" class:active={$ui.view === "settings" || $ui.view === "bots"} hidden={!admin} type="button" data-do="settings" title="Workspace settings"><i class="icon i-settings" aria-hidden="true"></i><span>Settings</span></button>
        </div>
    </nav>
    <aside class="sidebar" id="workspace-sidebar" aria-label="Channels and conversations" inert={navigationHidden}>
        <div class="panel-resizer" data-resize="sidebar" role="separator" tabindex="0" aria-label="Resize channel sidebar" aria-orientation="vertical" aria-controls="workspace-sidebar"></div>
        <div class="workspace-head">
            <button id="workspace-toggle" class="workspace-title" onclick={() => workspaceOpen = !workspaceOpen} aria-expanded={workspaceOpen}><span>{name}</span><i class="icon i-chevron-down" aria-hidden="true"></i></button>
            <button class="icon-button new-chat" type="button" data-do="dms" title="New message" aria-label="New message"><i class="icon i-square-pen" aria-hidden="true"></i></button>
        </div>
        <div class="side-scroll" id="side-scroll">
            <div class="side-primary">
                <button class="sidebar-recent" type="button" data-do="recent" aria-haspopup="dialog" aria-expanded="false"><i class="icon i-clock" aria-hidden="true"></i> Recent chats</button>
                <button class="sidebar-activity" type="button" data-do="activity" aria-label={activityLabel} aria-current={$ui.view === "activity" ? "page" : undefined}><i class="icon i-bell" aria-hidden="true"></i> Activity
                    {#if $ui.unread}<span class="count">{unreadLabel($ui.unread)}</span>{/if}
                </button>
                <button data-do="threads" aria-current={$ui.view === "threads" ? "page" : undefined}><i class="icon i-messages-square" aria-hidden="true"></i> Threads</button>
                <button data-do="people" aria-current={$ui.view === "people" ? "page" : undefined}><i class="icon i-users" aria-hidden="true"></i> People</button>
                <button data-do="channels" aria-current={$ui.view === "channels" ? "page" : undefined}><i class="icon i-hash" aria-hidden="true"></i> Channels</button>
                <button data-do="files" aria-current={$ui.view === "files" ? "page" : undefined}><i class="icon i-files" aria-hidden="true"></i> Files</button>
            </div>
            <SidebarGroups data={$ui.data} workspace={work} active={!$ui.panel ? channel?.id : undefined} now={$ui.now} collapsed={$ui.collapsed} />
        </div>
    </aside>
    <section class="content" id="content" inert={fullThread}>
        <section class="conversation" id="conversation" aria-label="Conversation" hidden={$ui.panel}>
            <header class="channel-header">
                {#if compose}<div class="channel-heading"><h1>New direct message</h1></div>{/if}
                <div class="channel-heading" hidden={Boolean(compose)}><span id="channel-badge" class="channel-badge">
                    {#if dm && channel.avatar_user}
                        <button type="button" class="header-contact" data-do="mention-profile" data-user={channel.avatar_user}
                          aria-haspopup="dialog" aria-label="View profile for {channel.name}"><ConversationBadge {channel} now={$ui.now} /></button>
                    {:else}<ConversationBadge {channel} now={$ui.now} />{/if}
                </span>
                    <div><h1><button id="channel-title" type="button" data-do="details" aria-controls="drawer" aria-expanded={$ui.drawerOpen}><span id="channel-name" title={dm && !channel.group_dm && channel.alternate_name ? "(" + channel.alternate_name + ")" : undefined}>{channel?.name || "Loading…"}</span><i class="icon i-chevron-down" aria-hidden="true"></i></button></h1><p id="channel-topic">{#if channel}{dm ? (channel.group_dm ? "Group message" : channel.alternate_name
                        ? "(" + channel.alternate_name + ") · Direct message" : "Direct message") : channel.topic || "Channel conversation"}{/if}</p></div>
                </div>
                <div class="channel-tools" hidden={Boolean(compose)}>
                    <div class="face-stack" id="face-stack" aria-label="Channel members">
                        {#each (details?.members || []).slice(0, 3) as member (member.id)}
                            <button type="button" class="header-contact" data-do="mention-profile" data-user={member.id}
                              aria-haspopup="dialog" aria-label="View profile for {displayName(member, details.show_display)}"><Avatar person={member} /></button>
                        {/each}
                        {#if details?.member_count}<button type="button" class="face-count" data-do="details" title="Channel members"
                            aria-label="Channel members">{details.member_count}</button>{/if}
                    </div>
                    {#if canJoinCall || canStartCall}
                        <span class="header-divider"></span>
                        <div class="call-tools">
                            {#if canJoinCall}
                                <button class="call-button join-call-button" type="button" data-do="join-call" aria-label="Join call" disabled={!$ui.online}
                                  title={!$ui.online ? "Calls are unavailable offline" : channel.room_mode === "voice" ? "Join audio call" : "Join video call"}><CallIcon mode={channel.room_mode} /><span>Join call</span></button>
                            {:else}
                                {#key channel.id}
                                    <CallSplitButton mode={me?.call_mode === "voice" ? "voice" : "video"} online={$ui.online} />
                                {/key}
                            {/if}
                        </div>
                    {/if}
                    <button class="icon-button details-button" class:selected={$ui.drawerOpen} aria-expanded={$ui.drawerOpen} data-do="details" aria-label="Toggle channel details" title="Channel details"><i class="icon i-panel-right" aria-hidden="true"></i></button>
                </div>
                {#if compose}
                    <div class="dm-compose-actions">
                        {#if compose.existing}<button class="secondary" type="button" data-do="open-dm" aria-label="Open conversation" title="Open conversation"><span>Open conversation</span><i class="icon i-arrow-right" aria-hidden="true"></i></button>{/if}
                        <button class="secondary" type="button" data-do="cancel-dm">Cancel</button>
                    </div>
                {/if}
            </header>
            {#if RecipientBrowser && work}
                <RecipientBrowser view="dm" read={compose.read} base={'/w/' + work.id} label="Find a teammate"
                    picked={compose.recipients} onPick={compose.pick} />
            {/if}
            <div id="channel-preview">
                {#if channel && !dm && !channel.joined && !channel.archived && details}
                    <div class="channel-preview-banner">
                        <span class="directory-channel-icon"><ConversationBadge {channel} now={$ui.now} /></span>
                        <div><strong>You’re previewing #{channel.name}</strong><p>{channel.topic || "Read the conversation and see if it’s a good fit."}</p>
                            <small>{channel.kind === "private" ? "Private channel" : "Public channel"} · {details.member_count} {details.member_count === 1 ? "member" : "members"}</small>
                        </div>
                        {#if channel.kind !== "private" && $ui.data?.role !== "guest"}
                            <button type="button" class="primary" data-do="join-channel"><i class="icon i-plus" aria-hidden="true"></i> Join channel</button>
                        {/if}
                    </div>
                {/if}
            </div>
            {#if $ui.resourcesLoading}
                <div class="channel-resources resource-skeleton loading-skeleton" aria-hidden="true"><span></span><span></span><span></span></div>
            {/if}
            <div id="channel-resources"></div>
            <div id="call-banner" class="call-banner" hidden={!channel?.joined || !channel?.room}><i class="icon i-video" aria-hidden="true"></i><span>There’s a meeting in this conversation.</span><button type="button" data-do="join-call" disabled={!$ui.online}>Join call</button></div>
            <div class="timeline-window">
                <div class="chat-scroll" id="chat-scroll" tabindex="0" aria-label="Conversation messages"><div id="timeline" aria-live="polite"></div></div>
                {#if compose?.pending || $ui.timelineLoading}
                    <div class="timeline-loading"><Loading label={compose?.pending ? "Looking up conversation…" : "Loading messages…"} /></div>
                {:else if compose?.error}
                    <div class="timeline-placeholder"><EmptyState compact icon="exclamation-circle" role="alert" message={compose.error} /></div>
                {:else if compose && !channel}
                    <div class="timeline-placeholder"><EmptyState compact role="status" icon={compose.ready ? "chat-bubble-left-right" : "users"}
                      message={compose.ready ? "This will start a new conversation." : "Choose a recipient to write a message."} /></div>
                {/if}
                <button class="secondary timeline-latest" type="button" id="timeline-latest" data-do="latest" hidden={!$ui.anchored} inert={!$ui.anchored}>Jump to newest <i class="icon i-arrow-down" aria-hidden="true"></i></button>
            </div>
            <section class="scheduled-inline" id="conversation-scheduled" aria-label="Scheduled messages" hidden></section>
            <div class="conversation-notice" id="archived-notice" hidden={!channel?.archived}>This channel is archived. Use conversation details to restore it.</div>
            {#if channel?.joined && !channel.archived && !canWrite}
                <div class="conversation-notice">Posting is restricted in this channel.</div>
            {/if}
            <div class="composer-area" id="composer-area" hidden={!canWrite}>
                <p class="timezone-notice" id="timezone-notice" aria-live="polite" hidden={!$ui.timezone}>{$ui.timezone || ""}</p>
                <div class="command-reply" id="command-reply" role="status" hidden={!$ui.commandReply}><div><strong>Only visible to you</strong><p>{$ui.commandReply || ""}</p></div>
                    <button class="icon-button" type="button" data-do="dismiss-command" aria-label="Dismiss command reply"><i class="icon i-x" aria-hidden="true"></i></button>
                </div>
                <p class="typing-notice" id="conversation-typing" role="status" hidden={!$ui.typing}>{$ui.typing || ""}</p>
                <form id="composer" class="composer" inert={Boolean(compose && !compose.ready)}>
                    <div id="composer-context" class="composer-context" hidden={!$ui.quote && !$ui.editing}>
                        <i class="icon i-{$ui.editing ? "edit" : "quote"}" data-compose-context-icon aria-hidden="true"></i>
                        <div><strong data-compose-context-title>{$ui.editing ? "Editing message" : $ui.quote ? "Quoting " + $ui.quote.author : ""}</strong><p data-compose-context-preview hidden={!$ui.quote?.snippet}>{$ui.quote?.snippet || ""}</p></div>
                        <button class="icon-button" type="button" data-do="cancel-context" aria-label="Cancel"><i class="icon i-x" aria-hidden="true"></i></button>
                    </div>
                    <ScheduledEdit />
                    <ComposerFormat />
                    <div class="composer-input"><textarea id="message-body" name="body" rows="2" maxlength="32000" aria-label="Message" placeholder="Write a message"></textarea></div>
                    <ComposerActions />
                </form>
                <button class="composer-hint" type="button" data-do="toggle-send-enter" hidden={$ui.hideComposerHint}
                  aria-label="Send messages with Enter" aria-pressed={sendWithEnter}
                  title={sendWithEnter ? `Use ${appleKeyboard ? "Command" : "Ctrl"}+Enter to send` : "Use Enter to send"}>
                    {#if sendWithEnter}<kbd>Shift</kbd> + <kbd>Enter</kbd> for a new line
                    {:else}<kbd>{appleKeyboard ? "⌘" : "Ctrl"}</kbd> + <kbd>Enter</kbd> to send{/if}
                </button>
            </div>
        </section>
        <section class="panel-page" id="panel-page" hidden={!$ui.panel}></section>
    </section>
    <aside class="drawer" id="drawer" aria-label={$ui.drawerThread ? "Thread" : "Channel details"} inert={!$ui.drawerOpen}>
        <div class="panel-resizer" data-resize="drawer" role="separator" tabindex="0" aria-label="Resize details panel" aria-orientation="vertical" aria-controls="drawer"></div>
        <div class="drawer-head">
            <div><h2 id="drawer-title" tabindex="-1">{$ui.drawerThread ? "Thread" : dm && details ? "Conversation details" : "Channel details"}</h2>
                <p id="thread-conversation" hidden={!$ui.drawerThread || !channel}>{$ui.drawerThread && channel
                    ? (dm ? "" : "#") + channel.name : ""}</p></div>
            <button type="button" class="icon-button drawer-close" data-do="close-drawer" aria-label={$ui.drawerThread ? ($ui.mobileThread ? "Back to conversation" : "Close thread") : "Close details"}>
                <i class="icon i-x" aria-hidden="true"></i><i class="icon i-arrow-left" aria-hidden="true"></i>
            </button>
        </div>
        <div class="drawer-scroll" id="drawer-body"></div>
    </aside>
</main>
<button type="button" class="side-dismiss" data-do="dismiss-side" aria-label="Close side panel" tabindex="-1"></button>
<div class="pop-menu workspace-menu" id="workspace-menu" hidden={!workspaceOpen || fullThread} inert={!workspaceOpen || fullThread}>
    <div class="pop-profile"><b>Workspaces</b></div>
    {#each ($ui.data?.workspaces || []) as workspace (workspace.id)}
        {@const count = $ui.data.unread_by_workspace?.find((row) => row.workspace === workspace.id)?.unread || 0}
        <button type="button" data-switch={workspace.id} aria-current={workspace.id === work?.id ? "true" : undefined}>
            <WorkspaceIcon {workspace} />
            <span class="workspace-menu-name">{workspace.name}</span>
            <span class="workspace-unread-count" data-workspace-unread hidden={!count} aria-hidden="true">{unreadLabel(count)}</span>
            <span class="sr-only" data-workspace-unread-label hidden={!count}>{count ? ", " + unreadLabel(count) + " unread notifications" : ""}</span>
            {#if workspace.id === work?.id}<i class="icon i-check" aria-hidden="true"></i>{/if}
        </button>
    {/each}
    {#if !$ui.data?.dedicated_workspace && work && $ui.data?.role === "owner"}
        <button type="button" data-do="new-workspace"><i class="icon i-plus" aria-hidden="true"></i> Create workspace</button>
    {/if}
</div>
</div>
<div class="page-progress" id="page-progress" role="status" tabindex="-1" hidden={!$ui.progressVisible}><div class="loading-status"><span class="loading-spinner" aria-hidden="true"></span><span>{$ui.progressLabel || "Loading…"}</span></div></div>
<dialog id="dialog" class="dialog"><div id="dialog-body"></div></dialog>
<UpdateNotes bind:this={updateNotes} update={appUpdate} {changelog} mobile={$ui.mobileThread} online={$ui.online} />
<dialog id="attachment-viewer" class="dialog attachment-viewer" aria-labelledby="attachment-title"></dialog>
<dialog id="meeting" class="meeting" aria-labelledby="meeting-title"><div id="meeting-body"></div></dialog>
<section class="meeting-mini" id="meeting-mini" aria-label="Active call" inert={$ui.progressing || !$ui.meeting.visible} hidden={!$ui.meeting.visible}
  data-screen={String(Boolean($ui.meeting.screen))}>
    <div class="meeting-mini-preview" data-mini-grab>
        <video autoplay playsinline muted hidden={!$ui.meeting.hasVideo} aria-label="Live call preview"></video>
        <span class="meeting-mini-signal" hidden={$ui.meeting.hasVideo}><i class="icon i-video" aria-hidden="true"></i><span>Call in progress</span></span>
        <span class="meeting-mini-live" aria-hidden="true"><span></span> Live</span>
    </div>
    <div class="meeting-mini-toolbar">
        <button type="button" class="meeting-mini-title" data-call="restore"><span data-mini-title>{$ui.meeting.title || ""}</span><small>Return to call</small></button>
        <button type="button" class="icon-button" data-mini-grab aria-label="Move call preview with arrow keys" title="Drag to move"><i class="icon i-chevrons-up-down" aria-hidden="true"></i></button>
        <button type="button" class="icon-button" data-call="mic" aria-label={$ui.meeting.mic !== false ? "Mute microphone" : "Unmute microphone"}><i class="icon i-{$ui.meeting.mic !== false ? "mic" : "mic-off"}" aria-hidden="true"></i></button>
        <button type="button" class="icon-button meeting-mini-leave" data-call="leave" aria-label="Leave call"><i class="icon i-phone-off" aria-hidden="true"></i></button>
    </div>
</section>
{#if $ui.incomingCall}{#key $ui.incomingCall.room}<IncomingCall call={$ui.incomingCall} />{/key}{/if}
<div id="toast" class="toast" role="status" hidden={!$ui.toastVisible} inert={!$ui.toastVisible}>{$ui.toast || ""}</div>
