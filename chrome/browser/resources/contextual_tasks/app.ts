// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
// <if expr="not is_android">
import './banner_promo.js';
import './info_tooltip.js';

import {TooltipState} from './info_tooltip.js';

import type {ContextualActionMenuElement} from '//resources/cr_components/composebox/contextual_action_menu.js';
import type {ContextualEntrypointAndMenuElement} from '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';

import type {ContextualTasksInfoTooltipElement} from './info_tooltip.js';

// </if>

// <if expr="not is_android or enable_webui_contextual_tasks_composebox">
import './composebox.js';
import './onboarding_tooltip.js';
import '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';

import {HelpBubbleMixinLit} from 'chrome://resources/cr_components/help_bubble/help_bubble_mixin_lit.js';

import type {ContextualTasksComposeboxElement} from './composebox.js';
import type {ContextualTasksOnboardingTooltipElement} from './onboarding_tooltip.js';
// </if>
// clang-format on

import '//resources/cr_elements/cr_button/cr_button.js';
import './error_dialog.js';
import './error_page.js';
import './ghost_loader.js';
import './top_toolbar.js';

import type {LoadAbortEvent, LoadEvent, NewWindowEvent, PermissionRequestEvent} from '/shared/guest_view/slim_webview.js';
import type {ChromeEvent} from '/tools/typescript/definitions/chrome_event.js';
import {assert} from 'chrome://resources/js/assert.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {Uuid} from 'chrome://resources/mojo/mojo/public/mojom/base/uuid.mojom-webui.js';
import type {Url} from 'chrome://resources/mojo/url/mojom/url.mojom-webui.js';

import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import {browserProxyFactory} from './contextual_tasks.mojom-webui.js';
import type {BrowserProxy, ComposeboxPosition, InjectedInput} from './contextual_tasks.mojom-webui.js';
import type {ToolbarBrowserProxy} from './contextual_tasks_toolbar_browser_proxy.js';
import {ToolbarBrowserProxyImpl} from './contextual_tasks_toolbar_browser_proxy.js';
import {PostMessageHandler} from './post_message_handler.js';
import type {Rect} from './post_message_handler.js';
import {recordAction} from './utils.js';
import {getNonOccludedClipPath} from './utils/clip_path.js';
import {isFullWebView} from './web_view_type.js';
import type {WebViewType} from './web_view_type.js';
import {WindowManager} from './window_manager.js';

// <if expr="is_android and not enable_webui_contextual_tasks_composebox">
// ContextualTasksComposeboxElement and ContextualTasksOnboardingTooltipElement
// are not compiled on standard Android without composebox.
interface ContextualTasksComposeboxElement extends HTMLElement {
  clearInputAndFocus(querySubmitted?: boolean): void;
  deleteFile(fileToken: unknown): void;
  getComposebox(): {
    getAutomaticActiveTabChipElement(): Element|null,
    getContextEntrypointElement(): Element|null,
    getHasAutomaticActiveTabChipToken(): boolean,
    submitCleanup(): void,
  };
  injectInput(input: InjectedInput): Promise<void>;
  onInputStateUpdate(
      toolMode?: number, modelMode?: number,
      data?: Record<string, unknown>): void;
  startExpandAnimation(): void;
  tryFocus(): void;
}

interface ContextualTasksOnboardingTooltipElement extends HTMLElement {
  shouldShow: boolean;
  numberOfTimesTooltipShownForTesting: number;
  userDismissedTooltipForTesting: boolean;
  tooltipResizeObserverForTesting: ResizeObserver|null;
  updateTooltipVisibility(
      hasToken: boolean, target: Element|null, container?: Element|null): void;
}

declare global {
  interface HTMLElementTagNameMap {
    'contextual-tasks-onboarding-tooltip':
        ContextualTasksOnboardingTooltipElement;
  }
}
// </if>

declare global {
  interface HTMLElementEventMap {
    'loadstart': chrome.webviewTag.LoadStartEvent|LoadEvent;
    'loadredirect': chrome.webviewTag.LoadRedirectEvent;
    'loadabort': chrome.webviewTag.LoadAbortEvent|LoadAbortEvent;
    'loadcommit': chrome.webviewTag.LoadCommitEvent|LoadEvent;
    'newwindow': chrome.webviewTag.NewWindowEvent|NewWindowEvent;
    'permissionrequest': chrome.webviewTag.PermissionRequestEvent|
        PermissionRequestEvent;
  }
}

type ChromeEventFunctionType<T> =
    T extends ChromeEvent<infer ListenerType>? ListenerType : never;

export type OnBeforeRequestDetails = Parameters<
    ChromeEventFunctionType<typeof chrome.webRequest.onBeforeRequest>>[0];

// The url query parameter keys for the viewport size.
const VIEWPORT_HEIGHT_KEY = 'bih';
const VIEWPORT_WIDTH_KEY = 'biw';

const CHROME_TASK_PARAM_KEY = 'chrome_task_id';
const DEBUG_PARAM_KEY = 'deb';
const CHROME_HOST_PARAM_KEY = 'chrome_host';

const AIOH_URL_IDENTIFIER = 'aioh';

// The extra padding to add to the occluders to ensure that the composebox is
// fully visible. This helps to account for inconsistencies between the bounding
// boxes of the element, and what is actually rendered (for example, box shadows
// on the elements might not be included in the bounding box).
const OCCLUDER_EXTRA_PADDING_PX = 15;

// LINT.IfChange(ComposeboxBorderRadius)
const COMPOSEBOX_BORDER_RADIUS_PX = 24;
// LINT.ThenChange(//depot/chromium/chrome/browser/resources/contextual_tasks/composebox.css:ComposeboxBorderRadius)

export interface ContextualTasksAppElement {
  $: {
    threadFrame: WebViewType,
    composeboxHeaderWrapper: HTMLElement,
    composeboxHeader: HTMLElement,
    flexCenterContainer: HTMLElement,
    // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
    composebox: ContextualTasksComposeboxElement,
    // </if>
  };
}

// Copy the params from the current aim URL to the webui URL.
// Keeping the params in sync ensures the page reloads or
// restores correctly.
// Update the task ID in the URL.
// Update navigation entry with replaceState/pushState.
function updateTaskDetailsInUrl(
    taskId: Uuid, aimUrl: Url, replaceNavigationEntry: boolean) {
  const url = new URL(window.location.href);

  const host = url.searchParams.get(CHROME_HOST_PARAM_KEY);

  // Clear the existing params
  url.search = '';

  // Preserve host if present in current URL.
  if (host) {
    url.searchParams.set(CHROME_HOST_PARAM_KEY, host);
  }

  // Add all the params from the aim URL, except host.
  if (aimUrl) {
    try {
      const aimUrlObj = new URL(aimUrl);
      aimUrlObj.searchParams.forEach((value, key) => {
        if (key !== CHROME_HOST_PARAM_KEY) {
          url.searchParams.set(key, value);
        }
      });
      url.hash = aimUrlObj.hash;
    } catch (e) {
      console.error('Failed to parse AI thread URL:', aimUrl, e);
    }
  }

  // Add the task ID to the params.
  if (taskId) {
    url.searchParams.set(CHROME_TASK_PARAM_KEY, taskId.value);
  }

  // Allow back navigation if the task ID changes. Other changes to the URL
  // represent state changes for the current task.
  if (replaceNavigationEntry) {
    window.history.replaceState({}, '', url.href);
  } else {
    window.history.pushState({}, '', url.href);
  }
}

// Returns whether the value of the "deb" param contains "nocobrowse1" which
// should cause the user to be removed from the cobrowse ui.
function hasExitCobrowseParam(url: URL): boolean {
  const debParam = url.searchParams.get(DEBUG_PARAM_KEY) || '';
  return debParam.indexOf('nocobrowse1') > -1;
}

// <if expr="is_android and not enable_webui_contextual_tasks_composebox">
const ContextualTasksAppElementBase = CrLitElement;
// </if>
// <if expr="not is_android or enable_webui_contextual_tasks_composebox">
const ContextualTasksAppElementBase = HelpBubbleMixinLit(CrLitElement);
// </if>

