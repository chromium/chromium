// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ForeignSession, HistorySyncedDeviceCardElement, HistorySyncedDeviceManagerElement} from 'chrome/browser/resources/history/history.js';
import {BrowserProxyImpl, foreignSessionBrowserProxyFactory, HistorySignInState, SyncState} from 'chrome/browser/resources/history/history.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {FakeForeignSessionPageHandler} from 'chrome/test/data/webui/history/fake_foreign_session_page_handler.js';
import {TestHistoryBrowserProxy} from 'chrome/test/data/webui/history/test_browser_proxy.js';
import {assertPx, createSession, createWindow} from 'chrome/test/data/webui/history/test_util.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';
// clang-format off
// <if expr="not is_chromeos">
import {isChildVisible} from 'chrome/test/data/webui/test_util.js';
// </if>
// clang-format on
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

function getCards(manager: HistorySyncedDeviceManagerElement):
    NodeListOf<HistorySyncedDeviceCardElement> {
  return manager.shadowRoot.querySelectorAll('history-synced-device-card');
}

function getWindowHeaders(card: HistorySyncedDeviceCardElement):
    NodeListOf<HTMLElement> {
  return card.shadowRoot.querySelectorAll<HTMLElement>(
      ':not([hidden]).window-header');
}

function assertNoSyncedTabsMessageShown(
    manager: HistorySyncedDeviceManagerElement, stringID: string) {
  assertFalse(manager.$.noSyncedTabs.hidden);
  const message = loadTimeData.getString(stringID);
  assertNotEquals(-1, manager.$.noSyncedTabs.textContent.indexOf(message));
}

