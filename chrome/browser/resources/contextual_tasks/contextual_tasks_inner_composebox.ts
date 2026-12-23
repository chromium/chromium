// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_components/composebox/composebox_dropdown.js';
import '//resources/cr_components/composebox/composebox_file_inputs.js';
import '//resources/cr_components/composebox/composebox_input.js';
import '//resources/cr_components/composebox/composebox_submit.js';
import '//resources/cr_components/composebox/composebox_tool_chip.js';
import '//resources/cr_components/composebox/composebox_voice_search.js';
import '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import '//resources/cr_components/composebox/error_scrim.js';
import '//resources/cr_components/composebox/file_carousel.js';
import '//resources/cr_components/search/animated_glow.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';

import {ComposeboxFile, GlifAnimationState, recordBoolean, recordUserAction, TabSuggestionsState} from '//resources/cr_components/composebox/common.js';
import type {TabUpload} from '//resources/cr_components/composebox/common.js';
import type {PageHandlerRemote} from '//resources/cr_components/composebox/composebox.mojom-webui.js';
import type {ComposeboxDropdownElement} from '//resources/cr_components/composebox/composebox_dropdown.js';
import type {ComposeboxFileInputsElement} from '//resources/cr_components/composebox/composebox_file_inputs.js';
import type {ComposeboxInputElement} from '//resources/cr_components/composebox/composebox_input.js';
import {ComposeboxEmbedderMixin} from '//resources/cr_components/composebox/composebox_mixin.js';
import {ComposeboxProxyImpl} from '//resources/cr_components/composebox/composebox_proxy.js';
import {ToolMode} from '//resources/cr_components/composebox/composebox_query.mojom-webui.js';
import type {ContextUploadErrorType, ContextUploadStatus} from '//resources/cr_components/composebox/composebox_query.mojom-webui.js';
import type {ContextualEntrypointAndMenuElement} from '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import type {ComposeboxFileCarouselElement} from '//resources/cr_components/composebox/file_carousel.js';
import type {GlowAnimationState} from '//resources/cr_components/search/constants.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {debounceEnd} from '//resources/js/util.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {TabAttachmentSource} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {AutocompleteResult, PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote, TabInfo} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {UnguessableToken} from '//resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';

import {getCss} from './contextual_tasks_inner_composebox.css.js';
import {getHtml} from './contextual_tasks_inner_composebox.html.js';

// Debounce interval for the ResizeObserver callbacks that fire
// `composebox-resize` and `carousel-resize`.
const RESIZE_EVENT_DEBOUNCE_TIMEOUT_MS = 20;

// Inner-element contract the `contextual-tasks-composebox` wrapper invokes on
// its `#composebox` child.
export interface ContextualTasksInnerComposeboxInterface {
  animationState: GlowAnimationState;
  attachedContext: Map<UnguessableToken, ComposeboxFile>;
  canSubmitFilesAndInput: boolean;
  clearAllInputsWhenSubmittingQuery: boolean;
  disableCaretColorAnimation: boolean;
  disableFallbackGlifAnimation: boolean;
  dropdownNeeded: boolean;
  enableCarouselScrolling: boolean;
  enableFileHint: boolean;
  energyEffectAnimationEnabled: boolean;
  energyEffectEnabled: boolean;
  errorMessage: string;
  fileUploadsComplete: boolean;
  glifAnimationState: GlifAnimationState;
  input: string;
  inputPlaceholderOverride: string;
  isFollowupQuery: boolean;
  isSidePanel: boolean;
  isZeroState: boolean;
  lensButtonDisabled: boolean;
  lensButtonTriggersOverlay: boolean;
  queryZpsOnLoad: boolean;
  searchboxLayoutMode: string;
  showLensButton: boolean;
  showVoiceSearch: boolean;
  readonly updateComplete: Promise<boolean>;

