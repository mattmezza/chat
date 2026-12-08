export function liveUpdates(apply, catchUp, typing) {
  let workspace = 0, channel = 0, socket, retry, fallback, deadline;
  let delay = 1000, connected = false, thread = 0;

  function expectFrame(connection, milliseconds) {
    clearTimeout(deadline);
    deadline = setTimeout(() => connection.close(), milliseconds);
  }

  function stop() {
    clearTimeout(retry);
    clearInterval(fallback);
    retry = fallback = undefined;
    clearTimeout(deadline);
    const previous = socket;
    socket = undefined;
    connected = false;
    previous?.close();
  }

  function polling() {
    const ws = workspace, chat = channel;
    const current = () => !connected && !!ws && ws === workspace && chat === channel && navigator.onLine;
    if (current()) catchUp(ws, chat, current).catch(() => {});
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
    if (!workspace || socket || retry || !navigator.onLine) return;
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
    expectFrame(next, 10000);
    next.addEventListener("open", () => {
      if (socket !== next) return;
      next.send(String(channel));
      if (thread) next.send("v" + thread);
    });
    next.addEventListener("message", ({ data }) => {
      if (socket !== next) return;
      if (data === "pong") {
        if (connected) expectFrame(next, 75000);
        return;
      }
      const update = JSON.parse(data);
      if (update.heartbeat) {
        next.send("ping");
        if (connected) expectFrame(next, 75000);
        return;
      }
      if (update.typing) {
        if (update.channel === channel && update.thread === thread) typing(update);
        return;
      }
      if (!update.access && update.channel !== channel) return;
      connected = true;
      delay = 1000;
      expectFrame(next, 75000);
      clearInterval(fallback);
      fallback = undefined;
      apply(ws, channel, update);
    });
    next.addEventListener("close", () => {
      if (socket !== next) return;
      socket = undefined;
      connected = false;
      typing();
      clearTimeout(deadline);
      if (navigator.onLine) reconnect();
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
      if (!workspace || !navigator.onLine) stop();
      else if (changed && socket?.readyState === WebSocket.OPEN) {
        typing();
        socket.send(String(channel));
        if (thread) socket.send("v" + thread);
      } else connect();
    },
    wake() {
      if (socket?.readyState === WebSocket.OPEN) {
        socket.send("ping");
        expectFrame(socket, 10000);
      } else if (workspace && !socket && navigator.onLine) {
        clearTimeout(retry);
        retry = undefined;
        connect();
        if (fallback) polling();
      }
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