suite('<history-synced-device-manager>', function() {
  let element: HistorySyncedDeviceManagerElement;
  let testProxy: TestHistoryBrowserProxy;
  let foreignSessionProxy: FakeForeignSessionPageHandler;

  function setForeignSessions(sessions: ForeignSession[]) {
    element.sessionList = sessions;
  }

  async function createSyncedDeviceManager():
      Promise<HistorySyncedDeviceManagerElement> {
    if (element) {
      element.remove();
    }
    const manager = document.createElement('history-synced-device-manager');
    // |signInState| is generally set after |searchTerm| in Polymer 2. Set in
    // the same order in tests, in order to catch regressions like
    // https://crbug.com/40606784.
    manager.searchTerm = '';
    manager.configureSignInForTest({
      signInAllowed: true,
      guestSession: false,
    });
    document.body.appendChild(manager);
    await microtasksFinished();
    return manager;
  }

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    window.history.replaceState({}, '', '/');
    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);
    foreignSessionProxy = new FakeForeignSessionPageHandler();
    const {instance} =
        foreignSessionBrowserProxyFactory.createForTest(foreignSessionProxy);
    foreignSessionBrowserProxyFactory.setInstance(instance);
    testProxy.setInitialIdentityState({
      signIn: HistorySignInState.kSignedIn,
      tabsSync: SyncState.kTurnedOn,
      historySync: SyncState.kTurnedOff,
    });
    element = await createSyncedDeviceManager();
  });

  test('single card, single window', async () => {
    const sessionList: ForeignSession[] = [createSession(
        'Nexus 5',
        [createWindow(['http://www.google.com', 'http://example.com'])])];
    setForeignSessions(sessionList);
    await microtasksFinished();

    const card =
        element.shadowRoot.querySelector('history-synced-device-card')!;
    assertEquals(
        'http://www.google.com',
        card.shadowRoot.querySelectorAll<HTMLElement>(
                           '.website-title')[0]!.textContent.trim());
    assertEquals(1, card.windows.length);
    assertEquals(2, card.windows[0]!.tabs.length);
    assertEquals(0, getWindowHeaders(card).length);
  });

  test('two cards, multiple windows', async () => {
    const sessionList: ForeignSession[] = [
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
    setForeignSessions(sessionList);
    await microtasksFinished();

    const cards = getCards(element);
    assertEquals(2, cards.length);

    // Single-window device card renders 0 window headers (progressive
    // disclosure).
    assertEquals(0, getWindowHeaders(cards[0]!).length);

    // Multi-window device card renders one window header per window with
    // singular/plural titles and an open-window button.
    const windowHeaders = getWindowHeaders(cards[1]!);
    assertEquals(2, windowHeaders.length);
    assertEquals(
        'Window 1 · 1 tab',
        windowHeaders[0]!.querySelector('.window-title')!.textContent.trim());
    assertEquals(
        'Window 2 · 2 tabs',
        windowHeaders[1]!.querySelector('.window-title')!.textContent.trim());
    const openWindowButton0 =
        windowHeaders[0]!.querySelector<HTMLElement>('.open-window-button')!;
    assertEquals(
        'Open Window 1 (1 tab) in a new window', openWindowButton0.title);
    assertEquals(
        'Open Window 1 (1 tab) in a new window',
        openWindowButton0.getAttribute('aria-label'));
    const openWindowButton1 =
        windowHeaders[1]!.querySelector<HTMLElement>('.open-window-button')!;
    assertEquals(
        'Open Window 2 (2 tabs) in a new window', openWindowButton1.title);
    assertEquals(
        'Open Window 2 (2 tabs) in a new window',
        openWindowButton1.getAttribute('aria-label'));
    for (const header of windowHeaders) {
      const openButton = header.querySelector<HTMLElement>(
          'cr-icon-button.open-window-button[iron-icon="cr:open-in-new"]');
      assertTrue(!!openButton);
    }
  });

  test('updating sessions', async () => {
    const session1 = createSession(
        'Chromebook',
        [createWindow(['http://www.example.com', 'http://crbug.com'])]);
    session1.timestamp = 1000;

    const session2 =
        createSession('Nexus 5', [createWindow(['http://www.google.com'])]);

    setForeignSessions([session1, session2]);
    await microtasksFinished();
    const session1updated = createSession('Chromebook', [
      createWindow(['http://www.example.com', 'http://crbug.com/new']),
      createWindow(['http://web.site']),
    ]);
    session1updated.timestamp = 1234;

    setForeignSessions([session1updated, session2]);
    await microtasksFinished();
    // There should only be two cards.
    const cards = getCards(element);
    assertEquals(2, cards.length);

    // There are now 2 windows in the first device.
    const windowHeaders = getWindowHeaders(cards[0]!);
    assertEquals(2, windowHeaders.length);
    assertEquals(
        'Window 1 · 2 tabs',
        windowHeaders[0]!.querySelector('.window-title')!.textContent.trim());
    assertEquals(
        'Window 2 · 1 tab',
        windowHeaders[1]!.querySelector('.window-title')!.textContent.trim());
    // Check that the actual link changes.
    assertEquals(
        'http://crbug.com/new',
        cards[0]!.shadowRoot.querySelectorAll<HTMLElement>(
                                '.website-title')[1]!.textContent.trim());
  });

  test('two cards, multiple windows, search', async () => {
    const sessionList: ForeignSession[] = [
      createSession(
          'Nexus 5',
          [createWindow(['http://www.google.com', 'http://example.com'])]),
      createSession(
          'Nexus 6',
          [
            createWindow(['http://www.gmail.com', 'http://badssl.com']),
            createWindow(['http://test.com']),
            createWindow(['http://www.gmail.com', 'http://bagssl.com']),
          ]),
    ];
    setForeignSessions(sessionList);
    await microtasksFinished();

    let cards = getCards(element);
    assertEquals(2, cards.length);

    // Ensure headers for windows are added appropriately.
    assertEquals(0, getWindowHeaders(cards[0]!).length);
    const card2Headers = getWindowHeaders(cards[1]!);
    assertEquals(3, card2Headers.length);
    assertEquals(
        'Window 1 · 2 tabs',
        card2Headers[0]!.querySelector('.window-title')!.textContent.trim());
    assertEquals(
        'Window 2 · 1 tab',
        card2Headers[1]!.querySelector('.window-title')!.textContent.trim());
    assertEquals(
        'Window 3 · 2 tabs',
        card2Headers[2]!.querySelector('.window-title')!.textContent.trim());
    element.searchTerm = 'g';
    await microtasksFinished();

    cards = getCards(element);
    assertEquals(0, getWindowHeaders(cards[0]!).length);
    assertEquals(1, cards[0]!.windows.length);
    assertEquals(1, cards[0]!.windows[0]!.tabs.length);
    assertEquals('http://www.google.com', cards[0]!.windows[0]!.tabs[0]!.title);
    assertEquals(0, getWindowHeaders(cards[1]!).length);
    assertEquals(2, cards[1]!.windows.length);
    assertEquals(1, cards[1]!.windows[0]!.tabs.length);
    assertEquals('http://www.gmail.com', cards[1]!.windows[0]!.tabs[0]!.title);
    assertEquals(2, cards[1]!.windows[1]!.tabs.length);
    assertEquals('http://www.gmail.com', cards[1]!.windows[1]!.tabs[0]!.title);
    assertEquals('http://bagssl.com', cards[1]!.windows[1]!.tabs[1]!.title);

    // Ensure the title text is rendered during searches.
    const searchedLabel = cards[0]!.shadowRoot.querySelectorAll<HTMLElement>(
        'history-searched-label.website-title')[0]!;
    assertTrue(!!searchedLabel);
    assertEquals('http://www.google.com', searchedLabel.textContent.trim());

    element.searchTerm = 'Sans';
    await microtasksFinished();

    assertEquals(0, getCards(element).length);
    assertNoSyncedTabsMessageShown(element, 'noSearchResults');
  });

  test('delete a session', async () => {
    // TODO(crbug.com/570417844): This test covers the legacy "Hide for now"
    // button. Delete this test once kDeviceTabVisibilitySettings is launched
    // and cleaned up.
    loadTimeData.overrideValues({
      enableDeviceTabVisibilitySettings: false,
    });
    element = await createSyncedDeviceManager();

    const sessionList: ForeignSession[] = [
      createSession('Nexus 5', [createWindow(['http://www.example.com'])]),
      createSession('Pixel C', [createWindow(['http://www.badssl.com'])]),
    ];

    setForeignSessions(sessionList);
    await microtasksFinished();

    let cards = getCards(element);
    assertEquals(2, cards.length);
    cards[0]!.$.menuButton.click();
    await microtasksFinished();

    element.shadowRoot.querySelector<HTMLElement>('#menuDeleteButton')!.click();
    const deletedSessionTag =
        await foreignSessionProxy.whenCalled('deleteForeignSession');
    assertEquals('Nexus 5', deletedSessionTag);

    // Simulate deleting the first device.
    setForeignSessions([sessionList[1]!]);
    await microtasksFinished();
    cards = getCards(element);
    assertEquals(1, cards.length);
    assertEquals('http://www.badssl.com', cards[0]!.windows[0]!.tabs[0]!.title);
  });

  // Verifies that enabling `enableDeviceTabVisibilitySettings` replaces the
  // legacy "Hide for now" menu item with the manage visibility action and
  // opens the Device tab visibility settings subpage in a new tab when clicked.
  test('manage device tabs visibility replaces delete session', async () => {
    loadTimeData.overrideValues({
      enableDeviceTabVisibilitySettings: true,
    });
    element = await createSyncedDeviceManager();

    setForeignSessions([
      createSession('Nexus 5', [createWindow(['http://www.example.com'])]),
    ]);
    await microtasksFinished();

    const cards = getCards(element);
    assertEquals(1, cards.length);
    cards[0]!.$.menuButton.click();
    await microtasksFinished();

    // The legacy "Hide for now" button is omitted when the feature is enabled.
    assertEquals(
        null,
        element.shadowRoot.querySelector<HTMLElement>('#menuDeleteButton'));

    // Clicking "Manage visibility" closes the action menu and opens
    // `chrome://settings/deviceTabVisibility` without deleting the foreign
    // session.
    const manageVisibilityButton =
        element.shadowRoot.querySelector<HTMLElement>(
            '#menuManageVisibilityButton');
    assertTrue(!!manageVisibilityButton);
    assertEquals(
        loadTimeData.getString('manageDeviceTabVisibility'),
        manageVisibilityButton.textContent.trim());

    manageVisibilityButton.click();
    const [url] = await testProxy.handler.whenCalled('navigateToUrl');
    assertEquals('chrome://settings/deviceTabVisibility', url);
    assertFalse(element.$.menu.getIfExists()!.open);
    assertEquals(0, foreignSessionProxy.getCallCount('deleteForeignSession'));
  });

  test('delete a collapsed session', async () => {
    const sessionList: ForeignSession[] = [
      createSession('Nexus 5', [createWindow(['http://www.example.com'])]),
      createSession('Pixel C', [createWindow(['http://www.badssl.com'])]),
    ];

    setForeignSessions(sessionList);
    await microtasksFinished();

    let cards = getCards(element);
    cards[0]!.$.cardHeading.click();
    await microtasksFinished();
    assertFalse(cards[0]!.opened);

    // Simulate deleting the first device.
    setForeignSessions([sessionList[1]!]);
    await microtasksFinished();
    cards = getCards(element);
    assertTrue(cards[0]!.opened);
  });

  test('click synced tab', async () => {
    setForeignSessions(
        [createSession('Chromebook', [createWindow(['https://example.com'])])]);
    await microtasksFinished();
    const cards = getCards(element);
    const anchor = cards[0]!.shadowRoot.querySelector('a')!;
    anchor.click();
    const [sessionTag, tabId, modifiers] =
        await foreignSessionProxy.whenCalled('openForeignSessionTab');
    assertEquals('Chromebook', sessionTag, 'sessionTag is correct');
    assertEquals(456, tabId, 'tabId is correct');
    assertFalse(modifiers.altKey, 'altKey is defined');
    assertFalse(modifiers.ctrlKey, 'ctrlKey is defined');
    assertFalse(modifiers.metaKey, 'metaKey is defined');
    assertFalse(modifiers.shiftKey, 'shiftKey is defined');
  });

  test('middle-click synced tab', async () => {
    setForeignSessions(
        [createSession('Chromebook', [createWindow(['https://example.com'])])]);
    await microtasksFinished();
    const cards = getCards(element);
    const anchor = cards[0]!.shadowRoot.querySelector('a')!;

    // Dispatch auxclick with button 1 (middle click).
    anchor.dispatchEvent(new MouseEvent('auxclick', {
      button: 1,
      cancelable: true,
      bubbles: true,
      composed: true,
    }));

    const [sessionTag, tabId, modifiers] =
        await foreignSessionProxy.whenCalled('openForeignSessionTab');
    assertEquals('Chromebook', sessionTag, 'sessionTag is correct');
    assertEquals(456, tabId, 'tabId is correct');
    assertTrue(modifiers.middleButton, 'middleButton is true');
  });

  test('open foreign session window', async () => {
    const win1 = createWindow(['https://example.com']);
    win1.sessionId = 100;
    const win2 = createWindow(['https://www.google.com', 'https://crbug.com']);
    win2.sessionId = 200;
    setForeignSessions([createSession('Chromebook', [win1, win2])]);
    await microtasksFinished();

    const cards = getCards(element);
    const windowHeaders = getWindowHeaders(cards[0]!);
    assertEquals(2, windowHeaders.length);
    windowHeaders[1]!.querySelector<HTMLElement>(
                         '.open-window-button')!.click();
    assertEquals(
        1, foreignSessionProxy.getCallCount('openForeignSessionWindow'));
    const [sessionTag, windowId] =
        await foreignSessionProxy.whenCalled('openForeignSessionWindow');
    assertEquals('Chromebook', sessionTag);
    assertEquals(200, windowId);
  });

  test('show actions menu', async () => {
    setForeignSessions(
        [createSession('Chromebook', [createWindow(['https://example.com'])])]);
    await microtasksFinished();
    const cards = getCards(element);
    cards[0]!.$.menuButton.click();
    assertTrue(element.$.menu.getIfExists()!.open);
  });

  test('no synced tabs message', async () => {
    await microtasksFinished();
    // When user is not logged in, there is no synced tabs.
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignedOut,
      tabsSync: SyncState.kTurnedOff,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    element.clearSyncedDevicesForTest();
    await microtasksFinished();
    assertTrue(element.$.noSyncedTabs.hidden);

    let cards = getCards(element);
    assertEquals(0, cards.length);

    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignedIn,
      tabsSync: SyncState.kTurnedOn,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();

    await microtasksFinished();
    // When user signs in, first show loading message.
    assertNoSyncedTabsMessageShown(element, 'loading');

    setForeignSessions([]);
    await microtasksFinished();
    cards = getCards(element);
    assertEquals(0, cards.length);
    // If no synced tabs are fetched, show 'no synced tabs'.
    assertNoSyncedTabsMessageShown(element, 'noSyncedResults');

    setForeignSessions([createSession(
        'Nexus 5',
        [createWindow(['http://www.google.com', 'http://example.com'])])]);

    await microtasksFinished();
    cards = getCards(element);
    assertEquals(1, cards.length);
    // If there are any synced tabs, hide the 'no synced tabs' message.
    assertTrue(element.$.noSyncedTabs.hidden);

    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignedOut,
      tabsSync: SyncState.kTurnedOff,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    await microtasksFinished();
    // When user signs out, don't show the message.
    assertTrue(element.$.noSyncedTabs.hidden);
  });

  test('card heading and buttons expose accessibility attributes', async () => {
    setForeignSessions(
        [createSession('Chromebook', [createWindow(['https://example.com'])])]);
    await microtasksFinished();

    const cards = getCards(element);
    assertEquals(1, cards.length);
    const card = cards[0]!;
    assertTrue(card.opened);

    // aria-expanded and aria-controls belong on the interactive collapse
    // button, not on the generic card heading container.
    assertFalse(card.$.cardHeading.hasAttribute('aria-expanded'));
    assertFalse(card.$.cardHeading.hasAttribute('aria-controls'));

    const deviceName = card.shadowRoot.querySelector('#device-name');
    assertTrue(deviceName !== null);
    assertEquals('heading', deviceName.getAttribute('role'));
    assertEquals('2', deviceName.getAttribute('aria-level'));

    assertEquals('menu', card.$.menuButton.getAttribute('aria-haspopup'));
    assertEquals(
        'device-name', card.$.menuButton.getAttribute('aria-describedby'));

    assertEquals('true', card.$.collapseButton.getAttribute('aria-expanded'));
    assertEquals('collapse', card.$.collapseButton.getAttribute('aria-controls'));
    assertEquals(
        'device-name', card.$.collapseButton.getAttribute('aria-describedby'));

    // Collapsing and expanding updates aria-expanded on the collapse button.
    card.$.collapseButton.click();
    await microtasksFinished();
    assertFalse(card.opened);
    assertEquals('false', card.$.collapseButton.getAttribute('aria-expanded'));

    card.$.collapseButton.click();
    await microtasksFinished();
    assertTrue(card.opened);
    assertEquals('true', card.$.collapseButton.getAttribute('aria-expanded'));
  });

  // <if expr="not is_chromeos">
  test('hide sign in promo in guest mode', async () => {
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignedOut,
      tabsSync: SyncState.kTurnedOff,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    await microtasksFinished();
    assertTrue(isChildVisible(element, '#history-sync-optin'));
    element.configureSignInForTest({
      signInAllowed: true,
      guestSession: true,
    });
    await microtasksFinished();
    assertFalse(isChildVisible(element, '#history-sync-optin'));
  });

  test('hide sign-in promo if sign-in is disabled', async function() {
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignedOut,
      tabsSync: SyncState.kTurnedOff,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    await microtasksFinished();
    assertTrue(isChildVisible(element, '#history-sync-optin'));
    element.configureSignInForTest({
      signInAllowed: false,
      guestSession: false,
    });
    await microtasksFinished();
    assertFalse(isChildVisible(element, '#history-sync-optin'));
  });
  // </if>

  test('no synced tabs message displays on load', async () => {
    // On initial load, the identityStateChanged_ callback is triggered, which
    // sets fetchingSyncedTabs_ to true and shows the 'loading' message. To test
    // the 'no synced results' message, we must simulate the completion of this
    // fetch operation with an empty session list.
    await microtasksFinished();
    setForeignSessions([]);
    element.clearSyncedDevicesForTest();
    // Should show no synced tabs message on initial load. Regression test for
    // https://crbug.com/40606784.
    await microtasksFinished();
    assertNoSyncedTabsMessageShown(element, 'noSyncedResults');
    const cards = getCards(element);
    assertEquals(0, cards.length);
  });

  test('WindowHeaderAlignsWithRows', async () => {
    setForeignSessions([createSession('Nexus 6', [
      createWindow(['http://test.com']),
      createWindow(['http://www.gmail.com']),
    ])]);
    await microtasksFinished();
    const card = getCards(element)[0]!;
    const title = getWindowHeaders(card)[0]!.querySelector('.window-title');
    const icon = card.shadowRoot.querySelector('.website-icon');
    assertTrue(!!title);
    assertTrue(!!icon);
    assertPx(
        icon.getBoundingClientRect().left, title.getBoundingClientRect().left);
  });

  // <if expr="is_android">
  test('SyncedTabRowsAreSeparated', async () => {
    setForeignSessions([createSession('Nexus 6', [
      createWindow(['http://test.com', 'http://www.gmail.com', 'http://a.com']),
    ])]);
    await microtasksFinished();
    const rows =
        getCards(element)[0]!.shadowRoot.querySelectorAll('.item-container');
    assertEquals(3, rows.length);
    for (let i = 1; i < rows.length; i++) {
      const gap = rows[i]!.getBoundingClientRect().top -
          rows[i - 1]!.getBoundingClientRect().bottom;
      assertTrue(gap > 0, `gap above row ${i}: ${gap}`);
    }
  });

  test('EmptyStateIllustrationAndroid', async () => {
    assertNoSyncedTabsMessageShown(element, 'loading');
    assertEquals(null, element.$.noSyncedTabs.querySelector('svg'));

    setForeignSessions([]);
    element.clearSyncedDevicesForTest();
    await microtasksFinished();
    assertNoSyncedTabsMessageShown(element, 'noSyncedResults');
    assertTrue(!!element.$.noSyncedTabs.querySelector('svg'));
  });
  // </if>

  // <if expr="not is_android">
  test('EmptyStateNonAndroid', async () => {
    setForeignSessions([]);
    element.clearSyncedDevicesForTest();
    await microtasksFinished();
    assertNoSyncedTabsMessageShown(element, 'noSyncedResults');
    assertEquals(null, element.$.noSyncedTabs.querySelector('svg'));
  });

  test('LastUpdateTimeSeparator', async () => {
    // When historyPageRefresh is enabled, the last update time has no '– '
    // separator.
    assertTrue(loadTimeData.getBoolean('isHistoryPageRefreshEnabled'));
    setForeignSessions([
      createSession('Nexus 5', [createWindow(['http://www.google.com'])]),
    ]);
    await microtasksFinished();
    assertEquals('2 seconds ago', getCards(element)[0]!.lastUpdateTime);
  });

  suite('HistoryPageRefreshDisabled', function() {
    setup(async function() {
      loadTimeData.overrideValues({isHistoryPageRefreshEnabled: false});
      element = await createSyncedDeviceManager();
    });

    teardown(function() {
      loadTimeData.overrideValues({isHistoryPageRefreshEnabled: true});
    });

    test('LastUpdateTimeSeparator', async () => {
      setForeignSessions([
        createSession('Nexus 5', [createWindow(['http://www.google.com'])]),
      ]);
      await microtasksFinished();
      assertEquals('– 2 seconds ago', getCards(element)[0]!.lastUpdateTime);
    });
  });
  // </if>
});

