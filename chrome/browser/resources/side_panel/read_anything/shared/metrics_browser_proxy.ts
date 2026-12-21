// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {HighlightGranularity} from '../read_anything_webui_enums.mojom-webui.js';

export enum UmaName {
  AI_FEEDBACK_DIALOG_OUTCOME =
      'Accessibility.ReadAnything.AiPlayback.FeedbackDialogOutcome',
  HEADING_TO_PARAGRAPH_RATIO =
      'Accessibility.ReadAnything.DistilledPageStructure.HeadingToParagraphRatio',
  HIGHLIGHT_GRANULARITY =
      'Accessibility.ReadAnything.ReadAloud.HighlightGranularity',
  IMMERSIVE_PRINT_INITIATED =
      'Accessibility.ReadAnything.ImmersivePrintInitiated',
  LANGUAGE = 'Accessibility.ReadAnything.ReadAloud.Language',
  LINE_FOCUS_TOGGLE = 'Accessibility.ReadAnything.LineFocusKeyboardToggle',
  NEW_PAGE = 'Accessibility.ReadAnything.NewPage',
  NUMBER_PARAGRAPHS =
      'Accessibility.ReadAnything.DistilledPageStructure.NumberParagraphs',
  SPEECH_ERROR = 'Accessibility.ReadAnything.SpeechError',
  SPEECH_PLAYBACK = 'Accessibility.ReadAnything.SpeechPlaybackSession',
  SPEECH_PLAYBACK_PER_PAGE =
      'Accessibility.ReadAnything.SpeechPlaybackSession.PerPage',
  PDF_HEADING_TO_PARAGRAPH_RATIO =
      'Accessibility.ReadAnything.Pdf.HeadingToParagraphRatio',
  PDF_NUMBER_PARAGRAPHS = 'Accessibility.ReadAnything.Pdf.NumberParagraphs',
  SPEECH_SETTINGS_CHANGE =
      'Accessibility.ReadAnything.ReadAloud.SettingsChange',
  SETTINGS_ACTION = 'Accessibility.ReadAnything.SettingsAction',
  SMART_SPACING_BREAK_COUNT =
      'Accessibility.ReadAnything.SmartSpacing.BreakCount',
  SMART_SPACING_BREAK_SCORE =
      'Accessibility.ReadAnything.SmartSpacing.BreakScore',
  SMART_SPACING_CHUNK_SENTENCE_COUNT =
      'Accessibility.ReadAnything.SmartSpacing.ChunkSentenceCount',
  SMART_SPACING_CHUNK_WORD_COUNT =
      'Accessibility.ReadAnything.SmartSpacing.ChunkWordCount',
  SMART_SPACING_LONG_NON_PARAGRAPH_BLOCK_COUNT =
      'Accessibility.ReadAnything.SmartSpacing.LongNonParagraphBlockCount',
  SMART_SPACING_LONG_PARAGRAPH_COUNT =
      'Accessibility.ReadAnything.SmartSpacing.LongParagraphCount',
  SMART_SPACING_LONG_PARAGRAPH_OUTCOME =
      'Accessibility.ReadAnything.SmartSpacing.LongParagraphOutcome',
  SMART_SPACING_NO_SIGNAL_PARAGRAPH_PERCENT =
      'Accessibility.ReadAnything.SmartSpacing.NoSignalParagraphPercent',
  SMART_SPACING_OVERSIZED_CHUNK_COUNT =
      'Accessibility.ReadAnything.SmartSpacing.OversizedChunkCount',
  TEXT_SETTINGS_CHANGE = 'Accessibility.ReadAnything.SettingsChange',
  TOTAL_HEADER_COUNT =
      'Accessibility.ReadAnything.DistilledPageStructure.TotalHeaderCount',
  TOP_TWO_HEADERS_COUNT =
      'Accessibility.ReadAnything.DistilledPageStructure.TopTwoHeadersCount',
  TOP_TWO_HEADERS_HAVE_MINIMUM_TWO_ITEMS =
      'Accessibility.ReadAnything.DistilledPageStructure.TopTwoHeadersHaveMinimumTwoItems',
  TOP_TWO_HEADING_RATIO =
      'Accessibility.ReadAnything.DistilledPageStructure.TopTwoHeadingRatio',
  UNIQUE_HEADER_TAGS =
      'Accessibility.ReadAnything.DistilledPageStructure.UniqueHeaderTags',
  VOICE = 'Accessibility.ReadAnything.ReadAloud.Voice',
  VOICE_LANGUAGE_CHANGE =
      'Accessibility.ReadAnything.ReadAloud.VoiceLanguageChange',
  VOICE_SPEED = 'Accessibility.ReadAnything.ReadAloud.VoiceSpeed',
  MATHML_DISTILLATION_STATUS =
      'Accessibility.ReadAnything.MathML.DistillationStatus',
  MATHML_PRESENT_ON_PAGE = 'Accessibility.ReadAnything.MathML.PresentOnPage',
}