  clearAllInputs(
      querySubmitted: boolean, shouldBlockAutoSuggestedTabs: boolean): void;
  clearInputsForNewThread(): void;
  clearAutocompleteMatches(): void;
  deleteFile(uuidToDelete: UnguessableToken, fromUserAction?: boolean):
      ComposeboxFile|null;
  focusInput(): void;
  getAutomaticActiveTabChipElement(): HTMLElement|null;
  getDropTarget(): HTMLElement;
  getHasAutomaticActiveTabChipToken(): boolean;
  hasFiles(): boolean;
  hasValidQuery(): boolean;
  injectInput(
      title: string, thumbnail: string, fileToken: UnguessableToken,
      supportsUnimodal: boolean, iconName?: string): void;
  queryAutocomplete(clearMatches: boolean): void;
  setInputProgrammatically(
      queryText: string, willSubmitAfterInjection: boolean): void;
  submitQuery(e?: KeyboardEvent|MouseEvent): void;
}

export interface ContextualTasksInnerComposeboxElement {
  $: {
    composeboxInput: ComposeboxInputElement,
    composebox: HTMLElement,
    matches: ComposeboxDropdownElement,
    fileInputs: ComposeboxFileInputsElement,
  };
}

export class
    ContextualTasksInnerComposeboxElement extends ComposeboxEmbedderMixin
