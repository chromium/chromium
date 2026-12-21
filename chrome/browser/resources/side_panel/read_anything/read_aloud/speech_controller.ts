// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {loadTimeData} from '//resources/js/load_time_data.js';

import type {VisualBrowserProxy} from '../app/visual_browser_proxy.js';
import {VisualBrowserProxyImpl} from '../app/visual_browser_proxy.js';
import {NodeStore} from '../content/node_store.js';
import type {ContentPosition} from '../content/read_anything_types.js';
import {ContentPositionSource, PendingLineFocusPosition} from '../content/read_anything_types.js';
import {HighlightGranularity} from '../read_anything_webui_enums.mojom-webui.js';
import {playFromSelectionTimeout} from '../shared/common.js';
import type {MetricsBrowserProxy} from '../shared/metrics_browser_proxy.js';
import {MetricsBrowserProxyImpl, ReadAloudSettingsChange} from '../shared/metrics_browser_proxy.js';
import {ReadAnythingLogger, SpeechControls} from '../shared/read_anything_logger.js';
import {TextSegmenter} from '../shared/text_segmenter.js';
import {getNextValidNodeFromPosition} from '../shared/tree_traversal.js';

import type {AudioBrowserProxy} from './audio_browser_proxy.js';
import {AudioBrowserProxyImpl} from './audio_browser_proxy.js';
import {ReadAloudHighlighter} from './highlighter.js';
import {getReadAloudModel} from './read_aloud_model.js';
import type {ReadAloudModel} from './read_aloud_model.js';
import {ReadAloudNode} from './read_aloud_types.js';
import type {Segment} from './read_aloud_types.js';
import type {SpeechBrowserProxy} from './speech_browser_proxy.js';
import {SpeechBrowserProxyImpl} from './speech_browser_proxy.js';
import {PauseActionSource, SpeechEngineState, SpeechModel} from './speech_model.js';
import type {SpeechPlayingState} from './speech_model.js';
import {getCurrentSpeechRate, isInvalidHighlightForWordHighlighting} from './speech_presentation_rules.js';
import {VoiceLanguageController} from './voice_language_controller.js';
import {areVoicesEqual} from './voice_language_conversions.js';
import {WordBoundaries} from './word_boundaries.js';

// The maximum speech length that should be used with remote voices
// due to a TTS engine bug with voices timing out on too-long text.
export const MAX_SPEECH_LENGTH: number = 175;

// The timeout threshold is 10 seconds. If no speech has occurred approximately
// 10 seconds after pressing play, there's likely an engine error.
// After 10 seconds, an engine stall is logged. After 15 seconds, a recovery
// failure and attempt to reload the extension failure is logged. Reading mode
// doesn't reload at 10 seconds to avoid race conditions with recovery attempts
// inside the extension.
// <if expr="not is_chromeos">
const ENGINE_TIMEOUT_THRESHOLD_MS: number = 10 * 1000;
const ENGINE_RECOVERY_TIMEOUT_THRESHOLD_MS: number = 15 * 1000;
// </if>

export interface SpeechListener {
  onIsSpeechActiveChange(): void;
  onIsAudioCurrentlyPlayingChange(): void;
  onEngineStateChange(): void;
  onPreviewVoicePlaying(): void;
  onPlayingFromSelection(): void;
  onWordBoundary(segments: Segment[]): void;
}

export class SpeechController {
  private audioBrowserProxy_: AudioBrowserProxy =
      AudioBrowserProxyImpl.getInstance();
  private metricsBrowserProxy_: MetricsBrowserProxy =
      MetricsBrowserProxyImpl.getInstance();
  private visualBrowserProxy_: VisualBrowserProxy =
      VisualBrowserProxyImpl.getInstance();
  private model_: SpeechModel = new SpeechModel();
  private speech_: SpeechBrowserProxy = SpeechBrowserProxyImpl.getInstance();
  private logger_: ReadAnythingLogger = ReadAnythingLogger.getInstance();
  private nodeStore_: NodeStore = NodeStore.getInstance();
  private voiceLanguageController_: VoiceLanguageController =
      VoiceLanguageController.getInstance();
  private wordBoundaries_: WordBoundaries = WordBoundaries.getInstance();
  private highlighter_: ReadAloudHighlighter =
      ReadAloudHighlighter.getInstance();
  private listeners_: SpeechListener[] = [];
  private readAloudModel_: ReadAloudModel = getReadAloudModel();
  private engineTimeoutId_: number|null = null;
  private engineRecoveryTimeoutId_: number|null = null;
  private suppressSpeechRestart_: boolean = false;

  constructor() {
    // Send over the initial state.
    this.clearReadAloudState();
    this.isSpeechActiveChanged_(this.isSpeechActive());
    this.audioBrowserProxy_.onLockScreen.addListener(
        this.onLockScreen.bind(this));
    this.audioBrowserProxy_.readingModeWillClose.addListener(
        this.onReadingModeWillClose.bind(this));
    this.audioBrowserProxy_.onTabMuteStateChange.addListener(
        this.onTabMuteStateChange.bind(this));
  }

  resetForNewContent() {
    if (!this.model_.getSavedSpeechPlayingState()) {
      this.logSpeechPlaybackSessionPerPage_();
    }

    // Reset the read aloud model because there's new content.
    this.readAloudModel_.resetModel();

    this.clearReadAloudState();
  }

  addListener(listener: SpeechListener) {
    this.listeners_.push(listener);
  }

  private setState_(state: SpeechPlayingState) {
    const wasSpeechActive = this.isSpeechActive();
    const wasAudioPlaying = this.isAudioCurrentlyPlaying();
    this.model_.setState(state);
    if (state.isSpeechActive !== wasSpeechActive) {
      this.isSpeechActiveChanged_(state.isSpeechActive);
    }
    if (state.isAudioCurrentlyPlaying !== wasAudioPlaying) {
      this.isAudioCurrentlyPlayingChanged_(state.isAudioCurrentlyPlaying);
    }
  }

  isSpeechActive(): boolean {
    return this.model_.isSpeechActive();
  }

  private setIsSpeechActive_(isSpeechActive: boolean) {
    if (isSpeechActive !== this.isSpeechActive()) {
      this.model_.setIsSpeechActive(isSpeechActive);
      this.isSpeechActiveChanged_(isSpeechActive);
    }
  }

  isSpeechBeingRepositioned(): boolean {
    return this.model_.isSpeechBeingRepositioned();
  }

  isAudioCurrentlyPlaying(): boolean {
    return this.model_.isAudioCurrentlyPlaying();
  }

  private setIsAudioCurrentlyPlaying_(isAudioCurrentlyPlaying: boolean) {
    if (isAudioCurrentlyPlaying !== this.isAudioCurrentlyPlaying()) {
      this.model_.setIsAudioCurrentlyPlaying(isAudioCurrentlyPlaying);
      this.isAudioCurrentlyPlayingChanged_(isAudioCurrentlyPlaying);
    }
  }

