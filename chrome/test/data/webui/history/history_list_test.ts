// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {CrA11yAnnouncerMessagesSentEvent, HistoryAppElement, HistoryEntry, HistoryItemElement, HistoryListElement, HistoryToolbarElement} from 'chrome://history/history.js';
import {BrowserProxyImpl, CriticalActionType, CrRouter, OpenConversationResult, OpenConversationSource, TimePeriodOptionId} from 'chrome://history/history.js';
import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {isMac} from 'chrome://resources/js/platform.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertGT, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {pressAndReleaseKeyOn} from 'chrome://webui-test/keyboard_mock_interactions.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestHistoryBrowserProxy} from './test_browser_proxy.js';
import {createHistoryEntry, createHistoryInfo, createSearchEntry, shiftClick, waitForEvent} from './test_util.js';

suite('HistoryListTest', function() {
  let app: HistoryAppElement;
  let element: HistoryListElement;
  let toolbar: HistoryToolbarElement;
  let testProxy: TestHistoryBrowserProxy;

  const TEST_HISTORY_RESULTS = [
    createHistoryEntry('2016-03-15', 'https://www.google.com'),
    createHistoryEntry('2016-03-14 10:00', 'https://www.example.com'),
    createHistoryEntry('2016-03-14 9:00', 'https://www.google.com', {
      'https://www.google.com': [
        new Date('2016-03-14 9:59 UTC').getTime(),
        new Date('2016-03-14 10:59 UTC').getTime(),
      ],
    }),
    createHistoryEntry('2016-03-13', 'https://en.wikipedia.org'),
  ];
  TEST_HISTORY_RESULTS[2]!.starred = true;

  const ADDITIONAL_RESULTS = [
    createHistoryEntry('2016-03-13 10:00', 'https://en.wikipedia.org'),
    createHistoryEntry('2016-03-13 9:50', 'https://www.youtube.com', {
      'https://www.youtube.com/search?q=foo':
          [new Date('2016-03-16 10:00 UTC').getTime()],
    }),
    createHistoryEntry('2016-03-11', 'https://www.google.com'),
    createHistoryEntry('2016-03-10', 'https://www.example.com'),
  ];

  setup(function() {
    window.history.replaceState({}, '', '/');
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // Make viewport tall enough to render all items.
    document.body.style.height = '1000px';
    CrRouter.resetForTesting();
    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);
    // Don't depend on the browser-side default; tests that need action-level
    // chat linkouts opt in via enableActionLevelChatLinkouts().
    loadTimeData.overrideValues(
        {isCriticalActionsActionLevelChatLinkoutsEnabled: false});

    app = document.createElement('history-app');
  });

  /**
   * @param queryResults The query results to initialize the page with.
   * @param query The query to use in the QueryInfo.
   * @return Promise that resolves when initialization is complete.
   */
  async function finishSetup(
      queryResults: HistoryEntry[], finished: boolean = true,
      query?: string): Promise<void> {
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results:
          {info: {finished: finished, term: query || ''}, value: queryResults},
    }));
    document.body.appendChild(app);

    element = app.$.history;
    toolbar = app.$.toolbar;
    const queryManager = app.shadowRoot.querySelector('history-query-manager');
    assertTrue(!!queryManager);
    queryManager.queryState = {...queryManager.queryState, incremental: true};
    await Promise.all([
      testProxy.handler.whenCalled('queryHistory'),
      eventToPromise('viewport-filled', element.$.infiniteList),
    ]);
    await microtasksFinished();
  }

  function getHistoryData(): HistoryEntry[] {
    return element.$.infiniteList.items;
  }

  // Scrolls `app`'s scroll target to `distanceFromBottom` px above the bottom,
  // asserting first that `scrollHeight` is large enough to actually scroll.
  // Callers testing the 500px continuation threshold should include a 10px
  // buffer (e.g. 510px) to prevent fractional CSS-to-device-pixel rounding on
  // high-DPI displays (e.g. Android Desktop or Mac Retina) from calculating
  // lowerScroll < 500 and prematurely triggering a continuation query.
  function scrollToDistanceFromBottom(distanceFromBottom: number) {
    const scrollTarget = app.getScrollTargetForTesting();
    assertGT(
        scrollTarget.scrollHeight,
        scrollTarget.offsetHeight + distanceFromBottom);
    scrollTarget.scrollTop = scrollTarget.scrollHeight -
        scrollTarget.offsetHeight - distanceFromBottom;
  }

  test('IsEmpty', async () => {
    await finishSetup([]);
    assertTrue(element.isEmpty);

    // Load some results.
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistoryContinuation', Promise.resolve({
      results: {info: createHistoryInfo(), value: ADDITIONAL_RESULTS},
    }));
    element.fire('query-history', true);
    await testProxy.handler.whenCalled('queryHistoryContinuation');
    await microtasksFinished();

    assertFalse(element.isEmpty);
  });

  test('DeletingSingleItem', async function() {
    const visit = createHistoryEntry('2015-01-01', 'http://example.com');
    await finishSetup([visit]);
    assertEquals(getHistoryData().length, 1);
    const items = element.shadowRoot.querySelectorAll('history-item');

    assertEquals(1, items.length);
    items[0]!.$.checkbox.click();
    await microtasksFinished();
    assertDeepEquals([true], getHistoryData().map(i => i.selected));
    toolbar.deleteSelectedItems();
    await microtasksFinished();
    const dialog = element.$.dialog.get();
    assertTrue(dialog.open);
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('removeVisits', Promise.resolve([visit]));
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({}));
    element.shadowRoot.querySelector<HTMLElement>('.action-button')!.click();
    const visits = await testProxy.handler.whenCalled('removeVisits');
    assertEquals(1, visits.length);
    assertEquals('http://example.com', visits[0].url);
    assertEquals(Date.parse('2015-01-01 UTC'), visits[0].timestamps[0]);

    // The list should fire a query-history event which results in a
    // queryHistory call, since deleting the only item results in an
    // empty history list.
    return testProxy.handler.whenCalled('queryHistory');
  });

  test('CancellingSelectionOfMultipleItems', async function() {
    await finishSetup(TEST_HISTORY_RESULTS);
    const items = element.shadowRoot.querySelectorAll('history-item');
    items[2]!.$.checkbox.click();
    items[3]!.$.checkbox.click();
    await microtasksFinished();

    // Make sure that the array of data that determines whether or not
    // an item is selected is what we expect after selecting the two
    // items.
    assertDeepEquals(
        [false, false, true, true], getHistoryData().map(i => i.selected));

    toolbar.clearSelectedItems();
    await microtasksFinished();

    // Make sure that clearing the selection updates both the array
    // and the actual history-items affected.
    assertDeepEquals(
        [false, false, false, false], getHistoryData().map(i => i.selected));

    assertFalse(items[2]!.selected);
    assertFalse(items[3]!.selected);
  });

  test('SelectionOfMultipleItemsUsingShiftClick', async function() {
    await finishSetup(TEST_HISTORY_RESULTS);
    const items = element.shadowRoot.querySelectorAll('history-item');
    items[1]!.$.checkbox.click();
    await microtasksFinished();
    assertDeepEquals(
        [false, true, false, false], getHistoryData().map(i => i.selected));
    assertDeepEquals([1], Array.from(element.selectedItems).sort());

    // Shift-select to the last item.
    await shiftClick(items[3]!.$.checkbox);
    assertDeepEquals(
        [false, true, true, true], getHistoryData().map(i => i.selected));
    assertDeepEquals([1, 2, 3], Array.from(element.selectedItems).sort());

    // Shift-select back to the first item.
    await shiftClick(items[0]!.$.checkbox);
    assertDeepEquals(
        [true, true, true, true], getHistoryData().map(i => i.selected));
    assertDeepEquals([0, 1, 2, 3], Array.from(element.selectedItems).sort());

    // Shift-deselect to the third item.
    await shiftClick(items[2]!.$.checkbox);
    assertDeepEquals(
        [false, false, false, true], getHistoryData().map(i => i.selected));
    assertDeepEquals([3], Array.from(element.selectedItems).sort());

    // Select the second item.
    items[1]!.$.checkbox.click();
    await microtasksFinished();
    assertDeepEquals(
        [false, true, false, true], getHistoryData().map(i => i.selected));
    assertDeepEquals([1, 3], Array.from(element.selectedItems).sort());

    // Shift-deselect to the last item.
    await shiftClick(items[3]!.$.checkbox);
    assertDeepEquals(
        [false, false, false, false], getHistoryData().map(i => i.selected));
    assertDeepEquals([], Array.from(element.selectedItems).sort());

    // Shift-select back to the third item.
    await shiftClick(items[2]!.$.checkbox);
    assertDeepEquals(
        [false, false, true, true], getHistoryData().map(i => i.selected));
    assertDeepEquals([2, 3], Array.from(element.selectedItems).sort());

    // Remove selected items.
    element.removeItemsByIndexForTesting(Array.from(element.selectedItems));
    await microtasksFinished();
    assertDeepEquals(
        ['https://www.google.com', 'https://www.example.com'],
        getHistoryData().map(i => i.title));
  });

  // See http://crbug.com/41390626.
  test('DisablingCtrlAOnSyncedTabsPage', async function() {
    await finishSetup(TEST_HISTORY_RESULTS);
    app.shadowRoot.querySelector('history-router')!.selectedPage = 'syncedTabs';
    await microtasksFinished();
    const field = toolbar.$.mainToolbar.getSearchField();
    field.blur();
    assertFalse(field.showingSearch);

    const modifier = isMac ? 'meta' : 'ctrl';
    pressAndReleaseKeyOn(document.body, 65, modifier, 'a');

    assertDeepEquals(
        [false, false, false, false], getHistoryData().map(i => i.selected));
  });

  test('SettingFirstAndLastItems', async function() {
    await finishSetup(TEST_HISTORY_RESULTS);
    const items = element.shadowRoot.querySelectorAll('history-item');
    assertTrue(items[0]!.isCardStart);
    assertTrue(items[0]!.isCardEnd);
    assertFalse(items[1]!.isCardEnd);
    assertFalse(items[2]!.isCardStart);
    assertTrue(items[2]!.isCardEnd);
    assertTrue(items[3]!.isCardStart);
    assertTrue(items[3]!.isCardEnd);
  });

  async function loadWithAdditionalResults() {
    await finishSetup(TEST_HISTORY_RESULTS);
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistoryContinuation', Promise.resolve({
      results: {info: createHistoryInfo(), value: ADDITIONAL_RESULTS},
    }));
    element.fire('query-history', true);
    await testProxy.handler.whenCalled('queryHistoryContinuation');
    return microtasksFinished();
  }

  test('UpdatingHistoryResults', async function() {
    await loadWithAdditionalResults();
    const items = element.shadowRoot.querySelectorAll('history-item');
    assertTrue(items[3]!.isCardStart);
    assertTrue(items[5]!.isCardEnd);

    assertTrue(items[6]!.isCardStart);
    assertTrue(items[6]!.isCardEnd);

    assertTrue(items[7]!.isCardStart);
    assertTrue(items[7]!.isCardEnd);
  });

  test('SessionBoundaries', async function() {
    await finishSetup([
      // A day with a single visit.
      createHistoryEntry('2016-03-15 10:00', 'https://www.google.com'),
      // A day with two visits more than 15 minutes apart.
      createHistoryEntry('2016-03-14 10:00', 'https://www.example.com'),
      createHistoryEntry('2016-03-14 9:00', 'https://www.google.com'),
      // A day with three visits in one session.
      createHistoryEntry('2016-03-13 10:05', 'https://en.wikipedia.org'),
      createHistoryEntry('2016-03-13 10:00', 'https://en.wikipedia.org'),
      createHistoryEntry('2016-03-13 9:50', 'https://www.youtube.com'),
    ]);
    const items = element.shadowRoot.querySelectorAll('history-item');
    assertTrue(items[0]!.isSessionStart);
    assertTrue(items[0]!.isSessionEnd);

    assertTrue(items[1]!.isSessionStart);
    assertTrue(items[1]!.isSessionEnd);
    assertTrue(items[2]!.isSessionStart);
    assertTrue(items[2]!.isSessionEnd);

    assertTrue(items[3]!.isSessionStart);
    assertFalse(items[3]!.isSessionEnd);
    assertFalse(items[4]!.isSessionStart);
    assertFalse(items[4]!.isSessionEnd);
    assertFalse(items[5]!.isSessionStart);
    assertTrue(items[5]!.isSessionEnd);

    // Deleting the first and the last visit of that session makes the visit
    // between them both the start and the end of the session.
    element.removeItemsByIndexForTesting([3, 5]);
    await microtasksFinished();
    const remainingItems = element.shadowRoot.querySelectorAll('history-item');
    assertEquals(4, remainingItems.length);
    assertTrue(remainingItems[3]!.isSessionStart);
    assertTrue(remainingItems[3]!.isSessionEnd);
  });

  test('SessionBoundariesInSearchResults', async function() {
    await finishSetup([
      createSearchEntry('2016-03-14 11:00', 'https://www.google.com'),
      createSearchEntry('2016-03-14 10:00', 'https://www.google.com'),
      createSearchEntry('2016-03-13 10:00', 'https://www.google.com'),
    ]);
    element.searchedTerm = 'Google';
    await microtasksFinished();
    const items = element.shadowRoot.querySelectorAll('history-item');
    // The results of a day form one session however far apart they are.
    assertTrue(items[0]!.isSessionStart);
    assertFalse(items[0]!.isSessionEnd);
    assertFalse(items[1]!.isSessionStart);
    assertTrue(items[1]!.isSessionEnd);
    assertTrue(items[2]!.isSessionStart);
    assertTrue(items[2]!.isSessionEnd);
  });

  test('DeletingMultipleItemsFromView', async function() {
    await loadWithAdditionalResults();
    element.removeItemsByIndexForTesting([2, 5, 7]);
    await microtasksFinished();
    const items = element.shadowRoot.querySelectorAll('history-item');

    const historyData = getHistoryData();
    assertEquals(historyData.length, 5);
    assertEquals(historyData[0]!.dateRelativeDay, '2016-03-15');
    assertEquals(historyData[2]!.dateRelativeDay, '2016-03-13');
    assertEquals(historyData[4]!.dateRelativeDay, '2016-03-11');

    // Checks that the first and last items have been reset correctly.
    assertTrue(items[2]!.isCardStart);
    assertTrue(items[3]!.isCardEnd);
    assertTrue(items[4]!.isCardStart);
    assertTrue(items[4]!.isCardEnd);
  });

  test('SearchResultsDisplayWithCorrectItemTitle', async function() {
    await finishSetup(
        [createHistoryEntry('2016-03-15', 'https://www.google.com')]);
    element.searchedTerm = 'Google';
    await microtasksFinished();
    const item = element.shadowRoot.querySelector('history-item')!;
    assertTrue(item.isCardStart);
    const heading =
        item.shadowRoot.querySelector<HTMLElement>(
                           '#date-accessed')!.textContent;
    const title = item.$.link;

    // Check that the card title displays the search term somewhere.
    const index = heading.indexOf('Google');
    assertTrue(index !== -1);

    // Check that the search term is bolded correctly in the
    // history-item.
    assertGT(title.children[1]!.innerHTML.indexOf('<b>google</b>'), -1);
  });

  test('CorrectElementDisplayedWithAndWithoutResults', async function() {
    await finishSetup([]);
    await microtasksFinished();
    assertFalse(element.$.noResults.hidden);
    assertNotEquals('', element.$.noResults.textContent.trim());
    assertTrue(element.$.infiniteList.hidden);

    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {info: createHistoryInfo(), value: TEST_HISTORY_RESULTS},
    }));
    element.fire('query-history', false);
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();
    assertTrue(element.$.noResults.hidden);
    assertFalse(element.$.infiniteList.hidden);
  });

  test('CorrectNoResultsMessageWhenFilteringDisabled', async function() {
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByActorEnabled: false,
      isBrowsingHistoryFilterByDeviceEnabled: false,
      isBrowsingHistoryFilterByTimePeriodEnabled: false,
      isBrowsingHistoryFilterByDomainEnabled: false,
    });
    await finishSetup([]);
    await microtasksFinished();
    assertFalse(element.$.noResults.hidden);
    assertEquals(
        loadTimeData.getString('noResults'),
        element.$.noResults.textContent.trim());

    // Setting a search query updates the empty-state message.
    element.searchedTerm = 'test query';
    await microtasksFinished();
    assertFalse(element.$.noResults.hidden);
    assertEquals(
        loadTimeData.getString('noSearchResults'),
        element.$.noResults.textContent.trim());

    // Clearing the search query restores the default empty-state message.
    element.searchedTerm = '';
    await microtasksFinished();
    assertFalse(element.$.noResults.hidden);
    assertEquals(
        loadTimeData.getString('noResults'),
        element.$.noResults.textContent.trim());
  });

  test('CorrectNoResultsMessageWhenFilteringEnabled', async function() {
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByActorEnabled: true,
      isBrowsingHistoryFilterByDeviceEnabled: true,
      isBrowsingHistoryFilterByTimePeriodEnabled: true,
      isBrowsingHistoryFilterByDomainEnabled: true,
    });
    await finishSetup([]);
    await microtasksFinished();
    assertFalse(element.$.noResults.hidden);
    assertEquals(
        loadTimeData.getString('noResults'),
        element.$.noResults.textContent.trim());

    interface ChangeQueryPayload {
      search: string;
      includeUserVisits: boolean;
      includeActorVisits: boolean;
      clientIds: string[];
      timePeriodOptionId: TimePeriodOptionId;
      domain: string;
    }

    async function applyQuery(
        {
          search = '',
          includeUserVisits = true,
          includeActorVisits = true,
          clientIds = [],
          timePeriodOptionId = TimePeriodOptionId.kAllTime,
          domain = '',
        }: Partial<ChangeQueryPayload>,
        expectedStringId: string) {
      testProxy.handler.resetResolver('queryHistory');
      testProxy.handler.setResultFor('queryHistory', Promise.resolve({
        results: {info: createHistoryInfo(search), value: []},
      }));
      app.fire('change-query', {
        search,
        includeUserVisits,
        includeActorVisits,
        clientIds,
        timePeriodOptionId,
        domain,
      });
      await testProxy.handler.whenCalled('queryHistory');
      await microtasksFinished();
      assertFalse(element.$.noResults.hidden);
      assertEquals(
          loadTimeData.getString(expectedStringId),
          element.$.noResults.textContent.trim());
    }

    // Filtering by search query alone.
    await applyQuery({search: 'test query'}, 'noMatchingResults');

    // Filtering by device alone.
    await applyQuery({clientIds: ['device_1']}, 'noMatchingResults');

    // Filtering by user visits alone.
    await applyQuery({includeActorVisits: false}, 'noMatchingResults');

    // Filtering by actor visits alone.
    await applyQuery({includeUserVisits: false}, 'noMatchingResults');

    // Filtering by time period alone when only time-period filtering is
    // enabled.
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByActorEnabled: false,
      isBrowsingHistoryFilterByDeviceEnabled: false,
      isBrowsingHistoryFilterByTimePeriodEnabled: true,
      isBrowsingHistoryFilterByDomainEnabled: false,
    });
    await applyQuery({}, 'noResults');
    await applyQuery(
        {timePeriodOptionId: TimePeriodOptionId.kYesterday},
        'noMatchingResults');

    // Filtering by domain alone when only domain filtering is enabled.
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByActorEnabled: false,
      isBrowsingHistoryFilterByDeviceEnabled: false,
      isBrowsingHistoryFilterByTimePeriodEnabled: false,
      isBrowsingHistoryFilterByDomainEnabled: true,
    });
    await applyQuery({}, 'noResults');
    await applyQuery({domain: 'example.com'}, 'noMatchingResults');

    // Resetting all filters and the search query restores the default
    // empty-state message.
    await applyQuery({}, 'noResults');
  });

  test('MoreFromThisSiteSendsAndSetsCorrectData', async function() {
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByDomainEnabled: false,
    });
    await finishSetup(TEST_HISTORY_RESULTS);
    let domainFilterSelectedFired = false;
    element.addEventListener('domain-filter-selected', () => {
      domainFilterSelectedFired = true;
    });
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {
        info: createHistoryInfo('www.google.com'),
        value: TEST_HISTORY_RESULTS,
      },
    }));
    const items = element.shadowRoot.querySelectorAll('history-item');
    items[0]!.$.menuButton.click();
    await microtasksFinished();
    element.$.sharedMenu.get();
    element.shadowRoot.querySelector<HTMLElement>('#menuMoreButton')!.click();
    await microtasksFinished();
    assertFalse(domainFilterSelectedFired);
    const query = await testProxy.handler.whenCalled('queryHistory');
    assertEquals('host:www.google.com', query[0]);
    assertEquals(
        'host:www.google.com',
        toolbar.$.mainToolbar.getSearchField().getValue());

    element.$.sharedMenu.get().close();
    items[0]!.$.menuButton.click();
    await microtasksFinished();
    assertTrue(element.shadowRoot.querySelector<HTMLElement>(
                                     '#menuMoreButton')!.hidden);

    element.$.sharedMenu.get().close();
    items[1]!.$.menuButton.click();
    await microtasksFinished();
    assertFalse(
        element.shadowRoot.querySelector<HTMLElement>(
                              '#menuMoreButton')!.hidden);
  });

  test('MoreFromThisSiteFiresDomainFilterSelected', async function() {
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByDomainEnabled: true,
    });
    await finishSetup(TEST_HISTORY_RESULTS);
    let listChangeQueryFired = false;
    element.addEventListener('change-query', () => {
      listChangeQueryFired = true;
    });

    const domainSelectedPromise =
        eventToPromise('domain-filter-selected', element);
    const items = element.shadowRoot.querySelectorAll('history-item');
    items[0]!.$.menuButton.click();
    await microtasksFinished();
    element.$.sharedMenu.get();
    element.shadowRoot.querySelector<HTMLElement>('#menuMoreButton')!.click();

    const event = await domainSelectedPromise;
    assertEquals('www.google.com', event.detail.domain);
    assertFalse(listChangeQueryFired);
    await microtasksFinished();

    element.$.sharedMenu.get().close();
    items[0]!.$.menuButton.click();
    await microtasksFinished();
    assertTrue(element.shadowRoot.querySelector<HTMLElement>(
                                     '#menuMoreButton')!.hidden);

    element.$.sharedMenu.get().close();
    items[1]!.$.menuButton.click();
    await microtasksFinished();
    assertFalse(
        element.shadowRoot.querySelector<HTMLElement>(
                              '#menuMoreButton')!.hidden);
  });

  test('ChangingSearchDeselectsItems', async function() {
    await finishSetup(
        [createHistoryEntry('2016-06-9', 'https://www.example.com')], true,
        'ex');
    const item = element.shadowRoot.querySelector('history-item')!;
    item.$.checkbox.click();
    await microtasksFinished();

    assertEquals(1, toolbar.count);
    app.shadowRoot.querySelector(
                      'history-query-manager')!.queryState.incremental = false;

    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {
        info: createHistoryInfo('ample'),
        value: [createHistoryEntry('2016-06-9', 'https://www.example.com')],
      },
    }));
    element.fire('query-history', false);
    await testProxy.handler.whenCalled('queryHistory');
    assertEquals(0, toolbar.count);
  });

  test('DeleteItemsEndToEnd', async function() {
    await loadWithAdditionalResults();

    const dialog = element.$.dialog.get();
    let items = element.shadowRoot.querySelectorAll('history-item');

    items[2]!.$.checkbox.click();
    items[5]!.$.checkbox.click();
    items[7]!.$.checkbox.click();
    await microtasksFinished();

    toolbar.deleteSelectedItems();
    await microtasksFinished();
    testProxy.handler.resetResolver('removeVisits');
    testProxy.handler.setResultFor('removeVisits', Promise.resolve());

    // Confirmation dialog should appear.
    assertTrue(dialog.open);
    element.shadowRoot.querySelector<HTMLElement>('.action-button')!.click();
    await microtasksFinished();

    const visits = await testProxy.handler.whenCalled('removeVisits');
    assertEquals(4, visits.length);

    const expectedResult1 = TEST_HISTORY_RESULTS[2]!;
    // The multiple timestamps for entry1 should be included in the deletion.
    assertEquals(expectedResult1.url, visits[0]!.url);
    assertEquals(3, visits[0]!.timestamps.length);
    assertEquals(
        expectedResult1.allTimestamps[expectedResult1.url]![0],
        visits[0]!.timestamps[0]);
    assertEquals(
        expectedResult1.allTimestamps[expectedResult1.url]![1],
        visits[0]!.timestamps[1]);
    assertEquals(
        expectedResult1.allTimestamps[expectedResult1.url]![2],
        visits[0]!.timestamps[2]);

    const expectedResult2 = ADDITIONAL_RESULTS[1]!;
    assertEquals(expectedResult2.url, visits[1]!.url);
    assertEquals(1, visits[1]!.timestamps.length);
    assertEquals(
        expectedResult2.allTimestamps[expectedResult2.url]![0],
        visits[1]!.timestamps[0]);

    // The other url from entry2 should be added as a separate url for deletion.
    const expectedUrl2 = 'https://www.youtube.com/search?q=foo';
    assertEquals(expectedUrl2, visits[2]!.url);
    assertEquals(1, visits[2]!.timestamps.length);
    assertEquals(
        expectedResult2.allTimestamps[expectedUrl2]![0],
        visits[2]!.timestamps[0]);

    const expectedResult3 = ADDITIONAL_RESULTS[3]!;
    assertEquals(expectedResult3.url, visits[3]!.url);
    assertEquals(1, visits[3]!.timestamps.length);
    assertEquals(
        expectedResult3.allTimestamps[expectedResult3.url]![0],
        visits[3]!.timestamps[0]);

    const historyData = getHistoryData();
    assertEquals(5, historyData.length);
    assertEquals(historyData[0]!.dateRelativeDay, '2016-03-15');
    assertEquals(historyData[2]!.dateRelativeDay, '2016-03-13');
    assertEquals(historyData[4]!.dateRelativeDay, '2016-03-11');
    assertFalse(dialog.open);

    // Ensure the UI is correctly updated.
    items = element.shadowRoot.querySelectorAll('history-item');

    assertEquals('https://www.google.com', items[0]!.item?.title);
    assertEquals('https://www.example.com', items[1]!.item?.title);
    assertEquals('https://en.wikipedia.org', items[2]!.item?.title);
    assertEquals('https://en.wikipedia.org', items[3]!.item?.title);
    assertEquals('https://www.google.com', items[4]!.item?.title);
  });

  test('DeleteViaMenuButton', async function() {
    await finishSetup(TEST_HISTORY_RESULTS);
    const items = element.shadowRoot.querySelectorAll('history-item');
    items[1]!.$.checkbox.click();
    items[3]!.$.checkbox.click();
    await microtasksFinished();

    items[1]!.$.menuButton.click();
    await microtasksFinished();

    testProxy.handler.setResultFor(
        'removeVisits', Promise.resolve([TEST_HISTORY_RESULTS[1]]));

    element.$.sharedMenu.get();
    element.shadowRoot.querySelector<HTMLElement>('#menuRemoveButton')!.click();
    await microtasksFinished();

    const visits = await testProxy.handler.whenCalled('removeVisits');
    assertEquals(1, visits.length);
    assertEquals(TEST_HISTORY_RESULTS[1]!.url, visits[0]!.url);
    assertEquals(
        TEST_HISTORY_RESULTS[1]!
            .allTimestamps[TEST_HISTORY_RESULTS[1]!.url]![0],
        visits[0]!.timestamps[0]);
    assertDeepEquals(
        [
          'https://www.google.com',
          'https://www.google.com',
          'https://en.wikipedia.org',
        ],
        getHistoryData().map(item => item.title));

    // Deletion should deselect all.
    assertDeepEquals(
        [false, false, false],
        Array.from(items).slice(0, 3).map(i => i.selected));
  });

  test('ReviewGeminiActivityViaMenuButton', async function() {
    loadTimeData.overrideValues({
      myActivityGeminiAppsUrl: 'https://myactivity.google.com/product/gemini',
      isCriticalActionsEnabled: true,
      isGlicEnabled: true,
    });
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = true;
    await finishSetup([historyEntry]);

    const item = element.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    item.$.menuButton.click();
    await microtasksFinished();

    element.$.sharedMenu.get();
    const reviewButton = element.shadowRoot.querySelector<HTMLElement>(
        '#menuReviewGeminiActivityButton');
    assertTrue(!!reviewButton);
    assertFalse(reviewButton.hidden);

    const hr = element.shadowRoot.querySelector<HTMLElement>('#sharedMenu .hr');
    assertTrue(!!hr);
    assertFalse(hr.hidden);

    reviewButton.click();
    await microtasksFinished();

    const [url] = await testProxy.handler.whenCalled('navigateToUrl');
    assertEquals('https://myactivity.google.com/product/gemini', url);
  });

  test(
      'ReviewGeminiActivityHiddenWhenGlicDisabled',
      async function() {
        loadTimeData.overrideValues({
          myActivityGeminiAppsUrl:
              'https://myactivity.google.com/product/gemini',
          isCriticalActionsEnabled: true,
          isCriticalActionsChatLinkoutsEnabled: false,
          isGlicEnabled: false,
        });
        const historyEntry =
            createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
        historyEntry.isActorVisit = true;
        await finishSetup([historyEntry]);

        const item = element.shadowRoot.querySelector('history-item');
        assertTrue(!!item);
        item.$.menuButton.click();
        await microtasksFinished();

        element.$.sharedMenu.get();
        const reviewButton = element.shadowRoot.querySelector<HTMLElement>(
            '#menuReviewGeminiActivityButton');
        assertTrue(!!reviewButton);
        assertTrue(reviewButton.hidden);

        const hr = element.shadowRoot.querySelector<HTMLElement>('.hr');
        assertTrue(!!hr);
        assertTrue(hr.hidden);
      });

  test(
      'ReviewGeminiActivityHiddenWhenCriticalActionsDisabled',
      async function() {
        loadTimeData.overrideValues({
          myActivityGeminiAppsUrl:
              'https://myactivity.google.com/product/gemini',
          isCriticalActionsEnabled: false,
          isGlicEnabled: true,
        });
        const historyEntry =
            createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
        historyEntry.isActorVisit = true;
        await finishSetup([historyEntry]);

        const item = element.shadowRoot.querySelector('history-item');
        assertTrue(!!item);
        item.$.menuButton.click();
        await microtasksFinished();

        element.$.sharedMenu.get();
        const reviewButton = element.shadowRoot.querySelector<HTMLElement>(
            '#menuReviewGeminiActivityButton');
        assertTrue(!!reviewButton);
        assertTrue(reviewButton.hidden);

        const hr = element.shadowRoot.querySelector<HTMLElement>('.hr');
        assertTrue(!!hr);
        assertTrue(hr.hidden);
      });

  test('ReviewGeminiActivityHiddenForNonActorVisit', async function() {
    loadTimeData.overrideValues({
      myActivityGeminiAppsUrl: 'https://myactivity.google.com/product/gemini',
      isCriticalActionsEnabled: true,
      isGlicEnabled: true,
    });
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = false;
    await finishSetup([historyEntry]);

    const item = element.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    item.$.menuButton.click();
    await microtasksFinished();

    element.$.sharedMenu.get();
    const reviewButton = element.shadowRoot.querySelector<HTMLElement>(
        '#menuReviewGeminiActivityButton');
    assertTrue(!!reviewButton);
    assertTrue(reviewButton.hidden);

    const hr = element.shadowRoot.querySelector<HTMLElement>('#sharedMenu .hr');
    assertTrue(!!hr);
    assertTrue(hr.hidden);
  });

  test(
      'ReviewGeminiActivityShownForNonActorVisitsWithCriticalActions',
      async function() {
        loadTimeData.overrideValues({
          myActivityGeminiAppsUrl:
              'https://myactivity.google.com/product/gemini',
          isCriticalActionsEnabled: true,
          isCriticalActionsChatLinkoutsEnabled: false,
          isGlicEnabled: true,
        });
        const historyEntry =
            createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
        historyEntry.isActorVisit = false;
        historyEntry.criticalActions = [
          {
            id: 'action-123',
            label: 'Password filled',
            tooltip: 'Saved passwords',
            serviceLinkoutUrl: 'chrome://password-manager',
            actionType: CriticalActionType.kCredentialAccess,
            canOpenChat: false,
            visitTime: new Date('2016-03-16T10:00:00'),
            isFirstInVisit: true,
          },
        ];
        await finishSetup([historyEntry]);

        const item = element.shadowRoot.querySelector('history-item');
        assertTrue(!!item);
        item.$.menuButton.click();
        await microtasksFinished();

        element.$.sharedMenu.get();
        const reviewButton = element.shadowRoot.querySelector<HTMLElement>(
            '#menuReviewGeminiActivityButton');
        assertTrue(!!reviewButton);
        assertFalse(reviewButton.hidden);

        const hr = element.shadowRoot.querySelector<HTMLElement>('.hr');
        assertTrue(!!hr);
        assertFalse(hr.hidden);

        reviewButton.click();
        await microtasksFinished();

        const [url] = await testProxy.handler.whenCalled('navigateToUrl');
        assertEquals('https://myactivity.google.com/product/gemini', url);
      });

  test('GoToGeminiChatViaMenuButton', async function() {
    loadTimeData.overrideValues({
      isCriticalActionsEnabled: true,
      isCriticalActionsChatLinkoutsEnabled: true,
    });
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = true;
    historyEntry.chatLinkoutActionId = 'action-123';
    historyEntry.criticalActions = [
      {
        id: 'action-123',
        label: 'Downloaded item',
        tooltip: 'Downloads',
        serviceLinkoutUrl: 'chrome://downloads',
        actionType: CriticalActionType.kDownload,
        canOpenChat: true,
        visitTime: new Date('2016-03-16T10:00:00'),
        isFirstInVisit: true,
      },
    ];
    await finishSetup([historyEntry]);

    const item = element.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    item.$.menuButton.click();
    await microtasksFinished();

    element.$.sharedMenu.get();
    const goToGeminiChatButton = element.shadowRoot.querySelector<HTMLElement>(
        '#menuGoToGeminiChatButton');
    assertTrue(!!goToGeminiChatButton);
    assertFalse(goToGeminiChatButton.hidden);

    const reviewButton = element.shadowRoot.querySelector<HTMLElement>(
        '#menuReviewGeminiActivityButton');
    assertTrue(!!reviewButton);
    assertTrue(reviewButton.hidden);

    const hr = element.shadowRoot.querySelector<HTMLElement>('.hr');
    assertTrue(!!hr);
    assertFalse(hr.hidden);

    goToGeminiChatButton.click();
    await microtasksFinished();

    const [actionId, source] =
        await testProxy.handler.whenCalled('openCriticalActionConversation');
    assertEquals('action-123', actionId);
    assertEquals(OpenConversationSource.kEntryMenu, source);
    assertFalse(element.$.errorToast.open);
  });

  test('GoToGeminiChatShowsErrorToastOnFailure', async function() {
    loadTimeData.overrideValues({
      isCriticalActionsEnabled: true,
      isCriticalActionsChatLinkoutsEnabled: true,
    });
    testProxy.handler.setResultFor(
        'openCriticalActionConversation', Promise.resolve({
          result: OpenConversationResult.kErrorInternal,
        }));
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = true;
    historyEntry.chatLinkoutActionId = 'action-123';
    historyEntry.criticalActions = [
      {
        id: 'action-123',
        label: 'Downloaded item',
        tooltip: 'Downloads',
        serviceLinkoutUrl: 'chrome://downloads',
        actionType: CriticalActionType.kDownload,
        canOpenChat: true,
        visitTime: new Date('2016-03-16T10:00:00'),
        isFirstInVisit: true,
      },
    ];
    await finishSetup([historyEntry]);

    const item = element.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    item.$.menuButton.click();
    await microtasksFinished();

    element.$.sharedMenu.get();
    const goToGeminiChatButton = element.shadowRoot.querySelector<HTMLElement>(
        '#menuGoToGeminiChatButton');
    assertTrue(!!goToGeminiChatButton);
    assertFalse(goToGeminiChatButton.hidden);

    assertFalse(element.$.errorToast.open);
    goToGeminiChatButton.click();
    await microtasksFinished();

    const [actionId, source] =
        await testProxy.handler.whenCalled('openCriticalActionConversation');
    assertEquals('action-123', actionId);
    assertEquals(OpenConversationSource.kEntryMenu, source);
    assertTrue(element.$.errorToast.open);
  });

  test('GoToGeminiChatShowsErrorToastOnRejection', async function() {
    loadTimeData.overrideValues({
      isCriticalActionsEnabled: true,
      isCriticalActionsChatLinkoutsEnabled: true,
    });
    testProxy.handler.setResultMapperFor(
        'openCriticalActionConversation',
        () => Promise.reject(new Error('handler disconnected')));
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = true;
    historyEntry.chatLinkoutActionId = 'action-123';
    historyEntry.criticalActions = [
      {
        id: 'action-123',
        label: 'Downloaded item',
        tooltip: 'Downloads',
        serviceLinkoutUrl: 'chrome://downloads',
        actionType: CriticalActionType.kDownload,
        canOpenChat: true,
        visitTime: new Date('2016-03-16T10:00:00'),
        isFirstInVisit: true,
      },
    ];
    await finishSetup([historyEntry]);

    const item = element.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    item.$.menuButton.click();
    await microtasksFinished();

    element.$.sharedMenu.get();
    const goToGeminiChatButton = element.shadowRoot.querySelector<HTMLElement>(
        '#menuGoToGeminiChatButton');
    assertTrue(!!goToGeminiChatButton);
    assertFalse(goToGeminiChatButton.hidden);

    assertFalse(element.$.errorToast.open);
    goToGeminiChatButton.click();
    await microtasksFinished();

    const [actionId, source] =
        await testProxy.handler.whenCalled('openCriticalActionConversation');
    assertEquals('action-123', actionId);
    assertEquals(OpenConversationSource.kEntryMenu, source);
    assertTrue(element.$.errorToast.open);
  });

  test('GoToGeminiChatHiddenWithoutChatLinkoutActionId', async function() {
    loadTimeData.overrideValues({
      isCriticalActionsEnabled: true,
      isCriticalActionsChatLinkoutsEnabled: true,
    });
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = true;
    historyEntry.chatLinkoutActionId = '';
    historyEntry.criticalActions = [
      {
        id: 'action-without-conv',
        label: 'Downloaded item',
        tooltip: 'Downloads',
        serviceLinkoutUrl: 'chrome://downloads',
        actionType: CriticalActionType.kDownload,
        canOpenChat: false,
        visitTime: new Date('2016-03-16T10:00:00'),
        isFirstInVisit: true,
      },
    ];
    await finishSetup([historyEntry]);

    const item = element.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    item.$.menuButton.click();
    await microtasksFinished();

    element.$.sharedMenu.get();
    const goToGeminiChatButton = element.shadowRoot.querySelector<HTMLElement>(
        '#menuGoToGeminiChatButton');
    assertTrue(!!goToGeminiChatButton);
    assertTrue(goToGeminiChatButton.hidden);

    const hr = element.shadowRoot.querySelector<HTMLElement>('.hr');
    assertTrue(!!hr);
    assertTrue(hr.hidden);
  });

  test('GoToGeminiChatHiddenWhenChatLinkoutsDisabled', async function() {
    loadTimeData.overrideValues({
      isCriticalActionsEnabled: true,
      isCriticalActionsChatLinkoutsEnabled: false,
      isGlicEnabled: true,
      myActivityGeminiAppsUrl: 'https://myactivity.google.com/product/gemini',
    });
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = true;
    historyEntry.chatLinkoutActionId = 'action-123';
    historyEntry.criticalActions = [
      {
        id: 'action-123',
        label: 'Downloaded item',
        tooltip: 'Downloads',
        serviceLinkoutUrl: 'chrome://downloads',
        actionType: CriticalActionType.kDownload,
        canOpenChat: true,
        visitTime: new Date('2016-03-16T10:00:00'),
        isFirstInVisit: true,
      },
    ];
    await finishSetup([historyEntry]);

    const item = element.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    item.$.menuButton.click();
    await microtasksFinished();

    element.$.sharedMenu.get();
    const goToGeminiChatButton = element.shadowRoot.querySelector<HTMLElement>(
        '#menuGoToGeminiChatButton');
    assertTrue(!!goToGeminiChatButton);
    assertTrue(goToGeminiChatButton.hidden);

    const reviewButton = element.shadowRoot.querySelector<HTMLElement>(
        '#menuReviewGeminiActivityButton');
    assertTrue(!!reviewButton);
    assertFalse(reviewButton.hidden);
  });

  test('GoToGeminiChatShownForNonActorVisitsWithCriticalActions', async function() {
    loadTimeData.overrideValues({
      isCriticalActionsEnabled: true,
      isCriticalActionsChatLinkoutsEnabled: true,
    });
    testProxy.handler.setResultFor(
        'openCriticalActionConversation', Promise.resolve({
          result: OpenConversationResult.kSuccess,
        }));
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = false;
    historyEntry.chatLinkoutActionId = 'action-123';
    historyEntry.criticalActions = [
      {
        id: 'action-123',
        label: 'Password filled',
        tooltip: 'Saved passwords',
        serviceLinkoutUrl: 'chrome://password-manager',
        actionType: CriticalActionType.kCredentialAccess,
        canOpenChat: true,
        visitTime: new Date('2016-03-16T10:00:00'),
        isFirstInVisit: true,
      },
    ];
    await finishSetup([historyEntry]);

    const item = element.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    item.$.menuButton.click();
    await microtasksFinished();

    element.$.sharedMenu.get();
    const goToGeminiChatButton = element.shadowRoot.querySelector<HTMLElement>(
        '#menuGoToGeminiChatButton');
    assertTrue(!!goToGeminiChatButton);
    assertFalse(goToGeminiChatButton.hidden);

    goToGeminiChatButton.click();
    await microtasksFinished();

    const [actionId, source] =
        await testProxy.handler.whenCalled('openCriticalActionConversation');
    assertEquals('action-123', actionId);
    assertEquals(OpenConversationSource.kEntryMenu, source);
    assertFalse(element.$.errorToast.open);
  });

  // Enables critical actions with action-level chat linkouts. Returns a
  // function that restores the overridden loadTimeData values.
  function enableActionLevelChatLinkouts(): () => void {
    const previousValues = {
      isCriticalActionsEnabled:
          loadTimeData.getBoolean('isCriticalActionsEnabled'),
      isCriticalActionsChatLinkoutsEnabled:
          loadTimeData.getBoolean('isCriticalActionsChatLinkoutsEnabled'),
      isCriticalActionsActionLevelChatLinkoutsEnabled: loadTimeData.getBoolean(
          'isCriticalActionsActionLevelChatLinkoutsEnabled'),
    };
    loadTimeData.overrideValues({
      isCriticalActionsEnabled: true,
      isCriticalActionsChatLinkoutsEnabled: true,
      isCriticalActionsActionLevelChatLinkoutsEnabled: true,
    });
    return () => loadTimeData.overrideValues(previousValues);
  }

  test(
      'GoToGeminiChatHiddenWhenActionLevelChatLinkoutsEnabled',
      async function() {
        const restoreFlags = enableActionLevelChatLinkouts();
        try {
          const historyEntry =
              createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
          historyEntry.isActorVisit = true;
          historyEntry.chatLinkoutActionId = 'action-123';
          historyEntry.criticalActions = [
            {
              id: 'action-123',
              label: 'Downloaded item',
              tooltip: 'Downloads',
              serviceLinkoutUrl: 'chrome://downloads',
              actionType: CriticalActionType.kDownload,
              canOpenChat: true,
              visitTime: new Date('2016-03-16T10:00:00'),
              isFirstInVisit: true,
            },
          ];
          await finishSetup([historyEntry]);

          const item = element.shadowRoot.querySelector('history-item');
          assertTrue(!!item);
          item.$.menuButton.click();
          await microtasksFinished();

          element.$.sharedMenu.get();
          const goToGeminiChatButton =
              element.shadowRoot.querySelector<HTMLElement>(
                  '#menuGoToGeminiChatButton');
          assertTrue(!!goToGeminiChatButton);
          assertTrue(goToGeminiChatButton.hidden);

          const reviewButton = element.shadowRoot.querySelector<HTMLElement>(
              '#menuReviewGeminiActivityButton');
          assertTrue(!!reviewButton);
          assertTrue(reviewButton.hidden);

          const hr = element.shadowRoot.querySelector<HTMLElement>('.hr');
          assertTrue(!!hr);
          assertTrue(hr.hidden);
        } finally {
          restoreFlags();
        }
      });

  test('OpenCriticalActionChatFromRow', async function() {
    const restoreFlags = enableActionLevelChatLinkouts();
    try {
      const historyEntry =
          createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
      historyEntry.isActorVisit = true;
      historyEntry.criticalActions = [
        {
          id: 'action-456',
          label: 'Contact info filled',
          tooltip: 'Go to contact info',
          serviceLinkoutUrl: 'chrome://settings/addresses',
          actionType: CriticalActionType.kFormFill,
          canOpenChat: true,
          visitTime: new Date('2016-03-16T10:00:00'),
          isFirstInVisit: true,
        },
      ];
      await finishSetup([historyEntry]);

      const item = element.shadowRoot.querySelector('history-item');
      assertTrue(!!item);
      const expandButton =
          item.shadowRoot.querySelector<HTMLElement>('#expand-button');
      assertTrue(!!expandButton);
      expandButton.click();
      await microtasksFinished();

      const openChatButton = item.shadowRoot.querySelector<HTMLElement>(
          '.critical-action-chat-linkout-button');
      assertTrue(!!openChatButton);
      openChatButton.click();
      await microtasksFinished();

      const [actionId, source] =
          await testProxy.handler.whenCalled('openCriticalActionConversation');
      assertEquals('action-456', actionId);
      assertEquals(OpenConversationSource.kCriticalActionRow, source);
      assertFalse(element.$.errorToast.open);
    } finally {
      restoreFlags();
    }
  });

  test('OpenCriticalActionChatShowsErrorToastOnFailure', async function() {
    const restoreFlags = enableActionLevelChatLinkouts();
    testProxy.handler.setResultFor(
        'openCriticalActionConversation', Promise.resolve({
          result: OpenConversationResult.kErrorInternal,
        }));
    try {
      const historyEntry =
          createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
      historyEntry.isActorVisit = true;
      historyEntry.criticalActions = [
        {
          id: 'action-789',
          label: 'Contact info filled',
          tooltip: 'Go to contact info',
          serviceLinkoutUrl: 'chrome://settings/addresses',
          actionType: CriticalActionType.kFormFill,
          canOpenChat: true,
          visitTime: new Date('2016-03-16T10:00:00'),
          isFirstInVisit: true,
        },
      ];
      await finishSetup([historyEntry]);

      const item = element.shadowRoot.querySelector('history-item');
      assertTrue(!!item);
      item.shadowRoot.querySelector<HTMLElement>('#expand-button')!.click();
      await microtasksFinished();

      assertFalse(element.$.errorToast.open);
      item.shadowRoot
          .querySelector<HTMLElement>(
              '.critical-action-chat-linkout-button')!.click();
      await microtasksFinished();

      const [actionId, source] =
          await testProxy.handler.whenCalled('openCriticalActionConversation');
      assertEquals('action-789', actionId);
      assertEquals(OpenConversationSource.kCriticalActionRow, source);
      assertTrue(element.$.errorToast.open);
    } finally {
      restoreFlags();
    }
  });

  test('OpenCriticalActionChatShowsErrorToastOnRejection', async function() {
    const restoreFlags = enableActionLevelChatLinkouts();
    // The Mojo call rejects when the page handler is disconnected. Create the
    // rejection lazily so it isn't reported as unhandled before the call.
    testProxy.handler.setResultMapperFor(
        'openCriticalActionConversation',
        () => Promise.reject(new Error('handler disconnected')));
    try {
      const historyEntry =
          createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
      historyEntry.isActorVisit = true;
      historyEntry.criticalActions = [
        {
          id: 'action-790',
          label: 'Contact info filled',
          tooltip: 'Go to contact info',
          serviceLinkoutUrl: 'chrome://settings/addresses',
          actionType: CriticalActionType.kFormFill,
          canOpenChat: true,
          visitTime: new Date('2016-03-16T10:00:00'),
          isFirstInVisit: true,
        },
      ];
      await finishSetup([historyEntry]);

      const item = element.shadowRoot.querySelector('history-item');
      assertTrue(!!item);
      item.shadowRoot.querySelector<HTMLElement>('#expand-button')!.click();
      await microtasksFinished();

      assertFalse(element.$.errorToast.open);
      item.shadowRoot
          .querySelector<HTMLElement>(
              '.critical-action-chat-linkout-button')!.click();
      await testProxy.handler.whenCalled('openCriticalActionConversation');
      await microtasksFinished();

      assertTrue(element.$.errorToast.open);
    } finally {
      restoreFlags();
    }
  });

  test('DeleteDisabledWhilePending', async function() {
    let items: NodeListOf<HistoryItemElement>;
    await finishSetup(TEST_HISTORY_RESULTS);

    const delayedRemove = new PromiseResolver();
    testProxy.handler.setResultFor('removeVisits', delayedRemove.promise);

    element.$.infiniteList.fillCurrentViewport();
    await microtasksFinished();

    items = element.shadowRoot.querySelectorAll('history-item');
    assertEquals(TEST_HISTORY_RESULTS.length, items.length);

    // Select 2 items.
    items[1]!.$.checkbox.click();
    items[2]!.$.checkbox.click();
    await microtasksFinished();

    // Delete one of the items using its own remove button.
    items[1]!.$.menuButton.click();
    element.$.sharedMenu.get();
    element.shadowRoot.querySelector<HTMLElement>('#menuRemoveButton')!.click();
    await microtasksFinished();

    const visits = await testProxy.handler.whenCalled('removeVisits');
    assertEquals(1, visits.length);
    assertEquals(TEST_HISTORY_RESULTS[1]!.url, visits[0]!.url);
    assertEquals(
        TEST_HISTORY_RESULTS[1]!
            .allTimestamps[TEST_HISTORY_RESULTS[1]!.url]![0],
        visits[0]!.timestamps[0]);

    // Deletion is still happening. Verify that menu button and toolbar
    // are disabled.
    assertTrue(
        element.shadowRoot
            .querySelector<HTMLButtonElement>('#menuRemoveButton')!.disabled);
    assertEquals(2, toolbar.count);
    assertTrue(toolbar.shadowRoot.querySelector('cr-toolbar-selection-overlay')!
                   .querySelector('cr-button')!.disabled);

    // Key event should be ignored.
    assertEquals(1, testProxy.handler.getCallCount('removeVisits'));
    pressAndReleaseKeyOn(document.body, 46, [], 'Delete');
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('removeVisits'));

    delayedRemove.resolve({});
    await microtasksFinished();

    // Reselect some items.
    items = element.shadowRoot.querySelectorAll('history-item');
    assertEquals(TEST_HISTORY_RESULTS.length - 1, items.length);
    items[1]!.$.checkbox.click();
    items[2]!.$.checkbox.click();
    await microtasksFinished();

    // Check that delete option is re-enabled.
    assertEquals(2, toolbar.count);
    assertFalse(
        toolbar.shadowRoot.querySelector('cr-toolbar-selection-overlay')!
            .querySelector('cr-button')!.disabled);

    // Menu button should also be re-enabled.
    items[1]!.$.menuButton.click();
    element.$.sharedMenu.get();
    assertFalse(
        element.shadowRoot
            .querySelector<HTMLButtonElement>('#menuRemoveButton')!.disabled);
  });

  test('DeletingItemsUsingShortcuts', async function() {
    await finishSetup(TEST_HISTORY_RESULTS);
    const dialog = element.$.dialog.get();
    const items = element.shadowRoot.querySelectorAll('history-item');

    // Dialog should not appear when there is no item selected.
    pressAndReleaseKeyOn(document.body, 46, [], 'Delete');
    await microtasksFinished();
    assertFalse(dialog.open);

    items[1]!.$.checkbox.click();
    items[2]!.$.checkbox.click();

    await Promise.all([
      items[1]!.$.checkbox.updateComplete,
      items[2]!.$.checkbox.updateComplete,
    ]);

    assertEquals(2, toolbar.count);
    testProxy.handler.setResultFor(
        'removeVisits',
        Promise.resolve([TEST_HISTORY_RESULTS[1], TEST_HISTORY_RESULTS[2]]));
    pressAndReleaseKeyOn(document.body, 46, [], 'Delete');
    await microtasksFinished();
    assertTrue(dialog.open);
    element.shadowRoot.querySelector<HTMLElement>('.cancel-button')!.click();
    assertFalse(dialog.open);

    pressAndReleaseKeyOn(document.body, 8, [], 'Backspace');
    await microtasksFinished();
    assertTrue(dialog.open);
    element.shadowRoot.querySelector<HTMLElement>('.action-button')!.click();
    const toRemove = await testProxy.handler.whenCalled('removeVisits');
    assertEquals('https://www.example.com', toRemove[0].url);
    assertEquals('https://www.google.com', toRemove[1].url);
    assertEquals(Date.parse('2016-03-14 10:00 UTC'), toRemove[0].timestamps[0]);
    assertEquals(Date.parse('2016-03-14 9:00 UTC'), toRemove[1].timestamps[0]);
  });

  test('DeleteDialogClosedOnBackNavigation', async function() {
    // Ensure that state changes are always mirrored to the URL.
    await finishSetup([]);
    testProxy.handler.resetResolver('queryHistory');
    CrRouter.getInstance().setDwellTime(0);

    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {
        info: createHistoryInfo('something else'),
        value: TEST_HISTORY_RESULTS,
      },
    }));

    // Navigate from chrome://history/ to
    // chrome://history/?q=something else.
    app.fire('change-query', {search: 'something else'});
    await testProxy.handler.whenCalled('queryHistory');
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistoryContinuation', Promise.resolve({
      results: {
        info: createHistoryInfo('something else'),
        value: ADDITIONAL_RESULTS,
      },
    }));
    element.fire('query-history', true);
    await testProxy.handler.whenCalled('queryHistoryContinuation');
    await eventToPromise('items-rendered', element.$.infiniteList);
    const items = element.shadowRoot.querySelectorAll('history-item');
    items[2]!.$.checkbox.click();
    await microtasksFinished();
    toolbar.deleteSelectedItems();
    await microtasksFinished();
    // Confirmation dialog should appear.
    assertTrue(element.$.dialog.getIfExists()!.open);
    // Navigate back to chrome://history.
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {
        info: createHistoryInfo('something else'),
        value: TEST_HISTORY_RESULTS,
      },
    }));
    window.history.back();

    await waitForEvent(window, 'popstate');
    await microtasksFinished();
    assertFalse(element.$.dialog.getIfExists()!.open);
  });

  test('ClickingFileUrlSendsMessageToChrome', async function() {
    const fileURL = 'file:///home/myfile';
    await finishSetup([createHistoryEntry('2016-03-15', fileURL)]);
    const items = element.shadowRoot.querySelectorAll('history-item');
    items[0]!.$.link.click();
    const [url] = await testProxy.handler.whenCalled('navigateToUrl');
    assertEquals(fileURL, url);
  });

  test('DeleteHistoryResultsInQueryHistoryEvent', async function() {
    await finishSetup(TEST_HISTORY_RESULTS);
    testProxy.handler.resetResolver('queryHistory');
    webUIListenerCallback('history-deleted');
    const items = element.shadowRoot.querySelectorAll('history-item');
    items[2]!.$.checkbox.click();
    items[3]!.$.checkbox.click();
    await microtasksFinished();

    testProxy.handler.resetResolver('queryHistory');
    webUIListenerCallback('history-deleted');
    await microtasksFinished();
    assertEquals(0, testProxy.handler.getCallCount('queryHistory'));
  });

  test('SetsScrollTarget', async () => {
    await finishSetup(TEST_HISTORY_RESULTS);
    assertEquals(
        app.getScrollTargetForTesting(), element.$.infiniteList.scrollTarget);
  });

  test('SetsScrollOffset', async () => {
    await finishSetup(TEST_HISTORY_RESULTS);
    element.scrollOffset = 123;
    await microtasksFinished();
    assertEquals(123, element.$.infiniteList.scrollOffset);
  });

  test('AnnouncesExactMatches', async () => {
    await finishSetup([]);
    async function getMessagesForResults(
        term: string, results: HistoryEntry[]) {
      const a11yMessagesEventPromise =
          eventToPromise<CrA11yAnnouncerMessagesSentEvent>(
              'cr-a11y-announcer-messages-sent', document.body);
      element.queryState.incremental = false;
      element.historyResult({finished: true, term}, results);
      return (await a11yMessagesEventPromise).detail.messages[0];
    }

    const singleResultMessage =
        await getMessagesForResults('some query', [TEST_HISTORY_RESULTS[0]!]);
    assertEquals(
        'Found 1 search result for \'some query\'', singleResultMessage);

    const multipleResultsMessage =
        await getMessagesForResults('new query', TEST_HISTORY_RESULTS);
    assertEquals(
        'Found 4 search results for \'new query\'', multipleResultsMessage);
  });

  test('ScrollingLoadsMore', async () => {
    // Simulate a shorter window to make this easier.
    document.body.style.maxHeight = '300px';
    document.body.style.height = '300px';
    await finishSetup([], /*finished=*/ false);
    assertTrue(!!app.getScrollTargetForTesting());

    // Add enough items to allow at least 600px of scrolling under the view.
    const itemSize = 36;
    const heightNeededToScroll =
        app.getScrollTargetForTesting().offsetHeight + 600;
    const itemsNeeded = Math.ceil(heightNeededToScroll / itemSize);

    const results = [];
    for (let i = 0; i < itemsNeeded; i++) {
      results.push(createHistoryEntry('2016-03-15', 'https://www.google.com'));
    }
    // TODO(crbug.com/509908129): Use static CSS file to remove side effect.
    // Because finishSetup is being called a second time, the history-app is
    // going to get reconnected. First, clear out the document body to mitigate
    // side effects, such as addition of the color theme CSS file.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    await finishSetup(results, /*finished=*/ false);
    // Wait two animation frames so the first frame's rendering lifecycle
    // unlocks cr-lazy-list's content-visibility: auto chunk from
    // contain-intrinsic-size, and the second frame observes the settled
    // scrollHeight before scrolling.
    await new Promise(
        resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    testProxy.handler.reset();
    // Set up more results before scrolling so any unexpected continuation call
    // resolves cleanly and fails the call-count assertion below.
    testProxy.handler.setResultFor('queryHistoryContinuation', Promise.resolve({
      results: {
        info: {finished: false, term: ''},
        value: [
          createHistoryEntry('2013-02-13 10:00', 'https://en.wikipedia.org'),
          createHistoryEntry('2013-02-13 9:50', 'https://www.youtube.com'),
          createHistoryEntry('2013-02-11', 'https://www.google.com'),
          createHistoryEntry('2013-02-10', 'https://www.example.com'),
        ],
      },
    }));
    // Make scroll debounce shorter to shorten some wait times below.
    element.setScrollDebounceForTest(1);

    // Scroll to just under the threshold to make sure more results don't load.
    scrollToDistanceFromBottom(510);
    // Wait for the scroll observer to trigger.
    await eventToPromise('scroll-timeout-for-test', element);
    assertEquals(0, testProxy.handler.getCallCount('queryHistoryContinuation'));

    // Scroll to within 500px of the scroll height. More results should be
    // requested.
    scrollToDistanceFromBottom(400);
    await testProxy.handler.whenCalled('queryHistoryContinuation');
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryHistoryContinuation'));
    testProxy.handler.reset();

    // Should not respond to scroll when inactive.
    element.isActive = false;
    scrollToDistanceFromBottom(400);
    // Wait longer than scroll debounce.
    await new Promise(resolve => setTimeout(resolve, 10));
    assertEquals(0, testProxy.handler.getCallCount('queryHistoryContinuation'));
  });

  test('ResizingLoadsMore', async () => {
    // Simulate a shorter window to make this easier.
    document.body.style.maxHeight = '300px';
    document.body.style.height = '300px';
    // Enough items to scroll in the short window, so no results are loaded
    // until the window is resized.
    const results = [];
    for (let i = 0; i < 10; i++) {
      results.push(createHistoryEntry('2016-03-15', 'https://www.google.com'));
    }
    await finishSetup(results, /*finished=*/ false);
    testProxy.handler.reset();

    // Set up more results. Report them as finished so that the taller window
    // doesn't keep requesting more.
    testProxy.handler.setResultFor('queryHistoryContinuation', Promise.resolve({
      results: {
        info: {finished: true, term: ''},
        value: [
          createHistoryEntry('2013-02-13 10:00', 'https://en.wikipedia.org'),
        ],
      },
    }));

    // Simulate resizing the window. More results should be loaded.
    document.body.style.maxHeight = '800px';
    document.body.style.height = '800px';
    await testProxy.handler.whenCalled('queryHistoryContinuation');
    assertEquals(1, testProxy.handler.getCallCount('queryHistoryContinuation'));
  });

  test('LoadsMoreResultsWithoutScrollingWhenListIsShort', async () => {
    // If the loaded results don't fill the viewport and more are
    // available, the next batch should be requested without any scrolling.
    testProxy.handler.setResultFor('queryHistoryContinuation', Promise.resolve({
      results: {
        info: {finished: true, term: ''},
        value: [
          createHistoryEntry('2013-02-13 10:00', 'https://en.wikipedia.org'),
        ],
      },
    }));
    await finishSetup(TEST_HISTORY_RESULTS, /*finished=*/ false);

    await testProxy.handler.whenCalled('queryHistoryContinuation');
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryHistoryContinuation'));
    assertEquals(TEST_HISTORY_RESULTS.length + 1, getHistoryData().length);
  });

  test('DoesNotLoadMoreResultsWithoutScrollingWhenListOverflows', async () => {
    // Simulate a shorter window so that the results overflow it.
    document.body.style.maxHeight = '300px';
    document.body.style.height = '300px';
    const results = [];
    for (let i = 0; i < 20; i++) {
      results.push(createHistoryEntry('2016-03-15', 'https://www.google.com'));
    }
    await finishSetup(results, /*finished=*/ false);
    await new Promise(resolve => setTimeout(resolve, 0));
    await microtasksFinished();

    assertEquals(0, testProxy.handler.getCallCount('queryHistoryContinuation'));
  });

  // While a continuation is pending (e.g. the browser is waiting to retry a
  // failed Web History request), a user scroll asks the browser to retry right
  // away instead of sending another continuation. The scroll event is
  // dispatched directly, so that the test doesn't depend on scrolling the page,
  // which is flaky on Desktop Android (see ScrollingLoadsMore).
  test('ScrollingWhileContinuationPendingRetriesWebHistory', async () => {
    // The short list requests the next page by itself, which never completes.
    testProxy.handler.setResultFor(
        'queryHistoryContinuation', new PromiseResolver().promise);
    await finishSetup(TEST_HISTORY_RESULTS, /*finished=*/ false);
    await testProxy.handler.whenCalled('queryHistoryContinuation');
    await microtasksFinished();
    assertEquals(
        0, testProxy.handler.getCallCount('retryPendingWebHistoryNow'));
    element.setScrollDebounceForTest(1);

    // The short list ends within 500px of the bottom, so a scroll asks for an
    // immediate retry instead of another continuation.
    app.getScrollTargetForTesting().dispatchEvent(new Event('scroll'));
    await testProxy.handler.whenCalled('retryPendingWebHistoryNow');
    assertEquals(1, testProxy.handler.getCallCount('queryHistoryContinuation'));
  });

  // Automatic loading must never skip the retry delay, or a short list would
  // send requests in a loop while Web History keeps failing.
  test('AutoLoadWhileContinuationPendingDoesNotRetryWebHistory', async () => {
    // The short list requests the next page by itself, which never completes.
    testProxy.handler.setResultFor(
        'queryHistoryContinuation', new PromiseResolver().promise);
    await finishSetup(TEST_HISTORY_RESULTS, /*finished=*/ false);
    await testProxy.handler.whenCalled('queryHistoryContinuation');

    // The list still doesn't fill the viewport, but a continuation is pending.
    element.$.infiniteList.dispatchEvent(new CustomEvent('viewport-filled'));
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryHistoryContinuation'));
    assertEquals(
        0, testProxy.handler.getCallCount('retryPendingWebHistoryNow'));
  });

  test('SharedMenuClosesOnFocusout', async () => {
    await finishSetup(TEST_HISTORY_RESULTS, /*finished=*/ false);
    const target = document.createElement('div');
    document.body.appendChild(target);

    // Dispatch 'open-menu' to open the shared action menu for the first item.
    app.$.history.fire('open-menu', {
      index: 0,
      item: createHistoryEntry('2013-02-13 10:00', 'https://www.google.com'),
      target: target,
    });
    await microtasksFinished();

    const menu = app.$.history.shadowRoot.querySelector('cr-action-menu');
    assertTrue(!!menu);
    assertTrue(menu.open);

    // Simulate blur by dispatching focusout event with relatedTarget outside
    // the menu.
    const event = new FocusEvent('focusout', {
      relatedTarget: document.body,
      bubbles: true,
      composed: true,
    });
    menu.dispatchEvent(event);

    // Wait for the menu to process the focus event and update its 'open' state.
    await microtasksFinished();
    assertFalse(menu.open);
  });

  test('RowsKnowWhenSearching', async () => {
    await finishSetup(TEST_HISTORY_RESULTS);
    let items = element.shadowRoot.querySelectorAll('history-item');
    assertTrue(items.length > 0);
    for (const item of items) {
      assertFalse(item.hasAttribute('is-search'));
    }

    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {info: createHistoryInfo('cat'), value: TEST_HISTORY_RESULTS},
    }));
    app.fire('change-query', {search: 'cat'});
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();
    items = element.shadowRoot.querySelectorAll('history-item');
    assertTrue(items.length > 0);
    for (const item of items) {
      assertTrue(item.hasAttribute('is-search'));
    }
  });

  // <if expr="is_android">
  test('EmptyStateIllustrationAndroid', async () => {
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByActorEnabled: false,
      isBrowsingHistoryFilterByDeviceEnabled: false,
      isBrowsingHistoryFilterByTimePeriodEnabled: false,
      isBrowsingHistoryFilterByDomainEnabled: false,
    });
    await finishSetup([]);
    assertFalse(element.$.noResults.hidden);
    const svg = element.$.noResults.querySelector('svg');
    assertTrue(!!svg);
    assertEquals('true', svg.getAttribute('aria-hidden'));
    assertEquals(
        loadTimeData.getString('noResults'),
        element.$.noResults.textContent.trim());

    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {info: createHistoryInfo('foo'), value: []},
    }));
    app.fire('change-query', {search: 'foo'});
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();
    assertEquals('foo', element.searchedTerm);
    assertFalse(element.$.noResults.hidden);
    assertEquals(
        loadTimeData.getString('noSearchResults'),
        element.$.noResults.textContent.trim());
    assertTrue(!!element.$.noResults.querySelector('svg'));
  });
  // </if>

  // <if expr="not is_android">
  test('EmptyStateIllustrationDesktop', async () => {
    assertTrue(loadTimeData.getBoolean('isHistoryPageRefreshEnabled'));
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByActorEnabled: false,
      isBrowsingHistoryFilterByDeviceEnabled: false,
      isBrowsingHistoryFilterByTimePeriodEnabled: false,
      isBrowsingHistoryFilterByDomainEnabled: false,
    });
    await finishSetup([]);
    assertFalse(element.$.noResults.hidden);
    const svg = element.$.noResults.querySelector('svg');
    assertTrue(!!svg);
    assertEquals('true', svg.getAttribute('aria-hidden'));
    assertEquals(
        loadTimeData.getString('noResults'),
        element.$.noResults.textContent.trim());

    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {info: createHistoryInfo('foo'), value: []},
    }));
    app.fire('change-query', {search: 'foo'});
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();
    assertEquals('foo', element.searchedTerm);
    assertFalse(element.$.noResults.hidden);
    assertEquals(
        loadTimeData.getString('noSearchResults'),
        element.$.noResults.textContent.trim());
    // On Desktop, search without results shows no illustration.
    assertEquals(null, element.$.noResults.querySelector('svg'));
  });

  test('EmptyStateHistoryPageRefreshDisabled', async () => {
    assertFalse(loadTimeData.getBoolean('isHistoryPageRefreshEnabled'));
    await finishSetup([]);
    assertFalse(element.$.noResults.hidden);
    assertEquals(null, element.$.noResults.querySelector('svg'));
    assertEquals(
        loadTimeData.getString('noResults'),
        element.$.noResults.textContent.trim());
  });
  // </if>

  test('NoEmptyStateFlashWhileClearingFilter', async function() {
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByActorEnabled: false,
      isBrowsingHistoryFilterByDeviceEnabled: false,
      isBrowsingHistoryFilterByTimePeriodEnabled: true,
      isBrowsingHistoryFilterByDomainEnabled: false,
    });
    await finishSetup(TEST_HISTORY_RESULTS);
    assertTrue(element.$.noResults.hidden);

    // Apply a filter that returns no matching results. Wait for the updated
    // queryState (`incremental: false`) to propagate before resolving, since
    // `finishSetup()` leaves `queryState.incremental = true`.
    const filterQuery = new PromiseResolver();
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', filterQuery.promise);
    app.fire('change-query', {
      search: '',
      timePeriodOptionId: TimePeriodOptionId.kYesterday,
    });
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();
    filterQuery.resolve({
      results: {info: createHistoryInfo(''), value: []},
    });
    await microtasksFinished();
    assertFalse(element.$.noResults.hidden);
    assertEquals(
        loadTimeData.getString('noMatchingResults'),
        element.$.noResults.textContent.trim());
    // <if expr="not is_android">
    assertEquals(null, element.$.noResults.querySelector('svg'));
    // </if>

    // Clear the filter while the new query is still in flight.
    const pendingQuery = new PromiseResolver();
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', pendingQuery.promise);
    app.fire('change-query', {
      search: '',
      timePeriodOptionId: TimePeriodOptionId.kAllTime,
    });
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();

    // While the query is in flight, "No results found" must stay visible and
    // the empty-history message and illustration must not flash.
    assertFalse(element.$.noResults.hidden);
    assertEquals(
        loadTimeData.getString('noMatchingResults'),
        element.$.noResults.textContent.trim());
    // <if expr="not is_android">
    assertEquals(null, element.$.noResults.querySelector('svg'));
    // </if>

    // Once the query returns with results, the list replaces the empty state.
    pendingQuery.resolve({
      results: {info: createHistoryInfo(''), value: TEST_HISTORY_RESULTS},
    });
    await microtasksFinished();
    assertTrue(element.$.noResults.hidden);
    assertFalse(element.$.infiniteList.hidden);

    // Repeat when history is genuinely empty: the empty-history message and
    // illustration should appear only after the cleared-filter query returns.
    const emptyFilterQuery = new PromiseResolver();
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', emptyFilterQuery.promise);
    app.fire('change-query', {
      search: '',
      timePeriodOptionId: TimePeriodOptionId.kYesterday,
    });
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();
    emptyFilterQuery.resolve({
      results: {info: createHistoryInfo(''), value: []},
    });
    await microtasksFinished();
    assertFalse(element.$.noResults.hidden);
    assertEquals(
        loadTimeData.getString('noMatchingResults'),
        element.$.noResults.textContent.trim());

    const pendingEmptyQuery = new PromiseResolver();
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', pendingEmptyQuery.promise);
    app.fire('change-query', {
      search: '',
      timePeriodOptionId: TimePeriodOptionId.kAllTime,
    });
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();
    assertFalse(element.$.noResults.hidden);
    assertEquals(
        loadTimeData.getString('noMatchingResults'),
        element.$.noResults.textContent.trim());

    pendingEmptyQuery.resolve({
      results: {info: createHistoryInfo(''), value: []},
    });
    await microtasksFinished();
    assertFalse(element.$.noResults.hidden);
    assertEquals(
        loadTimeData.getString('noResults'),
        element.$.noResults.textContent.trim());
    // <if expr="not is_android">
    assertNotEquals(null, element.$.noResults.querySelector('svg'));
    // </if>
  });

  teardown(function() {
    app.fire('change-query', {search: ''});
  });
});
