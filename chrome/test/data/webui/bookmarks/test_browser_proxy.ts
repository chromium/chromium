// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {BrowserProxy, OpenAllBookmarksContext} from 'chrome://bookmarks/bookmarks.js';
import {BookmarkPromoType, IncognitoAvailability} from 'chrome://bookmarks/bookmarks.js';
import type {WindowOpenDisposition} from 'chrome://resources/mojo/ui/base/mojom/window_open_disposition.mojom-webui.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

/**
 * Test version of the bookmarks browser proxy.
 */
export class TestBookmarksBrowserProxy extends TestBrowserProxy implements
    BrowserProxy {
  private canUploadBookmark_ = false;

  constructor() {
    super([
      'getIncognitoAvailability',
      'getCanEditBookmarks',
      'getCanUploadBookmarkToAccountStorage',
      'recordInHistogram',
      'recordTime',
      'onSingleBookmarkUploadClicked',
      'openBookmarks',
      'undo',
      'redo',
      'getPromoData',
      'onPromoShown',
      'onPromoClicked',
      'onPromoDismissed',
    ]);
  }

  setCanUploadAsAccountBookmark(canUpload: boolean) {
    this.canUploadBookmark_ = canUpload;
  }

  getIncognitoAvailability() {
    this.methodCalled('getIncognitoAvailability');
    return Promise.resolve(IncognitoAvailability.DISABLED);
  }

  getCanEditBookmarks() {
    this.methodCalled('getCanEditBookmarks');
    return Promise.resolve(false);
  }

  getCanUploadBookmarkToAccountStorage(bookmarkId: string) {
    this.methodCalled('getCanUploadBookmarkToAccountStorage', [bookmarkId]);
    return Promise.resolve(this.canUploadBookmark_);
  }

  recordInHistogram(histogram: string, bucket: number, maxBucket: number) {
    this.methodCalled('recordInHistogram', [histogram, bucket, maxBucket]);
  }

  recordTime(histogram: string, time: number) {
    this.methodCalled('recordTime', [histogram, time]);
  }

  onSingleBookmarkUploadClicked(bookmarkId: string) {
    this.methodCalled('onSingleBookmarkUploadClicked', [bookmarkId]);
  }

  openBookmarks(
      idList: string[], disposition: WindowOpenDisposition,
      context: OpenAllBookmarksContext) {
    this.methodCalled('openBookmarks', [idList, disposition, context]);
  }

  undo() {
    this.methodCalled('undo');
  }

  redo() {
    this.methodCalled('redo');
  }

  getPromoData() {
    this.methodCalled('getPromoData');
    return Promise.resolve({
      promoType: BookmarkPromoType.NONE,
      canShow: false,
      promoTitle: '',
      promoSubtitle: '',
      actionButtonText: '',
    });
  }

  onPromoShown() {
    this.methodCalled('onPromoShown');
  }

  onPromoClicked() {
    this.methodCalled('onPromoClicked');
  }

  onPromoDismissed() {
    this.methodCalled('onPromoDismissed');
  }
}