  isEngineLoaded(): boolean {
    return this.model_.getEngineState() === SpeechEngineState.LOADED;
  }

  private setEngineState_(state: SpeechEngineState) {
    if (state !== this.model_.getEngineState()) {
      this.model_.setEngineState(state);
      this.listeners_.forEach(l => l.onEngineStateChange());
    }
  }

  getPreviewVoicePlaying(): SpeechSynthesisVoice|null {
    return this.model_.getPreviewVoicePlaying();
  }

  private setPreviewVoicePlaying_(voice: SpeechSynthesisVoice|null) {
    if (voice !== this.model_.getPreviewVoicePlaying()) {
      this.model_.setPreviewVoicePlaying(voice);
      this.listeners_.forEach(l => l.onPreviewVoicePlaying());
    }
  }

  hasSpeechBeenTriggered(): boolean {
    return this.model_.hasSpeechBeenTriggered();
  }

  setHasSpeechBeenTriggered(hasSpeechBeenTriggered: boolean) {
    this.model_.setHasSpeechBeenTriggered(hasSpeechBeenTriggered);
  }

  isSpeechTreeInitialized(): boolean {
    return this.readAloudModel_.isInitialized();
  }

  isPausedFromButton(): boolean {
    return this.model_.getPauseSource() === PauseActionSource.BUTTON_CLICK;
  }

  isTemporaryPause(): boolean {
    const source = this.model_.getPauseSource();
    return (source === PauseActionSource.VOICE_PREVIEW) ||
        (source === PauseActionSource.VOICE_SETTINGS_CHANGE);
  }

  initializeSpeechTree(context?: Node) {
    if (context && !this.model_.getContextNode()) {
      this.model_.setContextNode(context);
    }

    const contextNode = this.model_.getContextNode();
    if (!contextNode || this.isSpeechTreeInitialized()) {
      return;
    }

    // TODO: crbug.com/40927698 - This step should be skipped on migrating to
    // a non-AXPosition-based text segmentation strategy.
    this.readAloudModel_.init(contextNode);
  }

  // Called when the user moves line focus to new content (mouse, scroll, or
  // keyboard). Sets a pending position that Play hit-tests and starts from.
  // The hit test is deferred to avoid forcing layout on every move.
  onLineFocusContentMove(focalPoint: number) {
    // Speech-driven line focus moves must not be recorded, or the next resume
    // would replay from the line start via playFromContentPosition_.
    if (this.isSpeechActive() || this.isTemporaryPause()) {
      return;
    }
    this.model_.setCurrentContentPosition(
        new PendingLineFocusPosition(focalPoint));
  }

  // Called when the focus window moves without user input (e.g. recentering
  // after a font size change). Only updates a pending line focus position so it
  // stays under the window; never creates one, so a paused resume position is
  // kept.
  onLineFocusVisualMove(focalPoint: number) {
    if (this.model_.getCurrentContentPosition() instanceof
        PendingLineFocusPosition) {
      this.model_.setCurrentContentPosition(
          new PendingLineFocusPosition(focalPoint));
    }
  }

  onLineFocusChange(position: CaretPosition|null) {
    if (!position) {
      this.clearCurrentContentPosition_(ContentPositionSource.LINE_FOCUS);
      return;
    }
    let node: Node = position.offsetNode;
    let offset: number = position.offset;
    if (node && this.nodeStore_.getAncestor(node)) {
      const ancestor = this.nodeStore_.getAncestor(node)!;
      node = ancestor.node;
      offset += ancestor.offset;
    }
    this.model_.setCurrentContentPosition({
      node,
      offset,
      source: ContentPositionSource.LINE_FOCUS,
    });
  }

  onSelectionChange(position: ContentPosition|null) {
    if (position) {
      this.model_.setCurrentContentPosition(position);
    } else {
      this.clearCurrentContentPosition_(ContentPositionSource.SELECTION);
    }
    this.highlighter_.clearHighlightFormatting();
  }

  // Clears the current content position only if `source` set it, so losing a
  // selection doesn't drop a line focus position and vice versa.
  private clearCurrentContentPosition_(source: ContentPositionSource) {
    if (this.model_.getCurrentContentPosition()?.source === source) {
      this.model_.setCurrentContentPosition(null);
    }
  }

  // If the screen is locked during speech, we should stop speaking.
  onLockScreen() {
    if (this.isSpeechActive()) {
      this.stopSpeech_(PauseActionSource.DEFAULT);
    }
  }

  // When the view is hidden with Immersive Reading Mode enabled, we should
  // stop speaking.
  onReadingModeWillClose() {
    // TODO: crbug.com/466967616 - Ensure Read Aloud resume honors word
    // boundaries after ReadingModeWillClose is called.
    // TODO: crbug.com/466967616 - Log when this is called when isSpeechActive
    // is false, as this is likely indicative of a bug.
    this.stopSpeech_(PauseActionSource.DEFAULT);
    this.logSpeechPlaybackSessionPerPage_();
  }

  onTabMuteStateChange(muted: boolean) {
    this.model_.setVolume(muted ? 0.0 : 1.0);
    this.onSpeechSettingsChange();
  }

  getActiveVoice(): SpeechSynthesisVoice|null {
    return this.model_.getCandidateVoice() ??
        this.voiceLanguageController_.getCurrentVoice();
  }

  onVoiceSelected(selectedVoice: SpeechSynthesisVoice) {
    const currentVoice = this.voiceLanguageController_.getCurrentVoice();
    if (!this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled()) {
      this.logger_.logSpeechSettingsChange(
          ReadAloudSettingsChange.VOICE_NAME_CHANGE);
      this.logger_.logVoiceLanguageChange(currentVoice, selectedVoice);
      this.voiceLanguageController_.setUserPreferredVoice(selectedVoice);
      if (currentVoice?.lang.toLowerCase() !==
          selectedVoice.lang.toLowerCase()) {
        this.wordBoundaries_.setNotSupported();
      }
      return;
    }

    if (areVoicesEqual(currentVoice, selectedVoice)) {
      this.clearCandidateVoice_();
      return;
    }
    const candidateVoice = this.model_.getCandidateVoice();
    this.model_.setCandidateVoice(null);
    this.logger_.logSpeechSettingsChange(
        ReadAloudSettingsChange.VOICE_NAME_CHANGE);
    this.logger_.logVoiceLanguageChange(currentVoice, selectedVoice);

    // When speech is active (or resuming after a preview), the candidate switch
    // already reset word boundaries against `currentVoice`, so compare against
    // `candidateVoice` to avoid resetting them again on Save.
    const lastSpokenVoice = (candidateVoice &&
                             (this.isSpeechActive() ||
                              this.model_.getResumeSpeechOnVoiceMenuClose())) ?
        candidateVoice :
        currentVoice;
    this.resetWordBoundariesOnLocaleChange_(
        lastSpokenVoice, selectedVoice, /* force= */ true);

    // setUserPreferredVoice() synchronously triggers onSpeechSettingsChange().
    // Skip restarting speech if Save is committing the candidate voice that is
    // already playing.
    const alreadySpeakingSelectedVoice =
        this.isSpeechActive() && areVoicesEqual(candidateVoice, selectedVoice);
    if (alreadySpeakingSelectedVoice) {
      this.suppressSpeechRestart_ = true;
    }
    try {
      this.voiceLanguageController_.setUserPreferredVoice(selectedVoice);
    } finally {
      this.suppressSpeechRestart_ = false;
    }
  }

