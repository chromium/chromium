// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './cursor_tooltip.js';
import './initial_gradient.js';
import './selection_overlay.js';
import '/lens/shared/searchbox_ghost_loader.js';
import '/lens/shared/searchbox/lens_searchbox.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/cr_toast/cr_toast.js';
import '//resources/cr_elements/icons.html.js';

import type {CrButtonElement} from '//resources/cr_elements/cr_button/cr_button.js';
import type {CrIconButtonElement} from '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import type {CrToastElement} from '//resources/cr_elements/cr_toast/cr_toast.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {assert} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {LensSearchboxElement} from '/lens/shared/searchbox/lens_searchbox.js';
import type {SearchboxGhostLoaderElement} from '/lens/shared/searchbox_ghost_loader.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import type {CursorTooltipData, CursorTooltipElement} from './cursor_tooltip.js';
import {CursorTooltipType} from './cursor_tooltip.js';
import type {InitialGradientElement} from './initial_gradient.js';
import type {BrowserProxy} from './lens.mojom-webui.js';
import {UserAction} from './lens.mojom-webui.js';
import {getCss} from './lens_overlay_app.css.js';
import {getHtml} from './lens_overlay_app.html.js';
import {recordLensOverlayInteraction, recordTimeToWebUIReady} from './metrics_utils.js';
import {PageContentType} from './page_content_type.mojom-webui.js';
import {PerformanceTracker} from './performance_tracker.js';
import {handleEscapeSearchbox} from './searchbox_utils.js';
import type {SelectionOverlayElement} from './selection_overlay.js';
import {focusShimmerOnRegion, ShimmerControlRequester, unfocusShimmer} from './selection_utils.js';

export let INVOCATION_SOURCE: string = 'Unknown';

export interface LensOverlayAppElement {
  $: {
    askAboutThisPageButton: CrButtonElement,
    backgroundScrim: HTMLElement,
    closeButton: CrIconButtonElement,
    cursorTooltip: CursorTooltipElement,
    initialGradient: InitialGradientElement,
    moreOptions: HTMLElement,
    moreOptionsButton: CrIconButtonElement,
    moreOptionsMenu: HTMLElement,
    searchbox: LensSearchboxElement,
    searchboxContainer: HTMLElement,
    searchboxGhostLoader: SearchboxGhostLoaderElement,
    selectionOverlay: SelectionOverlayElement,
    toast: CrToastElement,
  };
}

const LensOverlayAppElementBase = I18nMixinLit(CrLitElement);

