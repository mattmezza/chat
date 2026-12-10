<template id="template-meeting">
    <header class="meeting-head">
        <div class="meeting-head-icon"><i class="icon i-video" aria-hidden="true"></i></div>
        <div class="meeting-heading">
            <h2 tabindex="-1" id="meeting-title"></h2>
            <span class="meeting-status" id="meeting-status" role="status">Connecting…</span>
        </div>
        <span class="meeting-status recording" id="recording-status" role="status" hidden></span>
        <button type="button" class="icon-button" data-call="minimize" aria-label="Minimize call" title="Minimize call"><i class="icon i-minimize" aria-hidden="true"></i></button>
    </header>
    <div class="meeting-workspace">
        <main class="meeting-stage" aria-label="Call participants and screen share">
            <div class="meeting-waiting" role="status"><span class="loading-spinner" aria-hidden="true"></span><span>Starting the call…</span></div>
            <div class="screen-stage"><video id="screen-video" autoplay playsinline muted></video><canvas id="screen-canvas"></canvas></div>
            <div class="video-grid" id="video-grid"></div>
        </main>
        <aside class="meeting-chat" aria-labelledby="meeting-chat-title" hidden>
            <div class="meeting-sidebar-head"><h3 id="meeting-chat-title">Call chat</h3><button type="button" class="icon-button" data-call="chat" aria-label="Close call chat"><i class="icon i-x" aria-hidden="true"></i></button></div>
            <div class="meeting-chat-messages">
                <p class="meeting-chat-empty" role="status" hidden></p>
                <div class="meeting-chat-feed" aria-live="polite"></div>
            </div>
            <form class="composer meeting-chat-form">
                <div class="composer-format">
    <button type="button" class="icon-button" data-format="bold" title="Bold (Ctrl+B or ⌘B)" aria-label="Bold" aria-keyshortcuts="Control+B Meta+B"><i class="icon i-bold" aria-hidden="true"></i></button>
    <button type="button" class="icon-button" data-format="italic" title="Italic" aria-label="Italic"><i class="icon i-italic" aria-hidden="true"></i></button>
    <button type="button" class="icon-button" data-format="strike" title="Strikethrough" aria-label="Strikethrough"><i class="icon i-strikethrough" aria-hidden="true"></i></button>
    <span></span>
    <button type="button" class="icon-button" data-format="link" title="Add a link" aria-label="Add a link"><i class="icon i-link" aria-hidden="true"></i></button>
    <button type="button" class="icon-button" data-format="bullet" title="Bulleted list" aria-label="Bulleted list"><i class="icon i-list" aria-hidden="true"></i></button>
    <button type="button" class="icon-button" data-format="ordered" title="Numbered list" aria-label="Numbered list"><i class="ordered-list-icon" aria-hidden="true"></i></button>
    <button type="button" class="icon-button" data-format="quote" title="Block quote" aria-label="Block quote"><i class="icon i-quote" aria-hidden="true"></i></button>
    <button type="button" class="icon-button" data-format="code" title="Inline code" aria-label="Inline code"><i class="icon i-code-xml" aria-hidden="true"></i></button>
    <button type="button" class="icon-button" data-format="block" title="Code block" aria-label="Code block"><i class="icon i-code-xml code-block-icon" aria-hidden="true"></i></button>
