// Timeline pages are inserted, moved and discarded by the scrolling window.
// A channel visit alone does not imply that every reply or older message was seen.
export function observeActivity(root, markRead) {
  const selector = '[data-unread-activity]';
  const visible = new Set();
  let pending = false;
  let timer;
  function schedule(delay = 250) {
    if (!pending && !document.hidden && visible.size && !timer)
      timer = setTimeout(flush, delay);
  }
  async function flush() {
    timer = undefined;
    if (document.hidden || !navigator.onLine) return;
    const rows = [...visible].filter(row => row.isConnected && row.matches(selector)).slice(0, 80);
    if (!rows.length) return;
    pending = true;
    let delay = 250;
    try {
      await markRead([...new Set(rows.map(row => Number(row.dataset.unreadActivity)))]);
      for (const row of rows) {
        visible.delete(row);
        observer.unobserve(row);
        delete row.dataset.unreadActivity;
      }
    } catch {
      delay = 5000;
    } finally {
      pending = false;
      schedule(delay);
    }
  }
  const observer = new IntersectionObserver(entries => {
    for (const entry of entries) {
      if (entry.isIntersecting && entry.intersectionRect.height > 0) visible.add(entry.target);
      else visible.delete(entry.target);
    }
    schedule();
  });
  function visit(node, observe) {
    if (node.nodeType !== Node.ELEMENT_NODE) return;
    for (const row of [...(node.matches(selector) ? [node] : []), ...node.querySelectorAll(selector)]) {
      if (observe) observer.observe(row);
      else {
        observer.unobserve(row);
        visible.delete(row);
      }
    }
  }
  new MutationObserver(records => {
    for (const record of records) {
      record.removedNodes.forEach(node => visit(node, false));
      record.addedNodes.forEach(node => visit(node, true));
    }
  }).observe(root, { childList: true, subtree: true });
  visit(root, true);
  document.addEventListener('visibilitychange', () => schedule());
  window.addEventListener('online', () => schedule());
}
