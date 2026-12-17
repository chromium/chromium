// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {browserProxyFactory, PageHandlerCallbackRouter, PageHandlerFactory, PageHandlerFactoryCallbackRouter, PageHandlerRemote, PageRemote} from 'chrome://omnibox-popup.top-chrome/shared/omnibox_popup.mojom-webui.js';
import type {WindowSessionClientRemote} from 'chrome://omnibox-popup.top-chrome/shared/omnibox_popup.mojom-webui.js';
import {connectOmniboxPopupWindowSessions} from 'chrome://omnibox-popup.top-chrome/shared/omnibox_popup_window_session_client.js';
import {WindowSessionApp} from 'chrome://omnibox-popup.top-chrome/shared/window_session.js';
import {SearchboxBrowserProxy} from 'chrome://resources/cr_components/searchbox/searchbox_browser_proxy.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {PageHandlerCallbackRouter as SearchboxPageHandlerCallbackRouter, PageRemote as SearchboxPageRemote} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';

// Stands in for the page's end of a pipe from a page handler.
class FakeRouter {
  closed: boolean = false;

  $ = {
    close: () => {
      this.closed = true;
    },
  };
}

// Stands in for the page's end of a pipe to a page handler.
class FakeRemote {
  private listeners_: Array<() => void> = [];
  private pending_: Array<PromiseResolver<string>> = [];

  onConnectionError = {
    addListener: (listener: () => void) => {
      this.listeners_.push(listener);
      return this.listeners_.length;
    },
  };

  request(): Promise<string> {
    const resolver = new PromiseResolver<string>();
    this.pending_.push(resolver);
    return resolver.promise;
  }

  rejectAll(error: unknown) {
    const pending = this.pending_;
    this.pending_ = [];
    for (const resolver of pending) {
      resolver.reject(error);
    }
  }

  // Stands in for the browser closing the pipe.
  disconnect() {
    for (const listener of this.listeners_) {
      listener();
    }
  }
}

// A set of browser-side Mojo endpoints for one `bindWindowSession()` push.
interface FakePopupSession {
  searchboxHandlerRouter: SearchboxPageHandlerCallbackRouter;
  searchboxPageRemote: SearchboxPageRemote;
  popupHandlerRouter: PageHandlerCallbackRouter;
  popupPageRemote: PageRemote;
  pushTo(client: WindowSessionClientRemote): void;
  close(): void;
}

function createFakePopupSession(
    classification: string, hint: string): FakePopupSession {
  const searchboxHandlerRouter = new SearchboxPageHandlerCallbackRouter();
  searchboxHandlerRouter.getPageClassification.addListener(
      () => ({metricSource: classification}));
  const searchboxPageRemote = new SearchboxPageRemote();
  const popupHandlerRouter = new PageHandlerCallbackRouter();
  popupHandlerRouter.requestAimHint.addListener(() => ({hint}));
  const popupPageRemote = new PageRemote();
  return {
    searchboxHandlerRouter,
    searchboxPageRemote,
    popupHandlerRouter,
    popupPageRemote,
    pushTo(client: WindowSessionClientRemote) {
      client.bindWindowSession(
          searchboxHandlerRouter.$.bindNewPipeAndPassRemote(),
          searchboxPageRemote.$.bindNewPipeAndPassReceiver(),
          popupHandlerRouter.$.bindNewPipeAndPassRemote(),
          popupPageRemote.$.bindNewPipeAndPassReceiver());
    },
    close() {
      searchboxHandlerRouter.$.close();
      searchboxPageRemote.$.close();
      popupHandlerRouter.$.close();
      popupPageRemote.$.close();
    },
  };
}

