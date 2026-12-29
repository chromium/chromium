// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://contextual-tasks/contextual_tasks_extension/lens_chip_app.js';
import 'chrome://contextual-tasks/strings.m.js';

import {ExtensionBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_browser_proxy.js';
import {getAspectRatioBucket} from 'chrome://contextual-tasks/contextual_tasks_extension/lens_chip_app.js';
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
    const closeIcon = closeButton.shadowRoot?.querySelector('cr-icon') ?? null;
    assertTrue(isVisible(closeIcon));
    const closeSvg = closeIcon?.shadowRoot?.querySelector('svg');
    assertTrue(Boolean(closeSvg && closeSvg.querySelector('g')));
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

  test(
      'Defaults to full-tile close button when close_style is omitted or ' +
          'unknown',
      async () => {
        const originalUrl = window.location.href;
        let testApp: LensChipAppElement|undefined;
        try {
          for (const query of ['?cs=0', '?close_style=unknown']) {
            window.history.replaceState({}, '', query);
            browserProxy.handler.resetResolver('getLensCropPreview');
            browserProxy.handler.setLensCropPreviewResult(MOCK_DATA_URI);

            testApp = document.createElement('lens-chip-app');
            document.body.appendChild(testApp);
            await browserProxy.handler.whenCalled('getLensCropPreview');
            await microtasksFinished();

            assertEquals('', testApp.getCloseStyleForTesting(), query);
            assertTrue(testApp.getAttribute('close-style') !== 'corner', query);

            const closeButton =
                testApp.shadowRoot?.querySelector<HTMLElement>('#closeButton');
            assertTrue(!!closeButton, query);
            assertEquals('CR-ICON-BUTTON', closeButton.tagName, query);
            assertEquals(
                'cr:close', closeButton.getAttribute('iron-icon'), query);
            assertEquals(
                null, testApp.shadowRoot?.querySelector('.thumbnail'), query);
            assertEquals(
                null, testApp.shadowRoot?.querySelector('.close-badge'), query);

            testApp.remove();
            testApp = undefined;
          }
        } finally {
          testApp?.remove();
          window.history.replaceState({}, '', originalUrl);
        }
      });

  test(
      'Corner close style renders padded thumbnail and overhanging badge',
      async () => {
        const originalUrl = window.location.href;
        try {
          document.body.style.width = '90px';
          document.body.style.height = '96px';
          window.history.replaceState({}, '', '?close_style=corner');
          browserProxy.handler.setLensCropPreviewResult(MOCK_DATA_URI);

          app = document.createElement('lens-chip-app');
          document.body.appendChild(app);
          await browserProxy.handler.whenCalled('getLensCropPreview');
          await microtasksFinished();

          assertEquals('corner', app.getCloseStyleForTesting());
          assertEquals('corner', app.getAttribute('close-style'));

          const appStyle = getComputedStyle(app);
          assertEquals('0px', appStyle.borderRadius);
          assertEquals('grab', appStyle.cursor);
          assertEquals('visible', appStyle.overflow);
          assertEquals('16px', appStyle.paddingTop);
          assertEquals('10px', appStyle.paddingRight);
          assertEquals('0px', appStyle.paddingBottom);
          assertEquals('0px', appStyle.paddingLeft);

          const chipRoot =
              app.shadowRoot?.querySelector<HTMLElement>('#chipRoot');
          const thumbnail =
              app.shadowRoot?.querySelector<HTMLElement>('.thumbnail');
          const cropImage =
              thumbnail?.querySelector<HTMLImageElement>('#cropImage');
          assertTrue(!!chipRoot);
          assertTrue(!!thumbnail);
          assertTrue(!!cropImage);
          assertEquals(chipRoot, thumbnail.parentElement);
          assertEquals('visible', getComputedStyle(chipRoot).overflow);
          assertEquals('20px', getComputedStyle(thumbnail).borderRadius);
          assertEquals('grab', getComputedStyle(thumbnail).cursor);
          assertEquals('hidden', getComputedStyle(thumbnail).overflow);
          assertEquals(
              'rgba(0, 0, 0, 0.03)',
              getComputedStyle(thumbnail, '::after').backgroundColor);

          const chipRect = chipRoot.getBoundingClientRect();
          assertTrue(Math.abs(chipRect.width - 80) < 1);
          assertTrue(Math.abs(chipRect.height - 80) < 1);

          const closeButton =
              app.shadowRoot?.querySelector<HTMLButtonElement>('#closeButton');
          assertTrue(!!closeButton);
          assertEquals('BUTTON', closeButton.tagName);
          assertEquals('button', closeButton.type);
          assertEquals(chipRoot, closeButton.parentElement);
          assertEquals(
              'Remove selected region', closeButton.getAttribute('aria-label'));
          assertEquals(
              'Remove selected region', closeButton.getAttribute('title'));

          const closeBadge =
              closeButton.querySelector<HTMLElement>('.close-badge');
          assertTrue(!!closeBadge);
          const closeIcon =
              closeBadge.querySelector<SVGSVGElement>('svg.close-icon');
          assertTrue(!!closeIcon);
          assertEquals('0 -960 960 960', closeIcon.getAttribute('viewBox'));
          assertTrue(!!closeIcon.querySelector('path'));

          const buttonRect = closeButton.getBoundingClientRect();
          assertTrue(Math.abs(buttonRect.width - 52) < 1);
          assertTrue(Math.abs(buttonRect.height - 52) < 1);

          const badgeRect = closeBadge.getBoundingClientRect();
          assertTrue(Math.abs(badgeRect.width - 20) < 1);
          assertTrue(Math.abs(badgeRect.height - 20) < 1);
          assertTrue(Math.abs(chipRect.top - badgeRect.top - 4) < 1);
          assertTrue(Math.abs(badgeRect.right - chipRect.right - 4) < 1);

          const iconRect = closeIcon.getBoundingClientRect();
          assertTrue(Math.abs(iconRect.width - 20) < 1);
          assertTrue(Math.abs(iconRect.height - 20) < 1);

          const closeButtonStyle = getComputedStyle(closeButton);
          assertEquals('auto', closeButtonStyle.pointerEvents);
          assertEquals('pointer', closeButtonStyle.cursor);
          assertEquals('0s', closeButtonStyle.transitionDuration);
          if (chipRoot.matches(':hover, :focus-within')) {
            assertEquals('none', closeButtonStyle.clipPath);
          } else {
            assertEquals('0', closeButtonStyle.opacity);
            assertEquals('inset(16px 10px 0px 0px)', closeButtonStyle.clipPath);
          }
        } finally {
          app?.remove();
          window.history.replaceState({}, '', originalUrl);
        }
      });

  test(
      'Corner close style mirrors host padding and resting clip-path in RTL',
      async () => {
        const originalUrl = window.location.href;
        const originalDir = document.documentElement.getAttribute('dir');
        try {
          document.documentElement.setAttribute('dir', 'rtl');
          document.body.style.width = '90px';
          document.body.style.height = '96px';
          window.history.replaceState({}, '', '?close_style=corner');
          browserProxy.handler.setLensCropPreviewResult(MOCK_DATA_URI);

          app = document.createElement('lens-chip-app');
          document.body.appendChild(app);
          await browserProxy.handler.whenCalled('getLensCropPreview');
          await microtasksFinished();

          const appStyle = getComputedStyle(app);
          assertEquals('rtl', appStyle.direction);
          assertEquals('16px', appStyle.paddingTop);
          assertEquals('0px', appStyle.paddingRight);
          assertEquals('0px', appStyle.paddingBottom);
          assertEquals('10px', appStyle.paddingLeft);

          const chipRoot =
              app.shadowRoot?.querySelector<HTMLElement>('#chipRoot');
          const closeButton =
              app.shadowRoot?.querySelector<HTMLButtonElement>('#closeButton');
          const closeBadge =
              closeButton?.querySelector<HTMLElement>('.close-badge');
          assertTrue(!!chipRoot);
          assertTrue(!!closeButton);
          assertTrue(!!closeBadge);

          const chipRect = chipRoot.getBoundingClientRect();
          const badgeRect = closeBadge.getBoundingClientRect();
          assertTrue(Math.abs(chipRect.top - badgeRect.top - 4) < 1);
          assertTrue(Math.abs(chipRect.left - badgeRect.left - 4) < 1);

          const closeButtonStyle = getComputedStyle(closeButton);
          if (chipRoot.matches(':hover, :focus-within')) {
            assertEquals('none', closeButtonStyle.clipPath);
          } else {
            assertEquals('inset(16px 0px 0px 10px)', closeButtonStyle.clipPath);
          }
        } finally {
          app?.remove();
          if (originalDir === null) {
            document.documentElement.removeAttribute('dir');
          } else {
            document.documentElement.setAttribute('dir', originalDir);
          }
          window.history.replaceState({}, '', originalUrl);
        }
      });

  test('Corner close style dismisses only on close button click', async () => {
    const originalUrl = window.location.href;
    try {
      window.history.replaceState({}, '', '?close_style=corner');
      browserProxy.handler.setLensCropPreviewResult(MOCK_DATA_URI);

      app = document.createElement('lens-chip-app');
      document.body.appendChild(app);
      await browserProxy.handler.whenCalled('getLensCropPreview');
      await microtasksFinished();

      let closeChipEvents = 0;
      app.addEventListener('close-chip', () => {
        closeChipEvents++;
      });

      const thumbnail =
          app.shadowRoot?.querySelector<HTMLElement>('.thumbnail');
      const cropImage =
          app.shadowRoot?.querySelector<HTMLImageElement>('#cropImage');
      const closeButton =
          app.shadowRoot?.querySelector<HTMLButtonElement>('#closeButton');
      assertTrue(!!thumbnail);
      assertTrue(!!cropImage);
      assertTrue(!!closeButton);

      thumbnail.click();
      cropImage.click();
      await microtasksFinished();
      assertEquals(0, closeChipEvents);
      assertEquals(0, browserProxy.handler.getCallCount('removeLensCrop'));
      assertEquals(MOCK_DATA_URI, app.getDataUriForTesting());

      const closeEventPromise = eventToPromise('close-chip', app);
      closeButton.click();
      await closeEventPromise;
      await browserProxy.handler.whenCalled('removeLensCrop');

      assertEquals(1, closeChipEvents);
      assertEquals(1, browserProxy.handler.getCallCount('removeLensCrop'));
      assertEquals('', app.getDataUriForTesting());
    } finally {
      app?.remove();
      window.history.replaceState({}, '', originalUrl);
    }
  });

  test(
      'Corner close style applies verified light and dark theme tokens',
      async () => {
        const originalUrl = window.location.href;
        try {
          window.history.replaceState({}, '', '?close_style=corner&cs=0');
          browserProxy.handler.setLensCropPreviewResult(MOCK_DATA_URI);

          app = document.createElement('lens-chip-app');
          document.body.appendChild(app);
          await browserProxy.handler.whenCalled('getLensCropPreview');
          await microtasksFinished();

          const closeBadge =
              app.shadowRoot?.querySelector<HTMLElement>('.close-badge');
          assertTrue(!!closeBadge);

          assertFalse(app.getDarkModeForTesting());
          assertFalse(app.hasAttribute('dark-mode'));
          const lightBadgeStyle = getComputedStyle(closeBadge);
          assertEquals('rgb(255, 255, 255)', lightBadgeStyle.backgroundColor);
          assertEquals('rgb(86, 89, 94)', lightBadgeStyle.color);
          assertEquals(
              'rgba(60, 64, 67, 0.16) 0px 2px 6px 0px',
              lightBadgeStyle.boxShadow);
          assertEquals(
              '#336ef3',
              getComputedStyle(app)
                  .getPropertyValue('--lens-chip-focus-outline-color')
                  .trim());

          app.setDarkModeForTesting(true);
          await microtasksFinished();

          assertTrue(app.hasAttribute('dark-mode'));
          const darkBadgeStyle = getComputedStyle(closeBadge);
          assertEquals('rgb(34, 36, 42)', darkBadgeStyle.backgroundColor);
          assertEquals('rgb(230, 232, 240)', darkBadgeStyle.color);
          assertEquals(
              'rgba(23, 23, 23, 0.32) 0px 2px 6px 0px',
              darkBadgeStyle.boxShadow);
          assertEquals(
              '#336ef3',
              getComputedStyle(app)
                  .getPropertyValue('--lens-chip-focus-outline-color')
                  .trim());
        } finally {
          app?.remove();
          window.history.replaceState({}, '', originalUrl);
        }
      });

  test(
      'Corner close style defines forced-colors border, badge, and focus rules',
      async () => {
        browserProxy.handler.setLensCropPreviewResult(MOCK_DATA_URI);
        app = document.createElement('lens-chip-app');
        document.body.appendChild(app);
        await browserProxy.handler.whenCalled('getLensCropPreview');
        await microtasksFinished();

        const forcedColorsRules = new Map<string, CSSStyleDeclaration>();
        for (const sheet of app.shadowRoot.adoptedStyleSheets) {
          for (const rule of Array.from(sheet.cssRules)) {
            if (rule instanceof CSSMediaRule &&
                rule.conditionText.includes('forced-colors: active') &&
                !rule.conditionText.includes('min-width') &&
                !rule.conditionText.includes('min-height')) {
              for (const child of Array.from(rule.cssRules)) {
                if (child instanceof CSSStyleRule) {
                  forcedColorsRules.set(
                      child.selectorText.trim().replace(/'/g, '"'),
                      child.style);
                }
              }
            }
          }
        }

        const chipStyle =
            forcedColorsRules.get(':host([close-style="corner"]) .chip');
        assertTrue(!!chipStyle);
        assertEquals('none', chipStyle.borderStyle);

        const thumbnailStyle =
            forcedColorsRules.get(':host([close-style="corner"]) .thumbnail');
        assertTrue(!!thumbnailStyle);
        assertEquals('2px', thumbnailStyle.borderWidth);
        assertEquals('solid', thumbnailStyle.borderStyle);
        assertEquals('buttontext', thumbnailStyle.borderColor.toLowerCase());
        assertEquals('19px', thumbnailStyle.borderRadius);
        assertEquals('border-box', thumbnailStyle.boxSizing);
        assertEquals(
            '', thumbnailStyle.getPropertyValue('forced-color-adjust'));

        const closeFocusResetStyle = forcedColorsRules.get(
            ':host([close-style="corner"]) #closeButton:focus-visible:focus');
        assertTrue(!!closeFocusResetStyle);
        assertEquals('none', closeFocusResetStyle.outlineStyle);

        const badgeStyle =
            forcedColorsRules.get(':host([close-style="corner"]) .close-badge');
        assertTrue(!!badgeStyle);
        assertEquals('buttonface', badgeStyle.backgroundColor.toLowerCase());
        assertEquals('buttontext', badgeStyle.color.toLowerCase());
        assertEquals('1px', badgeStyle.borderWidth);
        assertEquals('solid', badgeStyle.borderStyle);
        assertEquals('buttontext', badgeStyle.borderColor.toLowerCase());
        assertEquals('', badgeStyle.getPropertyValue('forced-color-adjust'));

        const badgeFocusStyle = forcedColorsRules.get(
            ':host([close-style="corner"]) ' +
            '#closeButton:focus-visible .close-badge');
        assertTrue(!!badgeFocusStyle);
        assertEquals('2px', badgeFocusStyle.outlineWidth);
        assertEquals('solid', badgeFocusStyle.outlineStyle);
        assertEquals('highlight', badgeFocusStyle.outlineColor.toLowerCase());
        assertEquals('2px', badgeFocusStyle.outlineOffset);
      });

  function createDataUriForSize(width: number, height: number): string {
    const canvas = document.createElement('canvas');
    canvas.width = width;
    canvas.height = height;
    const context = canvas.getContext('2d');
    if (context) {
      context.fillStyle = '#4080c0';
      context.fillRect(0, 0, width, height);
    }
    return canvas.toDataURL('image/png');
  }

  function nextCropImageEvent(
      element: LensChipAppElement, eventName: 'load'|'error'): Promise<void> {
    return new Promise<void>(resolve => {
      const listener = (event: Event) => {
        if ((event.target as HTMLElement | null)?.id !== 'cropImage') {
          return;
        }
        element.shadowRoot.removeEventListener(
            eventName, listener, {capture: true});
        resolve();
      };
      element.shadowRoot.addEventListener(eventName, listener, {capture: true});
    });
  }

  test(
      'getAspectRatioBucket classifies portrait, square, and landscape', () => {
        assertEquals('portrait', getAspectRatioBucket(60, 80));
        assertEquals('portrait', getAspectRatioBucket(832, 1000));
        assertEquals('square', getAspectRatioBucket(833, 1000));
        assertEquals('square', getAspectRatioBucket(100, 100));
        assertEquals('square', getAspectRatioBucket(1167, 1000));
        assertEquals('landscape', getAspectRatioBucket(1168, 1000));
        assertEquals('landscape', getAspectRatioBucket(120, 80));
        assertEquals('square', getAspectRatioBucket(0, 100));
        assertEquals('square', getAspectRatioBucket(100, 0));
        assertEquals('square', getAspectRatioBucket(-10, 100));
      });

  test(
      'Defaults to host-sized layout when aspect_ratio is omitted or unknown',
      async () => {
        const originalUrl = window.location.href;
        const originalRequestResize = window.requestResize;
        const portraitUri = createDataUriForSize(20, 40);
        let resizeCalls = 0;
        window.requestResize = () => {
          resizeCalls++;
        };
        let testApp: LensChipAppElement|undefined;
        try {
          for (const query of ['?cs=0', '?aspect_ratio=unknown']) {
            window.history.replaceState({}, '', query);
            browserProxy.handler.resetResolver('getLensCropPreview');
            browserProxy.handler.setLensCropPreviewResult(portraitUri);

            testApp = document.createElement('lens-chip-app');
            document.body.appendChild(testApp);
            const loadPromise = nextCropImageEvent(testApp, 'load');
            await browserProxy.handler.whenCalled('getLensCropPreview');
            await loadPromise;
            await microtasksFinished();

            assertEquals('', testApp.getAspectRatioForTesting(), query);
            assertTrue(
                testApp.getAttribute('aspect-ratio') !== 'bucketed', query);
            assertFalse(
                document.documentElement.hasAttribute('aspect-ratio'), query);
            const appRect = testApp.getBoundingClientRect();
            assertTrue(Math.abs(appRect.width - 100) < 1, query);
            assertTrue(Math.abs(appRect.height - 100) < 1, query);
            assertEquals(0, resizeCalls, query);

            testApp.remove();
            testApp = undefined;
          }
        } finally {
          testApp?.remove();
          if (originalRequestResize === undefined) {
            delete window.requestResize;
          } else {
            window.requestResize = originalRequestResize;
          }
          window.history.replaceState({}, '', originalUrl);
        }
      });

  test(
      'Bucketed aspect_ratio resizes across portrait, square, and landscape ' +
          'and calls requestResize',
      async () => {
        const originalUrl = window.location.href;
        const originalRequestResize = window.requestResize;
        const portraitUri = createDataUriForSize(20, 40);
        const squareUri = createDataUriForSize(40, 40);
        const landscapeUri = createDataUriForSize(80, 40);
        let resizeCalls = 0;
        let shouldThrow = false;
        window.requestResize = () => {
          resizeCalls++;
          if (shouldThrow) {
            throw new DOMException('Not allowed', 'NotAllowedError');
          }
        };
        try {
          document.body.style.width = '200px';
          document.body.style.height = '200px';
          window.history.replaceState({}, '', '?aspect_ratio=bucketed');
          browserProxy.handler.setLensCropPreviewResult(portraitUri);

          app = document.createElement('lens-chip-app');
          document.body.appendChild(app);
          let loadPromise = nextCropImageEvent(app, 'load');
          await browserProxy.handler.whenCalled('getLensCropPreview');
          await loadPromise;
          await microtasksFinished();

          assertEquals('bucketed', app.getAspectRatioForTesting());
          assertEquals('bucketed', app.getAttribute('aspect-ratio'));
          assertEquals(
              'bucketed',
              document.documentElement.getAttribute('aspect-ratio'));
          assertEquals('portrait', app.getAspectRatioBucketForTesting());
          assertEquals('portrait', app.getAttribute('aspect-ratio-bucket'));

          let appRect = app.getBoundingClientRect();
          assertTrue(Math.abs(appRect.width - 60) < 1);
          assertTrue(Math.abs(appRect.height - 80) < 1);
          let chipRoot =
              app.shadowRoot?.querySelector<HTMLElement>('#chipRoot');
          assertTrue(!!chipRoot);
          assertEquals('16px', getComputedStyle(app).borderRadius);
          assertEquals('16px', getComputedStyle(chipRoot).borderRadius);
          assertTrue(resizeCalls > 0);

          // Update to square and verify NotAllowedError is ignored.
          const callsBeforeSquare = resizeCalls;
          shouldThrow = true;
          loadPromise = nextCropImageEvent(app, 'load');
          browserProxy.callbackRouterRemote.onLensCropUpdated(squareUri);
          await loadPromise;
          await microtasksFinished();

          assertEquals('square', app.getAspectRatioBucketForTesting());
          appRect = app.getBoundingClientRect();
          assertTrue(Math.abs(appRect.width - 80) < 1);
          assertTrue(Math.abs(appRect.height - 80) < 1);
          assertEquals('20px', getComputedStyle(app).borderRadius);
          assertEquals('20px', getComputedStyle(chipRoot).borderRadius);
          assertTrue(resizeCalls > callsBeforeSquare);

          // Update to landscape.
          const callsBeforeLandscape = resizeCalls;
          shouldThrow = false;
          loadPromise = nextCropImageEvent(app, 'load');
          browserProxy.callbackRouterRemote.onLensCropUpdated(landscapeUri);
          await loadPromise;
          await microtasksFinished();

          assertEquals('landscape', app.getAspectRatioBucketForTesting());
          appRect = app.getBoundingClientRect();
          assertTrue(Math.abs(appRect.width - 120) < 1);
          assertTrue(Math.abs(appRect.height - 80) < 1);
          chipRoot = app.shadowRoot?.querySelector<HTMLElement>('#chipRoot');
          assertTrue(!!chipRoot);
          assertEquals('20px', getComputedStyle(app).borderRadius);
          assertEquals('20px', getComputedStyle(chipRoot).borderRadius);
          assertTrue(resizeCalls > callsBeforeLandscape);

          app.remove();
          assertFalse(document.documentElement.hasAttribute('aspect-ratio'));
        } finally {
          app?.remove();
          if (originalRequestResize === undefined) {
            delete window.requestResize;
          } else {
            window.requestResize = originalRequestResize;
          }
          window.history.replaceState({}, '', originalUrl);
        }
      });

  test(
      'Bucketed aspect_ratio preserves corner close bleed and badge geometry ' +
          'across portrait, square, and landscape in LTR and RTL',
      async () => {
        const originalUrl = window.location.href;
        const originalDir = document.documentElement.getAttribute('dir');
        const cases = [
          {
            bucket: 'portrait',
            uri: createDataUriForSize(20, 40),
            hostWidth: 70,
            tileWidth: 60,
            radius: '16px',
          },
          {
            bucket: 'square',
            uri: createDataUriForSize(40, 40),
            hostWidth: 90,
            tileWidth: 80,
            radius: '20px',
          },
          {
            bucket: 'landscape',
            uri: createDataUriForSize(80, 40),
            hostWidth: 130,
            tileWidth: 120,
            radius: '20px',
          },
        ] as const;

        try {
          document.body.style.width = '200px';
          document.body.style.height = '200px';
          window.history.replaceState(
              {}, '', '?close_style=corner&aspect_ratio=bucketed');

          for (const dir of ['ltr', 'rtl'] as const) {
            document.documentElement.setAttribute('dir', dir);
            browserProxy.handler.resetResolver('getLensCropPreview');
            browserProxy.handler.setLensCropPreviewResult(cases[0].uri);

            app = document.createElement('lens-chip-app');
            document.body.appendChild(app);
            let loadPromise = nextCropImageEvent(app, 'load');
            await browserProxy.handler.whenCalled('getLensCropPreview');
            await loadPromise;
            await microtasksFinished();

            for (let i = 0; i < cases.length; i++) {
              const testCase = cases[i]!;
              if (i > 0) {
                loadPromise = nextCropImageEvent(app, 'load');
                browserProxy.callbackRouterRemote.onLensCropUpdated(
                    testCase.uri);
                await loadPromise;
                await microtasksFinished();
              }

              assertEquals(
                  testCase.bucket, app.getAspectRatioBucketForTesting(), dir);
              assertEquals('0px', getComputedStyle(app).borderRadius, dir);

              const appRect = app.getBoundingClientRect();
              assertTrue(
                  Math.abs(appRect.width - testCase.hostWidth) < 1,
                  `${dir} ${testCase.bucket} hostWidth=${appRect.width}`);
              assertTrue(
                  Math.abs(appRect.height - 96) < 1,
                  `${dir} ${testCase.bucket} hostHeight=${appRect.height}`);

              const chipRoot =
                  app.shadowRoot?.querySelector<HTMLElement>('#chipRoot');
              const thumbnail =
                  app.shadowRoot?.querySelector<HTMLElement>('.thumbnail');
              const closeButton =
                  app.shadowRoot?.querySelector<HTMLButtonElement>(
                      '#closeButton');
              const closeBadge =
                  closeButton?.querySelector<HTMLElement>('.close-badge');
              assertTrue(!!chipRoot);
              assertTrue(!!thumbnail);
              assertTrue(!!closeButton);
              assertTrue(!!closeBadge);

              const chipRect = chipRoot.getBoundingClientRect();
              assertTrue(
                  Math.abs(chipRect.width - testCase.tileWidth) < 1,
                  `${dir} ${testCase.bucket} chipWidth=${chipRect.width}`);
              assertTrue(Math.abs(chipRect.height - 80) < 1);
              assertEquals(
                  testCase.radius, getComputedStyle(thumbnail).borderRadius,
                  `${dir} ${testCase.bucket}`);

              const buttonRect = closeButton.getBoundingClientRect();
              assertTrue(Math.abs(buttonRect.width - 52) < 1);
              assertTrue(Math.abs(buttonRect.height - 52) < 1);

              const badgeRect = closeBadge.getBoundingClientRect();
              assertTrue(Math.abs(badgeRect.width - 20) < 1);
              assertTrue(Math.abs(badgeRect.height - 20) < 1);
              assertTrue(Math.abs(chipRect.top - badgeRect.top - 4) < 1);
              if (dir === 'ltr') {
                assertTrue(Math.abs(badgeRect.right - chipRect.right - 4) < 1);
              } else {
                assertTrue(Math.abs(chipRect.left - badgeRect.left - 4) < 1);
              }
            }

            app.remove();
          }
        } finally {
          app?.remove();
          if (originalDir === null) {
            document.documentElement.removeAttribute('dir');
          } else {
            document.documentElement.setAttribute('dir', originalDir);
          }
          window.history.replaceState({}, '', originalUrl);
        }
      });

  test(
      'Bucketed aspect_ratio resets to square on image error or crop clear',
      async () => {
        const originalUrl = window.location.href;
        const portraitUri = createDataUriForSize(20, 40);
        try {
          window.history.replaceState({}, '', '?aspect_ratio=bucketed');
          browserProxy.handler.setLensCropPreviewResult(portraitUri);

          app = document.createElement('lens-chip-app');
          document.body.appendChild(app);
          let loadPromise = nextCropImageEvent(app, 'load');
          await browserProxy.handler.whenCalled('getLensCropPreview');
          await loadPromise;
          await microtasksFinished();
          assertEquals('portrait', app.getAspectRatioBucketForTesting());

          const errorPromise = nextCropImageEvent(app, 'error');
          browserProxy.callbackRouterRemote.onLensCropUpdated(
              'data:image/png;base64,invalid');
          await errorPromise;
          await microtasksFinished();
          assertEquals('square', app.getAspectRatioBucketForTesting());

          loadPromise = nextCropImageEvent(app, 'load');
          browserProxy.callbackRouterRemote.onLensCropUpdated(portraitUri);
          await loadPromise;
          await microtasksFinished();
          assertEquals('portrait', app.getAspectRatioBucketForTesting());

          app.setDataUriForTesting('');
          await microtasksFinished();
          assertEquals('square', app.getAspectRatioBucketForTesting());
        } finally {
          app?.remove();
          window.history.replaceState({}, '', originalUrl);
        }
      });

  test(
      'Stale initial getLensCropPreview response does not overwrite newer crop',
      async () => {
        const originalUrl = window.location.href;
        const portraitUri = createDataUriForSize(20, 40);
        const landscapeUri = createDataUriForSize(80, 40);
        try {
          window.history.replaceState({}, '', '?aspect_ratio=bucketed');

          // Case 1: Late empty resolution after onLensCropUpdated.
          let resolvePreview!: (value: {dataUri: string|null}) => void;
          browserProxy.handler.getLensCropPreview = () => {
            return new Promise(resolve => {
              resolvePreview = resolve;
            });
          };

          app = document.createElement('lens-chip-app');
          document.body.appendChild(app);
          let loadPromise = nextCropImageEvent(app, 'load');
          browserProxy.callbackRouterRemote.onLensCropUpdated(portraitUri);
          await loadPromise;
          await microtasksFinished();
          assertEquals(portraitUri, app.getDataUriForTesting());
          assertEquals('portrait', app.getAspectRatioBucketForTesting());

          resolvePreview({dataUri: null});
          await microtasksFinished();
          assertEquals(portraitUri, app.getDataUriForTesting());
          assertEquals('portrait', app.getAspectRatioBucketForTesting());
          app.remove();

          // Case 2: Late rejection after setDataUriForTesting.
          let rejectPreview!: (reason?: unknown) => void;
          browserProxy.handler.getLensCropPreview = () => {
            return new Promise((_resolve, reject) => {
              rejectPreview = reject;
            });
          };

          app = document.createElement('lens-chip-app');
          document.body.appendChild(app);
          loadPromise = nextCropImageEvent(app, 'load');
          app.setDataUriForTesting(landscapeUri);
          await loadPromise;
          await microtasksFinished();
          assertEquals(landscapeUri, app.getDataUriForTesting());
          assertEquals('landscape', app.getAspectRatioBucketForTesting());

          rejectPreview(new Error('Mojo disconnected'));
          await microtasksFinished();
          assertEquals(landscapeUri, app.getDataUriForTesting());
          assertEquals('landscape', app.getAspectRatioBucketForTesting());
        } finally {
          app?.remove();
          window.history.replaceState({}, '', originalUrl);
        }
      });

  test('Detached crop image load and error events are ignored', async () => {
    const originalUrl = window.location.href;
    const portraitUri = createDataUriForSize(20, 40);
    const landscapeUri = createDataUriForSize(80, 40);
    try {
      window.history.replaceState({}, '', '?aspect_ratio=bucketed');
      browserProxy.handler.setLensCropPreviewResult(portraitUri);

      app = document.createElement('lens-chip-app');
      document.body.appendChild(app);
      let loadPromise = nextCropImageEvent(app, 'load');
      await browserProxy.handler.whenCalled('getLensCropPreview');
      await loadPromise;
      await microtasksFinished();

      const detachedImg =
          app.shadowRoot?.querySelector<HTMLImageElement>('#cropImage');
      assertTrue(!!detachedImg);
      assertEquals('portrait', app.getAspectRatioBucketForTesting());

      // Clearing dataUri detaches the old <img> and resets to square; a late
      // load event from the detached <img> must not restore portrait.
      app.setDataUriForTesting('');
      await microtasksFinished();
      assertFalse(detachedImg.isConnected);
      assertEquals('square', app.getAspectRatioBucketForTesting());

      detachedImg.dispatchEvent(new Event('load'));
      await microtasksFinished();
      assertEquals('square', app.getAspectRatioBucketForTesting());

      // After a new landscape crop loads, a late error event from the detached
      // <img> must not reset the active landscape bucket back to square.
      loadPromise = nextCropImageEvent(app, 'load');
      app.setDataUriForTesting(landscapeUri);
      await loadPromise;
      await microtasksFinished();
      assertEquals('landscape', app.getAspectRatioBucketForTesting());

      detachedImg.dispatchEvent(new Event('error'));
      await microtasksFinished();
      assertEquals('landscape', app.getAspectRatioBucketForTesting());
    } finally {
      app?.remove();
      window.history.replaceState({}, '', originalUrl);
    }
  });

  test(
      'Bucketed aspect_ratio derives forced-colors radii from the active ' +
          'bucket token for default and corner close styles',
      async () => {
        const originalUrl = window.location.href;
        const portraitUri = createDataUriForSize(20, 40);
        try {
          window.history.replaceState({}, '', '?aspect_ratio=bucketed');
          browserProxy.handler.setLensCropPreviewResult(portraitUri);
          app = document.createElement('lens-chip-app');
          document.body.appendChild(app);
          const loadPromise = nextCropImageEvent(app, 'load');
          await browserProxy.handler.whenCalled('getLensCropPreview');
          await loadPromise;
          await microtasksFinished();

          assertEquals(
              '16px',
              getComputedStyle(app)
                  .getPropertyValue('--lens-chip-border-radius')
                  .trim());

          const forcedColorsRules = new Map<string, CSSStyleDeclaration>();
          for (const sheet of app.shadowRoot.adoptedStyleSheets) {
            for (const rule of Array.from(sheet.cssRules)) {
              if (rule instanceof CSSMediaRule &&
                  rule.conditionText.includes('forced-colors: active') &&
                  !rule.conditionText.includes('min-width') &&
                  !rule.conditionText.includes('min-height')) {
                for (const child of Array.from(rule.cssRules)) {
                  if (child instanceof CSSStyleRule) {
                    forcedColorsRules.set(
                        child.selectorText.trim().replace(/'/g, '"'),
                        child.style);
                  }
                }
              }
            }
          }

          const bucketedHost = forcedColorsRules.get(
              ':host([aspect-ratio="bucketed"]:not([close-style="corner"]))');
          assertTrue(!!bucketedHost);
          assertEquals(
              'var(--lens-chip-border-radius)', bucketedHost.borderRadius);

          const bucketedChip = forcedColorsRules.get(
              ':host([aspect-ratio="bucketed"]:not([close-style="corner"])) ' +
              '.chip');
          assertTrue(!!bucketedChip);
          assertEquals(
              'calc(var(--lens-chip-border-radius) - 1px)',
              bucketedChip.borderRadius);

          const bucketedClose = forcedColorsRules.get(
              ':host([aspect-ratio="bucketed"]:not([close-style="corner"])) ' +
              '#closeButton');
          assertTrue(!!bucketedClose);
          assertEquals(
              'calc(var(--lens-chip-border-radius) - 3px)',
              bucketedClose.borderRadius);

          const cornerBucketedThumbnail = forcedColorsRules.get(
              ':host([close-style="corner"][aspect-ratio="bucketed"]) ' +
              '.thumbnail');
          assertTrue(!!cornerBucketedThumbnail);
          assertEquals(
              'calc(var(--lens-chip-border-radius) - 1px)',
              cornerBucketedThumbnail.borderRadius);
        } finally {
          app?.remove();
          window.history.replaceState({}, '', originalUrl);
        }
      });
});
