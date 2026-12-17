// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Connects a classic or full popup page to the page handlers
 * that the browser pushes. See `window_session.ts`.
 */

import {SearchboxBrowserProxy} from '//resources/cr_components/searchbox/searchbox_browser_proxy.js';
import {PageCallbackRouter as SearchboxPageCallbackRouter} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {PageHandlerRemote as SearchboxPageHandlerRemote, PagePendingReceiver as SearchboxPagePendingReceiver} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';

import {browserProxyFactory, PageCallbackRouter, PageHandlerFactory, WindowSessionClientReceiver} from './omnibox_popup.mojom-webui.js';
import type {PageHandlerRemote, PagePendingReceiver, WindowSessionClientInterface} from './omnibox_popup.mojom-webui.js';
import {usesWindowSessions, WindowSessionApp} from './window_session.js';

// Sets the browser proxies of a classic or full popup page, `searchbox.mojom`
// and `omnibox_popup.mojom`, to the endpoints that the browser pushes.
class OmniboxPopupWindowSessionClient implements WindowSessionClientInterface {
  constructor(private readonly app_: WindowSessionApp) {}

  bindWindowSession(
      searchboxHandler: SearchboxPageHandlerRemote,
      searchboxPage: SearchboxPagePendingReceiver,
      popupHandler: PageHandlerRemote,
      popupPage: PagePendingReceiver): Promise<void> {
    this.app_.startSession(wrapRemote => {
      const searchboxCallbackRouter = new SearchboxPageCallbackRouter();
      searchboxCallbackRouter.$.bindHandle(searchboxPage.handle);
      SearchboxBrowserProxy.setInstance({
        handler: wrapRemote(searchboxHandler),
        callbackRouter: searchboxCallbackRouter,
      });
      const callbackRouter = new PageCallbackRouter();
      callbackRouter.$.bindHandle(popupPage.handle);
      browserProxyFactory.setInstance(
          {handler: wrapRemote(popupHandler), callbackRouter});
      return [searchboxCallbackRouter, callbackRouter];
    });
    return Promise.resolve();
  }
}

/**
 * Connects a classic or full popup page to window sessions if enabled, removing
 * the initial `tagName` tag from the HTML so `customElements.define()` does not
 * upgrade it before the browser pushes the first handlers. Does nothing without
 * window sessions.
 */
export function connectOmniboxPopupWindowSessions(tagName: string) {
  if (!usesWindowSessions()) {
    return;
  }
  // `startSession()` inserts the first element once handlers arrive.
  document.querySelector(tagName)?.remove();
  // The receiver needs no reference: the watcher of its pipe keeps it alive
  // while the pipe is open.
  const receiver = new WindowSessionClientReceiver(
      new OmniboxPopupWindowSessionClient(new WindowSessionApp(tagName)));
  PageHandlerFactory.getRemote().connectWindowSessionClient(
      receiver.$.bindNewPipeAndPassRemote());
}