  onCandidateVoiceSelected(candidateVoice: SpeechSynthesisVoice) {
    if (!this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled()) {
      return;
    }
    const previousVoice = this.getActiveVoice();
    if (areVoicesEqual(previousVoice, candidateVoice)) {
      return;
    }
    this.resetWordBoundariesOnLocaleChange_(
        previousVoice, candidateVoice, /* force= */ false);
    this.model_.setCandidateVoice(candidateVoice);
    if (this.isSpeechActive() ||
        this.model_.getResumeSpeechOnVoiceMenuClose()) {
      this.restartSpeech_();
    }
  }

  private resetWordBoundariesOnLocaleChange_(
      previousVoice: SpeechSynthesisVoice|null,
      nextVoice: SpeechSynthesisVoice|null, force: boolean) {
    // If the locales are identical, the voices are likely from the same
    // TTS engine, therefore, we don't need to reset the word boundary state.
    if ((force || this.isSpeechActive() ||
         this.model_.getResumeSpeechOnVoiceMenuClose()) &&
        previousVoice?.lang.toLowerCase() !== nextVoice?.lang.toLowerCase()) {
      // Clear stale speechUtteranceStartIndex offsets before marking word
      // boundaries unsupported, since the new locale restarts from index 0.
      this.wordBoundaries_.resetToDefaultState();
      this.wordBoundaries_.setNotSupported();
    }
  }

  private clearCandidateVoice_() {
    const candidateVoice = this.model_.getCandidateVoice();
    this.model_.setCandidateVoice(null);
    const committedVoice = this.voiceLanguageController_.getCurrentVoice();
    if (candidateVoice && !areVoicesEqual(candidateVoice, committedVoice)) {
      this.resetWordBoundariesOnLocaleChange_(
          candidateVoice, committedVoice, /* force= */ false);
      if (this.isSpeechActive()) {
        this.restartSpeech_();
      }
    }
  }

  private restartSpeech_() {
    if (!this.isSpeechTreeInitialized() || !this.hasSpeechBeenTriggered()) {
      return;
    }
    this.stopSpeech_(PauseActionSource.VOICE_SETTINGS_CHANGE);
    this.resumeSpeech_();
  }

  onSpeechSettingsChange(): void {
    if (this.suppressSpeechRestart_) {
      return;
    }
    // Don't call stopSpeech() if the speech tree hasn't been initialized or
    // if speech hasn't been triggered yet.
    if (!this.isSpeechTreeInitialized() || !this.hasSpeechBeenTriggered()) {
      return;
    }

    const resumeSpeechOnChange = this.isSpeechActive();

    // Cancel the queued up Utterance using the old speech settings
    this.stopSpeech_(PauseActionSource.VOICE_SETTINGS_CHANGE);
    if (resumeSpeechOnChange) {
      this.resumeSpeech_();
    }
  }

  onHighlightGranularityChange(newGranularity: HighlightGranularity) {
    this.maybePrefetchPhraseBoundaries_();

    // Rehighlight the new granularity.
    if (this.hasSpeechBeenTriggered() &&
        newGranularity !== HighlightGranularity.kOff) {
      this.highlightCurrentGranularity_(
          this.readAloudModel_.getCurrentTextSegments());
    }
  }

  onPlayPauseKeyPress(context: HTMLElement|null) {
    if (this.isSpeechActive()) {
      this.logger_.logSpeechStopSource(
          this.audioBrowserProxy_.getKeyboardShortcutStopSource());
    }
    this.onPlayPauseToggle(context);
  }

  onPlayPauseToggle(context: HTMLElement|null) {
    if (this.isSpeechActive()) {
      this.stopSpeech_(PauseActionSource.BUTTON_CLICK);
    } else {
      this.resolvePendingLineFocusPosition_(context);
      this.playSpeech_(context);
      this.model_.setPlaySessionStartTime(Date.now());
    }
  }

  private resolvePendingLineFocusPosition_(context: HTMLElement|null) {
    const position = this.model_.getCurrentContentPosition();
    if (!(position instanceof PendingLineFocusPosition) || !context) {
      return;
    }
    // Content lives in the app's shadow tree, so the hit test must look inside
    // it. If `context` isn't in a shadow tree, no roots are needed.
    const root = context.getRootNode();
    const caretPosition = document.caretPositionFromPoint(
        0, position.focalPoint,
        {shadowRoots: root instanceof ShadowRoot ? [root] : []});
    this.onLineFocusChange(caretPosition);
  }

  private playSpeech_(context: HTMLElement|null) {
    if (this.hasSpeechBeenTriggered() && !this.isSpeechActive()) {
      this.resumeSpeech_();
    } else {
      this.playSpeechForTheFirstTime_(context);
    }
  }

  onNextGranularityClick() {
    this.model_.setIsSpeechBeingRepositioned(true);
    this.moveToNextGranularity_();
    // Reset the word boundary index whenever we move the granularity position.
    this.wordBoundaries_.resetToDefaultState();
    if (!this.highlightAndPlayMessage_()) {
      this.onSpeechFinished_();
    }
  }

  // Prefer calling this rather than moveSpeechForward directly so
  // that the highlighter is always informed of the change.
  private moveToNextGranularity_() {
    this.highlighter_.onWillMoveToNextGranularity(
        this.readAloudModel_.getCurrentTextSegments(), this.getActiveVoice());
    this.readAloudModel_.moveSpeechForward();
  }

  onPreviousGranularityClick() {
    this.model_.setIsSpeechBeingRepositioned(true);
    this.moveToPreviousGranularity_();
    this.wordBoundaries_.resetToDefaultState();
    if (!this.highlightAndPlayMessage_(
            /*isInterrupted=*/ false,
            /*isMovingBackward=*/ true)) {
      this.onSpeechFinished_();
    }
  }

