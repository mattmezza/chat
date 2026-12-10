<script>
  import { webLink } from "../web-link.js";
  import Icon from "./Icon.svelte";
  let { data } = $props();
  let resources = $derived(data?.resources);
  let dm = $derived(data?.channel?.kind === "dm");
</script>

{#snippet bookmark(entry)}
  <div class="bookmark-item" draggable="true" data-bookmark={entry.id} data-parent={entry.parent}>
    <a href={webLink(entry.url)} target="_blank" rel="noopener noreferrer" draggable="false" title={entry.url}>
      {#if entry.icon}<img src={'/link-icons/' + entry.link_id} alt="" loading="lazy"/>{:else}<Icon name="link"/>{/if}
      <span>{entry.label}</span>
    </a>
    <button type="button" class="icon-button" data-do="bookmark-edit" data-bookmark-id={entry.id} aria-label="Edit bookmark" title="Edit bookmark"><Icon name="edit"/></button>
  </div>
{/snippet}

{#if resources && (!dm || resources.pins)}
  <div class="channel-resources" aria-label="Channel bookmarks and pins">
    <div class="bookmark-bar" data-bookmark-root>
      {#each resources.items.filter(entry => !entry.parent) as entry (entry.id)}
        {#if entry.kind === "link"}
          {@render bookmark(entry)}
        {:else}
          <details class="bookmark-folder" draggable="true" data-bookmark={entry.id} data-parent="0">
            <summary data-drop-folder={entry.id}><Icon name="folder-open"/><span>{entry.label}</span><Icon name="chevron-down"/></summary>
            <div class="bookmark-folder-content" data-drop-folder={entry.id}>
              {#each resources.items.filter(child => child.parent === entry.id) as child (child.id)}{@render bookmark(child)}{/each}
              <div class="bookmark-folder-actions">
                <button type="button" class="icon-button" data-do="bookmark-add" data-folder={entry.id} aria-label="Add bookmark to folder" title="Add bookmark"><Icon name="plus"/></button>
                <button type="button" class="icon-button" data-do="bookmark-edit" data-bookmark-id={entry.id} aria-label="Edit folder" title="Edit folder"><Icon name="edit"/></button>
              </div>
            </div>
          </details>
        {/if}
      {/each}
      {#if !dm}
        <button type="button" data-do="bookmark-add" class="resource-button"><Icon name="plus"/><span>{resources.items.length ? "Bookmark" : "Add bookmark"}</span></button>
      {/if}
    </div>
    <button type="button" data-do="channel-pins" class="resource-button pins-button"><Icon name="pin"/><span>{resources.pins ? resources.pins + " pinned" : "Pins"}</span></button>
  </div>
{/if}