export class LensOverlayAppElement extends LensOverlayAppElementBase {
  static get is() {
    return 'lens-overlay-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      autocompleteRequestStarted: {type: Boolean},
      enableCsbMotionTweaks: {
        type: Boolean,
        reflect: true,
      },
      forceHideSearchBox: {type: Boolean},
      isImageRendered: {
        type: Boolean,
        reflect: true,
      },
      initialFlashAnimationHasEnded: {
        type: Boolean,
        reflect: true,
      },
      sidePanelOpened: {
        type: Boolean,
        reflect: true,
      },
      searchBoxHidden: {
        type: Boolean,
        reflect: true,
      },
      privacyNoticeHidden: {
        type: Boolean,
        reflect: true,
      },
      isClosing: {
        type: Boolean,
        reflect: true,
      },
      moreOptionsMenuVisible: {
        type: Boolean,
        reflect: true,
      },
      isPointerDown: {type: Boolean},
      shouldFadeOutButtons: {
        type: Boolean,
        reflect: true,
      },
      isLensOverlayContextualSearchboxVisible: {
        type: Boolean,
        reflect: true,
      },
      isSearchboxFocused: {
        type: Boolean,
        reflect: true,
      },
      suppressGhostLoader: {type: Boolean},
      showGhostLoader: {
        type: Boolean,
        reflect: true,
      },
      pageContentType: {type: Number},
      showErrorState: {type: Boolean},
      toastMessage: {type: String},
      enableCloseButtonTweaks: {
        type: Boolean,
        reflect: true,
      },
      enableVisualSelectionUpdates: {
        type: Boolean,
        reflect: true,
      },
      searchboxSuggestionCount: {type: Number},
      canAnimateInCloseButton: {
        type: Boolean,
        reflect: true,
      },
      overlayReshowInProgress: {
        type: Boolean,
        reflect: true,
      },
      isPrivacyNoticeVisible: {type: Boolean},
      hasPermissionsForSession: {type: Boolean},
      showAskAboutThisPageButton: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  // Whether the user is currently focused into the searchbox.
  accessor isSearchboxFocused: boolean = false;
  // Whether to purposely suppress the ghost loader. Done when escaping from
  // the searchbox when there's text (this doesn't create a zero suggset
  // request).
  accessor suppressGhostLoader: boolean = false;
  // Whether the ghost loader should show its error state.
  protected accessor showErrorState: boolean = false;
  // Whether the image has finished rendering.
  protected accessor isImageRendered: boolean = false;
  // Whether more options menu should be shown.
  protected accessor moreOptionsMenuVisible: boolean = false;
  protected accessor toastMessage: string = '';
  protected accessor enableCloseButtonTweaks: boolean =
      loadTimeData.getBoolean('enableCloseButtonTweaks');
  protected accessor enableVisualSelectionUpdates: boolean =
      loadTimeData.getBoolean('enableVisualSelectionUpdates');
  // The number of suggestions currently being shown to the user.
  protected accessor searchboxSuggestionCount: number = 0;
  // What the current page content type is.
  protected accessor pageContentType: PageContentType =
      PageContentType.kUnknown;
  // Whether to show the privacy notice.
  protected accessor isPrivacyNoticeVisible: boolean =
      loadTimeData.getBoolean('enablePrivacyNotice');
  // Whether the "Ask about this page" button should be shown.
  protected accessor showAskAboutThisPageButton: boolean =
      loadTimeData.getBoolean('showAskAboutThisPageButton');
  // Whether CSB motion tweaks are enabled via feature flag.
  private accessor enableCsbMotionTweaks: boolean =
      loadTimeData.getBoolean('enableCsbMotionTweaks');
  // Whether this is an in flight request to autocomplete.
  private accessor autocompleteRequestStarted: boolean = false;
  // Whether the initial flash animation has ended on the selection overlay.
  private accessor initialFlashAnimationHasEnded: boolean = false;
  // Whether the side panel has been opened.
  private accessor sidePanelOpened: boolean =
      loadTimeData.getBoolean('isSidePanelOpen');
  // Whether the search box should be hidden.
  private accessor searchBoxHidden: boolean = false;
  // Whether the privacy notice should be hidden.
  private accessor privacyNoticeHidden: boolean = false;
  // Whether the search box should be forced to hide. Used to prevent the search
  // box from showing when we know the side panel will be opened.
  private accessor forceHideSearchBox: boolean = false;
  // Whether the overlay is being shut down.
  private accessor isClosing: boolean = false;
  // Whether the user is pressing down on the selection overlay. Updated in
  // response to events dispatched from the selection overlay.
  private accessor isPointerDown: boolean = false;
  // Whether the button containers should be faded out.
  private accessor shouldFadeOutButtons: boolean = false;
  // Whether the contextual searchbox is visible to the user.
  private accessor isLensOverlayContextualSearchboxVisible: boolean = false;
  // Whether the close button can animate in. This is used in the new CSB
  // animation to ensure the close button animates in with the searchbox. Cannot
  // rely solely on isLensOverlayContextualSearchboxVisible because that might
  // never become true, which would prevent the close button from animating in.
  private accessor canAnimateInCloseButton: boolean = false;
  // Whether to show the ghost loader.
  private accessor showGhostLoader: boolean = false;
  // Whether the overlay is currently being reshown.
  private accessor overlayReshowInProgress: boolean = false;
  // Whether permissions have been granted for this session, either temporarily
  // following a user interaction, or permanently following the user accepting
  // the privacy notice.
  private accessor hasPermissionsForSession: boolean =
      loadTimeData.getBoolean('hasPermissionsForSession');

  // Whether the contextual searchbox feature is enabled.
  private readonly isLensOverlayContextualSearchboxEnabled: boolean =
      loadTimeData.getBoolean('enableOverlayContextualSearchbox');
  // Whether the border glow is enabled via feature flag.
  private readonly enableBorderGlow: boolean =
      loadTimeData.getBoolean('enableBorderGlow');
  // Whether the contextual searchbox should be auto-focused when the overlay is
  // first opened.
  private autoFocusSearchbox: boolean =
      loadTimeData.getBoolean('autoFocusSearchbox') &&
      !loadTimeData.getBoolean('enablePrivacyNotice');
  // Whether the ghost loader is enabled via feature flag.
  private readonly enableGhostLoader: boolean =
      loadTimeData.getBoolean('enableGhostLoader');

  // The performance tracker used to log performance metrics for the overlay.
  private performanceTracker: PerformanceTracker = new PerformanceTracker();

  // Whether the overlay has received notice that the handshake with the Lens
  // backend has completed. The handshake is required to send suggest requests.
  private isBackendHandshakeComplete = false;
  // Whether to trigger the autocomplete request when suggest inputs are ready.
  private triggerSuggestOnInputReady =
      loadTimeData.getBoolean('enablePrivacyNotice');

  private eventTracker_: EventTracker = new EventTracker();

  private browserProxy: BrowserProxy = BrowserProxyImpl.getInstance();
  private listenerIds: number[] = [];
  private invocationTime: number = loadTimeData.getValue('invocationTime');

  private searchboxBoundingClientRectObserver: ResizeObserver =
      new ResizeObserver(this.onSearchboxBoundsChanged.bind(this));
  private resizeObserver: ResizeObserver =
      new ResizeObserver(this.handleResize.bind(this));

  // The ID returned by requestAnimationFrame for the updateCursorPosition
  // function.
  private updateCursorPositionRequestId?: number;

  // The ID returned by requestAnimationFrame for the handleResize
  // function.
  private handleResizeRequestId?: number;

  constructor() {
    super();

    this.browserProxy.handler.getOverlayInvocationSource().then(
        ({invocationSource}) => {
          INVOCATION_SOURCE = invocationSource;
        });
  }

  override connectedCallback() {
    super.connectedCallback();
    this.resizeObserver.observe(document.body);

    const callbackRouter = this.browserProxy.callbackRouter;
    this.listenerIds = [
      callbackRouter.shouldShowContextualSearchBox.addListener(
          this.shouldShowContextualSearchBox.bind(this)),
      callbackRouter.notifyHandshakeComplete.addListener(
          this.onBackendHandshakeComplete.bind(this)),
      callbackRouter.notifyResultsPanelOpened.addListener(
          this.onNotifyResultsPanelOpened.bind(this)),
      callbackRouter.notifyOverlayClosing.addListener(() => {
        this.isClosing = true;
        this.moreOptionsMenuVisible = false;
        this.performanceTracker.endSession();
      }),
      callbackRouter.onOverlayReshown.addListener(() => {
        this.isClosing = false;
        this.moreOptionsMenuVisible = false;
        this.sidePanelOpened = true;
        this.overlayReshowInProgress = true;
        this.hasPermissionsForSession = true;
        this.performanceTracker.reset();
        this.performanceTracker.startSession();
        this.updatePrivacyNoticePosition(window.innerWidth, window.innerHeight);
      }),
      callbackRouter.suppressGhostLoader.addListener(
          this.suppressGhostLoader_.bind(this)),
      callbackRouter.pageContentTypeChanged.addListener(
          this.onPageContentTypeChanged.bind(this)),
    ];
    this.eventTracker_.add(
        document, 'set-cursor-tooltip', (e: CustomEvent<CursorTooltipData>) => {
          this.$.cursorTooltip.setTooltip(e.detail.tooltipType);
        });
    this.eventTracker_.add(document, 'text-copied', () => {
      this.showToast(this.i18n('copyToastMessage'));
    });
    this.eventTracker_.add(document, 'copied-as-image', () => {
      this.showToast(this.i18n('copyAsImageToastMessage'));
    });
    this.eventTracker_.add(
        document, 'query-autocomplete',
        this.handleQueryAutocomplete.bind(this));
    this.eventTracker_.add(
        document, 'pointermove', this.updateCursorPosition.bind(this));

    this.performanceTracker.startSession();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.resizeObserver.unobserve(document.body);
    this.listenerIds.forEach(
        id => assert(this.browserProxy.callbackRouter.removeListener(id)));
    this.listenerIds = [];
    this.eventTracker_.removeAll();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('sidePanelOpened') ||
        changedPrivateProperties.has('forceHideSearchBox')) {
      this.searchBoxHidden = this.sidePanelOpened || this.forceHideSearchBox;
    }

    if (changedPrivateProperties.has('forceHideSearchBox')) {
      this.privacyNoticeHidden = this.forceHideSearchBox;
    }

    if (changedPrivateProperties.has('isPointerDown')) {
      this.shouldFadeOutButtons = this.isPointerDown;
    }

    if (changedProperties.has('isSearchboxFocused') ||
        changedPrivateProperties.has('autocompleteRequestStarted') ||
        changedPrivateProperties.has('showErrorState') ||
        changedProperties.has('suppressGhostLoader') ||
        changedPrivateProperties.has('hasPermissionsForSession')) {
      this.showGhostLoader = this.computeShowGhostLoader();
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    recordTimeToWebUIReady(Date.now() - this.invocationTime);
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('showErrorState') ||
        changedPrivateProperties.has('showGhostLoader') ||
        changedPrivateProperties.has('pageContentType')) {
      this.$.searchbox.searchboxAriaDescription =
          this.showGhostLoader ? this.$.searchboxGhostLoader.getText() : '';
    }
  }

