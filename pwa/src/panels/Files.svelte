<script>
  import EmptyState from "./EmptyState.svelte";
  import { untrack } from "svelte";
  import Icon from "./Icon.svelte";
  import { conversation, date, modified, size } from "./presentation.js";
  let { rows, filters, key, load, jump } = $props();
  let filter = $state(untrack(() => filters.filter || ""));
  let q = $state(untrack(() => filters.q || ""));
  function search(event) {
    event.preventDefault();
    void load({ q: q.trim(), filter });
  }
</script>

<section class="wide-page files-page">
  <div class="page-head"><h1 tabindex="-1">Files</h1></div>
  <div class="directory-card">
    <form class="files-filters" onsubmit={search}>
      <label class="dialog-search"><Icon name="search"/><input type="search" aria-label="Search file names" name="q"
        maxlength="160" placeholder="Search file names" bind:value={q}/></label>
      <select name="filter" aria-label="Who shared the file" bind:value={filter} onchange={(event) => event.currentTarget.form.requestSubmit()}>
        <option value="">Shared with me</option><option value="mine">Shared by me</option><option value="all">All files</option>
      </select><button class="primary">Search</button>
    </form>
    <div class="feature-list">
      {#each rows.slice(0, 40) as file (file.id)}
        <article class="feature-row shared-file">
          <span class="directory-channel-icon"><Icon name="file"/></span>
          <div><a href={'/files/' + file.public_id} data-do="open-attachment" data-chat={file.channel}
          data-thread={file.thread_id || file.message} data-mime={file.mime} data-name={file.name}
          data-image-color={file.image_color ?? undefined}><strong>{file.name}</strong></a>
            <small>{file.author} · {file.kind === "dm" ? "Direct message" : "#" + file.slug} · <time data-local-time={file.created}>{date(file.created)}</time> · {size(file.size)}</small></div>
          <div class="file-row-actions">
            <a class="secondary" href={conversation(key, file.kind, file.channel, file.slug) + '?m=' + file.message + (file.thread_id ? '&t=' + file.thread_id : '')}
              data-file-message={file.message} data-chat={file.channel} data-thread={file.thread_id || 0}
              onclick={(event) => { if (!modified(event)) { event.preventDefault(); void jump(file); } }}>View message</a>
            <a class="icon-button" href={'/files/' + file.public_id + '?download=1'} download aria-label="Download" title="Download"><Icon name="download"/></a>
          </div>
        </article>
      {:else}<EmptyState icon="paper-clip" message="No matching files." />{/each}
    </div>
    <nav class="directory-pagination" aria-label="Files pages">
      {#if filters.before}<button type="button" class="secondary" data-file-before="0" onclick={() => load({ ...filters, before: 0 })}>First page</button>{/if}
      {#if rows.length > 40}<button type="button" class="secondary" data-file-before={rows[39].id} onclick={() => load({ ...filters, before: rows[39].id })}>Next page</button>{/if}
    </nav>
  </div>
</section>
