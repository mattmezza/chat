import { flushSync, mount, unmount } from "svelte";
import EmojiPicker from "./EmojiPicker.svelte";

export const categories = [
  ["Recent", "🕘"], ["Smileys & Emotion", "😀"], ["People & Body", "👋"],
  ["Animals & Nature", "🌿"], ["Food & Drink", "🍎"], ["Travel & Places", "🌍"],
  ["Activities", "⚽"], ["Objects", "💡"], ["Symbols", "🔣"], ["Flags", "🏳️"],
];
export const aliases = new Map([
  ["👍", "thumbsup +1 like agree approve"], ["👎", "thumbsdown -1 disagree"], ["😂", "lol joy laugh"],
  ["🤣", "rofl lol laugh"], ["❤️", "love heart"], ["🎉", "tada celebrate party confetti"], ["👏", "applause"],
  ["🙌", "hooray praise raised hands"], ["🙏", "thanks thank you pray"], ["✅", "done yes checkmark"],
  ["🔥", "fire hot"], ["🚀", "ship launch"], ["👀", "look watching"], ["💯", "100 perfect"],
  ["😄", "happy smile"], ["😊", "happy blush"], ["🤔", "thinking hmm"], ["💀", "skull dead"],
  ["💩", "poop"], ["🤝", "deal agreement handshake"], ["👋", "hi hello goodbye wave"], ["😭", "cry sad"],
]);
let catalogPromise;

export function loadCatalog() {
  return catalogPromise ??= fetch("/assets/chat/emoji-catalog.json")
    .then((response) => {
      if (!response.ok) throw Error("Emoji could not be loaded.");
      return response.json();
    })
    .catch((error) => {
      catalogPromise = undefined;
      throw error;
    });
}

export function normalize(value) {
  return value.toLowerCase().normalize("NFKD").replace(/\p{M}/gu, "").replace(/[-_:]+/gu, " ").trim();
}

export function recentEmoji(local) {
  try {
    const saved = JSON.parse(local.get("chat-emoji-recent", "[]"));
    if (Array.isArray(saved)) return saved.slice(0, 24);
  } catch {}
  return [];
}

export function mountEmojiPicker(target, local, pick) {
  const component = flushSync(() => mount(EmojiPicker, { target, props: { local, pick } }));
  target.querySelector("input[type=search]").focus({ preventScroll: true });
  return () => unmount(component);
}