  protected onPointerenter() {
    this.$.cursorTooltip.markPointerEnteredContentArea();
  }

  protected onPointerleave() {
    this.$.cursorTooltip.markPointerLeftContentArea();
  }

  protected onBackgroundScrimPointerenter() {
    this.$.cursorTooltip.setTooltip(CursorTooltipType.LIVE_PAGE);
    this.$.cursorTooltip.unhideTooltip();
  }

  protected onBackgroundScrimPointerleave() {
    this.$.cursorTooltip.hideTooltip();
  }

  protected onSelectionOverlayPointerenter() {
    this.$.cursorTooltip.unhideTooltip();
  }

  protected onSelectionOverlayPointerleave() {
    this.$.cursorTooltip.hideTooltip();
  }

  protected onOnFinishReshowOverlay() {
    if (!this.overlayReshowInProgress) {
      return;
    }

    this.overlayReshowInProgress = false;
    this.browserProxy.handler.finishReshowOverlay();
  }

  protected onSearchboxMousedown() {
    this.suppressGhostLoader = false;
  }

  protected onShowErrorStateChanged(e: CustomEvent<{value: boolean}>) {
    this.showErrorState = e.detail.value;
  }

  protected onSearchboxFocusin() {
    this.isPrivacyNoticeVisible = false;
    this.suppressGhostLoader = false;
    this.isSearchboxFocused = true;
    this.triggerSearchboxSuggestions();

    this.focusShimmerOnSearchbox();

    // Setup a listener on the suggestions container to change the shimmer when
    // the searchbox changes sizes or the selection overlay changes size.
    this.searchboxBoundingClientRectObserver.observe(
        this.$.searchbox.getDropdownElement());
    this.searchboxBoundingClientRectObserver.observe(this.$.selectionOverlay);
  }

