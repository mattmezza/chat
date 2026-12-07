import { createVideocalls, preflight, preview } from "/assets/chat/videocalls-v0.1.0.js";

export function createMeeting(ui) {
  const { api, path, upload, toast, icon, esc, avatar, getState, refresh } = ui;
  const modal = document.querySelector("#meeting");
  const root = document.querySelector("#meeting-body");
  const $ = (name) => root.querySelector(name);
  let call = null;

  const action = (name, label, i, kind = "secondary") =>
    `<button class="${kind}" type="button" data-call="${name}">${icon(i)} <span>${label}</span></button>`;
  function label(name, text, i, active) {
    const element = $(`[data-call="${name}"]`);
    if (!element) return;
    element.querySelector(".icon").className = `icon i-${i}`;
    element.querySelector("span").textContent = text;
    element.classList.toggle("active", !!active);
    element.setAttribute("aria-pressed", String(!!active));
  }
  function status(text) {
    const element = $("#meeting-status");
    if (element) element.textContent = text;
  }
  function recordingStatus(call) {
    const who = [...call.recorders].map((peer) =>
      peer === call.peer
        ? "You"
        : call.people.get(peer)?.name || "A participant",
    );
    const output = $("#recording-status");
    if (output) {
      output.hidden = !who.length;
      output.textContent = who.length ? `● Recording · ${who.join(", ")}` : "";
    }
  }
  function markup(current) {
    const state = getState();
    const channel = state.data.channels.find((c) => c.id === current.channel);
    root.innerHTML = `<header class="dialog-head"><div><h2>${esc(channel?.name || "Super Simple Chat call")}</h2>
            <span class="meeting-status" id="meeting-status">${current.mode === "voice" ? "Voice meeting" : "Video meeting"}</span>
            <span class="meeting-status recording" id="recording-status" role="status" hidden></span></div></header>
            <div class="meeting-stage"><div class="screen-stage"><video id="screen-video" autoplay playsinline muted></video><canvas id="screen-canvas"></canvas></div>
            <div class="video-grid" id="video-grid"></div></div><footer class="meeting-actions">
            ${action("mic", "Mute", "mic")}${action("camera", "Camera", "video")}${action("screen", "Share screen", "monitor-up")}
            ${action("play", "Enable call audio", "mic")}
            ${action("draw", "Annotate", "pen-line")}${action("clear", "Clear marks", "eraser")}${action("record", "Record", "circle-dot")}
            ${action("leave", "Leave", "phone-off", "danger-button")}
            ${current.canEnd ? action("end", "End for everyone", "phone-off", "danger-button") : ""}</footer>`;
    $("[data-call=play]").hidden = true;
    $("[data-call=draw]").hidden = true;
    $("[data-call=clear]").hidden = true;
    modal.showModal();
    installDrawing(current);
  }
  function tile(peer, user, isMe) {
    const node = document.createElement("div");
    node.className = "meeting-tile";
    node.dataset.peer = peer;
    node.innerHTML = `${avatar(user)}<video autoplay playsinline ${isMe ? "muted" : ""} hidden></video><span class="label">${esc(user.name)}${isMe ? " (you)" : ""}</span>`;
    $("#video-grid").append(node);
    return node;
  }
  function playable(element, stream) {
    if (element.srcObject !== stream) element.srcObject = stream;
    element.play().catch(error => {
      const prompt = $("[data-call=play]");
      if (prompt && error.name === "NotAllowedError" && element.isConnected && !element.muted)
        prompt.hidden = false;
    });
  }
  async function connect(intent, mode, roomId) {
    if (call) {
      toast("Leave the current meeting first.");
      return;
    }
    if (!preflight().webrtc) throw Error("This browser does not support WebRTC calls.");
    const state = getState();
    const channel = state.channel, ws = state.workspace;
    const current = {
      room: roomId,
      channel,
      ws,
      origin: path(channel, ws) + "/meeting/",
      mode,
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
      markup(current);
      current.self = tile(current.peer, state.data.me, true);
      status("Connecting…");
      let notice;
      try {
        current.capture = await preview({ microphone: true, camera: current.mode === "video" });
      } catch {
        if (signal.aborted) return;
        if (current.mode === "video") {
          try {
            current.capture = await preview({ microphone: true, camera: false });
            notice = "Camera unavailable. You can still use voice.";
          } catch {}
        }
        current.capture ??= new MediaStream();
        notice ??= "Media access is off. You can listen or enable devices below.";
      }
      if (signal.aborted) {
        current.capture.getTracks().forEach(track => track.stop());
        return;
      }
      const sdk = createVideocalls({ getJoinCredentials: credentials });
      current.sdk = await sdk.join({ callId: current.room, stream: current.capture });
      if (signal.aborted) {
        current.sdk.leave();
        return;
      }
      current.local = current.sdk.localStream;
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
      syncMedia(current);
      eventSocket(current);
      fetchEvents(current);
      if (notice) status(notice);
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
      } else if (message.events > current.cursor) fetchEvents(current);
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
    current.sdk.setVisibleTiles([...current.links].map(([participantId, link]) =>
      ({ participantId, height: link.node.clientHeight || 200 })), { hidden: document.hidden });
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
    label("camera", camera ? "Camera off" : "Camera on", camera ? "video" : "video-off", camera);
    const self = current.self.querySelector("video");
    self.hidden = !camera;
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
        link?.node.remove();
        link = { node: tile(id, user || { name, initials: "?", color: "lavender" }, false), name, stream: new MediaStream() };
        current.links.set(id, link);
        tilesChanged = true;
        if (current.canEnd && user) {
          const remove = document.createElement("button");
          remove.className = "icon-button meeting-remove";
          remove.type = "button";
          remove.dataset.call = "remove";
          remove.dataset.user = user.id;
          remove.textContent = "Remove";
          remove.setAttribute("aria-label", `Remove ${name} from call`);
          link.node.append(remove);
        }
      }
      const media = tracks.get(id) || [];
      for (const track of link.stream.getTracks()) if (!media.includes(track)) link.stream.removeTrack(track);
      for (const track of media) if (!link.stream.getTracks().includes(track)) link.stream.addTrack(track);
      link.node.dataset.connection = connected && member.connected ? "connected" : room.status;
      const video = link.node.querySelector("video");
      video.hidden = !member.camera || !link.stream.getVideoTracks().length;
      if (link.stream.getTracks().length) playable(video, link.stream);
      addRecordingAudio(current, id, link.stream);
    }
    for (const [id, link] of current.links) {
      if (room.participants.has(id)) continue;
      link.node.remove();
      current.links.delete(id);
      current.strokes.delete(id);
      current.recorders.delete(id);
      current.audio?.sources.get(id)?.disconnect();
      current.audio?.sources.delete(id);
      tilesChanged = true;
    }
    if (tilesChanged) reportTiles(current);
    const video = $("#screen-video");
    if (screen?.track !== current.screenTrack) {
      current.screenTrack = screen?.track;
      if (screen) playable(video, new MediaStream([screen.track]));
      else video.srcObject = null;
    }
    current.activeScreen = screen?.id;
    $(".meeting-stage").classList.toggle("sharing", !!screen);
    $("[data-call=draw]").hidden = $("[data-call=clear]").hidden = !screen;
    label("screen", room.screenStream ? "Stop sharing" : "Share screen",
      room.screenStream ? "monitor" : "monitor-up", !!room.screenStream);
    redraw(current);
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
    const { width, height } = ctx.canvas;
    ctx.fillStyle = "#21192a";
    ctx.fillRect(0, 0, width, height);
    const screen = $("#screen-video"),
      canvas = $("#screen-canvas");
    const fit = (video, x, y, w, h) => {
      const ratio = Math.min(w / video.videoWidth, h / video.videoHeight);
      const vw = video.videoWidth * ratio,
        vh = video.videoHeight * ratio;
      ctx.drawImage(video, x + (w - vw) / 2, y + (h - vh) / 2, vw, vh);
      return [x + (w - vw) / 2, y + (h - vh) / 2, vw, vh];
    };
    if (current.activeScreen && screen.readyState >= 2 && screen.videoWidth) {
      const coordinates = fit(screen, 0, 0, width, height);
      ctx.drawImage(canvas, ...coordinates);
      return;
    }
    const tiles = [...root.querySelectorAll(".meeting-tile")];
    const columns = Math.ceil(Math.sqrt(tiles.length)),
      rows = Math.ceil(tiles.length / columns);
    const w = width / columns,
      h = height / rows;
    for (const [index, tile] of tiles.entries()) {
      const video = tile.querySelector("video"),
        x = (index % columns) * w,
        y = Math.floor(index / columns) * h;
      if (!video.hidden && video.readyState >= 2 && video.videoWidth)
        fit(video, x, y, w, h);
      else {
        ctx.fillStyle = "#342644";
        ctx.fillRect(x + 5, y + 5, w - 10, h - 10);
        ctx.fillStyle = "#e8d7fa";
        ctx.font = "bold 25px sans-serif";
        ctx.textAlign = "center";
        ctx.fillText(
          tile.querySelector(".label").textContent,
          x + w / 2,
          y + h / 2,
          w - 15,
        );
      }
    }
  }
  function record(current) {
    if (current.rec) {
      if (current.rec.recorder.state === "recording")
        current.rec.recorder.stop();
      return current.rec.finished;
    }
    if (!window.MediaRecorder || !window.AudioContext)
      throw Error("Recording is unavailable in this browser.");
    if (
      !window.confirm(
        "Start recording this meeting? A recording indicator will be shown to participants and the file will be shared in this conversation.",
      )
    )
      return;
    const canvas = document.createElement("canvas");
    canvas.width = 960;
    canvas.height = 540;
    const ctx = canvas.getContext("2d"),
      mix = new AudioContext(),
      destination = mix.createMediaStreamDestination();
    mix.resume().catch(() => {});
    current.audio = { context: mix, destination, sources: new Map() };
    addRecordingAudio(current, current.peer, current.local);
    for (const [id, link] of current.links)
      addRecordingAudio(current, id, link.stream);
    const capture = canvas.captureStream(12);
    capture.addTrack(destination.stream.getAudioTracks()[0]);
    const mime = ["video/webm;codecs=vp8,opus", "video/mp4"].find((type) =>
      MediaRecorder.isTypeSupported(type),
    );
    const recorder = new MediaRecorder(capture, {
      ...(mime ? { mimeType: mime } : {}),
      videoBitsPerSecond: 650000,
      audioBitsPerSecond: 48000,
    });
    const buffers = [];
    let bytes = 0;
    drawRecording(current, ctx);
    const frame = setInterval(() => drawRecording(current, ctx), 85);
    const finished = new Promise((resolve) => {
      recorder.ondataavailable = ({ data }) => {
        if (data.size) {
          buffers.push(data);
          bytes += data.size;
        }
        if (bytes >= Math.max(1, current.uploadLimit - 256 * 1024) && recorder.state === "recording")
          recorder.stop();
      };
      recorder.onstop = async () => {
        clearInterval(frame);
        capture.getTracks().forEach((track) => track.stop());
        mix.close().catch(() => {});
        current.audio = null;
        current.recorders.delete(current.peer);
        if (current === call) {
          label("record", "Record", "circle-dot", false);
          recordingStatus(current);
          sendEvent(current, "recording", { active: false }).catch(() => {});
        }
        const recording = new Blob(buffers, {
          type: recorder.mimeType || "video/webm",
        });
        const name = `Meeting recording ${new Date().toISOString().slice(0, 19).replaceAll(":", "-")}.${recording.type.includes("mp4") ? "mp4" : "webm"}`;
        try {
          if (recording.size) {
            await upload(recording, {
              channel: current.channel,
              workspace: current.ws,
              recording: true,
              name,
              caption: "Meeting recording",
            });
            toast("Meeting recording saved.");
          }
        } catch (reason) {
          const url = URL.createObjectURL(recording),
            anchor = document.createElement("a");
          anchor.href = url;
          anchor.download = name;
          anchor.click();
          setTimeout(() => URL.revokeObjectURL(url), 60_000);
          toast(`Recording downloaded to your device. ${reason.message}`);
        } finally {
          current.rec = null;
          resolve();
        }
      };
      recorder.onerror = (event) => {
        toast(event.error?.message || "Recording failed.");
        if (recorder.state === "recording") recorder.stop();
      };
    });
    current.rec = { recorder, finished };
    recorder.start(1000);
    current.recorders.add(current.peer);
    recordingStatus(current);
    label("record", "Stop recording", "circle-dot", true);
    sendEvent(current, "recording", { active: true }).catch(() => {});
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
    if (current.rec && !end)
      await sendEvent(current, "recording", { active: false }).catch(() => {});
    current.abort.abort();
    clearTimeout(current.retry);
    current.socket?.close();
    const recording = current.rec;
    if (recording?.recorder.state === "recording") recording.recorder.stop();
    current.sdk?.leave();
    current.capture?.getTracks().forEach(track => track.stop());
    if (call === current) {
      call = null;
      if (modal.open) modal.close();
    }
    if (recording) await recording.finished;
    if (!call) root.replaceChildren();
    refresh().catch(() => {});
  }
  modal.addEventListener("click", async (event) => {
    const button = event.target.closest("[data-call]");
    const current = call;
    if (!button || !current) return;
    const command = button.dataset.call;
    try {
      if (command === "leave" || command === "end") {
        await finish(current, true, command === "end");
        return;
      }
      const room = current.sdk;
      if (!room || current.finishing) return;
      if (command === "mic")
        await room.setMicrophone(!room.localStream.getAudioTracks().some(track => track.enabled));
      else if (command === "camera")
        await room.setCamera(!room.localStream.getVideoTracks().length);
      else if (command === "play") {
        button.hidden = true;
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
        $(".screen-stage").classList.toggle("drawing", current.drawing);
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
      toast(reason.message);
    }
  });
  modal.addEventListener("cancel", (event) => {
    event.preventDefault();
    if (call && confirm("Leave this meeting?"))
      finish(call).catch((reason) => toast(reason.message));
  });
  window.addEventListener("pagehide", () => {
    if (!call) return;
    call.abort.abort();
    call.sdk?.leave();
    call.capture?.getTracks().forEach(track => track.stop());
  });
  return {
    start: (mode) => connect("start", mode, ""),
    join: (room) => connect("join", "", room),
  };
}
