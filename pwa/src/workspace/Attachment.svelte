<script>
  import ComposerActions from "./ComposerActions.svelte";
  import ComposerFormat from "./ComposerFormat.svelte";
  let { name, url, mime } = $props();
  const type = $derived(mime === "application/pdf" ? "pdf" : mime.split("/")[0]);
  let failed = $state(false);
  const supported = $derived(["pdf", "image", "video", "audio"].includes(type));
  const preview = $derived(!failed && supported);
  const onerror = () => failed = true;
</script>

    <div class="attachment-shell">
        <header class="dialog-head">
            <div class="attachment-heading"><h2 id="attachment-title">{name}</h2><small>Attachment</small></div>
            <a class="secondary" data-attachment-download href={url + "?download=1"} download aria-label="Download attachment"><i class="icon i-download" aria-hidden="true"></i><span>Download</span></a>
            <button type="button" class="icon-button" data-attachment-close aria-label="Close preview"><i class="icon i-x" aria-hidden="true"></i></button>
        </header>
        <div class="attachment-workspace">
            <div class="attachment-preview">
                <p data-attachment-fallback hidden={preview}>A preview is unavailable for this file. Download it to open it.
                    {#if failed && supported}<button type="button" class="secondary" onclick={() => failed = false}>Retry preview</button>{/if}
                </p>
                {#if preview}
                    {#if type === "image"}<img src={url} alt={name} {onerror}>
                    {:else if type === "video"}
                        <!-- svelte-ignore a11y_media_has_caption (Conversation uploads may have no caption track.) -->
                        <video src={url} controls playsinline preload="metadata" {onerror}></video>
                    {:else if type === "audio"}<audio src={url} controls preload="metadata" {onerror}></audio>
                    {:else}<iframe src={url + "?preview=1"} title={name} {onerror}></iframe>
                    {/if}
                {/if}
            </div>
            <aside class="meeting-chat attachment-discussion" aria-label="Attachment thread">
                <header class="meeting-sidebar-head"><h3>Attachment thread</h3></header>
                <div class="meeting-chat-messages"><div class="attachment-thread-feed" aria-live="polite"></div></div>
                <p class="attachment-posting-notice conversation-notice" hidden></p>
                <form class="composer meeting-chat-form">
                    <ComposerFormat />
                    <div class="composer-input"><textarea rows="2" name="body" placeholder="Reply to attachment…" aria-label="Reply to attachment" maxlength="32000"></textarea></div>
                    <ComposerActions />
                </form>
            </aside>
        </div>
    </div>
