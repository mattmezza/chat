export function recordClip(root, { video, maxBytes, send, close }) {
  const find = (name) => root.querySelector(`[data-clip-${name}]`);
  const camera = find("camera"), player = find("playback"), audio = find("audio");
  const microphone = find("mic"), videoInput = find("video"), action = find("main");
  const timer = find("timer").querySelector("time"), meter = find("meter").querySelector("meter");
  const retry = find("retry"), status = find("status"), error = find("error");
  const actionIcon = action.querySelector(".icon");
  const media = navigator.mediaDevices;
  const audioContextClass = window.AudioContext || window.webkitAudioContext;
  let audioContext, source, animation, stream, recorder, recording, previewURL, clock;
  let closed = false, preparing = false;
  let phase = "setup";

  function display(next, label, icon, disabled = false) {
    phase = root.dataset.phase = next;
    action.lastElementChild.textContent = label;
    actionIcon.className = `icon i-${icon}`;
    action.disabled = disabled;
    if (next === "sending" || preparing) action.setAttribute("aria-busy", "true");
    else action.removeAttribute("aria-busy");
    microphone.disabled = videoInput.disabled = next !== "setup" || preparing;
    retry.hidden = next !== "review";
  }

  function feedback(text = "") {
    error.textContent = text;
    error.hidden = !text;
  }

  function stopPreview() {
    cancelAnimationFrame(animation);
    source?.disconnect();
    source = undefined;
    stream?.getTracks().forEach(track => track.stop());
    stream = undefined;
    camera.srcObject = null;
    meter.value = 0;
    root.style.removeProperty("--clip-level");
  }

  function showLevel(input) {
    if (!audioContextClass) return;
    try {
      audioContext ||= new audioContextClass();
      audioContext.resume().catch(() => {});
      source = audioContext.createMediaStreamSource(input);
      const analyser = audioContext.createAnalyser();
      analyser.fftSize = 512;
      source.connect(analyser);
      const samples = new Float32Array(analyser.fftSize);
      let level = 0;
      const render = () => {
        analyser.getFloatTimeDomainData(samples);
        const rms = Math.sqrt(samples.reduce((sum, value) => sum + value * value, 0) / samples.length);
        level = Math.max(level * 0.83, Math.min(1, rms * 3.6));
        meter.value = level;
        root.style.setProperty("--clip-level", level.toFixed(2));
        animation = requestAnimationFrame(render);
      };
      render();
    } catch {
      find("meter").hidden = true;
    }
  }

  function devices(select, inputs, kind, current) {
    const options = inputs.filter(({ kind: type, deviceId }) => type === kind && deviceId && deviceId !== "default")
      .map(({ deviceId, label }, i) => new Option(label || `${kind === "audioinput" ? "Microphone" : "Camera"} ${i + 1}`, deviceId));
    if (current && !options.some(option => option.value === current))
      options.unshift(new Option("Current device", current));
    select.replaceChildren(new Option("System default", ""), ...options);
    select.value = current || "";
  }

  function discardReview() {
    if (previewURL) URL.revokeObjectURL(previewURL);
    previewURL = undefined;
    recording = undefined;
    player.replaceChildren();
    player.hidden = true;
  }

  async function prepare() {
    if (preparing || closed) return;
    preparing = true;
    discardReview();
    stopPreview();
    timer.textContent = "0:00";
    feedback();
    display("setup", "Start recording", "circle-dot", true);
    status.textContent = video ? "Preparing your camera and microphone…" : "Preparing your microphone…";
    try {
      stream = await media.getUserMedia({
        audio: microphone.value ? { deviceId: { exact: microphone.value } } : true,
        video: video && (videoInput.value ? { deviceId: { exact: videoInput.value } } : true),
      });
      if (closed) return stopPreview();
      if (video) {
        camera.srcObject = stream;
        camera.play().catch(() => {});
      }
      showLevel(stream);
      status.textContent = "Ready to record";
      const list = await media.enumerateDevices().catch(() => []);
      if (closed) return;
      devices(microphone, list, "audioinput", stream.getAudioTracks()[0]?.getSettings().deviceId);
      if (video) devices(videoInput, list, "videoinput", stream.getVideoTracks()[0]?.getSettings().deviceId);
    } catch (reason) {
      if (closed) return;
      status.textContent = "Device unavailable";
      feedback(reason.name === "NotAllowedError"
        ? `Allow ${video ? "camera and microphone" : "microphone"} access in your browser and try again.`
        : "Check that the selected input is connected and available, then try again.");
    } finally {
      preparing = false;
      if (!closed) display("setup", stream ? "Start recording" : "Try again", stream ? "circle-dot" : "mic");
    }
  }

  function start() {
    const formats = video ? ["video/webm;codecs=vp8,opus", "video/mp4"] :
      ["audio/webm;codecs=opus", "audio/mp4", "audio/ogg"];
    const mimeType = formats.find(type => MediaRecorder.isTypeSupported(type));
    audioContext?.resume().catch(() => {});
    feedback();
    try {
      recorder = new MediaRecorder(stream, {
        ...(mimeType ? { mimeType } : {}),
        ...(video ? { videoBitsPerSecond: 900000 } : {}),
        audioBitsPerSecond: 48000,
      });
      const parts = [];
      let bytes = 0, reachedLimit = false;
      recorder.ondataavailable = ({ data }) => {
        if (closed || !data.size) return;
        bytes += data.size;
        if (bytes <= maxBytes) parts.push(data);
        if (bytes >= maxBytes * .9 && recorder.state === "recording") {
          reachedLimit = true;
          stop();
        }
      };
      recorder.onerror = () => {
        if (!closed) feedback("Recording was interrupted. Check your devices and try again.");
      };
      recorder.onstop = () => {
        clearInterval(clock);
        stopPreview();
        if (closed) return;
        if (bytes > maxBytes || !parts.length) {
          if (bytes > maxBytes) feedback("This recording exceeded the upload limit. Try a shorter clip.");
          status.textContent = "No recording to review";
          display("setup", "Try again", "mic");
          return;
        }
        recording = new Blob(parts, { type: recorder.mimeType || parts[0].type });
        previewURL = URL.createObjectURL(recording);
        const preview = document.createElement(video ? "video" : "audio");
        preview.controls = true;
        preview.playsInline = true;
        preview.src = previewURL;
        player.replaceChildren(preview);
        player.hidden = false;
        status.textContent = reachedLimit ? "Recording stopped near the upload limit. Review it before sending." : "Review your recording before sending.";
        display("review", "Send recording", "send");
      };
      recorder.start(500);
      const started = performance.now();
      clock = setInterval(() => {
        const seconds = Math.floor((performance.now() - started) / 1000);
        timer.textContent = `${Math.floor(seconds / 60)}:${String(seconds % 60).padStart(2, "0")}`;
      }, 200);
      display("recording", "Stop", "stop-circle");
      status.textContent = "Recording…";
    } catch {
      feedback("The browser couldn’t start recording with the selected devices.");
    }
  }

  function stop() {
    if (recorder.state !== "recording") return;
    action.disabled = true;
    recorder.stop();
  }

  async function submit() {
    display("sending", "Sending…", "send", true);
    feedback();
    const extension = recording.type.includes("mp4") ? "mp4" : recording.type.includes("ogg") ? "ogg" : "webm";
    try {
      await send(recording, `${video ? "Video" : "Voice"} message.${extension}`);
      if (!closed) close();
    } catch (reason) {
      if (closed) return;
      feedback(reason.message || "The recording couldn’t be sent. Try again.");
      display("review", "Send recording", "send");
    }
  }

  audio.classList.toggle("clip-video-level", video);
  camera.hidden = !video;
  find("camera-picker").hidden = !video;
  if (!audioContextClass) find("meter").hidden = true;
  microphone.onchange = videoInput.onchange = retry.onclick = prepare;
  action.onclick = () => {
    if (phase === "setup") {
      if (stream) start();
      else prepare();
    } else if (phase === "recording") stop();
    else if (phase === "review") submit();
  };
  prepare();
  return () => {
    closed = true;
    clearInterval(clock);
    if (recorder?.state === "recording") recorder.stop();
    stopPreview();
    discardReview();
    audioContext?.close().catch(() => {});
  };
}