  // Prefer calling this rather than moveSpeechBackward directly so
  // that the highlighter is always informed of the change.
  private moveToPreviousGranularity_() {
    // This must be called BEFORE calling
    // moveSpeechBackwards so we can accurately
    // determine what's currently being highlighted.
    this.highlighter_.onWillMoveToPreviousGranularity();
    this.readAloudModel_.moveSpeechBackwards();
  }

  private resumeSpeech_() {
    const playedFromPosition = this.playFromContentPosition_();
    if (playedFromPosition) {
      this.wordBoundaries_.resetToDefaultState();
    } else {
      if (this.isPausedFromButton() && !this.wordBoundaries_.hasBoundaries()) {
        // If word boundaries aren't supported for the given voice, we should
        // still continue to use synth.resume, as this is preferable to
        // restarting the current message.
        this.speech_.resume();
      } else {
        this.highlighter_.restorePreviousHighlighting();
        if (!this.highlightAndPlayInterruptedMessage_()) {
          // Ensure we're updating Read Aloud state if there's no text to
          // speak.
          this.onSpeechFinished_();

          // Return to avoid speech getting stuck in an indeterminate state.
          // It is preferable to end speech immediately after a play button
          // press than a playback state with a spinner that never terminates.
          return;
        }
      }
    }

    this.setIsSpeechActive_(true);
    this.model_.setIsSpeechBeingRepositioned(false);

    // If the current read highlight has been cleared from a call to
    // updateContent, such as via a preference change, rehighlight the nodes
    // after a pause.
    if (!playedFromPosition) {
      this.highlightCurrentGranularity_(
          this.readAloudModel_.getCurrentTextSegments());
    }
  }

  private playSpeechForTheFirstTime_(context: HTMLElement|null) {
    if (!context || !context.textContent) {
      return;
    }

    // Log that we're playing speech on a new page, but not when resuming.
    // This helps us compare how many reading mode pages are opened with
    // speech played and without speech played. Counting resumes would
    // inflate the speech played number.
    this.logger_.logNewPage(/*speechPlayed=*/ true);
    this.setIsSpeechActive_(true);
    this.setHasSpeechBeenTriggered(true);
    this.model_.setIsSpeechBeingRepositioned(false);

    // TODO: crbug.com/440400392- The speech tree should also be initialized
    // before the play button is pressed.
    this.initializeSpeechTree(context);

    if (this.playFromContentPosition_()) {
      return;
    }
    if (this.isSpeechTreeInitialized() && !this.highlightAndPlayMessage_()) {
      // Ensure we're updating Read Aloud state if there's no text to speak.
      this.onSpeechFinished_();
    }
  }

  private playFromContentPosition_(): boolean {
    if (!this.isSpeechTreeInitialized()) {
      return false;
    }

    const position = this.model_.getCurrentContentPosition();
    // A pending line focus position can only be played after it's hit-tested.
    if (!position || position instanceof PendingLineFocusPosition) {
      return false;
    }

    this.listeners_.forEach(l => l.onPlayingFromSelection());
    // Iterate through the page from the beginning until we get to the
    // selection. This is so clicking previous works before the selection and
    // so the previous highlights are properly set.
    this.readAloudModel_.resetSpeechToBeginning();
    this.highlighter_.reset();
    // Iterate through the nodes asynchronously so that we can show the spinner
    // in the toolbar while we move up to the selection.
    const speechControl = position.source === ContentPositionSource.SELECTION ?
        SpeechControls.PLAY_FROM_SELECTION :
        SpeechControls.PLAY_FROM_LINE_FOCUS;
    setTimeout(() => {
      let startNode = position.node;
      let startOffset = position.offset;

      // If the content position was set to an invalid position (e.g. an image),
      // update it to be the next valid read aloud node.
      const validNode = this.getFirstValidReadAloudNode_(startNode);
      if (validNode && validNode !== startNode) {
        startNode = validNode;
        startOffset = 0;
      }

      this.movePlaybackToNode_(ReadAloudNode.create(startNode), startOffset);
      // Play the next granularity, which includes the selection.
      if (this.highlightAndPlayMessage_()) {
        this.logger_.logSpeechControlClick(speechControl);
      } else {
        this.onSpeechFinished_();
      }
    }, playFromSelectionTimeout);
    // Reset the current content position to avoid playing from a stale position
    // once speech has already been started.
    this.model_.setCurrentContentPosition(null);
    return true;
  }

  private highlightAndPlayInterruptedMessage_(): boolean {
    return this.highlightAndPlayMessage_(/* isInterrupted = */ true);
  }

  // Play text of these axNodeIds. When finished, read and highlight to read the
  // following text.
  // TODO: crbug.com/40927698 - Investigate using AXRange.GetText to get text
  // between start node / end nodes and their offsets.
  private highlightAndPlayMessage_(
      isInterrupted: boolean = false,
      isMovingBackward: boolean = false): boolean {
    const segments: Segment[] = this.readAloudModel_.getCurrentTextSegments();

    // If there aren't any valid ax node ids returned by getCurrentText,
    // speech should stop.
    if (segments.length === 0) {
      return false;
    }

    // If all of the nodes are hidden, move to the next Read Aloud node and
    // attempt to continue playing. Additionally, the TTS engine may not like
    // attempts to speak whitespace, so move to the next utterance in that case.
    const nodes: ReadAloudNode[] = segments.map(segment => segment.node);
    if (this.nodeStore_.areNodesAllHidden(nodes)) {
      return this.skipCurrentPosition_(isInterrupted, isMovingBackward);
    }

    const utteranceText = this.readAloudModel_.getCurrentTextContent();
    if (!utteranceText || utteranceText.trim().length === 0) {
      return this.skipCurrentPosition_(isInterrupted, isMovingBackward);
    }

    this.maybePrefetchPhraseBoundaries_();

    let textToPlay = utteranceText;
    let boundaryIndex = 0;

    // If we're resuming a previously interrupted message, use word
    // boundaries (if available) to resume at the beginning of the current
    // word.
    if (isInterrupted && this.wordBoundaries_.hasBoundaries()) {
      const resumeBoundary = this.wordBoundaries_.getResumeBoundary();
      const utteranceTextForWordBoundary =
          utteranceText.substring(resumeBoundary);
      // If we paused right at the end of the sentence, no need to speak the
      // ending punctuation.
      if (isInvalidHighlightForWordHighlighting(
              utteranceTextForWordBoundary.trim())) {
        this.wordBoundaries_.resetToDefaultState();
        const skippedPosition =
            this.skipCurrentPosition_(isInterrupted, isMovingBackward);
        // If we paused at the end of a sentence that is the end of the
        // available text, resume speech from the beginning. Otherwise, speech
        // will abruptly end immediately after a play button press with nothing
        // being spoken.
        if (!skippedPosition &&
            getReadAloudModel().getCurrentTextSegments().length === 0) {
          getReadAloudModel().resetSpeechToBeginning();
          return this.highlightAndPlayMessage_(isInterrupted, isMovingBackward);
        }

        return skippedPosition;
      }

      textToPlay = utteranceTextForWordBoundary;
      boundaryIndex = resumeBoundary;
    }

    // Highlight and position the current granularity before notifying word
    // boundaries and playing audio so line focus is properly aligned to the
    // text before speech starts.
    const wordSegments = this.highlightCurrentGranularity_(segments);
    this.notifyWordBoundary_(boundaryIndex, wordSegments);
    this.playText_(textToPlay);

    return true;
  }

