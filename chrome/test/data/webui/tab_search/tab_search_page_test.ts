// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://tab-search.top-chrome/tab_search.js';

import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {MetricsReporterImpl} from 'chrome://resources/js/metrics_reporter/metrics_reporter.js';
import type {PageRemote, ProfileData, RecentlyClosedTab, Tab, TabSearchItemElement, TabSearchPageElement} from 'chrome://tab-search.top-chrome/tab_search.js';
import {browserProxyFactory, SEARCH_QUERY_MAX_LENGTH, SearchApiProxyImpl, SplitTabLayout, SplitViewData, TabAlertState, TabGroupColor, TabSearchApiProxyImpl, TabSearchUserAction} from 'chrome://tab-search.top-chrome/tab_search.js';
import {assertDeepEquals, assertEquals, assertFalse, assertGT, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {keyDownOn} from 'chrome://webui-test/keyboard_mock_interactions.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {MockedMetricsReporter} from 'chrome://webui-test/mocked_metrics_reporter.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createProfileData, createTab, generateSampleDataFromSiteNames, generateSampleRecentlyClosedTabs, generateSampleRecentlyClosedTabsFromSiteNames, generateSampleTabsFromSiteNames, SAMPLE_RECENTLY_CLOSED_DATA, SAMPLE_WINDOW_HEIGHT, sampleToken} from './tab_search_test_data.js';
import {initLoadTimeDataWithDefaults} from './tab_search_test_helper.js';
import {TestSearchApiProxy} from './test_search_api_proxy.js';
import {TestTabSearchApiProxy} from './test_tab_search_api_proxy.js';

let tabSearchPage: TabSearchPageElement;
let testProxy: TestTabSearchApiProxy;
let callbackRouterRemote: PageRemote;

// http://crbug.com/40072096: Replace this function with
// tabSearchPage.setValue() to be able to reproduce the bug.
function setSearchText(text: string) {
  tabSearchPage.getSearchInput().value = text;
  tabSearchPage.onSearchTermInput();
}

function verifyTabIds(rows: NodeListOf<HTMLElement>, ids: number[]) {
  assertEquals(ids.length, rows.length);
  rows.forEach((row, index) => {
    assertEquals(ids[index]!.toString(), row.getAttribute('id'));
  });
}

function queryRows(): NodeListOf<HTMLElement> {
  return tabSearchPage.$.tabsList.querySelectorAll(
      'tab-search-item, tab-search-group-item, tab-search-split-item');
}

function queryListTitle(): NodeListOf<HTMLElement> {
  return tabSearchPage.$.tabsList.querySelectorAll('.list-section-title');
}

/**
 * @param sampleData A mock data object containing relevant profile data for
 *     the test.
 */
async function setupTest(
    sampleData: ProfileData,
    loadTimeOverriddenData?: {[key: string]: number|string|boolean}) {
  document.body.innerHTML = window.trustedTypes!.emptyHTML;
  initLoadTimeDataWithDefaults(loadTimeOverriddenData);

  MetricsReporterImpl.setInstanceForTest(new MockedMetricsReporter());

  testProxy = new TestTabSearchApiProxy();
  testProxy.setProfileData(sampleData);
  const {instance, remote} = browserProxyFactory.createForTest(testProxy);
  browserProxyFactory.setInstance(instance);
  callbackRouterRemote = remote;
  TabSearchApiProxyImpl.setInstance(testProxy);
  SearchApiProxyImpl.setInstance(new TestSearchApiProxy());

  tabSearchPage = document.createElement('tab-search-page');
  tabSearchPage.availableHeight = 500;

  document.body.appendChild(tabSearchPage);
  await eventToPromise('viewport-filled', tabSearchPage.$.tabsList);
  await microtasksFinished();
}

suite('TabSearchPageRenderingAndSearchTest', () => {
  test('return all tabs', async () => {
    await setupTest(createProfileData());
    verifyTabIds(queryRows(), [1, 5, 6, 2, 3, 4]);
  });

  test('recently closed tab groups and tabs', async () => {
    const sampleSessionId = 101;
    const sampleTabCount = 5;
    await setupTest(
        {
          windows: [{
            active: true,
            isHostWindow: true,
            height: SAMPLE_WINDOW_HEIGHT,
            tabs: generateSampleTabsFromSiteNames(['OpenTab1']),
          }],
          recentlyClosedTabs: generateSampleRecentlyClosedTabs(
              'Sample Tab', sampleTabCount, sampleToken(0n, 1n)),
          tabGroups: [],
          recentlyClosedTabGroups: [{
            sessionId: sampleSessionId,
            id: sampleToken(0n, 1n),
            color: 1,
            title: 'Reading List',
            tabCount: sampleTabCount,
            lastActiveTime: {internalValue: BigInt(sampleTabCount + 1)},
            lastActiveElapsedText: '',
          }],
          recentlyClosedSplitViews: [],
          recentlyClosedSectionExpanded: true,
        },
        {
          recentlyClosedDefaultItemDisplayCount: 5,
        });

    await tabSearchPage.$.tabsList.ensureAllDomItemsAvailable();

    // Assert the recently closed tab group is included in the recently closed
    // items section and that the recently closed tabs belonging to it are
    // filtered from the recently closed items section by default.
    assertEquals(2, queryRows().length);
  });

  test('return all open and recently closed tabs', async () => {
    await setupTest(createProfileData({
      recentlyClosedTabs: SAMPLE_RECENTLY_CLOSED_DATA,
      recentlyClosedSectionExpanded: true,
    }));
    await tabSearchPage.$.tabsList.ensureAllDomItemsAvailable();

    assertEquals(8, queryRows().length);
  });

  test('Limit recently closed tabs to the default display count', async () => {
    await setupTest(
        createProfileData({
          windows: [{
            active: true,
            isHostWindow: true,
            height: SAMPLE_WINDOW_HEIGHT,
            tabs: generateSampleTabsFromSiteNames(['OpenTab1']),
          }],
          recentlyClosedTabs: generateSampleRecentlyClosedTabsFromSiteNames(
              ['RecentlyClosedTab1', 'RecentlyClosedTab2']),
          recentlyClosedSectionExpanded: true,
        }),
        {
          recentlyClosedDefaultItemDisplayCount: 1,
        });

    const rows = queryRows();
    assertEquals(2, rows.length);
  });

  test('Default tab selection when data is present', async () => {
    await setupTest(createProfileData());
    assertNotEquals(
        -1, tabSearchPage.getSelectedTabIndex(),
        'No default selection in the presence of data');
  });

  test('Search text has an upper limit', async () => {
    await setupTest(createProfileData());
    // Ensure an upper limit exists, to prevent errors like
    // "SyntaxError: Invalid regular expression: ..."
    assertEquals(
        SEARCH_QUERY_MAX_LENGTH,
        Number.parseInt(
            tabSearchPage.getSearchInput().getAttribute('maxlength')!, 10));
  });

  test('Search text changes tab items', async () => {
    await setupTest(createProfileData({
      recentlyClosedTabs: SAMPLE_RECENTLY_CLOSED_DATA,
      recentlyClosedSectionExpanded: true,
    }));
    setSearchText('bing');
    await microtasksFinished();
    verifyTabIds(queryRows(), [2]);
    assertEquals(0, tabSearchPage.getSelectedTabIndex());

    setSearchText('paypal');
    await microtasksFinished();
    verifyTabIds(queryRows(), [100]);
    assertEquals(0, tabSearchPage.getSelectedTabIndex());
  });

  test('Search text changes recently closed tab items', async () => {
    const sampleSessionId = 101;
    const sampleTabCount = 5;
    await setupTest(
        createProfileData({
          windows: [{
            active: true,
            isHostWindow: true,
            height: SAMPLE_WINDOW_HEIGHT,
            tabs: generateSampleTabsFromSiteNames(['Open sample tab']),
          }],
          recentlyClosedTabs: generateSampleRecentlyClosedTabs(
              'Sample Tab', sampleTabCount, sampleToken(0n, 1n)),
          recentlyClosedTabGroups: [({
            sessionId: sampleSessionId,
            id: sampleToken(0n, 1n),
            color: 1,
            title: 'Reading List',
            tabCount: sampleTabCount,
            lastActiveTime: {internalValue: BigInt(sampleTabCount + 1)},
            lastActiveElapsedText: '',
          })],
          recentlyClosedSectionExpanded: true,
        }),
        {
          recentlyClosedDefaultItemDisplayCount: 5,
        });

    setSearchText('sample');
    await microtasksFinished();

    // Assert that the recently closed items associated to a recently closed
    // group as well as the open tabs are rendered when applying a search
    // criteria matching their titles.
    assertEquals(6, queryRows().length);
  });

  test('No tab selected when there are no search matches', async () => {
    await setupTest(createProfileData());
    setSearchText('Twitter');
    await microtasksFinished();
    assertEquals(0, queryRows().length);
    assertEquals(-1, tabSearchPage.getSelectedTabIndex());
  });

  test('Click on tab item triggers actions', async () => {
    const tabData = createTab({
      title: 'Google',
      url: 'https://www.google.com',
      lastActiveTimeTicks: {internalValue: BigInt(4)},
    });
    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: [tabData],
      }],
    }));

    const tabSearchItem =
        tabSearchPage.$.tabsList.querySelector('tab-search-item')!;
    tabSearchItem.click();
    const [tabInfo] = await testProxy.whenCalled('switchToTab');
    assertEquals(tabData.tabId, tabInfo.tabId);

    const tabSearchItemCloseButton =
        tabSearchItem.shadowRoot.querySelector('cr-icon-button')!;
    tabSearchItemCloseButton.click();
    const [tabId] = await testProxy.whenCalled('closeTab');
    assertEquals(tabData.tabId, tabId);
  });

  test('Click on recently closed tab item triggers action', async () => {
    const tabData: RecentlyClosedTab = {
      tabId: 100,
      title: 'PayPal',
      url: 'https://www.paypal.com',
      lastActiveElapsedText: '',
      lastActiveTime: {internalValue: BigInt(11)},
      groupId: null,
      splitId: null,
    };

    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: [createTab({
          title: 'Google',
          url: 'https://www.google.com',
          lastActiveTimeTicks: {internalValue: BigInt(4)},
        })],
      }],
      recentlyClosedTabs: [tabData],
      recentlyClosedSectionExpanded: true,
    }));

    const tabSearchItem = tabSearchPage.$.tabsList.querySelector<HTMLElement>(
        'tab-search-item[id="100"]')!;
    tabSearchItem.click();
    const [tabId] = await testProxy.whenCalled('openRecentlyClosedEntry');
    assertEquals(tabData.tabId, tabId);
    const [withSearch, isTab] =
        await testProxy.whenCalled('recordRecentlyClosedItemOpenAction');
    assertFalse(withSearch);
    assertTrue(isTab);
  });

  test('Click on recently closed tab group item triggers action', async () => {
    const tabGroupData = {
      sessionId: 101,
      id: sampleToken(0n, 1n),
      title: 'My Favorites',
      color: TabGroupColor.kBlue,
      tabCount: 1,
      lastActiveTime: {internalValue: BigInt(11)},
      lastActiveElapsedText: '',
    };

    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: [createTab({
          title: 'Google',
          url: 'https://www.google.com',
          lastActiveTimeTicks: {internalValue: BigInt(4)},
        })],
      }],
      recentlyClosedTabGroups: [tabGroupData],
      recentlyClosedSectionExpanded: true,
    }));

    const tabSearchItem =
        tabSearchPage.$.tabsList.querySelector('tab-search-group-item')!;
    tabSearchItem.click();
    const [id] = await testProxy.whenCalled('openRecentlyClosedEntry');
    assertEquals(tabGroupData.sessionId, id);
    const [withSearch, isTab] =
        await testProxy.whenCalled('recordRecentlyClosedItemOpenAction');
    assertFalse(withSearch);
    assertFalse(isTab);
  });
});

