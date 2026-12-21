// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {AxSegment, ContentBrowserProxy, SkiaImageBitmap} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {FakeChromeEvent} from 'chrome-untrusted://webui-test/fake_chrome_event.js';
import {TestBrowserProxy} from 'chrome-untrusted://webui-test/test_browser_proxy.js';

export class TestContentBrowserProxy extends TestBrowserProxy implements
    ContentBrowserProxy {
  onAnchorsReadyForReadability = new FakeChromeEvent();
  onCanTranslateChanged = new FakeChromeEvent();
  onNodeWillBeDeleted = new FakeChromeEvent();
  onImageDownloaded = new FakeChromeEvent();
  onMainFrameSameDocumentNavigation = new FakeChromeEvent();
  onRenderedTextMappingReady = new FakeChromeEvent();
  onTranslationStateChanged = new FakeChromeEvent();
  showEmpty = new FakeChromeEvent();
  showLoading = new FakeChromeEvent();
  updateImages = new FakeChromeEvent();
  updateLinks = new FakeChromeEvent();
  updateSelection = new FakeChromeEvent();
  updateContent = new FakeChromeEvent();

  startNodeId: number = -1;
  startOffset: number = -1;
  endNodeId: number = -1;
  endOffset: number = -1;
  hasValidSelectionVal: boolean = true;
  transientUserActivation: boolean = true;
  focused: boolean = true;
  readabilityEnabled: boolean = true;
  contentTranslated: boolean = false;
  translationState: number = 0;
  translatePdfEnabled: boolean = false;
  sendFeedbackEnabled: boolean = false;
  textContentMap: {[key: number]: string} = {2: 'some text content'};
  prefixText: string = '';
  rootId: number = 1;
  htmlTitle: string = '';
  htmlContent: string = '';
  documentUrl: string = '';
  googleDocs: boolean = false;
  activeTree: boolean = true;
  unexpectedUpdateContentStopSource: number = 0;
  axMapping: AxSegment[] = [];
  htmlTagMap: {[key: number]: string} = {1: 'div'};
  leafNodeSet: Set<number> = new Set();
  urlMap: {[key: number]: string} = {};
  htmlIdMap: {[key: number]: string} = {};
  textDirectionMap: {[key: number]: string} = {};
  altText: string = '';
  languageMap: {[key: number]: string} = {};
  childrenMap: {[key: number]: number[]} = {1: [2]};
  isOverlineMap: {[key: number]: boolean} = {};
  isSuperscriptMap: {[key: number]: boolean} = {};
  isSubscriptMap: {[key: number]: boolean} = {};
  shouldBoldMap: {[key: number]: boolean} = {};
  imageBitmap: SkiaImageBitmap|null = null;
  axTreeAnchorsVal: Record<string, AxTreeAnchorMetadata[]> = {};
  activeDistillationMethod: number = 0;
  distillationTypeReadability: number = 1;
  distillationTypeScreen2x: number = 0;
  requiresDistillationVal: boolean = false;

  constructor() {
    super([
      'getStartNodeId',
      'getStartOffset',
      'getEndNodeId',
      'getEndOffset',
      'hasValidSelection',
      'hasTransientUserActivation',
      'hasFocus',
      'isReadabilityEnabled',
      'isContentTranslated',
      'getTranslationState',
      'isTranslatePdfEnabled',
      'isReadAnythingSendFeedbackEnabled',
      'getActiveDistillationMethod',
      'getDistillationTypeReadability',
      'getDistillationTypeScreen2x',
      'onConnected',
      'onCollapseSelection',
      'attemptLogEarlySelection',
      'onSelectionChange',
      'onScroll',
      'getTextContent',
      'getPrefixText',
      'getRootId',
      'getHtmlTitle',
      'getHtmlContent',
      'getDocumentUrl',
      'isGoogleDocs',
      'hasActiveTree',
      'getUnexpectedUpdateContentStopSource',
      'getAxMapping',
      'getHtmlTag',
      'isLeafNode',
      'getUrl',
      'getHtmlId',
      'getTextDirection',
      'getAltText',
      'getLanguage',
      'getChildren',
      'isOverline',
      'isSuperscript',
      'isSubscript',
      'shouldBold',
      'getImageBitmap',
      'getAxTreeAnchors',
      'onNoTextContent',
      'onCopy',
      'requiresDistillation',
      'onDistilled',
      'onLinkClicked',
      'onRenderedTextBlocksAvailable',
      'onSendFeedback',
      'requestCanTranslate',
    ]);
  }

  getStartNodeId(): number {
    this.methodCalled('getStartNodeId');
    return this.startNodeId;
  }

  getStartOffset(): number {
    this.methodCalled('getStartOffset');
    return this.startOffset;
  }

  getEndNodeId(): number {
    this.methodCalled('getEndNodeId');
    return this.endNodeId;
  }

  getEndOffset(): number {
    this.methodCalled('getEndOffset');
    return this.endOffset;
  }

  hasValidSelection(): boolean {
    this.methodCalled('hasValidSelection');
    return this.hasValidSelectionVal;
  }

  hasTransientUserActivation(): boolean {
    this.methodCalled('hasTransientUserActivation');
    return this.transientUserActivation;
  }

  hasFocus(): boolean {
    this.methodCalled('hasFocus');
    return this.focused;
  }

  isReadabilityEnabled(): boolean {
    this.methodCalled('isReadabilityEnabled');
    return this.readabilityEnabled;
  }

  isContentTranslated(): boolean {
    this.methodCalled('isContentTranslated');
    return this.contentTranslated;
  }

  getTranslationState(): number {
    this.methodCalled('getTranslationState');
    return this.translationState;
  }

  isTranslatePdfEnabled(): boolean {
    this.methodCalled('isTranslatePdfEnabled');
    return this.translatePdfEnabled;
  }

  isReadAnythingSendFeedbackEnabled(): boolean {
    this.methodCalled('isReadAnythingSendFeedbackEnabled');
    return this.sendFeedbackEnabled;
  }

  onConnected(): void {
    this.methodCalled('onConnected');
  }

  onCollapseSelection(): void {
    this.methodCalled('onCollapseSelection');
  }

  attemptLogEarlySelection(fromSidePanel: boolean): void {
    this.methodCalled('attemptLogEarlySelection', fromSidePanel);
  }

  onSelectionChange(
      anchorNodeId: number, anchorOffset: number, focusNodeId: number,
      focusOffset: number): void {
    this.methodCalled(
        'onSelectionChange', anchorNodeId, anchorOffset, focusNodeId,
        focusOffset);
  }

  onScroll(scrollingOnSelection: boolean): void {
    this.methodCalled('onScroll', scrollingOnSelection);
  }

  getTextContent(nodeId: number): string {
    this.methodCalled('getTextContent', nodeId);
    return this.textContentMap[nodeId] || '';
  }

  getPrefixText(nodeId: number): string {
    this.methodCalled('getPrefixText', nodeId);
    return this.prefixText;
  }

  getRootId(): number {
    this.methodCalled('getRootId');
    return this.rootId;
  }

  getHtmlTitle(): string {
    this.methodCalled('getHtmlTitle');
    return this.htmlTitle;
  }

  getHtmlContent(): string {
    this.methodCalled('getHtmlContent');
    return this.htmlContent;
  }

  getDocumentUrl(): string {
    this.methodCalled('getDocumentUrl');
    return this.documentUrl;
  }

  isGoogleDocs(): boolean {
    this.methodCalled('isGoogleDocs');
    return this.googleDocs;
  }

  hasActiveTree(): boolean {
    this.methodCalled('hasActiveTree');
    return this.activeTree;
  }

  getUnexpectedUpdateContentStopSource(): number {
    this.methodCalled('getUnexpectedUpdateContentStopSource');
    return this.unexpectedUpdateContentStopSource;
  }

  getAxMapping(index: number): AxSegment[] {
    this.methodCalled('getAxMapping', index);
    return this.axMapping;
  }

  getHtmlTag(nodeId: number): string {
    this.methodCalled('getHtmlTag', nodeId);
    return this.htmlTagMap[nodeId] || '';
  }

  isLeafNode(nodeId: number): boolean {
    this.methodCalled('isLeafNode', nodeId);
    return this.leafNodeSet.has(nodeId);
  }

  getUrl(nodeId: number): string {
    this.methodCalled('getUrl', nodeId);
    return this.urlMap[nodeId] || '';
  }

  getHtmlId(nodeId: number): string {
    this.methodCalled('getHtmlId', nodeId);
    return this.htmlIdMap[nodeId] || '';
  }

  getTextDirection(nodeId: number): string {
    this.methodCalled('getTextDirection', nodeId);
    return this.textDirectionMap[nodeId] || '';
  }

  getAltText(nodeId: number): string {
    this.methodCalled('getAltText', nodeId);
    return this.altText;
  }

  getLanguage(nodeId: number): string {
    this.methodCalled('getLanguage', nodeId);
    return this.languageMap[nodeId] || '';
  }

  getChildren(nodeId: number): number[] {
    this.methodCalled('getChildren', nodeId);
    return this.childrenMap[nodeId] || [];
  }

  isOverline(nodeId: number): boolean {
    this.methodCalled('isOverline', nodeId);
    return this.isOverlineMap[nodeId] || false;
  }

  isSuperscript(nodeId: number): boolean {
    this.methodCalled('isSuperscript', nodeId);
    return this.isSuperscriptMap[nodeId] || false;
  }

  isSubscript(nodeId: number): boolean {
    this.methodCalled('isSubscript', nodeId);
    return this.isSubscriptMap[nodeId] || false;
  }

  shouldBold(nodeId: number): boolean {
    this.methodCalled('shouldBold', nodeId);
    return this.shouldBoldMap[nodeId] || false;
  }

  getImageBitmap(nodeId: number): SkiaImageBitmap|null {
    this.methodCalled('getImageBitmap', nodeId);
    return this.imageBitmap;
  }

  getAxTreeAnchors(): Record<string, AxTreeAnchorMetadata[]> {
    this.methodCalled('getAxTreeAnchors');
    return this.axTreeAnchorsVal;
  }

  onNoTextContent(): void {
    this.methodCalled('onNoTextContent');
  }

  onLinkClicked(nodeId: number): void {
    this.methodCalled('onLinkClicked', nodeId);
  }

  onRenderedTextBlocksAvailable(blocks: string[]): void {
    this.methodCalled('onRenderedTextBlocksAvailable', blocks);
  }

  getActiveDistillationMethod(): number {
    this.methodCalled('getActiveDistillationMethod');
    return this.activeDistillationMethod;
  }

  getDistillationTypeReadability(): number {
    this.methodCalled('getDistillationTypeReadability');
    return this.distillationTypeReadability;
  }

  getDistillationTypeScreen2x(): number {
    this.methodCalled('getDistillationTypeScreen2x');
    return this.distillationTypeScreen2x;
  }

  onCopy(): void {
    this.methodCalled('onCopy');
  }

  requiresDistillation(): boolean {
    this.methodCalled('requiresDistillation');
    return this.requiresDistillationVal;
  }

  onDistilled(wordCount: number): void {
    this.methodCalled('onDistilled', wordCount);
  }

  onSendFeedback(): void {
    this.methodCalled('onSendFeedback');
  }

  requestCanTranslate(): void {
    this.methodCalled('requestCanTranslate');
  }
}
