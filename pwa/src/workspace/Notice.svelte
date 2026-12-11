<script>
  import EmptyState from "../panels/EmptyState.svelte";

  let { kind } = $props();
</script>

{#if kind === "help"}
  <p><strong>⌘ / Ctrl + K</strong> searches your workspace. <strong>Enter</strong> sends a message and <strong>Shift + Enter</strong> adds a line.</p>
  <p>Use the controls on a message to quote, react, reply in a thread, or save it. Open a call to share your screen.</p>
{:else if kind === "install"}
  <p>Use your browser’s Install app or Add to Home Screen command. Super Simple Chat opens in its own window when installed.</p>
{:else if kind === "calls-unavailable"}
  <p>Ask a workspace administrator to connect a Videocalls server to enable voice and video calls.</p>
  <a class="secondary" href="https://supersimple.chat/docs/calls/" target="_blank" rel="noopener">View call setup</a>
{:else}
  <div class="page-head"><h1 tabindex="-1">Your workspace</h1></div>
  {#if kind === "empty-workspace"}
    <EmptyState icon="chat-bubble-left-right" title="No conversations yet" message="Ask your workspace admin to add you to a channel." />
  {:else}
    <EmptyState icon="user-group" title="No workspaces yet" message="Ask an administrator for an invitation." />
  {/if}
{/if}
