<script>
  import EmptyState from "../panels/EmptyState.svelte";
  import ComposerActions from "./ComposerActions.svelte";
  import ComposerFormat from "./ComposerFormat.svelte";
  import { loadPreview, previewColor } from "../timeline/image-preview.js";
  let { name, url, mime, color } = $props();
  const type = $derived(mime === "application/pdf" ? "pdf" : mime.split("/")[0]);
  let failed = $state(false);
  let loading = $state(true);
  const supported = $derived(["pdf", "image", "video", "audio"].includes(type));
  const onerror = () => failed = true;

  function preview(image) {
    loading = true;
    return { destroy: loadPreview(image, url, () => loading = false, onerror) };
  }
</script>

<div class="attachment-shell">
    <header class="dialog-head">
        <h2 id="attachment-title" title={name}>{name}</h2>
        <a class="secondary" href={url + "?download=1"} download aria-label="Download attachment" title="Download attachment">
            <i class="icon i-download" aria-hidden="true"></i><span>Download</span>
        </a>
        <button type="button" class="icon-button" data-attachment-close aria-label="Close preview" title="Close preview"><i class="icon i-x" aria-hidden="true"></i></button>
    </header>
    <div class="attachment-workspace">
        <div class="attachment-preview" data-image-state={type === "image" && !failed ? loading ? "loading" : "ready" : undefined}
            style={previewColor(color)}>
            {#if !failed && supported}
                {#if type === "image"}<img use:preview alt={name} decoding="async">
                {:else if type === "video"}
                    <!-- svelte-ignore a11y_media_has_caption (Conversation uploads may have no caption track.) -->
                    <video src={url} controls playsinline preload="metadata" {onerror}></video>
                {:else if type === "audio"}<audio src={url} controls preload="metadata" {onerror}></audio>
                {:else}<iframe src={url + "?preview=1"} title={name} {onerror}></iframe>
                {/if}
            {:else}
                <div class="attachment-fallback" role="status">
                    <span class="file-icon"><i class="icon i-file" aria-hidden="true"></i></span>
                    <strong>A preview is unavailable for this file.</strong>
                    <p>Download it to open it.</p>
                    {#if failed}<button type="button" class="secondary" onclick={() => failed = false}>Retry preview</button>{/if}
                </div>
            {/if}
        </div>
        <aside class="attachment-discussion" aria-labelledby="attachment-thread-title">
            <header><h3 id="attachment-thread-title">Attachment thread</h3></header>
            <div class="attachment-thread-scroll" aria-live="polite">
                <div class="attachment-thread-feed"></div>
                <EmptyState class="attachment-thread-empty" compact icon="chat-bubble-left-right" message="No replies yet." />
            </div>
            <p class="attachment-posting-notice conversation-notice" hidden></p>
            <form class="composer attachment-reply">
                <ComposerFormat />
                <div class="composer-input"><textarea rows="2" name="body" placeholder="Reply to attachment…" aria-label="Reply to attachment" maxlength="32000"></textarea></div>
                <ComposerActions />
            </form>
        </aside>
    </div>
</div>
