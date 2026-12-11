// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './side_panel_ghost_loader.js';
import './side_panel_error_page.js';
import './feedback_toast.js';
import '/strings.m.js';
import '/lens/shared/searchbox_ghost_loader.js';
import '//resources/cr_components/composebox/composebox.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/cr_toast/cr_toast.js';
import '/lens/shared/searchbox/lens_searchbox.js';

import {ColorChangeUpdater} from '//resources/cr_components/color_change_listener/colors_css_updater.js';
import type {ComposeboxElement} from '//resources/cr_components/composebox/composebox.js';
import {HelpBubbleMixinLit} from '//resources/cr_components/help_bubble/help_bubble_mixin_lit.js';
import {GlowAnimationState} from '//resources/cr_components/search/constants.js';
import type {CrButtonElement} from '//resources/cr_elements/cr_button/cr_button.js';
import type {CrToastElement} from '//resources/cr_elements/cr_toast/cr_toast.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {assert} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {Url} from '//resources/mojo/url/mojom/url.mojom-webui.js';
import type {LensSearchboxElement} from '/lens/shared/searchbox/lens_searchbox.js';
import type {SearchboxGhostLoaderElement} from '/lens/shared/searchbox_ghost_loader.js';

import {browserProxyFactory, SidePanelResultStatus} from '../lens_side_panel.mojom-webui.js';
import type {BrowserProxy as SidePanelBrowserProxy, LensSidePanelPageHandlerInterface} from '../lens_side_panel.mojom-webui.js';
import {PageContentType} from '../page_content_type.mojom-webui.js';
import {handleEscapeSearchbox} from '../searchbox_utils.js';

import type {FeedbackToastElement} from './feedback_toast.js';
import {PostMessageReceiver} from './post_message_communication.js';
import {getCss} from './side_panel_app.css.js';
import {getHtml} from './side_panel_app.html.js';
import type {SidePanelErrorPageElement} from './side_panel_error_page.js';
import type {SidePanelGhostLoaderElement} from './side_panel_ghost_loader.js';

// The url query parameter keys for the viewport size.
const VIEWPORT_HEIGHT_KEY = 'bih';
const VIEWPORT_WIDTH_KEY = 'biw';

// The delay in milliseconds to reshow the feedback toast after it was hidden by
// another toast. This is only used if the feedback toast was not already
// dismissed.
const RESHOW_FEEDBACK_TOAST_DELAY_MS = 4100;

export interface LensSidePanelAppElement {
  $: {
    composebox: ComposeboxElement,
    composeboxContainer: HTMLElement,
    feedbackToast: FeedbackToastElement,
    ghostLoader: SidePanelGhostLoaderElement,
    messageToast: CrToastElement,
    messageToastDismissButton: CrButtonElement,
    errorPage: SidePanelErrorPageElement,
    results: HTMLIFrameElement,
    searchbox: LensSearchboxElement,
    searchboxContainer: HTMLElement,
    searchboxGhostLoader: SearchboxGhostLoaderElement,
    uploadProgressBar: HTMLElement,
    uploadProgressBarContainer: HTMLElement,
  };
}

const LensSidePanelAppElementBase =
    HelpBubbleMixinLit(I18nMixinLit(CrLitElement));
