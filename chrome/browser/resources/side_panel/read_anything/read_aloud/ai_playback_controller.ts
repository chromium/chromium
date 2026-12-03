// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {VisualBrowserProxy} from '../app/visual_browser_proxy.js';
import {VisualBrowserProxyImpl} from '../app/visual_browser_proxy.js';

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
  private readonly isEnabled_: boolean =
      this.visualBrowserProxy_
          .isReadAnythingReadAloudExperimentalPlaybackUiEnabled();
  private isActive_: boolean = false;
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

  toggle(hasContent: boolean) {
    if (!this.isEnabled_ || (!this.isActive_ && !hasContent)) {
      return;
    }
    this.isActive_ = !this.isActive_;
    this.audioBrowserProxy_.onAiPlaybackStateChanged(this.isActive_);
    this.notifyStateChange_();
  }

  reset() {
    if (!this.isActive_) {
      return;
    }
    this.isActive_ = false;
    this.audioBrowserProxy_.onAiPlaybackStateChanged(false);
    this.notifyStateChange_();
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