// <if expr="not is_chromeos">
import {AccessPoint} from 'chrome/browser/resources/history/history.js';

// history-sync-optin elements is not shown for ChromeOS.
suite('<history-sync-optin>', function() {
  let element: HistorySyncedDeviceManagerElement;
  let testProxy: TestHistoryBrowserProxy;
  let foreignSessionProxy: FakeForeignSessionPageHandler;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    window.history.replaceState({}, '', '/');
    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);
    foreignSessionProxy = new FakeForeignSessionPageHandler();
    const {instance} =
        foreignSessionBrowserProxyFactory.createForTest(foreignSessionProxy);
    foreignSessionBrowserProxyFactory.setInstance(instance);
    testProxy.setInitialIdentityState({
      signIn: HistorySignInState.kWebOnlySignedIn,
      tabsSync: SyncState.kTurnedOff,
      historySync: SyncState.kTurnedOff,
    });

    element = document.createElement('history-synced-device-manager');
    // |signInState| is generally set after |searchTerm| in Polymer 2. Set in
    // the same order in tests, in order to catch regressions like
    // https://crbug.com/40606784.
    element.searchTerm = '';
    // Setting the sign in state to WEB_ONLY_SIGNED_IN, because user's name,
    // email and profile icon are only shown on the page when the sign in
    // state is WEB_ONLY_SIGNED_IN.
    element.configureSignInForTest({
      signInAllowed: true,
      guestSession: false,
    });
    document.body.appendChild(element);
    return microtasksFinished();
  });

  test('check history sync optin elements are visible', async () => {
    await microtasksFinished();

    // The new promo elements for WEB_ONLY_SIGNED_IN state are shown correctly.
    assertTrue(isChildVisible(element, '#sync-history-button'));
    assertTrue(isChildVisible(element, '#history-sync-optin'));
    assertTrue(isChildVisible(element, '#account-name'));
    assertTrue(isChildVisible(element, '#account-email'));
    assertTrue(isChildVisible(element, '#profile-icon'));
    assertTrue(
        isChildVisible(element, '#web-only-signed-in-sync-history-promo-desc'));
    assertFalse(isChildVisible(element, '#signed-out-sync-history-promo-desc'));
    assertEquals(
        loadTimeData.getString('syncHistoryPromoBodyWebOnlySignedIn'),
        element.shadowRoot
            .querySelector<HTMLElement>(
                '#web-only-signed-in-sync-history-promo-desc')!.textContent
            .trim());
  });

  test('check elements in signed out state', async () => {
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignedOut,
      tabsSync: SyncState.kTurnedOff,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    await microtasksFinished();
    // The other states promo elements should not be visible.
    assertFalse(isChildVisible(element, '#signed-in-sync-history-promo-desc'));
    assertFalse(isChildVisible(element, '#verify-its-you-button'));
    assertFalse(isChildVisible(
        element, '#sign-in-pending-sync-history-promo-desc-sync-history-on'));
    assertFalse(isChildVisible(element, '#sign-in-pending-avatar'));

    // The history sync promo elements for SIGNED_OUT state are shown correctly.
    assertTrue(isChildVisible(element, '#sync-history-button'));
    assertTrue(isChildVisible(element, '#signed-out-sync-history-promo-desc'));
    assertFalse(
        isChildVisible(element, '#web-only-signed-in-sync-history-promo-desc'));
    assertEquals(
        loadTimeData.getString('syncHistoryPromoBodySignedOut'),
        element.shadowRoot
            .querySelector<HTMLElement>(
                '#signed-out-sync-history-promo-desc')!.textContent.trim());
  });

  test('check elements in pending signin without tabs sync state', async () => {
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignInPending,
      tabsSync: SyncState.kTurnedOff,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    await microtasksFinished();

    // The other states promo elements should not be visible.
    assertFalse(isChildVisible(element, '#signed-out-sync-history-promo-desc'));
    assertFalse(isChildVisible(element, '#signed-in-sync-history-promo-desc'));
    assertFalse(isChildVisible(element, '#verify-its-you-button'));
    assertFalse(isChildVisible(
        element, '#sign-in-pending-sync-history-promo-desc-sync-history-on'));

    // The promo elements for SIGN_IN_PENDING_NOT_SYNCING_TABS state are
    // shown correctly.
    assertTrue(isChildVisible(element, '#sign-in-pending-avatar'));
    assertTrue(
        isChildVisible(element, '#sign-in-pending-sync-history-promo-desc'));
    assertTrue(isChildVisible(element, '#sync-history-button'));
  });

  test('check elements in pending signin with tabs sync state', async () => {
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignInPending,
      tabsSync: SyncState.kTurnedOn,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    await microtasksFinished();

    // The other states promo elements should not be visible.
    assertFalse(isChildVisible(element, '#sync-history-button'));
    assertFalse(
        isChildVisible(element, '#sign-in-pending-sync-history-promo-desc'));

    // The promo elements for SIGN_IN_PENDING_SYNCING_TABS state are
    // shown correctly.
    assertTrue(isChildVisible(element, '#sign-in-pending-avatar'));
    assertTrue(isChildVisible(
        element, '#sign-in-pending-sync-history-promo-desc-sync-history-on'));
    assertTrue(isChildVisible(element, '#verify-its-you-button'));
  });

  test('check elements in SYNC_DISABLED sign in state', async () => {
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignedIn,
      tabsSync: SyncState.kDisabled,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    await microtasksFinished();

    // The 'no synced tabs' message should be shown.
    assertTrue(isChildVisible(element, '#noSyncedTabs'));

    // The promo elements are not shown
    assertFalse(isChildVisible(element, '#history-sync-optin'));
    assertFalse(isChildVisible(element, '#sync-history-button'));
    assertFalse(isChildVisible(element, '#verify-its-you-button'));
  });

  test('initializes account info', async () => {
    await testProxy.handler.whenCalled('requestAccountInfo');
    await microtasksFinished();

    assertEquals(
        'Test User',
        element.shadowRoot.querySelector<HTMLElement>(
                              '#account-name')!.textContent.trim());
    assertEquals(
        'test@google.com',
        element.shadowRoot.querySelector<HTMLElement>(
                              '#account-email')!.textContent.trim());
    assertEquals(
        'http://example.com/image.png',
        element.shadowRoot.querySelector<HTMLImageElement>(
                              '#profile-icon')!.src);
  });

  test('updates account info', async () => {
    await testProxy.handler.whenCalled('requestAccountInfo');
    await microtasksFinished();

    const newAccountInfo = {
      name: 'Test User 2',
      email: 'test2@google.com',
      accountImageSrc: 'http://image.com/img2.png',
    };

    testProxy.pageRemote.sendAccountInfo(newAccountInfo);
    await microtasksFinished();

    assertEquals(
        newAccountInfo.name,
        element.shadowRoot.querySelector<HTMLElement>(
                              '#account-name')!.textContent.trim());
    assertEquals(
        newAccountInfo.email,
        element.shadowRoot.querySelector<HTMLElement>(
                              '#account-email')!.textContent.trim());
    assertEquals(
        newAccountInfo.accountImageSrc,
        element.shadowRoot.querySelector<HTMLImageElement>(
                              '#profile-icon')!.src);
  });

  test('calls turnOnHistorySync when button is clicked', async () => {
    // For the sake of diversity, using other signin state in this test,
    // different from WEB_ONLY_SIGN_IN
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignedIn,
      tabsSync: SyncState.kTurnedOff,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    const button =
        element.shadowRoot.querySelector<HTMLElement>('#sync-history-button');
    assertTrue(!!button);
    button.click();

    const accessPoint = await testProxy.handler.whenCalled('turnOnHistorySync');
    assertEquals(AccessPoint.kRecentTabs, accessPoint);
  });

  test('check recorded metrics in pending signin', async () => {
    // The signin pending offered histogram is recorded once.
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignInPending,
      tabsSync: SyncState.kTurnedOff,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(
        1, testProxy.handler.getCallCount('recordSigninPendingOffered'));
    assertEquals(
        AccessPoint.kRecentTabs,
        await testProxy.handler.whenCalled('recordSigninPendingOffered'));

    // Firing a sign in pending state again does not record again.
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignInPending,
      tabsSync: SyncState.kTurnedOn,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(
        1, testProxy.handler.getCallCount('recordSigninPendingOffered'));

    // Signing in and then getting into sign in pending state again records the
    // histogram again.
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignedIn,
      tabsSync: SyncState.kTurnedOn,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    await microtasksFinished();
    testProxy.pageRemote.onIdentityStateChanged({
      signIn: HistorySignInState.kSignInPending,
      tabsSync: SyncState.kTurnedOn,
      historySync: SyncState.kTurnedOff,
    });
    await testProxy.pageRemote.$.flushForTesting();
    await microtasksFinished();

    assertEquals(
        2, testProxy.handler.getCallCount('recordSigninPendingOffered'));
  });
});
// </if>
