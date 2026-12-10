import { mount, unmount } from 'svelte';
import TimelinePage from './TimelinePage.svelte';
import ReactionPeople from './ReactionPeople.svelte';

async function read(url, signal) {
  const request = new URL(url, location.origin);
  request.searchParams.set('format', 'json');
  const response = await fetch(request, { signal, headers: { Accept: 'application/json' } });
  if (!response.ok) {
    const body = await response.json().catch(() => ({}));
    const error = new Error(body.error || 'Conversation unavailable.');
    error.status = response.status;
    throw error;
  }
  return response.json();
}

// The scrolling window moves individual rows between pages. Take a static
// snapshot and release Svelte's effects before handing those rows to it.
// Message actions are delegated by the workspace, including in call chat.
function snapshot(component, props) {
  const target = document.createDocumentFragment();
  const instance = mount(component, { target, props });
  const content = target.cloneNode(true);
  unmount(instance);
  return content;
}

export async function timelineFragment(url, signal) {
  const params = new URL(url, location.origin).searchParams;
  const page = await read(url, signal);
  return snapshot(TimelinePage, {
    page,
    thread: Boolean(Number(params.get('thread'))),
    showEmpty: !Number(params.get('before')) && !Number(params.get('after')),
  });
}

export async function reactionFragment(url, signal) {
  const page = await read(url, signal);
  return snapshot(ReactionPeople, { page });
}
