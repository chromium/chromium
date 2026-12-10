// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {RecentlyClosedTab, Tab, TabGroup, TabSearchItemElement} from 'chrome://tab-search.top-chrome/tab_search.js';
import {TabAlertState, TabData, TabGroupColor, TabItemType} from 'chrome://tab-search.top-chrome/tab_search.js';
import {assertDeepEquals, assertEquals, assertNotEquals, assertNotReached} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createTab, sampleToken} from './tab_search_test_data.js';
import {initLoadTimeDataWithDefaults} from './tab_search_test_helper.js';

suite('TabSearchItemTest', () => {
  let tabSearchItem: TabSearchItemElement;

  async function setupTest(
      data: TabData,
      loadTimeOverriddenData?: {[key: string]: number|string|boolean}) {
    initLoadTimeDataWithDefaults(loadTimeOverriddenData);
    tabSearchItem = document.createElement('tab-search-item');
    tabSearchItem.data = data;
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.appendChild(tabSearchItem);
    await microtasksFinished();
  }

  async function assertTabSearchItemHighlights(
      text: string,
      fieldHighlightRanges: Array<{start: number, length: number}>|null,
      expected: string[]) {
    const data = new TabData(
        createTab({
          active: true,
          isDefaultFavicon: true,
          showIcon: true,
          title: text,
        }),
        TabItemType.OPEN_TAB, text);
    if (fieldHighlightRanges !== null) {
      data.highlightRanges = {
        'tab.title': fieldHighlightRanges,
        hostname: fieldHighlightRanges,
      };
    }
    await setupTest(data);

    assertHighlight(tabSearchItem.$['primaryText'], expected);
    assertHighlight(tabSearchItem.$['secondaryText'], expected);
  }

  function assertHighlight(node: HTMLElement, expected: string[]) {
    const hits =
        Array.from(node.querySelectorAll<HTMLElement>('.search-highlight-hit'));
    assertDeepEquals(expected, hits.map(e => e ? e.textContent : ''));
    for (const hit of hits) {
      assertEquals('700', getComputedStyle(hit).fontWeight);
    }
  }

  test('Highlight', async () => {
    const text = 'Make work better';
    await assertTabSearchItemHighlights(text, null, []);
    await assertTabSearchItemHighlights(
        text, [{start: 0, length: text.length}], ['Make work better']);
    await assertTabSearchItemHighlights(
        text, [{start: 0, length: 4}], ['Make']);
    await assertTabSearchItemHighlights(
        text, [{start: 0, length: 4}, {start: 10, length: 6}],
        ['Make', 'better']);
    await assertTabSearchItemHighlights(
        text, [{start: 5, length: 4}], ['work']);
  });

  test('CloseButtonPresence', async () => {
    await setupTest(new TabData(
        createTab({
          active: true,
          isDefaultFavicon: true,
          showIcon: true,
        }),
        TabItemType.OPEN_TAB, 'example'));

    let tabSearchItemCloseButton =
        tabSearchItem.shadowRoot.querySelector('cr-icon-button');
    assertNotEquals(null, tabSearchItemCloseButton);

    const tooltip = tabSearchItem.shadowRoot.querySelector('cr-tooltip');
    assertNotEquals(null, tooltip);

    // Tooltip should be hidden initially.
    const innerTooltip = tooltip!.$.tooltip;
    assertNotEquals(null, innerTooltip);
    assertEquals('none', getComputedStyle(innerTooltip).display);

    // Test that the tooltip is shown when the close button is focused.
    tabSearchItemCloseButton!.focus();
    await microtasksFinished();
    assertNotEquals('none', getComputedStyle(innerTooltip).display);

    await setupTest(new TabData(
        {
          tabId: 0,
          title: 'Example.com site',
          url: 'https://example.com',
          lastActiveTime: {internalValue: BigInt(0)},
          lastActiveElapsedText: '',
        } as RecentlyClosedTab,
        TabItemType.RECENTLY_CLOSED_TAB, 'example'));

    tabSearchItemCloseButton =
        tabSearchItem.shadowRoot.querySelector('cr-icon-button');
    assertEquals(null, tabSearchItemCloseButton);
  });

  test('GroupDetailsPresence', async () => {
    const token = sampleToken(1n, 1n);
    const tab: Tab = createTab({
      active: true,
      isDefaultFavicon: true,
      showIcon: true,
      groupId: token,
    });

    const tabGroup: TabGroup = {
      id: token,
      color: TabGroupColor.kBlue,
      title: 'Examples',
    };

    const tabData = new TabData(tab, TabItemType.OPEN_TAB, 'example');
    tabData.tabGroup = tabGroup;
    await setupTest(tabData);

    const groupDotElement =
        tabSearchItem.shadowRoot.querySelector('#groupDot')!;
    assertNotEquals(null, groupDotElement);
    const groupDotComputedStyle = getComputedStyle(groupDotElement);

    assertEquals(
        groupDotComputedStyle.getPropertyValue('--tab-group-color-blue'),
        groupDotComputedStyle.getPropertyValue('--group-dot-color'));

    assertNotEquals(
        null, tabSearchItem.shadowRoot.querySelector('#groupTitle'));
  });

  test('MediaAlertIndicatorPresence', async () => {
    const token = sampleToken(1n, 1n);
    const tab: Tab = createTab({
      active: true,
      alertStates: [TabAlertState.kMediaRecording, TabAlertState.kAudioPlaying],
      isDefaultFavicon: true,
      showIcon: true,
      groupId: token,
    });

    await setupTest(new TabData(tab, TabItemType.OPEN_TAB, 'example'));

    const recordingMediaAlert =
        tabSearchItem.shadowRoot.querySelector<HTMLElement>('#mediaAlert');
    assertNotEquals(null, recordingMediaAlert);
    assertEquals('media-recording', recordingMediaAlert!.getAttribute('class'));
  });

  // Regression test for crbug.com/344481686.
  test('RerendersWithoutErrorWhenDataChanges', async () => {
    function createTabInTabGroup(title: string): TabData {
      const tabGroup: TabGroup = {
        id: sampleToken(1n, 1n),
        color: TabGroupColor.kBlue,
        title,
      };

      const tabData = new TabData(
          createTab({groupId: tabGroup.id}), TabItemType.OPEN_TAB, title);
      tabData.tabGroup = tabGroup;

      return tabData;
    }

    await setupTest(createTabInTabGroup('Group1'));

    tabSearchItem.data = createTabInTabGroup('Group2');
    try {
      await tabSearchItem.updateComplete;
    } catch (e) {
      // Ensure that the following error is not thrown anymore.
      // TypeError: Cannot set properties of null (setting 'data')"
      assertNotReached(
          `Should not have thrown error: '${(e as Error).message}`);
    }
  });

  // Regression test for crbug.com/504594425
  test('SecondaryTextDirection', async () => {
    await setupTest(new TabData(
        createTab({
          active: true,
          isDefaultFavicon: true,
          showIcon: true,
        }),
        TabItemType.OPEN_TAB, 'example'));

    const secondaryTextInner = tabSearchItem.$.secondaryTextInner;
    assertEquals(
        'ltr',
        (secondaryTextInner.computedStyleMap().get('direction') as CSSUnitValue)
            .value);
  });
});
