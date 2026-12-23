// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// <cr-left-hand-side> renders an <ntp-iframe>, which is defined in the lazily
// loaded part of the NTP.
import 'chrome://new-tab-page/lazy_load.js';

import {LhsClientAction} from 'chrome://new-tab-page/lazy_load.js';
import type {Doodle, LeftHandSideElement, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {COLOR_PROVIDER_CHANGED, ColorChangeUpdater, NtpLhsMessageType, ThreadsRailAction, ThreadsRailExpandedAction, ThreadsRailLoadError, TooltipPosition} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNear, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import * as lhsTestSupport from './left_hand_side_test_support.js';
import {LAYOUT_TOLERANCE_PX} from './test_support.js';

const {
  EXPANDED_LHS_LOAD_TIMEOUT_MS,
  EXPANDED_LHS_ORIGIN,
  EXPANDED_LHS_URL,
} = lhsTestSupport;

suite('NewTabPageLeftHandSideTest', () => {
  let leftHandSide: LeftHandSideElement;
  let metrics: MetricsTracker;
  let windowProxy: TestMock<WindowProxy>;

  const getExpandedIframe = () =>
      lhsTestSupport.getExpandedIframe(leftHandSide);
  const getGhostLoader = () => lhsTestSupport.getGhostLoader(leftHandSide);
  const isGhostLoaderVisible = () =>
      lhsTestSupport.isGhostLoaderVisible(leftHandSide);
  const getGhostLoaderShadowRoot = () =>
      lhsTestSupport.getGhostLoaderShadowRoot(leftHandSide);
  const getGhostLoaderHeader = () =>
      lhsTestSupport.getGhostLoaderHeader(leftHandSide);
  const getErrorView = () => lhsTestSupport.getErrorView(leftHandSide);
  const isErrorViewVisible = () =>
      lhsTestSupport.isErrorViewVisible(leftHandSide);
  const getErrorViewShadowRoot = () =>
      lhsTestSupport.getErrorViewShadowRoot(leftHandSide);
  const getErrorViewHeader = () =>
      lhsTestSupport.getErrorViewHeader(leftHandSide);
  const getExpandedIframeWindow = () =>
      lhsTestSupport.getExpandedIframeWindow(leftHandSide);
  const postLhsMessage =
      (data: unknown, origin?: string, source?: MessageEventSource|null) =>
          lhsTestSupport.postLhsMessage(leftHandSide, data, origin, source);
  const getBrandmark = () => lhsTestSupport.getBrandmark(leftHandSide);

  setup(() => {
    ({metrics, windowProxy} = lhsTestSupport.setupLeftHandSideTest());
  });

  teardown(() => {
    lhsTestSupport.teardownLeftHandSideTest();
  });

  // Overrides document.visibilityState and fires visibilitychange. Passing
  // false removes the override so that the native getter applies again.
  function setDocumentHidden(hidden: boolean) {
    if (hidden) {
      Object.defineProperty(
          document, 'visibilityState', {value: 'hidden', configurable: true});
    } else {
      Reflect.deleteProperty(document, 'visibilityState');
    }
    document.dispatchEvent(new Event('visibilitychange'));
  }

  async function createLeftHandSide() {
    leftHandSide = await lhsTestSupport.createLeftHandSideElement();
  }

  async function expandLeftHandSide() {
    leftHandSide.$.folded.click();
    await microtasksFinished();
  }

  function assertHostWidth(expectedPx: number) {
    assertNear(
        expectedPx, parseFloat(getComputedStyle(leftHandSide).width),
        LAYOUT_TOLERANCE_PX);
  }

  suite('Core', () => {
    test('updates color-scheme on isDark changes', async () => {
      await createLeftHandSide();
      await expandLeftHandSide();

      const iframe = getExpandedIframe();
      assertTrue(!!iframe);
      assertEquals('light', getComputedStyle(iframe).colorScheme);
      assertFalse(leftHandSide.$.folded.isDark);

      leftHandSide.isDark = true;
      await microtasksFinished();
      assertTrue(leftHandSide.hasAttribute('is-dark'));
      assertEquals('dark', getComputedStyle(iframe).colorScheme);
      assertTrue(leftHandSide.$.folded.isDark);

      leftHandSide.isDark = false;
      await microtasksFinished();
      assertFalse(leftHandSide.hasAttribute('is-dark'));
      assertEquals('light', getComputedStyle(iframe).colorScheme);
      assertFalse(leftHandSide.$.folded.isDark);
    });

    test('renders folded rail', async () => {
      await createLeftHandSide();

      assertEquals('CR-THREADS-RAIL', leftHandSide.$.folded.tagName);
    });

    test('renders expanded LHS iframe on expand', async () => {
      await createLeftHandSide();

      assertFalse(!!getExpandedIframe());
      assertEquals(0, windowProxy.getCallCount('ensureLazyLoaded'));
      await expandLeftHandSide();
      assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));

      const iframe = getExpandedIframe();
      assertTrue(!!iframe);
      assertEquals('NTP-IFRAME', iframe.tagName);
      assertEquals(EXPANDED_LHS_URL, iframe.src);
      assertEquals('clipboard-write; unbounded-element', iframe.allow);
      assertEquals('261px', iframe.style.width);
      // The host expands to the default expanded width while the ghost loader
      // is shown.
      assertHostWidth(261);
      assertTrue(!!getGhostLoader());
      assertTrue(isGhostLoaderVisible());
      assertFalse(iframe.hidden);
      assertFalse(leftHandSide.hasAttribute('is-expanded-ready_'));
      assertTrue(iframe.inert);
      assertEquals('visible', getComputedStyle(iframe).visibility);
      assertEquals('0', getComputedStyle(iframe).opacity);
      assertEquals('none', getComputedStyle(iframe).pointerEvents);
    });

    test(
        'updates expanded width and ready state on NTP_LHS_READY', async () => {
          await createLeftHandSide();
          await expandLeftHandSide();

          postLhsMessage({
            type: NtpLhsMessageType.NTP_LHS_READY,
            width: 320,
          });
          await microtasksFinished();

          const iframe = getExpandedIframe();
          assertTrue(!!iframe);
          assertEquals('320px', iframe.style.width);
          assertHostWidth(320);
          assertTrue(leftHandSide.hasAttribute('is-expanded-ready_'));
          assertFalse(iframe.inert);
          assertEquals('1', getComputedStyle(iframe).opacity);
        });

    test(
        'falls back to default width on invalid or missing width', async () => {
          await createLeftHandSide();
          await expandLeftHandSide();

          for (const invalidWidth of [undefined, 0, -100, '320']) {
            postLhsMessage({
              type: NtpLhsMessageType.NTP_LHS_READY,
              width: 320,
            });
            await microtasksFinished();
            const iframe = getExpandedIframe();
            assertTrue(!!iframe);
            assertEquals('320px', iframe.style.width);
            assertHostWidth(320);

            postLhsMessage({
              type: NtpLhsMessageType.NTP_LHS_READY,
              width: invalidWidth,
            });
            await microtasksFinished();

            assertEquals('261px', iframe.style.width);
            assertHostWidth(261);
            assertFalse(iframe.inert);
            assertEquals('1', getComputedStyle(iframe).opacity);
          }
        });

    test(
        'ignores messages from unexpected origin or invalid type', async () => {
          await createLeftHandSide();
          await expandLeftHandSide();

          postLhsMessage(
              {
                type: NtpLhsMessageType.NTP_LHS_READY,
                width: 320,
              },
              'https://evil.example.com');
          postLhsMessage(
              {
                type: NtpLhsMessageType.NTP_LHS_READY,
                width: 320,
              },
              EXPANDED_LHS_ORIGIN, window);
          postLhsMessage({
            type: 'UNKNOWN_MESSAGE_TYPE',
            width: 320,
          });
          postLhsMessage(null);
          await microtasksFinished();

          const iframe = getExpandedIframe();
          assertTrue(!!iframe);
          assertEquals('261px', iframe.style.width);
          assertFalse(leftHandSide.hasAttribute('is-expanded-ready_'));
          assertTrue(iframe.inert);
          assertEquals('0', getComputedStyle(iframe).opacity);
        });

    test(
        'does not listen for messages when expandedLhsUrl is empty',
        async () => {
          loadTimeData.overrideValues({expandedLhsUrl: ''});
          await createLeftHandSide();
          await expandLeftHandSide();

          const iframe = getExpandedIframe();
          assertTrue(!!iframe);
          postLhsMessage({
            type: NtpLhsMessageType.NTP_LHS_READY,
            width: 320,
          });
          await microtasksFinished();

          assertEquals('261px', iframe.style.width);
        });

    test('handles NTP_LHS_CLOSE message', async () => {
      await createLeftHandSide();

      const folded = leftHandSide.$.folded;
      assertTrue(folded.offsetWidth > 0 && folded.offsetWidth < 261);
      const collapsedWidth = folded.offsetWidth;

      await expandLeftHandSide();
      const expanded = getExpandedIframe();
      assertTrue(!!expanded);

      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
      folded.click();
      await microtasksFinished();
      assertFalse(expanded.inert);
      assertEquals('1', getComputedStyle(expanded).opacity);
      assertTrue(folded.inert);
      assertHostWidth(320);

      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
      await microtasksFinished();
      assertEquals(expanded, getExpandedIframe());
      assertTrue(expanded.inert);
      assertEquals('hidden', getComputedStyle(expanded).visibility);
      assertEquals('0', getComputedStyle(expanded).opacity);
      assertFalse(folded.inert);
      assertHostWidth(collapsedWidth);
    });

    test('expands LHS when folded rail is clicked', async () => {
      await createLeftHandSide();

      assertFalse(!!getExpandedIframe());
      const folded = leftHandSide.$.folded;
      assertFalse(isGhostLoaderVisible());
      const collapsedWidth = folded.offsetWidth;

      await expandLeftHandSide();
      assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));
      const initialExpanded = getExpandedIframe();
      assertTrue(!!initialExpanded);
      assertFalse(initialExpanded.hidden);
      assertTrue(initialExpanded.inert);
      assertEquals('0', getComputedStyle(initialExpanded).opacity);
      assertEquals('hidden', getComputedStyle(folded).visibility);
      assertTrue(isGhostLoaderVisible());
      assertHostWidth(261);

      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
      await microtasksFinished();
      assertFalse(initialExpanded.inert);
      assertEquals('1', getComputedStyle(initialExpanded).opacity);
      assertTrue(folded.inert);
      assertFalse(isGhostLoaderVisible());
      assertHostWidth(320);

      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
      await microtasksFinished();
      assertEquals(initialExpanded, getExpandedIframe());
      assertTrue(initialExpanded.inert);
      assertEquals('hidden', getComputedStyle(initialExpanded).visibility);
      assertFalse(folded.inert);
      assertFalse(isGhostLoaderVisible());
      assertHostWidth(collapsedWidth);

      await expandLeftHandSide();
      assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));
      assertEquals(initialExpanded, getExpandedIframe());
      assertFalse(initialExpanded.inert);
      assertEquals('1', getComputedStyle(initialExpanded).opacity);
      assertTrue(folded.inert);
      assertFalse(isGhostLoaderVisible());
      assertHostWidth(320);
    });

    test('expands LHS on expand-rail event', async () => {
      await createLeftHandSide();

      assertFalse(!!getExpandedIframe());
      const folded = leftHandSide.$.folded;
      assertFalse(isGhostLoaderVisible());

      folded.fire('expand-rail', new MouseEvent('click'));
      await microtasksFinished();
      assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));
      const expanded = getExpandedIframe();
      assertTrue(!!expanded);
      assertTrue(expanded.inert);
      assertEquals('0', getComputedStyle(expanded).opacity);
      assertEquals('hidden', getComputedStyle(folded).visibility);
      assertTrue(isGhostLoaderVisible());

      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY});
      await microtasksFinished();
      assertFalse(expanded.inert);
      assertEquals('1', getComputedStyle(expanded).opacity);
      assertTrue(folded.inert);
      assertFalse(isGhostLoaderVisible());
    });

    test(
        'handles folded rail item clicks without spurious expansion',
        async () => {
          loadTimeData.overrideValues({
            lhsRailConfig: {
              items: [
                {
                  iconSvg: '<svg></svg>',
                  name: 'AI Mode history',
                  clientAction: LhsClientAction.EXPAND_RAIL,
                },
                {
                  iconSvg: '<svg></svg>',
                  name: 'Start new AI Mode search',
                  clientAction: LhsClientAction.FOCUS_REALBOX_AIM,
                },
              ],
            },
          });
          await createLeftHandSide();

          const folded = leftHandSide.$.folded;

          assertFalse(!!getExpandedIframe());
          assertFalse(isGhostLoaderVisible());

          // Clicking FOCUS_REALBOX_AIM bubbles open-composebox without
          // expanding.
          const newSearchButton =
              folded.shadowRoot.querySelector<HTMLElement>('[data-index="1"]')!;
          const whenOpenComposebox =
              eventToPromise('open-composebox', leftHandSide);
          newSearchButton.click();
          await whenOpenComposebox;
          await microtasksFinished();
          assertEquals(0, windowProxy.getCallCount('ensureLazyLoaded'));
          assertFalse(!!getExpandedIframe());
          assertFalse(folded.inert);
          assertFalse(isGhostLoaderVisible());

          // Clicking EXPAND_RAIL expands the LHS iframe.
          const expandButton =
              folded.shadowRoot.querySelector<HTMLElement>('[data-index="0"]')!;
          expandButton.click();
          await microtasksFinished();
          assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));
          const expanded = getExpandedIframe();
          assertTrue(!!expanded);
          assertTrue(expanded.inert);
          assertEquals('0', getComputedStyle(expanded).opacity);
          assertEquals('hidden', getComputedStyle(folded).visibility);
          assertTrue(isGhostLoaderVisible());

          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
          await microtasksFinished();
          assertFalse(expanded.inert);
          assertEquals('1', getComputedStyle(expanded).opacity);
          assertTrue(folded.inert);
          assertFalse(isGhostLoaderVisible());
          assertHostWidth(320);
        });

    test(
        'suppresses stale hover on NTP_LHS_CLOSE after expanding via rail item',
        async () => {
          loadTimeData.overrideValues({
            lhsRailConfig: {
              items: [
                {
                  iconSvg: '<svg></svg>',
                  name: 'Open sidebar',
                  clientAction: LhsClientAction.EXPAND_RAIL,
                },
              ],
            },
          });
          await createLeftHandSide();

          const folded = leftHandSide.$.folded;
          folded.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
          await microtasksFinished();

          const rail = folded.shadowRoot.querySelector<HTMLElement>('#rail')!;
          const expandButton =
              folded.shadowRoot.querySelector<HTMLElement>('[data-index="0"]')!;
          assertFalse(
              leftHandSide.hasAttribute('suppress-folded-pointer-hover_'));
          assertEquals('auto', getComputedStyle(expandButton).pointerEvents);
          expandButton.click();
          await microtasksFinished();
          assertTrue(folded.inert);
          assertFalse(
              leftHandSide.hasAttribute('suppress-folded-pointer-hover_'));

          // Closing the expanded LHS restores #folded while suppressing stale
          // post-layout pointer hit-testing until the next real pointer move.
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          await microtasksFinished();
          assertFalse(folded.inert);
          assertTrue(
              leftHandSide.hasAttribute('suppress-folded-pointer-hover_'));
          assertEquals('none', getComputedStyle(rail).pointerEvents);
          assertEquals('none', getComputedStyle(expandButton).pointerEvents);

          // Rail buttons remain keyboard-focusable while hover is suppressed.
          expandButton.focus();
          await microtasksFinished();
          assertEquals(expandButton, folded.shadowRoot.activeElement);
          assertTrue(
              leftHandSide.hasAttribute('suppress-folded-pointer-hover_'));

          // Once a real pointermove occurs, pointer hit-testing is restored.
          window.dispatchEvent(new PointerEvent('pointermove'));
          await microtasksFinished();
          assertFalse(
              leftHandSide.hasAttribute('suppress-folded-pointer-hover_'));
          assertEquals('auto', getComputedStyle(rail).pointerEvents);
          assertEquals('auto', getComputedStyle(expandButton).pointerEvents);

          // Disconnecting while suppressed resets hover suppression so
          // reconnecting does not leave pointer hit-testing stuck disabled.
          expandButton.click();
          await microtasksFinished();
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          await microtasksFinished();
          assertTrue(
              leftHandSide.hasAttribute('suppress-folded-pointer-hover_'));
          leftHandSide.remove();
          document.body.appendChild(leftHandSide);
          await microtasksFinished();
          assertFalse(
              leftHandSide.hasAttribute('suppress-folded-pointer-hover_'));
          assertEquals('auto', getComputedStyle(expandButton).pointerEvents);
        });

    test(
        'toggles folded and expanded visibility on open and close',
        async () => {
          await createLeftHandSide();

          const folded = leftHandSide.$.folded;
          folded.dispatchEvent(new Event('pointerenter'));
          await microtasksFinished();

          const expanded = getExpandedIframe()!;
          // While preloading, the iframe remains rendered (visibility: visible,
          // not display: none) so Chrome does not background or throttle its
          // OOPIF, while staying invisible and non-interactive.
          assertFalse(expanded.hidden);
          assertTrue(expanded.inert);
          assertEquals('visible', getComputedStyle(expanded).visibility);
          assertEquals('0', getComputedStyle(expanded).opacity);
          assertEquals('none', getComputedStyle(expanded).pointerEvents);

          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
          await microtasksFinished();

          // setup() sets --cr-animations-disabled: 1, disabling transitions.
          assertEquals('0s', getComputedStyle(leftHandSide).transitionDuration);
          assertEquals('0s', getComputedStyle(folded).transitionDuration);
          assertEquals('0s', getComputedStyle(expanded).transitionDuration);

          // Overriding --cr-animations-disabled enables transitions via
          // @container not style(--cr-animations-disabled: 1). Set it to 0
          // instead of removing it, so that the test does not depend on
          // prefers-reduced-motion (cr_shared_vars.css sets it to 1 under
          // prefers-reduced-motion: reduce).
          document.documentElement.style.setProperty(
              '--cr-animations-disabled', '0');
          assertEquals(
              '0.3s', getComputedStyle(leftHandSide).transitionDuration);
          assertEquals(
              '0.15s, 0s', getComputedStyle(folded).transitionDuration);
          assertEquals(
              '0.24s, 0s', getComputedStyle(expanded).transitionDuration);
          document.documentElement.style.setProperty(
              '--cr-animations-disabled', '1');

          assertFalse(folded.inert);
          assertEquals('visible', getComputedStyle(folded).visibility);
          assertEquals('1', getComputedStyle(folded).opacity);
          assertFalse(expanded.hidden);
          assertTrue(expanded.inert);
          assertEquals('hidden', getComputedStyle(expanded).visibility);
          assertEquals('0', getComputedStyle(expanded).opacity);

          folded.click();
          await microtasksFinished();
          assertTrue(folded.inert);
          assertEquals('hidden', getComputedStyle(folded).visibility);
          assertEquals('0', getComputedStyle(folded).opacity);
          assertFalse(expanded.inert);
          assertEquals('visible', getComputedStyle(expanded).visibility);
          assertEquals('1', getComputedStyle(expanded).opacity);

          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          await microtasksFinished();
          assertFalse(folded.inert);
          assertEquals('visible', getComputedStyle(folded).visibility);
          assertEquals('1', getComputedStyle(folded).opacity);
          assertFalse(expanded.hidden);
          assertTrue(expanded.inert);
          assertEquals('hidden', getComputedStyle(expanded).visibility);
          assertEquals('0', getComputedStyle(expanded).opacity);
        });

    test(
        'keeps expanded width stationary and preserves tooltip overflow',
        async () => {
          await createLeftHandSide();

          // :host may not create an absolute containing block, so cr-tooltip
          // inside #ghostLoader can overflow above #rhsContent.
          assertEquals('static', getComputedStyle(leftHandSide).position);

          await expandLeftHandSide();
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
          await microtasksFinished();

          const expanded = getExpandedIframe()!;
          leftHandSide.style.width = '180px';
          const lhsLtrRect = leftHandSide.getBoundingClientRect();
          const expandedLtrRect = expanded.getBoundingClientRect();
          assertNear(180, lhsLtrRect.width, LAYOUT_TOLERANCE_PX);
          assertNear(261, expandedLtrRect.width, LAYOUT_TOLERANCE_PX);
          assertNear(
              lhsLtrRect.left, expandedLtrRect.left, LAYOUT_TOLERANCE_PX);

          document.documentElement.dir = 'rtl';
          const lhsRtlRect = leftHandSide.getBoundingClientRect();
          const expandedRtlRect = expanded.getBoundingClientRect();
          assertNear(
              lhsRtlRect.right, expandedRtlRect.right, LAYOUT_TOLERANCE_PX);
        });

    test('does not post NTP_LHS_SET_THEME while collapsed', async () => {
      await createLeftHandSide();
      ColorChangeUpdater.forDocument().eventTarget.dispatchEvent(
          new CustomEvent(COLOR_PROVIDER_CHANGED));
      assertEquals(0, windowProxy.getCallCount('postMessage'));
    });

    const TEST_THEME_CSS_VARS: Record<string, string> = {
      '--color-new-tab-page-threads-rail-primary-font': 'rgba(31, 31, 31, 1)',
      '--color-new-tab-page-threads-rail-secondary-font': 'rgba(94, 94, 94, 1)',
      '--color-new-tab-page-threads-rail-background': 'rgba(241, 243, 244, 1)',
      '--color-new-tab-page-threads-rail-flyout-menu-background':
          'rgba(255, 255, 255, 1)',
      '--color-new-tab-page-threads-rail-surface-container':
          'rgba(255, 255, 255, 1)',
      '--color-new-tab-page-threads-rail-surface-container-high':
          'rgba(243, 246, 252, 1)',
      '--color-new-tab-page-threads-rail-surface-container-highest':
          'rgba(31, 31, 31, 0.06)',
      '--color-new-tab-page-threads-rail-primary': 'rgba(11, 87, 208, 1)',
      '--color-new-tab-page-threads-rail-tooltip-container':
          'rgba(255, 255, 255, 1)',
      '--color-new-tab-page-threads-rail-hover-background':
          'rgba(31, 31, 31, 0.06)',
      '--color-new-tab-page-threads-rail-selected-background':
          'rgba(31, 31, 31, 0.12)',
      '--color-new-tab-page-threads-rail-loader-base': 'rgba(235, 239, 247, 1)',
      '--color-new-tab-page-threads-rail-loader-highlight':
          'rgba(225, 227, 225, 1)',
      '--color-new-tab-page-threads-rail-brand-primary-font':
          'rgba(31, 31, 31, 1)',
      '--color-new-tab-page-threads-rail-brand-secondary-font':
          'rgba(94, 94, 94, 1)',
      '--color-new-tab-page-threads-rail-menu-open-background':
          'rgba(31, 31, 31, 0.08)',
      '--color-new-tab-page-threads-rail-container-background':
          'rgba(242, 242, 242, 1)',
      '--color-new-tab-page-threads-rail-divider': 'rgba(199, 199, 199, 1)',
      '--color-new-tab-page-threads-rail-scrim': 'rgba(0, 0, 0, 0.6)',
      '--color-new-tab-page-threads-rail-scrollbar-thumb':
          'rgba(0, 0, 0, 0.62)',
      '--color-new-tab-page-threads-rail-update-dot': 'rgba(11, 87, 208, 1)',
    };

    const EXPECTED_THEME_PALETTE = {
      primaryFont: 'rgba(31, 31, 31, 1)',
      secondaryFont: 'rgba(94, 94, 94, 1)',
      railBackground: 'rgba(241, 243, 244, 1)',
      flyoutMenuBackground: 'rgba(255, 255, 255, 1)',
      surfaceContainer: 'rgba(255, 255, 255, 1)',
      surfaceContainerHigh: 'rgba(243, 246, 252, 1)',
      surfaceContainerHighest: 'rgba(31, 31, 31, 0.06)',
      primary: 'rgba(11, 87, 208, 1)',
      tooltipContainer: 'rgba(255, 255, 255, 1)',
      hoverBackgroundColor: 'rgba(31, 31, 31, 0.06)',
      selectedBackgroundColor: 'rgba(31, 31, 31, 0.12)',
      loaderBaseColor: 'rgba(235, 239, 247, 1)',
      loaderHighlightColor: 'rgba(225, 227, 225, 1)',
      brandPrimaryFont: 'rgba(31, 31, 31, 1)',
      brandSecondaryFont: 'rgba(94, 94, 94, 1)',
      menuOpenBackgroundColor: 'rgba(31, 31, 31, 0.08)',
      containerBackground: 'rgba(242, 242, 242, 1)',
      dividerColor: 'rgba(199, 199, 199, 1)',
      scrimColor: 'rgba(0, 0, 0, 0.6)',
      scrollbarThumbColor: 'rgba(0, 0, 0, 0.62)',
      updateDotColor: 'rgba(11, 87, 208, 1)',
    };

    test('posts NTP_LHS_SET_THEME message on theme change', async () => {
      await createLeftHandSide();
      await expandLeftHandSide();
      leftHandSide.isDark = true;
      for (const [prop, val] of Object.entries(TEST_THEME_CSS_VARS)) {
        leftHandSide.style.setProperty(prop, val);
      }

      ColorChangeUpdater.forDocument().eventTarget.dispatchEvent(
          new CustomEvent(COLOR_PROVIDER_CHANGED));

      assertEquals(1, windowProxy.getCallCount('postMessage'));
      const [iframe, message, targetOrigin] =
          windowProxy.getArgs('postMessage')[0];
      const expandedIframe = getExpandedIframe();
      assertTrue(!!expandedIframe);
      assertEquals(expandedIframe.shadowRoot.querySelector('#iframe'), iframe);
      assertDeepEquals(
          {
            type: NtpLhsMessageType.NTP_LHS_SET_THEME,
            theme: EXPECTED_THEME_PALETTE,
            isDark: true,
            iconSize: 20,
          },
          message);
      assertEquals(EXPANDED_LHS_ORIGIN, targetOrigin);
    });

    test('posts NTP_LHS_SET_THEME on NTP_LHS_READY', async () => {
      await createLeftHandSide();
      await expandLeftHandSide();
      leftHandSide.isDark = false;
      for (const [prop, val] of Object.entries(TEST_THEME_CSS_VARS)) {
        leftHandSide.style.setProperty(prop, val);
      }

      postLhsMessage({
        type: NtpLhsMessageType.NTP_LHS_READY,
        width: 320,
      });
      await microtasksFinished();

      assertEquals(1, windowProxy.getCallCount('postMessage'));
      const [iframe, message, targetOrigin] =
          windowProxy.getArgs('postMessage')[0];
      const expandedIframe = getExpandedIframe();
      assertTrue(!!expandedIframe);
      assertEquals(expandedIframe.shadowRoot.querySelector('#iframe'), iframe);
      assertDeepEquals(
          {
            type: NtpLhsMessageType.NTP_LHS_SET_THEME,
            theme: EXPECTED_THEME_PALETTE,
            isDark: false,
            iconSize: 20,
          },
          message);
      assertEquals(EXPANDED_LHS_ORIGIN, targetOrigin);
    });
  });

  suite('Preloading', () => {
    ['pointerenter', 'focusin'].forEach(eventName => {
      test(`preloads expanded LHS iframe on ${eventName}`, async () => {
        await createLeftHandSide();

        assertFalse(!!getExpandedIframe());
        const folded = leftHandSide.$.folded;
        const collapsedWidth = folded.offsetWidth;

        // Hovering or focusing the folded rail preloads the expanded iframe
        // while keeping the rail folded. The iframe stays rendered
        // (visibility: visible, not hidden) at opacity 0 while loading so
        // Chrome does not background or throttle the OOPIF renderer.
        folded.dispatchEvent(new Event(eventName));
        await microtasksFinished();
        assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));
        const preloaded = getExpandedIframe();
        assertTrue(!!preloaded);
        assertFalse(preloaded.hidden);
        assertTrue(preloaded.inert);
        assertEquals('visible', getComputedStyle(preloaded).visibility);
        assertEquals('0', getComputedStyle(preloaded).opacity);
        assertEquals('none', getComputedStyle(preloaded).pointerEvents);
        assertFalse(folded.inert);
        assertHostWidth(collapsedWidth);

        // Receiving NTP_LHS_READY while preloaded marks the iframe ready and
        // updates its width, then hides it (visibility: hidden) so Chrome can
        // background the idle OOPIF until clicked.
        postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
        await microtasksFinished();
        assertEquals('320px', preloaded.style.width);
        assertTrue(preloaded.inert);
        assertEquals('hidden', getComputedStyle(preloaded).visibility);
        assertEquals('0', getComputedStyle(preloaded).opacity);
        assertFalse(folded.inert);
        assertHostWidth(collapsedWidth);

        // Clicking the folded rail expands immediately since the preloaded
        // iframe is already ready.
        folded.click();
        await microtasksFinished();
        assertFalse(preloaded.inert);
        assertEquals('visible', getComputedStyle(preloaded).visibility);
        assertEquals('1', getComputedStyle(preloaded).opacity);
        assertTrue(folded.inert);
        assertHostWidth(320);
      });
    });

    ['pointerenter', 'focusin'].forEach(eventName => {
      test(
          `debounces preloading on ${eventName} when debounce delay is set`,
          async () => {
            loadTimeData.overrideValues({
              threadsRailPreloadDebounceMs: 100,
            });
            windowProxy.setResultFor('setTimeout', 42);
            await createLeftHandSide();

            const folded = leftHandSide.$.folded;

            folded.dispatchEvent(new Event(eventName));
            await microtasksFinished();

            assertEquals(1, windowProxy.getCallCount('setTimeout'));
            const [callback, duration] = windowProxy.getArgs('setTimeout')[0];
            assertEquals(100, duration);
            assertEquals(0, windowProxy.getCallCount('ensureLazyLoaded'));
            assertFalse(!!getExpandedIframe());

            // Triggering the callback completes the preload.
            await callback();
            await microtasksFinished();
            assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));
            assertTrue(!!getExpandedIframe());
          });
    });

    [{enterEvent: 'pointerenter', leaveEvent: 'pointerleave'},
     {enterEvent: 'focusin', leaveEvent: 'focusout'},
    ].forEach(({enterEvent, leaveEvent}) => {
      test(`cancels preload timer on ${leaveEvent}`, async () => {
        loadTimeData.overrideValues({
          threadsRailPreloadDebounceMs: 100,
        });
        windowProxy.setResultFor('setTimeout', 42);
        await createLeftHandSide();

        const folded = leftHandSide.$.folded;

        folded.dispatchEvent(new Event(enterEvent));
        await microtasksFinished();
        assertEquals(1, windowProxy.getCallCount('setTimeout'));

        folded.dispatchEvent(new Event(leaveEvent));
        await microtasksFinished();
        assertEquals(1, windowProxy.getCallCount('clearTimeout'));
        assertEquals(42, windowProxy.getArgs('clearTimeout')[0]);
        assertEquals(0, windowProxy.getCallCount('ensureLazyLoaded'));
        assertFalse(!!getExpandedIframe());
      });
    });

    [{
      firstEnter: 'pointerenter',
      secondEnter: 'focusin',
      firstLeave: 'pointerleave',
      secondLeave: 'focusout',
    },
     {
       firstEnter: 'focusin',
       secondEnter: 'pointerenter',
       firstLeave: 'focusout',
       secondLeave: 'pointerleave',
     },
    ].forEach(({firstEnter, secondEnter, firstLeave, secondLeave}) => {
      test(
          `keeps preload timer on ${firstLeave} while active until ${
              secondLeave}`,
          async () => {
            loadTimeData.overrideValues({
              threadsRailPreloadDebounceMs: 100,
            });
            windowProxy.setResultFor('setTimeout', 42);
            await createLeftHandSide();

            const folded = leftHandSide.$.folded;

            folded.dispatchEvent(new Event(firstEnter));
            folded.dispatchEvent(new Event(secondEnter));
            await microtasksFinished();
            assertEquals(1, windowProxy.getCallCount('setTimeout'));

            // Ending only one interaction keeps the preload timer running.
            folded.dispatchEvent(new Event(firstLeave));
            await microtasksFinished();
            assertEquals(0, windowProxy.getCallCount('clearTimeout'));

            // Ending the remaining interaction cancels the preload timer.
            folded.dispatchEvent(new Event(secondLeave));
            await microtasksFinished();
            assertEquals(1, windowProxy.getCallCount('clearTimeout'));
            assertEquals(42, windowProxy.getArgs('clearTimeout')[0]);
            assertEquals(0, windowProxy.getCallCount('ensureLazyLoaded'));
            assertFalse(!!getExpandedIframe());
          });
    });

    test('keeps preload timer when focus moves within the rail', async () => {
      loadTimeData.overrideValues({
        threadsRailPreloadDebounceMs: 100,
      });
      windowProxy.setResultFor('setTimeout', 42);
      await createLeftHandSide();

      const folded = leftHandSide.$.folded;
      const child = document.createElement('button');
      folded.appendChild(child);

      folded.dispatchEvent(new FocusEvent('focusin'));
      await microtasksFinished();
      assertEquals(1, windowProxy.getCallCount('setTimeout'));

      // Focus moves to another element inside the rail.
      folded.dispatchEvent(new FocusEvent('focusout', {relatedTarget: child}));
      await microtasksFinished();
      assertEquals(0, windowProxy.getCallCount('clearTimeout'));

      // Focus leaves the rail.
      folded.dispatchEvent(new FocusEvent('focusout', {relatedTarget: null}));
      await microtasksFinished();
      assertEquals(1, windowProxy.getCallCount('clearTimeout'));
      assertEquals(42, windowProxy.getArgs('clearTimeout')[0]);
    });

    test(
        'keeps hover/focus interval when focus moves within the rail',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;
          const child = document.createElement('button');
          folded.appendChild(child);

          // Focus at t=100, move focus within the rail at t=300.
          windowProxy.setResultFor('now', 100);
          folded.dispatchEvent(new FocusEvent('focusin'));
          windowProxy.setResultFor('now', 300);
          folded.dispatchEvent(
              new FocusEvent('focusout', {relatedTarget: child}));
          folded.dispatchEvent(new FocusEvent('focusin'));
          await microtasksFinished();

          // Expand via keyboard at t=1000.
          windowProxy.setResultFor('now', 1000);
          folded.fire('expand-rail', new MouseEvent('click'));
          await microtasksFinished();

          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand',
                  900));
        });

    test(
        'cancels pending preload timer and expands immediately on click',
        async () => {
          loadTimeData.overrideValues({
            threadsRailPreloadDebounceMs: 100,
          });
          windowProxy.setResultFor('setTimeout', 42);
          await createLeftHandSide();

          const folded = leftHandSide.$.folded;

          folded.dispatchEvent(new Event('pointerenter'));
          await microtasksFinished();
          assertEquals(1, windowProxy.getCallCount('setTimeout'));
          assertEquals(0, windowProxy.getCallCount('ensureLazyLoaded'));

          folded.click();
          await microtasksFinished();
          assertEquals(1, windowProxy.getCallCount('clearTimeout'));
          assertEquals(42, windowProxy.getArgs('clearTimeout')[0]);
          assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));
          assertTrue(!!getExpandedIframe());
        });

    test(
        'does not restart timer on repeated pointerenter or focusin while active',
        async () => {
          loadTimeData.overrideValues({
            threadsRailPreloadDebounceMs: 100,
          });
          windowProxy.setResultFor('setTimeout', 42);
          await createLeftHandSide();

          const folded = leftHandSide.$.folded;

          folded.dispatchEvent(new Event('pointerenter'));
          await microtasksFinished();
          assertEquals(1, windowProxy.getCallCount('setTimeout'));

          folded.dispatchEvent(new Event('pointerenter'));
          folded.dispatchEvent(new Event('focusin'));
          await microtasksFinished();
          assertEquals(1, windowProxy.getCallCount('setTimeout'));
        });

    test('cancels pending preload timer when disconnected', async () => {
      loadTimeData.overrideValues({
        threadsRailPreloadDebounceMs: 100,
      });
      windowProxy.setResultFor('setTimeout', 42);
      await createLeftHandSide();

      const folded = leftHandSide.$.folded;

      folded.dispatchEvent(new Event('pointerenter'));
      await microtasksFinished();
      assertEquals(1, windowProxy.getCallCount('setTimeout'));

      leftHandSide.remove();
      assertEquals(1, windowProxy.getCallCount('clearTimeout'));
      assertEquals(42, windowProxy.getArgs('clearTimeout')[0]);
    });

    test(
        'waits for ensureLazyLoaded before stamping expanded iframe',
        async () => {
          const lazyLoadResolver = new PromiseResolver<void>();
          windowProxy.setResultFor(
              'ensureLazyLoaded', lazyLoadResolver.promise);
          await createLeftHandSide();

          const folded = leftHandSide.$.folded;
          folded.click();
          await microtasksFinished();
          assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));
          assertFalse(!!getExpandedIframe());

          lazyLoadResolver.resolve();
          await microtasksFinished();
          assertTrue(!!getExpandedIframe());
        });
  });

  suite('ErrorHandling', () => {
    test('shows error view immediately when offline on expand', async () => {
      loadTimeData.overrideValues({
        threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
      });
      windowProxy.setResultFor('onLine', false);
      await createLeftHandSide();

      const folded = leftHandSide.$.folded;
      await expandLeftHandSide();

      assertFalse(!!getGhostLoader());
      const errorView = getErrorView();
      assertTrue(!!errorView);
      assertTrue(isErrorViewVisible());
      assertTrue(folded.inert);
      assertHostWidth(261);
      assertEquals('region', errorView.getAttribute('role'));
      assertEquals(
          loadTimeData.getString('aimThreadsHistoryLabel'),
          errorView.getAttribute('aria-label'));
      assertEquals('261px', errorView.style.width);

      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.LoadError',
              ThreadsRailLoadError.OFFLINE));
      assertEquals(0, windowProxy.getCallCount('setTimeout'));
      assertEquals(0, windowProxy.getCallCount('ensureLazyLoaded'));
      assertFalse(!!getExpandedIframe());
    });

    test('shows error view after load timeout', async () => {
      loadTimeData.overrideValues({
        threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
      });
      windowProxy.setResultFor('setTimeout', 7);
      windowProxy.setResultFor('now', 100);
      await createLeftHandSide();
      await expandLeftHandSide();

      assertTrue(isGhostLoaderVisible());
      assertEquals(1, windowProxy.getCallCount('setTimeout'));
      const [callback, duration] = windowProxy.getArgs('setTimeout')[0];
      assertEquals(EXPANDED_LHS_LOAD_TIMEOUT_MS, duration);

      windowProxy.setResultFor('now', 30100);
      callback();
      await microtasksFinished();

      assertFalse(!!getGhostLoader());
      assertTrue(isErrorViewVisible());
      const expanded = getExpandedIframe();
      assertTrue(!!expanded);
      assertTrue(expanded.inert);
      assertEquals('visible', getComputedStyle(expanded).visibility);
      assertEquals('0', getComputedStyle(expanded).opacity);
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.LoadError',
              ThreadsRailLoadError.TIMEOUT));
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.GhostLoaderShownDuration',
              EXPANDED_LHS_LOAD_TIMEOUT_MS));
      assertEquals(1, windowProxy.getCallCount('clearTimeout'));
      assertEquals(7, windowProxy.getArgs('clearTimeout')[0]);
    });

    test(
        'does not start load timeout when threadsRailLoadTimeoutMs is 0',
        async () => {
          windowProxy.setResultFor('setTimeout', 7);
          windowProxy.setResultFor('now', 100);
          await createLeftHandSide();
          await expandLeftHandSide();

          assertEquals(0, windowProxy.getCallCount('setTimeout'));
          assertTrue(isGhostLoaderVisible());
          assertFalse(!!getErrorView());
          assertEquals(0, metrics.count('NewTabPage.ThreadsRail.LoadError'));

          windowProxy.setResultFor('now', 500);
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY});
          await microtasksFinished();

          assertFalse(isGhostLoaderVisible());
          const expanded = getExpandedIframe();
          assertTrue(!!expanded);
          assertFalse(expanded.inert);
          assertEquals('1', getComputedStyle(expanded).opacity);
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.GhostLoaderShownDuration', 400));
        });

    test(
        'does not start load timeout when threadsRailLoadTimeoutMs is negative',
        async () => {
          loadTimeData.overrideValues({
            threadsRailLoadTimeoutMs: -1,
          });
          windowProxy.setResultFor('setTimeout', 7);
          await createLeftHandSide();
          await expandLeftHandSide();

          assertEquals(0, windowProxy.getCallCount('setTimeout'));
          assertTrue(isGhostLoaderVisible());
          assertFalse(!!getErrorView());
          assertEquals(0, metrics.count('NewTabPage.ThreadsRail.LoadError'));
        });

    test('cancels load timeout when iframe is ready', async () => {
      loadTimeData.overrideValues({
        threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
      });
      windowProxy.setResultFor('setTimeout', 7);
      await createLeftHandSide();
      await expandLeftHandSide();

      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY});
      await microtasksFinished();

      assertEquals(1, windowProxy.getCallCount('clearTimeout'));
      assertEquals(7, windowProxy.getArgs('clearTimeout')[0]);
      const expanded = getExpandedIframe();
      assertTrue(!!expanded);
      assertFalse(expanded.inert);
      assertEquals('1', getComputedStyle(expanded).opacity);
      assertFalse(!!getErrorView());
    });

    test('cancels load timeout when collapsed from ghost loader', async () => {
      loadTimeData.overrideValues({
        threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
      });
      windowProxy.setResultFor('setTimeout', 7);
      await createLeftHandSide();
      await expandLeftHandSide();

      const closeButton = getGhostLoaderHeader().$.closeButton;
      closeButton.click();
      await microtasksFinished();

      assertEquals(1, windowProxy.getCallCount('clearTimeout'));
      assertEquals(7, windowProxy.getArgs('clearTimeout')[0]);
      assertFalse(!!getErrorView());
      assertEquals(0, metrics.count('NewTabPage.ThreadsRail.LoadError'));
    });

    test('cancels load timeout when disconnected', async () => {
      loadTimeData.overrideValues({
        threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
      });
      windowProxy.setResultFor('setTimeout', 7);
      await createLeftHandSide();
      await expandLeftHandSide();

      leftHandSide.remove();

      assertEquals(1, windowProxy.getCallCount('clearTimeout'));
      assertEquals(7, windowProxy.getArgs('clearTimeout')[0]);
    });

    test(
        'ignores stale NTP_LHS_READY from discarded iframe after retry',
        async () => {
          loadTimeData.overrideValues({
            threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
          });
          windowProxy.setResultFor('setTimeout', 7);
          await createLeftHandSide();
          await expandLeftHandSide();

          const oldIframe = getExpandedIframe();
          const oldIframeWindow = getExpandedIframeWindow();
          assertTrue(!!oldIframe);
          const [callback] = windowProxy.getArgs('setTimeout')[0];
          callback();
          await microtasksFinished();
          assertTrue(isErrorViewVisible());

          const lazyLoadResolver = new PromiseResolver<void>();
          windowProxy.setResultFor(
              'ensureLazyLoaded', lazyLoadResolver.promise);
          const retryButton =
              getErrorViewShadowRoot().querySelector<HTMLElement>(
                  '#retryButton');
          assertTrue(!!retryButton);
          retryButton.click();
          await leftHandSide.updateComplete;
          assertFalse(!!getExpandedIframe());

          postLhsMessage(
              {type: NtpLhsMessageType.NTP_LHS_READY}, EXPANDED_LHS_ORIGIN,
              oldIframeWindow);
          lazyLoadResolver.resolve();
          await microtasksFinished();

          assertTrue(isGhostLoaderVisible());
          const newIframe = getExpandedIframe();
          assertTrue(!!newIframe);
          assertNotEquals(oldIframe, newIframe);
          assertFalse(leftHandSide.hasAttribute('is-expanded-ready_'));
          assertTrue(newIframe.inert);
          assertEquals('0', getComputedStyle(newIframe).opacity);
        });

    test('reloads expanded iframe on retry when back online', async () => {
      loadTimeData.overrideValues({
        threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
      });
      windowProxy.setResultFor('onLine', false);
      await createLeftHandSide();
      await expandLeftHandSide();

      const errorView = getErrorView();
      assertTrue(!!errorView);
      assertTrue(isErrorViewVisible());
      assertFalse(!!getExpandedIframe());
      const ensureLazyLoadedCalls =
          windowProxy.getCallCount('ensureLazyLoaded');

      windowProxy.setResultFor('onLine', true);
      windowProxy.setResultFor('setTimeout', 7);
      const retryButton =
          getErrorViewShadowRoot().querySelector<HTMLElement>('#retryButton');
      assertTrue(!!retryButton);
      retryButton.click();
      await microtasksFinished();

      assertEquals(
          1, metrics.count('NewTabPage.ThreadsRail.LoadErrorRetried', true));
      assertFalse(!!getErrorView());
      assertTrue(isGhostLoaderVisible());
      assertEquals(
          ensureLazyLoadedCalls + 1,
          windowProxy.getCallCount('ensureLazyLoaded'));
      const newIframe = getExpandedIframe();
      assertTrue(!!newIframe);
      assertEquals(1, windowProxy.getCallCount('setTimeout'));
      assertEquals(
          EXPANDED_LHS_LOAD_TIMEOUT_MS,
          windowProxy.getArgs('setTimeout')[0][1]);

      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
      await microtasksFinished();
      assertFalse(newIframe.inert);
      assertEquals('1', getComputedStyle(newIframe).opacity);
      assertFalse(isGhostLoaderVisible());
      assertHostWidth(320);
    });

    test('replaces failed iframe on retry after load timeout', async () => {
      loadTimeData.overrideValues({
        threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
      });
      windowProxy.setResultFor('setTimeout', 7);
      await createLeftHandSide();
      await expandLeftHandSide();

      const oldIframe = getExpandedIframe();
      assertTrue(!!oldIframe);
      const [callback] = windowProxy.getArgs('setTimeout')[0];
      callback();
      await microtasksFinished();

      const errorView = getErrorView();
      assertTrue(!!errorView);
      assertTrue(isErrorViewVisible());

      const retryButton =
          getErrorViewShadowRoot().querySelector<HTMLElement>('#retryButton');
      assertTrue(!!retryButton);
      retryButton.click();
      await microtasksFinished();

      assertEquals(
          1, metrics.count('NewTabPage.ThreadsRail.LoadErrorRetried', true));
      assertFalse(!!getErrorView());
      assertTrue(isGhostLoaderVisible());
      const newIframe = getExpandedIframe();
      assertTrue(!!newIframe);
      assertNotEquals(oldIframe, newIframe);

      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
      await microtasksFinished();
      assertFalse(newIframe.inert);
      assertEquals('1', getComputedStyle(newIframe).opacity);
    });

    test('stays on error view when retrying while offline', async () => {
      windowProxy.setResultFor('onLine', false);
      await createLeftHandSide();
      await expandLeftHandSide();

      const errorView = getErrorView();
      assertTrue(!!errorView);
      assertFalse(!!getExpandedIframe());
      const ensureLazyLoadedCalls =
          windowProxy.getCallCount('ensureLazyLoaded');

      const retryButton =
          getErrorViewShadowRoot().querySelector<HTMLElement>('#retryButton');
      assertTrue(!!retryButton);
      retryButton.click();
      await microtasksFinished();

      assertEquals(
          1, metrics.count('NewTabPage.ThreadsRail.LoadErrorRetried', true));
      assertTrue(isErrorViewVisible());
      assertFalse(!!getExpandedIframe());
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.LoadError',
              ThreadsRailLoadError.OFFLINE));
      assertEquals(1, metrics.count('NewTabPage.ThreadsRail.LoadError'));
      assertEquals(
          ensureLazyLoadedCalls, windowProxy.getCallCount('ensureLazyLoaded'));
    });

    test(
        'closes rail from error view close button and reloads on re-expand',
        async () => {
          windowProxy.setResultFor('onLine', false);
          await createLeftHandSide();

          const folded = leftHandSide.$.folded;
          const collapsedWidth = folded.offsetWidth;
          await expandLeftHandSide();

          assertFalse(!!getExpandedIframe());
          const errorView = getErrorView();
          assertTrue(!!errorView);
          assertTrue(isErrorViewVisible());
          const closeButton = getErrorViewHeader().$.closeButton;

          closeButton.click();
          await microtasksFinished();
          assertFalse(folded.inert);
          assertEquals('visible', getComputedStyle(folded).visibility);
          assertFalse(!!getErrorView());
          assertHostWidth(collapsedWidth);

          windowProxy.setResultFor('onLine', true);
          await expandLeftHandSide();
          assertTrue(isGhostLoaderVisible());
          assertFalse(!!getErrorView());
          const newIframe = getExpandedIframe();
          assertTrue(!!newIframe);
          assertEquals(1, metrics.count('NewTabPage.ThreadsRail.LoadError'));
        });

    test(
        'clears error state and failed iframe when error view closes',
        async () => {
          loadTimeData.overrideValues({
            threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
          });
          windowProxy.setResultFor('setTimeout', 7);
          await createLeftHandSide();
          await expandLeftHandSide();

          const oldIframe = getExpandedIframe();
          assertTrue(!!oldIframe);
          const [callback] = windowProxy.getArgs('setTimeout')[0];
          callback();
          await microtasksFinished();
          assertTrue(isErrorViewVisible());

          getErrorViewHeader().$.closeButton.click();
          await microtasksFinished();
          assertFalse(!!getErrorView());
          assertFalse(!!getExpandedIframe());

          await expandLeftHandSide();
          assertTrue(isGhostLoaderVisible());
          const newIframe = getExpandedIframe();
          assertTrue(!!newIframe);
          assertNotEquals(oldIframe, newIframe);
        });

    test('keeps error view on re-expand while still offline', async () => {
      windowProxy.setResultFor('onLine', false);
      await createLeftHandSide();
      await expandLeftHandSide();

      assertFalse(!!getExpandedIframe());
      const errorView = getErrorView();
      assertTrue(!!errorView);
      const closeButton = getErrorViewHeader().$.closeButton;

      closeButton.click();
      await microtasksFinished();
      assertFalse(!!getErrorView());

      await expandLeftHandSide();
      assertTrue(isErrorViewVisible());
      assertFalse(!!getGhostLoader());
      assertEquals(
          2,
          metrics.count(
              'NewTabPage.ThreadsRail.LoadError',
              ThreadsRailLoadError.OFFLINE));
      assertEquals(2, metrics.count('NewTabPage.ThreadsRail.LoadError'));
      assertFalse(!!getExpandedIframe());
    });

    test(
        'does not preload iframe while offline and loads normally once online',
        async () => {
          windowProxy.setResultFor('onLine', false);
          await createLeftHandSide();

          const folded = leftHandSide.$.folded;
          folded.dispatchEvent(new Event('pointerenter'));
          await microtasksFinished();
          assertFalse(!!getExpandedIframe());
          assertEquals(0, windowProxy.getCallCount('ensureLazyLoaded'));
          assertEquals(0, windowProxy.getCallCount('setTimeout'));

          windowProxy.setResultFor('onLine', true);
          await expandLeftHandSide();
          assertTrue(isGhostLoaderVisible());
          assertFalse(!!getErrorView());
          const expanded = getExpandedIframe();
          assertTrue(!!expanded);

          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
          await microtasksFinished();
          assertFalse(expanded.inert);
          assertEquals('1', getComputedStyle(expanded).opacity);
          assertEquals(0, metrics.count('NewTabPage.ThreadsRail.LoadError'));
        });

    test(
        'keeps loading after timeout and shows ready iframe on retry',
        async () => {
          loadTimeData.overrideValues({
            threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
          });
          windowProxy.setResultFor('setTimeout', 7);
          await createLeftHandSide();
          await expandLeftHandSide();

          const oldIframe = getExpandedIframe();
          assertTrue(!!oldIframe);
          const [callback] = windowProxy.getArgs('setTimeout')[0];
          callback();
          await microtasksFinished();
          assertTrue(isErrorViewVisible());
          assertEquals(oldIframe, getExpandedIframe());

          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
          await microtasksFinished();
          assertTrue(isErrorViewVisible());
          assertFalse(getErrorView()!.inert);
          assertTrue(oldIframe.inert);
          assertEquals('hidden', getComputedStyle(oldIframe).visibility);
          assertEquals('0', getComputedStyle(oldIframe).opacity);
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.ExpandedIframeLoaded', true));
          assertEquals(
              0, metrics.count('NewTabPage.ThreadsRail.ExpandedShown'));

          const ensureLazyLoadedCalls =
              windowProxy.getCallCount('ensureLazyLoaded');
          const setTimeoutCalls = windowProxy.getCallCount('setTimeout');
          const retryButton =
              getErrorViewShadowRoot().querySelector<HTMLElement>(
                  '#retryButton');
          assertTrue(!!retryButton);
          retryButton.click();
          await microtasksFinished();

          assertFalse(!!getErrorView());
          assertFalse(isGhostLoaderVisible());
          assertEquals(oldIframe, getExpandedIframe());
          assertFalse(oldIframe.inert);
          assertEquals('visible', getComputedStyle(oldIframe).visibility);
          assertEquals('1', getComputedStyle(oldIframe).opacity);
          assertHostWidth(320);
          assertEquals(
              1, metrics.count('NewTabPage.ThreadsRail.ExpandedShown', true));
          assertEquals(
              ensureLazyLoadedCalls,
              windowProxy.getCallCount('ensureLazyLoaded'));
          assertEquals(setTimeoutCalls, windowProxy.getCallCount('setTimeout'));
        });

    test(
        'preserves background-loaded iframe when closing error view',
        async () => {
          loadTimeData.overrideValues({
            threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
          });
          windowProxy.setResultFor('setTimeout', 7);
          await createLeftHandSide();
          await expandLeftHandSide();

          const oldIframe = getExpandedIframe();
          assertTrue(!!oldIframe);
          const [callback] = windowProxy.getArgs('setTimeout')[0];
          callback();
          await microtasksFinished();

          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
          await microtasksFinished();
          assertTrue(isErrorViewVisible());

          getErrorViewHeader().$.closeButton.click();
          await microtasksFinished();
          assertFalse(!!getErrorView());
          assertEquals(oldIframe, getExpandedIframe());
          assertTrue(oldIframe.inert);

          await expandLeftHandSide();
          assertFalse(isGhostLoaderVisible());
          assertFalse(!!getErrorView());
          assertEquals(oldIframe, getExpandedIframe());
          assertFalse(oldIframe.inert);
          assertHostWidth(320);
        });

    test('positions error view close tooltip and labels', async () => {
      document.documentElement.dir = 'rtl';
      windowProxy.setResultFor('onLine', false);
      await createLeftHandSide();
      await expandLeftHandSide();

      const errorView = getErrorView();
      assertTrue(!!errorView);
      const header = getErrorViewHeader();
      const closeButton = header.$.closeButton;
      const closeTooltip = header.$.closeTooltip;
      assertEquals('closeButton', closeTooltip.for);
      assertEquals(TooltipPosition.LEFT, closeTooltip.position);
      assertEquals(
          loadTimeData.getString('aimThreadsCloseSidebarLabel'),
          closeTooltip.textContent.trim());

      closeTooltip.show();
      const closeButtonRect = closeButton.getBoundingClientRect();
      const tooltipRect = closeTooltip.$.tooltip.getBoundingClientRect();
      const errorViewRect = errorView.getBoundingClientRect();
      assertNear(
          closeButtonRect.left - 16, tooltipRect.right, LAYOUT_TOLERANCE_PX);
      // The close button sits 12px from the rail's edge (matching
      // lhs_ghost_loader.css) and the tooltip 16px from the button, so in RTL
      // the tooltip ends outside of the error view.
      assertTrue(tooltipRect.right < errorViewRect.left);
    });
  });

  suite('Navigation', () => {
    test('handles NTP_LHS_NEW_THREAD message', async () => {
      await createLeftHandSide();
      await expandLeftHandSide();

      const whenOpenComposebox =
          eventToPromise('open-composebox', leftHandSide);
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_NEW_THREAD});
      await whenOpenComposebox;
    });

    test('handles NTP_LHS_NAVIGATE message', async () => {
      await createLeftHandSide();
      await expandLeftHandSide();

      const targetUrl = 'https://www.google.com/search?q=hello';
      postLhsMessage({
        type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
        url: targetUrl,
      });

      assertEquals(1, windowProxy.getCallCount('navigate'));
      assertEquals(targetUrl, windowProxy.getArgs('navigate')[0]);
    });

    test(
        'ignores NTP_LHS_NAVIGATE with invalid or non-http(s) URL',
        async () => {
          await createLeftHandSide();
          await expandLeftHandSide();

          postLhsMessage({
            type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
            url: 'javascript:alert(1)',
          });
          postLhsMessage({
            type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
            url: 'not a valid url',
          });

          assertEquals(0, windowProxy.getCallCount('navigate'));
        });

    async function setupExpandedWithFadeAnimations() {
      loadTimeData.overrideValues({
        enableThreadsRailBrandmarkOverlay: true,
      });
      await createLeftHandSide();
      leftHandSide.isDark = false;
      leftHandSide.doodle = null;
      await expandLeftHandSide();
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
      await microtasksFinished();

      const expanded = getExpandedIframe()!;
      const brandmark = getBrandmark();
      assertEquals('1', getComputedStyle(expanded).opacity);
      assertEquals('1', getComputedStyle(brandmark).opacity);
      document.documentElement.style.setProperty(
          '--cr-animations-disabled', '0');
      return {expanded, brandmark};
    }

    test(
        'does not fade out on atvm=4 when animations are disabled',
        async () => {
          loadTimeData.overrideValues({
            enableThreadsRailBrandmarkOverlay: true,
          });
          await createLeftHandSide();
          leftHandSide.isDark = false;
          leftHandSide.doodle = null;
          await expandLeftHandSide();
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
          await microtasksFinished();

          const expanded = getExpandedIframe()!;
          const brandmark = getBrandmark();
          const targetUrl = `${EXPANDED_LHS_ORIGIN}/search?q=hello&atvm=4`;

          postLhsMessage({
            type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
            url: targetUrl,
          });

          assertEquals(0, windowProxy.getCallCount('setTimeout'));
          assertEquals(1, windowProxy.getCallCount('navigate'));
          assertEquals(targetUrl, windowProxy.getArgs('navigate')[0]);

          await microtasksFinished();
          assertFalse(leftHandSide.hasAttribute('is-navigating_'));
          assertFalse(expanded.inert);
          assertFalse(brandmark.inert);
          assertEquals('1', getComputedStyle(expanded).opacity);
          assertEquals('visible', getComputedStyle(expanded).visibility);
          assertEquals('1', getComputedStyle(brandmark).opacity);
          assertEquals('visible', getComputedStyle(brandmark).visibility);
        });

    test(
        'fades out expanded rail and brandmark on same-origin atvm=4 navigation',
        async () => {
          const {expanded, brandmark} = await setupExpandedWithFadeAnimations();
          windowProxy.setResultFor('setTimeout', 42);
          const targetUrl = `${EXPANDED_LHS_ORIGIN}/search?q=hello&atvm=4`;

          postLhsMessage({
            type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
            url: targetUrl,
          });

          await microtasksFinished();
          assertTrue(leftHandSide.hasAttribute('is-navigating_'));
          assertTrue(leftHandSide.hasAttribute('is-expanded_'));
          assertEquals(expanded, getExpandedIframe());
          assertFalse(expanded.hidden);
          assertTrue(expanded.inert);
          assertTrue(brandmark.inert);
          for (const element of [expanded, brandmark]) {
            const style = getComputedStyle(element);
            assertEquals('opacity, visibility', style.transitionProperty);
            assertEquals('0.3s, 0s', style.transitionDuration);
            assertEquals(
                'cubic-bezier(0.3, 0, 1, 1), ease',
                style.transitionTimingFunction);
            assertEquals('0s, 0.3s', style.transitionDelay);
            for (const animation of element.getAnimations()) {
              animation.finish();
            }
            assertEquals('0', style.opacity);
            assertEquals('hidden', style.visibility);
          }

          document.documentElement.style.setProperty(
              '--cr-animations-disabled', '1');
          for (const element of [expanded, brandmark]) {
            assertEquals('0s', getComputedStyle(element).transitionDuration);
          }
        });

    test(
        'does not fade out for non-atvm=4, cross-origin, collapsed, or new thread',
        async () => {
          loadTimeData.overrideValues({
            enableThreadsRailBrandmarkOverlay: true,
          });
          await createLeftHandSide();
          leftHandSide.isDark = false;
          leftHandSide.doodle = null;
          await expandLeftHandSide();
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
          await microtasksFinished();

          const expanded = getExpandedIframe()!;
          const brandmark = getBrandmark();
          // Flush expanded style while --cr-animations-disabled is still '1'
          // so enabling animations does not start a delayed expand transition.
          assertEquals('1', getComputedStyle(expanded).opacity);
          assertEquals('1', getComputedStyle(brandmark).opacity);
          document.documentElement.style.setProperty(
              '--cr-animations-disabled', '0');

          const nonFadingUrls = [
            `${EXPANDED_LHS_ORIGIN}/search?q=hello`,
            `${EXPANDED_LHS_ORIGIN}/search?q=hello&atvm=1`,
            `${EXPANDED_LHS_ORIGIN}/search?q=hello&atvm=2`,
            'https://example.com/search?atvm=4',
          ];
          for (const [index, url] of nonFadingUrls.entries()) {
            postLhsMessage({
              type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
              url,
            });
            await microtasksFinished();
            assertEquals(0, windowProxy.getCallCount('setTimeout'));
            assertEquals(index + 1, windowProxy.getCallCount('navigate'));
            assertEquals(url, windowProxy.getArgs('navigate')[index]);
            assertFalse(leftHandSide.hasAttribute('is-navigating_'));
            assertFalse(expanded.inert);
            assertEquals('1', getComputedStyle(expanded).opacity);
            assertEquals('visible', getComputedStyle(expanded).visibility);
            assertFalse(brandmark.inert);
            assertEquals('1', getComputedStyle(brandmark).opacity);
            assertEquals('visible', getComputedStyle(brandmark).visibility);
          }

          // NTP_LHS_NEW_THREAD while expanded does not trigger navigation fade.
          const whenOpenComposebox =
              eventToPromise('open-composebox', leftHandSide);
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_NEW_THREAD});
          await whenOpenComposebox;
          await microtasksFinished();
          assertEquals(0, windowProxy.getCallCount('setTimeout'));
          assertFalse(leftHandSide.hasAttribute('is-navigating_'));
          assertFalse(expanded.inert);
          assertEquals('1', getComputedStyle(expanded).opacity);
          assertFalse(brandmark.inert);
          assertEquals('1', getComputedStyle(brandmark).opacity);

          // Collapsing to view_=folded and receiving atvm=4 navigation does not
          // set is-navigating_.
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          await microtasksFinished();
          assertEquals('folded', leftHandSide.getAttribute('view_'));

          const foldedNavUrl = `${EXPANDED_LHS_ORIGIN}/search?q=folded&atvm=4`;
          postLhsMessage({
            type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
            url: foldedNavUrl,
          });
          await microtasksFinished();
          assertEquals(0, windowProxy.getCallCount('setTimeout'));
          assertEquals(
              nonFadingUrls.length + 1, windowProxy.getCallCount('navigate'));
          assertEquals(
              foldedNavUrl,
              windowProxy.getArgs('navigate')[nonFadingUrls.length]);
          assertFalse(leftHandSide.hasAttribute('is-navigating_'));
          assertFalse(brandmark.inert);
          assertEquals('1', getComputedStyle(brandmark).opacity);
          assertEquals('visible', getComputedStyle(brandmark).visibility);
        });

    test(
        'delays same-origin atvm=4 navigation for fade-out when animations ' +
            'enabled',
        async () => {
          const {expanded, brandmark} = await setupExpandedWithFadeAnimations();
          windowProxy.setResultFor('setTimeout', 42);

          const targetUrl = `${EXPANDED_LHS_ORIGIN}/search?q=hello&atvm=4`;
          postLhsMessage({
            type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
            url: targetUrl,
          });

          assertEquals(0, windowProxy.getCallCount('navigate'));
          assertEquals(1, windowProxy.getCallCount('setTimeout'));
          const [callback, duration] = windowProxy.getArgs('setTimeout')[0];
          assertEquals(300, duration);
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.ExpandedAction',
                  ThreadsRailExpandedAction.NAVIGATE_CLICKED));

          await microtasksFinished();
          assertTrue(leftHandSide.hasAttribute('is-navigating_'));
          assertTrue(leftHandSide.hasAttribute('is-expanded_'));
          assertTrue(expanded.inert);
          assertTrue(brandmark.inert);
          assertEquals(
              '0.3s, 0s', getComputedStyle(expanded).transitionDuration);
          assertEquals(
              '0.3s, 0s', getComputedStyle(brandmark).transitionDuration);
          assertEquals(0, windowProxy.getCallCount('navigate'));

          callback();
          assertEquals(1, windowProxy.getCallCount('navigate'));
          assertEquals(targetUrl, windowProxy.getArgs('navigate')[0]);
          assertTrue(leftHandSide.hasAttribute('is-navigating_'));

          const secondTargetUrl = `${EXPANDED_LHS_ORIGIN}/search?q=next&atvm=4`;
          postLhsMessage({
            type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
            url: secondTargetUrl,
          });
          assertEquals(1, windowProxy.getCallCount('setTimeout'));
          assertEquals(1, windowProxy.getCallCount('navigate'));
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.ExpandedAction',
                  ThreadsRailExpandedAction.NAVIGATE_CLICKED));
        });

    test('ignores subsequent NTP_LHS_NAVIGATE while fading out', async () => {
      await setupExpandedWithFadeAnimations();
      windowProxy.setResultFor('setTimeout', 42);

      const url1 = `${EXPANDED_LHS_ORIGIN}/search?q=first&atvm=4`;
      const url2 = `${EXPANDED_LHS_ORIGIN}/search?q=second&atvm=4`;
      const url3 = `${EXPANDED_LHS_ORIGIN}/search?q=other`;
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_NAVIGATE, url: url1});
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_NAVIGATE, url: url2});
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_NAVIGATE, url: url3});

      assertEquals(1, windowProxy.getCallCount('setTimeout'));
      assertEquals(0, windowProxy.getCallCount('clearTimeout'));
      assertEquals(0, windowProxy.getCallCount('navigate'));
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.ExpandedAction',
              ThreadsRailExpandedAction.NAVIGATE_CLICKED));

      const [callback] = windowProxy.getArgs('setTimeout')[0];
      callback();
      assertEquals(1, windowProxy.getCallCount('navigate'));
      assertEquals(url1, windowProxy.getArgs('navigate')[0]);
      await microtasksFinished();
      assertTrue(leftHandSide.hasAttribute('is-navigating_'));
    });

    test('cancels pending delayed navigation on NTP_LHS_CLOSE', async () => {
      await setupExpandedWithFadeAnimations();
      windowProxy.setResultFor('setTimeout', 42);

      postLhsMessage({
        type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
        url: `${EXPANDED_LHS_ORIGIN}/search?q=hello&atvm=4`,
      });
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
      await microtasksFinished();

      assertEquals(1, windowProxy.getCallCount('clearTimeout'));
      assertEquals(42, windowProxy.getArgs('clearTimeout')[0]);
      assertFalse(leftHandSide.hasAttribute('is-navigating_'));
      assertEquals(0, windowProxy.getCallCount('navigate'));
    });

    test(
        'navigates immediately on atvm=4 after same-turn NTP_LHS_CLOSE',
        async () => {
          await setupExpandedWithFadeAnimations();
          windowProxy.setResultFor('setTimeout', 42);

          const targetUrl = `${EXPANDED_LHS_ORIGIN}/search?q=hello&atvm=4`;
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          postLhsMessage({
            type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
            url: targetUrl,
          });
          await microtasksFinished();

          assertEquals(0, windowProxy.getCallCount('setTimeout'));
          assertEquals(1, windowProxy.getCallCount('navigate'));
          assertEquals(targetUrl, windowProxy.getArgs('navigate')[0]);
          assertFalse(leftHandSide.hasAttribute('is-navigating_'));
        });

    test('cancels pending delayed navigation on disconnect', async () => {
      await setupExpandedWithFadeAnimations();
      windowProxy.setResultFor('setTimeout', 42);

      postLhsMessage({
        type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
        url: `${EXPANDED_LHS_ORIGIN}/search?q=hello&atvm=4`,
      });
      leftHandSide.remove();

      assertEquals(1, windowProxy.getCallCount('clearTimeout'));
      assertEquals(42, windowProxy.getArgs('clearTimeout')[0]);
      assertEquals(0, windowProxy.getCallCount('navigate'));
      await microtasksFinished();
      assertFalse(leftHandSide.hasAttribute('is-navigating_'));
    });

    test(
        'resets navigating state and restores brandmark on NTP_LHS_CLOSE',
        async () => {
          const {brandmark} = await setupExpandedWithFadeAnimations();
          windowProxy.setResultFor('setTimeout', 42);

          postLhsMessage({
            type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
            url: `${EXPANDED_LHS_ORIGIN}/search?q=hello&atvm=4`,
          });
          await microtasksFinished();
          assertTrue(leftHandSide.hasAttribute('is-navigating_'));
          assertTrue(brandmark.inert);
          for (const animation of brandmark.getAnimations()) {
            animation.finish();
          }
          assertEquals('hidden', getComputedStyle(brandmark).visibility);

          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          await microtasksFinished();
          assertFalse(leftHandSide.hasAttribute('is-navigating_'));
          assertFalse(leftHandSide.hasAttribute('is-expanded_'));
          assertFalse(brandmark.inert);
          assertEquals('visible', getComputedStyle(brandmark).visibility);
          assertEquals('1', getComputedStyle(brandmark).opacity);
        });
  });

  suite('Metrics', () => {
    test('records expanded iframe loaded and shown metrics', async () => {
      await createLeftHandSide();
      const folded = leftHandSide.$.folded;

      assertEquals(
          0, metrics.count('NewTabPage.ThreadsRail.ExpandedIframeLoaded'));
      assertEquals(0, metrics.count('NewTabPage.ThreadsRail.ExpandedShown'));

      // Preloading and receiving NTP_LHS_READY while collapsed records
      // ExpandedIframeLoaded once without recording ExpandedShown.
      folded.dispatchEvent(new Event('pointerenter'));
      await microtasksFinished();
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 280});
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count('NewTabPage.ThreadsRail.ExpandedIframeLoaded', true));
      assertEquals(0, metrics.count('NewTabPage.ThreadsRail.ExpandedShown'));

      // First expand records ExpandedShown.
      folded.click();
      await microtasksFinished();
      assertEquals(
          1, metrics.count('NewTabPage.ThreadsRail.ExpandedShown', true));

      // Closing and re-expanding records ExpandedShown again without
      // re-recording ExpandedIframeLoaded.
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
      await microtasksFinished();
      assertEquals(
          1, metrics.count('NewTabPage.ThreadsRail.ExpandedShown', true));

      folded.click();
      await microtasksFinished();
      assertEquals(
          2, metrics.count('NewTabPage.ThreadsRail.ExpandedShown', true));
      assertEquals(
          1,
          metrics.count('NewTabPage.ThreadsRail.ExpandedIframeLoaded', true));
    });

    test(
        'records ExpandedShown once when clicked repeatedly before ready',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          folded.click();
          folded.click();
          await microtasksFinished();
          assertEquals(
              0, metrics.count('NewTabPage.ThreadsRail.ExpandedShown'));

          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
          await microtasksFinished();
          assertEquals(
              1, metrics.count('NewTabPage.ThreadsRail.ExpandedShown', true));
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.ExpandedIframeLoaded', true));
        });

    test('records ExpandedAction metrics', async () => {
      await createLeftHandSide();
      await expandLeftHandSide();
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
      await microtasksFinished();

      // 1. NTP_LHS_NEW_THREAD records NEW_THREAD_CLICKED.
      const whenOpenComposebox =
          eventToPromise('open-composebox', leftHandSide);
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_NEW_THREAD});
      await whenOpenComposebox;
      assertEquals(1, metrics.count('NewTabPage.ThreadsRail.ExpandedAction'));
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.ExpandedAction',
              ThreadsRailExpandedAction.NEW_THREAD_CLICKED));

      // 2. Invalid NTP_LHS_NAVIGATE URLs do not record NAVIGATE_CLICKED, while
      // valid http(s) URLs do.
      postLhsMessage({
        type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
        url: 'javascript:alert(1)',
      });
      postLhsMessage({
        type: NtpLhsMessageType.NTP_LHS_NAVIGATE,
        url: 'https://www.google.com/search?q=hello',
      });
      assertEquals(2, metrics.count('NewTabPage.ThreadsRail.ExpandedAction'));
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.ExpandedAction',
              ThreadsRailExpandedAction.NAVIGATE_CLICKED));

      // 3. NTP_LHS_CLOSE records CLOSE_CLICKED only while expanded.
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
      await microtasksFinished();
      assertEquals(3, metrics.count('NewTabPage.ThreadsRail.ExpandedAction'));
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.ExpandedAction',
              ThreadsRailExpandedAction.CLOSE_CLICKED));
    });

    test(
        'records IframeLoadLatency once from iframe stamp to ready',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          // Hover at t=100 stamps the expanded iframe (no debounce in tests).
          windowProxy.setResultFor('now', 100);
          folded.dispatchEvent(new Event('pointerenter'));
          await microtasksFinished();
          assertTrue(!!getExpandedIframe());

          // Ready at t=400.
          windowProxy.setResultFor('now', 400);
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY});
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count('NewTabPage.ThreadsRail.IframeLoadLatency', 300));

          // A repeated NTP_LHS_READY does not record again.
          windowProxy.setResultFor('now', 900);
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY});
          await microtasksFinished();
          assertEquals(
              1, metrics.count('NewTabPage.ThreadsRail.IframeLoadLatency'));
        });

    test('records GhostLoaderShownDuration until iframe is ready', async () => {
      await createLeftHandSide();
      const folded = leftHandSide.$.folded;

      // Click without prior hover at t=100 shows the ghost loader.
      windowProxy.setResultFor('now', 100);
      folded.click();
      await microtasksFinished();
      assertTrue(isGhostLoaderVisible());
      assertEquals(
          0, metrics.count('NewTabPage.ThreadsRail.GhostLoaderShownDuration'));

      // Ready at t=600 replaces the ghost loader with the expanded iframe.
      windowProxy.setResultFor('now', 600);
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY});
      await microtasksFinished();
      assertFalse(isGhostLoaderVisible());
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.GhostLoaderShownDuration', 500));
      assertEquals(
          1, metrics.count('NewTabPage.ThreadsRail.IframeLoadLatency', 500));
    });

    test('records GhostLoaderShownDuration until collapsed', async () => {
      await createLeftHandSide();
      const folded = leftHandSide.$.folded;

      // Expand at t=100, collapse at t=300 before the iframe is ready.
      windowProxy.setResultFor('now', 100);
      folded.click();
      await microtasksFinished();
      windowProxy.setResultFor('now', 300);
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.GhostLoaderShownDuration', 200));

      // Expand again at t=1000; ready at t=1300 records a second sample.
      windowProxy.setResultFor('now', 1000);
      folded.click();
      await microtasksFinished();
      windowProxy.setResultFor('now', 1300);
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY});
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.GhostLoaderShownDuration', 300));
      assertEquals(
          2, metrics.count('NewTabPage.ThreadsRail.GhostLoaderShownDuration'));
    });

    test(
        'does not record GhostLoaderShownDuration if iframe was ready',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          folded.dispatchEvent(new Event('pointerenter'));
          await microtasksFinished();
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY});
          await microtasksFinished();

          folded.click();
          await microtasksFinished();
          assertFalse(isGhostLoaderVisible());
          assertEquals(
              0,
              metrics.count('NewTabPage.ThreadsRail.GhostLoaderShownDuration'));
        });

    test(
        'records FirstExpandWasPreloaded false if iframe was not ready',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          // Hover stamps the expanded iframe, but it is not ready yet.
          folded.dispatchEvent(new Event('pointerenter'));
          await microtasksFinished();
          folded.click();
          await microtasksFinished();
          assertTrue(isGhostLoaderVisible());
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.FirstExpandWasPreloaded', false));

          // Collapsing and expanding again before the iframe is ready does not
          // record again.
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          await microtasksFinished();
          folded.click();
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count('NewTabPage.ThreadsRail.FirstExpandWasPreloaded'));
        });

    test(
        'records FirstExpandWasPreloaded true if iframe was ready',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          folded.dispatchEvent(new Event('pointerenter'));
          await microtasksFinished();
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY});
          await microtasksFinished();
          assertEquals(
              0,
              metrics.count('NewTabPage.ThreadsRail.FirstExpandWasPreloaded'));

          folded.click();
          await microtasksFinished();
          assertFalse(isGhostLoaderVisible());
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.FirstExpandWasPreloaded', true));

          // Closing and re-expanding does not record again.
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          await microtasksFinished();
          folded.click();
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count('NewTabPage.ThreadsRail.FirstExpandWasPreloaded'));
        });

    test(
        'records longest completed hover in LongestFocusDurationBeforeExpand',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          // Hover for 300ms, leave, then hover for 150ms before expanding.
          windowProxy.setResultFor('now', 100);
          folded.dispatchEvent(new Event('pointerenter'));
          windowProxy.setResultFor('now', 400);
          folded.dispatchEvent(new Event('pointerleave'));
          windowProxy.setResultFor('now', 1000);
          folded.dispatchEvent(new Event('pointerenter'));
          windowProxy.setResultFor('now', 1150);
          folded.click();
          await microtasksFinished();

          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand',
                  300));

          // Subsequent expands do not record again.
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          await microtasksFinished();
          windowProxy.setResultFor('now', 5000);
          folded.click();
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand'));
        });

    test(
        'records active hover in LongestFocusDurationBeforeExpand',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          // Hover for 100ms, leave, then hover for 500ms until expanding.
          windowProxy.setResultFor('now', 100);
          folded.dispatchEvent(new Event('pointerenter'));
          windowProxy.setResultFor('now', 200);
          folded.dispatchEvent(new Event('pointerleave'));
          windowProxy.setResultFor('now', 1000);
          folded.dispatchEvent(new Event('pointerenter'));
          windowProxy.setResultFor('now', 1500);
          folded.click();
          await microtasksFinished();

          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand',
                  500));
        });

    test(
        'keeps hover/focus interval on focusout while still hovered',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          // Focus at t=100, then hover at t=200.
          windowProxy.setResultFor('now', 100);
          folded.dispatchEvent(new FocusEvent('focusin'));
          windowProxy.setResultFor('now', 200);
          folded.dispatchEvent(new Event('pointerenter'));
          await microtasksFinished();

          // Clicking the rail background blurs the focused child before click.
          windowProxy.setResultFor('now', 300);
          folded.dispatchEvent(new FocusEvent('focusout'));
          await microtasksFinished();

          windowProxy.setResultFor('now', 1000);
          folded.click();
          await microtasksFinished();

          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand',
                  900));
        });

    test(
        'keeps hover/focus interval on pointerleave while still focused',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          // Hover at t=100, then focus at t=200.
          windowProxy.setResultFor('now', 100);
          folded.dispatchEvent(new Event('pointerenter'));
          windowProxy.setResultFor('now', 200);
          folded.dispatchEvent(new FocusEvent('focusin'));
          await microtasksFinished();

          // Pointer leaves while the rail keeps focus.
          windowProxy.setResultFor('now', 300);
          folded.dispatchEvent(new Event('pointerleave'));
          await microtasksFinished();

          // Expand via keyboard at t=1000.
          windowProxy.setResultFor('now', 1000);
          folded.fire('expand-rail', new MouseEvent('click'));
          await microtasksFinished();

          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand',
                  900));
        });

    test(
        'does not record LongestFocusDurationBeforeExpand without hover or focus',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          windowProxy.setResultFor('now', 100);
          folded.click();
          await microtasksFinished();

          assertEquals(
              0,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand'));
        });

    test('ends hover/focus interval when document becomes hidden', async () => {
      await createLeftHandSide();
      const folded = leftHandSide.$.folded;

      // Hover at t=100, hide the page at t=400 and show it again at t=2000.
      windowProxy.setResultFor('now', 100);
      folded.dispatchEvent(new Event('pointerenter'));
      windowProxy.setResultFor('now', 400);
      setDocumentHidden(true);
      windowProxy.setResultFor('now', 2000);
      setDocumentHidden(false);

      // Expanding at t=2100 only counts the hover until the page was hidden.
      windowProxy.setResultFor('now', 2100);
      folded.click();
      await microtasksFinished();

      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand', 300));
    });

    test(
        'cancels pending preload timer when document becomes hidden',
        async () => {
          loadTimeData.overrideValues({
            threadsRailPreloadDebounceMs: 100,
          });
          windowProxy.setResultFor('setTimeout', 42);
          await createLeftHandSide();

          const folded = leftHandSide.$.folded;

          folded.dispatchEvent(new Event('pointerenter'));
          await microtasksFinished();
          assertEquals(1, windowProxy.getCallCount('setTimeout'));

          setDocumentHidden(true);
          setDocumentHidden(false);
          assertEquals(1, windowProxy.getCallCount('clearTimeout'));
          assertEquals(42, windowProxy.getArgs('clearTimeout')[0]);
        });

    test(
        'resets hover state when document becomes hidden without pointerleave',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          // Hover at t=100 and hide the page at t=200 without a pointerleave.
          windowProxy.setResultFor('now', 100);
          folded.dispatchEvent(new Event('pointerenter'));
          windowProxy.setResultFor('now', 200);
          setDocumentHidden(true);
          windowProxy.setResultFor('now', 1000);
          setDocumentHidden(false);

          // Focus the rail at t=1000 and blur it at t=1500. The interval ends
          // on focusout, since the stale hover state was reset.
          folded.dispatchEvent(new FocusEvent('focusin'));
          windowProxy.setResultFor('now', 1500);
          folded.dispatchEvent(new FocusEvent('focusout'));
          await microtasksFinished();

          // Expanding at t=5000 only counts the 500ms focus interval.
          windowProxy.setResultFor('now', 5000);
          folded.click();
          await microtasksFinished();

          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand',
                  500));
        });

    test('records LongestFocusDurationWithoutExpand on pagehide', async () => {
      await createLeftHandSide();
      const folded = leftHandSide.$.folded;

      // Hover for 50ms, then for 600ms, without ever expanding.
      windowProxy.setResultFor('now', 100);
      folded.dispatchEvent(new Event('pointerenter'));
      windowProxy.setResultFor('now', 150);
      folded.dispatchEvent(new Event('pointerleave'));
      windowProxy.setResultFor('now', 1000);
      folded.dispatchEvent(new Event('pointerenter'));
      windowProxy.setResultFor('now', 1600);
      folded.dispatchEvent(new Event('pointerleave'));
      await microtasksFinished();

      windowProxy.setResultFor('now', 5000);
      window.dispatchEvent(new Event('pagehide'));

      assertEquals(
          1,
          metrics.count(
              'NewTabPage.ThreadsRail.LongestFocusDurationWithoutExpand', 600));
      assertEquals(
          0,
          metrics.count(
              'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand'));
    });

    test(
        'records active hover in LongestFocusDurationWithoutExpand on pagehide',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          // Still hovered when the page is hidden and then unloaded.
          windowProxy.setResultFor('now', 100);
          folded.dispatchEvent(new Event('pointerenter'));
          await microtasksFinished();
          windowProxy.setResultFor('now', 800);
          setDocumentHidden(true);
          window.dispatchEvent(new Event('pagehide'));
          setDocumentHidden(false);

          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationWithoutExpand',
                  700));
        });

    test(
        'skips LongestFocusDurationWithoutExpand if expanded or never hovered',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          // Never hovered or focused.
          window.dispatchEvent(new Event('pagehide'));
          assertEquals(
              0,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationWithoutExpand'));

          // Hovered, then expanded.
          windowProxy.setResultFor('now', 100);
          folded.dispatchEvent(new Event('pointerenter'));
          windowProxy.setResultFor('now', 400);
          folded.click();
          await microtasksFinished();
          window.dispatchEvent(new Event('pagehide'));
          assertEquals(
              0,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationWithoutExpand'));
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand',
                  300));
        });

    test(
        'does not record latency metrics if document was hidden during interval',
        async () => {
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;

          // Expand at t=50, which stamps the iframe and shows the ghost loader.
          windowProxy.setResultFor('now', 50);
          folded.click();
          await microtasksFinished();
          assertTrue(isGhostLoaderVisible());

          // Document becomes hidden at t=70 and visible again at t=80.
          windowProxy.setResultFor('now', 70);
          setDocumentHidden(true);
          windowProxy.setResultFor('now', 80);
          setDocumentHidden(false);

          // Ready arrives at t=400. Both intervals started at 50 <=
          // lastHiddenTime_ (70), so both samples are skipped.
          windowProxy.setResultFor('now', 400);
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY});
          await microtasksFinished();
          assertFalse(isGhostLoaderVisible());

          assertEquals(
              0, metrics.count('NewTabPage.ThreadsRail.IframeLoadLatency'));
          assertEquals(
              0,
              metrics.count('NewTabPage.ThreadsRail.GhostLoaderShownDuration'));
        });
  });

  suite('GhostLoaderAndBrandmark', () => {
    test(
        'shows ghost loader and expands width before iframe is ready',
        async () => {
          await createLeftHandSide();
          leftHandSide.style.height = '400px';

          const folded = leftHandSide.$.folded;
          assertTrue(folded.offsetWidth > 0 && folded.offsetWidth < 261);
          // The ghost loader is not in the DOM while the rail is folded.
          assertFalse(!!getGhostLoader());

          // Clicking the folded rail before the embedded page is ready hides
          // the folded rail, shows the ghost loader, and expands the host width
          // immediately.
          await expandLeftHandSide();
          const expanded = getExpandedIframe();
          assertTrue(!!expanded);
          assertFalse(expanded.hidden);
          assertTrue(expanded.inert);
          assertEquals('visible', getComputedStyle(expanded).visibility);
          assertEquals('0', getComputedStyle(expanded).opacity);
          assertEquals('hidden', getComputedStyle(folded).visibility);
          const ghostLoader = getGhostLoader();
          assertTrue(!!ghostLoader);
          assertTrue(isGhostLoaderVisible());
          assertEquals('261px', ghostLoader.style.width);
          // The ghost loader exposes a named, busy region to screen readers,
          // while its decorative placeholders stay hidden from the a11y tree.
          // Only the close button is exposed.
          assertEquals('region', ghostLoader.getAttribute('role'));
          assertEquals('true', ghostLoader.getAttribute('aria-busy'));
          assertEquals(
              loadTimeData.getString('aimThreadsHistoryLabel'),
              ghostLoader.getAttribute('aria-label'));
          assertFalse(ghostLoader.hasAttribute('aria-hidden'));
          assertFalse(ghostLoader.inert);
          const ghostLoaderShadowRoot = getGhostLoaderShadowRoot();
          const ghostFooter =
              ghostLoaderShadowRoot.querySelector<HTMLElement>('.ghost-footer');
          assertTrue(!!ghostFooter);
          assertNear(
              leftHandSide.getBoundingClientRect().bottom,
              ghostFooter.getBoundingClientRect().bottom, LAYOUT_TOLERANCE_PX);
          const placeholders = ghostLoaderShadowRoot.querySelectorAll(
              '.ghost-logo, .ghost-actions, .ghost-threads, .ghost-footer');
          assertEquals(4, placeholders.length);
          for (const placeholder of placeholders) {
            assertEquals('true', placeholder.getAttribute('aria-hidden'));
          }
          const header = getGhostLoaderHeader();
          assertFalse(!!header.closest('[aria-hidden]'));
          const closeButton = header.$.closeButton;
          assertFalse(!!closeButton.closest('[aria-hidden]'));
          assertEquals(
              loadTimeData.getString('aimThreadsCloseSidebarLabel'),
              closeButton.getAttribute('aria-label'));
          const closeTooltip = header.$.closeTooltip;
          assertEquals('closeButton', closeTooltip.for);
          assertEquals(TooltipPosition.RIGHT, closeTooltip.position);
          assertEquals(
              loadTimeData.getString('aimThreadsCloseSidebarLabel'),
              closeTooltip.textContent.trim());
          closeTooltip.show();
          assertNear(
              closeButton.getBoundingClientRect().right + 16,
              closeTooltip.$.tooltip.getBoundingClientRect().left,
              LAYOUT_TOLERANCE_PX);
          assertHostWidth(261);

          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
          await microtasksFinished();
          assertFalse(expanded.inert);
          assertEquals('1', getComputedStyle(expanded).opacity);
          assertTrue(folded.inert);
          assertFalse(isGhostLoaderVisible());
          assertHostWidth(320);

          // Collapsing the rail removes the ghost loader from the DOM.
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          await microtasksFinished();
          assertFalse(!!getGhostLoader());
        });

    test(
        'positions ghost loader close tooltip to the left in RTL', async () => {
          document.documentElement.dir = 'rtl';
          await createLeftHandSide();
          await expandLeftHandSide();

          const ghostLoader = getGhostLoader();
          assertTrue(!!ghostLoader);
          const header = getGhostLoaderHeader();
          const closeButton = header.$.closeButton;
          const closeTooltip = header.$.closeTooltip;
          assertEquals(TooltipPosition.LEFT, closeTooltip.position);

          closeTooltip.show();
          const closeButtonRect = closeButton.getBoundingClientRect();
          const tooltipRect = closeTooltip.$.tooltip.getBoundingClientRect();
          const ghostLoaderRect = ghostLoader.getBoundingClientRect();
          assertNear(
              closeButtonRect.left - 16, tooltipRect.right,
              LAYOUT_TOLERANCE_PX);
          assertTrue(tooltipRect.right < ghostLoaderRect.left);
        });

    test(
        'closes rail from ghost loader close button when iframe does not load',
        async () => {
          await createLeftHandSide();

          const folded = leftHandSide.$.folded;
          const collapsedWidth = folded.offsetWidth;

          // The embedded page never sends NTP_LHS_READY, so the ghost loader
          // stays up until the user closes it.
          await expandLeftHandSide();
          const ghostLoader = getGhostLoader();
          assertTrue(!!ghostLoader);
          assertTrue(isGhostLoaderVisible());
          assertTrue(folded.inert);
          assertEquals('auto', getComputedStyle(ghostLoader).pointerEvents);
          const closeButton = getGhostLoaderHeader().$.closeButton;

          closeButton.click();
          await microtasksFinished();
          assertFalse(!!getGhostLoader());
          assertFalse(folded.inert);
          assertEquals('visible', getComputedStyle(folded).visibility);
          assertHostWidth(collapsedWidth);
          const expanded = getExpandedIframe();
          assertTrue(!!expanded);
          assertTrue(expanded.inert);
          assertEquals('visible', getComputedStyle(expanded).visibility);
          assertEquals('0', getComputedStyle(expanded).opacity);

          // If the embedded page loads after the user closed the rail, the rail
          // stays folded and the iframe transitions to visibility: hidden.
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 320});
          await microtasksFinished();
          assertTrue(expanded.inert);
          assertEquals('hidden', getComputedStyle(expanded).visibility);
          assertEquals('0', getComputedStyle(expanded).opacity);
          assertFalse(folded.inert);
          assertHostWidth(collapsedWidth);
        });

    test('aligns ghost loader geometry with Search', async () => {
      for (const enableThreadsRailBrandmarkOverlay of [false, true]) {
        loadTimeData.overrideValues({
          enableThreadsRailBrandmarkOverlay,
        });
        await createLeftHandSide();
        leftHandSide.style.height = '400px';
        await expandLeftHandSide();

        const ghostLoader = getGhostLoader();
        assertTrue(!!ghostLoader);
        const ghostLoaderRect = ghostLoader.getBoundingClientRect();
        const header = getGhostLoaderHeader();
        assertTrue(!!header);
        assertNear(
            88, header.getBoundingClientRect().height, LAYOUT_TOLERANCE_PX);

        const shadowRoot = getGhostLoaderShadowRoot();
        const actions = shadowRoot.querySelector<HTMLElement>('.ghost-actions');
        assertTrue(!!actions);
        assertNear(
            ghostLoaderRect.top + 88, actions.getBoundingClientRect().top,
            LAYOUT_TOLERANCE_PX);
      }

      const shadowRoot = getGhostLoaderShadowRoot();
      const labels = shadowRoot.querySelectorAll<HTMLElement>('.ghost-label');
      assertEquals(3, labels.length);
      // Computed lengths are compared with assertNear because Android's
      // fractional device scale factor rounds them to subpixels
      // (e.g. 17.9974px).
      for (const label of labels) {
        const style = getComputedStyle(label);
        assertNear(18, parseFloat(style.height), LAYOUT_TOLERANCE_PX);
        assertNear(9, parseFloat(style.borderRadius), LAYOUT_TOLERANCE_PX);
      }

      const threads = shadowRoot.querySelector<HTMLElement>('.ghost-threads');
      assertTrue(!!threads);
      const threadsStyle = getComputedStyle(threads);
      assertNear(
          8, parseFloat(threadsStyle.paddingInlineStart), LAYOUT_TOLERANCE_PX);
      assertNear(
          8, parseFloat(threadsStyle.paddingInlineEnd), LAYOUT_TOLERANCE_PX);

      const firstLine = shadowRoot.querySelector<HTMLElement>('.ghost-line');
      assertTrue(!!firstLine);
      // 85% of 221px quantizes to Blink's 1/64px LayoutUnit (187.84375px).
      assertNear(
          (261 - 8 - 8 - 24) * 0.85, firstLine.getBoundingClientRect().width,
          0.1);

      const footerIcon =
          shadowRoot.querySelector<HTMLElement>('.ghost-footer .ghost-icon');
      assertTrue(!!footerIcon);
      assertNear(
          -1, parseFloat(getComputedStyle(footerIcon).marginInlineStart),
          LAYOUT_TOLERANCE_PX);
    });

    test('renders ghost loader menu items from lhsRailConfig', async () => {
      // The default test config renders 2 menu item rows.
      await createLeftHandSide();
      await expandLeftHandSide();
      let shadowRoot = getGhostLoaderShadowRoot();
      let buttons = shadowRoot.querySelectorAll<HTMLElement>(
          '.ghost-actions .ghost-button');
      assertEquals(2, buttons.length);

      // The server count is rendered as-is, with label widths alternating
      // between long and short bars.
      loadTimeData.overrideValues({
        lhsRailConfig: {items: [], ghostLoaderMenuItemCount: 4},
      });
      await createLeftHandSide();
      await expandLeftHandSide();
      shadowRoot = getGhostLoaderShadowRoot();
      buttons = shadowRoot.querySelectorAll<HTMLElement>(
          '.ghost-actions .ghost-button');
      assertEquals(4, buttons.length);
      // Computed widths are compared with assertNear because Android's
      // fractional device scale factor rounds them to subpixels
      // (e.g. 79.9957px).
      const expectedLabelWidthsPx = [112, 98, 112, 98];
      expectedLabelWidthsPx.forEach((expectedWidthPx, i) => {
        const label = buttons[i]?.querySelector<HTMLElement>('.ghost-label');
        assertTrue(!!label);
        assertNear(
            expectedWidthPx, parseFloat(getComputedStyle(label).inlineSize),
            LAYOUT_TOLERANCE_PX);
      });
      for (const button of buttons) {
        assertEquals(
            3, button.querySelectorAll('.ghost-icon .ghost-shimmer').length);
        assertEquals(
            3, button.querySelectorAll('.ghost-label .ghost-shimmer').length);
      }
      // The settings placeholder in the footer is unaffected.
      assertEquals(
          1, shadowRoot.querySelectorAll('.ghost-footer .ghost-button').length);
    });

    test(
        'mounts brandmark overlay and syncs state when overlay flag is enabled',
        async () => {
          loadTimeData.overrideValues({
            enableThreadsRailBrandmarkOverlay: false,
          });
          await createLeftHandSide();
          assertFalse(!!leftHandSide.shadowRoot.querySelector('#brandmark'));
          const foldedWithoutOverlay = leftHandSide.$.folded;
          assertFalse(foldedWithoutOverlay.hideLogo);
          foldedWithoutOverlay.click();
          await microtasksFinished();
          assertEquals(
              'flex',
              getComputedStyle(
                  getGhostLoaderShadowRoot().querySelector('.ghost-logo')!)
                  .display);

          loadTimeData.overrideValues({
            enableThreadsRailBrandmarkOverlay: true,
          });
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;
          assertTrue(folded.hideLogo);
          const brandmark = getBrandmark();
          assertFalse(brandmark.expanded);
          assertFalse(brandmark.isDark);

          // Expanding updates brandmark immediately and omits .ghost-logo.
          folded.click();
          await microtasksFinished();
          assertTrue(isGhostLoaderVisible());
          assertFalse(
              !!getGhostLoaderShadowRoot().querySelector('.ghost-logo'));
          assertTrue(brandmark.expanded);

          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
          leftHandSide.isDark = true;
          leftHandSide.doodle = null;
          await microtasksFinished();
          assertFalse(isGhostLoaderVisible());
          assertTrue(brandmark.expanded);
          assertTrue(brandmark.isDark);

          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          await microtasksFinished();
          assertFalse(brandmark.expanded);
          assertEquals(
              'none', getComputedStyle(brandmark.$.logoButton).pointerEvents);

          window.dispatchEvent(new PointerEvent('pointermove'));
          await microtasksFinished();
          assertEquals(
              'auto', getComputedStyle(brandmark.$.logoButton).pointerEvents);
        });

    test(
        'forwards doodle to brandmark overlay without widening folded rail',
        async () => {
          const doodle: Doodle = {
            image: null,
            description: 'Celebrating Earth Day',
            superGUrl: 'https://www.google.com/logos/light_super_g.png',
            darkSuperGUrl: 'https://www.google.com/logos/dark_super_g.png',
            smallDoodle: {
              imageUrl: 'https://www.google.com/logos/light_small.png',
              width: 120,
              height: 44,
            },
            darkSmallDoodle: {
              imageUrl: 'https://www.google.com/logos/dark_small.png',
              width: 240,
              height: 88,
            },
          };
          loadTimeData.overrideValues({
            enableThreadsRailBrandmarkOverlay: true,
          });
          await createLeftHandSide();
          const folded = leftHandSide.$.folded;
          const brandmark = getBrandmark();
          const logoButton = brandmark.$.logoButton;
          const wordmark = brandmark.$.wordmark;
          const iconsContainer =
              folded.shadowRoot.querySelector<HTMLElement>('#iconsContainer')!;

          // Holds brandmark and folded rail visually hidden (and inert) while
          // both `doodle` and `isDark` are pending, while keeping #logoButton
          // mounted so google_g_gradient.svg pre-fetches and folded width stays
          // stable.
          assertEquals(null, brandmark.doodle);
          assertFalse(logoButton.hasAttribute('data-is-doodle'));
          assertTrue(getComputedStyle(logoButton)
                         .backgroundImage.includes('google_g_gradient.svg'));
          assertEquals('hidden', getComputedStyle(logoButton).visibility);
          assertTrue(brandmark.inert);
          assertEquals('hidden', getComputedStyle(iconsContainer).visibility);
          assertTrue(folded.inert);
          assertEquals(64, folded.offsetWidth);

          // Keeps brandmark and folded icons hidden while `doodle` is loaded
          // but `isDark` has not resolved from SetTheme() yet (prevents
          // flashing regular Super G or requesting light-mode Doodle assets in
          // dark mode).
          leftHandSide.doodle = doodle;
          await microtasksFinished();
          assertEquals(null, brandmark.doodle);
          assertFalse(logoButton.hasAttribute('data-is-doodle'));
          assertEquals('hidden', getComputedStyle(logoButton).visibility);
          assertEquals('hidden', getComputedStyle(iconsContainer).visibility);

          leftHandSide.isDark = false;
          await microtasksFinished();

          assertDeepEquals(doodle, brandmark.doodle);
          assertTrue(logoButton.hasAttribute('data-is-doodle'));
          assertEquals('visible', getComputedStyle(logoButton).visibility);
          assertFalse(brandmark.inert);
          assertEquals('visible', getComputedStyle(iconsContainer).visibility);
          assertFalse(folded.inert);
          assertEquals(52, logoButton.offsetWidth);
          assertEquals(64, folded.offsetWidth);
          const lhsRect = leftHandSide.getBoundingClientRect();
          const logoRect = logoButton.getBoundingClientRect();
          assertNear(lhsRect.left + 6, logoRect.left, LAYOUT_TOLERANCE_PX);
          assertNear(lhsRect.top + 23, logoRect.top, LAYOUT_TOLERANCE_PX);

          await expandLeftHandSide();
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
          await microtasksFinished();
          assertTrue(brandmark.expanded);
          assertTrue(wordmark.hasAttribute('data-is-doodle'));

          // On non-Doodle days, resolving `doodle` to null once `isDark` is
          // known reveals the pre-fetched fallback Super G and folded icons
          // together.
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_CLOSE});
          leftHandSide.doodle = undefined;
          await microtasksFinished();
          assertEquals('hidden', getComputedStyle(logoButton).visibility);
          assertEquals('hidden', getComputedStyle(iconsContainer).visibility);

          leftHandSide.doodle = null;
          await microtasksFinished();
          assertFalse(logoButton.hasAttribute('data-is-doodle'));
          assertEquals('visible', getComputedStyle(logoButton).visibility);
          assertEquals('visible', getComputedStyle(iconsContainer).visibility);
          assertTrue(getComputedStyle(logoButton)
                         .backgroundImage.includes('google_g_gradient.svg'));
        });

    test(
        'navigates to googleBaseUrl on brandmark clicks without toggling rail',
        async () => {
          const googleBaseUrl = 'https://www.google.com/';
          loadTimeData.overrideValues({
            enableThreadsRailBrandmarkOverlay: true,
            googleBaseUrl,
          });
          await createLeftHandSide();
          leftHandSide.isDark = false;
          leftHandSide.doodle = null;
          await microtasksFinished();

          const brandmark = getBrandmark();
          brandmark.$.logoButton.click();
          await microtasksFinished();

          assertEquals(1, windowProxy.getCallCount('navigate'));
          assertEquals(googleBaseUrl, windowProxy.getArgs('navigate')[0]);
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.Action',
                  ThreadsRailAction.LOGO_CLICKED));
          assertFalse(!!getExpandedIframe());

          await expandLeftHandSide();
          postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
          await microtasksFinished();

          brandmark.$.wordmark.click();
          assertEquals(2, windowProxy.getCallCount('navigate'));
          assertEquals(googleBaseUrl, windowProxy.getArgs('navigate')[1]);
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.ExpandedAction',
                  ThreadsRailExpandedAction.LOGO_CLICKED));
        });

    test(
        'keeps preload timer and hover interval across brandmark and folded rail',
        async () => {
          loadTimeData.overrideValues({
            enableThreadsRailBrandmarkOverlay: true,
            threadsRailPreloadDebounceMs: 100,
          });
          windowProxy.setResultFor('setTimeout', 42);
          await createLeftHandSide();

          const folded = leftHandSide.$.folded;
          const brandmark = getBrandmark();

          // Hover folded at t=100, then move pointer onto brandmark at t=300.
          windowProxy.setResultFor('now', 100);
          folded.dispatchEvent(new PointerEvent('pointerenter'));
          windowProxy.setResultFor('now', 300);
          folded.dispatchEvent(
              new PointerEvent('pointerleave', {relatedTarget: brandmark}));
          brandmark.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();
          assertEquals(1, windowProxy.getCallCount('setTimeout'));
          assertEquals(0, windowProxy.getCallCount('clearTimeout'));

          // Tab from brandmark to folded at t=500, then pointer leaves outside
          // while focus stays on folded.
          windowProxy.setResultFor('now', 500);
          brandmark.dispatchEvent(new FocusEvent('focusin'));
          brandmark.dispatchEvent(
              new FocusEvent('focusout', {relatedTarget: folded}));
          folded.dispatchEvent(new FocusEvent('focusin'));
          brandmark.dispatchEvent(
              new PointerEvent('pointerleave', {relatedTarget: document.body}));
          await microtasksFinished();
          assertEquals(0, windowProxy.getCallCount('clearTimeout'));

          // Expand at t=900 records continuous 800ms interval from t=100.
          windowProxy.setResultFor('now', 900);
          folded.fire('expand-rail', new MouseEvent('click'));
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ThreadsRail.LongestFocusDurationBeforeExpand',
                  800));
        });

    test('aligns brandmark geometry in LTR and RTL', async () => {
      loadTimeData.overrideValues({
        enableThreadsRailBrandmarkOverlay: true,
      });
      await createLeftHandSide();
      leftHandSide.isDark = false;
      leftHandSide.doodle = null;
      await microtasksFinished();

      const brandmark = getBrandmark();
      const logoButton = brandmark.$.logoButton;
      const wordmark = brandmark.$.wordmark;

      const lhsLtrRect = leftHandSide.getBoundingClientRect();
      const logoLtrRect = logoButton.getBoundingClientRect();
      assertNear(lhsLtrRect.left + 12, logoLtrRect.left, LAYOUT_TOLERANCE_PX);
      assertNear(lhsLtrRect.top + 30, logoLtrRect.top, LAYOUT_TOLERANCE_PX);

      document.documentElement.dir = 'rtl';
      const lhsCollapsedRtlRect = leftHandSide.getBoundingClientRect();
      const logoRtlRect = logoButton.getBoundingClientRect();
      assertNear(
          lhsCollapsedRtlRect.right - 12, logoRtlRect.right,
          LAYOUT_TOLERANCE_PX);
      document.documentElement.dir = '';

      await expandLeftHandSide();
      postLhsMessage({type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
      await microtasksFinished();

      const lhsExpandedLtrRect = leftHandSide.getBoundingClientRect();
      const wordmarkLtrRect = wordmark.getBoundingClientRect();
      assertNear(
          lhsExpandedLtrRect.left + 20, wordmarkLtrRect.left,
          LAYOUT_TOLERANCE_PX);
      assertNear(
          lhsExpandedLtrRect.top + 32, wordmarkLtrRect.top,
          LAYOUT_TOLERANCE_PX);

      document.documentElement.dir = 'rtl';
      const lhsExpandedRtlRect = leftHandSide.getBoundingClientRect();
      const wordmarkRtlRect = wordmark.getBoundingClientRect();
      assertNear(
          lhsExpandedRtlRect.right - 20, wordmarkRtlRect.right,
          LAYOUT_TOLERANCE_PX);
    });
  });
});
