export function liveUpdates(apply, catchUp, typing) {
  let workspace = 0, channel = 0, socket, retry, fallback, heartbeat, deadline;
  let delay = 1000, connected = false, thread = 0;

  function stopHeartbeat() {
    clearInterval(heartbeat);
    clearTimeout(deadline);
  }

  function stop() {
    clearTimeout(retry);
    clearInterval(fallback);
    retry = fallback = undefined;
    stopHeartbeat();
    const previous = socket;
    socket = undefined;
    connected = false;
    previous?.close();
  }

  function polling() {
    const current = () => !connected && !!workspace && !document.hidden && navigator.onLine;
    if (current()) catchUp(workspace, channel, current).catch(() => {});
  }

  function reconnect() {
    if (!fallback) {
      polling();
      fallback = setInterval(polling, 10000);
    }
    retry = setTimeout(() => {
      retry = undefined;
      connect();
    }, delay);
    delay = Math.min(delay * 2, 30000);
  }

  function connect() {
    if (!workspace || socket || retry || document.hidden || !navigator.onLine) return;
    const ws = workspace;
    const url = new URL(`/w/${ws}/live`, location.href);
    url.protocol = location.protocol === "https:" ? "wss:" : "ws:";
    let next;
    try {
      next = new WebSocket(url);
    } catch {
      reconnect();
      return;
    }
    socket = next;
    deadline = setTimeout(() => next.close(), 10000);
    next.addEventListener("open", () => {
      if (socket !== next) return;
      next.send(String(channel));
      if (thread) next.send("v" + thread);
      heartbeat = setInterval(() => {
        next.send("ping");
        clearTimeout(deadline);
        deadline = setTimeout(() => next.close(), 10000);
      }, 25000);
    });
    next.addEventListener("message", ({ data }) => {
      if (socket !== next) return;
      if (data === "pong") {
        if (connected) clearTimeout(deadline);
        return;
      }
      const update = JSON.parse(data);
      if (update.typing) {
        if (update.channel === channel && update.thread === thread) typing(update);
        return;
      }
      if (!update.access && update.channel !== channel) return;
      connected = true;
      delay = 1000;
      clearTimeout(deadline);
      clearInterval(fallback);
      fallback = undefined;
      apply(ws, channel, update);
    });
    next.addEventListener("close", () => {
      if (socket !== next) return;
      socket = undefined;
      connected = false;
      typing();
      stopHeartbeat();
      reconnect();
    });
  }

  return {
    watch(ws, activeChannel) {
      if (ws !== workspace) {
        stop();
        delay = 1000;
        workspace = ws;
      }
      const changed = channel !== activeChannel;
      channel = activeChannel;
      if (!workspace || document.hidden || !navigator.onLine) stop();
      else if (changed && socket?.readyState === WebSocket.OPEN) {
        typing();
        socket.send(String(channel));
        if (thread) socket.send("v" + thread);
      } else connect();
    },
    thread(id) {
      if (thread === id) return;
      thread = id;
      if (socket?.readyState === WebSocket.OPEN) socket.send("v" + id);
    },
    typing(ws, chat, reply) {
      if (ws !== workspace || chat !== channel || !connected || socket?.readyState !== WebSocket.OPEN) return false;
      socket.send("t" + (reply === null ? 0 : reply + 1));
      return true;
    },
    stop,
  };
}
