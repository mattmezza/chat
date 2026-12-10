<script>
  import { webLink } from "../web-link.js";
  import { previewColor, previewSize } from "./image-preview.js";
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
  {@const type = file.mime.split('/')[0]}
  {@const details = {
    href: src, 'data-do': 'open-attachment', 'data-chat': page.channel, 'data-workspace': page.workspace,
    'data-thread': message.thread_id || message.id, 'data-mime': file.mime, 'data-name': file.name,
    'data-image-color': file.image_color ?? undefined,
  }}
  <div class="message-attachment">
    {#if type === 'audio'}
      <audio class="message-media" controls preload="metadata" {src}></audio>
    {:else if type === 'video'}
      <!-- svelte-ignore a11y_media_has_caption (Conversation uploads may have no caption track.) -->
      <video class="message-media" controls preload="metadata" {src}></video>
    {:else if type === 'image'}
      <a class="attachment-image" {...details} aria-label={'Preview ' + file.name} data-image-state="loading"
        style={[previewSize(file.image_width, file.image_height), previewColor(file.image_color)].filter(Boolean).join(';')}>
        <img class="message-image" data-image-src={src} width={file.image_width || undefined}
          height={file.image_height || undefined} decoding="async" alt="">
      </a>
    {/if}
    <div class="file-card">
      <a class="attachment-open" {...details} title={'Open ' + file.name}>
        <span class="file-icon"><i class="icon i-file" aria-hidden="true"></i></span>
        <span><strong>{file.name}</strong><small>{size(file.size)}</small></span>
      </a>
      <a class="icon-button attachment-download" href={src + '?download=1'} download
        aria-label={'Download ' + file.name} title={'Download ' + file.name}><i class="icon i-download" aria-hidden="true"></i></a>
    </div>
  </div>
{/each}