  // Called when the searchbox requests autocomplete suggestions.
  private handleQueryAutocomplete(e: CustomEvent<{inputValue: string}>) {
    // A request is only started for zero suggest, which is when the input value
    // is empty.
    this.autocompleteRequestStarted = !e.detail.inputValue;

    if (this.autocompleteRequestStarted && !window.navigator.onLine) {
      // If the user doesn't have an internet connection, the suggest request
      // will fail, so immediately show the error state.
      this.showErrorState = true;
      return;
    }

    this.showErrorState = false;
  }

  private onSearchboxBoundsChanged() {
    this.focusShimmerOnSearchbox();

    this.searchboxSuggestionCount =
        this.$.searchbox.getDropdownElement().selectableMatchElements.length;
  }

  private focusShimmerOnSearchbox() {
    const suggestionsContainer = this.$.searchbox.getDropdownElement();
    const areSuggestionsShowing =
        suggestionsContainer.offsetWidth * suggestionsContainer.offsetHeight >
        0;
    // If no suggestions are showing, default to the ghost loader size. If ghost
    // loader is not showing, default to the searchbox bounds.
    const newSearchboxWidth = areSuggestionsShowing ?
        suggestionsContainer.offsetWidth :
        (this.$.searchboxGhostLoader.offsetWidth > 0 ?
             this.$.searchboxGhostLoader.offsetWidth :
             this.$.searchbox.offsetWidth);
    const newSearchboxHeight = areSuggestionsShowing ?
        suggestionsContainer.offsetHeight :
        (this.$.searchboxGhostLoader.offsetHeight > 0 ?
             this.$.searchboxGhostLoader.offsetHeight :
             this.$.searchbox.offsetHeight);

    // Get the top and left position of the searchbox relative to the selection
    // overlay.
    const selectionOverlayRect = this.$.selectionOverlay.getBoundingRect();
    const newTop =
        this.$.searchboxContainer.offsetTop - selectionOverlayRect.top;
    const newLeft =
        this.$.searchboxContainer.offsetLeft - selectionOverlayRect.left;

    focusShimmerOnRegion(
        this, newTop / selectionOverlayRect.height,
        newLeft / selectionOverlayRect.width,
        newSearchboxWidth / selectionOverlayRect.width,
        newSearchboxHeight / selectionOverlayRect.height,
        ShimmerControlRequester.SEARCHBOX);
  }

