<script>
  import Icon from "./Icon.svelte";
  import Avatar from "../workspace/Avatar.svelte";
  import { alternate, name, presence } from "./presentation.js";
  let { person, screen = false } = $props();
  let status = $derived(presence(person));
  let label = $derived(name(person, person.show_display));
  let alias = $derived(alternate(person, person.show_display));
  let current = $derived((person.status_text || person.status_emoji) && (!person.status_until || person.status_until > Date.now() / 1000));
  function localTime(zone) {
    try { return new Intl.DateTimeFormat(undefined, { timeZone: zone, hour: "numeric", minute: "2-digit", timeZoneName: "short" }).format(); }
    catch { return zone; }
  }
</script>

{#snippet actions()}
  {#if person.self}
    <button type="button" class="primary" data-do="edit-own-profile"><Icon name="square-pen"/> Edit profile</button>
  {:else if person.can_message}
    <button type="button" class="primary" data-do="message-author" data-user={person.id}><Icon name="messages-square"/> Message</button>
  {/if}
{/snippet}
{#snippet details()}
  {#if person.pronouns}<div><dt><Icon name="users"/>Pronouns</dt><dd>{person.pronouns}</dd></div>{/if}
  {#if person.location}<div><dt><Icon name="globe"/>Location</dt><dd>{person.location}</dd></div>{/if}
  {#if person.timezone}<div><dt><Icon name="clock"/>Local time</dt><dd><time data-profile-zone={person.timezone}>{localTime(person.timezone)}</time></dd></div>{/if}
  <div><dt><Icon name="users"/>Workspace role</dt><dd>{person.role?.[0]?.toUpperCase() + person.role?.slice(1)}</dd></div>
{/snippet}
{#snippet availability()}
  <span class={'profile-presence ' + status}>{status[0].toUpperCase() + status.slice(1)}</span>
  {#if current}
    {#if screen}<span class="profile-current-status">{[person.status_emoji, person.status_text].filter(Boolean).join(" ")}</span>
    {:else}<span class="contact-status">{#if person.status_emoji}<span class="contact-status-emoji">{person.status_emoji}</span>{/if}{person.status_text}</span>{/if}
  {/if}
{/snippet}

{#if screen}
  <div class="wide-page profile-page" data-profile-key={person.profile_key}>
    <a href={'/app/' + person.workspace_key + '/people'} class="profile-directory-link" data-do="people"><Icon name="arrow-left"/> People</a>
    <article class="profile-hero"><div class="profile-cover" aria-hidden="true"></div><div class="profile-hero-content">
      <div class="profile-action-row"><Avatar {person} presence={status}/>{@render actions()}</div>
      <h1 tabindex="-1">{label}</h1>
      {#if alias || person.job_title}<p class="profile-job">{[alias && '(' + alias + ')', person.job_title].filter(Boolean).join(' · ')}</p>{/if}
      <div class="profile-availability">{@render availability()}</div>
    </div></article>
    <div class="profile-details-grid">
      {#if person.bio_html}<section class="profile-detail-card profile-about"><h2>About</h2><p>{@html person.bio_html}</p></section>{/if}
      <section class="profile-detail-card"><h2>Details</h2><dl>{@render details()}</dl></section>
    </div>
  </div>
{:else}
  <section class="contact-card">
    <header class="contact-header">
      <button type="button" class="icon-button contact-close" data-close-dialog aria-label="Close"><Icon name="x"/></button>
      <div class="contact-identity"><Avatar {person}/><div class="contact-name"><h2 tabindex="-1" data-focus>{label}</h2>
        {#if alias}<p class="contact-full-name">({alias})</p>{/if}
        {#if person.job_title}<p class="contact-job">{person.job_title}</p>{/if}
      </div></div>
      <div class="contact-availability">{@render availability()}</div>
    </header>
    <div class="contact-body">
      {#if person.bio_html}<section class="contact-about"><h3>About</h3><p>{@html person.bio_html}</p></section>{/if}
      <dl class="contact-details">{@render details()}</dl>
    </div>
    <footer class="contact-actions">
      <a class="contact-profile-link" href={'/app/' + person.workspace_key + '/profile/' + person.profile_key} data-do="profile"
        data-user={person.id}><span>View profile</span> <Icon name="arrow-right"/></a>
      {@render actions()}
    </footer>
  </section>
{/if}
