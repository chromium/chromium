// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_agent.h"

#import <AVFoundation/AVFoundation.h>

#import <optional>
#import <set>
#import <vector>

#import "base/barrier_closure.h"
#import "base/check.h"
#import "base/check_deref.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/weak_ptr.h"
#import "base/not_fatal_until.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_animator.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller_observer.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/scoped_fullscreen_disabler.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_mediator.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_session_metrics_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_camera_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_capabilities_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_configuration.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_consent_provider_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_gateway_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_link_opening_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_page_state_change_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_scroll_observer.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_shared_tabs_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_shared_tabs_manager_impl.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_startup_configuration.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_suggestion_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_suggestion_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_availability.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_feature_availability.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_live_utils.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/persist_tab_context/model/persist_tab_context_browser_agent.h"
#import "ios/chrome/browser/omnibox/model/omnibox_focus/omnibox_focus_browser_agent.h"
#import "ios/chrome/browser/policy_url_blocking/model/policy_url_blocking_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state_observer.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state_observer_bridge.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// This is the inate padding of the Floaty default implementation. Remove it so
// we can have our own padding defined.
const CGFloat kFloatyIntrinsicPaddingCorrection = 34.0;

// Bottom margin for floaty.
const CGFloat kLegacyFloatingBottomMargin = 26;
const CGFloat kFloatingBottomMargin = 10;

// The vertical offset clearance required to position the dormant Live session
// snackbar cleanly above the floaty pill. Note this includes the full floaty
// height.
// TODO(crbug.com/512576285): Confirm offset value with UI.
// TODO(crbug.com/513881624): Get the actual floaty height separately, if
// possible, so these constants can just represent the offset.
const CGFloat kDormantSnackbarOffsetFromFloatyLegacy = 105.0;
const CGFloat kDormantSnackbarOffsetFromFloatyNext = 97.0;

// Used for forcing fullscreen progress value.
const CGFloat kFullscreenEnabled = 0.0;

// Used for forcing non-fullscreen progress value.
const CGFloat kFullscreenDisabled = 1.0;

// Used for the duration of the floaty animation when changing opacity.
const CGFloat kFloatyAnimationDuration = 0.1;

// Opacity for a shown floaty.
const CGFloat kFloatyShownOpacity = 1.0;

// Opacity for a hidden floaty.
const CGFloat kFloatyHiddenOpacity = 0.0;

// Used to check if floaty visibility updates are part of a UIView dismissal or
// presentation.
const double kViewTransitionTime = 0.8;

// Maximum time to wait for the active page context before presenting a floaty
// that auto-submits a prompt. A loaded page typically generates its context
// well within this bound; otherwise the floaty is presented with the partial
// page context, as for any other entry point.
constexpr base::TimeDelta kAutoSubmitPageContextTimeout = base::Seconds(2);

// Type of the block expected by NSNotificationCenter.
using NotificationCenterBlock = void (^)(NSNotification*);

// Returns a NotificationCenterBlock that ignores its arguments and invokes
// closure.
NotificationCenterBlock ClosureToNotificationCenterBlock(
    base::RepeatingClosure closure) {
  return base::CallbackToBlock(
      base::IgnoreArgs<NSNotification*>(std::move(closure)));
}

// Returns whether Gemini can act on the web for `profile`, which requires
// enterprise policy to allow it. Assumes `profile` is non-null.
bool IsActuationModeEnabled(ProfileIOS* profile) {
  if (!IsGeminiActorEnabled()) {
    return false;
  }

  GeminiService* gemini_service = GeminiServiceFactory::GetForProfile(profile);
  actor::EnterprisePolicyChecker* policy_checker =
      gemini_service ? gemini_service->GetActuationPolicyChecker() : nullptr;

  return policy_checker && policy_checker->CanActOnWeb();
}

// Helper function to show the Settings redirection alert when microphone access
// is denied.
// TODO(crbug.com/521132540): Migrate this to the GeminiContainerViewController
// once the bottom sheet migration is complete.
void ShowMicrophoneSettingsAlert(UIViewController* base_view_controller,
                                 void (^completion)(BOOL granted)) {
  RecordLiveSettingsRedirectShown();
  UIAlertController* alert = [UIAlertController
      alertControllerWithTitle:l10n_util::GetNSString(
                                   IDS_IOS_GEMINI_LIVE_MICROPHONE_ALERT_TITLE)
                       message:l10n_util::GetNSString(
                                   IDS_IOS_GEMINI_LIVE_MICROPHONE_ALERT_DETAIL)
                preferredStyle:UIAlertControllerStyleAlert];

  [alert
      addAction:
          [UIAlertAction
              actionWithTitle:
                  l10n_util::GetNSString(
                      IDS_IOS_GEMINI_LIVE_MICROPHONE_ALERT_GO_TO_SETTINGS)
                        style:UIAlertActionStyleDefault
                      handler:^(UIAlertAction* action) {
                        RecordLiveSettingsRedirectOpenSettings();
                        NSURL* settingsURL = [NSURL
                            URLWithString:UIApplicationOpenSettingsURLString];
                        [[UIApplication sharedApplication] openURL:settingsURL
                                                           options:@{}
                                                 completionHandler:nil];
                        if (completion) {
                          completion(NO);
                        }
                      }]];

  [alert addAction:[UIAlertAction
                       actionWithTitle:
                           l10n_util::GetNSString(
                               IDS_IOS_GEMINI_LIVE_MICROPHONE_ALERT_NO_THANKS)
                                 style:UIAlertActionStyleCancel
                               handler:^(UIAlertAction* action) {
                                 RecordLiveSettingsRedirectCancel();
                                 if (completion) {
                                   completion(NO);
                                 }
                               }]];
  [base_view_controller presentViewController:alert
                                     animated:YES
                                   completion:nil];
}

// Helper function to show the in-app Gemini microphone permission alert.
void ShowGeminiMicrophonePermissionAlert(UIViewController* base_view_controller,
                                         base::WeakPtr<ProfileIOS> weak_profile,
                                         void (^completion)(BOOL granted)) {
  RecordLiveChromeMicPromptShown();
  UIAlertController* alert = [UIAlertController
      alertControllerWithTitle:
          l10n_util::GetNSString(
              IDS_IOS_GEMINI_PERMISSION_MICROPHONE_PROMPT_TITLE)
                       message:
                           l10n_util::GetNSString(
                               IDS_IOS_GEMINI_PERMISSION_MICROPHONE_PROMPT_BODY)
                preferredStyle:UIAlertControllerStyleAlert];

  UIAlertAction* acceptAction = [UIAlertAction
      actionWithTitle:l10n_util::GetNSString(
                          IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_GRANT)
                style:UIAlertActionStyleDefault
              handler:^(UIAlertAction* action) {
                RecordLiveChromeMicPromptAllowed();
                if (weak_profile) {
                  weak_profile->GetPrefs()->SetBoolean(
                      prefs::kIOSGeminiLiveMicrophoneSetting, true);
                }
                if (completion) {
                  completion(YES);
                }
              }];

  UIAlertAction* denyAction = [UIAlertAction
      actionWithTitle:l10n_util::GetNSString(
                          IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_DENY)
                style:UIAlertActionStyleCancel
              handler:^(UIAlertAction* action) {
                RecordLiveChromeMicPromptDenied();
                if (completion) {
                  completion(NO);
                }
              }];

  [alert addAction:acceptAction];
  [alert addAction:denyAction];

  [base_view_controller presentViewController:alert
                                     animated:YES
                                   completion:nil];
}

}  // namespace

@interface GeminiSceneStateObserver : NSObject <SceneStateObserver>

- (instancetype)initWithBrowserAgent:(GeminiBrowserAgent*)browserAgent
                          sceneState:(SceneState*)sceneState;

- (void)disconnect;

@end

@implementation GeminiSceneStateObserver {
  raw_ptr<GeminiBrowserAgent> _browserAgent;
  __weak SceneState* _sceneState;
}

- (instancetype)initWithBrowserAgent:(GeminiBrowserAgent*)browserAgent
                          sceneState:(SceneState*)sceneState {
  self = [super init];
  if (self) {
    _browserAgent = browserAgent;
    _sceneState = sceneState;
    [_sceneState addObserver:self];
  }
  return self;
}

- (void)disconnect {
  [_sceneState removeObserver:self];
  _browserAgent = nullptr;
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  if (_browserAgent) {
    _browserAgent->OnSceneActivationLevelChanged(level);
  }
}

@end

