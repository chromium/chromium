// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './folder_node.js';
import './item.js';

import {assert} from 'chrome://resources/js/assert.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import {getFaviconForPageURL} from 'chrome://resources/js/icon.js';

import {changeFolderOpen, deselectItems, selectItem} from './actions.js';
import {highlightUpdatedItems, trackUpdatedItems} from './api_listener.js';
import {BookmarkManagerApiProxyAndroid, BookmarkManagerApiProxyImpl} from './bookmark_manager_api_proxy.js';
import type {BookmarkManagerApiProxy} from './bookmark_manager_api_proxy.js';
import {DropPosition} from './constants.js';
import {Debouncer} from './debouncer.js';
import type {BookmarksFolderNodeElement} from './folder_node.js';
import {Store} from './store.js';
import type {BookmarkElement, BookmarkNode, DragData, DropDestination, NodeMap, ObjectMap, TimerProxy} from './types.js';
import {canEditNode, canReorderChildren, findIdByLegacyId, getDisplayedList, getLegacyId, hasChildFolders, isRootOrChildOfRoot, isShowingSearch} from './util.js';

interface DragNode {
  id: string;
  parentId?: string;
  url?: string;
}

interface NormalizedDragData {
  elements: DragNode[];
  sameProfile: boolean;
}

function isBookmarkItem(element: Element): boolean {
  return element.tagName === 'BOOKMARKS-ITEM';
}

function isBookmarkFolderNode(element: Element): boolean {
  return element.tagName === 'BOOKMARKS-FOLDER-NODE';
}

function isBookmarkList(element: Element): boolean {
  return element.tagName === 'BOOKMARKS-LIST';
}

function isClosedBookmarkFolderNode(element: Element): boolean {
  return isBookmarkFolderNode(element) &&
      !((element as BookmarksFolderNodeElement).isOpen);
}

function getBookmarkElement(path?: EventTarget[]): BookmarkElement|null {
  if (!path) {
    return null;
  }

  for (let i = 0; i < path.length; i++) {
    const element = path[i] as Element;
    if (isBookmarkItem(element) || isBookmarkFolderNode(element) ||
        isBookmarkList(element)) {
      return path[i] as BookmarkElement;
    }
  }
  return null;
}

function getDragElement(path: EventTarget[]): BookmarkElement|null {
  const dragElement = getBookmarkElement(path);
  for (let i = 0; i < path.length; i++) {
    const tagName = (path[i] as Element).tagName;
    if (tagName === 'BUTTON' || tagName === 'CR-ICON-BUTTON') {
      return null;
    }
  }
  return dragElement && dragElement.getAttribute('draggable') ? dragElement :
                                                                null;
}

function getBookmarkNode(bookmarkElement: BookmarkElement): BookmarkNode {
  return Store.getInstance().data.nodes[bookmarkElement.itemId]!;
}

function isTextInputElement(element: HTMLElement): boolean {
  return element.tagName === 'INPUT' || element.tagName === 'TEXTAREA';
}

// Delay in ms before a stationary touch hold initiates synthetic drag-and-drop.
const TOUCH_DRAG_START_DELAY_MS = 400;
// Maximum movement in CSS pixels during the hold delay before cancelling drag.
const TOUCH_DRAG_SLOP_PX = 10;

// LINT.IfChange(DragImageSpec)
// Anchor offsets in CSS pixels matching `BookmarkDragImageSource` (172x52
// image with the 40px pill at y=12..52: places the touch pointer 60% down the
// pill body and passes the same anchor to `DataTransfer.setDragImage()`).
const DRAG_PILL_OFFSET_X = 86;
const DRAG_PILL_OFFSET_Y = 36;
// LINT.ThenChange(
//   //chrome/browser/ui/views/bookmarks/bookmark_drag_drop_views.cc:DragImageSpec,
//   //chrome/browser/resources/bookmarks/bookmarks.html:DragImageSpec)

function isJavaScriptUrl(url: string): boolean {
  try {
    return new URL(url).protocol === 'javascript:';
  } catch {
    return /^\s*javascript:/i.test(url);
  }
}

function createDragPillElement(
    node: BookmarkNode, count: number, isTouch: boolean): HTMLElement {
  const wrapper = document.createElement('div');
  wrapper.className = isTouch ? 'bookmark-drag-pill-wrapper touch' :
                                'bookmark-drag-pill-wrapper';
  wrapper.setAttribute('aria-hidden', 'true');

  const pill = document.createElement('div');
  pill.className = 'bookmark-drag-pill';

  const iconContainer = document.createElement('div');
  iconContainer.className = 'bookmark-drag-pill-icon-container';

  const icon = document.createElement('div');
  icon.className = 'bookmark-drag-pill-icon';
  if (node.url) {
    icon.style.backgroundImage = getFaviconForPageURL(node.url, false);
  } else {
    icon.classList.add('folder');
  }
  iconContainer.appendChild(icon);

  const title = document.createElement('div');
  title.className = 'bookmark-drag-pill-title';
  title.textContent = node.title || node.url || '';

  pill.appendChild(iconContainer);
  pill.appendChild(title);
  wrapper.appendChild(pill);

  if (count > 1) {
    const badge = document.createElement('div');
    badge.className = 'bookmark-drag-pill-count';
    badge.textContent = String(count);
    wrapper.appendChild(badge);
  }

  return wrapper;
}

