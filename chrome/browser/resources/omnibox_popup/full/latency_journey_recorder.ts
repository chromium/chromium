// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {MetricsReporterImpl} from '//resources/js/metrics_reporter/metrics_reporter.js';
import type {LatencyJourney, OmniboxInputState} from 'chrome://omnibox-popup.top-chrome/shared/omnibox_popup.mojom-webui.js';

// A journey whose frame hasn't been presented yet, with what the recorder
// needs to know of the state that it ends on.
interface PendingJourney {
  journey: LatencyJourney;
  tabId: number;
  userInputInProgress: boolean;
  // Whether this journey is waiting on a presentation-time request, rather
  // than waiting for the document to be visible and have focus.
  observingFrame: boolean;
}

// The first frame that showed the input ready, i.e. focused for `tabId` while
// the document was visible and had focus, which paints the input's caret.
interface ReadyFrame {
  tabId: number;
  presentationTime: Promise<bigint|null>;
}

/**
 * Records the latency journeys that the browser sends with input states
 * (`OmniboxInputState.latencyJourney`). Each journey ends with the presentation
 * time of the first frame after its state is applied while the document is
 * visible and has focus. If its state draws no new frame, it ends with the
 * first frame that showed the input ready instead. If the document is hidden
 * or loses focus before the frame, the old frame request is ignored and the
 * journey waits for the next ready frame. A journey is dropped if the browser
 * replaces its state or stops showing its tab focused. Journeys are reported to
 * the browser with `MetricsReporter.umaReportLongTimeSpan()`.
 *
 * Its owner tells it when a state is applied, when the browser replaces the
 * input's state or focus, when the document is shown or hidden, and when the
 * window gets or loses focus.
 */
export class LatencyJourneyRecorder {
  // The unfinished journey, if any, from when its state is applied until its
  // frame is presented or a browser signal replaces its state. Only one journey
  // is pending at a time, since a newer journey replaces the previous one.
  private pendingJourney_: PendingJourney|null = null;

  // The tab of the last state applied, if that state focused the input.
  private focusedTabId_: number|null = null;

  // The first frame that showed the input ready (see `ReadyFrame`), until the
  // input stops being ready. Focus and states reach the document over
  // different channels, so a journey can come with a state that this frame
  // already showed. That state draws no frame, so the journey ends with this
  // one instead. This assumes that the journey started before the frame, as
  // the startup's does.
  private readyFrame_: ReadyFrame|null = null;

  // Incremented whenever in-flight frame observations are invalidated (on hide,
  // blur, tab switch, or journey drop) so stale `requestPresentationTime()`
  // promises, including requests left queued while hidden, are ignored.
  private frameEpoch_: number = 0;

  // Whether the document has focus, from the window's `focus` and `blur`
  // events. Not `document.hasFocus()`, which also needs the page to be active:
  // the browser activates the page over another channel than it focuses it,
  // with no event, so a journey that waited on it could wait forever. Blink
  // also needs the page to be active to paint the caret, so a journey that
  // ends in that gap can end a frame before the caret shows.
  private documentFocused_: boolean = document.hasFocus();

  /**
   * `waitForRender_` resolves once the owner's pending DOM updates (e.g. Lit
   * renders) are done, still in the same task, so that the next frame shows
   * them.
   */
  constructor(private readonly waitForRender_: () => Promise<unknown>) {}

  /**
   * Called after the owner applies `state`, in the same task, so that the next
   * frame shows it.
   */
  onInputStateApplied(state: OmniboxInputState) {
    if (this.shouldDropPendingJourney_(state)) {
      this.dropPendingJourney_();
    }
    const focusedTabId = state.isFocused ? state.tabId : null;
    // Refine an unknown tab ID (0) in place rather than discarding the
    // in-flight caret frame.
    if (this.pendingJourney_?.tabId === 0 && focusedTabId !== null &&
        focusedTabId !== 0) {
      this.pendingJourney_.tabId = focusedTabId;
      if (this.readyFrame_?.tabId === 0) {
        this.readyFrame_.tabId = focusedTabId;
      }
    }
    // A tab switch can show another tab with the same ID, e.g. 0 if unknown.
    if (state.isTabSwitch || focusedTabId !== this.readyFrame_?.tabId) {
      this.forgetReadyFrame_();
    }
    this.focusedTabId_ = focusedTabId;
    if (state.latencyJourney === null) {
      // Focus can reach the document before the state that focuses the input.
      // Then this state's frame is the first to show the input ready.
      this.observePendingJourney_();
      return;
    }
    this.pendingJourney_ = {
      journey: state.latencyJourney,
      tabId: state.tabId,
      userInputInProgress: state.userInputInProgress,
      observingFrame: false,
    };
    if (this.isDocumentVisibleAndFocused_()) {
      this.observePendingJourney_(this.requestNextPresentationTime_());
    }
  }

  /**
   * Called when the browser blurs the input, enters keyword mode or clears the
   * popup, which replaces the state that the pending journey ends on.
   */
  onInputStateReplaced() {
    this.dropPendingJourney_();
    this.focusedTabId_ = null;
    this.forgetReadyFrame_();
  }

  /**
   * Called when the document becomes visible, after the owner applies any focus
   * that it deferred while hidden.
   */
  onDocumentVisible() {
    this.observePendingJourney_();
  }

  /** Called when the document is hidden. */
  onDocumentHidden() {
    this.forgetReadyFrame_();
  }

