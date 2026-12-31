// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-test/strings.m.js';
import 'chrome://resources/cr_components/composebox/current_tab_chip.js';

import type {CurrentTabChipElement} from 'chrome://resources/cr_components/composebox/current_tab_chip.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {TabAttachmentSource} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {$$, eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

type AddTabContextEvent = CustomEvent<{
  id: number,
  title: string,
  url: string,
  delayUpload: boolean,
  origin: TabAttachmentSource,
}>;

suite('CurrentTabChipTest', function() {
  let currentTabChip: CurrentTabChipElement;
  let metrics: MetricsTracker;

  const mockTabInfo: TabInfo = {
    tabId: 1,
    title: 'Tab 1',
    url: 'https://tab1.com',
    showInCurrentTabChip: true,
    showInPreviousTabChip: false,
    isLoading: false,
    recentTab: false,
    lastActive: {internalValue: 1n},
  };

  setup(async () => {
    metrics = fakeMetricsPrivate();
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    currentTabChip = document.createElement('composebox-current-tab-chip');
    document.body.appendChild(currentTabChip);
    currentTabChip.currentTab = mockTabInfo;
    await microtasksFinished();
  });

  function getButton(): HTMLElement {
    const button = $$(currentTabChip, '#currentTabButton');
    if (button === null) {
      throw new Error('Current tab button not found.');
    }
    return button;
  }

  test('is hidden when no tab suggestions', async () => {
    currentTabChip.currentTab = undefined;
    await microtasksFinished();
    const button = $$(currentTabChip, '#currentTabButton');
    assertEquals(null, button);
  });

  test('is visible when there are tab suggestions', () => {
    assertNotEquals(null, getButton());
  });

  test('fires event on click with correct data', async () => {
    loadTimeData.overrideValues({
      composeboxSource: 'NewTabPage',
    });
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    currentTabChip = document.createElement('composebox-current-tab-chip');
    document.body.appendChild(currentTabChip);
    currentTabChip.currentTab = mockTabInfo;
    await microtasksFinished();

    const eventPromise =
        eventToPromise<AddTabContextEvent>('add-tab-context', currentTabChip);
    const button = getButton();
    button.click();

    const event = await eventPromise;
    assertNotEquals(null, event);
    assertEquals(mockTabInfo.tabId, event.detail.id);
    assertEquals(mockTabInfo.title, event.detail.title);
    assertEquals(mockTabInfo.url, event.detail.url);
    assertFalse(event.detail.delayUpload);
    assertEquals(TabAttachmentSource.kCurrentTabChip, event.detail.origin);
    assertEquals(
        1, metrics.count('ContextualSearch.CurrentTabChipClick.NewTabPage', 0));
    // Assert context added method was current tab chip.
    assertEquals(
        1,
        metrics.count(
            'ContextualSearch.ContextAdded.ContextAddedMethod.NewTabPage',
            /* CURRENT_TAB_CHIP */ 3));
  });

  test('has correct text and title', () => {
    const button = getButton();
    const buttonText = button.querySelector('.current-tab-button-text');
    assertTrue(!!buttonText);
    assertEquals('Ask about this page', buttonText.textContent.trim());
    assertEquals('Tab 1 - tab1.com', button.title);
  });

  test('becomes visible when tabs are added', async () => {
    currentTabChip.currentTab = undefined;
    await microtasksFinished();
    assertEquals(null, $$(currentTabChip, '#currentTabButton'));
    currentTabChip.currentTab = mockTabInfo;
    await microtasksFinished();
    assertNotEquals(null, getButton());
  });

  test('has correct aria-label', () => {
    const button = getButton();
    assertEquals(
        'Ask Google about this page: Tab 1 - tab1.com', button.ariaLabel);
  });
});