function getDeepestElementFromPoint(x: number, y: number): Element|null {
  let el = document.elementFromPoint(x, y);
  const visited = new Set<ShadowRoot>();

  while (el && el.shadowRoot && !visited.has(el.shadowRoot)) {
    visited.add(el.shadowRoot);
    const child = el.shadowRoot.elementFromPoint(x, y);
    if (!child || child === el) {
      break;
    }
    el = child;
  }
  return el;
}

/**
 * Contains and provides utility methods for drag data sent by the
 * bookmarkManagerPrivate API.
 */
export class DragInfo {
  dragData: NormalizedDragData|null = null;

  setNativeDragData(newDragData: DragData) {
    // The bookmarkManagerPrivate API identifies nodes by their legacy numeric
    // id, whereas the store is keyed by the UUID-based id. Translate the ids so
    // that they can be compared against store ids. Nodes from another profile
    // do not exist in the store, so there is nothing to translate.
    const nodes = Store.getInstance().data.nodes;

    function toStoreId(legacyId: string): string {
      if (!newDragData.sameProfile) {
        return legacyId;
      }

      const uuid = findIdByLegacyId(nodes, legacyId);
      return uuid == null ? legacyId : uuid;
    }

    this.dragData = {
      sameProfile: newDragData.sameProfile,
      elements: (newDragData.elements || []).map(x => {
        return {
          id: toStoreId(x.id),
          parentId: x.parentId === undefined ? undefined :
                                               toStoreId(x.parentId),
          url: x.url,
        };
      }),
    };
  }

  clearDragData() {
    this.dragData = null;
  }

  isDragValid(): boolean {
    return !!this.dragData;
  }

  isSameProfile(): boolean {
    return !!this.dragData && this.dragData.sameProfile;
  }

  isDraggingFolders(): boolean {
    return !!this.dragData && this.dragData.elements.some(function(node) {
      return !node.url;
    });
  }

  isDraggingBookmark(bookmarkId: string): boolean {
    return !!this.dragData && this.isSameProfile() &&
        this.dragData.elements.some(function(node) {
          return node.id === bookmarkId;
        });
  }

  isDraggingChildBookmark(folderId: string): boolean {
    return !!this.dragData && this.isSameProfile() &&
        this.dragData.elements.some(function(node) {
          return node.parentId === folderId;
        });
  }

  isDraggingFolderToDescendant(itemId: string, nodes: NodeMap): boolean {
    if (!this.isSameProfile()) {
      return false;
    }

    let parentId = nodes[itemId]!.parentId;
    const parents: ObjectMap<boolean> = {};
    while (parentId) {
      parents[parentId] = true;
      parentId = nodes[parentId]!.parentId;
    }

    return !!this.dragData && this.dragData.elements.some(function(node) {
      return parents[node.id];
    });
  }
}

// Ms to wait during a dragover to open closed folder.
let folderOpenerTimeoutDelay = 400;
export function overrideFolderOpenerTimeoutDelay(ms: number) {
  folderOpenerTimeoutDelay = ms;
}

/**
 * Manages auto expanding of sidebar folders on hover while dragging.
 */
class AutoExpander {
  private lastElement_: BookmarkElement|null = null;
  private debouncer_: Debouncer;
  private lastX_: number|null = null;
  private lastY_: number|null = null;

  constructor() {
    this.debouncer_ = new Debouncer(() => {
      const store = Store.getInstance();
      store.dispatch(changeFolderOpen(this.lastElement_!.itemId, true));
      this.reset();
    });
  }

  update(
      e: Event, overElement: BookmarkElement|null,
      dropPosition?: DropPosition) {
    const x = (e as DragEvent).clientX;
    const y = (e as DragEvent).clientY;
    const itemId = overElement ? overElement.itemId : null;
    const store = Store.getInstance();

    // If dragging over a new closed folder node with children reset the
    // expander. Falls through to reset the expander delay.
    if (overElement && overElement !== this.lastElement_ &&
        isClosedBookmarkFolderNode(overElement) &&
        hasChildFolders(itemId as string, store.data.nodes)) {
      this.reset();
      this.lastElement_ = overElement;
    }

    // If dragging over the same node, reset the expander delay.
    if (overElement && overElement === this.lastElement_ &&
        dropPosition === DropPosition.ON) {
      if (x !== this.lastX_ || y !== this.lastY_) {
        this.debouncer_.restartTimeout(folderOpenerTimeoutDelay);
      }
    } else {
      // Otherwise, cancel the expander.
      this.reset();
    }
    this.lastX_ = x;
    this.lastY_ = y;
  }

  reset() {
    this.debouncer_.reset();
    this.lastElement_ = null;
  }
}

/**
 * Encapsulates the behavior of the drag and drop indicator which puts a line
 * between items or highlights folders which are valid drop targets.
 */