GeminiBrowserAgent::GeminiBrowserAgent(
    Browser* browser,
    signin::IdentityManager* identity_manager,
    AuthenticationService* authentication_service,
    feature_engagement::Tracker* feature_engagement_tracker,
    GeminiCapabilitiesManager* gemini_capabilities_manager)
    : BrowserUserData(browser),
      identity_manager_(identity_manager),
      authentication_service_(authentication_service),
      feature_engagement_tracker_(feature_engagement_tracker) {
  browser_->AddObserver(this);
  StartObserving(browser_);

  ProfileIOS& profile = CHECK_DEREF(browser_->GetProfile());

  pref_change_registrar_.Init(profile.GetPrefs());
  pref_change_registrar_.Add(
      prefs::kIOSGeminiLiveMicrophoneSetting,
      base::BindRepeating(&GeminiBrowserAgent::OnMicrophonePrefChanged,
                          base::Unretained(this)));
  // `ConfigureGemini()` reads `GeminiService::GetActuationPolicyChecker()`,
  // which depends on these policies.
  pref_change_registrar_.AddMultiple(
      {prefs::kGeminiActOnWebSettings, prefs::kGeminiActOnWebAllowedForURLs},
      base::BindRepeating(&GeminiBrowserAgent::ConfigureGemini,
                          base::Unretained(this)));

  // Sets up observation of fullscreen state.
  if (IsFullscreenRefactoringEnabled()) {
    FullscreenBrowserAgent* agent =
        FullscreenBrowserAgent::FromBrowser(browser_);
    CHECK(agent);
    fullscreen_observation_.Observe(agent);
  } else {
    FullscreenController::CreateForBrowser(browser_);
    fullscreen_controller_ = FullscreenController::FromBrowser(browser_);
    CHECK(fullscreen_controller_);
    fullscreen_controller_->AddObserver(this);
  }

  keyboard_show_observer_ = [[NSNotificationCenter defaultCenter]
      addObserverForName:UIKeyboardWillShowNotification
                  object:nil
                   queue:nil
              usingBlock:ClosureToNotificationCenterBlock(base::BindRepeating(
                             &GeminiBrowserAgent::OnKeyboardStateChanged,
                             weak_factory_.GetWeakPtr(),
                             /*is_visible=*/true))];

  keyboard_hide_observer_ = [[NSNotificationCenter defaultCenter]
      addObserverForName:UIKeyboardWillHideNotification
                  object:nil
                   queue:nil
              usingBlock:ClosureToNotificationCenterBlock(base::BindRepeating(
                             &GeminiBrowserAgent::OnKeyboardStateChanged,
                             weak_factory_.GetWeakPtr(),
                             /*is_visible=*/false))];

  application_foregrounding_observer_ = [[NSNotificationCenter defaultCenter]
      addObserverForName:UIApplicationWillEnterForegroundNotification
                  object:nil
                   queue:nil
              usingBlock:ClosureToNotificationCenterBlock(base::BindRepeating(
                             &GeminiBrowserAgent::OnAppWillEnterForeground,
                             weak_factory_.GetWeakPtr()))];

  SceneState* scene_state = browser_->GetSceneState();
  if (scene_state) {
    scene_state_observer_ =
        [[GeminiSceneStateObserver alloc] initWithBrowserAgent:this
                                                    sceneState:scene_state];
    if (IsChromeNextIaEnabled()) {
      tab_grid_state_observer_bridge_ =
          [[TabGridStateObserverBridge alloc] initWithObserver:this];
      [scene_state.tabGridState addObserver:tab_grid_state_observer_bridge_];
    }
  }

  scroll_observer_ = [[GeminiScrollObserver alloc]
      initWithScrollCallback:base::BindRepeating(
                                 &GeminiBrowserAgent::OnScrollEvent,
                                 weak_factory_.GetWeakPtr())];

  if (identity_manager_) {
    identity_manager_->AddObserver(this);
  }
  last_known_gemini_availability_ = IsGeminiAvailableForActiveWebState();

  if (gemini_capabilities_manager) {
    gemini_capabilities_manager->UpdateCapabilities();
  }

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  link_opening_handler_ = [[GeminiLinkOpeningHandler alloc]
           initWithURLLoader:UrlLoadingBrowserAgent::FromBrowser(browser_)
      policyBlocklistService:PolicyBlocklistServiceFactory::GetForProfile(
                                 &profile)
          templateURLService:ios::TemplateURLServiceFactory::GetForProfile(
                                 &profile)];
  // Use `static_cast` instead of `HandlerForProtocol` because command handlers
  // have not started dispatching yet when the browser agent is created.
  link_opening_handler_.geminiHandler =
      static_cast<id<GeminiCommands>>(dispatcher);
  link_opening_handler_.sceneHandler =
      static_cast<id<SceneCommands>>(dispatcher);
  ConfigureGemini();

  shared_tabs_manager_ = std::make_unique<GeminiSharedTabsManagerImpl>(
      browser_->GetWebStateList(), profile.GetPrefs(),
      PersistTabContextBrowserAgent::FromBrowser(browser_),
      base::BindRepeating(&GeminiBrowserAgent::is_floaty_invoked,
                          base::Unretained(this)),
      base::BindRepeating(&GeminiBrowserAgent::IsTabGridVisible,
                          base::Unretained(this)));

  if (IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }

  session_metrics_manager_ = [[GeminiSessionMetricsManager alloc] init];
  gemini_container_mediator_ = [[GeminiContainerMediator alloc]
            initWithBrowser:browser_
               actorService:nullptr
      authenticationService:authentication_service_
               eventHandler:this
          sharedTabsManager:shared_tabs_manager_.get()
      sessionMetricsManager:session_metrics_manager_];
}

GeminiBrowserAgent::~GeminiBrowserAgent() {
  LogLiveSessionMetrics(/*floaty_dismissed=*/true);
  [link_opening_handler_ disconnect];
  link_opening_handler_ = nil;

  if (identity_manager_) {
    identity_manager_->RemoveObserver(this);
    identity_manager_ = nullptr;
  }

  if (browser_) {
    browser_->RemoveObserver(this);
  }

  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    [gemini_container_mediator_ disconnect];
    gemini_container_mediator_ = nil;
    session_metrics_manager_ = nil;
  }

  if (keyboard_show_observer_) {
    [[NSNotificationCenter defaultCenter]
        removeObserver:keyboard_show_observer_];
    keyboard_show_observer_ = nil;
  }
  if (keyboard_hide_observer_) {
    [[NSNotificationCenter defaultCenter]
        removeObserver:keyboard_hide_observer_];
    keyboard_hide_observer_ = nil;
  }
  if (application_foregrounding_observer_) {
    [[NSNotificationCenter defaultCenter]
        removeObserver:application_foregrounding_observer_];
    application_foregrounding_observer_ = nil;
  }
  [scene_state_observer_ disconnect];
  scene_state_observer_ = nil;

  if (tab_grid_state_observer_bridge_ && browser_) {
    SceneState* scene_state = browser_->GetSceneState();
    [scene_state.tabGridState removeObserver:tab_grid_state_observer_bridge_];
  }
  tab_grid_state_observer_bridge_ = nil;

  web::WebState* active_web_state =
      browser_->GetWebStateList()->GetActiveWebState();
  if (active_web_state) {
    [active_web_state->GetWebViewProxy().scrollViewProxy
        removeObserver:scroll_observer_];
  }
  scroll_observer_ = nil;

  if (fullscreen_controller_) {
    fullscreen_controller_->RemoveObserver(this);
    fullscreen_controller_ = nullptr;
  }

  StopObserving();
}

void GeminiBrowserAgent::BrowserDestroyed(Browser* browser) {
  CancelPendingPresentation();

  [link_opening_handler_ disconnect];
  link_opening_handler_ = nil;

  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    [gemini_container_mediator_ disconnect];
    gemini_container_mediator_ = nil;
    session_metrics_manager_ = nil;
  }

  shared_tabs_manager_->Shutdown();
  pref_change_registrar_.RemoveAll();

  if (identity_manager_) {
    identity_manager_->RemoveObserver(this);
    identity_manager_ = nullptr;
  }

  feature_engagement_tracker_ = nullptr;
  authentication_service_ = nullptr;
  browser->RemoveObserver(this);
}

GeminiSharedTabsManager* GeminiBrowserAgent::GetSharedTabsManager() {
  return shared_tabs_manager_.get();
}

base::WeakPtr<GeminiBrowserAgent> GeminiBrowserAgent::AsWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

id<BWGLinkOpeningDelegate> GeminiBrowserAgent::GetLinkOpeningHandler() {
  return link_opening_handler_;
}

