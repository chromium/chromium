// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {LhsRailConfig, ThreadsRailElement} from 'chrome://new-tab-page/lazy_load.js';
import {ComposeboxWindowProxy, LhsClientAction, LhsIconRenderMode, LhsItemPlacement, ThreadsRailAction} from 'chrome://new-tab-page/lazy_load.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertNear, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock, LAYOUT_TOLERANCE_PX} from '../test_support.js';

const AIM_THREADS_GOOGLE_SEARCH_LABEL = 'Google Search';
const GOOGLE_BASE_URL = 'https://www.google.com/';

suite('NewTabPageThreadsRailTest', () => {
  let threadsRailElement: ThreadsRailElement;
  let windowProxy: TestMock<ComposeboxWindowProxy>;
  let metrics: MetricsTracker;

  async function createThreadsRail(
      config: Partial<LhsRailConfig> = {items: []}) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const fullConfig: LhsRailConfig = {
      ghostLoaderMenuItemCount: 2,
      ...config,
    };
    loadTimeData.overrideValues({lhsRailConfig: fullConfig});
    threadsRailElement = document.createElement('cr-threads-rail');
    document.body.appendChild(threadsRailElement);
    await microtasksFinished();
  }

  setup(async () => {
    metrics = fakeMetricsPrivate();
    windowProxy = installMock(ComposeboxWindowProxy);
    loadTimeData.overrideValues({
      aimThreadsGoogleSearchLabel: AIM_THREADS_GOOGLE_SEARCH_LABEL,
      googleBaseUrl: GOOGLE_BASE_URL,
    });
    await createThreadsRail();
  });

  test('records shown metric when attached to DOM', () => {
    assertEquals(1, metrics.count('NewTabPage.ThreadsRail.Shown', true));
  });

  test(
      'renders logo button and no rail items when config is empty',
      async () => {
        const logoButton =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>(
                '#logoButton');
        assertTrue(!!logoButton);
        assertTrue(isVisible(logoButton));
        assertEquals(
            AIM_THREADS_GOOGLE_SEARCH_LABEL, logoButton.getAttribute('title'));
        assertTrue(logoButton.hasAttribute('suppress-rtl-flip'));

        assertEquals(
            0,
            threadsRailElement.shadowRoot
                .querySelectorAll('#iconsContainer cr-icon-button')
                .length);

        await createThreadsRail({});
        assertEquals(
            0,
            threadsRailElement.shadowRoot
                .querySelectorAll('#iconsContainer cr-icon-button')
                .length);
      });

  test('navigates to Google base URL on logo button click', () => {
    let hostClicked = false;
    threadsRailElement.addEventListener('click', () => {
      hostClicked = true;
    });
    const logoButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>('#logoButton');
    assertTrue(!!logoButton);

    logoButton.click();

    const args = windowProxy.getArgs('navigate');
    assertEquals(1, args.length);
    assertEquals(GOOGLE_BASE_URL, args[0]);
    assertFalse(hostClicked);
    assertEquals(1, metrics.count('NewTabPage.ThreadsRail.Action'));
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.ThreadsRail.Action', ThreadsRailAction.LOGO_CLICKED));
  });

  test('renders items and tooltips from lhsRailConfig', async () => {
    const historySvg = '<svg viewBox="0 0 24 24"><path d="M1 1"/></svg>';
    const newThreadSvg = '<svg viewBox="0 0 24 24"><path d="M2 2"/></svg>';
    const tasksSvg = '<svg viewBox="0 0 24 24"><path d="M3 3"/></svg>';
    await createThreadsRail({
      items: [
        {
          iconSvg: historySvg,
          name: 'AI Mode history',
          clientAction: LhsClientAction.EXPAND_RAIL,
        },
        {
          iconSvg: newThreadSvg,
          name: 'Start new AI Mode search',
          clientAction: LhsClientAction.FOCUS_REALBOX_AIM,
        },
        {
          iconSvg: tasksSvg,
          name: 'Scheduled Tasks',
          clientAction: LhsClientAction.NAVIGATE,
          targetUrl: 'https://www.google.com/search?udm=50',
        },
        {
          iconSvg: '',
          name: '',
          clientAction: LhsClientAction.UNSPECIFIED,
        },
      ],
    });

    const itemButtons =
        threadsRailElement.shadowRoot.querySelectorAll<HTMLElement>(
            '#iconsContainer cr-icon-button');
    assertEquals(4, itemButtons.length);

    const historyButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '[data-index="0"]');
    assertTrue(!!historyButton);
    assertEquals(
        `--cr-icon-image: url("data:image/svg+xml;charset=utf-8,${
            encodeURIComponent(historySvg)}");`,
        historyButton.getAttribute('style'));
    assertEquals('AI Mode history', historyButton.getAttribute('title'));

    const newSearchButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '[data-index="1"]');
    assertTrue(!!newSearchButton);
    assertTrue(newSearchButton.getAttribute('style')!.includes(
        encodeURIComponent(newThreadSvg)));
    assertEquals(
        'Start new AI Mode search', newSearchButton.getAttribute('title'));

    const tasksButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '[data-index="2"]');
    assertTrue(!!tasksButton);
    assertTrue(tasksButton.getAttribute('style')!.includes(
        encodeURIComponent(tasksSvg)));
    assertEquals('Scheduled Tasks', tasksButton.getAttribute('title'));

    const emptyItemButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '[data-index="3"]');
    assertTrue(!!emptyItemButton);
    assertFalse(emptyItemButton.hasAttribute('style'));
    assertFalse(emptyItemButton.hasAttribute('title'));
  });

  test('handles click actions for configured rail items', async () => {
    const tasksUrl = 'https://www.google.com/search?udm=50&tasks=1';
    const unspecifiedUrl = 'https://www.google.com/search?udm=50&creations=1';
    const unknownActionUrl = 'https://www.google.com/search?udm=50&future=1';
    await createThreadsRail({
      items: [
        {
          iconSvg: '<svg></svg>',
          name: 'AI Mode history',
          clientAction: LhsClientAction.EXPAND_RAIL,
          targetUrl: 'https://www.google.com/search?udm=50&atvm=1',
        },
        {
          iconSvg: '<svg></svg>',
          name: 'Start new AI Mode search',
          clientAction: LhsClientAction.FOCUS_REALBOX_AIM,
        },
        {
          iconSvg: '<svg></svg>',
          name: 'Scheduled Tasks',
          clientAction: LhsClientAction.NAVIGATE,
          targetUrl: tasksUrl,
        },
        {
          iconSvg: '<svg></svg>',
          name: 'Unspecified Action',
          clientAction: LhsClientAction.UNSPECIFIED,
          targetUrl: unspecifiedUrl,
        },
        {
          iconSvg: '<svg></svg>',
          name: 'Future Action',
          clientAction: 99,
          targetUrl: unknownActionUrl,
        },
      ],
    });

    let hostClicked = false;
    threadsRailElement.addEventListener('click', () => {
      hostClicked = true;
    });

    // 1. EXPAND_RAIL dispatches expand-rail without navigating.
    const expandButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '[data-index="0"]');
    assertTrue(!!expandButton);
    const whenExpandRail = eventToPromise('expand-rail', threadsRailElement);
    expandButton.click();
    await whenExpandRail;
    assertEquals(0, windowProxy.getCallCount('navigate'));
    assertFalse(hostClicked);
    assertEquals(1, metrics.count('NewTabPage.ThreadsRail.Action'));
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.ThreadsRail.Action',
            ThreadsRailAction.EXPAND_RAIL_ITEM_CLICKED));

    // 2. FOCUS_REALBOX_AIM dispatches open-composebox without navigating.
    const newSearchButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '[data-index="1"]');
    assertTrue(!!newSearchButton);
    const whenOpenComposebox =
        eventToPromise('open-composebox', threadsRailElement);
    newSearchButton.click();
    await whenOpenComposebox;
    assertEquals(0, windowProxy.getCallCount('navigate'));
    assertFalse(hostClicked);
    assertEquals(2, metrics.count('NewTabPage.ThreadsRail.Action'));
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.ThreadsRail.Action',
            ThreadsRailAction.FOCUS_REALBOX_AIM_ITEM_CLICKED));

    // 3. NAVIGATE navigates to targetUrl.
    const tasksButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '[data-index="2"]');
    assertTrue(!!tasksButton);
    tasksButton.click();
    assertEquals(1, windowProxy.getCallCount('navigate'));
    assertEquals(tasksUrl, windowProxy.getArgs('navigate')[0]);
    assertFalse(hostClicked);
    assertEquals(3, metrics.count('NewTabPage.ThreadsRail.Action'));
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.ThreadsRail.Action',
            ThreadsRailAction.NAVIGATE_ITEM_CLICKED));

    // 4. UNSPECIFIED navigates to targetUrl and records
    // UNSPECIFIED_NAVIGATE_ITEM_CLICKED.
    const unspecifiedButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '[data-index="3"]');
    assertTrue(!!unspecifiedButton);
    unspecifiedButton.click();
    assertEquals(2, windowProxy.getCallCount('navigate'));
    assertEquals(unspecifiedUrl, windowProxy.getArgs('navigate')[1]);
    assertFalse(hostClicked);
    assertEquals(4, metrics.count('NewTabPage.ThreadsRail.Action'));
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.ThreadsRail.Action',
            ThreadsRailAction.UNSPECIFIED_NAVIGATE_ITEM_CLICKED));

    // 5. Unrecognized future ClientAction values fall back to targetUrl and
    // record FALLBACK_NAVIGATE_ITEM_CLICKED.
    const unknownActionButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '[data-index="4"]');
    assertTrue(!!unknownActionButton);
    unknownActionButton.click();
    assertEquals(3, windowProxy.getCallCount('navigate'));
    assertEquals(unknownActionUrl, windowProxy.getArgs('navigate')[2]);
    assertFalse(hostClicked);
    assertEquals(5, metrics.count('NewTabPage.ThreadsRail.Action'));
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.ThreadsRail.Action',
            ThreadsRailAction.FALLBACK_NAVIGATE_ITEM_CLICKED));
  });

  test('does not navigate when targetUrl is missing', async () => {
    await createThreadsRail({
      items: [
        {
          iconSvg: '<svg></svg>',
          name: 'Missing URL',
          clientAction: LhsClientAction.NAVIGATE,
        },
        {
          iconSvg: '<svg></svg>',
          name: 'Unspecified Missing URL',
          clientAction: LhsClientAction.UNSPECIFIED,
        },
        {
          iconSvg: '<svg></svg>',
          name: 'Unknown Action Missing URL',
          clientAction: 99,
        },
      ],
    });

    const buttons = threadsRailElement.shadowRoot.querySelectorAll<HTMLElement>(
        '#iconsContainer cr-icon-button');
    assertEquals(3, buttons.length);
    for (const button of buttons) {
      button.click();
    }
    assertEquals(0, windowProxy.getCallCount('navigate'));
    assertEquals(0, metrics.count('NewTabPage.ThreadsRail.Action'));
  });

  test('only propagates clicks directly on #rail', async () => {
    await createThreadsRail({
      items: [
        {
          iconSvg: '<svg></svg>',
          name: 'AI Mode history',
          clientAction: LhsClientAction.EXPAND_RAIL,
        },
      ],
    });
    let hostClickCount = 0;
    threadsRailElement.addEventListener('click', () => {
      hostClickCount++;
    });

    const iconsContainer =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '#iconsContainer');
    assertTrue(!!iconsContainer);
    iconsContainer.click();
    assertEquals(0, hostClickCount);
    assertEquals(0, metrics.count('NewTabPage.ThreadsRail.Action'));

    const rail =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>('#rail');
    assertTrue(!!rail);
    rail.click();
    assertEquals(1, hostClickCount);
    assertEquals(1, metrics.count('NewTabPage.ThreadsRail.Action'));
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.ThreadsRail.Action',
            ThreadsRailAction.RAIL_BACKGROUND_CLICKED));
  });

  test(
      'omits logo button and preserves layout when hideLogo is true',
      async () => {
        await createThreadsRail({
          items: [
            {
              iconSvg: '<svg></svg>',
              name: 'AI Mode history',
              clientAction: LhsClientAction.EXPAND_RAIL,
            },
          ],
        });
        const rail =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>('#rail')!;
        const iconsContainer =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>(
                '#iconsContainer')!;
        const defaultWidth = rail.offsetWidth;
        const defaultIconsTop = iconsContainer.getBoundingClientRect().top -
            rail.getBoundingClientRect().top;

        threadsRailElement.hideLogo = true;
        await microtasksFinished();

        assertFalse(
            !!threadsRailElement.shadowRoot.querySelector('#logoButton'));
        assertEquals(defaultWidth, rail.offsetWidth);
        assertNear(
            defaultIconsTop,
            iconsContainer.getBoundingClientRect().top -
                rail.getBoundingClientRect().top,
            LAYOUT_TOLERANCE_PX);
      });

  test('focuses the item with the requested action', async () => {
    await createThreadsRail({
      items: [
        {
          iconSvg: '<svg></svg>',
          name: 'New thread',
          clientAction: LhsClientAction.FOCUS_REALBOX_AIM,
        },
        {
          iconSvg: '<svg></svg>',
          name: 'Open sidebar',
          clientAction: LhsClientAction.EXPAND_RAIL,
        },
      ],
    });

    const newThreadButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '[data-index="0"]')!;
    const expandButton =
        threadsRailElement.shadowRoot.querySelector<HTMLElement>(
            '[data-index="1"]')!;

    threadsRailElement.focusItemWithAction(LhsClientAction.FOCUS_REALBOX_AIM);
    assertEquals(newThreadButton, threadsRailElement.shadowRoot.activeElement);

    threadsRailElement.focusItemWithAction(LhsClientAction.EXPAND_RAIL);
    await microtasksFinished();

    assertEquals(expandButton, threadsRailElement.shadowRoot.activeElement);
  });

  test(
      'aligns rail width, logo, and icons container in LTR and RTL',
      async () => {
        const emptyRail =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>('#rail')!;
        assertEquals(64, emptyRail.offsetWidth);

        await createThreadsRail({
          items: [
            {
              iconSvg: '<svg></svg>',
              name: 'AI Mode history',
              clientAction: LhsClientAction.EXPAND_RAIL,
            },
          ],
        });

        const rail =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>('#rail')!;
        const logoButton =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>(
                '#logoButton')!;
        const iconsContainer =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>(
                '#iconsContainer')!;

        assertEquals(64, rail.offsetWidth);
        const ltrRailRect = rail.getBoundingClientRect();
        const ltrLogoRect = logoButton.getBoundingClientRect();
        const ltrIconsRect = iconsContainer.getBoundingClientRect();
        assertNear(
            ltrRailRect.left + 12, ltrLogoRect.left, LAYOUT_TOLERANCE_PX);
        assertNear(ltrRailRect.top + 30, ltrLogoRect.top, LAYOUT_TOLERANCE_PX);
        assertNear(ltrRailRect.top + 88, ltrIconsRect.top, LAYOUT_TOLERANCE_PX);

        document.documentElement.dir = 'rtl';
        try {
          const rtlRailRect = rail.getBoundingClientRect();
          const rtlLogoRect = logoButton.getBoundingClientRect();
          const rtlIconsRect = iconsContainer.getBoundingClientRect();
          assertNear(
              rtlRailRect.right - 12, rtlLogoRect.right, LAYOUT_TOLERANCE_PX);
          assertNear(
              rtlRailRect.top + 30, rtlLogoRect.top, LAYOUT_TOLERANCE_PX);
          assertNear(
              rtlRailRect.top + 88, rtlIconsRect.top, LAYOUT_TOLERANCE_PX);
        } finally {
          document.documentElement.dir = '';
        }
      });

  test(
      'renders multicolor and dark icons and falls back for unknown modes',
      async () => {
        const lightGradientSvg =
            '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 140 140">' +
            '<defs><linearGradient id="a"><stop stop-color="#d8eafe"/>' +
            '<stop offset="1" stop-color="#6ea2ff"/></linearGradient></defs>' +
            '<rect width="140" height="114" fill="url(#a)"/></svg>';
        const darkGradientSvg =
            '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 140 140">' +
            '<defs><linearGradient id="a"><stop stop-color="#001432"/>' +
            '<stop offset="1" stop-color="#aeabee"/></linearGradient></defs>' +
            '<rect width="140" height="114" fill="url(#a)"/></svg>';
        const lightOnlyMulticolorSvg =
            '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">' +
            '<circle cx="12" cy="12" r="10" fill="#1a95ff"/></svg>';
        const monoLightSvg = '<svg viewBox="0 0 24 24"><path d="M1 1"/></svg>';
        const monoDarkSvg = '<svg viewBox="0 0 24 24"><path d="M2 2"/></svg>';
        const unknownModeSvg =
            '<svg viewBox="0 0 24 24"><path d="M3 3"/></svg>';

        await createThreadsRail({
          items: [
            {
              iconSvg: lightGradientSvg,
              darkIconSvg: darkGradientSvg,
              iconRenderMode: LhsIconRenderMode.MULTICOLOR,
              name: 'Agent Mode',
              clientAction: LhsClientAction.NAVIGATE,
              targetUrl: 'https://www.google.com/search?nem=359&nfep=1',
            },
            {
              iconSvg: lightOnlyMulticolorSvg,
              iconRenderMode: LhsIconRenderMode.MULTICOLOR,
              name: 'Light-only Multicolor',
              clientAction: LhsClientAction.NAVIGATE,
              targetUrl: 'https://www.google.com/search?udm=50',
            },
            {
              iconSvg: monoLightSvg,
              darkIconSvg: monoDarkSvg,
              iconRenderMode: LhsIconRenderMode.MONOCHROME,
              name: 'Library',
              clientAction: LhsClientAction.NAVIGATE,
              targetUrl: 'https://www.google.com/search?udm=50&aah=1',
            },
            {
              iconSvg: unknownModeSvg,
              iconRenderMode: 99,
              name: 'Future Mode',
              clientAction: LhsClientAction.NAVIGATE,
              targetUrl: 'https://www.google.com/search?udm=50&future=1',
            },
            {
              iconSvg: '',
              iconRenderMode: LhsIconRenderMode.MULTICOLOR,
              name: 'Empty Multicolor',
              clientAction: LhsClientAction.NAVIGATE,
            },
          ],
        });

        const agentButton =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>(
                '[data-index="0"]')!;
        const lightOnlyButton =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>(
                '[data-index="1"]')!;
        const libraryButton =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>(
                '[data-index="2"]')!;
        const futureModeButton =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>(
                '[data-index="3"]')!;
        const emptyMulticolorButton =
            threadsRailElement.shadowRoot.querySelector<HTMLElement>(
                '[data-index="4"]')!;

        // Light mode: multicolor items use background-image and suppress RTL
        // flip; monochrome and unrecognized modes use --cr-icon-image masks.
        assertTrue(agentButton.hasAttribute('data-multicolor'));
        assertTrue(agentButton.hasAttribute('suppress-rtl-flip'));
        assertEquals(
            `background-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(lightGradientSvg)}");`,
            agentButton.getAttribute('style'));
        const agentStyle = getComputedStyle(agentButton);
        assertTrue(
            agentStyle.backgroundImage.startsWith('url("data:image/svg+xml;'));
        assertEquals('20px 20px', agentStyle.backgroundSize);
        assertEquals('auto', agentStyle.forcedColorAdjust);
        const agentMask =
            agentButton.shadowRoot!.querySelector<HTMLElement>('#maskedImage')!;
        assertEquals(
            'rgba(0, 0, 0, 0)', getComputedStyle(agentMask).backgroundColor);

        assertTrue(lightOnlyButton.hasAttribute('data-multicolor'));
        assertTrue(lightOnlyButton.hasAttribute('suppress-rtl-flip'));
        assertEquals(
            `background-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(lightOnlyMulticolorSvg)}");`,
            lightOnlyButton.getAttribute('style'));

        assertFalse(libraryButton.hasAttribute('data-multicolor'));
        assertFalse(libraryButton.hasAttribute('suppress-rtl-flip'));
        assertEquals(
            `--cr-icon-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(monoLightSvg)}");`,
            libraryButton.getAttribute('style'));

        assertFalse(futureModeButton.hasAttribute('data-multicolor'));
        assertFalse(futureModeButton.hasAttribute('suppress-rtl-flip'));
        assertEquals(
            `--cr-icon-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(unknownModeSvg)}");`,
            futureModeButton.getAttribute('style'));

        assertTrue(emptyMulticolorButton.hasAttribute('data-multicolor'));
        assertFalse(emptyMulticolorButton.hasAttribute('style'));

        // Dark mode: items with darkIconSvg swap to the dark asset; items
        // without darkIconSvg fall back to iconSvg.
        threadsRailElement.isDark = true;
        await microtasksFinished();

        assertEquals(
            `background-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(darkGradientSvg)}");`,
            agentButton.getAttribute('style'));
        assertEquals(
            `background-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(lightOnlyMulticolorSvg)}");`,
            lightOnlyButton.getAttribute('style'));
        assertEquals(
            `--cr-icon-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(monoDarkSvg)}");`,
            libraryButton.getAttribute('style'));
        assertEquals(
            `--cr-icon-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(unknownModeSvg)}");`,
            futureModeButton.getAttribute('style'));

        // Returning to light mode restores light assets.
        threadsRailElement.isDark = false;
        await microtasksFinished();
        assertEquals(
            `background-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(lightGradientSvg)}");`,
            agentButton.getAttribute('style'));
        assertEquals(
            `--cr-icon-image: url("data:image/svg+xml;charset=utf-8,${
                encodeURIComponent(monoLightSvg)}");`,
            libraryButton.getAttribute('style'));
      });

  test(
      'omits only the first BRANDMARK_HOVER item when hideLogo is true',
      async () => {
        const secondHoverUrl = 'https://www.google.com/search?udm=50&second=1';
        await createThreadsRail({
          items: [
            {
              iconSvg: '<svg viewBox="0 0 24 24"><path d="M1 1"/></svg>',
              name: 'Open sidebar',
              clientAction: LhsClientAction.EXPAND_RAIL,
              placement: LhsItemPlacement.BRANDMARK_HOVER,
            },
            {
              iconSvg: '<svg viewBox="0 0 24 24"><path d="M2 2"/></svg>',
              name: 'Second hover item',
              clientAction: LhsClientAction.NAVIGATE,
              targetUrl: secondHoverUrl,
              placement: LhsItemPlacement.BRANDMARK_HOVER,
            },
            {
              iconSvg: '<svg viewBox="0 0 24 24"><path d="M3 3"/></svg>',
              name: 'New thread',
              clientAction: LhsClientAction.FOCUS_REALBOX_AIM,
              placement: LhsItemPlacement.RAIL,
            },
            {
              iconSvg: '<svg viewBox="0 0 24 24"><path d="M4 4"/></svg>',
              name: 'Future placement',
              clientAction: LhsClientAction.NAVIGATE,
              targetUrl: 'https://www.google.com/search?udm=50&future=1',
              placement: 99,
            },
          ],
        });

        // When hideLogo is false, all items render in #iconsContainer in order.
        let railButtons =
            threadsRailElement.shadowRoot.querySelectorAll<HTMLElement>(
                '#iconsContainer cr-icon-button');
        assertEquals(4, railButtons.length);
        assertEquals('Open sidebar', railButtons[0]!.getAttribute('title'));
        assertEquals(
            'Second hover item', railButtons[1]!.getAttribute('title'));
        assertEquals('New thread', railButtons[2]!.getAttribute('title'));
        assertEquals('Future placement', railButtons[3]!.getAttribute('title'));
        threadsRailElement.focusItemWithAction(LhsClientAction.EXPAND_RAIL);
        assertEquals(
            railButtons[0], threadsRailElement.shadowRoot.activeElement);

        // When hideLogo is true, only the first BRANDMARK_HOVER item is omitted
        // so the brandmark overlay owns it; remaining items keep their order.
        threadsRailElement.hideLogo = true;
        await microtasksFinished();

        railButtons =
            threadsRailElement.shadowRoot.querySelectorAll<HTMLElement>(
                '#iconsContainer cr-icon-button');
        assertEquals(3, railButtons.length);
        assertEquals(
            'Second hover item', railButtons[0]!.getAttribute('title'));
        assertEquals('New thread', railButtons[1]!.getAttribute('title'));
        assertEquals('Future placement', railButtons[2]!.getAttribute('title'));

        railButtons[0]!.click();
        assertEquals(1, windowProxy.getCallCount('navigate'));
        assertEquals(secondHoverUrl, windowProxy.getArgs('navigate')[0]);

        threadsRailElement.focusItemWithAction(
            LhsClientAction.FOCUS_REALBOX_AIM);
        assertEquals(
            railButtons[1], threadsRailElement.shadowRoot.activeElement);
      });
});