  protected onSearchboxFocusout(event: FocusEvent) {
    // Ignore the blurred event if focus left one child element to enter another
    // child element.
    if (event.relatedTarget instanceof Node &&
        this.$.searchboxContainer.contains(event.relatedTarget)) {
      // TODO(380467089): This workaround wouldn't be needed if the ghost loader
      // was part of the searchbox element. Remove this workaround once they are
      // combined.
      return;
    }
    this.isSearchboxFocused = false;
    this.autocompleteRequestStarted = false;
    this.showErrorState = false;

    // Unfocus the shimmer.
    unfocusShimmer(this, ShimmerControlRequester.SEARCHBOX);

    // Disconnect the ResizeObserver.
    this.searchboxBoundingClientRectObserver.disconnect();
  }

  protected onEscapeSearchbox(
      e: CustomEvent<{event: {preventDefault(): void}, emptyInput: boolean}>) {
    handleEscapeSearchbox(this, this.$.searchbox, e);
  }

  protected onAskAboutThisPageClick() {
    recordLensOverlayInteraction(
        INVOCATION_SOURCE, UserAction.kAskAboutThisPage);
    this.browserProxy.handler.askAboutThisPageRequestedByOverlay();
  }

  protected onBackgroundScrimClick() {
    this.browserProxy.handler.closeRequestedByOverlayBackgroundClick();
  }

  protected onCloseButtonClick() {
    this.browserProxy.handler.closeRequestedByOverlayCloseButton();
  }

  protected onFeedbackClick(event: MouseEvent|KeyboardEvent) {
    if (event instanceof KeyboardEvent &&
        !(event.key === 'Enter' || event.key === ' ')) {
      return;
    }
    this.browserProxy.handler.feedbackRequestedByOverlay();
    this.moreOptionsMenuVisible = false;
    recordLensOverlayInteraction(INVOCATION_SOURCE, UserAction.kSendFeedback);
  }

