// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import type {WindowOpenDisposition} from 'chrome://resources/mojo/ui/base/mojom/window_open_disposition.mojom-webui.js';

import {BookmarkPromoType} from './constants.js';
import type {IncognitoAvailability} from './constants.js';

// LINT.IfChange(OpenAllBookmarksContext)
export enum OpenAllBookmarksContext {
  NONE = 0,
  IN_GROUP = 1,
  IN_SPLIT = 2,
}
// LINT.ThenChange(//chrome/browser/ui/webui/bookmarks/bookmarks_message_handler.h:OpenAllBookmarksContext)

// This is the data structure that is received from the browser.
export interface PromoCardData {
  promoType: BookmarkPromoType;
  canShow: boolean;
  promoTitle: string;
  promoSubtitle: string;
  actionButtonText: string;
  promoAvatarUrl?: string;
}

export interface BrowserProxy {
  getIncognitoAvailability(): Promise<IncognitoAvailability>;
  getCanEditBookmarks(): Promise<boolean>;
  getCanUploadBookmarkToAccountStorage(id: string): Promise<boolean>;
  recordInHistogram(histogram: string, bucket: number, maxBucket: number): void;
  recordTime(histogram: string, time: number): void;
  onSingleBookmarkUploadClicked(bookmarkId: string): void;
  openBookmarks(
      idList: string[], disposition: WindowOpenDisposition,
      context: OpenAllBookmarksContext): void;
  undo(): void;
  redo(): void;

  // Promo card functions
  getPromoData(): Promise<PromoCardData>;
  onPromoShown(): void;
  onPromoClicked(): void;
  onPromoDismissed(): void;
}

export class BrowserProxyImpl implements BrowserProxy {
  getIncognitoAvailability() {
    return sendWithPromise<IncognitoAvailability>('getIncognitoAvailability');
  }

  getCanEditBookmarks() {
    return sendWithPromise<boolean>('getCanEditBookmarks');
  }

  getCanUploadBookmarkToAccountStorage(id: string) {
    // <if expr="enable_bookmarks_single_upload">
    return sendWithPromise<boolean>('getCanUploadBookmarkToAccountStorage', id);
    // </if>
    // <if expr="not enable_bookmarks_single_upload">
    // Per-item account upload is only supported on non-Android platforms.
    void id;
    return Promise.resolve(false);
    // </if>
  }

  recordInHistogram(histogram: string, bucket: number, maxBucket: number) {
    chrome.send(
        'metricsHandler:recordInHistogram', [histogram, bucket, maxBucket]);
  }

  recordTime(histogram: string, time: number) {
    chrome.send('metricsHandler:recordTime', [histogram, time]);
  }

  onSingleBookmarkUploadClicked(bookmarkId: string) {
    chrome.send('onSingleBookmarkUploadClicked', [bookmarkId]);
  }

  openBookmarks(
      idList: string[], disposition: WindowOpenDisposition,
      context: OpenAllBookmarksContext): void {
    chrome.send('openBookmarks', [idList, disposition, context]);
  }

  undo(): void {
    chrome.send('undo');
  }

  redo(): void {
    chrome.send('redo');
  }

  getPromoData(): Promise<PromoCardData> {
    // <if expr="enable_bookmarks_promo">
    return sendWithPromise<PromoCardData>('getPromoData');
    // </if>
    // <if expr="not enable_bookmarks_promo">
    // TODO(b/587475184): Support <promo-card> promos on Android.
    return Promise.resolve({
      promoType: BookmarkPromoType.NONE,
      canShow: false,
      promoTitle: '',
      promoSubtitle: '',
      actionButtonText: '',
    });
    // </if>
  }

  onPromoShown(): void {
    chrome.send('onPromoShown');
  }

  onPromoClicked(): void {
    chrome.send('onPromoClicked');
  }

  onPromoDismissed(): void {
    chrome.send('onPromoDismissed');
  }

  static getInstance(): BrowserProxy {
    return instance || (instance = new BrowserProxyImpl());
  }

  static setInstance(obj: BrowserProxy) {
    instance = obj;
  }
}

let instance: BrowserProxy|null = null;