  private skipCurrentPosition_(
      isInterrupted: boolean, isMovingBackward: boolean): boolean {
    if (isMovingBackward) {
      this.moveToPreviousGranularity_();
    } else {
      this.moveToNextGranularity_();
    }
    return this.highlightAndPlayMessage_(isInterrupted, isMovingBackward);
  }

  // Requests phrase boundaries for the upcoming sentences so they're ready by
  // the time they're highlighted.
  private maybePrefetchPhraseBoundaries_() {
    if (this.highlighter_.willHighlightPhrases(this.getActiveVoice())) {
      this.readAloudModel_.prefetchPhraseBoundaries();
    }
  }

  private playText_(utteranceText: string) {
    // This check is needed due limits of TTS audio for remote voices. See
    // crbug.com/40747712 for more details.
    // Since the TTS bug only impacts remote voices, no need to check for
    // maximum text length if we're using a local voice. If we do somehow
    // attempt to speak text that's too long, this will be able to be handled
    // by listening for a text-too-long error in message.onerror.
    const isTextTooLong = this.isTextTooLong_(utteranceText);
    const textToPlay = this.getUtteranceText_(utteranceText, isTextTooLong);
    this.playTextWithBoundaries_(utteranceText, isTextTooLong, textToPlay);
  }

  private playTextWithBoundaries_(
      utteranceText: string, isUtteranceTextTooLong: boolean,
      textToPlay: string) {
    const message = new SpeechSynthesisUtterance(textToPlay);

    message.onerror = (error) => {
      this.handleSpeechSynthesisError_(error, utteranceText);
    };

    this.setOnBoundary_(message);
    this.setOnSpeechSynthesisUtteranceStart_(message);

    const text = message.text;
    message.onend = () => {
      if (isUtteranceTextTooLong) {
        // Since our previous utterance was too long, continue speaking pieces
        // of the current utterance until the utterance is complete. The
        // entire utterance is highlighted, so there's no need to update
        // highlighting until the utterance substring is an acceptable size.
        if (!this.isSpeechActive()) {
          this.model_.setPauseSource(PauseActionSource.DEFAULT);
          return;
        }
        const remainingText = utteranceText.substring(textToPlay.length);
        this.playText_(remainingText);
        return;
      }

      this.countWordsHeardIfNeeded(text);
      // Now that we've finiished reading this utterance, update the
      // Granularity state to point to the next one Reset the word
      // boundary index whenever we move the granularity position.
      this.wordBoundaries_.resetToDefaultState();
      this.moveToNextGranularity_();

      // If speech was paused (e.g. via the play/pause button calling pause()
      // instead of cancel()), do not speak the next block of text. Clear the
      // pause source so that resuming speech correctly calls speak() on the
      // new granularity instead of resume() on the finished utterance.
      if (!this.isSpeechActive()) {
        this.model_.setPauseSource(PauseActionSource.DEFAULT);
        return;
      }

      // Continue speaking with the next block of text.
      if (!this.highlightAndPlayMessage_()) {
        this.onSpeechFinished_();
      }
    };

    this.speakMessage_(message);
  }

  // If word boundaries are not supported, use string parsing to determine how
  // many words were heard.
  private countWordsHeardIfNeeded(text: string) {
    if (this.wordBoundaries_.notSupported()) {
      const wordCount = TextSegmenter.getInstance().getWordCount(text);
      this.model_.setWordsHeard(this.model_.getWordsHeard() + wordCount);
      this.metricsBrowserProxy_.updateWordsHeard(this.model_.getWordsHeard());
    }
  }

  private handleSpeechSynthesisError_(
      error: SpeechSynthesisErrorEvent, utteranceText: string) {
    // Clear the engine timeout timer if a valid speech synthesis error has been received.
    // This allows engine stall timeouts to only be logged in situations where there's no
    // clear reason for a timeout. If playback has been halted for some other reason, that
    // will be tracked with separate logs.
    this.clearEngineTimeout_();
    // We can't be sure that the engine has loaded at this point, but
    // if there's an error, we want to ensure we keep the play buttons
    // to prevent trapping users in a state where they can no longer play
    // Read Aloud, as this is preferable to a long delay before speech
    // with no feedback.
    this.setEngineState_(SpeechEngineState.LOADED);

    if (error.error === 'interrupted') {
      this.onSpeechInterrupted_(error.utterance);
      return;
    }

    // Log a speech error. We aren't concerned with logging an interrupted
    // error, since that can be triggered from play / pause.
    this.logger_.logSpeechError(error.error);

    if (error.error === 'text-too-long') {
      // This is unlikely to happen, as the length limit on most voices
      // is quite long. However, if we do hit a limit, we should just use
      // the accessible text length boundaries to shorten the text. Even
      // if this gives a much smaller sentence than TTS would have supported,
      // this is still preferable to no speech.
      this.playTextWithBoundaries_(
          utteranceText, true, this.getUtteranceText_(utteranceText, true));
      return;
    }
    if (error.error === 'invalid-argument') {
      // invalid-argument can be triggered when the rate, pitch, or volume
      // is not supported by the synthesizer. Since we're only setting the
      // speech rate, update the speech rate to the WebSpeech default of 1.
      this.audioBrowserProxy_.onSpeechRateChange(1);
      this.onSpeechSettingsChange();
      return;
    }

    // When we hit an error, stop speech to clear all utterances, update the
    // button state, and highlighting in order to give visual feedback that
    // something went wrong.
    // TODO: crbug.com/40927698 - Consider showing an error message.
    this.logger_.logSpeechStopSource(
        this.audioBrowserProxy_.getEngineErrorStopSource());
    this.stopSpeech_(PauseActionSource.DEFAULT);

    // No appropriate voice is available for the language designated in
    // SpeechSynthesisUtterance lang.
    if (error.error === 'language-unavailable') {
      this.voiceLanguageController_.onLanguageUnavailableError();
    }

    // The voice designated in SpeechSynthesisUtterance voice attribute
    // is not available.
    if (error.error === 'voice-unavailable') {
      this.voiceLanguageController_.onVoiceUnavailableError();
    }
  }

