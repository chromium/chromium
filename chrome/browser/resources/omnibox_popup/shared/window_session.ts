// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Lets a popup page get its page handlers from the browser. A
 * page that the browser shares between browser windows removes its initial HTML
 * app tag before `customElements.define()` and connects a client when it loads.
 * The browser creates the handlers for the window that embeds the popup and
 * pushes the page's ends of their pipes: once the popup is attached to a
 * window, and again each time it moves to another one, after destroying the
 * previous handlers. Elements keep the endpoints they get when they are
 * created, so each push inserts a new app element, replacing the previous one.
 */

import {loadTimeData} from '//resources/js/load_time_data.js';

// The page's end of a pipe to a page handler.
export interface SessionRemote {
  onConnectionError: {addListener(listener: () => void): number};
}

// The page's end of a pipe from a page handler.
export interface SessionRouter {
  $: {close(): void};
}

// Wraps a session's remote so that calls waiting for a reply stop silently once
// its pipe closes or a later session replaces it.
export type WrapSessionRemote = <T extends SessionRemote>(remote: T) => T;

interface SessionState {
  ended: boolean;
}

// The browser closes the page's handler pipes when the popup leaves a window.
// Calls that wait for a reply then reject, and so do those the old app element
// makes until the next push arrives. Elements don't catch that, and the popup
// treats an unhandled rejection as a crash in development builds. Leaving the
// promise pending stops the detached caller at its `await` or `.then()` once
// this remote's pipe closed or a later session replaced it, without affecting
// rejections from other sessions or other code.
function wrapSessionRemote<T extends SessionRemote>(
    remote: T, session: SessionState): T {
  let pipeClosed = false;
  remote.onConnectionError.addListener(() => {
    pipeClosed = true;
  });
  return new Proxy(remote, {
    get(target, prop) {
      const value = Reflect.get(target, prop, target);
      if (typeof prop !== 'string' || prop in Object.prototype ||
          typeof value !== 'function') {
        return value;
      }
      return (...args: unknown[]) => {
        const result: unknown = value.apply(target, args);
        if (!(result instanceof Promise)) {
          return result;
        }
        return result.then(undefined, (error: unknown) => {
          if (pipeClosed || session.ended) {
            return new Promise(() => {});
          }
          throw error;
        });
      };
    },
  });
}

/**
 * Inserts the app element of a page that gets its page handlers from the
 * browser, and replaces it each time the browser pushes new ones.
 */
export class WindowSessionApp {
  private routers_: SessionRouter[] = [];
  private session_: SessionState|null = null;

  constructor(private readonly tagName_: string) {}

  /**
   * Makes the app use the page handlers of a new window. `setProxies()` sets
   * the browser proxies that elements read to the new endpoints, wrapping each
   * remote with `wrapRemote`, and returns the new callback routers so the next
   * session can close them.
   */
  startSession(setProxies: (wrapRemote: WrapSessionRemote) => SessionRouter[]) {
    const session: SessionState = {ended: false};
    const wrapRemote: WrapSessionRemote = remote =>
        wrapSessionRemote(remote, session);
    const oldApp = document.querySelector(this.tagName_);
    const parent = oldApp?.parentNode ?? document.body;
    const nextSibling = oldApp?.nextSibling ?? null;
    // Mark the old session ended so any late rejection from the superseded
    // session's handler (such as a `result<>` failure reply) is suppressed
    // once the next session starts.
    if (this.session_) {
      this.session_.ended = true;
    }
    // The old element removes its listeners from the routers when it
    // disconnects, so it goes before they close.
    oldApp?.remove();
    // The old remotes stay open: a call that expects no reply throws on a
    // remote that the page closed, and code of the old element that is still
    // running may make one. The browser closed their pipes.
    for (const router of this.routers_) {
      router.$.close();
    }
    this.session_ = session;
    this.routers_ = setProxies(wrapRemote);
    parent.insertBefore(document.createElement(this.tagName_), nextSibling);
  }
}

/** Whether the page gets its page handlers from the browser. */
export function usesWindowSessions(): boolean {
  return loadTimeData.getBoolean('omniboxPopupShareAcrossWindows');
}
