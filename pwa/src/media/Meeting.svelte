<script>
  import EmptyState from "../panels/EmptyState.svelte";
  import ComposerActions from "../workspace/ComposerActions.svelte";
  import ComposerFormat from "../workspace/ComposerFormat.svelte";
  let { view } = $props();

  const deviceKinds = [
    { id: "mic", kind: "audioinput", name: "Microphone" },
    { id: "camera", kind: "videoinput", name: "Camera" },
    { id: "output", kind: "audiooutput", name: "Speakers" },
  ];
</script>

{#snippet control(name, text, icon, options = {})}
  {@const state = $view.controls[name]}
  <button type="button" class="meeting-control" class:active={state?.active} data-call={name}
    aria-expanded={options.expanded} aria-pressed={state ? Boolean(state.active) : undefined}
    aria-label={state?.action} title={options.title ?? state?.action}
    disabled={!$view.ready || options.busy} hidden={options.hidden}>
    <i class="icon i-{state?.icon || icon}" aria-hidden="true"></i><span>{state?.text || text}</span>
  </button>
{/snippet}

<header class="meeting-head">
    <div class="meeting-head-icon"><i class="icon i-video" aria-hidden="true"></i></div>
    <div class="meeting-heading">
        <h2 tabindex="-1" id="meeting-title">{$view.title}</h2>
        <span class="meeting-status" id="meeting-status" role="status">{$view.status}</span>
    </div>
    <span class="meeting-status recording" id="recording-status" role="status" hidden={!$view.recorders}>{$view.recorders || ""}</span>
    <button type="button" class="icon-button" data-call="minimize" aria-label="Minimize call" title="Minimize call"><i class="icon i-minimize" aria-hidden="true"></i></button>
</header>
<div class="meeting-workspace">
    <main class="meeting-stage" class:sharing={$view.sharing} aria-label="Call participants and screen share">
        <div class="meeting-waiting" role="status" hidden={!$view.waiting}><span class="loading-spinner" aria-hidden="true"></span><span>Starting the call…</span></div>
        <div class="screen-stage" class:drawing={$view.drawing}><video id="screen-video" autoplay playsinline muted></video><canvas id="screen-canvas"></canvas></div>
        <div class="video-grid" id="video-grid" data-tiles={$view.tiles}></div>
    </main>
    <aside class="meeting-chat" aria-labelledby="meeting-chat-title" hidden={$view.sidebar !== "chat"} inert={$view.sidebar !== "chat"}>
        <div class="meeting-sidebar-head"><h3 id="meeting-chat-title">Call chat</h3><button type="button" class="icon-button" data-call="chat" aria-label="Close call chat"><i class="icon i-x" aria-hidden="true"></i></button></div>
        <div class="meeting-chat-messages">
            <EmptyState class="meeting-chat-empty" compact icon="chat-bubble-left-right" role="status" hidden={!$view.chatEmpty}
              heading="h4" title="No call messages yet" message="Messages here stay in the conversation’s call thread." />
            <div class="meeting-chat-feed" aria-live="polite"></div>
        </div>
        {#if $view.chatNotice}<p class="conversation-notice">{$view.chatNotice}</p>{/if}
        <form class="composer meeting-chat-form" hidden={!$view.canPost}>
            <ComposerFormat />
            <div class="composer-input"><textarea rows="2" name="body" placeholder="Message the call…" aria-label="Message the call" maxlength="32000"></textarea></div>
            <ComposerActions />
        </form>
        <button type="button" class="meeting-thread-link" data-call="thread"><span>Open conversation thread</span><i class="icon i-arrow-up-right" aria-hidden="true"></i></button>
    </aside>
    <aside class="meeting-devices" aria-labelledby="meeting-devices-title" hidden={$view.sidebar !== "devices"} inert={$view.sidebar !== "devices"}>
        <div class="meeting-sidebar-head"><h3 id="meeting-devices-title">Audio &amp; video</h3><button type="button" class="icon-button" data-call="devices" aria-label="Close device settings"><i class="icon i-x" aria-hidden="true"></i></button></div>
        <div class="meeting-devices-body">
            <p role="status" hidden={!$view.devicesLoading}>Looking up audio and video devices…</p>
            {#each deviceKinds as device (device.kind)}
                {@const choices = $view.devices[device.kind]}
                <label>
                    <span id="meeting-device-{device.id}">{device.name}</span>
                    <select aria-labelledby="meeting-device-{device.id}" data-device={device.kind}
                      value={choices?.value || ""} aria-busy={$view.devicesLoading} disabled={$view.devicesLoading || !choices ||
                        $view.deviceBusy === device.kind ||
                        (device.kind === "audiooutput" && $view.speakerUnsupported)}>
                        {#if choices}
                            <option value="">System default</option>
                            {#each choices.options as option (option.value)}
                                <option value={option.value}>{option.label}</option>
                            {/each}
                        {:else}
                            <option value="">{$view.devicesLoading ? "Loading devices…" : "Devices unavailable"}</option>
                        {/if}
                    </select>
                </label>
            {/each}
            {#if $view.effectsAvailable || $view.background !== "off"}
                <label>Camera background
                    <select data-camera-background value={$view.background} disabled={!$view.ready || $view.backgroundBusy}>
                        <option value="off">Off</option>
                        <option value="portrait" disabled={!$view.effectsAvailable}>Portrait blur</option>
                        <option value="standard" disabled={!$view.effectsAvailable}>Standard blur</option>
                    </select>
                </label>
            {/if}
            <button type="button" class="secondary" data-call="pick-output" disabled={$view.devicesLoading} hidden={!$view.pickOutput}><span>Choose speaker…</span></button>
            <small class="meeting-output-note" hidden={!$view.speakerUnsupported}>Your browser uses your system’s speaker settings.</small>
            <p>This browser remembers your devices, mute, camera, and background settings.</p>
            <p>Tap <kbd>Space</kbd> to mute or unmute. Hold it to temporarily switch your microphone.</p>
        </div>
    </aside>
</div>
<p class="meeting-notice" role="status" hidden={!$view.notice}>{$view.notice || ""}</p>
<footer class="meeting-actions" aria-label="Call controls">
    <div class="meeting-tools meeting-core-tools">
        {@render control("mic", "Mute", "mic", { busy: $view.deviceBusy === "audioinput" })}
        {@render control("camera", "Camera", "video", { busy: $view.deviceBusy === "videoinput" })}
        {@render control("chat", "Chat", "chat", { expanded: $view.sidebar === "chat", busy: !$view.thread })}
    </div>
    <button type="button" class="meeting-control meeting-more-button" data-call="more" aria-expanded={Boolean($view.more)}
      aria-controls="meeting-more" disabled={!$view.ready}><i class="icon i-ellipsis" aria-hidden="true"></i><span>More</span></button>
    <div class="meeting-tools meeting-more" id="meeting-more">
        {@render control("screen", "Share screen", "monitor-up")}
        {@render control("devices", "Devices", "settings", { expanded: $view.sidebar === "devices" })}
        {@render control("play", "Enable call audio", "headset", { hidden: !$view.playPrompt })}
        {@render control("draw", "Annotate", "pen-line", { hidden: !$view.sharing })}
        {@render control("clear", "Clear marks", "eraser", { hidden: !$view.sharing })}
        {@render control("record", "Record", "circle-dot", { hidden: !$view.canRecord, busy: $view.recordBusy, title: $view.recordTitle })}
        {@render control("end", "End for everyone", "phone-off", { hidden: !$view.canEnd })}
    </div>
    <button type="button" class="meeting-control meeting-leave" data-call="leave"><i class="icon i-phone-off" aria-hidden="true"></i><span>Leave</span></button>
</footer>
