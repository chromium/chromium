// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import type {ChromeEvent} from '/tools/typescript/definitions/chrome_event.js';
import {WindowOpenDisposition} from 'chrome://resources/mojo/ui/base/mojom/window_open_disposition.mojom-webui.js';

import {BrowserProxyImpl, OpenAllBookmarksContext} from './browser_proxy.js';

export interface OpenInNewTabParams {
  active?: boolean;
  split?: boolean;
}

export interface BookmarkManagerApiProxy {
  onDragEnter:
      ChromeEvent<(p1: chrome.bookmarkManagerPrivate.DragData) => void>;
  onDragLeave: ChromeEvent<() => void>;

  drop(parentId: string, index?: number): Promise<void>;
  startDrag(
      idList: string[], dragNodeIndex: number, isFromTouch: boolean, x: number,
      y: number): void;
  removeTrees(idList: string[]): Promise<void>;
  canPaste(parentId: string): Promise<boolean>;
  isActiveTabInSplit(): Promise<boolean>;
  openInNewWindow(idList: string[], incognito: boolean): void;
  openInNewTab(id: string, params?: OpenInNewTabParams): void;
  openInNewTabGroup(idList: string[]): void;
  cut(idList: string[]): Promise<void>;
  paste(parentId: string, selectedIdList?: string[]): Promise<void>;
  copy(idList: string[]): Promise<void>;
  sortChildren(parentId: string): void;
  importBookmarks(): Promise<void>;
  exportBookmarks(): Promise<void>;
}

function createNoopChromeEvent<ListenerType>(): ChromeEvent<ListenerType> {
  return {
    addListener() {},
    removeListener() {},
  };
}

// `chrome.bookmarkManagerPrivate` is not exposed on Android (see
// `chrome/common/extensions/api/_api_features.json`). Route bookmark-opening
// actions through `BrowserProxy.openBookmarks()` (whose legacy numeric IDs are
// resolved by `BookmarksMessageHandlerAndroid::ResolveBookmarkNode()`) and stub
// out extension-only APIs until native replacements are implemented. Exported
// unconditionally so Desktop Mocha tests can exercise the argument mapping.
// TODO(crbug.com/573205576): Implement drag-and-drop, clipboard, and
// sort/import/export on Android.
export class BookmarkManagerApiProxyAndroid implements BookmarkManagerApiProxy {
  onDragEnter = createNoopChromeEvent<
      (p1: chrome.bookmarkManagerPrivate.DragData) => void>();
  onDragLeave = createNoopChromeEvent<() => void>();

  drop(_parentId: string, _index?: number) {
    return Promise.resolve();
  }

  startDrag(
      _idList: string[], _dragNodeIndex: number, _isFromTouch: boolean,
      _x: number, _y: number) {}

  removeTrees(_idList: string[]) {
    return Promise.resolve();
  }

  canPaste(_parentId: string) {
    return Promise.resolve(false);
  }

  isActiveTabInSplit() {
    return Promise.resolve(false);
  }

  openInNewWindow(idList: string[], incognito: boolean) {
    // TODO(crbug.com/573205576): Gate `OPEN_NEW_WINDOW` on multi-window
    // availability (when `OpenUrlsInNewWindow()` cannot create a window),
    // revisit multi-URL Incognito fallback on single-window form factors, and
    // use Android-specific menu strings (single-URL `kOffTheRecord` opens an
    // Incognito tab rather than a window).
    const disposition = incognito ? WindowOpenDisposition.kOffTheRecord :
                                    WindowOpenDisposition.kNewWindow;
    BrowserProxyImpl.getInstance().openBookmarks(
        idList, disposition, OpenAllBookmarksContext.NONE);
  }

  openInNewTab(id: string, params?: OpenInNewTabParams) {
    if (params?.split) {
      // Split view is unsupported on Android.
      return;
    }
    // Assumes `chrome://bookmarks` runs in its own tab across form factors
    // (matching desktop); unlike native Android phone bookmarks, opening an
    // item launches a foreground tab rather than navigating the current tab.
    const disposition = params?.active ?
        WindowOpenDisposition.kNewForegroundTab :
        WindowOpenDisposition.kNewBackgroundTab;
    BrowserProxyImpl.getInstance().openBookmarks(
        [id], disposition, OpenAllBookmarksContext.NONE);
  }

  openInNewTabGroup(idList: string[]) {
    BrowserProxyImpl.getInstance().openBookmarks(
        idList, WindowOpenDisposition.kNewBackgroundTab,
        OpenAllBookmarksContext.IN_GROUP);
  }

  cut(_idList: string[]) {
    return Promise.resolve();
  }

  paste(_parentId: string, _selectedIdList?: string[]) {
    return Promise.resolve();
  }

  copy(_idList: string[]) {
    return Promise.resolve();
  }

  sortChildren(_parentId: string) {}

  importBookmarks() {
    return Promise.resolve();
  }

  exportBookmarks() {
    return Promise.resolve();
  }
}

export class BookmarkManagerApiProxyImpl implements BookmarkManagerApiProxy {
  onDragEnter = chrome.bookmarkManagerPrivate.onDragEnter;
  onDragLeave = chrome.bookmarkManagerPrivate.onDragLeave;

  drop(parentId: string, index?: number) {
    return chrome.bookmarkManagerPrivate.drop(parentId, index);
  }

  startDrag(
      idList: string[], dragNodeIndex: number, isFromTouch: boolean, x: number,
      y: number) {
    return chrome.bookmarkManagerPrivate.startDrag(
        idList, dragNodeIndex, isFromTouch, x, y);
  }

  removeTrees(idList: string[]) {
    return chrome.bookmarkManagerPrivate.removeTrees(idList);
  }

  canPaste(parentId: string) {
    return chrome.bookmarkManagerPrivate.canPaste(parentId);
  }

  isActiveTabInSplit() {
    return chrome.bookmarkManagerPrivate.isActiveTabInSplit();
  }

  openInNewWindow(idList: string[], incognito: boolean) {
    chrome.bookmarkManagerPrivate.openInNewWindow(idList, incognito);
  }

  openInNewTab(id: string, params?: OpenInNewTabParams) {
    chrome.bookmarkManagerPrivate.openInNewTab(
        id, {active: params?.active, split: params?.split});
  }

  openInNewTabGroup(idList: string[]) {
    chrome.bookmarkManagerPrivate.openInNewTabGroup(idList);
  }

  cut(idList: string[]) {
    return chrome.bookmarkManagerPrivate.cut(idList);
  }

  paste(parentId: string, selectedIdList?: string[]) {
    return chrome.bookmarkManagerPrivate.paste(parentId, selectedIdList);
  }

  copy(idList: string[]) {
    return chrome.bookmarkManagerPrivate.copy(idList);
  }

  sortChildren(parentId: string) {
    chrome.bookmarkManagerPrivate.sortChildren(parentId);
  }

  importBookmarks() {
    return chrome.bookmarkManagerPrivate.import();
  }

  exportBookmarks() {
    return chrome.bookmarkManagerPrivate.export();
  }

  static getInstance(): BookmarkManagerApiProxy {
    // <if expr="is_android">
    return instance || (instance = new BookmarkManagerApiProxyAndroid());
    // </if>
    // <if expr="not is_android">
    return instance || (instance = new BookmarkManagerApiProxyImpl());
    // </if>
  }

  static setInstance(obj: BookmarkManagerApiProxy) {
    instance = obj;
  }
}

let instance: BookmarkManagerApiProxy|null = null;
