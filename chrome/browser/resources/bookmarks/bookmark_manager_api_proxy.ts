// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import type {ChromeEvent} from '/tools/typescript/definitions/chrome_event.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import {WindowOpenDisposition} from 'chrome://resources/mojo/ui/base/mojom/window_open_disposition.mojom-webui.js';

import {BookmarkEventForwarder, BookmarksApiProxyImpl} from './bookmarks_api_proxy.js';
import {BrowserProxyImpl, OpenAllBookmarksContext} from './browser_proxy.js';
import {Store} from './store.js';
import type {BookmarkNode, NodeMap} from './types.js';
import {canEditNode, canReorderChildren, findIdByLegacyId} from './util.js';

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

function resolveNode(
    nodes: NodeMap, id: string,
    legacyIdMap?: Map<number, BookmarkNode>): BookmarkNode|undefined {
  if (!id) {
    return undefined;
  }
  if (nodes[id]) {
    return nodes[id];
  }
  if (legacyIdMap) {
    const numericId = Number(id);
    return Number.isNaN(numericId) ? undefined : legacyIdMap.get(numericId);
  }
  const uuid = findIdByLegacyId(nodes, id);
  return uuid !== null ? nodes[uuid] : undefined;
}

function buildLegacyIdMap(nodes: NodeMap): Map<number, BookmarkNode> {
  const map = new Map<number, BookmarkNode>();
  for (const node of Object.values(nodes)) {
    if (node.legacyId !== undefined) {
      map.set(node.legacyId, node);
    }
  }
  return map;
}

function toLegacyOrStoreId(node: BookmarkNode): string {
  return node.legacyId !== undefined ? node.legacyId.toString() : node.id;
}

// `chrome.bookmarkManagerPrivate` is not exposed on Android (see
// `chrome/common/extensions/api/_api_features.json`). Route bookmark-opening
// actions through `BrowserProxy.openBookmarks()` (whose legacy numeric IDs are
// resolved by `BookmarksMessageHandlerAndroid::ResolveBookmarkNode()`), route
// in-page drag-and-drop moves through `BookmarksApiProxy.move()`, and stub out
// remaining extension-only APIs until native replacements are implemented.
// Exported unconditionally so Desktop Mocha tests can exercise the mapping.
// TODO(crbug.com/573205576): Implement clipboard and sort/import/export on
// Android.
export class BookmarkManagerApiProxyAndroid implements BookmarkManagerApiProxy {
  onDragEnter = new BookmarkEventForwarder<
      (p1: chrome.bookmarkManagerPrivate.DragData) => void>();
  onDragLeave = new BookmarkEventForwarder<() => void>();
  private activeDraggedIds_: string[] = [];
  private dragCleanupTracker_: EventTracker = new EventTracker();

  async drop(parentId: string, index?: number): Promise<void> {
    this.detachDragCleanupListeners_();
    const draggedIds = this.activeDraggedIds_;
    this.activeDraggedIds_ = [];
    if (draggedIds.length === 0) {
      return;
    }

    const state = Store.getInstance().data;
    const nodes = state.nodes;
    const parentNode = resolveNode(nodes, parentId);
    if (!parentNode || !parentNode.children ||
        !canReorderChildren(state, parentNode.id)) {
      return;
    }

    // Prevent moving a folder into itself or a descendant (which would trigger
    // `CHECK(!new_parent->HasAncestor(node))` in `BookmarkModel::Move()`).
    const ancestors = new Set<string>();
    for (let currentId: string|undefined = parentNode.id;
         currentId && !ancestors.has(currentId);
         currentId = nodes[currentId]?.parentId) {
      ancestors.add(currentId);
    }
    if (draggedIds.some(id => ancestors.has(id))) {
      return;
    }

    // Skip nodes that were deleted or became uneditable since `startDrag()`.
    const validDraggedIds = draggedIds.filter(id => canEditNode(state, id));
    if (validDraggedIds.length === 0) {
      return;
    }

    const bookmarksApi = BookmarksApiProxyImpl.getInstance();
    let targetIndex: number|null = index !== undefined ? index : null;
    // Mirror
    // `BookmarkUIOperationsHelperNonMergedSurfaces::MoveBookmarkNodeData()` and
    // `BookmarkModel::Move()` locally so sequential multi-item moves compute
    // the right insertion index without waiting for observer round-trips.
    const simulatedChildren = [...parentNode.children];

    for (const nodeId of validDraggedIds) {
      await bookmarksApi.move(nodeId, parentNode.id, targetIndex);
      if (targetIndex === null) {
        continue;
      }
      const oldIndex = simulatedChildren.indexOf(nodeId);
      if (oldIndex !== -1) {
        let newIndex = oldIndex;
        if (targetIndex !== oldIndex && targetIndex !== oldIndex + 1) {
          newIndex = targetIndex > oldIndex ? targetIndex - 1 : targetIndex;
          simulatedChildren.splice(oldIndex, 1);
          simulatedChildren.splice(newIndex, 0, nodeId);
        }
        targetIndex = newIndex + 1;
      } else {
        simulatedChildren.splice(targetIndex, 0, nodeId);
        targetIndex++;
      }
    }
  }