void GeminiBrowserAgent::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void GeminiBrowserAgent::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

bool GeminiBrowserAgent::IsGeminiAvailableForActiveWebState() const {
  GeminiTabHelper* tab_helper = GetActiveTabHelper();
  return tab_helper && tab_helper->IsGeminiAvailableForWebState();
}

bool GeminiBrowserAgent::IsFloatyVisible() const {
  if (!is_floaty_invoked_) {
    return false;
  }

  web::WebState* active_web_state =
      browser_->GetWebStateList()->GetActiveWebState();
  if (!active_web_state) {
    return false;
  }

  bool is_web_state_visible = active_web_state->IsVisible();
  if (!is_web_state_visible && !IsChromeNextIaEnabled()) {
    return false;
  }

  ProfileIOS* profile = browser_->GetProfile();
  return gemini::IsGeminiAvailable(gemini::EntryPoint::Unknown, profile,
                                   active_web_state)
      .enabled;
}

bool GeminiBrowserAgent::IsInGeminiLiveMode() const {
  return is_floaty_invoked_ &&
         gemini::IsFeatureAvailable(gemini::Feature::kLive,
                                    browser_->GetProfile()) &&
         ios::provider::GetCurrentMode() ==
             ios::provider::GeminiViewMode::kLive;
}

gemini::EntryPoint GeminiBrowserAgent::GetEntryPoint() const {
  return entry_point_;
}

void GeminiBrowserAgent::ConfigureGemini() {
  if (!authentication_service_ ||
      !authentication_service_->HasPrimaryIdentity()) {
    return;
  }

  ProfileIOS* profile = browser_->GetProfile();
  GeminiStartupConfiguration* config =
      [[GeminiStartupConfiguration alloc] init];
  config.authService = authentication_service_;
  config.linkOpeningHandler = link_opening_handler_;
  config.imageRemixEnabled =
      gemini::IsFeatureAvailable(gemini::Feature::kImageRemix, profile);
  config.geminiLiveEnabled =
      gemini::IsFeatureAvailable(gemini::Feature::kLive, profile);
  // TODO(crbug.com/591139293): Scope browser actuation per profile, since the
  // startup configuration is shared by all profiles.
  config.actuationModeEnabled = IsActuationModeEnabled(profile);

  ios::provider::ConfigureWithStartupConfiguration(config);
}

void GeminiBrowserAgent::UpdateGeminiAvailability() {
  bool available = IsGeminiAvailableForActiveWebState();
  if (available != last_known_gemini_availability_) {
    last_known_gemini_availability_ = available;
    for (auto& observer : observers_) {
      observer.OnGeminiAvailabilityChanged(available);
    }
  }
}

void GeminiBrowserAgent::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event) {
  signin::PrimaryAccountChangeEvent::Type event_type =
      event.GetEventTypeFor(signin::ConsentLevel::kSignin);

  if (event_type == signin::PrimaryAccountChangeEvent::Type::kSet) {
    ConfigureGemini();
  }

  if (event_type != signin::PrimaryAccountChangeEvent::Type::kNone) {
    browser_->GetProfile()->GetPrefs()->ClearPref(prefs::kGeminiConversationId);
  }
}

void GeminiBrowserAgent::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  if (identity_manager_) {
    identity_manager_->RemoveObserver(this);
    identity_manager_ = nullptr;
  }
}

// Called when account capabilities are updated in the background. This ensures
// we re-configure Gemini once the user's capabilities (like age eligibility)
// finish syncing from the server after sign-in.
void GeminiBrowserAgent::OnExtendedAccountInfoUpdated(
    const AccountInfo& account_info) {
  if (identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .account_id == account_info.GetAccountId()) {
    ConfigureGemini();
    UpdateGeminiAvailability();
    UpdateGeminiLiveIconVisibility();
  }
}

void GeminiBrowserAgent::OnKeyboardStateChanged(bool is_visible) {
  if (is_visible == is_keyboard_visible_) {
    return;
  }

  is_keyboard_visible_ = is_visible;
  if (gemini::IsFeatureAvailable(gemini::Feature::kLive,
                                 browser_->GetProfile())) {
    ios::provider::SetLiveCaptionsNumberOfLines(is_visible ? 1 : -1);
  }

  if (is_visible) {
    // If the floaty is expanded but not thinking or temporarily hidden, the
    // floaty should not be hidden on keyboard updates. However, focusing the
    // omnibox should always hide the floaty. While standard Chat mode is
    // collapsed when minimized (bypassing this check), Live mode operates in
    // the kExpanded state while active. Checking `is_omnibox_focused` ensures
    // that Live mode is also successfully hidden when focusing the omnibox.
    if (ShouldIgnoreKeyboardUpdate()) {
      return;
    }

    is_hidden_by_keyboard_ = true;
    HideFloatyIfInvoked(/*animated=*/false,
                        gemini::FloatyUpdateSource::Keyboard);
    return;
  }

  if (is_hidden_by_keyboard_) {
    if (IsOmniboxFocused()) {
      return;
    }
    ShowFloatyIfInvoked(/*animated=*/false,
                        gemini::FloatyUpdateSource::Keyboard);
    is_hidden_by_keyboard_ = false;
  }
}

void GeminiBrowserAgent::OnAppWillEnterForeground() {
  if (IsGeminiAureusForegroundQuotaRefreshEnabled()) {
    // Refresh quota info to ensure that if the user exhausts their quota in
    // another app and returns to Chrome, Chrome will have the updated info so
    // it can disable relevant features accordingly.
    ios::provider::ForceRefreshQuotaInfo();
  }
}

void GeminiBrowserAgent::OnSceneActivationLevelChanged(
    SceneActivationLevel level) {
  if (level == SceneActivationLevelBackground) {
    if (is_floaty_invoked_ && IsInGeminiLiveMode()) {
      SwitchToChatModeOrDismiss(/*animated=*/false);
    }
  }
  UpdateGeminiLiveIconVisibility(/*animated=*/false);
}

void GeminiBrowserAgent::FullscreenProgressUpdatedForAnimation() {
  if (FullscreenController* controller =
          FullscreenController::FromBrowser(browser_)) {
    FullscreenProgressUpdated(controller, controller->GetProgress() < 0.5
                                              ? kFullscreenEnabled
                                              : kFullscreenDisabled);
  }
}

void GeminiBrowserAgent::ShowLiveSessionDormantSnackbar(int message_id) {
  id<SnackbarCommands> snackbar_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(), SnackbarCommands);

  SnackbarMessage* message = [[SnackbarMessage alloc]
      initWithTitle:l10n_util::GetNSString(message_id)];

  base::WeakPtr<GeminiBrowserAgent> weak_self = weak_factory_.GetWeakPtr();
  message.completionHandler = ^(BOOL completed) {
    if (weak_self) {
      weak_self->SetIsShowingLiveSessionDormantSnackbar(false);
    }
  };

  CGFloat floaty_offset = GetFullyExpandedFloatyOffset();
  CGFloat offset_from_floaty = IsChromeNextIaEnabled()
                                   ? kDormantSnackbarOffsetFromFloatyNext
                                   : kDormantSnackbarOffsetFromFloatyLegacy;
  CGFloat snackbar_offset = floaty_offset + offset_from_floaty;

  if (is_floaty_invoked_) {
    PrepareFloatyToBeShown();
  }

  [snackbar_handler showSnackbarMessage:message bottomOffset:snackbar_offset];
}

void GeminiBrowserAgent::SetIsShowingLiveSessionDormantSnackbar(bool showing) {
  is_showing_live_session_dormant_snackbar_ = showing;
  if (!showing) {
    ResetFullscreenDisabler();
  }
}

