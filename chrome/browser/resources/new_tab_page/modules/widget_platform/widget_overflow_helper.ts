// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Helpers shared by NTP widgets that fit a list of rows (or a
 * grid of tiles) to the height of their container by hiding whole rows instead
 * of clipping them.
 */

interface HideOverflowingRowsOptions {
  // Whether the first row stays visible even if it overflows `container`.
  // Defaults to false.
  keepFirst?: boolean;
}

/**
 * Unhides every row in `rows`, then hides the first row extending past the
 * bottom of `container` and every row after it. `rows` must be in layout
 * order. Returns the number of hidden rows.
 */
export function hideOverflowingRows(
    container: HTMLElement, rows: readonly HTMLElement[],
    options?: HideOverflowingRowsOptions): number {
  if (rows.length === 0) {
    return 0;
  }

  // Unhide all rows before measuring so growing the container reveals
  // previously hidden rows.
  for (const row of rows) {
    row.hidden = false;
  }

  const containerRect = container.getBoundingClientRect();
  if (containerRect.height <= 0) {
    return 0;
  }

  const maxBottom = containerRect.bottom + 0.5;
  const keepFirst = options?.keepFirst ?? false;
  let hiddenCount = 0;
  for (let i = 0; i < rows.length; i++) {
    if (keepFirst && i === 0) {
      continue;
    }
    const row = rows[i]!;
    if (hiddenCount > 0 || row.getBoundingClientRect().bottom > maxBottom) {
      row.hidden = true;
      hiddenCount++;
    }
  }
  return hiddenCount;
}

/**
 * Observes the size of a single element and runs `callback` at most once per
 * animation frame after it changes.
 */
export class WidgetOverflowObserver {
  private readonly callback_: () => void;
  private observer_: ResizeObserver|null = null;
  private target_: HTMLElement|null = null;
  private rafId_: number|null = null;

  constructor(callback: () => void) {
    this.callback_ = callback;
  }

  /**
   * Starts observing `target`, replacing any previously observed element.
   * Passing null stops observing.
   */
  observe(target: HTMLElement|null) {
    if (target === this.target_) {
      return;
    }
    this.disconnect();
    if (target) {
      this.target_ = target;
      this.observer_ = new ResizeObserver(() => this.schedule_());
      this.observer_.observe(target);
    }
  }

  disconnect() {
    if (this.rafId_ !== null) {
      cancelAnimationFrame(this.rafId_);
      this.rafId_ = null;
    }
    if (this.observer_) {
      this.observer_.disconnect();
      this.observer_ = null;
    }
    this.target_ = null;
  }

  private schedule_() {
    if (this.rafId_ !== null) {
      return;
    }
    this.rafId_ = requestAnimationFrame(() => {
      this.rafId_ = null;
      if (this.target_?.isConnected) {
        this.callback_();
      }
    });
  }
}
