<script>
  import { onMount, tick, untrack } from "svelte";
  import Avatar from "../workspace/Avatar.svelte";
  import { callSounds, messageSounds, previewSound } from "../media/notification-sounds.js";
  import { bindMentions, configurePush, localDateTime, mentionPayload, preparePush, restoreMentionPayload } from "./account.js";
  import { modified, presence } from "./presentation.js";

  let { data, base, api, onTab, onSave, onUpload, toast, queued, discardJob, workspaceId, tabScroll } = $props();
  const tab = $derived(data.tab);
  const section = $derived(data.sections.find(s => s.id === tab));
  let account = $state(untrack(() => data.account));
  let showAvatars = $state(untrack(() => Boolean(account.show_message_avatars ?? true)));
  let compact = $state(untrack(() => Boolean(account.compact)));
  let photo = $state(untrack(() => data.account));
  let busy = $state(false);
  let displayNameInput, displayNameError = $state("");
  let nav, bio = $state(), bioCount = $state(0);
  let expiry = $state(untrack(() => (account.status_until > Date.now() / 1000 ? "custom" : "0")));
  let activeStatus = $derived(!account.status_until || account.status_until > Date.now() / 1000);
  let device = $state.raw(null);
  let pushStatus = $state("Checking push availability…");
  let messageSound = $state(untrack(() => account.message_sound || "off"));
  let callSound = $state(untrack(() => account.call_sound || "orbit"));
  let stopPreview;
  let jobs = $state(untrack(() => data.tab === "advanced" ? queued().filter(job => job.workspace === workspaceId && !job.sent) : []));
  const dateValue = stamp => stamp ? localDateTime(stamp) : "";
  const sections = {
    home: [["unread_only", "Show only unread conversations and the current conversation", false]],
    navigation: [["rail_labels", "Show labels in the workspace navigation rail", true]],
    accessibility: [["reduced_motion", "Reduce animation", false], ["high_contrast", "Strengthen interface borders and secondary text", false]],
    reading: [["mark_read", "Mark conversations as read when I open them", true]],
    advanced: [["send_enter", "Press Enter to send messages", true], ["format_toolbar", "Show the formatting toolbar above message fields", true],
      ["timezone_warning", "Warn when it’s outside a direct-message recipient’s local working hours", true]],
  };

  onMount(() => {
    tick().then(() => {
      if (!nav?.isConnected) return;
      if (tabScroll !== undefined) {
        nav.scrollLeft = tabScroll;
        return;
      }
      const selected = nav.querySelector("[aria-current]");
      if (selected) nav.scrollLeft = Math.max(0, selected.getBoundingClientRect().right - nav.getBoundingClientRect().right + 8);
    });
    let releaseMentions;
    if (bio) {
      restoreMentionPayload(bio, account.bio || "");
      bioCount = bio.value.length;
      releaseMentions = bindMentions(bio, bio.closest(".profile-bio"), api, () => base);
    }
    let alive = true;
    if (tab === "notifications") preparePush(api).then(current => {
      if (!alive) return;
      device = current;
      pushStatus = current.bytes ? (current.subscription ? "Push is enabled on this device." : "Push is available on this device.")
        : "Web Push needs to be configured by your administrator.";
    }).catch(error => { if (alive) pushStatus = error.message; });
    return () => { alive = false; releaseMentions?.(); stopPreview?.(); };
  });

  async function playPreview(sound) {
    stopPreview?.();
    try {
      stopPreview = await previewSound(sound);
      if (!stopPreview) toast("Audio is unavailable in this browser.");
    } catch { toast("Couldn’t play the sound."); }
  }

  async function updatePush(enable) {
    busy = true;
    try {
      await configurePush(api, enable, device);
      device = { ...device };
      pushStatus = device.subscription ? "Push is enabled on this device." : "Push is disabled on this device.";
      toast(enable ? "Push enabled on this device." : "Push disabled on this device.");
    } catch (error) { toast(error.message); }
    finally { busy = false; }
  }

  async function testPush() {
    busy = true;
    try {
      await api("/notifications/push/test", { endpoint: device.subscription.endpoint });
      pushStatus = "Test sent. Check this device’s notifications.";
    } catch (error) {
      pushStatus = error.message;
    } finally { busy = false; }
  }

  async function save(action, payload) {
    if (busy) return;
    busy = true;
    try {
      const next = await onSave(action, payload);
      if (next) { account = next; photo = next; }
      if (action === "profile") displayNameError = "";
      if (action === "status") expiry = next?.status_until > Date.now() / 1000 ? "custom" : "0";
    } catch (error) {
      if (action === "profile" && error.status === 409) {
        if (displayNameInput?.value === payload.display_name) {
          displayNameError = error.message;
          await tick();
          displayNameInput?.focus();
        }
      } else toast(error.message);
    }
    finally { busy = false; }
  }

  function submit(event) {
    event.preventDefault();
    const form = event.currentTarget, action = form.dataset.account;
    const fields = Object.fromEntries(new FormData(form));
    for (const input of form.querySelectorAll("input[type=checkbox]")) fields[input.name] = input.checked && !input.disabled;
    if (action === "profile") fields.bio = mentionPayload(bio);
    if (action === "status") {
      fields.until = expiry === "custom" ? Math.round(new Date(fields.expires) / 1000) :
        Number(expiry) ? Math.round(Date.now() / 1000) + Number(expiry) : 0;
      delete fields.expiry;
      delete fields.expires;
    }
    if (action === "notifications") {
      fields.paused_until = fields.pause ? Math.round(new Date(fields.pause) / 1000) : 0;
      delete fields.pause;
    }
    return save(action, fields);
  }

  async function clearStatus(form) {
    await save("status", { emoji: "", status: "", until: 0, snooze: false });
    if (!account.status_text && !account.status_emoji) {
      form.elements.status.value = "";
      form.elements.emoji.value = "";
    }
  }

  async function avatar(file) {
    if (busy) return;
    busy = true;
    try { photo = file ? await onUpload(file) : await onSave("avatar-remove", {}); }
    catch (error) { toast(error.message); }
    finally { busy = false; }
  }

  function navigate(event, id) {
    if (modified(event)) return;
    event.preventDefault();
    onTab(id).catch(error => toast(error.message));
  }
