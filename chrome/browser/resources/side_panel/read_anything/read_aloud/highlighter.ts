// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert} from '//resources/js/assert.js';

import type {AudioBrowserProxy} from './audio_browser_proxy.js';
import {AudioBrowserProxyImpl} from './audio_browser_proxy.js';
import {MovementGranularity, PhraseHighlight, SentenceHighlight, WordHighlight} from './movement.js';
import type {Highlight} from './movement.js';
import {getReadAloudModel} from './read_aloud_model.js';
import type {ReadAloudModel} from './read_aloud_model.js';
import type {Segment} from './read_aloud_types.js';
import {getCurrentSpeechRate} from './speech_presentation_rules.js';
import {VoiceLanguageController} from './voice_language_controller.js';
import {hasEspeakIdentifier} from './voice_language_conversions.js';
import {WordBoundaries} from './word_boundaries.js';

// Manages state and drawing of visual highlights for read aloud.
export class ReadAloudHighlighter {
  private previousGranularities_: MovementGranularity[] = [];
  private currentGranularity_: MovementGranularity|null = null;
  private wordBoundaries_: WordBoundaries = WordBoundaries.getInstance();
  private allowAutoScroll_ = true;
  private voiceLanguageController_ = VoiceLanguageController.getInstance();
  private readAloudModel_: ReadAloudModel = getReadAloudModel();
  private audioBrowserProxy_: AudioBrowserProxy =
      AudioBrowserProxyImpl.getInstance();

  hasCurrentGranularity(): boolean {
    return !!this.currentGranularity_;
  }

  updateAutoScroll(): void {
    this.allowAutoScroll_ =
        !!this.currentGranularity_ && this.currentGranularity_.isVisible();
  }

  // Highlights the current granularity. `sentenceSegments` is only used for
  // sentence highlighting. Returns the current word's segments when word
  // highlighting is used, or null otherwise.
  highlightCurrentGranularity(
      sentenceSegments: Segment[], scrollIntoView: boolean,
      shouldUpdateSentenceHighlight: boolean,
      activeVoice: SpeechSynthesisVoice|
      null = this.voiceLanguageController_.getCurrentVoice()): Segment[]|null {
    const highlightGranularity =
        this.getEffectiveHighlightingGranularity_(activeVoice);
    switch (highlightGranularity) {
      case this.audioBrowserProxy_.getNoHighlighting():
      // Even without highlighting, we may still need to calculate the sentence
      // highlight, so that it's visible as soon as the user turns on sentence
      // highlighting. The highlight will not be visible, since the highlight
      // color in this case will be transparent. However, we don't need to
      // recalculate the sentence highlights sometimes, such as during word
      // boundary events when sentence highlighting is used, since these
      // highlights have already been calculated.
      case this.audioBrowserProxy_.getSentenceHighlighting():
        if (shouldUpdateSentenceHighlight) {
          this.highlightCurrentSentence_(sentenceSegments, scrollIntoView);
        }
        return null;
      case this.audioBrowserProxy_.getWordHighlighting():
        return this.highlightCurrentWordOrPhrase_(/*highlightPhrases=*/ false);
      case this.audioBrowserProxy_.getPhraseHighlighting():
        this.highlightCurrentWordOrPhrase_(/*highlightPhrases=*/ true);
        return null;
      case this.audioBrowserProxy_.getAutoHighlighting():
      default:
        // This cannot happen, but ensures the switch statement is exhaustive.
        assert(false, 'invalid value for effective highlight');
    }
  }

  onWillMoveToNextGranularity(
      segments: Segment[],
      activeVoice: SpeechSynthesisVoice|
      null = this.voiceLanguageController_.getCurrentVoice()) {
    const highlightGranularity =
        this.getEffectiveHighlightingGranularity_(activeVoice);
    if (highlightGranularity !==
        this.audioBrowserProxy_.getSentenceHighlighting()) {
      // When we're about to move to the next granularity, ensure the rest of
      // the sentence we are about to skip is still highlighted with previous
      // highlight formatting.
      this.highlightCurrentSentence_(
          segments, /*scrollIntoView=*/ false,
          /* previousHighlightOnly=*/ true);
    }


    if (this.currentGranularity_) {
      this.currentGranularity_.setPrevious();
      this.previousGranularities_.push(this.currentGranularity_);
      this.currentGranularity_ = null;
    }
  }

  onWillMoveToPreviousGranularity() {
    if (this.currentGranularity_) {
      this.currentGranularity_.clearFormatting();
      this.currentGranularity_ = null;
      const lastPrevious = this.previousGranularities_.pop();
      lastPrevious?.clearFormatting();
    }
  }

  // Restores the highlight formatting to the existing previous granularity
  // queue if there is one.
  restorePreviousHighlighting() {
    this.previousGranularities_.forEach(highlight => highlight.setPrevious());
  }

  // Removes all highlight formatting, but maintains the previous granularity
  // queue.
  clearHighlightFormatting() {
    if (this.currentGranularity_) {
      this.currentGranularity_.clearFormatting();
      this.currentGranularity_ = null;
    }
    this.previousGranularities_.forEach(
        highlight => highlight.clearFormatting());
  }