  protected onFeedbackKeydown(event: KeyboardEvent) {
    this.onFeedbackClick(event);
  }

  protected onLearnMoreClick(event: MouseEvent|KeyboardEvent) {
    if (event instanceof KeyboardEvent &&
        !(event.key === 'Enter' || event.key === ' ')) {
      return;
    }
    this.browserProxy.handler.infoRequestedByOverlay({
      middleButton: (event as MouseEvent).button === 1,
      altKey: event.altKey,
      ctrlKey: event.ctrlKey,
      metaKey: event.metaKey,
      shiftKey: event.shiftKey,
    });
    this.moreOptionsMenuVisible = false;
    recordLensOverlayInteraction(INVOCATION_SOURCE, UserAction.kLearnMore);
  }

  protected onLearnMoreKeydown(event: KeyboardEvent) {
    this.onLearnMoreClick(event);
  }

  private computeShowGhostLoader(): boolean {
    // Ghost loader is disabled by the feature flag or suppressed by the
    // LensOverlayController. It is also disabled if permissions have not yet
    // been granted.
    if (!this.enableGhostLoader || this.suppressGhostLoader ||
        !this.hasPermissionsForSession) {
      return false;
    }
    // Show the ghost loader if there is focus on the searchbox, and there is
    // autcomplete is loading or if autocomplete failed.
    return this.isSearchboxFocused &&
        (this.autocompleteRequestStarted || this.showErrorState);
  }

  protected getPlaceholderText(): string {
    return this.pageContentType === PageContentType.kPdf ?
        this.i18n('searchBoxHintPdf') :
        this.i18n('searchBoxHintDefault');
  }

  private suppressGhostLoader_() {
    // If tab is foregrounded don't show ghost loader.
    this.suppressGhostLoader = true;
  }

  private onPageContentTypeChanged(newPageContentType: PageContentType) {
    this.pageContentType = newPageContentType;
  }

  protected onMoreOptionsButtonClick() {
    this.moreOptionsMenuVisible = !this.moreOptionsMenuVisible;
  }

  protected onMoreOptionsFocusout(event: FocusEvent) {
    if (!this.moreOptionsMenuVisible) {
      return;
    }

    // `relatedTarget` is null when focus leaves the document entirely, which is
    // what happens when the user clicks outside of the overlay's WebContents
    // (e.g. on a side panel search result).
    const targetWithFocus = event.relatedTarget;
    if (!targetWithFocus || !(targetWithFocus instanceof Node) ||
        !this.$.moreOptions.contains(targetWithFocus)) {
      this.moreOptionsMenuVisible = false;
    }
  }

  protected onMyActivityClick(event: MouseEvent|KeyboardEvent) {
    if (event instanceof KeyboardEvent &&
        !(event.key === 'Enter' || event.key === ' ')) {
      return;
    }
    this.browserProxy.handler.activityRequestedByOverlay({
      middleButton: (event as MouseEvent).button === 1,
      altKey: event.altKey,
      ctrlKey: event.ctrlKey,
      metaKey: event.metaKey,
      shiftKey: event.shiftKey,
    });
    this.moreOptionsMenuVisible = false;
    recordLensOverlayInteraction(INVOCATION_SOURCE, UserAction.kMyActivity);
  }

  protected onMyActivityKeydown(event: KeyboardEvent) {
    this.onMyActivityClick(event);
  }

  private onBackendHandshakeComplete() {
    if (this.isBackendHandshakeComplete) {
      // The handshake should only be completed once on invocation. Ignore
      // subsequent calls just in case.
      return;
    }
    this.isBackendHandshakeComplete = true;

    // Trigger autocomplete if the handshake completed while the user is waiting
    // for suggest results.
    if (this.triggerSuggestOnInputReady && this.isSearchboxFocused) {
      this.triggerSearchboxSuggestions();
    }
    this.triggerSuggestOnInputReady = false;
  }

