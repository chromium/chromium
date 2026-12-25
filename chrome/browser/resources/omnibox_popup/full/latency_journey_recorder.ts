// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {MetricsReporterImpl} from '//resources/js/metrics_reporter/metrics_reporter.js';
import type {LatencyJourney, OmniboxInputState} from 'chrome://omnibox-popup.top-chrome/shared/omnibox_popup.mojom-webui.js';

// How a journey ended once it started: recorded, or why it was dropped.
// Recorded in `${histogramName}.Outcome`, as in
// Omnibox.Latency.ActivationToReady.FullWebUI.Outcome. These values are
// persisted to logs. Entries should not be renumbered and numeric values should
// never be reused.
// LINT.IfChange(LatencyJourneyOutcome)
export enum LatencyJourneyOutcome {
  RECORDED = 0,
  // The frame was presented before the journey started.
  ENDED_BEFORE_START = 1,
  // The browser blurred the input or sent a state with the input blurred
  // before the frame.
  FOCUS_WITHDRAWN = 2,
  // `chrome.requestPresentationTime()` resolved null some time after the
  // request, since the frame wasn't presented or its commit had no visual
  // update.
  FRAME_NOT_PRESENTED = 3,
  ANOTHER_TAB = 4,
  REPLACED_BY_NEWER_JOURNEY = 5,
  USER_INPUT_STARTED = 6,
  KEYWORD_MODE_ENTERED = 7,
  POPUP_CLEARED = 8,
  // Only recorded by the browser, for the Views omnibox.
  COMPOSITOR_HIDDEN = 9,
  NO_COMPOSITOR = 10,
  WINDOW_NOT_SHOWN = 11,
  // Recorded with the ready frame, since the journey's own state drew no new
  // frame.
  RECORDED_WITH_READY_FRAME = 12,
  // Only recorded by the browser, before it hands the journey to the page.
  HELD_FOCUS_LOST = 13,
  NO_FOCUS_HANDOFF = 14,
  // `chrome.requestPresentationTime()` resolved null right away, since the
  // task requested no frame.
  NO_FRAME_REQUESTED = 15,
  MAX_VALUE = NO_FRAME_REQUESTED,
}
// LINT.ThenChange(//chrome/browser/ui/views/omnibox/omnibox_latency_tracker.h:OmniboxLatencyJourneyOutcome,
// //tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxLatencyJourneyOutcome)

// What `requestNextPresentationTime_()` resolves with if its task requested no
// frame. `chrome.requestPresentationTime()` then resolves null right away,
// while it resolves null later for a frame that isn't presented.
const NO_FRAME_REQUESTED = Symbol('noFrameRequested');

// A frame's presentation time, null if it wasn't presented, or
// `NO_FRAME_REQUESTED`.
type FrameTime = bigint|null|typeof NO_FRAME_REQUESTED;

// A journey whose frame hasn't been presented yet, with what the recorder
// needs to know of the state that it ends on.
interface PendingJourney {
  journey: LatencyJourney;
  tabId: number;
  userInputInProgress: boolean;
  // When the page applied the state, from `chrome.timeTicks`.
  appliedTime: bigint;
  // The `ReadyFrame` that this journey last started watching, or null before
  // it has watched one. While it matches `readyFrame_`, the journey is
  // observing a frame.
  readyFrame: ReadyFrame|null;
}

// The first frame that showed the input ready, i.e. focused for `tabId` while
// the document was visible and had focus, which paints the input's caret.
interface ReadyFrame {
  tabId: number;
  presentationTime: Promise<FrameTime>;
}

// Records how `journey` ended, in `${journey.histogramName}.Outcome`.
function recordOutcome(
    journey: LatencyJourney, outcome: LatencyJourneyOutcome) {
  chrome.histograms.recordEnumerationValue(
      `${journey.histogramName}.Outcome`, outcome,
      LatencyJourneyOutcome.MAX_VALUE + 1);
}

