// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {BookmarksPageRemote, BookmarksTreeNode, SortOrder, ViewType} from 'chrome://bookmarks-side-panel.top-chrome/bookmarks.mojom-webui.js';
import {BookmarksPageCallbackRouter} from 'chrome://bookmarks-side-panel.top-chrome/bookmarks.mojom-webui.js';
import type {BookmarksApiProxy} from 'chrome://bookmarks-side-panel.top-chrome/bookmarks_api_proxy.js';
import type {ClickModifiers} from 'chrome://resources/mojo/ui/base/mojom/window_open_disposition.mojom-webui.js';
import {FakeChromeEvent} from 'chrome://webui-test/fake_chrome_event.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestBookmarksApiProxy extends TestBrowserProxy implements
    BookmarksApiProxy {
  private allBookmarks_: BookmarksTreeNode[] = [];
  pageCallbackRouter: BookmarksPageCallbackRouter;
  callbackRouterRemote: BookmarksPageRemote;

  callbackRouter: {
    onTabActivated: FakeChromeEvent,
    onTabUpdated: FakeChromeEvent,
  };

  constructor() {
    super([
      'getActiveUrl',
      'getIncognitoAvailableCount',
      'isActiveTabInSplit',
      'bookmarkCurrentTabInFolder',
      'openBookmark',
      'contextMenuOpenBookmarkInNewTab',
      'contextMenuOpenBookmarkInNewWindow',
      'contextMenuOpenBookmarkInOffTheRecordWindow',
      'contextMenuOpenBookmarkInNewTabGroup',
      'contextMenuOpenBookmarkInSplitView',
      'contextMenuEdit',
      'contextMenuMove',
      'contextMenuAddToBookmarksBar',
      'contextMenuRemoveFromBookmarksBar',
      'contextMenuDelete',
      'createFolder',
      'deleteBookmarks',
      'dropBookmarks',
      'renameBookmark',
      'setSortOrder',
      'setViewType',
      'showUi',
      'undo',
      'getAllBookmarks',
    ]);

    this.callbackRouter = {
      onTabActivated: new FakeChromeEvent(),
      onTabUpdated: new FakeChromeEvent(),
    };

    this.pageCallbackRouter = new BookmarksPageCallbackRouter();
    this.callbackRouterRemote =
        this.pageCallbackRouter.$.bindNewPipeAndPassRemote();
  }

  getActiveUrl() {
    this.methodCalled('getActiveUrl');
    return Promise.resolve('http://www.test.com');
  }

  getIncognitoAvailableCount(ids: string[]) {
    this.methodCalled('getIncognitoAvailableCount', ids);
    return Promise.resolve({incognitoCount: 1});
  }

  isActiveTabInSplit() {
    this.methodCalled('isActiveTabInSplit');
    return Promise.resolve(false);
  }

  bookmarkCurrentTabInFolder() {
    this.methodCalled('bookmarkCurrentTabInFolder');
  }

  openBookmark(id: string, depth: number, clickModifiers: ClickModifiers) {
    this.methodCalled('openBookmark', id, depth, clickModifiers);
  }

  contextMenuOpenBookmarkInNewTab(ids: string[]) {
    this.methodCalled('contextMenuOpenBookmarkInNewTab', ids);
  }

  contextMenuOpenBookmarkInNewWindow(ids: string[]) {
    this.methodCalled('contextMenuOpenBookmarkInNewWindow', ids);
  }

  contextMenuOpenBookmarkInOffTheRecordWindow(ids: string[]) {
    this.methodCalled('contextMenuOpenBookmarkInOffTheRecordWindow', ids);
  }

  contextMenuOpenBookmarkInNewTabGroup(ids: string[]) {
    this.methodCalled('contextMenuOpenBookmarkInNewTabGroup', ids);
  }

  contextMenuOpenBookmarkInSplitView(ids: string[]) {
    this.methodCalled('contextMenuOpenBookmarkInSplitView', ids);
  }

  contextMenuEdit(ids: string[]) {
    this.methodCalled('contextMenuEdit', ids);
  }

  contextMenuMove(ids: string[]) {
    this.methodCalled('contextMenuMove', ids);
  }

  contextMenuAddToBookmarksBar(id: string) {
    this.methodCalled('contextMenuAddToBookmarksBar', id);
  }

  contextMenuRemoveFromBookmarksBar(id: string) {
    this.methodCalled('contextMenuRemoveFromBookmarksBar', id);
  }

  contextMenuDelete(ids: string[]) {
    this.methodCalled('contextMenuDelete', ids);
  }

  createFolder(parentId: string, title: string):
      Promise<{newFolderId: string}> {
    this.methodCalled('createFolder', parentId, title);
    return Promise.resolve({newFolderId: '0'});
  }

  deleteBookmarks(ids: string[]) {
    this.methodCalled('deleteBookmarks', ids);
    return Promise.resolve();
  }

  dropBookmarks(parentId: string) {
    this.methodCalled('dropBookmarks', parentId);
    return Promise.resolve();
  }

  renameBookmark(id: string, title: string) {
    this.methodCalled('renameBookmark', id, title);
  }

  setSortOrder(sortOrder: SortOrder) {
    this.methodCalled('setSortOrder', sortOrder);
  }

  setViewType(viewType: ViewType) {
    this.methodCalled('setViewType', viewType);
  }

  showUi() {
    this.methodCalled('showUi');
  }

  undo() {
    this.methodCalled('undo');
  }

  setAllBookmarks(allBookmarks: BookmarksTreeNode[]) {
    this.allBookmarks_ = allBookmarks;
  }

  getAllBookmarks(): Promise<{nodes: BookmarksTreeNode[]}> {
    this.methodCalled('getAllBookmarks');
    return Promise.resolve({nodes: this.allBookmarks_});
  }
}