</div>
                <div class="composer-input"><textarea rows="2" name="body" placeholder="Message the call…" aria-label="Message the call" maxlength="32000"></textarea></div>
                <div class="composer-actions">
                        <div class="composer-options">
                            <button type="button" class="icon-button formatting-toggle" data-do="toggle-format" aria-label="Toggle formatting toolbar" title="Toggle formatting toolbar"><i class="icon i-bold" aria-hidden="true"></i></button>
                            <button type="button" class="icon-button attach-button" data-do="attach" title="Attach a file" aria-label="Attach a file"><i class="icon i-plus" aria-hidden="true"></i></button>
                            <button type="button" class="icon-button" data-do="emoji" title="Add emoji" aria-label="Add emoji"><i class="icon i-smile" aria-hidden="true"></i></button>
                            <button type="button" class="icon-button" data-do="record-voice" title="Record voice message" aria-label="Record voice message"><i class="icon i-mic" aria-hidden="true"></i></button>
                            <button type="button" class="icon-button" data-do="record-video" title="Record video message" aria-label="Record video message"><i class="icon i-video" aria-hidden="true"></i></button>
                        </div>
                        <div class="send-options"><button class="send-button" type="submit" title="Send message" aria-label="Send message"><i class="icon i-send" aria-hidden="true"></i></button><button type="button" class="icon-button schedule-button" data-do="schedule" title="Schedule send" aria-label="Schedule send"><i class="icon i-clock" aria-hidden="true"></i></button></div>
                    </div>
                    <input type="file" name="attachment" multiple hidden>
            </form>
            <button type="button" class="meeting-thread-link" data-call="thread"><span>Open conversation thread</span><i class="icon i-arrow-up-right" aria-hidden="true"></i></button>
        </aside>
        <aside class="meeting-devices" aria-labelledby="meeting-devices-title" hidden>
            <div class="meeting-sidebar-head"><h3 id="meeting-devices-title">Audio &amp; video</h3><button type="button" class="icon-button" data-call="devices" aria-label="Close device settings"><i class="icon i-x" aria-hidden="true"></i></button></div>
            <div class="meeting-devices-body">
                <label><span id="meeting-device-mic">Microphone</span><select aria-labelledby="meeting-device-mic" data-device="audioinput"><option value="">System default</option></select></label>
                <label><span id="meeting-device-camera">Camera</span><select aria-labelledby="meeting-device-camera" data-device="videoinput"><option value="">System default</option></select></label>
                <label><span id="meeting-device-output">Speakers</span><select aria-labelledby="meeting-device-output" data-device="audiooutput"><option value="">System default</option></select></label>
                <button type="button" class="secondary" data-call="pick-output" hidden><span>Choose speaker…</span></button>
                <small class="meeting-output-note" hidden>Your browser uses your system’s speaker settings.</small>
                <p>Tap <kbd>Space</kbd> to mute or unmute. Hold it to temporarily switch your microphone.</p>
            </div>
        </aside>
    </div>
    <p class="meeting-notice" role="status" hidden></p>
    <footer class="meeting-actions" aria-label="Call controls">
        <div class="meeting-tools meeting-core-tools">
            <button type="button" class="meeting-control" data-call="mic"><i class="icon i-mic" aria-hidden="true"></i><span>Mute</span></button>
            <button type="button" class="meeting-control" data-call="camera"><i class="icon i-video" aria-hidden="true"></i><span>Camera</span></button>
            <button type="button" class="meeting-control" data-call="chat" aria-expanded="false"><i class="icon i-chat" aria-hidden="true"></i><span>Chat</span></button>
        </div>
        <button type="button" class="meeting-control meeting-more-button" data-call="more" aria-expanded="false" aria-controls="meeting-more"><i class="icon i-ellipsis" aria-hidden="true"></i><span>More</span></button>
        <div class="meeting-tools meeting-more" id="meeting-more">
            <button type="button" class="meeting-control" data-call="screen"><i class="icon i-monitor-up" aria-hidden="true"></i><span>Share screen</span></button>
            <button type="button" class="meeting-control" data-call="devices" aria-expanded="false"><i class="icon i-settings" aria-hidden="true"></i><span>Devices</span></button>
            <button type="button" class="meeting-control" data-call="play" hidden><i class="icon i-headset" aria-hidden="true"></i><span>Enable call audio</span></button>
            <button type="button" class="meeting-control" data-call="draw" hidden><i class="icon i-pen-line" aria-hidden="true"></i><span>Annotate</span></button>
            <button type="button" class="meeting-control" data-call="clear" hidden><i class="icon i-eraser" aria-hidden="true"></i><span>Clear marks</span></button>
            <button type="button" class="meeting-control" data-call="record" hidden><i class="icon i-circle-dot" aria-hidden="true"></i><span>Record</span></button>
            <button type="button" class="meeting-control" data-call="end" hidden><i class="icon i-phone-off" aria-hidden="true"></i><span>End for everyone</span></button>
        </div>
        <button type="button" class="meeting-control meeting-leave" data-call="leave"><i class="icon i-phone-off" aria-hidden="true"></i><span>Leave</span></button>
    </footer>
