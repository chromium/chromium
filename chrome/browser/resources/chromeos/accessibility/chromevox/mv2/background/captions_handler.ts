// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Manages opening and closing the live caption bubble, as well
 * as moving ChromeVox focus to the bubble when it appears and restoring focus
 * when it goes away.
 */
import {CursorRange} from '/common/cursors/range.js';
import {TestImportManager} from '/common/testing/test_import_manager.js';

import {ChromeVoxEvent} from '../common/custom_automation_event.js';
import {SettingsManager} from '../common/settings_manager.js';

import {ChromeVoxRange, ChromeVoxRangeObserver} from './chromevox_range.js';
import {Output} from './output/output.js';

type AutomationEvent = chrome.automation.AutomationEvent;
type AutomationNode = chrome.automation.AutomationNode;
import EventType = chrome.automation.EventType;

type Listener = (evt: AutomationEvent) => void;

interface LastOutputData {
  // Index of the line in buffer.
  lineIndex: number;
  // Start and end char range in the line that is outputted. Needed to handle
  // partial lines.
  start: number;
  end: number;
}

interface LineAlignment {
  // Start index of the matched overlap in the buffered caption lines.
  oldStart: number;
  // Start index of the matched overlap in the incoming caption lines.
  curStart: number;
}

export class CaptionsHandler implements ChromeVoxRangeObserver {
  static instance: CaptionsHandler;

  private inCaptions_ = false;
  private previousFocus_: CursorRange|null = null;
  private previousPrefState_?: boolean;
  private waitingForCaptions_ = false;

  private captionsLabel_: AutomationNode|null = null;
  private readonly boundOnCaptionsLabelChanged_: Listener = () =>
      this.onCaptionsLabelChanged_();

  // Max lines of captions to keep around.
  static readonly MAX_LINES = 100;

  // Captions line buffer.
  private captionLines_: string[] = [];

  // Whether `captionLines_` has evicted leading lines since the current
  // caption stream started (allowing incoming caption bubble updates to retain
  // older lines preceding `captionLines_[0]` under `LiveCaptionScrollable`).
  private hasEvicted_ = false;

  // Timer ID for coalescing bursts of caption label accessibility events.
  private pendingUpdateTimerId_: number|null = null;

  // Tracks the last data sent to the Braille display.
  private lastOutput_: LastOutputData = {
    lineIndex: -1,
    start: -1,
    end: -1,
  };

  static init(): void {
    CaptionsHandler.instance = new CaptionsHandler();
  }

  static open(): void {
    CaptionsHandler.instance.saveLiveCaptionValue_();
    if (CaptionsHandler.instance.isLiveCaptionEnabled_()) {
      CaptionsHandler.instance.tryJumpToCaptionBubble_();
    } else {
      CaptionsHandler.instance.enableLiveCaption_();
    }
  }

  static close(): void {
    CaptionsHandler.instance.resetLiveCaption_();
    CaptionsHandler.instance.onExitCaptions_();
  }

  static inCaptions(): boolean {
    return CaptionsHandler.instance.inCaptions_;
  }

  // Returns true if the alert was handled and the default handing should be
  // skipped, false otherwise.
  maybeHandleAlert(event: ChromeVoxEvent): boolean {
    if (!this.waitingForCaptions_) {
      // Filter out captions bubble dialog alert and announcement when this is
      // in the bubble. Otherwise, the alert overwrites the braille output.
      if (this.inCaptions_ && this.captionsLabel_ &&
          (this.captionsLabel_ === this.tryFindCaptions_(event.target) ||
           (event.target.parent &&
            this.captionsLabel_ ===
                this.tryFindCaptions_(event.target.parent!)))) {
        return true;
      }

      return false;
    }

    const captionsLabel = this.tryFindCaptions_(event.target);
    if (!captionsLabel) {
      return false;
    }

    this.waitingForCaptions_ = false;
    this.jumpToCaptionBubble_(captionsLabel);
    return true;
  }

  // ChromeVoxRangeObserver implementation.
  onCurrentRangeChanged(range: CursorRange|null): void {
    if (!range) {
      return;
    }

    const currentNode = range.start.node;
    if (currentNode.className !== CAPTION_BUBBLE_LABEL) {
      this.onExitCaptions_();
    } else {
      this.startObserveCaptions_(currentNode);
    }
  }

