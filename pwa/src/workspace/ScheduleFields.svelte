<script>
  import { untrack } from "svelte";
  import { localDateTime } from "../panels/account.js";
  let { editor, clockOptions } = $props();

  const now = new Date();
  const later = new Date(now.getTime() + 3600000);
  const tomorrow = new Date(now.getFullYear(), now.getMonth(), now.getDate() + 1, 9);
  const monday = new Date(now.getFullYear(), now.getMonth(), now.getDate() + ((8 - now.getDay()) % 7 || 7), 9);
  const sameDay = later.getDate() === now.getDate();
  const clock = $derived(new Intl.DateTimeFormat(undefined, { hour: "numeric", minute: "2-digit", ...clockOptions }));
  const timeZone = new Intl.DateTimeFormat(undefined, { timeZoneName: "short" });
  const toInput = (date) => localDateTime(date.getTime() / 1000);
  const choices = [
    { key: "later", label: "In an hour", date: later, visible: sameDay },
    { key: "tomorrow", label: "Tomorrow", date: tomorrow, visible: true },
    { key: "monday", label: new Intl.DateTimeFormat(undefined, { weekday: "long" }).format(monday), date: monday, visible: +monday !== +tomorrow },
  ].filter(choice => choice.visible);

  const initial = untrack(() => editor?.due ? localDateTime(editor.due) : toInput(sameDay ? later : tomorrow));
  const [firstDate, firstTime] = toInput(new Date(now.getTime() + 60000)).split("T");
  let sendDate = $state(initial.slice(0, 10));
  let sendTime = $state(initial.slice(11));
  const sendAt = $derived(`${sendDate}T${sendTime}`);
  const localTimeZone = $derived.by(() => {
    const selected = new Date(sendAt);
    return timeZone.formatToParts(Number.isFinite(selected.getTime()) ? selected : now)
      .find(part => part.type === "timeZoneName")?.value;
  });

  function selectPreset(value) {
    [sendDate, sendTime] = value.split("T");
  }
</script>

<div class="schedule-fields">
  {#if editor}
    <div class="form-stack" data-schedule-edit data-channel={editor.channel_id} data-generation={editor.generation} data-due={editor.due}>
      <label for="scheduled-body">Message</label>
      <div class="composer-input">
        <textarea id="scheduled-body" name="body" rows="4" maxlength="32000" required data-focus value={editor.body}></textarea>
      </div>
    </div>
  {/if}
  <div>
    <div class="schedule-section-heading">
      <h3 id="schedule-presets-label">Suggested times</h3>
      <span class="schedule-time-zone">Local time{localTimeZone ? ` · ${localTimeZone}` : ""}</span>
    </div>
    <div class="schedule-presets" role="group" aria-labelledby="schedule-presets-label">
      {#each choices as choice (choice.key)}
        {@const value = toInput(choice.date)}
        {@const time = clock.format(choice.date)}
        <button type="button" class="schedule-preset" aria-pressed={sendAt === value}
          aria-label={`${choice.label} at ${time}`} onclick={() => selectPreset(value)}>
          <span class="schedule-preset-day">{choice.label}</span>
          <span class="schedule-preset-time">{time}</span>
          <span class="schedule-preset-indicator" aria-hidden="true"><i class="icon i-check"></i></span>
        </button>
      {/each}
    </div>
  </div>
  <div class="schedule-custom">
    <label>Date<input type="date" name="send_date" min={firstDate} required bind:value={sendDate}></label>
    <label>Time<input type="time" name="send_time" min={sendDate === firstDate ? firstTime : undefined} required bind:value={sendTime}></label>
  </div>
</div>