  private stopSpeech_(pauseSource: PauseActionSource) {
    this.model_.setActiveUtterance(null);
    this.clearEngineTimeout_();
    // Pause source needs to be set before updating isSpeechActive so that
    // listeners get the correct source when listening for isSpeechActive
    // changes. Only update the pause source to the one that actually stopped
    // speech.
    if (this.isSpeechActive()) {
      this.model_.setPauseSource(pauseSource);
    }
    this.setIsSpeechActive_(false);
    this.setIsAudioCurrentlyPlaying_(false);

    // Voice and speed changes take effect on the next call of synth.play(),
    // but not on .resume(). In order to be responsive to the user's settings
    // changes, we call synth.cancel() and synth.play(). However, we don't do
    // synth.cancel() and synth.play() when user clicks play/pause button,
    // because synth.cancel() and synth.play() plays from the beginning of the
    // current utterance, even if parts of it had been spoken already.
    // Therefore, when a user toggles the play/pause button, we call
    // synth.pause() and synth.resume() for speech to resume from where it left
    // off.
    // If we're stopping because of an interrupt, then speech was already
    // canceled, so we shouldn't cancel again, in case we are queuing up speech
    // in another tab.
    if (this.isPausedFromButton()) {
      this.logSpeechPlaySession_();
      this.speech_.pause();
    } else if (pauseSource !== PauseActionSource.ENGINE_INTERRUPT) {
      // Canceling clears all the Utterances that are queued up via synth.play()
      this.speech_.cancel();
    }
  }

  private setOnSpeechSynthesisUtteranceStart_(
      message: SpeechSynthesisUtterance) {
    message.onstart = () => {
      this.clearEngineTimeout_();
      // We've gotten the signal that the speech engine has started, therefore
      // we can enable the Read Aloud buttons.
      this.setEngineState_(SpeechEngineState.LOADED);

      // Reset the isSpeechBeingRepositioned property after speech starts
      // after a next / previous button.
      this.model_.setIsSpeechBeingRepositioned(false);
      this.setIsAudioCurrentlyPlaying_(true);
    };
  }

  private setOnBoundary_(message: SpeechSynthesisUtterance) {
    message.onboundary = (event) => {
      // Some voices may give sentence boundaries, but we're only concerned
      // with word boundaries in boundary event because we're speaking text at
      // the sentence granularity level, so we'll retrieve these boundaries in
      // message.onEnd instead.
      if (event.name === 'word') {
        const text = message.text;
        const end = event.charIndex + (event.charLength || text.length);
        const possibleWord = text.substring(event.charIndex, end).trim();
        if (!isInvalidHighlightForWordHighlighting(possibleWord)) {
          // TODO(crbug.com/c/372890165): Consider adding a heuristic to ensure
          // we aren't counting the same word multiple times, if the TTS engine
          // word boundaries are inaccurate.
          this.model_.incrementWordsHeard();
          // TODO(crbug.com/c/372890165): Consider using words heard to better
          // estimate words seen.
          this.metricsBrowserProxy_.updateWordsHeard(
              this.model_.getWordsHeard());
        }

        this.wordBoundaries_.updateBoundary(event.charIndex, event.charLength);

        // No need to update the highlight on word boundary events if
        // highlighting is off or if sentence highlighting is used.
        // Therefore, we don't need to pass in axIds because these are
        // calculated downstream.
        const wordSegments = this.highlightCurrentGranularity_(
            [], /* scrollIntoView= */ true,
            /*shouldUpdateSentenceHighlight= */ false);

        const {
          speechUtteranceStartIndex,
          previouslySpokenIndex,
        } = this.wordBoundaries_.state;
        const index = speechUtteranceStartIndex + previouslySpokenIndex;
        this.notifyWordBoundary_(index, wordSegments);
      }
    };
  }

  private notifyWordBoundary_(
      index: number, precomputedSegments: Segment[]|null = null) {
    const highlightSegments = precomputedSegments ??
        this.readAloudModel_.getHighlightForCurrentSegmentIndex(
            index, /* highlightPhrases= */ false);
    this.listeners_.forEach(l => l.onWordBoundary(highlightSegments));
  }

  private speakMessage_(message: SpeechSynthesisUtterance) {
    const voice = this.model_.getCandidateVoice() ??
        this.voiceLanguageController_.getCurrentVoiceOrDefault();
    if (!voice) {
      // TODO: crbug.com/40927698 - Handle when no voices are available.
      return;
    }

    // This should only be false in tests where we can't properly construct an
    // actual SpeechSynthesisVoice object even though the test voices pass the
    // type checking of method signatures.
    if (voice instanceof SpeechSynthesisVoice) {
      message.voice = voice;
    }

    this.speakWithDefaults_(message);
  }

  previewVoice(previewVoice: SpeechSynthesisVoice|null) {
    this.stopSpeech_(PauseActionSource.VOICE_PREVIEW);

    // If there's no previewVoice, return after stopping the current preview
    if (!previewVoice) {
      this.setPreviewVoicePlaying_(null);
      return;
    }

    const utterance = new SpeechSynthesisUtterance(
        loadTimeData.getString('readingModeVoicePreviewText'));
    // This should only be false in tests where we can't properly construct an
    // actual SpeechSynthesisVoice object even though the test voices pass the
    // type checking of method signatures.
    if (previewVoice instanceof SpeechSynthesisVoice) {
      utterance.voice = previewVoice;
    }

    utterance.onstart = () => {
      this.clearEngineTimeout_();
      this.setEngineState_(SpeechEngineState.LOADED);
      this.setPreviewVoicePlaying_(previewVoice);
    };

    utterance.onend = () => {
      this.setPreviewVoicePlaying_(null);
    };

    // TODO: crbug.com/40927698 - There should probably be more sophisticated
    // error handling for voice previews, but for now, simply setting the
    // preview voice to null should be sufficient to reset state if an error is
    // encountered during a preview.
    utterance.onerror = () => {
      this.setPreviewVoicePlaying_(null);
    };

    this.speakWithDefaults_(utterance);
  }

  onVoiceMenuOpen() {
    if (this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled()) {
      this.model_.setCandidateVoice(null);
    }
    this.model_.setResumeSpeechOnVoiceMenuClose(this.isSpeechActive());
  }

  onVoiceMenuClose() {
    if (this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled()) {
      this.clearCandidateVoice_();
    }

    // TODO: crbug.com/323912186 - Handle when menu is closed mid-preview and
    // the user presses play/pause button.
    if (!this.isSpeechActive() &&
        this.model_.getResumeSpeechOnVoiceMenuClose()) {
      this.resumeSpeech_();
    }
  }

