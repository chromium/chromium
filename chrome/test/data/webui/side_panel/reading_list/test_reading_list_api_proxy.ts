// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {PageHandlerInterface, ReadLaterEntriesByStatus} from 'chrome://read-later.top-chrome/reading_list.mojom-webui.js';
import type {ClickModifiers} from 'chrome://resources/mojo/ui/base/mojom/window_open_disposition.mojom-webui.js';
import type {Url} from 'chrome://resources/mojo/url/mojom/url.mojom-webui.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestReadingListApiProxy extends TestBrowserProxy implements
    PageHandlerInterface {
  private entries_: ReadLaterEntriesByStatus;

  constructor() {
    super([
      'getReadLaterEntries',
      'openURL',
      'updateReadStatus',
      'addCurrentTab',
      'markCurrentTabAsRead',
      'removeEntry',
      'showContextMenuForURL',
      'updateCurrentPageActionButtonState',
      'showUI',
    ]);

    this.entries_ = {
      unreadEntries: [],
      readEntries: [],
    };
  }

  getReadLaterEntries() {
    this.methodCalled('getReadLaterEntries');
    return Promise.resolve({entries: this.entries_});
  }

  // eslint-disable-next-line @typescript-eslint/naming-convention
  openURL(url: Url, clickModifiers: ClickModifiers) {
    this.methodCalled('openURL', [url, clickModifiers]);
  }

  updateReadStatus(url: Url, read: boolean) {
    this.methodCalled('updateReadStatus', [url, read]);
  }

  addCurrentTab() {
    this.methodCalled('addCurrentTab');
  }

  markCurrentTabAsRead() {
    this.methodCalled('markCurrentTabAsRead');
  }

  removeEntry(url: Url) {
    this.methodCalled('removeEntry', url);
  }

  // eslint-disable-next-line @typescript-eslint/naming-convention
  showContextMenuForURL(url: Url, locationX: number, locationY: number) {
    this.methodCalled('showContextMenuForURL', [url, locationX, locationY]);
  }

  updateCurrentPageActionButtonState() {
    this.methodCalled('updateCurrentPageActionButtonState');
  }

  // eslint-disable-next-line @typescript-eslint/naming-convention
  showUI() {
    this.methodCalled('showUI');
  }

  setEntries(entries: ReadLaterEntriesByStatus) {
    this.entries_ = entries;
  }
}
