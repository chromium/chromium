// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {BookmarkManagerApiProxy, OpenInNewTabParams} from 'chrome://bookmarks/bookmarks.js';
import {FakeChromeEvent} from 'chrome://webui-test/fake_chrome_event.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestBookmarkManagerApiProxy extends TestBrowserProxy implements
    BookmarkManagerApiProxy {
  onDragEnter = new FakeChromeEvent();
  onDragLeave = new FakeChromeEvent();
  private canPaste_ = false;

  constructor() {
    super([
      'canPaste',
      'copy',
      'cut',
      'drop',
      'exportBookmarks',
      'importBookmarks',
      'isActiveTabInSplit',
      'openInNewTab',
      'openInNewWindow',
      'openInNewTabGroup',
      'paste',
      'removeTrees',
      'sortChildren',
      'startDrag',
    ]);
  }

  setCanPaste(canPaste: boolean) {
    this.canPaste_ = canPaste;
  }

  drop(parentId: string, index?: number) {
    this.methodCalled('drop', [parentId, index]);
    return Promise.resolve();
  }

  startDrag(
      idList: string[], _dragNodeIndex: number, _isFromTouch: boolean,
      _x: number, _y: number) {
    this.methodCalled('startDrag', idList);
  }

  removeTrees(idList: string[]) {
    this.methodCalled('removeTrees', idList);
    return Promise.resolve();
  }

  canPaste(_parentId: string) {
    this.methodCalled('canPaste');
    return Promise.resolve(this.canPaste_);
  }

  isActiveTabInSplit() {
    this.methodCalled('isActiveTabInSplit');
    return Promise.resolve(false);
  }

  openInNewWindow(idList: string[], incognito: boolean) {
    this.methodCalled('openInNewWindow', [idList, incognito]);
  }

  openInNewTab(id: string, params?: OpenInNewTabParams) {
    this.methodCalled('openInNewTab', [id, params]);
  }

  openInNewTabGroup(idList: string[]) {
    this.methodCalled('openInNewTabGroup', [idList]);
  }

  cut(idList: string[]) {
    this.methodCalled('cut', idList);
    return Promise.resolve();
  }

  paste(parentId: string, _selectedIdList?: string[]) {
    this.methodCalled('paste', parentId);
    return Promise.resolve();
  }

  copy(idList: string[]) {
    this.methodCalled('copy', idList);
    return Promise.resolve();
  }

  sortChildren(parentId: string) {
    this.methodCalled('sortChildren', parentId);
  }

  importBookmarks() {
    this.methodCalled('importBookmarks');
    return Promise.resolve();
  }

  exportBookmarks() {
    this.methodCalled('exportBookmarks');
    return Promise.resolve();
  }
}