suite('TabSearchPageNavigationAndUpdatesTest', () => {
  test('Keyboard navigation on an empty list', async () => {
    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: [],
      }],
    }));

    const searchField = tabSearchPage.$.searchField;

    keyDownOn(searchField, 0, [], 'ArrowUp');
    await microtasksFinished();
    assertEquals(-1, tabSearchPage.getSelectedTabIndex());

    keyDownOn(searchField, 0, [], 'ArrowDown');
    await microtasksFinished();
    assertEquals(-1, tabSearchPage.getSelectedTabIndex());

    keyDownOn(searchField, 0, [], 'Home');
    await microtasksFinished();
    assertEquals(-1, tabSearchPage.getSelectedTabIndex());

    keyDownOn(searchField, 0, [], 'End');
    await microtasksFinished();
    assertEquals(-1, tabSearchPage.getSelectedTabIndex());
  });

  test('Keyboard navigation abides by item list range boundaries', async () => {
    const testData = createProfileData();
    await setupTest(testData);

    const numTabs =
        testData.windows.reduce((total, w) => total + w.tabs.length, 0);
    const searchField = tabSearchPage.$.searchField;

    keyDownOn(searchField, 0, [], 'ArrowUp');
    await microtasksFinished();
    assertEquals(numTabs - 1, tabSearchPage.getSelectedTabIndex());

    keyDownOn(searchField, 0, [], 'ArrowDown');
    await microtasksFinished();
    assertEquals(0, tabSearchPage.getSelectedTabIndex());

    keyDownOn(searchField, 0, [], 'ArrowDown');
    await microtasksFinished();
    assertEquals(1, tabSearchPage.getSelectedTabIndex());

    keyDownOn(searchField, 0, [], 'ArrowUp');
    await microtasksFinished();
    assertEquals(0, tabSearchPage.getSelectedTabIndex());

    keyDownOn(searchField, 0, [], 'End');
    await microtasksFinished();
    assertEquals(numTabs - 1, tabSearchPage.getSelectedTabIndex());

    keyDownOn(searchField, 0, [], 'Home');
    await microtasksFinished();
    assertEquals(0, tabSearchPage.getSelectedTabIndex());
  });

  test(
      'Verify all list items are present when Shift+Tab navigating from the search field to the last item',
      async () => {
        const siteNames = Array.from({length: 20}, (_, i) => 'site' + (i + 1));
        const testData = generateSampleDataFromSiteNames(siteNames);
        await setupTest(testData);

        const searchField = tabSearchPage.$.searchField;

        keyDownOn(searchField, 0, ['shift'], 'Tab');
        await microtasksFinished();

        // Since default actions are not triggered via simulated events we rely
        // on asserting the expected DOM item count necessary to focus the last
        // item is present.
        assertEquals(siteNames.length, queryRows().length);
      });

  test('Key with modifiers should not affect selected item', async () => {
    await setupTest(createProfileData());

    const searchField = tabSearchPage.$.searchField;

    for (const key of ['ArrowUp', 'ArrowDown', 'Home', 'End']) {
      keyDownOn(searchField, 0, ['shift'], key);
      await microtasksFinished();
      assertEquals(0, tabSearchPage.getSelectedTabIndex());
    }
  });

  test('refresh on tabs changed', async () => {
    await setupTest(createProfileData());
    verifyTabIds(queryRows(), [1, 5, 6, 2, 3, 4]);
    callbackRouterRemote.tabsChanged(createProfileData({windows: []}));
    await microtasksFinished();
    verifyTabIds(queryRows(), []);
    assertEquals(-1, tabSearchPage.getSelectedTabIndex());
  });

  test('On tabs changed, tab item selection preserved or updated', async () => {
    const testData = createProfileData();
    await setupTest(testData);

    const searchField = tabSearchPage.$.searchField;
    keyDownOn(searchField, 0, [], 'ArrowDown');
    assertEquals(1, tabSearchPage.getSelectedTabIndex());

    callbackRouterRemote.tabsChanged(createProfileData({
      windows: [testData.windows[0]!],
    }));
    await microtasksFinished();
    assertEquals(1, tabSearchPage.getSelectedTabIndex());

    callbackRouterRemote.tabsChanged(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: [testData.windows[0]!.tabs[0]!],
      }],
    }));
    await microtasksFinished();
    assertEquals(0, tabSearchPage.getSelectedTabIndex());
  });

  test('refresh on tab updated', async () => {
    await setupTest(createProfileData());
    verifyTabIds(queryRows(), [1, 5, 6, 2, 3, 4]);
    let tabSearchItem =
        tabSearchPage.$.tabsList.querySelector<TabSearchItemElement>(
            'tab-search-item[id="1"]')!;
    assertEquals('Google', tabSearchItem.data.tab.title);
    assertEquals('https://www.google.com', tabSearchItem.data.tab.url);
    const updatedTab: Tab = createTab({
      lastActiveTimeTicks: {internalValue: BigInt(5)},
    });
    const tabUpdateInfo = {
      inActiveWindow: true,
      inHostWindow: true,
      tab: updatedTab,
    };
    callbackRouterRemote.tabUpdated(tabUpdateInfo);
    await microtasksFinished();
    // tabIds are not changed after tab updated.
    verifyTabIds(queryRows(), [1, 5, 6, 2, 3, 4]);
    tabSearchItem =
        tabSearchPage.$.tabsList.querySelector('tab-search-item[id="1"]')!;
    assertEquals(updatedTab.title, tabSearchItem.data.tab.title);
    assertEquals(updatedTab.url, tabSearchItem.data.tab.url);
    assertEquals('www.example.com', tabSearchItem.data.hostname);
  });

  test('tab update for tab not in profile data adds tab to list', async () => {
    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: generateSampleTabsFromSiteNames(['OpenTab1']),
      }],
    }));
    verifyTabIds(queryRows(), [1]);

    const updatedTab: Tab = createTab({
      tabId: 2,
      lastActiveTimeTicks: {internalValue: BigInt(5)},
    });
    const tabUpdateInfo = {
      inActiveWindow: true,
      inHostWindow: true,
      tab: updatedTab,
    };
    callbackRouterRemote.tabUpdated(tabUpdateInfo);
    await microtasksFinished();
    verifyTabIds(queryRows(), [2, 1]);
  });

  test('refresh on tabs removed, no restore service', async () => {
    // Simulates a scenario where there is no tab restore service available for
    // the current profile and thus, on removing a tab, there are no associated
    // recently closed tabs created, such as in a OTR case.
    await setupTest(createProfileData());
    verifyTabIds(queryRows(), [1, 5, 6, 2, 3, 4]);

    callbackRouterRemote.tabsRemoved({
      tabIds: [1, 2],
      recentlyClosedTabs: [],
    });
    await microtasksFinished();
    verifyTabIds(queryRows(), [5, 6, 3, 4]);

    // Assert that on removing all items, we display the no-results div.
    callbackRouterRemote.tabsRemoved(
        {tabIds: [3, 4, 5, 6], recentlyClosedTabs: []});
    await microtasksFinished();
    assertNotEquals(
        null, tabSearchPage.shadowRoot.querySelector('#no-results'));
  });

  test('Closed tab appears in recently closed section', async () => {
    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: generateSampleTabsFromSiteNames(['SampleTab', 'SampleTab2']),
      }],
      recentlyClosedSectionExpanded: true,
    }));
    verifyTabIds(queryRows(), [1, 2]);

    callbackRouterRemote.tabsRemoved({
      tabIds: [1],
      recentlyClosedTabs: [{
        groupId: null,
        tabId: 3,
        title: 'SampleTab',
        url: 'https://www.sampletab.com',
        lastActiveTime: {internalValue: BigInt(3)},
        lastActiveElapsedText: '',
        splitId: null,
      }],
    });
    await microtasksFinished();
    verifyTabIds(queryRows(), [2, 3]);
  });

  test('Verify visibilitychange triggers data fetch', async () => {
    await setupTest(createProfileData());
    assertEquals(1, testProxy.getCallCount('getProfileData'));

    // When hidden visibilitychange should not trigger the data callback.
    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', writable: true});
    document.dispatchEvent(new Event('visibilitychange'));
    await microtasksFinished();
    assertEquals(1, testProxy.getCallCount('getProfileData'));

    // When visible visibilitychange should trigger the data callback if
    // optimizations are disabled, or rely on TabsChanged if enabled.
    Object.defineProperty(
        document, 'visibilityState', {value: 'visible', writable: true});
    document.dispatchEvent(new Event('visibilitychange'));
    await microtasksFinished();
    const expectedCalls =
        loadTimeData.getBoolean('tabSearchPerformanceImprovements') ? 1 : 2;
    assertEquals(expectedCalls, testProxy.getCallCount('getProfileData'));
  });

  test('Verify hiding document resets selection and search text', async () => {
    await setupTest(createProfileData());
    assertEquals(1, testProxy.getCallCount('getProfileData'));

    const searchField = tabSearchPage.$.searchField;

    setSearchText('Apple');
    await microtasksFinished();
    verifyTabIds(queryRows(), [6, 4]);
    assertEquals(0, tabSearchPage.getSelectedTabIndex());
    keyDownOn(searchField, 0, [], 'ArrowDown');
    assertEquals('Apple', tabSearchPage.getSearchInput().value);
    assertEquals(1, tabSearchPage.getSelectedTabIndex());

    // When hidden visibilitychange should reset selection and search text.
    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', writable: true});
    document.dispatchEvent(new Event('visibilitychange'));
    await microtasksFinished();
    verifyTabIds(queryRows(), [1, 5, 6, 2, 3, 4]);
    assertEquals('', tabSearchPage.getSearchInput().value);
    assertEquals(0, tabSearchPage.getSelectedTabIndex());

    // State should match that of the hidden state when visible again.
    Object.defineProperty(
        document, 'visibilityState', {value: 'visible', writable: true});
    document.dispatchEvent(new Event('visibilitychange'));
    await microtasksFinished();
    verifyTabIds(queryRows(), [1, 5, 6, 2, 3, 4]);
    assertEquals('', tabSearchPage.getSearchInput().value);
    assertEquals(0, tabSearchPage.getSelectedTabIndex());
  });
});