class DropIndicator {
  private removeDropIndicatorTimeoutId_: number|null;
  private lastIndicatorElement_: BookmarkElement|null;
  private lastIndicatorClassName_: string|null;
  timerProxy: TimerProxy;

  constructor() {
    this.removeDropIndicatorTimeoutId_ = null;
    this.lastIndicatorElement_ = null;
    this.lastIndicatorClassName_ = null;
    this.timerProxy = window;
  }

  /**
   * Applies the drop indicator style on the target element and stores that
   * information to easily remove the style in the future.
   */
  addDropIndicatorStyle(indicatorElement: HTMLElement, position: DropPosition) {
    const indicatorStyleName = position === DropPosition.ABOVE ?
        'drag-above' :
        position === DropPosition.BELOW ? 'drag-below' : 'drag-on';

    this.lastIndicatorElement_ = indicatorElement as BookmarkElement;
    this.lastIndicatorClassName_ = indicatorStyleName;

    indicatorElement.classList.add(indicatorStyleName);
  }

  /**
   * Clears the drop indicator style from the last drop target.
   */
  removeDropIndicatorStyle() {
    if (!this.lastIndicatorElement_ || !this.lastIndicatorClassName_) {
      return;
    }

    this.lastIndicatorElement_.classList.remove(this.lastIndicatorClassName_);
    this.lastIndicatorElement_ = null;
    this.lastIndicatorClassName_ = null;
  }

  /**
   * Displays the drop indicator on the current drop target to give the
   * user feedback on where the drop will occur.
   */
  update(dropDest: DropDestination) {
    this.timerProxy.clearTimeout(this.removeDropIndicatorTimeoutId_!);
    this.removeDropIndicatorTimeoutId_ = null;

    const indicatorElement = dropDest.element.getDropTarget()!;
    const position = dropDest.position;

    this.removeDropIndicatorStyle();
    this.addDropIndicatorStyle(indicatorElement, position);
  }

  /**
   * Stop displaying the drop indicator.
   */
  finish() {
    if (this.removeDropIndicatorTimeoutId_) {
      return;
    }

    // The use of a timeout is in order to reduce flickering as we move
    // between valid drop targets.
    this.removeDropIndicatorTimeoutId_ = this.timerProxy.setTimeout(() => {
      this.removeDropIndicatorStyle();
    }, 100);
  }

  /**
   * Immediately clears any pending timer and active drop indicator style.
   */
  reset() {
    if (this.removeDropIndicatorTimeoutId_ !== null) {
      this.timerProxy.clearTimeout(this.removeDropIndicatorTimeoutId_);
      this.removeDropIndicatorTimeoutId_ = null;
    }
    this.removeDropIndicatorStyle();
  }
}

/**
 * Manages drag and drop events for the bookmarks-app.
 */
export class DndManager {
  private dragInfo_: DragInfo|null;
  private dropDestination_: DropDestination|null;
  private dropIndicator_: DropIndicator|null;
  private eventTracker_: EventTracker = new EventTracker();
  private autoExpander_: AutoExpander|null;
  private timerProxy_: TimerProxy;
  private lastPointerWasTouch_: boolean;
  private dragStarted_: boolean = false;
  // True when `BookmarkManagerApiProxy` runs drag-and-drop in-page (Android)
  // rather than launching a native extension drag loop. Determined from the
  // proxy instance rather than `navigator.userAgent`, because Desktop Android
  // and tablets can send a desktop User-Agent without "Android".
  private useInPageDrag_: boolean = false;
  private touchStartTimer_: number|null = null;
  private touchDragElement_: HTMLElement|null = null;
  private touchStartPageX_: number = 0;
  private touchStartPageY_: number = 0;
  private touchMoveListener_: ((e: TouchEvent) => void)|null = null;
  private bookmarkManagerApi_: BookmarkManagerApiProxy|null = null;
  private boundHandleChromeDragEnter_:
      ((dragData: DragData) => void)|null = null;
  private boundClearDragData_: (() => void)|null = null;
  private dragPillElement_: HTMLElement|null = null;
  private dragPillCleanupRafId_: number|null = null;

  constructor() {
    this.dragInfo_ = null;
    this.dropDestination_ = null;
    this.dropIndicator_ = null;
    this.autoExpander_ = null;
    this.timerProxy_ = window;
    this.lastPointerWasTouch_ = false;
  }

