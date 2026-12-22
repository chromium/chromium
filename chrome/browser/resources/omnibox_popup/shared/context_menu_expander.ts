// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ContextualEntrypointAndMenuElement} from '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import {assert} from '//resources/js/assert.js';

// Room left below the menu: the action menu keeps a 16px viewport buffer
// (`VIEWPORT_BUFFER_PX` in contextual_action_menu.ts), plus space for its
// drop shadow.
export const MENU_BOTTOM_MARGIN_PX = 24;

// How long to wait for the browser to grow the popup before placing the menu
// where it fits.
const VIEWPORT_RESIZE_TIMEOUT_MS = 500;

function waitForViewportHeight(
    height: number, timeoutMs: number, signal: AbortSignal): Promise<void> {
  const start = performance.now();
  return new Promise(resolve => {
    let rafId: number|null = null;
    const done = () => {
      if (rafId !== null) {
        cancelAnimationFrame(rafId);
        rafId = null;
      }
      signal.removeEventListener('abort', done);
      resolve();
    };
    if (signal.aborted) {
      resolve();
      return;
    }
    signal.addEventListener('abort', done, {once: true});
    const check = () => {
      rafId = null;
      if (window.innerHeight >= height ||
          performance.now() - start >= timeoutMs) {
        done();
        return;
      }
      rafId = requestAnimationFrame(check);
    };
    check();
  });
}

/**
 * Makes room for the WebUI context menu in the omnibox popups
 * (`kWebUIOmniboxPopupWebUIContextMenu`).
 *
 * The popup is sized to its document (auto-resize), so a menu that drops down
 * below the omnibox would be clipped by the bottom of the popup. While the
 * menu is open, this grows the document so that it ends below the menu. The
 * popup grows with it, and the menu is placed again, now below its anchor.
 * The extra space is transparent when the page paints the popup's shadow, so
 * the menu appears to float below the omnibox. Closing the menu shrinks the
 * popup back.
 *
 * This grows the popup rather than letting the menu extend past it:
 * - A non-modal menu (`nonModal`) is laid out in the document, but the menu
 *   limits its height and position to the current window, so the document
 *   wouldn't grow past the window, and neither would the popup.
 * - An unbounded menu (`setUnbounded()`, through `unboundedMenuEnabled`) gets
 *   its own surface, but switches the menu to its unbounded layout, and can't
 *   be used where the omnibox is itself hosted in an unbounded element, since
 *   unbounded elements can't nest.
 *
 * When the omnibox is hosted in an unbounded element (the Unbounded Element
 * API), the page's window stays the size of the location bar. The unbounded
 * element's surface covers the element and its descendants, including the
 * menu, so nothing needs to grow. Unbounded elements can't nest, so the menu
 * can't get its own surface. Instead, pass the unbounded element as
 * `container` to `onMenuOpened()`. This pins the container in place while the
 * menu is open, so that focusing the menu can't scroll the small host
 * document, and closes the menu on clicks outside it, which a non-modal menu
 * doesn't do itself. The host must open the menu non-modally (`nonModal`), so
 * that it renders inside the container rather than in the host window's top
 * layer, and with `useScreenBounds`, so that it isn't limited to the host
 * window.
 *
 * Hosts must set `keepOpenOnResize` on the menu element, since growing the
 * popup resizes the window, and call `dispose()` when they're removed or
 * hidden, since the menu doesn't report closing then.
 */
export class ContextMenuExpander {
  private target_: ContextualEntrypointAndMenuElement|null = null;
  // The unbounded element that hosts the omnibox, if any, and the inline
  // styles it had before it was pinned.
  private container_: HTMLElement|null = null;
  private containerStyle_: string|null = null;
  private resizeObserver_: ResizeObserver|null = null;
  private resizeUpdateTimerId_: number|null = null;
  // The document height requested for the current menu, and the height that
  // the popup didn't reach in time, if any. The latter keeps the menu from
  // being hidden again while waiting for a height the popup can't reach.
  private requiredHeight_: number = 0;
  private timedOutHeight_: number = 0;
  private updating_: boolean = false;
  // Set when the menu's size changes while an update is in flight.
  private pendingUpdate_: boolean = false;
  // Incremented on every reset so that in-flight updates for an earlier menu
  // session bail out.
  private generation_: number = 0;
  private timeoutMs_: number;
  // Removes the window and document listeners added while a menu is open.
  private listenerController_: AbortController|null = null;
  private idleResolvers_: Array<() => void> = [];

