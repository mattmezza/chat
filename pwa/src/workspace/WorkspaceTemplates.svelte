<template id="template-dialog">
    <div class="dialog-head"><h2></h2><button type="button" class="icon-button" data-close-dialog aria-label="Close"><i class="icon i-x" aria-hidden="true"></i></button></div>
    <div class="dialog-content"></div>
</template>
<template id="template-dialog-form">
    <form><div data-form-fields></div><p class="form-error" role="alert" hidden></p><div class="dialog-buttons"><button type="button" class="secondary" data-close-dialog>Cancel</button><button type="submit" class="primary"></button></div></form>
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