void GeminiBrowserAgent::StartGeminiFlow(UIViewController* base_view_controller,
                                         GeminiStartupState* startup_state) {
  [session_metrics_manager_ geminiWillStart];

  // A new flow supersedes a presentation still waiting for page context.
  CancelPendingPresentation();

  web::WebState* web_state = browser_->GetWebStateList()->GetActiveWebState();
  if (!web_state) {
    return;
  }

  GeminiTabHelper* gemini_tab_helper = GetActiveTabHelper();
  if (!gemini_tab_helper) {
    return;
  }

  // Fetch zero-state suggestions while the floaty is being presented.
  if (IsZeroStateSuggestionsEnabled()) {
    gemini_tab_helper->FetchZeroStateSuggestions(base::DoNothing());
  }

  // Set up the presentation, depending on whether the floaty is already
  // invoked.
  if (is_floaty_invoked_) {
    entry_point_ = startup_state.entryPoint;
    CHECK(gemini_container_mediator_, base::NotFatalUntil::M155);
    [gemini_container_mediator_ updateWithStartupState:startup_state];
    if (IsChromeNextIaEnabled() && IsFullscreenRefactoringEnabled()) {
      [HandlerForProtocol(browser_->GetCommandDispatcher(), FullscreenCommands)
          exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                        kUserInitiatedFinishedByCode
                           animated:YES];
    }
    ForceShowFloatyIfInvoked();
    ios::provider::UpdateGeminiViewState(
        ios::provider::GeminiViewState::kExpanded, /*animated=*/true);
    [session_metrics_manager_ geminiStarted:startup_state.isFirstSession];
    return;
  }

  // `updateWithStartupState:` already updates shared tabs when the floaty is
  // invoked. For a new invocation, update shared tabs before generating and
  // saving the active page context so stale tabs are cleared if `web_state` is
  // not already attached.
  shared_tabs_manager_->UpdateSharedTabsForActiveWebState(web_state);

  if (startup_state.shouldAutoSubmit) {
    // The SDK sends an auto-submitted prompt as soon as the floaty appears,
    // with the page context the floaty was configured with. Defer the
    // invocation until the full page context is generated so the prompt is
    // answered with the page content rather than only its URL and title. An
    // invoked floaty does not need to wait: prompts are only auto-submitted
    // from contextual cues, which are not shown while the floaty is invoked,
    // even when it is collapsed.
    pending_presentation_ = base::BindOnce(&GeminiBrowserAgent::InvokeNewFloaty,
                                           weak_factory_.GetWeakPtr(),
                                           base_view_controller, startup_state);
    pending_presentation_timer_.Start(
        FROM_HERE, kAutoSubmitPageContextTimeout,
        base::BindOnce(&GeminiBrowserAgent::OnPendingPresentationTimeout,
                       weak_factory_.GetWeakPtr()));
    gemini_tab_helper->GeneratePageContext(
        base::BindRepeating(&GeminiBrowserAgent::RunPendingPresentation,
                            pending_presentation_weak_factory_.GetWeakPtr()));
  } else {
    InvokeNewFloaty(base_view_controller, startup_state,
                    /*page_context=*/nil);
  }
}

void GeminiBrowserAgent::InvokeNewFloaty(UIViewController* base_view_controller,
                                         GeminiStartupState* startup_state,
                                         GeminiPageContext* page_context) {
  // Set on invocation rather than when the flow starts so that a deferred
  // invocation that is cancelled, e.g. by a tab switch, leaves no stale entry
  // point behind.
  entry_point_ = startup_state.entryPoint;
  SetSessionCommandHandlers();

  CHECK(gemini_container_mediator_, base::NotFatalUntil::M155);
  [gemini_container_mediator_.gatewayManager.pageStateChangeHandler
      setBaseViewController:base_view_controller];
  GeminiConfiguration* config = [gemini_container_mediator_
      createGeminiConfigurationForActiveWebState:startup_state
                                     pageContext:page_context];
  config.baseViewController = base_view_controller;
  config.initialBottomOffset = GetFloatyOffset();
  config.hostWindowScene = browser_->GetSceneState().scene;

  // The floaty reports its expansion as soon as it appears. When it is invoked
  // with a freshly generated `page_context`, skip the regeneration this
  // normally triggers: pushing a new page context would cancel the SDK's
  // preparation of `page_context`, which the auto-submitted prompt waits for.
  skip_page_context_generation_on_expansion_ = page_context != nil;

  DismissGeminiFromOtherWindows(base::BindOnce(
      &GeminiBrowserAgent::InvokeFloaty, weak_factory_.GetWeakPtr(), config));

  [session_metrics_manager_ geminiStarted:startup_state.isFirstSession];

  // Request full page context generation, which will update the floaty once
  // it's available. Skipped when the floaty is invoked with an already
  // generated `page_context`, since a regeneration right after the invocation
  // would race the auto-submitted prompt.
  if (!page_context) {
    [gemini_container_mediator_ requestActivePageContextGeneration];
  }
}

void GeminiBrowserAgent::RunPendingPresentation(
    GeminiPageContext* page_context) {
  pending_presentation_timer_.Stop();
  // Generation can call back again after the presentation (e.g. when a page
  // that was still loading finishes), in which case there is nothing to do.
  if (!pending_presentation_) {
    return;
  }
  std::move(pending_presentation_).Run(page_context);
}

void GeminiBrowserAgent::OnPendingPresentationTimeout() {
  RunPendingPresentation(/*page_context=*/nil);
}

void GeminiBrowserAgent::CancelPendingPresentation() {
  pending_presentation_timer_.Stop();
  pending_presentation_.Reset();
  pending_presentation_weak_factory_.InvalidateWeakPtrs();
}

void GeminiBrowserAgent::ShowGeminiLiveMicrophoneAlert(
    UIViewController* base_view_controller,
    void (^completion)(BOOL granted)) {
  AVAuthorizationStatus status =
      [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
  switch (status) {
    case AVAuthorizationStatusNotDetermined: {
      RecordLiveOSMicPromptShown();
      [AVCaptureDevice
          requestAccessForMediaType:AVMediaTypeAudio
                  completionHandler:^(BOOL granted) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                      if (granted) {
                        RecordLiveOSMicPromptAllowed();
                        if (!browser_->GetProfile()->GetPrefs()->GetBoolean(
                                prefs::kIOSGeminiLiveMicrophoneSetting)) {
                          ShowGeminiMicrophonePermissionAlert(
                              base_view_controller,
                              browser_->GetProfile()->AsWeakPtr(), completion);
                        } else {
                          if (completion) {
                            completion(YES);
                          }
                        }
                      } else {
                        RecordLiveOSMicPromptDenied();
                        // If user reject mic permission on the
                        // native iOS alert, we call completion to
                        // reset state.
                        if (completion) {
                          completion(NO);
                        }
                      }
                    });
                  }];
      break;
    }
    case AVAuthorizationStatusAuthorized:
      if (!browser_->GetProfile()->GetPrefs()->GetBoolean(
              prefs::kIOSGeminiLiveMicrophoneSetting)) {
        ShowGeminiMicrophonePermissionAlert(base_view_controller,
                                            browser_->GetProfile()->AsWeakPtr(),
                                            completion);
        break;
      }
      if (completion) {
        completion(YES);
      }
      break;
    case AVAuthorizationStatusDenied:
    case AVAuthorizationStatusRestricted:
      ShowMicrophoneSettingsAlert(base_view_controller, completion);
      break;
  }
}

void GeminiBrowserAgent::UpdateGeminiLiveIconVisibility(bool animated) {
  if (IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }
  gemini::UpdateGeminiLiveIconVisibility(browser_->GetProfile(),
                                         IsInGeminiLiveMode());
}

CGFloat GeminiBrowserAgent::GetFloatyOffset() {
  CHECK(IsFullscreenInitialized());

  CGFloat max_bottom_inset = 0;

  SceneState* scene_state = browser_->GetSceneState();
  if (IsChromeNextIaEnabled() && IsTabGridVisible()) {
    if (scene_state.layoutState.appBarPosition == AppBarPosition::kBottom) {
      max_bottom_inset = AppBarHeightPortrait();
    } else {
      max_bottom_inset = 0;
    }
  } else {
    max_bottom_inset =
        IsFullscreenRefactoringEnabled()
            ? FullscreenBrowserAgent::FromBrowser(browser_)->max_insets().bottom
            : fullscreen_controller_->GetMaxViewportInsets().bottom;
  }

  if (!IsFullscreenRefactoringEnabled() && IsChromeNextIaEnabled()) {
    // The legacy FullscreenController is unaware of the App Bar's height.
    // If the App Bar is at the bottom, explicitly account for it to ensure
    // the floaty positions correctly above it.
    LayoutGuideCenter* layout_guide_center =
        LayoutGuideCenterForScene(scene_state);
    UIView* app_bar_view =
        [layout_guide_center referencedViewUnderName:kAppBarGuide];
    if (app_bar_view &&
        scene_state.layoutState.appBarPosition == AppBarPosition::kBottom) {
      CGFloat portrait_height = CurrentAppBarHeightPortrait(
          is_floaty_invoked_,
          scene_state.layoutState.assistantContainerInvoked);
      max_bottom_inset += portrait_height;
    }
  }

  if (scene_state && scene_state.window && IsLandscape(scene_state.window)) {
    max_bottom_inset += scene_state.window.safeAreaInsets.bottom;
  }

  CGFloat bottomMargin;
  if (IsChromeNextIaEnabled()) {
    CGFloat safeAreaBottom = scene_state.window.safeAreaInsets.bottom;
    bottomMargin = safeAreaBottom - kFloatingBottomMargin;

  } else {
    bottomMargin =
        kFloatyIntrinsicPaddingCorrection - kLegacyFloatingBottomMargin;
  }

  CGFloat offset = (max_bottom_inset * GetFloatyProgress()) - bottomMargin;

  return offset;
}