  init() {
    this.dragInfo_ = new DragInfo();
    this.dropIndicator_ = new DropIndicator();
    this.autoExpander_ = new AutoExpander();

    this.eventTracker_.add(document, 'dragstart',
                           (e: Event) => this.onDragStart_(e));
    this.eventTracker_.add(document, 'dragenter',
                           (e: Event) => this.onDragEnter_(e));
    this.eventTracker_.add(document, 'dragover',
                           (e: Event) => this.onDragOver_(e));
    this.eventTracker_.add(document, 'dragleave', () => this.onDragLeave_());
    this.eventTracker_.add(document, 'drop',
                           (e: Event) => this.onDrop_(e));
    this.eventTracker_.add(document, 'dragend', () => this.onDragEnd_());
    this.eventTracker_.add(document, 'mousedown', () => this.onMouseDown_());
    this.eventTracker_.add(
        document, 'touchstart', (e: TouchEvent) => this.onTouchStart_(e));
    this.eventTracker_.add(
        document, 'touchend', (e: TouchEvent) => this.onTouchEnd_(e));
    this.eventTracker_.add(
        document, 'touchcancel', () => this.onTouchCancel_());
    this.eventTracker_.add(
        document, 'contextmenu', (e: Event) => this.onContextMenu_(e),
        /*capture=*/ true);
    this.eventTracker_.add(window, 'blur', () => {
      if (this.useInPageDrag_) {
        this.abortTouchDrag_();
      }
    });
    this.eventTracker_.add(document, 'visibilitychange', () => {
      if (this.useInPageDrag_ && document.hidden) {
        this.abortTouchDrag_();
      }
    });

    const bookmarkManagerApi = BookmarkManagerApiProxyImpl.getInstance();
    this.bookmarkManagerApi_ = bookmarkManagerApi;
    this.useInPageDrag_ =
        bookmarkManagerApi instanceof BookmarkManagerApiProxyAndroid;
    if (this.useInPageDrag_) {
      this.attachTouchMoveListener_();
    }

    this.boundHandleChromeDragEnter_ = this.handleChromeDragEnter_.bind(this);
    this.boundClearDragData_ = this.clearDragData_.bind(this);
    bookmarkManagerApi.onDragEnter.addListener(
        this.boundHandleChromeDragEnter_);
    bookmarkManagerApi.onDragLeave.addListener(this.boundClearDragData_);
  }

  destroy() {
    this.cancelTouchStartTimer_();
    this.detachTouchMoveListener_();
    this.resetTouchDragElement_();
    this.removeDragPill_();
    this.autoExpander_?.reset();
    this.dropIndicator_?.reset();
    this.dragStarted_ = false;
    if (this.bookmarkManagerApi_) {
      if (this.boundHandleChromeDragEnter_) {
        this.bookmarkManagerApi_.onDragEnter.removeListener(
            this.boundHandleChromeDragEnter_);
        this.boundHandleChromeDragEnter_ = null;
      }
      if (this.boundClearDragData_) {
        this.bookmarkManagerApi_.onDragLeave.removeListener(
            this.boundClearDragData_);
        this.boundClearDragData_ = null;
      }
      this.bookmarkManagerApi_ = null;
    }
    this.eventTracker_.removeAll();
  }

  ////////////////////////////////////////////////////////////////////////////
  // DragEvent handlers:

  private onDragStart_(e: Event) {
    if (this.dragStarted_) {
      e.preventDefault();
      return;
    }

    const dragElement = getDragElement(e.composedPath());
    if (!dragElement) {
      return;
    }

    const dragData = this.calculateDragData_(dragElement);
    if (!dragData) {
      e.preventDefault();
      this.clearDragData_();
      return;
    }

    // On Desktop, `chrome.bookmarkManagerPrivate.startDrag()` launches a native
    // OS drag loop, so Blink's HTML5 drag must be cancelled. On Android mouse
    // drags there is no native extension drag loop, so keep Blink's HTML5 drag
    // alive to drive native drag shadow, `dragover`, `drop`, and `dragend`.
    if (!this.useInPageDrag_ || this.lastPointerWasTouch_) {
      e.preventDefault();
    }

    const state = Store.getInstance().data;

    let draggedNodes = [];

    if (isBookmarkItem(dragElement)) {
      const displayingItems = getDisplayedList(state);
      // TODO(crbug.com/41468833): Make this search more time efficient to avoid
      // delay on large amount of bookmark dragging.
      for (const itemId of displayingItems) {
        for (const element of dragData.elements) {
          if (element.id === itemId) {
            draggedNodes.push(element.id);
            break;
          }
        }
      }
    } else {
      draggedNodes = dragData.elements.map((item) => item.id);
    }

    assert(draggedNodes.length === dragData.elements.length);

    const dragNodeIndex = draggedNodes.indexOf(dragElement.itemId);
    assert(dragNodeIndex !== -1);

    this.dragStarted_ = true;

    const dragEvent = e as DragEvent;
    const dragNode = state.nodes[dragElement.itemId]!;
    if (this.useInPageDrag_) {
      if (this.lastPointerWasTouch_) {
        // Clear any pending long-press timer in case Blink's native touch drag
        // initiated `dragstart` before `TOUCH_DRAG_START_DELAY_MS` elapsed.
        this.cancelTouchStartTimer_();
        this.touchDragElement_ = dragElement;
        this.touchDragElement_.style.opacity = '0.5';
        this.showTouchDragPill_(
            dragNode, draggedNodes.length, dragEvent.clientX,
            dragEvent.clientY);
      } else if (dragEvent.dataTransfer) {
        this.configureHtml5Drag_(
            dragEvent.dataTransfer, dragNode, draggedNodes.length);
      }
    }

    const legacyDraggedNodes =
        draggedNodes.map(id => getLegacyId(state.nodes[id]));
    BookmarkManagerApiProxyImpl.getInstance().startDrag(
        legacyDraggedNodes, dragNodeIndex, this.lastPointerWasTouch_,
        dragEvent.clientX, dragEvent.clientY);
  }