  /** This function assumes the preference for live captions is false. */
  private enableLiveCaption_(): void {
    this.waitingForCaptions_ = true;
    chrome.accessibilityPrivate.enableLiveCaption(true);
  }

  private isLiveCaptionEnabled_(): boolean {
    return SettingsManager.getBoolean(
        'accessibility.captions.live_caption_enabled', /*isChromeVox=*/ false);
  }

  private jumpToCaptionBubble_(captionsLabel: AutomationNode): void {
    this.previousFocus_ = ChromeVoxRange.current;
    this.onEnterCaptions_();
    ChromeVoxRange.navigateTo(
        CursorRange.fromNode(captionsLabel),
        /*focus=*/ true, /*speechProps=*/ undefined,
        /*skipSettingSelection=*/ undefined,
        /*skipOutput=*/ true);
  }

  private onEnterCaptions_(): void {
    this.inCaptions_ = true;
    ChromeVoxRange.addObserver(this);
  }

  private onExitCaptions_(): void {
    this.inCaptions_ = false;
    ChromeVoxRange.removeObserver(this);
    this.stopObserveCaptions_();
    this.restoreFocus_();
  }

  private resetLiveCaption_(): void {
    // Don't disable live captions if they were enabled before we began.
    if (this.previousPrefState_) {
      return;
    }
    chrome.accessibilityPrivate.enableLiveCaption(false);
  }

  private restoreFocus_(): void {
    if (!this.previousFocus_) {
      return;
    }

    ChromeVoxRange.navigateTo(this.previousFocus_);
  }

  private saveLiveCaptionValue_(): void {
    this.previousPrefState_ = this.isLiveCaptionEnabled_();
  }

  private tryFindCaptions_(node: AutomationNode): AutomationNode|undefined {
    return node.find({attributes: {className: CAPTION_BUBBLE_LABEL}});
  }

  /**
   * Attempts to locate the caption bubble in the accessibility tree. If found,
   * moves focus there.
   */
  private async tryJumpToCaptionBubble_(): Promise<void> {
    const desktop: AutomationNode =
        await new Promise(resolve => chrome.automation.getDesktop(resolve));
    const captionsLabel = this.tryFindCaptions_(desktop);
    if (!captionsLabel) {
      return;
    }

    this.jumpToCaptionBubble_(captionsLabel);
  }

  /** Starts to observe live caption label. */
  private startObserveCaptions_(captionsLabel: AutomationNode): void {
    this.captionsLabel_ = captionsLabel;

    this.captionsLabel_.addEventListener(
        EventType.TEXT_CHANGED, this.boundOnCaptionsLabelChanged_, true);
    this.captionsLabel_.addEventListener(
        EventType.CHILDREN_CHANGED, this.boundOnCaptionsLabelChanged_, true);
    this.updateCaptions_();
  }

  /** Stops observing live caption label. */
  private stopObserveCaptions_(): void {
    if (this.pendingUpdateTimerId_ !== null) {
      clearTimeout(this.pendingUpdateTimerId_);
      this.pendingUpdateTimerId_ = null;
    }

    if (!this.captionsLabel_) {
      return;
    }

    this.captionLines_ = [];
    this.hasEvicted_ = false;
    this.resetLastOutput_();

    this.captionsLabel_.removeEventListener(
        EventType.TEXT_CHANGED, this.boundOnCaptionsLabelChanged_, true);
    this.captionsLabel_.removeEventListener(
        EventType.CHILDREN_CHANGED, this.boundOnCaptionsLabelChanged_, true);
    this.captionsLabel_ = null;
  }

  /** Invoked when captions label is changed. */
  private onCaptionsLabelChanged_(): void {
    // Coalesce bursts of accessibility events (e.g., when front-truncating a
    // scrollable label updates every virtual line child in one batch).
    if (this.pendingUpdateTimerId_ !== null) {
      return;
    }
    this.pendingUpdateTimerId_ = setTimeout(() => {
      this.pendingUpdateTimerId_ = null;
      this.updateCaptions_();
    }, 0);
  }