  startDrag(
      idList: string[], _dragNodeIndex: number, isFromTouch: boolean,
      _x: number, _y: number) {
    this.detachDragCleanupListeners_();

    const nodes = Store.getInstance().data.nodes;
    const seenIds = new Set<string>();
    const resolvedNodes: BookmarkNode[] = [];
    // Lazily index `legacyId` -> `BookmarkNode` on the first store-key miss for
    // multi-item drags so resolving M items is O(M + N) instead of O(M * N).
    let legacyIdMap: Map<number, BookmarkNode>|undefined;
    for (const id of idList) {
      if (id && !nodes[id] && idList.length > 1 && !legacyIdMap) {
        legacyIdMap = buildLegacyIdMap(nodes);
      }
      const node = resolveNode(nodes, id, legacyIdMap);
      if (node && !seenIds.has(node.id)) {
        seenIds.add(node.id);
        resolvedNodes.push(node);
      }
    }
    this.activeDraggedIds_ = resolvedNodes.map(node => node.id);
    if (resolvedNodes.length === 0) {
      return;
    }

    // Clean up `activeDraggedIds_` and notify `onDragLeave` if the drag ends
    // or is cancelled without calling `drop()` (e.g., Escape, drop outside a
    // valid target, or a `preventDefault()`-cancelled mouse `dragstart`).
    // Touch drags use `touchend`/`touchcancel` rather than `dragend` so a stray
    // native `dragend` does not abort a synthetic touch drag prematurely.
    this.attachDragCleanupListeners_(isFromTouch);

    const dragData: chrome.bookmarkManagerPrivate.DragData = {
      sameProfile: true,
      elements: resolvedNodes.map(node => {
        const parentNode = node.parentId ? nodes[node.parentId] : undefined;
        return {
          id: toLegacyOrStoreId(node),
          parentId: parentNode ? toLegacyOrStoreId(parentNode) : node.parentId,
          title: node.title,
          url: node.url,
        };
      }),
    };
    // Dispatch synchronously so `DndManager` populates `dragInfo_` before the
    // first `dragover` event arrives.
    this.onDragEnter.forward(dragData);
  }

  private attachDragCleanupListeners_(isFromTouch: boolean) {
    // Register fallback listeners on `window` so any `document`-level drop
    // handler runs first regardless of registration order.
    this.dragCleanupTracker_.add(document, 'visibilitychange', () => {
      if (document.visibilityState === 'hidden') {
        this.cancelActiveDrag_();
      }
    });
    if (isFromTouch) {
      this.dragCleanupTracker_.add(window, 'touchend', (e: TouchEvent) => {
        if (e.touches.length === 0) {
          this.cancelActiveDrag_();
        }
      });
      this.dragCleanupTracker_.add(
          window, 'touchcancel', () => this.cancelActiveDrag_());
    } else {
      const onCancel = () => this.cancelActiveDrag_();
      this.dragCleanupTracker_.add(window, 'dragend', onCancel);
      this.dragCleanupTracker_.add(window, 'mouseup', onCancel);
      this.dragCleanupTracker_.add(window, 'blur', onCancel);
    }
  }

  private detachDragCleanupListeners_() {
    this.dragCleanupTracker_.removeAll();
  }

  private cancelActiveDrag_() {
    this.detachDragCleanupListeners_();
    if (this.activeDraggedIds_.length === 0) {
      return;
    }
    this.activeDraggedIds_ = [];
    this.onDragLeave.forward();
  }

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
