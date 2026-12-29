// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://contextual-tasks/contextual_tasks_extension/context_library.js';
import 'chrome://contextual-tasks/strings.m.js';

import {ExtensionBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_browser_proxy.js';
import {setComposeboxProxyForTesting} from 'chrome://contextual-tasks/contextual_tasks_extension/context_library.js';
import type {ContextLibraryElement} from 'chrome://contextual-tasks/contextual_tasks_extension/context_library.js';
import {PageHandlerRemote as ComposeboxPageHandlerRemote} from 'chrome://resources/cr_components/composebox/composebox.mojom-webui.js';
import {ComposeboxProxyImpl} from 'chrome://resources/cr_components/composebox/composebox_proxy.js';
import {getFaviconForPageURL, getUrlForCss} from 'chrome://resources/js/icon.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {TrackedElementManager} from 'chrome://resources/js/tracked_element/tracked_element_manager.js';
import {PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestExtensionBrowserProxy} from './test_contextual_tasks_browser_proxy.js';

function createTab(tabId: number, url: string): TabInfo {
  return {
    tabId,
    title: `Tab ${tabId}`,
    url,
    showInCurrentTabChip: false,
    showInPreviousTabChip: false,
    isLoading: false,
    recentTab: false,
    lastActive: {internalValue: 0n},
  };
}

suite('ContextLibraryTest', () => {
  let app: ContextLibraryElement;
  let browserProxy: TestExtensionBrowserProxy;
  let mockSearchboxPageHandler: TestMock<SearchboxPageHandlerRemote>&
      SearchboxPageHandlerRemote;

  // Resolves the next time the element asks the embedder to re-measure it.
  let nextRequestResize: Promise<void>;
  let resolveRequestResize: () => void;

  function iframeRequestResize() {
    nextRequestResize = new Promise<void>(resolve => {
      resolveRequestResize = resolve;
    });
  }

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    browserProxy = new TestExtensionBrowserProxy();
    ExtensionBrowserProxyImpl.setInstance(browserProxy);

    mockSearchboxPageHandler = TestMock.fromClass(SearchboxPageHandlerRemote);
    mockSearchboxPageHandler.setResultFor(
        'waitForTabFaviconLoad', Promise.resolve({faviconDataUrl: null}));
    setComposeboxProxyForTesting(new ComposeboxProxyImpl(
        TestMock.fromClass(ComposeboxPageHandlerRemote),
        mockSearchboxPageHandler, new SearchboxPageCallbackRouter()));

    iframeRequestResize();
    window.requestResize = () => {
      resolveRequestResize();
    };

    app = document.createElement('context-library');
    document.body.appendChild(app);
    await microtasksFinished();
  });

  teardown(() => {
    delete window.requestResize;
  });

  test(
      'Initializes with empty tabs if no restored tabs, ' +
          'and renders child group',
      () => {
        assertTrue(!!app);
        const faviconGroup = app.$.faviconGroup;
        assertTrue(!!faviconGroup);
        assertEquals(0, app.tabs.length);

        const items = faviconGroup.shadowRoot.querySelectorAll('.favicon-item');
        assertEquals(0, items.length);

        const moreItems = faviconGroup.shadowRoot.querySelector('#more-items');
        assertEquals(null, moreItems);
      });

  test('Renders favicon items when tabs are provided', async () => {
    const faviconGroup = app.$.faviconGroup;

    app.tabs = [
      createTab(1, 'https://www.google.com'),
      createTab(2, 'https://www.youtube.com'),
    ];
    await microtasksFinished();

    const items = faviconGroup.shadowRoot.querySelectorAll('.favicon-item');
    assertEquals(2, items.length);

    const moreItems = faviconGroup.shadowRoot.querySelector('#more-items');
    assertEquals(null, moreItems);
  });

  test(
      'Renders maximum 3 tabs with overflow badge for remaining tabs',
      async () => {
        const faviconGroup = app.$.faviconGroup;

        app.tabs = [
          createTab(1, 'https://www.google.com'),
          createTab(2, 'https://www.youtube.com'),
          createTab(3, 'https://en.wikipedia.org'),
          createTab(4, 'https://github.com'),
          createTab(5, 'https://www.chromium.org'),
        ];
        await microtasksFinished();

        const items = faviconGroup.shadowRoot.querySelectorAll('.favicon-item');
        assertEquals(3, items.length);

        const moreItems = faviconGroup.shadowRoot.querySelector('#more-items');
        assertTrue(!!moreItems);
        assertEquals('+2', moreItems.textContent.trim());
      });

  test('Triggers window.requestResize when element resizes', async () => {
    // Adding tabs grows the element, which ResizeObserver reports and the
    // element forwards to the embedder. Awaiting the call itself avoids any
    // dependency on a fixed delay.
    iframeRequestResize();
    app.tabs = [
      createTab(1, 'https://www.google.com'),
      createTab(2, 'https://www.youtube.com'),
    ];

    await nextRequestResize;
  });

  test('Forwards submittedTabIds to child favicon group', async () => {
    const submitted = new Set<number>([1, 3]);
    app.submittedTabIds = submitted;
    app.tabs = [
      createTab(1, 'https://www.google.com'),
      createTab(2, 'https://www.youtube.com'),
    ];
    await microtasksFinished();

    assertEquals(submitted, app.$.faviconGroup.submittedTabIds);
  });

  test(
      'Updates tabs and submittedTabIds when onTabContextUpdated is dispatched',
      async () => {
        const tabs = [
          createTab(10, 'https://www.google.com'),
          createTab(20, 'https://www.youtube.com'),
        ];
        browserProxy.callbackRouterRemote.onTabContextUpdated(
            tabs, [20], {active: false, visible: false});
        await browserProxy.callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertEquals(2, app.tabs.length);
        assertEquals(10, app.tabs[0]!.tabId);
        assertEquals(20, app.tabs[1]!.tabId);
        assertTrue(app.submittedTabIds.has(20));
        assertFalse(app.submittedTabIds.has(10));
        assertFalse(app.smartTabSharingActive);
        assertTrue(app.$.faviconGroup.submittedTabIds.has(20));

        const items =
            app.$.faviconGroup.shadowRoot.querySelectorAll('.favicon-item');
        assertEquals(2, items.length);
      });

  test(
      'Renders Smart Tab Sharing coin when smartTabSharingActive is true',
      async () => {
        assertEquals(null, app.shadowRoot.querySelector('#stsCoin'));
        assertFalse(app.$.faviconGroup.hidden);

        browserProxy.callbackRouterRemote.onTabContextUpdated(
            [], [], {active: true, visible: true});
        await browserProxy.callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertTrue(app.smartTabSharingActive);
        const stsCoin = app.shadowRoot.querySelector('#stsCoin');
        assertTrue(!!stsCoin);
        assertEquals(
            'composebox:screensaverAuto', stsCoin.getAttribute('icon'));
        const stsSvg = stsCoin.shadowRoot?.querySelector('svg');
        assertTrue(Boolean(stsSvg && stsSvg.querySelector('g')));
        assertTrue(app.$.faviconGroup.hidden);

        browserProxy.callbackRouterRemote.onTabContextUpdated(
            [createTab(10, 'https://www.google.com')], [],
            {active: false, visible: true});
        await browserProxy.callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertFalse(app.smartTabSharingActive);
        assertEquals(null, app.shadowRoot.querySelector('#stsCoin'));
        assertFalse(app.$.faviconGroup.hidden);
      });

  test('Stops updating after element is disconnected', async () => {
    app.remove();

    browserProxy.callbackRouterRemote.onTabContextUpdated(
        [createTab(10, 'https://www.google.com')], [10],
        {active: false, visible: false});
    await browserProxy.callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertEquals(0, app.tabs.length);
    assertEquals(0, app.submittedTabIds.size);
  });

  test(
      'Caches default ExtensionBrowserProxyImpl on window across bundles',
      () => {
        app.remove();
        delete window.__extensionBrowserProxyInstance;

        const mojoGlobal = Mojo as {bindInterface: typeof Mojo.bindInterface};
        const originalBindInterface = mojoGlobal.bindInterface;
        mojoGlobal.bindInterface = () => {};
        try {
          const secondApp = document.createElement('context-library');
          document.body.appendChild(secondApp);
          secondApp.remove();

          assertTrue(!!window.__extensionBrowserProxyInstance);
          assertEquals(
              window.__extensionBrowserProxyInstance,
              ExtensionBrowserProxyImpl.getInstance());
        } finally {
          mojoGlobal.bindInterface = originalBindInterface;
        }
      });

  test('Dark mode reflects attribute and updates border color', async () => {
    app.tabs = [
      createTab(1, 'https://www.google.com'),
      createTab(2, 'https://www.youtube.com'),
      createTab(3, 'https://en.wikipedia.org'),
      createTab(4, 'https://github.com'),
    ];
    await microtasksFinished();

    const item = app.$.faviconGroup.shadowRoot.querySelector<HTMLElement>(
        '.favicon-item');
    assertTrue(!!item);
    const moreItems =
        app.$.faviconGroup.shadowRoot.querySelector<HTMLElement>('#more-items');
    assertTrue(!!moreItems);

    assertFalse(app.darkMode);
    assertFalse(app.hasAttribute('dark-mode'));
    assertEquals('light', getComputedStyle(app).colorScheme);
    assertEquals('rgb(240, 242, 245)', getComputedStyle(item).borderColor);
    assertEquals('rgb(71, 71, 71)', getComputedStyle(moreItems).color);

    app.darkMode = true;
    await microtasksFinished();
    assertTrue(app.hasAttribute('dark-mode'));
    assertEquals('dark', getComputedStyle(app).colorScheme);
    assertEquals('rgb(78, 80, 89)', getComputedStyle(item).borderColor);
    assertEquals('rgb(199, 199, 199)', getComputedStyle(moreItems).color);

    app.darkMode = false;
    await microtasksFinished();
    assertFalse(app.hasAttribute('dark-mode'));
    assertEquals('light', getComputedStyle(app).colorScheme);
  });

  test('Initializes darkMode from cs=1 URL query param', async () => {
    const originalUrl = window.location.href;
    let lightApp;
    let darkApp;
    try {
      window.history.replaceState({}, '', '?cs=0');
      lightApp = document.createElement('context-library');
      document.body.appendChild(lightApp);
      await microtasksFinished();

      assertFalse(lightApp.darkMode);
      assertFalse(lightApp.hasAttribute('dark-mode'));
      assertEquals('light', getComputedStyle(lightApp).colorScheme);

      window.history.replaceState({}, '', '?cs=1');
      darkApp = document.createElement('context-library');
      document.body.appendChild(darkApp);
      await microtasksFinished();

      assertTrue(darkApp.darkMode);
      assertTrue(darkApp.hasAttribute('dark-mode'));
      assertEquals('dark', getComputedStyle(darkApp).colorScheme);
    } finally {
      if (lightApp && lightApp.parentNode) {
        lightApp.remove();
      }
      if (darkApp && darkApp.parentNode) {
        darkApp.remove();
      }
      window.history.replaceState({}, '', originalUrl);
    }
  });
  test(
      'Tracks and untracks faviconGroup with TrackedElementManager',
      async () => {
        const manager = TrackedElementManager.getInstance();
        assertEquals(undefined, manager.getElementFor(app.$.faviconGroup));

        app.tabs = [createTab(1, 'https://www.google.com')];
        await microtasksFinished();
        assertTrue(!!manager.getElementFor(app.$.faviconGroup));
        assertEquals(
            'kContextualTasksFaviconsElementId',
            TrackedElementManager.getElementId(app.$.faviconGroup)
                ?.nativeIdentifier);

        app.tabs = [];
        await microtasksFinished();
        assertEquals(undefined, manager.getElementFor(app.$.faviconGroup));

        app.tabs = [createTab(1, 'https://www.google.com')];
        await microtasksFinished();
        assertTrue(!!manager.getElementFor(app.$.faviconGroup));
        app.remove();
        assertEquals(undefined, manager.getElementFor(app.$.faviconGroup));

        document.body.appendChild(app);
        await microtasksFinished();
        assertTrue(!!manager.getElementFor(app.$.faviconGroup));
      });

  test(
      'Enables and disconnects subframe occlusion IntersectionObserver',
      async () => {
        app.remove();

        const OriginalIntersectionObserver = window.IntersectionObserver;
        interface RecordedObserver {
          options: IntersectionObserverInit&
              {trackVisibility?: boolean, delay?: number}|undefined;
          observedElements: Element[];
          disconnected: boolean;
        }
        const recordedObservers: RecordedObserver[] = [];

        class MockIntersectionObserver extends OriginalIntersectionObserver {
          private record_: RecordedObserver;

          constructor(
              callback: IntersectionObserverCallback,
              options?: IntersectionObserverInit) {
            super(callback, options);
            this.record_ = {
              options,
              observedElements: [],
              disconnected: false,
            };
            recordedObservers.push(this.record_);
          }

          override observe(target: Element) {
            this.record_.observedElements.push(target);
            super.observe(target);
          }

          override disconnect() {
            this.record_.disconnected = true;
            super.disconnect();
          }
        }

        window.IntersectionObserver = MockIntersectionObserver;
        try {
          document.body.appendChild(app);
          await microtasksFinished();

          const occlusionObserver = recordedObservers.find(
              observer => observer.options?.trackVisibility === true);
          assertTrue(!!occlusionObserver);
          assertEquals(null, occlusionObserver.options?.root);
          assertEquals(100, occlusionObserver.options?.delay);
          assertEquals(1, occlusionObserver.observedElements.length);
          assertEquals(
              document.documentElement, occlusionObserver.observedElements[0]);
          assertFalse(occlusionObserver.disconnected);

          app.remove();
          assertTrue(occlusionObserver.disconnected);
        } finally {
          window.IntersectionObserver = OriginalIntersectionObserver;
        }
      });

  test(
      'Forwards wait-for-tab-load and refreshes favicon on same-tab navigation',
      async () => {
        const liveFaviconDataUrl = 'data:image/png;base64,' +
            'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJ' +
            'AAAAC0lEQVQI12NgAAIAAAUAAeImBZsAAAAASUVORK5CYII=';
        mockSearchboxPageHandler.setResultFor(
            'waitForTabFaviconLoad',
            Promise.resolve({faviconDataUrl: liveFaviconDataUrl}));

        let bubbledEvents = 0;
        const bodyListener = () => {
          bubbledEvents++;
        };
        document.body.addEventListener('wait-for-tab-load', bodyListener);

        try {
          const dogTab = createTab(7, 'https://en.wikipedia.org/wiki/Dog');
          dogTab.isLoading = true;
          app.tabs = [dogTab];
          await microtasksFinished();

          const requestedTabId = await mockSearchboxPageHandler.whenCalled(
              'waitForTabFaviconLoad');
          assertEquals(7, requestedTabId);
          assertEquals(0, bubbledEvents);
          await microtasksFinished();

          const item = app.$.faviconGroup.shadowRoot.querySelector<HTMLElement>(
              '.favicon-item');
          assertTrue(!!item);
          assertEquals(
              getUrlForCss(liveFaviconDataUrl),
              item.style.getPropertyValue('--favicon-image').trim());

          // Navigating the same tab (tabId 7) to a new URL whose favicon
          // request returns null or rejects must immediately drop the previous
          // page's favicon and fall back to getFaviconForPageURL().
          mockSearchboxPageHandler.resetResolver('waitForTabFaviconLoad');
          mockSearchboxPageHandler.setResultFor(
              'waitForTabFaviconLoad',
              Promise.reject(new Error('No live favicon')));
          const nextUrl = 'https://example.com/next';
          app.tabs = [createTab(7, nextUrl)];
          await microtasksFinished();

          assertEquals(
              7,
              await mockSearchboxPageHandler.whenCalled(
                  'waitForTabFaviconLoad'));
          await microtasksFinished();

          const updatedItem =
              app.$.faviconGroup.shadowRoot.querySelector<HTMLElement>(
                  '.favicon-item');
          assertTrue(!!updatedItem);
          assertEquals(
              getFaviconForPageURL(nextUrl, false),
              updatedItem.style.getPropertyValue('--favicon-image').trim());
        } finally {
          document.body.removeEventListener('wait-for-tab-load', bodyListener);
        }
      });

  test('Ignores wait-for-tab-load completion after disconnect', async () => {
    const liveFaviconDataUrl =
        'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJ' +
        'AAAAC0lEQVQI12NgAAIAAAUAAeImBZsAAAAASUVORK5CYII=';

    for (const shouldReject of [false, true]) {
      const resolver = new PromiseResolver<{faviconDataUrl: string | null}>();
      mockSearchboxPageHandler.resetResolver('waitForTabFaviconLoad');
      mockSearchboxPageHandler.setResultFor(
          'waitForTabFaviconLoad', resolver.promise);

      const isolatedApp = document.createElement('context-library');
      document.body.appendChild(isolatedApp);
      await microtasksFinished();

      let callbackCount = 0;
      isolatedApp.$.faviconGroup.fire('wait-for-tab-load', {
        tabId: 66,
        onTabLoaded: () => {
          callbackCount++;
        },
      });
      assertEquals(
          66,
          await mockSearchboxPageHandler.whenCalled('waitForTabFaviconLoad'));
      isolatedApp.remove();

      if (shouldReject) {
        resolver.reject(new Error('disconnected'));
      } else {
        resolver.resolve({faviconDataUrl: liveFaviconDataUrl});
      }
      await microtasksFinished();
      assertEquals(0, callbackCount);
    }
  });

  test('Renders debug UI border overlay when root attribute is set', () => {
    assertEquals('none', getComputedStyle(app, '::after').content);

    try {
      document.documentElement.setAttribute('debug-ui-borders', '');
      document.documentElement.style.setProperty(
          '--debug-ui-border-radius', '9999px');
      const afterStyle = getComputedStyle(app, '::after');
      assertEquals('2px', afterStyle.borderTopWidth);
      assertEquals('dashed', afterStyle.borderTopStyle);
      assertEquals('rgb(255, 0, 0)', afterStyle.borderTopColor);
      assertEquals('9999px', afterStyle.borderRadius);
      assertEquals('none', afterStyle.pointerEvents);
      assertEquals('fixed', afterStyle.position);
    } finally {
      document.documentElement.removeAttribute('debug-ui-borders');
      document.documentElement.style.removeProperty('--debug-ui-border-radius');
    }
  });

  test(
      'Applies debug UI borders on connect when enabled and cleans up on ' +
          'disconnect',
      async () => {
        assertFalse(document.documentElement.hasAttribute('debug-ui-borders'));

        app.remove();
        loadTimeData.overrideValues({debugUiBordersEnabled: true});
        const enabledApp = document.createElement('context-library');
        const secondApp = document.createElement('context-library');
        try {
          document.body.appendChild(enabledApp);
          await microtasksFinished();
          assertTrue(document.documentElement.hasAttribute('debug-ui-borders'));

          const afterStyle = getComputedStyle(enabledApp, '::after');
          assertEquals('2px', afterStyle.borderTopWidth);
          assertEquals('dashed', afterStyle.borderTopStyle);
          assertEquals('rgb(255, 0, 0)', afterStyle.borderTopColor);
          assertEquals('9999px', afterStyle.borderRadius);
          assertEquals('none', afterStyle.pointerEvents);
          assertEquals('fixed', afterStyle.position);

          // Mounting a second element refcounts active observers: removing one
          // keeps the border active until the final element disconnects.
          document.body.appendChild(secondApp);
          await microtasksFinished();
          assertTrue(document.documentElement.hasAttribute('debug-ui-borders'));

          enabledApp.remove();
          assertTrue(document.documentElement.hasAttribute('debug-ui-borders'));

          secondApp.remove();
          assertFalse(
              document.documentElement.hasAttribute('debug-ui-borders'));
          assertEquals(
              '',
              document.documentElement.style.getPropertyValue(
                  '--debug-ui-border-radius'));
        } finally {
          enabledApp.remove();
          secondApp.remove();
          loadTimeData.overrideValues({debugUiBordersEnabled: false});
        }
      });
});
