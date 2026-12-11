// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {WindowOpenDisposition} from '//resources/mojo/ui/base/mojom/window_open_disposition.mojom-webui.js';
import type {SuggestInventory} from 'chrome://resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
import type {NavigationPredictor} from 'chrome://resources/mojo/components/omnibox/browser/omnibox.mojom-webui.js';
import type {ActionModifiers, InputMethod, KeywordActivationMethod, OmniboxPopupSelection, PageHandlerInterface, PageRemote, PlaceholderConfig, SelectedFileInfo, SmartComposeStats} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {DriveDisclaimerStatus, PageCallbackRouter} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {ModelMode, ToolMode} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {BigBuffer} from 'chrome://resources/mojo/mojo/public/mojom/base/big_buffer.mojom-webui.js';
import type {String16} from 'chrome://resources/mojo/mojo/public/mojom/base/string16.mojom-webui.js';
import type {TimeTicks} from 'chrome://resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';
import type {UnguessableToken} from 'chrome://resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';
import type {Url} from 'chrome://resources/mojo/url/mojom/url.mojom-webui.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

import {MockInputState} from './searchbox_test_utils.js';

/**
 * Helps track realbox browser call arguments. A mocked page handler remote
 * resolves the browser call promises with the arguments as an array making the
 * tests prone to change if the arguments change. This class extends the page
 * handler remote, resolving the browser call promises with named arguments.
 */
class FakePageHandler extends TestBrowserProxy implements PageHandlerInterface {
  private results_: Map<string, unknown> = new Map();

  constructor() {
    super([
      'activateKeyword',
      'activateMetricsFunnel',
      'addFileContext',
      'addTabContext',
      'clearFiles',
      'onEscapePressed',
      'deleteAutocompleteMatch',
      'deleteContext',
      'deleteTabContext',
      'dismissFre',
      'recordFreImpression',
      'executeAction',
      'getCyclingPlaceholderConfig',
      'getDriveDisclaimerStatus',
      'getInputState',
      'getPageClassification',
      'getRecentTabs',
      'getSmartTabSharingActive',
      'getTabPreview',
      'notifySessionAbandoned',
      'notifySessionStarted',
      'onDriveDisclaimerAccepted',
      'onDriveUploadClicked',
      'onFocusChanged',
      'onNavigationLikely',
      'onThumbnailRemoved',
      'openAutocompleteMatch',
      'openHotkeySettings',
      'openLensSearch',
      'openPopupSelection',
      'openPopupSelectionWithDisposition',
      'openProfilePicker',
      'queryAutocomplete',
      'recordModelSelectionAction',
      'recordToolSelectionAction',
      'setActiveModelMode',
      'setActiveToolMode',
      'setPopupSelection',
      'setSmartComposeStats',
      'setSmartTabSharingActive',
      'resetSmartTabSharing',
      'showContextMenu',
      'showHotkeyDropdown',
      'showScreenshotMenu',
      'startScreenshare',
      'captureRegionScreenshot',
      'stopAutocomplete',
      'submitQuery',
      'toggleSuggestionGroupIdVisibility',
      'waitForTabFaviconLoad',
    ]);
  }

  setResultFor(methodName: string, result: unknown) {
    this.results_.set(methodName, result);
  }

  private getResultFor_<K extends keyof PageHandlerInterface>(methodName: K):
      ReturnType<PageHandlerInterface[K]> {
    return this.results_.get(methodName) as ReturnType<PageHandlerInterface[K]>;
  }

  onFocusChanged(focused: boolean) {
    this.methodCalled('onFocusChanged', {focused});
  }

  deleteAutocompleteMatch(line: number, url: Url) {
    this.methodCalled('deleteAutocompleteMatch', {line, url});
  }

  activateKeyword(
      line: number, url: Url, matchSelectionTimestamp: TimeTicks,
      activationMethod: KeywordActivationMethod) {
    this.methodCalled('activateKeyword', {
      line,
      url,
      matchSelectionTimestamp,
      activationMethod,
    });
  }

  showContextMenu(point: {x: number, y: number}) {
    this.methodCalled('showContextMenu', {point});
  }

  showScreenshotMenu(
      anchorRect: {x: number, y: number, width: number, height: number}) {
    this.methodCalled('showScreenshotMenu', {anchorRect});
  }
  executeAction(
      line: number, actionIndex: number, url: Url,
      matchSelectionTimestamp: TimeTicks, mouseButton: number, altKey: boolean,
      ctrlKey: boolean, metaKey: boolean, shiftKey: boolean) {
    this.methodCalled('executeAction', {
      line,
      actionIndex,
      url,
      matchSelectionTimestamp,
      mouseButton,
      altKey,
      ctrlKey,
      metaKey,
      shiftKey,
    });
  }

