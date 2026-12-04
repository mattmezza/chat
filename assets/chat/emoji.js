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

export async function mountEmojiPicker(root, local, pick) {
  const search = root.querySelector("input");
  const tabs = root.querySelector(".emoji-categories");
  const grid = root.querySelector(".emoji-grid");
  const scroller = root.querySelector(".emoji-results");
  const tone = root.querySelector("select");
  const heading = root.querySelector(".emoji-category-name");
  const message = root.querySelector(".emoji-empty");
  const preview = root.querySelector(".emoji-preview");
  const count = root.querySelector(".emoji-count");
  let catalog;
  try { catalog = await loadCatalog(); }
  catch {
    message.textContent = "Emoji could not be loaded. Reopen the picker to retry.";
    return;
  }
  if (!root.isConnected) return;

  const all = Object.values(catalog).flat();
  const byGlyph = new Map(all.map((entry) => [entry[0], entry]));
  const recent = recentEmoji(local).filter((value) => byGlyph.has(value));
  const groups = { ...catalog, Recent: recent.map((value) => byGlyph.get(value)) };
  const index = all.map((entry) => ({
    entry, name: normalize(entry[1]), terms: normalize(aliases.get(entry[0]) || ""),
    glyphs: [entry[0], ...(entry[2] || [])].filter(Boolean).map(normalize),
  }));
  let group = groups.Recent.length ? "Recent" : categories[1][0];
  tone.value = local.get("chat-emoji-tone", "0");
  if (!tone.value) tone.value = "0";
  const glyphFor = ([glyph, , variants]) => variants?.[+tone.value - 1] || glyph;
  let visible = [];

  function button(label, glyph) {
    const option = document.createElement("button");
    option.type = "button";
    option.textContent = glyph;
    option.title = label;
    option.setAttribute("aria-label", label);
    return option;
  }

  function showPreview(option) {
    preview.firstElementChild.textContent = option?.textContent || "☺";
    preview.lastElementChild.textContent = option?.title || "Choose an emoji";
  }

  function render() {
    const query = normalize(search.value);
    const terms = query.split(/\s+/);
    const results = query ? index.map(({ entry, name, terms: synonyms, glyphs }) => ({
      entry, rank: name === query || glyphs.includes(query) ? 3
        : name.startsWith(query) || synonyms.split(" ").includes(query) ? 2
        : terms.every((word) => `${name} ${synonyms}`.includes(word)) ? 1 : 0,
    })).filter(({ rank }) => rank).sort((a, b) => b.rank - a.rank).map(({ entry }) => entry) : groups[group];
    visible = results.slice(0, query ? 120 : results.length);
    for (const tab of tabs.children)
      tab.setAttribute("aria-pressed", String(!query && tab.dataset.category === group));
    heading.textContent = query ? "Search results" : group;
    count.textContent = query ? `${results.length} ${results.length === 1 ? "match" : "matches"}` : "";
    message.hidden = !!visible.length;
    message.textContent = query ? "No emoji match your search." : "Emoji you use will appear here.";
    grid.replaceChildren(...visible.map((entry, i) => {
      const option = button(entry[1], glyphFor(entry));
      option.dataset.index = i;
      option.tabIndex = i ? -1 : 0;
      return option;
    }));
    scroller.scrollTop = 0;
    showPreview();
  }

  function choose(i) {
    const entry = visible[i];
    if (!entry) return;
    local.set("chat-emoji-recent", JSON.stringify([entry[0], ...recent.filter((value) => value !== entry[0])].slice(0, 24)));
    pick(glyphFor(entry));
  }

  for (const [label, glyph] of categories) {
    const tab = button(label, glyph);
    tab.dataset.category = label;
    tab.onclick = () => {
      group = label;
      search.value = "";
      render();
    };
    tabs.append(tab);
  }
  search.oninput = render;
  tone.onchange = () => {
    local.set("chat-emoji-tone", tone.value);
    render();
  };
  search.onkeydown = (event) => {
    if (event.key === "ArrowDown" && grid.firstElementChild) {
      event.preventDefault();
      grid.firstElementChild.focus();
    } else if (event.key === "Enter" && visible.length && !event.isComposing) {
      event.preventDefault();
      choose(0);
    }
  };
  grid.onclick = (event) => {
    const option = event.target.closest("[data-index]");
    if (option) choose(+option.dataset.index);
  };
  grid.addEventListener("focusin", (event) => {
    const option = event.target.closest("[data-index]");
    if (!option) return;
    grid.querySelector("[tabindex='0']").tabIndex = -1;
    option.tabIndex = 0;
    showPreview(option);
  });
  grid.onpointerover = (event) => {
    const option = event.target.closest("[data-index]");
    if (option) showPreview(option);
  };
  grid.onkeydown = (event) => {
    const i = +event.target.dataset.index;
    const columns = getComputedStyle(grid).gridTemplateColumns.split(" ").length;
    const destination = { ArrowLeft: i - 1, ArrowRight: i + 1, ArrowUp: i - columns, ArrowDown: i + columns,
      Home: 0, End: visible.length - 1 }[event.key];
    if (destination === undefined) return;
    event.preventDefault();
    if (event.key === "ArrowUp" && destination < 0) search.focus();
    else grid.children[Math.max(0, Math.min(visible.length - 1, destination))]?.focus();
  };
  message.setAttribute("role", "status");
  render();
}
