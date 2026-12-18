// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * Runs a callback after a delay, canceling any previously scheduled call.
 */
export class Debouncer {
  private durationMs_: number;
  private timeoutId_: number|null = null;

  constructor(durationMs: number) {
    this.durationMs_ = durationMs;
  }

  /** Cancels any pending callback. */
  clear() {
    if (this.timeoutId_ !== null) {
      clearTimeout(this.timeoutId_);
      this.timeoutId_ = null;
    }
  }

  /** Schedules `fn` to run after the delay, canceling any pending call. */
  call(fn: () => void) {
    this.clear();
    this.timeoutId_ = setTimeout(() => {
      this.timeoutId_ = null;
      fn();
    }, this.durationMs_);
  }
}
