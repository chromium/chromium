// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {BookmarkManagerApiProxyAndroid, BrowserProxyImpl, OpenAllBookmarksContext} from 'chrome://bookmarks/bookmarks.js';
import {WindowOpenDisposition} from 'chrome://resources/mojo/ui/base/mojom/window_open_disposition.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse} from 'chrome://webui-test/chai_assert.js';

import {TestBookmarksBrowserProxy} from './test_browser_proxy.js';

suite('BookmarkManagerApiProxyAndroid', function() {
  let proxy: BookmarkManagerApiProxyAndroid;
  let browserProxy: TestBookmarksBrowserProxy;

  setup(function() {
    browserProxy = new TestBookmarksBrowserProxy();
    BrowserProxyImpl.setInstance(browserProxy);
    proxy = new BookmarkManagerApiProxyAndroid();
  });

  test('openInNewWindow maps regular and incognito dispositions', async () => {
    proxy.openInNewWindow(['1', '2'], false);
    assertDeepEquals(
        [
          ['1', '2'],
          WindowOpenDisposition.kNewWindow,
          OpenAllBookmarksContext.NONE,
        ],
        await browserProxy.whenCalled('openBookmarks'));

    browserProxy.resetResolver('openBookmarks');
    proxy.openInNewWindow(['3'], true);
    assertDeepEquals(
        [
          ['3'],
          WindowOpenDisposition.kOffTheRecord,
          OpenAllBookmarksContext.NONE,
        ],
        await browserProxy.whenCalled('openBookmarks'));
  });

  test('openInNewTab maps active, background, and split params', async () => {
    proxy.openInNewTab('1', {active: true});
    assertDeepEquals(
        [
          ['1'],
          WindowOpenDisposition.kNewForegroundTab,
          OpenAllBookmarksContext.NONE,
        ],
        await browserProxy.whenCalled('openBookmarks'));

    browserProxy.resetResolver('openBookmarks');
    proxy.openInNewTab('2', {active: false});
    assertDeepEquals(
        [
          ['2'],
          WindowOpenDisposition.kNewBackgroundTab,
          OpenAllBookmarksContext.NONE,
        ],
        await browserProxy.whenCalled('openBookmarks'));

    browserProxy.resetResolver('openBookmarks');
    proxy.openInNewTab('3');
    assertDeepEquals(
        [
          ['3'],
          WindowOpenDisposition.kNewBackgroundTab,
          OpenAllBookmarksContext.NONE,
        ],
        await browserProxy.whenCalled('openBookmarks'));

    browserProxy.reset();
    proxy.openInNewTab('4', {active: true, split: true});
    assertEquals(0, browserProxy.getCallCount('openBookmarks'));
  });

  test('openInNewTabGroup maps to IN_GROUP context', async () => {
    proxy.openInNewTabGroup(['1', '2']);
    assertDeepEquals(
        [
          ['1', '2'],
          WindowOpenDisposition.kNewBackgroundTab,
          OpenAllBookmarksContext.IN_GROUP,
        ],
        await browserProxy.whenCalled('openBookmarks'));
  });

  test('unsupported extension stubs return false', async () => {
    assertFalse(await proxy.canPaste('1'));
    assertFalse(await proxy.isActiveTabInSplit());
  });
});
