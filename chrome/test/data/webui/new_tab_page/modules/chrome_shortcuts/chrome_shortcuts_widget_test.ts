// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ChromeShortcutsWidgetElement, DisableModuleEvent} from 'chrome://new-tab-page/lazy_load.js';
import {chromeShortcutsDescriptor, ChromeShortcutsProxyImpl, ModuleRegistry} from 'chrome://new-tab-page/lazy_load.js';
import type {ChromeShortcut} from 'chrome://new-tab-page/new_tab_page.js';
import {ChromeShortcutsPageHandlerRemote, ChromeShortcutType} from 'chrome://new-tab-page/new_tab_page.js';
import type {CrCheckboxElement} from 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

suite('NewTabPageModulesChromeShortcutsWidgetTest', () => {
  let handler: TestMock<ChromeShortcutsPageHandlerRemote>;

  const DEFAULT_ENABLED_TYPES: ChromeShortcutType[] = [
    ChromeShortcutType.kBookmarks,
    ChromeShortcutType.kReadingList,
    ChromeShortcutType.kRecentTabs,
    ChromeShortcutType.kHistory,
  ];

  const ALL_SHORTCUT_TYPES: ChromeShortcutType[] = [
    ChromeShortcutType.kBookmarks,
    ChromeShortcutType.kReadingList,
    ChromeShortcutType.kRecentTabs,
    ChromeShortcutType.kHistory,
    ChromeShortcutType.kDownloads,
    ChromeShortcutType.kPasswords,
  ];

  function createAllShortcuts(
      enabledTypes: ChromeShortcutType[] =
          DEFAULT_ENABLED_TYPES): ChromeShortcut[] {
    const enabledSet = new Set(enabledTypes);
    return [
      {
        type: ChromeShortcutType.kBookmarks,
        title: 'Bookmarks',
        itemCount: enabledSet.has(ChromeShortcutType.kBookmarks) ? 312 : null,
        enabled: enabledSet.has(ChromeShortcutType.kBookmarks),
      },
      {
        type: ChromeShortcutType.kReadingList,
        title: 'Reading list',
        itemCount: enabledSet.has(ChromeShortcutType.kReadingList) ? 3 : null,
        enabled: enabledSet.has(ChromeShortcutType.kReadingList),
      },
      {
        type: ChromeShortcutType.kRecentTabs,
        title: 'Recent tabs',
        itemCount: enabledSet.has(ChromeShortcutType.kRecentTabs) ? 5 : null,
        enabled: enabledSet.has(ChromeShortcutType.kRecentTabs),
      },
      {
        type: ChromeShortcutType.kHistory,
        title: 'History',
        itemCount: null,
        enabled: enabledSet.has(ChromeShortcutType.kHistory),
      },
      {
        type: ChromeShortcutType.kDownloads,
        title: 'Downloads',
        itemCount: enabledSet.has(ChromeShortcutType.kDownloads) ? 2 : null,
        enabled: enabledSet.has(ChromeShortcutType.kDownloads),
      },
      {
        type: ChromeShortcutType.kPasswords,
        title: 'Passwords',
        itemCount: null,
        enabled: enabledSet.has(ChromeShortcutType.kPasswords),
      },
    ];
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = installMock(ChromeShortcutsPageHandlerRemote, mock => {
      ChromeShortcutsProxyImpl.setInstance(new ChromeShortcutsProxyImpl(mock));
    });
  });

  async function createChromeShortcutsWidget(
      shortcuts: ChromeShortcut[] =
          createAllShortcuts()): Promise<ChromeShortcutsWidgetElement|null> {
    handler.setPromiseResolveFor('getShortcuts', {shortcuts});
    const module = await chromeShortcutsDescriptor.initialize(0) as
            ChromeShortcutsWidgetElement |
        null;
    if (module) {
      module.style.width = '280px';
      module.style.height = '328px';
      document.body.append(module);
      await microtasksFinished();
    }
    return module;
  }

  test('renders header, enabled shortcut tiles, and edit button', async () => {
    const module = await createChromeShortcutsWidget();
    assertTrue(!!module);

    assertTrue(isVisible(module.$.moduleHeader));
    assertEquals(
        loadTimeData.getString('modulesChromeShortcutsTitle'),
        module.$.moduleHeader.headerText);
    assertTrue(isVisible(module.$.shortcutsGrid));
    assertTrue(isVisible(module.$.editShortcutsButton));
    assertEquals(
        loadTimeData.getString('modulesChromeShortcutsEdit'),
        module.$.editShortcutsButton.textContent.trim());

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

  test('renders Downloads and Passwords when all 6 enabled', async () => {
    const module = await createChromeShortcutsWidget(
        createAllShortcuts(ALL_SHORTCUT_TYPES));
    assertTrue(!!module);

    const tiles =
        module.shadowRoot.querySelectorAll<HTMLButtonElement>('.shortcut-tile');
    assertEquals(6, tiles.length);

    const downloadsTile = tiles[4]!;
    assertEquals(
        'Downloads',
        downloadsTile.querySelector('.tile-label')!.textContent.trim());
    assertEquals(
        'cr:download',
        downloadsTile.querySelector('.tile-icon')!.getAttribute('icon'));
    assertEquals('2', downloadsTile.querySelector('.tile-count')!.textContent);
    assertEquals('Downloads, 2', downloadsTile.getAttribute('aria-label'));

    const passwordsTile = tiles[5]!;
    assertEquals(
        'Passwords',
        passwordsTile.querySelector('.tile-label')!.textContent.trim());
    assertEquals(
        'cr20:password-manager',
        passwordsTile.querySelector('.tile-icon')!.getAttribute('icon'));
    assertEquals(null, passwordsTile.querySelector('.tile-count'));
    assertEquals('Passwords', passwordsTile.getAttribute('aria-label'));
  });

  test('returns null when getShortcuts has no enabled shortcuts', async () => {
    assertFalse(!!(await createChromeShortcutsWidget([])));
    assertFalse(!!(await createChromeShortcutsWidget(createAllShortcuts([]))));
  });

  test('renders zero item count and omits null item counts', async () => {
    const module = await createChromeShortcutsWidget([
      {
        type: ChromeShortcutType.kBookmarks,
        title: 'Bookmarks',
        itemCount: 0,
        enabled: true,
      },
      {
        type: ChromeShortcutType.kReadingList,
        title: 'Reading list',
        itemCount: null,
        enabled: true,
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
        const module = await createChromeShortcutsWidget(
            createAllShortcuts(ALL_SHORTCUT_TYPES));
        assertTrue(!!module);

        const tiles = module.shadowRoot.querySelectorAll<HTMLButtonElement>(
            '.shortcut-tile');
        assertEquals(6, tiles.length);

        for (let i = 0; i < ALL_SHORTCUT_TYPES.length; i++) {
          handler.resetResolver('openShortcut');
          const usageFired = eventToPromise('usage', module);
          tiles[i]!.click();
          await usageFired;
          assertEquals(
              ALL_SHORTCUT_TYPES[i], await handler.whenCalled('openShortcut'));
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
    handler.setPromiseResolveFor(
        'getShortcuts', {shortcuts: createAllShortcuts()});
    const module = await ModuleRegistry.getInstance().initializeModuleById(
        'chrome_shortcuts', 0);
    assertTrue(!!module);
    assertEquals(chromeShortcutsDescriptor, module.descriptor);
    assertEquals(1, module.elements.length);
  });

  test(
      'edit shortcuts dialog lists all 6 shortcuts and closes cleanly',
      async () => {
        const module = await createChromeShortcutsWidget();
        assertTrue(!!module);

        assertFalse(module.$.editDialog.open);
        assertEquals(
            'false',
            module.$.editShortcutsButton.getAttribute('aria-expanded'));

        module.$.editShortcutsButton.click();
        await microtasksFinished();

        assertTrue(module.$.editDialog.open);
        assertEquals(
            'true', module.$.editShortcutsButton.getAttribute('aria-expanded'));
        assertEquals(
            loadTimeData.getString('modulesChromeShortcutsEdit'),
            module.shadowRoot.querySelector(
                                 '#editDialogTitle')!.textContent.trim());
        // No subtitle paragraph (omitted since only 6 shortcuts exist total).
        assertEquals(null, module.$.editDialog.querySelector('p'));

        const rows =
            module.shadowRoot.querySelectorAll<HTMLElement>('.edit-row');
        assertEquals(6, rows.length);
        const checkboxes =
            module.shadowRoot.querySelectorAll<CrCheckboxElement>(
                '.edit-checkbox');
        assertEquals(6, checkboxes.length);
        assertDeepEquals(
            [true, true, true, true, false, false],
            Array.from(checkboxes, cb => cb.checked));

        // Pointerdown inside dialog does not bubble out to card drag handler.
        let parentSawPointerdown = false;
        module.addEventListener('pointerdown', () => {
          parentSawPointerdown = true;
        });
        module.$.editDialog.dispatchEvent(
            new PointerEvent('pointerdown', {bubbles : true, composed : true}));
        assertFalse(parentSawPointerdown);

        // Close via Done button.
        let whenClosed = eventToPromise('close', module.$.editDialog);
        module.$.doneButton.click();
        await whenClosed;
        await microtasksFinished();
        assertFalse(module.$.editDialog.open);
        assertEquals(
            'false',
            module.$.editShortcutsButton.getAttribute('aria-expanded'));

        // Re-open and close via backdrop click.
        module.$.editShortcutsButton.click();
        await microtasksFinished();
        assertTrue(module.$.editDialog.open);
        whenClosed = eventToPromise('close', module.$.editDialog);
        module.$.editDialog.click();
        await whenClosed;
        await microtasksFinished();
        assertFalse(module.$.editDialog.open);
      });

  test('anchors edit dialog to widget start edge in LTR and RTL', async () => {
    const previousDir = document.documentElement.dir;
    try {
      const module = await createChromeShortcutsWidget();
      assertTrue(!!module);
      module.style.position = 'fixed';
      module.style.left = '80px';
      module.style.top = '300px';
      module.style.width = '500px';
      module.style.height = '328px';
      await microtasksFinished();

      // LTR: dialog aligns with widget's left (start) edge.
      document.documentElement.dir = 'ltr';
      module.$.editShortcutsButton.click();
      await microtasksFinished();
      let hostRect = module.getBoundingClientRect();
      let dialogRect = module.$.editDialog.getBoundingClientRect();
      assertEquals(Math.round(hostRect.left), Math.round(dialogRect.left));
      module.$.editDialog.close();
      await microtasksFinished();

      // RTL: dialog aligns with widget's right (start) edge, not viewport edge.
      document.documentElement.dir = 'rtl';
      module.$.editShortcutsButton.click();
      await microtasksFinished();
      hostRect = module.getBoundingClientRect();
      dialogRect = module.$.editDialog.getBoundingClientRect();
      assertEquals(Math.round(hostRect.right), Math.round(dialogRect.right));
      assertEquals(
          Math.round(hostRect.right - dialogRect.width),
          Math.round(dialogRect.left));
      module.$.editDialog.close();
      await microtasksFinished();
    } finally {
      document.documentElement.dir = previousDir;
    }
  });

  test(
      'toggling shortcuts updates tiles live and prevents unchecking the last',
      async () => {
        const module = await createChromeShortcutsWidget();
        assertTrue(!!module);

        module.$.editShortcutsButton.click();
        await microtasksFinished();

        // Enable Downloads via checkbox click.
        const fiveEnabled =
            [...DEFAULT_ENABLED_TYPES, ChromeShortcutType.kDownloads];
        handler.setPromiseResolveFor(
            'setEnabledShortcuts',
            {shortcuts: createAllShortcuts(fiveEnabled)});
        const checkboxes =
            module.shadowRoot.querySelectorAll<CrCheckboxElement>(
                '.edit-checkbox');
        checkboxes[4]!.click();
        assertDeepEquals(
            fiveEnabled, await handler.whenCalled('setEnabledShortcuts'));
        await microtasksFinished();
        assertEquals(
            5, module.shadowRoot.querySelectorAll('.shortcut-tile').length);

        // Enable Passwords via clicking its row.
        handler.resetResolver('setEnabledShortcuts');
        handler.setPromiseResolveFor(
            'setEnabledShortcuts',
            {shortcuts: createAllShortcuts(ALL_SHORTCUT_TYPES)});
        const rows =
            module.shadowRoot.querySelectorAll<HTMLElement>('.edit-row');
        rows[5]!.click();
        assertDeepEquals(
            ALL_SHORTCUT_TYPES,
            await handler.whenCalled('setEnabledShortcuts'));
        await microtasksFinished();
        assertEquals(
            6, module.shadowRoot.querySelectorAll('.shortcut-tile').length);

        // With only 1 shortcut enabled, that row and checkbox are disabled.
        module.shortcuts = createAllShortcuts([ChromeShortcutType.kBookmarks]);
        await microtasksFinished();

        const updatedRows =
            module.shadowRoot.querySelectorAll<HTMLElement>('.edit-row');
        const updatedCheckboxes =
            module.shadowRoot.querySelectorAll<CrCheckboxElement>(
                '.edit-checkbox');
        assertTrue(updatedRows[0]!.hasAttribute('disabled'));
        assertTrue(updatedCheckboxes[0]!.disabled);
        assertTrue(updatedCheckboxes[0]!.checked);
        for (let i = 1; i < updatedCheckboxes.length; i++) {
          assertFalse(updatedRows[i]!.hasAttribute('disabled'));
          assertFalse(updatedCheckboxes[i]!.disabled);
        }

        // Attempting to click the last remaining enabled row is a no-op.
        handler.resetResolver('setEnabledShortcuts');
        updatedRows[0]!.click();
        await microtasksFinished();
        assertEquals(0, handler.getCallCount('setEnabledShortcuts'));
      });

  test('clicking Reset restores default shortcuts', async () => {
    const module = await createChromeShortcutsWidget(createAllShortcuts(
        [ChromeShortcutType.kDownloads, ChromeShortcutType.kPasswords]));
    assertTrue(!!module);
    assertEquals(
        2, module.shadowRoot.querySelectorAll('.shortcut-tile').length);

    module.$.editShortcutsButton.click();
    await microtasksFinished();

    handler.setPromiseResolveFor(
        'resetShortcuts', {shortcuts: createAllShortcuts()});
    module.$.resetButton.click();
    await handler.whenCalled('resetShortcuts');
    await microtasksFinished();

    assertTrue(module.$.editDialog.open);
    assertEquals(
        4, module.shadowRoot.querySelectorAll('.shortcut-tile').length);
    const checkboxes =
        module.shadowRoot.querySelectorAll<CrCheckboxElement>('.edit-checkbox');
    assertDeepEquals(
        [true, true, true, true, false, false],
        Array.from(checkboxes, cb => cb.checked));
  });

  test('fits without clipping and adapts grid across resizes', async () => {
    const host = document.createElement('div');
    host.setAttribute('widget-platform-enabled', '');
    host.style.boxSizing = 'border-box';
    host.style.display = 'flex';
    host.style.padding = '16px';
    document.body.append(host);

    handler.setPromiseResolveFor(
        'getShortcuts', {shortcuts: createAllShortcuts()});
    const module = await chromeShortcutsDescriptor.initialize(0) as
        ChromeShortcutsWidgetElement;
    assertTrue(!!module);
    host.append(module);
    await microtasksFinished();

    assertEquals('0px', getComputedStyle(module.$.moduleHeader).marginTop);

    const tiles =
        Array.from(module.shadowRoot.querySelectorAll<HTMLButtonElement>(
            '.shortcut-tile'));
    assertEquals(4, tiles.length);

    const setHostSize = async (width: number, height: number) => {
      host.style.width = `${width}px`;
      host.style.height = `${height}px`;
      await new Promise<void>(resolve => {
        requestAnimationFrame(() => requestAnimationFrame(() => resolve()));
      });
      await microtasksFinished();
    };

    const assertNoClipping = () => {
      const moduleRect = module.getBoundingClientRect();
      const gridRect = module.$.shortcutsGrid.getBoundingClientRect();
      const footerButtonRect =
          module.$.editShortcutsButton.getBoundingClientRect();
      assertTrue(module.scrollHeight <= module.clientHeight + 1);
      assertTrue(gridRect.bottom <= moduleRect.bottom + 1);
      assertTrue(footerButtonRect.bottom <= moduleRect.bottom + 1);
      for (const tile of tiles) {
        const tileRect = tile.getBoundingClientRect();
        assertTrue(tileRect.height > 0);
        assertTrue(tile.scrollHeight <= tile.clientHeight + 1);
        assertTrue(tileRect.right <= moduleRect.right + 1);
        assertTrue(tileRect.bottom <= moduleRect.bottom + 1);
      }
    };

    // 1x1 (312x360): 2x2 tile grid fitting inside the card with no clipping,
    // keeping 256px grid height and aligning the 18px link 19px above the card
    // bottom edge (19px/19px).
    await setHostSize(312, 360);
    assertNoClipping();
    const hostRect = host.getBoundingClientRect();
    const gridRect = module.$.shortcutsGrid.getBoundingClientRect();
    const footerButtonRect =
        module.$.editShortcutsButton.getBoundingClientRect();
    assertTrue(Math.abs(gridRect.height - 256) <= 2);
    assertTrue(Math.abs((footerButtonRect.top - gridRect.bottom) - 19) <= 2);
    assertTrue(Math.abs((hostRect.bottom - footerButtonRect.bottom) - 19) <= 2);
    let rects = tiles.map(t => t.getBoundingClientRect());
    assertEquals(Math.round(rects[0]!.top), Math.round(rects[1]!.top));
    assertEquals(Math.round(rects[2]!.top), Math.round(rects[3]!.top));
    assertTrue(rects[2]!.top > rects[0]!.bottom);
    assertEquals(Math.round(rects[0]!.left), Math.round(rects[2]!.left));
    assertEquals(Math.round(rects[1]!.left), Math.round(rects[3]!.left));

    // 2x1, 3x1, 4x1 (wide single row): 4 tiles side-by-side in 1 row.
    for (const width of [632, 952, 1272]) {
      await setHostSize(width, 360);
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
    for (const height of [728, 1096]) {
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
    for (const [width, height] of [[632, 728], [952, 1096]] as const) {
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

  test(
      'fits 1 and 6 shortcuts without clipping across card sizes', async () => {
        const host = document.createElement('div');
        host.style.boxSizing = 'border-box';
        host.style.display = 'flex';
        host.style.padding = '16px 16px 10px 16px';
        document.body.append(host);

        handler.setPromiseResolveFor(
            'getShortcuts',
            {shortcuts: createAllShortcuts(ALL_SHORTCUT_TYPES)});
        const module = await chromeShortcutsDescriptor.initialize(0) as
            ChromeShortcutsWidgetElement;
        assertTrue(!!module);
        host.append(module);
        await microtasksFinished();

        const setHostSize = async (width: number, height: number) => {
          host.style.width = `${width}px`;
          host.style.height = `${height}px`;
          await new Promise<void>(resolve => {
            requestAnimationFrame(() => requestAnimationFrame(() => resolve()));
          });
          await microtasksFinished();
        };

        const assertAllTilesFit = () => {
          const moduleRect = module.getBoundingClientRect();
          const footerButtonRect =
              module.$.editShortcutsButton.getBoundingClientRect();
          assertTrue(module.scrollHeight <= module.clientHeight + 1);
          assertTrue(footerButtonRect.bottom <= moduleRect.bottom + 1);
          const tiles =
              Array.from(module.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  '.shortcut-tile'));
          for (const tile of tiles) {
            const tileRect = tile.getBoundingClientRect();
            assertTrue(tileRect.height > 0);
            assertTrue(tile.scrollHeight <= tile.clientHeight + 1);
            assertTrue(tileRect.right <= moduleRect.right + 1);
            assertTrue(tileRect.bottom <= moduleRect.bottom + 1);
          }
          return tiles.map(t => t.getBoundingClientRect());
        };

        // 6 shortcuts in 1x1 (312x360): 2 columns x 3 rows, default density.
        await setHostSize(312, 360);
        let rects = assertAllTilesFit();
        assertFalse(module.$.shortcutsGrid.hasAttribute('compact'));
        assertEquals(6, rects.length);
        assertEquals(Math.round(rects[0]!.top), Math.round(rects[1]!.top));
        assertEquals(Math.round(rects[2]!.top), Math.round(rects[3]!.top));
        assertEquals(Math.round(rects[4]!.top), Math.round(rects[5]!.top));

        // 6 shortcuts in 1x1 with shorter row_height flag (312x276): 2x3 grid
        // switches to compact density and stays unclipped.
        await setHostSize(312, 276);
        rects = assertAllTilesFit();
        assertTrue(module.$.shortcutsGrid.hasAttribute('compact'));
        assertEquals(Math.round(rects[0]!.top), Math.round(rects[1]!.top));
        assertEquals(Math.round(rects[2]!.top), Math.round(rects[3]!.top));
        assertEquals(Math.round(rects[4]!.top), Math.round(rects[5]!.top));

        // 6 shortcuts in 2x1 (632x360): 3 columns x 2 rows.
        await setHostSize(632, 360);
        rects = assertAllTilesFit();
        assertEquals(Math.round(rects[0]!.top), Math.round(rects[1]!.top));
        assertEquals(Math.round(rects[0]!.top), Math.round(rects[2]!.top));
        assertEquals(Math.round(rects[3]!.top), Math.round(rects[4]!.top));
        assertEquals(Math.round(rects[3]!.top), Math.round(rects[5]!.top));
        assertTrue(rects[3]!.top > rects[0]!.bottom);

        // 6 shortcuts in 3x1 (952x360): 1 single horizontal row.
        await setHostSize(952, 360);
        rects = assertAllTilesFit();
        for (let i = 1; i < rects.length; i++) {
          assertEquals(Math.round(rects[0]!.top), Math.round(rects[i]!.top));
        }

        // 6 shortcuts in 1x2 (312x728): 2 columns x 3 rows.
        await setHostSize(312, 728);
        rects = assertAllTilesFit();
        assertEquals(Math.round(rects[0]!.top), Math.round(rects[1]!.top));
        assertEquals(Math.round(rects[2]!.top), Math.round(rects[3]!.top));
        assertEquals(Math.round(rects[4]!.top), Math.round(rects[5]!.top));

        // 6 shortcuts in 2x2 (632x728): 2 columns x 3 rows, no clipping.
        await setHostSize(632, 728);
        rects = assertAllTilesFit();
        assertEquals(Math.round(rects[0]!.top), Math.round(rects[1]!.top));
        assertTrue(rects[2]!.top > rects[0]!.bottom);

        // 6 shortcuts in 3x2 (952x728): 3 columns x 2 rows.
        await setHostSize(952, 728);
        rects = assertAllTilesFit();
        assertEquals(Math.round(rects[0]!.top), Math.round(rects[1]!.top));
        assertEquals(Math.round(rects[0]!.top), Math.round(rects[2]!.top));
        assertTrue(rects[3]!.top > rects[0]!.bottom);

        // 1 shortcut in 1x1 (312x360): spans full grid width.
        module.shortcuts = createAllShortcuts([ChromeShortcutType.kBookmarks]);
        await microtasksFinished();
        await setHostSize(312, 360);
        rects = assertAllTilesFit();
        assertEquals(1, rects.length);
        assertTrue(
            Math.abs(
                rects[0]!.width -
                module.$.shortcutsGrid.getBoundingClientRect().width) <= 2);
      });
});
