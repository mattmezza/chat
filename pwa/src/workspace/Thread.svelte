<script>
  import ComposerActions from "./ComposerActions.svelte";
  import ComposerFormat from "./ComposerFormat.svelte";
  import ScheduledEdit from "./ScheduledEdit.svelte";
  let { disabled } = $props();
</script>

    <div class="thread-reader" tabindex="0" aria-label="Thread messages">
        <div id="thread-timeline" aria-live="polite"></div>
        <section class="scheduled-inline" id="thread-scheduled" aria-label="Scheduled replies" hidden></section>
    </div>
    <p id="thread-posting-notice" class="conversation-notice" hidden></p>
    <form class="composer thread-compose" id="thread-form" hidden={disabled}>
        <ScheduledEdit />
        <ComposerFormat />
        <div class="composer-input"><textarea name="body" rows="2" aria-label="Reply in thread" placeholder="Reply…" maxlength="32000"></textarea></div>
        <ComposerActions />
    </form>
