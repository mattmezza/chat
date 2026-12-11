<script>
  import EmptyState from "./EmptyState.svelte";
  import Icon from "./Icon.svelte";
  import DataBox from "./DataBox.svelte";
  import DataTable from "./DataTable.svelte";
  import MemberBrowser from "./MemberBrowser.svelte";
  import { date, size } from "./presentation.js";
  let { view, data, days, show, read, base, key } = $props();
  let org = $derived(view === "organization");
  let ws = $derived(view === "workspace");
  let summary = $derived(data.summary?.[0] || {});
  let totals = $derived(data.totals?.[0] || {});
  let rows = $derived((org ? data.workspaces : ws ? data.channels : data.people) || []);
  let activity = $derived(data.activity || []);
  let high = $derived(Math.max(1, ...activity.map(row => row.messages)));
  let metrics = $derived([
    ["messages-square", "Messages", org ? rows.reduce((sum, row) => sum + row.messages, 0) : summary.messages],
    ["users", org ? "Workspace seats" : "Active authors", org ? rows.reduce((sum, row) => sum + row.seats, 0) : summary.authors],
    ["video", "Meetings", org ? rows.reduce((sum, row) => sum + row.meetings, 0) : summary.meetings],
    ["files", "Content storage", size(org ? rows.reduce((sum, row) => sum + row.bytes + row.text_bytes, 0) : summary.bytes + summary.text_bytes)],
    ...(org ? [["layout-grid","Workspaces",totals.workspaces],["users","Unique seats",totals.unique_seats],["users","Active authors",totals.active_authors]]
      : [["chat","Thread replies",summary.replies],["smile","Reactions",summary.reactions],["file","Files shared",summary.shared_files],
        ["headset","Meeting attendees",summary.attendees],["clock","Meeting minutes",Math.round((summary.call_seconds || 0) / 60)]]),
    ...(ws ? [["users","Seats",summary.seats],["shield","Guests",summary.guests],
      ["files","Average storage per seat",size(summary.seats ? Math.floor(data.seat_bytes / summary.seats) : 0)]] : []),
  ]);
</script>
{#snippet activityRows()}
  <DataBox title={org ? "Workspace activity and storage" : ws ? "Channel activity" : "Contributors"}>
    {#if rows.length}
      <DataTable headers={org ? ["Workspace","Seats","Channels","Messages","Active authors","Meetings","Content storage"]
        : ws ? ["Channel","Messages","Authors"] : ["Teammate","Messages","Latest activity"]}>
        {#each rows as row}
          <tr><td>{ws ? "#" : ""}{row.name}</td>
            {#if org}<td>{row.seats}</td><td>{row.channels}</td>{/if}
            <td>{row.messages}</td>
            {#if org || ws}<td>{row.authors}</td>{/if}
            {#if org}<td>{row.meetings}</td><td>{size(row.bytes + row.text_bytes)}</td>{:else if !ws}<td><time>{date(row.last, true)}</time></td>{/if}
          </tr>
        {/each}
      </DataTable>
    {:else}<EmptyState compact icon="chart-bar" message="No activity during this period." />{/if}
  </DataBox>
{/snippet}
<div class="page-head"><h1 tabindex="-1">{org ? "Organization" : ws ? "Workspace" : "Channel"} insights</h1>
  <select aria-label="Time range" data-days value={days} onchange={(event) => show(view, +event.currentTarget.value)}>
    <option value={7}>Last 7 days</option><option value={30}>Last 30 days</option><option value={90}>Last 90 days</option>
  </select>
</div>
<div class="tabs">
  {#each [["workspace","Workspace",data.is_admin],["organization","Organization",data.is_admin],["channel","Channel",view === "channel" || data.can_manage_channel]] as [key,label,visible]}
    {#if visible}<button type="button" data-setting={'insights-' + key} class:current={key === view}
      aria-current={key === view ? "page" : undefined} onclick={() => show(key, days)}>{label}</button>{/if}
  {/each}
</div>
<div class="metrics">
  {#each metrics as [icon,label,value]}<div class="metric"><Icon name={icon}/><b>{value ?? 0}</b><span>{label}</span></div>{/each}
</div>
{#if org}{@render activityRows()}{/if}
<DataBox title={org ? "Organization message activity" : "Message activity"}>
  {#if activity.length}<div class="chart">
    {#each activity as row (row.day)}<div class="chart-row"><span>{row.day}</span><span><i style:--bar-width={Math.floor(100 * row.messages / high) + '%'}></i></span><b>{row.messages}</b></div>{/each}
  </div>{:else}<EmptyState compact icon="chat-bubble-left-right" message="No messages in this time range." />{/if}
</DataBox>
{#if ws}
  <DataBox title="Storage by seat"><MemberBrowser {read} {base} {key} view="storage" label="Find a teammate"/></DataBox>
{/if}
{#if !org}{@render activityRows()}{/if}
