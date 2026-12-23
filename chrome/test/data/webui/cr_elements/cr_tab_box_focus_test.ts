// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_tab_box/cr_tab_box.js';

import type {CrTabBoxElement} from 'chrome://resources/cr_elements/cr_tab_box/cr_tab_box.js';
import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import {getTrustedHTML} from 'chrome://resources/js/static_types.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible} from 'chrome://webui-test/test_util.js';

suite('CrTabBox', function() {
  let tabBox: CrTabBoxElement;
  let tabs: HTMLElement[];
  let panels: HTMLElement[];

  function assertSelectedTab(expectedIndex: number) {
    assertEquals(
        expectedIndex.toString(), tabBox.getAttribute('selected-index'));
    tabs.forEach((tab, index) => {
      const isSelected = index === expectedIndex;
      assertEquals(isSelected, tab.hasAttribute('selected'));
      assertEquals(isSelected ? 0 : -1, tab.tabIndex);
      assertEquals(isSelected ? 'true' : 'false', tab.ariaSelected);
    });
    panels.forEach((panel, index) => {
      const isSelected = index === expectedIndex;
      assertEquals(isSelected, panel.hasAttribute('selected'));
      assertEquals(isSelected, isVisible(panel));
    });
  }

  setup(function() {
    document.documentElement.dir = '';
    FocusOutlineManager.forDocument(document).visible = false;
    document.body.innerHTML = getTrustedHTML`
      <cr-tab-box>
        <div slot="tab"><span>Tab 0</span></div>
        <div slot="tab">Tab 1</div>
        <div slot="tab">Tab 2</div>
        <div slot="panel">Panel 0</div>
        <div slot="panel">Panel 1</div>
        <div slot="panel">Panel 2</div>
      </cr-tab-box>`;

    const element = document.body.querySelector('cr-tab-box');
    assertTrue(!!element);
    tabBox = element;
    tabs = Array.from(tabBox.querySelectorAll<HTMLElement>('[slot="tab"]'));
    panels = Array.from(tabBox.querySelectorAll<HTMLElement>('[slot="panel"]'));
    assertEquals(3, tabs.length);
    assertEquals(3, panels.length);
  });

  test('InitialSelectionOnConnect', function() {
    assertSelectedTab(0);
    // Initial selection on connect does not steal focus.
    assertNotEquals(tabs[0], document.activeElement);
  });

  test('SelectedIndexAttributeUpdatesSelectionFocusAndEvent', async function() {
    const whenChanged =
        eventToPromise<CustomEvent<number>>('selected-index-change', tabBox);
    tabBox.setAttribute('selected-index', '2');
    const event = await whenChanged;

    assertEquals(2, event.detail);
    assertSelectedTab(2);
    assertEquals(tabs[2], document.activeElement);
  });

  test('ClickSelectsTabIncludingNestedChild', async function() {
    let whenChanged =
        eventToPromise<CustomEvent<number>>('selected-index-change', tabBox);
    tabs[1]!.click();
    let event = await whenChanged;
    assertEquals(1, event.detail);
    assertSelectedTab(1);
    assertEquals(tabs[1], document.activeElement);

    // Clicking a nested element inside a tab still selects that tab.
    const nestedTabLabel = tabs[0]!.querySelector('span');
    assertTrue(!!nestedTabLabel);
    whenChanged =
        eventToPromise<CustomEvent<number>>('selected-index-change', tabBox);
    nestedTabLabel.click();
    event = await whenChanged;
    assertEquals(0, event.detail);
    assertSelectedTab(0);
    assertEquals(tabs[0], document.activeElement);
  });

  async function pressKeyAndAssert(
      tablist: HTMLElement, key: string, expectedIndex: number): Promise<void> {
    const whenChanged =
        eventToPromise<CustomEvent<number>>('selected-index-change', tabBox);
    tablist.dispatchEvent(new KeyboardEvent('keydown', {key, bubbles: true}));
    const event = await whenChanged;
    assertEquals(expectedIndex, event.detail);
    assertSelectedTab(expectedIndex);
    assertEquals(tabs[expectedIndex], document.activeElement);
  }

  test('KeyboardNavigation', async function() {
    const tablist = tabBox.getRequiredElement('#tablist');
    assertFalse(FocusOutlineManager.forDocument(document).visible);

    await pressKeyAndAssert(tablist, 'ArrowRight', 1);
    assertTrue(FocusOutlineManager.forDocument(document).visible);
    await pressKeyAndAssert(tablist, 'ArrowDown', 2);
    // Wraps from last tab to first tab.
    await pressKeyAndAssert(tablist, 'ArrowRight', 0);
    // Wraps from first tab to last tab.
    await pressKeyAndAssert(tablist, 'ArrowLeft', 2);
    await pressKeyAndAssert(tablist, 'ArrowUp', 1);

    // Unrelated keys do not change selection.
    let changed = false;
    tabBox.addEventListener('selected-index-change', () => {
      changed = true;
    });
    tablist.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
    assertFalse(changed);
    assertSelectedTab(1);
  });

  test('KeyboardNavigationRtl', async function() {
    document.documentElement.dir = 'rtl';
    const tablist = tabBox.getRequiredElement('#tablist');

    await pressKeyAndAssert(tablist, 'ArrowRight', 2);
    await pressKeyAndAssert(tablist, 'ArrowDown', 1);
    await pressKeyAndAssert(tablist, 'ArrowLeft', 2);
    await pressKeyAndAssert(tablist, 'ArrowUp', 0);
  });
});