// Records how long `journey` waited for the document to be visible and have
// focus, from `appliedTime` until `readyTime`, in
// `${journey.histogramName}.WaitForReady`. Both times come from the page's
// clock.
function recordWaitForReady(
    journey: LatencyJourney, appliedTime: bigint, readyTime: bigint) {
  MetricsReporterImpl.getInstance().umaReportLongTimeSpan(
      `${journey.histogramName}.WaitForReady`, appliedTime, readyTime);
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
 * the browser with `MetricsReporter.umaReportLongTimeSpan()`. How each journey
 * ended, and how long it waited for the document, are recorded too.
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
    const dropOutcome = this.getDropOutcome_(state);
    if (dropOutcome !== null) {
      this.dropPendingJourney_(dropOutcome);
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
    if (this.focusedTabId_ === null) {
      if (state.latencyJourney !== null) {
        recordOutcome(
            state.latencyJourney, LatencyJourneyOutcome.FOCUS_WITHDRAWN);
      }
      return;
    }
    if (state.latencyJourney === null) {
      // Focus can reach the document before the state that focuses the input.
      // Then this state's frame is the first to show the input ready.
      this.observePendingJourney_();
      return;
    }
    const appliedTime = chrome.timeTicks.nowInMicroseconds();
    this.pendingJourney_ = {
      journey: state.latencyJourney,
      tabId: state.tabId,
      userInputInProgress: state.userInputInProgress,
      appliedTime,
      readyFrame: null,
    };
    if (this.isDocumentVisibleAndFocused_()) {
      this.observePendingJourney_(
          this.requestNextPresentationTime_(), appliedTime);
    }
  }

  /**
   * Called when the browser blurs the input, enters keyword mode or clears the
   * popup, with that `outcome`, which replaces the state that the pending
   * journey ends on.
   */
  onInputStateReplaced(outcome: LatencyJourneyOutcome) {
    this.dropPendingJourney_(outcome);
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
   * next frame for `pendingJourney_` if it isn't already watching
   * `readyFrame_`.
   */
  private observePendingJourney_(
      statePresentationTime?: Promise<FrameTime>, readyTime?: bigint) {
    if (!this.isDocumentVisibleAndFocused_()) {
      return;
    }
    this.keepReadyFrameIfReady_(statePresentationTime);
    const pending = this.pendingJourney_;
    const readyFrame = this.readyFrame_;
    if (pending === null || readyFrame === null ||
        pending.readyFrame === readyFrame) {
      return;
    }
    pending.readyFrame = readyFrame;
    const presentationTime =
        statePresentationTime ?? readyFrame.presentationTime;
    this.reportWhenPresented_(
        pending, presentationTime, readyFrame,
        readyTime ?? chrome.timeTicks.nowInMicroseconds());
  }

  /**
   * Keeps the frame of `presentationTime`, or else the next frame, as the ready
   * frame if the input is ready and there's none yet.
   */
  private keepReadyFrameIfReady_(presentationTime?: Promise<FrameTime>) {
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
  }

  private dropPendingJourney_(outcome: LatencyJourneyOutcome) {
    const pending = this.pendingJourney_;
    if (pending === null) {
      return;
    }
    if (this.readyFrame_ !== null && pending.readyFrame === this.readyFrame_) {
      // Marks in traces why the journey got no time.
      performance.mark('LatencyJourneyRecorder::reportWhenPresented_:NotReady');
    }
    recordOutcome(pending.journey, outcome);
    this.pendingJourney_ = null;
  }

  /**
   * Returns why applying `state` replaces the state that the pending journey
   * ends on, or null if it doesn't. Other states, e.g. a focus restored right
   * after a tab change, only refine it.
   */
  private getDropOutcome_(state: OmniboxInputState): LatencyJourneyOutcome
      |null {
    const pending = this.pendingJourney_;
    if (pending === null) {
      return null;
    }
    if (!state.isFocused) {
      return LatencyJourneyOutcome.FOCUS_WITHDRAWN;
    }
    if (state.latencyJourney !== null) {
      return LatencyJourneyOutcome.REPLACED_BY_NEWER_JOURNEY;
    }
    // `isTabSwitch` is false for the first state of a tab without a saved
    // omnibox state that takes focus, e.g. a new NTP (see
    // `OmniboxPopupViewFullWebUI::OnTabChanged()`), so also compare the tab
    // IDs, unless the pending journey's tab is unknown (ID 0).
    if (state.isTabSwitch ||
        (pending.tabId !== 0 && state.tabId !== pending.tabId)) {
      return LatencyJourneyOutcome.ANOTHER_TAB;
    }
    if (state.userInputInProgress && !pending.userInputInProgress) {
      return LatencyJourneyOutcome.USER_INPUT_STARTED;
    }
    return null;
  }

  /**
   * Reports `pending.journey` to the browser with `presentationTime`. If that
   * frame gives no time, the journey ends with `readyFrame` instead. If
   * `readyFrame` is no longer `readyFrame_` or `pending` is dropped before a
   * frame resolves, this call returns without reporting.
   */
  private async reportWhenPresented_(
      pending: PendingJourney, presentationTime: Promise<FrameTime>,
      readyFrame: ReadyFrame, readyTime: bigint) {
    let time = await presentationTime;
    if (readyFrame !== this.readyFrame_ || pending !== this.pendingJourney_) {
      return;
    }
    let outcome = LatencyJourneyOutcome.RECORDED;
    let sawFrameNotPresented = time === null;
    if (typeof time !== 'bigint' &&
        readyFrame.presentationTime !== presentationTime) {
      time = await readyFrame.presentationTime;
      if (readyFrame !== this.readyFrame_ || pending !== this.pendingJourney_) {
        return;
      }
      sawFrameNotPresented = sawFrameNotPresented || time === null;
      outcome = LatencyJourneyOutcome.RECORDED_WITH_READY_FRAME;
    }
    this.pendingJourney_ = null;
    recordWaitForReady(pending.journey, pending.appliedTime, readyTime);
    if (typeof time !== 'bigint') {
      // Marks in traces why the journey got no time.
      performance.mark(
          'LatencyJourneyRecorder::reportWhenPresented_:NotPresented');
      recordOutcome(
          pending.journey,
          sawFrameNotPresented ? LatencyJourneyOutcome.FRAME_NOT_PRESENTED :
                                 LatencyJourneyOutcome.NO_FRAME_REQUESTED);
      return;
    }
    // `MetricsReporter` would drop this span without a trace. It can only
    // happen if the clocks of the processes involved disagree.
    if (time < pending.journey.startTime.internalValue) {
      recordOutcome(pending.journey, LatencyJourneyOutcome.ENDED_BEFORE_START);
      return;
    }
    MetricsReporterImpl.getInstance().umaReportLongTimeSpan(
        pending.journey.histogramName, pending.journey.startTime.internalValue,
        time);
    recordOutcome(pending.journey, outcome);
  }

  /**
   * Returns the presentation time of the next frame, which shows the DOM
   * changes made in this task, including the owner's pending renders. Must be
   * called in that task, while the document is visible, since
   * `chrome.requestPresentationTime()` doesn't request a frame. Resolves to
   * `NO_FRAME_REQUESTED` if this task requested no frame, or to null if the
   * frame isn't presented or its commit has no visual update.
   */
  private async requestNextPresentationTime_(): Promise<FrameTime> {
    // Lit renders property changes in a microtask, so wait for the renders,
    // still in this task.
    await this.waitForRender_();
    const presentationTime = chrome.requestPresentationTime();
    // It resolves null right away if this task requested no frame, and later
    // if the frame isn't presented. A promise that's already settled wins.
    const pending = Symbol();
    if (await Promise.race([presentationTime, pending]) === null) {
      return NO_FRAME_REQUESTED;
    }
    return presentationTime;
  }
}
