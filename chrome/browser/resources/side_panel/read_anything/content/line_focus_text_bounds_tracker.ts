// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {calculateTextBounds} from '../shared/rect_calculations.js';

import type {LineFocusModel} from './line_focus_model.js';

// Measures and caches text bounds in LineFocusModel so they stay up to date
// across scroll and layout changes. Shared across movement modes to avoid
// redundant DOM reads. Doesn't move focus or scroll the view, but measure()
// clears the model's scrolling line Y since it may not match the new bounds.
export class LineFocusTextBoundsTracker {
  private textContentContainer_: HTMLElement|null = null;
  private scroller_: Element|null = null;

  // Scroll position that `model_.getTextBounds()` is currently synced to.
  private lastSyncedScrollTop_: number = 0;
  private viewportHeight_: number = 0;
  private containerOffsetHeight_: number = 0;
  private containerOffsetWidth_: number = 0;

  constructor(private model_: LineFocusModel) {}

  // Returns the live scrollTop of the cached scroller (or 0 before first
  // measure()).
  getScrollTop(): number {
    return this.scroller_?.scrollTop ?? 0;
  }

  // Measures DOM text bounds and stores them in model_.
  measure(container: HTMLElement, height: number): void {
    this.textContentContainer_ = container;
    this.scroller_ = container.closest('.sp-scroller');
    this.viewportHeight_ = height;
    this.lastSyncedScrollTop_ = this.scroller_?.scrollTop ?? 0;
    this.containerOffsetHeight_ = container.offsetHeight;
    this.containerOffsetWidth_ = container.offsetWidth;
    const {minY, maxY, bounds} = calculateTextBounds(container, height);
    this.model_.setMinY(minY);
    this.model_.setMaxY(maxY);
    this.model_.setTextBounds(bounds);
    this.model_.setScrollingLineY(null);
  }

  // Shifts cached model_.getTextBounds() by scroller_.scrollTop delta without
  // walking the DOM. Returns the scrollDiff applied.
  syncWithScroll(): number {
    if (!this.scroller_) {
      return 0;
    }
    const scrollDiff = this.scroller_.scrollTop - this.lastSyncedScrollTop_;
    if (scrollDiff !== 0) {
      // Create new rects so previously returned rects are not mutated.
      this.model_.setTextBounds(this.model_.getTextBounds().map(rect => {
        return new DOMRect(
            rect.x, rect.y - scrollDiff, rect.width, rect.height);
      }));
      this.lastSyncedScrollTop_ = this.scroller_.scrollTop;
    }
    return scrollDiff;
  }

  // Re-measures if bounds are missing or the container size changed, since
  // content can reflow without onTextLocationsChange() (e.g. when an image or
  // font finishes loading). Otherwise, shifts cached bounds by scroll delta.
  syncOrRemeasure(): void {
    if (this.model_.getTextBounds().length === 0 ||
        this.haveContainerDimensionsChanged_()) {
      if (this.textContentContainer_) {
        this.measure(this.textContentContainer_, this.viewportHeight_);
      }
    } else {
      this.syncWithScroll();
    }
  }

  private haveContainerDimensionsChanged_(): boolean {
    return !!this.textContentContainer_ &&
        (this.textContentContainer_.offsetHeight !==
             this.containerOffsetHeight_ ||
         this.textContentContainer_.offsetWidth !== this.containerOffsetWidth_);
  }
}