CGFloat GeminiBrowserAgent::GetFullyExpandedFloatyOffset() {
  CHECK(IsFullscreenInitialized());
  CGFloat max_bottom_inset =
      IsFullscreenRefactoringEnabled()
          ? FullscreenBrowserAgent::FromBrowser(browser_)->max_insets().bottom
          : fullscreen_controller_->GetMaxViewportInsets().bottom;

  SceneState* scene_state = browser_->GetSceneState();

  if (!IsFullscreenRefactoringEnabled() && IsChromeNextIaEnabled()) {
    // The legacy FullscreenController is unaware of the App Bar's height.
    // If the App Bar is at the bottom, explicitly account for it to ensure
    // the floaty positions correctly above it.
    LayoutGuideCenter* layout_guide_center =
        LayoutGuideCenterForScene(scene_state);
    UIView* app_bar_view =
        [layout_guide_center referencedViewUnderName:kAppBarGuide];
    if (app_bar_view &&
        scene_state.layoutState.appBarPosition == AppBarPosition::kBottom) {
      CGFloat portrait_height = CurrentAppBarHeightPortrait(
          is_floaty_invoked_,
          scene_state.layoutState.assistantContainerInvoked);
      max_bottom_inset += portrait_height;
    }
  }

  if (scene_state && scene_state.window && IsLandscape(scene_state.window)) {
    max_bottom_inset += scene_state.window.safeAreaInsets.bottom;
  }

  CGFloat offset = max_bottom_inset - kFloatyIntrinsicPaddingCorrection;

  return offset;
}

CGFloat GeminiBrowserAgent::GetFloatyProgress() {
  if (IsFullscreenRefactoringEnabled()) {
    // If there is a collapsing bottom toolbar, track the bottom progress.
    // Otherwise (e.g., in landscape where there is no bottom toolbar), fall
    // back to tracking the top progress.
    FullscreenBrowserAgent* agent =
        FullscreenBrowserAgent::FromBrowser(browser_);
    return (agent->max_insets().bottom > 0) ? agent->bottom_progress()
                                            : agent->top_progress();
  }
  return fullscreen_controller_->GetProgress();
}

void GeminiBrowserAgent::InvokeFloaty(GeminiConfiguration* config) {
  PrepareFloatyToBeShown();
  ios::provider::StartGeminiOverlay(config);
  last_shown_view_state_ = ios::provider::GetCurrentGeminiViewState();
  is_floaty_invoked_ = true;
  CHECK(gemini_container_mediator_, base::NotFatalUntil::M155);
  [gemini_container_mediator_ onFloatyInvoked];
  if (IsChromeNextIaEnabled()) {
    ios::provider::UpdateOverlayOffsetWithOpacity(GetFloatyOffset(),
                                                  GetFloatyProgress());
  }
  for (auto& observer : observers_) {
    observer.OnFloatyInvokedChanged(is_floaty_invoked_);
  }
  UpdateGeminiLiveIconVisibility();
}

void GeminiBrowserAgent::SetContainerInvoked(bool is_invoked) {
  if (is_gemini_invoked_ == is_invoked) {
    return;
  }
  is_gemini_invoked_ = is_invoked;
  for (auto& observer : observers_) {
    observer.OnFloatyInvokedChanged(is_gemini_invoked_);
  }
}

void GeminiBrowserAgent::ForceShowFloatyIfInvoked() {
  if (!is_floaty_invoked_ || !IsFullscreenInitialized()) {
    return;
  }

  ios::provider::UpdateOverlayOffsetWithOpacity(GetFloatyOffset(),
                                                kFloatyShownOpacity);
  is_floaty_temporarily_hidden_ = false;
}

bool GeminiBrowserAgent::ShouldShowFloatyForSource(
    gemini::FloatyUpdateSource source) {
  bool is_source_query_response =
      source == gemini::FloatyUpdateSource::ForcedFromQueryResponse;

  // Re-show the floaty if a user receives a query response.
  return is_floaty_temporarily_hidden_ ? !is_source_query_response
                                       : is_source_query_response;
}

void GeminiBrowserAgent::UpdateActiveTabHelperWithPresentedSource(
    gemini::FloatyUpdateSource source,
    bool is_presented) {
  if (ShouldIgnoreUpdateForDormantSnackbar(source)) {
    return;
  }
  GeminiTabHelper* gemini_tab_helper = GetActiveTabHelper();
  if (!gemini_tab_helper) {
    return;
  }
  gemini_tab_helper->UpdatePresentedSource(source, is_presented);
}

void GeminiBrowserAgent::UpdateForTraitCollection(
    UITraitCollection* traitCollection) {
  if (is_floaty_temporarily_hidden_) {
    return;
  }

  // Update the offset for a device orientation update to landscape or portrait.
  ios::provider::UpdateOverlayOffsetWithOpacity(GetFloatyOffset(),
                                                GetFloatyProgress());
}

void GeminiBrowserAgent::HandleDormantStatus(
    ios::provider::GeminiDormantReason dormant_reason) {
  std::optional<int> message_id =
      gemini::GetLiveDormantSnackbarMessageId(dormant_reason);
  if (!message_id.has_value()) {
    // Mode switches to chat default to `kExpanded` when no dormant snackbar
    // needs to be shown.
    SwitchToChatModeOrDismiss(/*animated=*/true,
                              ios::provider::GeminiViewState::kExpanded);
    return;
  }

  // Collapse the floaty when showing a dormant snackbar so the snackbar appears
  // above the minimized pill without overlapping the expanded chat UI.
  SwitchToChatModeOrDismiss(/*animated=*/true,
                            ios::provider::GeminiViewState::kCollapsed);
  is_showing_live_session_dormant_snackbar_ = true;
  ShowLiveSessionDormantSnackbar(*message_id);
}

void GeminiBrowserAgent::LogLiveStatusTransition(
    ios::provider::GeminiClientMode old_status,
    ios::provider::GeminiClientMode new_status) {
  if (gemini::IsGeminiLivePromptSubmitted(old_status, new_status)) {
    bool has_attached_context =
        ios::provider::GetCurrentPageContextAttachmentState() ==
        ios::provider::GeminiPageContextAttachmentState::kAttached;
    RecordGeminiLivePromptSent(has_attached_context);
  }

  if (old_status == ios::provider::GeminiClientMode::kResponding &&
      new_status != ios::provider::GeminiClientMode::kResponding) {
    if (!live_response_start_time_.is_null()) {
      base::TimeDelta duration =
          base::TimeTicks::Now() - live_response_start_time_;
      RecordGeminiLiveResponseDuration(duration);
      live_response_start_time_ = base::TimeTicks();
    }
  }

  if (old_status == ios::provider::GeminiClientMode::kThinking &&
      new_status != ios::provider::GeminiClientMode::kResponding) {
    live_thinking_start_time_ = base::TimeTicks();
  }
}

void GeminiBrowserAgent::LogLiveSessionMetrics(bool floaty_dismissed) {
  if (!live_session_start_time_.is_null() &&
      (floaty_dismissed || !IsInGeminiLiveMode())) {
    live_session_accumulated_duration_ +=
        base::TimeTicks::Now() - live_session_start_time_;
    live_session_start_time_ = base::TimeTicks();

    RecordGeminiLiveTurnCount(live_turn_count_);
    live_turn_count_ = 0;
    live_response_start_time_ = base::TimeTicks();
    live_thinking_start_time_ = base::TimeTicks();
  }

  if (floaty_dismissed) {
    if (!live_session_accumulated_duration_.is_zero()) {
      RecordGeminiLiveAccumulatedDuration(live_session_accumulated_duration_);
      live_session_accumulated_duration_ = base::TimeDelta();
    }
  }
}

#pragma mark - GeminiContainerMediatorEventHandler

