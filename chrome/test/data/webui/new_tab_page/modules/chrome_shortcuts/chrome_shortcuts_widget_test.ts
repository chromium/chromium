// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ChromeShortcutsWidgetElement, DisableModuleEvent} from 'chrome://new-tab-page/lazy_load.js';
import {chromeShortcutsDescriptor, ChromeShortcutsProxyImpl, ModuleRegistry} from 'chrome://new-tab-page/lazy_load.js';
import type {ChromeShortcut} from 'chrome://new-tab-page/new_tab_page.js';
import {ChromeShortcutsPageHandlerRemote, ChromeShortcutType} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

suite('NewTabPageModulesChromeShortcutsWidgetTest', () => {
  let handler: TestMock<ChromeShortcutsPageHandlerRemote>;

  const DEFAULT_SHORTCUTS: ChromeShortcut[] = [
    {type: ChromeShortcutType.kBookmarks, title: 'Bookmarks', itemCount: 312},
    {
      type: ChromeShortcutType.kReadingList,
      title: 'Reading list',
      itemCount: 3,
    },
    {type: ChromeShortcutType.kRecentTabs, title: 'Recent tabs', itemCount: 5},
    {type: ChromeShortcutType.kHistory, title: 'History', itemCount: null},
  ];

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = installMock(
        ChromeShortcutsPageHandlerRemote,
        mock => ChromeShortcutsProxyImpl.setInstance(
            new ChromeShortcutsProxyImpl(mock)));
  });

  async function createChromeShortcutsWidget(
      shortcuts: ChromeShortcut[] = DEFAULT_SHORTCUTS):
      Promise<ChromeShortcutsWidgetElement|null> {
    handler.setPromiseResolveFor('getShortcuts', {shortcuts});
    const module = await chromeShortcutsDescriptor.initialize(0) as
        ChromeShortcutsWidgetElement |
        null;
    if (module) {
      module.style.width = '280px';
      module.style.height = '250px';
      document.body.append(module);
      await microtasksFinished();
    }
    return module;
  }

  test('renders header and Chrome shortcut tiles from browser', async () => {
    const module = await createChromeShortcutsWidget();
    assertTrue(!!module);

    assertTrue(isVisible(module.$.moduleHeader));
    assertEquals(
        loadTimeData.getString('modulesChromeShortcutsTitle'),
        module.$.moduleHeader.headerText);
    assertTrue(isVisible(module.$.shortcutsGrid));

    const tiles =
        module.shadowRoot.querySelectorAll<HTMLButtonElement>('.shortcut-tile');
    assertEquals(4, tiles.length);

    const expected = [
      {title: 'Bookmarks', icon: 'chrome_shortcuts:star', count: '312'},
      {
        title: 'Reading list',
        icon: 'chrome_shortcuts:reading-list',
        count: '3',
      },
      {title: 'Recent tabs', icon: 'chrome_shortcuts:tab-recent', count: '5'},
      {title: 'History', icon: 'cr:history', count: null},
    ];

    for (let i = 0; i < expected.length; i++) {
      const tile = tiles[i]!;
      assertEquals(
          expected[i]!.title,
          tile.querySelector('.tile-label')!.textContent.trim());
      assertEquals(
          expected[i]!.icon,
          tile.querySelector('.tile-icon')!.getAttribute('icon'));
      if (expected[i]!.count !== null) {
        assertEquals(
            expected[i]!.count, tile.querySelector('.tile-count')!.textContent);
        assertEquals(
            `${expected[i]!.title}, ${expected[i]!.count}`,
            tile.getAttribute('aria-label'));
      } else {
        assertEquals(null, tile.querySelector('.tile-count'));
        assertEquals(expected[i]!.title, tile.getAttribute('aria-label'));
      }
    }
  });

  test('returns null when getShortcuts returns empty list', async () => {
    const module = await createChromeShortcutsWidget([]);
    assertFalse(!!module);
  });

  test('renders zero item count and omits null item counts', async () => {
    const module = await createChromeShortcutsWidget([
      {type: ChromeShortcutType.kBookmarks, title: 'Bookmarks', itemCount: 0},
      {
        type: ChromeShortcutType.kReadingList,
        title: 'Reading list',
        itemCount: null,
      },
    ]);
    assertTrue(!!module);

    const tiles =
        module.shadowRoot.querySelectorAll<HTMLButtonElement>('.shortcut-tile');
    assertEquals(2, tiles.length);
    assertEquals('0', tiles[0]!.querySelector('.tile-count')!.textContent);
    assertEquals(null, tiles[1]!.querySelector('.tile-count'));
  });

  test(
      'clicking each shortcut tile fires usage and opens shortcut',
      async () => {
        const module = await createChromeShortcutsWidget();
        assertTrue(!!module);

        const tiles = module.shadowRoot.querySelectorAll<HTMLButtonElement>(
            '.shortcut-tile');
        assertEquals(4, tiles.length);

        const expectedTypes = [
          ChromeShortcutType.kBookmarks,
          ChromeShortcutType.kReadingList,
          ChromeShortcutType.kRecentTabs,
          ChromeShortcutType.kHistory,
        ];

        for (let i = 0; i < expectedTypes.length; i++) {
          handler.resetResolver('openShortcut');
          const usageFired = eventToPromise('usage', module);
          tiles[i]!.click();
          await usageFired;
          assertEquals(
              expectedTypes[i], await handler.whenCalled('openShortcut'));
        }
      });

  test('clicking the disable button fires a disable module event', async () => {
    const module = await createChromeShortcutsWidget();
    assertTrue(!!module);

    const whenFired = eventToPromise('disable-module', module);
    const disableButton =
        module.$.moduleHeader.shadowRoot.querySelector<HTMLElement>('#disable');
    assertTrue(!!disableButton);
    disableButton.click();

    const event: DisableModuleEvent = await whenFired;
    assertEquals(
        loadTimeData.getStringF(
            'disableModuleToastMessage',
            loadTimeData.getString('modulesChromeShortcutsTitle')),
        event.detail.message);
  });

  test('registers descriptor in module registry', async () => {
    handler.setPromiseResolveFor('getShortcuts', {shortcuts: DEFAULT_SHORTCUTS});
    const module = await ModuleRegistry.getInstance().initializeModuleById(
        'chrome_shortcuts', 0);
    assertTrue(!!module);
    assertEquals(chromeShortcutsDescriptor, module.descriptor);
    assertEquals(1, module.elements.length);
  });

  test('fits without clipping and adapts grid across resizes', async () => {
    const host = document.createElement('div');
    host.style.boxSizing = 'border-box';
    host.style.display = 'flex';
    host.style.padding = '16px 16px 10px 16px';
    document.body.append(host);

    handler.setPromiseResolveFor(
        'getShortcuts', {shortcuts: DEFAULT_SHORTCUTS});
    const module = await chromeShortcutsDescriptor.initialize(0) as
        ChromeShortcutsWidgetElement;
    assertTrue(!!module);
    host.append(module);
    await microtasksFinished();

    assertEquals('size', getComputedStyle(module).containerType);
    assertEquals('0px', getComputedStyle(module.$.moduleHeader).marginTop);

    const tiles = Array.from(
        module.shadowRoot.querySelectorAll<HTMLButtonElement>(
            '.shortcut-tile'));
    assertEquals(4, tiles.length);

    const setHostSize = async (width: number, height: number) => {
      host.style.width = `${width}px`;
      host.style.height = `${height}px`;
      await microtasksFinished();
    };

    const assertNoClipping = () => {
      const moduleRect = module.getBoundingClientRect();
      const gridRect = module.$.shortcutsGrid.getBoundingClientRect();
      assertTrue(module.scrollHeight <= module.clientHeight + 1);
      assertTrue(gridRect.bottom <= moduleRect.bottom + 1);
      for (const tile of tiles) {
        const tileRect = tile.getBoundingClientRect();
        assertTrue(tileRect.height > 0);
        assertTrue(tileRect.right <= moduleRect.right + 1);
        assertTrue(tileRect.bottom <= moduleRect.bottom + 1);
      }
    };

    // 1x1 (312x276): 2x2 tile grid fitting inside the card with no clipping.
    await setHostSize(312, 276);
    assertNoClipping();
    let rects = tiles.map(t => t.getBoundingClientRect());
    assertEquals(Math.round(rects[0]!.top), Math.round(rects[1]!.top));
    assertEquals(Math.round(rects[2]!.top), Math.round(rects[3]!.top));
    assertTrue(rects[2]!.top > rects[0]!.bottom);
    assertEquals(Math.round(rects[0]!.left), Math.round(rects[2]!.left));
    assertEquals(Math.round(rects[1]!.left), Math.round(rects[3]!.left));

    // 2x1, 3x1, 4x1 (wide single row): 4 tiles side-by-side in 1 row.
    for (const width of [632, 952, 1272]) {
      await setHostSize(width, 276);
      assertNoClipping();
      rects = tiles.map(t => t.getBoundingClientRect());
      for (let i = 1; i < rects.length; i++) {
        assertEquals(Math.round(rects[0]!.top), Math.round(rects[i]!.top));
        assertEquals(
            Math.round(rects[0]!.bottom), Math.round(rects[i]!.bottom));
        assertTrue(rects[i]!.left > rects[i - 1]!.right);
      }
    }

    // 1x2 and 1x3 (narrow multi-row): 4 tiles stacked in 1 column filling
    // the height.
    for (const height of [560, 844]) {
      await setHostSize(312, height);
      assertNoClipping();
      rects = tiles.map(t => t.getBoundingClientRect());
      for (let i = 1; i < rects.length; i++) {
        assertEquals(Math.round(rects[0]!.left), Math.round(rects[i]!.left));
        assertTrue(rects[i]!.top > rects[i - 1]!.bottom);
      }
      assertTrue(
          Math.abs(
              rects[3]!.bottom -
              module.$.shortcutsGrid.getBoundingClientRect().bottom) <= 2);
    }

    // 2x2 and 3x3 (expanded multi-row): 2x2 grid filling the card height.
    for (const [width, height] of [[632, 560], [952, 844]] as const) {
      await setHostSize(width, height);
      assertNoClipping();
      rects = tiles.map(t => t.getBoundingClientRect());
      assertEquals(Math.round(rects[0]!.top), Math.round(rects[1]!.top));
      assertEquals(Math.round(rects[2]!.top), Math.round(rects[3]!.top));
      assertTrue(rects[2]!.top > rects[0]!.bottom);
      assertEquals(Math.round(rects[0]!.left), Math.round(rects[2]!.left));
      assertEquals(Math.round(rects[1]!.left), Math.round(rects[3]!.left));
      assertTrue(
          Math.abs(
              rects[3]!.bottom -
              module.$.shortcutsGrid.getBoundingClientRect().bottom) <= 2);
    }
  });
});