  // Clears all the formatting and discards the granularity queue.
  reset() {
    this.clearHighlightFormatting();
    this.previousGranularities_ = [];
  }

  // Returns whether phrases will be highlighted, after accounting for the
  // selected granularity, whether phrase highlighting is enabled, and the
  // speech rate, voice, and language.
  willHighlightPhrases(
      activeVoice: SpeechSynthesisVoice|
      null = this.voiceLanguageController_.getCurrentVoice()): boolean {
    return this.getEffectiveHighlightingGranularity_(activeVoice) ===
        this.audioBrowserProxy_.getPhraseHighlighting();
  }

  private getEffectiveHighlightingGranularity_(
      activeVoice: SpeechSynthesisVoice|null): number {
    // Parse all of the conditions that control highlighting and return the
    // effective highlighting granularity.
    const highlight = this.audioBrowserProxy_.getHighlightGranularity();
    if (highlight === this.audioBrowserProxy_.getNoHighlighting() ||
        highlight === this.audioBrowserProxy_.getSentenceHighlighting()) {
      return highlight;
    }

    if (this.wordBoundaries_.notSupported() ||
        hasEspeakIdentifier(activeVoice)) {
      // Fall back where word highlighting is not possible. Since espeak
      // boundaries are different than Google TTS word boundaries, fall back
      // to sentence boundaries in that case too.
      return this.audioBrowserProxy_.getSentenceHighlighting();
    }

    const currentSpeechRate: number = getCurrentSpeechRate();

    if (!this.audioBrowserProxy_.isPhraseHighlightingEnabled() ||
        !this.isPhraseHighlightingSupportedForLanguage_()) {
      // Choose sentence highlighting for fast voices.
      if (currentSpeechRate > 1.2 &&
          highlight === this.audioBrowserProxy_.getAutoHighlighting()) {
        return this.audioBrowserProxy_.getSentenceHighlighting();
      }

      // In other cases where phrase highlighting is off or unsupported for the
      // speech language, choose word highlighting.
      return this.audioBrowserProxy_.getWordHighlighting();
    }

    if (highlight === this.audioBrowserProxy_.getAutoHighlighting()) {
      if (currentSpeechRate <= 0.8) {
        return this.audioBrowserProxy_.getWordHighlighting();
      } else if (currentSpeechRate >= 2.0) {
        return this.audioBrowserProxy_.getSentenceHighlighting();
      } else {
        return this.audioBrowserProxy_.getPhraseHighlighting();
      }
    }

    // In other cases, return what the user selected (i.e. word/phrase).
    return highlight;
  }

  // The phrase segmentation model is only trained on English text.
  private isPhraseHighlightingSupportedForLanguage_(): boolean {
    return this.audioBrowserProxy_.getBaseLanguageForSpeech().toLowerCase() ===
        'en';
  }

  private highlightCurrentWordOrPhrase_(highlightPhrases: boolean): Segment[] {
    const {
      speechUtteranceStartIndex,
      previouslySpokenIndex,
      speechUtteranceLength,
    } = this.wordBoundaries_.state;
    const index = speechUtteranceStartIndex + previouslySpokenIndex;
    const highlightSegments =
        this.readAloudModel_.getHighlightForCurrentSegmentIndex(
            index, highlightPhrases);

    if (this.currentGranularity_) {
      this.currentGranularity_.onWillHighlightWordOrPhrase(highlightSegments);
    }
    const highlight = highlightPhrases ?
        new PhraseHighlight(highlightSegments) :
        new WordHighlight(highlightSegments, speechUtteranceLength);
    if (!highlight.isEmpty()) {
      this.addHighlightToCurrentGranularity_(highlight);
      this.scrollHighlightIntoView_();
    }
    return highlightSegments;
  }

  private highlightCurrentSentence_(
      segments: Segment[], scrollIntoView: boolean,
      previousHighlightOnly: boolean = false) {
    if (!segments.length) {
      return;
    }

    const highlight = new SentenceHighlight(segments);
    if (previousHighlightOnly) {
      highlight.setPrevious();
    }
    this.addHighlightToCurrentGranularity_(highlight);
    if (scrollIntoView) {
      this.scrollHighlightIntoView_();
    }
  }

  private addHighlightToCurrentGranularity_(highlight: Highlight) {
    if (highlight.isEmpty()) {
      return;
    }

    // If there's no current granularity yet, it means the last granularity is
    // finished (or this is the first granularity), so create a new one.
    // Otherwise, the given highlight is likely a word or phrase that is less
    // than a full granularity on its own, so add it to the existing
    // granularity.
    if (!this.currentGranularity_) {
      this.currentGranularity_ = new MovementGranularity();
    }
    this.currentGranularity_.addHighlight(highlight);
  }

  private scrollHighlightIntoView_() {
    if (!this.allowAutoScroll_) {
      this.updateAutoScroll();
      if (!this.allowAutoScroll_) {
        return;
      }
    }


    this.currentGranularity_?.scrollIntoView();
  }

  static getInstance(): ReadAloudHighlighter {
    return instance || (instance = new ReadAloudHighlighter());
  }

  static setInstance(obj: ReadAloudHighlighter) {
    instance = obj;
  }
}

let instance: ReadAloudHighlighter|null = null;
