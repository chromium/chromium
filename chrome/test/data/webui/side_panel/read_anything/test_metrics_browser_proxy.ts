// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {HighlightGranularity, MetricsBrowserProxy, ReadAloudSettingsChange, ReadAnythingAiPlaybackFeedbackDialogOutcome, ReadAnythingMathMlDistillationStatus, ReadAnythingSettingsAction, ReadAnythingSettingsChange, ReadAnythingSmartSpacingParagraphOutcome, ReadAnythingSpeechError, ReadAnythingVoiceType} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {TestBrowserProxy} from 'chrome-untrusted://webui-test/test_browser_proxy.js';

// Test version of the BrowserProxy used in connecting Reading Mode to
// chrome.metricsPrivate or chrome.readingMode for logging purposes.
export class TestMetricsBrowserProxy extends TestBrowserProxy implements
    MetricsBrowserProxy {
  constructor() {
    super([
      'incrementMetricCount',
      'recordAiFeedbackDialogOutcome',
      'recordEmptyState',
      'recordExtensionState',
      'recordHighlightOff',
      'recordHighlightOn',
      'recordHighlightGranularity',
      'recordLanguage',
      'recordLineFocusSession',
      'recordLineFocusToggled',
      'recordMathMlDistillationStatus',
      'recordNewPage',
      'recordNewPageWithSpeech',
      'recordSmartSpacingParagraphOutcome',
      'recordSpeechError',
      'recordSpeechPlaybackLength',
      'recordSpeechPlaybackLengthLegacy',
      'recordSpeechSettingsChange',
      'recordSpeechStopSource',
      'recordSettingsAction',
      'recordTextSettingsChange',
      'recordTime',
      'recordVoiceSpeed',
      'recordVoiceType',
      'recordVoiceLanguageChange',
      'recordCount',
      'recordMediumCount',
      'recordSmallCount',
      'recordBoolean',
      'recordPercentage',
      'updateWordsSeen',
      'updateWordsHeard',
      'startLineFocusSession',
      'incrementLineFocusKeyboardLines',
      'incrementLineFocusSpeechLines',
      'addLineFocusScrollDistance',
      'addLineFocusMouseDistance',
    ]);
  }

  incrementMetricCount(umaName: string) {
    this.methodCalled('incrementMetricCount', umaName);
  }

  recordEmptyState() {
    this.methodCalled('recordEmptyState');
  }

  recordLineFocusSession() {
    this.methodCalled('recordLineFocusSession');
  }

  recordLineFocusToggled(enabled: boolean) {
    this.methodCalled('recordLineFocusToggled', enabled);
  }

  recordNewPage() {
    this.methodCalled('recordNewPage');
  }

  recordNewPageWithSpeech() {
    this.methodCalled('recordNewPageWithSpeech');
  }

  recordHighlightOn() {
    this.methodCalled('recordHighlightOn');
  }

  recordHighlightOff() {
    this.methodCalled('recordHighlightOff');
  }

  recordHighlightGranularity(highlight: HighlightGranularity) {
    this.methodCalled('recordHighlightGranularity', highlight);
  }

  recordVoiceType(voiceType: ReadAnythingVoiceType) {
    this.methodCalled('recordVoiceType', voiceType);
  }

  recordVoiceLanguageChange() {
    this.methodCalled('recordVoiceLanguageChange');
  }

  recordLanguage(lang: string) {
    this.methodCalled('recordLanguage', lang);
  }

  recordSettingsAction(settingsAction: ReadAnythingSettingsAction) {
    this.methodCalled('recordSettingsAction', settingsAction);
  }

  recordTextSettingsChange(settingsChange: ReadAnythingSettingsChange) {
    this.methodCalled('recordTextSettingsChange', settingsChange);
  }

  recordSpeechSettingsChange(settingsChange: ReadAloudSettingsChange) {
    this.methodCalled('recordSpeechSettingsChange', settingsChange);
  }

  recordSpeechStopSource(source: number) {
    this.methodCalled('recordSpeechStopSource', source);
  }

  recordVoiceSpeed(index: number) {
    this.methodCalled('recordVoiceSpeed', index);
  }

  recordSpeechError(error: ReadAnythingSpeechError) {
    this.methodCalled('recordSpeechError', error);
  }

  recordAiFeedbackDialogOutcome(
      outcome: ReadAnythingAiPlaybackFeedbackDialogOutcome) {
    this.methodCalled('recordAiFeedbackDialogOutcome', outcome);
  }

  recordTime(umaName: string, time: number) {
    this.methodCalled('recordTime', umaName, time);
  }

  recordSpeechPlaybackLength(umaName: string, time: number) {
    this.methodCalled('recordSpeechPlaybackLength', umaName, time);
  }

  recordSpeechPlaybackLengthLegacy(time: number) {
    this.methodCalled('recordSpeechPlaybackLengthLegacy', time);
  }

  recordExtensionState() {
    this.methodCalled('recordExtensionState');
  }

  recordCount(umaName: string, count: number) {
    this.methodCalled('recordCount', umaName, count);
  }

  recordMediumCount(umaName: string, count: number) {
    this.methodCalled('recordMediumCount', umaName, count);
  }

  recordSmallCount(umaName: string, count: number) {
    this.methodCalled('recordSmallCount', umaName, count);
  }

  recordBoolean(umaName: string, value: boolean) {
    this.methodCalled('recordBoolean', umaName, value);
  }

  recordPercentage(umaName: string, percent: number) {
    this.methodCalled('recordPercentage', umaName, percent);
  }

  recordMathMlDistillationStatus(status: ReadAnythingMathMlDistillationStatus) {
    this.methodCalled('recordMathMlDistillationStatus', status);
  }

  recordSmartSpacingParagraphOutcome(
      outcome: ReadAnythingSmartSpacingParagraphOutcome) {
    this.methodCalled('recordSmartSpacingParagraphOutcome', outcome);
  }

  updateWordsSeen(wordsSeen: number): void {
    this.methodCalled('updateWordsSeen', wordsSeen);
  }

  updateWordsHeard(wordsHeard: number): void {
    this.methodCalled('updateWordsHeard', wordsHeard);
  }

  startLineFocusSession(): void {
    this.methodCalled('startLineFocusSession');
  }

  incrementLineFocusKeyboardLines(): void {
    this.methodCalled('incrementLineFocusKeyboardLines');
  }

  incrementLineFocusSpeechLines(): void {
    this.methodCalled('incrementLineFocusSpeechLines');
  }

  addLineFocusScrollDistance(distance: number): void {
    this.methodCalled('addLineFocusScrollDistance', distance);
  }

  addLineFocusMouseDistance(distance: number): void {
    this.methodCalled('addLineFocusMouseDistance', distance);
  }
}
