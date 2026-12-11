<script>
  import Icon from "../panels/Icon.svelte";

  let { update, changelog, mobile, online } = $props();
  let view = $state(null);
  const pending = $derived(view === update?.build ? update : null);
  const release = $derived(view === "changelog" ? changelog : pending?.release);
  const sections = [
    { key: "new", title: "New", icon: "sparkles" },
    { key: "improved", title: "Improved", icon: "trending-up" },
    { key: "fixed", title: "Fixed", icon: "circle-check" },
  ];
  let notes = $state();
  let dialog, opener, backdropPointer;
  let entry, afterBack;
  let goingBack = $state(false);

  function open(target) {
    if (dialog.open) return;
    view = target;
    dialog.showModal();
    notes.scrollTop = 0;
  }

  export function show(trigger, fallback) {
    const target = update?.release ? update.build : fallback;
    if (!target || dialog.open) return;
    opener = trigger;
    if (mobile) {
      entry = { view: target, url: location.href };
      if (history.state?.appUpdate !== target)
        history.pushState({ ...history.state, appUpdate: target }, "");
    } else entry = null;
    open(target);
  }

  export function navigate(state) {
    const samePage = entry?.url === location.href;
    const target = state?.appUpdate;
    if (target === "changelog" || (update?.release && target === update.build)) {
      entry = { view: target, url: location.href };
      open(target);
      return samePage;
    }
    if (!dialog.open) return false;
    dialog.close();
    goingBack = false;
    const apply = afterBack;
    afterBack = null;
    apply?.();
    return samePage;
  }

  function dismiss(apply) {
    if (goingBack) return;
    if (entry && history.state?.appUpdate === entry.view) {
      afterBack = apply;
      goingBack = true;
      history.back();
    } else if (apply) apply();
    else dialog.close();
  }

  function onClose() {
    if (dialog.open) return;
    for (const video of dialog.querySelectorAll("video")) video.pause();
    opener?.focus({ preventScroll: true });
  }

  $effect(() => {
    if (view && view !== "changelog" && !release && dialog.open) dismiss();
  });
</script>