  /** Called when the window gets or loses focus. */
  onDocumentFocusChanged(focused: boolean) {
    this.documentFocused_ = focused;
    if (focused) {
      this.observePendingJourney_();
    } else {
      this.forgetReadyFrame_();
    }
  }

  /**
   * Whether the next frame can end a journey.
   * `chrome.requestPresentationTime()` can't observe a hidden document's
   * frames, and Blink only paints the input's caret once the document has
   * focus, which the browser gives the popup in a later task than the state.
   */
  private isDocumentVisibleAndFocused_(): boolean {
    return document.visibilityState === 'visible' && this.documentFocused_;
  }

  /**
   * Keeps the ready frame when the input is ready, and starts observing the
   * next frame for `pendingJourney_` if it isn't already observing one.
   */
  private observePendingJourney_(statePresentationTime?: Promise<bigint|null>) {
    if (!this.isDocumentVisibleAndFocused_()) {
      return;
    }
    this.keepReadyFrameIfReady_(statePresentationTime);
    const pending = this.pendingJourney_;
    if (pending === null || pending.observingFrame) {
      return;
    }
    pending.observingFrame = true;
    const epoch = ++this.frameEpoch_;
    const readyFrame = this.readyFrame_;
    const presentationTime = statePresentationTime ??
        readyFrame?.presentationTime ?? this.requestNextPresentationTime_();
    this.reportWhenPresented_(pending, epoch, presentationTime, readyFrame);
  }

  /**
   * Keeps the frame of `presentationTime`, or else the next frame, as the ready
   * frame if the input is ready and there's none yet.
   */
  private keepReadyFrameIfReady_(presentationTime?: Promise<bigint|null>) {
    if (this.readyFrame_ !== null || this.focusedTabId_ === null ||
        !this.isDocumentVisibleAndFocused_()) {
      return;
    }
    this.readyFrame_ = {
      tabId: this.focusedTabId_,
      presentationTime: presentationTime ?? this.requestNextPresentationTime_(),
    };
  }

  private forgetReadyFrame_() {
    this.readyFrame_ = null;
    this.frameEpoch_++;
    if (this.pendingJourney_?.observingFrame) {
      this.pendingJourney_.observingFrame = false;
    }
  }

  private dropPendingJourney_() {
    if (this.pendingJourney_ === null) {
      return;
    }
    if (this.pendingJourney_.observingFrame) {
      // Marks in traces why the journey got no time.
      performance.mark('LatencyJourneyRecorder::reportWhenPresented_:NotReady');
    }
    this.pendingJourney_ = null;
    this.frameEpoch_++;
  }

  /**
   * Whether `state` replaces the state that the pending journey ends on. Other
   * states, e.g. a focus restored right after a tab change, only refine it.
   */
  private shouldDropPendingJourney_(state: OmniboxInputState): boolean {
    const pending = this.pendingJourney_;
    if (pending === null) {
      return false;
    }
    // `isTabSwitch` is false for the first state of a tab without a saved
    // omnibox state that takes focus, e.g. a new NTP (see
    // `OmniboxPopupViewFullWebUI::OnTabChanged()`), so also compare the tab
    // IDs, unless the pending journey's tab is unknown (ID 0).
    const showsAnotherTab = state.isTabSwitch ||
        (pending.tabId !== 0 && state.tabId !== pending.tabId);
    const startsUserInput =
        state.userInputInProgress && !pending.userInputInProgress;
    return state.latencyJourney !== null || !state.isFocused ||
        showsAnotherTab || startsUserInput;
  }

  /**
   * Reports `pending.journey` to the browser with `presentationTime`. If that
   * frame gives no time, the journey ends with `readyFrame` instead. If
   * `frameEpoch_` advances or `pending` is dropped before a frame resolves,
   * this call returns without reporting.
   */
  private async reportWhenPresented_(
      pending: PendingJourney, epoch: number,
      presentationTime: Promise<bigint|null>, readyFrame: ReadyFrame|null) {
    let time = await presentationTime;
    if (epoch !== this.frameEpoch_ || pending !== this.pendingJourney_) {
      return;
    }
    if (time === null && readyFrame !== null &&
        readyFrame.presentationTime !== presentationTime) {
      time = await readyFrame.presentationTime;
      if (epoch !== this.frameEpoch_ || pending !== this.pendingJourney_) {
        return;
      }
    }
    this.pendingJourney_ = null;
    if (time === null) {
      // Marks in traces why the journey got no time.
      // TODO(b/578627841): Also record dropped journeys in UMA, with a
      // per-journey outcome, including the journeys dropped while they wait
      // for the document to be visible and have focus or for their frame, so
      // that field data shows whether drops skew the histograms.
      performance.mark(
          'LatencyJourneyRecorder::reportWhenPresented_:NotPresented');
      return;
    }
    MetricsReporterImpl.getInstance().umaReportLongTimeSpan(
        pending.journey.histogramName, pending.journey.startTime.internalValue,
        time);
  }

  /**
   * Returns the presentation time of the next frame, which shows the DOM
   * changes made in this task, including the owner's pending renders. Must be
   * called in that task, while the document is visible, since
   * `chrome.requestPresentationTime()` doesn't request a frame. Resolves to
   * null if this task changed nothing, or if the frame isn't presented.
   */
  private async requestNextPresentationTime_(): Promise<bigint|null> {
    // Lit renders property changes in a microtask, so wait for the renders,
    // still in this task.
    await this.waitForRender_();
    return chrome.requestPresentationTime();
  }
}
