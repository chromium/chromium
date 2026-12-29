// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/history/history.js';

import type {HistorySyncedDeviceManagerElement} from 'chrome/browser/resources/history/history.js';
import {BrowserProxyImpl, HistorySignInState, SyncState} from 'chrome/browser/resources/history/history.js';
import {assertEquals, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {TestHistoryBrowserProxy} from 'chrome/test/data/webui/history/test_browser_proxy.js';
import {createSession, createWindow} from 'chrome/test/data/webui/history/test_util.js';
import {pressAndReleaseKeyOn} from 'chrome/test/data/webui/keyboard_mock_interactions.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import {getDeepActiveElement} from 'ui/webui/resources/js/util.js';

suite('<history-synced-device-manager>', function() {
  let element: HistorySyncedDeviceManagerElement;
  let testProxy: TestHistoryBrowserProxy;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);
    testProxy.setInitialIdentityState({
      signIn: HistorySignInState.kSignedIn,
      tabsSync: SyncState.kTurnedOn,
      historySync: SyncState.kTurnedOff,
    });
    element = document.createElement('history-synced-device-manager');
    element.searchTerm = '';
    document.body.appendChild(element);
  });

  test('focus and keyboard nav', async () => {
    async function waitForFocusGridUpdate() {
      await microtasksFinished();
      // Wait for debounced focus grid update.
      await new Promise(resolve => setTimeout(resolve));
    }

    const sessionList = [
      createSession(
          'Nexus 5',
          [createWindow(['http://www.example.com', 'http://www.google.com'])]),
      createSession('Pixel C', [createWindow(['http://www.badssl.com'])]),
      createSession('Potato', [createWindow(['http://www.wikipedia.org'])]),
    ];

    element.sessionList = sessionList;
    await waitForFocusGridUpdate();

    let cards =
        element.shadowRoot.querySelectorAll('history-synced-device-card');
    assertTrue(!!cards[0]);
    assertTrue(!!cards[1]);

    let focused = cards[0].$.menuButton;
    focused.focus();

    // Go to the collapse button.
    pressAndReleaseKeyOn(focused, 39, [], 'ArrowRight');
    focused = cards[0].$.collapseButton;
    assertEquals(focused, getDeepActiveElement());

    // Go to the first url.
    pressAndReleaseKeyOn(focused, 40, [], 'ArrowDown');
    focused =
        cards[0].shadowRoot.querySelectorAll<HTMLElement>('.website-link')[0]!;
    assertEquals(focused, getDeepActiveElement());

    // Collapse the first card.
    pressAndReleaseKeyOn(focused, 38, [], 'ArrowUp');
    focused = cards[0].$.collapseButton;
    assertEquals(focused, getDeepActiveElement());
    focused.click();
    await waitForFocusGridUpdate();

    // Pressing down goes to the next card.
    pressAndReleaseKeyOn(focused, 40, [], 'ArrowDown');
    focused = cards[1].$.collapseButton;
    assertEquals(focused, getDeepActiveElement());

    // Expand the first card.
    pressAndReleaseKeyOn(focused, 38, [], 'ArrowUp');
    focused = cards[0].$.collapseButton;
    assertEquals(focused, getDeepActiveElement());
    focused.click();
    await waitForFocusGridUpdate();

    // First card's urls are focusable again.
    pressAndReleaseKeyOn(focused, 40, [], 'ArrowDown');
    focused =
        cards[0].shadowRoot.querySelectorAll<HTMLElement>('.website-link')[0]!;
    assertEquals(focused, getDeepActiveElement());

    // Remove the second URL from the first card.
    sessionList[0]!.windows[0]!.tabs.splice(1, 1);
    element.sessionList = sessionList.slice();
    await waitForFocusGridUpdate();

    cards = element.shadowRoot.querySelectorAll('history-synced-device-card');
    assertTrue(!!cards[0]);
    assertTrue(!!cards[1]);

    // Go to the next card's menu buttons.
    pressAndReleaseKeyOn(focused, 40, [], 'ArrowDown');
    focused = cards[1].$.collapseButton;
    assertEquals(focused, getDeepActiveElement());

    pressAndReleaseKeyOn(focused, 38, [], 'ArrowUp');
    focused =
        cards[0].shadowRoot.querySelectorAll<HTMLElement>('.website-link')[0]!;
    assertEquals(focused, getDeepActiveElement());

    // Remove the second card.
    sessionList.splice(1, 1);
    element.sessionList = sessionList.slice();
    await waitForFocusGridUpdate();

    cards = element.shadowRoot.querySelectorAll('history-synced-device-card');
    assertTrue(!!cards[1]);

    // Pressing down goes to the next card.
    pressAndReleaseKeyOn(focused, 40, [], 'ArrowDown');
    focused = cards[1].$.collapseButton;
    assertEquals(focused, getDeepActiveElement());
  });
});
