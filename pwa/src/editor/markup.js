import { history, historyKeymap, defaultKeymap } from "@codemirror/commands";
import { Compartment, EditorState, StateEffect, StateField } from "@codemirror/state";
import { Decoration, EditorView, WidgetType, keymap, placeholder } from "@codemirror/view";
import { parser, Strikethrough } from "@lezer/markdown";

const editors = new WeakMap();
const markdown = parser.configure(Strikethrough);
const inline = {
  StrongEmphasis: "markup-bold",
  Emphasis: "markup-italic",
  Strikethrough: "markup-strike",
  InlineCode: "markup-code",
};
const fence = /^`{3}[\w+#-]{0,24}[ \t]*$/;
const listPrefix = /^([ \t]*)([-+*]|\d{1,9}[.)])([ \t]+|$)/;
const quotePrefix = /^( {0,3})>[ \t]?/;

const syntaxReady = StateEffect.define();
let syntax, loadingSyntax;
function loadSyntax() {
  return loadingSyntax ||= import("/assets/chat/code-highlight.js").then(module => syntax = module);
}

export function highlightBlocks(root) {
  const blocks = root.querySelectorAll("pre code[data-language]");
  if (blocks.length) loadSyntax().then(module => blocks.forEach(module.highlightBlock)).catch(() => {});
}

function indentWidth(spaces, column = 0) {
  for (const space of spaces) column += space === "\t" ? 4 - column % 4 : 1;
  return column;
}

function listRow(line) {
  const marker = listPrefix.exec(line);
  if (!marker || line.length === marker[0].length) return null;
  const indent = indentWidth(marker[1]), markerEnd = indent + marker[2].length;
  const gap = indentWidth(marker[3], markerEnd) - markerEnd;
  return {
    indent, content: markerEnd + (gap > 4 ? 1 : gap), text: line.slice(marker[0].length),
    markerFrom: marker[1].length, markerTo: marker[1].length + marker[2].length,
    number: /^\d/.test(marker[2]) ? parseInt(marker[2], 10) : null,
  };
}

// Keep list boundaries in sync with list_markup in backend/chat.c.
function readList(lines, first, min = 0, max = 3, depth = 1) {
  const items = [];
  let index = first, item = listRow(lines[first]);
  const number = item.number;
  const within = (candidate, low, high) => candidate && candidate.indent >= low && candidate.indent <= high;
  for (;;) {
    const children = [];
    items.push({ index, item, children });
    const childMin = item.indent + 2, childMax = item.content + 3;
    let next = ++index;
    for (;;) {
      while (next < lines.length && /^[ \t\r]*$/.test(lines[next])) next++;
      item = next < lines.length ? listRow(lines[next]) : null;
      if (depth >= 32 || !within(item, childMin, childMax)) break;
      const child = readList(lines, next, childMin, childMax, depth + 1);
      children.push(child);
      next = index = child.end;
    }
    if (!within(item, min, max) || (item.number === null) !== (number === null)) break;
    index = next;
  }
  return { number, items, end: index };
}

// The server renders the delivered message. This keeps a queued draft readable
// during offline delivery without running link previews or accepting HTML.
export function previewMessageMarkup(target, text) {
  const fragment = document.createDocumentFragment();
  const lines = text.split("\n");
  function node(tag, parent, value) {
    const el = document.createElement(tag);
    if (value !== undefined) el.textContent = value;
    parent.append(el);
    return el;
  }
  function link(parent, url, label) {
    const anchor = node("a", parent, label);
    anchor.href = url;
    anchor.target = "_blank";
    anchor.rel = "noopener noreferrer";
  }
  function plain(parent, value) {
    const token = /https?:\/\/[^\s<>"\]]+|@(?:all|here)(?=$|[\s,.!?;:)\]}])/gi;
    let offset = 0;
    for (const match of value.matchAll(token)) {
      parent.append(value.slice(offset, match.index));
      const content = match[0];
      if (content[0] === "@") node("span", parent, content).className = "mention";
      else {
        const url = content.replace(/[.,;!?)\}]+$/, "");
        if (/^https?:\/\/.+/i.test(url)) {
          link(parent, url, url);
          parent.append(content.slice(url.length));
        } else parent.append(content);
      }
      offset = match.index + content.length;
    }
    parent.append(value.slice(offset));
  }
  function phrasing(parent, value) {
    // The prefix lets the already-bundled Markdown parser treat headings,
    // horizontal rules and similar unsupported block syntax as chat text.
    const line = "x " + value;
    const paragraph = markdown.parse(line).topNode.firstChild;
    function render(container, current, from, to) {
      for (let child = current.firstChild; child; child = child.nextSibling) {
        if (child.from < from || child.to > to) continue;
        const tag = { StrongEmphasis: "strong", Emphasis: "em", Strikethrough: "s", InlineCode: "code" }[child.name];
        const marks = child.name === "Link" ? child.getChildren("LinkMark") : [];
        const urlNode = marks.length >= 4 && child.getChild("URL");
        const url = urlNode ? line.slice(urlNode.from, urlNode.to) : "";
        const mention = child.from > from && line[child.from - 1] === "@" && /^(?:user|group):\d+$/.test(url);
        if (tag && child.firstChild?.to <= child.lastChild?.from &&
            (tag !== "s" || child.firstChild.to - child.firstChild.from === 2)) {
          plain(container, line.slice(from, child.from));
          const inline = node(tag, container);
          const start = child.firstChild.to, end = child.lastChild.from;
          if (tag === "code") inline.textContent = line.slice(start, end);
          else render(inline, child, start, end);
        } else if (mention || /^https?:\/\/.+/.test(url)) {
          plain(container, line.slice(from, child.from - Number(mention)));
          const label = line.slice(marks[0].to, marks[1].from);
          if (mention) node("span", container, "@" + label).className = "mention";
          else link(container, url, label);
        } else continue;
        from = child.to;
      }
      plain(container, line.slice(from, to));
    }
    if (paragraph) render(parent, paragraph, 2, line.length);
  }
  function renderList(parent, list) {
    const block = node(list.number === null ? "ul" : "ol", parent);
    if (list.number !== null) block.start = list.number;
    for (const { item, children } of list.items) {
      const entry = node("li", block);
      phrasing(entry, item.text);
      for (const child of children) renderList(entry, child);
    }
  }
  for (let i = 0; i < lines.length;) {
    const line = lines[i], quote = quotePrefix.exec(line);
    const language = /^```([\w+#-]{0,24})[ \t\r]*$/.exec(line)?.[1];
    let end = i + 1;
    if (language !== undefined)
      while (end < lines.length && !/^```[ \t\r]*$/.test(lines[end])) end++;
    if (language !== undefined && end < lines.length) {
      const block = node("div", fragment);
      block.className = "message-code";
      if (language) node("small", block, language);
      const code = node("code", node("pre", block), lines.slice(i + 1, end).join("\n"));
      if (language) code.dataset.language = language;
      i = end + 1;
    } else if (quote) {
      const block = node("blockquote", fragment);
      block.className = "manual-quote";
      const first = i;
      do {
        if (i > first) block.append("\n");
        phrasing(block, lines[i].replace(quotePrefix, ""));
        i++;
      } while (i < lines.length && quotePrefix.test(lines[i]));
    } else if (listRow(line)?.indent <= 3) {
      const list = readList(lines, i);
      renderList(fragment, list);
      i = list.end;
    } else {
      phrasing(fragment, line);
      if (++i < lines.length) fragment.append("\n");
    }
  }
  target.replaceChildren(fragment);
}

class Bullet extends WidgetType {
  toDOM() {
    const bullet = document.createElement("span");
    bullet.className = "markup-list-marker";
    bullet.textContent = "•";
    bullet.setAttribute("aria-hidden", "true");
    return bullet;
  }
}

function presentation(doc) {
  const source = doc.toString(), tree = markdown.parse(source);
  const styles = [], markers = [];
  const quotedLines = new Set(), codeLines = new Set();
  let hasCode = false;
  function mark(from, to, className) {
    if (from < to) styles.push(Decoration.mark({ class: className }).range(from, to));
  }
  function hide(from, to, widget) {
    if (from < to) markers.push(Decoration.replace({ widget }).range(from, to));
  }
  function listMarker(from, to, ordered) {
    if (ordered) mark(from, to, "markup-list-marker");
    else hide(from, to, new Bullet());
  }
  tree.iterate({ enter(ref) {
    const node = ref.node, style = inline[node.name];
    if (style) {
      const open = node.firstChild, close = node.lastChild;
      if (node.name === "Strikethrough" && open.to - open.from !== 2) return;
      if (open.to >= close.from) return;
      hide(open.from, open.to);
      mark(open.to, close.from, style);
      hide(close.from, close.to);
      if (node.name === "InlineCode") {
        const last = doc.lineAt(close.from).number;
        for (let i = doc.lineAt(open.to).number + 1; i <= last; i++) codeLines.add(i);
      }
    } else if (node.name === "Link" && node.firstChild?.name === "LinkMark") {
      const url = node.getChild("URL"), bracket = node.getChildren("LinkMark")[1];
      if (url && bracket && /^https?:\/\//.test(source.slice(url.from, url.to))) {
        hide(node.from, node.from + 1);
        mark(node.from + 1, bracket.from, "markup-link");
        hide(bracket.from, node.to);
      }
    } else if (node.name === "ListMark" && quotePrefix.test(doc.lineAt(node.from).text)) {
      listMarker(node.from, node.to, node.to - node.from > 1);
    } else if (node.name === "QuoteMark") {
      const line = doc.lineAt(node.from);
      if (quotedLines.has(line.from) || line.text.slice(0, node.from - line.from).trim()) return;
      quotedLines.add(line.from);
      styles.push(Decoration.line({ class: "markup-quote" }).range(line.from));
      const after = node.to + (/[ \t]/.test(source[node.to] || "") ? 1 : 0);
      if (line.text.slice(after - line.from).trim()) hide(node.from, after);
    } else if (node.name === "FencedCode") {
      const [open, close] = node.getChildren("CodeMark");
      const line = doc.lineAt(open.from);
      const last = doc.lineAt(node.to).number;
      for (let i = line.number; i <= last; i++) codeLines.add(i);
      if (!fence.test(line.text)) return false;
      const start = Math.min(line.to + 1, node.to);
      const end = close && doc.lineAt(close.from).from > start ? doc.lineAt(close.from).from - 1 : node.to;
      const body = close && doc.lineAt(close.from).from <= start ? "" : source.slice(start, end);
      const info = node.getChild("CodeInfo");
      if (body.trim()) {
        hide(open.from, line.to);
        if (close) hide(close.from, close.to);
      }
      for (let number = line.number + 1; number <= doc.lineAt(end).number; number++) {
        const row = doc.line(number);
        if (row.from < end || body) styles.push(Decoration.line({ class: "markup-code" }).range(row.from));
      }
      if (info && body) {
        hasCode = true;
        syntax?.codeTokens(source.slice(info.from, info.to), body, (offset, text, classes) =>
          mark(start + offset, start + offset + text.length, classes));
      }
      return false;
    }
  } });
  function decorateList(list) {
    for (const { index, item, children } of list.items) {
      const start = doc.line(index + 1).from;
      if (!codeLines.has(index + 1)) listMarker(start + item.markerFrom, start + item.markerTo, item.number !== null);
      children.forEach(decorateList);
    }
  }
  const lines = source.split("\n");
  for (let i = 0; i < lines.length; i++) {
    if (codeLines.has(i + 1) || !(listRow(lines[i])?.indent <= 3)) continue;
    const list = readList(lines, i);
    decorateList(list);
    i = list.end - 1;
  }
  return { tree, hasCode, decorations: Decoration.set([...styles, ...markers], true), markers: Decoration.set(markers, true) };
}

const formatting = StateField.define({
  create: state => presentation(state.doc),
  update: (value, transaction) => transaction.docChanged || transaction.effects.some(effect => effect.is(syntaxReady))
    ? presentation(transaction.newDoc) : value,
  provide: field => [
    EditorView.decorations.from(field, value => value.decorations),
    EditorView.atomicRanges.of(view => view.state.field(field).markers),
  ],
});

export function markupInput(field) {
  return editors.get(field)?.view.contentDOM || field;
}

export function markupSelection(field) {
  const range = editors.get(field)?.view.state.selection.main;
  return range ? [range.from, range.to] : [field.selectionStart, field.selectionEnd];
}

export function markupInCode(field, position) {
  const tree = editors.get(field)?.view.state.field(formatting).tree;
  for (let node = tree?.resolveInner(position, -1); node; node = node.parent)
    if (node.name === "FencedCode" || node.name === "InlineCode") return true;
  return false;
}

export function mapOutsideCode(source, change) {
  if (!source.includes("`")) return change(source);
  const segments = [];
  let start = 0;
  markdown.parse(source).iterate({ enter(node) {
    if (node.name !== "FencedCode" && node.name !== "InlineCode") return;
    segments.push(change(source.slice(start, node.from)), source.slice(node.from, node.to));
    start = node.to;
    return false;
  } });
  segments.push(change(source.slice(start)));
  return segments.join("");
}

export function replaceMarkup(field, insert, from, to, start = insert.length, end = start) {
  const view = editors.get(field)?.view;
  if (view) {
    if (view.state.doc.length - (to - from) + insert.length > field.maxLength) return;
    view.dispatch({ changes: { from, to, insert }, selection: { anchor: from + start, head: from + end },
      scrollIntoView: true, userEvent: "input" });
  } else {
    field.setRangeText(insert, from, to, "end");
    field.setSelectionRange(from + start, from + end);
    field.dispatchEvent(new Event("input"));
  }
  markupInput(field).focus();
}

const inlineWrap = {
  bold: ["**", "StrongEmphasis"],
  italic: ["_", "Emphasis"],
  strike: ["~~", "Strikethrough"],
  code: ["`", "InlineCode"],
};

function wrappedSelection(field, name, from, to) {
  if (from === to) return;
  const tree = editors.get(field)?.view.state.field(formatting).tree;
  for (let node = tree?.resolveInner(from, 1); node; node = node.parent) {
    if (node.name !== name) continue;
    const open = node.firstChild, close = node.lastChild;
    if (from < close.from && to > open.to && to <= close.to) return { open, close };
  }
}

function wrapLine(text, open, close = open) {
  const value = text.trim();
  return value ? text.replace(value, () => open + value + close) : text;
}

export function formatMarkup(field, type) {
  const [from, to] = markupSelection(field), source = field.value, text = source.slice(from, to);
  const wrap = inlineWrap[type];
  if (wrap) {
    const [marker, name] = wrap;
    const before = from - marker.length, after = to + marker.length;
    const wrapped = wrappedSelection(field, name, from, to);
    if (wrapped) {
      const { open, close } = wrapped;
      const start = Math.max(from, open.to), end = Math.min(to, close.from);
      const opening = source.slice(open.from, open.to), closing = source.slice(close.from, close.to);
      const prefix = wrapLine(source.slice(open.to, start), opening, closing);
      const suffix = wrapLine(source.slice(end, close.from), opening, closing);
      replaceMarkup(field, prefix + source.slice(start, end) + suffix, open.from, close.to,
        prefix.length, prefix.length + end - start);
    } else if (!text && before >= 0 && source.slice(before, from) === marker && source.slice(to, after) === marker) {
      replaceMarkup(field, "", before, after);
    } else if (!text.trim()) {
      replaceMarkup(field, marker + text + marker, from, to, marker.length, marker.length + text.length);
    } else {
      const formatted = text.split("\n").map(line => wrapLine(line, marker)).join("\n");
      replaceMarkup(field, formatted, from, to, formatted.indexOf(marker) + marker.length, formatted.lastIndexOf(marker));
    }
  } else if (type === "link") {
    replaceMarkup(field, "[]()", from, to, 1);
  } else if (type === "block") {
    const prefix = from && source[from - 1] !== "\n" ? "\n" : "";
    const suffix = to < source.length && source[to] !== "\n" ? "\n" : "";
    const open = prefix + "```\n";
    replaceMarkup(field, open + text + "\n```" + suffix, from, to, open.length, open.length + text.length);
  } else {
    const start = from ? source.lastIndexOf("\n", from - 1) + 1 : 0;
    const finish = source.indexOf("\n", to > from && source[to - 1] === "\n" ? to - 1 : to);
    const stop = finish < 0 ? source.length : finish;
    const lines = source.slice(start, stop).split("\n");
    if (type === "quote") {
      const remove = lines.every(line => quotePrefix.test(line));
      const replacement = lines.map(line => remove ? line.replace(quotePrefix, "$1") : "> " + line).join("\n");
      const offset = Math.max(0, Math.min(replacement.length, from - start + replacement.length - (stop - start)));
      replaceMarkup(field, replacement, start, stop, from === to ? offset : 0, from === to ? offset : replacement.length);
      return;
    }
    const ordered = type === "ordered";
    const remove = lines.every(line => {
      const match = listPrefix.exec(line);
      return match && /^\d/.test(match[2]) === ordered;
    });
    const levels = [];
    const bullet = line => {
      const match = listPrefix.exec(line);
      const indent = match?.[1] || line.match(/^[ \t]*/)[0];
      const body = line.slice(match ? match[0].length : indent.length);
      if (remove) return indent + body;
      if (!ordered) return indent + "- " + body;
      const width = indentWidth(indent);
      while (levels.length && width < levels.at(-1).indent) levels.pop();
      if (!levels.length || width >= levels.at(-1).indent + 2) levels.push({ indent: width, next: 1 });
      return indent + levels.at(-1).next++ + ". " + body;
    };
    const replacement = lines.map(bullet).join("\n");
    const offset = Math.max(0, Math.min(replacement.length, from - start + replacement.length - (stop - start)));
    replaceMarkup(field, replacement, start, stop, from === to ? offset : 0, from === to ? offset : replacement.length);
  }
}

function nextListMarker(prefix) {
  return /^\d/.test(prefix[2]) ? (parseInt(prefix[2], 10) + 1) + prefix[2].slice(-1) : prefix[2];
}

export function markupLineBreak(field, continueList) {
  const view = editors.get(field)?.view;
  if (!view) return false;
  const { from, to } = view.state.selection.main, line = view.state.doc.lineAt(from);
  for (let node = view.state.field(formatting).tree.resolveInner(from, -1); node; node = node.parent) {
    if (node.name !== "FencedCode") continue;
    const [open, close] = node.getChildren("CodeMark");
    const opening = view.state.doc.lineAt(open.from);
    if (!fence.test(opening.text) || (line.number === opening.number && from < line.to) ||
        (close && line.number >= view.state.doc.lineAt(close.from).number)) return false;
    replaceMarkup(field, "\n" + line.text.match(/^[ \t]*/)[0], from, to);
    return true;
  }
  const quote = continueList && quotePrefix.exec(line.text);
  if (quote && from >= line.from + quote[0].length && to <= line.to) {
    if (line.text.slice(quote[0].length).trim()) replaceMarkup(field, "\n" + quote[1] + "> ", from, to);
    else replaceMarkup(field, "", line.from, line.to);
    return true;
  }
  const prefix = continueList && listPrefix.exec(line.text);
  if (!prefix || from < line.from + prefix[0].length || to > line.to) return false;
  if (!line.text.slice(prefix[0].length).trim()) {
    const indent = indentWidth(prefix[1]);
    for (let i = line.number - 1; indent >= 2 && i > 0; i--) {
      const previous = view.state.doc.line(i).text;
      if (!previous.trim()) continue;
      const parent = listPrefix.exec(previous);
      if (!parent) break;
      if (indentWidth(parent[1]) + 2 <= indent) {
        replaceMarkup(field, parent[1] + nextListMarker(parent) + " ", line.from, line.to);
        return true;
      }
    }
    replaceMarkup(field, "", line.from, line.to);
  } else {
    replaceMarkup(field, "\n" + prefix[1] + nextListMarker(prefix) + " ", from, to);
  }
  return true;
}

export function syncMarkup(field) {
  const editor = editors.get(field);
  if (editor && field.value !== editor.view.state.doc.toString()) {
    editor.view.setState(editor.state());
    editor.checkSyntax(editor.view);
  }
}

export function setMarkupPlaceholder(field, label) {
  if (field.placeholder === label) return;
  field.placeholder = label;
  field.setAttribute("aria-label", label);
  const editor = editors.get(field);
  if (editor) editor.view.dispatch({ effects: editor.hint.reconfigure(placeholder(label)) });
}

export function destroyMarkup(root) {
  for (const field of root.querySelectorAll(".composer-input textarea")) {
    editors.get(field)?.view.destroy();
    editors.delete(field);
  }
}

export function bindMarkup(field) {
  if (editors.has(field)) return;
  let waiting = false;
  function checkSyntax(view) {
    if (syntax || waiting || !view.state.field(formatting).hasCode) return;
    waiting = true;
    loadSyntax().then(() => {
      if (editors.get(field)?.view === view) view.dispatch({ effects: syntaxReady.of(null) });
    }).catch(() => {});
  }
  const contentAttrs = {
    role: "textbox", "aria-multiline": "true", spellcheck: "true",
    autocorrect: "on", autocapitalize: "sentences", autocomplete: "on", writingsuggestions: "true",
    inputmode: "text", enterkeyhint: "enter",
  };
  if (field.hasAttribute("data-focus")) contentAttrs["data-focus"] = "";
  const hint = new Compartment();
  const state = () => EditorState.create({
    doc: field.value,
    extensions: [
      formatting, history(), EditorView.lineWrapping, EditorView.contentAttributes.of(() => ({
        ...contentAttrs, "aria-label": field.labels?.[0]?.textContent || field.getAttribute("aria-label") || "Message",
      })),
      hint.of(placeholder(field.placeholder)), keymap.of([
        { key: "Ctrl-b", mac: "Cmd-b", run: () => { formatMarkup(field, "bold"); return true; } },
        { key: "Mod-i", run: () => { formatMarkup(field, "italic"); return true; } },
        ...historyKeymap, ...defaultKeymap,
      ]),
      EditorState.changeFilter.of(transaction => !field.disabled && transaction.newDoc.length <= field.maxLength),
      EditorView.updateListener.of(update => {
        if (!update.docChanged) return;
        field.value = update.state.doc.toString();
        field.dispatchEvent(new Event("input"));
        checkSyntax(update.view);
      }),
    ],
  });
  const view = new EditorView({ state: state(), parent: field.parentElement });
  editors.set(field, { view, state, checkSyntax, hint });
  checkSyntax(view);
  field.hidden = true;
  field.required = false;
  field.removeAttribute("data-focus");
}
