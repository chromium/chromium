// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {Colors, LetterSpacing, LineFocus, LineSpacing, ReadAnythingWebUiOwner} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import type {OriginalPageMetrics, VisualBrowserProxy} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {FakeChromeEvent} from 'chrome-untrusted://webui-test/fake_chrome_event.js';
import {TestBrowserProxy} from 'chrome-untrusted://webui-test/test_browser_proxy.js';

export class TestVisualBrowserProxy extends TestBrowserProxy implements
    VisualBrowserProxy {
  onPinStateReceived = new FakeChromeEvent();
  onWebUiOwnerReceived = new FakeChromeEvent();
  onTabTitleChanged = new FakeChromeEvent();
  setIsShown = new FakeChromeEvent();
  restoreSettingsFromPrefs = new FakeChromeEvent();

  fontName: string = 'Poppins';
  supportedFonts: string[] = [];
  allFonts: string[] = ['Poppins', 'Sans-serif', 'Serif'];
  minFontSize: number = 1;
  maxFontSize: number = 20;
  defaultFontSize: number = 10;
  fontSize: number = 10;
  lineSpacing: LineSpacing = LineSpacing.kLoose;
  activeDistillationMethod: number = 0;
  distillationTypeScreen2x: number = 0;
  distillationTypeReadability: number = 1;
  lineFocusOn: boolean = false;
  caretBrowsingEnabled: boolean = false;
  lineFocusValue: LineFocus = LineFocus.kOff;
  lineFocusLastNonDisabledValue: LineFocus = LineFocus.kOff;
  webUiOwner: ReadAnythingWebUiOwner|null = ReadAnythingWebUiOwner.kSidePanel;
  tabTitle: string = '';
  pdf: boolean = false;
  originalPageMetrics: OriginalPageMetrics = {
    hasMathML: false,
    maybeHasKeyPoints: false,
  };
  keyPointsRegex: string = 'key points|summary|the bottom line|why it matters';
  maxLineWidth: number = 60;
  letterSpacing: LetterSpacing = LetterSpacing.kStandard;
  colorTheme: Colors = Colors.kDefault;
  translationEnabled: boolean = false;
  experimentalPlaybackUiEnabled: boolean = false;
  imagesEnabled: boolean = true;
  linksEnabled: boolean = true;
  readAnythingImprovedUiEnabled: boolean = false;
  fetchedImages: number[] = [];

  constructor() {
    super([
      'isReadAnythingReadAloudExperimentalPlaybackUiEnabled',
      'getFontName',
      'getSupportedFonts',
      'getAllFonts',
      'getValidatedFontName',
      'getLineSpacing',
      'getLineSpacingValue',
      'getMinFontSize',
      'getMaxFontSize',
      'getDefaultFontSize',
      'getFontSize',
      'getLetterSpacing',
      'getLetterSpacingValue',
      'getColorTheme',
      'requestImageData',
      'onFontChange',
      'onLineSpacingChange',
      'onLetterSpacingChange',
      'onThemeChange',
      'onLineFocusChanged',
      'onFontSizeChanged',
      'onFontSizeReset',
      'isReadAnythingTranslationEnabled',
      'onTranslationRequested',
      'togglePresentation',
      'togglePinState',
      'sendPinStateRequest',
      'shouldShowUi',
      'getLastNonDisabledLineFocus',
      'isLineFocusOn',
      'isCaretBrowsingEnabled',
      'close',
      'isReadAnythingImprovedUiEnabled',
      'isImagesEnabled',
      'isLinksEnabled',
      'getWebUiOwner',
      'getTabTitle',
      'isPdf',
      'getMaxLineWidth',
      'getOriginalPageMetrics',
      'getKeyPointsRegex',
      'onLinksEnabledToggled',
      'onImagesEnabledToggled',
    ]);
  }

  getFontName(): string {
    this.methodCalled('getFontName');
    return this.fontName;
  }

  getSupportedFonts(): string[] {
    this.methodCalled('getSupportedFonts');
    return this.supportedFonts;
  }

  getLineSpacing(): LineSpacing {
    this.methodCalled('getLineSpacing');
    return this.lineSpacing;
  }

  getLineSpacingValue(lineSpacing: LineSpacing): number {
    this.methodCalled('getLineSpacingValue', lineSpacing);
    return lineSpacing + 1;
  }

  getMinFontSize(): number {
    this.methodCalled('getMinFontSize');
    return this.minFontSize;
  }

  getMaxFontSize(): number {
    this.methodCalled('getMaxFontSize');
    return this.maxFontSize;
  }

  getDefaultFontSize(): number {
    this.methodCalled('getDefaultFontSize');
    return this.defaultFontSize;
  }

  getFontSize(): number {
    this.methodCalled('getFontSize');
    return this.fontSize;
  }

  getColorTheme(): Colors {
    this.methodCalled('getColorTheme');
    return this.colorTheme;
  }

  getMaxLineWidth(): number {
    this.methodCalled('getMaxLineWidth');
    return this.maxLineWidth;
  }

  getValidatedFontName(font: string): string {
    this.methodCalled('getValidatedFontName', font);
    return font;
  }

  getLetterSpacing(): LetterSpacing {
    this.methodCalled('getLetterSpacing');
    return this.letterSpacing;
  }

  getLetterSpacingValue(letterSpacing: LetterSpacing): number {
    this.methodCalled('getLetterSpacingValue', letterSpacing);
    return letterSpacing;
  }

  requestImageData(nodeId: number): void {
    this.methodCalled('requestImageData', nodeId);
    this.fetchedImages.push(nodeId);
  }

  onFontChange(font: string): void {
    this.methodCalled('onFontChange', font);
    this.fontName = font;
  }

  onLineSpacingChange(value: LineSpacing): void {
    this.methodCalled('onLineSpacingChange', value);
    this.lineSpacing = value;
  }

  onLetterSpacingChange(value: LetterSpacing): void {
    this.methodCalled('onLetterSpacingChange', value);
    this.letterSpacing = value;
  }

  onThemeChange(theme: Colors): void {
    this.methodCalled('onThemeChange', theme);
    this.colorTheme = theme;
  }

  onLineFocusChanged(value: LineFocus, lastNonDisabledValue: LineFocus): void {
    this.methodCalled('onLineFocusChanged', value, lastNonDisabledValue);
    this.lineFocusValue = value;
    this.lineFocusLastNonDisabledValue = lastNonDisabledValue;
  }

  togglePresentation(): void {
    this.methodCalled('togglePresentation');
  }

  isImagesEnabled(): boolean {
    this.methodCalled('isImagesEnabled');
    return this.imagesEnabled;
  }

  isLinksEnabled(): boolean {
    this.methodCalled('isLinksEnabled');
    return this.linksEnabled;
  }

  getWebUiOwner(): ReadAnythingWebUiOwner|null {
    this.methodCalled('getWebUiOwner');
    return this.webUiOwner;
  }

  getTabTitle(): string {
    this.methodCalled('getTabTitle');
    return this.tabTitle;
  }

  isPdf(): boolean {
    this.methodCalled('isPdf');
    return this.pdf;
  }

  getOriginalPageMetrics(): OriginalPageMetrics {
    this.methodCalled('getOriginalPageMetrics');
    return this.originalPageMetrics;
  }

  getKeyPointsRegex(): string {
    this.methodCalled('getKeyPointsRegex');
    return this.keyPointsRegex;
  }

  isReadAnythingReadAloudExperimentalPlaybackUiEnabled(): boolean {
    this.methodCalled('isReadAnythingReadAloudExperimentalPlaybackUiEnabled');
    return this.experimentalPlaybackUiEnabled;
  }

  close(): void {
    this.methodCalled('close');
  }

  getAllFonts(): string[] {
    this.methodCalled('getAllFonts');
    return this.allFonts;
  }

  onFontSizeChanged(increase: boolean): void {
    this.methodCalled('onFontSizeChanged', increase);
    if (increase) {
      this.fontSize++;
    } else {
      this.fontSize--;
    }
  }

  onFontSizeReset(): void {
    this.methodCalled('onFontSizeReset');
    this.fontSize = this.defaultFontSize;
  }

  isReadAnythingTranslationEnabled(): boolean {
    this.methodCalled('isReadAnythingTranslationEnabled');
    return this.translationEnabled;
  }

  onTranslationRequested(): void {
    this.methodCalled('onTranslationRequested');
  }

  onLinksEnabledToggled(): void {
    this.methodCalled('onLinksEnabledToggled');
    this.linksEnabled = !this.linksEnabled;
  }

  onImagesEnabledToggled(): void {
    this.methodCalled('onImagesEnabledToggled');
    this.imagesEnabled = !this.imagesEnabled;
  }

  isReadAnythingImprovedUiEnabled(): boolean {
    this.methodCalled('isReadAnythingImprovedUiEnabled');
    return this.readAnythingImprovedUiEnabled;
  }

  togglePinState(): void {
    this.methodCalled('togglePinState');
  }

  sendPinStateRequest(): void {
    this.methodCalled('sendPinStateRequest');
  }

  shouldShowUi(): boolean {
    this.methodCalled('shouldShowUi');
    return true;
  }

  getLastNonDisabledLineFocus(): LineFocus {
    this.methodCalled('getLastNonDisabledLineFocus');
    return this.lineFocusLastNonDisabledValue;
  }

  isLineFocusOn(): boolean {
    this.methodCalled('isLineFocusOn');
    return this.lineFocusOn;
  }

  isCaretBrowsingEnabled(): boolean {
    this.methodCalled('isCaretBrowsingEnabled');
    return this.caretBrowsingEnabled;
  }
}
