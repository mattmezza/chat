<script module>
  const categories = [
    ["Recent", "🕘"], ["Smileys & Emotion", "😀"], ["People & Body", "👋"],
    ["Animals & Nature", "🌿"], ["Food & Drink", "🍎"], ["Travel & Places", "🌍"],
    ["Activities", "⚽"], ["Objects", "💡"], ["Symbols", "🔣"], ["Flags", "🏳️"],
  ];
  const aliases = new Map([
    ["👍", "thumbsup +1 like agree approve"], ["👎", "thumbsdown -1 disagree"], ["😂", "lol joy laugh"],
    ["🤣", "rofl lol laugh"], ["❤️", "love heart"], ["🎉", "tada celebrate party confetti"], ["👏", "applause"],
    ["🙌", "hooray praise raised hands"], ["🙏", "thanks thank you pray"], ["✅", "done yes checkmark"],
    ["🔥", "fire hot"], ["🚀", "ship launch"], ["👀", "look watching"], ["💯", "100 perfect"],
    ["😄", "happy smile"], ["😊", "happy blush"], ["🤔", "thinking hmm"], ["💀", "skull dead"],
    ["💩", "poop"], ["🤝", "deal agreement handshake"], ["👋", "hi hello goodbye wave"], ["😭", "cry sad"],
  ]);
  let catalogPromise;

  function loadCatalog() {
    return catalogPromise ??= fetch("/assets/chat/emoji-catalog.json")
      .then((response) => {
        if (!response.ok) throw Error("Emoji could not be loaded.");
        return response.json();
      })
      .catch((error) => {
        catalogPromise = undefined;
        throw error;
      });
  }

  function normalize(value) {
    return value.toLowerCase().normalize("NFKD").replace(/\p{M}/gu, "").replace(/[-_:]+/gu, " ").trim();
  }

  function recentEmoji(local) {
    try {
      const saved = JSON.parse(local.get("chat-emoji-recent", "[]"));
      if (Array.isArray(saved)) return saved.slice(0, 24);
    } catch {}
    return [];
  }
</script>

<script>
  import EmptyState from "../panels/EmptyState.svelte";
  import { onMount } from "svelte";

  let { local, pick } = $props();
  let catalog = $state();
  let failed = $state(false);
  let recent = $state([]);
  let group = $state(categories[1][0]);
  let text = $state("");
  let tone = $state("0");
  let focused = $state(0);
  let preview = $state();
  let search, grid, scroller;

  const query = $derived(normalize(text));
  const index = $derived(Object.values(catalog || {}).flat().map((entry) => ({
    entry, name: normalize(entry[1]), terms: normalize(aliases.get(entry[0]) || ""),
    glyphs: [entry[0], ...(entry[2] || [])].filter(Boolean).map(normalize),
  })));
  const byGlyph = $derived(new Map(index.map(({ entry }) => [entry[0], entry])));
  const results = $derived.by(() => {
    if (!query) return group === "Recent" ? recent.map((glyph) => byGlyph.get(glyph)) : catalog?.[group] || [];
    const words = query.split(/\s+/);
    return index.map(({ entry, name, terms, glyphs }) => ({
      entry,
      rank: name === query || glyphs.includes(query) ? 3
        : name.startsWith(query) || terms.split(" ").includes(query) ? 2
        : words.every((word) => (name + " " + terms).includes(word)) ? 1 : 0,
    })).filter(({ rank }) => rank).sort((a, b) => b.rank - a.rank).map(({ entry }) => entry);
  });
  const visible = $derived(query ? results.slice(0, 120) : results);
  const glyphFor = ([glyph, , variants]) => variants?.[Number(tone) - 1] || glyph;

  onMount(() => {
    tone = local.get("chat-emoji-tone", "0");
    if (!/^[0-5]$/.test(tone)) tone = "0";
    let active = true;
    loadCatalog().then((value) => {
      if (!active) return;
      const glyphs = new Set(Object.values(value).flat().map(([glyph]) => glyph));
      recent = recentEmoji(local).filter((glyph) => glyphs.has(glyph));
      if (recent.length) group = "Recent";
      catalog = value;
    }).catch(() => { if (active) failed = true; });
    return () => { active = false; };
  });

  function resetNavigation() {
    focused = 0;
    preview = undefined;
    scroller.scrollTop = 0;
  }
  function choose(entry) {
    if (!entry) return;
    local.set("chat-emoji-recent", JSON.stringify([entry[0], ...recent.filter((value) => value !== entry[0])].slice(0, 24)));
    pick(glyphFor(entry));
  }
  function searchKey(event) {
    if (event.key === "ArrowDown" && grid.firstElementChild) {
      event.preventDefault();
      grid.firstElementChild.focus();
    } else if (event.key === "Enter" && visible.length && !event.isComposing) {
      event.preventDefault();
      choose(visible[0]);
    }
  }
  function optionKey(event, index) {
    const columns = getComputedStyle(grid).gridTemplateColumns.split(" ").length;
    const destination = { ArrowLeft: index - 1, ArrowRight: index + 1, ArrowUp: index - columns, ArrowDown: index + columns,
      Home: 0, End: visible.length - 1 }[event.key];
    if (destination === undefined) return;
    event.preventDefault();
    if (event.key === "ArrowUp" && destination < 0) search.focus();
    else grid.children[Math.max(0, Math.min(visible.length - 1, destination))]?.focus();
  }
