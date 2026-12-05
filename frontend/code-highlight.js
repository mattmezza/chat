import { common, createLowlight } from "lowlight";

const lowlight = createLowlight(common);

export function codeTokens(language, source, emit) {
  const name = language.toLowerCase();
  if (!lowlight.registered(name) || !source || source.length > 32000) return;
  let position = 0;
  function visit(node, classes) {
    if (node.type === "text") {
      if (classes) emit(position, node.value, classes);
      position += node.value.length;
      return;
    }
    const next = [classes, ...(node.properties?.className || [])].filter(Boolean).join(" ");
    for (const child of node.children) visit(child, next);
  }
  for (const node of lowlight.highlight(name, source).children) visit(node, "");
}

export function highlightBlock(code) {
  const source = code.textContent, result = document.createDocumentFragment();
  let end = 0;
  codeTokens(code.dataset.language, source, (from, text, classes) => {
    const span = document.createElement("span");
    span.className = classes;
    span.textContent = text;
    result.append(source.slice(end, from), span);
    end = from + text.length;
  });
  if (end) {
    result.append(source.slice(end));
    code.replaceChildren(result);
  }
}