  constructor(timeoutMs: number = VIEWPORT_RESIZE_TIMEOUT_MS) {
    this.timeoutMs_ = timeoutMs;
  }

  /**
   * Call from the `context-menu-opened` event of `target`. `container` is the
   * unbounded element that hosts the omnibox, if any.
   */
  onMenuOpened(
      target: ContextualEntrypointAndMenuElement,
      container: HTMLElement|null = null) {
    this.reset_();
    this.target_ = target;
    this.listenerController_ = new AbortController();
    const signal = this.listenerController_.signal;
    if (container) {
      this.pinContainer_(container);
      document.addEventListener(
          'pointerdown', (e: PointerEvent) => this.onPointerDown_(e),
          {signal, capture: true});
      return;
    }
    // Tab suggestions arrive asynchronously and change the menu's height.
    // Defer out of the ResizeObserver delivery loop because `update_()`
    // resizes ancestor elements (such as `document.body`), which may also be
    // observed by the menu.
    this.resizeObserver_ = new ResizeObserver(() => {
      if (this.resizeUpdateTimerId_ === null) {
        this.resizeUpdateTimerId_ = window.setTimeout(() => {
          this.resizeUpdateTimerId_ = null;
          this.update_();
        }, 0);
      }
    });
    this.resizeObserver_.observe(target.$.menu.getDialog());
    // The menu stays open when the window resizes, e.g. when the popup grows
    // late or the browser window is resized, so place it again then.
    window.addEventListener('resize', () => this.onWindowResize_(), {signal});
    this.update_();
  }

  /** Call from the `context-menu-closed` event. */
  onMenuClosed() {
    this.reset_();
  }

  /**
   * Closes the menu, if open, and shrinks the popup back. Call when the host
   * is removed from the DOM or the popup is hidden.
   */
  dispose() {
    const target = this.target_;
    this.reset_();
    if (target?.$.menu.open) {
      target.closeMenu();
    }
  }

  /** Resolves once no update is in flight. For tests. */
  whenIdleForTesting(): Promise<void> {
    if (!this.updating_ && !this.pendingUpdate_ &&
        this.resizeUpdateTimerId_ === null) {
      return Promise.resolve();
    }
    return new Promise(resolve => this.idleResolvers_.push(resolve));
  }

  private notifyIdle_() {
    if (this.resizeUpdateTimerId_ !== null) {
      return;
    }
    const resolvers = this.idleResolvers_;
    this.idleResolvers_ = [];
    resolvers.forEach(resolve => resolve());
  }

  // Fixes the container where it is, so the document has nothing to scroll.
  // Focusing the non-modal menu would otherwise scroll the host document,
  // which is only as tall as the location bar, and move the container's
  // content out of its surface.
  private pinContainer_(container: HTMLElement) {
    // The menu moves focus into itself before reporting that it opened, which
    // may already have scrolled the container's scroll ancestors. Pin the
    // container where it is when they aren't scrolled, and unscroll them.
    const rect = container.getBoundingClientRect();
    let scrollTop = 0;
    let scrollLeft = 0;
    const scrolled: Element[] = [];
    for (let node: Node|null = container.parentNode; node;
         node = node instanceof ShadowRoot ? node.host : node.parentNode) {
      if (node instanceof Element && (node.scrollTop || node.scrollLeft)) {
        scrollTop += node.scrollTop;
        scrollLeft += node.scrollLeft;
        scrolled.push(node);
      }
    }
    this.container_ = container;
    this.containerStyle_ = container.getAttribute('style');
    container.style.position = 'fixed';
    container.style.top = `${rect.top + scrollTop}px`;
    container.style.left = `${rect.left + scrollLeft}px`;
    container.style.right = 'auto';
    container.style.width = `${rect.width}px`;
    for (const element of scrolled) {
      element.scrollTop = 0;
      element.scrollLeft = 0;
    }
  }

  private onPointerDown_(e: PointerEvent) {
    const target = this.target_;
    // Clicks on the entrypoint toggle the menu themselves, and `target`
    // contains the dialog.
    if (!target || e.composedPath().includes(target)) {
      return;
    }
    target.closeMenu();
  }

