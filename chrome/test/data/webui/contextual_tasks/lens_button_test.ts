// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://contextual-tasks/contextual_tasks_extension/lens_button_app.js';
import 'chrome://contextual-tasks/strings.m.js';

import {ExtensionBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_browser_proxy.js';
import type {LensButtonAppElement} from 'chrome://contextual-tasks/contextual_tasks_extension/lens_button_app.js';
import {PageHandlerRemote as ComposeboxPageHandlerRemote} from 'chrome://resources/cr_components/composebox/composebox.mojom-webui.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestExtensionBrowserProxy} from './test_contextual_tasks_browser_proxy.js';

suite('LensButtonTest', () => {
  let app: LensButtonAppElement;
  let browserProxy: TestExtensionBrowserProxy;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    browserProxy = new TestExtensionBrowserProxy();
    ExtensionBrowserProxyImpl.setInstance(browserProxy);

    loadTimeData.overrideValues({
      lensSearchButtonLabel: 'Search with Google Lens',
    });

    app = document.createElement('lens-button-app');
    document.body.appendChild(app);
    await microtasksFinished();
  });

  test('Button renders and is visible', () => {
    assertTrue(isVisible(app));
    const button = app.$.lensButton;
    assertTrue(isVisible(button));
    assertEquals('Search with Google Lens', button.getAttribute('aria-label'));
    assertEquals('Search with Google Lens', button.getAttribute('title'));
    assertEquals(
        'url(chrome://resources/cr_components/searchbox/icons/camera.svg)',
        getComputedStyle(button).getPropertyValue('--cr-icon-image').trim());
  });

  test('Host omits hover background layer', () => {
    assertEquals('rgba(0, 0, 0, 0)', getComputedStyle(app).backgroundColor);
    assertEquals('0px', getComputedStyle(app).borderRadius);
    assertEquals('50%', getComputedStyle(app.$.lensButton).borderRadius);

    const checkRules = (rules: CSSRuleList) => {
      for (const rule of Array.from(rules)) {
        if (rule instanceof CSSStyleRule) {
          for (const selector of rule.selectorText.split(',')) {
            const trimmed = selector.trim();
            if (trimmed.startsWith(':host') && !/[\s>~+]/.test(trimmed)) {
              assertFalse(
                  trimmed.includes(':hover'),
                  `Unexpected host hover rule: ${trimmed}`);
              assertEquals(
                  '', rule.style.backgroundColor,
                  `Unexpected host background-color in rule: ${trimmed}`);
              assertEquals(
                  '', rule.style.background,
                  `Unexpected host background in rule: ${trimmed}`);
            }
          }
        } else if (rule instanceof CSSGroupingRule) {
          checkRules(rule.cssRules);
        }
      }
    };

    assertTrue(app.shadowRoot.adoptedStyleSheets.length > 0);
    for (const sheet of app.shadowRoot.adoptedStyleSheets) {
      checkRules(sheet.cssRules);
    }
  });

  test('Supports active and disabled states', async () => {
    const button = app.$.lensButton;
    assertFalse(app.active);
    assertFalse(button.hasAttribute('active'));

    app.active = true;
    await microtasksFinished();
    assertTrue(app.hasAttribute('active'));
    assertTrue(button.hasAttribute('active'));

    assertFalse(app.disabled);
    assertFalse(button.disabled);

    app.disabled = true;
    await microtasksFinished();
    assertTrue(app.hasAttribute('disabled'));
    assertTrue(button.disabled);
    assertEquals('1', getComputedStyle(app).opacity);
  });

  test('Handles missing label gracefully', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    loadTimeData.overrideValues({
      lensSearchButtonLabel: '',
    });

    const testApp = document.createElement('lens-button-app');
    document.body.appendChild(testApp);
    await microtasksFinished();

    const button = testApp.$.lensButton;
    assertEquals('', button.getAttribute('aria-label'));
    assertEquals('', button.getAttribute('title'));
  });

  test('Click triggers handleLensButtonClick', async () => {
    const mockHandler = TestMock.fromClass(ComposeboxPageHandlerRemote);
    app.setPageHandlerForTesting(mockHandler);

    app.$.lensButton.click();
    await mockHandler.whenCalled('handleLensButtonClick');
    assertEquals(1, mockHandler.getCallCount('handleLensButtonClick'));
  });

  test('Mousedown prevents default', () => {
    const event = new MouseEvent('mousedown', {cancelable: true});
    app.$.lensButton.dispatchEvent(event);
    assertTrue(event.defaultPrevented);
  });

  test(
      'Click on disabled button does not trigger handleLensButtonClick', () => {
        const mockHandler = TestMock.fromClass(ComposeboxPageHandlerRemote);
        app.setPageHandlerForTesting(mockHandler);

        app.disabled = true;
        app.$.lensButton.click();
        assertEquals(0, mockHandler.getCallCount('handleLensButtonClick'));
      });

  test(
      'Click triggers handleLensButtonClick without local toggle', async () => {
        const mockHandler = TestMock.fromClass(ComposeboxPageHandlerRemote);
        app.setPageHandlerForTesting(mockHandler);

        assertFalse(app.active);
        assertFalse(app.$.lensButton.hasAttribute('active'));
        assertEquals('false', app.$.lensButton.getAttribute('aria-pressed'));

        app.$.lensButton.click();
        await mockHandler.whenCalled('handleLensButtonClick');
        assertEquals(1, mockHandler.getCallCount('handleLensButtonClick'));

        // State is controlled by Mojo IPC from browser, not local click toggle.
        assertFalse(app.active);
        assertFalse(app.$.lensButton.hasAttribute('active'));
        assertEquals('false', app.$.lensButton.getAttribute('aria-pressed'));
      });

  test('Mojo onLensOverlayStateChanged synchronizes active state', async () => {
    assertFalse(app.active);
    assertFalse(app.$.lensButton.hasAttribute('active'));
    assertEquals('false', app.$.lensButton.getAttribute('aria-pressed'));

    browserProxy.callbackRouterRemote.onLensOverlayStateChanged(true);
    await microtasksFinished();
    assertTrue(app.active);
    assertTrue(app.$.lensButton.hasAttribute('active'));
    assertEquals('true', app.$.lensButton.getAttribute('aria-pressed'));

    browserProxy.callbackRouterRemote.onLensOverlayStateChanged(false);
    await microtasksFinished();
    assertFalse(app.active);
    assertFalse(app.$.lensButton.hasAttribute('active'));
    assertEquals('false', app.$.lensButton.getAttribute('aria-pressed'));
  });

  test('Disconnected element cleans up listeners', async () => {
    app.remove();
    await microtasksFinished();

    browserProxy.callbackRouterRemote.onLensOverlayStateChanged(true);
    await microtasksFinished();
    assertFalse(app.active);
  });

  test('Dark mode reflects attribute correctly', async () => {
    const probe = document.createElement('div');
    probe.style.backgroundColor =
        'var(--cr-icon-button-active-background-color)';
    app.$.lensButton.shadowRoot.appendChild(probe);

    assertFalse(app.darkMode);
    assertFalse(app.hasAttribute('dark-mode'));
    assertEquals('light', getComputedStyle(app).colorScheme);
    assertEquals(
        'rgba(31, 31, 31, 0.12)', getComputedStyle(probe).backgroundColor);

    app.darkMode = true;
    await microtasksFinished();
    assertTrue(app.hasAttribute('dark-mode'));
    assertEquals('dark', getComputedStyle(app).colorScheme);
    assertEquals(
        'rgba(227, 227, 227, 0.12)', getComputedStyle(probe).backgroundColor);

    app.darkMode = false;
    await microtasksFinished();
    assertFalse(app.hasAttribute('dark-mode'));
    assertEquals('light', getComputedStyle(app).colorScheme);
  });

  test('Focus outline color uses #336ef3 in light and dark modes', async () => {
    const probe = document.createElement('div');
    probe.style.outlineColor = 'var(--cr-icon-button-focus-outline-color)';
    app.$.lensButton.shadowRoot.appendChild(probe);

    assertFalse(app.darkMode);
    assertEquals('rgb(51, 110, 243)', getComputedStyle(probe).outlineColor);

    app.darkMode = true;
    await microtasksFinished();
    assertTrue(app.hasAttribute('dark-mode'));
    assertEquals('rgb(51, 110, 243)', getComputedStyle(probe).outlineColor);
  });

  test('Initializes darkMode from cs=1 URL query param', async () => {
    const originalUrl = window.location.href;
    let lightApp;
    let darkApp;
    try {
      window.history.replaceState({}, '', '?cs=0');
      lightApp = document.createElement('lens-button-app');
      document.body.appendChild(lightApp);
      await microtasksFinished();

      assertFalse(lightApp.darkMode);
      assertFalse(lightApp.hasAttribute('dark-mode'));
      assertEquals('light', getComputedStyle(lightApp).colorScheme);

      window.history.replaceState({}, '', '?cs=1');
      darkApp = document.createElement('lens-button-app');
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

  test('Renders debug UI border overlay when root attribute is set', () => {
    assertEquals('none', getComputedStyle(app, '::after').content);

    try {
      document.documentElement.setAttribute('debug-ui-borders', '');
      document.documentElement.style.setProperty(
          '--debug-ui-border-radius', '50%');
      document.documentElement.style.setProperty(
          '--debug-ui-border-top', '4px');
      const afterStyle = getComputedStyle(app, '::after');
      assertEquals('2px', afterStyle.borderTopWidth);
      assertEquals('dashed', afterStyle.borderTopStyle);
      assertEquals('rgb(255, 0, 0)', afterStyle.borderTopColor);
      assertEquals('50%', afterStyle.borderRadius);
      assertEquals('4px', afterStyle.top);
      assertEquals('none', afterStyle.pointerEvents);
      assertEquals('fixed', afterStyle.position);
    } finally {
      document.documentElement.removeAttribute('debug-ui-borders');
      document.documentElement.style.removeProperty('--debug-ui-border-radius');
      document.documentElement.style.removeProperty('--debug-ui-border-top');
    }
  });

  test(
      'Applies debug UI borders on connect when enabled and cleans up on ' +
          'disconnect',
      async () => {
        await microtasksFinished();
        assertFalse(document.documentElement.hasAttribute('debug-ui-borders'));

        app.remove();
        loadTimeData.overrideValues({debugUiBordersEnabled: true});
        const enabledApp = document.createElement('lens-button-app');
        try {
          document.body.appendChild(enabledApp);
          await microtasksFinished();
          assertTrue(document.documentElement.hasAttribute('debug-ui-borders'));

          const afterStyle = getComputedStyle(enabledApp, '::after');
          assertEquals('2px', afterStyle.borderTopWidth);
          assertEquals('dashed', afterStyle.borderTopStyle);
          assertEquals('rgb(255, 0, 0)', afterStyle.borderTopColor);
          assertEquals('50%', afterStyle.borderRadius);
          assertEquals('none', afterStyle.pointerEvents);
          assertEquals('fixed', afterStyle.position);

          enabledApp.remove();
          assertFalse(
              document.documentElement.hasAttribute('debug-ui-borders'));
          assertEquals(
              '',
              document.documentElement.style.getPropertyValue(
                  '--debug-ui-border-radius'));
        } finally {
          enabledApp.remove();
          loadTimeData.overrideValues({debugUiBordersEnabled: false});
        }
      });

  test(
      'Debug UI borders apply circular symmetric inset, handle resize, and ' +
          'clean up observers and settle timer',
      async () => {
        app.remove();
        const OriginalIntersectionObserver = window.IntersectionObserver;
        const OriginalResizeObserver = window.ResizeObserver;
        const originalSetTimeout = window.setTimeout.bind(window);
        const originalClearTimeout = window.clearTimeout.bind(window);

        const mockState: {
          intersectionCallback: IntersectionObserverCallback|null,
          resizeCallback: ResizeObserverCallback|null,
        } = {
          intersectionCallback: null,
          resizeCallback: null,
        };
        let observeCount = 0;
        let unobserveCount = 0;
        let ioDisconnected = false;
        let roDisconnected = false;
        let nextFakeTimerId = 9000;
        const scheduledDelayedTimerIds: number[] = [];
        const scheduledDelayedCallbacks = new Map<number, () => void>();
        const clearedDelayedTimerIds: number[] = [];

        class MockIntersectionObserver {
          constructor(callback: IntersectionObserverCallback) {
            mockState.intersectionCallback = callback;
          }
          observe() {
            observeCount++;
          }
          unobserve() {
            unobserveCount++;
          }
          disconnect() {
            ioDisconnected = true;
          }
          takeRecords() {
            return [];
          }
        }

        class MockResizeObserver {
          constructor(callback: ResizeObserverCallback) {
            mockState.resizeCallback = callback;
          }
          observe() {}
          unobserve() {}
          disconnect() {
            roDisconnected = true;
          }
        }

        window.IntersectionObserver =
            MockIntersectionObserver as unknown as typeof IntersectionObserver;
        window.ResizeObserver =
            MockResizeObserver as unknown as typeof ResizeObserver;
        // Intercept delayed timers (400ms settle remeasure) so slow bots never
        // race with microtasksFinished() (0ms) and clearTimeout is verified.
        window.setTimeout =
            ((handler: TimerHandler, timeout?: number,
              ...args: unknown[]): number => {
              if ((timeout ?? 0) > 0) {
                const id = ++nextFakeTimerId;
                scheduledDelayedTimerIds.push(id);
                if (typeof handler === 'function') {
                  scheduledDelayedCallbacks.set(id, () => handler(...args));
                }
                return id;
              }
              return originalSetTimeout(handler, timeout, ...args);
            }) as unknown as typeof window.setTimeout;
        window.clearTimeout =
            ((id?: number) => {
              if (id !== undefined && scheduledDelayedTimerIds.includes(id)) {
                clearedDelayedTimerIds.push(id);
                return;
              }
              originalClearTimeout(id);
            }) as typeof window.clearTimeout;

        loadTimeData.overrideValues({debugUiBordersEnabled: true});
        const enabledApp = document.createElement('lens-button-app');
        try {
          document.body.appendChild(enabledApp);
          await microtasksFinished();
          assertTrue(!!mockState.intersectionCallback);
          assertTrue(!!mockState.resizeCallback);
          assertEquals(1, observeCount);
          assertEquals(1, scheduledDelayedTimerIds.length);

          const rootStyle = document.documentElement.style;
          const vw = window.innerWidth;
          const vh = window.innerHeight;
          const emitIntersection = (rect: DOMRectReadOnly) => {
            mockState.intersectionCallback!
                ([{intersectionRect: rect} as IntersectionObserverEntry],
                 {} as IntersectionObserver);
          };

          // Zero-size intersection rect is ignored.
          emitIntersection(new DOMRectReadOnly(0, 0, 0, 0));
          assertEquals('', rootStyle.getPropertyValue('--debug-ui-border-top'));

          // Clipped circular frame applies symmetric maxClip + 0.5px inset.
          emitIntersection(new DOMRectReadOnly(4, 2, vw - 4, vh - 2));
          assertEquals(
              '4.5px', rootStyle.getPropertyValue('--debug-ui-border-top'));
          assertEquals(
              '4.5px', rootStyle.getPropertyValue('--debug-ui-border-right'));
          assertEquals(
              '4.5px', rootStyle.getPropertyValue('--debug-ui-border-bottom'));
          assertEquals(
              '4.5px', rootStyle.getPropertyValue('--debug-ui-border-left'));

          // Partially offscreen circular frame (symmetricInset * 2 >= min(vw,
          // vh)) falls back to per-edge +1px inset so the border box does not
          // collapse.
          const halfVh = Math.ceil(vh / 2);
          emitIntersection(new DOMRectReadOnly(0, halfVh, vw, vh - halfVh));
          assertEquals(
              `${halfVh + 1}px`,
              rootStyle.getPropertyValue('--debug-ui-border-top'));
          assertEquals(
              '0px', rootStyle.getPropertyValue('--debug-ui-border-right'));
          assertEquals(
              '0px', rootStyle.getPropertyValue('--debug-ui-border-bottom'));
          assertEquals(
              '0px', rootStyle.getPropertyValue('--debug-ui-border-left'));

          // Unclipped circular frame uses 0px inset on all sides.
          emitIntersection(new DOMRectReadOnly(0, 0, vw, vh));
          assertEquals(
              '0px', rootStyle.getPropertyValue('--debug-ui-border-top'));
          assertEquals(
              '0px', rootStyle.getPropertyValue('--debug-ui-border-left'));

          // Both ResizeObserver and window resize trigger remeasure.
          mockState.resizeCallback([], {} as ResizeObserver);
          assertEquals(1, unobserveCount);
          assertEquals(2, observeCount);

          window.dispatchEvent(new Event('resize'));
          assertEquals(2, unobserveCount);
          assertEquals(3, observeCount);

          // Disconnecting tears down observers, cancels the settle timer, and
          // clears inline CSS variables.
          enabledApp.remove();
          assertFalse(
              document.documentElement.hasAttribute('debug-ui-borders'));
          assertTrue(ioDisconnected);
          assertTrue(roDisconnected);
          assertTrue(
              clearedDelayedTimerIds.includes(scheduledDelayedTimerIds[0]!));
          assertEquals('', rootStyle.getPropertyValue('--debug-ui-border-top'));
          assertEquals(
              '', rootStyle.getPropertyValue('--debug-ui-border-radius'));

          // Window resize after disconnect no longer remeasures.
          window.dispatchEvent(new Event('resize'));
          assertEquals(2, unobserveCount);

          // Firing the settle timer remeasures once and resets settleTimerId so
          // disconnect does not call clearTimeout on the already-fired timer.
          const settledApp = document.createElement('lens-button-app');
          try {
            document.body.appendChild(settledApp);
            await microtasksFinished();
            assertEquals(2, scheduledDelayedTimerIds.length);
            const secondTimerId = scheduledDelayedTimerIds[1]!;
            const observeBeforeSettle = observeCount;
            const unobserveBeforeSettle = unobserveCount;

            scheduledDelayedCallbacks.get(secondTimerId)!();
            assertEquals(unobserveBeforeSettle + 1, unobserveCount);
            assertEquals(observeBeforeSettle + 1, observeCount);

            settledApp.remove();
            assertFalse(clearedDelayedTimerIds.includes(secondTimerId));
          } finally {
            settledApp.remove();
          }
        } finally {
          enabledApp.remove();
          loadTimeData.overrideValues({debugUiBordersEnabled: false});
          window.IntersectionObserver = OriginalIntersectionObserver;
          window.ResizeObserver = OriginalResizeObserver;
          window.setTimeout = originalSetTimeout;
          window.clearTimeout = originalClearTimeout;
        }
      });
});
