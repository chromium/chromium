// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {loadTimeData} from '//resources/js/load_time_data.js';
import {assert, assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {getRequiredElement} from 'chrome://resources/js/util.js';

import type {BrowserProxyImpl} from './browser_proxy.js';
import {PanelStateKind} from './glic_enums.mojom-webui.js';
import {                   //
  ClientLoadErrorReason,   //
  GuestPageType,           //
  HelpCenterTopic,         //
  PrepareForClientResult,  //
  ProfileReadyState,       //
  WebClientState,          //
  WebUiState,              //
} from './glic_webui.mojom-webui.js';
import type {ZoomAction} from './glic_webui.mojom-webui.js';
import type {WebviewDelegate} from './webview.js';
import {WebviewController, WebviewPersistentState} from './webview.js';
// Time to wait before showing loading panel.
const kPreHoldLoadingTimeMs = loadTimeData.getInteger('preLoadingTimeMs');

// Minimum time to hold "loading" panel visible.
const kMinHoldLoadingTimeMs = loadTimeData.getInteger('minLoadingTimeMs');

// Maximum time to wait for load before showing error panel.
const kMaxWaitTimeMs = loadTimeData.getInteger('maxLoadingTimeMs');

const kShowErrorAllowed = loadTimeData.getBoolean('showErrorAllowed');

interface PageElementTypes {
  panelContainer: HTMLElement;
  loadingPanel: HTMLElement;
  offlinePanel: HTMLElement;
  errorPanel: HTMLElement;
  unavailablePanel: HTMLElement;
  disabledByAdminPanel: HTMLElement;
  signInPanel: HTMLElement;
  guestPanel: HTMLElement;
  webviewHeader: HTMLDivElement;
  webviewContainer: HTMLDivElement;
  profilePickerButton: HTMLButtonElement;
  disabledByAdminCloseButton: HTMLButtonElement;
  signInButton: HTMLButtonElement;
  unresponsiveOverlay: HTMLElement;
  reload: HTMLButtonElement;
  showError: HTMLButtonElement;
  locationMismatchPanel: HTMLElement;
  locationMismatchHelpButton: HTMLButtonElement;
  ineligibleAccountHelpButton: HTMLButtonElement;
  ineligibleAccountPanel: HTMLElement;
  providerChangePanel: HTMLElement;
  providerChangeHeadline: HTMLElement;
  providerChangeBody1: HTMLElement;
  providerChangeBody2: HTMLElement;
  providerChangeBody3: HTMLElement;
  relaunchButton: HTMLButtonElement;
  continueButton: HTMLButtonElement;
}

const $: PageElementTypes = new Proxy({}, {
                              get(_target: object, prop: string) {
                                return getRequiredElement(prop);
                              },
                            }) as unknown as PageElementTypes;

type PanelId = 'loadingPanel'|'guestPanel'|'offlinePanel'|'errorPanel'|
    'unavailablePanel'|'ineligibleAccountPanel'|'disabledByAdminPanel'|
    'signInPanel'|'locationMismatchPanel'|'providerChangePanel';

// The panels this page can show in #providerChangePanel. Both Gemini to GEiC
// variants use WebUiState.kPendingProviderChangeGeminiToGeic.
const enum ProviderChangePanelId {
  PENDING_GEMINI_TO_GEIC = 0,
  PENDING_GEMINI_TO_GEIC_PRIOR_USER = 1,
  NOTICE_GEIC_TO_GEMINI = 2,
}

interface ProviderChangePanel {
  header: string;
  // Each entry is shown as a separate paragraph. glic.html has three paragraph
  // elements (providerChangeBody1-3), so a body has at most three.
  body: string[];
  // Whether to show the continue button instead of the relaunch button.
  showContinueButton: boolean;
}

const PROVIDER_CHANGE_PANELS:
    Record<ProviderChangePanelId, ProviderChangePanel> = {
      [ProviderChangePanelId.PENDING_GEMINI_TO_GEIC]: {
        header: 'relaunchRequiredGeminiToGeicNoticeHeader',
        body: ['relaunchRequiredGeminiToGeicNotice'],
        showContinueButton: false,
      },
      // The provider switch notice's copy, followed by a relaunch prompt.
      [ProviderChangePanelId.PENDING_GEMINI_TO_GEIC_PRIOR_USER]: {
        header: 'providerSwitchNoticeGeminiToGeicHeader',
        body: [
          'providerSwitchNoticeGeminiToGeic1',
          'providerSwitchNoticeGeminiToGeic2',
          'relaunchRequiredGeminiToGeicPriorUserNotice',
        ],
        showContinueButton: false,
      },
      [ProviderChangePanelId.NOTICE_GEIC_TO_GEMINI]: {
        header: 'providerSwitchNoticeGeicToGeminiHeader',
        body: [
          'providerSwitchNoticeGeicToGemini1',
          'providerSwitchNoticeGeicToGemini2',
        ],
        showContinueButton: true,
      },
    };

interface StateDescriptor {
  onEnter?: () => void;
  onExit?: () => void;
  // Whether to try to reload the webview on open while in this state.
  reloadOnOpen?: boolean;
  // If this state is a failure the user can see, why the client is not
  // usable. Reported to the browser on entering the state. Absent for states
  // that are not failures, and for kError, whose cause is not recoverable
  // from the state and is passed to setState() instead.
  clientLoadErrorReason?: ClientLoadErrorReason;
}

// Web client unresponsiveness state tracking values for metrics reporting.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// Enum for specific stages of loading the web client, reported if loading times
// out.
// LINT.IfChange(LoadingStage)
export enum LoadingStage {
  NOT_LOADING = 0,
  AWAITING_PROFILE_READY = 1,
  AWAITING_COOKIE_SYNC = 2,
  LOADING_WEB_CLIENT = 3,
  AWAITING_NOTIFY_PANEL_WILL_OPEN = 4,
  MAX_VALUE = AWAITING_NOTIFY_PANEL_WILL_OPEN,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:LoadingStage,//tools/metrics/histograms/metadata/glic/histograms.xml:LoadingStage)

// Reasons for entering WebUiState.kError.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(PanelWebUiStateErrorReason)
export enum WebUiErrorReason {
  WEBVIEW_ERROR = 0,
  LOAD_ERROR = 1,
  COOKIE_SYNC_ERROR = 2,
  TIMEOUT_NOTIFY_PANEL_WILL_OPEN = 3,
  TIMEOUT_LOADING_CLIENT = 4,
  TIMEOUT_WARMED = 5,
  CLIENT_ERROR = 6,
  DEPRECATED_CLOSE_DEBUG_VIEW = 7,
  MAX_VALUE = DEPRECATED_CLOSE_DEBUG_VIEW,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:PanelWebUiStateErrorReason)

export class GlicAppController implements WebviewDelegate {
  loadingTimer: number|undefined;
  private isFreCompleted: boolean = loadTimeData.getBoolean('completedFre');

  // This is used to simulate no connection for tests.
  private simulateNoConnection: boolean =
      loadTimeData.getBoolean('simulateNoConnection');

  // Present only when loading or after loading is finished. Removed on error.
  private webview?: WebviewController;
  get webviewForTesting(): WebviewController|undefined {
    return this.webview;
  }
  private webviewPersistentState = new WebviewPersistentState();
  private loadSequence = 0;

  private profileReadyState: ProfileReadyState|undefined = undefined;
  private profileReadyInitialState = Promise.withResolvers<void>();
  // The relaunch panel to show, set if the instance that adopted this page was
  // created while a provider change was pending. Fixed for the page's
  // lifetime, and takes priority over the profile ready state.
  private pendingProviderChangePanel?: ProviderChangePanelId;
  // Whether the instance that adopted this page has a provider switch to tell
  // the user about. Cleared when the user continues, and takes priority over
  // the profile ready state until then.
  private hasProviderSwitchNotice = false;

  // Loading stage, affects metrics only.
  private loadingStage: LoadingStage = LoadingStage.NOT_LOADING;
  private loadingStageStartTimestampMs?: DOMHighResTimeStamp;

  private maxWaitTimeMs = kMaxWaitTimeMs;

  private panelStateKind: PanelStateKind = PanelStateKind.kHidden;

  // Why the client is currently unusable, or undefined if it is not in a
  // failure state. Held rather than reported immediately; see
  // `maybeReportClientLoadError()`.
  private clientLoadErrorReason: ClientLoadErrorReason|undefined;
  private clientLoadErrorReported = false;
  private showingSecurityInterstitial = false;

  state: WebUiState|undefined;
  // Last value reported to `pageHandler.onClientLoadFailed()`: `undefined`
  // before the first `setState()` call, or `null` when not in a failed state.
  private lastReportedLoadFailedReason: ClientLoadErrorReason|null|undefined;
  private readonly loadWaiters:
      Array<(result: {errorReason: ClientLoadErrorReason|null}) => void> = [];

  // When entering loading state, this represents the earliest timestamp at
  // which the UI can transition to the ready state. This ensures that the
  // loading UI isn't just a brief flash on screen.
  private earliestLoadingDismissTime: number|undefined;

  browserProxy: BrowserProxyImpl;

  constructor(browserProxy: BrowserProxyImpl) {
    this.browserProxy = browserProxy;

    window.addEventListener('online', () => {
      this.online();
    });
    window.addEventListener('offline', () => {
      if (!this.isOnline()) {
        this.offline();
      }
    });

    // Programmatically redirect focus to the embedded guest
    // webview if focus gets trapped on the orchestrator container
    // (document.body) while the guest panel is visible.
    window.addEventListener('focus', () => {
      const isGuestVisible = !$.guestPanel.hidden;
      const isFocusTrapped =
          document.activeElement === document.body || !document.activeElement;

      if (isGuestVisible && isFocusTrapped) {
        this.webview?.focus();
      }
    });

    if (this.isOnline()) {
      this.setState(WebUiState.kBeginLoad);
    } else {
      this.setState(WebUiState.kOffline);
    }
    $.profilePickerButton.addEventListener('click', () => {
      this.openProfilePicker();
    });
    $.reload.addEventListener('click', () => {
      this.reload();
    });
    $.disabledByAdminCloseButton.addEventListener('click', () => {
      this.browserProxy.pageHandler.closePanel();
    });
    $.disabledByAdminPanel.querySelector('a')?.addEventListener('click', () => {
      this.openDisabledByAdminLink();
    });
    $.locationMismatchHelpButton.addEventListener('click', () => {
      this.browserProxy.pageHandler.openHelpCenterTopicAndClosePanel(
          HelpCenterTopic.kLocationMismatch);
    });
    $.ineligibleAccountHelpButton.addEventListener('click', () => {
      this.browserProxy.pageHandler.openHelpCenterTopicAndClosePanel(
          HelpCenterTopic.kIneligibleAccount);
    });
    $.signInButton.addEventListener('click', () => {
      this.signIn();
    });
    $.relaunchButton.addEventListener('click', () => {
      this.browserProxy.pageHandler.relaunchForProviderChange();
    });
    $.continueButton.addEventListener('click', () => {
      this.continueFromProviderSwitchNotice();
    });
    $.showError.addEventListener('click', () => {
      this.showPanel('guestPanel');
    });

    this.browserProxy.preloadPageCallbackRouter.onGuestNavigationStarted
        .addListener(() => {
          this.onGuestNavigationStarted();
        });

    this.browserProxy.preloadPageCallbackRouter.onGuestNavigated.addListener(
        (url: string, isApiAllowed: boolean, pageType: GuestPageType,
         isInitialCommit: boolean) => {
          this.onGuestNavigated(url, isApiAllowed, pageType, isInitialCommit);
        });

    this.browserProxy.preloadPageCallbackRouter.onGuestMainPageLoaded
        .addListener(() => {
          this.onGuestMainPageLoaded();
        });

    this.browserProxy.preloadPageCallbackRouter.onGuestProcessGone.addListener(
        (reason: ClientLoadErrorReason) => {
          this.onGuestProcessGone(reason);
        });

    if (kShowErrorAllowed) {
      $.showError.hidden = false;
    }

    document.addEventListener('keydown', ev => {
      if (this.state !== WebUiState.kReady ||
          this.showingSecurityInterstitial) {
        if (ev.code === 'Escape') {
          ev.stopPropagation();
          ev.preventDefault();
          this.browserProxy.pageHandler.closePanel();
        }
      }
    });

    this.initializeIcons_();
  }

  onGuestProcessGone(reason: ClientLoadErrorReason): void {
    console.warn(`guest process gone. reason: ${reason}`);
    this.setErrorState(WebUiErrorReason.WEBVIEW_ERROR, reason);
  }

  onGuestNavigationStarted(): void {
    this.webview?.onGuestNavigationStarted();
    if (this.state === WebUiState.kGuestLoaded) {
      this.setState(
          loadTimeData.getBoolean('noLoader') ? WebUiState.kFinishLoading :
                                                WebUiState.kShowLoading);
    }
  }

  onGuestNavigated(
      url: string, isApiAllowed: boolean, pageType: GuestPageType,
      isInitialCommit: boolean): void {
    this.webview?.onGuestNavigated(
        url, isApiAllowed, pageType, isInitialCommit);
  }

  onGuestMainPageLoaded(): void {
    if (this.state === WebUiState.kHoldLoading) {
      this.setState(WebUiState.kReady);
      return;
    }
    if (this.state === WebUiState.kBeginLoad ||
        this.state === WebUiState.kShowLoading ||
        this.state === WebUiState.kFinishLoading) {
      this.setState(WebUiState.kGuestLoaded);
    }
  }

  webviewPageCommit(type: GuestPageType, isApiAllowed: boolean) {
    const wasShowingSecurityInterstitial = this.showingSecurityInterstitial;
    this.showingSecurityInterstitial = false;
    switch (type) {
      case GuestPageType.kLogin:
        this.cancelTimeout();
        $.guestPanel.classList.toggle('show-header', true);
        this.showPanel('guestPanel');
        break;
      case GuestPageType.kSecurityInterstitial:
        this.showingSecurityInterstitial = true;
        this.loadingStage = LoadingStage.NOT_LOADING;
        this.cancelTimeout();
        $.guestPanel.classList.toggle('show-header', true);
        this.showPanel('guestPanel');
        break;
      case GuestPageType.kGuestError:
        this.setState(WebUiState.kGuestError);
        break;
      case GuestPageType.kRegular:
        if (!isApiAllowed) {
          // The page came up, but the web client on it can never connect.
          this.setErrorState(
              WebUiErrorReason.LOAD_ERROR,
              ClientLoadErrorReason.kGuestApiNotAllowed);
          break;
        }
        $.guestPanel.classList.toggle('show-header', false);
        if (wasShowingSecurityInterstitial) {
          this.trackLoadingStageStart(LoadingStage.LOADING_WEB_CLIENT);
          // kSecurityInterstitial cancelled the loading timer without changing
          // this.state, and setState() is a no-op when this.state === newState.
          if (loadTimeData.getBoolean('noLoader')) {
            if (this.state === WebUiState.kFinishLoading) {
              this.finishLoading();
            } else {
              this.setState(WebUiState.kFinishLoading);
            }
          } else if (this.state === WebUiState.kShowLoading) {
            this.showLoading();
          } else {
            this.setState(WebUiState.kShowLoading);
          }
          break;
        }
        if (loadTimeData.getBoolean('reloadAfterNavigation')) {
          if (this.state === WebUiState.kReady ||
              this.state === WebUiState.kWarmed ||
              this.state === WebUiState.kGuestLoaded ||
              this.state === WebUiState.kGuestError) {
            this.setState(WebUiState.kBeginLoad);
          }
        }
        break;
      case GuestPageType.kOffline:
        this.setErrorState(
            WebUiErrorReason.LOAD_ERROR, ClientLoadErrorReason.kOffline);
        break;
      case GuestPageType.kLoadError:
        this.setErrorState(
            WebUiErrorReason.LOAD_ERROR,
            ClientLoadErrorReason.kGuestLoadFailed);
        break;
      case GuestPageType.kHttpClientError:
        this.setErrorState(
            WebUiErrorReason.LOAD_ERROR,
            ClientLoadErrorReason.kGuestHttpClientError);
        break;
      case GuestPageType.kHttpServerError:
        this.setErrorState(
            WebUiErrorReason.LOAD_ERROR,
            ClientLoadErrorReason.kGuestHttpServerError);
        break;
      case GuestPageType.kOriginBlocked:
        this.setErrorState(
            WebUiErrorReason.LOAD_ERROR,
            ClientLoadErrorReason.kGuestOriginBlocked);
        break;
      case GuestPageType.kDisabledByAdmin:
        this.webviewDeniedByAdmin();
        break;
      case GuestPageType.kSignInRequired:
        this.setState(WebUiState.kSignIn);
        break;
      default:
        assertNotReachedCase(type);
    }
  }

  webviewDeniedByAdmin() {
    $.disabledByAdminPanel.classList.toggle(
        'show-disabled-by-admin-link', true);
    this.setState(WebUiState.kDisabledByAdmin);
  }

  // `clientLoadErrorReason` is for states whose cause is not recoverable from
  // the state itself (kError); other failure states declare their cause on
  // their StateDescriptor. Pass null to report nothing at all.
  private setState(
      newState: WebUiState,
      clientLoadErrorReason?: ClientLoadErrorReason|null): void {
    // Clear in case we leave an interstitial via reload()/offline()/etc., since
    // a new <webview>'s initial commit does not call webviewPageCommit().
    this.showingSecurityInterstitial = false;
    if (this.state === newState) {
      return;
    }
    if (this.state) {
      this.states.get(this.state)!.onExit?.call(this);
    }
    this.state = newState;
    const descriptor = this.states.get(this.state)!;
    descriptor.onEnter?.call(this);
    this.browserProxy.pageHandler.onWebUiStateChanged(this.state);
    if (clientLoadErrorReason === undefined) {
      this.clientLoadErrorReason = descriptor.clientLoadErrorReason;
    } else {
      // An explicit null means this transition has nothing to report, and must
      // not fall back to the descriptor.
      this.clientLoadErrorReason =
          clientLoadErrorReason === null ? undefined : clientLoadErrorReason;
    }
    this.clientLoadErrorReported = false;
    this.maybeReportClientLoadError();
    const failedReason = this.currentClientLoadErrorReason();
    if (this.lastReportedLoadFailedReason !== failedReason) {
      this.lastReportedLoadFailedReason = failedReason;
      this.browserProxy.pageHandler.onClientLoadFailed(failedReason);
    }
    this.maybeResolveLoadWaiters();
  }

  private currentClientLoadErrorReason(): ClientLoadErrorReason|null {
    if (this.state === undefined || !this.hasClientLoadFailed(this.state)) {
      return null;
    }
    return this.clientLoadErrorReason ?? ClientLoadErrorReason.kUnknown;
  }

  // Whether `state` is one the client cannot leave without being reloaded.
  // Readiness is deliberately not reported: the browser decides that from the
  // web client connection, so the only states distinguished here are "still
  // on its way" and "gave up".
  private hasClientLoadFailed(state: WebUiState): boolean {
    switch (state) {
      case WebUiState.kUninitialized:
      case WebUiState.kBeginLoad:
      case WebUiState.kShowLoading:
      case WebUiState.kHoldLoading:
      case WebUiState.kFinishLoading:
      case WebUiState.kGuestLoaded:
      case WebUiState.kReady:
      case WebUiState.kWarmed:
      // An unresponsive client is left again by `webClientStateChanged()` on
      // the next kResponsive, without a reload, and the browser tracks
      // responsiveness itself through `WebClientState`.
      case WebUiState.kUnresponsive:
        return false;
      case WebUiState.kError:
      case WebUiState.kOffline:
      case WebUiState.kUnavailable:
      case WebUiState.kSignIn:
      case WebUiState.kGuestError:
      case WebUiState.kDisabledByAdmin:
      case WebUiState.kLocationMismatch:
      case WebUiState.kIneligibleAccount:
      case WebUiState.kPendingProviderChangeGeminiToGeic:
      case WebUiState.kProviderSwitchNoticeGeicToGemini:
        return true;
      default:
        assertNotReachedCase(state);
    }
  }

  // Reports the current failure cause to the browser, which is the single
  // place client load errors are recorded.
  //
  // Only failures the user can actually see are reported. A failure reached
  // while the panel is hidden (for example during warming) is retried when the
  // panel is next opened, see `intentToShow()`; if that retry succeeds the user
  // never saw an error, and the retry leaves the failure state, clearing
  // `clientLoadErrorReason` before the panel is shown. What survives to here is
  // a failure that is still on screen once the panel opens.
  private maybeReportClientLoadError(): void {
    if (this.clientLoadErrorReason === undefined ||
        this.clientLoadErrorReported ||
        this.panelStateKind === PanelStateKind.kHidden) {
      return;
    }
    this.clientLoadErrorReported = true;
    this.browserProxy.pageHandler.notifyClientLoadError(
        this.clientLoadErrorReason);
  }

  private isClientLoaded(): boolean {
    if (this.state === undefined || this.hasClientLoadFailed(this.state)) {
      return false;
    }
    const webClientState = this.webview?.getWebClientState().getCurrentValue();
    return webClientState === WebClientState.kResponsive ||
        webClientState === WebClientState.kUnresponsive;
  }

  private maybeResolveLoadWaiters(): void {
    if (this.state === undefined || this.loadWaiters.length === 0) {
      return;
    }
    const loaded = this.isClientLoaded();
    const errorReason = this.currentClientLoadErrorReason();
    if (!loaded && errorReason === null) {
      return;
    }
    for (const resolve of this.loadWaiters.splice(0)) {
      resolve({errorReason});
    }
  }

  // `clientLoadErrorReason` is null for the rare transition into kError that
  // is not a client load failure, and so is not worth recording.
  private setErrorState(
      reason: WebUiErrorReason,
      clientLoadErrorReason: ClientLoadErrorReason|null): void {
    // Only record the histogram if not already in the error state.
    if (this.state === WebUiState.kError) {
      return;
    }
    chrome.histograms.recordEnumerationValue(
        'Glic.PanelWebUiState.Error',
        reason,
        WebUiErrorReason.MAX_VALUE + 1,
    );
    if (!this.isFreCompleted) {
      chrome.histograms.recordEnumerationValue(
          'Glic.Fre.PanelWebUiState.Error',
          reason,
          WebUiErrorReason.MAX_VALUE + 1,
      );
    }
    this.setState(WebUiState.kError, clientLoadErrorReason);
  }

  private stateDescriptor(): StateDescriptor|undefined {
    return this.state !== undefined ? this.states.get(this.state) : undefined;
  }

  readonly states: Map<WebUiState, StateDescriptor> = new Map([
    [
      WebUiState.kBeginLoad,
      {onEnter: this.beginLoad, onExit: this.cancelTimeout},
    ],
    [
      WebUiState.kShowLoading,
      {onEnter: this.showLoading, onExit: this.cancelTimeout},
    ],
    [
      WebUiState.kHoldLoading,
      {onEnter: this.holdLoading, onExit: this.cancelTimeout},
    ],
    [
      WebUiState.kFinishLoading,
      {onEnter: this.finishLoading, onExit: this.cancelTimeout},
    ],
    [
      WebUiState.kGuestLoaded,
      {onEnter: this.guestLoaded, onExit: this.cancelTimeout},
    ],
    [
      WebUiState.kError,
      {
        reloadOnOpen: true,
        onEnter:
            () => {
              this.destroyWebview();
              this.showPanel('errorPanel');
            },
      },
    ],
    [
      WebUiState.kOffline,
      {
        clientLoadErrorReason: ClientLoadErrorReason.kOffline,
        onEnter:
            () => {
              this.destroyWebview();
              this.showPanel('offlinePanel');
            },
      },
    ],
    [
      WebUiState.kUnavailable,
      {
        clientLoadErrorReason: ClientLoadErrorReason.kUnavailable,
        reloadOnOpen: true,
        onEnter:
            () => {
              this.destroyWebview();
              this.showPanel('unavailablePanel');
            },
      },
    ],
    [
      WebUiState.kIneligibleAccount,
      {
        clientLoadErrorReason: ClientLoadErrorReason.kIneligibleAccount,
        reloadOnOpen: true,
        onEnter:
            () => {
              this.destroyWebview();
              this.showPanel('ineligibleAccountPanel');
            },
      },
    ],
    [
      WebUiState.kDisabledByAdmin,
      {
        clientLoadErrorReason: ClientLoadErrorReason.kDisabledByAdmin,
        reloadOnOpen: true,
        onEnter:
            () => {
              this.destroyWebview();
              this.showPanel('disabledByAdminPanel');
            },
      },
    ],
    [
      WebUiState.kLocationMismatch,
      {
        clientLoadErrorReason: ClientLoadErrorReason.kLocationMismatch,
        reloadOnOpen: true,
        onEnter:
            () => {
              this.destroyWebview();
              this.showPanel('locationMismatchPanel');
            },
      },
    ],
    [
      WebUiState.kPendingProviderChangeGeminiToGeic,
      {
        clientLoadErrorReason: ClientLoadErrorReason.kPendingProviderChange,
        onEnter:
            () => {
              this.destroyWebview();
              this.showProviderChangePanel(this.pendingProviderChangePanel!);
            },
      },
    ],
    [
      WebUiState.kProviderSwitchNoticeGeicToGemini,
      {
        clientLoadErrorReason: ClientLoadErrorReason.kProviderSwitchNotice,
        onEnter:
            () => {
              this.destroyWebview();
              this.showProviderChangePanel(
                  ProviderChangePanelId.NOTICE_GEIC_TO_GEMINI);
            },
      },
    ],
    [
      WebUiState.kWarmed,
      {
        onEnter: () => {
          $.guestPanel.classList.toggle('show-header', false);
          this.showPanel('guestPanel');
        },
      },
    ],
    [
      WebUiState.kReady,
      {
        onEnter: () => {
          this.trackLoadingStageEnd();
          $.guestPanel.classList.toggle('show-header', false);
          this.showPanel('guestPanel');
        },
      },
    ],
    [
      WebUiState.kUnresponsive,
      {
        reloadOnOpen: true,
        onEnter:
            () => {
              $.unresponsiveOverlay.classList.toggle('hidden', false);
            },
        onExit:
            () => {
              $.unresponsiveOverlay.classList.toggle('hidden', true);
            },
      },
    ],
    [
      WebUiState.kSignIn,
      {
        clientLoadErrorReason: ClientLoadErrorReason.kSignIn,
        reloadOnOpen: true,
        onEnter:
            () => {
              this.destroyWebview();
              this.showPanel('signInPanel');
            },
      },
    ],
    [
      WebUiState.kGuestError,
      {
        reloadOnOpen: true,
        onEnter:
            () => {
              $.guestPanel.classList.toggle('show-header', true);
              this.showPanel('guestPanel');
            },
      },
    ],
  ]);

  private cancelTimeout(): void {
    if (this.loadingTimer) {
      clearTimeout(this.loadingTimer);
      this.loadingTimer = undefined;
    }
  }

  private beginLoad(): void {
    // Wait a moment before showing the loading panel. When `noLoader` is
    // enabled (e.g. native loading placeholder), skip `kShowLoading` so the DOM
    // `#loadingPanel` stays hidden, while still advancing to `kFinishLoading`
    // so warming (`kWarmed`) and client load timeouts
    // (`TIMEOUT_LOADING_CLIENT`) remain active.
    if (!loadTimeData.getBoolean('noLoader')) {
      this.loadingTimer = setTimeout(() => {
        if (this.state === WebUiState.kWarmed ||
            this.state === WebUiState.kReady ||
            this.state === WebUiState.kGuestLoaded) {
          return;
        }
        this.setState(WebUiState.kShowLoading);
      }, kPreHoldLoadingTimeMs);
    } else {
      this.loadingTimer = setTimeout(() => {
        if (this.state === WebUiState.kWarmed ||
            this.state === WebUiState.kReady ||
            this.state === WebUiState.kGuestLoaded) {
          return;
        }
        this.setState(WebUiState.kFinishLoading);
      }, kPreHoldLoadingTimeMs + kMinHoldLoadingTimeMs);
    }

    this.load();
  }

  private trackLoadingStageStart(newStage: LoadingStage) {
    this.loadingStage = newStage;
    this.loadingStageStartTimestampMs = performance.now();
  }

  private trackLoadingStageEnd() {
    if (this.loadingStage === LoadingStage.NOT_LOADING) {
      return;
    }

    chrome.histograms.recordMediumTime(
        'Glic.Host.LoadingStageDuration.' +
            LoadingStage[this.getLoadingStage()],
        Math.floor(performance.now() - this.loadingStageStartTimestampMs!));
    this.loadingStage = LoadingStage.NOT_LOADING;
  }

  private getLoadingStage(): LoadingStage {
    return this.loadingStage;
  }

  private async load(): Promise<void> {
    this.destroyWebview();
    const currentLoadSequence = ++this.loadSequence;

    // profileReadyState isn't available right away. Wait until it's ready.
    this.trackLoadingStageStart(LoadingStage.AWAITING_PROFILE_READY);
    await this.profileReadyInitialState.promise;
    if (currentLoadSequence !== this.loadSequence ||
        this.hasClientLoadFailed(this.state!)) {
      return;
    }
    this.trackLoadingStageEnd();

    if (this.pendingProviderChangePanel !== undefined) {
      this.setState(WebUiState.kPendingProviderChangeGeminiToGeic);
      return;
    }
    if (this.hasProviderSwitchNotice) {
      this.setState(WebUiState.kProviderSwitchNoticeGeicToGemini);
      return;
    }

    const readyState = this.profileReadyState;
    assert(readyState !== undefined);
    switch (readyState) {
      case ProfileReadyState.kIneligible:
      case ProfileReadyState.kUnknownError:
        this.setState(WebUiState.kUnavailable);
        return;
      case ProfileReadyState.kIneligibleAccount:
        this.setState(WebUiState.kIneligibleAccount);
        return;
      case ProfileReadyState.kLocationMismatch:
        this.setState(WebUiState.kLocationMismatch);
        return;
      case ProfileReadyState.kDisabledByAdmin:
        $.disabledByAdminPanel.classList.toggle(
            'show-disabled-by-admin-link', false);
        this.setState(WebUiState.kDisabledByAdmin);
        return;
      case ProfileReadyState.kSignInRequired:
        this.setState(WebUiState.kSignIn);
        return;
      case ProfileReadyState.kReady:
        break;
      default:
        assertNotReachedCase(readyState);
    }

    // Blocking on cookie syncing here introduces latency, we should consider
    // ways to avoid it.
    this.trackLoadingStageStart(LoadingStage.AWAITING_COOKIE_SYNC);
    const {result} = this.browserProxy.glicPreloadHandler ?
        await this.browserProxy.glicPreloadHandler.prepareForClient() :
        await this.browserProxy.pageHandler.prepareForClient();
    if (currentLoadSequence !== this.loadSequence ||
        this.hasClientLoadFailed(this.state!)) {
      return;
    }
    this.trackLoadingStageEnd();

    switch (result) {
      case PrepareForClientResult.kSuccess:
        break;
      case PrepareForClientResult.kErrorResyncingCookies:
        console.warn('prepareForClient in beginLoad() failed.');
        this.setErrorState(
            WebUiErrorReason.COOKIE_SYNC_ERROR,
            ClientLoadErrorReason.kCookieSyncFailed);

        return;
      case PrepareForClientResult.kRequiresSignIn:
        this.setState(WebUiState.kSignIn);
        return;
      default:
        assertNotReachedCase(result);
    }

    // Load the web client only after cookie sync is complete.
    this.trackLoadingStageStart(LoadingStage.LOADING_WEB_CLIENT);
    this.webview = new WebviewController(
        $.webviewContainer, this.browserProxy, this,
        this.webviewPersistentState);
    this.webview.getWebClientState().subscribe(
        this.webClientStateChanged.bind(this));

    if (loadTimeData.getBoolean('noLoader')) {
      this.showPanel('guestPanel');
    }

    // Browser is expected to call client's notifyPanelWillOpen(), and then we
    // expect a call to webClientReady() when that finishes.
  }

  private showLoading(): void {
    if (this.state === WebUiState.kWarmed) {
      return;
    }
    this.showPanel('loadingPanel');
    this.earliestLoadingDismissTime = performance.now() + kMinHoldLoadingTimeMs;
    if (this.webview?.getWebClientState().getCurrentValue() ===
        WebClientState.kResponsive) {
      if (this.panelStateKind === PanelStateKind.kHidden) {
        this.setState(WebUiState.kWarmed);
        return;
      }
      this.setState(WebUiState.kHoldLoading);
      return;
    }
    // After kMinHoldLoadingTimeMs, transition to finish-loading or ready. Note
    // that we do not transition from show-loading to ready before the timeout.
    this.earliestLoadingDismissTime = performance.now() + kMinHoldLoadingTimeMs;
    this.loadingTimer = setTimeout(() => {
      if (this.state === WebUiState.kWarmed ||
          this.state === WebUiState.kReady ||
          this.state === WebUiState.kGuestLoaded) {
        return;
      }
      this.setState(WebUiState.kFinishLoading);
    }, kMinHoldLoadingTimeMs);
  }

  private holdLoading(): void {
    // The web client is ready, but we still wait for the remainder of
    // `kMinHoldLoadingTimeMs` before showing it, to allow the loading animation
    // to complete once.
    this.loadingTimer = setTimeout(() => {
      this.setState(WebUiState.kReady);
    }, Math.max(0, this.earliestLoadingDismissTime! - performance.now()));
  }

  private finishLoading(): void {
    if (this.state === WebUiState.kWarmed) {
      return;
    }
    if (this.panelStateKind === PanelStateKind.kHidden) {
      return;
    }
    this.startClientLoadTimeout();
  }

  private guestLoaded(): void {
    $.guestPanel.classList.toggle('show-header', false);
    this.showPanel('guestPanel');
    if (this.panelStateKind === PanelStateKind.kHidden) {
      return;
    }
    this.startClientLoadTimeout();
  }

  private startClientLoadTimeout(): void {
    // The web client is not yet ready, so wait for the remainder of
    // `maxWaitTimeMs`. Switch to error state at that time unless interrupted
    // by `webClientReady`.
    this.loadingTimer = setTimeout(() => {
      console.warn('Exceeded timeout waiting for client to load');
      this.setErrorState(
          WebUiErrorReason.TIMEOUT_LOADING_CLIENT,
          ClientLoadErrorReason.kClientLoadTimeout);

      if (this.state !== WebUiState.kReady) {
        chrome.histograms.recordEnumerationValue(
            'Glic.Host.LoadingTimedOut', this.getLoadingStage(),
            LoadingStage.MAX_VALUE + 1);
      }
      this.trackLoadingStageEnd();
    }, Math.max(0, this.maxWaitTimeMs - kMinHoldLoadingTimeMs));
  }

  expireClientLoadTimeoutForTesting(): void {
    assert(
        this.state === WebUiState.kBeginLoad ||
        this.state === WebUiState.kShowLoading ||
        this.state === WebUiState.kFinishLoading ||
        this.state === WebUiState.kGuestLoaded);
    this.maxWaitTimeMs = 0;
    if ((this.state === WebUiState.kFinishLoading ||
         this.state === WebUiState.kGuestLoaded) &&
        this.loadingTimer !== undefined) {
      this.cancelTimeout();
      this.startClientLoadTimeout();
    }
  }

  // Show one webUI panel and hide the others. The widget is resized to fit the
  // newly-visible content. If the guest panel is now visible, then its size
  // will be determined by the most recent resize request.
  private showPanel(id: PanelId): void {
    for (const panel of document.querySelectorAll<HTMLElement>('.panel')) {
      panel.hidden = panel.id !== id;
    }

    const panelStateKindSection = getRequiredElement('localPanels');
    panelStateKindSection.classList.toggle('hidden', id === 'guestPanel');

    // Focus the webview when the guest panel is shown, or the provider-change
    // dialog panel so screen readers announce it.
    // b/475260887: webview.focus() won't focus the client page if the
    // <webview> element is invisible (due to an ancestor element having
    // display: none or HTML hidden attribute).
    if (id === 'guestPanel') {
      this.webview?.focus();
    } else if (
        id === 'providerChangePanel' &&
        !$.providerChangePanel.contains(document.activeElement)) {
      $.providerChangePanel.focus();
    }
  }

  // Destroy the current webview if it exists. This is necessary because
  // webview does not support unloading content by setting src=""
  private destroyWebview(): void {
    // Invalidate any in-flight `load()` continuation awaiting profile readiness
    // or cookie sync, even if `<webview>` creation has not yet been reached.
    this.loadSequence++;
    if (!this.webview) {
      return;
    }
    this.webview.destroy();
    this.webview = undefined;
  }

  private online(): void {
    if (this.simulateNoConnection) {
      return;
    }
    if (this.state !== WebUiState.kOffline) {
      return;
    }
    this.setState(WebUiState.kBeginLoad);
  }

  private offline(): void {
    const allowedStates = [
      WebUiState.kBeginLoad,
      WebUiState.kShowLoading,
      WebUiState.kFinishLoading,
      WebUiState.kGuestLoaded,
    ];
    if (allowedStates.includes(this.state!)) {
      this.setState(WebUiState.kOffline);
    }
  }

  private startWarmedTimeout(): void {
    this.cancelTimeout();
    if (this.panelStateKind === PanelStateKind.kHidden) {
      return;
    }
    this.loadingTimer = setTimeout(() => {
      if (this.state === WebUiState.kWarmed) {
        this.setErrorState(
            WebUiErrorReason.TIMEOUT_WARMED,
            ClientLoadErrorReason.kWarmedTimeout);
      }
    }, this.maxWaitTimeMs);
  }

  webClientStateChanged(state: WebClientState): void {
    switch (state) {
      case WebClientState.kUninitialized:
        break;
      case WebClientState.kWarmed:
        if (this.state === WebUiState.kBeginLoad ||
            this.state === WebUiState.kFinishLoading ||
            this.state === WebUiState.kShowLoading ||
            this.state === WebUiState.kGuestLoaded) {
          this.cancelTimeout();
          this.setState(WebUiState.kWarmed);
          if (this.panelStateKind !== PanelStateKind.kHidden) {
            this.startWarmedTimeout();
          }
        }
        break;
      case WebClientState.kResponsive:
        if (this.state === WebUiState.kUnresponsive) {
          this.setState(WebUiState.kReady);
        }
        this.maybeResolveLoadWaiters();
        break;
      case WebClientState.kUnresponsive:
        break;
      case WebClientState.kError:
        this.setErrorState(
            WebUiErrorReason.CLIENT_ERROR, ClientLoadErrorReason.kClientError);
        break;
      default:
        assertNotReachedCase(state);
    }
  }

  // External entry points.

  close(): void {
    if (this.state === WebUiState.kReady) {
      this.browserProxy.pageHandler.closePanel();
    } else {
      // Reload in the background if user closes window while web client is not
      // ready. This is an escape hatch for situation where we're stuck in a
      // loading state caused by an error.
      this.browserProxy.pageHandler.closePanel().then(() => {
        this.reload();
      });
    }
  }

  // Called when the reload button is clicked.
  reload(): void {
    this.destroyWebview();
    if (this.state === WebUiState.kBeginLoad) {
      this.cancelTimeout();
      this.beginLoad();
      return;
    }
    // TODO: Allow the timeout on this load to be longer than the initial load.
    this.setState(WebUiState.kBeginLoad);
  }

  private openProfilePicker(): void {
    this.browserProxy.pageHandler.openProfilePickerAndClosePanel();
  }

  private signIn(): void {
    this.browserProxy.pageHandler.signInAndClosePanel();
  }

  // Called when this page is adopted by an instance that was created while a
  // provider change was pending. `priorUser` is whether the user had
  // already used the latched provider.
  showPendingProviderChange(priorUser: boolean): void {
    this.pendingProviderChangePanel = priorUser ?
        ProviderChangePanelId.PENDING_GEMINI_TO_GEIC_PRIOR_USER :
        ProviderChangePanelId.PENDING_GEMINI_TO_GEIC;
    this.setState(WebUiState.kPendingProviderChangeGeminiToGeic);
  }

  // Called when this page is adopted by an instance that has a provider switch
  // to tell the user about.
  showProviderSwitchNotice(): void {
    this.hasProviderSwitchNotice = true;
    this.setState(WebUiState.kProviderSwitchNoticeGeicToGemini);
  }

  // Called when the user continues from the provider switch notice. Loads the
  // client.
  private continueFromProviderSwitchNotice(): void {
    // Ignore a repeated click while the panel is still showing.
    if (!this.hasProviderSwitchNotice) {
      return;
    }
    this.browserProxy.pageHandler.acknowledgeProviderSwitchNotice();
    this.hideProviderSwitchNotice();
  }

  // Called when the provider switch notice is no longer due, e.g. because the
  // user continued from it in another instance. Loads the client.
  hideProviderSwitchNotice(): void {
    if (!this.hasProviderSwitchNotice) {
      return;
    }
    this.hasProviderSwitchNotice = false;
    this.reload();
  }

  // Shows the relaunch panel, which is shared by the relaunch prompt and the
  // provider switch notice. Sets the text and both buttons every time, since
  // the panel is reused.
  private showProviderChangePanel(id: ProviderChangePanelId): void {
    const {header, body, showContinueButton} = PROVIDER_CHANGE_PANELS[id];
    $.providerChangeHeadline.textContent = loadTimeData.getString(header);
    const paragraphs = [
      $.providerChangeBody1,
      $.providerChangeBody2,
      $.providerChangeBody3,
    ];
    paragraphs.forEach((paragraph, i) => {
      const key = body[i];
      paragraph.textContent = key ? loadTimeData.getString(key) : '';
      paragraph.hidden = !key;
    });
    $.relaunchButton.hidden = showContinueButton;
    $.continueButton.hidden = !showContinueButton;
    this.showPanel('providerChangePanel');
  }

  clientReadyStateChanged(ready: boolean): void {
    if (!ready) {
      return;
    }
    if (this.state === WebUiState.kBeginLoad ||
        this.state === WebUiState.kFinishLoading ||
        this.state === WebUiState.kGuestLoaded ||
        this.state === WebUiState.kWarmed) {
      this.cancelTimeout();
      this.trackLoadingStageEnd();
      this.setState(WebUiState.kReady);
    } else if (this.state === WebUiState.kShowLoading) {
      this.cancelTimeout();
      this.setState(WebUiState.kHoldLoading);
    } else if (this.state !== WebUiState.kHoldLoading) {
      this.setState(WebUiState.kReady);
    }
  }

  updatePageState(panelStateKind: PanelStateKind) {
    if (this.panelStateKind === panelStateKind) {
      return;
    }
    this.panelStateKind = panelStateKind;
    this.maybeReportClientLoadError();

    if (this.panelStateKind !== PanelStateKind.kHidden) {
      if (this.state === WebUiState.kWarmed) {
        this.startWarmedTimeout();
      } else if (
          (this.state === WebUiState.kFinishLoading ||
           this.state === WebUiState.kGuestLoaded) &&
          !this.loadingTimer) {
        this.startClientLoadTimeout();
      }
    }

    const panelStateKindSection = getRequiredElement('localPanels');
    panelStateKindSection.classList.toggle(
        'sidePanel', this.panelStateKind === PanelStateKind.kAttached);
    panelStateKindSection.classList.toggle(
        'floating', this.panelStateKind === PanelStateKind.kDetached);
  }

  zoom(zoomAction: ZoomAction) {
    this.webview?.zoom(zoomAction);
  }

  // Called before the WebUI is shown. If we're in an error state, automatically
  // try to reload.
  //
  // The browser withdraws the failure this page last reported when it asks to
  // show (see GlicPageHandler::NotifyWindowIntentToShow()), on the assumption
  // that the page is about to retry. A failure state that is not retried on
  // open has to be reported again, or the browser would wait on a load that is
  // not coming.
  intentToShow() {
    if (this.stateDescriptor()?.reloadOnOpen) {
      this.reload();
    } else if (this.lastReportedLoadFailedReason != null) {
      this.browserProxy.pageHandler.onClientLoadFailed(
          this.lastReportedLoadFailedReason);
    }
  }

  waitForLoad(): Promise<{errorReason: ClientLoadErrorReason | null}> {
    const {promise, resolve} = Promise.withResolvers<{
      errorReason: ClientLoadErrorReason | null,
    }>();
    this.loadWaiters.push(resolve);
    this.maybeResolveLoadWaiters();
    return promise;
  }

  setProfileReadyState(state: ProfileReadyState) {
    if (this.profileReadyState === state) {
      return;
    }
    const initialCall = this.profileReadyState === undefined;
    this.profileReadyState = state;

    if (initialCall) {
      // The initial state is handled in `beginLoad()`.
      this.profileReadyInitialState.resolve();
      return;
    }
    // The relaunch panel and the provider switch notice take priority over the
    // profile ready state.
    if (this.pendingProviderChangePanel !== undefined ||
        this.hasProviderSwitchNotice) {
      return;
    }
    switch (this.profileReadyState) {
      case ProfileReadyState.kUnknownError:
      case ProfileReadyState.kIneligible:
        this.setState(WebUiState.kUnavailable);
        break;
      case ProfileReadyState.kIneligibleAccount:
        this.setState(WebUiState.kIneligibleAccount);
        break;
      case ProfileReadyState.kLocationMismatch:
        this.setState(WebUiState.kLocationMismatch);
        break;
      case ProfileReadyState.kDisabledByAdmin:
        $.disabledByAdminPanel.classList.toggle(
            'show-disabled-by-admin-link', false);
        this.setState(WebUiState.kDisabledByAdmin);
        break;
      case ProfileReadyState.kSignInRequired:
        this.setState(WebUiState.kSignIn);
        break;
      case ProfileReadyState.kReady:
        if (this.stateDescriptor()?.reloadOnOpen) {
          this.setState(WebUiState.kBeginLoad);
        }
        break;
      default:
        assertNotReachedCase(this.profileReadyState);
    }
  }

  openDisabledByAdminLink(): void {
    this.browserProxy.pageHandler.openDisabledByAdminLinkAndClosePanel();
  }

  isOnline() {
    return loadTimeData.getBoolean('ignoreOfflineState') ?
        true :
        navigator.onLine && !this.simulateNoConnection;
  }

  private initializeIcons_() {
    const isRounded = loadTimeData.getBoolean('webuiRoundedIconsEnabled');
    const updateIcon =
        (panel: HTMLElement, roundedIcon: string, oldIcon: string) => {
          const el = panel.querySelector('cr-icon');
          if (el) {
            el.setAttribute('icon', isRounded ? roundedIcon : oldIcon);
          }
        };
    updateIcon($.offlinePanel, 'glic:wifi-off', 'glic:offline-old');
    updateIcon($.errorPanel, 'glic:error', 'glic:error-old');
    updateIcon(
        $.unavailablePanel, 'glic:person-alert', 'glic:person-alert-old');
    updateIcon(
        $.ineligibleAccountPanel, 'glic:do-not-touch',
        'glic:ineligible-account-old');
    updateIcon($.signInPanel, 'glic:person-alert', 'glic:person-alert-old');
    updateIcon(
        $.locationMismatchPanel, 'glic:location-on',
        'glic:location-mismatch-old');
  }
}
