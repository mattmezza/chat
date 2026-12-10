<script>
  import { onMount } from "svelte";
  let { video, maxBytes, send, close } = $props();

  const media = navigator.mediaDevices;
  const audioContextClass = window.AudioContext || window.webkitAudioContext;
  let audioContext, source, animation, stream, recorder, recording, clock;
  let closed = false;
  let preparing = $state(false);
  let phase = $state("setup");
  let label = $state("Start recording"), icon = $state("circle-dot"), disabled = $state(true);
  let status = $state("Preparing your microphone…"), error = $state("");
  let camera, previewURL = $state("");
  let timer = $state("0:00"), level = $state(0), meterUnavailable = $state(!audioContextClass);
  let micValue = $state(""), videoValue = $state("");
  let microphones = $state([]), cameras = $state([]);

  function display(next, text, glyph, blocked = false) {
    phase = next;
    label = text;
    icon = glyph;
    disabled = blocked;
  }

  function feedback(text = "") {
    error = text;
  }

  function stopPreview() {
    cancelAnimationFrame(animation);
    source?.disconnect();
    source = undefined;
    stream?.getTracks().forEach(track => track.stop());
    stream = undefined;
    if (camera) camera.srcObject = null;
    level = 0;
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
      const render = () => {
        analyser.getFloatTimeDomainData(samples);
        const rms = Math.sqrt(samples.reduce((sum, value) => sum + value * value, 0) / samples.length);
        level = Math.max(level * 0.83, Math.min(1, rms * 3.6));
        animation = requestAnimationFrame(render);
      };
      render();
    } catch {
      meterUnavailable = true;
    }
  }

  function devices(inputs, kind, current) {
    const options = inputs.filter(({ kind: type, deviceId }) => type === kind && deviceId && deviceId !== "default")
      .map(({ deviceId, label }, i) => ({ value: deviceId, label: label || (kind === "audioinput" ? "Microphone " : "Camera ") + (i + 1) }));
    if (current && !options.some((option) => option.value === current))
      options.unshift({ value: current, label: "Current device" });
    return options;
  }

  function discardReview() {
    if (previewURL) URL.revokeObjectURL(previewURL);
    previewURL = "";
    recording = undefined;
  }

  async function prepare() {
    if (preparing || closed) return;
    preparing = true;
    discardReview();
    stopPreview();
    timer = "0:00";
    feedback();
    display("setup", "Start recording", "circle-dot", true);
    status = video ? "Preparing your camera and microphone…" : "Preparing your microphone…";
    try {
      stream = await media.getUserMedia({
        audio: micValue ? { deviceId: { exact: micValue } } : true,
        video: video && (videoValue ? { deviceId: { exact: videoValue } } : true),
      });
      if (closed) return stopPreview();
      if (video) {
        camera.srcObject = stream;
        camera.play().catch(() => {});
      }
      showLevel(stream);
      status = "Ready to record";
      const list = await media.enumerateDevices().catch(() => []);
      if (closed) return;
      micValue = stream.getAudioTracks()[0]?.getSettings().deviceId || "";
      microphones = devices(list, "audioinput", micValue);
      if (video) {
        videoValue = stream.getVideoTracks()[0]?.getSettings().deviceId || "";
        cameras = devices(list, "videoinput", videoValue);
      }
    } catch (reason) {
      if (closed) return;
      status = "Device unavailable";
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
          status = "No recording to review";
          display("setup", "Try again", "mic");
          return;
        }
        recording = new Blob(parts, { type: recorder.mimeType || parts[0].type });
        previewURL = URL.createObjectURL(recording);
        status = reachedLimit ? "Recording stopped near the upload limit. Review it before sending." : "Review your recording before sending.";
        display("review", "Send recording", "send");
      };
      recorder.start(500);
      const started = performance.now();
      clock = setInterval(() => {
        const seconds = Math.floor((performance.now() - started) / 1000);
        timer = `${Math.floor(seconds / 60)}:${String(seconds % 60).padStart(2, "0")}`;
      }, 200);
      display("recording", "Stop", "stop-circle");
      status = "Recording…";
    } catch {
      feedback("The browser couldn’t start recording with the selected devices.");
    }
  }

  function stop() {
    if (recorder.state !== "recording") return;
    disabled = true;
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

  function action() {
    if (phase === "setup") {
      if (stream) start();
      else prepare();
    } else if (phase === "recording") stop();
    else if (phase === "review") submit();
  }

  onMount(() => {
    prepare();
    return () => {
      closed = true;
      clearInterval(clock);
      if (recorder?.state === "recording") recorder.stop();
      stopPreview();
      discardReview();
      audioContext?.close().catch(() => {});
    };
  });
</script>

    <div class="clip-recorder" data-phase={phase} style:--clip-level={level.toFixed(2)}>
        <div class="clip-stage">
            <video data-clip-camera playsinline muted autoplay hidden={!video} bind:this={camera}></video>
            <div class="clip-audio" class:clip-video-level={video} data-clip-audio>
                <span class="clip-symbol"><i class="icon i-mic" aria-hidden="true"></i></span>
                <div class="clip-level" aria-hidden="true"><span></span><span></span><span></span><span></span><span></span><span></span><span></span></div>
            </div>
            <span class="clip-timer" data-clip-timer aria-hidden="true"><span></span><time>{timer}</time></span>
        </div>
        <div data-clip-playback hidden={!previewURL}>
            {#if previewURL}
                {#if video}
                    <!-- svelte-ignore a11y_media_has_caption (Personal clips may not have a caption track.) -->
                    <video src={previewURL} controls playsinline></video>
                {:else}<audio src={previewURL} controls></audio>{/if}
            {/if}
        </div>
        <div class="clip-readout">
            <p data-clip-status role="status">{status}</p>
            <label class="clip-meter" data-clip-meter hidden={meterUnavailable}><span>Mic level</span><meter min="0" max="1" value={level} aria-label="Microphone input level"></meter></label>
        </div>
        <div class="clip-devices">
            <label><span>Microphone</span><select data-clip-mic aria-label="Microphone"
                disabled={phase !== "setup" || preparing} value={micValue} onchange={(event) => { micValue = event.currentTarget.value; prepare(); }}>
                <option value="">System default</option>
                {#each microphones as device (device.value)}<option value={device.value}>{device.label}</option>{/each}
            </select></label>
            <label data-clip-camera-picker hidden={!video}><span>Camera</span><select data-clip-video aria-label="Camera"
                disabled={phase !== "setup" || preparing} value={videoValue} onchange={(event) => { videoValue = event.currentTarget.value; prepare(); }}>
                <option value="">System default</option>
                {#each cameras as device (device.value)}<option value={device.value}>{device.label}</option>{/each}
            </select></label>
        </div>
        <p data-clip-error class="form-error" role="alert" hidden={!error}>{error}</p>
        <div class="dialog-buttons">
            <button type="button" class="secondary" data-close-dialog>Cancel</button>
            <button type="button" class="secondary" data-clip-retry hidden={phase !== "review"} onclick={prepare}>Retake</button>
            <button type="button" class="primary clip-main" data-clip-main {disabled} aria-busy={phase === "sending" || preparing ? "true" : undefined} onclick={action}><i class="icon i-{icon}" aria-hidden="true"></i><span>{label}</span></button>
        </div>
    </div>
