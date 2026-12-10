import { flushSync, mount, unmount } from "svelte";
import Recorder from "./Recorder.svelte";

export function recordClip(target, options) {
  const component = flushSync(() => mount(Recorder, { target, props: options }));
  return () => unmount(component);
}