  private onDragLeave_() {
    this.dropIndicator_!.finish();
  }

  private onDrop_(e: Event) {
    // Allow normal DND on text inputs.
    if (isTextInputElement(e.composedPath()[0] as HTMLElement)) {
      return;
    }

    e.preventDefault();

    if (this.dropDestination_) {
      const dropInfo = this.calculateDropInfo_(this.dropDestination_);
      const index = dropInfo.index !== -1 ? dropInfo.index : undefined;
      const shouldHighlight = this.shouldHighlight_(this.dropDestination_);

      // `dropDestination_` is only validated on dragover, so the parent may no
      // longer accept children by the time the drop lands (e.g. it was
      // removed or editing was disabled by policy).
      const state = Store.getInstance().data;
      if (!canReorderChildren(state, dropInfo.parentId)) {
        this.clearDragData_();
        return;
      }

      if (shouldHighlight) {
        trackUpdatedItems();
      }

      const legacyParentId = getLegacyId(state.nodes[dropInfo.parentId]);

      // The parent can be removed while the drop is in flight. Swallow the
      // rejection so `highlightUpdatedItems()` still runs to reset tracking.
      BookmarkManagerApiProxyImpl.getInstance()
          .drop(legacyParentId, index)
          .catch(() => {})
          .then(shouldHighlight ? highlightUpdatedItems : undefined);
    }
    this.clearDragData_();
  }

  private onDragEnter_(e: Event) {
    e.preventDefault();
  }

  private onDragOver_(e: Event) {
    this.dropDestination_ = null;

    // Allow normal DND on text inputs.
    if (isTextInputElement(e.composedPath()[0] as HTMLElement)) {
      return;
    }

    // The default operation is to allow dropping links etc to do
    // navigation. We never want to do that for the bookmark manager.
    e.preventDefault();

    const dataTransfer =
        this.useInPageDrag_ ? (e as DragEvent).dataTransfer : null;
    if (dataTransfer) {
      dataTransfer.dropEffect = 'none';
    }

    if (!this.dragInfo_!.isDragValid()) {
      return;
    }

    const overElement = getBookmarkElement(e.composedPath());
    if (!overElement) {
      this.autoExpander_!.update(e, overElement);
      this.dropIndicator_!.finish();
      return;
    }

    // Now we know that we can drop. Determine if we will drop above, on or
    // below based on mouse position etc.
    this.dropDestination_ =
        this.calculateDropDestination_((e as DragEvent).clientY, overElement);
    if (!this.dropDestination_) {
      this.autoExpander_!.update(e, overElement);
      this.dropIndicator_!.finish();
      return;
    }

    if (dataTransfer) {
      dataTransfer.dropEffect = 'move';
    }

    this.autoExpander_!.update(e, overElement, this.dropDestination_.position);
    this.dropIndicator_!.update(this.dropDestination_);
  }

  private onDragEnd_() {
    // Ignore native `dragend` during synthetic touch drag so cleanup is
    // controlled by `onTouchEnd_()` / `onTouchCancel_()`.
    if (this.useInPageDrag_ && this.lastPointerWasTouch_) {
      return;
    }
    this.clearDragData_();
  }

  private onMouseDown_() {
    if (this.useInPageDrag_ && this.lastPointerWasTouch_) {
      this.abortTouchDrag_();
    }
    this.removeDragPill_();
    this.lastPointerWasTouch_ = false;
    this.dragStarted_ = false;
  }

  private onTouchStart_(e: TouchEvent) {
    this.lastPointerWasTouch_ = true;

    if (!this.useInPageDrag_) {
      this.dragStarted_ = false;
      return;
    }

    this.abortTouchDrag_();

    // Multi-touch (e.g., pinch-to-zoom) should not start a new touch drag.
    if (e.touches.length !== 1) {
      return;
    }

    const target = getDragElement(e.composedPath());
    if (!target) {
      return;
    }

    const touch = e.touches[0]!;
    this.touchDragElement_ = target;
    this.touchStartPageX_ = touch.pageX;
    this.touchStartPageY_ = touch.pageY;
    const startClientX = touch.clientX;
    const startClientY = touch.clientY;

    let timerFired = false;
    const timerId = this.timerProxy_.setTimeout(() => {
      timerFired = true;
      this.touchStartTimer_ = null;
      if (!this.touchDragElement_ || !this.touchDragElement_.isConnected) {
        this.resetTouchDragElement_();
        return;
      }

      const dragStartEvent = new DragEvent('dragstart', {
        bubbles: true,
        cancelable: true,
        composed: true,
        clientX: startClientX,
        clientY: startClientY,
      });
      this.touchDragElement_.dispatchEvent(dragStartEvent);

      if (!this.dragStarted_) {
        this.resetTouchDragElement_();
      }
    }, TOUCH_DRAG_START_DELAY_MS);
    if (!timerFired) {
      this.touchStartTimer_ = timerId;
    }
  }

