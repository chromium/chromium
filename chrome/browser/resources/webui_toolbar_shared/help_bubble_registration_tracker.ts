// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {ANCHOR_HIGHLIGHT_CLASS} from 'chrome://resources/cr_components/help_bubble/help_bubble_controller.js';
import type {HelpBubbleOptions} from 'chrome://resources/cr_components/help_bubble/help_bubble_controller.js';
import type {HelpBubbleMixinInterface} from 'chrome://resources/cr_components/help_bubble/help_bubble_mixin_interface.js';

export interface HelpBubbleRegistrationConfig {
  getAnchor?: () => HTMLElement;
  getOptions?: () => HelpBubbleOptions;
  beforeRegister?: (signal: AbortSignal) => Promise<void>| void;
  onReset?: () => void;
}

/**
 * Reconciles a single dynamic help-bubble registration for `host`: registers
 * only while `host.isConnected`, aborts pending async work on state changes or
 * disconnect, clears stale external `help-anchor-highlight` classes, and runs
 * `onReset` whenever an active registration is dropped (since
 * `TrackedElementManager.stopTracking()` does not invoke
 * `onHighlightChanged(false)`).
 */
export class HelpBubbleRegistrationTracker {
  private host_: HTMLElement&HelpBubbleMixinInterface;
  private config_: HelpBubbleRegistrationConfig;
  private registeredId_: string|null = null;
  private registeredAnchor_: HTMLElement|null = null;
  private pendingId_: string|null = null;
  private abortController_: AbortController|null = null;

  constructor(
      host: HTMLElement&HelpBubbleMixinInterface,
      config: HelpBubbleRegistrationConfig = {}) {
    this.host_ = host;
    this.config_ = config;
  }

  /**
   * Reconciles registration for `desiredId`. No-ops when `desiredId` matches
   * the active or pending ID (`getAnchor` and `getOptions` are sampled only
   * when starting a new registration).
   */
  sync(desiredId: string|null) {
    const nextId = this.host_.isConnected ? desiredId : null;
    const currentTargetId = this.pendingId_ ?? this.registeredId_;
    if (nextId === currentTargetId) {
      return;
    }
    this.abortPending_();
    if (this.registeredId_) {
      const prevId = this.registeredId_;
      const prevAnchor = this.registeredAnchor_;
      this.registeredId_ = null;
      this.registeredAnchor_ = null;
      this.host_.unregisterHelpBubble(prevId);
      prevAnchor?.classList.remove(ANCHOR_HIGHLIGHT_CLASS);
      this.config_.onReset?.();
    }
    if (!nextId) {
      return;
    }
    const controller = new AbortController();
    this.abortController_ = controller;
    this.pendingId_ = nextId;
    const maybePromise = this.config_.beforeRegister?.(controller.signal);
    if (maybePromise) {
      maybePromise.then(
          () => this.finishRegister_(nextId, controller.signal), error => {
            if (this.abortController_ === controller) {
              this.pendingId_ = null;
              this.abortController_ = null;
            }
            if (!controller.signal.aborted) {
              throw error;
            }
          });
    } else {
      this.finishRegister_(nextId, controller.signal);
    }
  }

  /**
   * Must be called from `disconnectedCallback()` after
   * `super.disconnectedCallback()` so `HelpBubbleMixin` has already cleared
   * active bubble controllers before `onReset` runs.
   */
  onDisconnected() {
    this.abortPending_();
    if (this.registeredId_) {
      // HelpBubbleMixin's disconnectedCallback unregisters active bubbles.
      const prevAnchor = this.registeredAnchor_;
      this.registeredId_ = null;
      this.registeredAnchor_ = null;
      prevAnchor?.classList.remove(ANCHOR_HIGHLIGHT_CLASS);
      this.config_.onReset?.();
    }
  }

  private finishRegister_(id: string, signal: AbortSignal) {
    if (signal.aborted || !this.host_.isConnected) {
      return;
    }
    const anchor =
        this.config_.getAnchor ? this.config_.getAnchor() : this.host_;
    const options = this.config_.getOptions?.();
    this.pendingId_ = null;
    this.registeredId_ = id;
    this.registeredAnchor_ = anchor;
    this.abortController_ = null;
    this.host_.registerHelpBubble(id, anchor, options);
  }

  private abortPending_() {
    this.pendingId_ = null;
    if (this.abortController_) {
      this.abortController_.abort();
      this.abortController_ = null;
    }
  }
}