void GeminiBrowserAgent::OnViewStateChanged(
    ios::provider::GeminiViewState view_state) {
  UpdateLiveModeUI();

  if (view_state == ios::provider::GeminiViewState::kExpanded) {
    if (last_shown_view_state_ != ios::provider::GeminiViewState::kExpanded) {
      PrepareFloatyToBeShown();
    }
    if (is_floaty_temporarily_hidden_) {
      ForceShowFloatyIfInvoked();
      is_hidden_by_keyboard_ = false;
    }
    if (skip_page_context_generation_on_expansion_) {
      skip_page_context_generation_on_expansion_ = false;
    } else {
      [gemini_container_mediator_ requestActivePageContextGeneration];
    }
  } else if (view_state == ios::provider::GeminiViewState::kCollapsed) {
    ResetFullscreenDisabler();
  } else if (view_state == ios::provider::GeminiViewState::kHidden) {
    ResetFullscreenDisabler();
  }
}

void GeminiBrowserAgent::OnProcessingStatusChanged(
    ios::provider::GeminiClientMode processing_status,
    ios::provider::GeminiDormantReason dormant_reason) {
  UpdateGeminiLiveIconVisibility();
  if (!IsInGeminiLiveMode()) {
    return;
  }

  // The page context updates are now migrated to GeminiContainerMediator.
  // TODO(crbug.com/562532278): Migrate the metrics recording as well.
  LogLiveStatusTransition(processing_status_, processing_status);

  processing_status_ = processing_status;
  switch (processing_status) {
    case ios::provider::GeminiClientMode::kListening:
      // Catches session start after the Live FRE (where `OnModeChanged()` skips
      // logging until all permissions, including native mic, are granted).
      LogLiveSessionStartedMetrics();
      break;
    case ios::provider::GeminiClientMode::kThinking:
      live_thinking_start_time_ = base::TimeTicks::Now();
      break;
    case ios::provider::GeminiClientMode::kResponding: {
      live_turn_count_++;
      live_response_start_time_ = base::TimeTicks::Now();
      if (!live_thinking_start_time_.is_null()) {
        base::TimeDelta latency =
            live_response_start_time_ - live_thinking_start_time_;
        RecordGeminiLiveResponseLatency(latency);
        live_thinking_start_time_ = base::TimeTicks();
      }
      break;
    }
    case ios::provider::GeminiClientMode::kDormant:
      RecordGeminiLiveDormantReason(dormant_reason);
      if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
        HandleDormantStatus(dormant_reason);
      }
      LogLiveSessionMetrics();
      break;
    default:
      // No-op.
      break;
  }
}

void GeminiBrowserAgent::CollapseFloatyIfInvoked() {
  if (!is_floaty_invoked_) {
    return;
  }

  ios::provider::UpdateGeminiViewState(
      ios::provider::GeminiViewState::kCollapsed, /*animated=*/true);
}

void GeminiBrowserAgent::SetLastShownViewState(
    ios::provider::GeminiViewState view_state) {
  if (view_state == ios::provider::GeminiViewState::kHidden ||
      view_state == ios::provider::GeminiViewState::kUnknown ||
      view_state == last_shown_view_state_) {
    return;
  }

  const bool is_collapse_or_expand_transition =
      (view_state == ios::provider::GeminiViewState::kCollapsed &&
       last_shown_view_state_ == ios::provider::GeminiViewState::kExpanded) ||
      (view_state == ios::provider::GeminiViewState::kExpanded &&
       last_shown_view_state_ == ios::provider::GeminiViewState::kCollapsed);
  if (is_collapse_or_expand_transition) {
    [session_metrics_manager_ didChangeViewState:view_state];
  }
  last_shown_view_state_ = view_state;
}

void GeminiBrowserAgent::OnLiveButtonTapped() {
  RecordLiveButtonTapped();
  if (feature_engagement_tracker_) {
    feature_engagement_tracker_->NotifyEvent(
        feature_engagement::events::kIOSGeminiLiveUsed);
  }
}

void GeminiBrowserAgent::OnGeminiLiveUserDidPressStopButton() {
  // TODO(crbug.com/513271981): Record metrics when the user presses the Live
  // stop button.
}

void GeminiBrowserAgent::OnGeminiLiveUserDidBargeIn() {
  processing_status_ = ios::provider::GeminiClientMode::kTranscribing;
  [gemini_container_mediator_ requestActivePageContextGeneration];
}

void GeminiBrowserAgent::OnModeChanged(ios::provider::GeminiViewMode mode) {
  if (IsFullscreenInitialized()) {
    if (IsFullscreenRefactoringEnabled()) {
      [HandlerForProtocol(browser_->GetCommandDispatcher(), FullscreenCommands)
          exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                        kUserInitiatedFinishedByCode
                           animated:YES];
    } else {
      fullscreen_controller_->ExitFullscreen();
    }
  }

  if (mode == ios::provider::GeminiViewMode::kLive) {
    // We make sure the user already granted all Live preferences and native
    // microphone permission, as the Live FRE causes a mode switch, and if the
    // user dismisses it, metrics will be recorded without the user having ever
    // used Live.
    if (HasGivenAllLivePermissions()) {
      LogLiveSessionStartedMetrics();
    }
    if (last_shown_view_state_ == ios::provider::GeminiViewState::kExpanded) {
      ResetFullscreenDisabler();
    }
  } else {
    LogLiveSessionMetrics();
  }
}

void GeminiBrowserAgent::OnGeminiUIDidAppear() {
  ResetFullscreenDisabler();
}

// TODO(crbug.com/590376812): `GeminiBrowserAgent` is a `Browser`-level object
// and should not iterate over all `ProfileIOS` nor all `Browser` instances as
// this is a layering violation. Instead a delegate should be injected that is
// at higher-level and can perform this operation (e.g. a `AppAgent`).
void GeminiBrowserAgent::DismissGeminiFromOtherWindows(
    base::OnceClosure completion) {
  // Collect all browsers (excluding the current one) for all profiles.
  std::vector<base::WeakPtr<Browser>> other_browsers;
  for (ProfileIOS* profile :
       GetApplicationContext()->GetProfileManager()->GetLoadedProfiles()) {
    BrowserList* browser_list = BrowserListFactory::GetForProfile(profile);
    const std::set<Browser*>& browsers =
        browser_list->BrowsersOfType(BrowserList::BrowserType::kRegular);
    for (Browser* browser : browsers) {
      if (browser == browser_) {
        continue;
      }
      other_browsers.push_back(browser->AsWeakPtr());
    }
  }

  if (other_browsers.empty()) {
    std::move(completion).Run();
    return;
  }

  // Gate the completion behind this barrier closure which executes it when all
  // other browsers have dismissed their Gemini sessions.
  base::RepeatingClosure barrier =
      base::BarrierClosure(other_browsers.size(), std::move(completion));

  // Dismiss Gemini in all the other browsers for all profiles.
  for (base::WeakPtr<Browser> browser : other_browsers) {
    if (!browser) {
      barrier.Run();
      continue;
    }
    id<GeminiCommands> gemini_handler =
        HandlerForProtocol(browser->GetCommandDispatcher(), GeminiCommands);
    [gemini_handler
        dismissGeminiFlowWithCompletion:base::CallbackToBlock(barrier)];
  }
}

void GeminiBrowserAgent::DismissFloaty() {
  // No-op if the floaty is not currently invoked. This can happen when
  // `SceneCoordinator` attempts to dismiss all active modals.
  if (!is_floaty_invoked_) {
    return;
  }

  // If the floaty is temporarily hidden i.e. as part of a view controller being
  // shown underneath the Gemini floaty, don't clean up and reset internal
  // Gemini properties. Clean up should occur if a user taps the floaty to
  // dismiss it or the browser agent destructing.
  if (is_floaty_temporarily_hidden_) {
    return;
  }

  LogLiveSessionMetrics(/*force=*/true);

  CHECK(gemini_container_mediator_, base::NotFatalUntil::M155);
  [gemini_container_mediator_ onFloatyDismiss];

  [session_metrics_manager_
      sessionDismissedWithViewState:last_shown_view_state_];

  last_shown_view_state_ = ios::provider::GeminiViewState::kUnknown;
  is_floaty_invoked_ = false;
  for (auto& observer : observers_) {
    observer.OnFloatyInvokedChanged(is_floaty_invoked_);
  }
  is_hidden_by_keyboard_ = false;
  processing_status_ = ios::provider::GeminiClientMode::kUnknown;
  entry_point_ = gemini::EntryPoint::Unknown;
  ResetFullscreenDisabler();
}

void GeminiBrowserAgent::ForceDismissFloaty() {
  if (!is_floaty_invoked_) {
    return;
  }
  is_floaty_temporarily_hidden_ = false;
  DismissFloaty();
}

