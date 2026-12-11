import { playSound } from "../media/notification-sounds.js";

export function incomingCalls({ update, join, decline, toast }) {
  const dismissed = new Map();
  let calls = [], room, sound, ringing, stopSound, expiry, workspace, busy = false;

  function stopRinging() {
    clearInterval(ringing);
    ringing = undefined;
    stopSound?.();
    stopSound = undefined;
  }

  function playRing(current, tone) {
    if (busy || room !== current || sound !== tone) return;
    stopSound = playSound(tone);
  }

  function ring(current, tone) {
    const play = () => {
      // One tab plays each burst, even if the workspace is open more than once.
      if (navigator.locks) {
        void navigator.locks.request(`chat-ring-${current}`, { ifAvailable: true }, lock => {
          if (!lock) return;
          playRing(current, tone);
          if (stopSound) return new Promise(resolve => setTimeout(resolve, 1700));
        }).catch(() => {});
      } else playRing(current, tone);
    };
    play();
    ringing = setInterval(play, 3000);
  }

  function show(nextSound = sound) {
    clearTimeout(expiry);
    const now = Date.now() / 1000;
    for (const [id, until] of dismissed) if (until <= now) dismissed.delete(id);
    const call = calls.find(entry => entry.expires > now && !dismissed.has(entry.room));
    if (call?.room !== room || nextSound !== sound || busy) stopRinging();
    room = call?.room;
    sound = nextSound;
    update({ incomingCall: call ? { ...call, busy, act: action => respond(call, action) } : undefined });
    if (!call) return;
    if (!busy && !ringing && sound !== "off") ring(call.room, sound);
    expiry = setTimeout(show, Math.max(0, call.expires * 1000 - Date.now()));
  }

  async function respond(call, action) {
    if (busy || room !== call.room) return;
    const scope = workspace;
    if (action === "ignore") {
      dismissed.set(call.room, call.expires);
      show();
      return;
    }
    busy = true;
    show();
    try {
      if (action === "accept") await join({ ...call, workspace: scope });
      else await decline({ ...call, workspace: scope });
      dismissed.set(call.room, call.expires);
    } catch (error) {
      if (error.status === 409) dismissed.set(call.room, call.expires);
      toast(error.message);
    } finally {
      busy = false;
      show();
    }
  }

  return {
    sync(ws, entries = [], tone = "orbit") {
      workspace = ws;
      calls = entries;
      show(tone);
    },
    clear() {
      calls = [];
      show();
    },
  };
}