  private onTouchMove_(e: TouchEvent) {
    if (!this.useInPageDrag_) {
      return;
    }

    if (e.touches.length !== 1) {
      this.abortTouchDrag_();
      return;
    }

    const touch = e.touches[0]!;
    if (this.touchStartTimer_ !== null) {
      const dx = touch.pageX - this.touchStartPageX_;
      const dy = touch.pageY - this.touchStartPageY_;
      if (!e.cancelable ||
          dx * dx + dy * dy > TOUCH_DRAG_SLOP_PX * TOUCH_DRAG_SLOP_PX) {
        this.cancelTouchStartTimer_();
        this.resetTouchDragElement_();
      }
      return;
    }

    if (!this.dragStarted_ || !this.touchDragElement_) {
      return;
    }

    if (e.cancelable) {
      e.preventDefault();
    }

    this.updateTouchDragPillPosition_(touch.clientX, touch.clientY);
    this.dispatchTouchDragEventAtPoint_('dragover', touch);
  }

  private onTouchEnd_(e: TouchEvent) {
    if (!this.useInPageDrag_ || e.touches.length > 0) {
      return;
    }

    this.cancelTouchStartTimer_();
    if (!this.dragStarted_ || !this.touchDragElement_) {
      this.resetTouchDragElement_();
      return;
    }

    if (e.cancelable) {
      e.preventDefault();
    }
    const touch = e.changedTouches[0];
    if (touch) {
      this.dispatchTouchDragEventAtPoint_('drop', touch);
    }
    if (this.dragStarted_) {
      this.clearDragData_();
    }
    this.resetTouchDragElement_();
  }

  private onTouchCancel_() {
    if (!this.useInPageDrag_) {
      return;
    }

    this.abortTouchDrag_();
  }

  private onContextMenu_(e: Event) {
    if (!this.useInPageDrag_ || !this.lastPointerWasTouch_) {
      return;
    }

    if (this.dragStarted_) {
      // Suppress native long-press `contextmenu` (e.g., on sidebar
      // `<bookmarks-folder-node>`, which does not filter touch events) while a
      // synthetic touch drag is active, so `<cr-action-menu>` cannot open over
      // drop targets and intercept hit-testing.
      e.preventDefault();
      e.stopPropagation();
    } else if (this.touchStartTimer_ !== null) {
      // If `contextmenu` wins the race against `TOUCH_DRAG_START_DELAY_MS`
      // (e.g., under main-thread jank or shorter long-press settings), cancel
      // the pending hold timer so a drag does not start behind the open menu.
      this.cancelTouchStartTimer_();
      this.resetTouchDragElement_();
    }
  }

  private handleChromeDragEnter_(dragData: DragData) {
    this.dragInfo_!.setNativeDragData(dragData);
  }

  ////////////////////////////////////////////////////////////////////////////
  // Helper methods:

  private attachTouchMoveListener_() {
    if (this.touchMoveListener_) {
      return;
    }
    this.touchMoveListener_ = (e: TouchEvent) => this.onTouchMove_(e);
    // Registered ahead of `touchstart` with `{passive: false}` so the
    // compositor allows `onTouchMove_()` to call `preventDefault()` and
    // suppress scrolling once a touch drag becomes active.
    document.addEventListener(
        'touchmove', this.touchMoveListener_, {passive: false});
  }

  private detachTouchMoveListener_() {
    if (!this.touchMoveListener_) {
      return;
    }
    document.removeEventListener('touchmove', this.touchMoveListener_);
    this.touchMoveListener_ = null;
  }

  private dispatchTouchDragEventAtPoint_(type: string, touch: Touch) {
    const elementOver =
        getDeepestElementFromPoint(touch.clientX, touch.clientY);
    const dragEvent = new DragEvent(type, {
      bubbles: true,
      cancelable: true,
      composed: true,
      clientX: touch.clientX,
      clientY: touch.clientY,
    });
    (elementOver || document.body).dispatchEvent(dragEvent);
  }

  private abortTouchDrag_() {
    this.cancelTouchStartTimer_();
    if (this.dragStarted_) {
      this.clearDragData_();
    }
    this.resetTouchDragElement_();
    this.removeDragPill_();
  }

  private cancelTouchStartTimer_() {
    if (this.touchStartTimer_ !== null) {
      this.timerProxy_.clearTimeout(this.touchStartTimer_);
      this.touchStartTimer_ = null;
    }
  }

  private resetTouchDragElement_() {
    if (this.touchDragElement_) {
      this.touchDragElement_.style.opacity = '';
      this.touchDragElement_ = null;
    }
  }

