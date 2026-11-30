// "Is this API the mock server?" as a tiny external store, so any component can
// read it and the API client can set it without prop drilling.
//
// Sticky on purpose: one mock response means the data on screen is mock data
// until the page is reloaded. Nothing ever sets it back to false.
import { useSyncExternalStore } from 'react';

let isMock = false;
const listeners = new Set<() => void>();

export function markMock(): void {
  if (isMock) return;
  isMock = true;
  listeners.forEach((notify) => notify());
}

/** Tests only. */
export function resetMockFlag(): void {
  isMock = false;
  listeners.forEach((notify) => notify());
}

function subscribe(notify: () => void): () => void {
  listeners.add(notify);
  return () => listeners.delete(notify);
}

/** True once any API response has said it comes from the mock server. Server render and first paint: false. */
export function useIsMock(): boolean {
  return useSyncExternalStore(
    subscribe,
    () => isMock,
    () => false,
  );
}