suite('TabSearchPageActionsAndSortingTest', () => {
  test('Verify tab switch is called correctly', async () => {
    const metrics = fakeMetricsPrivate();
    await setupTest(createProfileData());
    // Make sure that tab data has been received.
    verifyTabIds(queryRows(), [1, 5, 6, 2, 3, 4]);

    // Click the first element with tabId 1 (current window tab).
    let tabSearchItem = tabSearchPage.$.tabsList.querySelector<HTMLElement>(
        'tab-search-item[id="1"]')!;
    tabSearchItem.click();

    // Assert switchToTab() was called appropriately for an unfiltered tab list.
    let [tabInfo] = await testProxy.whenCalled('switchToTab');
    assertEquals(1, tabInfo.tabId);
    assertEquals(
        1,
        metrics.count(
            'Tabs.TabSearch.WebUI.Action',
            TabSearchUserAction.IN_UNFILTERED_LIST_SWITCHED_TAB));

    testProxy.reset();
    // Click element with tabId 2 (other window tab).
    tabSearchItem = tabSearchPage.$.tabsList.querySelector<HTMLElement>(
        'tab-search-item[id="2"]')!;
    tabSearchItem.click();

    // Assert switchToTab() was called appropriately for an unfiltered tab list.
    [tabInfo] = await testProxy.whenCalled('switchToTab');
    assertEquals(2, tabInfo.tabId);
    assertEquals(
        1,
        metrics.count(
            'Tabs.TabSearch.WebUI.Action',
            TabSearchUserAction.IN_UNFILTERED_LIST_SWITCHED_OTHER_WINDOW_TAB));

    // Force a change to filtered tab data that would result in a
    // re-render.
    setSearchText('bing');
    await microtasksFinished();
    verifyTabIds(queryRows(), [2]);

    testProxy.reset();
    // Click the only remaining element with tabId 2 (other window tab, in
    // filtered list).
    tabSearchItem = tabSearchPage.$.tabsList.querySelector<HTMLElement>(
        'tab-search-item[id="2"]')!;
    tabSearchItem.click();

    // Assert switchToTab() was called appropriately for a tab list filtered by
    // the search query.
    [tabInfo] = await testProxy.whenCalled('switchToTab');
    assertEquals(2, tabInfo.tabId);
    assertEquals(
        1,
        metrics.count(
            'Tabs.TabSearch.WebUI.Action',
            TabSearchUserAction.IN_FILTERED_LIST_SWITCHED_OTHER_WINDOW_TAB));

    setSearchText('google');
    await microtasksFinished();
    verifyTabIds(queryRows(), [1]);

    testProxy.reset();
    // Click element with tabId 1 (current window tab, in filtered list).
    tabSearchItem = tabSearchPage.$.tabsList.querySelector<HTMLElement>(
        'tab-search-item[id="1"]')!;
    tabSearchItem.click();

    [tabInfo] = await testProxy.whenCalled('switchToTab');
    assertEquals(1, tabInfo.tabId);
    assertEquals(
        1,
        metrics.count(
            'Tabs.TabSearch.WebUI.Action',
            TabSearchUserAction.IN_FILTERED_LIST_SWITCHED_TAB));
  });

  test('Verify maybeShowUI() is called correctly', async () => {
    await setupTest(createProfileData());

    // Make sure that tab data has been received.
    verifyTabIds(queryRows(), [1, 5, 6, 2, 3, 4]);

    // Ensure that maybeShowUI() has been called after the
    // initial data has been rendered.
    await testProxy.whenCalled('maybeShowUI');

    // Force a change to filtered tab data that would result in a
    // re-render.
    setSearchText('bing');
    await microtasksFinished();
    verifyTabIds(queryRows(), [2]);

    // |maybeShowUI()| should still have only been called once.
    assertEquals(1, testProxy.getCallCount('maybeShowUI'));
  });

  test('Sort by most recent active tabs', async () => {
    const tabs = [
      createTab({
        tabId: 1,
        title: 'Google',
        url: 'https://www.google.com',
        lastActiveTimeTicks: {internalValue: BigInt(2)},
      }),
      createTab({
        tabId: 2,
        title: 'Bing',
        url: 'https://www.bing.com',
        lastActiveTimeTicks: {internalValue: BigInt(5)},
        active: true,
        visible: true,
      }),
      createTab({
        tabId: 3,
        title: 'Gmail',
        url: 'https://www.gmail.com',
        lastActiveTimeTicks: {internalValue: BigInt(4)},
        active: false,
        visible: true,
      }),
      createTab({
        tabId: 4,
        title: 'Yahoo',
        url: 'https://www.yahoo.com',
        lastActiveTimeTicks: {internalValue: BigInt(3)},
      }),
    ];

    // Move active tab to the bottom of the list.
    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs,
      }],
    }));
    verifyTabIds(queryRows(), [4, 1, 2, 3]);
  });

  test('Tab associated with TabGroup data', async () => {
    const token = sampleToken(1n, 1n);
    const tabs = [
      createTab({
        groupId: token,
        title: 'Google',
        url: 'https://www.google.com',
        lastActiveTimeTicks: {internalValue: BigInt(2)},
      }),
    ];
    const tabGroup = {
      id: token,
      color: TabGroupColor.kBlue,
      title: 'Search Engines',
    };

    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs,
      }],
      tabGroups: [tabGroup],
    }));

    const tabSearchItem =
        tabSearchPage.$.tabsList.querySelector<TabSearchItemElement>(
            'tab-search-item[id="1"]')!;
    assertEquals('Google', tabSearchItem.data.tab.title);
    assertEquals('Search Engines', tabSearchItem.data.tabGroup!.title);
  });

  test('Recently closed section collapse and expand', async () => {
    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: generateSampleTabsFromSiteNames(['SampleOpenTab']),
      }],
      recentlyClosedTabs: SAMPLE_RECENTLY_CLOSED_DATA,
      recentlyClosedSectionExpanded: true,
    }));
    assertEquals(3, queryRows().length);

    const recentlyClosedTitleItem = queryListTitle()[1];
    assertTrue(!!recentlyClosedTitleItem);

    const recentlyClosedTitleExpandButton =
        recentlyClosedTitleItem.querySelector('cr-expand-button');
    assertTrue(!!recentlyClosedTitleExpandButton);

    // Collapse the `Recently Closed` section and assert item count.
    recentlyClosedTitleExpandButton.click();
    const [expanded] =
        await testProxy.whenCalled('saveRecentlyClosedExpandedPref');
    assertFalse(expanded);
    await microtasksFinished();
    assertEquals(1, queryRows().length);

    // Expand the `Recently Closed` section and assert item count.
    recentlyClosedTitleExpandButton.click();

    await testProxy.whenCalled('saveRecentlyClosedExpandedPref');
    assertEquals(2, testProxy.getCallCount('saveRecentlyClosedExpandedPref'));
    await microtasksFinished();
    assertEquals(3, queryRows().length);
  });

  test('Changing active does not render extra tabs', async () => {
    const siteNames = Array.from({length: 20}, (_, i) => 'site' + (i + 1));
    const testData = generateSampleDataFromSiteNames(siteNames);
    await setupTest(testData);
    const numRows = queryRows().length + queryListTitle().length;
    const numItems = tabSearchPage.$.tabsList.items.length;
    assertGT(numItems, numRows);

    function whenVisibilityChanged(): Promise<void> {
      return new Promise(resolve => {
        const pageObserver = new IntersectionObserver((_entries, observer) => {
          resolve();
          observer.unobserve(tabSearchPage);
        }, {root: document.documentElement});
        pageObserver.observe(tabSearchPage);
      });
    }

    // Simulate switching to another tab. This line imitates the CSS in
    // cr-page-selector.
    const displayStyle =
        (tabSearchPage.computedStyleMap().get('display') as CSSKeywordValue)
            .value;
    tabSearchPage.style.display = 'none';
    await whenVisibilityChanged();
    await microtasksFinished();
    assertEquals(numRows, queryListTitle().length + queryRows().length);

    // Re-activating the tabs list should not increase the number of items.
    tabSearchPage.style.display = displayStyle;
    await whenVisibilityChanged();
    await microtasksFinished();
    assertEquals(numRows, queryListTitle().length + queryRows().length);
  });

  test('KeyPressOnSearchFieldTriggersActions', async () => {
    await setupTest(createProfileData());

    // Ensure there is a selected item.
    assertEquals(0, tabSearchPage.getSelectedTabIndex());

    keyDownOn(tabSearchPage.getSearchInput(), 0, [], 'Enter');
    // Assert switchToTab() was called appropriately for an unfiltered tab list.
    const [tabInfo] = await testProxy.whenCalled('switchToTab');
    assertEquals(1, tabInfo.tabId);
  });

  test('KeyPressEnterAfterSectionHeaderShiftsToSelectedIndex', async () => {
    const tabs = [
      createTab({
        tabId: 1,
        title: 'First Tab',
        url: 'https://www.first.com',
        lastActiveTimeTicks: {internalValue: BigInt(5)},
      }),
      createTab({
        tabId: 2,
        title: 'Second Tab',
        url: 'https://www.second.com',
        lastActiveTimeTicks: {internalValue: BigInt(4)},
      }),
    ];
    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs,
      }],
    }));

    // Select the second tab (list index 2: [Title(0), Tab1(1), Tab2(2)]).
    keyDownOn(tabSearchPage.$.searchField, 0, [], 'ArrowDown');
    await microtasksFinished();
    assertEquals(2, tabSearchPage.$.tabsList.selected);

    // Tab 1 starts playing audio, shifting the "Open Tabs" header to index 2:
    // [AudioTitle(0), Tab1(1), OpenTitle(2), Tab2(3)].
    const viewportFilled =
        eventToPromise('viewport-filled', tabSearchPage.$.tabsList);
    callbackRouterRemote.tabUpdated({
      inActiveWindow: true,
      inHostWindow: true,
      tab: createTab({
        tabId: 1,
        title: 'First Tab',
        url: 'https://www.first.com',
        alertStates: [TabAlertState.kAudioPlaying],
        lastActiveTimeTicks: {internalValue: BigInt(5)},
      }),
    });
    await viewportFilled;
    await microtasksFinished();

    // Pressing Enter must not throw and must switch to the selectable tab.
    keyDownOn(tabSearchPage.getSearchInput(), 0, [], 'Enter');
    const [tabInfo] = await testProxy.whenCalled('switchToTab');
    assertEquals(2, tabInfo.tabId);
  });

  test('KeyPressOnItemTriggersActions', async () => {
    await setupTest(createProfileData());

    // Ensure there is a selected item.
    assertEquals(0, tabSearchPage.getSelectedTabIndex());
    const tabSearchItem =
        tabSearchPage.$.tabsList.querySelector('tab-search-item')!;

    keyDownOn(tabSearchItem, 0, [], 'Enter');
    // Assert switchToTab() was called appropriately for an unfiltered tab list.
    const [tabInfo] = await testProxy.whenCalled('switchToTab');
    assertEquals(1, tabInfo.tabId);
  });

  test('Handles file URLs', async () => {
    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: [createTab({
          title: 'My file',
          url: 'file:///home',
          lastActiveTimeTicks: {internalValue: BigInt(4)},
        })],
      }],
    }));
    const tabSearchItem =
        tabSearchPage.$.tabsList.querySelector('tab-search-item')!;
    assertEquals(
        loadTimeData.getString('fileUrlSource'), tabSearchItem.data.hostname);
  });

  test('Handles blob URLs', async () => {
    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: [createTab({
          title: 'My blob',
          url: 'blob:null/foo',
          lastActiveTimeTicks: {internalValue: BigInt(4)},
        })],
      }],
    }));
    const tabSearchItem =
        tabSearchPage.$.tabsList.querySelector('tab-search-item')!;
    assertEquals(
        loadTimeData.getString('blobUrlSource'), tabSearchItem.data.hostname);
  });

  test('Handles empty and invalid URLs', async () => {
    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: [
          createTab({
            tabId: 1,
            title: 'Empty URL',
            url: '',
            lastActiveTimeTicks: {internalValue: BigInt(5)},
          }),
          createTab({
            tabId: 2,
            title: 'Malformed URL',
            url: 'http://[invalid',
            lastActiveTimeTicks: {internalValue: BigInt(4)},
          }),
          createTab({
            tabId: 3,
            title: 'Invalid scheme URL',
            url: 'not a valid url',
            lastActiveTimeTicks: {internalValue: BigInt(3)},
          }),
        ],
      }],
    }));
    const items = tabSearchPage.$.tabsList.querySelectorAll('tab-search-item');
    assertEquals(3, items.length);
    items.forEach(item => {
      assertEquals('about:blank', item.data.hostname);
    });
  });
});