  private configureHtml5Drag_(
      dataTransfer: DataTransfer, node: BookmarkNode, count: number) {
    this.removeDragPill_();
    // Mirror Desktop's `BookmarkNodeData::Write()` and `BookmarkDragHelper`
    // for single-URL drags: expose the URL as `text/plain` (and `text/uri-list`
    // except for `javascript:` bookmarklets) and allow copy/link/move (`'all'`,
    // or `'copyMove'` when `text/uri-list` is omitted). Leave `DataTransfer`
    // empty with `'move'` for folder and multi-item drags so no plain-text or
    // URI payload is exposed to inputs or external apps. (Note: Android's
    // `ToJavaDropData()` currently serializes an empty `custom_data` map as
    // `"{}"`, which still sets `View.DRAG_FLAG_GLOBAL` with an empty
    // `chromium/x-web-custom-data` placeholder item.)
    if (count === 1 && node.url) {
      const isJsUrl = isJavaScriptUrl(node.url);
      dataTransfer.effectAllowed = isJsUrl ? 'copyMove' : 'all';
      dataTransfer.setData('text/plain', node.url);
      if (!isJsUrl) {
        dataTransfer.setData('text/uri-list', node.url);
      }
    } else {
      dataTransfer.effectAllowed = 'move';
    }

    const pill = createDragPillElement(node, count, /*isTouch=*/ false);
    // Keep the snapshot offscreen inside the DOM while Blink's
    // `DataTransfer::CreateDragImage()` captures its paint layer at device DPI.
    pill.style.left = '-9999px';
    pill.style.top = '-9999px';
    document.body.appendChild(pill);
    this.dragPillElement_ = pill;
    dataTransfer.setDragImage(pill, DRAG_PILL_OFFSET_X, DRAG_PILL_OFFSET_Y);

    this.dragPillCleanupRafId_ = requestAnimationFrame(() => {
      this.dragPillCleanupRafId_ = null;
      if (this.dragPillElement_ === pill) {
        this.removeDragPill_();
      }
    });
  }

  private showTouchDragPill_(
      node: BookmarkNode, count: number, x: number, y: number) {
    this.removeDragPill_();
    const pill = createDragPillElement(node, count, /*isTouch=*/ true);
    document.body.appendChild(pill);
    this.dragPillElement_ = pill;
    this.updateTouchDragPillPosition_(x, y);
  }

  private updateTouchDragPillPosition_(x: number, y: number) {
    if (!this.dragPillElement_) {
      return;
    }
    // `clientX`/`clientY` and CSS `left: 0; top: 0` are both physical viewport
    // CSS coordinates, so this tracks accurately in LTR, RTL, High-DPI, and
    // pinch-zoomed viewports.
    this.dragPillElement_.style.transform =
        `translate3d(${x - DRAG_PILL_OFFSET_X}px, ` +
        `${y - DRAG_PILL_OFFSET_Y}px, 0)`;
  }

  private removeDragPill_() {
    if (this.dragPillCleanupRafId_ !== null) {
      cancelAnimationFrame(this.dragPillCleanupRafId_);
      this.dragPillCleanupRafId_ = null;
    }
    if (this.dragPillElement_) {
      this.dragPillElement_.remove();
      this.dragPillElement_ = null;
    }
  }

  private clearDragData_() {
    this.dragStarted_ = false;
    this.autoExpander_!.reset();
    this.resetTouchDragElement_();
    this.removeDragPill_();

    // Defer the clearing of the data so that the bookmark manager API's drop
    // event doesn't clear the drop data before the web drop event has a
    // chance to execute (on Mac).
    this.timerProxy_.setTimeout(() => {
      this.dragInfo_!.clearDragData();
      this.dropDestination_ = null;
      this.dropIndicator_!.finish();
    }, 0);
  }

  private calculateDropInfo_(dropDestination: DropDestination):
      {parentId: string, index: number} {
    if (isBookmarkList(dropDestination.element)) {
      return {
        index: 0,
        parentId: Store.getInstance().data.selectedFolder,
      };
    }

    const node = getBookmarkNode(dropDestination.element);
    const position = dropDestination.position;
    let index = -1;
    let parentId = node.id;

    if (position !== DropPosition.ON) {
      const state = Store.getInstance().data;

      // Drops between items in the normal list and the sidebar use the drop
      // destination node's parent.
      assert(node.parentId);
      parentId = node.parentId;
      index = state.nodes[parentId]!.children!.indexOf(node.id);

      if (position === DropPosition.BELOW) {
        index++;
      }
    }

    return {
      index: index,
      parentId: parentId,
    };
  }

  /**
   * Calculates which items should be dragged based on the initial drag item
   * and the current selection. Dragged items will end up selected.
   */
  private calculateDragData_(dragElement: BookmarkElement) {
    const dragId = dragElement.itemId;
    const store = Store.getInstance();
    const state = store.data;

    // Determine the selected bookmarks.
    let draggedNodes = Array.from(state.selection.items);

    // Change selection to the dragged node if the node is not part of the
    // existing selection.
    if (isBookmarkFolderNode(dragElement) ||
        draggedNodes.indexOf(dragId) === -1) {
      store.dispatch(deselectItems());
      if (!isBookmarkFolderNode(dragElement)) {
        store.dispatch(selectItem(dragId, state, {
          clear: false,
          range: false,
          toggle: false,
        }));
      }
      draggedNodes = [dragId];
    }

    // If any node can't be dragged, end the drag.
    const anyUnmodifiable =
        draggedNodes.some((itemId) => !canEditNode(state, itemId));

    if (anyUnmodifiable) {
      return null;
    }

    return {
      elements: draggedNodes.map((id) => state.nodes[id]!),
      sameProfile: true,
    };
  }

