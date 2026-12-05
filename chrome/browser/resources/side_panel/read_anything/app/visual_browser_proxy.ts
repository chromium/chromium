// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ChromeEvent} from '/tools/typescript/definitions/chrome_event.js';

import {EventForwarder} from '../content/read_anything_types.js';
import type {Colors, LetterSpacing, LineFocus, LineSpacing, ReadAnythingPresentationState} from '../read_anything_webui_enums.mojom-webui.js';

export interface OriginalPageMetrics {
  hasMathML: boolean;
  maybeHasKeyPoints: boolean;
}

// Interface for accessing and updating visual presentation, layout, and theme
// settings (such as fonts, line and letter spacing, color themes, line focus,
// and presentation states) in Read Anything.
export interface VisualBrowserProxy {
  onPinStateReceived: ChromeEvent<(pinState: boolean) => void>;
  onPresentationStateReceived:
      ChromeEvent<(presentationState: ReadAnythingPresentationState) => void>;
  restoreSettingsFromPrefs: ChromeEvent<() => void>;

  getActivePresentationState(): ReadAnythingPresentationState;
  isReadAnythingImprovedUiEnabled(): boolean;
  isReadAnythingReadAloudExperimentalPlaybackUiEnabled(): boolean;
  // TODO(crbug.com/564944081): Move the translation methods (this and
  // onTranslationRequested()) to ContentBrowserProxy, with the other
  // translation methods.
  isReadAnythingTranslateEntryPointEnabled(): boolean;
  isImagesEnabled(): boolean;
  isLinksEnabled(): boolean;
  isPdf(): boolean;
  shouldShowUi(): boolean;

  getMaxLineWidth(): number;

  getFontName(): string;
  getSupportedFonts(): string[];
  getAllFonts(): string[];
  getValidatedFontName(font: string): string;

  getLineSpacing(): LineSpacing;
  getLineSpacingValue(lineSpacing: LineSpacing): number;
  getMinFontSize(): number;
  getMaxFontSize(): number;
  getDefaultFontSize(): number;
  getFontSize(): number;

  getLetterSpacing(): LetterSpacing;
  getLetterSpacingValue(letterSpacing: LetterSpacing): number;

  getColorTheme(): Colors;

  getOriginalPageMetrics(): OriginalPageMetrics;
  getKeyPointsRegex(): string;

  requestImageData(nodeId: number): void;

  isLineFocusOn(): boolean;
  getLastNonDisabledLineFocus(): LineFocus;

  onFontChange(font: string): void;
  onLineSpacingChange(value: LineSpacing): void;
  onLetterSpacingChange(value: LetterSpacing): void;
  onThemeChange(theme: Colors): void;
  onLineFocusChanged(value: LineFocus, lastNonDisabledValue: LineFocus): void;
  onLinksEnabledToggled(): void;
  onImagesEnabledToggled(): void;
  onFontSizeChanged(increase: boolean): void;
  onFontSizeReset(): void;
  onTranslationRequested(): void;

  togglePresentation(): void;
  togglePinState(): void;
  sendPinStateRequest(): void;
  close(): void;
}

export class VisualBrowserProxyImpl implements VisualBrowserProxy {
  onPinStateReceived = new EventForwarder<(pinState: boolean) => void>();
  onPresentationStateReceived = new EventForwarder<
      (presentationState: ReadAnythingPresentationState) => void>();
  restoreSettingsFromPrefs = new EventForwarder<() => void>();

  constructor() {
    chrome.readingMode.onPinStateReceived = (pinState: boolean) => {
      this.onPinStateReceived.forward(pinState);
    };

    chrome.readingMode.onPresentationStateReceived =
        (presentationState: number) => {
          this.onPresentationStateReceived.forward(presentationState);
        };

    chrome.readingMode.restoreSettingsFromPrefs = () => {
      this.restoreSettingsFromPrefs.forward();
    };
  }

  getActivePresentationState(): ReadAnythingPresentationState {
    return chrome.readingMode.activePresentationState;
  }

  isReadAnythingReadAloudExperimentalPlaybackUiEnabled(): boolean {
    return chrome.readingMode
        .isReadAnythingReadAloudExperimentalPlaybackUiEnabled;
  }

  isImagesEnabled(): boolean {
    return chrome.readingMode.imagesEnabled;
  }