// Enum for logging MathML distillation status. Recorded once per distilled page
// when at least one MathML element is present on the original page.
//
// Categorizes how math formulas were captured in the distilled Reading Mode
// DOM:
// - ONLY_MATHML: only native <math> elements were captured.
// - MIXED_MATHML_AND_FALLBACK: both native <math> and fallbacks were captured.
// - ONLY_FALLBACK: only math fallbacks (images with LaTeX/math class, or math
// containers) were captured.
// - NOT_DISTILLED_*: no math was captured in Reading Mode.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ReadAnythingMathMlDistillationStatus)
export enum ReadAnythingMathMlDistillationStatus {
  ONLY_MATHML = 0,
  MIXED_MATHML_AND_FALLBACK = 1,
  ONLY_FALLBACK = 2,
  NOT_DISTILLED_READABILITY = 3,
  NOT_DISTILLED_SCREEN2X = 4,

  // Must be last.
  COUNT = 5,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingMathMlDistillationStatus)

// What smart spacing did with a long paragraph. These values are persisted to
// logs. Entries should not be renumbered and numeric values should never be
// reused.
//
// LINT.IfChange(ReadAnythingSmartSpacingParagraphOutcome)
export enum ReadAnythingSmartSpacingParagraphOutcome {
  // Is one long sentence, so it can't be split between sentences.
  SINGLE_SENTENCE = 0,
  // Has 2 to 4 sentences, which is too few to have a choice of where to break.
  TOO_FEW_SENTENCES = 1,
  // Got at least one break.
  SPLIT = 2,
  // Has enough sentences, but no boundary scored high enough to break.
  NO_STRONG_BREAK = 3,

  // Must be last.
  COUNT = 4,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingSmartSpacingParagraphOutcome)

// Enum for logging when we play speech on a page.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ReadAnythingNewPage)
export enum ReadAnythingNewPage {
  NEW_PAGE = 0,
  SPEECH_PLAYED_ON_NEW_PAGE = 1,

  // Must be last.
  COUNT = 2,
}
// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingNewPage)

// Enum for logging which kind of voice is being used to read aloud.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ReadAnythingVoiceType)
export enum ReadAnythingVoiceType {
  NATURAL = 0,
  ESPEAK = 1,
  CHROMEOS = 2,
  SYSTEM,

  // Must be last.
  COUNT = 4,
}
// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingReadAloudVoice2)

// Enum for logging when a text style setting is changed.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ReadAnythingSettingsChange)
export enum ReadAnythingSettingsChange {
  FONT_CHANGE = 0,
  FONT_SIZE_CHANGE = 1,
  THEME_CHANGE = 2,
  LINE_HEIGHT_CHANGE = 3,
  LETTER_SPACING_CHANGE = 4,
  LINKS_ENABLED_CHANGE = 5,
  IMAGES_ENABLED_CHANGE = 6,
  // LINE_FOCUS_CHANGE = 7, // no longer used, split into style and movement
  LINE_FOCUS_STYLE_CHANGE = 8,
  LINE_FOCUS_MOVEMENT_CHANGE = 9,
  LINE_FOCUS_TOGGLE = 10,

  // Must be last.
  COUNT = 11,
}
// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingSettingsChange)

// Enum for logging when an action from the settings menu is executed.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ReadAnythingSettingsAction)
export enum ReadAnythingSettingsAction {
  TRANSLATE_ACTION = 0,
  SEND_FEEDBACK_ACTION = 1,

  // Must be last.
  COUNT = 2,
}
// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingSettingsAction)

// Enum for logging when a read aloud speech setting is changed.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ReadAloudSettingsChange)
export enum ReadAloudSettingsChange {
  VOICE_SPEED_CHANGE = 0,
  VOICE_NAME_CHANGE = 1,
  HIGHLIGHT_CHANGE = 2,
  LANGUAGE_TOGGLE = 3,
  ACCENT_CHANGE = 4,

  // Must be last.
  COUNT = 5,
}
// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingReadAloudSettingsChange)

// Enum for logging when a speech error event occurs.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ReadAnythingSpeechError)
export enum ReadAnythingSpeechError {
  TEXT_TOO_LONG = 0,
  LANGUAGE_UNAVAILABLE = 1,
  VOICE_UNAVAILABE = 2,
  INVALID_ARGUMENT = 3,
  SYNTHESIS_FAILED = 4,
  SYNTHESIS_UNVAILABLE = 5,
  AUDIO_BUSY = 6,
  AUDIO_HARDWARE = 7,
  NETWORK = 8,
  TIMEOUT_ENGINE_STALLED = 9,
  TIMEOUT_STALLED_AFTER_ENGINE_RECOVERY = 10,