  /**
   * This function determines where the drop will occur.
   */
  private calculateDropDestination_(
      elementClientY: number,
      overElement: BookmarkElement): DropDestination|null {
    const validDropPositions = this.calculateValidDropPositions_(overElement);
    if (validDropPositions === DropPosition.NONE) {
      return null;
    }

    const above = validDropPositions & DropPosition.ABOVE;
    const below = validDropPositions & DropPosition.BELOW;
    const on = validDropPositions & DropPosition.ON;
    const rect = overElement.getDropTarget()!.getBoundingClientRect();
    const yRatio = (elementClientY - rect.top) / rect.height;

    if (above && (yRatio <= .25 || yRatio <= .5 && (!below || !on))) {
      return {element: overElement, position: DropPosition.ABOVE};
    }

    if (below && (yRatio > .75 || yRatio > .5 && (!above || !on))) {
      return {element: overElement, position: DropPosition.BELOW};
    }

    if (on) {
      return {element: overElement, position: DropPosition.ON};
    }

    return null;
  }

  /**
   * Determines the valid drop positions for the given target element.
   */
  private calculateValidDropPositions_(overElement: BookmarkElement): number {
    const dragInfo = this.dragInfo_!;
    const state = Store.getInstance().data;
    let itemId = overElement.itemId;

    // Drags aren't allowed onto the search result list.
    if ((isBookmarkList(overElement) || isBookmarkItem(overElement)) &&
        isShowingSearch(state)) {
      return DropPosition.NONE;
    }

    if (isBookmarkList(overElement)) {
      itemId = state.selectedFolder;
    }

    if (!canReorderChildren(state, itemId)) {
      return DropPosition.NONE;
    }

    // Drags of a bookmark onto itself or of a folder into its children aren't
    // allowed.
    if (dragInfo.isDraggingBookmark(itemId) ||
        dragInfo.isDraggingFolderToDescendant(itemId, state.nodes)) {
      return DropPosition.NONE;
    }

    let validDropPositions = this.calculateDropAboveBelow_(overElement);
    if (this.canDropOn_(overElement)) {
      validDropPositions |= DropPosition.ON;
    }

    return validDropPositions;
  }

  private calculateDropAboveBelow_(overElement: BookmarkElement): number {
    const dragInfo = this.dragInfo_!;
    const state = Store.getInstance().data;

    if (isBookmarkList(overElement)) {
      return DropPosition.NONE;
    }

    // We cannot drop between Bookmarks bar and Other bookmarks.
    if (isRootOrChildOfRoot(state, getBookmarkNode(overElement).id)) {
      return DropPosition.NONE;
    }

    const isOverFolderNode = isBookmarkFolderNode(overElement);

    // We can only drop between items in the tree if we have any folders.
    if (isOverFolderNode && !dragInfo.isDraggingFolders()) {
      return DropPosition.NONE;
    }

    let validDropPositions = DropPosition.NONE;

    // Cannot drop above if the item above is already in the drag source.
    const previousElem =
        overElement.previousElementSibling as BookmarksFolderNodeElement;
    if (!previousElem || !dragInfo.isDraggingBookmark(previousElem.itemId)) {
      validDropPositions |= DropPosition.ABOVE;
    }

    // Don't allow dropping below an expanded sidebar folder item since it is
    // confusing to the user anyway.
    if (isOverFolderNode && !isClosedBookmarkFolderNode(overElement) &&
        hasChildFolders(overElement.itemId, state.nodes)) {
      return validDropPositions;
    }

    const nextElement =
        overElement.nextElementSibling as BookmarksFolderNodeElement;
    // Cannot drop below if the item below is already in the drag source.
    if (!nextElement || !dragInfo.isDraggingBookmark(nextElement.itemId)) {
      validDropPositions |= DropPosition.BELOW;
    }

    return validDropPositions;
  }

  /**
   * Determine whether we can drop the dragged items on the drop target.
   */
  private canDropOn_(overElement: BookmarkElement): boolean {
    // Allow dragging onto empty bookmark lists.
    if (isBookmarkList(overElement)) {
      const state = Store.getInstance().data;
      return !!state.selectedFolder && !!state.nodes[state.selectedFolder] &&
          state.nodes[state.selectedFolder]!.children!.length === 0;
    }

    // We can only drop on a folder.
    if (getBookmarkNode(overElement).url) {
      return false;
    }

    return !this.dragInfo_!.isDraggingChildBookmark(overElement.itemId);
  }

  private shouldHighlight_(dropDestination: DropDestination): boolean {
    return isBookmarkItem(dropDestination.element) ||
        isBookmarkList(dropDestination.element);
  }

  setTimerProxyForTesting(timerProxy: TimerProxy) {
    this.timerProxy_ = timerProxy;
    this.dropIndicator_!.timerProxy = timerProxy;
  }

  setTouchDragEnabledForTesting(enabled: boolean) {
    this.useInPageDrag_ = enabled;
    if (enabled) {
      this.attachTouchMoveListener_();
    } else {
      this.detachTouchMoveListener_();
    }
  }

  getDragInfoForTesting(): DragInfo|null {
    return this.dragInfo_;
  }
}
