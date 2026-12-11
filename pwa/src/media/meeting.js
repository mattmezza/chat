import { flushSync, mount, unmount } from "svelte";
import { get, writable } from "svelte/store";
import Meeting from "./Meeting.svelte";
import { afterExit } from "../motion.js";
import { callPreference, rememberCallPreference } from "./device-preferences.js";
import ParticipantTile from "./ParticipantTile.svelte";
import { createBackgroundProcessor, supportsBackgroundEffects } from "/assets/chat/background-effects.mjs";
import { createVideocalls, preflight, preview } from "/assets/chat/videocalls-v0.2.0.js";

export function createMeeting(ui) {
  const { api, path, upload, toast, updateMini, getState, refresh, clearOutbox,
    fragment, prepareTimeline, openThread, nonce, renderOutbox, bindReplyComposer, loadingPlaceholder, watchTyping } = ui;
  const modal = document.querySelector("#meeting");
  const root = document.querySelector("#meeting-body");
  const mini = document.querySelector("#meeting-mini");
  const $ = (name) => root.querySelector(name);
  let call = null, mountedCall, position, drag;
  const miniVideo = mini.querySelector("video");
  const viewport = window.visualViewport;

  function moveMini(left, top) {
    const bounds = mini.getBoundingClientRect();
    const x = viewport?.offsetLeft || 0, y = viewport?.offsetTop || 0;
    const minX = x + 12, minY = y + 12;
    const maxX = x + (viewport?.width || innerWidth) - bounds.width - 12;
    const maxY = y + (viewport?.height || innerHeight) - bounds.height - 12;
    position = { left: Math.max(minX, Math.min(left,maxX)), top: Math.max(minY, Math.min(top,maxY)) };
    Object.assign(mini.style, { left: position.left + "px", top: position.top + "px", right: "auto", bottom: "auto" });
  }
  function fitMini() {
    if (!mini.hidden && position) moveMini(position.left,position.top);
  }
  function syncMini(current) {
    if (!current.minimized) {
      miniVideo.srcObject = null;
      updateMini({ hasVideo: false });
      return;
    }
    const participant = [...current.links.values()].find((item) => !item.node.querySelector("video").hidden);
    const localVideo = current.self?.querySelector("video");
    const track = current.screenTrack || participant?.stream.getVideoTracks()[0] ||
      (!localVideo?.hidden && current.local?.getVideoTracks()[0]);
    if (track !== current.miniTrack || !miniVideo.srcObject) {
      current.miniTrack = track;
      if (track) playable(miniVideo,new MediaStream([track]));
      else miniVideo.srcObject = null;
    }
    updateMini({ hasVideo: !!track, screen: !!current.screenTrack });
  }
  mini.addEventListener("pointerdown", (event) => {
    const grip = event.target.closest("[data-mini-grab]");
    if (!grip || event.button !== 0 || !event.isPrimary) return;
    const bounds = mini.getBoundingClientRect();
    drag = { id: event.pointerId, x: event.clientX - bounds.left, y: event.clientY - bounds.top };
    grip.setPointerCapture(event.pointerId);
  });
  mini.addEventListener("pointermove", (event) => {
    if (drag?.id === event.pointerId) moveMini(event.clientX - drag.x,event.clientY - drag.y);
  });
  for (const event of ["pointerup","pointercancel","lostpointercapture"])
    mini.addEventListener(event, () => { drag = undefined; });
  mini.addEventListener("keydown", (event) => {
    if (!event.target.matches("button[data-mini-grab]")) return;
    const delta = { ArrowLeft: [-30,0], ArrowRight: [30,0], ArrowUp: [0,-30], ArrowDown: [0,30] }[event.key];
    if (!delta && event.key !== "Home") return;
    event.preventDefault();
    if (delta) {
      const bounds = mini.getBoundingClientRect();
      moveMini(bounds.left + delta[0],bounds.top + delta[1]);
    } else {
      position = undefined;
      mini.removeAttribute("style");
    }
  });
  window.addEventListener("resize",fitMini);
  viewport?.addEventListener("resize",fitMini);
  viewport?.addEventListener("scroll",fitMini);

  function more(open) {
    render({ more: open });
  }

  function pendingChat() {
    if (!call || call.minimized || call.sidebar !== "chat") return;
    renderOutbox($(".meeting-chat-feed"), call.ws, call.channel, call.thread);
  }
  window.addEventListener("chat-outbox",pendingChat);
  window.addEventListener("chat-outbox-delivered", ({ detail: job }) => {
    if (call && call.ws === job.workspace && call.channel === job.channel && call.thread === job.message.thread)
      loadChat(call, true);
  });

  function render(fields, current = call) {
    if (mountedCall !== current || !current) return;
    flushSync(() => current.view.update((previous) => ({ ...previous, ...fields })));
  }
  function label(name, text, icon, active, action = text) {
    if (!call || mountedCall !== call) return;
    const control = { text, icon, active, action };
    flushSync(() => call.view.update((previous) => ({
      ...previous, controls: { ...previous.controls, [name]: control },
    })));
  }
  function status(text) {
    render({ status: text });
  }
  function notice(text) {
    if (modal.open) render({ notice: text });
    else if (text) toast(text);
  }
  function recordingStatus(current) {
    const who = [...current.recorders].map((peer) => peer === current.peer
      ? "You"
      : current.people.get(peer)?.name || "A participant");
    const reserved = !current.rec && who.length && !current.recorders.has(current.peer);
    render({
      recorders: who.length ? `● Recording · ${who.join(", ")}` : "",
      recordBusy: !!reserved || current.rec?.recorder.state === "inactive",
      recordTitle: reserved ? "Another participant is recording" : undefined,
    }, current);
  }
  function disposeView(current) {
    if (!current?.component) return;
    if (mountedCall === current) clearOutbox($(".meeting-chat-feed"));
    current.selfView?.dispose();
    for (const link of current.links.values()) link.dispose();
    unmount(current.component);
    current.component = null;
    if (mountedCall === current) mountedCall = undefined;
  }
  function markup(current) {
    disposeView(mountedCall);
    current.view = writable({
      title: current.title,
      status: "Connecting…",
      waiting: true,
      controls: {},
      devices: {},
      devicesLoading: true,
      effectsAvailable: supportsBackgroundEffects(),
      background: current.background,
    });
    mountedCall = current;
    current.component = flushSync(() => mount(Meeting, { target: root, props: { view: current.view } }));
    updateMini({ title: current.title });
    restore(current);
    installDrawing(current);
    installChat(current);
    installKeys(current);
  }
  function minimize(current) {
    if (!modal.open) return;
    releaseSpace(current, true);
    current.minimized = true;
    modal.close();
    updateMini({ visible: true });
    fitMini();
    syncMini(current);
    watchTyping();
    mini.querySelector("[data-call=restore]").focus();
    reportTiles(current);
  }
  function restore(current) {
    current.minimized = false;
    updateMini({ visible: false });
    syncMini(current);
    if (!modal.open) modal.showModal();
    $("#meeting-title")?.focus();
    reportTiles(current);
    if (current.sidebar === "chat") { watchTyping($(".meeting-chat-form")); loadChat(current); }
  }
  function renderSidebar(current, panel) {
    current.sidebar = current.sidebar === panel ? "" : panel;
    render({ sidebar: current.sidebar }, current);
    if (current.sidebar === "chat") {
      watchTyping($(".meeting-chat-form"));
      pendingChat();
      loadChat(current);
    }
    if (current.sidebar !== "chat") watchTyping();
    if (current.sidebar === "devices") devices(current).catch((error) => notice(error.message));
    reportTiles(current);
  }
  async function loadChat(current, force = false) {
    if (!current.thread || current.minimized || current.sidebar !== "chat" || current.abort.signal.aborted) return;
    if (current.chatRequest) {
      current.reloadChat ||= force || current.chatRevision !== current.revision;
      return;
    }
    if (!force && current.chatRevision !== undefined && current.chatRevision === current.revision) return;
    current.chatRequest = true;
    const list = $(".meeting-chat-messages"), live = !list.querySelector("article") ||
      list.scrollHeight - list.scrollTop - list.clientHeight < 75;
    const requestedRevision = current.revision;
    const cleanup = current.chatRevision === undefined
      ? loadingPlaceholder($(".meeting-chat-feed"), "Loading call chat…", true) : undefined;
    try {
      const found = await fragment(path(current.channel, current.ws) + "/timeline?" +
        new URLSearchParams({ thread: current.thread, read: "0" }), current.abort.signal);
      if (current.abort.signal.aborted) return;
      const replies = [...found.querySelectorAll("article[data-message]")].filter(
        (message) => +message.dataset.message !== current.thread,
      );
      for (const reply of replies) reply.removeAttribute("id");
      const page = found.querySelector(".message-page");
      const locked = page?.dataset.threadLocked === "1";
      const canPost = !locked && page?.dataset.canPost === "1";
      render({ chatEmpty: !replies.length, canPost, chatNotice: locked ? "This thread is locked." :
        canPost ? "" : "Posting is unavailable in this thread." }, current);
      const feed = $(".meeting-chat-feed");
      feed.replaceChildren(...replies);
      prepareTimeline(feed);
      pendingChat();
      current.chatRevision = requestedRevision ?? -1;
      if (live || force) list.scrollTop = list.scrollHeight;
    } catch (reason) {
      if (!current.abort.signal.aborted) notice(reason.message);
    } finally {
      cleanup?.();
      current.chatRequest = false;
      if (current.reloadChat) {
        current.reloadChat = false;
        loadChat(current, true);
      }
    }
  }
  function installChat(current) {
    bindReplyComposer($(".meeting-chat-form"), () => ({
      channel: current.channel, workspace: current.ws, thread: current.thread,
    }), {
      scroll: $(".meeting-chat-messages"), author: () => current.profile, refresh: () => loadChat(current, true),
      placeholder: current.title === "Call" ? "Message the call…" : `Message the call in ${current.title}`,
    });
  }
  function tile(peer, user, self, removable = false) {
    const target = $("#video-grid");
    const view = writable({});
    const instance = flushSync(() => mount(ParticipantTile, { target, props: { peer, user, self, removable, view } }));
    return {
      node: target.lastElementChild,
      render: (value) => flushSync(() => view.set(value)),
      dispose: () => unmount(instance),
    };
  }
  function playable(element, stream) {
    if (element.srcObject !== stream) element.srcObject = stream;
    const current = call;
    if (!element.muted && current?.speaker && element.setSinkId && element.sinkId !== current.speaker) {
      const speaker = current.speaker;
      element.setSinkId(speaker).catch(() => {
        if (current.speaker === speaker) current.speaker = "";
      });
    }
    element.play().catch(error => {
      if (error.name === "NotAllowedError" && root.contains(element) && !element.muted)
        render({ playPrompt: true });
    });
  }
  async function connect(intent, mode, roomId, target) {
    if (call) {
      if (roomId === call.room || !roomId && call.channel === getState().channel && call.ws === getState().workspace)
        restore(call);
      else if (target) throw Error("You’re already in a call. Leave it before joining another.");
      else toast("You’re already in a call. Leave it before joining another.");
      return;
    }
    if (!preflight().webrtc) throw Error("This browser does not support WebRTC calls.");
    const state = getState();
    const channel = target?.channel ?? state.channel, ws = target?.workspace ?? state.workspace;
    const conversation = state.data.channels.find((entry) => entry.id === channel);
    const savedBackground = callPreference("background");
    const current = {
      background: ["portrait", "standard"].includes(savedBackground) ? savedBackground : "off",
      microphone: callPreference("audioinput"),
      camera: callPreference("videoinput"),
      speaker: callPreference("audiooutput"),
      room: roomId,
      channel,
      ws,
      profile: state.data.me,
      origin: path(channel, ws) + "/meeting/",
      mode,
      title: conversation ? (conversation.kind === "dm" ? "" : "#") + conversation.name : target?.name || "Call",
      uploadLimit: getState().data.upload_max || 32 * 1024 * 1024,
      canEnd: false,
      abort: new AbortController(),
      links: new Map(),
      people: new Map(),
      strokes: new Map(),
      recorders: new Set(),
      cursor: 0,
    };
    call = current;
    const signal = current.abort.signal;
    try {
      markup(current);
      if (intent === "start") {
        const created = await api(current.origin + "start", { mode }, { signal });
        current.room = created.room;
        refresh().catch(() => {});
      }
      async function credentials() {
        return api(current.origin + "join", { room: current.room }, { signal });
      }
      const info = await api(current.origin + "info?room=" + current.room, undefined, { signal });
      current.mode = info.mode;
      current.peer = "u" + state.data.me.id;
      current.canEnd = info.can_end;
      current.thread = info.thread;
      current.recordings = info.recordings;
      render({ waiting: false }, current);
      current.selfView = tile(current.peer, state.data.me, true);
      current.self = current.selfView.node;
      status("Connecting…");
      let mediaNotice;
      const useMic = callPreference("microphone-enabled") !== "false";
      const useCamera = current.mode === "video" && callPreference("camera-enabled") !== "false";
      const restoreBlur = current.background !== "off";
      const microphone = useMic && (current.microphone ? { deviceId: { ideal: current.microphone },
        echoCancellation: true, noiseSuppression: true, autoGainControl: true } : true);
      const camera = useCamera && !restoreBlur && (current.camera ? { deviceId: { ideal: current.camera },
        width: { ideal: 1280 }, height: { ideal: 720 } } : true);
      try {
        current.capture = await preview({ microphone, camera });
      } catch {
        if (signal.aborted) return;
        if (camera && useMic) {
          try {
            current.capture = await preview({ microphone, camera: false });
            mediaNotice = "Camera unavailable. You can still use voice.";
          } catch {}
        }
        current.capture ??= new MediaStream();
        mediaNotice ??= "Media access is off. You can listen or enable devices below.";
      }
      if (signal.aborted) {
        current.capture.getTracks().forEach(track => track.stop());
        return;
      }
      const sdk = createVideocalls({ getJoinCredentials: credentials });
      current.sdk = await sdk.join({ callId: current.room, stream: current.capture,
        cameraProcessor: backgroundProcessor(current.background) });
      if (signal.aborted) {
        current.sdk.leave();
        return;
      }
      current.local = current.sdk.localStream;
      // Apply the saved effect before publishing any camera frames. A failed
      // effect leaves audio available and the camera off.
      if (useCamera && restoreBlur) {
        try { await enableCamera(current); }
        catch { mediaNotice = "Your saved background blur is unavailable. The camera is off."; }
        if (signal.aborted) return;
      }
      render({ ready: true, thread: current.thread, canEnd: current.canEnd, canRecord: current.recordings }, current);
      const listen = { signal };
      current.sdk.addEventListener("participants", () => {
        syncMedia(current);
        fetchEvents(current);
      }, listen);
      for (const event of ["track", "tracks-cleared", "screen", "local-track"]) {
        current.sdk.addEventListener(event, () => syncMedia(current), listen);
      }
      current.sdk.addEventListener("status", () => {
        if (current.sdk.status === "left") {
          toast("The call has ended.");
          finish(current, false);
        } else syncMedia(current);
      }, listen);
      current.sdk.addEventListener("error", ({ detail }) => {
        status(detail.message);
      }, listen);
      document.addEventListener("visibilitychange", () => reportTiles(current), listen);
      window.addEventListener("resize", () => reportTiles(current), listen);
      navigator.mediaDevices?.addEventListener("devicechange", () => {
        if (current.sidebar === "devices") devices(current).catch(() => {});
      }, listen);
      syncMedia(current);
      refresh().catch(() => {});
      eventSocket(current);
      fetchEvents(current);
      if (mediaNotice) notice(mediaNotice);
    } catch (reason) {
      if (signal.aborted) return;
      await finish(current, false);
      throw reason;
    }
  }

  const sendEvent = (current, kind, payload) =>
    api(current.origin + "event", { room: current.room, kind, payload }, { signal: current.abort.signal });

  function eventSocket(current) {
    if (current.abort.signal.aborted) return;
    const url = new URL(`/w/${current.ws}/live`, location.href);
    url.protocol = location.protocol === "https:" ? "wss:" : "ws:";
    url.searchParams.set("meeting", current.room);
    const socket = new WebSocket(url);
    current.socket = socket;
    let waiting;
    const ping = setInterval(() => {
      if (socket.readyState !== WebSocket.OPEN) return;
      socket.send("ping");
      waiting = setTimeout(() => socket.close(), 8000);
    }, 20000);
    socket.addEventListener("message", ({ data }) => {
      if (current.abort.signal.aborted) return;
      current.retryDelay = 0;
      clearTimeout(waiting);
      if (data === "pong") return;
      const message = JSON.parse(data);
      if (message.ended) {
        toast("The call has ended or your access has changed.");
        finish(current, false);
      } else {
        if (message.events > current.cursor) fetchEvents(current);
        if (Number.isInteger(message.revision) && current.revision !== message.revision) {
          current.revision = message.revision;
          loadChat(current);
        }
      }
    });
    socket.addEventListener("close", () => {
      clearTimeout(waiting);
      clearInterval(ping);
      if (current.abort.signal.aborted) return;
      fetchEvents(current);
      current.retryDelay = Math.min((current.retryDelay || 500) * 2, 15000);
      current.retry = setTimeout(() => eventSocket(current), current.retryDelay);
    });
  }

  async function fetchEvents(current) {
    if (current.abort.signal.aborted) return;
    if (current.fetching) {
      current.fetchAgain = true;
      return;
    }
    current.fetching = true;
    try {
      do {
        current.fetchAgain = false;
        const result = await api(current.origin + `events?room=${current.room}&after=${current.cursor}`, undefined,
          { signal: current.abort.signal });
        if (current.abort.signal.aborted) return;
        current.people = new Map(result.people.map(person => [person.peer, person]));
        current.recorders = new Set(result.people.filter(person => person.recording).map(person => person.peer));
        for (const event of result.events) {
          current.cursor = event.id;
          if (event.sender === current.peer || event.kind === "recording") continue;
          const payload = JSON.parse(event.payload);
          if (event.kind === "stroke") retainStroke(current, payload.screen, payload.points);
          else if (event.kind === "declined") notice(`${payload.name} declined your call.`);
          else if (event.kind === "clear") {
            current.strokes.set(payload.screen, []);
            redraw(current);
          }
        }
        syncMedia(current);
        current.fetchAgain ||= result.events.length === 200;
      } while (current.fetchAgain);
    } catch (reason) {
      if (!current.abort.signal.aborted && [401, 403, 404, 409].includes(reason.status)) {
        toast("The call has ended or your access has changed.");
        finish(current, false);
      }
    } finally {
      current.fetching = false;
    }
  }

  function reportTiles(current) {
    const links = [...current.links];
    const visible = current.minimized && !current.rec ? links.slice(0,1) : links;
    current.sdk?.setVisibleTiles(visible.map(([participantId, link]) =>
      ({ participantId, height: current.minimized ? 144 : link.node.clientHeight || 200 })),
      { hidden: !current.rec && document.hidden });
  }

  function syncMedia(current) {
    if (current.abort.signal.aborted) return;
    const room = current.sdk;
    const connected = room.status === "connected";
    status(connected ? current.mode === "voice" ? "Voice meeting" : "Video meeting" :
      room.status === "failed" ? "Connection lost. Leave and rejoin to retry." : "Reconnecting…");
    const mic = current.local.getAudioTracks().some(track => track.enabled && track.readyState === "live");
    const camera = current.local.getVideoTracks().some(track => track.enabled && track.readyState === "live");
    label("mic", mic ? "Mute" : "Unmute", mic ? "mic" : "mic-off", mic);
    label("camera", "Camera", camera ? "video" : "video-off", camera, camera ? "Camera off" : "Camera on");
    updateMini({ mic });
    const self = current.self.querySelector("video");
    current.selfView.render({ camera });
    if (camera) playable(self, current.local);
    addRecordingAudio(current, current.peer, current.local);
    let screen = room.screenStream?.getVideoTracks().length ? { id: current.peer, track: room.screenStream.getVideoTracks()[0] } : null;
    const tracks = new Map();
    for (const [mid, mapping] of room.subscriptions) {
      const track = room.remoteTracks.get(mid);
      if (!track || track.readyState !== "live") continue;
      if (mapping.kind === "screen") screen ??= { id: mapping.participantId, track };
      else {
        if (!tracks.has(mapping.participantId)) tracks.set(mapping.participantId, []);
        tracks.get(mapping.participantId).push(track);
      }
    }
    let tilesChanged = false;
    for (const [id, member] of room.participants) {
      if (id === current.peer) continue;
      const user = current.people.get(id);
      const name = user?.name || "Participant";
      let link = current.links.get(id);
      if (!link || link.name !== name) {
        link?.dispose();
        const participant = tile(id, user || { name, initials: "?", color: "lavender" }, false, !!(current.canEnd && user));
        link = { ...participant, name, stream: new MediaStream() };
        current.links.set(id, link);
        tilesChanged = true;
      }
      const media = tracks.get(id) || [];
      for (const track of link.stream.getTracks()) if (!media.includes(track)) link.stream.removeTrack(track);
      for (const track of media) if (!link.stream.getTracks().includes(track)) link.stream.addTrack(track);
      link.render({
        connection: connected && member.connected ? "connected" : room.status,
        camera: !!(member.camera && link.stream.getVideoTracks().length),
      });
      const video = link.node.querySelector("video");
      if (link.stream.getTracks().length) playable(video, link.stream);
      addRecordingAudio(current, id, link.stream);
    }
    for (const [id, link] of current.links) {
      if (room.participants.has(id)) continue;
      link.dispose();
      current.links.delete(id);
      current.strokes.delete(id);
      current.recorders.delete(id);
      current.audio?.sources.get(id)?.disconnect();
      current.audio?.sources.delete(id);
      tilesChanged = true;
    }
    if (tilesChanged) reportTiles(current);
    render({ tiles: current.links.size + 1 }, current);
    const video = $("#screen-video");
    if (screen?.track !== current.screenTrack) {
      current.screenTrack = screen?.track;
      if (screen) playable(video, new MediaStream([screen.track]));
      else video.srcObject = null;
    }
    current.activeScreen = screen?.id;
    render({ sharing: !!screen }, current);
    label("screen", room.screenStream ? "Stop sharing" : "Share screen",
      room.screenStream ? "monitor" : "monitor-up", !!room.screenStream);
    redraw(current);
    syncMini(current);
    recordingStatus(current);
  }
  function redraw(current) {
    if (current !== call || !current.activeScreen) return;
    const canvas = $("#screen-canvas"),
      video = $("#screen-video");
    if (!canvas || !video) return;
    const width = video.videoWidth || 1280,
      height = video.videoHeight || 720;
    if (canvas.width !== width || canvas.height !== height) {
      canvas.width = width;
      canvas.height = height;
    }
    const ctx = canvas.getContext("2d");
    ctx.clearRect(0, 0, width, height);
    ctx.strokeStyle = "#e7468e";
    ctx.lineWidth = Math.max(3, width / 210);
    ctx.lineCap = "round";
    ctx.lineJoin = "round";
    for (const [x, y, xx, yy] of current.strokes.get(current.activeScreen) ||
      []) {
      ctx.beginPath();
      ctx.moveTo(x * width, y * height);
      ctx.lineTo(xx * width, yy * height);
      ctx.stroke();
    }
  }
  function retainStroke(current, screen, points) {
    const list = current.strokes.get(screen) || [];
    if (list.length >= 1800) list.shift();
    list.push(points);
    current.strokes.set(screen, list);
    redraw(current);
  }
  const micEnabled = (current) => current.local?.getAudioTracks().some((track) => track.enabled && track.readyState === "live");
  async function availableInput(kind, id) {
    if (!id) return undefined;
    const devices = await navigator.mediaDevices?.enumerateDevices();
    return devices?.some(device => device.kind === kind && device.deviceId === id) ? id : undefined;
  }
  function enableCamera(current) {
    return availableInput("videoinput", current.camera).then(id => current.sdk.setCamera(true, id));
  }
  function backgroundProcessor(value) {
    return value === "off" ? null : createBackgroundProcessor({ mode: "blur", strength: value, assetsUrl: "./" });
  }
  function setMicrophone(current, enabled, remember = false) {
    const change = (current.micQueue || Promise.resolve()).then(async () => {
      if (current.abort.signal.aborted) return;
      const device = enabled && (current.micSwitch || !current.local.getAudioTracks().length)
        ? await availableInput("audioinput", current.micSwitch || current.microphone) : undefined;
      await current.sdk?.setMicrophone(enabled, device);
      if (enabled) current.micSwitch = false;
      if (remember && !current.abort.signal.aborted) rememberCallPreference("microphone-enabled", String(enabled));
    });
    current.micQueue = change.catch((error) => notice(error.message));
    return current.micQueue;
  }
  function releaseSpace(current, interrupted = false) {
    const press = current.space;
    if (!press) return;
    clearTimeout(press.timer);
    current.space = null;
    if (press.held || !interrupted) setMicrophone(current, press.held ? press.before : !press.before, !press.held);
  }
  function installKeys(current) {
    const listen = { signal: current.abort.signal };
    window.addEventListener("keydown", (event) => {
      if (event.code !== "Space" || !modal.open || !current.local || event.altKey || event.ctrlKey ||
          event.metaKey || event.shiftKey || event.defaultPrevented ||
          event.target.closest?.("input,textarea,select,button,a,[contenteditable=true],[role=button]")) return;
      event.preventDefault();
      if (event.repeat || current.space) return;
      const press = { before: !!micEnabled(current), held: false };
      current.space = press;
      press.timer = setTimeout(() => {
        press.held = true;
        setMicrophone(current, !press.before);
      }, 240);
    }, listen);
    window.addEventListener("keyup", (event) => {
      if (event.code !== "Space" || !current.space) return;
      event.preventDefault();
      releaseSpace(current);
    }, listen);
    window.addEventListener("blur", () => releaseSpace(current, true), listen);
    document.addEventListener("visibilitychange", () => {
      if (document.hidden) releaseSpace(current, true);
    }, listen);
  }
  async function devices(current) {
    const request = current.deviceListRequest = Symbol();
    const active = () => !current.abort.signal.aborted && current.deviceListRequest === request;
    render({ devicesLoading: true }, current);
    let found;
    try {
      found = await navigator.mediaDevices?.enumerateDevices() || [];
    } catch (error) {
      if (!active()) return;
      render({ devicesLoading: false }, current);
      throw error;
    }
    if (!active()) return;
    const choices = [
      ["audioinput", "Microphone", current.microphone ?? current.local.getAudioTracks()[0]?.getSettings().deviceId],
      ["videoinput", "Camera", current.camera ?? current.local.getVideoTracks()[0]?.getSettings().deviceId],
      ["audiooutput", "Speaker", current.speaker],
    ];
    const devices = Object.fromEntries(choices.map(([kind, label, selection]) => {
      const options = found.filter((device) => device.kind === kind && device.deviceId && device.deviceId !== "default")
        .map((device, index) => ({ label: device.label || label + " " + (index + 1), value: device.deviceId }));
      return [kind, { options, value: options.some((option) => option.value === selection) ? selection : "" }];
    }));
    const supportsOutput = typeof HTMLMediaElement.prototype.setSinkId === "function";
    render({
      devices,
      devicesLoading: false,
      speakerUnsupported: !supportsOutput,
      pickOutput: supportsOutput && !!navigator.mediaDevices?.selectAudioOutput,
    }, current);
  }
  async function chooseSpeaker(current, value) {
    const outputs = [...root.querySelectorAll(".meeting-tile video")].filter(video => !video.muted);
    await Promise.all(outputs.map((element) => element.setSinkId(value)));
    current.speaker = value;
    rememberCallPreference("audiooutput", value);
  }
  root.addEventListener("change", async (event) => {
    const current = call;
    if (!event.target.matches("[data-camera-background]") || !current?.sdk) return;
    const value = event.target.value;
    render({ backgroundBusy: true }, current);
    try {
      await current.sdk.setCameraProcessor(backgroundProcessor(value));
      if (current.abort.signal.aborted) return;
      current.background = value;
      rememberCallPreference("background", value);
      render({ background: value }, current);
    } catch (reason) {
      event.target.value = get(current.view).background;
      notice(reason.message || "Camera background could not be applied.");
    } finally {
      render({ backgroundBusy: false }, current);
    }
  });
  root.addEventListener("change", async (event) => {
    const { device } = event.target.dataset;
    const current = call;
    if (!device || !current?.sdk) return;
    const value = event.target.value;
    flushSync(() => current.view.update((previous) => ({
      ...previous, deviceBusy: device,
      devices: { ...previous.devices, [device]: { ...previous.devices[device], value } },
    })));
    try {
      const selection = value || (device === "audiooutput" ? "" : (await navigator.mediaDevices.enumerateDevices()).find(
        (item) => item.kind === device && item.deviceId && item.deviceId !== "default",
      )?.deviceId);
      if (device === "audioinput") {
        if (micEnabled(current)) await current.sdk.setMicrophone(true, selection);
        else current.micSwitch = selection || false;
        current.microphone = value;
        rememberCallPreference(device, value);
      } else if (device === "videoinput") {
        if (current.local.getVideoTracks().length) await current.sdk.setCamera(true, selection);
        current.camera = value;
        rememberCallPreference(device, value);
      } else await chooseSpeaker(current, value);
    } catch (reason) {
      notice(reason.message);
      devices(current).catch(() => {});
    } finally {
      render({ deviceBusy: "" }, current);
    }
  });
  function installDrawing(current) {
    const canvas = $("#screen-canvas"),
      video = $("#screen-video");
    video.addEventListener("loadedmetadata", () => redraw(current));
    let previous,
      last = 0;
    function point(event) {
      const rect = canvas.getBoundingClientRect(),
        ratio = Math.min(
          rect.width / canvas.width,
          rect.height / canvas.height,
        );
      const visibleWidth = canvas.width * ratio,
        visibleHeight = canvas.height * ratio;
      return [
        (event.clientX - rect.left - (rect.width - visibleWidth) / 2) /
          visibleWidth,
        (event.clientY - rect.top - (rect.height - visibleHeight) / 2) /
          visibleHeight,
      ].map((num) => Math.min(1, Math.max(0, num)));
    }
    canvas.onpointerdown = (event) => {
      if (!current.drawing || !current.activeScreen) return;
      canvas.setPointerCapture(event.pointerId);
      previous = point(event);
    };
    canvas.onpointermove = (event) => {
      if (!previous || !current.activeScreen || event.timeStamp - last < 36)
        return;
      last = event.timeStamp;
      const next = point(event),
        points = [...previous, ...next],
        screen = current.activeScreen;
      previous = next;
      retainStroke(current, screen, points);
      sendEvent(current, "stroke", { screen, points }).catch(() => {});
    };
    canvas.onpointerup = canvas.onpointercancel = () => {
      previous = null;
    };
  }
  function addRecordingAudio(current, peer, stream) {
    if (!current.audio) return;
    const rec = current.audio;
    const track = stream.getAudioTracks()[0];
    if (rec.sources.get(peer)?.mediaStream.getAudioTracks()[0] === track)
      return;
    rec.sources.get(peer)?.disconnect();
    rec.sources.delete(peer);
    if (!track) return;
    const source = rec.context.createMediaStreamSource(
      new MediaStream([track]),
    );
    source.connect(rec.destination);
    rec.sources.set(peer, source);
  }
  function drawRecording(current, ctx) {
    if (current !== call) return;
    const { width, height } = ctx.canvas;
    ctx.fillStyle = "#111b22";
    ctx.fillRect(0, 0, width, height);
    const screen = $("#screen-video"), canvas = $("#screen-canvas");
    const fit = (video, x, y, w, h) => {
      const ratio = Math.min(w / video.videoWidth, h / video.videoHeight);
      const vw = video.videoWidth * ratio, vh = video.videoHeight * ratio;
      const region = [x + (w - vw) / 2, y + (h - vh) / 2, vw, vh];
      ctx.drawImage(video, ...region);
      return region;
    };
    const sharing = current.activeScreen && screen.readyState >= 2 && screen.videoWidth;
    const split = sharing ? Math.round(width * 0.73) : 0;
    if (sharing) ctx.drawImage(canvas, ...fit(screen, 0, 0, split, height));
    const tiles = [...root.querySelectorAll(".meeting-tile")];
    const columns = sharing ? Math.max(1, Math.ceil(tiles.length / 6)) : Math.ceil(Math.sqrt(tiles.length));
    const rows = Math.ceil(tiles.length / columns);
    const w = (width - split) / columns, h = height / rows;
    for (const [index, tile] of tiles.entries()) {
      const video = tile.querySelector("video"), x = split + (index % columns) * w, y = Math.floor(index / columns) * h;
      if (!video.hidden && video.readyState >= 2 && video.videoWidth) fit(video, x, y, w, h);
      else {
        ctx.fillStyle = "#2c444d";
        ctx.fillRect(x + 4, y + 4, w - 8, h - 8);
        ctx.fillStyle = "#e2f5f2";
        ctx.font = "bold 18px sans-serif";
        ctx.textAlign = "center";
        ctx.fillText(tile.querySelector(".label").textContent, x + w / 2, y + h / 2, w - 16);
      }
    }
  }
  async function releaseRecording(current, ticket) {
    await api(current.origin + "record-release", { room: current.room, ticket }).catch(() => {});
  }
  async function record(current) {
    if (current.rec) {
      if (current.rec.recorder.state === "recording") current.rec.recorder.stop();
      return current.rec.finished;
    }
    if (!current.recordings || current.claiming) return;
    const canvas = document.createElement("canvas");
    if (!window.MediaRecorder || !window.AudioContext || !canvas.captureStream)
      throw Error("Recording is unavailable in this browser.");
    if (!window.confirm("Start recording? Everyone in the call will see an indicator. The recording will be posted to the call thread.")) return;
    current.claiming = true;
    let ticket, capture, mix, frame, limit;
    try {
      ({ ticket } = await api(current.origin + "record", { room: current.room }));
      if (current.abort.signal.aborted) {
        await releaseRecording(current, ticket);
        return;
      }
      canvas.width = 960;
      canvas.height = 540;
      const ctx = canvas.getContext("2d");
      mix = new AudioContext();
      const destination = mix.createMediaStreamDestination();
      mix.resume().catch(() => {});
      current.audio = { context: mix, destination, sources: new Map() };
      addRecordingAudio(current, current.peer, current.local);
      for (const [id, link] of current.links) addRecordingAudio(current, id, link.stream);
      capture = canvas.captureStream(12);
      capture.addTrack(destination.stream.getAudioTracks()[0]);
      const mime = ["video/webm;codecs=vp8,opus", "video/mp4"].find((kind) => MediaRecorder.isTypeSupported(kind));
      const recorder = new MediaRecorder(capture, {
        ...(mime ? { mimeType: mime } : {}), videoBitsPerSecond: 650000, audioBitsPerSecond: 48000,
      });
      const buffers = [], uploadNonce = nonce();
      let bytes = 0;
      drawRecording(current, ctx);
      function cleanUp() {
        clearInterval(frame);
        clearTimeout(limit);
        capture.getTracks().forEach((track) => track.stop());
        mix.close().catch(() => {});
        current.audio = null;
      }
      const finished = new Promise((resolve) => {
        recorder.ondataavailable = ({ data }) => {
          if (data.size) {
            buffers.push(data);
            bytes += data.size;
          }
          if (bytes >= Math.max(1, current.uploadLimit - 512 * 1024) && recorder.state === "recording") recorder.stop();
        };
        recorder.onstop = async () => {
          cleanUp();
          if (current === call) {
            label("record", "Saving recording…", "circle-dot", true);
            render({ recordBusy: true }, current);
          }
          const recording = new Blob(buffers, { type: recorder.mimeType || "video/webm" });
          const name = `Meeting recording ${new Date().toISOString().slice(0, 19).replaceAll(":", "-")}.${recording.type.includes("mp4") ? "mp4" : "webm"}`;
          try {
            if (!recording.size) throw Error("The browser produced an empty recording.");
            await upload(recording, {
              channel: current.channel, workspace: current.ws, name, caption: "Meeting recording", nonce: uploadNonce,
              recording: { room: current.room, ticket, thread: current.thread },
            });
            if (call === current) notice("Meeting recording saved.");
            else toast("Meeting recording saved.");
            loadChat(current, true);
          } catch (reason) {
            if (recording.size) {
              const url = URL.createObjectURL(recording), anchor = document.createElement("a");
              anchor.href = url;
              anchor.download = name;
              anchor.click();
              setTimeout(() => URL.revokeObjectURL(url), 60_000);
            }
            const message = recording.size ? `Recording downloaded to your device. ${reason.message}` : reason.message;
            if (call === current) notice(message);
            else toast(message);
          } finally {
            await releaseRecording(current, ticket);
            current.rec = null;
            current.recorders.delete(current.peer);
            if (current === call) {
              label("record", "Record", "circle-dot", false);
              render({ recordBusy: false }, current);
              recordingStatus(current);
              reportTiles(current);
            }
            resolve();
          }
        };
        recorder.onerror = (event) => {
          notice(event.error?.message || "Recording failed.");
          if (recorder.state === "recording") recorder.stop();
        };
      });
      recorder.start(1000);
      frame = setInterval(() => drawRecording(current, ctx), 85);
      limit = setTimeout(() => { if (recorder.state === "recording") recorder.stop(); }, 600_000);
      current.rec = { recorder, finished };
      current.recorders.add(current.peer);
      recordingStatus(current);
      label("record", "Stop recording", "circle-dot", true);
      reportTiles(current);
    } catch (reason) {
      capture?.getTracks().forEach((track) => track.stop());
      mix?.close().catch(() => {});
      current.audio = null;
      if (ticket) await releaseRecording(current, ticket);
      throw reason;
    } finally {
      current.claiming = false;
    }
  }
  async function finish(current, notify = true, end = false) {
    if (!current || current.abort.signal.aborted || current.finishing) return;
    current.finishing = true;
    if (notify && end) {
      try {
        await api(current.origin + "end", { room: current.room });
      } catch (reason) {
        current.finishing = false;
        throw reason;
      }
    }
    const departure = notify && !end && current.room
      ? api(current.origin + "leave", { room: current.room }, { keepalive: true }).catch(() => {})
      : null;
    current.space && clearTimeout(current.space.timer);
    current.space = null;
    current.abort.abort();
    clearTimeout(current.retry);
    current.socket?.close();
    const recording = current.rec;
    if (recording?.recorder.state === "recording") recording.recorder.stop();
    current.sdk?.leave();
    current.capture?.getTracks().forEach(track => track.stop());
    if (call === current) {
      call = null;
      miniVideo.srcObject = null;
      if (modal.open) modal.close();
      watchTyping();
      updateMini({ visible: false });
    }
    if (recording) await recording.finished;
    afterExit(modal, () => disposeView(current));
    if (departure) await departure;
    refresh().catch(() => {});
  }
  const control = async (event) => {
    const button = event.target.closest("[data-call]");
    const current = call;
    if (!button || !current) return;
    const command = button.dataset.call;
    try {
      if (command === "more") return more(button.getAttribute("aria-expanded") !== "true");
      if (button.closest("#meeting-more")) more(false);
      if (command === "minimize") return minimize(current);
      if (command === "restore") return restore(current);
      if (command === "leave" || command === "end") {
        await finish(current, true, command === "end");
        return;
      }
      const room = current.sdk;
      if (!room || current.finishing) return;
      if (command === "mic")
        await setMicrophone(current, !micEnabled(current), true);
      else if (command === "camera") {
        const enabled = !room.localStream.getVideoTracks().length;
        if (enabled) await enableCamera(current);
        else await room.setCamera(false);
        if (!current.abort.signal.aborted) rememberCallPreference("camera-enabled", String(enabled));
      }
      else if (command === "chat" || command === "devices") renderSidebar(current, command);
      else if (command === "thread") {
        minimize(current);
        await openThread(current.ws, current.channel, current.thread);
      } else if (command === "pick-output") {
        const device = await navigator.mediaDevices.selectAudioOutput();
        await chooseSpeaker(current, device.deviceId);
        await devices(current);
      }
      else if (command === "play") {
        render({ playPrompt: false }, current);
        for (const video of root.querySelectorAll(".meeting-tile video")) {
          if (!video.muted && video.srcObject) playable(video, video.srcObject);
        }
      } else if (command === "screen") {
        if (room.screenStream) await room.stopScreenShare();
        else {
          current.strokes.delete(current.peer);
          await room.startScreenShare({ mode: "detail" });
          await sendEvent(current, "clear", { screen: current.peer });
        }
      } else if (command === "remove") {
        if (confirm("Remove this participant from the call?"))
          await api(current.origin + "remove", { room: current.room, user: Number(button.dataset.user) });
      }
      else if (command === "draw") {
        current.drawing = !current.drawing;
        render({ drawing: current.drawing }, current);
        label(
          "draw",
          current.drawing ? "Stop annotating" : "Annotate",
          "pen-line",
          current.drawing,
        );
      } else if (command === "clear" && current.activeScreen) {
        const screen = current.activeScreen;
        current.strokes.set(screen, []);
        redraw(current);
        await sendEvent(current, "clear", { screen });
      } else if (command === "record") await record(current);

    } catch (reason) {
      notice(reason.message);
    }
  };
  modal.addEventListener("click", control);
  let backdropPointer;
  modal.addEventListener("pointerdown", (event) => {
    backdropPointer = event.target === modal;
    if (call && !event.target.closest("[data-call=more],#meeting-more")) more(false);
  });
  modal.addEventListener("click", (event) => {
    if (backdropPointer && event.target === modal && call) minimize(call);
    backdropPointer = false;
  });
  mini.addEventListener("click", control);
  modal.addEventListener("cancel", (event) => {
    event.preventDefault();
    if (call) minimize(call);
  });
  window.addEventListener("pagehide", () => {
    if (!call) return;
    if (call.room && call.sdk) api(call.origin + "leave", { room: call.room }, { keepalive: true }).catch(() => {});
    call.abort.abort();
    call.sdk?.leave();
    call.capture?.getTracks().forEach(track => track.stop());
  });
  return {
    start: (mode) => connect("start", mode, ""),
    join: (room, target) => connect("join", "", room, target),
  };
}
