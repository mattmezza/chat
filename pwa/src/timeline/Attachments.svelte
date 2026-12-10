<script>
  import { webLink } from "../web-link.js";
  let { message, page } = $props();
  const size = n => n < 1024 ? n + ' B' : n < 1048576 ? (n / 1024).toFixed(1) + ' KB' : (n / 1048576).toFixed(1) + ' MB';
</script>

{#each message.links as link}
  <a class="link-preview" target="_blank" rel="noopener noreferrer" href={webLink(link.url)}>
    {#if link.icon}<img alt="" src={'/link-icons/' + link.id} loading="lazy">{/if}
    <span><small>{link.host}</small><strong>{link.title || link.url}</strong>
      {#if link.description}<span>{link.description}</span>{/if}
    </span>
  </a>
{/each}
{#each message.files as file}
  {@const src = '/files/' + file.public_id}
  {#if file.mime.startsWith('audio/')}
    <audio class="message-media" controls preload="metadata" {src}></audio>
  {:else if file.mime.startsWith('video/')}
    <video class="message-media" controls preload="metadata" {src}></video>
  {:else if file.mime.startsWith('image/')}
    <button type="button" class="attachment-image"><img class="message-image" {src} decoding="async" alt={'Preview ' + file.name}></button>
  {/if}
  <div class="file-card">
    <a class="attachment-open" href={src} data-do="open-attachment" data-chat={page.channel}
      data-workspace={page.workspace} data-thread={message.thread_id || message.id} data-mime={file.mime} data-name={file.name}>
      <span class="file-icon"><i class="icon i-file" aria-hidden="true"></i></span><span><strong>{file.name}</strong><small>{size(file.size)}</small></span>
    </a>
    <a class="icon-button attachment-download" href={src + '?download=1'} download aria-label="Download attachment">
      <i class="icon i-download" aria-hidden="true"></i>
    </a>
  </div>
{/each}