  openAutocompleteMatch(
      resultSequenceId: number, line: number, url: Url,
      areMatchesShowing: boolean, mouseButton: number,
      modifiers: ActionModifiers, viaKeyboard: boolean) {
    this.methodCalled('openAutocompleteMatch', {
      resultSequenceId,
      line,
      url,
      areMatchesShowing,
      mouseButton,
      modifiers,
      viaKeyboard,
    });
  }

  setSmartComposeStats(smartComposeStats: SmartComposeStats) {
    this.methodCalled('setSmartComposeStats', {smartComposeStats});
  }

  onNavigationLikely(
      line: number, url: Url, navigationPredictor: NavigationPredictor) {
    this.methodCalled('onNavigationLikely', {line, url, navigationPredictor});
  }

  onThumbnailRemoved() {
    this.methodCalled('onThumbnailRemoved', {});
  }

  queryAutocomplete(
      queryId: number, tabId: (number|null), input: String16,
      preventInlineAutocomplete: boolean, cursorPosition: number,
      suggestInventory: SuggestInventory, isOnFocus: boolean, keyword: string,
      inputMethod: InputMethod) {
    this.methodCalled('queryAutocomplete', {
      queryId,
      tabId,
      input,
      preventInlineAutocomplete,
      cursorPosition,
      suggestInventory,
      isOnFocus,
      keyword,
      inputMethod,
    });
  }

  stopAutocomplete(clearResult: boolean) {
    this.methodCalled('stopAutocomplete', {clearResult});
  }

  toggleSuggestionGroupIdVisibility(suggestionGroupId: number) {
    this.methodCalled('toggleSuggestionGroupIdVisibility', {suggestionGroupId});
  }

  getCyclingPlaceholderConfig(): Promise<{config: PlaceholderConfig}> {
    this.methodCalled('getCyclingPlaceholderConfig');
    return Promise.resolve({
      config: {
        texts: [],
        changeTextAnimationInterval: {microseconds: BigInt(4000) * 1000n},
        fadeTextAnimationDuration: {microseconds: BigInt(250) * 1000n},
      },
    });
  }

  getRecentTabs() {
    this.methodCalled('getRecentTabs');
    if (this.results_.has('getRecentTabs')) {
      return this.getResultFor_('getRecentTabs');
    }
    return Promise.resolve({tabs: []});
  }

  getTabPreview(tabId: number) {
    this.methodCalled('getTabPreview', {tabId});
    return Promise.resolve({previewDataUrl: ''});
  }

  waitForTabFaviconLoad(tabId: number) {
    this.methodCalled('waitForTabFaviconLoad', {tabId});
    return Promise.resolve({faviconDataUrl: null});
  }

  getInputState() {
    this.methodCalled('getInputState');
    if (this.results_.has('getInputState')) {
      return this.getResultFor_('getInputState');
    }

    return Promise.resolve({
      state: new MockInputState({
        toolConfigs: [],
        toolsSectionConfig: {header: ''},
        modelConfigs: [],
        modelSectionConfig: {header: ''},
      }),
    });
  }

  notifySessionStarted() {
    this.methodCalled('notifySessionStarted');
  }

  notifySessionAbandoned() {
    this.methodCalled('notifySessionAbandoned');
  }

  addFileContext(fileInfo: SelectedFileInfo, fileBytes: BigBuffer) {
    this.methodCalled('addFileContext', {fileInfo, fileBytes});
    return Promise.resolve('');
  }

  onDriveUploadClicked() {
    this.methodCalled('onDriveUploadClicked');
    if (this.results_.has('onDriveUploadClicked')) {
      return this.getResultFor_('onDriveUploadClicked');
    }
    return Promise.resolve({response: {files: [], error: null}});
  }

  addTabContext(tabId: number, delayUpload: boolean) {
    this.methodCalled('addTabContext', {tabId, delayUpload});
    return Promise.resolve('');
  }

  deleteContext(fileToken: UnguessableToken) {
    this.methodCalled('deleteContext', {fileToken});
  }

  deleteTabContext(tabId: number) {
    this.methodCalled('deleteTabContext', {tabId});
  }

  clearFiles() {
    this.methodCalled('clearFiles');
  }

  submitQuery(
      queryText: string, mouseButton: number, altKey: boolean, ctrlKey: boolean,
      metaKey: boolean, shiftKey: boolean) {
    this.methodCalled(
        'submitQuery',
        {queryText, mouseButton, altKey, ctrlKey, metaKey, shiftKey});
  }

