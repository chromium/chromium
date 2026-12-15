// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://contextual-tasks/contextual_tasks_extension/lens_chip_app.js';
import 'chrome://contextual-tasks/strings.m.js';

import {ExtensionBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_browser_proxy.js';
import type {LensChipAppElement} from 'chrome://contextual-tasks/contextual_tasks_extension/lens_chip_app.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestExtensionBrowserProxy} from './test_contextual_tasks_browser_proxy.js';

suite('LensChipTest', () => {
  let app: LensChipAppElement;
  let browserProxy: TestExtensionBrowserProxy;

  const MOCK_DATA_URI =
      'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAA' +
      'ADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==';

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.style.width = '100px';
    document.body.style.height = '100px';

    browserProxy = new TestExtensionBrowserProxy();
    ExtensionBrowserProxyImpl.setInstance(browserProxy);

    loadTimeData.overrideValues({
      lensRegionChipLabel: 'Selected image region',
      lensRegionChipDismissA11yLabel: 'Remove selected region',
    });
  });

  test('Chip renders preview when preview fetch succeeds', async () => {
    browserProxy.handler.setLensCropPreviewResult(MOCK_DATA_URI);

    app = document.createElement('lens-chip-app');
    document.body.appendChild(app);
    await microtasksFinished();

    await browserProxy.handler.whenCalled('getLensCropPreview');
    assertEquals(1, browserProxy.handler.getCallCount('getLensCropPreview'));

    assertEquals(MOCK_DATA_URI, app.getDataUriForTesting());
    const chipRoot = app.shadowRoot?.querySelector('#chipRoot');
    assertTrue(!!chipRoot);
    assertTrue(isVisible(chipRoot));

    const cropImage =
        app.shadowRoot?.querySelector<HTMLImageElement>('#cropImage');
    assertTrue(!!cropImage);
    assertTrue(isVisible(cropImage));
    assertEquals(MOCK_DATA_URI, cropImage.src);
    assertEquals('Selected image region', cropImage.alt);

    const closeButton =
        app.shadowRoot?.querySelector<HTMLElement>('#closeButton');
    assertTrue(!!closeButton);
    assertTrue(isVisible(closeButton));
    assertEquals('cr:close', closeButton.getAttribute('iron-icon'));
    assertEquals(
        'Remove selected region', closeButton.getAttribute('aria-label'));
    assertEquals('Remove selected region', closeButton.getAttribute('title'));
    assertEquals('8px', getComputedStyle(app).borderRadius);

    // The chip fills the whole test page, so on bots where the mouse pointer
    // happens to rest inside the browser window, `.chip:hover` applies and
    // reveals the close button (the opacity transition may still be in
    // flight). Only assert the resting styles while the chip is neither
    // hovered nor focused.
    const closeButtonStyle = getComputedStyle(closeButton);
    if (chipRoot.matches(':hover, :focus-within')) {
      assertEquals('auto', closeButtonStyle.pointerEvents);
    } else {
      assertEquals('0', closeButtonStyle.opacity);
      assertEquals('none', closeButtonStyle.pointerEvents);
    }
  });

  test(
      'Chip does not render preview when preview fetch returns null',
      async () => {
        browserProxy.handler.setLensCropPreviewResult(null);

        app = document.createElement('lens-chip-app');
        document.body.appendChild(app);
        await microtasksFinished();

        await browserProxy.handler.whenCalled('getLensCropPreview');
        const cropImage = app.shadowRoot?.querySelector('#cropImage');
        assertEquals(null, cropImage);
        const chipRoot = app.shadowRoot?.querySelector('#chipRoot');
        assertEquals(null, chipRoot);
      });

  test(
      'Clicking close button fires close-chip event and calls removeLensCrop',
      async () => {
        browserProxy.handler.setLensCropPreviewResult(MOCK_DATA_URI);

        app = document.createElement('lens-chip-app');
        document.body.appendChild(app);
        await microtasksFinished();

        await browserProxy.handler.whenCalled('getLensCropPreview');
        assertEquals(MOCK_DATA_URI, app.getDataUriForTesting());

        const closeButton =
            app.shadowRoot?.querySelector<HTMLElement>('#closeButton');
        assertTrue(!!closeButton);

        const closeEventPromise = eventToPromise('close-chip', app);
        closeButton.click();
        await closeEventPromise;

        await browserProxy.handler.whenCalled('removeLensCrop');
        assertEquals(1, browserProxy.handler.getCallCount('removeLensCrop'));
        assertEquals('', app.getDataUriForTesting());
      });

  test(
      'Chip updates preview when onLensCropUpdated is dispatched', async () => {
        browserProxy.handler.setLensCropPreviewResult(null);

        app = document.createElement('lens-chip-app');
        document.body.appendChild(app);
        await microtasksFinished();

        const UPDATED_DATA_URI =
            'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg' +
            '0kAAAAFElEQVR42mNk+M/wHwMDAwMDkAAAAP//DwYFBQAAAABJRU5ErkJggg==';

        browserProxy.callbackRouterRemote.onLensCropUpdated(UPDATED_DATA_URI);
        await microtasksFinished();

        assertEquals(UPDATED_DATA_URI, app.getDataUriForTesting());
        const cropImage =
            app.shadowRoot?.querySelector<HTMLImageElement>('#cropImage');
        assertTrue(!!cropImage);
        assertTrue(isVisible(cropImage));
        assertEquals(UPDATED_DATA_URI, cropImage.src);
      });

  test('Dark mode reflects attribute correctly', async () => {
    browserProxy.handler.setLensCropPreviewResult(MOCK_DATA_URI);
    app = document.createElement('lens-chip-app');
    document.body.appendChild(app);
    await browserProxy.handler.whenCalled('getLensCropPreview');
    await microtasksFinished();

    const closeButton =
        app.shadowRoot?.querySelector<HTMLElement>('#closeButton');
    assertTrue(!!closeButton);

    assertFalse(app.getDarkModeForTesting());
    assertFalse(app.hasAttribute('dark-mode'));
    assertEquals('light', getComputedStyle(app).colorScheme);
    assertEquals(
        '#0b57d0',
        getComputedStyle(closeButton)
            .getPropertyValue('--cr-icon-button-focus-outline-color')
            .trim());

    app.setDarkModeForTesting(true);
    await microtasksFinished();
    assertTrue(app.hasAttribute('dark-mode'));
    assertEquals('dark', getComputedStyle(app).colorScheme);
    assertEquals(
        '#a8c7fa',
        getComputedStyle(closeButton)
            .getPropertyValue('--cr-icon-button-focus-outline-color')
            .trim());

    app.setDarkModeForTesting(false);
    await microtasksFinished();
    assertFalse(app.hasAttribute('dark-mode'));
    assertEquals('light', getComputedStyle(app).colorScheme);
  });

  test('Initializes darkMode from cs URL query param', async () => {
    const originalUrl = window.location.href;
    let lightApp: LensChipAppElement|undefined;
    let darkApp: LensChipAppElement|undefined;
    try {
      window.history.replaceState({}, '', '?cs=0');
      lightApp = document.createElement('lens-chip-app');
      document.body.appendChild(lightApp);
      await microtasksFinished();

      assertFalse(lightApp.getDarkModeForTesting());
      assertFalse(lightApp.hasAttribute('dark-mode'));
      assertEquals('light', getComputedStyle(lightApp).colorScheme);

      window.history.replaceState({}, '', '?cs=1');
      darkApp = document.createElement('lens-chip-app');
      document.body.appendChild(darkApp);
      await microtasksFinished();

      assertTrue(darkApp.getDarkModeForTesting());
      assertTrue(darkApp.hasAttribute('dark-mode'));
      assertEquals('dark', getComputedStyle(darkApp).colorScheme);
    } finally {
      lightApp?.remove();
      darkApp?.remove();
      window.history.replaceState({}, '', originalUrl);
    }
  });

  test('RTL direction is supported on host element', async () => {
    app = document.createElement('lens-chip-app');
    document.body.appendChild(app);
    await microtasksFinished();

    app.setAttribute('dir', 'rtl');
    await microtasksFinished();
    assertEquals('rtl', app.getAttribute('dir'));

    app.setDataUriForTesting(MOCK_DATA_URI);
    await microtasksFinished();

    const closeButton =
        app.shadowRoot?.querySelector<HTMLElement>('#closeButton');
    assertTrue(!!closeButton);
    assertTrue(isVisible(closeButton));
  });

  test(
      'Forced-colors styles keep border and focus outline inside chip',
      async () => {
        browserProxy.handler.setLensCropPreviewResult(MOCK_DATA_URI);
        app = document.createElement('lens-chip-app');
        document.body.appendChild(app);
        await browserProxy.handler.whenCalled('getLensCropPreview');
        await microtasksFinished();

        const forcedColorsRules = new Map<string, CSSStyleDeclaration>();
        const largeForcedColorsRules = new Map<string, CSSStyleDeclaration>();
        let ruleIndex = 0;
        let baseRuleIndex = -1;
        let largeRuleIndex = -1;
        const collectRules = (rules: CSSRuleList) => {
          for (const rule of Array.from(rules)) {
            const currentIndex = ruleIndex++;
            if (rule instanceof CSSMediaRule) {
              const media = rule.conditionText;
              if (!media.includes('forced-colors: active')) {
                continue;
              }
              const isLargeRule = media.includes('min-width: 72px') &&
                  media.includes('min-height: 72px');
              if (isLargeRule) {
                largeRuleIndex = currentIndex;
              } else if (
                  !media.includes('min-width') &&
                  !media.includes('min-height')) {
                baseRuleIndex = currentIndex;
              } else {
                continue;
              }
              const target =
                  isLargeRule ? largeForcedColorsRules : forcedColorsRules;
              for (const child of Array.from(rule.cssRules)) {
                if (child instanceof CSSStyleRule) {
                  target.set(child.selectorText.trim(), child.style);
                }
              }
            }
          }
        };

        assertTrue(app.shadowRoot.adoptedStyleSheets.length > 0);
        for (const sheet of app.shadowRoot.adoptedStyleSheets) {
          collectRules(sheet.cssRules);
        }
        assertTrue(baseRuleIndex >= 0);
        assertTrue(largeRuleIndex > baseRuleIndex);

        const hostStyle = forcedColorsRules.get(':host');
        assertTrue(!!hostStyle);
        assertEquals('1px', hostStyle.padding);
        assertEquals('12px', hostStyle.borderRadius);

        const chipStyle = forcedColorsRules.get('.chip');
        assertTrue(!!chipStyle);
        assertEquals('2px', chipStyle.borderWidth);
        assertEquals('11px', chipStyle.borderRadius);

        const closeStyle = forcedColorsRules.get('#closeButton');
        assertTrue(!!closeStyle);
        assertEquals('none', closeStyle.borderStyle);
        assertEquals('9px', closeStyle.borderRadius);

        const closeFocusStyle =
            forcedColorsRules.get('#closeButton:focus-visible:focus');
        assertTrue(!!closeFocusStyle);
        assertEquals('2px', closeFocusStyle.outlineWidth);
        assertEquals('solid', closeFocusStyle.outlineStyle);
        assertEquals('highlight', closeFocusStyle.outlineColor.toLowerCase());
        assertEquals('-3px', closeFocusStyle.outlineOffset);

        const largeHostStyle = largeForcedColorsRules.get(':host');
        assertTrue(!!largeHostStyle);
        assertEquals('20px', largeHostStyle.borderRadius);

        const largeChipStyle = largeForcedColorsRules.get('.chip');
        assertTrue(!!largeChipStyle);
        assertEquals('19px', largeChipStyle.borderRadius);

        const largeCloseStyle = largeForcedColorsRules.get('#closeButton');
        assertTrue(!!largeCloseStyle);
        assertEquals('17px', largeCloseStyle.borderRadius);
      });

  test(
      'Renders debug UI border overlay when root attribute is set',
      async () => {
        browserProxy.handler.setLensCropPreviewResult(null);
        app = document.createElement('lens-chip-app');
        document.body.appendChild(app);
        await microtasksFinished();
        assertEquals('none', getComputedStyle(app, '::after').content);

        try {
          document.documentElement.setAttribute('debug-ui-borders', '');
          document.documentElement.style.setProperty(
              '--debug-ui-border-radius', '20px');
          const afterStyle = getComputedStyle(app, '::after');
          assertEquals('2px', afterStyle.borderTopWidth);
          assertEquals('dashed', afterStyle.borderTopStyle);
          assertEquals('rgb(255, 0, 0)', afterStyle.borderTopColor);
          assertEquals('20px', afterStyle.borderRadius);
          assertEquals('none', afterStyle.pointerEvents);
          assertEquals('fixed', afterStyle.position);
        } finally {
          document.documentElement.removeAttribute('debug-ui-borders');
          document.documentElement.style.removeProperty(
              '--debug-ui-border-radius');
        }
      });

  test(
      'Applies debug UI borders on connect when enabled and cleans up on ' +
          'disconnect',
      async () => {
        browserProxy.handler.setLensCropPreviewResult(null);
        loadTimeData.overrideValues({debugUiBordersEnabled: false});
        app = document.createElement('lens-chip-app');
        document.body.appendChild(app);
        await microtasksFinished();
        assertFalse(document.documentElement.hasAttribute('debug-ui-borders'));

        app.remove();
        loadTimeData.overrideValues({debugUiBordersEnabled: true});
        app = document.createElement('lens-chip-app');
        try {
          document.body.appendChild(app);
          await microtasksFinished();
          assertTrue(document.documentElement.hasAttribute('debug-ui-borders'));

          const afterStyle = getComputedStyle(app, '::after');
          assertEquals('2px', afterStyle.borderTopWidth);
          assertEquals('dashed', afterStyle.borderTopStyle);
          assertEquals('rgb(255, 0, 0)', afterStyle.borderTopColor);
          assertEquals('20px', afterStyle.borderRadius);
          assertEquals('none', afterStyle.pointerEvents);
          assertEquals('fixed', afterStyle.position);

          app.remove();
          assertFalse(
              document.documentElement.hasAttribute('debug-ui-borders'));
        } finally {
          app.remove();
          loadTimeData.overrideValues({debugUiBordersEnabled: false});
        }
      });

  test(
      'Debug UI borders switch border radius at 72x72 and inset clipped edges',
      async () => {
        const OriginalIntersectionObserver = window.IntersectionObserver;
        const mockState: {
          intersectionCallback: IntersectionObserverCallback|null,
        } = {
          intersectionCallback: null,
        };

        class MockIntersectionObserver {
          constructor(callback: IntersectionObserverCallback) {
            mockState.intersectionCallback = callback;
          }
          observe() {}
          unobserve() {}
          disconnect() {}
          takeRecords() {
            return [];
          }
        }

        window.IntersectionObserver =
            MockIntersectionObserver as unknown as typeof IntersectionObserver;
        loadTimeData.overrideValues({debugUiBordersEnabled: true});
        try {
          browserProxy.handler.setLensCropPreviewResult(null);
          app = document.createElement('lens-chip-app');
          document.body.appendChild(app);
          await microtasksFinished();
          assertTrue(!!mockState.intersectionCallback);

          const rootStyle = document.documentElement.style;
          const vw = window.innerWidth;
          const vh = window.innerHeight;

          // Small visible rect (< 72x72) uses borderRadius ('12px') and adds
          // +1px only to clipped edges while keeping unclipped edges at 0px.
          mockState.intersectionCallback(
              [{
                intersectionRect: new DOMRectReadOnly(3, 0, 48, 48),
              } as IntersectionObserverEntry],
              {} as IntersectionObserver);
          assertEquals(
              '12px', rootStyle.getPropertyValue('--debug-ui-border-radius'));
          assertEquals(
              '4px', rootStyle.getPropertyValue('--debug-ui-border-left'));
          assertEquals(
              '0px', rootStyle.getPropertyValue('--debug-ui-border-top'));
          assertEquals(
              `${vw - 51 + 1}px`,
              rootStyle.getPropertyValue('--debug-ui-border-right'));
          assertEquals(
              `${vh - 48 + 1}px`,
              rootStyle.getPropertyValue('--debug-ui-border-bottom'));

          // Large visible rect (>= 72x72) switches to largeBorderRadius
          // ('20px') and uses 0px inset on unclipped edges.
          mockState.intersectionCallback(
              [{
                intersectionRect: new DOMRectReadOnly(0, 0, vw, vh),
              } as IntersectionObserverEntry],
              {} as IntersectionObserver);
          assertEquals(
              '20px', rootStyle.getPropertyValue('--debug-ui-border-radius'));
          assertEquals(
              '0px', rootStyle.getPropertyValue('--debug-ui-border-left'));
          assertEquals(
              '0px', rootStyle.getPropertyValue('--debug-ui-border-top'));
          assertEquals(
              '0px', rootStyle.getPropertyValue('--debug-ui-border-right'));
          assertEquals(
              '0px', rootStyle.getPropertyValue('--debug-ui-border-bottom'));

          app.remove();
          assertFalse(
              document.documentElement.hasAttribute('debug-ui-borders'));
          assertEquals(
              '', rootStyle.getPropertyValue('--debug-ui-border-radius'));
        } finally {
          app?.remove();
          loadTimeData.overrideValues({debugUiBordersEnabled: false});
          window.IntersectionObserver = OriginalIntersectionObserver;
        }
      });
});
