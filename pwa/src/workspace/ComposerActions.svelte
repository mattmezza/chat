<script>
    import { clockOptions } from "./presentation.js";

    const optionsId = $props.id();
    let open = $state(false);
    let preset = $state(null);
    let group, trigger;

    function toggleSchedule() {
        if (trigger.getAttribute("aria-disabled") === "true") return;
        if (open) {
            open = false;
            return;
        }
        const now = new Date();
        const daysAhead = now.getDay() === 5 ? 3 : now.getDay() === 6 ? 2 : 1;
        const date = new Date(now.getFullYear(), now.getMonth(), now.getDate() + daysAhead, 9);
        const day = date.getDay() === 1 ? "Monday" : "Tomorrow";
        const time = new Intl.DateTimeFormat(undefined, { hour: "numeric", minute: "2-digit", ...clockOptions() });
        preset = { label: `${day} at ${time.format(date)}`, due: date.getTime() / 1000 };
        open = true;
    }

    function dismiss(event) {
        if (open && !group.contains(event.target)) open = false;
    }

    function closeSchedule() {
        open = false;
        trigger.focus({ preventScroll: true });
    }

    function escape(event) {
        if (!open || event.key !== "Escape") return;
        event.preventDefault();
        event.stopPropagation();
        closeSchedule();
    }
</script>

<svelte:window onpointerdown={dismiss} onfocusin={dismiss} onkeydowncapture={escape} />

<div class="composer-actions">
    <div class="composer-options">
        <button type="button" class="icon-button formatting-toggle" data-do="toggle-format" aria-label="Toggle formatting toolbar" title="Toggle formatting toolbar"><i class="icon i-bold" aria-hidden="true"></i></button>
        <button type="button" class="icon-button attach-button" data-do="attach" title="Attach a file" aria-label="Attach a file"><i class="icon i-plus" aria-hidden="true"></i></button>
        <button type="button" class="icon-button" data-do="emoji" title="Add emoji" aria-label="Add emoji"><i class="icon i-smile" aria-hidden="true"></i></button>
        <button type="button" class="icon-button" data-do="record-voice" title="Record voice message" aria-label="Record voice message"><i class="icon i-mic" aria-hidden="true"></i></button>
        <button type="button" class="icon-button" data-do="record-video" title="Record video message" aria-label="Record video message"><i class="icon i-video" aria-hidden="true"></i></button>
    </div>
    <div class="send-options" role="group" aria-label="Send message" bind:this={group}>
        <button class="send-button" type="submit" title="Send message" aria-label="Send message" onclick={() => open = false}>
            <i class="icon i-send" aria-hidden="true"></i>
            <span class="scheduled-save-label">Save</span>
        </button>
        <button class="schedule-trigger" type="button" title="Schedule send options" aria-label="Schedule send options"
            aria-controls={optionsId} aria-expanded={open} bind:this={trigger} onclick={toggleSchedule}>
            <i class="icon i-chevron-down" aria-hidden="true"></i>
        </button>
        <div class="pop-menu schedule-options" role="group" aria-label="Schedule send options" id={optionsId} hidden={!open} inert={!open}>
            <button type="button" data-do="schedule" data-due={preset?.due} onclick={closeSchedule}>
                <i class="icon i-clock" aria-hidden="true"></i>{preset?.label}
            </button>
            <button type="button" data-do="schedule" onclick={closeSchedule}>
                <i class="icon i-calendar" aria-hidden="true"></i>Custom…
            </button>
        </div>
    </div>
</div>
<input type="file" name="attachment" multiple hidden>