(CrLitElement) implements ContextualTasksInnerComposeboxInterface {
  static get is() {
    return 'contextual-tasks-inner-composebox';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      entrypointName: {type: String, reflect: true},
      carouselOnTop_: {type: Boolean},
      disableFallbackGlifAnimation: {type: Boolean},
      enableCarouselScrolling: {type: Boolean},
      enableFileHint: {type: Boolean},
      glifAnimationState: {type: String},
      inputPlaceholderOverride: {type: String},
      isFollowupQuery: {type: Boolean},
      isSidePanel: {type: Boolean},
      isZeroState: {type: Boolean},
      lensButtonDisabled: {
        reflect: true,
        type: Boolean,
      },
      lensButtonTriggersOverlay: {type: Boolean},
      showLensButton: {type: Boolean},
      expanding_: {
        reflect: true,
        type: Boolean,
      },
    };
  }

  // Wrapper-bound properties.
  accessor entrypointName: string = 'ContextualTasks';
  accessor disableFallbackGlifAnimation: boolean = false;
  accessor enableCarouselScrolling: boolean = true;
  accessor enableFileHint: boolean = false;
  accessor glifAnimationState: GlifAnimationState =
      GlifAnimationState.INELIGIBLE;
  accessor inputPlaceholderOverride: string = '';
  accessor isFollowupQuery: boolean = false;
  accessor isSidePanel: boolean = false;
  accessor isZeroState: boolean = true;
  accessor lensButtonDisabled: boolean = false;
  accessor lensButtonTriggersOverlay: boolean = false;
  accessor showLensButton: boolean = true;

  protected accessor carouselOnTop_: boolean = false;
  // Reflected: the wrapper CSS and imported shared composebox.css key
  // [expanding_] rules on it. Contextual Tasks is never collapsible.
  protected accessor expanding_: boolean = true;

  private searchboxCallbackRouter_: SearchboxPageCallbackRouter;
  private pageHandler_: PageHandlerRemote;
  private searchboxHandler_: SearchboxPageHandlerRemote;
  private eventTracker_: EventTracker = new EventTracker();
  private resizeObservers_: ResizeObserver[] = [];
  private carouselResizeObserver_: ResizeObserver|null = null;
  private readonly smartTabSharingSupported_: boolean =
      loadTimeData.getBoolean('composeboxSmartTabSharingSupported');
  private automaticActiveTab_: ComposeboxFile|null = null;
  private pendingAutomaticActiveTabUrl_: string = '';
  private pendingAutomaticActiveTabTitle_: string = '';

  private get webUIOmniboxAskGAboutThisPageEnabled_(): boolean {
    return loadTimeData.valueExists('webUIOmniboxAskGAboutThisPageEnabled') &&
        loadTimeData.getBoolean('webUIOmniboxAskGAboutThisPageEnabled');
  }

  private get contextualTasksUpdatedEntryPointsEnabled_(): boolean {
    return loadTimeData.valueExists(
               'contextualTasksUpdatedEntryPointsEnabled') &&
        loadTimeData.getBoolean('contextualTasksUpdatedEntryPointsEnabled');
  }

  override getPageHandler(): PageHandlerRemote {
    return this.pageHandler_;
  }

  override getSearchboxHandler(): SearchboxPageHandlerRemote {
    return this.searchboxHandler_;
  }

  override getSearchboxCallbackRouter(): SearchboxPageCallbackRouter {
    return this.searchboxCallbackRouter_;
  }

  override getActiveElement(): Element|null {
    return this.shadowRoot?.activeElement || null;
  }

  override getInputElement(): ComposeboxInputElement {
    return this.$.composeboxInput;
  }

  override getDropdownElement(): ComposeboxDropdownElement {
    return this.$.matches;
  }

  override getContextEntrypointElement(): ContextualEntrypointAndMenuElement|
      null {
    return this.shadowRoot?.querySelector<ContextualEntrypointAndMenuElement>(
               '#contextEntrypoint') ||
        null;
  }

  override getLensButtonElement(): HTMLElement|null {
    return this.shadowRoot?.querySelector('#lensIcon') || null;
  }

  constructor() {
    super();
    this.pageHandler_ = ComposeboxProxyImpl.getInstance().handler;
    this.searchboxCallbackRouter_ =
        ComposeboxProxyImpl.getInstance().searchboxCallbackRouter;
    this.searchboxHandler_ = ComposeboxProxyImpl.getInstance().searchboxHandler;
  }

  override connectedCallback() {
    super.connectedCallback();
    this.searchboxListenerIds.push(
        this.getSearchboxCallbackRouter()
            .updateAutoSuggestedTabContext.addListener(
                this.updateAutoSuggestedTabContext_.bind(this)));
    this.focusInput();
    // firstUpdated() runs only once, so restore the observers on reconnect (
    // the shadow DOM persists); the initial setup happens in firstUpdated(),
    // or in updated() for the carousel observer.
    if (this.hasUpdated) {
      this.syncResizeObservers_();
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
    this.tearDownResizeObservers_();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('inputState') && this.inputState) {
      this.dispatchEvent(new CustomEvent('input-state-changed', {
        detail: {inputState: this.inputState},
      }));
    }

    if (changedProperties.has('inputPlaceholderOverride') ||
        changedProperties.has('enableFileHint')) {
      this.updateInputPlaceholder();
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    // Set up after the first render so `this.$.matches` exists; CT is the only
    // embedder that consumes these resize events.
    this.syncResizeObservers_();
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('attachedContext')) {
      this.dispatchEvent(new CustomEvent('on-context-files-changed'));
    }
    if (changedProperties.has('input') || changedProperties.has('result') ||
        changedProperties.has('showDropdown')) {
      // Fires `show-suggestion-activity-link`; the wrapper owns the link UI.
      this.fire(
          'show-suggestion-activity-link',
          this.shouldShowSuggestionActivityLink());
    }
    if (changedProperties.has('canSubmitFilesAndInput')) {
      this.dispatchEvent(new CustomEvent('can-submit-files-and-input-changed', {
        detail: {canSubmitFilesAndInput: this.canSubmitFilesAndInput},
      }));
    }
    if (changedProperties.has('showFileCarousel')) {
      this.syncCarouselResizeObserver_();
    }
  }

  override computeVoiceSearchCoherenceEnabled(): boolean {
    return loadTimeData.getBoolean(
        'voiceSearchCoherenceCobrowsingComposeboxEnabled');
  }

  override onVoiceSearchButtonClick() {
    if (loadTimeData.getBoolean('isSystemVoiceSearchEnabled')) {
      this.fire('composebox-system-voice-search-start');
      this.getPageHandler().startPlatformVoiceRecognition();
      return;
    }
    super.onVoiceSearchButtonClick();
  }

  override onVoiceSearchStarted() {
    this.fire('composebox-voice-search-start');
  }

  override onVoiceSearchQuerySubmitted() {
    this.fire('composebox-voice-search-transcription-success');
  }

  override onVoiceSearchCancel(e: CustomEvent<boolean>) {
    if (e.detail) {
      this.fire('composebox-voice-search-user-canceled');
    }
    super.onVoiceSearchCancel(e);
  }

  override onVoiceSearchError(e: CustomEvent<boolean>) {
    super.onVoiceSearchError(e);
    if (e.detail) {
      this.fire('composebox-voice-search-error-and-canceled');
    } else {
      this.fire('composebox-voice-search-error');
    }
  }

  private setupResizeObservers_() {
    const composeboxResizeObserver = new ResizeObserver(debounceEnd(() => {
      this.fire('composebox-resize', {height: this.offsetHeight});
    }, RESIZE_EVENT_DEBOUNCE_TIMEOUT_MS));
    this.resizeObservers_.push(composeboxResizeObserver);
    composeboxResizeObserver.observe(this);

    const composeboxDropdownResizeObserver =
        new ResizeObserver(debounceEnd(() => {
          this.fire(
              'composebox-resize',
              {dropdownHeight: this.$.matches.offsetHeight});
        }, RESIZE_EVENT_DEBOUNCE_TIMEOUT_MS));
    this.resizeObservers_.push(composeboxDropdownResizeObserver);
    composeboxDropdownResizeObserver.observe(this.$.matches);
  }

  private tearDownResizeObservers_() {
    for (const observer of this.resizeObservers_) {
      observer.disconnect();
    }
    this.resizeObservers_ = [];
    this.tearDownCarouselResizeObserver_();
  }

  private syncResizeObservers_() {
    this.tearDownResizeObservers_();
    if (!this.isConnected) {
      return;
    }
    this.setupResizeObservers_();
    this.syncCarouselResizeObserver_();
  }

  private tearDownCarouselResizeObserver_() {
    this.carouselResizeObserver_?.disconnect();
    this.carouselResizeObserver_ = null;
  }

  private syncCarouselResizeObserver_() {
    this.tearDownCarouselResizeObserver_();
    const carousel =
        this.shadowRoot?.querySelector<ComposeboxFileCarouselElement>(
            '#carousel');
    if (!this.isConnected || !carousel) {
      return;
    }
    const observer = new ResizeObserver(debounceEnd(() => {
      if (this.carouselResizeObserver_ !== observer) {
        return;
      }
      this.fire('carousel-resize', {height: carousel.clientHeight});
    }, RESIZE_EVENT_DEBOUNCE_TIMEOUT_MS));
    this.carouselResizeObserver_ = observer;
    observer.observe(carousel);
  }

  override onAutocompleteResultChanged(result: AutocompleteResult) {
    // Reuse the mixin's dropdown/selection logic, but notify the wrapper via
    // `result-changed` only for accepted results.
    const isValidResult =
        !this.submitting && result.queryId === this.activeQueryId;
    super.onAutocompleteResultChanged(result);
    if (isValidResult) {
      this.fire('result-changed', result);
    }
  }

  override onSmartTabSharingActiveChanged(e: CustomEvent<{active: boolean}>) {
    if (!this.smartTabSharingSupported_) {
      return;
    }
    super.onSmartTabSharingActiveChanged(e);
  }

  override onSmartTabSharingDeactivated() {
    super.onSmartTabSharingDeactivated();
    if (this.automaticActiveTab_?.tabId) {
      this.addedTabsIds = new Map([[
        this.automaticActiveTab_.tabId,
        this.automaticActiveTab_.uuid,
      ]]);
    }
  }

  override clearContextForSmartTabSharingActive() {
    this.clearManualTabs(this.automaticActiveTab_?.uuid);
    if (this.automaticActiveTab_) {
      const uuid = this.automaticActiveTab_.uuid;
      this.automaticActiveTab_ = null;
      this.pendingAutomaticActiveTabUrl_ = '';
      this.pendingAutomaticActiveTabTitle_ = '';
      this.deleteFile(uuid, /*fromUserAction=*/ false);
    }
  }

  private async updateAutoSuggestedTabContext_(
      tab: TabInfo|null, invocationSource: string|null) {
    if (this.smartTabSharingSupported_ && this.smartTabSharingActive) {
      if (this.automaticActiveTab_) {
        this.deleteFile(this.automaticActiveTab_.uuid);
        this.automaticActiveTab_ = null;
      }
      return;
    }
    // AutoSuggestedTabContext is routed differently for Ask Google entry points
    // (except homework action chip) when opening a side panel to cobrowse.
    const isUpdatedEntryPoint =
        this.contextualTasksUpdatedEntryPointsEnabled_ &&
        (invocationSource === 'ContentAreaContextMenuPageAskGoogle' ||
         invocationSource === 'AppMenuAskGoogle');
    const isOmniboxAskG = this.webUIOmniboxAskGAboutThisPageEnabled_ &&
        invocationSource === 'OmniboxPageAction';
    const askGAndPageAction =
        (isOmniboxAskG || isUpdatedEntryPoint) && this.isSidePanel;

    // We should delete the automatic active tab if it is different from the
    // current tab when webUIOmniboxAskGAboutThisPageEnabled_ is true. Make sure
    // to keep the existing tab if we are returning from another tab.
    const hasTabMismatch = !!this.automaticActiveTab_ && !!tab &&
        this.automaticActiveTab_.url !== tab.url;
    const shouldDeleteAutomaticActiveTab = askGAndPageAction ?
        hasTabMismatch :
        this.automaticActiveTab_ && (!tab || hasTabMismatch);

    if (shouldDeleteAutomaticActiveTab) {
      this.deleteFile(this.automaticActiveTab_!.uuid);
      this.automaticActiveTab_ = null;
      this.pendingAutomaticActiveTabUrl_ = '';
      this.pendingAutomaticActiveTabTitle_ = '';

      // TODO(crbug.com/482150500): Correctly query for url based suggestions
      // when delayed tab is present. Right now, while url-based suggestions are
      // not set-up, clear the autocomplete matches.
      if (!askGAndPageAction && !tab) {
        this.queryAutocomplete(/* clearMatches= */ true);
      }
      return;
    }

    if (!tab) {
      this.pendingAutomaticActiveTabUrl_ = '';
      this.pendingAutomaticActiveTabTitle_ = '';
      return;
    }

    // Prevent re-suggesting tabs that are already restored in the conversation
    // thread to avoid displaying duplicate tab coins.
    if (this.contextManagementInComposeboxEnabled &&
        this.aimThreadRestoredTabs.some(t => {
          return (tab.tabId && t.tabId === tab.tabId) ||
              (!!tab.url && t.url === tab.url);
        })) {
      return;
    }

    if (tab) {
      // Ignore the `TabInfo` update if there is a matching
      // `automaticActiveTab_`, unless the title has changed.
      if (this.automaticActiveTab_ &&
          tab.url === this.automaticActiveTab_.url &&
          tab.tabId === this.automaticActiveTab_.tabId) {
        if (this.automaticActiveTab_.name !== tab.title) {
          const updatedFile = new ComposeboxFile(
              this.automaticActiveTab_.uuid, tab.title,
              this.automaticActiveTab_.type, this.automaticActiveTab_.inputType,
              this.automaticActiveTab_);
          this.automaticActiveTab_ = updatedFile;
          const fileMap = new Map(this.attachedContext);
          fileMap.set(updatedFile.uuid, updatedFile);
          this.attachedContext = fileMap;
        }
        return;
      }

      // If an autochip is currently being uploaded but carousel attachment has
      // not been created yet, allow updates to its title. Absence of this
      // url means that there is no currently no auto active tab uploading.
      // If the url is the same, this is an update for the same tab so just
      // allow updates to the uploading tab's title from this update,
      // but do not upload it again.
      if (this.pendingAutomaticActiveTabUrl_ === tab.url) {
        this.pendingAutomaticActiveTabTitle_ = tab.title;
        return;
      }
      // Otherwise, prepare to replace the auto chip:
      this.pendingAutomaticActiveTabUrl_ = tab.url;
      this.pendingAutomaticActiveTabTitle_ = tab.title;

      // Do not reset above pending states in this async callback since
      // later requests make any older async callback updates irrelevant.
      // Add the `TabInfo` as `ComposeboxFile` in carousel.
      const attachment = await this.addAutoActiveTabContext_({
        tabId: tab.tabId,
        title: tab.title,
        url: tab.url,
        delayUpload: !askGAndPageAction,
        origin: TabAttachmentSource.kAutoActive,
      } as TabUpload);

      if (!askGAndPageAction || !attachment) {
        this.clearAutocompleteMatches();
      }
    }
  }

  private async addAutoActiveTabContext_(tabUpload: TabUpload):
      Promise<ComposeboxFile|null> {
    const attachment =
        await this.addTabContextHandleCallback(tabUpload, (attachment) => {
          // Do not reset pending active tab to avoid overwriting
          // synchronous "pending statuses" that are queued (since this
          // function is asynchronous and can run much later).
          this.automaticActiveTab_ =
              Object.assign(attachment, {uuid: attachment.uuid});
        });

    if (!attachment) {
      return null;
    }
    // Adding a tab is asynchronous. For auto active tabs, a title update
    // might be received after the upload process has been started. In order
    // to prevent adding duplicate chips from this update, simply update the
    // title of the initial upload instead based on whatever the latest
    // title update received is.
    if (this.automaticActiveTab_ &&
        this.automaticActiveTab_.name !==
            this.pendingAutomaticActiveTabTitle_) {
      const updatedFile = new ComposeboxFile(
          this.automaticActiveTab_.uuid, this.pendingAutomaticActiveTabTitle_,
          this.automaticActiveTab_.type, this.automaticActiveTab_.inputType,
          this.automaticActiveTab_);
      this.automaticActiveTab_ = updatedFile;
      const fileMap = new Map(this.attachedContext);
      fileMap.set(updatedFile.uuid, updatedFile);
      this.attachedContext = fileMap;
    }
    return attachment;
  }

  override deleteFileContext(
      uuidToDelete: UnguessableToken, fromUserAction?: boolean) {
    this.attachedContext = new Map([...this.attachedContext.entries()].filter(
        ([uuid, _]) => uuid !== uuidToDelete));
    const fromAutoSuggestedChip =
        uuidToDelete === this.automaticActiveTab_?.uuid &&
        (fromUserAction === true);
    this.getSearchboxHandler().deleteContext(
        uuidToDelete, fromAutoSuggestedChip);
  }

  override onContextualInputStatusChanged(
      token: UnguessableToken, status: ContextUploadStatus,
      errorType: ContextUploadErrorType|null) {
    super.onContextualInputStatusChanged(token, status, errorType);
    // The browser can drop the automatic active tab's context on its own, e.g.
    // when the task changes. Forget the chip so that the same tab can be
    // suggested and attached again.
    if (this.automaticActiveTab_ &&
        !this.attachedContext.has(this.automaticActiveTab_.uuid)) {
      this.automaticActiveTab_ = null;
      this.pendingAutomaticActiveTabUrl_ = '';
      this.pendingAutomaticActiveTabTitle_ = '';
    }
  }

  override deleteFile(uuidToDelete: UnguessableToken, fromUserAction?: boolean):
      ComposeboxFile|null {
    const fromAutoSuggestedChip =
        uuidToDelete === this.automaticActiveTab_?.uuid &&
        (fromUserAction === true);
    const file = super.deleteFile(uuidToDelete, fromUserAction);

    if (!file) {
      return null;
    }

    if (fromAutoSuggestedChip) {
      // TODO(crbug.com/492797638): Consider folding this into the
      // `InputStateDeletion` metric.
      const metricName = 'ContextualSearch.UserAction.DeleteAutoSuggestedTab.' +
          this.composeboxSource;
      recordUserAction(metricName);
      recordBoolean(metricName, true);
      this.automaticActiveTab_ = null;
      this.pendingAutomaticActiveTabUrl_ = '';
      this.pendingAutomaticActiveTabTitle_ = '';
    }
    // We should not be querying autocomplete in the presence of a tab
    // with delayed upload until URL suggestions are implemented.
    // `deleteContext_` gets called before the active tab chip token is cleared,
    // therefore, check if we're removing this chip to see if the delayed tab
    // is getting removed.
    if (fromAutoSuggestedChip || !this.getHasAutomaticActiveTabChipToken()) {
      this.queryAutocomplete(/* clearMatches= */ true);
    } else {
      // TODO(crbug.com/482150500): Have URL-suggestions for tabs with delayed
      // uploads.
      this.clearAutocompleteMatches();
    }
    return file;
  }

  clearInputsForNewThread() {
    this.clearInput();
    this.getInputElement().resetHeight();
    this.resetModes();
    this.resetSmartComposeStats();

    // Delete all manually added files/tabs, keeping the auto-suggested tab.
    const fileMap = new Map(this.files);
    for (const [uuid, file] of fileMap.entries()) {
      if (!this.automaticActiveTab_ ||
          file.uuid !== this.automaticActiveTab_.uuid) {
        this.deleteFile(uuid, /*fromUserAction=*/ false);
      }
    }

    // Restored tabs are the tabs submitted in the previous thread. A new
    // thread starts with no submitted context, so drop them regardless of
    // `shouldResetRestoredTabs()`.
    const hadRestoredTabs = this.aimThreadRestoredTabs.length > 0;
    this.resetRestoredTabs();
    if (hadRestoredTabs &&
        this.tabSuggestionsState === TabSuggestionsState.LOADED) {
      // Restored tabs are merged into (and deduped against) the tab
      // suggestions, so recompute them without the stale entries.
      this.refreshTabSuggestions(/*forceRefresh=*/ true);
    }
  }

  override clearAllInputs(
      querySubmitted: boolean, shouldBlockAutoSuggestedTabs: boolean) {
    // Reset side-panel specific suggested tab context URL/Title pointers
    this.automaticActiveTab_ = null;
    this.pendingAutomaticActiveTabUrl_ = '';
    this.pendingAutomaticActiveTabTitle_ = '';
    super.clearAllInputs(querySubmitted, shouldBlockAutoSuggestedTabs);
  }

  protected onComposeboxFocusin_(e: FocusEvent) {
    // Exit early if the focus is still within the composebox.
    if (this.$.composebox.contains(e.relatedTarget as Node)) {
      return;
    }
    this.pageHandler_.focusChanged(true);
    this.fire('composebox-focus-in');
  }

  protected onComposeboxFocusout_(e: FocusEvent) {
    // Exit early if the focus is still within the composebox.
    if (this.$.composebox.contains(e.relatedTarget as Node)) {
      return;
    }
    this.pageHandler_.focusChanged(false);
    this.fire('composebox-focus-out');
  }

  protected onLensClick_() {
    if (this.lensButtonTriggersOverlay) {
      this.pageHandler_.handleLensButtonClick();
    } else {
      this.pageHandler_.handleFileUpload(/*is_image=*/ true);
    }
  }

  protected onLensIconMousedown_(e: MouseEvent) {
    // Capture the mousedown so clicking the Lens icon does not focus (and
    // expand) the composebox.
    e.preventDefault();
  }

  override updateInputPlaceholder() {
    if (this.inputPlaceholderOverride) {
      this.inputPlaceholder = this.inputPlaceholderOverride;
      return;
    }

    // The file hint should only be shown when there is context that was
    // deliberately added by the user (i.e. not the automatic active tab).
    const isOnlyAutoTab =
        this.attachedContext.size === 1 && !!this.automaticActiveTab_;
    const shouldUseFileHint = this.enableFileHint && this.hasFiles() &&
        !isOnlyAutoTab && this.inputState?.activeTool === ToolMode.kUnspecified;
    if (shouldUseFileHint) {
      if (this.attachedContext.size > 1) {
        this.inputPlaceholder = this.i18n('composeboxHintTextAskAboutThese');
        return;
      }
      const file = this.attachedContext.values().next().value!;
      if (file.type === 'tab') {
        this.inputPlaceholder = this.i18n('composeboxHintTextAskAboutThisTab');
        return;
      } else if (file.type.includes('image')) {
        this.inputPlaceholder =
            this.i18n('composeboxHintTextAskAboutThisImage');
        return;
      } else if (file.type === 'pdf' || file.type === 'application/pdf') {
        this.inputPlaceholder = this.i18n('composeboxHintTextAskAboutThisDoc');
        return;
      }
    }

    super.updateInputPlaceholder();
  }

  override hasValidQuery(): boolean {
    // TODO(crbug.com/485648942): Update to drive Deep Search behavior from the
    // PEC API's ToolSubstateConfig.
    // Allow an empty query for Deep Search follow-ups; super handles files,
    // selected matches, and non-empty text.
    return super.hasValidQuery() ||
        (this.inputState?.activeTool === ToolMode.kDeepSearch &&
         this.isFollowupQuery);
  }

  override shouldShowDivider(): boolean {
    // Retain the divider when only tab favicons are present.
    const hasNonTabFiles =
        Array.from(this.attachedContext.values()).some(f => !f.url);
    if (this.hasTabs() && !hasNonTabFiles) {
      return this.showDropdown;
    }
    return super.shouldShowDivider();
  }

  override shouldDisableFileInputs(): boolean {
    // Contextual Tasks never uploads through the hidden file inputs; uploads
    // go through the browser handler (Lens, drag/drop, paste).
    return true;
  }

  getAutomaticActiveTabChipElement(): HTMLElement|null {
    if (!this.automaticActiveTab_) {
      return null;
    }
    const carousel =
        this.shadowRoot?.querySelector<ComposeboxFileCarouselElement>(
            '#carousel');
    if (!carousel) {
      return null;
    }

    return carousel.getThumbnailElementByUuid(this.automaticActiveTab_.uuid);
  }

  getHasAutomaticActiveTabChipToken(): boolean {
    return this.automaticActiveTab_ !== null;
  }

  injectInput(
      title: string, thumbnail: string, fileToken: UnguessableToken,
      supportsUnimodal: boolean, iconName?: string): void {
    const attachment = ComposeboxFile.createFromInjectedInput(
        fileToken, thumbnail, title, iconName ?? null);
    attachment.supportsUnimodal = supportsUnimodal;

    this.onFileContextAdded(attachment);
  }

  setInputProgrammatically(
      queryText: string, willSubmitAfterInjection: boolean): void {
    this.input = queryText;

    if (!willSubmitAfterInjection) {
      // If not submitting immediately, suggestions for the new input might be
      // desired.
      this.queryAutocomplete(/*clearMatches=*/ true);
      return;
    }

    // Stop any in-flight autocomplete queries to prevent unnecessary backend
    // work for a query that is about to be submitted.
    this.getSearchboxHandler().stopAutocomplete(/*clearResult=*/ true);

    this.lastQueriedInput = '';

    // Hide the dropdown and drop any stale matches. This also resets
    // `activeQueryId` to -1, so autocomplete results that still arrive for
    // earlier queries are rejected by the query-ID guard in
    // `onAutocompleteResultChanged`.
    this.clearAutocompleteMatches();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'contextual-tasks-inner-composebox': ContextualTasksInnerComposeboxElement;
  }
}

customElements.define(
    ContextualTasksInnerComposeboxElement.is,
    ContextualTasksInnerComposeboxElement);
