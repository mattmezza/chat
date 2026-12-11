try {
    const key = location.pathname.match(/^\/app\/([a-f0-9]{10})(?:\/|$)/)?.[1] ||
        localStorage.getItem("chat-active-workspace");
    const prefs = JSON.parse(localStorage.getItem("chat-workspace-preferences:" + key) || "{}");
    const data = document.documentElement.dataset;
    data.font = prefs.font || "default";
    data.radius = prefs.radius || "medium";
    data.accent = prefs.accent || "harbor";
    data.gradient = prefs.gradient || "false";
    data.motion = prefs.motion || "false";
    data.themeChoice = prefs.themeChoice || "light";
    data.theme = data.themeChoice === "system"
        ? (matchMedia("(prefers-color-scheme: dark)").matches ? "dark" : "light")
        : data.themeChoice;
} catch {}
