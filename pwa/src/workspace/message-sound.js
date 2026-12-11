import { playSound } from "../media/notification-sounds.js";

export function messageSoundsInBackground(local) {
  const foregroundKey = "chat-focused-tab";
  const focused = () => !document.hidden && document.hasFocus();
  let latest, releaseFocus, lastSound = -Infinity;
  function syncFocus() {
    if (!focused()) return clearFocus();
    if (!navigator.locks || releaseFocus) return;
    const hold = new Promise(resolve => { releaseFocus = resolve; });
    void navigator.locks.request(foregroundKey, { mode: "shared" }, () => hold).catch(() => {});
  }
  function clearFocus() {
    releaseFocus?.();
    releaseFocus = undefined;
  }
  window.addEventListener("focus", syncFocus);
  window.addEventListener("blur", clearFocus);
  window.addEventListener("pagehide", clearFocus);
  window.addEventListener("pageshow", syncFocus);
  document.addEventListener("visibilitychange", syncFocus);
  syncFocus();

  return (user, id, sound) => {
    if (id == null || id <= latest) return;
    const baseline = latest === undefined;
    latest = id;
    if (baseline || !sound) return;
    const key = `chat-message-sound-${user}`;
    const play = () => {
      if (focused() || id <= Number(local.get(key)) || performance.now() - lastSound < 300) return;
      if (playSound(sound)) {
        lastSound = performance.now();
        local.set(key, String(id));
      }
    };
    if (navigator.locks)
      void navigator.locks.request(foregroundKey, { ifAvailable: true }, lock => { if (lock) play(); }).catch(() => {});
    else play();
  };
}
