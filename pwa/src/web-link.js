// Database-backed link cards and bookmarks may come from older imports.
export function webLink(value) {
  try {
    const { protocol, href } = new URL(value);
    if (protocol === 'https:' || protocol === 'http:') return href;
  } catch {}
  return 'about:invalid';
}
