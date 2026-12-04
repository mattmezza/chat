export function createMeeting(ui) {
  const { api, path, upload, toast, icon, esc, avatar, getState, refresh } = ui;
  const modal = document.querySelector("#meeting");
  const root = document.querySelector("#meeting-body");
  const $ = (name) => root.querySelector(name);
  const ids = () =>
    Array.from(crypto.getRandomValues(new Uint8Array(16)), (n) =>
      n.toString(16).padStart(2, "0"),
    ).join("");
  const hex = (input) =>
    typeof input === "string" && /^[a-f0-9]{32}$/.test(input);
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
        : call.links.get(peer)?.user.name || "A participant",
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
    root.innerHTML = `<header class="dialog-head"><div><h2>${esc(channel?.name || "Relay meeting")}</h2>
            <span class="meeting-status" id="meeting-status">${current.mode === "voice" ? "Voice meeting" : "Video meeting"}</span>
            <span class="meeting-status recording" id="recording-status" role="status" hidden></span></div></header>
            <div class="meeting-stage"><div class="screen-stage"><video id="screen-video" autoplay playsinline muted></video><canvas id="screen-canvas"></canvas></div>
            <div class="video-grid" id="video-grid"></div></div><footer class="meeting-actions">
            ${action("mic", "Mute", "mic")}${action("camera", "Camera", "video")}${action("screen", "Share screen", "monitor-up")}
            ${action("draw", "Annotate", "pen-line")}${action("clear", "Clear marks", "eraser")}${action("record", "Record", "circle-dot")}
            ${action("leave", "Leave", "phone-off", "danger-button")}
            ${current.host === state.data.me.id || state.details?.can_manage ? action("end", "End for everyone", "phone-off", "danger-button") : ""}</footer>`;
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
    element.play().catch(() => {});
  }
  function micCameraState(current) {
    const audio = current.local.getAudioTracks()[0],
      video = current.local.getVideoTracks()[0];
    label(
      "mic",
      audio?.enabled ? "Mute" : "Unmute",
      audio?.enabled ? "mic" : "mic-off",
      audio?.enabled,
    );
    label(
      "camera",
      video?.enabled ? "Camera off" : "Camera on",
      video?.enabled ? "video" : "video-off",
      video?.enabled,
    );
    const preview = current.self.querySelector("video");
    preview.hidden = !video?.enabled;
    if (video?.enabled) playable(preview, current.local);
    reportMedia(current);
  }
  const reportMedia = (current, target = "*") =>
    signal(current, "media", target, {
      audio: !!current.local.getAudioTracks()[0]?.enabled,
      camera: !!current.local.getVideoTracks()[0]?.enabled,
      screen: current.screen.getVideoTracks().length > 0,
      recording: current.recorders.has(current.peer),
    }).catch(() => {});

  async function acquire(current, kind) {
    if (!navigator.mediaDevices?.getUserMedia)
      throw Error("Media devices require HTTPS or localhost.");
    const tracks = await navigator.mediaDevices.getUserMedia(
      kind === "all" ? { audio: true, video: true } : { [kind]: true },
    );
    if (current !== call) {
      tracks.getTracks().forEach((track) => track.stop());
      return;
    }
    for (const track of tracks.getTracks()) {
      current.local.addTrack(track);
      track.onended = () => {
        current.local.removeTrack(track);
        if (call === current) micCameraState(current);
      };
      for (const link of current.links.values()) {
        const slot = link.pc
          .getTransceivers()
          .find(
            (transceiver, index) => index === (track.kind === "audio" ? 0 : 1),
          );
        if (slot) await slot.sender.replaceTrack(track);
      }
    }
    micCameraState(current);
    addRecordingAudio(current, current.peer, current.local);
  }

  async function connect(intent, mode, room) {
    if (call) {
      toast("Leave the current meeting first.");
      return;
    }
    if (!("RTCPeerConnection" in window))
      throw Error("This browser does not support WebRTC meetings.");
    const state = getState(),
      peer = ids(),
      channel = state.channel,
      ws = state.workspace;
    const origin = path(channel, ws) + "/meeting/";
    const response = await api(origin + intent, { mode, room, peer });
    const current = {
      ...response,
      peer,
      channel,
      ws,
      origin,
      local: new MediaStream(),
      screen: new MediaStream(),
      links: new Map(),
      screens: new Map(),
      strokes: new Map(),
      recorders: new Set(),
      drawing: false,
      cursor: response.cursor,
      rec: null,
      timer: null,
      stopped: false,
      audio: null,
      activeScreen: "",
    };
    call = current;
    markup(current);
    current.self = tile(peer, state.data.me, true);
    micCameraState(current);
    poll(current).catch(() => {});
    try {
      await acquire(current, current.mode === "video" ? "all" : "audio");
    } catch {
      if (current !== call) return;
      if (current.mode === "video") {
        try {
          await acquire(current, "audio");
          status("Camera unavailable. You can still use voice.");
        } catch {
          status(
            "Media access is off. You can listen or enable devices below.",
          );
        }
      } else status("Microphone access is off. You can still listen.");
    }
    refresh().catch(() => {});
  }

  const slots = (link) => link.pc.getTransceivers();
  function replacement(current, link) {
    const tracks = [
      current.local.getAudioTracks()[0],
      current.local.getVideoTracks()[0],
      current.screen.getVideoTracks()[0],
    ];
    return Promise.all(
      slots(link).map((slot, index) =>
        slot.sender.replaceTrack(tracks[index] || null),
      ),
    );
  }
  async function signal(current, kind, target, payload) {
    if (current.stopped) return;
    await api(current.origin + "signal", {
      room: current.room,
      peer: current.peer,
      kind,
      target,
      payload,
    });
  }
  function syncVisibility(link) {
    const video = link.node.querySelector("video");
    video.hidden = !(
      link.camera && link.stream.getVideoTracks().some((track) => !track.muted)
    );
    /* The video element also carries the audio track. Keep it playing when hidden. */
    playable(video, link.stream);
  }
  function linkPeer(current, user) {
    if (current.links.has(user.peer)) return current.links.get(user.peer);
    if (!hex(user.peer) || current.stopped) return null;
    const pc = new RTCPeerConnection({ iceServers: current.ice || [] });
    const dial = current.peer < user.peer;
    const node = tile(user.peer, user, false);
    const link = {
      user,
      node,
      pc,
      dial,
      stream: new MediaStream(),
      screen: new MediaStream(),
      camera: true,
      candidates: [],
      signalQueue: Promise.resolve(),
    };
    current.links.set(user.peer, link);
    if (dial) {
      pc.addTransceiver("audio", { direction: "sendrecv" });
      pc.addTransceiver("video", { direction: "sendrecv" });
      pc.addTransceiver("video", { direction: "sendrecv" });
    }
    pc.ontrack = (event) => {
      const index = slots(link).indexOf(event.transceiver),
        track = event.track;
      if (index === 2) {
        link.screen.addTrack(track);
        track.onunmute = () => updateScreens(current);
        track.onmute = () => updateScreens(current);
      } else {
        link.stream.addTrack(track);
        track.onunmute = () => syncVisibility(link);
        track.onmute = () => syncVisibility(link);
        syncVisibility(link);
        addRecordingAudio(current, user.peer, link.stream);
      }
    };
    pc.onicecandidate = (event) => {
      if (event.candidate)
        signal(current, "candidate", user.peer, event.candidate.toJSON()).catch(
          () => {},
        );
    };
    pc.onconnectionstatechange = () => {
      node.dataset.connection = pc.connectionState;
      if (pc.connectionState === "failed" && dial)
        dialPeer(current, link, true).catch(() => {});
      if (pc.connectionState === "connected")
        status(current.mode === "voice" ? "Voice meeting" : "Video meeting");
    };
    if (dial) dialPeer(current, link, false).catch(() => {});
    reportMedia(current);
    return link;
  }
  async function dialPeer(current, link, restart) {
    if (link.pc.signalingState !== "stable" || link.offering || current.stopped)
      return;
    link.offering = true;
    try {
      await replacement(current, link);
      await link.pc.setLocalDescription(
        await link.pc.createOffer({ iceRestart: restart }),
      );
      await signal(
        current,
        "description",
        link.user.peer,
        link.pc.localDescription.toJSON(),
      );
    } finally {
      link.offering = false;
    }
  }
  async function acceptSignal(current, link, kind, data) {
    if (kind === "candidate") {
      if (!link.pc.remoteDescription) link.candidates.push(data);
      else await link.pc.addIceCandidate(data);
      return;
    }
    if (kind !== "description") return;
    if (
      (link.dial && data.type !== "answer") ||
      (!link.dial && data.type !== "offer")
    )
      return;
    await link.pc.setRemoteDescription(data);
    for (const candidate of link.candidates.splice(0))
      await link.pc.addIceCandidate(candidate).catch(() => {});
    if (data.type === "offer") {
      for (const slot of slots(link)) slot.direction = "sendrecv";
      await replacement(current, link);
      await link.pc.setLocalDescription(await link.pc.createAnswer());
      await signal(
        current,
        "description",
        link.user.peer,
        link.pc.localDescription.toJSON(),
      );
    }
  }
  function dropPeer(current, id) {
    const link = current.links.get(id);
    if (!link) return;
    link.pc.close();
    link.node.remove();
    current.links.delete(id);
    current.screens.delete(id);
    current.recorders.delete(id);
    current.audio?.sources.get(id)?.disconnect();
    current.audio?.sources.delete(id);
    recordingStatus(current);
    updateScreens(current);
  }
  async function poll(current) {
    if (current !== call || current.stopped) return;
    try {
      const suffix = new URLSearchParams({
        room: current.room,
        peer: current.peer,
        after: current.cursor,
      });
      const result = await api(current.origin + "poll?" + suffix);
      if (current !== call || current.stopped) return;
      if (!result.active) {
        toast("The meeting ended.");
        await finish(current, false);
        return;
      }
      const peers = new Set(result.peers.map((user) => user.peer));
      for (const user of result.peers) linkPeer(current, user);
      for (const key of current.links.keys())
        if (!peers.has(key)) dropPeer(current, key);
      for (const event of result.signals) {
        current.cursor = Math.max(current.cursor, event.id);
        handleSignal(current, event);
      }
    } catch (reason) {
      if (reason.status === 404 || reason.status === 403) {
        toast("Meeting access ended.");
        await finish(current, false);
        return;
      }
      status("Reconnecting…");
    }
    if (current === call && !current.stopped)
      current.timer = setTimeout(() => poll(current), 530);
  }
  function handleSignal(current, event) {
    let payload;
    try {
      payload = JSON.parse(event.payload);
    } catch {
      return;
    }
    if (!payload || typeof payload !== "object") return;
    const link = current.links.get(event.sender);
    if (!link) return;
    if (event.kind === "description" || event.kind === "candidate") {
      link.signalQueue = link.signalQueue
        .then(() => acceptSignal(current, link, event.kind, payload))
        .catch(() => {});
    } else if (event.kind === "media") {
      const was = link.camera;
      link.camera = !!payload.camera;
      if (was !== link.camera) syncVisibility(link);
      if (payload.recording) current.recorders.add(event.sender);
      else current.recorders.delete(event.sender);
      setSharing(current, event.sender, !!payload.screen);
      recordingStatus(current);
    } else if (event.kind === "screen")
      setSharing(current, event.sender, !!payload.active);
    else if (event.kind === "recording") {
      payload.active
        ? current.recorders.add(event.sender)
        : current.recorders.delete(event.sender);
      recordingStatus(current);
    } else if (event.kind === "stroke" && hex(payload.screen)) {
      if (
        !Array.isArray(payload.points) ||
        payload.points.length !== 4 ||
        !payload.points.every(
          (point) =>
            typeof point === "number" &&
            Number.isFinite(point) &&
            point >= 0 &&
            point <= 1,
        )
      )
        return;
      retainStroke(current, payload.screen, payload.points);
    } else if (event.kind === "clear" && hex(payload.screen)) {
      current.strokes.set(payload.screen, []);
      redraw(current);
    }
  }
  function setSharing(current, peer, on) {
    if (on) current.screens.set(peer, true);
    else current.screens.delete(peer);
    updateScreens(current);
  }
  function updateScreens(current) {
    if (current !== call || current.stopped) return;
    const selected = [...current.screens.keys()].sort()[0];
    const stream =
      selected === current.peer
        ? current.screen
        : current.links.get(selected)?.screen;
    const active = !!selected;
    const existing = current.activeScreen;
    current.activeScreen = selected || "";
    const stage = $(".meeting-stage"),
      video = $("#screen-video");
    stage.classList.toggle("sharing", active);
    $("[data-call=draw]").hidden = !active;
    $("[data-call=clear]").hidden = !active;
    if (stream?.getVideoTracks().length) playable(video, stream);
    else video.srcObject = null;
    if (existing !== selected) redraw(current);
  }
  async function share(current) {
    if (current.screen.getVideoTracks().length) return stopSharing(current);
    if (!navigator.mediaDevices?.getDisplayMedia)
      throw Error("Screen sharing is unavailable in this browser.");
    const capture = await navigator.mediaDevices.getDisplayMedia({
      video: { frameRate: 15 },
      audio: false,
    });
    if (current !== call || current.stopped) {
      capture.getTracks().forEach((track) => track.stop());
      return;
    }
    const track = capture.getVideoTracks()[0];
    current.screen.addTrack(track);
    track.onended = () => stopSharing(current).catch(() => {});
    current.strokes.set(current.peer, []);
    await Promise.all(
      [...current.links.values()].map((link) =>
        slots(link)[2]?.sender.replaceTrack(track),
      ),
    );
    setSharing(current, current.peer, true);
    label("screen", "Stop sharing", "monitor", true);
    await signal(current, "screen", "*", { active: true });
  }
  async function stopSharing(current) {
    for (const track of current.screen.getTracks()) {
      current.screen.removeTrack(track);
      track.stop();
    }
    if (current !== call || current.stopped) return;
    await Promise.all(
      [...current.links.values()].map((link) =>
        slots(link)[2]?.sender.replaceTrack(null),
      ),
    );
    setSharing(current, current.peer, false);
    label("screen", "Share screen", "monitor-up", false);
    await signal(current, "screen", "*", { active: false });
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
      signal(current, "stroke", "*", { screen, points }).catch(() => {});
    };
    canvas.onpointerup = canvas.onpointercancel = () => {
      previous = null;
    };
  }
  function addRecordingAudio(current, peer, stream) {
    if (!current.audio || !stream.getAudioTracks().length) return;
    const rec = current.audio;
    const track = stream.getAudioTracks()[0];
    if (rec.sources.get(peer)?.mediaStream.getAudioTracks()[0] === track)
      return;
    rec.sources.get(peer)?.disconnect();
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
        if (bytes >= 29 * 1024 * 1024 && recorder.state === "recording")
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
          signal(current, "recording", "*", { active: false }).catch(() => {});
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
    signal(current, "recording", "*", { active: true }).catch(() => {});
  }
  async function finish(current, notify = true, end = false) {
    if (!current || current.stopped) return;
    if (notify) {
      try {
        await api(current.origin + (end ? "end" : "leave"), {
          room: current.room,
          peer: current.peer,
        });
      } catch (reason) {
        if (end) throw reason;
      }
    }
    current.stopped = true;
    clearTimeout(current.timer);
    const recording = current.rec;
    if (recording?.recorder.state === "recording") recording.recorder.stop();
    for (const link of current.links.values()) link.pc.close();
    current.local.getTracks().forEach((track) => track.stop());
    current.screen.getTracks().forEach((track) => track.stop());
    if (call === current) {
      call = null;
      modal.close();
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
      if (command === "mic" || command === "camera") {
        const kind = command === "mic" ? "audio" : "video";
        const track = current.local
          .getTracks()
          .find((track) => track.kind === kind);
        if (!track) await acquire(current, kind);
        else {
          track.enabled = !track.enabled;
          micCameraState(current);
        }
      } else if (command === "screen") await share(current);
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
        await signal(current, "clear", "*", { screen });
      } else if (command === "record") await record(current);
      else if (command === "leave" || command === "end")
        await finish(current, true, command === "end");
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
    const current = call,
      csrf = document.querySelector("meta[name=csrf-token]").content;
    fetch(current.origin + "leave", {
      method: "POST",
      keepalive: true,
      headers: { "X-CSRF-Token": csrf, "Content-Type": "application/json" },
      body: JSON.stringify({ room: current.room, peer: current.peer }),
    }).catch(() => {});
  });
  return {
    start: (mode) => connect("start", mode, ""),
    join: (room) => connect("join", "", room),
  };
}
