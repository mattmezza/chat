export function previewSize(width, height) {
  if (!Number.isInteger(width) || !Number.isInteger(height) || width <= 0 || height <= 0) return "";
  const displayWidth = Math.min(width, 420, 340 * width / height);
  return `--image-width:${displayWidth}px;--image-ratio:${width}/${height}`;
}

export function previewColor(color) {
  return Number.isInteger(color) && color >= 0 && color <= 0xffffff
    ? `--image-color:#${color.toString(16).padStart(6, "0")}` : "";
}

export function loadPreview(image, source, ready, failed) {
  let finished = false;
  let decoding = false;
  function finish(callback) {
    if (!finished) {
      finished = true;
      callback();
    }
  }
  const error = () => finish(failed);
  async function load() {
    if (decoding || finished) return;
    decoding = true;
    try { await image.decode?.(); } catch { /* Some formats can be displayed without decode(). */ }
    finish(image.naturalWidth ? ready : failed);
  }
  image.addEventListener("load", load, { once: true });
  image.addEventListener("error", error, { once: true });
  image.src = source;
  if (image.complete) void (image.naturalWidth ? load() : error());
  return () => {
    finished = true;
    image.removeEventListener("load", load);
    image.removeEventListener("error", error);
  };
}

export function loadAttachmentImages(content) {
  if (document.documentElement.dataset.previews === "false") return;
  for (const image of content.querySelectorAll("img[data-image-src]:not([src])")) {
    const frame = image.parentElement;
    loadPreview(image, image.dataset.imageSrc, () => {
      const width = image.naturalWidth, height = image.naturalHeight;
      if (width !== +image.getAttribute("width") || height !== +image.getAttribute("height")) {
        const layout = previewSize(width, height);
        if (layout) frame.style.cssText += ";" + layout;
      }
      frame.dataset.imageState = "ready";
    }, () => {
      frame.dataset.imageState = "failed";
    });
  }
}
