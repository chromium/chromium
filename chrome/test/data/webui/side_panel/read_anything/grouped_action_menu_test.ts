// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import {SettingsItemType, ToolbarEvent} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import type {GroupedActionMenuElement} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome-untrusted://webui-test/test_util.js';

import {getItemsInMenu, setupTestEnvironment, stubAnimationFrame} from './common.js';

suite('GroupedActionMenuElement', () => {
  let menu: GroupedActionMenuElement;

  setup(() => {
    setupTestEnvironment();

    menu = document.createElement('grouped-action-menu');
    document.body.appendChild(menu);
    return microtasksFinished();
  });

  test('onClick sends group event name', async () => {
    menu.menuGroups = [
      {
        header: {title: 'Header 1', separator: false},
        items: [{title: 'Item 1', data: 1}],
        eventName: ToolbarEvent.THEME,
      },
    ];
    await microtasksFinished();
    const whenGroupEventFired = eventToPromise(ToolbarEvent.THEME, menu);

    const items = getItemsInMenu(menu.$.lazyMenu);
    assertTrue(items.length > 0);
    const item = items[0];
    assertTrue(!!item);
    item.click();

    await whenGroupEventFired;
  });

  test('onClick sends item event name when provided', async () => {
    const testItemEvent = 'test-item-event';
    menu.menuGroups = [
      {
        header: {title: 'Header 1', separator: false},
        items: [
          {title: 'Item 1', data: 1, eventName: testItemEvent},
          {title: 'Item 2', data: 2},
        ],
        eventName: ToolbarEvent.THEME,
      },
      {
        header: {title: 'Header 2', separator: true},
        items: [
          {title: 'Item 3', data: 3, eventName: 'group-less-item-event'},
        ],
      },
    ];
    await microtasksFinished();

    const items = getItemsInMenu(menu.$.lazyMenu);

    assertEquals(3, items.length);

    // Clicking item with eventName sends item eventName.
    const whenItemFired =
        eventToPromise<CustomEvent<{data: number}>>(testItemEvent, menu);
    items[0]!.click();
    const itemEvent = await whenItemFired;

    assertEquals(1, itemEvent.detail.data);

    // Clicking item without eventName falls back to group eventName.
    const whenGroupFired =
        eventToPromise<CustomEvent<{data: number}>>(ToolbarEvent.THEME, menu);
    items[1]!.click();
    const groupEvent = await whenGroupFired;

    assertEquals(2, groupEvent.detail.data);

    // Clicking item in group without eventName sends item eventName.
    const whenGroupLessFired = eventToPromise<CustomEvent<{data: number}>>(
        'group-less-item-event', menu);
    items[2]!.click();
    const groupLessEvent = await whenGroupLessFired;

    assertEquals(3, groupLessEvent.detail.data);
  });

  test('shows checkmark on selected items', async () => {
    menu.menuGroups = [
      {
        header: {title: 'Header 1', separator: false},
        items: [
          {title: 'Item 1', data: 1},
          {title: 'Item 2', data: 2},
        ],
        eventName: ToolbarEvent.THEME,
        selectedValue: 1,
      },
      {
        header: {title: 'Header 2', separator: true},
        items: [
          {title: 'Item 3', data: 3},
          {title: 'Item 4', data: 4},
        ],
        eventName: ToolbarEvent.LINE_SPACING,
        selectedValue: 3,
      },
    ];
    await microtasksFinished();

    const items = menu.$.lazyMenu.get().querySelectorAll<HTMLElement>(
        '.check-mark-showing-true');
    assertEquals(2, items.length);
    assertEquals('Item 1', items[0]!.parentElement!.textContent.trim());
    assertEquals('Item 3', items[1]!.parentElement!.textContent.trim());
  });

  test('renders headers correctly', async () => {
    menu.menuGroups = [
      {
        header: {title: 'Header 1', separator: false},
        items: [{title: 'Item 1', data: 1}],
        eventName: ToolbarEvent.THEME,
      },
    ];
    await microtasksFinished();

    const header =
        menu.$.lazyMenu.get().querySelector<HTMLElement>('.header-style');
    assertTrue(!!header);
    assertEquals('Header 1', header.textContent.trim());

    const group =
        menu.$.lazyMenu.get().querySelector<HTMLElement>('.menu-group');
    assertTrue(!!group);
    assertEquals('Header 1', group.getAttribute('aria-label'));
  });

  test('group accessible name includes header shortcut when set', async () => {
    menu.menuGroups = [
      {
        header: {title: 'Line focus', shortcut: 'Alt+L', separator: false},
        items: [{title: 'Off', data: false}],
        eventName: ToolbarEvent.LINE_FOCUS_TOGGLE,
      },
      {
        header: {title: 'Style', separator: true},
        items: [{title: 'Underline', data: 1}],
        eventName: ToolbarEvent.LINE_FOCUS_STYLE,
      },
    ];
    await microtasksFinished();

    const groups =
        menu.$.lazyMenu.get().querySelectorAll<HTMLElement>('.menu-group');
    assertEquals(2, groups.length);
    assertEquals('Line focus (Alt+L)', groups[0]!.getAttribute('aria-label'));
    assertEquals('Style', groups[1]!.getAttribute('aria-label'));
  });

  test('button accessible name and title fall back to item title', async () => {
    menu.menuGroups = [
      {
        header: {title: 'Header 1', separator: false},
        items: [
          {title: 'Default Title', data: 1},
          {title: 'Custom Title', ariaLabel: 'Custom Label', data: 2},
        ],
        eventName: ToolbarEvent.THEME,
      },
    ];
    await microtasksFinished();

    const buttons = getItemsInMenu(menu.$.lazyMenu);

    assertEquals(2, buttons.length);

    // Default title fallback.
    assertEquals('Default Title', buttons[0]!.getAttribute('aria-label'));
    assertEquals('Default Title', buttons[0]!.getAttribute('title'));

    // Explicit ariaLabel.
    assertEquals('Custom Label', buttons[1]!.getAttribute('aria-label'));
    assertEquals('Custom Label', buttons[1]!.getAttribute('title'));
  });

  test('items that open a dialog expose aria-haspopup', async () => {
    menu.menuGroups = [
      {
        header: {title: 'Header 1', separator: false},
        items: [
          {title: 'Opens Dialog', data: 1, opensDialog: true},
          {title: 'Immediate Action', data: 2},
        ],
        eventName: ToolbarEvent.THEME,
      },
    ];
    await microtasksFinished();

    const buttons = getItemsInMenu(menu.$.lazyMenu);

    assertEquals(2, buttons.length);
    assertEquals('dialog', buttons[0]!.getAttribute('aria-haspopup'));
    // Items that act immediately shouldn't claim to open anything.
    assertFalse(buttons[1]!.hasAttribute('aria-haspopup'));
  });

  test('items that open a dialog show a trailing ellipsis', async () => {
    menu.menuGroups = [
      {
        header: {title: 'Header 1', separator: false},
        items: [
          {title: 'Opens Dialog', data: 1, opensDialog: true},
          {title: 'Immediate Action', data: 2},
        ],
        eventName: ToolbarEvent.THEME,
      },
    ];
    await microtasksFinished();

    const buttons = getItemsInMenu(menu.$.lazyMenu);
    assertEquals(2, buttons.length);

    const expected =
        loadTimeData.getStringF('menuItemOpensDialogLabel', 'Opens Dialog');
    // Guards against an empty or placeholder-only format string.
    assertNotEquals('Opens Dialog', expected);
    assertEquals(expected, buttons[0]!.textContent.trim());
    // The accessible name and tooltip keep the bare title because
    // aria-haspopup="dialog" already conveys that a dialog opens.
    assertEquals('Opens Dialog', buttons[0]!.getAttribute('aria-label'));
    assertEquals('Opens Dialog', buttons[0]!.getAttribute('title'));

    // Items that act immediately are not decorated.
    assertEquals('Immediate Action', buttons[1]!.textContent.trim());
    assertEquals('Immediate Action', buttons[1]!.getAttribute('aria-label'));
    assertEquals('Immediate Action', buttons[1]!.getAttribute('title'));
  });

  test('focusItem focuses the specified item when open', async () => {
    stubAnimationFrame();
    menu.menuGroups = [
      {
        header: {title: 'Header 1', separator: false},
        items: [
          {title: 'Item 1', data: 1},
          {title: 'Item 2', data: 2},
        ],
        eventName: ToolbarEvent.THEME,
      },
      {
        header: {title: 'Header 2', separator: true},
        items: [
          {title: 'Item 3', data: 3},
        ],
        eventName: ToolbarEvent.LINE_SPACING,
      },
    ];
    await microtasksFinished();
    menu.open(document.body);
    await microtasksFinished();

    const buttons = getItemsInMenu(menu.$.lazyMenu);
    assertEquals(3, buttons.length);

    menu.focusItem(0, 1);
    assertEquals(buttons[1], menu.shadowRoot.activeElement);

    menu.focusItem(1, 0);
    assertEquals(buttons[2], menu.shadowRoot.activeElement);
  });

  test('renders headerless group without header or separator', async () => {
    menu.menuGroups = [
      {
        items: [
          {
            title: 'Action 1',
            icon: 'read-anything:g-translate',
            data: undefined,
            itemType: SettingsItemType.ACTION,
            eventName: ToolbarEvent.TRANSLATION_REQUESTED,
          },
        ],
      },
      {
        header: {title: 'Header 2', separator: true},
        items: [{title: 'Item 1', data: 1}],
        eventName: ToolbarEvent.THEME,
      },
    ];
    await microtasksFinished();

    const actionMenu = menu.$.lazyMenu.get();
    assertEquals(1, actionMenu.querySelectorAll('.menu-group').length);
    assertEquals(1, actionMenu.querySelectorAll('.header-container').length);
    assertEquals(
        1, actionMenu.querySelectorAll('hr.has-separator-true').length);

    const buttons = getItemsInMenu(menu.$.lazyMenu);
    assertEquals(2, buttons.length);
    assertEquals('menuitem', buttons[0]!.getAttribute('role'));
    assertFalse(buttons[0]!.hasAttribute('aria-checked'));
    assertFalse(!!buttons[0]!.querySelector('.check-mark'));
    const icon = buttons[0]!.querySelector('cr-icon');
    assertTrue(!!icon);
    assertEquals('read-anything:g-translate', icon.icon);
    assertEquals('Action 1', buttons[0]!.textContent.trim());

    const whenFired = eventToPromise(ToolbarEvent.TRANSLATION_REQUESTED, menu);
    buttons[0]!.click();
    await whenFired;
  });

  test('disabled item reflects state and ignores clicks', async () => {
    stubAnimationFrame();
    const makeGroups = (disabled: boolean) => {
      return [{
        items: [
          {
            title: 'Action 1',
            data: undefined,
            itemType: SettingsItemType.ACTION,
            eventName: ToolbarEvent.TRANSLATION_REQUESTED,
            disabled,
          },
        ],
      }];
    };

    menu.menuGroups = makeGroups(/*disabled=*/ true);
    await microtasksFinished();
    menu.open(document.body);
    await microtasksFinished();

    const buttons = getItemsInMenu(menu.$.lazyMenu);
    assertEquals(1, buttons.length);
    assertTrue(buttons[0]!.disabled);

    let fired = false;
    menu.addEventListener(
        ToolbarEvent.TRANSLATION_REQUESTED, () => fired = true);
    buttons[0]!.click();
    assertFalse(fired);
    assertTrue(menu.$.lazyMenu.get().open);

    menu.menuGroups = makeGroups(/*disabled=*/ false);
    await microtasksFinished();
    assertFalse(buttons[0]!.disabled);
  });
});