<dialog class="dialog update-notes" id="app-update-notes" aria-labelledby="update-notes-title" bind:this={dialog}
  oncancel={(event) => { event.preventDefault(); dismiss(); }} onclose={onClose}
  onpointerdown={(event) => backdropPointer = event.target === dialog}
  onclick={(event) => {
    if (backdropPointer && event.target === dialog) dismiss();
    backdropPointer = false;
  }}>
  <div class="update-notes-layout">
    <header class="dialog-head update-notes-head">
      <button type="button" class="icon-button" onclick={() => dismiss()} aria-label={mobile ? "Back" : "Close"}>
        <Icon name={mobile ? "arrow-left" : "x"} />
      </button>
      <h2 id="update-notes-title">What’s new</h2>
    </header>
    <!-- svelte-ignore a11y_no_noninteractive_tabindex (Keyboard users can scroll the notes.) -->
    <div class="update-notes-scroll" role="region" aria-label="Release notes" tabindex="0" bind:this={notes}>
      {#if release}
        <div class="update-notes-banner">
          <div class="update-notes-intro">
            <p class="update-notes-version"><Icon name="newspaper" /> {pending ? "Update available" : "Release notes"} <span aria-hidden="true">·</span> {release.version}</p>
            <h3>{release.title}</h3>
            {#if release.summary}<p class="update-notes-summary">{release.summary}</p>{/if}
          </div>
          {#if release.banner}
            <img src={release.banner.src} alt={release.banner.alt ?? ""} />
          {/if}
        </div>
        {#each sections as section (section.key)}
          {@const entries = release[section.key]}
          {#if entries?.length}
            <section class="update-notes-section">
              <h3 class={section.key}><span class="update-notes-section-icon"><Icon name={section.icon} /></span>{section.title}</h3>
              <ul role="list">
                {#each entries as item}
                  <li>
                    <h4>{item.title}</h4>
                    {#if item.description}<p>{item.description}</p>{/if}
                    {#if item.media}
                      <figure>
                        {#if item.media.type === "video"}
                          <!-- svelte-ignore a11y_media_has_caption (Silent demos can use the figure caption.) -->
                          <video controls playsinline preload="none" src={item.media.src} poster={item.media.poster}
                            aria-label={item.media.caption || item.title}>
                            {#if item.media.captions}<track kind="captions" label="English" srclang="en" src={item.media.captions} />{/if}
                          </video>
                        {:else}
                          <img src={item.media.src} alt={item.media.alt ?? ""} loading="lazy" />
                        {/if}
                        {#if item.media.caption}<figcaption>{item.media.caption}</figcaption>{/if}
                      </figure>
                    {/if}
                  </li>
                {/each}
              </ul>
            </section>
          {/if}
        {/each}
      {:else}
        <p class="update-notes-empty">No release notes yet.</p>
      {/if}
    </div>
    <footer class="update-notes-footer">
      {#if pending}
        <button class="secondary" type="button" onclick={() => dismiss()} disabled={goingBack}>Later</button>
        <button class="primary" type="button" onclick={() => dismiss(pending.apply)} disabled={!online || goingBack}>
          <Icon name="rotate-ccw" /> {online ? "Refresh to update" : "Reconnect to update"}
        </button>
      {:else}
        <button class="primary" type="button" onclick={() => dismiss()} disabled={goingBack}>Done</button>
      {/if}
    </footer>
  </div>
</dialog>

<style>
  .update-notes {
    width: min(680px, calc(100% - 32px));
    max-height: min(780px, calc(100dvh - 48px));
    overflow: hidden;
    border-radius: var(--panel-radius, 16px);
  }
  .update-notes-layout {
    display: flex;
    flex-direction: column;
    max-height: inherit;
  }
  .update-notes-head {
    justify-content: flex-start;
    padding: 12px 22px;
  }
  .update-notes-head button { order: 1; margin-inline-start: auto; }
  .update-notes-head h2 { font-size: 17px; }
  .update-notes-scroll {
    min-height: 0;
    overflow-y: auto;
    overscroll-behavior: contain;
    padding: 22px;
  }
  .update-notes-scroll:focus-visible { outline-offset: -3px; }
  .update-notes-empty { color: var(--muted); }
  .update-notes-banner {
    overflow: hidden;
    border-radius: var(--panel-radius, 13px);
    color: #fff;
    background: var(--rail-solid);
  }
  .update-notes-intro {
    padding: clamp(24px, 6vw, 42px);
    background:
      repeating-radial-gradient(ellipse at 108% -40%, transparent 0 32px, #ffffff18 33px 34px, transparent 35px 58px),
      linear-gradient(120deg, var(--rail) 15%, var(--rail-tint));
  }
  .update-notes-version {
    display: flex;
    align-items: center;
    flex-wrap: wrap;
    gap: 7px;
    color: #fff;
    font-size: 12px;
    font-weight: 650;
  }
  .update-notes-version :global(.icon) { font-size: 16px; }
  .update-notes-intro h3 {
    margin-block: 12px 0;
    max-width: 17ch;
    font: 800 clamp(28px, 6vw, 44px)/1.05 var(--display-font);
    letter-spacing: -.045em;
    text-wrap: balance;
    overflow-wrap: anywhere;
  }
  .update-notes-summary {
    margin-block-start: 12px;
    max-width: 48ch;
    font-size: 14px;
    line-height: 1.6;
    text-wrap: pretty;
  }
  .update-notes-banner img { width: 100%; }
  .update-notes-section {
    margin-block-start: 24px;
    padding: 18px;
    border: 1px solid var(--line);
    border-radius: var(--panel-radius, 12px);
  }
  .update-notes-section h3 {
    display: flex;
    align-items: center;
    gap: 10px;
    font: 750 16px var(--display-font);
  }
  .update-notes-section-icon {
    display: grid;
    place-items: center;
    width: 32px;
    height: 32px;
    border-radius: var(--radius-control, 8px);
    background: var(--brand-soft);
    color: var(--brand-ink);
  }
  .improved .update-notes-section-icon { background: var(--soft-2); color: var(--text); }
  .fixed .update-notes-section-icon { background: color-mix(in srgb, var(--green) 13%, var(--canvas)); color: var(--text); }
  .update-notes-section ul { margin: 13px 0 0 42px; }
  .update-notes-section li + li { margin-block-start: 13px; }
  .update-notes-section h4 { font-size: 14px; font-weight: 700; }
  .update-notes-section p {
    margin-block-start: 3px;
    color: var(--muted);
    font-size: 14px;
    line-height: 1.55;
    white-space: pre-line;
  }
  figure { margin-block-start: 10px; }
  figure :is(img, video) {
    width: 100%;
    max-height: 60dvh;
    border-radius: var(--panel-radius, 10px);
    background: var(--soft);
    object-fit: contain;
  }
  figcaption { margin-block-start: 6px; color: var(--muted); font-size: 13px; }
  .update-notes-footer {
    display: flex;
    justify-content: flex-end;
    gap: 8px;
    padding: 14px 22px;
    border-block-start: 1px solid var(--line);
  }
  @media (max-width: 620px), (max-width: 920px) and (pointer: coarse) {
    .update-notes {
      --dialog-scale: 1;
      inset: 0;
      width: 100%;
      max-width: none;
      height: 100dvh;
      max-height: none;
      margin: 0;
      border: 0;
      border-radius: 0;
    }
    .update-notes-layout { height: 100%; }
    .update-notes-head {
      padding: calc(6px + var(--chat-inset-top)) max(12px, var(--chat-inset-right)) 6px max(8px, var(--chat-inset-left));
    }
    .update-notes-head button { order: 0; margin: 0; }
    .update-notes-scroll {
      flex: 1 1 auto;
      padding-inline: max(16px, var(--chat-inset-left)) max(16px, var(--chat-inset-right));
    }
    .update-notes-section { padding: 14px; }
    .update-notes-section ul { margin-inline-start: 0; }
    .update-notes-footer {
      padding: 10px max(16px, var(--chat-inset-right)) max(10px, var(--chat-inset-bottom)) max(16px, var(--chat-inset-left));
    }
    .update-notes-footer .primary { flex: 1; }
  }
</style>