  private onSpeechInterrupted_(utterance: SpeechSynthesisUtterance) {
    // Ignore late interrupted callbacks for stale utterances arriving after
    // speech has already stopped or moved to a new utterance.
    const activeUtterance = this.model_.getActiveUtterance();
    if (!activeUtterance || utterance !== activeUtterance) {
      return;
    }

    // SpeechSynthesis.cancel() was called, which could have originated
    // either within or outside of reading mode. If it originated from
    // within reading mode, we should do nothing. If it came from outside
    // of reading mode, we should stop speech to ensure that state
    // accuratively reflects the interrupted state.
    if (this.model_.isAudioCurrentlyPlaying() &&
        !this.model_.isSpeechBeingRepositioned()) {
      // If we're currently playing speech,  we're not currently in the
      // middle of a next / previous granularity update via button press,
      // and we receive an 'interrupted' error, it came from outside (e.g.
      // from opening another instance of reading mode), so we should
      // ensure speech state, including the play / pause button, is
      // updated.
      this.logger_.logSpeechStopSource(
          this.audioBrowserProxy_.getEngineInterruptStopSource());
      this.stopSpeech_(PauseActionSource.ENGINE_INTERRUPT);
    }
  }

  private onSpeechFinished_() {
    this.clearReadAloudState();
    this.readAloudModel_.resetSpeechToBeginning();

    this.model_.setPauseSource(PauseActionSource.SPEECH_FINISHED);
    this.logger_.logSpeechStopSource(
        this.audioBrowserProxy_.getContentFinishedStopSource());
    this.logSpeechPlaySession_();
  }

  onScroll() {
    // If the reading mode panel was scrolled while read aloud is speaking,
    // we should disable autoscroll if the highlights are no longer visible,
    // and we should re-enable autoscroll if the highlights are now
    // visible.
    if (this.isSpeechActive()) {
      this.highlighter_.updateAutoScroll();
    }
  }

  clearReadAloudState() {
    this.clearEngineTimeout_();
    this.speech_.cancel();
    this.highlighter_.reset();
    this.wordBoundaries_.resetToDefaultState();
    this.model_.setActiveUtterance(null);

    const speechPlayingState = {
      isSpeechActive: false,
      pauseSource: PauseActionSource.DEFAULT,
      isAudioCurrentlyPlaying: false,
      hasSpeechBeenTriggered: false,
      isSpeechBeingRepositioned: false,
    };
    this.setState_(speechPlayingState);
    this.setPreviewVoicePlaying_(null);
    this.model_.setContextNode(null);
    this.model_.setResumeSpeechOnVoiceMenuClose(false);
    this.model_.setWordsHeard(0);
    this.model_.setCurrentContentPosition(null);
  }

  saveReadAloudState() {
    this.model_.setSavedSpeechPlayingState({...this.model_.getState()});
    this.model_.setSavedWordBoundaryState({...this.wordBoundaries_.state});
  }

  setPreviousReadingPositionIfExists(): boolean {
    const savedSpeechPlayingState = this.model_.getSavedSpeechPlayingState();
    const savedWordBoundaryState = this.model_.getSavedWordBoundaryState();
    const lastPosition = this.model_.getLastPosition();
    this.model_.setSavedSpeechPlayingState(null);
    this.model_.setSavedWordBoundaryState(null);
    if (!savedWordBoundaryState || !savedSpeechPlayingState ||
        !savedSpeechPlayingState.hasSpeechBeenTriggered || !lastPosition) {
      return false;
    }

    const lastNode = lastPosition.node;
    this.movePlaybackToNode_(lastNode, lastPosition.offset);
    this.setState_(savedSpeechPlayingState);
    this.wordBoundaries_.state = savedWordBoundaryState;
    // Since we're setting the reading position after a content update when
    // we're paused, redraw the highlight after moving the traversal state to
    // the right spot above.
    this.highlightCurrentGranularity_(
        this.readAloudModel_.getCurrentTextSegments());
    return true;
  }

  private movePlaybackToNode_(node: ReadAloudNode, offset: number): void {
    let currentSegments: Segment[] =
        this.readAloudModel_.getCurrentTextSegments();
    let hasCurrentText = currentSegments.length > 0;
    // Since a node could spread across multiple granularities, we use the
    // offset to determine if the selected text is in this granularity or if
    // we have to move to the next one.
    let foundSegment = this.findSegment_(currentSegments, node, offset);
    let previousNode: ReadAloudNode|undefined;
    let previousStart: number|undefined;

    while (hasCurrentText && !foundSegment) {
      const firstSegment = currentSegments[0];
      if (firstSegment) {
        // Prevent infinite loops if the node that's being searched for
        // doesn't exist or can't be found.
        if (previousNode && previousStart !== undefined &&
            firstSegment.node.equals(previousNode) &&
            firstSegment.start === previousStart) {
          break;
        }
        previousNode = firstSegment.node;
        previousStart = firstSegment.start;
      }

      // On pages with lots of speech segments, if playback is moved to a
      // node towards the end of the page, multiple calls to
      // highlightCurrentGranularity can create lag and in some cases crash
      // reading mode because of a blocked UI thread.
      // Calling readAloudModel_.moveSpeechForward() allows speech to start
      // much more quickly when playing from the content position but does
      // prevent the previous highlights from being added. However, not
      // showing the previous highlight is preferred to 10+ second speech
      // delays / crashes.
      this.readAloudModel_.moveSpeechForward();
      currentSegments = this.readAloudModel_.getCurrentTextSegments();
      hasCurrentText = currentSegments.length > 0;
      foundSegment = this.findSegment_(currentSegments, node, offset);
    }
  }

  // Gets the first valid node for read aloud from the given node. If the
  // given node is a text node with text content, it will be returned.
  // Otherwise, the next valid text node will be used. This allows playing
  // from a specific position (e.g. through selection or line focus) to work
  // even if the current position is an image.
  private getFirstValidReadAloudNode_(node: Node): Node|null {
    if (node.nodeType === Node.TEXT_NODE && node.textContent?.trim().length) {
      return node;
    }

    // If the current playback node is not a valid text node, traverse
    // the entire tree starting from the current node to find the next
    // valid text node.
    const root = node.getRootNode();
    return getNextValidNodeFromPosition(root, node);
  }

  private findSegment_(
      segments: Segment[], node: ReadAloudNode, offset: number): Segment
      |undefined {
    // findSegment_ should count a match if the selection node contains the
    // read aloud node (i.e. the read aloud node is a child of the selection
    // node) - otherwise there won't be a match on the first run of
    // playFromSelection()
    const selectedDomNode = node.domNode();
    return segments.find(segment => {
      const segmentDomNode = segment.node.domNode();
      if (segment.node.equals(node)) {
        return (segment.start + segment.length > offset);
      }

      // If the segment node contains the selected node, then the selection is
      // inside this segment. This is the case if the node was wrapped in a
      // highlight span.
      if (segmentDomNode.contains(selectedDomNode)) {
        // Verify that the offset falls within the segment in case the
        // original node contained multiple segments.
        return (segment.start + segment.length > offset);
      }

      if (selectedDomNode.contains(segmentDomNode)) {
        return true;
      }

      // Ensure findSegment_ terminates if no match is found. Ignore
      // disconnected nodes (such as injected ordered-list markers), since
      // compareDocumentPosition() still sets FOLLOWING arbitrarily for them.
      const position = selectedDomNode.compareDocumentPosition(segmentDomNode);
      return !(position & Node.DOCUMENT_POSITION_DISCONNECTED) &&
          !!(position & Node.DOCUMENT_POSITION_FOLLOWING);
    });
  }