  isLinksEnabled(): boolean {
    return chrome.readingMode.linksEnabled;
  }

  isPdf(): boolean {
    return chrome.readingMode.isPdf;
  }

  getMaxLineWidth(): number {
    return chrome.readingMode.maxLineWidth;
  }

  getFontName(): string {
    return chrome.readingMode.fontName;
  }

  getSupportedFonts(): string[] {
    return chrome.readingMode.supportedFonts;
  }

  getAllFonts(): string[] {
    return chrome.readingMode.allFonts;
  }

  getValidatedFontName(font: string): string {
    return chrome.readingMode.getValidatedFontName(font);
  }

  getLineSpacing(): LineSpacing {
    return chrome.readingMode.lineSpacing;
  }

  getLineSpacingValue(lineSpacing: LineSpacing): number {
    return chrome.readingMode.getLineSpacingValue(lineSpacing);
  }

  // LINT.IfChange(FontScale)
  getMinFontSize(): number {
    return 0.5;
  }

  getMaxFontSize(): number {
    return 4.5;
  }
  // LINT.ThenChange(/chrome/common/read_anything/read_anything_util.cc:FontScale)

  getDefaultFontSize(): number {
    return 2.0;
  }

  getFontSize(): number {
    return chrome.readingMode.fontSize;
  }

  getLetterSpacing(): LetterSpacing {
    return chrome.readingMode.letterSpacing;
  }

  getLetterSpacingValue(letterSpacing: LetterSpacing): number {
    return chrome.readingMode.getLetterSpacingValue(letterSpacing);
  }

  getColorTheme(): Colors {
    return chrome.readingMode.colorTheme;
  }

  getOriginalPageMetrics(): OriginalPageMetrics {
    return chrome.readingMode.getOriginalPageMetrics();
  }

  getKeyPointsRegex(): string {
    return chrome.readingMode.getKeyPointsRegex();
  }

  requestImageData(nodeId: number): void {
    chrome.readingMode.requestImageData(nodeId);
  }

  onFontChange(font: string): void {
    chrome.readingMode.onFontChange(font);
  }

  onLineSpacingChange(value: LineSpacing): void {
    chrome.readingMode.onLineSpacingChange(value);
  }

  onLetterSpacingChange(value: LetterSpacing): void {
    chrome.readingMode.onLetterSpacingChange(value);
  }

  onThemeChange(theme: Colors): void {
    chrome.readingMode.onThemeChange(theme);
  }

  onLineFocusChanged(value: LineFocus, lastNonDisabledValue: LineFocus): void {
    chrome.readingMode.onLineFocusChanged(value, lastNonDisabledValue);
  }

  onFontSizeChanged(increase: boolean): void {
    chrome.readingMode.onFontSizeChanged(increase);
  }

  onFontSizeReset(): void {
    chrome.readingMode.onFontSizeReset();
  }

  isReadAnythingTranslateEntryPointEnabled(): boolean {
    return chrome.readingMode.isReadAnythingTranslateEntryPointEnabled;
  }

  onTranslationRequested(): void {
    chrome.readingMode.onTranslationRequested();
  }

  togglePresentation(): void {
    chrome.readingMode.togglePresentation();
  }

  close(): void {
    chrome.readingMode.close();
  }

  onLinksEnabledToggled(): void {
    chrome.readingMode.onLinksEnabledToggled();
  }

  onImagesEnabledToggled(): void {
    chrome.readingMode.onImagesEnabledToggled();
  }

  isReadAnythingImprovedUiEnabled(): boolean {
    return chrome.readingMode.isReadAnythingImprovedUiEnabled;
  }

  togglePinState(): void {
    chrome.readingMode.togglePinState();
  }

  sendPinStateRequest(): void {
    chrome.readingMode.sendPinStateRequest();
  }

  shouldShowUi(): boolean {
    return chrome.readingMode.shouldShowUi();
  }

  getLastNonDisabledLineFocus(): LineFocus {
    return chrome.readingMode.lastNonDisabledLineFocus;
  }

  isLineFocusOn(): boolean {
    return chrome.readingMode.isLineFocusOn;
  }

  static getInstance(): VisualBrowserProxy {
    return instance || (instance = new VisualBrowserProxyImpl());
  }

  static setInstance(obj: VisualBrowserProxy) {
    instance = obj;
  }
}

let instance: VisualBrowserProxy|null = null;