suite('WindowSessionTest', function() {
  const TAG = 'test-session-app';

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  test('FirstSessionInsertsAppAfterSettingProxies', () => {
    const app = new WindowSessionApp(TAG);
    const router = new FakeRouter();
    app.startSession(wrapRemote => {
      // The element is inserted only after `setProxies()` returns.
      assertFalse(!!document.querySelector(TAG));
      wrapRemote(new FakeRemote());
      return [router];
    });

    assertFalse(router.closed);
    assertTrue(!!document.querySelector(TAG));
  });

  test('LaterSessionReplacesAppAndClosesOldRouters', () => {
    const app = new WindowSessionApp(TAG);
    const firstRouters = [new FakeRouter(), new FakeRouter()];
    app.startSession(() => firstRouters);
    const firstApp = document.querySelector(TAG);
    assertTrue(!!firstApp);
    const before = document.createElement('div');
    const after = document.createElement('div');
    firstApp.before(before);
    firstApp.after(after);

    const secondRouters = [new FakeRouter()];
    app.startSession(() => {
      // The old element and its routers are gone before the proxies change.
      assertFalse(firstApp.isConnected);
      assertTrue(firstRouters.every(router => router.closed));
      assertFalse(!!document.querySelector(TAG));
      return secondRouters;
    });

    const secondApp = document.querySelector(TAG);
    assertTrue(!!secondApp);
    assertNotEquals(firstApp, secondApp);
    assertEquals(before, secondApp.previousElementSibling);
    assertEquals(after, secondApp.nextElementSibling);
    assertFalse(secondRouters[0]!.closed);

    app.startSession(() => []);
    assertTrue(secondRouters[0]!.closed);
    assertFalse(secondApp.isConnected);
    assertEquals(1, document.querySelectorAll(TAG).length);
  });

  test('DropsClosedPipeRejectionsOnRealMojoPipe', async () => {
    const rejections: unknown[] = [];
    const onUnhandledRejection = (e: PromiseRejectionEvent) => {
      e.preventDefault();
      rejections.push(e.reason);
    };
    window.addEventListener('unhandledrejection', onUnhandledRejection);
    const {handle0, handle1} = Mojo.createMessagePipe();
    try {
      const app = new WindowSessionApp(TAG);
      let wrapped!: PageHandlerRemote;
      app.startSession(wrapRemote => {
        wrapped = wrapRemote(new PageHandlerRemote(handle0));
        return [];
      });

      const connectionError = new PromiseResolver<void>();
      wrapped.onConnectionError.addListener(() => connectionError.resolve());

      // An in-flight call with no rejection handler stops without rejecting
      // when the browser closes its pipe.
      let inFlightResolved = false;
      wrapped.requestAimHint().then(() => {
        inFlightResolved = true;
      });

      handle1.close();
      await connectionError.promise;

      // Calls made after the pipe closed stop without rejecting, and one-way
      // calls do not throw.
      let postCloseResolved = false;
      wrapped.requestAimHint().then(() => {
        postCloseResolved = true;
      });
      wrapped.closeUI();

      await new Promise(resolve => setTimeout(resolve, 0));
      assertFalse(inFlightResolved);
      assertFalse(postCloseResolved);
      assertEquals(0, rejections.length);
    } finally {
      window.removeEventListener('unhandledrejection', onUnhandledRejection);
    }
  });

  test('RejectsOpenPipeErrorsAndIsolatesSessions', async () => {
    const app = new WindowSessionApp(TAG);
    const remote1 = new FakeRemote();
    let wrapped1!: FakeRemote;
    app.startSession(wrapRemote => {
      wrapped1 = wrapRemote(remote1);
      return [];
    });

    // While the session's pipe is open, rejections reach the caller unchanged.
    const openCall = wrapped1.request();
    remote1.rejectAll('open-error');
    let caught: unknown = null;
    try {
      await openCall;
    } catch (error) {
      caught = error;
    }
    assertEquals('open-error', caught);

    // Starting a new session suppresses rejections on the superseded session's
    // remote even before `onConnectionError`, without affecting the new one.
    const remote2 = new FakeRemote();
    let wrapped2!: FakeRemote;
    app.startSession(wrapRemote => {
      wrapped2 = wrapRemote(remote2);
      return [];
    });

    let oldCallSettled = false;
    wrapped1.request().then(
        () => {
          oldCallSettled = true;
        },
        () => {
          oldCallSettled = true;
        });
    remote1.rejectAll(new Error('superseded'));

    const session2Call = wrapped2.request();
    remote2.rejectAll('session2-error');
    caught = null;
    try {
      await session2Call;
    } catch (error) {
      caught = error;
    }
    assertEquals('session2-error', caught);

    await new Promise(resolve => setTimeout(resolve, 0));
    assertFalse(oldCallSettled);
  });

  test('LeavesInitialElementWithoutWindowSessions', () => {
    // This page loads no strings, so there are none to override or to keep.
    assertFalse(loadTimeData.isInitialized());
    loadTimeData.resetForTesting({omniboxPopupShareAcrossWindows: false});
    const htmlApp = document.createElement(TAG);
    document.body.appendChild(htmlApp);
    try {
      connectOmniboxPopupWindowSessions(TAG);
    } finally {
      loadTimeData.resetForTesting();
    }
    assertEquals(htmlApp, document.querySelector(TAG));
  });

  test('ConnectsWindowSessionClientAndUpdatesProxies', async () => {
    assertFalse(loadTimeData.isInitialized());
    loadTimeData.resetForTesting({omniboxPopupShareAcrossWindows: true});
    const htmlApp = document.createElement(TAG);
    document.body.appendChild(htmlApp);

    const factoryRouter = new PageHandlerFactoryCallbackRouter();
    const clientResolver = new PromiseResolver<WindowSessionClientRemote>();
    factoryRouter.connectWindowSessionClient.addListener(
        (client: WindowSessionClientRemote) => {
          clientResolver.resolve(client);
        });
    const interceptor =
        new MojoInterfaceInterceptor(PageHandlerFactory.$interfaceName);
    interceptor.oninterfacerequest = (e) => {
      factoryRouter.$.bindHandle(e.handle);
    };
    interceptor.start();

    const session1 = createFakePopupSession('window1', 'hint1');
    const session2 = createFakePopupSession('window2', 'hint2');
    const firstAppInserted = new PromiseResolver<Element>();
    const observer = new MutationObserver(() => {
      const el = document.querySelector(TAG);
      if (el) {
        observer.disconnect();
        firstAppInserted.resolve(el);
      }
    });
    let client: WindowSessionClientRemote|null = null;
    try {
      connectOmniboxPopupWindowSessions(TAG);
      assertFalse(htmlApp.isConnected);
      assertFalse(!!document.querySelector(TAG));

      observer.observe(document.body, {childList: true});
      client = await clientResolver.promise;
      session1.pushTo(client);
      const firstApp = await firstAppInserted.promise;
      assertNotEquals(htmlApp, firstApp);

      // Both browser proxies use the first session's endpoints.
      assertEquals(
          'window1',
          (await SearchboxBrowserProxy.getInstance()
               .handler.getPageClassification())
              .metricSource);
      assertEquals(
          'hint1',
          (await browserProxyFactory.getInstance().handler.requestAimHint())
              .hint);
      const searchboxText1 = new PromiseResolver<string>();
      SearchboxBrowserProxy.getInstance()
          .callbackRouter.setInputText.addListener(
              (text: string) => searchboxText1.resolve(text));
      session1.searchboxPageRemote.setInputText('from-window1');
      assertEquals('from-window1', await searchboxText1.promise);

      const popupShown1 = new PromiseResolver<void>();
      browserProxyFactory.getInstance().callbackRouter.onShow.addListener(
          () => popupShown1.resolve());
      session1.popupPageRemote.onShow();
      await popupShown1.promise;

      // Pushing a second session replaces the app element, closes the first
      // session's routers, and switches both proxies to the new endpoints.
      const searchboxPage1Closed = new PromiseResolver<void>();
      session1.searchboxPageRemote.onConnectionError.addListener(
          () => searchboxPage1Closed.resolve());
      const popupPage1Closed = new PromiseResolver<void>();
      session1.popupPageRemote.onConnectionError.addListener(
          () => popupPage1Closed.resolve());

      session2.pushTo(client);
      await Promise.all(
          [searchboxPage1Closed.promise, popupPage1Closed.promise]);

      const secondApp = document.querySelector(TAG);
      assertTrue(!!secondApp);
      assertNotEquals(firstApp, secondApp);

      assertEquals(
          'window2',
          (await SearchboxBrowserProxy.getInstance()
               .handler.getPageClassification())
              .metricSource);
      assertEquals(
          'hint2',
          (await browserProxyFactory.getInstance().handler.requestAimHint())
              .hint);
      const searchboxText2 = new PromiseResolver<string>();
      SearchboxBrowserProxy.getInstance()
          .callbackRouter.setInputText.addListener(
              (text: string) => searchboxText2.resolve(text));
      session2.searchboxPageRemote.setInputText('from-window2');
      assertEquals('from-window2', await searchboxText2.promise);

      const popupShown2 = new PromiseResolver<void>();
      browserProxyFactory.getInstance().callbackRouter.onShow.addListener(
          () => popupShown2.resolve());
      session2.popupPageRemote.onShow();
      await popupShown2.promise;
    } finally {
      observer.disconnect();
      interceptor.stop();
      factoryRouter.$.close();
      client?.$.close();
      session1.close();
      session2.close();
      loadTimeData.resetForTesting();
    }
  });
});