</template>
<template id="template-dialog">
    <div class="dialog-head"><h2></h2><button type="button" class="icon-button" data-close-dialog aria-label="Close"><i class="icon i-x" aria-hidden="true"></i></button></div>
    <div class="dialog-content"></div>
</template>
<template id="template-dialog-form">
    <form><div data-form-fields></div><p class="form-error" role="alert" hidden></p><div class="dialog-buttons"><button type="button" class="secondary" data-close-dialog>Cancel</button><button type="submit" class="primary"></button></div></form>
</template>
<template id="template-schedule-fields">
    <p>Super Simple Chat will send this message at the selected time, even when you’re offline.</p>
    <div class="schedule-presets" role="group" aria-label="Suggested send times">
        <button type="button" class="secondary" data-schedule-preset="later" aria-pressed="false"></button>
        <button type="button" class="secondary" data-schedule-preset="tomorrow" aria-pressed="false"></button>
        <button type="button" class="secondary" data-schedule-preset="monday" aria-pressed="false"></button>
    </div>
    <label>Send at<input type="datetime-local" name="send_at" required data-focus></label>
</template>
<template id="template-snooze-fields">
    <p>Pause push notifications and email digests. You can still read everything in Activity.</p>
    <label>Snooze for<select name="duration" data-focus>
        <option value="1800">30 minutes</option><option value="3600">1 hour</option>
        <option value="14400">4 hours</option><option value="86400">One day</option>
        <option value="604800">One week</option><option value="custom">Until a custom date and time</option>
    </select></label>
    <label hidden>Resume at<input type="datetime-local" name="until" disabled></label>
</template>
<template id="template-confirm"><p></p></template>
<template id="template-timeline-date"><div class="date-rule"><button type="button" data-do="jump-date" data-day></button></div></template>
<template id="template-jump-date">
    <div class="jump-date-options" role="group" aria-label="Quick dates"></div>
    <label>Go to date<input type="date" name="day" required data-focus></label>
</template>
<template id="template-jump-date-option"><button class="secondary" type="button"></button></template>
<template id="template-link-fields">
    <label>Link text<input name="label" data-focus></label><label>URL<input type="url" name="url" required placeholder="https://"></label>
</template>
<template id="template-call-fields">
    <label>Meeting type<select name="mode"><option value="video">Video call</option><option value="voice">Voice call</option></select></label>
</template>
<template id="template-emoji">
    <div class="emoji-picker">
        <label class="dialog-search"><i class="icon i-search" aria-hidden="true"></i><input type="search" placeholder="Search emoji…" aria-label="Search emoji" maxlength="80" data-focus></label>
        <div class="emoji-categories" role="group" aria-label="Emoji categories"></div>
        <div class="emoji-heading"><h3 class="emoji-category-name">Emoji</h3><span class="emoji-count" aria-live="polite"></span></div>
        <div class="emoji-results"><p class="emoji-empty">Loading emoji…</p><div class="emoji-grid" role="group" aria-label="Emoji"></div></div>
        <div class="emoji-footer">
            <div class="emoji-preview"><span aria-hidden="true">☺</span><span>Choose an emoji</span></div>
            <label class="emoji-tone"><span>Skin tone</span>
                <select aria-label="Skin tone">
                    <option value="0">✋ Default</option><option value="1">✋🏻 Light</option><option value="2">✋🏼 Medium-light</option>
                    <option value="3">✋🏽 Medium</option><option value="4">✋🏾 Medium-dark</option><option value="5">✋🏿 Dark</option>
                </select>
            </label>
        </div>
    </div>