  /**
   * Synchronously runs any coalesced caption label update before navigating.
   */
  private flushPendingUpdate_(): void {
    if (this.pendingUpdateTimerId_ === null) {
      return;
    }
    clearTimeout(this.pendingUpdateTimerId_);
    this.pendingUpdateTimerId_ = null;
    this.updateCaptions_();
  }

  /**
   * Extracts the caption lines from captions bubble and merges with the line
   * buffer.
   */
  private updateCaptions_(): void {
    if (!this.captionsLabel_) {
      return;
    }

    const currentLines: string[] = [];
    for (const child of this.captionsLabel_.children) {
      const name = child.name;
      if (name) {
        currentLines.push(name);
      }
    }

    this.mergeLines_(currentLines);
  }

  /**
   * Finds the best alignment between `captionLines_` and `currentLines` by
   * maximizing consecutive matching lines while rejecting candidates whose
   * unmatched trailing lines exceed `Math.max(MAX_TAIL_DIFF_LINES, matched)`.
   * Supports both the standard case where `currentLines` starts inside
   * `captionLines_` and the `LiveCaptionScrollable` case where `currentLines`
   * retains older lines that `captionLines_` has already evicted.
   */
  private findAlignment_(currentLines: string[]): LineAlignment|null {
    const oldLines = this.captionLines_;
    if (oldLines.length === 0 || currentLines.length === 0) {
      return null;
    }

    const maxPossibleMatch = Math.min(oldLines.length, currentLines.length);
    let bestOldStart = -1;
    let bestCurStart = -1;
    let bestMatched = 0;

    const consider = (oldStart: number, curStart: number): void => {
      const overlap =
          Math.min(oldLines.length - oldStart, currentLines.length - curStart);
      if (overlap <= bestMatched) {
        return;
      }
      if (oldLines.length - (oldStart + overlap) >
          Math.max(MAX_TAIL_DIFF_LINES, overlap)) {
        return;
      }
      let matched = 0;
      while (matched < overlap &&
             oldLines[oldStart + matched] ===
                 currentLines[curStart + matched]) {
        matched++;
      }
      if (matched === 0) {
        return;
      }
      // Only the trailing partial-text lines of `oldLines` may change or
      // contract; reject alignments that diverge earlier in committed history.
      const oldRemainder = oldLines.length - (oldStart + matched);
      if (oldRemainder > Math.max(MAX_TAIL_DIFF_LINES, matched)) {
        return;
      }
      if (curStart > 0 && matched < 2) {
        return;
      }
      if (matched > bestMatched) {
        bestOldStart = oldStart;
        bestCurStart = curStart;
        bestMatched = matched;
      }
    };

    // Case 2 first (when `captionLines_` has evicted leading lines): iterate
    // `curStart` descending so ties prefer the most recent position in
    // `currentLines` and avoid unnecessary eviction.
    if (this.hasEvicted_) {
      for (let curStart = currentLines.length - 1; curStart >= 1; --curStart) {
        consider(0, curStart);
        if (bestMatched === maxPossibleMatch) {
          break;
        }
      }
    }

    // Case 1: `currentLines` starts at or after `captionLines_[0]`. Iterate
    // from the end so single-line ties prefer the most recent match.
    if (bestMatched < maxPossibleMatch) {
      for (let oldStart = oldLines.length - 1; oldStart >= 0; --oldStart) {
        consider(oldStart, 0);
        if (bestMatched === maxPossibleMatch) {
          break;
        }
      }
    }

    return bestMatched > 0 ? {oldStart: bestOldStart, curStart: bestCurStart} :
                             null;
  }