  private onNotifyResultsPanelOpened() {
    this.sidePanelOpened = true;
    this.moreOptionsMenuVisible = false;
    this.updatePrivacyNoticePosition(window.innerWidth, window.innerHeight);
  }


  private shouldShowContextualSearchBox(shouldShow: boolean) {
    this.isLensOverlayContextualSearchboxVisible =
        this.isLensOverlayContextualSearchboxEnabled && shouldShow;
    this.canAnimateInCloseButton = true;
  }

  // The user started making a selection on the selection overlay.
  protected onSelectionStarted() {
    this.$.cursorTooltip.setPauseTooltipChanges(true);
    this.isPointerDown = true;
    this.forceHideSearchBox = true;
  }

  // The user finished making their selection on the selection overlay.
  protected onSelectionFinished() {
    if (!this.enableBorderGlow) {
      this.$.initialGradient.triggerHideScrimAnimation();
    }
    this.$.cursorTooltip.setPauseTooltipChanges(false);
    this.isPointerDown = false;
  }

  protected onScreenshotRendered(e: CustomEvent<{isSidePanelOpen: boolean}>) {
    this.isImageRendered = true;
    this.sidePanelOpened = e.detail.isSidePanelOpen;
    this.updatePrivacyNoticePosition(window.innerWidth, window.innerHeight);
    // Focus the searchbox simultaneously with the initial flash animation.
    if (this.enableCsbMotionTweaks && this.autoFocusSearchbox &&
        this.isLensOverlayContextualSearchboxVisible) {
      this.focusSearchbox();
    }
  }

  protected async onInitialFlashAnimationEnd() {
    this.initialFlashAnimationHasEnded = true;
    if (!this.enableBorderGlow) {
      this.$.initialGradient.setScrimVisible();
    }
    // Wait for `initial-flash-animation-has-ended` to reflect so the searchbox
    // and privacy notice are visible before focusing them.
    await this.updateComplete;
    // The searchbox is not focusable until the animation has ended.
    // Only called here if not already called in onScreenshotRendered
    if (this.autoFocusSearchbox &&
        this.isLensOverlayContextualSearchboxVisible &&
        !this.enableCsbMotionTweaks) {
      this.focusSearchbox();
    }
    if (loadTimeData.getValue('enablePrivacyNotice')) {
      // Focus the privacy notice to ensure all its elements are read by screen
      // readers.
      this.shadowRoot.querySelector<HTMLElement>('#privacyNotice')?.focus();
    }
  }

  private triggerSearchboxSuggestions() {
    // If the user doesn't have an internet connection, the suggest request will
    // fail, so immediately show the error state.
    if (!window.navigator.onLine) {
      this.showErrorState = true;
      return;
    }

    if (!this.isSearchboxFocused) {
      return;
    }

    // If the backend handshake has completed, then it is safe to issue the
    // autocomplete query immediately.
    if (this.isBackendHandshakeComplete) {
      this.$.searchbox.queryInputAutocomplete();
      return;
    }

    // Since the backend handshake has not completed, set the
    // triggerSuggestOnInputReady flag so that the autocomplete query is
    // triggered when the handshake completes. Also set the autocomplete request
    // started flag to true so that the ghost loader is shown to hide the
    // handshake latency from the user.
    this.triggerSuggestOnInputReady = true;
    this.autocompleteRequestStarted = true;
  }

  private focusSearchbox() {
    this.$.searchbox.focusInput();
  }

  private async showToast(message: string) {
    if (this.$.toast.open) {
      // If toast already open, wait after hiding so that animation is
      // smoother.
      await this.$.toast.hide();
      setTimeout(() => {
        this.toastMessage = message;
        this.$.toast.show();
      }, 100);
    } else {
      this.toastMessage = message;
      this.$.toast.show();
    }
  }

  protected onHideToastClick() {
    this.$.toast.hide();
  }