</template>
<template id="template-record">
    <div class="clip-recorder" data-phase="setup">
        <div class="clip-stage">
            <video data-clip-camera playsinline muted autoplay hidden></video>
            <div class="clip-audio" data-clip-audio>
                <span class="clip-symbol"><i class="icon i-mic" aria-hidden="true"></i></span>
                <div class="clip-level" aria-hidden="true"><span></span><span></span><span></span><span></span><span></span><span></span><span></span></div>
            </div>
            <span class="clip-timer" data-clip-timer aria-hidden="true"><span></span><time>0:00</time></span>
        </div>
        <div data-clip-playback hidden></div>
        <div class="clip-readout">
            <p data-clip-status role="status">Preparing your microphone…</p>
            <label class="clip-meter" data-clip-meter><span>Mic level</span><meter min="0" max="1" value="0" aria-label="Microphone input level"></meter></label>
        </div>
        <div class="clip-devices">
            <label><span>Microphone</span><select data-clip-mic aria-label="Microphone" disabled><option value="">System default</option></select></label>
            <label data-clip-camera-picker hidden><span>Camera</span><select data-clip-video aria-label="Camera" disabled><option value="">System default</option></select></label>
        </div>
        <p data-clip-error class="form-error" role="alert" hidden></p>
        <div class="dialog-buttons">
            <button type="button" class="secondary" data-close-dialog>Cancel</button>
            <button type="button" class="secondary" data-clip-retry hidden>Retake</button>
            <button type="button" class="primary clip-main" data-clip-main disabled><i class="icon i-circle-dot" aria-hidden="true"></i><span>Start recording</span></button>
        </div>
    </div>
</template>
<template id="template-help">
    <p><strong>⌘ / Ctrl + K</strong> searches your workspace. <strong>Enter</strong> sends a message and <strong>Shift + Enter</strong> adds a line.</p>
    <p>Use the controls on a message to quote, react, reply in a thread, or save it. Open a call to share your screen.</p>
</template>
<template id="template-recent"><div class="recent-chats" aria-live="polite" aria-busy="true"><p class="recent-status">Loading recent chats…</p></div></template>
<template id="template-install"><p>Use your browser’s Install app or Add to Home Screen command. Super Simple Chat opens in its own window when installed.</p></template>
<template id="template-empty-workspace">
    <div class="page-head"><h1 tabindex="-1">Your workspace</h1></div>
    <div class="empty-thread"><h3>No conversations yet</h3><p>Ask your workspace admin to add you to a channel.</p></div>
</template>
<template id="template-no-workspaces">
    <div class="page-head"><h1 tabindex="-1">Your workspace</h1></div>
    <p>You have not joined a workspace. Ask an administrator for an invitation.</p>
</template>
<template id="template-recipient">
    <button type="button" class="secondary" data-drop-recipient><span></span><i class="icon i-x" aria-hidden="true"></i></button>
</template>
<template id="template-calls-unavailable">
    <p>Ask a workspace administrator to connect a Videocalls server to enable voice and video calls.</p>
    <a class="secondary" href="https://supersimple.chat/docs/calls/" target="_blank" rel="noopener">View call setup</a>
</template>
<template id="template-loading">
    <div class="loading-status" data-pending-placeholder role="status"><span class="loading-spinner" aria-hidden="true"></span><span data-loading-label>Loading…</span></div>
</template>
<template id="template-timeline-loading">
    <div data-pending-placeholder>
        <div class="loading-skeleton timeline-skeleton" aria-hidden="true">
            <div><span></span><span></span><span></span></div><div><span></span><span></span><span></span></div><div><span></span><span></span><span></span></div>
        </div>
        <span class="sr-only" role="status">Loading messages…</span>
    </div>
</template>
<template id="template-outbox"><div class="data-box"><h3>Queued messages</h3></div></template>
<template id="template-offline-preferences">
    <p>Reconnect to update your profile.</p><div data-outbox></div>
</template>
<template id="template-outbox-row">
    <p><span data-job-text></span> <button type="button" class="secondary" data-copy-job>Copy</button> <button type="button" class="secondary" data-drop-job>Discard</button></p>
</template>
<template id="template-secret">
    <p></p><label><span></span><input readonly data-focus></label>
    <p class="form-error" role="alert" hidden></p>
    <div class="dialog-buttons"><button type="button" class="secondary" data-copy-secret-link hidden>Copy link</button><button type="button" class="primary" data-copy-secret><i class="icon i-link" aria-hidden="true"></i><span aria-live="polite">Copy</span></button></div>
</template>