  openLensSearch() {
    this.methodCalled('openLensSearch');
  }

  openProfilePicker() {
    this.methodCalled('openProfilePicker');
  }

  setActiveToolMode(tool: ToolMode, isSetByAim: boolean = false) {
    this.methodCalled('setActiveToolMode', tool, isSetByAim);
  }

  recordToolSelectionAction(tool: ToolMode) {
    this.methodCalled('recordToolSelectionAction', tool);
  }

  setActiveModelMode(model: ModelMode, isSetByAim: boolean) {
    this.methodCalled('setActiveModelMode', model, isSetByAim);
  }

  recordModelSelectionAction(model: ModelMode) {
    this.methodCalled('recordModelSelectionAction', model);
  }

  activateMetricsFunnel(funnelName: string) {
    this.methodCalled('activateMetricsFunnel', funnelName);
  }

  setPopupSelection(selection: OmniboxPopupSelection) {
    this.methodCalled('setPopupSelection', selection);
  }

  openPopupSelection(
      resultSequenceId: number, selection: OmniboxPopupSelection,
      modifiers: ActionModifiers) {
    this.methodCalled(
        'openPopupSelection', {resultSequenceId, selection, modifiers});
  }

  openPopupSelectionWithDisposition(
      resultSequenceId: number, selection: OmniboxPopupSelection,
      disposition: WindowOpenDisposition) {
    this.methodCalled(
        'openPopupSelectionWithDisposition',
        {resultSequenceId, selection, disposition});
  }

  getDriveDisclaimerStatus(): Promise<{status: DriveDisclaimerStatus}> {
    this.methodCalled('getDriveDisclaimerStatus');
    if (this.results_.has('getDriveDisclaimerStatus')) {
      return this.getResultFor_('getDriveDisclaimerStatus');
    }
    return Promise.resolve({status: DriveDisclaimerStatus.kRestricted});
  }

  onDriveDisclaimerAccepted() {
    this.methodCalled('onDriveDisclaimerAccepted');
  }

  getPageClassification() {
    this.methodCalled('getPageClassification');
    return Promise.resolve({metricSource: 'NTP_REALBOX'});
  }

  setSmartTabSharingActive(active: boolean) {
    this.methodCalled('setSmartTabSharingActive', active);
  }

  getSmartTabSharingActive(): Promise<{active: boolean}> {
    this.methodCalled('getSmartTabSharingActive');
    if (this.results_.has('getSmartTabSharingActive')) {
      return this.results_.get('getSmartTabSharingActive') as
          Promise<{active: boolean}>;
    }
    return Promise.resolve({active: false});
  }

  resetSmartTabSharing(): Promise<{active: boolean}> {
    this.methodCalled('resetSmartTabSharing');
    if (this.results_.has('resetSmartTabSharing')) {
      return this.results_.get('resetSmartTabSharing') as
          Promise<{active: boolean}>;
    }
    return Promise.resolve({active: false});
  }

  startScreenshare(preferEntireScreen: boolean) {
    this.methodCalled('startScreenshare', {preferEntireScreen});
    if (this.results_.has('startScreenshare')) {
      return this.getResultFor_('startScreenshare');
    }
    return Promise.resolve({token: null});
  }

  captureRegionScreenshot() {
    this.methodCalled('captureRegionScreenshot');
    if (this.results_.has('captureRegionScreenshot')) {
      return this.getResultFor_('captureRegionScreenshot');
    }
    return Promise.resolve({token: null});
  }

  dismissFre() {
    this.methodCalled('dismissFre');
  }

  recordFreImpression() {
    this.methodCalled('recordFreImpression');
  }

  showHotkeyDropdown(
      anchorBounds: {x: number, y: number, width: number, height: number}) {
    this.methodCalled('showHotkeyDropdown', {anchorBounds});
    if (this.results_.has('showHotkeyDropdown')) {
      return this.getResultFor_('showHotkeyDropdown');
    }
    return Promise.resolve();
  }

  openHotkeySettings() {
    this.methodCalled('openHotkeySettings');
  }

  onEscapePressed() {
    this.methodCalled('onEscapePressed');
  }
}

export class TestSearchboxBrowserProxy {
  callbackRouter: PageCallbackRouter;
  callbackRouterRemote: PageRemote;
  handler: FakePageHandler;

  constructor() {
    this.callbackRouter = new PageCallbackRouter();

    this.callbackRouterRemote =
        this.callbackRouter.$.bindNewPipeAndPassRemote();

    this.handler = new FakePageHandler();
  }
}
