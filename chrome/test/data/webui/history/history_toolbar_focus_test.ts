// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/history/history.js';

import type {HistoryAppElement} from 'chrome/browser/resources/history/history.js';
import {BrowserProxyImpl} from 'chrome/browser/resources/history/history.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {TestHistoryBrowserProxy} from 'chrome/test/data/webui/history/test_browser_proxy.js';
import {pressAndReleaseKeyOn} from 'chrome/test/data/webui/keyboard_mock_interactions.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import {isMac} from 'ui/webui/resources/js/platform.js';

suite('<history-toolbar>', function() {
  let app: HistoryAppElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    window.history.replaceState({}, '', '/');
    BrowserProxyImpl.setInstance(new TestHistoryBrowserProxy());

    app = document.createElement('history-app');
    document.body.appendChild(app);
  });

  test('search bar is focused on load in wide mode', async () => {
    app.$.toolbar.$.mainToolbar.narrow = false;

    await microtasksFinished();

    // Ensure the search bar is focused on load.
    assertTrue(app.$.toolbar.$.mainToolbar.getSearchField().isSearchFocused());
  });

  test('search bar is not focused on load in narrow mode', async () => {
    app.$.toolbar.$.mainToolbar.narrow = true;

    await microtasksFinished();
    // Ensure the search bar is focused on load.
    assertFalse(app.$.toolbar.$.mainToolbar.getSearchField().isSearchFocused());
  });

  test('shortcuts to open search field', async function() {
    const field = app.$.toolbar.$.mainToolbar.getSearchField();
    field.blur();
    assertFalse(field.showingSearch);

    const modifier = isMac ? 'meta' : 'ctrl';
    pressAndReleaseKeyOn(document.body, 70, modifier, 'f');
    await field.updateComplete;
    assertTrue(field.showingSearch);
    assertEquals(field.$.searchInput, field.shadowRoot.activeElement);

    pressAndReleaseKeyOn(field.$.searchInput, 27, [], 'Escape');
    await field.updateComplete;
    assertFalse(field.showingSearch, 'Pressing escape closes field.');
    assertNotEquals(field.$.searchInput, field.shadowRoot.activeElement);
  });
});