  private updateCursorPosition(event: PointerEvent) {
    // Cancel the previous animation frame to prevent the code from running more
    // than once a frame.
    if (this.updateCursorPositionRequestId) {
      cancelAnimationFrame(this.updateCursorPositionRequestId);
    }

    // Exit early if the tooltip is not visible.
    if (!this.$.cursorTooltip.isTooltipVisible()) {
      return;
    }

    this.updateCursorPositionRequestId = requestAnimationFrame(() => {
      this.$.cursorTooltip.updatePosition(event.clientX, event.clientY);
      this.updateCursorPositionRequestId = undefined;
    });
  }

  protected onPrivacyNoticeCancelClick() {
    this.browserProxy.handler.dismissPrivacyNotice();
    this.isPrivacyNoticeVisible = false;
  }

  protected onPrivacyNoticeContinueClick() {
    this.browserProxy.handler.acceptPrivacyNotice();
    this.isPrivacyNoticeVisible = false;
    this.hasPermissionsForSession = true;
    if (this.isLensOverlayContextualSearchboxVisible) {
      this.focusSearchbox();
    }
  }

  setSearchboxFocusForTesting(isFocused: boolean) {
    this.isSearchboxFocused = isFocused;
  }

  handleEscapeSearchboxForTesting(
      e: CustomEvent<{event: {preventDefault(): void}, emptyInput: boolean}>) {
    this.onEscapeSearchbox(e);
  }

  getSidePanelOpenedForTesting(): boolean {
    return this.sidePanelOpened;
  }

  getOverlayReshowInProgressForTesting(): boolean {
    return this.overlayReshowInProgress;
  }

  getMoreOptionsMenuVisibleForTesting(): boolean {
    return this.moreOptionsMenuVisible;
  }

  private handleResize(entries: ResizeObserverEntry[]) {
    if (this.handleResizeRequestId) {
      cancelAnimationFrame(this.handleResizeRequestId);
    }

    this.handleResizeRequestId = requestAnimationFrame(() => {
      assert(entries.length === 1);
      const newRect = entries[0].contentRect;
      if (newRect.width > 0 && newRect.height > 0) {
        this.updatePrivacyNoticePosition(newRect.width, newRect.height);
      }
      this.handleResizeRequestId = undefined;
    });
  }

  private updatePrivacyNoticePosition(
      containerWidth: number, containerHeight: number) {
    // Only needed if the privacy notice is being displayed while the side panel
    // is open (i.e. in the non-blocking image context menu search case).
    // Otherwise, the styles in the HTML file are sufficient.
    const privacyNotice =
        this.shadowRoot.querySelector<HTMLElement>('#privacyNotice');
    if (!privacyNotice || !this.sidePanelOpened) {
      return;
    }

    const selectionOverlayRect = this.$.selectionOverlay.getBoundingRect();
    const screenshotWidth = selectionOverlayRect.width;
    const screenshotHeight = selectionOverlayRect.height;
    if (screenshotWidth === 0 || screenshotHeight === 0) {
      return;
    }

    const margins = 48;
    const newContainerWidth = containerWidth - margins;
    const newContainerHeight = containerHeight - margins;

    const aspectRatio = screenshotWidth / screenshotHeight;
    const widthBasedHeight = Math.round(newContainerWidth / aspectRatio);
    const heightBasedWidth = Math.round(newContainerHeight * aspectRatio);

    if (widthBasedHeight <= newContainerHeight) {
      privacyNotice.style.insetBlockStart =
          `${(newContainerHeight - widthBasedHeight) / 2 + 12}px`;
      privacyNotice.style.insetInlineEnd = '62px';
    } else {
      privacyNotice.style.insetBlockStart = '12px';
      privacyNotice.style.insetInlineEnd =
          `${(newContainerWidth - heightBasedWidth) / 2 + 62}px`;
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'lens-overlay-app': LensOverlayAppElement;
  }
}

customElements.define(LensOverlayAppElement.is, LensOverlayAppElement);
