import { flushSync, mount, unmount } from "svelte";
import EmojiPicker from "./EmojiPicker.svelte";

export function mountEmojiPicker(target, local, pick) {
  const component = flushSync(() => mount(EmojiPicker, { target, props: { local, pick } }));
  target.querySelector("input[type=search]").focus({ preventScroll: true });
  return () => unmount(component);
}