  // Highlights or rehighlights the current granularity, sentence or word.
  private highlightCurrentGranularity_(
      segments: Segment[], scrollIntoView: boolean = true,
      shouldUpdateSentenceHighlight: boolean = true,
      shouldSetLastReadingPos: boolean = true): Segment[]|null {
    if (shouldSetLastReadingPos && segments.length && segments[0]) {
      this.model_.setLastPosition({
        node: segments[0].node,
        offset: segments[0].start,
      });
    }
    return this.highlighter_.highlightCurrentGranularity(
        segments, scrollIntoView, shouldUpdateSentenceHighlight,
        this.getActiveVoice());
  }

  private isTextTooLong_(text: string): boolean {
    return !this.getActiveVoice()?.localService &&
        text.length > MAX_SPEECH_LENGTH;
  }

  private getUtteranceText_(text: string, isTextTooLong: boolean): string {
    // If the text is not considered too long, don't get its accessible
    // utterance to avoid shortening the utterance unnecessarily.
    return isTextTooLong ? this.getAccessibleUtterance_(text) : text;
  }

  // Gets the accessible utterance for the given string.
  private getAccessibleUtterance_(text: string): string {
    // Splicing on commas won't work for all locales, but since this is a
    // simple strategy for splicing text in languages that do use commas
    // that reduces the need for calling getAccessibleText.
    // TODO(crbug.com/40927698): Investigate if we can utilize comma splices
    // directly in the utils methods called by #getAccessibleText.
    const lastCommaIndex =
        text.substring(0, MAX_SPEECH_LENGTH).lastIndexOf(', ');

    // To prevent infinite looping, only use the lastCommaIndex if it's not the
    // first character. Otherwise, use getAccessibleText to prevent
    // repeatedly splicing on the first comma of the same substring.
    if (lastCommaIndex > 0) {
      return text.substring(0, lastCommaIndex);
    }

    // TODO: crbug.com/40927698 - getAccessibleText breaks on the nearest
    // word boundary, but if there's some type of punctuation (such as a comma),
    // it would be preferable to break on the punctuation so the pause in
    // speech sounds more natural.
    return this.readAloudModel_.getAccessibleText(text, MAX_SPEECH_LENGTH);
  }

  private isSpeechActiveChanged_(isSpeechActive: boolean) {
    this.listeners_.forEach(l => l.onIsSpeechActiveChange());
    this.audioBrowserProxy_.onIsSpeechActiveChanged(isSpeechActive);
  }

  private isAudioCurrentlyPlayingChanged_(isAudioCurrentlyPlaying: boolean) {
    this.listeners_.forEach(l => l.onIsAudioCurrentlyPlayingChange());
    this.audioBrowserProxy_.onIsAudioCurrentlyPlayingChanged(
        isAudioCurrentlyPlaying);
  }

  private speakWithDefaults_(message: SpeechSynthesisUtterance) {
    if (this.model_.getEngineState() === SpeechEngineState.NONE) {
      this.setEngineState_(SpeechEngineState.LOADING);
    }

    message.volume = this.model_.getVolume();
    message.lang = this.audioBrowserProxy_.getBaseLanguageForSpeech();
    message.rate = getCurrentSpeechRate();
    this.model_.setActiveUtterance(message);

    // Cancel any pending utterances that may be happening in other tabs.
    this.speech_.cancel();

    this.clearEngineTimeout_();
    // If it has been more than 10 seconds between attempting to speak a message
    // and onStart being received, it is likely that the TTS engine extension
    // has stalled. This metric should not be logged on ChromeOS because
    // voices ChromeOS are not downloaded via the TTS extension.
    // <if expr="not is_chromeos">
    this.engineTimeoutId_ = setTimeout(() => {
      if (this.model_.getEngineState() === SpeechEngineState.LOADING) {
        this.logger_.logSpeechError('timeout-engine-stalled');
        // This triggers a non-fatal C++ DUMP_WILL_BE_CHECK in
        // ReadAnythingAppController.
        this.audioBrowserProxy_.onSpeechEngineFirstStall();
      }
    }, ENGINE_TIMEOUT_THRESHOLD_MS);

    // After 10 seconds, the TTS engine attempts recovery. If speech_controller
    // has received no error or speech playback after 5 more seconds (for 15
    // seconds of a stalled engine total), it is likely that the recovery from
    // within the engine was unsuccessful. Log this and attempt to reload
    // the extension.
    this.engineRecoveryTimeoutId_ = setTimeout(() => {
      if (this.model_.getEngineState() === SpeechEngineState.LOADING) {
        this.logger_.logSpeechError('timeout-stalled-after-recovery');
        // This triggers a non-fatal C++ DUMP_WILL_BE_CHECK in
        // ReadAnythingAppController.
        this.audioBrowserProxy_.onSpeechEngineStalled();
        this.voiceLanguageController_.onVoicesChanged();
      }
    }, ENGINE_RECOVERY_TIMEOUT_THRESHOLD_MS);
    // </if>

    this.speech_.speak(message);
  }

  private clearEngineTimeout_() {
    if (this.engineTimeoutId_ !== null) {
      clearTimeout(this.engineTimeoutId_);
      this.engineTimeoutId_ = null;
    }
    if (this.engineRecoveryTimeoutId_ !== null) {
      clearTimeout(this.engineRecoveryTimeoutId_);
      this.engineRecoveryTimeoutId_ = null;
    }
  }

  private logSpeechPlaySession_() {
    const startTime = this.model_.getPlaySessionStartTime();
    if (startTime) {
      const sessionDuration = Date.now() - startTime;
      if (sessionDuration > 0) {
        this.model_.addPagePlaybackTime(sessionDuration);
      }
      this.logger_.logSpeechPlaySession(startTime, this.getActiveVoice());
      this.model_.setPlaySessionStartTime(null);
    }
  }

  private logSpeechPlaybackSessionPerPage_() {
    const pagePlaybackTime = this.model_.getPagePlaybackTime();
    if (pagePlaybackTime > 0) {
      this.logger_.logSpeechPlaybackSessionPerPage(pagePlaybackTime);
      this.model_.resetPagePlaybackTime();
    }
  }

  static getInstance(): SpeechController {
    return instance || (instance = new SpeechController());
  }

  static setInstance(obj: SpeechController) {
    instance = obj;
  }
}

let instance: SpeechController|null = null;