export class ContextualTasksAppElement extends ContextualTasksAppElementBase {
  static get is() {
    return 'contextual-tasks-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      isShownInTab_: {
        type: Boolean,
        reflect: true,
      },
      threadTitle_: {type: String},
      darkMode_: {
        type: Boolean,
        reflect: true,
      },
      isErrorPageVisible_: {
        type: Boolean,
        reflect: true,
      },
      isInBasicMode_: {type: Boolean, reflect: true},
      isInputHidden_: {type: Boolean, reflect: true},
      // Means no queries have been submitted in current AIM thread.
      isZeroState_: {
        type: Boolean,
        reflect: true,
      },
      inNlm_: {
        type: Boolean,
        reflect: true,
      },
      // Whether top level navigation was aborted. One example where this can
      // occur is if a user is offline.
      isLoadError_: {
        type: Boolean,
        reflect: true,
      },
      isAiPage_: {type: Boolean, reflect: true},
      // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
      isLensOverlayShowing_: {type: Boolean},
      isOverlayOpenForAimVisualSearch_: {type: Boolean},
      // </if>
      isGhostLoaderVisible_: {type: Boolean, reflect: true},
      isErrorDialogVisible_: {type: Boolean},
      enableNativeZeroStateSuggestions_: {
        type: Boolean,
        reflect: true,
      },
      enableBasicMode_: {
        type: Boolean,
        reflect: true,
      },
      enableBasicModeZOrder_: {
        type: Boolean,
        reflect: true,
      },
      // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
      isInputLocked_: {
        type: Boolean,
      },
      // </if>
      isLoadingZeroStateFromResults_: {
        type: Boolean,
        reflect: true,
      },
      forcedComposeboxBounds_: {type: Object},
      userName_: {type: String},
      friendlyZeroStateTitleBeforeName_: {type: String},
      friendlyZeroStateTitleAfterName_: {type: String},
      friendlyZeroStateTitle: {type: String},
      friendlyZeroStateSubtitle: {type: String},
      occluders_: {type: Array},
      // <if expr="not is_android">
      askGTooltipTarget_: {type: Object},
      composeboxElement_: {type: Object},
      // </if>
      energyEffectEnabled_: {
        type: Boolean,
        reflect: true,
      },
      // <if expr="not is_android">
      showSmartTabSharingTryItIph_: {type: Boolean},
      showSmartTabSharingDefaultOnIph_: {type: Boolean},
      // </if>
      composeboxHovered_: {
        type: Boolean,
        reflect: true,
      },
      isAimEligible_: {
        type: Boolean,
        reflect: true,
      },
      isDomContentLoaded_: {
        type: Boolean,
        reflect: true,
      },
      isInitialFrameLoad_: {
        type: Boolean,
        reflect: true,
      },
      onboardingTooltipShowing_: {type: Boolean},
      guestWidth_: {type: Number},
      entryPoint_: {type: String},
    };
  }

  protected accessor energyEffectEnabled_: boolean =
      loadTimeData.getBoolean('energyEffectEnabled');
  // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
  protected readonly showOnboardingTooltip_: boolean =
      loadTimeData.getBoolean('showOnboardingTooltip');
  // </if>
  // <if expr="not is_android">
  protected accessor askGTooltipTarget_: Element|null = null;
  protected accessor composeboxElement_: Element|null = null;
  protected accessor showSmartTabSharingTryItIph_: boolean = false;
  protected accessor showSmartTabSharingDefaultOnIph_: boolean = false;
  // </if>
  protected accessor onboardingTooltipShowing_: boolean = false;
  protected accessor userName_: string =
      loadTimeData.getString('friendlyZeroStateGaiaName');
  protected accessor friendlyZeroStateTitleBeforeName_: string =
      loadTimeData.getString('friendlyZeroStateTitleBeforeName');
  protected accessor friendlyZeroStateTitleAfterName_: string =
      loadTimeData.getString('friendlyZeroStateTitleAfterName');
  private browserProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private toolbarBrowserProxy_: ToolbarBrowserProxy =
      ToolbarBrowserProxyImpl.getInstance();
  private toolbarListenerIds_: number[] = [];

  // <if expr="not is_android">
  private askGTooltipState_ = new TooltipState(
      loadTimeData.getBoolean('isAskGTooltipDismissCountBelowCap'),
      loadTimeData.getInteger('askGTooltipSessionImpressionCap'),
      () => {
        this.browserProxy_.handler.askGTooltipDismissed();
        this.updateTooltipVisibility_();
      });
  // </if>
  // Whether basic mode is enabled. If disabled, isInBasicMode_,
  // isNavigatingFromAiPage_, and pendingBasicMode_ will not be updated.
  protected accessor enableBasicMode_: boolean =
      loadTimeData.getBoolean('enableBasicMode');
  protected accessor enableBasicModeZOrder_: boolean =
      loadTimeData.getBoolean('enableBasicModeZOrder');
  private nlmUrlParam_: string = loadTimeData.getString('nlmUrlParam');
  private enableCustomNlmUi_: boolean =
      loadTimeData.getBoolean('enableCustomNlmUi');
  // Whether top-level navigation failed. Initialized based on online status
  // though top-level navigation could fail for numerous reasons.
  protected accessor isLoadError_: boolean = !window.navigator.onLine;
  protected accessor isAiPage_: boolean = loadTimeData.getBoolean('isAiPage');
  protected readonly isUserSignedIn_: boolean =
      loadTimeData.getBoolean('isSignedIn');
  protected accessor isAimEligible_: boolean =
      loadTimeData.getBoolean('isAimEligible');
  // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
  protected accessor isLensOverlayShowing_: boolean = false;
  protected accessor isOverlayOpenForAimVisualSearch_: boolean = false;
  // </if>
  // Indicates if in tab mode. Most start in a tab.
  protected accessor isShownInTab_: boolean =
      loadTimeData.getBoolean('isShownInTab');
  private accessor entryPoint_: string = loadTimeData.getString('entryPoint');
  protected accessor darkMode_: boolean = loadTimeData.getBoolean('darkMode');
  protected accessor isErrorDialogVisible_: boolean = false;
  private pendingUrl_: string = '';
  private isCookieSyncComplete_: boolean = false;
  protected accessor threadTitle_: string = '';
  protected accessor isInBasicMode_: boolean = false;
  protected accessor isInputHidden_: boolean = false;

  protected accessor isErrorPageVisible_: boolean = false;
  // Whether no queries have been submitted in the current AIM thread. This
  // is undefined on initial load if the browser doesn't know the state yet, to
  // prevent the composebox from flashing briefly before the zero state is
  // rendered.
  protected accessor isZeroState_: boolean|undefined =
      loadTimeData.getBoolean('isZeroStateKnownOnInit') ?
      loadTimeData.getBoolean('isZeroState') :
      undefined;
  protected accessor enableNativeZeroStateSuggestions_: boolean =
      loadTimeData.getBoolean('enableNativeZeroStateSuggestions');
  protected accessor inNlm_: boolean = false;
  protected accessor isGhostLoaderVisible_: boolean =
      loadTimeData.getBoolean('isGhostLoaderVisible');
  // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
  protected accessor isInputLocked_: boolean = false;
  // </if>
  protected accessor isLoadingZeroStateFromResults_: boolean = false;
  // The bounds of the composebox that are forced by the embedded page. These
  // bounds are relative to the <webview> and not the viewport.
  private accessor forcedComposeboxBounds_: Rect|null = null;
  // A list of occluders that are currently visible to the user. An occluder is
  // any element that is currently visible to the user that may be intersecting
  // and rendering over the composebox. This is a dynamic list send from the
  // embedded page, which allows the client to keep track and know which parts
  // of the composebox are not visible to the user, and therefore not clickable.
  private accessor occluders_: Rect[]|null = null;
  protected accessor composeboxHovered_: boolean = false;
  private accessor guestWidth_: number = 0;

  protected accessor friendlyZeroStateSubtitle: string =
      loadTimeData.getString('friendlyZeroStateSubtitle');
  protected accessor friendlyZeroStateTitle: string =
      loadTimeData.getString('friendlyZeroStateTitle');
  protected accessor isDomContentLoaded_: boolean = false;
  // Tracks whether the frame is loading for the very first time to prevent
  // double animations.
  protected accessor isInitialFrameLoad_: boolean = true;
  // Tracks whether the frame is currently loading. Needed to avoid race
  // condition while awaiting isAiPage.
  private isFrameLoading: boolean = false;
  private isSubmittingFromComposebox_: boolean = false;
  private listenerIds_: number[] = [];
  private eventTracker_: EventTracker = new EventTracker();
  private commonSearchParams_: {[key: string]: string}|null = null;
  private postMessageHandler_: PostMessageHandler|null = null;
  private signInDomains_: string[] =
      loadTimeData.getString('contextualTasksSignInDomains').split(',');
  private host_: string|null = null;
  // Whether the composebox jump fix is enabled. This fix hides the composebox
  // until the server gives the embedded page gives the initial bounds for the
  // composebox.
  // <if expr="not is_android or is_desktop_android">
  private enableComposeboxJumpFix_: boolean =
      loadTimeData.getBoolean('enableComposeboxJumpFix');
  // </if>
  private enableGhostLoader_: boolean =
      loadTimeData.getBoolean('enableGhostLoader');
  // A callback to allow tests to wait until the popstate handler in this class
  // has finished running.
  private popStateFinishedCallbackForTesting_: (() => void)|null = null;
  // A callback to allow tests to wait until the loadstart handler in this class
  // has finished running.
  private onLoadStartFinishedCallbackForTesting_: (() => void)|null = null;
  // Tracks whether at least one top-level navigation handler has finished
  // running. Used to support waiting for the initial navigation in tests.
  private hasFinishedTopLevelNavigationForTesting_: boolean = false;
  private forceBasicModeIfOpeningThreadHistory_: boolean =
      loadTimeData.getBoolean('forceBasicModeIfOpeningThreadHistory');
  // This is needed to keep navigations between non-AIM pages from triggering
  // the input hide/restore callbacks.
  private isNavigatingFromAiPage_: boolean = false;
  // Tracks the basic mode state before a navigation occurs. This is used to
  // restore the basic mode state after the navigation, to ensure that if
  // already in basic mode, the user is returned to basic mode.
  private pendingBasicMode_: boolean|null = null;
  // Tracks the last thread frame load start event. Is null if the thread frame
  // is not currently loading. This is used to track if the thread frame
  // actually loaded or if the load was aborted. Without this, we can't
  // distinguish between the two cases, since load start will always be called
  // even if the load is aborted and the frame therefore never changes.
  private lastThreadFrameLoadStartEvent_: chrome.webviewTag.LoadStartEvent|
      LoadEvent|null = null;
  private contextManagementInComposeboxEnabled_: boolean =
      loadTimeData.getBoolean('contextManagementInComposeboxEnabled');

  private constructorStartTime_: number;
  private isFirstLoadCommit_: boolean = true;

  constructor() {
    super();
    this.constructorStartTime_ = performance.now();
  }

  private updateThemeFromUrl(url: URL) {
    const csParam = url.searchParams.get('cs');
    if (csParam === '0') {
      this.darkMode_ = false;
    } else if (csParam === '1') {
      this.darkMode_ = true;
    }
    this.updateBackgroundColor_();
    this.updateCommonSearchParams();
  }
  private get composebox_(): ContextualTasksComposeboxElement|null {
    // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
    return this.$.composebox || null;
    // </if>
    // <if expr="is_android and not enable_webui_contextual_tasks_composebox">
    return null;
    // </if>
  }

  override async connectedCallback() {
    super.connectedCallback();
    this.updateBackgroundColor_();

    // <if expr="not is_android">
    this.shadowRoot.addEventListener('context-menu-closed', () => {
      this.hideHelpBubble(
          'ContextualTasksUI::kSmartTabSharingMenuItemElementId');
    });
    // </if>

    // Record the WebUI URL in case one of the events below fires and changes
    // it.
    const webUiUrlOnLoad = new URL(window.location.href);
    // The browser validates this value before exposing it through
    // loadTimeData. Do not trust query parameters from the WebUI URL.
    if (loadTimeData.valueExists('chrome_host')) {
      this.host_ = loadTimeData.getString('chrome_host');
    }
    // Relying on C++ to provide the correct host via getUrlForTask

    const callbackRouter = this.browserProxy_.callbackRouter;
    this.listenerIds_ = [
      callbackRouter.onSidePanelStateChanged.addListener(
          () => this.updateSidePanelState()),
      callbackRouter.focusComposebox.addListener(() => {
        this.updateComplete.then(() => {
          this.composebox_?.tryFocus();
        });
      }),
      callbackRouter.turnOnSmartTabSharing.addListener(() => {
        // <if expr="not is_android">
        const menu = this.getContextualActionMenu();
        if (menu) {
          menu.setSmartTabSharingToggle(true);
        }
        // </if>
      }),
      callbackRouter.setThreadTitle.addListener(title => {
        this.threadTitle_ = title;
        document.title = title || loadTimeData.getString('title');
      }),

      callbackRouter.postAimMessage.addListener(this.postAimMessage.bind(this)),
      callbackRouter.onHandshakeComplete.addListener(
          this.onHandshakeComplete.bind(this)),
      callbackRouter.onCookieSyncCompleted.addListener(
          this.onCookieSyncCompleted.bind(this)),

      // TODO(crbug.com/474359572): Rename this to be more descriptive of what
      // it actually does.
      callbackRouter.hideInput.addListener(() => {
        this.isInputHidden_ = true;
      }),
      callbackRouter.restoreInput.addListener(() => {
        this.isInputHidden_ = false;
      }),
      callbackRouter.enterBasicMode.addListener(() => {
        if (!this.enableBasicMode_) {
          return;
        }
        if (this.isNavigatingFromAiPage_) {
          this.pendingBasicMode_ = true;
          return;
        }
        this.isInBasicMode_ = true;
      }),
      callbackRouter.exitBasicMode.addListener(() => {
        if (!this.enableBasicMode_) {
          return;
        }
        if (this.isNavigatingFromAiPage_) {
          this.pendingBasicMode_ = false;
          return;
        }
        this.isInBasicMode_ = false;
      }),
      callbackRouter.injectInput.addListener(async (input: InjectedInput) => {
        await this.composebox_?.injectInput(input);
      }),
      callbackRouter.removeInjectedInput.addListener(fileToken => {
        this.composebox_?.deleteFile(fileToken);
      }),
      callbackRouter.setTaskDetails.addListener(updateTaskDetailsInUrl),
      callbackRouter.resetForNewThread.addListener(
          this.resetForNewThread.bind(this)),
      callbackRouter.onZeroStateChange.addListener(isZeroState => {
        const wasZeroState = this.isZeroState_;
        this.isZeroState_ = isZeroState;
        // Navigation goes from a non-zero state page to a zero state page.
        // In this case, we need to trigger the submit cleanup if the submission
        // is coming from the webview since webview does not trigger a cleanup
        // on its own.
        if (this.contextManagementInComposeboxEnabled_ && wasZeroState &&
            !isZeroState) {
          if (!this.isSubmittingFromComposebox_) {
            this.composebox_?.getComposebox().submitCleanup();
          }
          this.isSubmittingFromComposebox_ = false;
        }
        // If we just changed to zero state, that means
        // it is a new thread or new AIM page. Otherwise,
        // we are not in zero state anymore, or not in an AIM URL. In
        // both thread/AIM cases we clear input when entering zero state,
        // but keep it (e.g. pre-staged image context) when already there.
        if (isZeroState) {
          this.forceComposeboxFocus(/*clearInput=*/ !wasZeroState);
          // Reset the forced composebox bounds since the zero state position
          if (!this.shouldSetForceComposeboxBounds_()) {
            this.forcedComposeboxBounds_ = null;
          }
        }
      }),
      callbackRouter.setInNlm.addListener((inNlm: boolean) => {
        this.inNlm_ = inNlm;
      }),
      // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
      callbackRouter.onLensOverlayStateChanged.addListener(
          (isOverlayShowing, isOverlayOpenForAimVisualSearch) => {
            this.isLensOverlayShowing_ = isOverlayShowing;
            this.isOverlayOpenForAimVisualSearch_ =
                isOverlayOpenForAimVisualSearch;
          }),
      // </if>
      callbackRouter.showErrorPage.addListener(() => {
        this.isErrorPageVisible_ = true;
      }),
      callbackRouter.hideErrorPage.addListener(() => {
        this.isErrorPageVisible_ = false;
        this.maybeLoadPendingUrl_();
      }),
      callbackRouter.showOauthErrorDialog.addListener(() => {
        this.isErrorDialogVisible_ = true;
      }),
      callbackRouter.updateComposeboxPosition.addListener(
          this.onUpdateComposeboxPosition_.bind(this),
          ),
      // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
      callbackRouter.lockInput.addListener(() => {
        this.isInputLocked_ = true;
      }),
      callbackRouter.unlockInput.addListener(() => {
        this.isInputLocked_ = false;
      }),
      // </if>
      // <if expr="not is_android">
      callbackRouter.showSmartTabSharingTryItIph.addListener(() => {
        this.showSmartTabSharingTryItIph_ = true;
      }),
      callbackRouter.showSmartTabSharingDefaultOnIph.addListener(() => {
        this.showSmartTabSharingDefaultOnIph_ = true;
      }),
      // </if>
    ];

    this.toolbarListenerIds_ = [
      this.toolbarBrowserProxy_.callbackRouter.onAiPageStatusChanged
          .addListener((isAiPage: boolean) => {
            this.isAiPage_ = isAiPage;
          }),
    ];

    // Track the tooltip visibility events fired from the composebox.
    this.eventTracker_.add(
        window, 'update-tooltip-visibility',
        () => this.updateTooltipVisibility_());

    this.eventTracker_.add(window, 'popstate', async () => {
      // The back button may pop state that was pushed by a task change. If that
      // is the case, fetch the URL for the task ID and load that in the frame.
      const taskUuid =
          new URLSearchParams(location.search).get(CHROME_TASK_PARAM_KEY);
      if (taskUuid) {
        const {url} =
            await this.browserProxy_.handler.getUrlForTask({value: taskUuid});

        // Do nothing if the app element is no longer attached to the page. This
        // can occur in tests where awaiting the call above will delay the rest
        // of this handler and affect other tests in the suite.
        if (!this.isConnected) {
          return;
        }

        if (this.isShownInTab_) {
          recordAction(
              'ContextualTasks.HistoryNavigation.UserAction.NavigatedInFullTab');
        }

        this.browserProxy_.handler.setTaskId({value: taskUuid});
        this.$.threadFrame.src = url;

        // Allow tests to wait for this callback to complete.
        if (this.popStateFinishedCallbackForTesting_) {
          this.popStateFinishedCallbackForTesting_();
        }
      }
    });

    this.updateSidePanelState();

    // Fetch the initial common search params.
    this.updateCommonSearchParams();

    // Listeners for ghost loader. Registered via eventTracker_ so that
    // removeThreadFrameListenersForTesting() can detach them.
    this.eventTracker_.add(
        this.$.threadFrame, 'loadstart',
        this.onThreadFrameLoadStart.bind(this));
    this.eventTracker_.add(
        this.$.threadFrame, 'loadredirect',
        this.onThreadFrameLoadRedirect.bind(this));
    this.eventTracker_.add(
        this.$.threadFrame, 'loadabort',
        this.onThreadFrameLoadAbort.bind(this));
    this.eventTracker_.add(
        this.$.threadFrame, 'loadcommit',
        this.onThreadFrameLoadCommit.bind(this));
    this.eventTracker_.add(
        this.$.threadFrame, 'contentload',
        this.onThreadFrameContentLoad.bind(this));
    this.eventTracker_.add(window, 'message', (event: MessageEvent) => {
      if (event.data === 'domContentLoaded') {
        this.isDomContentLoaded_ = true;
        // Play the zero state animations, unhide the composebox/header,
        // and focus the composebox.
        if (this.isZeroState_ && this.isShownInTab_) {
          this.playZeroStateAnimations_();
          this.forceComposeboxFocus(
              /*clearInput=*/ this.isLoadingZeroStateFromResults_);
        }
      }
    });

    // Setup the webview request overrides before loading the first URL.
    this.setupWebviewRequestOverrides();

    // Handle newwindow events with mock webviews.
    if (loadTimeData.getBoolean('windowTrackingEnabled')) {
      new WindowManager(this.$.threadFrame);
    }

    // Check if the URL that loaded this page has a task attached to it. If it
    // does, we'll use the tasks URL to load the embedded page.
    const taskUuid = webUiUrlOnLoad.searchParams.get(CHROME_TASK_PARAM_KEY);
    let threadUrl = '';
    if (taskUuid) {
      const {url} =
          await this.browserProxy_.handler.getUrlForTask({value: taskUuid});
      this.browserProxy_.handler.setTaskId({value: taskUuid});

      const aiPageParams = new URLSearchParams(new URL(url).search);
      this.browserProxy_.handler.setThreadTitle(aiPageParams.get('q') || '');
      threadUrl = url;
    } else {
      const {url} = await this.browserProxy_.handler.getThreadUrl();
      threadUrl = url;
    }

    const threadUrlAsUrl = new URL(threadUrl);
    this.updateThemeFromUrl(threadUrlAsUrl);
    // If the thread URL has parameters to open history, set basic mode.
    if (this.enableBasicMode_ && this.hasThreadHistoryParams(threadUrlAsUrl) &&
        this.forceBasicModeIfOpeningThreadHistory_) {
      this.isInBasicMode_ = true;
    }

    // If the "open_history" param has any value, open the history panel.
    if (webUiUrlOnLoad.searchParams.has('open_history')) {
      threadUrlAsUrl.searchParams.set('atvm', '1');

      // Remove the param so subsequent loads don't show history again.
      const url = new URL(window.location.href);
      url.searchParams.delete('open_history');
      window.history.replaceState({}, '', url.href);
    }

    if (taskUuid) {
      const {isPendingErrorPage} =
          await this.browserProxy_.handler.isPendingErrorPage(
              {value: taskUuid});
      this.isErrorPageVisible_ = isPendingErrorPage;
    }

    // Allow URLs with the debug param set to exit the webui. This param is
    // the same one used to prevent aim urls from entering the webui, so when
    // set, it will be attached to the thread URL which will keep the user out
    // of this UI.
    if (hasExitCobrowseParam(webUiUrlOnLoad)) {
      window.location.href = threadUrlAsUrl.href;
      return;
    }

    // Check if the initial render should be zero state.
    const {isZeroState} =
        await this.browserProxy_.handler.isZeroState(threadUrlAsUrl.href);
    const {isAiPage} =
        await this.browserProxy_.handler.isAiPage(threadUrlAsUrl.href);
    this.isZeroState_ = isZeroState;
    this.isAiPage_ = isAiPage;

    this.inNlm_ = this.checkInNlm_(threadUrlAsUrl);

    // Add this fallback: If the DOM already loaded while we were awaiting, play
    // it now!
    if (this.isZeroState_ && this.isDomContentLoaded_ && this.isShownInTab_) {
      this.playZeroStateAnimations_();
      this.forceComposeboxFocus(/*clearInput=*/ false);
    } else if (this.isZeroState_ && !this.isShownInTab_) {
      this.playZeroStateAnimations_();
      this.forceComposeboxFocus(/*clearInput=*/ false);
    }

    // The thread URL is considered pending (not loaded immediately in the
    // webview) until oauth tokens are received from the WebUI controller. This
    // prevents situations where the user is technically signed out of the
    // embedded frame and unable to save or access existing data.
    this.pendingUrl_ = threadUrlAsUrl.href;
    this.maybeLoadPendingUrl_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.listenerIds_.forEach(
        id => this.browserProxy_.callbackRouter.removeListener(id));
    this.listenerIds_ = [];
    this.toolbarListenerIds_.forEach(
        id => this.toolbarBrowserProxy_.callbackRouter.removeListener(id));
    this.toolbarListenerIds_ = [];
    this.removeWebviewRequestOverrides();
    this.eventTracker_.removeAll();
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    // <if expr="not is_android">
    this.composeboxElement_ = this.composebox_;
    // </if>
    this.postMessageHandler_ =
        new PostMessageHandler(this.$.threadFrame, this.browserProxy_);

    this.updateTooltipVisibility_();

    const composebox = this.composebox_;
    if (!composebox) {
      return;
    }

    this.postMessageHandler_.setInputPlateBoundsUpdateCallback(
        this.onInputPlateBoundsUpdate_.bind(this));

    this.postMessageHandler_.setInputStateUpdateCallback(
        (toolMode?: number, modelMode?: number,
         data?: Record<string, unknown>) => {
          this.composebox_?.onInputStateUpdate(toolMode, modelMode, data);
        });

    this.eventTracker_.add(
        composebox, 'context-menu-opened',
        () => this.onComposeboxContextMenuOpened_());

    this.eventTracker_.add(composebox, 'composebox-submit', () => {
      this.isSubmittingFromComposebox_ = true;
    });

    this.eventTracker_.add(composebox, 'mouseenter', () => {
      this.composeboxHovered_ = true;
    });

    this.eventTracker_.add(composebox, 'mouseleave', () => {
      this.composeboxHovered_ = false;
    });
    this.eventTracker_.add(
        composebox, 'composebox-height-update',
        (e: CustomEvent<{height: number}>) => {
          // TODO(crbug.com/483737358): Sending an object instead of a proto
          // is a temporary solution to unblock the prototype. Remove this
          // method once the proto is implemented on the webview side.
          assert(this.postMessageHandler_);
          this.postMessageHandler_.sendObjectMessage({
            type: 'composebox-height-update',
            height: e.detail.height,
          });
          // Update the height of the forced composebox bounds if it is set.
          if (this.forcedComposeboxBounds_) {
            this.forcedComposeboxBounds_ = {
              ...this.forcedComposeboxBounds_,
              height: e.detail.height,
              top: this.forcedComposeboxBounds_.bottom - e.detail.height,
            };
          } else {
            this.requestUpdate();
          }
        });

    // <if expr="is_android and not is_desktop_android">
    this.isDomContentLoaded_ = true;
    if (this.isInitialFrameLoad_ && this.isZeroState_) {
      this.playZeroStateAnimations_();
      // Omit calling this.forceComposeboxFocus() on mobile Android startup to
      // avoid automatically popping up the software keyboard on page load.
    }
    // </if>
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;

    if (changedPrivateProperties.has('darkMode_')) {
      this.updateBackgroundColor_();
    }

    // Fetch the common search params before setting up the request overrides.
    if (changedPrivateProperties.has('isShownInTab_') ||
        changedPrivateProperties.has('darkMode_')) {
      this.updateCommonSearchParams();
    }

    this.updateTooltipVisibility_();
  }

  // <if expr="not is_android">
  private getContextualActionMenu(): ContextualActionMenuElement|null {
    const wrapper =
        this.shadowRoot.querySelector<ContextualTasksComposeboxElement>(
            'contextual-tasks-composebox');
    if (!wrapper) {
      return null;
    }
    const innerComposebox = wrapper.$.composebox;
    const entrypoint = innerComposebox.shadowRoot
                           ?.querySelector<ContextualEntrypointAndMenuElement>(
                               '#contextEntrypoint');
    if (!entrypoint) {
      return null;
    }
    return entrypoint.$.menu || null;
  }
  // </if>

  // LINT.IfChange(ContextualTasksTooltipLogic)
  private get isAskGEntryPointEligible_(): boolean {
    const isOmniboxAskGEnabled =
        loadTimeData.valueExists('webUIOmniboxAskGAboutThisPageEnabled') &&
        loadTimeData.getBoolean('webUIOmniboxAskGAboutThisPageEnabled');
    if (this.isShownInTab_) {
      return isOmniboxAskGEnabled && this.entryPoint_ === 'omnibox_tab_search';
    }
    const isOmniboxEntryPoint = isOmniboxAskGEnabled &&
        (this.entryPoint_ === 'omnibox_tab_search' ||
         this.entryPoint_ === 'omnibox_action' ||
         this.entryPoint_ === 'omnibox_contextual_suggestion' ||
         this.entryPoint_ === 'omnibox_popup_button');

    const isUpdatedEntryPointsEnabled =
        loadTimeData.valueExists('contextualTasksUpdatedEntryPointsEnabled') &&
        loadTimeData.getBoolean('contextualTasksUpdatedEntryPointsEnabled');
    const isUpdatedEntryPoint = isUpdatedEntryPointsEnabled &&
        (this.entryPoint_ === 'page_context_menu' ||
         this.entryPoint_ === 'app_menu' ||
         this.entryPoint_ === 'homework_action_chip');

    return isOmniboxEntryPoint || isUpdatedEntryPoint;
  }

  private updateTooltipVisibility_() {
    const onboardingTooltip =
        this.shadowRoot.querySelector<ContextualTasksOnboardingTooltipElement>(
            '#onboardingTooltip') ||
        null;
    const composeboxContainer = this.composebox_;
    const crComposebox = composeboxContainer?.getComposebox() || null;

    const isComposeboxHidden = this.checkComposeboxHidden_() ||
        (this.enableBasicMode_ && this.isInBasicMode_);

    const isComposeboxAvailable =
        !!composeboxContainer && !!crComposebox && !isComposeboxHidden;

    if (!isComposeboxAvailable) {
      // <if expr="not is_android">
      this.askGTooltipTarget_ = null;
      // </if>
      if (onboardingTooltip) {
        onboardingTooltip.updateTooltipVisibility(false, null);
        this.onboardingTooltipShowing_ = false;
      }
      return;
    }

    const isCoinsEnabled =
        loadTimeData.getBoolean('tabFaviconChipsToCoinsEnabled');
    const activeTabChipTarget = isCoinsEnabled ?
        crComposebox.getContextEntrypointElement() :
        crComposebox.getAutomaticActiveTabChipElement();

    // <if expr="not is_android">
    const askGTooltip =
        this.shadowRoot.querySelector<ContextualTasksInfoTooltipElement>(
            '#askGTooltip') ||
        null;

    // Calculate AskG tooltip
    this.askGTooltipTarget_ = this.updateInfoTooltip_(
        this.askGTooltipState_, this.isAskGEntryPointEligible_,
        activeTabChipTarget, askGTooltip);
    // </if>

    // 3. Calculate Onboarding tooltip (Suppressed if AskG is eligible)
    if (onboardingTooltip) {
      const suppressOnboarding = this.isAskGEntryPointEligible_;
      const hasToken = crComposebox.getHasAutomaticActiveTabChipToken() &&
          !suppressOnboarding;
      onboardingTooltip.updateTooltipVisibility(
          hasToken, activeTabChipTarget, composeboxContainer);
      this.onboardingTooltipShowing_ = onboardingTooltip.shouldShow;
    }
  }
  // LINT.ThenChange(//chrome/browser/contextual_tasks/contextual_tasks_onboarding_tooltip_controller.cc:ContextualTasksTooltipLogic)

  // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
  protected onOnboardingTooltipDismissed_() {
    this.onboardingTooltipShowing_ = false;
    this.updateTooltipVisibility_();
  }
  // </if>

  // <if expr="not is_android">
  private updateInfoTooltip_(
      state: TooltipState, dependency: boolean, target: Element|null,
      tooltipElement: ContextualTasksInfoTooltipElement|null): Element|null {
    const canShow = state.shouldShow(dependency);
    if (canShow && target) {
      if (tooltipElement) {
        tooltipElement.updatePosition();
      }
      return target;
    }
    return null;
  }

  protected onAskGTooltipDismissed_() {
    this.askGTooltipState_.dismiss();
  }
  // </if>

  private playZeroStateAnimations_() {
    this.clearZeroStateAnimations_();
    this.classList.add('play-zero-state');
    this.composebox_?.classList.add('play-zero-state');
    this.composebox_?.startExpandAnimation();
  }

  private clearZeroStateAnimations_() {
    this.classList.remove('play-zero-state');
    this.composebox_?.classList.remove('play-zero-state');
  }

  private onComposeboxContextMenuOpened_() {
    // <if expr="not is_android">
    setTimeout(() => {
      const menu = this.getContextualActionMenu();
      // Since a separate IPH "Try It" promo may turn the STS feature on, make
      // sure it is not already on before promoting with the help bubble.
      if (menu && !menu.smartTabSharingActive) {
        const menuItem = menu.shadowRoot?.querySelector('#shareTabsTrigger');
        if (menuItem) {
          const rect = menuItem.getBoundingClientRect();
          const floatingAnchor = this.shadowRoot.querySelector<HTMLElement>(
              '#iphMenuSmartTabSharingAnchor');
          if (floatingAnchor) {
            floatingAnchor.style.left = `${rect.left}px`;
            floatingAnchor.style.top = `${rect.top}px`;
            floatingAnchor.style.width = `${rect.width}px`;
            floatingAnchor.style.height = `${rect.height}px`;

            // This is necessary to give the floating anchor time for layout
            // when the chrome://user-education-internals Launch button has
            // been pressed. Without the wait, it pops too soon out of place.
            setTimeout(() => {
              this.registerHelpBubble(
                  'ContextualTasksUI::kSmartTabSharingMenuItemElementId',
                  '#iphMenuSmartTabSharingAnchor', {
                    fixed: true,
                    containerElement: menu.getDialog(),
                  });
              this.browserProxy_.handler.onContextMenuOpened();
            }, 100);
          }
        }
      }
    }, 200);
    // </if>
  }

  private setStyleVariable(variable: string, value: string) {
    this.composebox_?.style.setProperty(variable, value);
  }

  private onThreadFrameLoadStart(e: Event) {
    const ev = e as chrome.webviewTag.LoadStartEvent | LoadEvent;
    // If is from inner iframe and not from main webview URL:
    if (!ev.isTopLevel) {
      return;
    }

    // If a thread URL is loaded with the debug param to exit coborowse,
    // navigate the tab to that URL.
    if (hasExitCobrowseParam(new URL(ev.url))) {
      window.location.href = ev.url;
      return;
    }

    this.isLoadError_ = !window.navigator.onLine;

    // Stash the last thread frame load start event. This will be used once the
    // navigation is determined to have aborted or not.
    this.lastThreadFrameLoadStartEvent_ = ev;
  }

  private onThreadFrameLoadRedirect(e: Event) {
    const ev = e as chrome.webviewTag.LoadRedirectEvent;
    // If is from inner iframe and not from main webview URL:
    if (!ev.isTopLevel) {
      return;
    }

    this.maybeOnThreadFrameTopLevelNavigation(ev.oldUrl);
  }

  private onThreadFrameLoadCommit(e: Event) {
    const ev = e as chrome.webviewTag.LoadCommitEvent | LoadEvent;
    // If is from inner iframe and not from main webview URL:
    if (!ev.isTopLevel) {
      return;
    }
    if (this.isFirstLoadCommit_) {
      this.isFirstLoadCommit_ = false;
      const latencyMs =
          Math.round(performance.now() - this.constructorStartTime_);
      chrome.metricsPrivate?.recordMediumTime(
          'ContextualTasks.OAuth.StartToCommitLatency', latencyMs);
    }
    this.updateBasicModeAfterNavigation();
    this.maybeOnThreadFrameTopLevelNavigation(ev.url);

    // <if expr="is_android and not is_desktop_android">
    // On standard mobile Android phones, since guest-to-host script
    // communication is not supported, must set isDomContentLoaded_ on
    // loadcommit rather than waiting for a domContentLoaded message.
    this.isDomContentLoaded_ = true;
    if (this.isZeroState_) {
      this.playZeroStateAnimations_();
    }
    // </if>
  }

  private onThreadFrameContentLoad() {
    this.isFrameLoading = false;
    this.isLoadingZeroStateFromResults_ = false;
    this.setIsGhostLoaderVisible(false);
    this.updateBasicModeAfterNavigation();
  }

  private async onThreadFrameLoadAbort(ev: Event) {
    const e = ev as chrome.webviewTag.LoadAbortEvent | LoadAbortEvent;
    // It is possible for a redirect to abort a load before committing. To
    // prevent ghost loader flickers in this case, only hide the ghost loader if
    // the frame was previously set to loading.
    if (this.isFrameLoading) {
      this.setIsGhostLoaderVisible(false);
    }
    this.isFrameLoading = false;
    this.isLoadingZeroStateFromResults_ = false;

    // The navigation aborted, so reset the last thread frame load start event,
    // since the frame is no longer loading. Without this, every
    // onThreadFrameLoadStart event will be treated as a navigation even when
    // the navigation has aborted.
    this.lastThreadFrameLoadStartEvent_ = null;

    // Navigations delegated to external applications fire a load abort event.
    // Check if the embedded page is showing an error document.
    if (e.isTopLevel) {
      const {isErrorDocument} =
          await this.browserProxy_.handler.isEmbeddedPageErrorDocument();
      if (isErrorDocument) {
        // TODO(crbug.com/489713572): Potentially query autocomplete when the
        // error is resolved and the page reloads
        this.isLoadError_ = true;
      }
    }
    this.updateBasicModeAfterNavigation();
  }

  private maybeOnThreadFrameTopLevelNavigation(navigationUrl: string) {
    // Since the navigation has redirected/committed instead of aborted, threat
    // this as a top level navigation. Reset the last thread frame load start
    // event to prevent calling onThreadFrameTopLevelNavigation again.
    if (this.lastThreadFrameLoadStartEvent_ &&
        this.lastThreadFrameLoadStartEvent_.url === navigationUrl) {
      const event = this.lastThreadFrameLoadStartEvent_;
      this.lastThreadFrameLoadStartEvent_ = null;
      const url = new URL(navigationUrl);
      this.updateThemeFromUrl(url);
      this.onThreadFrameTopLevelNavigation(event);
    }
  }

  private async onThreadFrameTopLevelNavigation(e: Event) {
    const ev = e as chrome.webviewTag.LoadStartEvent | LoadEvent;
    // Reset the composebox bounds and the occluders since the embedded page is
    // reloading.
    this.forcedComposeboxBounds_ = null;
    this.occluders_ = null;
    this.guestWidth_ = 0;
    this.isInputHidden_ = false;
    this.isDomContentLoaded_ = false;

    // Set frame loading to true initially to avoid race conditions.
    this.isFrameLoading = true;
    const wasAiPage = this.isAiPage_;
    const wasZeroState = this.isZeroState_;

    const {isAiPage} = await this.browserProxy_.handler.isAiPage(ev.url);
    const {isZeroState} = await this.browserProxy_.handler.isZeroState(ev.url);

    if (isAiPage && isZeroState) {
      this.isZeroState_ = true;
      if (!this.isInitialFrameLoad_) {
        // Tab instances synchronize animations with the web document lifecycle
        // (waiting for DOM load), while side panel instances trigger them
        // immediately to match the native UI transition.
        if (this.isShownInTab_) {
          if (this.isDomContentLoaded_) {
            this.playZeroStateAnimations_();
          }
        } else {
          this.playZeroStateAnimations_();
        }
      }
    }

    this.isInitialFrameLoad_ = false;

    // If the frame is no longer loading after waiting for isAiPage,
    // then exit early to prevent racing.
    if (!this.isFrameLoading) {
      this.hasFinishedTopLevelNavigationForTesting_ = true;
      if (this.onLoadStartFinishedCallbackForTesting_) {
        this.onLoadStartFinishedCallbackForTesting_();
      }
      return;
    }

    if (!wasZeroState && isZeroState) {
      this.isLoadingZeroStateFromResults_ = true;
    }

    if (!isAiPage) {
      // If this is not an AI page, show the ghost loader.
      // Update the isAiPage_ property so the ghost loader doesn't jump when
      // the property is updated later.
      this.isAiPage_ = isAiPage;
      this.setIsGhostLoaderVisible(true);
    } else if (this.enableBasicMode_ && wasAiPage) {
      // Since this is a navigation from one AI page to another,
      // enter basic mode to avoid flickering between navigations.
      this.isNavigatingFromAiPage_ = true;
      // In the case where this basic mode is currently set to false,
      // set the pending basic mode to false right away to avoid flickering when
      // loading the first AIM page (like from a contextual query that directly
      // opens the side panel). Without this call, the first loaded AIM page
      // will load with basic mode enabled and will wait for the AIM page to
      // load and then complete the handshake in order to re-disable basic mode.
      if (!this.isInBasicMode_) {
        this.pendingBasicMode_ = false;
      }
      this.isInBasicMode_ = true;
    }

    this.hasFinishedTopLevelNavigationForTesting_ = true;
    if (this.onLoadStartFinishedCallbackForTesting_) {
      this.onLoadStartFinishedCallbackForTesting_();
    }
  }

  /* Adjust composebox based on server notifications. Negatives are used if
   * server wants to change marginTop, marginRight.
   */
  private onUpdateComposeboxPosition_(position: ComposeboxPosition) {
    if (position.maxWidth !== null) {
      this.setStyleVariable('--max-composebox-width', `${position.maxWidth}px`);
    }
    if (position.maxHeight !== null) {
      // Set contextual task's composebox max-height.
      this.setStyleVariable(
          '--max-composebox-height', `${position.maxHeight}px`);
      // Set cr-component's composebox max-height.
      this.setStyleVariable(
          '--cr-composebox-max-height', `${position.maxHeight}px`);
    }
    if (position.marginBottom !== null) {
      this.setStyleVariable(
          '--composebox-margin-bottom', `${position.marginBottom}px`);
    }
    if (position.marginLeft !== null) {
      this.setStyleVariable(
          '--composebox-margin-left', `${position.marginLeft}px`);
    }
  }

  private onInputPlateBoundsUpdate_(
      inputRect?: Rect, occluders?: Rect[], _viewportWidth?: number,
      _viewportHeight?: number) {
    // <if expr="is_android">
    if (_viewportWidth !== undefined && _viewportWidth > 0) {
      this.guestWidth_ = _viewportWidth;
    } else if (this.isZeroState_ && occluders && occluders.length > 0) {
      // In zero state, the server does not send _viewportWidth.
      // Infer guest width from an occluder covering from (0, 0).
      for (const occ of occluders) {
        if (occ.top === 0 && occ.left === 0 && occ.width > 0) {
          this.guestWidth_ = occ.width;
          break;
        }
      }
    }
    // </if>

    if (inputRect !== undefined) {
      const composebox = this.composebox_!;
      const currentHeight = composebox.offsetHeight;
      const currentUrl = this.$.threadFrame.src;
      if (currentUrl.includes(AIOH_URL_IDENTIFIER) &&
          this.forcedComposeboxBounds_ === null && !this.isZeroState_) {
        this.playComposeboxAiohFadeInAnimation_();
      }
      if (currentHeight !== inputRect.height) {
        // If the height that the client reports for the composebox is different
        // from the height that the server is reporting, update the server.
        assert(this.postMessageHandler_);
        this.postMessageHandler_.sendObjectMessage({
          type: 'composebox-height-update',
          height: currentHeight,
        });
      }
      // Since the height is controlled client side and the composebox grows
      // updwards, set the top of the rect to match the current height to avoid
      // miscalculations in the clip path.
      const wasHidden = this.checkComposeboxHidden_();
      if (this.shouldSetForceComposeboxBounds_()) {
        this.forcedComposeboxBounds_ = {
          ...inputRect,
          height: currentHeight,
          top: inputRect.bottom - currentHeight,
        };
        // Only focus the input if the composebox transitions from hidden to
        // visible. This prevents focus-stealing on subsequent bounds updates
        // (e.g., when the composebox changes height).
        if (wasHidden && !this.checkComposeboxHidden_()) {
          this.updateComplete.then(() => {
            this.composebox_?.tryFocus();
          });
        }
      } else {
        this.forcedComposeboxBounds_ = null;
      }
    }
    if (occluders !== undefined) {
      this.occluders_ = occluders;
    }
  }

  private playComposeboxAiohFadeInAnimation_() {
    const composebox = this.composebox_;
    if (!composebox) {
      return;
    }
    composebox.animate(
        [
          {opacity: 0},
          {opacity: 1},
        ],
        {
          duration: 300,
          delay: 100,
          easing: 'cubic-bezier(0, 0, 0, 1)',
          fill: 'both',
        });
  }

  // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
  // Template wrapper only compiled when `<contextual-tasks-composebox>` is in
  // the template; TS callers on all platforms use `checkComposeboxHidden_()`.
  protected isComposeboxHidden_(): boolean {
    return this.checkComposeboxHidden_();
  }
  // </if>

  private checkComposeboxHidden_(): boolean {
    if (!this.isAimEligible_) {
      return true;
    }

    // Stay hidden until the first isZeroState_ value is determined to prevent
    // the composebox from flickering in.
    if (this.isZeroState_ === undefined) {
      return true;
    }

    if (this.isInputHidden_) {
      return true;
    }

    // If using the basic mode without z-ordering, if in basic mode, hide the
    // composebox.
    if (this.enableBasicMode_ && this.isInBasicMode_ &&
        !this.enableBasicModeZOrder_) {
      return true;
    }

    // If in NLM mode, only show the composebox if the forcedComposeboxBounds
    // are set. We expect NLM mode to send us bounds.
    if (this.inNlm_ && !this.forcedComposeboxBounds_) {
      return true;
    }

    // If on an AI page and not the zero state, only show the composebox if the
    // forcedcomposeboxBounds are set. No-op if the feature flag is not enabled.
    // On standard mobile Android, since we have no guest-to-host script
    // communication the bounds will never be set, so we must not hide the composebox.
    // <if expr="not is_android or is_desktop_android">
    if (this.enableComposeboxJumpFix_ && this.isAiPage_ && !this.isZeroState_ &&
        !this.forcedComposeboxBounds_) {
      return true;
    }
    // </if>

    // In all other cases, show the composebox.
    return false;
  }

  // Helper to focus the composebox, even if it is transitioning from hidden.
  private forceComposeboxFocus(clearInput: boolean = true) {
    if (clearInput) {
      this.composebox_?.clearInputAndFocus();
    } else {
      this.composebox_?.focus();
    }
    this.updateComplete.then(() => {
      this.composebox_?.tryFocus();
    });
  }

  protected isComposeboxHeaderWrapperHidden_(): boolean {
    if (this.checkComposeboxHidden_()) {
      return true;
    }
    return (this.enableBasicMode_ && this.isInBasicMode_ &&
            !this.enableBasicModeZOrder_) ||
        this.inNlm_;
  }

  private checkInNlm_(url: URL): boolean {
    if (!this.enableCustomNlmUi_) {
      return false;
    }
    return url.searchParams.has(this.nlmUrlParam_);
  }

  private shouldSetForceComposeboxBounds_(): boolean {
    return !this.isZeroState_ || this.inNlm_;
  }

  getComposeboxBoundsStyles() {
    if ((this.isZeroState_ && !this.inNlm_) || !this.forcedComposeboxBounds_) {
      return '';
    }

    // Since this.forcedComposeboxBounds_ is relative to the <webview>, and
    // the composebox is relative to the viewport, adjust the bounds to be
    // relative to the viewport.
    const frameRect = this.$.threadFrame.getBoundingClientRect();
    let scale = 1.0;
    // <if expr="is_android">
    scale = (this.guestWidth_ && this.guestWidth_ > 0) ?
        (frameRect.width / this.guestWidth_) :
        1.0;
    // </if>
    const relativeRect = {
      top: frameRect.top + (this.forcedComposeboxBounds_.top * scale),
      left: frameRect.left + (this.forcedComposeboxBounds_.left * scale),
      width: this.forcedComposeboxBounds_.width * scale,
      height: this.forcedComposeboxBounds_.height * scale,
      right: frameRect.left + (this.forcedComposeboxBounds_.right * scale),
      bottom: frameRect.top + (this.forcedComposeboxBounds_.bottom * scale),
    };

    // Do not set height, since the expanding of the composebox is dynamic.
    // Set the bottom of the rect instead of the top to allow the composebox to
    // expand upwards.
    const style: string[] = [
      '--composebox-margin-bottom: 0;',  // Need to remove margin on the child
                                         // container.
      // <if expr="is_android">
      `--composebox-max-width: ${relativeRect.width}px;`,
      `--composebox-width: ${relativeRect.width}px;`,
      // </if>
      `position: ${this.inNlm_ ? 'fixed' : 'absolute'};`,
      `bottom: ${this.offsetHeight - relativeRect.bottom}px;`,
      `left: ${relativeRect.left}px;`,
      `width: ${relativeRect.width}px;`,
      'margin: 0;',
      'max-width: none;',
      'min-width: 0;',
    ];
    return style.join(' ');
  }

  // <if expr="not is_android">
  protected getBannerPromoBoundsStyles_() {
    if ((this.isZeroState_ && !this.inNlm_) || !this.forcedComposeboxBounds_) {
      return '';
    }
    const frameRect = this.$.threadFrame.getBoundingClientRect();
    const relativeRectTop = frameRect.top + this.forcedComposeboxBounds_.top;
    const relativeRectLeft = frameRect.left + this.forcedComposeboxBounds_.left;
    const width = this.forcedComposeboxBounds_.width;
    const bottomGap = 8;

    return [
      `position: ${this.inNlm_ ? 'fixed' : 'absolute'};`,
      `bottom: ${this.offsetHeight - relativeRectTop + bottomGap}px;`,
      `left: ${relativeRectLeft}px;`,
      `width: ${width}px;`,
      'margin: 0;',
      'max-width: none;',
      'min-width: 0;',
    ].join(' ');
  }
  // </if>

  getThreadFrameStyles(): string {
    if (this.occluders_ == null) {
      return '';
    }

    const composebox = this.composebox_;
    if (!composebox) {
      return '';
    }

    // If the forced composebox bounds are set, use those since its cheaper
    // than calling getBoundingClientRect();
    const composeboxBounds = this.forcedComposeboxBounds_ ??
        this.getComposeboxBoundsRelativeToThreadFrame_();

    const frameRect = this.$.threadFrame.getBoundingClientRect();
    let scale = 1.0;
    let boundsScale = 1.0;
    // <if expr="is_android">
    scale = (this.guestWidth_ && this.guestWidth_ > 0) ?
        (frameRect.width / this.guestWidth_) :
        1.0;
    boundsScale = (this.forcedComposeboxBounds_ != null) ? scale : 1.0;
    // </if>
    const scaledBounds = composeboxBounds ? {
      top: composeboxBounds.top * boundsScale,
      left: composeboxBounds.left * boundsScale,
      width: composeboxBounds.width * boundsScale,
      height: composeboxBounds.height * boundsScale,
      right: composeboxBounds.right * boundsScale,
      bottom: composeboxBounds.bottom * boundsScale,
    } :
                                            null;

    const scaledOccluders = this.occluders_.map(occluder => {
      return {
        top: occluder.top * scale,
        left: occluder.left * scale,
        width: occluder.width * scale,
        height: occluder.height * scale,
        right: occluder.right * scale,
        bottom: occluder.bottom * scale,
      };
    });

    // If occluders are present, set the clip path and a z-index that ensures
    // the thread frame is above the occluders.
    const roundedClipPathEnabled =
        loadTimeData.getBoolean('roundedClipPathEnabled');
    const borderRadius =
        roundedClipPathEnabled ? COMPOSEBOX_BORDER_RADIUS_PX : 0;

    const result = getNonOccludedClipPath(
                       scaledBounds, scaledOccluders, OCCLUDER_EXTRA_PADDING_PX,
                       frameRect.width, frameRect.height, borderRadius) +
        'z-index: 100;';
    return result;
  }

  private getComposeboxBoundsRelativeToThreadFrame_() {
    const composebox = this.composebox_;
    if (!composebox) {
      return null;
    }
    const frameRect = this.$.threadFrame.getBoundingClientRect();
    const composeboxRect = composebox.getBoundingClientRect();
    return {
      top: composeboxRect.top - frameRect.top,
      left: composeboxRect.left - frameRect.left,
      width: composeboxRect.width,
      height: composeboxRect.height,
      right: composeboxRect.right - frameRect.left,
      bottom: composeboxRect.bottom - frameRect.top,
    };
  }

  protected async onNewThreadClick_() {
    recordAction('ContextualTasks.WebUI.UserAction.OpenNewThread');
    // The browser may start the new thread in a new side panel for the active
    // tab, so that other tabs sharing this thread keep it.
    const {moved} =
        await this.browserProxy_.handler.moveActiveTabToNewThreadIfShared();
    if (moved) {
      return;
    }
    const {url} = await this.browserProxy_.handler.getThreadUrl();
    const newThreadUrl = new URL(url);
    const currentUrlString = this.$.threadFrame.src || this.pendingUrl_;
    if (currentUrlString && URL.canParse(currentUrlString)) {
      const currentUrl = new URL(currentUrlString);
      const source = currentUrl.searchParams.get('source');
      if (source) {
        newThreadUrl.searchParams.set('source', source);
      }
      const aep = currentUrl.searchParams.get('aep');
      if (aep) {
        newThreadUrl.searchParams.set('aep', aep);
      }
    }
    this.$.threadFrame.src = newThreadUrl.href;
    const composebox = this.composebox_;
    if (composebox) {
      composebox.startExpandAnimation();
      composebox.clearInputAndFocus();
    }
  }

  resetForNewThread(taskId: Uuid, threadUrl: Url) {
    this.browserProxy_.handler.setTaskId(taskId);

    const composebox = this.composebox_;
    if (composebox) {
      composebox.startExpandAnimation();
      composebox.clearInputAndFocus(/*querySubmitted=*/ true);
    }

    this.$.threadFrame.src = threadUrl;
  }

  get isLoadErrorForTesting() {
    return this.isLoadError_;
  }

  getEnableNativeZeroStateSuggestionsForTesting() {
    return this.enableNativeZeroStateSuggestions_;
  }

  setEnableNativeZeroStateSuggestionsForTesting(enable: boolean) {
    this.enableNativeZeroStateSuggestions_ = enable;
  }

  setIsInBasicModeForTesting(isInBasicMode: boolean) {
    this.isInBasicMode_ = isInBasicMode;
  }

  getForcedComposeboxBoundsForTesting(): Rect|null {
    return this.forcedComposeboxBounds_;
  }

  private postAimMessage(message: number[]) {
    assert(this.postMessageHandler_);
    this.postMessageHandler_.sendMessage(new Uint8Array(message));
  }

  private maybeLoadPendingUrl_() {
    // If all the data needed to make the initial request is available, load
    // the pending URL after cookie sync completes (or fails/times out).
    if (this.pendingUrl_ && this.commonSearchParams_ &&
        !this.isErrorPageVisible_ && this.isCookieSyncComplete_) {
      if (!isFullWebView(this.$.threadFrame)) {
        const url = new URL(this.pendingUrl_);
        this.$.threadFrame.src = this.addCommonSearchParams(url).href;
      } else {
        this.$.threadFrame.src = this.pendingUrl_;
      }
      this.pendingUrl_ = '';
    }
  }

  private onHandshakeComplete() {
    assert(this.postMessageHandler_);
    this.postMessageHandler_.completeHandshake();
  }

  private onCookieSyncCompleted() {
    if (this.isCookieSyncComplete_) {
      return;
    }
    this.isCookieSyncComplete_ = true;
    this.maybeLoadPendingUrl_();
  }

  private async updateSidePanelState() {
    const {isInTab} = await this.browserProxy_.handler.isShownInTab();
    this.isShownInTab_ = isInTab;
  }

  private async updateCommonSearchParams() {
    // TODO(crbug.com/463729504): Add support for dark mode.
    const {params} = await this.browserProxy_.handler.getCommonSearchParams(
        /*isDarkMode=*/ this.darkMode_,
        /*isSidePanel=*/ !this.isShownInTab_);
    this.updateBackgroundColor_();
    this.commonSearchParams_ = params;
    this.maybeLoadPendingUrl_();
  }

  private setupWebviewRequestOverrides() {
    if (isFullWebView(this.$.threadFrame)) {
      this.$.threadFrame.request.onBeforeRequest.addListener(
          this.onBeforeRequest, {
            types: ['main_frame' as chrome.webRequest.ResourceType],
            urls: ['<all_urls>'],
          },
          ['blocking']);

      // Inject a script to notify the embedder when the DOM has loaded so the
      // app knows when to show the header and composebox.
      this.$.threadFrame.addContentScripts([{
        name: 'contextualTasksDomContentLoaded',
        matches: ['<all_urls>'],
        js: {
          code: `
            (() => {
              let messageSent = false;
              let embedderSource = null;

              const send = () => {
                if (messageSent || !embedderSource) return;
                if (document.readyState === 'loading') return;
                embedderSource.postMessage('domContentLoaded', '*');
                messageSent = true;
              };

              document.addEventListener('DOMContentLoaded', send);

              window.addEventListener('message', (e) => {
                if (messageSent || !e.source || e.source === window) return;
                embedderSource = e.source;
                send();
              });
            })();
          `,
        },
        run_at: 'document_start',
      }]);
    }

    // Allow downloading files (since AIM can generate images for download) and
    // geolocation requests only from the exact Google base origin. Registered
    // via `eventTracker_` so it is cleaned up in `disconnectedCallback()`.
    this.eventTracker_.add(
        this.$.threadFrame, 'permissionrequest', (e: Event) => {
          const permissionEvent =
              e as chrome.webviewTag.PermissionRequestEvent |
              PermissionRequestEvent;
          if (permissionEvent.permission === 'download') {
            permissionEvent.request.allow();
          } else if (permissionEvent.permission === 'geolocation') {
            const request = permissionEvent.request as
                chrome.webviewTag.GeolocationPermissionRequest;
            const parsedUrl = request.url ? URL.parse(request.url) : null;
            const allowedOrigin = loadTimeData.valueExists('googleBaseOrigin') ?
                loadTimeData.getString('googleBaseOrigin') :
                '';
            if (allowedOrigin && parsedUrl &&
                parsedUrl.origin === allowedOrigin) {
              request.allow();
            } else {
              request.deny();
            }
          } else {
            permissionEvent.request.deny();
          }
        });

    const userAgentSuffix = loadTimeData.getString('userAgentSuffix');
    if (userAgentSuffix) {
      const userAgent = this.$.threadFrame.getUserAgent();
      if (!userAgent.endsWith(userAgentSuffix)) {
        this.$.threadFrame.setUserAgentOverride(
            `${userAgent} ${userAgentSuffix}`);
      }
    }
  }

  private removeWebviewRequestOverrides() {
    if (isFullWebView(this.$.threadFrame)) {
      this.$.threadFrame.request.onBeforeRequest.removeListener(
          this.onBeforeRequest);
    }
  }

  private addCommonSearchParams(url: URL): URL {
    if (!this.commonSearchParams_ ||
        (url.protocol !== 'http:' && url.protocol !== 'https:')) {
      return url;
    }
    for (const [key, value] of Object.entries(this.commonSearchParams_)) {
      // If the url already has a key, skip it to avoid overriding it. `cs` is an
      // exception since it will cause UI mismatch between native and embedded
      // page.
      if (key !== 'cs' && url.searchParams.has(key)) {
        continue;
      }
      if (value === '') {
        url.searchParams.delete(key);
      } else {
        url.searchParams.set(key, value);
      }
    }

    // The viewport width and height are also common search params but they
    // are not retrieved from the browser as the viewport is determined by the
    // contextual tasks webview.
    const resultsBoundingRect = this.$.threadFrame.getBoundingClientRect();
    if (resultsBoundingRect.width > 0) {
      url.searchParams.set(
          VIEWPORT_WIDTH_KEY, resultsBoundingRect.width.toString());
    }
    if (resultsBoundingRect.height > 0) {
      url.searchParams.set(
          VIEWPORT_HEIGHT_KEY, resultsBoundingRect.height.toString());
    }

    return url;
  }

  private onBeforeRequest:
      ChromeEventFunctionType<typeof chrome.webRequest.onBeforeRequest> =
          (details): chrome.webRequest.BlockingResponse => {
            const url = new URL(details.url);
            const newUrl = this.addCommonSearchParams(url);
            const isSigninDomain =
                !!this.signInDomains_.find((domain) => domain === url.host);

            if (this.host_ && !isSigninDomain) {
              newUrl.host = this.host_;
            }
            if (newUrl.href !== details.url) {
              return {redirectUrl: newUrl.href};
            }
            return {};
          };

  getThreadUrlForTesting() {
    return this.$.threadFrame.src;
  }

  updateTooltipVisibilityForTesting() {
    this.updateTooltipVisibility_();
  }

  private getOnboardingTooltip_(): ContextualTasksOnboardingTooltipElement
      |null {
    return this.shadowRoot.querySelector('contextual-tasks-onboarding-tooltip');
  }

  get numberOfTimesTooltipShownForTesting() {
    return this.getOnboardingTooltip_()?.numberOfTimesTooltipShownForTesting ??
        0;
  }

  set numberOfTimesTooltipShownForTesting(n: number) {
    const tooltip = this.getOnboardingTooltip_();
    if (tooltip) {
      tooltip.numberOfTimesTooltipShownForTesting = n;
    }
  }

  set userDismissedTooltipForTesting(dismissed: boolean) {
    const tooltip = this.getOnboardingTooltip_();
    if (tooltip) {
      tooltip.userDismissedTooltipForTesting = dismissed;
    }
  }

  get tooltipResizeObserverForTesting() {
    return this.getOnboardingTooltip_()?.tooltipResizeObserverForTesting ??
        null;
  }

  private updateBasicModeAfterNavigation() {
    if (!this.enableBasicMode_ || !this.isNavigatingFromAiPage_) {
      return;
    }
    // If basic mode was changed while loading the
    // thread frame, utilize that new value instead.
    if (this.pendingBasicMode_ !== null) {
      this.isInBasicMode_ = this.pendingBasicMode_;
    }

    this.isNavigatingFromAiPage_ = false;
    this.pendingBasicMode_ = null;
  }

  private setIsGhostLoaderVisible(isVisible: boolean) {
    if (this.enableGhostLoader_) {
      this.isGhostLoaderVisible_ = isVisible;
    }
  }

  private hasThreadHistoryParams(url: URL): boolean {
    return url.searchParams.get('atvm') === '1' ||
        url.searchParams.get('atvm') === '3';
  }

  setPopStateFinishedCallbackForTesting(callback: () => void) {
    this.popStateFinishedCallbackForTesting_ = callback;
  }

  setOnLoadStartFinishedCallbackForTesting(callback: () => void) {
    this.onLoadStartFinishedCallbackForTesting_ = callback;
  }

  getHasFinishedTopLevelNavigationForTesting(): boolean {
    return this.hasFinishedTopLevelNavigationForTesting_;
  }

  setMockPostMessageHandlerForTesting(
      mockPostMessageHandler: PostMessageHandler) {
    this.postMessageHandler_ = mockPostMessageHandler;
  }

  // Since this is a derivative state, this is one of the only protected
  // or private members that should have testing setter method.
  // The rest should be changed through testProxy routerRemote.
  setIsNavigatingFromAiPageForTesting(isNavigatingForTesting: boolean) {
    this.isNavigatingFromAiPage_ = isNavigatingForTesting;
  }

  // Detaches the threadFrame load listeners so real <webview> events cannot
  // run the handlers while a test drives them manually.
  removeThreadFrameListenersForTesting() {
    this.eventTracker_.remove(this.$.threadFrame, 'loadstart');
    this.eventTracker_.remove(this.$.threadFrame, 'loadredirect');
    this.eventTracker_.remove(this.$.threadFrame, 'loadabort');
    this.eventTracker_.remove(this.$.threadFrame, 'loadcommit');
    this.eventTracker_.remove(this.$.threadFrame, 'contentload');
  }

  isNavigatingForTesting() {
    return this.isNavigatingFromAiPage_;
  }

  onBeforeRequestForTesting(details: OnBeforeRequestDetails) {
    return this.onBeforeRequest(details);
  }

  getIsFrameLoadingForTesting() {
    return this.isFrameLoading;
  }

  onThreadFrameLoadStartForTesting(
      event: chrome.webviewTag.LoadStartEvent|LoadEvent) {
    this.onThreadFrameLoadStart(event);
  }

  onThreadFrameLoadCommitForTesting(
      event: chrome.webviewTag.LoadCommitEvent|LoadEvent) {
    this.onThreadFrameLoadCommit(event);
  }

  onThreadFrameContentLoadForTesting() {
    this.onThreadFrameContentLoad();
  }

  async onThreadFrameLoadAbortForTesting(
      event: chrome.webviewTag.LoadAbortEvent|LoadAbortEvent) {
    await this.onThreadFrameLoadAbort(event);
  }

  setIsZeroStateForTesting(isZeroState: boolean) {
    this.isZeroState_ = isZeroState;
  }

  setIsInitialFrameLoadForTesting(isInitialFrameLoad: boolean) {
    this.isInitialFrameLoad_ = isInitialFrameLoad;
  }

  setInNlmForTesting(inNlm: boolean) {
    this.inNlm_ = inNlm;
  }

  setForcedComposeboxBoundsForTesting(bounds: Rect|null) {
    this.forcedComposeboxBounds_ = bounds;
  }

  onInputPlateBoundsUpdateForTesting(inputRect?: Rect, occluders?: Rect[]) {
    this.onInputPlateBoundsUpdate_(inputRect, occluders);
  }

  getOccludersForTesting(): Rect[]|null {
    return this.occluders_;
  }

  getPendingBasicModeForTesting(): boolean|null {
    return this.pendingBasicMode_;
  }

  getDarkModeForTesting(): boolean {
    return this.darkMode_;
  }

  setIsAiPageForTesting(isAiPage: boolean) {
    this.isAiPage_ = isAiPage;
  }

  setPendingUrlForTesting(pendingUrl: string) {
    this.pendingUrl_ = pendingUrl;
  }

  setPlayZeroStateAnimationsForTesting(fn: () => void) {
    this.playZeroStateAnimations_ = fn;
  }

  async onThreadFrameTopLevelNavigationForTesting(
      event: chrome.webviewTag.LoadStartEvent|Event) {
    return this.onThreadFrameTopLevelNavigation(event);
  }

  getIsDomContentLoadedForTesting(): boolean {
    return this.isDomContentLoaded_;
  }

  private updateBackgroundColor_() {
    if (this.darkMode_) {
      document.body.style.backgroundColor = 'rgba(34, 36, 43, 1)';
    } else {
      document.body.style.backgroundColor = 'rgba(255, 255, 255, 1)';
    }
  }

  // <if expr="not is_android">
  protected onStsTryItDismiss_() {
    this.hideStsTryItPromo_();
    this.browserProxy_.handler.notifySmartTabSharingTryItIphResult(false);
  }

  protected onStsTryItAccept_() {
    this.hideStsTryItPromo_();
    this.browserProxy_.handler.notifySmartTabSharingTryItIphResult(true);
    const menu = this.getContextualActionMenu();
    if (menu) {
      menu.setSmartTabSharingToggle(true);
    }
  }

  private hideStsTryItPromo_() {
    this.showSmartTabSharingTryItIph_ = false;
  }

  protected onStsDefaultOnDismiss_() {
    this.hideStsDefaultOnPromo_();
    this.browserProxy_.handler.notifySmartTabSharingDefaultOnIphResult(false);
  }

  protected onStsDefaultOnAccept_() {
    this.hideStsDefaultOnPromo_();
    this.browserProxy_.handler.notifySmartTabSharingDefaultOnIphResult(true);
    const menu = this.getContextualActionMenu();
    if (menu) {
      menu.setSmartTabSharingToggle(true);
    }
  }

  private hideStsDefaultOnPromo_() {
    this.showSmartTabSharingDefaultOnIph_ = false;
  }
  // </if>
}

declare global {
  interface HTMLElementTagNameMap {
    'contextual-tasks-app': ContextualTasksAppElement;
  }
}

customElements.define(ContextualTasksAppElement.is, ContextualTasksAppElement);
