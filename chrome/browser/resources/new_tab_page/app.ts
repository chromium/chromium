// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './logo.js';
import './ntp_searchbox.js';
import './left_hand_side.js';
import '/strings.m.js';

import {ColorChangeUpdater} from 'chrome://resources/cr_components/color_change_listener/colors_css_updater.js';
import {GlifAnimationState} from 'chrome://resources/cr_components/composebox/common.js';
import type {ComposeboxState} from 'chrome://resources/cr_components/composebox/common.js';
import type {ComposeboxVoiceSearchElement, VoicePermissionPromptState} from 'chrome://resources/cr_components/composebox/composebox_voice_search.js';
import {HelpBubbleMixinLit} from 'chrome://resources/cr_components/help_bubble/help_bubble_mixin_lit.js';
import type {SearchAnimatedGlowElement} from 'chrome://resources/cr_components/search/animated_glow.js';
import {SearchboxBrowserProxy} from 'chrome://resources/cr_components/searchbox/searchbox_browser_proxy.js';
import type {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {assert, assertNotReachedCase} from 'chrome://resources/js/assert.js';
import type {ClickInfo} from 'chrome://resources/js/browser_command.mojom-webui.js';
import {browserProxyFactory as browserCommandProxyFactory, Command} from 'chrome://resources/js/browser_command.mojom-webui.js';
import {hexColorToSkColor, skColorToRgba} from 'chrome://resources/js/color_utils.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {FuseboxAction} from 'chrome://resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
import {SearchboxOverride} from 'chrome://resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
import type {PageCallbackRouter as SearchboxPageCallbackRouter} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {ModelMode, ToolMode} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {SkColor} from 'chrome://resources/mojo/skia/public/mojom/skcolor.mojom-webui.js';

import type {ActionChipClickDetail} from './action_chips/action_chips.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import {BackgroundManager} from './background_manager.js';
import type {CustomizeButtonsDocumentCallbackRouter, CustomizeButtonsHandlerInterface} from './customize_buttons.mojom-webui.js';
import {browserProxyFactory as customizeButtonsProxyFactory, SidePanelOpenTrigger} from './customize_buttons.mojom-webui.js';
import {CustomizeChromeSection} from './customize_chrome.mojom-webui.js';
import {CustomizeDialogPage} from './customize_dialog_types.js';
import type {IframeElement} from './iframe.js';
import type {LogoElement} from './logo.js';
import {recordBoolean, recordDuration, recordEnumeration, recordLinearValue, recordSparseValueWithPersistentHash, recordVoiceAction, VoiceAction} from './metrics_utils.js';
import {ParentTrustedDocumentProxy} from './modules/microsoft_auth_frame_connector.js';
import type {Doodle, PageCallbackRouter, PageHandlerInterface, Theme} from './new_tab_page.mojom-webui.js';
import {browserProxyFactory as newTabPageProxyFactory, NtpBackgroundImageSource} from './new_tab_page.mojom-webui.js';
import type {NtpComposeboxElement} from './ntp_composebox.js';
import {BrowserPromoType, browserProxyFactory as ntpPromoProxyFactory, ShowNtpPromosResult} from './ntp_promo.mojom-webui.js';
import type {NtpSearchboxElement} from './ntp_searchbox.js';
import {$$, ActionChipsRetrievalState} from './utils.js';
import type {PageCallbackRouter as WidgetPlatformPageCallbackRouter, PageHandlerInterface as WidgetPlatformPageHandlerInterface, WidgetPlatformState} from './widget_platform.mojom-webui.js';
import {browserProxyFactory as widgetPlatformProxyFactory} from './widget_platform.mojom-webui.js';
import {WindowProxy} from './window_proxy.js';

enum ModuleLoadStatus {
  MODULE_LOAD_IN_PROGRESS = 0,
  MODULE_LOAD_NOT_ATTEMPTED = 1,
  MODULE_LOAD_COMPLETE = 2,
}

interface ExecutePromoBrowserCommandData {
  commandId: Command;
  clickInfo: ClickInfo;
}

interface CanShowPromoWithBrowserCommandData {
  frameType: string;
  messageType: string;
  commandId: Command;
}

/**
 * Elements on the NTP. This enum must match the numbering for NTPElement in
 * enums.xml. These values are persisted to logs. Entries should not be
 * renumbered, removed or reused.
 */
export enum NtpElement {
  OTHER = 0,
  BACKGROUND = 1,
  ONE_GOOGLE_BAR = 2,
  LOGO = 3,
  REALBOX = 4,
  MOST_VISITED = 5,
  MIDDLE_SLOT_PROMO = 6,  // Obsolete
  MODULE = 7,
  CUSTOMIZE = 8,  // Obsolete
  CUSTOMIZE_BUTTON = 9,
  CUSTOMIZE_DIALOG = 10,  // Obsolete
  WALLPAPER_SEARCH_BUTTON = 11,
  ACTION_CHIPS = 12,
  THREADS_RAIL = 13,
  MAX_VALUE = THREADS_RAIL,
}

/**
 * Customize Chrome entry points. This enum must match the numbering for
 * NtpCustomizeChromeEntryPoint in enums.xml. These values are persisted to
 * logs. Entries should not be renumbered, removed or reused.
 */
export enum NtpCustomizeChromeEntryPoint {
  CUSTOMIZE_BUTTON = 0,
  MODULE = 1,
  URL = 2,
  WALLPAPER_SEARCH_BUTTON = 3,
  MAX_VALUE = WALLPAPER_SEARCH_BUTTON,
}

/**
 * Defines the conditions that hide the wallpaper search button on the New Tab
 * Page.
 */
enum NtpWallpaperSearchButtonHideCondition {
  NONE = 0,
  BACKGROUND_IMAGE_SET = 1,
  THEME_SET = 2,
  MAX_VALUE = THEME_SET,
}

const CUSTOMIZE_URL_PARAM: string = 'customize';
const OGB_IFRAME_ORIGIN = 'chrome-untrusted://new-tab-page';
const MSAL_IFRAME_ORIGIN = 'chrome-untrusted://ntp-microsoft-auth';
const VOICE_QUERY_LENGTH_LIMIT = 120;
const VOICE_AUTO_SUBMIT_IDLE_TIMEOUT_MS = 3000;
const VOICE_MANUAL_SUBMIT_IDLE_TIMEOUT_MS = 10000;
const COMPOSEBOX_INERT_ALLOWLIST = [
  '#logo',
  '#searchboxContainer',
  '#voiceSearchDialog',
];
// NTP contents that share the focus-mode translate transition in app.css.
const FOCUS_MODE_CONTENT_SELECTOR =
    '#logo, #searchboxContainer, ntp-action-chips, #mostVisited';

export const CUSTOMIZE_CHROME_BUTTON_ELEMENT_ID =
    'CustomizeButtonsHandler::kCustomizeChromeButtonElementId';
export const CONTEXTUAL_ENTRYPOINT_ELEMENT_ID =
    'NewTabPageUI::kRealboxContextualEntrypointElementId';
export const WIDGET_PRESETS_CHIP_ELEMENT_ID =
    'NewTabPageUI::kWidgetPresetsChipElementId';

// The minimum width for the realbox to show its secondary side.
// 900px ~= 561px (max value for --ntp-search-box-width) * 1.5 + some margin.
const REALBOX_SECONDARY_SIDE_MIN_WIDTH_PX = 900;
// Only used if the threads rail is disabled. See observeRhsWrapperWidth_().
const realboxCanShowSecondarySideMediaQueryList =
    window.matchMedia(`(min-width: ${REALBOX_SECONDARY_SIDE_MIN_WIDTH_PX}px)`);

function recordClick(element: NtpElement) {
  recordEnumeration('NewTabPage.Click', element, NtpElement.MAX_VALUE + 1);
}

function recordCustomizeChromeOpen(element: NtpCustomizeChromeEntryPoint) {
  recordEnumeration(
      'NewTabPage.CustomizeChromeOpened', element,
      NtpCustomizeChromeEntryPoint.MAX_VALUE + 1);
}

function recordShowBrowserPromosResult(result: ShowNtpPromosResult) {
  recordEnumeration(
      'UserEducation.NtpPromos.ShowResult', result,
      ShowNtpPromosResult.MAX_VALUE + 1);
}

const PERMISSION_PROMPT_CSS_CLASS = 'permission-prompt-showing';

const AppElementBase = HelpBubbleMixinLit(I18nMixinLit(CrLitElement));

export interface AppElement {
  $: {
    oneGoogleBarClipPath: HTMLElement,
    logo: LogoElement,
    searchbox: NtpSearchboxElement,
    rhsWrapper: HTMLElement,
    rhsContent: HTMLElement,
  };
}

export class AppElement extends AppElementBase {
  static get is() {
    return 'ntp-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      // =======================================================================
      // Public properties
      // =======================================================================

      /**
       * Whether the secondary side can be shown based on the feature state and
       * the width available to the dropdown for the ntp searchbox.
       */
      realboxCanShowSecondarySide: {
        type: Boolean,
        reflect: true,
      },

      composeButtonEnabled: {type: Boolean},
      composeboxEnabled: {type: Boolean},

      hasVoiceSearchError: {type: Boolean},

      // =======================================================================
      // Protected properties
      // =======================================================================

      oneGoogleBarIframePath_: {type: String},
      oneGoogleBarLoaded_: {type: Boolean},
      doodle_: {type: Object},
      theme_: {type: Object},
      showCustomize_: {type: Boolean},
      showCustomizeChromeText_: {type: Boolean},
      showWallpaperSearch_: {type: Boolean},
      showVoiceSearchOverlay_: {type: Boolean},
      showVoiceSearchScrim_: {
        type: Boolean,
        reflect: true,
      },

      voiceSearchTranscript_: {type: String},
      voiceSearchReceivedSpeech_: {type: Boolean},
      voiceSearchListening_: {type: Boolean},
      voiceQueryLengthLimit_: {type: Number},
      voiceAutoSubmitIdleTimeoutMs_: {type: Number},
      voiceManualSubmitIdleTimeoutMs_: {type: Number},
      searchboxCallbackRouter_: {type: Object},

      showBackgroundImage_: {
        reflect: true,
        type: Boolean,
      },

      backgroundImageAttribution1_: {type: String},
      backgroundImageAttribution2_: {type: String},
      backgroundImageAttributionUrl_: {type: String},

      // Used in cr-searchbox component via host-context.
      colorSourceIsBaseline: {type: Boolean},
      logoColor_: {type: Object},
      singleColoredLogo_: {type: Boolean},

      realboxShown_: {type: Boolean},

      /**
       * Whether the composebox has been opened at least once.
       */
      wasComposeboxOpened_: {type: Boolean},

      showLensUploadDialog_: {type: Boolean},

      showComposebox_: {
        type: Boolean,
        reflect: true,
      },

      browserPromoType_: {type: Number},
      showBrowserPromo_: {type: Boolean},

      modulesShownToUser: {
        type: Boolean,
        reflect: true,
      },

      microsoftAuthIframePath_: {type: String},

      /**
       * Whether the initial module load completed with modules. Used to record
       * when the modules are shown.
       */
      modulesLoaded_: {type: Boolean},

      /**
       * If true, renders additional elements that were not deemed crucial to
       * to show up immediately on load.
       */
      lazyRender_: {type: Boolean},

      scrolledToTop_: {type: Boolean},

      wallpaperSearchButtonAnimationEnabled_: {type: Boolean},
      wallpaperSearchButtonEnabled_: {type: Boolean},
      showWallpaperSearchButton_: {type: Boolean},
      isFooterVisible_: {type: Boolean},

      ntpRealboxNextEnabled_: {
        type: Boolean,
        reflect: true,
      },

      maxTilesInCollapsedState_: {type: Number},
      maxShortcutsInExpandedState_: {type: Number},
      maxMostVisitedTilesInExpandedState_: {type: Number},
      maxEnterpriseShortcuts_: {type: Number},
      containerFocused_: {type: Boolean},
      composeboxFocused_: {type: Boolean},
      pageContentHidden_: {
        type: Boolean,
        reflect: true,
      },

      /**
       * Whether the scrim is shown in Realbox Next.
       */
      showScrim_: {
        type: Boolean,
        reflect: true,
      },

      contextMenuGlifAnimationState_: {type: String},
      undoToastCallback_: {type: Object},
      undoToastMessage_: {type: String},

      /**
       * Whether to show the AIM threads rail when composebox is open.
       */
      enableThreadsRail_: {
        type: Boolean,
        reflect: true,
      },

      rhsWidth_: {type: Number},
      browseWidgetsDismissed_: {type: Boolean},
      focusModeEnabled_: {type: Boolean, reflect: true},

      // =======================================================================
      // Private properties
      // =======================================================================

      selectedCustomizeDialogPage_: {type: String},
      modulesLoadedStatus_: {
        type: Number,
        reflect: true,
      },
      onboardingLoaded_: {type: Boolean},
      onboardingShown_: {type: Boolean},

      energyEffectEnabled_: {type: Boolean, reflect: true},
      energyEffectAnimationEnabled_: {type: Boolean, reflect: true},
      energyEffectVariant_: {type: String, reflect: true},
    };
  }

  accessor hasVoiceSearchError = false;
  accessor realboxCanShowSecondarySide: boolean = false;
  accessor composeButtonEnabled: boolean =
      loadTimeData.getBoolean('searchboxShowComposeEntrypoint');
  accessor composeboxEnabled: boolean =
      loadTimeData.getBoolean('searchboxShowComposebox');

  protected accessor oneGoogleBarIframePath_: string|undefined;
  protected accessor oneGoogleBarLoaded_: boolean = false;
  // `undefined` until <ntp-logo>'s `getDoodle()` resolves to a Doodle or null.
  protected accessor doodle_: Doodle|null|undefined = undefined;
  protected accessor theme_: Theme|null = null;
  protected accessor showCustomize_: boolean = false;
  protected accessor showCustomizeChromeText_: boolean = false;
  protected accessor showWallpaperSearch_: boolean = false;
  protected accessor showVoiceSearchOverlay_: boolean = false;
  protected accessor showVoiceSearchScrim_: boolean = false;
  protected readonly voiceSearchCoherenceAnySearchboxExperimentEnabled_:
      boolean = loadTimeData.getBoolean(
                    'voiceSearchCoherenceAnySearchboxExperimentEnabled') ||
      loadTimeData.getBoolean(
          'voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled');
  protected readonly voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled_:
      boolean = loadTimeData.getBoolean(
          'voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled');
  protected readonly voiceSearchCoherenceRealboxAutoEndpointEnabled_: boolean =
      loadTimeData.getBoolean('voiceSearchCoherenceRealboxAutoEndpointEnabled');
  protected readonly voiceSearchCoherenceRealboxHelperTextEnabled_: boolean =
      loadTimeData.getBoolean('voiceSearchCoherenceRealboxHelperTextEnabled');
  // `true` only on Android, where voice search uses Android's speech recognizer
  // (see new_tab_page_ui.cc).
  protected readonly androidSpeechRecognition_: boolean =
      loadTimeData.getBoolean('androidSpeechRecognition');

  protected accessor voiceSearchTranscript_: string = '';
  protected accessor voiceSearchReceivedSpeech_: boolean = false;
  protected accessor voiceSearchListening_: boolean = false;
  protected accessor voiceQueryLengthLimit_: number = VOICE_QUERY_LENGTH_LIMIT;
  protected accessor voiceAutoSubmitIdleTimeoutMs_: number =
      VOICE_AUTO_SUBMIT_IDLE_TIMEOUT_MS;
  protected accessor voiceManualSubmitIdleTimeoutMs_: number =
      VOICE_MANUAL_SUBMIT_IDLE_TIMEOUT_MS;
  protected accessor showBackgroundImage_: boolean = false;
  protected accessor backgroundImageAttribution1_: string = '';
  protected accessor backgroundImageAttribution2_: string = '';
  protected accessor backgroundImageAttributionUrl_: string = '';
  protected accessor colorSourceIsBaseline: boolean = false;
  private accessor logoColor_: SkColor|null = null;
  protected accessor singleColoredLogo_: boolean = false;
  protected accessor realboxShown_: boolean = false;
  private accessor wasComposeboxOpened_: boolean = false;
  protected accessor showLensUploadDialog_: boolean = false;
  protected accessor showComposebox_: boolean = false;
  protected readonly caretAnimationsEnabled_: boolean =
      loadTimeData.getBoolean('caretAnimationEnabled');
  protected readonly smartTabSharingVisible_: boolean =
      loadTimeData.getBoolean('composeboxSmartTabSharingVisible');
  protected readonly contextManagementInComposeboxEnabled_: boolean =
      loadTimeData.getBoolean('contextManagementInComposeboxEnabled');
  protected readonly logoEnabled_: boolean =
      loadTimeData.getBoolean('logoEnabled');
  protected readonly oneGoogleBarEnabled_: boolean =
      loadTimeData.getBoolean('oneGoogleBarEnabled');
  protected readonly shortcutsEnabled_: boolean =
      loadTimeData.getBoolean('shortcutsEnabled');
  protected readonly shortcutsReorderEnabled_: boolean =
      loadTimeData.getBoolean('ntpShortcutsReorderEnabled');
  protected readonly modulesEnabled_: boolean =
      loadTimeData.getBoolean('modulesEnabled');
  private accessor browserPromoType_: BrowserPromoType =
      BrowserPromoType.kDisabled;
  private accessor showBrowserPromo_: boolean = false;
  protected accessor modulesShownToUser: boolean = false;
  protected readonly microsoftModuleEnabled_: boolean =
      loadTimeData.getBoolean('microsoftModuleEnabled');
  protected accessor microsoftAuthIframePath_: string = MSAL_IFRAME_ORIGIN;
  protected readonly multiLineEnabled_: boolean =
      loadTimeData.getBoolean('multiLineEnabled');
  private accessor modulesLoaded_: boolean = false;
  protected accessor lazyRender_: boolean = false;
  protected accessor scrolledToTop_: boolean = true;
  protected accessor wallpaperSearchButtonAnimationEnabled_: boolean =
      loadTimeData.getBoolean('wallpaperSearchButtonAnimationEnabled');
  private accessor wallpaperSearchButtonEnabled_: boolean =
      loadTimeData.getBoolean('wallpaperSearchButtonEnabled');
  protected accessor showWallpaperSearchButton_: boolean = false;
  protected readonly isActionChipsVisible_: boolean =
      loadTimeData.getBoolean('actionChipsEnabled');
  protected accessor isFooterVisible_: boolean = false;
  protected accessor ntpRealboxNextEnabled_: boolean =
      loadTimeData.getBoolean('ntpRealboxNextEnabled');
  protected readonly searchboxCyclingPlaceholders_: boolean =
      loadTimeData.getBoolean('searchboxCyclingPlaceholders');
  protected readonly ntpNextFeaturesEnabled_: boolean =
      loadTimeData.getBoolean('ntpNextFeaturesEnabled');
  protected readonly widgetPlatformEnabled_: boolean =
      loadTimeData.getBoolean('widgetPlatformEnabled');
  protected readonly onboardingBannerEnabled_: boolean =
      this.widgetPlatformEnabled_ && this.modulesEnabled_;
  protected accessor maxTilesInCollapsedState_: number =
      loadTimeData.getInteger('maxTilesInCollapsedState');
  protected accessor maxShortcutsInExpandedState_: number =
      loadTimeData.getInteger('maxShortcutsInExpandedState');
  protected accessor maxMostVisitedTilesInExpandedState_: number =
      loadTimeData.getInteger('maxMostVisitedTilesInExpandedState');
  protected accessor maxEnterpriseShortcuts_: number =
      loadTimeData.getInteger('maxEnterpriseShortcuts');
  private accessor containerFocused_: boolean = false;
  protected accessor composeboxFocused_: boolean = false;
  protected accessor pageContentHidden_: boolean = false;
  protected readonly composeboxOutsideClickEnabled_: boolean =
      loadTimeData.getBoolean('composeboxRealboxOutsideClick');
  protected accessor showScrim_: boolean = false;
  private realboxContextMenuAnimationAllowed_: boolean = false;
  protected accessor contextMenuGlifAnimationState_: GlifAnimationState =
      GlifAnimationState.INELIGIBLE;
  private accessor undoToastCallback_: (() => void)|null = null;
  protected accessor undoToastMessage_: string|null = null;
  protected accessor enableThreadsRail_: boolean =
      loadTimeData.getBoolean('enableThreadsRail');
  protected accessor energyEffectEnabled_: boolean =
      loadTimeData.getBoolean('energyEffectEnabled');
  protected accessor energyEffectAnimationEnabled_: boolean =
      loadTimeData.getBoolean('energyEffectAnimationEnabled');
  protected accessor energyEffectVariant_: string =
      loadTimeData.getString('energyEffectVariant');
  protected readonly showCustomizeButton_: boolean =
      loadTimeData.getBoolean('showCustomizeButton');
  private contextMenuAnimationLimitingEnabled_: boolean =
      loadTimeData.getBoolean('contextMenuAnimationLimitingEnabled');
  protected accessor searchboxCallbackRouter_: SearchboxPageCallbackRouter;
  protected accessor rhsWidth_: number|null = null;
  private accessor browseWidgetsDismissed_: boolean =
      loadTimeData.getBoolean('browseWidgetsDismissed');
  protected accessor focusModeEnabled_: boolean = this.widgetPlatformEnabled_ &&
      loadTimeData.valueExists('focusModeEnabled') &&
      loadTimeData.getBoolean('focusModeEnabled');

  private voiceSearchActivatedByKeyboard_: boolean = false;
  private accessor selectedCustomizeDialogPage_: string|null = null;
  private accessor modulesLoadedStatus_: ModuleLoadStatus =
      ModuleLoadStatus.MODULE_LOAD_IN_PROGRESS;
  private accessor onboardingLoaded_: boolean = !this.onboardingBannerEnabled_;
  private accessor onboardingShown_: boolean = false;
  private callbackRouter_: PageCallbackRouter;
  private pageHandler_: PageHandlerInterface;
  private customizeButtonsCallbackRouter_:
      CustomizeButtonsDocumentCallbackRouter;
  private customizeButtonsHandler_: CustomizeButtonsHandlerInterface;
  private widgetPlatformCallbackRouter_:
      WidgetPlatformPageCallbackRouter|null = null;
  private widgetPlatformHandler_: WidgetPlatformPageHandlerInterface|null =
      null;
  private backgroundManager_: BackgroundManager;
  private connectMicrosoftAuthToParentDocumentListenerId_: number|null = null;
  private setThemeListenerId_: number|null = null;
  private setCustomizeChromeSidePanelVisibilityListener_: number|null = null;
  private setWallpaperSearchButtonVisibilityListener_: number|null = null;
  private footerVisibilityUpdatedListener_: number|null = null;
  private setWidgetPlatformStateListenerId_: number|null = null;
  private setFocusModeEnabledListenerId_: number|null = null;
  private eventTracker_: EventTracker = new EventTracker();
  private shouldPrintPerformance_: boolean = false;
  private backgroundImageLoadStartEpoch_: number = 0;
  private backgroundImageLoadStart_: number = 0;
  private showWebstoreToastListenerId_: number|null = null;
  private pendingUndoToasts_: Array<{message: string, undo: () => void}> = [];
  private rhsWrapperResizeObserver_: ResizeObserver|null = null;
  private browserPromoTypePromise_: Promise<void>;

  constructor() {
    performance.mark('app-creation-start');
    super();
    this.callbackRouter_ = newTabPageProxyFactory.getInstance().callbackRouter;
    this.searchboxCallbackRouter_ =
        SearchboxBrowserProxy.getInstance().callbackRouter;
    this.pageHandler_ = newTabPageProxyFactory.getInstance().handler;
    this.customizeButtonsCallbackRouter_ =
        customizeButtonsProxyFactory.getInstance().callbackRouter;
    this.customizeButtonsHandler_ =
        customizeButtonsProxyFactory.getInstance().handler;
    this.backgroundManager_ = BackgroundManager.getInstance();
    this.browserPromoTypePromise_ = this.initializeBrowserPromoType_();
    this.shouldPrintPerformance_ =
        new URLSearchParams(location.search).has('print_perf');

    this.oneGoogleBarIframePath_ = (() => {
      const params = new URLSearchParams();
      params.set(
          'paramsencoded', btoa(window.location.search.replace(/^[?]/, '&')));
      return `${OGB_IFRAME_ORIGIN}/one-google-bar?${params}`;
    })();

    this.showCustomize_ =
        WindowProxy.getInstance().url.searchParams.has(CUSTOMIZE_URL_PARAM);

    this.selectedCustomizeDialogPage_ =
        WindowProxy.getInstance().url.searchParams.get(CUSTOMIZE_URL_PARAM);

    if (!this.enableThreadsRail_) {
      this.realboxCanShowSecondarySide =
          realboxCanShowSecondarySideMediaQueryList.matches;
    }

    /**
     * Initialized with the start of the performance timeline in case the
     * background image load is not triggered by JS.
     */
    this.backgroundImageLoadStartEpoch_ = performance.timeOrigin;

    recordLinearValue(
        'NewTabPage.Height',
        /*min=*/ 1,
        /*max=*/ 1000,
        /*buckets=*/ 200,
        /*value=*/ Math.floor(window.innerHeight));
    recordLinearValue(
        'NewTabPage.Width',
        /*min=*/ 1,
        /*max=*/ 1920,
        /*buckets=*/ 384,
        /*value=*/ Math.floor(window.innerWidth));

    ColorChangeUpdater.forDocument().start();

    window.navigator.virtualKeyboard.overlaysContent = true;
  }

  override connectedCallback() {
    super.connectedCallback();
    this.toggleAttribute(
        'widget-platform-enabled', this.widgetPlatformEnabled_);
    if (!this.enableThreadsRail_) {
      realboxCanShowSecondarySideMediaQueryList.addEventListener(
          'change', this.onRealboxCanShowSecondarySideChanged_);
    } else if (this.hasUpdated) {
      this.observeRhsWrapperWidth_();
    }

    // Listen for chrome-untrusted://ntp-microsoft-auth iframe trying to
    // connect to the NTP.
    this.connectMicrosoftAuthToParentDocumentListenerId_ =
        this.callbackRouter_.connectToParentDocument.addListener(
            childDocumentRemote => {
              ParentTrustedDocumentProxy.setInstance(childDocumentRemote);
            });

    this.setThemeListenerId_ =
        this.callbackRouter_.setTheme.addListener(theme => {
          if (!this.theme_) {
            this.onThemeLoaded_(theme);
          }
          performance.measure('theme-set');
          this.theme_ = theme;
        });
    this.setCustomizeChromeSidePanelVisibilityListener_ =
        this.customizeButtonsCallbackRouter_
            .setCustomizeChromeSidePanelVisibility.addListener(visible => {
              this.showCustomize_ = visible;
              if (!visible) {
                this.showWallpaperSearch_ = false;
              }
            });
    this.showWebstoreToastListenerId_ =
        this.callbackRouter_.showWebstoreToast.addListener(() => {
          if (this.showCustomize_) {
            const toast = $$<CrToastElement>(this, '#webstoreToast');
            if (toast) {
              toast.hidden = false;
              toast.show();
            }
          }
        });
    this.setWallpaperSearchButtonVisibilityListener_ =
        this.callbackRouter_.setWallpaperSearchButtonVisibility.addListener(
            visible => {
              // Hides the wallpaper search button if the browser indicates that
              // it should be hidden.
              // Note: We don't resurface the button later even if the browser
              // says we should, to avoid issues if Customize Chrome doesn't
              // have the wallpaper search element yet.
              if (!visible) {
                this.wallpaperSearchButtonEnabled_ = visible;
              }
            });

    this.footerVisibilityUpdatedListener_ =
        this.callbackRouter_.footerVisibilityUpdated.addListener(visible => {
          this.isFooterVisible_ = visible;
        });
    this.pageHandler_.updateFooterVisibility();

    if (this.widgetPlatformEnabled_) {
      const widgetPlatformProxy = widgetPlatformProxyFactory.getInstance();
      this.widgetPlatformCallbackRouter_ = widgetPlatformProxy.callbackRouter;
      this.widgetPlatformHandler_ = widgetPlatformProxy.handler;
      // Initial state comes from loadTimeData; WidgetPlatformProxy fetches the
      // initial snapshot so we avoid a duplicate updateWidgetPlatformState()
      // call.
      this.setWidgetPlatformStateListenerId_ =
          this.widgetPlatformCallbackRouter_.setWidgetPlatformState.addListener(
              (state: WidgetPlatformState) => {
                this.browseWidgetsDismissed_ = state.browseWidgetsDismissed;
              });
      this.setFocusModeEnabledListenerId_ =
          this.widgetPlatformCallbackRouter_.setFocusModeEnabled.addListener(
              enabled => {
                this.focusModeEnabled_ = enabled;
              });
      this.widgetPlatformHandler_.updateFocusModeEnabled();
    }
    // Open Customize Chrome if there are Customize Chrome URL params.
    if (this.showCustomize_) {
      this.setCustomizeChromeSidePanelVisible_(this.showCustomize_);
      recordCustomizeChromeOpen(NtpCustomizeChromeEntryPoint.URL);
    }
    this.eventTracker_.add(window, 'message', (event: MessageEvent) => {
      const data = event.data;
      // Something in OneGoogleBar is sending a message that is received here.
      // Need to ignore it.
      if (typeof data !== 'object') {
        return;
      }
      if ('frameType' in data && data.frameType === 'one-google-bar' &&
          event.origin === OGB_IFRAME_ORIGIN) {
        this.handleOneGoogleBarMessage_(event);
      }
    });
    this.eventTracker_.add(window, 'keydown', this.onWindowKeydown_.bind(this));
    this.eventTracker_.add(
        window, 'click', this.onWindowClick_.bind(this), /*capture=*/ true);
    this.eventTracker_.add(
        WindowProxy.getInstance().matchMedia('(prefers-color-scheme: dark)'),
        'change', (e: MediaQueryListEvent) => {
          if (e.matches) {
            this.updateOneGoogleBarAppearance_();
          }
        });
    if (loadTimeData.getString('backgroundImageUrl')) {
      this.backgroundManager_.getBackgroundImageLoadTime().then(
          time => {
            const duration = time - this.backgroundImageLoadStartEpoch_;
            recordDuration(
                'NewTabPage.Images.ShownTime.BackgroundImage', duration);
            if (this.shouldPrintPerformance_) {
              this.printPerformanceDatum_(
                  'background-image-load', this.backgroundImageLoadStart_,
                  duration);
              this.printPerformanceDatum_(
                  'background-image-loaded',
                  this.backgroundImageLoadStart_ + duration);
            }
          },
          () => {
              // Ignore. Failed to capture background image load time.
          });
    }
    FocusOutlineManager.forDocument(document);
    if (this.composeButtonEnabled) {
      recordBoolean('NewTabPage.ComposeEntrypoint.Shown', true);
      this.pageHandler_.incrementComposeButtonShownCount();
    }

    this.initializeContextMenuAnimationState_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    realboxCanShowSecondarySideMediaQueryList.removeEventListener(
        'change', this.onRealboxCanShowSecondarySideChanged_);
    this.rhsWrapperResizeObserver_?.disconnect();

    this.callbackRouter_.removeListener(
        this.connectMicrosoftAuthToParentDocumentListenerId_!);
    this.callbackRouter_.removeListener(this.setThemeListenerId_!);
    this.callbackRouter_.removeListener(this.showWebstoreToastListenerId_!);
    this.callbackRouter_.removeListener(
        this.setWallpaperSearchButtonVisibilityListener_!);
    this.customizeButtonsCallbackRouter_.removeListener(
        this.setCustomizeChromeSidePanelVisibilityListener_!);
    this.callbackRouter_.removeListener(this.footerVisibilityUpdatedListener_!);
    if (this.setWidgetPlatformStateListenerId_ !== null) {
      this.widgetPlatformCallbackRouter_?.removeListener(
          this.setWidgetPlatformStateListenerId_);
      this.setWidgetPlatformStateListenerId_ = null;
    }
    if (this.setFocusModeEnabledListenerId_ !== null) {
      this.widgetPlatformCallbackRouter_?.removeListener(
          this.setFocusModeEnabledListenerId_);
      this.setFocusModeEnabledListenerId_ = null;
    }
    this.eventTracker_.removeAll();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;

    if (changedPrivateProperties.has('theme_')) {
      this.showBackgroundImage_ = this.computeShowBackgroundImage_();
      this.backgroundImageAttribution1_ =
          this.computeBackgroundImageAttribution1_();
      this.backgroundImageAttribution2_ =
          this.computeBackgroundImageAttribution2_();
      this.backgroundImageAttributionUrl_ =
          this.computeBackgroundImageAttributionUrl_();
      this.colorSourceIsBaseline = this.computeColorSourceIsBaseline();
      this.logoColor_ = this.computeLogoColor_();
      this.singleColoredLogo_ = this.computeSingleColoredLogo_();
    }

    // theme_, showLensUploadDialog_
    this.realboxShown_ = this.computeRealboxShown_();

    // modulesLoadedStatus_
    this.modulesLoaded_ = this.computeModulesLoaded_();

    // wallpaperSearchButtonEnabled_, showBackgroundImage_, backgroundColor_
    this.showWallpaperSearchButton_ = this.computeShowWallpaperSearchButton_();

    // showWallpaperSearchButton_, showBackgroundImage_
    this.showCustomizeChromeText_ = this.computeShowCustomizeChromeText_();

    // focusModeEnabled_, onboardingLoaded_, onboardingShown_,
    // modulesEnabled_, modulesShownToUser, modulesLoadedStatus_
    this.showBrowserPromo_ = this.computeShowBrowserPromo_();

    if ((changedPrivateProperties.has('modulesLoadedStatus_') ||
         changedPrivateProperties.has('onboardingLoaded_')) &&
        this.modulesLoadedStatus_ !==
            ModuleLoadStatus.MODULE_LOAD_IN_PROGRESS &&
        this.onboardingLoaded_) {
      this.recordBrowserPromoMetrics_();
    }

    if (changedPrivateProperties.has('showVoiceSearchOverlay_')) {
      this.showVoiceSearchScrim_ =
          this.voiceSearchCoherenceAnySearchboxExperimentEnabled_ &&
          this.showVoiceSearchOverlay_;
    }

    if (this.composeboxOutsideClickEnabled_ &&
        changedPrivateProperties.has('showComposebox_') &&
        !this.showComposebox_) {
      this.composeboxFocused_ = false;
    }

    if (changedPrivateProperties.has(
            this.composeboxOutsideClickEnabled_ ? 'composeboxFocused_' :
                                                  'showComposebox_')) {
      this.pageContentHidden_ = !this.ntpRealboxNextEnabled_ &&
          (this.composeboxOutsideClickEnabled_ ? this.composeboxFocused_ :
                                                 this.showComposebox_);
    }

    if (this.ntpRealboxNextEnabled_ && [
          this.composeboxOutsideClickEnabled_ ? 'composeboxFocused_' :
                                                'showComposebox_',
          'showLensUploadDialog_',
          'containerFocused_',
          'showVoiceSearchScrim_',
          'showVoiceSearchOverlay_',
        ].some((prop) => changedPrivateProperties.has(prop))) {
      /**
       * The current requirement is that the scrim should be shown when the
       * focus is placed on one of the input boxes and should be removed when
       * the focus moves outside.
       *
       * The additional OR operation with showComposebox_ is because the logic
       * does not close Composebox when a click outside is made while Composebox
       * is opened. What seems to be happening when showComposebox_ is used/not
       * used are as follows:
       * - Without it:
       *   1. A click outside is made.
       *   2. The focusout event first occurs.
       *   3. containerFocused_ is set to false.
       *   4. The scrim is removed.
       *   5. The click event fires.
       * - With it:
       *   1-3. same as above
       *   4. The scrim is kept since showComposebox_ is still true.
       *   5. The onclick handler of the scrim runs and sets showComposebox_ to
       *      false, and everything works as desired.
       *
       * With composeboxOutsideClickEnabled_ enabled, composeboxFocused_
       * replaces showComposebox_ in this sequence and is cleared by the scrim
       * click.
       */
      this.showScrim_ =
          (this.composeboxOutsideClickEnabled_ ? this.composeboxFocused_ :
                                                 this.showComposebox_) ||
          this.showLensUploadDialog_ || this.containerFocused_ ||
          this.showVoiceSearchScrim_;
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.pageHandler_.onAppRendered(WindowProxy.getInstance().now());
    // Let the browser breathe and then render remaining elements.
    WindowProxy.getInstance().waitForLazyRender().then(async () => {
      // Wait for lazy_load.js to execute so that custom elements inside
      // `this.lazyRender_` (<ntp-customize-buttons>, <ntp-action-chips>,
      // <cr-most-visited>, <ntp-modules>, etc.) are registered and upgrade
      // synchronously when inserted into the DOM.
      await WindowProxy.getInstance().ensureLazyLoaded();
      this.lazyRender_ = true;
    });
    this.printPerformance_();
    performance.measure('app-creation', 'app-creation-start');

    if (!this.modulesEnabled_) {
      this.recordBrowserPromoMetrics_();
    }

    if (this.enableThreadsRail_) {
      this.observeRhsWrapperWidth_();
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;

    if (changedPrivateProperties.has('lazyRender_') && this.lazyRender_) {
      this.onLazyRendered_();
    }

    if (changedPrivateProperties.has('theme_')) {
      this.onThemeChange_();
    }

    if (changedPrivateProperties.has('isFooterVisible_') && this.lazyRender_) {
      this.maybeRegisterCustomizeButtonHelpBubble_();
    }

    // Unregister while the searchbox scrim is shown so `#scrim` does not cover
    // the help bubble when `#presetChip` drops to `z-index: 0`.
    if (this.lazyRender_ && this.widgetPlatformEnabled_ &&
        (changedPrivateProperties.has('lazyRender_') ||
         changedPrivateProperties.has('showScrim_'))) {
      if (this.showScrim_) {
        this.unregisterHelpBubble(WIDGET_PRESETS_CHIP_ELEMENT_ID);
      } else {
        this.registerHelpBubble(
            WIDGET_PRESETS_CHIP_ELEMENT_ID, ['#presetChip', '#presetButton']);
      }
    }

    if (changedPrivateProperties.has('logoColor_')) {
      this.style.setProperty(
          '--ntp-logo-color', this.rgbaOrInherit_(this.logoColor_));
    }

    if (changedPrivateProperties.has('showBackgroundImage_')) {
      this.onShowBackgroundImageChange_();
    }

    if (changedPrivateProperties.has('modulesLoaded_')) {
      this.onModulesLoadedChange_();
    }

    if (changedPrivateProperties.has(
            this.composeboxOutsideClickEnabled_ ? 'composeboxFocused_' :
                                                  'showComposebox_')) {
      this.onShowComposeboxChange_();
    }

    if (changedPrivateProperties.has('oneGoogleBarLoaded_') ||
        changedPrivateProperties.has('theme_') ||
        changedPrivateProperties.has('showComposebox_')) {
      this.updateOneGoogleBarAppearance_();
    }

    if (changedPrivateProperties.has('showVoiceSearchOverlay_') &&
        this.voiceSearchCoherenceAnySearchboxExperimentEnabled_) {
      if (this.showVoiceSearchOverlay_) {
        this.voiceSearchListening_ = true;
        this.voiceSearchReceivedSpeech_ = false;
        this.voiceSearchTranscript_ = '';

        const dialog = this.shadowRoot.querySelector<HTMLDialogElement>(
            '#voiceSearchDialog');
        assert(dialog);
        dialog.showModal();
        dialog.focus();

        const voiceSearch =
            this.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
                '#voiceSearch');
        assert(voiceSearch);
        voiceSearch.activatedByKeyboard = this.voiceSearchActivatedByKeyboard_;
        voiceSearch.start();
      }
    }
  }

  // For voice coherence: when error event is fired, this will run.
  onVoiceSearchError() {
    if (!this.showVoiceSearchOverlay_) {
      return;
    }
    this.hasVoiceSearchError = true;
  }

  protected onVoiceSearchRestart_() {
    this.hasVoiceSearchError = false;
    this.voiceSearchListening_ = true;
    this.voiceSearchReceivedSpeech_ = false;
    this.voiceSearchTranscript_ = '';
  }

  // Called to update the OGB of relevant NTP state changes.
  private updateOneGoogleBarAppearance_() {
    if (this.oneGoogleBarLoaded_) {
      const isNtpDarkTheme =
          this.theme_ && (!!this.theme_.backgroundImage || this.theme_.isDark);
      $$<IframeElement>(this, '#oneGoogleBar')!.postMessage({
        type: 'updateAppearance',
        // We should be using a light OGB for dark themes and vice versa.
        applyLightTheme: isNtpDarkTheme,
      });
    }
  }

  private computeShowCustomizeChromeText_(): boolean {
    if (this.showWallpaperSearchButton_) {
      return false;
    }
    return !this.showBackgroundImage_;
  }

  private computeBackgroundImageAttribution1_(): string {
    return this.theme_ && this.theme_.backgroundImageAttribution1 || '';
  }

  private computeBackgroundImageAttribution2_(): string {
    return this.theme_ && this.theme_.backgroundImageAttribution2 || '';
  }

  private computeBackgroundImageAttributionUrl_(): string {
    return this.theme_ && this.theme_.backgroundImageAttributionUrl || '';
  }

  private computeRealboxShown_(): boolean {
    // Do not show the realbox if the upload dialog is showing.
    return !!this.theme_ && !this.showLensUploadDialog_ &&
        !this.showComposebox_;
  }

  private computeModulesLoaded_(): boolean {
    return !loadTimeData.getBoolean('modulesEnabled') ||
        this.modulesLoadedStatus_ === ModuleLoadStatus.MODULE_LOAD_COMPLETE;
  }

  private onRealboxCanShowSecondarySideChanged_ = (e: MediaQueryListEvent) => {
    this.realboxCanShowSecondarySide = e.matches;
  };

  private observeRhsWrapperWidth_() {
    if (!this.rhsWrapperResizeObserver_) {
      this.rhsWrapperResizeObserver_ = new ResizeObserver(() => {
        this.rhsWidth_ = this.$.rhsWrapper.clientWidth;
        this.realboxCanShowSecondarySide =
            this.rhsWidth_ >= REALBOX_SECONDARY_SIDE_MIN_WIDTH_PX;
      });
    }
    // The border box is not affected by #rhsWrapper's horizontal scrollbar.
    // When the RHS narrows, the shortcuts and modules can overflow and show the
    // scrollbar until this observer passes a new width, which removes the
    // scrollbar in the same frame. Without border-box, that would re-trigger
    // this observer, causing a ResizeObserver loop error.
    this.rhsWrapperResizeObserver_.observe(
        this.$.rhsWrapper, {box: 'border-box'});
  }

  protected onRhsContentScroll_() {
    this.scrolledToTop_ = this.$.rhsContent.scrollTop <= 0;
  }

  private onLazyRendered_() {
    // Integration tests use this attribute to determine when lazy load has
    // completed.
    document.documentElement.setAttribute('lazy-loaded', String(true));
    if (this.maybeRegisterCustomizeButtonHelpBubble_()) {
      this.pageHandler_.maybeTriggerAutomaticCustomizeChromePromo();
    }
    if (this.showWallpaperSearchButton_) {
      this.customizeButtonsHandler_.incrementWallpaperSearchButtonShownCount();
    }
  }

  private maybeRegisterCustomizeButtonHelpBubble_(): boolean {
    if (this.showCustomizeButton_ && !this.isFooterVisible_) {
      this.registerHelpBubble(
          CUSTOMIZE_CHROME_BUTTON_ELEMENT_ID,
          ['ntp-customize-buttons', '#customizeButton'], {fixed: true});
      return true;
    }
    return false;
  }

  protected onActionChipClick_(e: CustomEvent<ActionChipClickDetail>) {
    if (!this.composeboxEnabled) {
      // Enforce Composebox availability at the receiver even if an event
      // bypasses the Action Chips render gate.
      return;
    }
    const detail = e.detail;
    if (this.isUnsupportedSearchboxSurface_(detail.fuseboxAction)) {
      return;
    }
    this.pageHandler_.onContextualSearchIPHEngaged();
    if (this.hasRealboxOverride(detail.fuseboxAction)) {
      this.$.searchbox.handleFuseboxAction(detail.fuseboxAction);
      return;
    }
    this.openComposeboxForActionChip_(detail);
  }

  // The Composebox is the only searchbox surface supported for action chip
  // clicks; an explicit request for a different surface is a no-op. An action
  // with the override missing keeps the compatible open-Composebox behavior.
  private isUnsupportedSearchboxSurface_(action?: FuseboxAction): boolean {
    if (!action || action.searchboxOverride === null) {
      return false;
    }
    return action.searchboxOverride === SearchboxOverride.kUnspecified;
  }

  protected onOpenComposebox_(e: CustomEvent<ComposeboxState|null>) {
    this.openComposebox_(e.detail);
  }

  protected onLhsOpenComposebox_() {
    // The LHS threads rail "New thread" / AI Mode entry point always requests
    // AI Mode. Ignored when dynamic AIM fulfillment is disabled.
    this.openComposebox_({
      text: '',
      files: [],
      mode: ToolMode.kUnspecified,
      model: ModelMode.kUnspecified,
      enterAimMode: true,
      // <if expr="not is_android">
      smartTabSharingActive: false,
      // </if>
    });
  }

  private async openComposeboxForActionChip_(detail: ActionChipClickDetail) {
    await this.ensureComposeboxOpen_();
    const composebox =
        this.shadowRoot?.querySelector<NtpComposeboxElement>('#composebox');
    if (composebox) {
      await composebox.handleFuseboxAction(detail);
    }
  }

  protected onContextMenuEntrypointClick_() {
    this.pageHandler_.onContextualSearchIPHEngaged();
  }

  // Unregistering reports the anchor as hidden, which closes the help bubble
  // without counting as a dismissal.
  protected onContextualEntrypointChanged_(e: CustomEvent<HTMLElement|null>) {
    if (e.detail) {
      this.registerHelpBubble(
          CONTEXTUAL_ENTRYPOINT_ELEMENT_ID, e.detail, {fixed: true});
    } else {
      this.unregisterHelpBubble(CONTEXTUAL_ENTRYPOINT_ELEMENT_ID);
    }
  }

  private async openComposebox_(state: ComposeboxState|null = null) {
    const nextState: ComposeboxState = state ?? {
      text: '',
      files: [],
      mode: ToolMode.kUnspecified,
      model: ModelMode.kUnspecified,
      // <if expr="not is_android">
      smartTabSharingActive: false,
      // </if>
    };
    await this.ensureComposeboxOpen_();
    const composebox =
        this.shadowRoot?.querySelector<NtpComposeboxElement>('#composebox');
    if (composebox) {
      composebox.state = nextState;
    }
  }

  private async ensureComposeboxOpen_() {
    // <ntp-composebox> may be defined in lazy_load.js, which may not have been
    // loaded yet if the composebox is opened right after the NTP loads.
    await WindowProxy.getInstance().ensureLazyLoaded();
    if (!this.showComposebox_) {
      this.showComposebox_ = true;
      if (this.composeboxOutsideClickEnabled_) {
        this.composeboxFocused_ = true;
      }
    } else {
      this.shadowRoot.querySelector<NtpComposeboxElement>('#composebox')
          ?.focusInput();
    }
    if (!this.wasComposeboxOpened_) {
      recordDuration(
          'NewTabPage.Composebox.FromNTPLoadToSessionStart',
          WindowProxy.getInstance().now());
      this.wasComposeboxOpened_ = true;
    }
    // Wait for `<ntp-composebox>` to render in the DOM after setting
    // `showComposebox_ = true` before callers query `#composebox`.
    await this.updateComplete;
  }

  private closeComposebox_() {
    this.showComposebox_ = false;
  }

  protected onScrimClick_() {
    if (this.showComposebox_) {
      this.onComposeboxOutsideClick_();
    }
    if (this.showLensUploadDialog_) {
      this.onCloseLensSearch_();
    }
    if (this.showVoiceSearchOverlay_) {
      const dialog = this.shadowRoot.querySelector<HTMLDialogElement>(
          '#voiceSearchDialog');
      if (dialog && dialog.open) {
        dialog.close();
      }
    }
    this.containerFocused_ = false;
  }

  private onComposeboxOutsideClick_() {
    const composebox =
        this.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
    assert(composebox);
    if (this.composeboxOutsideClickEnabled_) {
      if (this.shouldCloseComposeboxOnOutsideClick_(composebox)) {
        composebox.closeComposebox();
      } else {
        this.composeboxFocused_ = false;
      }
    } else {
      composebox.closeComposebox();
    }
  }

  // With dynamic AIM fulfillment, an empty composebox that will not fulfill in
  // AI Mode closes on an outside click so the user returns to the regular
  // searchbox and its ZPS. A composebox that will fulfill in AI Mode or has
  // content stays open (unfocused) and clears its suggestions.
  private shouldCloseComposeboxOnOutsideClick_(
      composebox: NtpComposeboxElement): boolean {
    return composebox.dynamicAimFulfillmentEnabled &&
        !composebox.willFulfillInAim && !composebox.submitting &&
        !composebox.hasContent();
  }

  protected onComposeboxContextMenuOpened_() {
    this.$.searchbox.closeContextMenu();
  }

  protected onCloseComposebox_(
      e: CustomEvent<{composeboxText?: string, afterSubmit?: boolean}>) {
    if (!this.showComposebox_) {
      return;
    }
    this.$.searchbox.closeContextMenu();
    const composeboxText = e.detail.composeboxText;

    if (!e.detail.afterSubmit) {
      // Composebox initiates the backend reset on close via ComposeboxProxy;
      // this only updates the searchbox's local UI state.
      this.$.searchbox.resetSmartTabSharing();
    }

    if (composeboxText && composeboxText.trim()) {
      this.$.searchbox.setInputText(composeboxText);
    }
    const composebox =
        this.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
    assert(composebox);
    composebox.input = '';
    if (this.ntpRealboxNextEnabled_) {
      composebox.closeDropdown();
    }
    this.closeComposebox_();
    this.logoColor_ = this.computeLogoColor_();
    this.singleColoredLogo_ = this.computeSingleColoredLogo_();
    this.updateOneGoogleBarAppearance_();
  }

  protected onOpenVoiceSearch_() {
    this.openVoiceSearch_(/*activatedByKeyboard=*/ false);
    // When the experiment is enabled, voice search metrics are logged directly
    // by the shared component instead of NTP to prevent duplicate emissions.
    if (!this.voiceSearchCoherenceAnySearchboxExperimentEnabled_) {
      recordVoiceAction(VoiceAction.ACTIVATE);
    }
  }

  private async openVoiceSearch_(activatedByKeyboard: boolean) {
    // <ntp-voice-search-overlay> and <cr-composebox-voice-search> may be
    // defined in lazy_load.js, which may not have been loaded yet if voice
    // search is opened right after the NTP loads.
    await WindowProxy.getInstance().ensureLazyLoaded();
    this.voiceSearchActivatedByKeyboard_ = activatedByKeyboard;
    this.showVoiceSearchOverlay_ = true;
  }

  protected onComposeVoiceSearchAction_(e: CustomEvent<{value: VoiceAction}>) {
    if (this.voiceSearchCoherenceAnySearchboxExperimentEnabled_) {
      return;
    }
    recordVoiceAction(e.detail.value);
  }

  protected async onOpenLensSearch_() {
    // <ntp-lens-upload-dialog> is defined in lazy_load.js, which may not have
    // been loaded yet if Lens search is opened right after the NTP loads.
    await WindowProxy.getInstance().ensureLazyLoaded();
    this.showLensUploadDialog_ = true;
  }

  protected onCloseLensSearch_() {
    this.showLensUploadDialog_ = false;
  }

  protected onCustomizeClick_() {
    // Let side panel decide what page or section to show.
    this.selectedCustomizeDialogPage_ = null;
    this.setCustomizeChromeSidePanelVisible_(!this.showCustomize_);
    if (!this.showCustomize_) {
      this.customizeButtonsHandler_.incrementCustomizeChromeButtonOpenCount();
      recordCustomizeChromeOpen(NtpCustomizeChromeEntryPoint.CUSTOMIZE_BUTTON);
    }
  }

  private computeShowWallpaperSearchButton_() {
    if (!this.wallpaperSearchButtonEnabled_) {
      return false;
    }

    switch (loadTimeData.getInteger('wallpaperSearchButtonHideCondition')) {
      case NtpWallpaperSearchButtonHideCondition.NONE:
        return true;
      case NtpWallpaperSearchButtonHideCondition.BACKGROUND_IMAGE_SET:
        return !this.showBackgroundImage_;
      case NtpWallpaperSearchButtonHideCondition.THEME_SET:
        return this.colorSourceIsBaseline && !this.showBackgroundImage_;
      default:
        return false;
    }
  }

  protected onWallpaperSearchClick_() {
    // Close the side panel if Wallpaper Search is open.
    if (this.showCustomize_ && this.showWallpaperSearch_) {
      this.selectedCustomizeDialogPage_ = null;
      this.setCustomizeChromeSidePanelVisible_(!this.showCustomize_);
      return;
    }

    // Open Wallpaper Search if the side panel is closed. Otherwise, navigate
    // the side panel to Wallpaper Search.
    this.selectedCustomizeDialogPage_ = CustomizeDialogPage.WALLPAPER_SEARCH;
    this.showWallpaperSearch_ = true;
    this.setCustomizeChromeSidePanelVisible_(this.showWallpaperSearch_);
    if (!this.showCustomize_) {
      this.customizeButtonsHandler_.incrementCustomizeChromeButtonOpenCount();
      recordCustomizeChromeOpen(
          NtpCustomizeChromeEntryPoint.WALLPAPER_SEARCH_BUTTON);
    }
  }

  onVoiceSearchOverlayClose() {
    const dialog =
        this.shadowRoot.querySelector<HTMLDialogElement>('#voiceSearchDialog');
    if (dialog && dialog.open) {
      return;
    }
    this.showVoiceSearchOverlay_ = false;
    this.hasVoiceSearchError = false;
    this.voiceSearchListening_ = false;
  }

  protected onVoicePermissionChanged_(
      e: CustomEvent<VoicePermissionPromptState>) {
    e.preventDefault();
    if (e.detail.isOpened) {
      this.voiceSearchListening_ = false;
    } else {
      this.voiceSearchListening_ =
          this.showVoiceSearchOverlay_ && !this.hasVoiceSearchError;
    }

    const audioAnimation =
        this.shadowRoot.querySelector<SearchAnimatedGlowElement>(
            '#voiceSearchGlow');
    if (audioAnimation) {
      if (e.detail.isOpened) {  // Permission prompt opened.
        audioAnimation.classList.add(PERMISSION_PROMPT_CSS_CLASS);
      } else {  // Permission prompt closed.
        audioAnimation.classList.remove(PERMISSION_PROMPT_CSS_CLASS);
      }
    }

    const voiceSearchElement =
        this.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
            '#voiceSearch');
    if (voiceSearchElement) {
      if (e.detail.isOpened) {  // Permission prompt opened.
        voiceSearchElement.classList.add(PERMISSION_PROMPT_CSS_CLASS);
      } else {  // Permission prompt closed.
        voiceSearchElement.classList.remove(PERMISSION_PROMPT_CSS_CLASS);
      }
    }
  }

  protected onVoiceSearchCancel_() {
    const dialog =
        this.shadowRoot.querySelector<HTMLDialogElement>('#voiceSearchDialog');
    if (dialog) {
      dialog.close();
    }
    this.onVoiceSearchOverlayClose();
  }

  protected onVoiceSearchTranscriptUpdate_(e: CustomEvent<string>) {
    this.voiceSearchTranscript_ = e.detail;
  }

  protected onVoiceSearchSpeechReceived_() {
    this.voiceSearchReceivedSpeech_ = true;
  }

  protected showVoiceSearchGlow_(): boolean {
    if (this.hasVoiceSearchError) {
      return false;
    }
    // Audio wave is rendered for all 4 Realbox experiment arms (which have
    // helper text enabled) and the legacy 'No Live Transcription' arm.
    return !this.voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled_ ||
        this.voiceSearchCoherenceRealboxHelperTextEnabled_;
  }

  protected onVoiceSearchDialogClick_(e: MouseEvent) {
    const dialog = e.currentTarget as HTMLDialogElement;
    if (e.target === dialog) {
      dialog.close();
    }
  }

  protected onVoiceSearchFinalResult_(e: CustomEvent<string>) {
    // Receiving a final result also closes the voice search dialog.
    const dialog =
        this.shadowRoot.querySelector<HTMLDialogElement>('#voiceSearchDialog');
    if (dialog) {
      dialog.close();
    }
    this.onVoiceSearchOverlayClose();

    const searchParams = new URLSearchParams();
    searchParams.append('q', e.detail);
    searchParams.append('gs_ivs', '1');
    searchParams.append('sourceid', 'chrome');
    const queryUrl =
        new URL('/search', loadTimeData.getString('googleSearchBaseUrl'));
    queryUrl.search = searchParams.toString();
    WindowProxy.getInstance().navigate(queryUrl.href);
  }

  protected onVoiceSearchRecordingStopped_(e: CustomEvent<string>) {
    const query = e.detail;
    const dialog =
        this.shadowRoot.querySelector<HTMLDialogElement>('#voiceSearchDialog');
    if (dialog) {
      dialog.close();
    }
    this.onVoiceSearchOverlayClose();

    if (query && query.trim().length > 0) {
      this.$.searchbox.setInputText(query);
      this.$.searchbox.focusInput();
      this.$.searchbox.queryAutocomplete(query, false, false);
    }
  }
  /**
   * Handles <CTRL> + <SHIFT> + <.> (also <CMD> + <SHIFT> + <.> on mac) to open
   * voice search.
   */
  private onWindowKeydown_(e: KeyboardEvent) {
    if (!this.isConnected) {
      return;
    }
    let ctrlKeyPressed = e.ctrlKey;
    // <if expr="is_macosx">
    ctrlKeyPressed = ctrlKeyPressed || e.metaKey;
    // </if>
    if (e.key === 'Escape' &&
        (this.composeboxOutsideClickEnabled_ ? this.composeboxFocused_ :
                                               this.showComposebox_)) {
      const composebox =
          this.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
      if (composebox) {
        composebox.handleEscapeKeyLogic();
        e.preventDefault();
        return;
      }
    }
    if (ctrlKeyPressed && e.code === 'Period' && e.shiftKey) {
      this.openVoiceSearch_(/*activatedByKeyboard=*/ true);
      if (!this.voiceSearchCoherenceAnySearchboxExperimentEnabled_) {
        recordVoiceAction(VoiceAction.ACTIVATE_KEYBOARD);
      }
    }
  }

  private rgbaOrInherit_(skColor: SkColor|null): string {
    return skColor ? skColorToRgba(skColor) : 'inherit';
  }

  private computeShowBackgroundImage_(): boolean {
    return !!this.theme_ && !!this.theme_.backgroundImage;
  }

  private onShowBackgroundImageChange_() {
    this.backgroundManager_.setShowBackgroundImage(this.showBackgroundImage_);
  }

  private onThemeChange_() {
    if (this.theme_) {
      this.backgroundManager_.setBackgroundColor(this.theme_.backgroundColor);
      this.style.setProperty(
          '--color-new-tab-page-attribution-foreground',
          this.rgbaOrInherit_(this.theme_.textColor));
      this.style.setProperty(
          '--color-new-tab-page-most-visited-foreground',
          this.rgbaOrInherit_(this.theme_.textColor));
    }
    this.updateBackgroundImagePath_();
  }

  private onThemeLoaded_(theme: Theme) {
    recordSparseValueWithPersistentHash(
        'NewTabPage.Collections.IdOnLoad',
        theme.backgroundImageCollectionId ?? '');

    if (!theme.backgroundImage) {
      recordEnumeration(
          'NewTabPage.BackgroundImageSource', NtpBackgroundImageSource.kNoImage,
          NtpBackgroundImageSource.MAX_VALUE + 1);
    } else {
      recordEnumeration(
          'NewTabPage.BackgroundImageSource', theme.backgroundImage.imageSource,
          NtpBackgroundImageSource.MAX_VALUE + 1);
    }
  }

  private onModulesLoadedChange_() {
    if (this.modulesLoaded_ && loadTimeData.getBoolean('modulesEnabled')) {
      recordDuration(
          'NewTabPage.Modules.ShownTime', WindowProxy.getInstance().now());
    }
  }

  /**
   * Set the #backgroundImage |path| only when different and non-empty. Reset
   * the customize dialog background selection if the dialog is closed.
   *
   * The ntp-untrusted-iframe |path| is set directly. When using a data binding
   * instead, the quick updates to the |path| result in iframe loading an error
   * page.
   */
  private updateBackgroundImagePath_() {
    const backgroundImage = this.theme_ && this.theme_.backgroundImage;
    if (!backgroundImage) {
      return;
    }

    this.backgroundManager_.setBackgroundImage(backgroundImage);

    if (this.wallpaperSearchButtonAnimationEnabled_ &&
            backgroundImage.imageSource ===
                NtpBackgroundImageSource.kWallpaperSearch ||
        backgroundImage.imageSource ===
            NtpBackgroundImageSource.kWallpaperSearchInspiration) {
      this.wallpaperSearchButtonAnimationEnabled_ = false;
    }
  }

  private computeColorSourceIsBaseline(): boolean {
    return !!this.theme_ && this.theme_.isBaseline;
  }

  private computeLogoColor_(): SkColor|null {
    if (!this.theme_) {
      return null;
    }

    return this.theme_.logoColor ||
        (this.theme_.isDark ? hexColorToSkColor('#ffffff') : null);
  }

  private computeSingleColoredLogo_(): boolean {
    return !!this.theme_ && (!!this.theme_.logoColor || this.theme_.isDark);
  }

  /**
   * Sends the command received from the given source and origin to the browser.
   * Relays the browser response to whether or not a promo containing the given
   * command can be shown back to the source promo frame. |commandSource| and
   * |commandOrigin| are used only to send the response back to the source promo
   * frame and should not be used for anything else.
   * @param  messageData Data received from the source promo frame.
   * @param commandSource Source promo frame.
   * @param commandOrigin Origin of the source promo frame.
   */
  private canShowPromoWithBrowserCommand_(
      messageData: CanShowPromoWithBrowserCommandData, commandSource: Window,
      commandOrigin: string) {
    // Make sure we don't send unsupported commands to the browser.
    /** @type {!Command} */
    const commandId = Object.values(Command).includes(messageData.commandId) ?
        messageData.commandId :
        Command.kUnknownCommand;

    browserCommandProxyFactory.getInstance()
        .handler.canExecuteCommand(commandId)
        .then(({canExecute}) => {
          const response = {
            messageType: messageData.messageType,
            [messageData.commandId]: canExecute,
          };
          WindowProxy.getInstance().postMessage(
              commandSource, response, commandOrigin);
        });
  }

  /**
   * Sends the command and the accompanying mouse click info received from the
   * promo of the given source and origin to the browser. Relays the execution
   * status response back to the source promo frame. |commandSource| and
   * |commandOrigin| are used only to send the execution status response back to
   * the source promo frame and should not be used for anything else.
   * @param commandData Command and mouse click info.
   * @param commandSource Source promo frame.
   * @param commandOrigin Origin of the source promo frame.
   */
  private executePromoBrowserCommand_(
      commandData: ExecutePromoBrowserCommandData, commandSource: Window,
      commandOrigin: string) {
    // Make sure we don't send unsupported commands to the browser.
    const commandId = Object.values(Command).includes(commandData.commandId) ?
        commandData.commandId :
        Command.kUnknownCommand;

    browserCommandProxyFactory.getInstance()
        .handler.executeCommand(commandId, commandData.clickInfo)
        .then(({commandExecuted}) => {
          WindowProxy.getInstance().postMessage(
              commandSource, commandExecuted, commandOrigin);
        });
  }

  /**
   * Handles messages from the OneGoogleBar iframe. The messages that are
   * handled include show bar on load, overlay updates, and height updates.
   *
   * 'overlaysUpdated' message includes the updated array of overlay rects that
   * are shown.
   * 'heightUpdated' message includes the updated height of the OneGoogleBar in
   * pixels.
   */
  private handleOneGoogleBarMessage_(event: MessageEvent) {
    const data = event.data;
    if (data.messageType === 'loaded') {
      const oneGoogleBar = $$<IframeElement>(this, '#oneGoogleBar')!;
      oneGoogleBar.style.clipPath = 'url(#oneGoogleBarClipPath)';
      oneGoogleBar.style.zIndex = '1000';
      this.oneGoogleBarLoaded_ = true;
      this.pageHandler_.onOneGoogleBarRendered(WindowProxy.getInstance().now());
    } else if (data.messageType === 'overlaysUpdated') {
      this.$.oneGoogleBarClipPath.querySelectorAll('rect').forEach(el => {
        el.remove();
      });
      const overlayRects = data.data as DOMRect[];
      overlayRects.forEach(({x, y, width, height}) => {
        const rectElement =
            document.createElementNS('http://www.w3.org/2000/svg', 'rect');
        // Add 8px around every rect to ensure shadows are not cutoff.
        rectElement.setAttribute('x', `${x - 8}`);
        rectElement.setAttribute('y', `${y - 8}`);
        rectElement.setAttribute('width', `${width + 16}`);
        rectElement.setAttribute('height', `${height + 16}`);
        this.$.oneGoogleBarClipPath.appendChild(rectElement);
      });
    } else if (data.messageType === 'can-show-promo-with-browser-command') {
      this.canShowPromoWithBrowserCommand_(
          data, event.source as Window, event.origin);
    } else if (data.messageType === 'execute-browser-command') {
      this.executePromoBrowserCommand_(
          data.data, event.source as Window, event.origin);
    } else if (data.messageType === 'click') {
      recordClick(NtpElement.ONE_GOOGLE_BAR);
    } else if (data.messageType === 'heightUpdated') {
      const height = data.data?.height;
      if (typeof height === 'number' && Number.isFinite(height) && height > 0) {
        this.style.setProperty(
            '--ntp-attribution-one-google-bar-height', `${height}px`);
      }
    }
  }

  protected onModulesLoaded_(e: CustomEvent<number|null>) {
    this.modulesLoadedStatus_ = e.detail ?
        ModuleLoadStatus.MODULE_LOAD_COMPLETE :
        ModuleLoadStatus.MODULE_LOAD_NOT_ATTEMPTED;
  }

  protected onOnboardingStateChanged_(e: CustomEvent<{shown: boolean}>) {
    this.onboardingLoaded_ = true;
    this.onboardingShown_ = e.detail.shown;
  }

  private computeShowBrowserPromo_(): boolean {
    if (this.focusModeEnabled_ || !this.onboardingLoaded_ ||
        this.onboardingShown_) {
      return false;
    }
    return !this.modulesEnabled_ ||
        (this.modulesLoadedStatus_ !==
             ModuleLoadStatus.MODULE_LOAD_IN_PROGRESS &&
         !this.modulesShownToUser);
  }

  protected showIndividualPromos_(): boolean {
    return this.showBrowserPromo_ &&
        this.browserPromoType_ === BrowserPromoType.kSimple;
  }

  private async initializeBrowserPromoType_() {
    if (!loadTimeData.getBoolean('browserPromosEnabled')) {
      return;
    }
    const {type} =
        await ntpPromoProxyFactory.getInstance().handler.getBrowserPromoType();
    this.browserPromoType_ = type;
  }

  private async recordBrowserPromoMetrics_() {
    if (!this.showBrowserPromo_) {
      recordShowBrowserPromosResult(ShowNtpPromosResult.kNotShownDueToPolicy);
      return;
    }

    await this.browserPromoTypePromise_;
    switch (this.browserPromoType_) {
      case BrowserPromoType.kDisabled:
        recordShowBrowserPromosResult(ShowNtpPromosResult.kNotShownDueToPolicy);
        break;
      case BrowserPromoType.kEmpty:
        recordShowBrowserPromosResult(ShowNtpPromosResult.kNotShownNoPromos);
        break;
      case BrowserPromoType.kSimple:
        recordShowBrowserPromosResult(ShowNtpPromosResult.kShown);
        break;
      default:
        assertNotReachedCase(this.browserPromoType_);
    }
  }

  protected onCustomizeModule_() {
    this.showCustomize_ = true;
    this.selectedCustomizeDialogPage_ = CustomizeDialogPage.MODULES;
    recordCustomizeChromeOpen(NtpCustomizeChromeEntryPoint.MODULE);
    this.setCustomizeChromeSidePanelVisible_(this.showCustomize_);
  }

  protected onManagePresetsClick_() {
    this.customizeButtonsHandler_.setCustomizeChromeSidePanelVisible(
        /*visible=*/ true, CustomizeChromeSection.kPresets,
        SidePanelOpenTrigger.kNewTabPage);
  }

  private setCustomizeChromeSidePanelVisible_(visible: boolean) {
    let section: CustomizeChromeSection = CustomizeChromeSection.kUnspecified;
    switch (this.selectedCustomizeDialogPage_) {
      case CustomizeDialogPage.BACKGROUNDS:
      case CustomizeDialogPage.THEMES:
        section = CustomizeChromeSection.kAppearance;
        break;
      case CustomizeDialogPage.SHORTCUTS:
        section = CustomizeChromeSection.kShortcuts;
        break;
      case CustomizeDialogPage.MODULES:
        section = CustomizeChromeSection.kModules;
        break;
      case CustomizeDialogPage.WALLPAPER_SEARCH:
        section = CustomizeChromeSection.kWallpaperSearch;
        break;
      default:
        break;
    }
    this.customizeButtonsHandler_.setCustomizeChromeSidePanelVisible(
        visible, section, SidePanelOpenTrigger.kNewTabPage);
  }

  private printPerformanceDatum_(
      name: string, time: number, auxTime: number = 0) {
    if (!this.shouldPrintPerformance_) {
      return;
    }

    console.info(
        !auxTime ? `${name}: ${time}` : `${name}: ${time} (${auxTime})`);
  }

  /**
   * Prints performance measurements to the console. Also, installs  performance
   * observer to continuously print performance measurements after.
   */
  private printPerformance_() {
    if (!this.shouldPrintPerformance_) {
      return;
    }
    const entryTypes = ['paint', 'measure'];
    const log = (entry: PerformanceEntry) => {
      this.printPerformanceDatum_(
          entry.name, entry.duration ? entry.duration : entry.startTime,
          entry.duration && entry.startTime ? entry.startTime : 0);
    };
    const observer = new PerformanceObserver(list => {
      list.getEntries().forEach((entry) => {
        log(entry);
      });
    });
    observer.observe({entryTypes: entryTypes});
    performance.getEntries().forEach((entry) => {
      if (!entryTypes.includes(entry.entryType)) {
        return;
      }
      log(entry);
    });
  }

  protected onWebstoreToastButtonClick_() {
    window.location.assign(
        `https://chrome.google.com/webstore/category/collection/chrome_color_themes?hl=${
            window.navigator.language}`);
  }

  private onWindowClick_(e: Event) {
    if (this.ntpRealboxNextEnabled_) {
      const searchbox = this.shadowRoot.querySelector('ntp-searchbox');
      const isClickOnBubble = e.composedPath().some(
          el => (el as HTMLElement)?.tagName === 'HELP-BUBBLE');
      const isClickOnSearchbox =
          searchbox && e.composedPath().includes(searchbox);
      if (!isClickOnBubble && isClickOnSearchbox) {
        this.hideHelpBubble(CONTEXTUAL_ENTRYPOINT_ELEMENT_ID);
      }
    }

    if (e.composedPath()[0] === $$(this, '#rhsContent')) {
      recordClick(NtpElement.BACKGROUND);
      return;
    }
    for (const target of e.composedPath()) {
      switch (target) {
        case $$(this, 'ntp-logo'):
          recordClick(NtpElement.LOGO);
          return;
        case $$(this, 'ntp-searchbox'):
          recordClick(NtpElement.REALBOX);
          return;
        case $$(this, 'ntp-action-chips'):
          recordClick(NtpElement.ACTION_CHIPS);
          return;
        case $$(this, 'cr-most-visited'):
          recordClick(NtpElement.MOST_VISITED);
          return;
        case $$(this, '#browseWidgets'):
          return;
        case $$(this, '#modules'):
          recordClick(NtpElement.MODULE);
          return;
        case $$(this, 'cr-left-hand-side'):
          recordClick(NtpElement.THREADS_RAIL);
          return;
        default:
          break;
      }
    }

    const customizeButtonsElement =
        this.shadowRoot.querySelector('ntp-customize-buttons');
    if (customizeButtonsElement) {
      for (const target of e.composedPath()) {
        switch (target) {
          case $$(customizeButtonsElement, '#customizeButton'):
            recordClick(NtpElement.CUSTOMIZE_BUTTON);
            return;
          case $$(customizeButtonsElement, '#wallpaperSearchButton'):
            recordClick(NtpElement.WALLPAPER_SEARCH_BUTTON);
            return;
          default:
            break;
        }
      }
    }

    recordClick(NtpElement.OTHER);
  }

  protected isThemeDark_(): boolean {
    return !!this.theme_ && this.theme_.isDark;
  }

  protected showActionChipsBackground_(): boolean {
    return !!this.theme_ &&
        (!!this.theme_.backgroundImage || !this.theme_.isGm3);
  }

  protected showThemeAttribution_(): boolean {
    return !!this.theme_?.backgroundImage?.attributionUrl;
  }

  protected onSearchboxContainerFocusin_(e: FocusEvent) {
    const isHelpBubble = e.composedPath().some(
        el => (el as HTMLElement)?.tagName === 'HELP-BUBBLE');
    if (this.ntpRealboxNextEnabled_ && !isHelpBubble) {
      this.containerFocused_ = true;
    }
    if (this.composeboxOutsideClickEnabled_ && this.showComposebox_ &&
        !isHelpBubble) {
      this.composeboxFocused_ = true;
    }
  }

  protected onSearchboxContainerFocusout_() {
    if (this.ntpRealboxNextEnabled_) {
      this.containerFocused_ =
          this.shadowRoot.getElementById('searchboxContainer')!.matches(
              ':focus-within');
    }
  }

  protected onModulesShownToUserChanged_(e: CustomEvent<{value: boolean}>) {
    this.modulesShownToUser = e.detail.value;
  }

  private async initializeContextMenuAnimationState_() {
    if (this.ntpRealboxNextEnabled_) {
      let canShow = true;
      if (this.contextMenuAnimationLimitingEnabled_) {
        const {canShow: allowed} =
            await this.pageHandler_.canShowRealboxContextMenuAnimation();
        canShow = allowed;
      }
      this.realboxContextMenuAnimationAllowed_ = canShow;
      if (canShow) {
        if (this.energyEffectAnimationEnabled_) {
          this.contextMenuGlifAnimationState_ = GlifAnimationState.STARTED;
          this.pageHandler_.recordRealboxContextMenuAnimationImpression(true);
        } else {
          const isSpinnerEligible =
              this.ntpNextFeaturesEnabled_ && this.isActionChipsVisible_;
          this.contextMenuGlifAnimationState_ = isSpinnerEligible ?
              GlifAnimationState.SPINNER_ONLY :
              GlifAnimationState.INELIGIBLE;
        }
      } else {
        this.contextMenuGlifAnimationState_ = GlifAnimationState.INELIGIBLE;
        this.pageHandler_.recordRealboxContextMenuAnimationImpression(false);
      }
    } else {
      this.realboxContextMenuAnimationAllowed_ = false;
      this.contextMenuGlifAnimationState_ = GlifAnimationState.INELIGIBLE;
    }
  }

  protected onActionChipsRetrievalStateChanged_(
      e: CustomEvent<{state: ActionChipsRetrievalState}>) {
    if (!this.realboxContextMenuAnimationAllowed_) {
      this.contextMenuGlifAnimationState_ = GlifAnimationState.INELIGIBLE;
      return;
    }
    if (this.energyEffectAnimationEnabled_) {
      return;
    }
    const state = e.detail.state;
    // Mapping of ActionChipsRetrievalState => GlifAnimationState:
    // REQUESTED => SPINNER_ONLY
    // UPDATED => STARTED (or FINISHED if cr_context_menu_entrypoint sets it)
    // To avoid going back (or continuing) GlifAnimationState.STARTED, we stop
    // updating the field when the current state is STARTED or FINISHED.
    // There are a few cases to consider:
    // - IsActionChipsVisible_ is false (and remains so): no event from the
    //   action chips element, and thus the animation state remains INELIGIBLE.
    // - IsActionChipsVisible_ is false and later becomes true: the change
    //   triggers the rendering of the action chips element, and this in turn
    //   causes an event with ActionChipsRetrievalState.REQUESTED to be fired.
    //   After some time, an event with ActionChipsRetrievalState.UPDATED will
    //   fire, and this starts the animation.
    // - IsActionChipsVisible_ is true from the beginning: Same as above.
    if ([GlifAnimationState.STARTED, GlifAnimationState.FINISHED].every(
            s => s !== this.contextMenuGlifAnimationState_)) {
      if (state === ActionChipsRetrievalState.REQUESTED) {
        this.contextMenuGlifAnimationState_ = GlifAnimationState.SPINNER_ONLY;
      } else if (state === ActionChipsRetrievalState.UPDATED) {
        this.contextMenuGlifAnimationState_ = GlifAnimationState.STARTED;
        this.pageHandler_.recordRealboxContextMenuAnimationImpression(true);
      }
    }
  }

  /**
   * Called whenever an auto-removed feature is being processed and the undo
   * toast needs to be shown. This will queue up the toast in the pending FIFO
   * list and then call the processing function.
   *
   * @param undoToastContext - An event that contains the undo toast message and
   *                           the undo callback function.
   */
  protected onMostVisitedAutoRemoved_(
      undoToastContext: CustomEvent<{message: string, undo: () => void}>) {
    this.showUndoToast_(undoToastContext);
  }

  protected onModulesAutoRemoved_(
      undoToastContext: CustomEvent<{message: string, undo: () => void}>) {
    this.showUndoToast_(undoToastContext);
  }

  private showUndoToast_(
      undoToastContext: CustomEvent<{message: string, undo: () => void}>) {
    this.pendingUndoToasts_.push(undoToastContext.detail);
    this.processPendingUndoToasts_();
  }

  /**
   * Called whenever the pending toasts need to be processed. This is called
   * whenever a new toast is added to the pending list through an auto-removal
   * event, or when the user clicks on the undo button in the toast.
   *
   * In case the undo toast is already open, then it's a no-op to avoid showing
   * multiple toasts at the same time. Otherwise, the first pending toast is
   * popped and shown.
   */
  private processPendingUndoToasts_() {
    if (this.pendingUndoToasts_.length === 0) {
      return;
    }

    const undoToast =
        this.shadowRoot.querySelector<CrToastElement>('#undoToast')!;
    if (undoToast.open) {
      return;
    }

    const undoToastContext = this.pendingUndoToasts_.shift()!;
    this.undoToastCallback_ = undoToastContext.undo;
    this.undoToastMessage_ = undoToastContext.message;
    undoToast.show();
  }

  /**
   * Processes an auto-removal undo click. It will hide the toast, call the
   * undo callback, and call the processing function to handle the next queued
   * toast (if any).
   */
  protected onUndoButtonClick_() {
    this.shadowRoot.querySelector<CrToastElement>('#undoToast')!.hide();
    this.undoToastCallback_?.();
    this.undoToastCallback_ = null;
    this.undoToastMessage_ = null;
    this.processPendingUndoToasts_();
  }

  private onShowComposeboxChange_() {
    const notSelector = (this.composeboxOutsideClickEnabled_ ?
                             [...COMPOSEBOX_INERT_ALLOWLIST, '#scrim'] :
                             COMPOSEBOX_INERT_ALLOWLIST)
                            .map(s => `:not(${s})`)
                            .join('');
    const blockedElements = this.shadowRoot.querySelectorAll<HTMLElement>(
        `#rhsContent > ${notSelector}`);
    blockedElements.forEach(element => {
      if (this.composeboxOutsideClickEnabled_ ? this.composeboxFocused_ :
                                                this.showComposebox_) {
        element.setAttribute('inert', '');
      } else {
        element.removeAttribute('inert');
      }
    });
  }

  /**
   * <ntp-modules> stays in the page once the initial module load ends, also
   * when it has nothing to show: it collapses its own empty content, and its
   * undo toast must be able to show after the last module goes away.
   */
  protected showModules_(): boolean {
    return this.modulesLoadedStatus_ !==
        ModuleLoadStatus.MODULE_LOAD_IN_PROGRESS &&
        !this.focusModeEnabled_;
  }

  protected showBrowseWidgets_(): boolean {
    return this.widgetPlatformEnabled_ && this.modulesEnabled_ &&
        this.modulesLoadedStatus_ !==
        ModuleLoadStatus.MODULE_LOAD_IN_PROGRESS &&
        !this.focusModeEnabled_ && !this.browseWidgetsDismissed_;
  }

  protected showBrowseWidgetsHeading_(): boolean {
    return !this.modulesShownToUser && !this.showIndividualPromos_() &&
        this.onboardingLoaded_ && !this.onboardingShown_;
  }

  protected onBrowseWidgetsClick_() {
    this.onCustomizeModule_();
  }

  protected onBrowseWidgetsDismissClick_() {
    this.browseWidgetsDismissed_ = true;
    this.widgetPlatformHandler_?.setBrowseWidgetsDismissed(true);
    this.showUndoToast_(new CustomEvent('browse-widgets-dismissed', {
      detail: {
        message: this.i18n('browseWidgetsDismissedToast'),
        undo: () => {
          this.browseWidgetsDismissed_ = false;
          this.widgetPlatformHandler_?.setBrowseWidgetsDismissed(false);
        },
      },
    }));
  }

  protected async onFocusModeChanged_(e: CustomEvent<{focusMode: boolean}>) {
    const scrollOffset = e.detail.focusMode && !this.focusModeEnabled_ ?
        this.$.rhsContent.scrollTop :
        0;
    this.focusModeEnabled_ = e.detail.focusMode;
    this.widgetPlatformHandler_?.setFocusModeEnabled(e.detail.focusMode);
    if (scrollOffset <= 0) {
      return;
    }

    await this.updateComplete;
    if (!this.focusModeEnabled_ || !this.isConnected) {
      return;
    }
    this.$.rhsContent.scrollTop = 0;

    const elements =
        Array
            .from(this.shadowRoot.querySelectorAll<HTMLElement>(
                FOCUS_MODE_CONTENT_SELECTOR))
            .filter(el => {
              return !el.hidden &&
                  getComputedStyle(el).transitionProperty !== 'none';
            });
    for (const el of elements) {
      el.style.transition = 'none';
      el.style.translate = `0 -${scrollOffset}px`;
    }
    for (const el of elements) {
      // Force style recalc so Blink commits the starting translate before
      // re-enabling transitions.
      el.getBoundingClientRect();
    }
    for (const el of elements) {
      el.style.transition = '';
      el.style.translate = '';
    }
  }

  private hasRealboxOverride(action?: FuseboxAction): boolean {
    return !!action && action?.searchboxOverride === SearchboxOverride.kRealbox;
  }

  protected onDoodleLoaded_(e: CustomEvent<Doodle|null>) {
    this.doodle_ = e.detail;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-app': AppElement;
  }
}

customElements.define(AppElement.is, AppElement);
