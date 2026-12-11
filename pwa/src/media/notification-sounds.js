export const messageSounds = [
  ["off", "Off"], ["drop", "Droplet"], ["glass", "Sea Glass"], ["pop", "Bubble Pop"], ["marimba", "Marimba"],
];
export const callSounds = [
  ["orbit", "Orbit"], ["relay", "Relay"], ["tandem", "Tandem"], ["off", "Silent"],
];

// Notes are [offset in seconds, duration, start frequency, end frequency].
const sounds = {
  drop: ["sine", [[0, .17, 1080, 590]]],
  glass: ["sine", [[0, .24, 880], [.075, .28, 1318]]],
  pop: ["sine", [[0, .09, 420, 830], [.09, .13, 650, 370]]],
  marimba: ["triangle", [[0, .14, 523], [.075, .20, 784], [.15, .22, 1047]]],
  orbit: ["sine", [[0, .44, 440], [.10, .38, 659], [.56, .42, 494], [.67, .39, 740]]],
  relay: ["triangle", [[0, .19, 554], [.23, .19, 740], [.46, .26, 880], [.78, .28, 740]]],
  tandem: ["sine", [[0, .34, 392], [0, .34, 523], [.49, .45, 440], [.49, .45, 659]]],
};

let context;

async function resumeAudio() {
  const Audio = window.AudioContext || window.webkitAudioContext;
  if (!Audio) return;
  context ??= new Audio();
  if (context.state !== "running") await context.resume();
}

export function unlockNotificationAudio() {
  const unlock = (event) => {
    if (event.isTrusted && (navigator.userActivation?.isActive ?? true)) void resumeAudio().catch(() => {});
  };
  window.addEventListener("pointerup", unlock, { capture: true, passive: true });
  window.addEventListener("keydown", unlock, true);
}

export function playSound(id) {
  if (!Object.hasOwn(sounds, id) || context?.state !== "running") return;
  const [wave, notes] = sounds[id];
  const start = context.currentTime;
  const sources = notes.map(([offset, duration, pitch, endPitch = pitch]) => {
    const when = start + offset;
    const tone = context.createOscillator();
    const envelope = context.createGain();
    tone.type = wave;
    tone.frequency.setValueAtTime(pitch, when);
    tone.frequency.exponentialRampToValueAtTime(endPitch, when + duration);
    envelope.gain.setValueAtTime(.0001, when);
    envelope.gain.exponentialRampToValueAtTime(.13, when + .018);
    envelope.gain.exponentialRampToValueAtTime(.0001, when + duration);
    tone.connect(envelope).connect(context.destination);
    tone.onended = () => { tone.disconnect(); envelope.disconnect(); };
    tone.start(when);
    tone.stop(when + duration);
    return tone;
  });
  return () => sources.forEach(tone => tone.stop());
}

export async function previewSound(id) {
  await resumeAudio();
  return playSound(id);
}
