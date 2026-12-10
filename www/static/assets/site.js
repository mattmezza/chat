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

const motion = matchMedia("(prefers-reduced-motion: no-preference)");
if ("IntersectionObserver" in window && motion.matches) {
  const observer = new IntersectionObserver((entries) => {
    if (!motion.matches) {
      observer.disconnect();
      return;
    }
    for (const entry of entries) {
      if (!entry.isIntersecting) continue;
      entry.target.classList.add("is-revealed");
      observer.unobserve(entry.target);
    }
  }, { threshold: 0.12 });
  for (const section of document.querySelectorAll("[data-reveal]")) observer.observe(section);
}