</script>

{#snippet field(label, key, value, max, extra = {})}
  <label>{label}<input name={key} value={value || ""} maxlength={max} {...extra}></label>
{/snippet}
{#snippet check(key, label, initial)}
  <label class="preference-check"><input name={key} type="checkbox" checked={Boolean(account[key] ?? initial)}
    aria-describedby={key === "reduced_motion" ? "motion-hint" : undefined}><span>{label}</span></label>
  {#if key === "reduced_motion"}<p class="setting-note" id="motion-hint">Your device’s reduced-motion setting is always respected.</p>{/if}
{/snippet}
{#snippet choices(key, label, value, options)}
  <label>{label}<select name={key} aria-label={label} value={value || options[0][0]}>
    {#each options as [id, text]}<option value={id}>{text}</option>{/each}
  </select></label>
{/snippet}

<section class="wide-page preferences-page" data-preferences={tab}>
  <header class="panel-heading"><h1 tabindex="-1">Preferences</h1>
    {#if data.workspace}<p>You’re editing preferences for {data.workspace.name}.</p>{/if}
  </header>
  <div class="preferences-layout">
    <nav class="preference-tabs" aria-label="Preferences sections" bind:this={nav}>
      {#each data.sections as entry}
        <a href={data.workspace ? '/app/' + data.workspace.url_key + '/preferences/' + entry.id : '/?view=preferences&tab=' + entry.id}
          data-preference-tab={entry.id} aria-current={entry.id === tab ? "page" : undefined} onclick={e => navigate(e, entry.id)}>{entry.label}</a>
      {/each}
    </nav>
    <div class="preference-content"><h2>{section.label}</h2><p>{section.intro}</p>
      {#if tab === "profile"}
        <section class="preference-card">
          <div class="profile-photo"><Avatar person={photo} presence={presence(photo)} />
            <div><b>Profile photo</b><p>PNG, JPEG or WebP · up to 4 MiB</p></div>
            <div class="profile-photo-actions"><label class="secondary photo-upload">Upload photo
              <input data-avatar-upload type="file" name="avatar" accept="image/png,image/jpeg,image/webp" disabled={busy}
                onchange={e => { const file = e.currentTarget.files[0]; e.currentTarget.value = ""; if (file) avatar(file); }}>
            </label>
              {#if photo.avatar_version}<button type="button" class="secondary" disabled={busy} data-avatar-remove onclick={() => avatar(null)}>Remove</button>{/if}
            </div>
          </div>
          <form class="form-stack" data-account="profile" onsubmit={submit}>
            <div class="profile-name-fields">
              {@render field("First name", "first_name", account.first_name || account.name, 80, { required: true })}
              {@render field("Last name", "last_name", account.last_name, 80)}
            </div>
            <div>
              <label>Display name<input name="display_name" value={account.display_name || ""} maxlength="80"
                bind:this={displayNameInput} oninput={() => displayNameError = ""}
                aria-invalid={displayNameError ? "true" : undefined}
                aria-describedby={displayNameError ? "display-name-error" : undefined}></label>
              {#if displayNameError}
                <p class="form-error" id="display-name-error" role="alert">{displayNameError}</p>
              {/if}
            </div>
            {@render field("Job title", "job_title", account.job_title, 100)}
            <div class="profile-name-fields">
              {@render field("Pronouns", "pronouns", account.pronouns, 48, { placeholder: "Optional" })}
              {@render field("Location", "location", account.location, 100, { placeholder: "Optional" })}
            </div>
            <div class="profile-bio"><label for="profile-bio">About me</label>
              <textarea id="profile-bio" name="bio" rows="4" maxlength="600" aria-describedby="profile-bio-hint"
                placeholder="Tell your teammates a little about yourself" bind:this={bio} oninput={e => bioCount = e.currentTarget.value.length}></textarea>
              <div class="profile-bio-footer"><span id="profile-bio-hint">Use @ to mention a teammate.</span><span data-bio-count>{bioCount} / 600</span></div>
            </div>
            <div class="preference-actions"><button class="primary" type="submit" disabled={busy}>Save profile</button></div>
          </form>
        </section>
      {:else if tab === "status"}
        <section class="preference-card"><h3>Custom status</h3>
          <form class="form-stack" data-account="status" onsubmit={submit}>
            <div class="status-fields">
              {@render field("Emoji", "emoji", activeStatus && account.status_emoji, 32, { placeholder: "☕" })}
              {@render field("Status", "status", activeStatus && account.status_text, 120, { placeholder: "What are you up to?" })}
            </div>
            <div class="status-suggestions" aria-label="Suggested status emoji">
              {#each [["💬","Available"],["📅","In a meeting"],["☕","On a break"],["🎧","Focusing"],["🌴","On vacation"],["🏠","Working remotely"],["🤒","Out sick"]] as [emoji, label]}
                <button type="button" class="secondary" aria-label={label} data-status-emoji={emoji} onclick={e => e.currentTarget.form.elements.emoji.value = emoji}>{emoji}</button>
              {/each}
              <button type="button" data-do="status-emoji" class="secondary"><i class="icon i-smile" aria-hidden="true"></i> Browse emoji</button>
            </div>
            <label>Clear after<select name="expiry" bind:value={expiry}>
              {#each [["0","Never"],["1800","30 minutes"],["3600","1 hour"],["14400","4 hours"],["86400","Tomorrow"],["604800","One week"],["custom","Custom date and time"]] as [value,label]}
                <option {value}>{label}</option>
              {/each}
            </select></label>
            <label data-status-expiration hidden={expiry !== "custom"}>Custom expiration<input name="expires" type="datetime-local"
              value={dateValue(activeStatus && account.status_until)} required={expiry === "custom"} disabled={expiry !== "custom"}></label>
            <label class="preference-check"><input name="snooze" type="checkbox" disabled={expiry === "0"}
              checked={expiry !== "0" && activeStatus && Boolean(account.status_snooze)}><span>Snooze notifications until my status clears</span></label>
            <p class="setting-note">Choose when your status clears to pause push notifications and email digests. Activity stays visible.</p>
            <div class="preference-actions"><button class="secondary" type="button" disabled={busy} data-clear-status
                onclick={e => clearStatus(e.currentTarget.form)}>Clear status</button>
              <button class="primary" type="submit" disabled={busy}>Save status</button></div>
          </form>
        </section>
        <section class="preference-card"><h3>Availability</h3>
          <form class="form-stack" data-account="presence" onsubmit={submit}>
            {@render choices("presence","Availability",account.presence,[["automatic","Automatic"],["online","Online"],["away","Away"],["busy","Busy"],["offline","Appear offline"]])}
            <button class="secondary" type="submit" disabled={busy}>Update availability</button>
          </form>
        </section>
      {:else}
        <section class="preference-card"><form class="form-stack" data-account={tab} onsubmit={submit}>
          {#if tab === "notifications"}
            {@render choices("notify","Notify me about",account.notify,[["mentions","Direct messages, mentions, and followed threads"],["all","All messages in conversations I’ve joined"],["nothing","Nothing"]])}
            <div class="sound-preference">
              <label>Message sound when chat is in the background<select name="message_sound" bind:value={messageSound}>
                {#each messageSounds as [id, label]}<option value={id}>{label}</option>{/each}
              </select></label>
              <button type="button" class="secondary" disabled={messageSound === "off"} onclick={() => playPreview(messageSound)}>Play preview</button>
            </div>
            {@render check("push","Send push notifications to subscribed devices",true)}
            {@render check("show_preview","Include message previews in push notifications",false)}
            {@render check("email_digest","Send a daily email digest of unread activity",true)}
            {@render field("Digest delivery time","digest_time",account.digest_time || "09:00",undefined,{ type:"time", required:true })}
            {@render field("Digest timezone (IANA)","timezone",account.digest_timezone || "UTC",96,{ required:true })}
            <label>Pause delivery until<input name="pause" type="datetime-local" value={dateValue(account.paused_until)}></label>
          {:else if tab === "appearance"}
            {@render choices("theme","Color scheme",account.theme,[["device","Default"],["system","Match system"],["light","Light"],["dark","Dark"]])}
            <fieldset class="palette-field"><legend>Color palette</legend>
              {#each [{id:"workspace",label:"Workspace default"}, ...data.palettes] as {id, label}}
                <label class="palette-option"><input type="radio" name="accent" value={id} checked={(account.accent || "workspace") === id}>
                  <span class="palette-swatch" class:workspace-swatch={id === "workspace"} data-swatch={id}></span>{label}</label>
              {/each}
            </fieldset>
            {@render check("gradient","Add a subtle gradient to the workspace header and sidebar",false)}
            {@render choices("font","Font",account.font === "default" ? "geist" : account.font,[["geist","Geist and Geist Mono"],["classic","Inter and Manrope"]])}
            {@render choices("corner_radius","Corner radius",account.corner_radius,[["square","Square"],["small","Small"],["medium","Medium"],["large","Large"],["full","Fully rounded"]])}
          {:else if tab === "messages"}
            {@render choices("message_size","Message text size",account.message_size || "standard",[["small","Small"],["standard","Standard"],["large","Large"],["extra-large","Extra large"]])}
            {@render choices("message_time","Message timestamps",account.message_time,[["clock","Clock time"],["relative","Relative time"]])}
            {@render check("show_display","Prefer display names throughout Super Simple Chat",false)}
            <div class="preference-dependent">
              <label class="preference-check"><input name="show_message_avatars" type="checkbox" bind:checked={showAvatars}><span>Show message avatars</span></label>
              <div class="preference-child" hidden={!showAvatars}>
                {@render check("hide_message_avatars_on_mobile", "Hide message avatars on mobile", false)}
              </div>
            </div>
            <div class="preference-dependent">
              <label class="preference-check"><input name="compact" type="checkbox" bind:checked={compact}><span>Use compact spacing between messages</span></label>
              <div class="preference-child" hidden={!compact}>
                {@render check("compact_mobile_only", "Use compact spacing only on mobile", false)}
              </div>
            </div>
            {@render check("previews","Show image previews in conversations",true)}
            {@render check("link_previews","Automatically preview links in conversations",true)}
            <fieldset class="reaction-preferences"><legend>Quick reactions</legend>
              {@render check("quick_reactions","Show three favorite emoji on message actions",true)}
              <div class="reaction-preference-options">
                {#each ["👍","✅","👀"] as fallback,i}
                  {@const key = "reaction_" + (i+1)}
                  <input type="hidden" name={key} value={account[key] || fallback}>
                  <button class="secondary" type="button" data-do="preference-emoji" data-preference-emoji={key} aria-label={'Choose quick reaction ' + (i+1)} aria-haspopup="dialog">
                    <span>{account[key] || fallback}</span><small>Emoji {i+1}</small></button>
                {/each}
              </div>
            </fieldset>
          {:else if tab === "region"}
            {@render field("Time zone (IANA)","timezone",account.timezone || "UTC",96,{required:true})}
            <label class="preference-check"><input name="auto_timezone" type="checkbox" checked={!account.timezone_manual}><span>Detect time zone automatically</span></label>
            {@render choices("clock","Time format",account.clock,[["locale","Browser default"],["12","12-hour"],["24","24-hour"]])}
          {:else if tab === "calls"}
            {@render check("incoming_calls","Allow incoming calls from direct messages and group chats",true)}
            <div class="sound-preference">
              <label>Incoming call sound<select name="call_sound" bind:value={callSound}>
                {#each callSounds as [id, label]}<option value={id}>{label}</option>{/each}
              </select></label>
              <button type="button" class="secondary" disabled={callSound === "off"} onclick={() => playPreview(callSound)}>Play preview</button>
            </div>
            {@render field("Status during calls","call_status",account.call_status,120,{placeholder:"In a call"})}
            {@render field("Emoji during calls","call_emoji",account.call_emoji,32,{placeholder:"📞"})}
            <p class="form-caption">Your regular status returns when you leave the call.</p>
          {:else}
            {#each sections[tab] || [] as [key, label, initial]}{@render check(key, label, initial)}{/each}
          {/if}
          <div class="preference-actions"><button class="primary" type="submit" disabled={busy}>Save preferences</button></div>
        </form></section>
        {#if tab === "notifications"}
          <section class="preference-card"><h3>This device</h3><p>On iPhone or iPad, install Super Simple Chat on your Home Screen first.</p>
            <p data-push-status role="status">{pushStatus}</p>
            <div class="preference-actions">
              <button type="button" class="secondary" disabled={busy || !device?.bytes || !device?.subscription} onclick={testPush}>Send test push</button>
              <button type="button" class="secondary" data-push="off" disabled={busy || !device?.subscription} onclick={() => updatePush(false)}>Disable push here</button>
              <button type="button" class="primary" data-push="on" disabled={busy || !device?.bytes} onclick={() => updatePush(true)}>Enable push here</button>
            </div>
          </section>
        {/if}
        {#if tab === "advanced"}
          <section class="preference-card"><h3>About Super Simple Chat</h3>
            <p>Version {document.querySelector('meta[name="application-version"]')?.content}</p>
          </section>
        {/if}
        {#if tab === "advanced" && jobs.length}
          <div data-outbox><div class="data-box"><h3>Queued messages</h3>
            {#each jobs as job (job.message.nonce)}
              <p><span>{job.message.body.slice(0,100)}{job.failed ? " · Needs attention" : ""}</span>
                <button type="button" class="secondary" onclick={() => navigator.clipboard.writeText(job.message.body).then(() => toast("Message copied."), e => toast(e.message))}>Copy</button>
                <button type="button" class="secondary" onclick={() => { discardJob(job.message.nonce); jobs = jobs.filter(j => j !== job); }}>Discard</button></p>
            {/each}
          </div></div>
        {/if}
      {/if}
    </div>
  </div>
</section>
