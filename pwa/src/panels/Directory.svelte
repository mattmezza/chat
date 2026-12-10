<script>
  import Icon from "./Icon.svelte";
  import MemberBrowser from "./MemberBrowser.svelte";
  let { view, read, base, key, role, filters, setUrl } = $props();
</script>
<div class={'wide-page ' + view + '-directory'}>
  <div class="page-head"><h1 tabindex="-1">{view === "channels" ? "Channels" : "People"}</h1>
    {#if role !== "guest"}
      {#if view === "channels"}<button type="button" class="primary" data-do="new-channel"><Icon name="plus"/> Create channel</button>
      {:else}<button type="button" class="secondary" data-do="groups"><Icon name="users"/> User groups</button>{/if}
    {/if}
  </div>
  <div class="directory-card"><MemberBrowser {read} {base} {key} {view} {filters} {setUrl}
    label={view === "channels" ? "Search by channel name or topic" : "Search by name or display name"}/></div>
</div>