void GeminiBrowserAgent::SwitchToChatModeOrDismiss(
    bool animated,
    ios::provider::GeminiViewState target_state) {
  GeminiTabHelper* tab_helper = GetActiveTabHelper();
  if (tab_helper && !tab_helper->IsGeminiChatAvailableForWebState()) {
    DismissFloaty();
  } else {
    ios::provider::SwitchToMode(ios::provider::GeminiViewMode::kFloaty,
                                target_state, animated);
  }
}

bool GeminiBrowserAgent::ShouldIgnoreUpdateForDormantSnackbar(
    gemini::FloatyUpdateSource source) const {
  return is_showing_live_session_dormant_snackbar_ &&
         source == gemini::FloatyUpdateSource::Snackbar;
}

void GeminiBrowserAgent::HideFloatyIfInvoked(
    bool animated,
    gemini::FloatyUpdateSource source) {
  if (ShouldIgnoreUpdateForDormantSnackbar(source)) {
    return;
  }
  UpdateActiveTabHelperWithPresentedSource(source, /*is_presented=*/true);

  if (!is_floaty_invoked_) {
    return;
  }

  if (IsInGeminiLiveMode()) {
    UpdateLiveModeUI();
    // In Gemini Live mode, the overlay is persistent. Navigation, tab grid
    // transitions, or entering an ineligible page should not temporarily hide
    // the floaty overlay.
    if (source == gemini::FloatyUpdateSource::WebNavigation ||
        source == gemini::FloatyUpdateSource::TabGrid ||
        source == gemini::FloatyUpdateSource::IneligibleSite) {
      return;
    }
  }

  floaty_hidden_timestamp_ = base::TimeTicks::Now();

  if (is_floaty_temporarily_hidden_) {
    return;
  }

  is_floaty_temporarily_hidden_ = true;
  ios::provider::GeminiViewState current_view_state =
      ios::provider::GetCurrentGeminiViewState();
  SetLastShownViewState(current_view_state);
  RecordFloatyHiddenFromSource(source);

  ios::provider::UpdateOverlayOffsetWithOpacity(GetFloatyOffset(),
                                                kFloatyHiddenOpacity);
}

void GeminiBrowserAgent::ShowFloatyIfInvoked(
    bool animated,
    gemini::FloatyUpdateSource source) {
  if (ShouldIgnoreUpdateForDormantSnackbar(source)) {
    return;
  }
  UpdateActiveTabHelperWithPresentedSource(source, /*is_presented=*/false);

  if (!is_floaty_invoked_) {
    return;
  }

  // `HideFloatyIfInvoked()` may be called when a view controller
  // dismisses. If a view controller dismisses as part of presenting another
  // view controller, the floaty should not show.
  base::TimeDelta time_since_last_hidden =
      base::TimeTicks::Now() - floaty_hidden_timestamp_;
  bool triggered_during_transition =
      time_since_last_hidden <= base::Seconds(kViewTransitionTime);

  if (IsInGeminiLiveMode()) {
    UpdateLiveModeUIAndMaybeContext();
    if (source == gemini::FloatyUpdateSource::WebNavigation) {
      return;
    }
    // The persistent Live overlay must stay hidden while another view
    // controller (e.g. Settings) is being presented.
    if (source == gemini::FloatyUpdateSource::ViewTransition &&
        triggered_during_transition) {
      return;
    }
    ForceShowFloatyIfInvoked();
    return;
  }

  if (!ShouldShowFloatyForSource(source)) {
    return;
  }

  // Web navigations, context menu dismissals, and keyboard dismissals should
  // not be treated as view transitions: these dismissals can occur quickly
  // after presentation (e.g. rapid omnibox focus/defocus), and the floaty must
  // be restored to avoid leaving it permanently hidden.
  bool is_web_navigation = source == gemini::FloatyUpdateSource::WebNavigation;
  bool is_context_menu = source == gemini::FloatyUpdateSource::ContextMenu;
  bool is_keyboard = source == gemini::FloatyUpdateSource::Keyboard;

  GeminiTabHelper* gemini_tab_helper = GetActiveTabHelper();
  bool should_block =
      gemini_tab_helper && gemini_tab_helper->ShouldBlockFloatyFromShowing();
  if ((!is_web_navigation && !is_context_menu && !is_keyboard &&
       triggered_during_transition) ||
      should_block) {
    return;
  }

  RecordGeminiViewStateHiddenToShown(last_shown_view_state_);
  RecordFloatyShownFromSource(source);
  is_floaty_temporarily_hidden_ = false;

  // Exit fullscreen to prepare floaty for incoming response stream.
  if (source == gemini::FloatyUpdateSource::ForcedFromQueryResponse) {
    PrepareFloatyToBeShown();
  }

  // Animate the floaty back into view and release the fullscreen disabler
  // once the animation completes.
  base::WeakPtr<GeminiBrowserAgent> weak_self = weak_factory_.GetWeakPtr();
  [UIView animateWithDuration:kFloatyAnimationDuration
                   animations:base::CallbackToBlock(base::BindRepeating(
                                  &GeminiBrowserAgent::ForceShowFloatyIfInvoked,
                                  weak_self))
                   completion:^(BOOL finished) {
                     if (weak_self) {
                       weak_self->ResetFullscreenDisabler();
                     }
                   }];
}

#pragma mark - TabsDependencyInstaller

void GeminiBrowserAgent::OnWebStateInserted(web::WebState* web_state) {}

void GeminiBrowserAgent::OnWebStateRemoved(web::WebState* web_state) {}

void GeminiBrowserAgent::OnWebStateDeleted(web::WebState* web_state) {
  // A pending presentation was requested for the active tab, which is still
  // active while it is being closed. Closing a background tab, e.g. from the
  // tab strip, keeps it.
  if (web_state == browser_->GetWebStateList()->GetActiveWebState()) {
    CancelPendingPresentation();
  }
}

void GeminiBrowserAgent::OnActiveWebStateChanged(web::WebState* old_active,
                                                 web::WebState* new_active) {
  // A pending presentation was requested for `old_active` and must not present
  // its prompt on `new_active`.
  CancelPendingPresentation();

  if (old_active) {
    GeminiTabHelper* old_tab_helper = GeminiTabHelper::FromWebState(old_active);
    if (old_tab_helper) {
      old_tab_helper->RemoveObserver(this);
    }
    [old_active->GetWebViewProxy().scrollViewProxy
        removeObserver:scroll_observer_];
  }

  if (new_active) {
    GeminiTabHelper* new_tab_helper = GeminiTabHelper::FromWebState(new_active);
    if (new_tab_helper) {
      new_tab_helper->AddObserver(this);
    }
    [new_active->GetWebViewProxy().scrollViewProxy
        addObserver:scroll_observer_];
  }

  UpdateLiveModeUI();
  UpdateGeminiAvailability();
  ResetFullscreenDisabler();
}

void GeminiBrowserAgent::OnScrollEvent() {
  if (!is_floaty_invoked_ || is_keyboard_visible_) {
    return;
  }

  // Catch-all in case the floaty is still in a temporarily hidden state. A
  // fullscreen update implies a user is interacting with the web page,
  // therefore we should force-show the floaty if invoked. Uses the command
  // handler to do eligibility checks outside of this browser agent before
  // showing the floaty.
  if (is_floaty_temporarily_hidden_) {
    id<GeminiCommands> gemini_handler =
        HandlerForProtocol(browser_->GetCommandDispatcher(), GeminiCommands);
    [gemini_handler
        updateFloatyVisibilityIfEligibleAnimated:NO
                                      fromSource:gemini::FloatyUpdateSource::
                                                     ForcedFromScroll];
    return;
  }
}

#pragma mark - GeminiTabHelperObserver

void GeminiBrowserAgent::OnPageContextUpdated(web::WebState* web_state) {
  UpdateGeminiAvailability();
  if (IsInGeminiLiveMode() &&
      processing_status_ == ios::provider::GeminiClientMode::kTranscribing) {
    return;
  }
  UpdateLiveModeUI();
}

void GeminiBrowserAgent::OnGeminiTabHelperDestroyed(
    GeminiTabHelper* tab_helper) {
  tab_helper->RemoveObserver(this);
}

#pragma mark - FullscreenControllerObserver

void GeminiBrowserAgent::FullscreenProgressUpdated(
    FullscreenController* controller,
    CGFloat progress) {
  if (!is_floaty_invoked_ || is_floaty_temporarily_hidden_) {
    return;
  }

  // Avoids fullscreen updates while the keyboard is being used with the
  // floaty. Happens when the omnibox is in the bottom toolbar and the omnibox
  // is minimized as part of the keyboard being displayed.
  if (last_shown_view_state_ == ios::provider::GeminiViewState::kExpanded &&
      is_keyboard_visible_) {
    return;
  }

  ios::provider::UpdateOverlayOffsetWithOpacity(GetFloatyOffset(), progress);
}

