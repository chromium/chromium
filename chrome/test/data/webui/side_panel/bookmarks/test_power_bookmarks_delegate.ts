// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {PowerBookmarksDelegate} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_service.js';
import type {BookmarksTreeNode} from 'chrome/browser/ui/webui/side_panel/bookmarks/bookmarks.mojom-webui.js';
import {TestBrowserProxy} from 'chrome/test/data/webui/test_browser_proxy.js';
import type {BookmarkProductInfo} from 'ui/webui/resources/cr_components/commerce/shared.mojom-webui.js';

export class TestPowerBookmarksDelegate extends TestBrowserProxy implements
    PowerBookmarksDelegate {
  constructor() {
    super([
      'setCurrentUrl',
      'setImageUrl',
      'onBookmarksLoaded',
      'onBookmarkChanged',
      'onBookmarkAdded',
      'onBookmarkMoved',
      'onBookmarkRemoved',
      'getTrackedProductInfos',
      'getAvailableProductInfos',
      'getProductImageUrl',
    ]);
  }

  setCurrentUrl(url: string|undefined) {
    this.methodCalled('setCurrentUrl', url);
  }

  setImageUrl(bookmark: BookmarksTreeNode, url: string) {
    this.methodCalled('setImageUrl', bookmark, url);
  }

  onBookmarksLoaded() {
    this.methodCalled('onBookmarksLoaded');
  }

  onBookmarkChanged(id: string, urlChanged: boolean) {
    this.methodCalled('onBookmarkChanged', id, urlChanged);
  }

  onBookmarkAdded(bookmark: BookmarksTreeNode, parent: BookmarksTreeNode) {
    this.methodCalled('onBookmarkAdded', bookmark, parent);
  }

  onBookmarkMoved(
      bookmark: BookmarksTreeNode, oldParent: BookmarksTreeNode,
      newParent: BookmarksTreeNode) {
    this.methodCalled('onBookmarkMoved', bookmark, oldParent, newParent);
  }

  onBookmarkRemoved(bookmark: BookmarksTreeNode) {
    this.methodCalled('onBookmarkRemoved', bookmark);
  }

  getTrackedProductInfos() {
    this.methodCalled('getTrackedProductInfos');
    return {};
  }

  getAvailableProductInfos() {
    this.methodCalled('getAvailableProductInfos');
    return new Map<string, BookmarkProductInfo>();
  }

  getProductImageUrl(bookmark: BookmarksTreeNode) {
    this.methodCalled('getProductImageUrl', bookmark);
    return '';
  }
}