  private onWindowResize_() {
    const target = this.target_;
    if (!target || this.updating_) {
      return;
    }
    if (this.timedOutHeight_ && window.innerHeight >= this.timedOutHeight_) {
      // The popup reached the height after the wait timed out.
      this.timedOutHeight_ = 0;
    }
    const anchor = target.getMenuAnchor();
    if (target.isConnected && anchor && target.$.menu.open &&
        this.getRequiredHeight_(anchor, target.$.menu.getDialog()) ===
            this.requiredHeight_) {
      // The popup already has, or can't reach, the height that the menu
      // needs, so place the menu again without hiding it.
      target.repositionMenu();
      return;
    }
    this.update_();
  }

  private reset_() {
    this.generation_++;
    this.resizeObserver_?.disconnect();
    this.resizeObserver_ = null;
    if (this.resizeUpdateTimerId_ !== null) {
      window.clearTimeout(this.resizeUpdateTimerId_);
      this.resizeUpdateTimerId_ = null;
    }
    this.listenerController_?.abort();
    this.listenerController_ = null;
    if (this.target_) {
      this.target_.$.menu.getDialog().style.opacity = '';
    }
    this.target_ = null;
    this.requiredHeight_ = 0;
    this.timedOutHeight_ = 0;
    this.updating_ = false;
    this.pendingUpdate_ = false;
    if (this.container_) {
      if (this.containerStyle_ === null) {
        this.container_.removeAttribute('style');
      } else {
        this.container_.setAttribute('style', this.containerStyle_);
      }
      this.container_ = null;
      this.containerStyle_ = null;
    }
    document.body.style.minHeight = '';
    this.notifyIdle_();
  }

  // The document height that ends below the menu placed below `anchor`.
  private getRequiredHeight_(anchor: HTMLElement, dialog: HTMLElement): number {
    return Math.ceil(
        anchor.getBoundingClientRect().bottom + dialog.scrollHeight +
        MENU_BOTTOM_MARGIN_PX);
  }

  private isPlacedBelow_(anchor: HTMLElement, dialog: HTMLElement): boolean {
    const anchorRect = anchor.getBoundingClientRect();
    const dialogRect = dialog.getBoundingClientRect();
    return dialogRect.top >= anchorRect.bottom - 1 &&
        dialogRect.bottom <= window.innerHeight;
  }

  // Grows the document so that it ends at `bottom`, in client coordinates,
  // and waits for the popup to grow. Returns whether it did in time.
  private async growTo_(bottom: number): Promise<boolean> {
    assert(this.listenerController_);
    document.body.style.minHeight = `${bottom}px`;
    await waitForViewportHeight(
        bottom, this.timeoutMs_, this.listenerController_.signal);
    return window.innerHeight >= bottom;
  }

  private async update_() {
    const target = this.target_;
    if (!target) {
      return;
    }
    if (this.updating_) {
      this.pendingUpdate_ = true;
      return;
    }
    const menu = target.$.menu;
    const anchor = target.getMenuAnchor();
    if (!target.isConnected || !anchor || !menu.open) {
      // The menu was removed, e.g. by a re-render, without reporting that it
      // closed.
      this.reset_();
      return;
    }
    const dialog = menu.getDialog();
    const requiredHeight = this.getRequiredHeight_(anchor, dialog);
    if (requiredHeight === this.requiredHeight_ &&
        (requiredHeight === this.timedOutHeight_ ||
         this.isPlacedBelow_(anchor, dialog))) {
      this.notifyIdle_();
      return;
    }

    const generation = this.generation_;
    this.updating_ = true;
    // Make the menu transparent until it's placed below the anchor, so it
    // doesn't flash where it fit before the popup grew. Unlike
    // `visibility: hidden`, this keeps the menu focusable, so the focus that
    // `cr-action-menu` moves into it sticks. A modal dialog is in the top
    // layer, where the opacity of its ancestors doesn't apply, so set it on
    // the dialog itself.
    dialog.style.opacity = '0';
    this.requiredHeight_ = requiredHeight;
    const grown = await this.growTo_(requiredHeight);
    if (generation !== this.generation_) {
      // The menu was closed, or reopened, meanwhile.
      return;
    }
    if (!target.isConnected || !target.getMenuAnchor() || !menu.open) {
      // The menu was removed meanwhile without reporting that it closed.
      this.reset_();
      return;
    }
    this.updating_ = false;
    if (!grown) {
      this.timedOutHeight_ = requiredHeight;
    }
    target.repositionMenu();
    dialog.style.opacity = '';
    if (this.pendingUpdate_) {
      this.pendingUpdate_ = false;
      this.update_();
      return;
    }
    this.notifyIdle_();
  }
}