void GeminiBrowserAgent::FullscreenWillAnimate(FullscreenController* controller,
                                               FullscreenAnimator* animator) {
  [animator addAnimations:
                base::CallbackToBlock(base::BindRepeating(
                    &GeminiBrowserAgent::FullscreenProgressUpdatedForAnimation,
                    weak_factory_.GetWeakPtr()))];
}

void GeminiBrowserAgent::FullscreenDidAnimate(FullscreenController* controller,
                                              FullscreenAnimatorStyle style) {
  if (style == FullscreenAnimatorStyle::ENTER_FULLSCREEN) {
    FullscreenProgressUpdated(controller, kFullscreenEnabled);
  } else {
    FullscreenProgressUpdated(controller, kFullscreenDisabled);
  }
}

bool GeminiBrowserAgent::IsOmniboxFocused() const {
  OmniboxFocusBrowserAgent* omnibox_agent =
      OmniboxFocusBrowserAgent::FromBrowser(browser_);
  return omnibox_agent && omnibox_agent->IsOmniboxFocused();
}

bool GeminiBrowserAgent::IsTabGridVisible() const {
  SceneState* scene_state = browser_->GetSceneState();
  return scene_state && scene_state.tabGridState.tabGridVisible;
}

bool GeminiBrowserAgent::ShouldIgnoreKeyboardUpdate() const {
  bool is_expanded_not_thinking =
      last_shown_view_state_ == ios::provider::GeminiViewState::kExpanded &&
      ios::provider::GetCurrentClientMode() !=
          ios::provider::GeminiClientMode::kThinking;
  return !IsOmniboxFocused() &&
         (is_expanded_not_thinking || is_floaty_temporarily_hidden_);
}

void GeminiBrowserAgent::UpdateLiveModeUI() {
  if (!IsInGeminiLiveMode()) {
    return;
  }
  GeminiTabHelper* tab_helper = GetActiveTabHelper();
  bool is_eligible =
      tab_helper && tab_helper->IsGeminiChatAvailableForWebState();
  ios::provider::SetLiveStopButtonHidden(!is_eligible);
}

bool GeminiBrowserAgent::UpdateLiveModeUIAndMaybeContext() {
  UpdateLiveModeUI();
  GeminiTabHelper* tab_helper = GetActiveTabHelper();
  if (tab_helper && tab_helper->IsGeminiChatAvailableForWebState()) {
    // If the user is speaking (i.e., transcribing), we block page context
    // updates, to maintain the full context of the page that the user was on
    // when they started wording their query.
    if (processing_status_ == ios::provider::GeminiClientMode::kTranscribing) {
      return true;
    }
    [gemini_container_mediator_ updateFloatyWithPartialPageContext];

    return true;
  }
  return false;
}

void GeminiBrowserAgent::FullscreenControllerWillShutDown(
    FullscreenController* controller) {
  controller->RemoveObserver(this);
  fullscreen_controller_ = nullptr;
}

void GeminiBrowserAgent::FullscreenViewportInsetRangeChanged(
    FullscreenController* controller,
    UIEdgeInsets min_viewport_insets,
    UIEdgeInsets max_viewport_insets) {
  FullscreenProgressUpdated(controller, controller->GetProgress());
}

#pragma mark - FullscreenBrowserAgentObserver

void GeminiBrowserAgent::WillUpdateState(FullscreenBrowserAgent* agent) {
  if (!is_floaty_invoked_ || is_floaty_temporarily_hidden_) {
    return;
  }

  if (last_shown_view_state_ == ios::provider::GeminiViewState::kExpanded &&
      agent->keyboard_obscured_inset() > 0) {
    return;
  }

  ios::provider::UpdateOverlayOffsetWithOpacity(GetFloatyOffset(),
                                                GetFloatyProgress());
}

void GeminiBrowserAgent::DidUpdateObscuredInsetRange(
    FullscreenBrowserAgent* agent) {
  if (!is_floaty_invoked_ || is_floaty_temporarily_hidden_) {
    return;
  }

  if (last_shown_view_state_ == ios::provider::GeminiViewState::kExpanded &&
      agent->keyboard_obscured_inset() > 0) {
    return;
  }

  ios::provider::UpdateOverlayOffsetWithOpacity(GetFloatyOffset(),
                                                GetFloatyProgress());
}

void GeminiBrowserAgent::WillShutDown(FullscreenBrowserAgent* agent) {
  fullscreen_observation_.Reset();
}

#pragma mark - TabGridStateObserver

void GeminiBrowserAgent::WillEnterTabGrid() {
  if (IsFullscreenInitialized()) {
    ios::provider::UpdateOverlayOffsetWithOpacity(GetFloatyOffset(), 1.0);
  }
}

void GeminiBrowserAgent::WillExitTabGrid() {
  if (IsFullscreenInitialized()) {
    ios::provider::UpdateOverlayOffsetWithOpacity(GetFloatyOffset(),
                                                  GetFloatyProgress());
  }
}

#pragma mark - Private

void GeminiBrowserAgent::PrepareFloatyToBeShown() {
  web::WebState* web_state = browser_->GetWebStateList()->GetActiveWebState();
  if (!IsFullscreenInitialized() || !web_state) {
    return;
  }

  CRWWebViewScrollViewProxy* scroll_view_proxy =
      web_state->GetWebViewProxy().scrollViewProxy;
  CGPoint current_offset = scroll_view_proxy.contentOffset;
  [scroll_view_proxy setContentOffset:current_offset animated:NO];

  if (IsFullscreenRefactoringEnabled()) {
    [HandlerForProtocol(browser_->GetCommandDispatcher(), FullscreenCommands)
        exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                      kUserInitiatedFinishedByCode
                         animated:YES];
    fullscreen_disabler_ =
        std::make_unique<ScopedFullscreenDisabler>(HandlerForProtocol(
            browser_->GetCommandDispatcher(), FullscreenCommands));
  } else {
    fullscreen_controller_->ExitFullscreen();
    fullscreen_disabler_ =
        std::make_unique<ScopedFullscreenDisabler>(fullscreen_controller_);
  }
}

bool GeminiBrowserAgent::IsFullscreenInitialized() {
  return IsFullscreenRefactoringEnabled()
             ? FullscreenBrowserAgent::FromBrowser(browser_) != nullptr
             : fullscreen_controller_ != nullptr;
}

void GeminiBrowserAgent::ResetFullscreenDisabler() {
  if (!fullscreen_disabler_) {
    return;
  }

  fullscreen_disabler_.reset();
}

void GeminiBrowserAgent::OnMicrophonePrefChanged() {
  if (!browser_->GetProfile()->GetPrefs()->GetBoolean(
          prefs::kIOSGeminiLiveMicrophoneSetting) &&
      IsInGeminiLiveMode()) {
    SwitchToChatModeOrDismiss(/*animated=*/true);
  }
}

bool GeminiBrowserAgent::HasGivenAllLivePermissions() const {
  PrefService* prefs = browser_->GetProfile()->GetPrefs();
  if (!prefs) {
    return false;
  }

  if (!gemini::DidUserConsentToGeminiLive(prefs) ||
      (!gemini::DidGeminiLiveIntroPlay(prefs) &&
       !ShouldSkipGeminiLiveIntro()) ||
      !prefs->GetBoolean(prefs::kIOSGeminiLiveMicrophoneSetting)) {
    return false;
  }

  return [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio] ==
         AVAuthorizationStatusAuthorized;
}

void GeminiBrowserAgent::LogLiveSessionStartedMetrics() {
  if (!live_session_start_time_.is_null()) {
    return;
  }
  RecordLiveSessionStarted();
  live_session_start_time_ = base::TimeTicks::Now();
  live_turn_count_ = 0;
}

void GeminiBrowserAgent::SetSessionCommandHandlers() {
  CHECK(gemini_container_mediator_, base::NotFatalUntil::M155);
  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  gemini_container_mediator_.gatewayManager.sessionHandler.settingsHandler =
      HandlerForProtocol(dispatcher, SettingsCommands);
  gemini_container_mediator_.gatewayManager.sessionHandler.geminiHandler =
      HandlerForProtocol(dispatcher, GeminiCommands);
}

GeminiTabHelper* GeminiBrowserAgent::GetActiveTabHelper() const {
  web::WebState* active_web_state =
      browser_->GetWebStateList()->GetActiveWebState();
  return active_web_state ? GeminiTabHelper::FromWebState(active_web_state)
                          : nullptr;
}
