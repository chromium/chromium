// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://history/history.js';

import type {HistoryItemElement} from 'chrome://history/history.js';
import {BrowserProxyImpl, CriticalActionType} from 'chrome://history/history.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {pressAndReleaseKeyOn} from 'chrome://webui-test/keyboard_mock_interactions.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestHistoryBrowserProxy} from './test_browser_proxy.js';
import {createHistoryEntry} from './test_util.js';

suite('<history-item> focus test', function() {
  let item: HistoryItemElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    BrowserProxyImpl.setInstance(new TestHistoryBrowserProxy());

    item = document.createElement('history-item');
    item.item = createHistoryEntry('2016-03-16 10:00', 'http://www.google.com');
    document.body.appendChild(item);
  });

  test('refocus checkbox on click', async () => {
    await microtasksFinished();
    item.$.menuButton.focus();
    assertEquals(item.$.menuButton, item.shadowRoot.activeElement);

    const whenCheckboxSelected =
        eventToPromise('history-checkbox-select', item);
    item.$.timeAccessed.click();

    await whenCheckboxSelected;
    assertEquals(item.$.checkbox, item.shadowRoot.activeElement);
  });

  test('RemovingBookmarkMovesFocus', async () => {
    item.item = Object.assign({}, item.item, {starred: true});
    await microtasksFinished();

    // Mimic using tab keys to move focus to the bookmark star. This is needed
    // to allow FocusRowBehavior to realize focus has already been moved into
    // the item. Otherwise, FocusRowBehavior will see that it newly received
    // focus and attempt to move the focus to the first focusable item since
    // the bookmark star is not in the focus order.
    item.$.checkbox.focus();
    item.$.link.focus();
    const star = item.shadowRoot.querySelector<HTMLElement>('#bookmark-star');
    assertTrue(!!star);
    star.focus();
    star.click();

    // Check that focus is shifted to overflow menu icon.
    assertEquals(item.shadowRoot.activeElement, item.$.menuButton);
  });

  test('FocusRowNavigatesCriticalActionRows', async () => {
    const wasCriticalActionsEnabled =
        loadTimeData.getBoolean('isCriticalActionsEnabled');
    loadTimeData.overrideValues({isCriticalActionsEnabled: true});
    try {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      item = document.createElement('history-item');
      const entry =
          createHistoryEntry('2016-03-16 10:00', 'http://www.google.com');
      const visitTime = new Date(entry.time);
      entry.criticalActions = [
        {
          id: 'action-0',
          label: 'Filled contact info',
          tooltip: 'Go to contact info',
          serviceLinkoutUrl: 'chrome://settings/addresses',
          actionType: CriticalActionType.kFormFill,
          canOpenChat: false,
          visitTime,
          isFirstInVisit: true,
        },
        {
          id: 'action-1',
          label: 'Used a WebMCP tool',
          tooltip: 'Website actions',
          serviceLinkoutUrl: null,
          actionType: CriticalActionType.kWebMcpTool,
          canOpenChat: false,
          visitTime,
          isFirstInVisit: false,
        },
        {
          id: 'action-2',
          label: 'Downloaded a file',
          tooltip: 'Go to downloads',
          serviceLinkoutUrl: 'chrome://downloads',
          actionType: CriticalActionType.kDownload,
          canOpenChat: false,
          visitTime,
          isFirstInVisit: false,
        },
      ];
      item.item = entry;
      document.body.appendChild(item);
      await microtasksFinished();

      const expandButton =
          item.shadowRoot.querySelector<HTMLElement>('#expand-button');
      assertTrue(!!expandButton);
      expandButton.click();
      await microtasksFinished();

      const linkout0 = item.shadowRoot.querySelector<HTMLElement>(
          '#critical-action-service-linkout-0');
      const label1 = item.shadowRoot.querySelector<HTMLElement>(
          '#critical-action-label-1');
      const linkout2 = item.shadowRoot.querySelector<HTMLElement>(
          '#critical-action-service-linkout-2');
      assertTrue(!!linkout0);
      assertTrue(!!label1);
      assertTrue(!!linkout2);

      // ArrowRight visits each row: the linkout buttons, and the label of the
      // row without a linkout as a non-actionable stop.
      expandButton.focus();
      pressAndReleaseKeyOn(expandButton, 39, [], 'ArrowRight');
      await microtasksFinished();
      assertEquals(linkout0, item.shadowRoot.activeElement);

      pressAndReleaseKeyOn(linkout0, 39, [], 'ArrowRight');
      await microtasksFinished();
      assertEquals(label1, item.shadowRoot.activeElement);

      pressAndReleaseKeyOn(label1, 39, [], 'ArrowRight');
      await microtasksFinished();
      assertEquals(linkout2, item.shadowRoot.activeElement);

      pressAndReleaseKeyOn(linkout2, 39, [], 'ArrowRight');
      await microtasksFinished();
      assertEquals(item.$.menuButton, item.shadowRoot.activeElement);

      // ArrowLeft walks back the same way.
      pressAndReleaseKeyOn(item.$.menuButton, 37, [], 'ArrowLeft');
      await microtasksFinished();
      assertEquals(linkout2, item.shadowRoot.activeElement);

      pressAndReleaseKeyOn(linkout2, 37, [], 'ArrowLeft');
      await microtasksFinished();
      assertEquals(label1, item.shadowRoot.activeElement);
    } finally {
      loadTimeData.overrideValues(
          {isCriticalActionsEnabled: wasCriticalActionsEnabled});
    }
  });

  test('FocusRowNavigatesCriticalActionOpenChatButtons', async () => {
    const previousValues = {
      isCriticalActionsEnabled:
          loadTimeData.getBoolean('isCriticalActionsEnabled'),
      isCriticalActionsActionLevelChatLinkoutsEnabled: loadTimeData.getBoolean(
          'isCriticalActionsActionLevelChatLinkoutsEnabled'),
    };
    loadTimeData.overrideValues({
      isCriticalActionsEnabled: true,
      isCriticalActionsActionLevelChatLinkoutsEnabled: true,
    });
    try {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      item = document.createElement('history-item');
      const entry =
          createHistoryEntry('2016-03-16 10:00', 'http://www.google.com');
      const visitTime = new Date(entry.time);
      entry.criticalActions = [
        {
          id: 'action-0',
          label: 'Filled contact info',
          tooltip: 'Go to contact info',
          serviceLinkoutUrl: 'chrome://settings/addresses',
          actionType: CriticalActionType.kFormFill,
          canOpenChat: true,
          visitTime,
          isFirstInVisit: true,
        },
        {
          id: 'action-1',
          label: 'Used a WebMCP tool',
          tooltip: 'Website actions',
          serviceLinkoutUrl: null,
          actionType: CriticalActionType.kWebMcpTool,
          canOpenChat: true,
          visitTime,
          isFirstInVisit: false,
        },
      ];
      item.item = entry;
      document.body.appendChild(item);
      await microtasksFinished();

      const expandButton =
          item.shadowRoot.querySelector<HTMLElement>('#expand-button');
      assertTrue(!!expandButton);
      expandButton.click();
      await microtasksFinished();

      const chat0 = item.shadowRoot.querySelector<HTMLElement>(
          '#critical-action-chat-linkout-0');
      const linkout0 = item.shadowRoot.querySelector<HTMLElement>(
          '#critical-action-service-linkout-0');
      const chat1 = item.shadowRoot.querySelector<HTMLElement>(
          '#critical-action-chat-linkout-1');
      assertTrue(!!chat0);
      assertTrue(!!linkout0);
      assertTrue(!!chat1);

      // Each row's Open chat button comes before its linkout button.
      expandButton.focus();
      pressAndReleaseKeyOn(expandButton, 39, [], 'ArrowRight');
      await microtasksFinished();
      assertEquals(chat0, item.shadowRoot.activeElement);

      pressAndReleaseKeyOn(chat0, 39, [], 'ArrowRight');
      await microtasksFinished();
      assertEquals(linkout0, item.shadowRoot.activeElement);

      pressAndReleaseKeyOn(linkout0, 39, [], 'ArrowRight');
      await microtasksFinished();
      assertEquals(chat1, item.shadowRoot.activeElement);

      pressAndReleaseKeyOn(chat1, 39, [], 'ArrowRight');
      await microtasksFinished();
      assertEquals(item.$.menuButton, item.shadowRoot.activeElement);

      pressAndReleaseKeyOn(item.$.menuButton, 37, [], 'ArrowLeft');
      await microtasksFinished();
      assertEquals(chat1, item.shadowRoot.activeElement);
    } finally {
      loadTimeData.overrideValues(previousValues);
    }
  });
});
