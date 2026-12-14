// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import type {LineFocusMenuElement} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {LineFocusMovement, LineFocusStyle, SettingsItemType, ToolbarEvent} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {loadTimeData} from 'chrome-untrusted://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome-untrusted://webui-test/test_util.js';

import type {AppTestFlags} from './common.js';
import {addDocumentListener, setupTestEnvironment, stubAnimationFrame} from './common.js';

suite('LineFocusMenuElement', () => {
  let lineFocusMenu: LineFocusMenuElement;

  async function createLineFocusMenu(flags?: AppTestFlags) {
    setupTestEnvironment(flags);
    lineFocusMenu = document.createElement('line-focus-menu');
    document.body.appendChild(lineFocusMenu);
    await microtasksFinished();
  }

  setup(async () => {
    await createLineFocusMenu();
  });

  test('has header shortcut and exposes it in group aria-label', () => {
    const expectedLabel = loadTimeData.getString('lineFocusLabel');
    const expectedShortcut = loadTimeData.getString('lineFocusShortcutLabel');

    assertEquals(expectedLabel, lineFocusMenu.$.menu.label);
    assertEquals(
        expectedShortcut, lineFocusMenu.$.menu.menuGroups[0]!.header?.shortcut);

    const group = lineFocusMenu.$.menu.$.lazyMenu.get()
                      .querySelector<HTMLElement>('.menu-group');
    assertTrue(!!group);
    assertEquals(
        `${expectedLabel} (${expectedShortcut})`,
        group.getAttribute('aria-label'));
  });

  test('line focus style prop update changes selected items', async () => {
    const window = LineFocusStyle.MEDIUM_WINDOW;
    lineFocusMenu.lineFocusStyle = window;
    await microtasksFinished();
    assertEquals(window, lineFocusMenu.$.menu.menuGroups[1]!.selectedValue);

    const line = LineFocusStyle.UNDERLINE;
    lineFocusMenu.lineFocusStyle = line;
    await microtasksFinished();
    assertEquals(line, lineFocusMenu.$.menu.menuGroups[1]!.selectedValue);
  });

  test('line focus enabled prop update changes selected items', async () => {
    lineFocusMenu.lineFocusEnabled = true;
    await microtasksFinished();
    assertEquals(true, lineFocusMenu.$.menu.menuGroups[0]!.selectedValue);

    lineFocusMenu.lineFocusEnabled = false;
    await microtasksFinished();
    assertEquals(false, lineFocusMenu.$.menu.menuGroups[0]!.selectedValue);
  });

  test('on line focus style change does not close menus', async () => {
    let closeAllMenusCount = 0;
    addDocumentListener(
        ToolbarEvent.CLOSE_ALL_MENUS, () => closeAllMenusCount += 1);

    lineFocusMenu.$.menu.dispatchEvent(new CustomEvent(
        ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.LARGE_WINDOW}}));
    await microtasksFinished();

    assertEquals(0, closeAllMenusCount);
  });

  test('line focus movement prop update changes selected items', async () => {
    const cursor = LineFocusMovement.CURSOR;
    lineFocusMenu.lineFocusMovement = cursor;
    await microtasksFinished();
    assertEquals(cursor, lineFocusMenu.$.menu.menuGroups[2]!.selectedValue);

    const staticMovement = LineFocusMovement.STATIC;
    lineFocusMenu.lineFocusMovement = staticMovement;
    await microtasksFinished();
    assertEquals(
        staticMovement, lineFocusMenu.$.menu.menuGroups[2]!.selectedValue);
  });

  test('on line focus movement change does not close menus', async () => {
    let closeAllMenusCount = 0;
    addDocumentListener(
        ToolbarEvent.CLOSE_ALL_MENUS, () => closeAllMenusCount += 1);

    lineFocusMenu.$.menu.dispatchEvent(new CustomEvent(
        ToolbarEvent.LINE_FOCUS_MOVEMENT,
        {detail: {data: LineFocusMovement.CURSOR}}));
    await microtasksFinished();

    assertEquals(0, closeAllMenusCount);
  });

  test('on line focus toggle change does not close menus', async () => {
    let closeAllMenusCount = 0;
    addDocumentListener(
        ToolbarEvent.CLOSE_ALL_MENUS, () => closeAllMenusCount += 1);

    lineFocusMenu.$.menu.dispatchEvent(new CustomEvent(
        ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}}));
    await microtasksFinished();

    assertEquals(0, closeAllMenusCount);
  });

  test('can be closed programatically', () => {
    stubAnimationFrame();
    lineFocusMenu.open(document.body);
    assertTrue(lineFocusMenu.$.menu.$.lazyMenu.get().open);
    lineFocusMenu.close();
    assertFalse(lineFocusMenu.$.menu.$.lazyMenu.get().open);
  });

  test('does not show translate when improved ui is disabled', async () => {
    await createLineFocusMenu({translationEnabled: true});

    assertEquals(3, lineFocusMenu.$.menu.menuGroups.length);
    assertEquals(
        loadTimeData.getString('lineFocusLabel'),
        lineFocusMenu.$.menu.menuGroups[0]!.header?.title);
    assertFalse(lineFocusMenu.$.menu.menuGroups[0]!.header!.separator);
  });

  suite('with read anything improved ui', () => {
    setup(async () => {
      await createLineFocusMenu({readAnythingImprovedUiEnabled: true});
    });

    test('uses toolsLabel for menu label and keeps shortcut in group', () => {
      assertEquals(
          loadTimeData.getString('toolsLabel'), lineFocusMenu.$.menu.label);
      const group = lineFocusMenu.$.menu.$.lazyMenu.get()
                        .querySelector<HTMLElement>('.menu-group');
      assertTrue(!!group);
      assertEquals(
          `${loadTimeData.getString('lineFocusLabel')} (${
              loadTimeData.getString('lineFocusShortcutLabel')})`,
          group.getAttribute('aria-label'));
    });

    test(
        'line focus enabled prop update changes visible submenus', async () => {
          assertEquals(1, lineFocusMenu.$.menu.menuGroups.length);

          lineFocusMenu.lineFocusEnabled = true;
          await microtasksFinished();

          assertEquals(3, lineFocusMenu.$.menu.menuGroups.length);
          assertEquals(
              lineFocusMenu.$.menu.menuGroups[0]!.header?.title,
              loadTimeData.getString('lineFocusLabel'));
          assertEquals(
              lineFocusMenu.$.menu.menuGroups[1]!.header?.title,
              loadTimeData.getString('lineFocusStyleHeading'));
          assertEquals(
              lineFocusMenu.$.menu.menuGroups[2]!.header?.title,
              loadTimeData.getString('lineFocusMovementHeading'));

          lineFocusMenu.lineFocusEnabled = false;
          await microtasksFinished();

          assertEquals(1, lineFocusMenu.$.menu.menuGroups.length);
        });

    test(
        'shows translate as first row with separator when translation enabled',
        async () => {
          // Without the translation flag, Line focus is the only group and has
          // no separator.
          assertEquals(1, lineFocusMenu.$.menu.menuGroups.length);
          assertFalse(lineFocusMenu.$.menu.menuGroups[0]!.header!.separator);

          await createLineFocusMenu({
            readAnythingImprovedUiEnabled: true,
            translationEnabled: true,
          });

          assertEquals(2, lineFocusMenu.$.menu.menuGroups.length);
          const translateGroup = lineFocusMenu.$.menu.menuGroups[0]!;
          assertFalse(!!translateGroup.header);
          assertEquals(1, translateGroup.items.length);
          assertEquals(
              loadTimeData.getString('translateLabel'),
              translateGroup.items[0]!.title);
          assertEquals(
              'read-anything:g-translate', translateGroup.items[0]!.icon);
          assertEquals(
              SettingsItemType.ACTION, translateGroup.items[0]!.itemType);
          assertEquals(
              ToolbarEvent.TRANSLATION_REQUESTED,
              translateGroup.items[0]!.eventName);
          assertEquals(
              loadTimeData.getString('lineFocusLabel'),
              lineFocusMenu.$.menu.menuGroups[1]!.header?.title);
          assertTrue(lineFocusMenu.$.menu.menuGroups[1]!.header!.separator);

          lineFocusMenu.lineFocusEnabled = true;
          await microtasksFinished();
          assertEquals(4, lineFocusMenu.$.menu.menuGroups.length);
          assertFalse(!!lineFocusMenu.$.menu.menuGroups[0]!.header);
          assertEquals(
              loadTimeData.getString('lineFocusLabel'),
              lineFocusMenu.$.menu.menuGroups[1]!.header?.title);

          lineFocusMenu.lineFocusEnabled = false;
          await microtasksFinished();
          assertEquals(2, lineFocusMenu.$.menu.menuGroups.length);
        });

    test('on translation requested closes menus', async () => {
      await createLineFocusMenu({
        readAnythingImprovedUiEnabled: true,
        translationEnabled: true,
      });
      stubAnimationFrame();

      lineFocusMenu.open(document.body);
      assertTrue(lineFocusMenu.$.menu.$.lazyMenu.get().open);

      const whenTranslateFired =
          eventToPromise(ToolbarEvent.TRANSLATION_REQUESTED, lineFocusMenu);
      const whenCloseAllFired =
          eventToPromise(ToolbarEvent.CLOSE_ALL_MENUS, lineFocusMenu);
      lineFocusMenu.$.menu.fire(ToolbarEvent.TRANSLATION_REQUESTED);
      await Promise.all([whenTranslateFired, whenCloseAllFired]);

      assertFalse(lineFocusMenu.$.menu.$.lazyMenu.get().open);
    });

    test(
        'canTranslate prop updates translate item disabled state', async () => {
          await createLineFocusMenu({
            readAnythingImprovedUiEnabled: true,
            translationEnabled: true,
          });

          assertFalse(lineFocusMenu.canTranslate);
          assertEquals(
              true, lineFocusMenu.$.menu.menuGroups[0]!.items[0]!.disabled);

          lineFocusMenu.canTranslate = true;
          await microtasksFinished();
          assertEquals(
              false, lineFocusMenu.$.menu.menuGroups[0]!.items[0]!.disabled);

          lineFocusMenu.canTranslate = false;
          await microtasksFinished();
          assertEquals(
              true, lineFocusMenu.$.menu.menuGroups[0]!.items[0]!.disabled);
        });
  });
});
