// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/history/history.js';

import type {HistoryAppElement, HistoryEntry, HistoryItemElement} from 'chrome/browser/resources/history/history.js';
import {BrowserProxyImpl, foreignSessionBrowserProxyFactory, HistoryPageViewHistogram, HistorySignInState, SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram, SyncState, VisitContextMenuAction} from 'chrome/browser/resources/history/history.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {FakeForeignSessionPageHandler} from 'chrome/test/data/webui/history/fake_foreign_session_page_handler.js';
import {TestHistoryBrowserProxy} from 'chrome/test/data/webui/history/test_browser_proxy.js';
import {createHistoryEntry, createHistoryInfo, createSession, createWindow, disableLinkClicks, navigateTo} from 'chrome/test/data/webui/history/test_util.js';
import {eventToPromise, microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

suite('Metrics', function() {
  let testProxy: TestHistoryBrowserProxy;
  let foreignSessionProxy: FakeForeignSessionPageHandler;
  let app: HistoryAppElement;
  let histogramMap: {[key: string]: {[key: string]: number}};
  let actionMap: {[key: string]: number};

  suiteSetup(function() {
    disableLinkClicks();
  });

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // Make viewport tall enough to render all items.
    document.body.style.height = '1000px';

    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);
    foreignSessionProxy = new FakeForeignSessionPageHandler();
    const {instance} =
        foreignSessionBrowserProxyFactory.createForTest(foreignSessionProxy);
    foreignSessionBrowserProxyFactory.setInstance(instance);

    actionMap = testProxy.actionMap;
    histogramMap = testProxy.histogramMap;
  });

  teardown(() => {
    document.body.classList.remove('loading');
    delete (document as {visibilityState?: string}).visibilityState;
  });

  /**
   * @param queryResults The query results to initialize the page with.
   * @param query The query to use in the QueryInfo.
   * @return Promise that resolves when initialization is complete.
   */
  async function finishSetup(
      queryResults: HistoryEntry[], query?: string): Promise<void> {
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {info: createHistoryInfo(query), value: queryResults},
    }));
    app = document.createElement('history-app');
    document.body.appendChild(app);
    await testProxy.handler.whenCalled('queryHistory');
    return microtasksFinished();
  }

  /**
   * @param historyItem The history item element to open the context menu on.
   * @param buttonId The id of the button inside the context menu to perform a
   *     click on.
   */
  async function contextMenuButtonClick(
      historyItem: HistoryItemElement, buttonId: string) {
    historyItem.$.menuButton.click();
    await microtasksFinished();

    const sharedMenu = app.$.history.$.sharedMenu.get();
    const button = sharedMenu.querySelector<HTMLElement>(buttonId);
    assertTrue(!!button);
    button.click();
    await microtasksFinished();
  }

  test('History.HistoryPageView', async () => {
    await finishSetup([]);

    const histogram = histogramMap['History.HistoryPageView'];
    assertTrue(!!histogram);
    assertEquals(1, histogram[HistoryPageViewHistogram.HISTORY]);

    navigateTo('/syncedTabs', app);
    await microtasksFinished();
    assertEquals(1, histogram[HistoryPageViewHistogram.SIGNIN_PROMO]);

    testProxy.resetResolver('recordHistogram');
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignedIn,
      tabsSync: SyncState.kTurnedOn,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.whenCalled('recordHistogram');

    assertEquals(1, histogram[HistoryPageViewHistogram.SYNCED_TABS]);
    navigateTo('/history', app);
    await microtasksFinished();
    assertEquals(2, histogram[HistoryPageViewHistogram.HISTORY]);
  });

  test.skip('history-list', async () => {
    // Create a history entry that is between 7 and 8 days in the past. For the
    // purposes of the tested functionality, we consider a day to be a 24 hour
    // period, with no regard to DST shifts.
    const weekAgo =
        new Date(new Date().getTime() - 7 * 24 * 60 * 60 * 1000 - 1);

    const historyEntry =
        createHistoryEntry(weekAgo.getTime(), 'http://www.google.com');
    historyEntry.starred = true;
    await finishSetup([
      createHistoryEntry(weekAgo.getTime(), 'http://www.example.com'),
      historyEntry,
    ]);

    let items = app.$.history.shadowRoot.querySelectorAll('history-item');
    assertTrue(!!items[1]);
    items[1].shadowRoot.querySelector<HTMLElement>('#bookmark-star')!.click();
    assertEquals(1, actionMap['BookmarkStarClicked']);
    items[1].$.link.click();
    assertEquals(1, actionMap['EntryLinkClick']);

    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {
        info: createHistoryInfo('goog'),
        value: [
          createHistoryEntry(weekAgo.getTime(), 'http://www.google.com'),
          createHistoryEntry(weekAgo.getTime(), 'http://www.google.com'),
          createHistoryEntry(weekAgo.getTime(), 'http://www.google.com'),
        ],
      },
    }));

    app.fire('change-query', {search: 'goog'});
    assertEquals(1, actionMap['Search']);
    const queryManager = app.shadowRoot.querySelector('history-query-manager');
    assertTrue(!!queryManager);
    queryManager.queryState = {...queryManager.queryState, incremental: true};
    await microtasksFinished();
    await testProxy.handler.whenCalled('queryHistory'),
        await eventToPromise('viewport-filled', app.$.history);
    await microtasksFinished();

    items = app.$.history.shadowRoot.querySelectorAll('history-item');
    assertTrue(!!items[0]);
    assertTrue(!!items[4]);
    // items[0].$.link.click();
    // await microtasksFinished();
    // assertEquals(1, actionMap['SearchResultClick']);
    // items[0].$.checkbox.click();
    // items[4].$.checkbox.click();
    // await microtasksFinished();

    // app.$.toolbar.deleteSelectedItems();
    // await microtasksFinished();
    // assertEquals(1, actionMap['RemoveSelected']);

    // app.$.history.shadowRoot.querySelector<HTMLElement>(
    //                             '.cancel-button')!.click();
    // await microtasksFinished();
    // assertEquals(1, actionMap['CancelRemoveSelected']);
    // app.$.toolbar.deleteSelectedItems();
    // await microtasksFinished();

    // testProxy.handler.setResultFor('removeVisits', Promise.resolve());
    // app.$.history.shadowRoot.querySelector<HTMLElement>(
    //                             '.action-button')!.click();
    // await microtasksFinished();
    // assertEquals(1, actionMap['ConfirmRemoveSelected']);

    // items = app.$.history.shadowRoot.querySelectorAll('history-item');
    // assertTrue(!!items[0]);
    // items[0].$.menuButton.click();
    // await microtasksFinished();

    // app.$.history.shadowRoot.querySelector<HTMLElement>(
    //                             '#menuRemoveButton')!.click();
    // await Promise.all([
    //   testProxy.handler.whenCalled('removeVisits'),
    //   microtasksFinished(),
    // ]);
  });

  test('synced-device-manager', async () => {
    const sessionList = [
      createSession(
          'Nexus 5',
          [createWindow(['http://www.google.com', 'http://example.com'])]),
      createSession(
          'Nexus 6',
          [
            createWindow(['http://test.com']),
            createWindow(['http://www.gmail.com', 'http://badssl.com']),
          ]),
    ];
    foreignSessionProxy.setForeignSessions(sessionList);
    await finishSetup([]);
    await microtasksFinished();

    navigateTo('/syncedTabs', app);
    await microtasksFinished();

    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignedIn,
      tabsSync: SyncState.kTurnedOn,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();

    const histogram = histogramMap[SYNCED_TABS_HISTOGRAM_NAME];
    assertTrue(!!histogram);
    assertEquals(1, histogram[SyncedTabsHistogram.INITIALIZED]);

    await foreignSessionProxy.whenCalled('getForeignSessions');
    await microtasksFinished();

    assertEquals(1, histogram[SyncedTabsHistogram.HAS_FOREIGN_DATA]);

    const syncedDeviceManager =
        app.shadowRoot.querySelector('history-synced-device-manager');
    assertTrue(!!syncedDeviceManager);

    const cards = syncedDeviceManager.shadowRoot.querySelectorAll(
        'history-synced-device-card');
    assertTrue(!!cards[0]);
    cards[0].$.cardHeading.click();
    assertEquals(1, histogram[SyncedTabsHistogram.COLLAPSE_SESSION]);
    cards[0].$.cardHeading.click();
    assertEquals(1, histogram[SyncedTabsHistogram.EXPAND_SESSION]);
    cards[0].shadowRoot.querySelectorAll<HTMLElement>(
                           '.website-link')[0]!.click();
    assertEquals(1, histogram[SyncedTabsHistogram.LINK_CLICKED]);

    assertTrue(!!cards[1]);
    cards[1].shadowRoot.querySelector<HTMLElement>(
                           '.open-window-button')!.click();
    assertEquals(1, histogram[SyncedTabsHistogram.OPEN_WINDOW]);

    const menuButton = cards[0].$.menuButton;
    menuButton.click();
    await microtasksFinished();

    syncedDeviceManager.shadowRoot
        .querySelector<HTMLElement>('#menuOpenButton')!.click();
    assertEquals(1, histogram[SyncedTabsHistogram.OPEN_ALL]);

    menuButton.click();
    await microtasksFinished();

    syncedDeviceManager.shadowRoot
        .querySelector<HTMLElement>('#menuDeleteButton')!.click();
    assertEquals(1, histogram[SyncedTabsHistogram.HIDE_FOR_NOW]);
  });

  test('history-clusters-duration', async () => {
    await finishSetup([]);

    navigateTo('/grouped', app);
    await microtasksFinished();

    navigateTo('/history', app);
    await microtasksFinished();

    const args = await testProxy.whenCalled('recordLongTime');
    assertEquals(args[0], 'History.Clusters.WebUISessionDuration');
  });

  test('history-list-with-actor-visit', async () => {
    // History page loaded with no actor-annotated visit.
    await finishSetup([
      createHistoryEntry('2025-08-27 10:00', 'http://www.example.com'),
      createHistoryEntry('2025-08-26 10:00', 'http://www.google.com'),
    ]);
    await microtasksFinished();

    const recordedHistograms1 =
        await testProxy.getArgs('recordBooleanHistogram');
    assertEquals(1, recordedHistograms1.length);
    assertEquals('HistoryPage.ActorItemsShown', recordedHistograms1[0][0]);
    assertFalse(recordedHistograms1[0][1]);

    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = true;

    // History page re-loaded with actor-annotated visits.
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistoryContinuation', Promise.resolve({
      results: {
        info: createHistoryInfo(),
        value: [
          historyEntry,
          historyEntry,
          createHistoryEntry('2025-08-25 10:00', 'http://www.example.com'),
        ],
      },
    }));
    app.fire('query-history', true);
    await testProxy.handler.whenCalled('queryHistoryContinuation');

    const recordedHistogram2 =
        await testProxy.getArgs('recordBooleanHistogram');
    assertEquals(2, recordedHistogram2.length);
    assertEquals('HistoryPage.ActorItemsShown', recordedHistogram2[1][0]);
    assertTrue(recordedHistogram2[1][1]);
  });

  test('more-button-clicked-for-actor-visit', async () => {
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = true;
    await finishSetup([historyEntry]);
    await microtasksFinished();

    const item = app.$.history.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    await contextMenuButtonClick(item, '#menuMoreButton');

    const histogram = histogramMap['HistoryPage.ActorContextMenuActions'];
    assertTrue(!!histogram);
    assertEquals(
        1, histogram[VisitContextMenuAction.MORE_FROM_THIS_SITE_CLICKED]);
  });

  test('more-button-clicked-for-non-actor-visit', async () => {
    await finishSetup(
        [createHistoryEntry('2025-08-26 10:00', 'http://www.google.com')]);
    await microtasksFinished();

    const item = app.$.history.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    await contextMenuButtonClick(item, '#menuMoreButton');

    const histogram = histogramMap['HistoryPage.NonActorContextMenuActions'];
    assertTrue(!!histogram);
    assertEquals(
        1, histogram[VisitContextMenuAction.MORE_FROM_THIS_SITE_CLICKED]);
  });

  test('remove-history-button-clicked-for-actor-visit', async () => {
    // Resolve `removeVisits` call so that the #menuRemoveButton click is
    // handled correctly.
    testProxy.handler.setResultFor('removeVisits', Promise.resolve());
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = true;
    await finishSetup([historyEntry]);
    await microtasksFinished();

    const item = app.$.history.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    await contextMenuButtonClick(item, '#menuRemoveButton');

    const histogram = histogramMap['HistoryPage.ActorContextMenuActions'];
    assertTrue(!!histogram);
    assertEquals(
        1, histogram[VisitContextMenuAction.REMOVE_FROM_HISTORY_CLICKED]);
  });

  test('remove-history-button-clicked-for-non-actor-visit', async () => {
    // Resolve `removeVisits` call so that the #menuRemoveButton click is
    // handled correctly.
    testProxy.handler.setResultFor('removeVisits', Promise.resolve());
    await finishSetup(
        [createHistoryEntry('2025-08-26 10:00', 'http://www.google.com')]);
    await microtasksFinished();

    const item = app.$.history.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    await contextMenuButtonClick(item, '#menuRemoveButton');

    const histogram = histogramMap['HistoryPage.NonActorContextMenuActions'];
    assertTrue(!!histogram);
    assertEquals(
        1, histogram[VisitContextMenuAction.REMOVE_FROM_HISTORY_CLICKED]);
  });

  test('remove-bookmark-button-clicked-for-actor-visit', async () => {
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.starred = true;
    historyEntry.isActorVisit = true;
    await finishSetup([historyEntry]);
    await microtasksFinished();

    const item = app.$.history.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    await contextMenuButtonClick(item, '#menuRemoveBookmarkButton');

    const histogram = histogramMap['HistoryPage.ActorContextMenuActions'];
    assertTrue(!!histogram);
    assertEquals(1, histogram[VisitContextMenuAction.REMOVE_BOOKMARK_CLICKED]);
  });

  test('remove-bookmark-button-clicked-for-non-actor-visit', async () => {
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.starred = true;
    await finishSetup([historyEntry]);
    await microtasksFinished();

    const item = app.$.history.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    await contextMenuButtonClick(item, '#menuRemoveBookmarkButton');

    const histogram = histogramMap['HistoryPage.NonActorContextMenuActions'];
    assertTrue(!!histogram);
    assertEquals(1, histogram[VisitContextMenuAction.REMOVE_BOOKMARK_CLICKED]);
  });

  test('review-gemini-activity-button-clicked-for-actor-visit', async () => {
    loadTimeData.overrideValues({
      myActivityGeminiAppsUrl: 'https://myactivity.google.com/product/gemini',
      isCriticalActionsEnabled: true,
      isGlicEnabled: true,
    });
    const historyEntry =
        createHistoryEntry('2025-08-26 10:00', 'http://www.google.com');
    historyEntry.isActorVisit = true;
    await finishSetup([historyEntry]);
    await microtasksFinished();

    const item = app.$.history.shadowRoot.querySelector('history-item');
    assertTrue(!!item);
    await contextMenuButtonClick(item, '#menuReviewGeminiActivityButton');

    const histogram = histogramMap['HistoryPage.ActorContextMenuActions'];
    assertTrue(!!histogram);
    assertEquals(
        1, histogram[VisitContextMenuAction.REVIEW_GEMINI_ACTIVITY_CLICKED]);
    assertEquals(1, testProxy.actionMap['EntryMenuReviewGeminiActivity']);
  });

  test('HistoryPage.TimeToFirstVisibleContent', async () => {
    document.body.classList.add('loading');
    await finishSetup([]);

    const [histogram, value] = await testProxy.whenCalled('recordTime');
    assertEquals('HistoryPage.TimeToFirstVisibleContent', histogram);
    assertTrue(value >= 0);
    assertFalse(document.body.classList.contains('loading'));

    // Subsequent queries should not record the histogram again.
    testProxy.resetResolver('recordTime');
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {info: createHistoryInfo('search'), value: []},
    }));
    app.fire('change-query', {search: 'search'});
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertEquals(0, testProxy.getCallCount('recordTime'));
  });

  test('HistoryPage.TimeToFirstVisibleContent_Hidden', async () => {
    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', configurable: true});
    document.body.classList.add('loading');
    await finishSetup([]);

    await new Promise(resolve => requestAnimationFrame(resolve));
    assertEquals(0, testProxy.getCallCount('recordTime'));
    assertFalse(document.body.classList.contains('loading'));
  });
});
