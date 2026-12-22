// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_list_header.js';

import {BookmarksApiProxyImpl} from 'chrome/browser/resources/side_panel/bookmarks/bookmarks_api_proxy.js';
import type {PowerBookmarksListHeaderElement} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_list_header.js';
import {PowerBookmarksService} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_service.js';
import {SortOrder} from 'chrome/browser/ui/webui/side_panel/bookmarks/bookmarks.mojom-webui.js';
import {assertFalse, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {TestBookmarksApiProxy} from 'chrome/test/data/webui/side_panel/bookmarks/test_bookmarks_api_proxy.js';
import {TestPowerBookmarksDelegate} from 'chrome/test/data/webui/side_panel/bookmarks/test_power_bookmarks_delegate.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

suite('SidePanelPowerBookmarksListHeaderTest', () => {
  let header: PowerBookmarksListHeaderElement;
  let bookmarksApi: TestBookmarksApiProxy;
  let delegate: TestPowerBookmarksDelegate;
  let service: PowerBookmarksService;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    bookmarksApi = new TestBookmarksApiProxy();
    BookmarksApiProxyImpl.setInstance(bookmarksApi);

    delegate = new TestPowerBookmarksDelegate();
    service = new PowerBookmarksService(delegate);
    PowerBookmarksService.setInstance(service);

    loadTimeData.overrideValues({
      sortOrder: SortOrder.kNewest,
    });

    header = document.createElement('power-bookmarks-list-header');
    document.body.appendChild(header);
  });

  test('SortMenuClosesOnFocusout', async () => {
    // Open sort menu.
    const sortButton =
        header.shadowRoot.querySelector<HTMLElement>('.sort-menu-button');
    assertTrue(!!sortButton);
    sortButton.click();
    await microtasksFinished();

    const sortMenu = header.$.sortMenu;
    assertTrue(sortMenu.open);

    // Simulate blur by dispatching focusout event with relatedTarget outside
    // the menu.
    const event = new FocusEvent('focusout', {
      relatedTarget: document.body,
    });
    sortMenu.dispatchEvent(event);

    await microtasksFinished();

    assertFalse(sortMenu.open);
  });
});
