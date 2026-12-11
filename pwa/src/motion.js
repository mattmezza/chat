// Keep a closing surface painted until its CSS transition releases it.
export function afterExit(node, cleanup) {
  const exit = node.getAnimations().find((animation) => animation.transitionProperty === "display");
  if (exit) void exit.finished.then(cleanup, cleanup);
  else cleanup();
}
