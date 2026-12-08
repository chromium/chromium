// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {VisualBrowserProxy} from '../app/visual_browser_proxy.js';
import {VisualBrowserProxyImpl} from '../app/visual_browser_proxy.js';
import {ReadAnythingAiPlaybackFeedbackDialogOutcome} from '../shared/metrics_browser_proxy.js';
import {ReadAnythingLogger} from '../shared/read_anything_logger.js';

import {AiFeedbackState} from './ai_playback_types.js';
import type {AiNegativeFeedbackReason} from './ai_playback_types.js';
import type {AudioBrowserProxy} from './audio_browser_proxy.js';
import {AudioBrowserProxyImpl} from './audio_browser_proxy.js';

export interface AiPlaybackListener {
  onAiPlaybackStateChange(): void;
}

// Manages AI Playback UI state and browser proxy notifications for Reading
// Mode.
export class AiPlaybackController {
  private visualBrowserProxy_: VisualBrowserProxy =
      VisualBrowserProxyImpl.getInstance();
  private audioBrowserProxy_: AudioBrowserProxy =
      AudioBrowserProxyImpl.getInstance();
  private logger_: ReadAnythingLogger = ReadAnythingLogger.getInstance();
  private readonly isEnabled_: boolean =
      this.visualBrowserProxy_
          .isReadAnythingReadAloudExperimentalPlaybackUiEnabled();
  private isActive_: boolean = false;
  private feedbackState_: AiFeedbackState = AiFeedbackState.NONE;
  private isFeedbackDialogOpen_: boolean = false;
  private listeners_: Set<AiPlaybackListener> = new Set();

  addListener(listener: AiPlaybackListener) {
    this.listeners_.add(listener);
  }

  removeListener(listener: AiPlaybackListener) {
    this.listeners_.delete(listener);
  }

  isEnabled(): boolean {
    return this.isEnabled_;
  }

  isActive(): boolean {
    return this.isActive_;
  }

  getFeedbackState(): AiFeedbackState {
    return this.feedbackState_;
  }

  isFeedbackDialogOpen(): boolean {
    return this.isFeedbackDialogOpen_;
  }

  toggle(hasContent: boolean) {
    if (!this.isEnabled_ || (!this.isActive_ && !hasContent)) {
      return;
    }
    this.isActive_ = !this.isActive_;
    this.clearFeedbackState_();
    this.audioBrowserProxy_.onAiPlaybackStateChanged(this.isActive_);
    this.notifyStateChange_();
  }

  reset() {
    if (!this.isActive_) {
      return;
    }
    this.isActive_ = false;
    this.clearFeedbackState_();
    this.audioBrowserProxy_.onAiPlaybackStateChanged(false);
    this.notifyStateChange_();
  }

  private canTriggerFeedback_(): boolean {
    return this.isActive_ && !this.isFeedbackDialogOpen_;
  }

  submitPositiveFeedback() {
    // Latch THUMBS_UP since submitted feedback cannot be retracted.
    if (!this.canTriggerFeedback_() ||
        this.feedbackState_ === AiFeedbackState.THUMBS_UP) {
      return;
    }
    this.feedbackState_ = AiFeedbackState.THUMBS_UP;
    this.audioBrowserProxy_.sendAiPlaybackFeedback(
        /*isPositive=*/ true, /*reasons=*/[], /*otherText=*/ '');
    this.notifyStateChange_();
  }

  openFeedbackDialog() {
    if (!this.canTriggerFeedback_()) {
      return;
    }
    this.isFeedbackDialogOpen_ = true;
    this.notifyStateChange_();
  }

  closeFeedbackDialog(isUserInitiated: boolean) {
    if (!this.isFeedbackDialogOpen_) {
      return;
    }
    if (isUserInitiated) {
      this.logger_.logAiFeedbackDialogOutcome(
          ReadAnythingAiPlaybackFeedbackDialogOutcome.CANCELLED);
    }
    this.isFeedbackDialogOpen_ = false;
    this.notifyStateChange_();
  }

  submitNegativeFeedback(
      reasons: AiNegativeFeedbackReason[], otherText: string) {
    // TODO(crbug.com/519192248): Allow otherText-only submissions once
    // otherText is wired through AudioBrowserProxyImpl over Mojo.
    if (!this.isFeedbackDialogOpen_ || reasons.length === 0) {
      return;
    }
    this.isFeedbackDialogOpen_ = false;
    this.feedbackState_ = AiFeedbackState.THUMBS_DOWN;
    this.logger_.logAiFeedbackDialogOutcome(
        ReadAnythingAiPlaybackFeedbackDialogOutcome.SUBMITTED);
    this.audioBrowserProxy_.sendAiPlaybackFeedback(
        /*isPositive=*/ false, reasons, otherText);
    this.notifyStateChange_();
  }

  private clearFeedbackState_() {
    this.feedbackState_ = AiFeedbackState.NONE;
    this.isFeedbackDialogOpen_ = false;
  }

  private notifyStateChange_() {
    this.listeners_.forEach(l => l.onAiPlaybackStateChange());
  }

  static getInstance(): AiPlaybackController {
    return instance || (instance = new AiPlaybackController());
  }

  static setInstance(obj: AiPlaybackController) {
    instance = obj;
  }
}

let instance: AiPlaybackController|null = null;
