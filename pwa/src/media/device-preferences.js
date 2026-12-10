const prefix = "ssc.call.";

// Device IDs are scoped to this browser origin. Read individual keys so a
// change to one setting doesn't overwrite choices made in another tab.
export function callPreference(name, fallback = "") {
  try { return localStorage.getItem(prefix + name) ?? fallback; }
  catch { return fallback; }
}

export function rememberCallPreference(name, value) {
  try { localStorage.setItem(prefix + name, value); }
  catch { /* Calling still works when browser storage is unavailable. */ }
}