  /** Merge the current lines in caption bubble with the line buffer. */
  private mergeLines_(currentLines: string[]): void {
    if (currentLines.length === 0) {
      this.captionLines_ = [];
      this.hasEvicted_ = false;
      this.resetLastOutput_();
      return;
    }

    // Finds an insertion point to update the line buffer.
    const alignment = this.findAlignment_(currentLines);
    if (alignment) {
      // Align `currentLines` with `captionLines_` at the matched overlap.
      this.captionLines_.splice(
          alignment.oldStart, this.captionLines_.length - alignment.oldStart,
          ...currentLines.slice(alignment.curStart));
    } else if (currentLines.length === 1 || this.captionLines_.length === 1) {
      // If buffer is initiating, just copying over. Reset tracking if
      // `currentLines` is not relevant.
      if (this.lastOutput_.lineIndex !== -1) {
        const lastOutputText =
            this.captionLines_[this.lastOutput_.lineIndex].substring(
                this.lastOutput_.start, this.lastOutput_.end);
        if (!lastOutputText || currentLines[0].indexOf(lastOutputText) === -1) {
          this.resetLastOutput_();
        }
      }

      this.captionLines_ = [...currentLines];
      this.hasEvicted_ = false;
    } else {
      // Otherwise, restart tracking.
      this.captionLines_ = [...currentLines];
      this.hasEvicted_ = false;
      this.resetLastOutput_();
    }

    // Trim when the line buffer is more than MAX_LINES.
    if (this.captionLines_.length > CaptionsHandler.MAX_LINES) {
      const excess = this.captionLines_.length - CaptionsHandler.MAX_LINES;
      this.captionLines_.splice(0, excess);
      this.hasEvicted_ = true;
      if (this.lastOutput_.lineIndex !== -1) {
        this.lastOutput_.lineIndex -= excess;
      }
    }
    if (this.lastOutput_.lineIndex < 0) {
      this.resetLastOutput_();
    } else if (this.lastOutput_.lineIndex >= this.captionLines_.length) {
      this.output_(this.captionLines_.length - 1);
    } else {
      const activeLength =
          this.captionLines_[this.lastOutput_.lineIndex].length;
      if (this.lastOutput_.start >= activeLength) {
        this.output_(this.lastOutput_.lineIndex);
      } else if (this.lastOutput_.end > activeLength) {
        this.lastOutput_.end = activeLength;
      }
    }

    if (this.lastOutput_.lineIndex === -1 && this.captionLines_.length > 0) {
      this.output_(0);
    }
  }

  /** Reset output tracking */
  private resetLastOutput_(): void {
    this.lastOutput_ = {
      lineIndex: -1,
      start: -1,
      end: -1,
    };
  }

  /** Outputs the given line. */
  private output_(index: number, start?: number, end?: number): void {
    let text = this.captionLines_[index];

    this.lastOutput_.lineIndex = index;
    this.lastOutput_.start = start ?? 0;
    this.lastOutput_.end = end ?? text.length;

    new Output()
        .withString(
            text.substring(this.lastOutput_.start, this.lastOutput_.end))
        .go();
  }

  /** Output the previous line if there is one. */
  previous(): void {
    this.flushPendingUpdate_();

    if (this.lastOutput_.lineIndex == -1) {
      return;
    }

    // If the last output is in middle of the line, restart from the beginning.
    if (this.lastOutput_.start != 0) {
      this.output_(this.lastOutput_.lineIndex, 0);
      return;
    }

    // No more previous lines.
    if (this.lastOutput_.lineIndex == 0) {
      return;
    }

    this.output_(this.lastOutput_.lineIndex - 1);
  }

  /** Output the next line if there is one. */
  next(): void {
    this.flushPendingUpdate_();

    if (this.lastOutput_.lineIndex == -1) {
      return;
    }

    // If the last output is not at the end, start from where it stops.
    if (this.captionLines_[this.lastOutput_.lineIndex].length >
        this.lastOutput_.end) {
      this.output_(this.lastOutput_.lineIndex, this.lastOutput_.end);
      return;
    }

    // No more next lines.
    if (this.lastOutput_.lineIndex == this.captionLines_.length - 1) {
      return;
    }

    this.output_(this.lastOutput_.lineIndex + 1);
  }
}

const CAPTION_BUBBLE_LABEL = 'CaptionBubbleLabel';

// Floor on how many trailing lines of the existing buffer may differ or
// contract during an update while still treating it as the same caption stream
// (longer matched prefixes allow up to `matched` trailing lines to re-wrap so
// multi-line partial utterances don't reset tracking). Large enough to cover
// typical in-progress partial-text revisions when history is short, while small
// enough to reject false alignments deeper in committed history when switching
// streams or repeating short lines.
const MAX_TAIL_DIFF_LINES = 4;

TestImportManager.exportForTesting(CaptionsHandler);
