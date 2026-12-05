const editors = new WeakMap();
const formats = /(`([^`\n]+)`|\*\*([^*\n]+)\*\*|~~([^~\n]+)~~|_([^_\n]+)_|\[([^\]\n]+)\]\((https?:\/\/[^)\s<>"]+)\)|https?:\/\/[^\s<>"]+)/g;

function highlight(target, source) {
  const output = document.createDocumentFragment();
  const span = (text, kind) => {
    const part = document.createElement("span");
    if (kind) part.className = kind;
    part.textContent = text;
    output.append(part);
  };
  let fence = false;
  for (const line of source.split(/(?<=\n)/)) {
    if (/^```[\w+#-]*\s*$/.test(line) && (!fence || /^```\s*$/.test(line))) {
      fence = !fence;
      span(line, "markup-delimiter");
      continue;
    }
    if (fence) {
      span(line, "markup-code");
      continue;
    }
    let offset = 0;
    for (const match of line.matchAll(formats)) {
      const [whole, , code, bold, strike, italic, label, href] = match;
      output.append(line.slice(offset, match.index));
      if (label) {
        span("[", "markup-delimiter");
        span(label, "markup-link");
        span("](" + href + ")", "markup-delimiter");
      } else if (whole.startsWith("http")) {
        span(whole, "markup-link");
      } else {
        const value = code || bold || strike || italic;
        const delimiter = whole.slice(0, (whole.length - value.length) / 2);
        span(delimiter, "markup-delimiter");
        span(value, code ? "markup-code" : bold ? "markup-bold" : strike ? "markup-strike" : "markup-italic");
        span(delimiter, "markup-delimiter");
      }
      offset = match.index + whole.length;
    }
    output.append(line.slice(offset));
  }
  output.append("\u200b");
  target.replaceChildren(output);
}

export function syncMarkup(field) {
  const editor = editors.get(field);
  if (!editor) return;
  if (field.value !== editor.value) {
    editor.value = field.value;
    highlight(editor.preview, field.value);
  }
  editor.preview.scrollTop = field.scrollTop;
}

export function bindMarkup(field) {
  const preview = field.parentElement.querySelector(".live-markup");
  if (!preview || editors.has(field)) return;
  editors.set(field, { preview });
  field.parentElement.classList.add("has-live-markup");
  field.addEventListener("input", () => syncMarkup(field));
  field.addEventListener("scroll", () => { preview.scrollTop = field.scrollTop; }, { passive: true });
  syncMarkup(field);
}