</script>

<div class="emoji-picker">
  <label class="dialog-search">
    <i class="icon i-search" aria-hidden="true"></i>
    <input type="search" placeholder="Search emoji…" aria-label="Search emoji" maxlength="80" data-focus
      bind:this={search} bind:value={text} oninput={resetNavigation} onkeydown={searchKey}>
  </label>
  <div class="emoji-categories" role="group" aria-label="Emoji categories">
    {#if catalog}
      {#each categories as [label, glyph] (label)}
        <button type="button" title={label} aria-label={label} data-category={label} aria-pressed={!query && label === group}
          onclick={() => { group = label; text = ""; resetNavigation(); }}>{glyph}</button>
      {/each}
    {/if}
  </div>
  <div class="emoji-heading">
    <h3 class="emoji-category-name">{query ? "Search results" : catalog ? group : "Emoji"}</h3>
    <span class="emoji-count" aria-live="polite">{catalog && query ? results.length + (results.length === 1 ? " match" : " matches") : ""}</span>
  </div>
  <div class="emoji-results" bind:this={scroller}>
    {#if !visible.length}
      {#if failed || !catalog}
        <p class="emoji-empty" role="status">{failed ? "Emoji could not be loaded. Reopen the picker to retry." : "Loading emoji…"}</p>
      {:else}
        <EmptyState icon={query ? "magnifying-glass" : "face-smile"} compact role="status"
          message={query ? "No emoji match your search." : "Emoji you use will appear here."} />
      {/if}
    {/if}
    <div class="emoji-grid" role="group" aria-label="Emoji" bind:this={grid}>
      {#each visible as entry, index (entry[0])}
        <button type="button" title={entry[1]} aria-label={entry[1]} data-index={index} tabindex={index === focused ? 0 : -1}
          onclick={() => choose(entry)}
          onfocus={() => { focused = index; preview = entry; }}
          onpointerenter={() => preview = entry}
          onkeydown={(event) => optionKey(event, index)}>{glyphFor(entry)}</button>
      {/each}
    </div>
  </div>
  <div class="emoji-footer">
    <div class="emoji-preview">
      <span aria-hidden="true">{preview ? glyphFor(preview) : "☺"}</span><span>{preview?.[1] || "Choose an emoji"}</span>
    </div>
    <label class="emoji-tone"><span>Skin tone</span>
      <select aria-label="Skin tone" value={tone} onchange={(event) => {
        tone = event.currentTarget.value;
        local.set("chat-emoji-tone", tone);
        resetNavigation();
      }}>
        <option value="0">✋ Default</option><option value="1">✋🏻 Light</option><option value="2">✋🏼 Medium-light</option>
        <option value="3">✋🏽 Medium</option><option value="4">✋🏾 Medium-dark</option><option value="5">✋🏿 Dark</option>
      </select>
    </label>
  </div>
</div>
