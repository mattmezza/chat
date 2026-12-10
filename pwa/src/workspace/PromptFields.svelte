<script>
  import { localDateTime } from "../panels/account.js";

  let { kind, value } = $props();
  const today = new Date();
  const weekday = new Intl.DateTimeFormat(undefined, { weekday: "long" });
  const toInput = (date) => localDateTime(+date / 1000).slice(0, 10);
  let dateInput;

  function choose(day) {
    const form = dateInput.form;
    if (form.querySelector(".primary").disabled) return;
    dateInput.value = day;
    form.requestSubmit();
  }
</script>

{#if kind === "confirm"}
  <p>{value}</p>
{:else if kind === "date"}
  <div class="jump-date-options" role="group" aria-label="Quick dates">
    {#each Array(8) as _, offset}
      {@const date = new Date(today.getFullYear(), today.getMonth(), today.getDate() - offset, 12)}
      {@const day = toInput(date)}
      <button class="secondary" type="button" data-quick-date={day} onclick={() => choose(day)}>
        {offset === 0 ? "Today" : offset === 1 ? "Yesterday" : "Last " + weekday.format(date)}
      </button>
    {/each}
  </div>
  <label>Go to date<input type="date" name="day" value={localDateTime(value).slice(0, 10)} max={toInput(today)} required data-focus bind:this={dateInput}></label>
{:else if kind === "link"}
  <label>Link text<input name="label" {value} data-focus></label>
  <label>URL<input type="url" name="url" required placeholder="https://"></label>
{:else if kind === "call"}
  <label>Meeting type<select name="mode" {value}><option value="video">Video call</option><option value="voice">Voice call</option></select></label>
{/if}
