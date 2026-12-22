// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ChromeEvent} from '/tools/typescript/definitions/chrome_event.js';
import type {BookmarksTreeNode, SortOrder, ViewType} from 'chrome/browser/ui/webui/side_panel/bookmarks/bookmarks.mojom-webui.js';
import {BookmarksPageCallbackRouter, BookmarksPageHandlerFactory, BookmarksPageHandlerRemote} from 'chrome/browser/ui/webui/side_panel/bookmarks/bookmarks.mojom-webui.js';
import type {ClickModifiers} from 'ui/base/mojom/window_open_disposition.mojom-webui.js';

let instance: BookmarksApiProxy|null = null;

export interface BookmarksApiProxy {
  callbackRouter: {[key: string]: ChromeEvent<Function>};
  pageCallbackRouter: BookmarksPageCallbackRouter;

  // Side Panel Activation and basic bookmark information retrieval.
  showUi(): void;
  getAllBookmarks(): Promise<{nodes: BookmarksTreeNode[]}>;
  getActiveUrl(): Promise<string|undefined>;
  isActiveTabInSplit(): Promise<boolean>;

  // Side Panel display choices.
  setSortOrder(sortOrder: SortOrder): void;
  setViewType(viewType: ViewType): void;

  // Side Panel operations.
  bookmarkCurrentTabInFolder(folderId: string): void;
  createFolder(parentId: string, title: string): Promise<{newFolderId: string}>;
  deleteBookmarks(ids: string[]): Promise<void>;
  dropBookmarks(parentId: string): Promise<void>;
  getIncognitoAvailableCount(ids: string[]): Promise<{incognitoCount: number}>;
  undo(): void;
  renameBookmark(id: string, title: string): void;
  openBookmark(id: string, depth: number, clickModifiers: ClickModifiers): void;

  // Context menu.
  contextMenuOpenBookmarkInNewTab(ids: string[]): void;
  contextMenuOpenBookmarkInNewWindow(ids: string[]): void;
  contextMenuOpenBookmarkInOffTheRecordWindow(ids: string[]): void;
  contextMenuOpenBookmarkInNewTabGroup(ids: string[]): void;
  contextMenuOpenBookmarkInSplitView(ids: string[]): void;
  contextMenuEdit(ids: string[]): void;
  contextMenuMove(ids: string[]): void;
  contextMenuAddToBookmarksBar(id: string): void;
  contextMenuRemoveFromBookmarksBar(id: string): void;
  contextMenuDelete(ids: string[]): void;
}

export class BookmarksApiProxyImpl implements BookmarksApiProxy {
  callbackRouter: {[key: string]: ChromeEvent<Function>};

  pageCallbackRouter: BookmarksPageCallbackRouter;
  handler: BookmarksPageHandlerRemote;

  constructor() {
    this.callbackRouter = {
      onTabActivated: chrome.tabs.onActivated,
      onTabUpdated: chrome.tabs.onUpdated,
    };

    this.pageCallbackRouter = new BookmarksPageCallbackRouter();
    this.handler = new BookmarksPageHandlerRemote();

    const factory = BookmarksPageHandlerFactory.getRemote();
    factory.createBookmarksPageHandler(
        this.pageCallbackRouter.$.bindNewPipeAndPassRemote(),
        this.handler.$.bindNewPipeAndPassReceiver());
  }

  bookmarkCurrentTabInFolder(folderId: string) {
    this.handler.bookmarkCurrentTabInFolder(folderId);
  }

  contextMenuOpenBookmarkInNewTab(ids: string[]) {
    this.handler.executeOpenInNewTabCommand(ids);
  }

  contextMenuOpenBookmarkInNewWindow(ids: string[]) {
    this.handler.executeOpenInNewWindowCommand(ids);
  }

  contextMenuOpenBookmarkInOffTheRecordWindow(ids: string[]) {
    this.handler.executeOpenInOffTheRecordWindowCommand(ids);
  }

  contextMenuOpenBookmarkInNewTabGroup(ids: string[]) {
    this.handler.executeOpenInNewTabGroupCommand(ids);
  }

  contextMenuOpenBookmarkInSplitView(ids: string[]) {
    this.handler.executeOpenInSplitViewCommand(ids.map(id => BigInt(id)));
  }

  contextMenuEdit(ids: string[]) {
    this.handler.executeEditCommand(ids.map(id => BigInt(id)));
  }

  contextMenuMove(ids: string[]) {
    this.handler.executeMoveCommand(ids.map(id => BigInt(id)));
  }

  contextMenuAddToBookmarksBar(id: string) {
    this.handler.executeAddToBookmarksBarCommand(BigInt(id));
  }

  contextMenuRemoveFromBookmarksBar(id: string) {
    this.handler.executeRemoveFromBookmarksBarCommand(BigInt(id));
  }

  contextMenuDelete(ids: string[]) {
    this.handler.executeDeleteCommand(ids.map(id => BigInt(id)));
  }

  createFolder(parentId: string, title: string) {
    return this.handler.createFolder(parentId, title);
  }

  deleteBookmarks(ids: string[]) {
    return this.handler.removeBookmarks(ids.map(id => BigInt(id)));
  }

  dropBookmarks(parentId: string) {
    return this.handler.dropBookmarks(parentId);
  }

  getActiveUrl() {
    return chrome.tabs.query({active: true, currentWindow: true}).then(tabs => {
      if (tabs[0]) {
        return tabs[0].url;
      }
      return undefined;
    });
  }

  getIncognitoAvailableCount(ids: string[]) {
    return this.handler.getIncognitoAvailableCount(ids);
  }

  // TODO(crbug.com/406794014): Use the extensions API for this once
  // implemented.
  isActiveTabInSplit() {
    return chrome.bookmarkManagerPrivate.isActiveTabInSplit();
  }

  openBookmark(id: string, depth: number, clickModifiers: ClickModifiers) {
    this.handler.openBookmark(BigInt(id), depth, clickModifiers);
  }

  renameBookmark(id: string, title: string) {
    this.handler.renameBookmark(BigInt(id), title);
  }

  setSortOrder(sortOrder: SortOrder) {
    this.handler.setSortOrder(sortOrder);
  }

  setViewType(viewType: ViewType) {
    this.handler.setViewType(viewType);
  }

  showUi() {
    this.handler.showUI();
  }

  undo() {
    this.handler.undo();
  }

  // Asynchronously gets the list of permanent bookmark nodes.
  getAllBookmarks(): Promise<{nodes: BookmarksTreeNode[]}> {
    return this.handler.getAllBookmarks();
  }

  static getInstance(): BookmarksApiProxy {
    return instance || (instance = new BookmarksApiProxyImpl());
  }

  static setInstance(obj: BookmarksApiProxy) {
    instance = obj;
  }
}
