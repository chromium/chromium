// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

function isEmpty(rect: DOMRectReadOnly): boolean {
  return rect.width === 0 || rect.height === 0;
}

function rectsEqual(a: DOMRectReadOnly, b: DOMRectReadOnly): boolean {
  return a.left === b.left && a.top === b.top && a.width === b.width &&
      a.height === b.height;
}

// How long pointer clicks on the element are skipped after it moves. Matches
// the default of views::GetDoubleClickInterval().
const CLICK_SUPPRESSION_MS = 500;

/**
 * Tracks when an element moves or changes size within the viewport, whatever
 * the cause, so that pointer clicks made right afterwards, which may have been
 * aimed at whatever was there before, can be skipped.
 *
 * An IntersectionObserver whose root is shrunk to the element's bounds fires
 * when the element moves or grows. A ResizeObserver covers shrinking, and the
 * element getting non-empty bounds. Changes from or to empty bounds are not
 * moves.
 */
export class ElementMoveObserver {
  private element_: Element;
  private onMove_: () => void;
  private intersectionObserver_: IntersectionObserver|null = null;
  private resizeObserver_: ResizeObserver|null = null;
  private lastRect_: DOMRectReadOnly|null = null;
  // The viewport size that the IntersectionObserver's root was computed for.
  private viewportWidth_: number = 0;
  private viewportHeight_: number = 0;
  // The value of performance.now() when the element last moved, or -Infinity
  // if it hasn't.
  private lastMovedTime_: number = -Infinity;
  // The root is computed from the viewport size, so it must be recomputed when
  // the viewport resizes. Otherwise a wider viewport would widen the root, and
  // moves within the added area would go unnoticed.
  private onWindowResize_ = () => this.check_();

  /** @param onMove Optional callback run whenever the element moves. */
  constructor(element: Element, onMove: () => void = () => {}) {
    this.element_ = element;
    this.onMove_ = onMove;
  }

  /** Starts observing, or checks right away whether the element moved. */
  refresh() {
    if (!this.resizeObserver_) {
      this.resizeObserver_ = new ResizeObserver(() => this.check_());
      this.resizeObserver_.observe(this.element_);
      window.addEventListener('resize', this.onWindowResize_);
    }
    this.check_();
  }

  /** Stops observing and forgets the element's last bounds and move. */
  disconnect() {
    this.intersectionObserver_?.disconnect();
    this.intersectionObserver_ = null;
    this.resizeObserver_?.disconnect();
    this.resizeObserver_ = null;
    window.removeEventListener('resize', this.onWindowResize_);
    this.lastRect_ = null;
    this.viewportWidth_ = 0;
    this.viewportHeight_ = 0;
    this.lastMovedTime_ = -Infinity;
  }

  /**
   * Returns true if click event `e` should be ignored, because it was made
   * right after the element moved. Keyboard-initiated clicks are never
   * skipped, since moves don't change what they target.
   */
  shouldSkipClick(e: PointerEvent): boolean {
    if (e.pointerType === '') {
      return false;
    }
    // The click is hit tested against the latest layout, which the observers
    // may not have been notified of yet, so check for a move right away.
    if (this.resizeObserver_) {
      this.check_();
    }
    return e.timeStamp - this.lastMovedTime_ < CLICK_SUPPRESSION_MS;
  }

  // Records a move if the element's bounds changed, and watches for it moving
  // away from its current bounds.
  private check_() {
    const rect = this.element_.getBoundingClientRect();
    const root = document.documentElement;
    const lastRect = this.lastRect_;
    const moved = !lastRect || !rectsEqual(lastRect, rect);
    const viewportResized = root.clientWidth !== this.viewportWidth_ ||
        root.clientHeight !== this.viewportHeight_;
    if (!moved && !viewportResized) {
      return;
    }
    if (moved && lastRect && !isEmpty(lastRect) && !isEmpty(rect)) {
      this.lastMovedTime_ = performance.now();
      this.onMove_();
    }
    this.lastRect_ = rect;
    this.viewportWidth_ = root.clientWidth;
    this.viewportHeight_ = root.clientHeight;

    this.intersectionObserver_?.disconnect();
    this.intersectionObserver_ = null;
    if (isEmpty(rect)) {
      return;
    }
    // Round the insets down so that the root always contains the element.
    const top = Math.floor(rect.top);
    const left = Math.floor(rect.left);
    const right = Math.floor(root.clientWidth - rect.right);
    const bottom = Math.floor(root.clientHeight - rect.bottom);
    this.intersectionObserver_ = new IntersectionObserver(() => this.check_(), {
      rootMargin: `${- top}px ${- right}px ${- bottom}px ${- left}px`,
      threshold: 1,
    });
    this.intersectionObserver_.observe(this.element_);
  }
}
