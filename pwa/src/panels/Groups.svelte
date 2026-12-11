<script>
  import EmptyState from "./EmptyState.svelte";
  import Icon from "./Icon.svelte";
  let { data, key, after, show, action } = $props();
</script>
<div class="wide-page directory-page">
  <a href={'/app/' + key + '/people'} class="profile-directory-link" data-do="people"><Icon name="arrow-left"/> People</a>
  <div class="page-head"><h1 tabindex="-1">User groups</h1>
    {#if data.can_manage}<button type="button" class="primary" data-setting="group-new" onclick={() => action("group-new", 0)}><Icon name="plus"/> New group</button>{/if}
  </div>
  <div class="feature-list group-directory">
    {#each data.groups as group (group.id)}
      <article class="feature-row"><span class="directory-channel-icon"><Icon name="users"/></span><div class="group-title">
        <strong>@{group.name}</strong><small data-group-size={group.id}>{group.members} {group.members === 1 ? "member" : "members"}</small></div>
        {#if data.can_manage}
          <div class="group-row-actions">
            <button type="button" class="secondary" data-setting="group-members" data-id={group.id} onclick={() => action("group-members", group.id)}>Manage members</button>
            {#each [["group-channels","Auto-join channels","hash"],["group-rename","Rename group","edit"],["group-delete","Delete group","trash"]] as [id,label,icon]}
              <button type="button" class="icon-button" data-setting={id} data-id={group.id} title={label} aria-label={label} onclick={() => action(id, group.id)}><Icon name={icon}/></button>
            {/each}
          </div>
        {/if}
      </article>
    {:else}<EmptyState icon="user-group" message="No user groups on this page." />{/each}
  </div>
  {#if after || data.next}<nav class="directory-pagination" aria-label="User group pages">
    {#if after}<button type="button" class="secondary" data-group-page="0" onclick={() => show(0)}>First page</button>{/if}
    {#if data.next}<button type="button" class="secondary" data-group-page={data.next} onclick={() => show(data.next)}>Next page</button>{/if}
  </nav>{/if}
</div>
