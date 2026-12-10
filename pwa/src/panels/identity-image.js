// Animated images keep their original frames. In a PNG, acTL must precede the first IDAT.
function stillImage(header) {
  const view = new DataView(header);
  const tag = at => String.fromCharCode(...new Uint8Array(header, at, 4));
  if (view.byteLength < 24) return false;
  if (view.getUint16(0) === 0xffd8 && view.getUint8(2) === 0xff) return true;
  if (tag(0) === "RIFF" && tag(8) === "WEBP")
    return ["VP8 ", "VP8L"].includes(tag(12)) || (tag(12) === "VP8X" && !(view.getUint8(20) & 2));
  if (view.getUint32(0) !== 0x89504e47 || view.getUint32(4) !== 0x0d0a1a0a) return false;
  for (let at = 8; at + 8 <= view.byteLength; at += 12 + view.getUint32(at)) {
    if (tag(at + 4) === "acTL") return false;
    if (tag(at + 4) === "IDAT") return true;
  }
  return false;
}

export async function identityImage(file, maxBytes) {
  let result = file;
  let bitmap;
  try {
    if (file.size <= 16 * 1024 * 1024 && globalThis.createImageBitmap &&
        stillImage(await file.slice(0, 65536).arrayBuffer())) {
      bitmap = await createImageBitmap(file);
      const scale = 320 / Math.max(bitmap.width, bitmap.height);
      if (scale < 1) {
        const canvas = document.createElement("canvas");
        canvas.width = Math.max(1, Math.round(bitmap.width * scale));
        canvas.height = Math.max(1, Math.round(bitmap.height * scale));
        const context = canvas.getContext("2d");
        context.imageSmoothingQuality = "high";
        context.drawImage(bitmap, 0, 0, canvas.width, canvas.height);
        const encoded = await new Promise(resolve => canvas.toBlob(resolve, "image/webp", 0.86));
        if (encoded && encoded.size < file.size) result = encoded;
      }
    }
  } catch {
    // The upload endpoint accepts the original when the browser cannot decode or resize it.
  } finally {
    bitmap?.close();
  }
  if (result.size > maxBytes) throw Error(`Choose a smaller image. The upload limit is ${maxBytes / (1024 * 1024)} MiB.`);
  return result;
}
