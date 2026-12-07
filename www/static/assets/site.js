const status = document.createElement("span");
status.className = "sr-only";
status.setAttribute("role", "status");
document.body.append(status);

for (const button of document.querySelectorAll("[data-copy]")) {
  if (!navigator.clipboard?.writeText) continue;
  button.hidden = false;
  let reset;
  const label = button.querySelector("span");
  button.addEventListener("click", async () => {
    const code = button.parentElement.querySelector("code");
    try {
      await navigator.clipboard.writeText(code.textContent.trimEnd());
      label.textContent = "Copied";
      status.textContent = "Command copied to the clipboard.";
    } catch {
      const selection = window.getSelection();
      selection.selectAllChildren(code);
      label.textContent = "Selected";
      status.textContent = "Command selected. Copy it using your keyboard.";
    }
    clearTimeout(reset);
    reset = setTimeout(() => {
      label.textContent = "Copy";
      status.textContent = "";
    }, 2500);
  });
}