export class LensSidePanelAppElement extends LensSidePanelAppElementBase {
  static get is() {
    return 'lens-side-panel-app';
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
      enableAimSearchbox: {
        type: Boolean,
        reflect: true,
      },
      enableFloatingGForHeader: {
        type: Boolean,
        attribute: 'enable-floating-g-for-header',
        reflect: true,
      },
      enableClientSideAimHeader: {
        type: Boolean,
        reflect: true,
      },
      enableLensAimSuggestions: {
        type: Boolean,
        reflect: true,
      },
      enableLensAimSuggestionsGradientBackground: {
        type: Boolean,
        reflect: true,
      },
      enableCsbMotionTweaks: {
        type: Boolean,
        reflect: true,
      },
      enableVisualSelectionUpdates: {
        type: Boolean,
        reflect: true,
      },
      isBackArrowVisible: {
        type: Boolean,
        reflect: true,
      },
      isErrorPageVisible: {
        type: Boolean,
        reflect: true,
      },
      isLoadingResults: {
        type: Boolean,
        reflect: true,
      },
      isContextualSearchbox: {type: Boolean},
      darkMode: {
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
      showErrorState: {type: Boolean},
      showLensButton: {
        type: Boolean,
        reflect: true,
      },
      pageContentType: {type: Number},
      /* TODO(385183449): Once WebUI preloading is implemented in the
       * side panel, update the loadTimeData for searchBoxHint in the side
       * panel WebUI constructor insteading of passing it to the
       * searchbox. */
      placeholderText: {type: String},
      uploadProgressPercentage: {type: Number},
      showUploadProgress: {
        type: Boolean,
        reflect: true,
      },
      toastMessage: {type: String},
      searchboxSuggestionCount: {type: Number},
      isOnAimResults: {
        type: Boolean,
        reflect: true,
      },
      composeboxHeight_: {type: Number},
      composeboxDropdownHeight_: {type: Number},
      maxSuggestions: {type: Number},
      isOverlayShowing: {type: Boolean},
      isComposeboxFocused: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  // Public for use in browser tests.
  accessor isBackArrowVisible: boolean = false;
  // Whether to purposely suppress the ghost loader. Done when escaping from
  // the searchbox when there's text or when page bytes aren't successfully
  // uploaded.
  accessor suppressGhostLoader: boolean = true;
  // Whether CSB motion tweaks are enabled via feature flag.
  protected accessor enableCsbMotionTweaks: boolean =
      loadTimeData.getBoolean('enableCsbMotionTweaks');
  // Whether the visual selection updates are enabled via feature flag.
  protected accessor enableVisualSelectionUpdates: boolean =
      loadTimeData.getBoolean('enableVisualSelectionUpdates');
  // Whether the lens button should be shown in the searchbox.
  protected accessor showLensButton: boolean =
      loadTimeData.getBoolean('showLensButton');
  // The placeholder text to show in the searchbox.
  protected accessor placeholderText: string = '';
  // Whether the ghost loader should show its error state.
  protected accessor showErrorState: boolean = false;
  // The current progress of the page content upload.
  protected accessor uploadProgressPercentage: number = 0;
  // The current page content type.
  protected accessor pageContentType: PageContentType =
      PageContentType.kUnknown;
  // Whether the floating G for header is enabled via feature flag.
  protected accessor enableFloatingGForHeader: boolean =
      loadTimeData.getBoolean('enableFloatingGForHeader');
  // Whether the client side header is enabled via feature flag.
  protected accessor enableClientSideAimHeader: boolean =
      loadTimeData.getBoolean('enableClientSideAimHeader');
  protected accessor enableLensAimSuggestions: boolean =
      loadTimeData.getBoolean('enableLensAimSuggestions');
  // Whether the gradient background for AIM suggestions is enabled via feature
  // flag.
  protected accessor enableLensAimSuggestionsGradientBackground: boolean =
      loadTimeData.getBoolean('enableLensAimSuggestionsGradientBackground');
  protected accessor darkMode: boolean = loadTimeData.getBoolean('darkMode');
  protected accessor toastMessage: string = '';
  // The number of suggestions currently being shown to the user.
  protected accessor searchboxSuggestionCount: number = 0;
  protected accessor composeboxHeight_: number = 0;
  protected accessor composeboxDropdownHeight_: number = 0;
  protected accessor maxSuggestions: number = 0;
  // Whether the visual selection overlay is currently showing.
  protected accessor isOverlayShowing: boolean = true;
  // Whether the user is currently focused into the searchbox.
  private accessor isSearchboxFocused: boolean = false;
  // Whether the composebox is currently focused.
  private accessor isComposeboxFocused: boolean = false;
  private accessor showGhostLoader: boolean = false;
  private accessor showUploadProgress: boolean = false;
  // Whether this is an in flight request to autocomplete.
  private accessor autocompleteRequestStarted: boolean = false;
  // Whether the AIM searchbox is enabled via feature flag.
  private accessor enableAimSearchbox: boolean =
      loadTimeData.getBoolean('enableAimSearchbox');
  private accessor isErrorPageVisible: boolean = false;
  // Whether the results iframe is currently loading. This needs to be done via
  // browser because the iframe is cross-origin. Default true since the side
  // panel can open before a navigation has started.
  private accessor isLoadingResults: boolean = true;
  private accessor isContextualSearchbox: boolean = false;
  // Whether the results in the iframe are currently on the AIM UI.
  private accessor isOnAimResults: boolean = false;

  // Whether the ghost loader is enabled via feature flag.
  private readonly enableGhostLoader: boolean =
      loadTimeData.getBoolean('enableGhostLoader');
  // The animations for the progress bar. One for the progress bar width
  // increase, and one for the progress bar height decrease on results load.
  private progressBarAnimation: Animation|null = null;
  private progressBarHideAnimation: Animation|null = null;
  // A helper object responsible for handling post messages received by the
  // window. Only alive while this component is connected to the DOM.
  private postMessageReceiver?: PostMessageReceiver;
  // Whether the feedback toast has been explicitly dismissed by the user.
  private feedbackToastDismissed = false;
  // Whether the feedback toast has been shown for the current results.
  private feedbackToastShown = false;
  // The timeout ID for reshowing the feedback toast.
  private feedbackToastReshowTimeoutId = -1;
  // The timeout ID for showing the feedback toast after an initial delay
  // after the results are loaded.
  private feedbackToastShowAfterDelayTimeoutId = -1;
  private browserProxy: SidePanelBrowserProxy =
      browserProxyFactory.getInstance();
  private listenerIds: number[] = [];
  private pageHandler: LensSidePanelPageHandlerInterface;
  // Used to decide whether to show back arrow onFocusOut in searchbox.
  private wasBackArrowAvailable: boolean = false;
  private eventTracker_: EventTracker = new EventTracker();
  // Watches for changes in the height of the composebox.
  private composeboxResizeObserver_: ResizeObserver|null = null;
  private composeboxDropdownResizeObserver_: ResizeObserver|null = null;
  private searchboxBoundingClientRectObserver: ResizeObserver =
      new ResizeObserver(this.onSearchboxBoundsChanged.bind(this));

  constructor() {
    super();
    // Need to get the page classification through a mojom call since the
    // WebUI controller doesn't have access to the lens overlay controller
    // in time to set this as a loadTimeData.
    this.browserProxy.handler.getIsContextualSearchbox().then(
        ({isContextualSearchbox}) => {
          this.isContextualSearchbox = isContextualSearchbox;
        });
    this.pageHandler = browserProxyFactory.getInstance().handler;
    ColorChangeUpdater.forDocument().start();
  }

  override connectedCallback() {
    super.connectedCallback();

    this.listenerIds = [
      this.browserProxy.callbackRouter.loadResultsInFrame.addListener(
          this.loadResultsInFrame.bind(this)),
      this.browserProxy.callbackRouter.setIsLoadingResults.addListener(
          this.setIsLoadingResults.bind(this)),
      this.browserProxy.callbackRouter.setPageContentUploadProgress.addListener(
          this.setPageContentUploadProgress.bind(this)),
      this.browserProxy.callbackRouter.setBackArrowVisible.addListener(
          this.setBackArrowVisible.bind(this)),
      this.browserProxy.callbackRouter.setShowErrorPage.addListener(
          this.setShowErrorPage.bind(this)),
      this.browserProxy.callbackRouter.suppressGhostLoader.addListener(
          this.suppressGhostLoader_.bind(this)),
      this.browserProxy.callbackRouter.pageContentTypeChanged.addListener(
          this.pageContentTypeChanged.bind(this)),
      this.browserProxy.callbackRouter.showToast.addListener(
          this.showMessageToast.bind(this)),
      this.browserProxy.callbackRouter.aimResultsChanged.addListener(
          this.onAimResultsChanged.bind(this)),
      this.browserProxy.callbackRouter.focusResultsFrame.addListener(
          this.focusResultsFrame.bind(this)),
      this.browserProxy.callbackRouter.setIsOverlayShowing.addListener(
          this.setIsOverlayShowing.bind(this)),
      this.browserProxy.callbackRouter.focusSearchbox.addListener(
          this.focusSearchbox.bind(this)),
    ];
    this.eventTracker_.add(this.$.searchbox, 'mousedown', () => {
      this.suppressGhostLoader = false;
    });
    this.eventTracker_.add(this.$.searchbox, 'keydown', (e: KeyboardEvent) => {
      if (e.key === 'Enter') {
        this.onSearchboxEnter();
      }
    });
    this.eventTracker_.add(
        document, 'query-autocomplete',
        this.handleQueryAutocomplete.bind(this));
    this.eventTracker_.add(
        this.$.feedbackToast, 'feedback-toast-dismissed',
        () => this.feedbackToastDismissed = true);
    this.eventTracker_.add(this.$.composebox, 'composebox-focus-in', () => {
      this.$.feedbackToast.hide();
      this.$.composebox.playGlowAnimation();
      this.isComposeboxFocused = true;
    });
    this.eventTracker_.add(this.$.composebox, 'composebox-focus-out', () => {
      this.isComposeboxFocused = false;
      this.$.composebox.animationState = GlowAnimationState.NONE;
    });
    this.eventTracker_.add(window, 'resize', () => {
      this.updateMaxSuggestions();
    });


    // Start listening to postMessages on the window.
    this.postMessageReceiver = new PostMessageReceiver(
        browserProxyFactory.getInstance(), this.$.results);

    // If the composebox is enabled, start listening to resize events to update
    // the composebox height.
    if (this.enableAimSearchbox) {
      const composebox = this.$.composebox;
      this.composeboxResizeObserver_ = new ResizeObserver(() => {
        this.composeboxHeight_ = composebox.offsetHeight;
        this.updateMaxSuggestions();
      });
      this.composeboxDropdownResizeObserver_ = new ResizeObserver(() => {
        this.composeboxDropdownHeight_ =
            composebox.getDropdownElement().offsetHeight;
      });
      this.composeboxResizeObserver_.observe(composebox);
      this.composeboxDropdownResizeObserver_.observe(
          composebox.getDropdownElement());
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();

    this.listenerIds.forEach(
        id => assert(this.browserProxy.callbackRouter.removeListener(id)));
    this.listenerIds = [];
    this.eventTracker_.removeAll();
    // Let the postMessageReceiver cleanup before it is destroyed.
    this.postMessageReceiver!.detach();
    this.postMessageReceiver = undefined;

    if (this.composeboxResizeObserver_) {
      this.composeboxResizeObserver_.disconnect();
      this.composeboxResizeObserver_ = null;
    }

    if (this.composeboxDropdownResizeObserver_) {
      this.composeboxDropdownResizeObserver_.disconnect();
      this.composeboxDropdownResizeObserver_ = null;
    }
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('isSearchboxFocused') ||
        changedPrivateProperties.has('autocompleteRequestStarted') ||
        changedPrivateProperties.has('showErrorState') ||
        changedProperties.has('suppressGhostLoader') ||
        changedPrivateProperties.has('isContextualSearchbox')) {
      this.showGhostLoader = this.computeShowGhostLoader();
    }

    if (changedPrivateProperties.has('isContextualSearchbox') ||
        changedPrivateProperties.has('pageContentType')) {
      this.placeholderText = this.computePlaceholderText();
    }

    if (changedPrivateProperties.has('uploadProgressPercentage')) {
      this.showUploadProgress = this.uploadProgressPercentage > 0;
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    // Keep #composeboxContainer hidden with display: none during the initial
    // render so <cr-composebox>.connectedCallback() cannot focus the input
    // before user interaction (matching Polymer's stamping order).
    this.$.composeboxContainer.classList.remove('initializing');
    this.registerHelpBubble(
        'kLensSidePanelSearchBoxElementId', this.$.searchbox);
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('showErrorState') ||
        changedPrivateProperties.has('pageContentType')) {
      this.$.searchbox.searchboxAriaDescription =
          this.$.searchboxGhostLoader.getText();
    }
  }

  protected onBackArrowClick() {
    this.pageHandler.popAndLoadQueryFromHistory();
  }

  protected onShowErrorStateChanged_(e: CustomEvent<{value: boolean}>) {
    this.showErrorState = e.detail.value;
  }

  private onSearchboxEnter() {
    if (this.$.searchbox.isInputEmpty() && this.$.searchbox.hasThumbnail()) {
      this.browserProxy.handler.onImageQueryWithEmptyText();
    }
  }

  private setIsLoadingResults(isLoading: boolean) {
    if (this.isLoadingResults === isLoading) {
      return;
    }
    this.isLoadingResults = isLoading;

    if (this.isLoadingResults) {
      // The user submitted a new query, therefore the searchbox should not stay
      // focused.
      this.blurSearchbox();

      clearTimeout(this.feedbackToastShowAfterDelayTimeoutId);
      clearTimeout(this.feedbackToastReshowTimeoutId);
      this.$.feedbackToast.hide();
      this.$.messageToast.hide();
    } else {
      // Animate away the progress bar once the results are loaded.
      this.progressBarHideAnimation = this.$.uploadProgressBarContainer.animate(
          {height: ['0px'], transform: ['scaleY(1)', 'scaleY(0)']}, {
            duration: 200,
            easing: 'cubic-bezier(0.3, 0, 0.8, 0.15)',
            fill: 'forwards',
          });
      this.progressBarHideAnimation.onfinish = () => {
        // Reset progress bar to 0 so the next upload starts from the beginning
        // and the progress bar stays invisible.
        this.uploadProgressPercentage = 0;
      };

      // Show the feedback on every result load by showing it as soon as the
      // result load animation is complete.
      this.hideAndReshowFeedbackToast();
    }
  }

  private setPageContentUploadProgress(progress: number) {
    // If the results are not loading, then the progress bar should not be
    // shown.
    if (!this.isLoadingResults) {
      return;
    }

    if (this.uploadProgressPercentage === 0) {
      // Restart the progress bar animations to ensure the progress bar is
      // visible and animates from the beginning.
      this.progressBarAnimation?.cancel();
      this.progressBarHideAnimation?.cancel();
    }

    this.uploadProgressPercentage = progress * 100;

    // Control the progress bar animation.
    this.progressBarAnimation = this.$.uploadProgressBar.animate(
        {
          width: [this.uploadProgressPercentage + '%'],
        },
        {
          duration: this.uploadProgressPercentage === 100 ? 400 : 1000,
          easing: 'cubic-bezier(0.2, 0.0, 0, 1.0)',
          fill: 'forwards',
        });
  }

  private loadResultsInFrame(resultsUrl: Url) {
    const url = new URL(resultsUrl);
    const resultsBoundingRect = this.$.results.getBoundingClientRect();
    if (resultsBoundingRect.width > 0) {
      url.searchParams.set(
          VIEWPORT_WIDTH_KEY, resultsBoundingRect.width.toString());
    }
    if (resultsBoundingRect.height > 0) {
      url.searchParams.set(
          VIEWPORT_HEIGHT_KEY, resultsBoundingRect.height.toString());
    }
    // The src needs to be reset explicitly every time this function is called
    // to force a reload. We cannot get the currently displayed URL from the
    // frame because of cross-origin restrictions.
    this.$.results.src = url.href;
    // Remove focus from the input when results are loaded. Does not have
    // any effect if input is not focused.
    this.blurSearchbox();
  }

  private blurSearchbox() {
    this.$.searchbox.blurInput();
    this.$.composebox.blur();
  }

  protected onEscapeSearchbox(
      e: CustomEvent<{event: KeyboardEvent, emptyInput: boolean}>) {
    handleEscapeSearchbox(this, this.$.searchbox, e);
  }

  private setBackArrowVisible(visible: boolean) {
    this.isBackArrowVisible = visible;
    this.wasBackArrowAvailable = visible;
  }

  // Called when the searchbox requests autocomplete suggestions.
  private handleQueryAutocomplete(e: CustomEvent<{inputValue?: string}>) {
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

  private setShowErrorPage(
      shouldShowErrorPage: boolean, status: SidePanelResultStatus) {
    this.$.errorPage.setIsProtectedError(
        status === SidePanelResultStatus.kErrorPageShownProtected);
    this.isErrorPageVisible =
        shouldShowErrorPage && loadTimeData.getBoolean('enableErrorPage');
  }

  protected onSearchboxFocusin_() {
    this.isBackArrowVisible = false;
    this.suppressGhostLoader = false;
    this.isSearchboxFocused = true;
    this.notifyHelpBubbleAnchorCustomEvent(
        'kLensSidePanelSearchBoxElementId',
        'kLensSidePanelSearchBoxFocusedEventId');

    // Setup a listener on the suggestions container to adjust the ghost loader
    // number of suggestions.
    this.searchboxBoundingClientRectObserver.observe(
        this.$.searchbox.getDropdownElement());
  }

  protected onSearchboxFocusout_(event: FocusEvent) {
    // Ignore the blurred event if focus left one child element to enter another
    // child element.
    if (event.relatedTarget instanceof Node &&
        this.$.searchboxContainer.contains(event.relatedTarget)) {
      // TODO(380467089): This workaround wouldn't be needed if the ghost loader
      // was part of the searchbox element. Remove this workaround once they are
      // combined.
      return;
    }
    this.isBackArrowVisible = this.wasBackArrowAvailable;
    this.isSearchboxFocused = false;
    this.autocompleteRequestStarted = false;
    this.showErrorState = false;

    // Disconnect the ResizeObserver.
    this.searchboxBoundingClientRectObserver.disconnect();
  }

  private onSearchboxBoundsChanged() {
    this.searchboxSuggestionCount =
        this.$.searchbox.getDropdownElement().selectableMatchElements.length;
  }

  private computeShowGhostLoader(): boolean {
    // Ghost loader is disabled by the feature flag, suppressed by the
    // LensOverlayController or not in contextual searchbox flow.
    if (!this.isContextualSearchbox || !this.enableGhostLoader ||
        this.suppressGhostLoader) {
      return false;
    }
    // Show the ghost loader if there is focus on the searchbox, and there is
    // autcomplete is loading or if autocomplete failed.
    return this.isSearchboxFocused &&
        (this.autocompleteRequestStarted || this.showErrorState);
  }

  private computePlaceholderText(): string {
    if (!this.isContextualSearchbox) {
      return '';
    }
    return this.pageContentType === PageContentType.kPdf ?
        this.i18n('searchBoxHintContextualPdf') :
        this.i18n('searchBoxHintContextualDefault');
  }

  private suppressGhostLoader_() {
    // If page bytes weren't successfully uploaded, ghost loader shouldn't be
    // visible.
    this.suppressGhostLoader = true;
  }

  private pageContentTypeChanged(newPageContentType: PageContentType) {
    this.pageContentType = newPageContentType;
    this.browserProxy.handler.getIsContextualSearchbox().then(
        ({isContextualSearchbox}) => {
          this.isContextualSearchbox = isContextualSearchbox;
        });
  }

  // Show the toast that asks the user to share their feedback.
  private async showFeedbackToast() {
    // Feature disabled, return early.
    if (!loadTimeData.getBoolean('newFeedbackEnabled')) {
      return;
    }
    await this.$.messageToast.hide();

    if (loadTimeData.getBoolean('updatedFeedbackEnabled')) {
      this.feedbackToastShowAfterDelayTimeoutId = setTimeout(() => {
        if (this.$.composebox.isExpanded()) {
          return;
        }
        this.feedbackToastShown = true;
        this.$.feedbackToast.show();
      }, loadTimeData.getInteger('updatedFeedbackToastTimeoutMs'));
      return;
    }

    if (this.$.composebox.isExpanded()) {
      return;
    }

    this.feedbackToastShown = true;
    this.$.feedbackToast.show();
  }

  private async showMessageToast(message: string) {
    this.$.feedbackToast.hide();
    await this.showToast(this.$.messageToast, message);
    if (!this.feedbackToastDismissed && this.feedbackToastShown) {
      clearTimeout(this.feedbackToastReshowTimeoutId);
      this.feedbackToastReshowTimeoutId = setTimeout(() => {
        this.showFeedbackToast();
      }, RESHOW_FEEDBACK_TOAST_DELAY_MS);
    }
  }

  private onAimResultsChanged(onAim: boolean) {
    if (onAim && loadTimeData.getBoolean('updatedFeedbackEnabled')) {
      // If the results are changing to AIM results, reset the feedback toast
      // dismissed state and show the feedback toast because the SRP wil not
      // reload.
      this.hideAndReshowFeedbackToast();
    }

    this.isOnAimResults = onAim;
  }

  private setIsOverlayShowing(isShowing: boolean) {
    this.isOverlayShowing = isShowing;
  }

  private focusResultsFrame() {
    // If the results frame is called to be focused, it is because new results
    // are being loaded. This should dismiss the feedback toast and reshow it.
    if (loadTimeData.getBoolean('updatedFeedbackEnabled')) {
      this.hideAndReshowFeedbackToast();
    }

    this.$.results.focus();
  }

  private focusSearchbox() {
    if (this.enableAimSearchbox) {
      this.$.composebox.focusInput();
      return;
    }
    this.$.searchbox.focusInput();
  }

  private async showToast(toast: CrToastElement, message?: string) {
    if (toast.open) {
      // If toast already open, wait after hiding so that animation is
      // smoother.
      await toast.hide();
      setTimeout(() => {
        this.toastMessage = message ?? this.toastMessage;
        toast.show();
      }, 100);
      return;
    }

    this.toastMessage = message ?? this.toastMessage;
    toast.show();
  }

  protected onHideMessageToastClick() {
    this.$.messageToast.hide();
    if (!this.feedbackToastDismissed && this.feedbackToastShown) {
      clearTimeout(this.feedbackToastReshowTimeoutId);
      this.showFeedbackToast();
    }
  }

  private hideAndReshowFeedbackToast() {
    // Cancel the timeout to show the feedback toast if it is set.
    clearTimeout(this.feedbackToastShowAfterDelayTimeoutId);

    this.$.feedbackToast.hide();
    this.feedbackToastDismissed = false;
    this.showFeedbackToast();
  }

  makeGhostLoaderVisibleForTesting() {
    this.isContextualSearchbox = true;
    this.suppressGhostLoader = false;
    this.isSearchboxFocused = true;
    this.autocompleteRequestStarted = true;
  }

  private updateMaxSuggestions() {
    // 66px is the height of the AIM header.
    const headerHeight = this.enableClientSideAimHeader ? 66 : 0;
    // 24px for the gradient that is under the header
    const headerGradientHeight = this.enableClientSideAimHeader ? 24 : 0;
    // 30px is the margin bottom of the composebox.
    const marginBottom = 30;
    // 136px is the height of the expanded composebox. Since suggestions are
    // only shown when the composebox is expanded, take the max value of the
    // soon to be coposebox height, or the current height to account for
    // transitions.
    const adjustedComposeboxHeight = Math.max(this.composeboxHeight_, 136);
    // 54px is the height of a suggestion match.
    const matchHeight = 54;

    const availableHeight = window.innerHeight - adjustedComposeboxHeight -
        marginBottom - headerHeight - headerGradientHeight;
    this.maxSuggestions =
        Math.max(0, Math.floor(availableHeight / matchHeight));
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'lens-side-panel-app': LensSidePanelAppElement;
  }
}

// Register the custom property for the composebox gradient color.
// Custom properties are ignored by the browser in shadow DOMs, so need to
// register them globally here. Additionally, the property can only by
// registered once per document, so this must be done in the main window, rather
// than in the class itself.
window.CSS.registerProperty({
  name: '--search-background-color',
  syntax: '<color>',
  inherits: true,
  initialValue: 'white',
});
window.CSS.registerProperty({
  name: '--cr-composebox-background-color',
  syntax: '<color>',
  inherits: true,
  initialValue: 'white',
});

customElements.define(LensSidePanelAppElement.is, LensSidePanelAppElement);

export type SidePanelAppElement = LensSidePanelAppElement;