suite('TabSearchPageSplitAndA11yTest', () => {
  test('group open split tabs by splitId', async () => {
    const token = sampleToken(1n, 1n);
    const tabs = [
      createTab({
        tabId: 10,
        title: 'Tab A',
        url: 'https://google.com',
        splitId: token,
        splitLayout: SplitTabLayout.kSideBySide,
      }),
      createTab({
        tabId: 20,
        title: 'Tab B',
        url: 'https://paypal.com',
        splitId: token,
        splitLayout: SplitTabLayout.kSideBySide,
      }),
      createTab({
        tabId: 30,
        title: 'Tab C',
        url: 'https://yahoo.com',
      }),
    ];

    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs,
      }],
    }));

    assertEquals(2, queryRows().length);

    const splitViewRow =
        tabSearchPage.$.tabsList.items.find(
            item => item instanceof SplitViewData) as SplitViewData;
    assertTrue(!!splitViewRow);
    assertEquals('Split View', splitViewRow.title);
    assertEquals(2, splitViewRow.tabCount);
    assertEquals('https://google.com', splitViewRow.tabUrls[0]);
    assertEquals('https://paypal.com', splitViewRow.tabUrls[1]);

    const splitViewEl =
        Array.from(queryRows())
            .find(row => row.tagName.toLowerCase() === 'tab-search-split-item');
    assertTrue(!!splitViewEl);
    assertEquals(
        'Split view, google.com, paypal.com. Open split view',
        splitViewEl.getAttribute('aria-label'));
  });

  test('process recently closed split view into a single row', async () => {
    const token = sampleToken(2n, 2n);
    await setupTest(createProfileData({
      recentlyClosedSplitViews: [{
        sessionId: 200,
        id: token,
        tabCount: 2,
        lastActiveTime: {internalValue: 0n},
        lastActiveElapsedText: '3 mins ago',
        tabUrls: ['https://google.com', 'https://paypal.com'],
        tabTitles: ['Google', 'PayPal'],
        layout: SplitTabLayout.kSideBySide,
        groupId: null,
      }],
      recentlyClosedSectionExpanded: true,
    }));

    await tabSearchPage.$.tabsList.ensureAllDomItemsAvailable();

    const rows = queryRows();
    assertEquals(7, rows.length);

    const splitViewRow =
        tabSearchPage.$.tabsList.items.find(
            item => item instanceof SplitViewData) as SplitViewData;
    assertTrue(!!splitViewRow);
    assertEquals('Split View', splitViewRow.title);
    assertEquals(2, splitViewRow.tabCount);
    assertEquals('https://google.com', splitViewRow.tabUrls[0]);
    assertEquals('https://paypal.com', splitViewRow.tabUrls[1]);

    const splitViewEl = Array.from(rows).find(
        row => row.tagName.toLowerCase() === 'tab-search-split-item');
    assertTrue(!!splitViewEl);
    const expectedLabel = 'Split view, google.com, paypal.com, 3 mins ago. ' +
        'Recently closed split view';
    assertEquals(expectedLabel, splitViewEl.getAttribute('aria-label'));
  });

  test('group open split tabs gets group info and updates', async () => {
    const splitToken = sampleToken(1n, 1n);
    const groupToken = sampleToken(2n, 2n);
    const tabs = [
      createTab({
        tabId: 10,
        title: 'Tab A',
        url: 'https://google.com',
        splitId: splitToken,
        splitLayout: SplitTabLayout.kSideBySide,
        groupId: groupToken,
      }),
      createTab({
        tabId: 20,
        title: 'Tab B',
        url: 'https://paypal.com',
        splitId: splitToken,
        splitLayout: SplitTabLayout.kSideBySide,
        groupId: groupToken,
      }),
    ];

    const tabGroups = [{
      id: groupToken,
      color: TabGroupColor.kBlue,
      title: 'Work Group',
    }];

    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs,
      }],
      tabGroups,
    }));

    assertEquals(1, queryRows().length);

    let splitViewRow =
        tabSearchPage.$.tabsList.items.find(
            item => item instanceof SplitViewData) as SplitViewData;
    assertTrue(!!splitViewRow);
    assertTrue(!!splitViewRow.tabGroup);
    assertEquals('Work Group', splitViewRow.tabGroup.title);
    assertEquals(TabGroupColor.kBlue, splitViewRow.tabGroup.color);

    const newGroupToken = sampleToken(3n, 3n);
    const updatedTab = createTab({
      tabId: 10,
      title: 'Tab A',
      url: 'https://google.com',
      splitId: splitToken,
      splitLayout: SplitTabLayout.kSideBySide,
      groupId: newGroupToken,
    });

    callbackRouterRemote.tabsChanged(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs: [updatedTab, tabs[1]!],
      }],
      tabGroups: [
        tabGroups[0]!,
        {
          id: newGroupToken,
          color: TabGroupColor.kRed,
          title: 'Personal Group',
        },
      ],
    }));
    await microtasksFinished();

    splitViewRow = tabSearchPage.$.tabsList.items.find(
                       item => item instanceof SplitViewData) as SplitViewData;
    assertTrue(!!splitViewRow);
    assertTrue(!!splitViewRow.tabGroup);
    assertEquals('Personal Group', splitViewRow.tabGroup.title);
    assertEquals(TabGroupColor.kRed, splitViewRow.tabGroup.color);
  });

  test('search matches across both sub-tab titles', async () => {
    const token = sampleToken(1n, 1n);
    const tabs = [
      createTab({
        tabId: 10,
        title: 'SearchEngine',
        url: 'https://google.com',
        splitId: token,
      }),
      createTab({
        tabId: 20,
        title: 'PaymentGateway',
        url: 'https://paypal.com',
        splitId: token,
      }),
    ];

    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs,
      }],
    }));

    assertEquals(1, queryRows().length);

    setSearchText('Engine');
    await microtasksFinished();
    assertEquals(1, queryRows().length);

    setSearchText('Payment');
    await microtasksFinished();
    assertEquals(1, queryRows().length);

    setSearchText('Twitter');
    await microtasksFinished();
    assertEquals(0, queryRows().length);
  });

  test('Click on split view close button calls closeTabs', async () => {
    const token = sampleToken(1n, 1n);
    const tabs = [
      createTab({
        tabId: 10,
        title: 'SearchEngine',
        url: 'https://google.com',
        splitId: token,
      }),
      createTab({
        tabId: 20,
        title: 'PaymentGateway',
        url: 'https://paypal.com',
        splitId: token,
      }),
    ];

    await setupTest(createProfileData({
      windows: [{
        active: true,
        isHostWindow: true,
        height: SAMPLE_WINDOW_HEIGHT,
        tabs,
      }],
    }));

    await tabSearchPage.$.tabsList.ensureAllDomItemsAvailable();

    const splitViewElement =
        tabSearchPage.$.tabsList.querySelector('tab-search-split-item');
    assertTrue(!!splitViewElement);

    const closeButton =
        splitViewElement.shadowRoot.querySelector('cr-icon-button');
    assertTrue(!!closeButton);

    closeButton.click();
    const [closedTabIds] = await testProxy.whenCalled('closeTabs');
    assertDeepEquals([10, 20], closedTabIds);
  });

  test('aria-activedescendant updates', async () => {
    await setupTest(createProfileData());
    const searchInput = tabSearchPage.$.searchInput;

    // Initially, aria-activedescendant is not set.
    assertFalse(searchInput.hasAttribute('aria-activedescendant'));

    // Type in search input, it should still not be set.
    setSearchText('Apple');
    await microtasksFinished();
    assertFalse(searchInput.hasAttribute('aria-activedescendant'));

    // Press ArrowDown. This should activate keyboard navigation and set
    // aria-activedescendant.
    const searchField = tabSearchPage.$.searchField;
    keyDownOn(searchField, 0, [], 'ArrowDown');
    await microtasksFinished();

    assertTrue(searchInput.hasAttribute('aria-activedescendant'));
    const activeId1 = searchInput.getAttribute('aria-activedescendant');
    assertTrue(!!activeId1);

    const rows = queryRows();
    const activeIndex = tabSearchPage.getSelectedTabIndex();
    const activeElementId = rows[activeIndex]!.id;
    assertEquals(activeElementId, activeId1);

    // Press ArrowDown again. This should move selection and update
    // aria-activedescendant.
    keyDownOn(searchField, 0, [], 'ArrowDown');
    await microtasksFinished();

    const activeId2 = searchInput.getAttribute('aria-activedescendant');
    const activeIndex2 = tabSearchPage.getSelectedTabIndex();
    const activeElementId2 = rows[activeIndex2]!.id;
    assertEquals(activeElementId2, activeId2, 'hello');
    assertNotEquals(activeId1, activeId2);

    // Type again. This should remove aria-activedescendant.
    setSearchText('A');
    await microtasksFinished();
    assertFalse(searchInput.hasAttribute('aria-activedescendant'));

    // Reactivate keyboard navigation.
    keyDownOn(searchField, 0, [], 'ArrowDown');
    await microtasksFinished();
    assertTrue(searchInput.hasAttribute('aria-activedescendant'));
  });

  test('aria-posinset and aria-setsize', async () => {
    await setupTest(createProfileData());

    await tabSearchPage.$.tabsList.ensureAllDomItemsAvailable();
    const rows = queryRows();

    assertEquals(6, rows.length);
    rows.forEach((row, index) => {
      assertEquals((index + 1).toString(), row.ariaPosInSet);
      assertEquals('6', row.ariaSetSize);
    });
  });
});