  // Must be last.
  COUNT = 11,
}
// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingSpeechError)

// Enum for logging how the AI Playback negative feedback dialog was closed.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ReadAnythingAiPlaybackFeedbackDialogOutcome)
export enum ReadAnythingAiPlaybackFeedbackDialogOutcome {
  SUBMITTED = 0,
  CANCELLED = 1,

  // Must be last.
  COUNT = 2,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingAiPlaybackFeedbackDialogOutcome)

// A proxy for forwarding logging calls to chrome.metricsPrivate or
// chrome.readingMode.
export interface MetricsBrowserProxy {
  incrementMetricCount(action: string): void;
  recordAiFeedbackDialogOutcome(
      outcome: ReadAnythingAiPlaybackFeedbackDialogOutcome): void;
  recordEmptyState(): void;
  recordHighlightGranularity(highlight: HighlightGranularity): void;
  recordLanguage(lang: string): void;
  recordLineFocusSession(): void;
  recordLineFocusToggled(enabled: boolean): void;
  recordNewPage(): void;
  recordNewPageWithSpeech(): void;
  recordSpeechError(error: ReadAnythingSpeechError): void;
  recordSpeechPlaybackLength(umaName: string, time: number): void;
  recordSpeechPlaybackLengthLegacy(time: number): void;
  recordSpeechSettingsChange(settingsChange: ReadAloudSettingsChange): void;
  recordSpeechStopSource(source: number): void;
  recordSettingsAction(settingsAction: ReadAnythingSettingsAction): void;
  recordTextSettingsChange(settingsChange: ReadAnythingSettingsChange): void;
  recordTime(umaName: string, time: number): void;
  recordVoiceSpeed(index: number): void;
  recordVoiceType(voiceType: ReadAnythingVoiceType): void;
  recordVoiceLanguageChange(): void;
  recordExtensionState(): void;
  recordCount(umaName: string, count: number): void;
  recordMediumCount(umaName: string, count: number): void;
  recordSmallCount(umaName: string, count: number): void;
  recordBoolean(umaName: string, value: boolean): void;
  recordPercentage(umaName: string, percent: number): void;
  recordMathMlDistillationStatus(status: ReadAnythingMathMlDistillationStatus):
      void;
  recordSmartSpacingParagraphOutcome(
      outcome: ReadAnythingSmartSpacingParagraphOutcome): void;
  updateWordsSeen(wordsSeen: number): void;
  updateWordsHeard(wordsHeard: number): void;
  startLineFocusSession(): void;
  incrementLineFocusKeyboardLines(): void;
  incrementLineFocusSpeechLines(): void;
  addLineFocusScrollDistance(distance: number): void;
  addLineFocusMouseDistance(distance: number): void;
}

export class MetricsBrowserProxyImpl implements MetricsBrowserProxy {
  incrementMetricCount(umaName: string) {
    chrome.readingMode.incrementMetricCount(umaName);
  }

  recordEmptyState() {
    chrome.readingMode.logEmptyState();
  }

  recordLineFocusSession() {
    chrome.readingMode.logLineFocusSession();
  }

  startLineFocusSession(): void {
    chrome.readingMode.startLineFocusSession();
  }

  incrementLineFocusKeyboardLines(): void {
    chrome.readingMode.incrementLineFocusKeyboardLines();
  }

  incrementLineFocusSpeechLines(): void {
    chrome.readingMode.incrementLineFocusSpeechLines();
  }

  addLineFocusScrollDistance(distance: number): void {
    chrome.readingMode.addLineFocusScrollDistance(distance);
  }

  addLineFocusMouseDistance(distance: number): void {
    chrome.readingMode.addLineFocusMouseDistance(distance);
  }

  recordLineFocusToggled(enabled: boolean): void {
    chrome.metricsPrivate.recordBoolean(UmaName.LINE_FOCUS_TOGGLE, enabled);
  }

  recordSpeechStopSource(source: number) {
    chrome.readingMode.logSpeechStop(source);
  }

  recordSpeechError(error: ReadAnythingSpeechError) {
    chrome.metricsPrivate.recordEnumerationValue(
        UmaName.SPEECH_ERROR, error, ReadAnythingSpeechError.COUNT);
  }

  recordAiFeedbackDialogOutcome(
      outcome: ReadAnythingAiPlaybackFeedbackDialogOutcome) {
    chrome.metricsPrivate.recordEnumerationValue(
        UmaName.AI_FEEDBACK_DIALOG_OUTCOME, outcome,
        ReadAnythingAiPlaybackFeedbackDialogOutcome.COUNT);
  }

