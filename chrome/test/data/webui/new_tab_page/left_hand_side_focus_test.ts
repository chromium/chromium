// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// <cr-left-hand-side> renders an <ntp-iframe>, which is defined in the lazily
// loaded part of the NTP.
import 'chrome://new-tab-page/lazy_load.js';

import {LhsClientAction, LhsItemPlacement} from 'chrome://new-tab-page/lazy_load.js';
import type {LeftHandSideElement, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {NtpLhsMessageType} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createLeftHandSideElement, EXPANDED_LHS_LOAD_TIMEOUT_MS, getBrandmark, getErrorView, getErrorViewHeader, getExpandedIframe, getGhostLoader, getGhostLoaderHeader, getGhostLoaderShadowRoot, isErrorViewVisible, postLhsMessage, setupLeftHandSideTest, teardownLeftHandSideTest} from './left_hand_side_test_support.js';
import {keydown} from './test_support.js';

const EXPAND_RAIL_CONFIG = {
  items: [
    {
      iconSvg: '<svg></svg>',
      name: 'Open sidebar',
      clientAction: LhsClientAction.EXPAND_RAIL,
    },
  ],
};

suite('NewTabPageLeftHandSideFocusTest', () => {
  let leftHandSide: LeftHandSideElement;
  let windowProxy: TestMock<WindowProxy>;

  function getFocusMessages() {
    return windowProxy.getArgs('postMessage')
        .filter(
            ([, message]) => message.type === NtpLhsMessageType.NTP_LHS_FOCUS);
  }

  setup(() => {
    ({windowProxy} = setupLeftHandSideTest());
  });

  teardown(() => {
    teardownLeftHandSideTest();
  });

  test(
      'focuses labeled iframe on preloaded open and restores focus on close',
      async () => {
        loadTimeData.overrideValues({lhsRailConfig: EXPAND_RAIL_CONFIG});
        leftHandSide = await createLeftHandSideElement();

        const folded = leftHandSide.$.folded;
        const expandButton =
            folded.shadowRoot.querySelector<HTMLElement>('[data-index="0"]')!;

        // Silent hover preload and NTP_LHS_READY while collapsed must not steal
        // focus.
        folded.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();
        postLhsMessage(
            leftHandSide, {type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
        await microtasksFinished();
        assertEquals(null, leftHandSide.shadowRoot.activeElement);

        // Opening after preload moves focus into the expanded iframe container
        // and exposes the history label via aria-label.
        expandButton.focus();
        expandButton.click();
        await microtasksFinished();

        const expanded = getExpandedIframe(leftHandSide)!;
        const iframe =
            expanded.shadowRoot.querySelector<HTMLIFrameElement>('#iframe')!;
        assertEquals(expanded, leftHandSide.shadowRoot.activeElement);
        assertEquals(iframe, expanded.shadowRoot.activeElement);
        const calls = getFocusMessages();
        assertEquals(1, calls.length);
        const [, message] = calls[0];
        assertDeepEquals({type: NtpLhsMessageType.NTP_LHS_FOCUS}, message);
        assertEquals(
            loadTimeData.getString('aimThreadsHistoryLabel'),
            iframe.getAttribute('aria-label'));

        // Closing via NTP_LHS_CLOSE returns focus to the Open sidebar button.
        postLhsMessage(leftHandSide, {type: NtpLhsMessageType.NTP_LHS_CLOSE});
        await microtasksFinished();
        assertEquals(folded, leftHandSide.shadowRoot.activeElement);
        assertEquals(expandButton, folded.shadowRoot.activeElement);
      });

  test(
      'focuses ghost loader container on mouse open and iframe on ready',
      async () => {
        loadTimeData.overrideValues({lhsRailConfig: EXPAND_RAIL_CONFIG});
        leftHandSide = await createLeftHandSideElement();

        const folded = leftHandSide.$.folded;
        const expandButton =
            folded.shadowRoot.querySelector<HTMLElement>('[data-index="0"]')!;
        expandButton.focus();
        expandButton.dispatchEvent(new PointerEvent('click', {
          bubbles: true,
          composed: true,
          detail: 1,
          sourceCapabilities:
              new InputDeviceCapabilities({firesTouchEvents: false}),
        }));
        await microtasksFinished();

        // Focus lands on the ghost loader container itself rather than its
        // close button so the close tooltip does not pop up immediately.
        const ghostLoader = getGhostLoader(leftHandSide)!;
        assertEquals('-1', ghostLoader.getAttribute('tabindex'));
        assertEquals('none', getComputedStyle(ghostLoader).outlineStyle);
        assertEquals(ghostLoader, leftHandSide.shadowRoot.activeElement);
        assertEquals(0, getFocusMessages().length);

        // Once NTP_LHS_READY arrives, focus transfers from the ghost loader to
        // the expanded iframe.
        postLhsMessage(
            leftHandSide, {type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
        await microtasksFinished();

        const expanded = getExpandedIframe(leftHandSide)!;
        const iframe =
            expanded.shadowRoot.querySelector<HTMLIFrameElement>('#iframe')!;
        assertEquals(expanded, leftHandSide.shadowRoot.activeElement);
        assertEquals(iframe, expanded.shadowRoot.activeElement);
        assertEquals(0, getFocusMessages().length);
      });

  [{input: 'mouse', firesTouchEvents: false, expectedCount: 1},
   {input: 'accessibility', firesTouchEvents: null, expectedCount: 2},
  ].forEach(({input, firesTouchEvents, expectedCount}) => {
    test(`focus messages count after ${input} reopen`, async () => {
      loadTimeData.overrideValues({lhsRailConfig: EXPAND_RAIL_CONFIG});
      leftHandSide = await createLeftHandSideElement();
      const folded = leftHandSide.$.folded;
      const expandButton =
          folded.shadowRoot.querySelector<HTMLElement>('[data-index="0"]')!;
      expandButton.click();
      await microtasksFinished();
      postLhsMessage(leftHandSide, {type: NtpLhsMessageType.NTP_LHS_READY});
      await microtasksFinished();
      assertEquals(1, getFocusMessages().length);
      postLhsMessage(leftHandSide, {type: NtpLhsMessageType.NTP_LHS_CLOSE});
      await microtasksFinished();

      expandButton.dispatchEvent(new PointerEvent('click', {
        bubbles: true,
        composed: true,
        detail: 1,
        sourceCapabilities: firesTouchEvents === null ?
            null :
            new InputDeviceCapabilities({firesTouchEvents}),
      }));
      await microtasksFinished();
      assertFalse(getExpandedIframe(leftHandSide)!.inert);
      assertEquals(expectedCount, getFocusMessages().length);
    });
  });

  test(
      'does not steal external focus on NTP_LHS_READY or NTP_LHS_CLOSE',
      async () => {
        loadTimeData.overrideValues({lhsRailConfig: EXPAND_RAIL_CONFIG});
        leftHandSide = await createLeftHandSideElement();
        const externalButton = document.createElement('button');
        document.body.appendChild(externalButton);

        const folded = leftHandSide.$.folded;
        const expandButton =
            folded.shadowRoot.querySelector<HTMLElement>('[data-index="0"]')!;
        expandButton.click();
        await microtasksFinished();
        assertEquals(leftHandSide, document.activeElement);

        // User moves focus outside the rail while the iframe is still loading.
        externalButton.focus();
        assertEquals(externalButton, document.activeElement);
        assertEquals(null, leftHandSide.shadowRoot.activeElement);

        postLhsMessage(
            leftHandSide, {type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
        await microtasksFinished();
        assertEquals(externalButton, document.activeElement);
        assertEquals(null, leftHandSide.shadowRoot.activeElement);
        assertEquals(0, getFocusMessages().length);

        postLhsMessage(leftHandSide, {type: NtpLhsMessageType.NTP_LHS_CLOSE});
        await microtasksFinished();
        assertEquals(externalButton, document.activeElement);
        assertEquals(null, leftHandSide.shadowRoot.activeElement);
      });

  test(
      'can close the loading sidebar with Enter immediately after keyboard ' +
          'open',
      async () => {
        loadTimeData.overrideValues({lhsRailConfig: EXPAND_RAIL_CONFIG});
        leftHandSide = await createLeftHandSideElement();

        const folded = leftHandSide.$.folded;
        const expandButton =
            folded.shadowRoot.querySelector<HTMLElement>('[data-index="0"]')!;

        expandButton.focus();
        keydown(expandButton, 'Enter');
        await microtasksFinished();

        const header = getGhostLoaderHeader(leftHandSide);
        const closeButton = header.$.closeButton;
        assertEquals(
            header, getGhostLoaderShadowRoot(leftHandSide).activeElement);
        assertEquals(closeButton, header.shadowRoot.activeElement);
        keydown(closeButton, 'Enter');
        await microtasksFinished();
        assertEquals(folded, leftHandSide.shadowRoot.activeElement);
        assertEquals(expandButton, folded.shadowRoot.activeElement);
      });

  test(
      'focuses error view on offline load and restores focus on close',
      async () => {
        loadTimeData.overrideValues({
          lhsRailConfig: EXPAND_RAIL_CONFIG,
          threadsRailLoadTimeoutMs: EXPANDED_LHS_LOAD_TIMEOUT_MS,
        });
        windowProxy.setResultFor('onLine', false);
        leftHandSide = await createLeftHandSideElement();

        const folded = leftHandSide.$.folded;
        const expandButton =
            folded.shadowRoot.querySelector<HTMLElement>('[data-index="0"]')!;

        // Expanding while offline focuses the error view container rather than
        // its buttons, and closing from #closeButton restores focus to Open
        // sidebar.
        expandButton.focus();
        expandButton.click();
        await microtasksFinished();

        const errorView = getErrorView(leftHandSide)!;
        assertEquals('-1', errorView.getAttribute('tabindex'));
        assertEquals('none', getComputedStyle(errorView).outlineStyle);
        assertEquals(errorView, leftHandSide.shadowRoot.activeElement);

        const closeButton = getErrorViewHeader(leftHandSide).$.closeButton;
        closeButton.focus();
        closeButton.click();
        await microtasksFinished();
        assertEquals(folded, leftHandSide.shadowRoot.activeElement);
        assertEquals(expandButton, folded.shadowRoot.activeElement);

        // Timing out while the ghost loader has focus transfers focus to the
        // error view.
        windowProxy.setResultFor('onLine', true);
        windowProxy.setResultFor('setTimeout', 7);
        expandButton.click();
        await microtasksFinished();
        assertEquals(
            getGhostLoader(leftHandSide)!.querySelector('ntp-lhs-ghost-loader'),
            leftHandSide.shadowRoot.activeElement);

        windowProxy.getArgs('setTimeout')[0][0]();
        await microtasksFinished();
        assertEquals(
            getErrorView(leftHandSide), leftHandSide.shadowRoot.activeElement);

        // Timing out while focus is external does not steal focus.
        const externalButton = document.createElement('button');
        document.body.appendChild(externalButton);
        getErrorViewHeader(leftHandSide).$.closeButton.click();
        await microtasksFinished();
        expandButton.click();
        await microtasksFinished();
        externalButton.focus();
        windowProxy.getArgs('setTimeout')[1][0]();
        await microtasksFinished();
        assertTrue(isErrorViewVisible(leftHandSide));
        assertEquals(externalButton, document.activeElement);
        assertEquals(null, leftHandSide.shadowRoot.activeElement);
      });

  test(
      'restores rail expand focus visibility from NTP_LHS_CLOSE modality',
      async () => {
        loadTimeData.overrideValues({lhsRailConfig: EXPAND_RAIL_CONFIG});
        leftHandSide = await createLeftHandSideElement();

        const folded = leftHandSide.$.folded;
        const expandButton =
            folded.shadowRoot.querySelector<HTMLElement>('[data-index="0"]')!;

        // Mouse open -> keyboard close (`focusVisible: true`) shows focus ring.
        expandButton.dispatchEvent(new PointerEvent('click', {
          bubbles: true,
          composed: true,
          detail: 1,
          sourceCapabilities:
              new InputDeviceCapabilities({firesTouchEvents: false}),
        }));
        await microtasksFinished();
        postLhsMessage(
            leftHandSide, {type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
        await microtasksFinished();
        postLhsMessage(
            leftHandSide,
            {type: NtpLhsMessageType.NTP_LHS_CLOSE, focusVisible: true});
        await microtasksFinished();
        assertEquals(folded, leftHandSide.shadowRoot.activeElement);
        assertEquals(expandButton, folded.shadowRoot.activeElement);
        assertTrue(expandButton.matches(':focus-visible'));

        // Keyboard open -> mouse close (`focusVisible: false`) suppresses focus
        // ring.
        expandButton.click();
        await microtasksFinished();
        postLhsMessage(
            leftHandSide,
            {type: NtpLhsMessageType.NTP_LHS_CLOSE, focusVisible: false});
        await microtasksFinished();
        assertEquals(folded, leftHandSide.shadowRoot.activeElement);
        assertEquals(expandButton, folded.shadowRoot.activeElement);
        assertFalse(expandButton.matches(':focus-visible'));
      });

  test(
      'restores brandmark hover focus on close based on input modality',
      async () => {
        loadTimeData.overrideValues({
          enableThreadsRailBrandmarkOverlay: true,
          lhsRailConfig: {
            items: [
              {
                iconSvg: '<svg></svg>',
                name: 'Open sidebar',
                clientAction: LhsClientAction.EXPAND_RAIL,
                placement: LhsItemPlacement.BRANDMARK_HOVER,
              },
            ],
          },
        });
        leftHandSide = await createLeftHandSideElement();
        leftHandSide.isDark = false;
        leftHandSide.doodle = null;
        await microtasksFinished();

        const brandmark = getBrandmark(leftHandSide);
        const hoverButton =
            brandmark.shadowRoot.querySelector<HTMLButtonElement>(
                '#hoverButton')!;
        assertTrue(!!hoverButton);

        const mouseClick = () => {
          return new PointerEvent('click', {
            bubbles: true,
            composed: true,
            detail: 1,
            sourceCapabilities:
                new InputDeviceCapabilities({firesTouchEvents: false}),
          });
        };
        const assertHoverFocusRestored = (expectedVisible: boolean) => {
          assertFalse(brandmark.expanded);
          assertFalse(hoverButton.inert);
          assertEquals(brandmark, leftHandSide.shadowRoot.activeElement);
          assertEquals(hoverButton, brandmark.shadowRoot.activeElement);
          assertEquals(expectedVisible, hoverButton.matches(':focus-visible'));
          assertEquals(
              expectedVisible ? '1' : '0',
              getComputedStyle(hoverButton).opacity);
          assertEquals(
              expectedVisible ? '0' : '1',
              getComputedStyle(brandmark.$.logoButton).opacity);
        };

        // Native ghost loader close uses the close event's modality: mouse open
        // -> keyboard Enter close reveals #hoverButton; keyboard open -> mouse
        // click close keeps Super G visible.
        hoverButton.dispatchEvent(mouseClick());
        await microtasksFinished();
        const ghostCloseButton =
            getGhostLoaderHeader(leftHandSide).$.closeButton;
        ghostCloseButton.focus();
        keydown(ghostCloseButton, 'Enter');
        await microtasksFinished();
        assertHoverFocusRestored(/*expectedVisible=*/ true);

        hoverButton.click();
        await microtasksFinished();
        getGhostLoaderHeader(leftHandSide)
            .$.closeButton.dispatchEvent(mouseClick());
        await microtasksFinished();
        assertHoverFocusRestored(/*expectedVisible=*/ false);

        // Omitted `focusVisible` on NTP_LHS_CLOSE falls back to expand
        // modality.
        hoverButton.dispatchEvent(mouseClick());
        await microtasksFinished();
        assertTrue(brandmark.expanded);
        postLhsMessage(
            leftHandSide, {type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
        await microtasksFinished();
        postLhsMessage(leftHandSide, {type: NtpLhsMessageType.NTP_LHS_CLOSE});
        await microtasksFinished();
        assertHoverFocusRestored(/*expectedVisible=*/ false);

        hoverButton.click();
        await microtasksFinished();
        assertTrue(brandmark.expanded);
        postLhsMessage(leftHandSide, {type: NtpLhsMessageType.NTP_LHS_CLOSE});
        await microtasksFinished();
        assertHoverFocusRestored(/*expectedVisible=*/ true);

        // Explicit `focusVisible` on NTP_LHS_CLOSE handles mixed modality.
        hoverButton.dispatchEvent(mouseClick());
        await microtasksFinished();
        postLhsMessage(
            leftHandSide,
            {type: NtpLhsMessageType.NTP_LHS_CLOSE, focusVisible: true});
        await microtasksFinished();
        assertHoverFocusRestored(/*expectedVisible=*/ true);

        hoverButton.click();
        await microtasksFinished();
        postLhsMessage(
            leftHandSide,
            {type: NtpLhsMessageType.NTP_LHS_CLOSE, focusVisible: false});
        await microtasksFinished();
        assertHoverFocusRestored(/*expectedVisible=*/ false);
      });

  test(
      'expands from brandmark BRANDMARK_HOVER button without flashing Doodle',
      async () => {
        const lazyLoadResolver = new PromiseResolver<void>();
        windowProxy.setResultFor('ensureLazyLoaded', lazyLoadResolver.promise);
        loadTimeData.overrideValues({
          enableThreadsRailBrandmarkOverlay: true,
          googleBaseUrl: 'https://www.google.com/',
          lhsRailConfig: {
            items: [
              {
                iconSvg: '<svg></svg>',
                name: 'Open sidebar',
                clientAction: LhsClientAction.EXPAND_RAIL,
                placement: LhsItemPlacement.BRANDMARK_HOVER,
              },
              {
                iconSvg: '<svg></svg>',
                name: 'New thread',
                clientAction: LhsClientAction.FOCUS_REALBOX_AIM,
                placement: LhsItemPlacement.RAIL,
              },
            ],
          },
        });
        leftHandSide = await createLeftHandSideElement();
        leftHandSide.doodle = {
          image: null,
          description: 'Celebrating Earth Day',
          superGUrl: 'https://www.google.com/logos/light_super_g.png',
          darkSuperGUrl: null,
          smallDoodle: {
            imageUrl: 'https://www.google.com/logos/light_small.png',
            width: 120,
            height: 44,
          },
          darkSmallDoodle: null,
        };
        leftHandSide.isDark = false;
        await microtasksFinished();

        const folded = leftHandSide.$.folded;
        const brandmark = getBrandmark(leftHandSide);
        const hoverButton =
            brandmark.shadowRoot.querySelector<HTMLButtonElement>(
                '#hoverButton')!;
        assertTrue(!!hoverButton);
        const railButtons = folded.shadowRoot.querySelectorAll<HTMLElement>(
            '#iconsContainer cr-icon-button');
        assertEquals(1, railButtons.length);
        assertEquals('New thread', railButtons[0]!.getAttribute('title'));

        // Hovering hides Doodle Super G; clicking with a mouse expands
        // immediately into the ghost loader without navigating or flashing
        // Doodle Super G while lazy loading is pending.
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertEquals('0', getComputedStyle(brandmark.$.logoButton).opacity);

        hoverButton.dispatchEvent(new PointerEvent('click', {
          bubbles: true,
          composed: true,
          detail: 1,
          sourceCapabilities:
              new InputDeviceCapabilities({firesTouchEvents: false}),
        }));
        await microtasksFinished();
        assertTrue(brandmark.expanded);
        assertTrue(hoverButton.inert);
        assertEquals('0', getComputedStyle(brandmark.$.logoButton).opacity);
        assertEquals(0, windowProxy.getCallCount('navigate'));
        assertFalse(!!getExpandedIframe(leftHandSide));

        lazyLoadResolver.resolve();
        await microtasksFinished();
        assertTrue(!!getExpandedIframe(leftHandSide));
        assertTrue(brandmark.$.wordmark.hasAttribute('data-is-doodle'));

        // Closing restores Super G and suppresses pointer hover until
        // pointermove.
        postLhsMessage(
            leftHandSide, {type: NtpLhsMessageType.NTP_LHS_READY, width: 261});
        await microtasksFinished();
        postLhsMessage(leftHandSide, {type: NtpLhsMessageType.NTP_LHS_CLOSE});
        await microtasksFinished();
        assertFalse(brandmark.expanded);
        assertFalse(hoverButton.inert);
        assertEquals('1', getComputedStyle(brandmark.$.logoButton).opacity);
        assertEquals('none', getComputedStyle(hoverButton).pointerEvents);

        window.dispatchEvent(new PointerEvent('pointermove'));
        await microtasksFinished();
        assertEquals('auto', getComputedStyle(hoverButton).pointerEvents);
      });
});
