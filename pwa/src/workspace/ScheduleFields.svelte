<script>
  import { localDateTime } from "../panels/account.js";
  let { editor, clockOptions } = $props();

  const now = new Date();
  const later = new Date(now.getTime() + 3600000);
  const tomorrow = new Date(now.getFullYear(), now.getMonth(), now.getDate() + 1, 9);
  const monday = new Date(now.getFullYear(), now.getMonth(), now.getDate() + ((8 - now.getDay()) % 7 || 7), 9);
  const sameDay = later.getDate() === now.getDate();
  const clock = $derived(new Intl.DateTimeFormat(undefined, { hour: "numeric", minute: "2-digit", ...clockOptions }));
  const toInput = (date) => localDateTime(date.getTime() / 1000);
  const choices = [
    { key: "later", label: "Today", date: later, visible: sameDay },
    { key: "tomorrow", label: "Tomorrow", date: tomorrow, visible: true },
    { key: "monday", label: new Intl.DateTimeFormat(undefined, { weekday: "long" }).format(monday), date: monday, visible: +monday !== +tomorrow },
  ];
  let sendAt = $state();
  function initialDate() {
    sendAt = editor?.due ? localDateTime(editor.due) : toInput(sameDay ? later : tomorrow);
  }
</script>

{#if editor}
  <div class="form-stack" data-schedule-edit data-channel={editor.channel_id} data-generation={editor.generation} data-due={editor.due}>
    <label for="scheduled-body">Message</label>
    <div class="composer-input">
      <textarea id="scheduled-body" name="body" rows="4" maxlength="32000" required data-focus value={editor.body}></textarea>
    </div>
  </div>
{/if}
<p>Super Simple Chat will send this message at the selected time, even when you’re offline.</p>
<div class="schedule-presets" role="group" aria-label="Suggested send times">
  {#each choices as choice (choice.key)}
    {@const value = toInput(choice.date)}
    <button type="button" class="secondary" data-schedule-preset={choice.key} hidden={!choice.visible}
      aria-pressed={choice.visible && sendAt === value} onclick={() => sendAt = value}>{choice.label} at {clock.format(choice.date)}</button>
  {/each}
</div>
<label>Send at<input type="datetime-local" name="send_at" required data-focus={editor ? undefined : ""}
  min={toInput(now)} bind:value={sendAt} use:initialDate></label>