  recordTime(umaName: string, time: number) {
    chrome.metricsPrivate.recordTime(umaName, time);
  }

  recordNewPage() {
    chrome.metricsPrivate.recordEnumerationValue(
        UmaName.NEW_PAGE, ReadAnythingNewPage.NEW_PAGE,
        ReadAnythingNewPage.COUNT);
  }

  recordNewPageWithSpeech(): void {
    chrome.metricsPrivate.recordEnumerationValue(
        UmaName.NEW_PAGE, ReadAnythingNewPage.SPEECH_PLAYED_ON_NEW_PAGE,
        ReadAnythingNewPage.COUNT);
  }

  recordHighlightGranularity(highlight: HighlightGranularity): void {
    chrome.metricsPrivate.recordEnumerationValue(
        UmaName.HIGHLIGHT_GRANULARITY, highlight,
        HighlightGranularity.MAX_VALUE + 1);
  }

  recordVoiceType(voiceType: ReadAnythingVoiceType) {
    chrome.metricsPrivate.recordEnumerationValue(
        UmaName.VOICE, voiceType, ReadAnythingVoiceType.COUNT);
  }

  recordVoiceLanguageChange() {
    this.incrementMetricCount(UmaName.VOICE_LANGUAGE_CHANGE);
  }

  recordLanguage(lang: string) {
    chrome.metricsPrivate.recordSparseValueWithHashMetricName(
        UmaName.LANGUAGE, lang);
  }

  recordSettingsAction(settingsAction: ReadAnythingSettingsAction) {
    chrome.metricsPrivate.recordEnumerationValue(
        UmaName.SETTINGS_ACTION, settingsAction,
        ReadAnythingSettingsAction.COUNT);
  }

  recordTextSettingsChange(settingsChange: ReadAnythingSettingsChange) {
    chrome.metricsPrivate.recordEnumerationValue(
        UmaName.TEXT_SETTINGS_CHANGE, settingsChange,
        ReadAnythingSettingsChange.COUNT);
  }

  recordSpeechSettingsChange(settingsChange: ReadAloudSettingsChange) {
    chrome.metricsPrivate.recordEnumerationValue(
        UmaName.SPEECH_SETTINGS_CHANGE, settingsChange,
        ReadAloudSettingsChange.COUNT);
  }

  recordVoiceSpeed(index: number) {
    chrome.metricsPrivate.recordSmallCount(UmaName.VOICE_SPEED, index);
  }

  recordSpeechPlaybackLength(umaName: string, time: number) {
    chrome.metricsPrivate.recordLongTime(umaName, time);
  }

  recordSpeechPlaybackLengthLegacy(time: number) {
    chrome.metricsPrivate.recordLongTime(UmaName.SPEECH_PLAYBACK, time);
  }

  recordExtensionState(): void {
    chrome.readingMode.logExtensionState();
  }

  recordCount(umaName: string, count: number) {
    chrome.metricsPrivate.recordCount(umaName, count);
  }

  recordMediumCount(umaName: string, count: number) {
    chrome.metricsPrivate.recordMediumCount(umaName, count);
  }

  recordSmallCount(umaName: string, count: number) {
    chrome.metricsPrivate.recordSmallCount(umaName, count);
  }

  recordBoolean(umaName: string, value: boolean) {
    chrome.metricsPrivate.recordBoolean(umaName, value);
  }

  recordPercentage(umaName: string, percent: number) {
    chrome.metricsPrivate.recordPercentage(umaName, percent);
  }

  recordMathMlDistillationStatus(status: ReadAnythingMathMlDistillationStatus):
      void {
    chrome.metricsPrivate.recordEnumerationValue(
        UmaName.MATHML_DISTILLATION_STATUS, status,
        ReadAnythingMathMlDistillationStatus.COUNT);
  }

  recordSmartSpacingParagraphOutcome(
      outcome: ReadAnythingSmartSpacingParagraphOutcome): void {
    chrome.metricsPrivate.recordEnumerationValue(
        UmaName.SMART_SPACING_LONG_PARAGRAPH_OUTCOME, outcome,
        ReadAnythingSmartSpacingParagraphOutcome.COUNT);
  }

  updateWordsSeen(wordsSeen: number): void {
    chrome.readingMode.updateWordsSeen(wordsSeen);
  }

  updateWordsHeard(wordsHeard: number): void {
    chrome.readingMode.updateWordsHeard(wordsHeard);
  }

  static getInstance(): MetricsBrowserProxy {
    return instance || (instance = new MetricsBrowserProxyImpl());
  }

  static setInstance(obj: MetricsBrowserProxy) {
    instance = obj;
  }
}

let instance: MetricsBrowserProxy|null = null;
