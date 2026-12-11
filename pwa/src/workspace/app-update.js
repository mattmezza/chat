export async function watchAppUpdate(scriptPath, showUpdate) {
  const workers = navigator.serviceWorker;
  const pageBuild = /^\/assets\/pwa\/([a-f0-9]{24})\//.exec(scriptPath)?.[1];
  if (!workers || !pageBuild) return;
  try {
    const registration = await workers.register("/sw.js", { updateViaCache: "none" });
    let activating;
    let controllerChanged = false;

    const updateWorker = () => registration.waiting || (controllerChanged ? workers.controller : null);
    const checkWorker = () => updateWorker()?.postMessage({ type: "chat-check-build" });
    const watchInstall = () => registration.installing?.addEventListener("statechange", checkWorker);
    registration.addEventListener("updatefound", watchInstall);
    watchInstall();

    workers.addEventListener("message", ({ data, source }) => {
      if (data?.type !== "chat-worker-build" || source !== updateWorker()) return;
      showUpdate(data.build === pageBuild ? null : {
        build: data.build,
        release: data.release,
        apply() {
          if (source === workers.controller) {
            location.reload();
          } else if (source === registration.waiting) {
            activating = source;
            source.postMessage({ type: "chat-activate-update" });
          } else checkWorker();
        },
      });
    });
    workers.addEventListener("controllerchange", () => {
      controllerChanged = true;
      if (activating && workers.controller === activating) location.reload();
      else checkWorker();
    });
    checkWorker();

    const checkForUpdate = () => {
      if (!document.hidden && navigator.onLine) registration.update().catch(() => {});
    };
    document.addEventListener("visibilitychange", checkForUpdate);
    window.addEventListener("online", checkForUpdate);
    setInterval(checkForUpdate, 15 * 60 * 1000);
  } catch (error) {
    console.warn("Super Simple Chat service worker:", error);
  }
}
