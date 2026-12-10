import { escape, link, repo } from "./site.mjs";

const number = new Intl.NumberFormat("en-US");
const decimal = new Intl.NumberFormat("en-US", { minimumFractionDigits: 1, maximumFractionDigits: 1 });
const milliseconds = new Intl.NumberFormat("en-US", { maximumFractionDigits: 2 });
const ceiling = (values, step) => Math.ceil(Math.max(...values) / step) * step;

export const benchmarkTitle = "Performance benchmarks";
export const benchmarkSummary = "See measured memory, page latency, and the effect of dedicated workspace databases on Super Simple Chat.";

export function benchmarks(http, writes) {
  const benchmarkVersion = http.release;
  if (!/^v[0-9]+\.[0-9]+\.[0-9]+$/.test(benchmarkVersion) || writes.release !== benchmarkVersion) {
    throw new Error("Use benchmark reports from the same tagged release.");
  }
  const { fixture, memory_after_workload_kib: after, latencies } = http;
  const peakRam = decimal.format(after.VmHWM / 1024);
  const setupRam = decimal.format(http.memory_kib.after_owner_setup.VmRSS / 1024);
  const memory = [
    ["After owner setup", http.memory_kib.after_owner_setup.VmRSS / 1024],
    ["Resident after the workload", after.VmRSS / 1024],
    ["Peak during the run", after.VmHWM / 1024],
  ];
  const endpoints = [
    ["Channel timeline", "timeline_json"],
    ["Full-text message search", "message_search"],
    ["People directory", "people_first_page"],
    ["Group roster", "group_members"],
    ["People search", "people_search"],
    ["Workspace state", "workspace_state"],
  ];
  const writeRuns = [
    ["Shared database, idle", writes.shared_idle],
    ["Shared database, under load", writes.shared_under_load],
    ["Dedicated database, under load", writes.dedicated_under_load],
  ];

  const memoryRows = memory.map(([label, value]) => [label, [value]]);
  const endpointRows = endpoints.map(([label, key]) => [label, [latencies[key].p50_ms, latencies[key].p95_ms]]);
  const writeRows = writeRuns.map(([label, data]) => [label, [data.quiet_send.p50_ms, data.quiet_send.p95_ms]]);
  const scope = `The synthetic workspace had ${number.format(fixture.users)} members and ${number.format(fixture.messages)} messages. The run made ${fixture.requests_per_route} requests per route at ${fixture.concurrency} concurrent clients over loopback. Calls and uploads were outside the fixture.`;
  const writeScope = `Two workspaces had ${number.format(writes.fixture.history_per_workspace)} historical messages each. ${writes.fixture.hot_concurrent_senders} writers sent concurrent @all messages to ${writes.fixture.hot_channel_other_members} other members in the busy workspace while the quiet one sent ${writes.fixture.quiet_probes} messages. The dedicated configuration ran separate processes and databases on the same host.`;

  function chart(title, rows, keys, unit, step, formatter) {
    const max = ceiling(rows.flatMap(([, values]) => values), step);
    return `<figure class="chart">
      <figcaption>${title}</figcaption>
      <div class="chart-axis"><span>0</span><span>${number.format(max)} ${unit}</span></div>
      <ul class="chart-rows">${rows.map(([label, values]) => `<li><span>${label}</span><div>
        ${values.map((value, index) => `<div class="chart-series"><meter aria-hidden="true" min="0" max="${max}" value="${value}" class="series-${index + 1}"></meter><span><span class="sr-only">${escape(keys[index])} </span>${formatter.format(value)}${keys.length === 1 ? ` ${unit}` : `<span class="sr-only"> ${unit}</span>`}</span></div>`).join("")}
      </div></li>`).join("")}</ul>
      ${keys.length > 1 ? `<div class="chart-key"><span>${keys[0]}</span><span>${keys[1]}</span></div>` : ""}
    </figure>`;
  }

  const sharedP95 = milliseconds.format(writes.shared_under_load.quiet_send.p95_ms);
  const dedicatedP95 = milliseconds.format(writes.dedicated_under_load.quiet_send.p95_ms);
  const html = `
  <section class="wrap page-intro benchmark-intro">
    <p class="eyebrow">Published results · ${benchmarkVersion}</p><h1>What does it take to run team chat?</h1>
    <p>We measured memory and response times with ${number.format(fixture.users)} members and ${number.format(fixture.messages)} messages. The fixtures and raw results are public.</p>
    <div class="actions">${link("Read the methodology", "#methodology", "button outline")}${link("Download the data", "#benchmark-data", "text-link")}</div>
  </section>
  <div class="metrics wrap benchmark-metrics">
    <div><strong>${setupRam} <small>MiB</small></strong><span>RAM after owner setup</span></div>
    <div><strong>${peakRam} <small>MiB</small></strong><span>Peak RAM in the run</span></div>
    <div><strong>${Math.round(latencies.timeline_json.p95_ms)} <small>ms</small></strong><span>Channel timeline p95</span></div>
  </div>
  <div class="wrap benchmark-content">
    <section class="bench-section">
      <div class="section-intro"><h2>Memory and page latency</h2><p>Page timings cover server responses on loopback. The median is p50. At p95, 95% of requests finished within that time.</p></div>
      <div class="benchmark-grid">${chart("Server resident memory", memoryRows, ["Resident memory"], "MiB", 10, decimal)}
      ${chart("Response times in milliseconds", endpointRows, ["Median (p50)", "95th percentile (p95)"], "ms", 50, milliseconds)}</div>
    </section>
    <section class="bench-section">
      <div class="section-intro"><h2>When another workspace gets busy</h2><p>With writers active in both workspaces, the quiet workspace’s send time at p95 was <strong>${sharedP95} ms</strong> on the shared database and <strong>${dedicatedP95} ms</strong> with its own database and process.</p></div>
      ${chart("Quiet workspace send response in milliseconds", writeRows, ["Median (p50)", "95th percentile (p95)"], "ms", 25, milliseconds)}
    </section>
    <section class="bench-section methodology" id="methodology">
      <div><h2>How we measured it</h2><p>The server and clients ran on a Linux x86-64 machine with an Intel Core Ultra 5 235U. The release executable served loopback requests with its database on tmpfs. RAM figures measure the chat process. Allow separately for the operating system, filesystem cache, proxy, and optional call service.</p><p>${scope}</p><p>${writeScope}</p><p>${link("Run the benchmarks yourself", "/docs/operations/#benchmark", "text-link")}</p></div>
      <div id="benchmark-data"><h3>Raw results</h3><div class="data-links">${link("Workspace benchmark JSON", "/benchmarks/workspace.json", "button outline")}${link("Write benchmark JSON", "/benchmarks/writes.json", "button outline")}${link("Benchmark scripts on GitHub", `${repo}/tree/${benchmarkVersion}/tests`, "text-link", "corner")}</div></div>
    </section>
  </div>`;

  const text = `## ${benchmarkTitle}

${benchmarkSummary}

Measured on Super Simple Chat ${benchmarkVersion} on an Intel Core Ultra 5 235U Linux host. ${scope}

- RAM after setup: ${setupRam} MiB RSS.
- Peak RAM: ${peakRam} MiB.
${endpointRows.map(([label, [median, p95]]) => `- ${label}: median ${median} ms, p95 ${p95} ms.`).join("\n")}

${writeScope}
${writeRows.map(([label, [median, p95]]) => `- ${label}: send median ${median} ms, p95 ${p95} ms.`).join("\n")}

- [Benchmark methodology](https://supersimple.chat/benchmarks/#methodology)
- [Raw workspace benchmark JSON](https://supersimple.chat/benchmarks/workspace.json)
- [Raw write benchmark JSON](https://supersimple.chat/benchmarks/writes.json)`;
  return { peakRam, setupRam, scope, benchmarkVersion, html, text };
}
