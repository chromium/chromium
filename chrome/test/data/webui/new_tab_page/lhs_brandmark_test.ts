// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/new_tab_page.js';

import type {Doodle, LhsBrandmarkElement} from 'chrome://new-tab-page/new_tab_page.js';
import {LhsClientAction, LhsItemPlacement, ThreadsRailAction, ThreadsRailExpandedAction, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertNear, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock, LAYOUT_TOLERANCE_PX} from './test_support.js';

const AIM_THREADS_GOOGLE_SEARCH_LABEL = 'Google Search';
const GOOGLE_BASE_URL = 'https://www.google.com/';
const DEFAULT_DARK_WORDMARK_FILL = 'rgb(255, 255, 255)';
const THEMED_DARK_WORDMARK_FILL = 'rgb(230, 232, 240)';
const EXPECTED_LIGHT_LETTER_FILLS = [
  'rgb(49, 134, 255)',
  'rgb(252, 65, 61)',
  'rgb(255, 190, 0)',
  'rgb(49, 134, 255)',
  'rgb(0, 175, 87)',
  'rgb(252, 65, 61)',
];

suite('NewTabPageLhsBrandmarkTest', () => {
  let brandmark: LhsBrandmarkElement;
  let metrics: MetricsTracker;
  let windowProxy: TestMock<WindowProxy>;

  async function createBrandmark(): Promise<LhsBrandmarkElement> {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    brandmark = document.createElement('ntp-lhs-brandmark');
    document.body.appendChild(brandmark);
    await microtasksFinished();
    return brandmark;
  }

  setup(async () => {
    document.documentElement.style.setProperty('--cr-animations-disabled', '1');
    loadTimeData.overrideValues({
      aimThreadsGoogleSearchLabel: AIM_THREADS_GOOGLE_SEARCH_LABEL,
      googleBaseUrl: GOOGLE_BASE_URL,
      lhsRailConfig: {items: []},
    });
    metrics = fakeMetricsPrivate();
    windowProxy = installMock(WindowProxy);
    windowProxy.setResultFor('matchMedia', {matches: true});
    await createBrandmark();
  });

  teardown(() => {
    document.documentElement.dir = '';
    document.documentElement.style.removeProperty('--cr-animations-disabled');
    document.documentElement.style.removeProperty(
        '--color-new-tab-page-threads-rail-brand-primary-font');
    document.documentElement.style.removeProperty(
        '--lhs-folded-pointer-events');
  });

  test('renders Super G button and 6-path Google wordmark SVG', () => {
    const logoButton = brandmark.$.logoButton;
    assertEquals(
        AIM_THREADS_GOOGLE_SEARCH_LABEL, logoButton.getAttribute('title'));
    assertFalse(logoButton.hasAttribute('aria-label'));
    assertTrue(logoButton.hasAttribute('suppress-rtl-flip'));

    const wordmark = brandmark.$.wordmark;
    assertEquals(GOOGLE_BASE_URL, wordmark.getAttribute('href'));
    assertEquals(
        AIM_THREADS_GOOGLE_SEARCH_LABEL, wordmark.getAttribute('aria-label'));
    assertFalse(wordmark.hasAttribute('title'));

    const paths = wordmark.querySelectorAll('svg path');
    assertEquals(EXPECTED_LIGHT_LETTER_FILLS.length, paths.length);
    for (const path of paths) {
      assertTrue(path instanceof SVGPathElement);
      assertEquals('http://www.w3.org/2000/svg', path.namespaceURI);
      const bbox = path.getBBox();
      assertTrue(bbox.width > 0 && bbox.height > 0);
    }
  });

  test(
      'transitions between Super G and Google wordmark in light and dark mode',
      async () => {
        const logoButton = brandmark.$.logoButton;
        const wordmark = brandmark.$.wordmark;
        const letters =
            Array.from(wordmark.querySelectorAll<SVGPathElement>('svg path'));
        assertEquals(EXPECTED_LIGHT_LETTER_FILLS.length, letters.length);

        // Collapsed resting state: Super G visible, wordmark hidden and tucked.
        assertFalse(brandmark.expanded);
        assertFalse(logoButton.inert);
        assertEquals('visible', getComputedStyle(logoButton).visibility);
        assertEquals('1', getComputedStyle(logoButton).opacity);
        assertTrue(wordmark.inert);
        assertEquals('hidden', getComputedStyle(wordmark).visibility);
        assertEquals('0', getComputedStyle(letters[0]!).opacity);
        assertEquals(
            EXPECTED_LIGHT_LETTER_FILLS[0], getComputedStyle(letters[0]!).fill);

        // Overriding --cr-animations-disabled to 0 enables collapse transitions
        // and reverse stagger delays.
        document.documentElement.style.setProperty(
            '--cr-animations-disabled', '0');
        assertEquals(
            '0.065s, 0.26s, 0s',
            getComputedStyle(logoButton).transitionDuration);
        assertEquals(
            '0.08s, 0.055s, 0.08s',
            getComputedStyle(letters[0]!).transitionDuration);
        assertEquals('0.03s', getComputedStyle(letters[0]!).transitionDelay);
        assertEquals('0s', getComputedStyle(letters[5]!).transitionDelay);
        document.documentElement.style.setProperty(
            '--cr-animations-disabled', '1');

        // Expand in Light Mode: Super G hides and 6 letters unfurl in brand
        // colors.
        brandmark.expanded = true;
        await microtasksFinished();
        assertTrue(logoButton.inert);
        assertEquals('hidden', getComputedStyle(logoButton).visibility);
        assertEquals('0', getComputedStyle(logoButton).opacity);
        assertFalse(wordmark.inert);
        assertEquals('visible', getComputedStyle(wordmark).visibility);
        letters.forEach((letter, index) => {
          assertEquals('1', getComputedStyle(letter).opacity);
          assertEquals('none', getComputedStyle(letter).transform);
          assertEquals(
              EXPECTED_LIGHT_LETTER_FILLS[index],
              getComputedStyle(letter).fill);
        });

        // Dark Mode expanded state falls back to #fff when the theme token is
        // unset, and uses --color-new-tab-page-threads-rail-brand-primary-font
        // when provided by ColorProvider.
        brandmark.isDark = true;
        await microtasksFinished();
        for (const letter of letters) {
          assertEquals(
              DEFAULT_DARK_WORDMARK_FILL, getComputedStyle(letter).fill);
        }

        document.documentElement.style.setProperty(
            '--color-new-tab-page-threads-rail-brand-primary-font',
            THEMED_DARK_WORDMARK_FILL);
        for (const letter of letters) {
          assertEquals(
              THEMED_DARK_WORDMARK_FILL, getComputedStyle(letter).fill);
        }

        // Overriding --cr-animations-disabled to 0 enables expand transitions
        // and forward stagger delays.
        document.documentElement.style.setProperty(
            '--cr-animations-disabled', '0');
        assertEquals(
            '0.05s, 0.14s, 0s',
            getComputedStyle(logoButton).transitionDuration);
        assertEquals(
            '0.42s, 0.095s, 0.28s',
            getComputedStyle(letters[0]!).transitionDuration);
        assertEquals(
            '0.04s, 0.04s, 0.12s',
            getComputedStyle(letters[0]!).transitionDelay);
        assertEquals(
            '0.15s, 0.15s, 0.27s',
            getComputedStyle(letters[5]!).transitionDelay);
        document.documentElement.style.setProperty(
            '--cr-animations-disabled', '1');

        // Collapse resets letters back to brand fills and restores Super G.
        brandmark.expanded = false;
        await microtasksFinished();
        assertFalse(logoButton.inert);
        assertEquals('visible', getComputedStyle(logoButton).visibility);
        assertEquals('1', getComputedStyle(logoButton).opacity);
        assertTrue(wordmark.inert);
        assertEquals('hidden', getComputedStyle(wordmark).visibility);
        assertEquals(
            EXPECTED_LIGHT_LETTER_FILLS[0], getComputedStyle(letters[0]!).fill);
      });

  test('honors --lhs-folded-pointer-events on #logoButton', () => {
    const logoButton = brandmark.$.logoButton;
    assertEquals('auto', getComputedStyle(logoButton).pointerEvents);

    document.documentElement.style.setProperty(
        '--lhs-folded-pointer-events', 'none');
    assertEquals('none', getComputedStyle(logoButton).pointerEvents);

    document.documentElement.style.removeProperty(
        '--lhs-folded-pointer-events');
    assertEquals('auto', getComputedStyle(logoButton).pointerEvents);
  });

  test(
      'navigates to googleBaseUrl on primary clicks without bubbling',
      async () => {
        let parentClicked = false;
        brandmark.addEventListener('click', () => {
          parentClicked = true;
        });

        const logoButton = brandmark.$.logoButton;
        logoButton.click();
        assertEquals(1, windowProxy.getCallCount('navigate'));
        assertEquals(GOOGLE_BASE_URL, windowProxy.getArgs('navigate')[0]);
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.ThreadsRail.Action',
                ThreadsRailAction.LOGO_CLICKED));
        assertEquals(0, metrics.count('NewTabPage.ThreadsRail.ExpandedAction'));
        assertFalse(parentClicked);

        brandmark.expanded = true;
        await microtasksFinished();

        const wordmark = brandmark.$.wordmark;
        // Verify onLogoClick_ leaves default <a> new-tab navigation intact on
        // Ctrl+Click, then cancel at the element boundary so browser_tests
        // does not open an external tab.
        let sawUncancelledModifiedClick = false;
        wordmark.addEventListener('click', e => {
          sawUncancelledModifiedClick = !e.defaultPrevented;
          e.preventDefault();
        }, {once: true});
        const modifiedClick = new MouseEvent('click', {
          bubbles: true,
          cancelable: true,
          composed: true,
          ctrlKey: true,
        });
        wordmark.dispatchEvent(modifiedClick);
        assertTrue(sawUncancelledModifiedClick);
        assertEquals(1, windowProxy.getCallCount('navigate'));
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.ThreadsRail.ExpandedAction',
                ThreadsRailExpandedAction.LOGO_CLICKED));
        assertFalse(parentClicked);

        parentClicked = false;
        wordmark.click();
        assertEquals(2, windowProxy.getCallCount('navigate'));
        assertEquals(GOOGLE_BASE_URL, windowProxy.getArgs('navigate')[1]);
        assertEquals(1, metrics.count('NewTabPage.ThreadsRail.Action'));
        assertEquals(
            2,
            metrics.count(
                'NewTabPage.ThreadsRail.ExpandedAction',
                ThreadsRailExpandedAction.LOGO_CLICKED));
        assertFalse(parentClicked);
      });

  test('ignores invalid googleBaseUrl', async () => {
    loadTimeData.overrideValues({
      googleBaseUrl: 'javascript:alert(1)',
    });
    await createBrandmark();

    assertFalse(brandmark.$.wordmark.hasAttribute('href'));
    brandmark.$.logoButton.click();
    brandmark.expanded = true;
    await microtasksFinished();
    brandmark.$.wordmark.click();

    assertEquals(0, windowProxy.getCallCount('navigate'));
    assertEquals(0, metrics.count('NewTabPage.ThreadsRail.Action'));
    assertEquals(0, metrics.count('NewTabPage.ThreadsRail.ExpandedAction'));
  });

  test(
      'renders and transitions Doodle SuperG and feathered Doodle wordmark',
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

        // Null doodle keeps standard Super G and Google SVG wordmark.
        assertFalse(brandmark.$.logoButton.hasAttribute('data-is-doodle'));
        assertFalse(brandmark.$.wordmark.hasAttribute('data-is-doodle'));

        // Active doodle renders the Doodle Super G and aspect-clamped Doodle
        // wordmark with feathered mask wipe on #doodleWordmark (not #wordmark,
        // so #wordmark's focus outline is not clipped).
        brandmark.doodle = doodle;
        await microtasksFinished();

        const logoButton = brandmark.$.logoButton;
        const wordmark = brandmark.$.wordmark;

        assertTrue(logoButton.hasAttribute('data-is-doodle'));
        assertEquals(52, logoButton.offsetWidth);
        assertEquals(52, logoButton.offsetHeight);
        assertTrue(logoButton.getAttribute('style')!.includes(
            `chrome://image?url=${encodeURIComponent(doodle.superGUrl!)}`));
        assertEquals('Celebrating Earth Day', logoButton.getAttribute('title'));
        assertFalse(logoButton.hasAttribute('aria-label'));

        // Collapsed Doodle wordmark hides #wordmark at opacity 0 while masking
        // #doodleWordmark at 100% 0 (keeping #wordmark itself unmasked).
        assertTrue(wordmark.hasAttribute('data-is-doodle'));
        assertFalse(!!wordmark.querySelector('svg'));
        const doodleImg =
            wordmark.querySelector<HTMLImageElement>('#doodleWordmark')!;
        assertTrue(!!doodleImg);
        assertEquals(92, doodleImg.width);
        assertEquals(34, doodleImg.height);
        assertEquals(
            `chrome://image?url=${
                encodeURIComponent(doodle.smallDoodle!.imageUrl)}`,
            doodleImg.getAttribute('src'));
        assertEquals('0', getComputedStyle(wordmark).opacity);
        assertEquals('none', getComputedStyle(wordmark).maskImage);
        assertEquals('100% 0px', getComputedStyle(doodleImg).maskPosition);

        document.documentElement.style.setProperty(
            '--cr-animations-disabled', '0');
        assertEquals(
            '0.055s, 0s', getComputedStyle(wordmark).transitionDuration);
        assertEquals('0.3s', getComputedStyle(doodleImg).transitionDuration);
        document.documentElement.style.setProperty(
            '--cr-animations-disabled', '1');

        // Expand: Doodle Super G hides; Doodle wordmark wipes to 0% 0 at
        // opacity 1.
        brandmark.expanded = true;
        await microtasksFinished();

        assertTrue(logoButton.inert);
        assertEquals('0', getComputedStyle(logoButton).opacity);
        assertFalse(wordmark.inert);
        assertEquals('visible', getComputedStyle(wordmark).visibility);
        assertEquals('1', getComputedStyle(wordmark).opacity);
        assertEquals('none', getComputedStyle(wordmark).maskImage);
        assertEquals('0% 0px', getComputedStyle(doodleImg).maskPosition);
        assertEquals(
            'Celebrating Earth Day', wordmark.getAttribute('aria-label'));
        assertFalse(wordmark.hasAttribute('title'));

        document.documentElement.style.setProperty(
            '--cr-animations-disabled', '0');
        assertEquals(
            '0.05s, 0s', getComputedStyle(wordmark).transitionDuration);
        assertEquals('0.35s', getComputedStyle(doodleImg).transitionDuration);
        document.documentElement.style.setProperty(
            '--cr-animations-disabled', '1');

        // Dark mode switches to dark Super G and dark aspect-clamped wordmark.
        brandmark.isDark = true;
        await microtasksFinished();
        assertTrue(logoButton.getAttribute('style')!.includes(
            `chrome://image?url=${encodeURIComponent(doodle.darkSuperGUrl!)}`));
        const darkImg =
            wordmark.querySelector<HTMLImageElement>('#doodleWordmark')!;
        assertEquals(92, darkImg.width);
        assertEquals(34, darkImg.height);
        assertEquals(
            `chrome://image?url=${
                encodeURIComponent(doodle.darkSmallDoodle!.imageUrl)}`,
            darkImg.getAttribute('src'));

        // Independent fallback: if darkSmallDoodle is missing while
        // darkSuperGUrl is present, #logoButton stays Doodle while #wordmark
        // falls back to the themed dark-mode Google SVG wordmark.
        brandmark.doodle = {
          ...doodle,
          darkSmallDoodle: null,
        };
        await microtasksFinished();
        assertTrue(logoButton.hasAttribute('data-is-doodle'));
        assertFalse(wordmark.hasAttribute('data-is-doodle'));
        assertTrue(!!wordmark.querySelector('svg'));
        assertEquals(
            AIM_THREADS_GOOGLE_SEARCH_LABEL,
            wordmark.getAttribute('aria-label'));
        assertFalse(wordmark.hasAttribute('title'));
        assertEquals(
            DEFAULT_DARK_WORDMARK_FILL,
            getComputedStyle(wordmark.querySelector('svg path')!).fill);

        // Tall/square Doodle wordmarks are clamped to #wordmark's height while
        // preserving aspect ratio.
        brandmark.isDark = false;
        brandmark.doodle = {
          ...doodle,
          smallDoodle: {
            imageUrl: 'https://www.google.com/logos/square_small.png',
            width: 100,
            height: 100,
          },
        };
        await microtasksFinished();
        const squareImg =
            wordmark.querySelector<HTMLImageElement>('#doodleWordmark')!;
        assertEquals(44, squareImg.width);
        assertEquals(44, squareImg.height);

        // RTL mirrors the feathered mask wipe on #doodleWordmark to reveal from
        // inline-start.
        document.documentElement.dir = 'rtl';
        brandmark.expanded = false;
        await microtasksFinished();
        assertTrue(getComputedStyle(squareImg).maskImage.includes('270deg'));
        assertEquals('0% 0px', getComputedStyle(squareImg).maskPosition);

        brandmark.expanded = true;
        await microtasksFinished();
        assertEquals('100% 0px', getComputedStyle(squareImg).maskPosition);

        // Non-HTTPS URLs (including http:// and javascript:) are rejected and
        // fall back to standard assets.
        brandmark.doodle = {
          ...doodle,
          superGUrl: 'http://www.google.com/logos/light_super_g.png',
          smallDoodle: {
            imageUrl: 'http://www.google.com/logos/light_small.png',
            width: 120,
            height: 44,
          },
        };
        await microtasksFinished();
        assertFalse(logoButton.hasAttribute('data-is-doodle'));
        assertFalse(wordmark.hasAttribute('data-is-doodle'));

        brandmark.doodle = {
          ...doodle,
          superGUrl: 'javascript:alert(1)',
          smallDoodle: {
            imageUrl: 'javascript:alert(1)',
            width: 120,
            height: 44,
          },
        };
        await microtasksFinished();
        assertFalse(logoButton.hasAttribute('data-is-doodle'));
        assertFalse(wordmark.hasAttribute('data-is-doodle'));
      });

  async function createHoverBrandmark(
      items: Array<{
        iconSvg: string,
        darkIconSvg?: string,
                   name: string,
                   clientAction: LhsClientAction,
                   placement: LhsItemPlacement,
      }> = [{
        iconSvg: '<svg></svg>',
        name: 'Open sidebar',
        clientAction: LhsClientAction.EXPAND_RAIL,
        placement: LhsItemPlacement.BRANDMARK_HOVER,
      }]): Promise<HTMLButtonElement> {
    loadTimeData.overrideValues({lhsRailConfig: {items}});
    await createBrandmark();
    const hoverButton =
        brandmark.shadowRoot.querySelector<HTMLButtonElement>('#hoverButton');
    assertTrue(!!hoverButton);
    return hoverButton;
  }

  function withAnimationsEnabled(fn: () => void) {
    document.documentElement.style.setProperty('--cr-animations-disabled', '0');
    try {
      fn();
    } finally {
      document.documentElement.style.setProperty(
          '--cr-animations-disabled', '1');
    }
  }

  test(
      'renders first BRANDMARK_HOVER item behind Super G in LTR and RTL',
      async () => {
        const expandSvg = '<svg viewBox="0 0 24 24"><path d="M1 1"/></svg>';
        const darkExpandSvg = '<svg viewBox="0 0 24 24"><path d="M3 3"/></svg>';
        const hoverButton = await createHoverBrandmark([
          {
            iconSvg: expandSvg,
            darkIconSvg: darkExpandSvg,
            name: 'Open sidebar',
            clientAction: LhsClientAction.EXPAND_RAIL,
            placement: LhsItemPlacement.BRANDMARK_HOVER,
          },
          {
            iconSvg: '<svg viewBox="0 0 24 24"><path d="M2 2"/></svg>',
            name: 'Second hover item',
            clientAction: LhsClientAction.NAVIGATE,
            placement: LhsItemPlacement.BRANDMARK_HOVER,
          },
        ]);

        assertEquals('Open sidebar', hoverButton.getAttribute('title'));
        assertFalse(hoverButton.hasAttribute('aria-label'));
        const hoverIcon = hoverButton.querySelector<HTMLElement>('#hoverIcon')!;
        assertEquals(
            `--cr-icon-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(expandSvg)}");`,
            hoverIcon.getAttribute('style'));

        brandmark.isDark = true;
        await microtasksFinished();
        assertEquals(
            `--cr-icon-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(darkExpandSvg)}");`,
            hoverIcon.getAttribute('style'));
        brandmark.isDark = false;
        await microtasksFinished();

        // Super G becomes non-interactive so hover and click pass through.
        const logoButton = brandmark.$.logoButton;
        assertTrue(logoButton.inert);
        assertEquals('none', getComputedStyle(logoButton).pointerEvents);

        // #hoverButton honors --lhs-folded-pointer-events and aligns with
        // #logoButton in LTR and RTL (mirroring #hoverIcon in RTL).
        document.documentElement.style.setProperty(
            '--lhs-folded-pointer-events', 'none');
        assertEquals('none', getComputedStyle(hoverButton).pointerEvents);
        document.documentElement.style.removeProperty(
            '--lhs-folded-pointer-events');

        const ltrLogoRect = logoButton.getBoundingClientRect();
        const ltrButtonRect = hoverButton.getBoundingClientRect();
        assertNear(ltrLogoRect.left, ltrButtonRect.left, LAYOUT_TOLERANCE_PX);
        assertNear(ltrLogoRect.top, ltrButtonRect.top, LAYOUT_TOLERANCE_PX);
        assertNear(40, ltrButtonRect.width, LAYOUT_TOLERANCE_PX);
        assertNear(40, ltrButtonRect.height, LAYOUT_TOLERANCE_PX);
        assertEquals('none', getComputedStyle(hoverIcon).transform);

        document.documentElement.dir = 'rtl';
        const rtlLogoRect = logoButton.getBoundingClientRect();
        const rtlButtonRect = hoverButton.getBoundingClientRect();
        assertNear(rtlLogoRect.right, rtlButtonRect.right, LAYOUT_TOLERANCE_PX);
        assertEquals(
            'matrix(-1, 0, 0, 1, 0, 0)', getComputedStyle(hoverIcon).transform);

        // Clicking #hoverButton fires expand-rail without bubbling or
        // navigating.
        let hostClicked = false;
        brandmark.addEventListener('click', () => {
          hostClicked = true;
        });
        const whenExpandRail = eventToPromise('expand-rail', brandmark);
        hoverButton.click();
        await whenExpandRail;
        assertFalse(hostClicked);
        assertEquals(0, windowProxy.getCallCount('navigate'));
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.ThreadsRail.Action',
                ThreadsRailAction.EXPAND_RAIL_ITEM_CLICKED));
      });

  test(
      'toggles hover button and Super G on pointer, focus, expand, and ' +
          'visibility',
      async () => {
        const hoverButton = await createHoverBrandmark();
        const logoButton = brandmark.$.logoButton;

        assertEquals('1', getComputedStyle(logoButton).opacity);
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        withAnimationsEnabled(() => {
          assertEquals(
              '0.028s, 0.18s, 0s',
              getComputedStyle(logoButton).transitionDuration);
          assertEquals(
              '0.052s, 0.052s, 0s',
              getComputedStyle(logoButton).transitionDelay);
        });

        // Touch pointers and non-hover viewports are ignored.
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'touch'}));
        await microtasksFinished();
        assertEquals('1', getComputedStyle(logoButton).opacity);
        assertEquals('0', getComputedStyle(hoverButton).opacity);

        windowProxy.setResultFor('matchMedia', {matches: false});
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertEquals('1', getComputedStyle(logoButton).opacity);
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        windowProxy.setResultFor('matchMedia', {matches: true});

        // Mouse hover reveals #hoverButton and hides/scales Super G with
        // hover-out timings; leave restores Super G.
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertEquals('1', getComputedStyle(hoverButton).opacity);
        assertEquals('0', getComputedStyle(logoButton).opacity);
        assertEquals(
            'matrix(0.64, 0, 0, 0.64, 0, 0)',
            getComputedStyle(logoButton).transform);
        withAnimationsEnabled(() => {
          assertEquals(
              '0.028s', getComputedStyle(hoverButton).transitionDuration);
          assertEquals('0.052s', getComputedStyle(hoverButton).transitionDelay);
          assertEquals(
              '0.025s, 0.13s, 0s',
              getComputedStyle(logoButton).transitionDuration);
          assertEquals(
              '0.04s, 0s, 0s', getComputedStyle(logoButton).transitionDelay);
        });

        hoverButton.dispatchEvent(new PointerEvent('pointerleave'));
        await microtasksFinished();
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);

        // Keyboard focus reveals #hoverButton and hides Super G; blur restores.
        hoverButton.focus();
        await microtasksFinished();
        assertEquals('1', getComputedStyle(hoverButton).opacity);
        assertEquals('0', getComputedStyle(logoButton).opacity);
        hoverButton.blur();
        await microtasksFinished();
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);

        // Window blur and document.hidden reset active hover.
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertEquals('1', getComputedStyle(hoverButton).opacity);
        assertEquals('0', getComputedStyle(logoButton).opacity);
        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);

        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertEquals('1', getComputedStyle(hoverButton).opacity);
        assertEquals('0', getComputedStyle(logoButton).opacity);
        Object.defineProperty(
            document, 'hidden', {value: true, configurable: true});
        try {
          document.dispatchEvent(new Event('visibilitychange'));
          await microtasksFinished();
          assertEquals('0', getComputedStyle(hoverButton).opacity);
          assertEquals('1', getComputedStyle(logoButton).opacity);
        } finally {
          Reflect.deleteProperty(document, 'hidden');
        }

        // Expanding while hovered resets hover, cuts out #hoverButton, ignores
        // pointerenter while expanded, and uses expand timings on #logoButton;
        // collapsing restores Super G.
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        brandmark.expanded = true;
        await microtasksFinished();
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertTrue(hoverButton.inert);
        assertEquals('hidden', getComputedStyle(hoverButton).visibility);
        assertEquals('hidden', getComputedStyle(logoButton).visibility);
        withAnimationsEnabled(() => {
          assertEquals(
              '0.025s, 0s', getComputedStyle(hoverButton).transitionDuration);
          assertEquals(
              '0.05s, 0.14s, 0s',
              getComputedStyle(logoButton).transitionDuration);
        });

        brandmark.expanded = false;
        await microtasksFinished();
        assertFalse(hoverButton.inert);
        assertTrue(logoButton.inert);
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);
      });

  test(
      'restores focus to #hoverButton based on focusVisible across tab switch',
      async () => {
        assertFalse(brandmark.focusHoverItem());
        const hoverButton = await createHoverBrandmark();
        const logoButton = brandmark.$.logoButton;

        brandmark.expanded = true;
        await microtasksFinished();

        // Flipping expanded back to false synchronously flushes inert before
        // focusing #hoverButton; focusVisible=false (pointer close) keeps
        // Super G visible while restoring DOM focus to #hoverButton.
        brandmark.expanded = false;
        assertTrue(brandmark.focusHoverItem());
        await microtasksFinished();
        assertEquals(hoverButton, brandmark.shadowRoot.activeElement);
        assertFalse(hoverButton.matches(':focus-visible'));
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);

        // Keeps Super G visible across a tab/window switch while #hoverButton
        // holds non-visible restored focus.
        hoverButton.dispatchEvent(
            new FocusEvent('focusout', {bubbles: true, relatedTarget: null}));
        window.dispatchEvent(new FocusEvent('blur'));
        window.dispatchEvent(new FocusEvent('focus'));
        hoverButton.dispatchEvent(
            new FocusEvent('focusin', {bubbles: true, relatedTarget: null}));
        await microtasksFinished();
        assertFalse(hoverButton.matches(':focus-visible'));
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);

        // focusVisible=true (keyboard close) reveals #hoverButton and its focus
        // ring even when #hoverButton already holds focus.
        assertTrue(brandmark.focusHoverItem(/*focusVisible=*/ true));
        await microtasksFinished();
        assertEquals(hoverButton, brandmark.shadowRoot.activeElement);
        assertTrue(hoverButton.matches(':focus-visible'));
        assertEquals('1', getComputedStyle(hoverButton).opacity);
        assertEquals('0', getComputedStyle(logoButton).opacity);

        // Switching back to focusVisible=false while already focused hides
        // #hoverButton again and restores Super G.
        assertTrue(brandmark.focusHoverItem(/*focusVisible=*/ false));
        await microtasksFinished();
        assertFalse(hoverButton.matches(':focus-visible'));
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);

        // Real blur followed by keyboard/script focus reveals #hoverButton.
        hoverButton.blur();
        await microtasksFinished();
        hoverButton.focus();
        await microtasksFinished();
        assertTrue(hoverButton.matches(':focus-visible'));
        assertEquals('1', getComputedStyle(hoverButton).opacity);
        assertEquals('0', getComputedStyle(logoButton).opacity);
      });

  test(
      'hides Doodle Super G under hover toggle and expands to Doodle wordmark',
      async () => {
        const hoverButton = await createHoverBrandmark();
        const logoButton = brandmark.$.logoButton;

        brandmark.doodle = {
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
        await microtasksFinished();
        assertTrue(logoButton.hasAttribute('data-is-doodle'));
        assertTrue(logoButton.inert);
        assertEquals('none', getComputedStyle(logoButton).pointerEvents);

        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertEquals('0', getComputedStyle(logoButton).opacity);
        assertEquals(
            'matrix(0.64, 0, 0, 0.64, 0, 0)',
            getComputedStyle(logoButton).transform);

        brandmark.expanded = true;
        await microtasksFinished();
        assertTrue(hoverButton.inert);
        assertTrue(brandmark.$.wordmark.hasAttribute('data-is-doodle'));
        assertEquals('1', getComputedStyle(brandmark.$.wordmark).opacity);

        brandmark.expanded = false;
        await microtasksFinished();
        assertFalse(hoverButton.inert);
        assertTrue(logoButton.hasAttribute('data-is-doodle'));
        assertEquals('1', getComputedStyle(logoButton).opacity);
      });
});
