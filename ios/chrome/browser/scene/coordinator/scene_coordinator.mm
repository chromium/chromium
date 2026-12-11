// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/scene/coordinator/scene_coordinator.h"

#import <cstdint>
#import <string>
#import <utility>

#import "base/cancelable_callback.h"
#import "base/check.h"
#import "base/functional/callback_helpers.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/strings/sys_string_conversions.h"
#import "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#import "components/autofill/core/browser/data_model/payments/credit_card.h"
#import "components/autofill/core/browser/metrics/autofill_settings_metrics.h"
#import "components/infobars/core/infobar_manager.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_capabilities.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/supervised_user/core/browser/kids_management_api_fetcher.h"
#import "components/supervised_user/core/browser/proto/kidsmanagement_messages.pb.h"
#import "components/supervised_user/core/browser/proto_fetcher_status.h"
#import "components/supervised_user/core/browser/supervised_user_utils.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/tab_opening.h"
#import "ios/chrome/app/deferred_initialization_runner.h"
#import "ios/chrome/app/deferred_initialization_task_names.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/ai_prototyping/coordinator/ai_prototyping_coordinator.h"
#import "ios/chrome/browser/app_bar/coordinator/app_bar_coordinator.h"
#import "ios/chrome/browser/assistant/coordinator/assistant_container_coordinator.h"
#import "ios/chrome/browser/authentication/account_menu/coordinator/account_menu_coordinator.h"
#import "ios/chrome/browser/authentication/account_menu/coordinator/account_menu_coordinator_delegate.h"
#import "ios/chrome/browser/authentication/account_menu/public/account_menu_constants.h"
#import "ios/chrome/browser/authentication/enterprise/managed_profile_creation/coordinator/managed_profile_creation_coordinator.h"
#import "ios/chrome/browser/authentication/enterprise/public/managed_profile_creation_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin_notification_infobar_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/signout_action_sheet/undo_signout/coordinator/undo_signout_coordinator.h"
#import "ios/chrome/browser/cobrowse/coordinator/assistant_aim_coordinator.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_browser_agent.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_context.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/first_run/coordinator/first_run_coordinator.h"
#import "ios/chrome/browser/first_run/coordinator/first_run_screen_provider.h"
#import "ios/chrome/browser/first_run/guided_tour/coordinator/guided_tour_coordinator.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller.h"
#import "ios/chrome/browser/history/ui_bundled/history_coordinator_factory.h"
#import "ios/chrome/browser/incognito_interstitial/ui_bundled/incognito_interstitial_coordinator.h"
#import "ios/chrome/browser/incognito_interstitial/ui_bundled/incognito_interstitial_coordinator_delegate.h"
#import "ios/chrome/browser/incognito_reauth/ui_bundled/incognito_reauth_scene_agent.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_coordinator.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_entry_flow_coordinator.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_web_modal_coordinator.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/coordinator/gemini_first_run_coordinator.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_agent.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_availability.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_entry_flow_result.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/coordinator/gemini_contextual_cue_settings_coordinator.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/mailto_handler/model/mailto_handler_service.h"
#import "ios/chrome/browser/mailto_handler/model/mailto_handler_service_factory.h"
#import "ios/chrome/browser/main/ui/browser_layout_view_controller.h"
#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/remote_actor_credential_bottom_sheet_coordinator.h"
#import "ios/chrome/browser/passwords/model/remote_actor/proto/remote_actor_password_upload_request.pb.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_callback_util.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_metrics.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_main_coordinator.h"
#import "ios/chrome/browser/safari_data_import/model/features.h"
#import "ios/chrome/browser/safari_data_import/public/safari_data_import_entry_point.h"
#import "ios/chrome/browser/safari_data_import/public/safari_data_import_ui_handler.h"
#import "ios/chrome/browser/scene/coordinator/scene_mediator.h"
#import "ios/chrome/browser/scene/coordinator/signin_modal_host.h"
#import "ios/chrome/browser/scene/coordinator/signin_modal_host_delegate.h"
#import "ios/chrome/browser/scene/ui/scene_view_controller.h"
#import "ios/chrome/browser/scene/ui/scene_view_controller_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_checkup/password_checkup_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_settings/password_settings_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_settings/password_settings_coordinator_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_passkey.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios_util.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/bookmarks_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/voice_search_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/system_identity_manager.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_coordinator.h"
#import "ios/chrome/browser/url_loading/model/scene_url_loading_service.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/window_activities/model/window_activity_helpers.h"
#import "ios/chrome/browser/youtube_incognito/coordinator/youtube_incognito_coordinator.h"
#import "ios/chrome/browser/youtube_incognito/coordinator/youtube_incognito_coordinator_delegate.h"
#import "ios/public/provider/chrome/browser/ui_utils/ui_utils_api.h"
#import "ios/public/provider/chrome/browser/user_feedback/user_feedback_api.h"
#import "ios/public/provider/chrome/browser/user_feedback/user_feedback_data.h"

namespace layout_state {
class SceneCoordinatorPassKeyFactory {
 public:
  static base::PassKey<SceneCoordinatorPassKeyFactory> CreateKey() {
    return base::PassKey<SceneCoordinatorPassKeyFactory>();
  }
};
}  // namespace layout_state

namespace {

// The App Store page for Google Chrome.
NSString* const kChromeAppStoreURL = @"https://apps.apple.com/app/id535886823";

using UserFeedbackDataCallback =
    base::RepeatingCallback<void(UserFeedbackData*)>;

// Updates `data` with the Family Link member role associated to the primary
// signed-in account, no-op if the account is not enrolled in Family Link.
// TODO(crbug.com/429350831): Factor Family Link code out of SceneCoordinator if
// possible.
void OnListFamilyMembersResponse(
    const GaiaId& primary_account_gaia,
    UserFeedbackData* data,
    const supervised_user::ProtoFetcherStatus& status,
    std::unique_ptr<kidsmanagement::ListMembersResponse> response) {
  if (!status.IsOk()) {
    return;
  }
  for (const kidsmanagement::FamilyMember& member : response->members()) {
    if (member.user_id() == primary_account_gaia.ToString()) {
      data.familyMemberRole = base::SysUTF8ToNSString(
          supervised_user::FamilyRoleToString(member.role()));
      break;
    }
  }
}

// Helper function to return the domain passkey used to mutate the layout state.
inline LayoutStateScenePassKey PassKey() {
  return layout_state::SceneCoordinatorPassKeyFactory::CreateKey();
}

}  // namespace

@interface SceneCoordinator () <AccountMenuCoordinatorDelegate,
                                FirstRunCoordinatorDelegate,
                                GeminiWebModalCoordinatorDelegate,
                                HistoryCoordinatorDelegate,
                                IncognitoInterstitialCoordinatorDelegate,
                                ManagedProfileCreationCoordinatorDelegate,
                                PasswordCheckupCoordinatorDelegate,
                                PasswordSettingsCoordinatorDelegate,
                                SafariDataImportMainCoordinatorDelegate,
                                SigninModalHostDelegate,
                                SceneViewControllerDelegate,
                                SettingsNavigationControllerDelegate,
                                UndoSignoutCoordinatorDelegate,
                                YoutubeIncognitoCoordinatorDelegate>

// The SceneState for this scene.
@property(nonatomic, readonly) SceneState* sceneState;

// The profile for this scene.
@property(nonatomic, readonly) ProfileIOS* profile;

// The Browser for the current interface.
@property(nonatomic, readonly) Browser* currentBrowser;

// Displays the Safari Data Import, from a `baseViewController`.
- (void)
    displaySafariDataImportFromEntryPoint:(SafariDataImportEntryPoint)entryPoint
                            withUIHandler:
                                (id<SafariDataImportUIHandler>)UIHandler
                       baseViewController:(UIViewController*)baseViewController;

@end

namespace {

// Displays Safari Data Import after presented views finish closing, or notifies
// `ui_handler` if `coordinator` was deallocated while closing.
void DisplaySafariDataImportAfterClosingViews(
    SceneCoordinator* coordinator,
    SafariDataImportEntryPoint entry_point,
    id<SafariDataImportUIHandler> ui_handler) {
  if (!coordinator) {
    [ui_handler safariDataImportDidDismiss];
    return;
  }
  [coordinator
      displaySafariDataImportFromEntryPoint:entry_point
                              withUIHandler:ui_handler
                         baseViewController:coordinator.activeViewController];
}

}  // namespace

@implementation SceneCoordinator {
  id<TabOpening> _tabOpener;
  base::WeakPtr<Browser> _inactiveBrowser;
  base::WeakPtr<Browser> _regularBrowser;
  raw_ptr<Browser> _incognitoBrowser;
  // Coordinator for the Tab Grid
  TabGridCoordinator* _tabGridCoordinator;
  // Coordinator for the AppBar.
  AppBarCoordinator* _appBarCoordinator;
  // Mediator for the Scene coordinate.
  SceneMediator* _sceneMediator;
  // Host for the scene-level sign-in flow.
  SigninModalHost* _signinModalHost;
  // Coordinator for the account menu.
  AccountMenuCoordinator* _accountMenuCoordinator;
  // Coordinator for the Safari Data Import flow.
  SafariDataImportMainCoordinator* _safariDataImportCoordinator;
  // The coordinators for Gemini related logic.
  GeminiContainerCoordinator* _geminiContainerCoordinator;
  // TODO(crbug.com/560114059): Move both Live and Actor first run coordinator
  // to Gemini container coordinator.
  GeminiFirstRunCoordinator* _geminiLiveFirstRunCoordinator;
  GeminiFirstRunCoordinator* _geminiActorFirstRunCoordinator;
  GeminiEntryFlowCoordinator* _geminiEntryFlowCoordinator;
  // TODO(crbug.com/573186211): Remove once `IOSGeminiBottomSheetMigration`
  // completes rollout.
  GeminiWebModalCoordinator* _geminiWebModalCoordinator;
  GeminiContextualCueSettingsCoordinator*
      _geminiContextualCueSettingsCoordinator;
  // Coordinator for display of the Password Checkup.
  PasswordCheckupCoordinator* _passwordCheckupCoordinator;
  // Coordinator for display of Password Settings.
  PasswordSettingsCoordinator* _passwordSettingsCoordinator;
  // Coordinator for displaying history.
  HistoryCoordinator* _historyCoordinator;
  // Coordinator for the Youtube Incognito interstitial.
  YoutubeIncognitoCoordinator* _youtubeIncognitoCoordinator;
  // Coordinator for the Incognito interstitial.
  IncognitoInterstitialCoordinator* _incognitoInterstitialCoordinator;
  // Coordinator for the AI prototyping menu.
  AIPrototypingCoordinator* _AIPrototypingCoordinator;
  // Dialog for the managed confirmation screen.
  ManagedProfileCreationCoordinator* _managedConfirmationScreenCoordinator;
  // The coordinator for the AIM Assistant.
  AssistantAIMCoordinator* _assistantAIMCoordinator;
  // The coordinator for the Assistant Container.
  AssistantContainerCoordinator* _assistantContainerCoordinator;
  // Coordinator for the Remote Actor credential bottom sheet.
  RemoteActorCredentialBottomSheetCoordinator*
      _remoteActorCredentialBottomSheetCoordinator;
  // Monotonically increasing identifier used to cancel in-flight Remote Actor
  // modal-dismissal callbacks when the flow is stopped, views are closed, or a
  // newer request arrives.
  uint64_t _remoteActorRequestID;
  // YES while `-showRemoteActorCredentialBottomSheetWithRequest:` is initiating
  // its own synchronous `-closePresentedViews:completion:` pass via
  // `-dismissModalDialogsWithCompletion:`.
  BOOL _preservingPendingRemoteActorRequest;
  // YES if the Settings view is being dismissed.
  BOOL _dismissingSettings;
  // The view controller to use as a the rootViewController for this scene's
  // window.
  SceneViewController* _viewController;
  // The layout state for this scene.
  SceneLayoutState* _layoutState;
  // Fetches the Family Link member role asynchronously from KidsManagement API.
  std::unique_ptr<supervised_user::ListFamilyMembersFetcher>
      _familyMembersFetcher;
  // Closure to timeout the request to list family members.
  base::CancelableOnceClosure _familyMembersTimeoutClosure;
  // Navigation View controller for the settings.
  SettingsNavigationController* _settingsNavigationController;
  // Completion block called when Settings are dismissed.
  ProceduralBlock _settingsDismissalCompletion;
  // Coordinator for the First Run UI.
  FirstRunCoordinator* _firstRunCoordinator;
  // Coordinator for the Guided Tour.
  GuidedTourCoordinator* _guidedTourCoordinator;
  // Coordinator for the undo sign-out flow.
  UndoSignoutCoordinator* _undoSignoutCoordinator;
}

- (instancetype)initWithTabOpener:(id<TabOpening>)tabOpener {
  if ((self = [super init])) {
    _tabOpener = tabOpener;
  }
  return self;
}

- (void)start {
  CHECK(_regularBrowser.get());
  CHECK(_inactiveBrowser.get());
  CHECK(_incognitoBrowser);

  _tabGridCoordinator = [[TabGridCoordinator alloc]
      initWithSceneCommandsEndpoint:self
                     regularBrowser:_regularBrowser.get()
                    inactiveBrowser:_inactiveBrowser.get()
                   incognitoBrowser:_incognitoBrowser.get()];
  _tabGridCoordinator.delegate = self.tabGridDelegate;
  [_tabGridCoordinator start];
  _layoutState = self.sceneState.layoutState;
  if (IsUseSceneViewControllerEnabled()) {
    _viewController = [[SceneViewController alloc] init];
    _viewController.layoutState = _layoutState;
    _viewController.layoutGuideCenter =
        LayoutGuideCenterForScene(self.sceneState);
    _viewController.delegate = self;
    _viewController.geminiHandler = HandlerForProtocol(
        _regularBrowser->GetCommandDispatcher(), GeminiCommands);
    [_viewController setTabGrid:_tabGridCoordinator.viewController];
    self.sceneState.window.rootViewController = _viewController;

    _sceneMediator = [[SceneMediator alloc]
        initWithRegularFullscreenController:FullscreenController::FromBrowser(
                                                _regularBrowser.get())
              incognitoFullscreenController:FullscreenController::FromBrowser(
                                                _incognitoBrowser.get())];
    if (IsChromeNextIaEnabled()) {
      [_layoutState updateAppBarPositionWithView:_viewController.view
                                     coordinator:nil
                                         passKey:PassKey()];
    }
    _sceneMediator.consumer = _viewController;
  }

  UIViewController* baseViewController = IsUseSceneViewControllerEnabled()
                                             ? _viewController
                                             : self.activeViewController;
  [_signinModalHost setBaseViewControllerForModals:baseViewController];

  if (IsChromeNextIaEnabled()) {
    _appBarCoordinator = [[AppBarCoordinator alloc]
        initWithRegularBrowser:_regularBrowser.get()
              incognitoBrowser:_incognitoBrowser.get()];
    _appBarCoordinator.baseViewController = _viewController;
    [_appBarCoordinator start];
    [_viewController setAppBar:_appBarCoordinator.viewController];
  }

  if (IsAssistantContainerEnabled()) {
    _assistantContainerCoordinator = [[AssistantContainerCoordinator alloc]
        initWithBaseViewController:baseViewController
                           browser:_regularBrowser.get()];
    [_assistantContainerCoordinator start];
  }
}

- (void)stop {
  // Force close the settings if open. This gives Settings the opportunity to
  // unregister observers and destroy C++ objects before the application is
  // shut down without depending on non-deterministic call to -dealloc.
  [self stopSettingsAnimated:NO completion:nil];
  // Ensure command dispatching is stopped across all non-nil browsers so that
  // shutdown captures unregistered targets in silently failing targets.
  [self stopDispatchingForBrowser:_regularBrowser.get()];
  [self stopDispatchingForBrowser:_incognitoBrowser];
  [self stopDispatchingForBrowser:_inactiveBrowser.get()];
  [_signinModalHost stopHostingCommandProtocols];
  _signinModalHost = nil;
  [self stopAccountMenu];
  [self stopUndoSignoutCoordinator];
  [self stopSafariDataImportCoordinatorAnimated:NO];
  [self stopPasswordCheckupCoordinator];
  [self stopPasswordSettingsCoordinator];
  [self stopHistoryCoordinator];
  [self stopYoutubeIncognitoCoordinator];
  [self stopIncognitoInterstitialCoordinator];
  [self stopRemoteActorCredentialBottomSheetCoordinator];
  [_AIPrototypingCoordinator stop];
  _AIPrototypingCoordinator = nil;
  [self stopAssistantAIMCoordinator];
  [self stopAssistantContainerCoordinator];
  [_sceneMediator disconnect];
  _sceneMediator = nil;
  [_tabGridCoordinator stop];
  [_appBarCoordinator stop];
  [self stopManagedConfirmationScreenCoordinator];
  self.UIHandler = nil;
  self.tabGridDelegate = nil;
  self.sceneURLLoadingService = nullptr;
  [_firstRunCoordinator stop];
  _firstRunCoordinator = nil;
  _guidedTourCoordinator.completion = nil;
  [self hideGuidedTour];
  [_geminiContainerCoordinator stop];
  _geminiContainerCoordinator = nil;
  [self stopGeminiLiveFirstRunCoordinator];
  [self stopGeminiActorFirstRunCoordinatorWithCompletion:nil];
  [self stopGeminiEntryFlowCoordinatorWithCompletion:nil];
  [_geminiWebModalCoordinator stop];
  _geminiWebModalCoordinator = nil;
  [self hideGeminiContextualCueSettingsModal];

  _incognitoBrowser = nullptr;
}

#pragma mark - Public

- (void)connectBrowsersFromProvider:(id<BrowserProviderInterface>)provider {
  CHECK(!_regularBrowser, base::NotFatalUntil::M162)
      << "-connectBrowsersFromProvider: must be called once";
  _regularBrowser = provider.mainBrowser->AsWeakPtr();
  _inactiveBrowser = _regularBrowser->GetInactiveBrowser()->AsWeakPtr();
  _incognitoBrowser = provider.incognitoBrowser;
  [self startDispatchingForBrowser:_regularBrowser.get()];
  [self startDispatchingForBrowser:_inactiveBrowser.get()];
  [self startDispatchingForBrowser:_incognitoBrowser];
  // The sign-in modal host must be handling its commands before the
  // BrowserCoordinators resolve them on start.
  _signinModalHost =
      [[SigninModalHost alloc] initWithRegularBrowser:_regularBrowser.get()
                                     incognitoBrowser:_incognitoBrowser];
  _signinModalHost.delegate = self;
  [_signinModalHost startHostingCommandProtocols];
}

- (void)connectIncognitoBrowser:(Browser*)incognitoBrowser {
  CHECK(incognitoBrowser, base::NotFatalUntil::M162);
  CHECK(!_incognitoBrowser, base::NotFatalUntil::M162)
      << "-disconnectIncognitoBrowser must be called first";
  _incognitoBrowser = incognitoBrowser;
  [self startDispatchingForBrowser:_incognitoBrowser];
  [_signinModalHost connectIncognitoBrowser:_incognitoBrowser];
}

- (void)disconnectIncognitoBrowser {
  CHECK(_incognitoBrowser, base::NotFatalUntil::M162)
      << "No incognito browser is connected";
  [_signinModalHost disconnectIncognitoBrowser];
  [self stopDispatchingForBrowser:_incognitoBrowser];
  _incognitoBrowser = nullptr;
  // Clearing the incognito browser from the UI does not depend on any
  // coordinator, so it is done right away.
  [self propagateIncognitoBrowser];
}

- (void)propagateIncognitoBrowser {
  _tabGridCoordinator.incognitoBrowser = _incognitoBrowser;
  if (IsChromeNextIaEnabled()) {
    _appBarCoordinator.incognitoBrowser = _incognitoBrowser;
  }
  [_sceneMediator
      setIncognitoFullscreenController:_incognitoBrowser == nullptr
                                           ? nullptr
                                           : FullscreenController::FromBrowser(
                                                 _incognitoBrowser)];
}

- (BOOL)isTabGridActive {
  return _tabGridCoordinator.isTabGridActive;
}

- (BOOL)isTabAvailableToPresentViewController {
  if (self.sceneState.signinInProgress) {
    return NO;
  }
  if (_settingsNavigationController) {
    return NO;
  }
  if (self.sceneState.profileState.initStage < ProfileInitStage::kFinal) {
    return NO;
  }
  if (self.sceneState.profileState.currentUIBlocker) {
    return NO;
  }
  if (self.isTabGridActive) {
    return NO;
  }
  return YES;
}

- (void)openNonIncognitoTab:(ProceduralBlock)completion {
  if (_regularBrowser->GetWebStateList()->GetActiveWebState()) {
    // Reuse an existing tab, if one exists.
    ApplicationMode mode = [self isIncognitoForced] ? ApplicationMode::INCOGNITO
                                                    : ApplicationMode::NORMAL;
    [self.UIHandler setCurrentInterfaceForMode:mode];
    if (self.isTabGridActive) {
      [self.UIHandler displayCurrentBVC:completion];
    } else {
      if (completion) {
        completion();
      }
    }
  } else {
    // Open a new NTP.
    UrlLoadParams params = UrlLoadParams::InNewTab(GURL(kChromeUINewTabURL));
    params.web_params.transition_type = ui::PAGE_TRANSITION_TYPED;
    ApplicationModeForTabOpening mode =
        [self isIncognitoForced] ? ApplicationModeForTabOpening::INCOGNITO
                                 : ApplicationModeForTabOpening::NORMAL;
    [_tabOpener dismissModalsAndMaybeOpenSelectedTabInMode:mode
                                         withUrlLoadParams:params
                                            dismissOmnibox:YES
                                                completion:completion];
  }
}

- (void)showTabGridPage:(TabGridPage)page {
  [_tabGridCoordinator showTabGridPage:page];
}

- (void)showBrowserLayoutViewController:
            (BrowserLayoutViewController*)viewController
                              incognito:(BOOL)incognito
                             completion:(ProceduralBlock)completion {
  [_tabGridCoordinator showBrowserLayoutViewController:viewController
                                             incognito:incognito
                                            completion:completion];
}

- (void)setActiveMode:(TabGridMode)mode {
  [_tabGridCoordinator setActiveMode:mode];
}

- (void)showYoutubeIncognitoWithUrlLoadParams:
    (const UrlLoadParams&)URLLoadParams {
  [self stopYoutubeIncognitoCoordinator];
  _youtubeIncognitoCoordinator = [[YoutubeIncognitoCoordinator alloc]
      initWithBaseViewController:self.activeViewController
                         browser:self.currentBrowser];
  _youtubeIncognitoCoordinator.delegate = self;
  _youtubeIncognitoCoordinator.tabOpener = _tabOpener;
  _youtubeIncognitoCoordinator.urlLoadParams = URLLoadParams;
  _youtubeIncognitoCoordinator.incognitoDisabled =
      [self isIncognitoModeDisabled];
  [_youtubeIncognitoCoordinator start];
}

- (void)showIncognitoInterstitialWithUrlLoadParams:
    (const UrlLoadParams&)URLLoadParams {
  DCHECK(_incognitoInterstitialCoordinator == nil);
  _incognitoInterstitialCoordinator = [[IncognitoInterstitialCoordinator alloc]
      initWithBaseViewController:self.activeViewController
                         browser:self.currentBrowser];
  _incognitoInterstitialCoordinator.delegate = self;
  _incognitoInterstitialCoordinator.tabOpener = _tabOpener;
  _incognitoInterstitialCoordinator.urlLoadParams = URLLoadParams;
  [_incognitoInterstitialCoordinator start];
}

#pragma mark - SceneCommands

- (void)dismissModalDialogsWithCompletion:(ProceduralBlock)completion {
  [self dismissModalDialogsWithCompletion:completion
                           dismissOmnibox:YES
                         dismissSnackbars:YES
                  geminiDismissalBehavior:GeminiDismissalBehavior::kDefault];
}

- (void)dismissModalDialogsWithCompletion:(ProceduralBlock)completion
                           dismissOmnibox:(BOOL)dismissOmnibox
                         dismissSnackbars:(BOOL)dismissSnackbars
                  geminiDismissalBehavior:
                      (GeminiDismissalBehavior)geminiDismissalBehavior {
  // Disconnected scenes should no-op, since browser objects may not exist.
  // See crbug.com/371847600.
  if (self.sceneState.activationLevel == SceneActivationLevelDisconnected) {
    return;
  }
  // During startup, there may be no current browser. Do nothing in that
  // case.
  if (!self.currentBrowser) {
    return;
  }

  // Immediately hide modals from the provider (alert views, action sheets,
  // popovers). They will be ultimately dismissed by their owners, but at least,
  // they are not visible.
  ios::provider::HideModalViewStack();

  // Conditionally dismiss all snackbars.
  if (dismissSnackbars) {
    id<SnackbarCommands> snackbarHandler = HandlerForProtocol(
        _regularBrowser->GetCommandDispatcher(), SnackbarCommands);
    [snackbarHandler dismissAllSnackbars];
  }

  if (IsAimCobrowseEnabled()) {
    CobrowseBrowserAgent* agent =
        CobrowseBrowserAgent::FromBrowser(_regularBrowser.get());
    if (agent) {
      agent->TerminateSession();
    }
  }

  // Exit fullscreen mode for web page when we re-enter app through external
  // intents.
  web::WebState* webState =
      _regularBrowser->GetWebStateList()->GetActiveWebState();
  if (webState && webState->IsWebPageInFullscreenMode()) {
    webState->CloseMediaPresentations();
  }

  // ChromeIdentityService is responsible for the dialogs displayed by the
  // services it wraps.
  GetApplicationContext()->GetSystemIdentityManager()->DismissDialogs();

  // MailtoHandlerService is responsible for the dialogs displayed by the
  // services it wraps.
  MailtoHandlerServiceFactory::GetForProfile(self.currentBrowser->GetProfile())
      ->DismissAllMailtoHandlerInterfaces();

  id<BookmarksCommands> bookmarksHandler = HandlerForProtocol(
      _regularBrowser->GetCommandDispatcher(), BookmarksCommands);
  [bookmarksHandler dismissBookmarkModalControllerAnimated:NO];

  id<BrowserCoordinatorCommands> browserCoordinatorHandler = HandlerForProtocol(
      self.currentBrowser->GetCommandDispatcher(), BrowserCoordinatorCommands);
  ProceduralBlock closePresentedViewsCompletion = ^{
    ProceduralBlock finalCompletion = ^{
      if (completion) {
        completion();
      }
    };
    if (self.isTabGridActive) {
      [self stopChildCoordinatorsWithCompletion:finalCompletion];
    } else {
      [browserCoordinatorHandler
          clearPresentedStateWithCompletion:finalCompletion
                             dismissOmnibox:dismissOmnibox];
    }
  };

  [self closePresentedViews:NO completion:closePresentedViewsCompletion];

  id<GeminiCommands> geminiHandler = HandlerForProtocol(
      _regularBrowser->GetCommandDispatcher(), GeminiCommands);
  switch (geminiDismissalBehavior) {
    case GeminiDismissalBehavior::kDefault:
      if (IsIOSGeminiBottomSheetMigrationEnabled()) {
        [geminiHandler minimizeGeminiIfInvoked];
      } else {
        [geminiHandler dismissGeminiFlowWithCompletion:nil];
      }
      break;
    case GeminiDismissalBehavior::kNone:
      break;
    case GeminiDismissalBehavior::kDismiss:
      [geminiHandler dismissGeminiFlowWithCompletion:nil];
      break;
  }

  // Verify that no modal views are left presented.
  ios::provider::LogIfModalViewsArePresented();
}

- (void)dismissModalsAndShowPasswordCheckupPageForReferrer:
    (password_manager::PasswordCheckReferrer)referrer {
  __weak SceneCoordinator* weakSelf = self;
  [self dismissModalDialogsWithCompletion:^{
    [weakSelf showPasswordCheckupPageForReferrer:referrer];
  }];
}

- (void)
    showPasswordIssuesWithWarningType:(password_manager::WarningType)warningType
                             referrer:(password_manager::PasswordCheckReferrer)
                                          referrer {
  [self startPasswordCheckupCoordinator:referrer];
  [_passwordCheckupCoordinator showPasswordIssuesWithWarningType:warningType];
  [self presentSettingsFromViewController:self.activeViewController];
}

- (void)showSettingsFromViewController:(UIViewController*)baseViewController {
  BOOL hasDefaultBrowserBlueDot = NO;

  Browser* browser = _regularBrowser.get();
  if (browser) {
    feature_engagement::Tracker* tracker =
        feature_engagement::TrackerFactory::GetForProfile(self.profile);
    if (tracker) {
      hasDefaultBrowserBlueDot =
          ShouldTriggerDefaultBrowserHighlightFeature(tracker);
    }
  }

  if (hasDefaultBrowserBlueDot) {
    RecordDefaultBrowserBlueDotFirstDisplay();
  }

  [self showSettingsFromViewController:baseViewController
              hasDefaultBrowserBlueDot:hasDefaultBrowserBlueDot];
}

- (void)showSettingsFromViewController:(UIViewController*)baseViewController
              hasDefaultBrowserBlueDot:(BOOL)hasDefaultBrowserBlueDot {
  [self showSettingsFromViewController:baseViewController
              hasDefaultBrowserBlueDot:hasDefaultBrowserBlueDot
       shouldShowLevelUpWalkthroughIPH:NO];
}

- (void)showSettingsFromViewController:(UIViewController*)baseViewController
       shouldShowLevelUpWalkthroughIPH:(BOOL)shouldShowLevelUpWalkthroughIPH {
  [self showSettingsFromViewController:baseViewController
              hasDefaultBrowserBlueDot:NO
       shouldShowLevelUpWalkthroughIPH:shouldShowLevelUpWalkthroughIPH];
}

- (void)showSettingsFromViewController:(UIViewController*)baseViewController
              hasDefaultBrowserBlueDot:(BOOL)hasDefaultBrowserBlueDot
       shouldShowLevelUpWalkthroughIPH:(BOOL)shouldShowLevelUpWalkthroughIPH {
  if (!baseViewController) {
    baseViewController = self.activeViewController;
  }

  BOOL hadSigninCoordinator = self.sceneState.signinInProgress;
  [_signinModalHost stopSigninCoordinatorWithCompletionAnimated:NO];

  if (_settingsNavigationController) {
    DCHECK(_settingsNavigationController.presentingViewController)
        << "Settings present but presentingViewController is nil. "
        << "Active VC: " << [self.activeViewController description]
        << ", Settings stack: "
        << base::SysNSStringToUTF8(
               [_settingsNavigationController.viewControllers description]);
    return;
  }

  __weak __typeof(self) weakSelf = self;
  auto presentSettings = ^{
    [weakSelf
        presentSettingsWithBaseViewController:baseViewController
                     hasDefaultBrowserBlueDot:hasDefaultBrowserBlueDot
              shouldShowLevelUpWalkthroughIPH:shouldShowLevelUpWalkthroughIPH];
  };

  if (hadSigninCoordinator) {
    // Defer presentation to the next runloop tick to allow the sign-in UI
    // dismissal to complete and clean up the view hierarchy. `dispatch_async`
    // is used instead of a Chromium task runner to closely align with UIKit's
    // GCD dispatching.
    dispatch_async(dispatch_get_main_queue(), presentSettings);
  } else {
    presentSettings();
  }
}

- (void)showPriceTrackingNotificationsSettings {
  if (_settingsNavigationController) {
    __weak SceneCoordinator* weakSelf = self;
    [self closePresentedViews:NO
                   completion:^{
                     [weakSelf openPriceTrackingNotificationsSettings];
                   }];
    return;
  }
  [self openPriceTrackingNotificationsSettings];
}

- (void)showSafeBrowsingSettingsFromViewController:
    (UIViewController*)baseViewController {
  if (_settingsNavigationController) {
    [_settingsNavigationController showSafeBrowsingSettings];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      safeBrowsingControllerForBrowser:_regularBrowser.get()
                              delegate:self];
  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

- (void)stopAllVoiceSearch {
  // Stop voice search on the regular browser.
  id<VoiceSearchCommands> handler = HandlerForProtocol(
      _regularBrowser->GetCommandDispatcher(), VoiceSearchCommands);
  [handler stopVoiceSearch];

  // Stop voice search on the incognito browser.
  handler = HandlerForProtocol(_incognitoBrowser->GetCommandDispatcher(),
                               VoiceSearchCommands);
  [handler stopVoiceSearch];
}

- (void)showHistory {
  CHECK(!self.currentBrowser->GetProfile()->IsOffTheRecord())
      << "Current interface is incognito and should NOT show history. Call "
         "this on regular interface.";

  if (_historyCoordinator) {
    [self stopHistoryCoordinator];
  }

  _historyCoordinator = CreateHistoryCoordinator(self.activeViewController,
                                                 _regularBrowser.get());
  _historyCoordinator.loadStrategy = UrlLoadStrategy::NORMAL;
  _historyCoordinator.delegate = self;
  [_historyCoordinator start];
}

- (void)showAssistantWithNewSession {
  [self closeAssistant];
  // Close any active gemini session.
  [self dismissGeminiFlowWithCompletion:nil];
  [self showAssistant];
}

- (void)showAssistant {
  [self showAssistantInMinimizedState:NO];
}

- (void)showAssistantInMinimizedState:(BOOL)minimized {
  if (!IsAssistantContainerEnabled() || !IsAimCobrowseEnabled()) {
    return;
  }
  if (_assistantAIMCoordinator) {
    [self revealAssistantInMinimizedState:minimized];
    // If the app was backgrounded, the OS might have killed the WebProcess.
    // Calling loadIfNecessary ensures the WebState restarts the process and
    // reloads the page if it died, while being a no-op if it is still alive.
    [_assistantAIMCoordinator loadIfNecessary];
    return;
  }
  _assistantAIMCoordinator = [[AssistantAIMCoordinator alloc]
      initWithBaseViewController:self.activeViewController
                         browser:self.currentBrowser];
  [_assistantAIMCoordinator startInMinimizedState:minimized];
}

- (void)revealAssistant {
  [self revealAssistantInMinimizedState:NO];
}

- (void)revealAssistantInMinimizedState:(BOOL)minimized {
  [_assistantAIMCoordinator setVisible:YES inMinimizedState:minimized];
}

- (void)hideAssistant {
  [_assistantAIMCoordinator setVisible:NO];
}

- (void)closeAssistant {
  [_assistantAIMCoordinator stop];
  _assistantAIMCoordinator = nil;
}

- (void)closePresentedViewsAndOpenURL:(OpenNewTabCommand*)command {
  DCHECK([command fromChrome]);
  UrlLoadParams params = UrlLoadParams::FromOpenNewTabCommand(command);
  params.web_params.transition_type = ui::PAGE_TRANSITION_TYPED;
  id<TabOpening> tabOpener = _tabOpener;
  ProceduralBlock completion = ^{
    ApplicationModeForTabOpening mode =
        [self isIncognitoForced] ? ApplicationModeForTabOpening::INCOGNITO
                                 : ApplicationModeForTabOpening::NORMAL;
    [tabOpener dismissModalsAndMaybeOpenSelectedTabInMode:mode
                                        withUrlLoadParams:params
                                           dismissOmnibox:YES
                                               completion:nil];
  };
  [self closePresentedViews:YES completion:completion];
}

- (void)closePresentedViews {
  [self closePresentedViews:YES completion:nil];
}

- (void)prepareTabSwitcher {
  web::WebState* currentWebState =
      self.currentBrowser->GetWebStateList()->GetActiveWebState();
  if (currentWebState) {
    SnapshotTabHelper::FromWebState(currentWebState)
        ->UpdateSnapshotWithCallback(nil);
  }
}

- (void)displayTabGridInMode:(TabGridOpeningMode)mode {
  if (self.isTabGridActive) {
    return;
  }

  BOOL incognito = self.currentBrowser->type() == Browser::Type::kIncognito;
  TabGridPage page =
      incognito ? TabGridPageIncognitoTabs : TabGridPageRegularTabs;
  switch (mode) {
    case TabGridOpeningMode::kRegular:
      page = TabGridPageRegularTabs;
      break;
    case TabGridOpeningMode::kIncognito:
      page = TabGridPageIncognitoTabs;
      break;
    case TabGridOpeningMode::kTabGroups:
      page = TabGridPageTabGroups;
      break;
    case TabGridOpeningMode::kDefault:
      break;
  }
  [self hideAssistant];
  [self showTabSwitcherAtPage:page];
}

- (void)showPrivacySettingsFromViewController:
    (UIViewController*)baseViewController {
  if (_settingsNavigationController) {
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      privacyControllerForBrowser:_regularBrowser.get()
                         delegate:self];
  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

- (void)showReportAnIssueFromViewController:
            (UIViewController*)baseViewController
                                     sender:(UserFeedbackSender)sender {
  [self showReportAnIssueFromViewController:baseViewController
                                     sender:sender
                        specificProductData:nil];
}

- (void)
    showReportAnIssueFromViewController:(UIViewController*)baseViewController
                                 sender:(UserFeedbackSender)sender
                    specificProductData:(NSDictionary<NSString*, NSString*>*)
                                            specificProductData {
  if (IsFeedbackEntryPointsRequireCanSubmitFeedbackCapabilityEnabled()) {
    ProfileIOS* originalProfile = self.profile->GetOriginalProfile();
    signin::IdentityManager* identityManager =
        IdentityManagerFactory::GetForProfile(originalProfile);
    CoreAccountInfo primaryAccountInfo =
        identityManager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
    AccountInfo info = identityManager->FindExtendedAccountInfoByAccountId(
        primaryAccountInfo.account_id);
    if (info.GetAccountCapabilities().can_submit_feedback() ==
        signin::Tribool::kFalse) {
      // TODO(crbug.com/512043635): Remove this test once Chrome uses Aloha
      // feedback. Aloha feedback is responsible for checking the capability.
      base::UmaHistogramEnumeration("IOS.Feedback.ReportAnIssue.NotDisplayed",
                                    sender);
      return;
    }
  }

  base::UmaHistogramEnumeration("IOS.Feedback.ReportAnIssue.Displayed", sender);

  DCHECK(baseViewController);
  // This dispatch is necessary to give enough time for the tools menu to
  // disappear before taking a screenshot.
  __weak SceneCoordinator* weakSelf = self;
  dispatch_async(dispatch_get_main_queue(), ^{
    // Set the delay timeout to capture about 85% of users (approx. 2 seconds),
    // see Signin.ListFamilyMembersRequest.OverallLatency.
    [weakSelf presentReportAnIssueViewController:baseViewController
                                          sender:sender
                             specificProductData:specificProductData
                                         timeout:base::Seconds(2)
                                      completion:base::DoNothing()];
  });
}

- (void)openURLInNewTab:(OpenNewTabCommand*)command {
  if (command.inIncognito) {
    if (self.sceneState.incognitoState.authenticationRequired) {
      __weak __typeof(self) weakSelf = self;
      IncognitoReauthSceneAgent* reauthAgent =
          [IncognitoReauthSceneAgent agentFromScene:self.sceneState];
      [reauthAgent
          authenticateIncognitoContentWithCompletionBlock:^(BOOL success) {
            if (success) {
              [weakSelf openURLInNewTab:command];
            }
          }];
      return;
    }
  }

  UrlLoadParams params = UrlLoadParams::FromOpenNewTabCommand(command);
  self.sceneURLLoadingService->LoadUrlInNewTab(params);
}

- (void)showAccountMenuFromWebWithURL:(const GURL&)URL {
  if (![self isTabAvailableToPresentViewController]) {
    return;
  }
  if (_accountMenuCoordinator) {
    return;
  }
  _accountMenuCoordinator = [[AccountMenuCoordinator alloc]
      initWithBaseViewController:self.activeViewController
                         browser:_regularBrowser.get()
                      anchorView:nil
                     accessPoint:AccountMenuAccessPoint::kWeb
                             URL:URL];
  _accountMenuCoordinator.delegate = self;
  [_accountMenuCoordinator start];
}

- (void)showAccountMenuWithAccessPoint:(AccountMenuAccessPoint)accessPoint {
  if (_accountMenuCoordinator) {
    // Avoid double tap issue.
    return;
  }
  _accountMenuCoordinator = [[AccountMenuCoordinator alloc]
      initWithBaseViewController:self.activeViewController
                         browser:_regularBrowser.get()
                      anchorView:nil
                     accessPoint:accessPoint
                             URL:GURL()];
  _accountMenuCoordinator.delegate = self;
  [_accountMenuCoordinator start];
}

- (void)showSigninAccountNotificationFromViewController:
    (UIViewController*)baseViewController {
  web::WebState* webState =
      _regularBrowser->GetWebStateList()->GetActiveWebState();
  DCHECK(webState);
  infobars::InfoBarManager* infoBarManager =
      InfoBarManagerImpl::FromWebState(webState);
  DCHECK(infoBarManager);
  CommandDispatcher* dispatcher = _regularBrowser->GetCommandDispatcher();
  id<SettingsCommands> settingsHandler =
      HandlerForProtocol(dispatcher, SettingsCommands);
  SigninNotificationInfoBarDelegate::Create(
      infoBarManager, self.profile, settingsHandler, baseViewController);
}

- (void)showUndoSignoutFromSnackbarForIdentity:(id<SystemIdentity>)identity {
  ChromeAccountManagerService* accountManagerService =
      ChromeAccountManagerServiceFactory::GetForProfile(self.profile);
  if (!accountManagerService ||
      !accountManagerService->GetIdentityOnDeviceWithGaiaID(identity.gaiaId)) {
    // The identity is not available anymore.
    return;
  }

  _undoSignoutCoordinator = [[UndoSignoutCoordinator alloc]
      initWithBaseViewController:self.activeViewController
           regularBrowserOfScene:self.sceneState
                        identity:identity];
  _undoSignoutCoordinator.delegate = self;
  [_undoSignoutCoordinator start];
}

- (void)setIncognitoContentVisible:(BOOL)incognitoContentVisible {
  self.sceneState.incognitoState.incognitoContentVisible =
      incognitoContentVisible;
}

- (void)openNewWindowWithActivity:(NSUserActivity*)userActivity {
  if (!self.sceneState.multipleScenesAvailable) {
    return;  // silent no-op.
  }

  ProfileIOS* profile = self.profile;
  if (!profile) {
    return;
  }

  UIWindowSceneActivationConfiguration* config =
      CreateWindowSceneActivationConfiguration(userActivity, profile,
                                               self.sceneState.scene);
  [UIApplication.sharedApplication
      requestSceneSessionActivation:nil /* make a new scene */
                       userActivity:config.userActivity
                            options:config.options
                       errorHandler:nil];
}

- (void)prepareToPresentModalWithSnackbarDismissal:(BOOL)dismissSnackbars
                                        completion:(ProceduralBlock)completion {
  __weak __typeof(self) weakSelf = self;
  ProceduralBlock ensureNTP = ^{
    [weakSelf ensureNTP];
    completion();
  };
  if (self.isTabGridActive ||
      ((self.currentBrowser->type() == Browser::Type::kIncognito) &&
       ![self isIncognitoForced])) {
    [self closePresentedViews:YES
                   completion:^{
                     [weakSelf openNonIncognitoTab:ensureNTP];
                   }];
    return;
  }
  [self dismissModalDialogsWithCompletion:ensureNTP
                           dismissOmnibox:YES
                         dismissSnackbars:dismissSnackbars
                  geminiDismissalBehavior:GeminiDismissalBehavior::kDefault];
}

- (void)openAIMenu {
  DCHECK(self.currentBrowser);
  [_AIPrototypingCoordinator stop];
  _AIPrototypingCoordinator = [[AIPrototypingCoordinator alloc]
      initWithBaseViewController:self.activeViewController
                         browser:self.currentBrowser];

  // Since this is only for internal prototyping, the coordinator remains active
  // once it's been started.
  [_AIPrototypingCoordinator start];
}

- (void)displaySafariDataImportFromEntryPoint:
            (SafariDataImportEntryPoint)entryPoint
                                withUIHandler:
                                    (id<SafariDataImportUIHandler>)UIHandler {
  // If Settings is open for the Settings entry point, present over it.
  // Otherwise, close presented views and present from the active view
  // controller.
  if (_settingsNavigationController &&
      entryPoint == SafariDataImportEntryPoint::kSetting) {
    [self displaySafariDataImportFromEntryPoint:entryPoint
                                  withUIHandler:UIHandler
                             baseViewController:_settingsNavigationController];
    return;
  }

  if (![self canDisplaySafariDataImportFromViewController:
                 self.activeViewController]) {
    [self notifySafariDataImportSkippedForUIHandler:UIHandler];
    return;
  }

  __weak __typeof(self) weakSelf = self;
  [self closePresentedViews:YES
                 completion:^{
                   DisplaySafariDataImportAfterClosingViews(
                       weakSelf, entryPoint, UIHandler);
                 }];
}

- (void)showAppStorePage {
  [[UIApplication sharedApplication]
                openURL:[NSURL URLWithString:kChromeAppStoreURL]
                options:@{}
      completionHandler:nil];
}

- (void)showManagedProfileCreation {
  if (_managedConfirmationScreenCoordinator) {
    // According to crbug.com/502634641 this function can be called twice.
    // There is no reason to show this view twice, so let’s ignore the second
    // call.
    return;
  }
  SystemIdentityManager* systemIdentityManager =
      GetApplicationContext()->GetSystemIdentityManager();
  AuthenticationService* authenticationService =
      AuthenticationServiceFactory::GetForProfile(self.profile);
  id<SystemIdentity> systemIdentity =
      authenticationService->GetPrimaryIdentity();
  _managedConfirmationScreenCoordinator =
      [[ManagedProfileCreationCoordinator alloc]
          initWithBaseViewController:self.activeViewController
                            identity:systemIdentity
                        hostedDomain:systemIdentityManager
                                         ->GetCachedHostedDomainForIdentity(
                                             systemIdentity)
                             browser:_regularBrowser.get()
                                mode:signin::ManagedAccountSigninMode::
                                         kInformOfForcedMigration];
  _managedConfirmationScreenCoordinator.delegate = self;

  [_managedConfirmationScreenCoordinator start];
}

- (void)showFirstRunUIWithCompletion:(ProceduralBlock)completion {
  CHECK(!_firstRunCoordinator);
  FirstRunScreenProvider* provider =
      [[FirstRunScreenProvider alloc] initForProfile:self.profile];
  UIViewController* baseViewController = IsUseSceneViewControllerEnabled()
                                             ? _viewController
                                             : self.activeViewController;
  _firstRunCoordinator = [[FirstRunCoordinator alloc]
      initWithBaseViewController:baseViewController
                         browser:_regularBrowser.get()
                  screenProvider:provider
                      completion:completion];
  _firstRunCoordinator.delegate = self;
  [_firstRunCoordinator start];
}

- (void)showGuidedTourWithCompletion:
    (void (^)(BOOL guidedTourStarted))completion {
  CHECK(!_guidedTourCoordinator, base::NotFatalUntil::M162);
  if (_guidedTourCoordinator) {
    return;
  }
  UIViewController* baseViewController = IsUseSceneViewControllerEnabled()
                                             ? _viewController
                                             : self.activeViewController;
  _guidedTourCoordinator = [[GuidedTourCoordinator alloc]
      initWithBaseViewController:baseViewController
                         browser:self.currentBrowser];
  _guidedTourCoordinator.completion = completion;
  [_guidedTourCoordinator start];
}

- (void)hideGuidedTour {
  [_guidedTourCoordinator stop];
  _guidedTourCoordinator = nil;
}

#pragma mark - FirstRunCoordinatorDelegate

- (void)didFinishFirstRun {
  [_firstRunCoordinator stopWithCompletion];
  _firstRunCoordinator = nil;
}

#pragma mark - ManagedProfileCreationCoordinatorDelegate

- (void)managedProfileCreationCoordinator:
            (ManagedProfileCreationCoordinator*)coordinator
                                   result:(std::optional<
                                              signin::ManagedAccountSigninMode>)
                                              mode {
  CHECK_EQ(_managedConfirmationScreenCoordinator, coordinator);
  // The user was not allowed to cancel, only confirm they saw the information.
  CHECK(mode);
  CHECK_EQ(*mode, signin::ManagedAccountSigninMode::kInformOfForcedMigration);
  base::RecordAction(base::UserMetricsAction(
      "Signin_MultiProfileForcedMigration_DialogAcknowleged"));
  [self stopManagedConfirmationScreenCoordinator];
}

- (void)managedProfileCreationCoordinatorWantsToBeStopped:
    (ManagedProfileCreationCoordinator*)coordinator {
  CHECK_EQ(_managedConfirmationScreenCoordinator, coordinator);
  [self stopManagedConfirmationScreenCoordinator];
}

#pragma mark - SettingsCommands

// TODO(crbug.com/41352590) : Do not pass baseViewController through dispatcher.
- (void)showAccountsSettingsFromViewController:
            (UIViewController*)baseViewController
                          skipIfUINotAvailable:(BOOL)skipIfUINotAvailable {
  if (!baseViewController) {
    baseViewController = self.activeViewController;
  }
  if (skipIfUINotAvailable && (baseViewController.presentedViewController ||
                               ![self isTabAvailableToPresentViewController])) {
    return;
  }

  if (self.currentBrowser->type() == Browser::Type::kIncognito) {
    // This can occur if the URL ended up loading while the user switched to
    // incognito mode. This can occur in particular in case of faulty internet
    // connection, that caused the URL to ends up loading long after the request
    // was sent.
    return;
  }
  if (_settingsNavigationController) {
    [_settingsNavigationController
        showAccountsSettingsFromViewController:baseViewController
                          skipIfUINotAvailable:NO];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      accountsControllerForBrowser:_regularBrowser.get()
                          delegate:self
         closeSettingsOnAddAccount:YES
                 showSignoutButton:YES
                    showDoneButton:NO];

  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

- (void)showGeminiSettings {
  if (_settingsNavigationController) {
    [_settingsNavigationController showGeminiSettings];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      BWGControllerForBrowser:_regularBrowser.get()
                     delegate:self];

  // TODO(crbug.com/566220673): Standardize modal presentation across settings.
  UIViewController* presenter = self.activeViewController;
  while (presenter.presentedViewController) {
    presenter = presenter.presentedViewController;
  }
  [presenter presentViewController:_settingsNavigationController
                          animated:YES
                        completion:nil];
}

- (void)showGeminiContextualCueSettings {
  if (_settingsNavigationController) {
    [_settingsNavigationController showGeminiContextualCueSettings];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      BWGContextualCueControllerForBrowser:_regularBrowser.get()
                                  delegate:self];

  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showSuggestionsFromGemini {
  if (self.sceneState.isUIBlocked) {
    // This could occur due to race condition with multiple windows and
    // simultaneous taps. See crbug.com/368310663.
    return;
  }
  if (_settingsNavigationController) {
    [_settingsNavigationController showSuggestionsFromGemini];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      geminiSuggestionsControllerForBrowser:_regularBrowser.get()
                                   delegate:self];

  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showSuggestionsFromGeminiHelpImprove {
  if (_settingsNavigationController) {
    [_settingsNavigationController showSuggestionsFromGeminiHelpImprove];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      geminiHelpImproveControllerForBrowser:_regularBrowser.get()
                                   delegate:self];

  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

// TODO(crbug.com/41352590) : Do not pass baseViewController through dispatcher.
- (void)showGoogleServicesSettingsFromViewController:
    (UIViewController*)baseViewController {
  if (!baseViewController) {
    baseViewController = self.activeViewController;
  }
  if (_settingsNavigationController) {
    // Navigate to the Google services settings if the settings dialog is
    // already opened.
    [_settingsNavigationController
        showGoogleServicesSettingsFromViewController:baseViewController];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      googleServicesControllerForBrowser:_regularBrowser.get()
                                delegate:self];

  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

// TODO(crbug.com/41352590) : Do not pass baseViewController through dispatcher.
// The user must be signed-in and sign-in must be enabled.
- (void)showSyncSettingsFromViewController:
    (UIViewController*)baseViewController {
  if (_settingsNavigationController) {
    [_settingsNavigationController
        showSyncSettingsFromViewController:baseViewController];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      syncSettingsControllerForBrowser:_regularBrowser.get()
                              delegate:self];
  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

// TODO(crbug.com/41352590) : Do not pass baseViewController through dispatcher.
- (void)showSyncPassphraseSettingsFromViewController:
    (UIViewController*)baseViewController {
  [self showSyncPassphraseSettingsFromViewController:baseViewController
                                          completion:nil];
}

// TODO(crbug.com/41352590) : Do not pass baseViewController through dispatcher.
- (void)showSyncPassphraseSettingsFromViewController:
            (UIViewController*)baseViewController
                                          completion:
                                              (ProceduralBlock)completion {
  if (_settingsNavigationController) {
    [_settingsNavigationController
        showSyncPassphraseSettingsFromViewController:baseViewController];
    return;
  }
  if (self.sceneState.isUIBlocked) {
    // This could occur due to race condition with multiple windows and
    // simultaneous taps. See crbug.com/368310663.
    return;
  }
  _settingsDismissalCompletion = [completion copy];
  _settingsNavigationController = [SettingsNavigationController
      syncPassphraseControllerForBrowser:_regularBrowser.get()
                                delegate:self];
  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

// TODO(crbug.com/41352590) : Do not pass baseViewController through dispatcher.
- (void)showSavedPasswordsSettingsFromViewController:
    (UIViewController*)baseViewController {
  [self showSavedPasswordsSettingsFromViewController:baseViewController
                     shouldShowLevelUpWalkthroughIPH:NO];
}

- (void)showSavedPasswordsSettingsFromViewController:
            (UIViewController*)baseViewController
                     shouldShowLevelUpWalkthroughIPH:
                         (BOOL)shouldShowLevelUpWalkthroughIPH {
  __weak SceneCoordinator* weakSelf = self;
  [self dismissModalDialogsWithCompletion:^{
    [weakSelf
        showSavedPasswordsSettingsAfterModalDismissFromViewController:
            baseViewController
                                      shouldShowLevelUpWalkthroughIPH:
                                          shouldShowLevelUpWalkthroughIPH];
  }];
}

// TODO(crbug.com/41352590) : Do not pass baseViewController through dispatcher.
- (void)showPasswordSettingsFromViewController:
    (UIViewController*)baseViewController {
  __weak SceneCoordinator* weakSelf = self;
  [self dismissModalDialogsWithCompletion:^{
    [weakSelf showPasswordSettingsAfterModalDismissFromViewController:
                  baseViewController];
  }];
}

- (void)showAutofillAndPasswordsSettingsWithReferrer:
    (autofill::autofill_metrics::AutofillSettingsReferrer)referrer {
  __weak SceneCoordinator* weakSelf = self;
  [self dismissModalDialogsWithCompletion:^{
    [weakSelf
        showAutofillAndPasswordsSettingsAfterModalDismissWithReferrer:referrer];
  }];
}

- (void)showIdentityDocsWithReferrer:
    (autofill::autofill_metrics::AutofillSettingsReferrer)referrer {
  if (_settingsNavigationController) {
    [_settingsNavigationController showIdentityDocsWithReferrer:referrer];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      identityDocsControllerForBrowser:_regularBrowser.get()
                              referrer:referrer
                              delegate:self];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showTravelWithReferrer:
    (autofill::autofill_metrics::AutofillSettingsReferrer)referrer {
  if (_settingsNavigationController) {
    [_settingsNavigationController showTravelWithReferrer:referrer];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      travelControllerForBrowser:_regularBrowser.get()
                        referrer:referrer
                        delegate:self];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showShoppingWithReferrer:
    (autofill::autofill_metrics::AutofillSettingsReferrer)referrer {
  if (_settingsNavigationController) {
    [_settingsNavigationController showShoppingWithReferrer:referrer];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      shoppingControllerForBrowser:_regularBrowser.get()
                          referrer:referrer
                          delegate:self];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showAutofillSettingsFromNotice {
  __weak SceneCoordinator* weakSelf = self;
  [self dismissModalDialogsWithCompletion:^{
    [weakSelf showAutofillSettingsFromNoticeAfterModalDismiss];
  }];
}

- (void)showPasswordManagerForCredentialImport:(NSUUID*)UUID
    API_AVAILABLE(ios(26.0)) {
  if (!_settingsNavigationController) {
    _settingsNavigationController = [SettingsNavigationController
        credentialImportControllerForBrowser:_regularBrowser.get()
                                    delegate:self
                                        UUID:UUID];
    [self.activeViewController
        presentViewController:_settingsNavigationController
                     animated:YES
                   completion:nil];
    return;
  }

  CHECK(_settingsNavigationController);
  [_settingsNavigationController showPasswordManagerForCredentialImport:UUID];
}

- (void)showPasswordDetailsForCredential:
            (password_manager::CredentialUIEntry)credential
                              inEditMode:(BOOL)editMode {
  if (_settingsNavigationController) {
    [_settingsNavigationController showPasswordDetailsForCredential:credential
                                                         inEditMode:editMode];
    return;
  }
  _settingsNavigationController = [SettingsNavigationController
      passwordDetailsControllerForBrowser:_regularBrowser.get()
                                 delegate:self
                               credential:credential
                               inEditMode:editMode];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showAddressDetails:(autofill::AutofillProfile)address
                inEditMode:(BOOL)editMode
     offerMigrateToAccount:(BOOL)offerMigrateToAccount {
  if (_settingsNavigationController) {
    [_settingsNavigationController showAddressDetails:std::move(address)
                                           inEditMode:editMode
                                offerMigrateToAccount:offerMigrateToAccount];
    return;
  }
  _settingsNavigationController = [SettingsNavigationController
      addressDetailsControllerForBrowser:_regularBrowser.get()
                                delegate:self
                                 address:std::move(address)
                              inEditMode:editMode
                   offerMigrateToAccount:offerMigrateToAccount];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

// TODO(crbug.com/41352590) : Do not pass baseViewController through dispatcher.
- (void)showProfileSettingsFromViewController:
    (UIViewController*)baseViewController {
  if (_settingsNavigationController) {
    [_settingsNavigationController
        showProfileSettingsFromViewController:baseViewController];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      autofillProfileControllerForBrowser:_regularBrowser.get()
                                 delegate:self];
  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

- (void)showCreditCardSettings {
  if (_settingsNavigationController) {
    [_settingsNavigationController showCreditCardSettings];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      autofillCreditCardControllerForBrowser:_regularBrowser.get()
                                    delegate:self];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showCreditCardDetails:(autofill::CreditCard)creditCard
                   inEditMode:(BOOL)editMode {
  if (_settingsNavigationController) {
    [_settingsNavigationController showCreditCardDetails:creditCard
                                              inEditMode:editMode];
    return;
  }
  _settingsNavigationController = [SettingsNavigationController
      autofillCreditCardEditControllerForBrowser:_regularBrowser.get()
                                        delegate:self
                                      creditCard:creditCard
                                      inEditMode:editMode];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showDefaultBrowserSettingsFromViewController:
            (UIViewController*)baseViewController
                                        sourceForUMA:
                                            (DefaultBrowserSettingsPageSource)
                                                source {
  if (!baseViewController) {
    baseViewController = self.activeViewController;
  }
  if (_settingsNavigationController) {
    [_settingsNavigationController
        showDefaultBrowserSettingsFromViewController:baseViewController
                                        sourceForUMA:source];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      defaultBrowserControllerForBrowser:_regularBrowser.get()
                                delegate:self
                            sourceForUMA:source];
  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

- (void)showDefaultSearchEngineSettings {
  if (_settingsNavigationController) {
    [_settingsNavigationController showDefaultSearchEngineSettings];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      defaultSearchEngineControllerForBrowser:_regularBrowser.get()
                                     delegate:self];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showAndStartSafetyCheckForReferrer:
    (password_manager::PasswordCheckReferrer)referrer {
  if (_settingsNavigationController) {
    [_settingsNavigationController showAndStartSafetyCheckForReferrer:referrer];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      safetyCheckControllerForBrowser:_regularBrowser.get()
                             delegate:self
                             referrer:referrer];

  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showSafeBrowsingSettings {
  [self showSafeBrowsingSettingsFromViewController:self.activeViewController];
}

- (void)showSafeBrowsingSettingsFromPromoInteraction {
  DCHECK(_settingsNavigationController);
  [_settingsNavigationController showSafeBrowsingSettingsFromPromoInteraction];
}

- (void)showUniversalOptOutSettings {
  if (_settingsNavigationController &&
      !_settingsNavigationController.presentedViewController) {
    [_settingsNavigationController showUniversalOptOutSettings];
    return;
  }
  __weak SceneCoordinator* weakSelf = self;
  [self dismissModalDialogsWithCompletion:^{
    [weakSelf showUniversalOptOutSettingsAfterModalDismiss];
  }];
}

- (void)showPasswordSearchPage {
  if (_settingsNavigationController) {
    [_settingsNavigationController showPasswordSearchPage];
    return;
  }
  _settingsNavigationController = [SettingsNavigationController
      passwordManagerSearchControllerForBrowser:_regularBrowser.get()
                                       delegate:self];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showContentsSettingsFromViewController:
    (UIViewController*)baseViewController {
  if (_settingsNavigationController) {
    [_settingsNavigationController
        showContentsSettingsFromViewController:baseViewController];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      contentSettingsControllerForBrowser:_regularBrowser.get()
                                 delegate:self];
  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

- (void)showNotificationsSettings {
  [self showNotificationsSettingsAndHighlightClient:std::nullopt];
}

- (void)showNotificationsSettingsAndHighlightClient:
    (std::optional<PushNotificationClientId>)clientID {
  if (_settingsNavigationController) {
    [_settingsNavigationController
        showNotificationsSettingsAndHighlightClient:clientID];
    return;
  }

  _settingsNavigationController = [SettingsNavigationController
      notificationsSettingsControllerForBrowser:_regularBrowser.get()
                                         client:clientID
                                       delegate:self];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

- (void)showRemoteActorCredentialBottomSheetWithRequest:
    (const remote_actor::proto::RemoteActorPasswordUploadRequest&)request {
  [self stopRemoteActorCredentialBottomSheetCoordinator];

  if (!_regularBrowser ||
      self.sceneState.activationLevel == SceneActivationLevelDisconnected ||
      self.currentBrowser != _regularBrowser.get()) {
    RecordRemoteActorPresentationFailed();
    OpenGeminiCallbackURL(request.task_id(), RemoteActorCallbackStatus::kFailed,
                          RemoteActorCallbackReason::kUploadFailed,
                          base::DoNothing());
    return;
  }

  uint64_t requestID = ++_remoteActorRequestID;
  remote_actor::proto::RemoteActorPasswordUploadRequest requestCopy = request;
  __weak __typeof(self) weakSelf = self;
  _preservingPendingRemoteActorRequest = YES;
  [self dismissModalDialogsWithCompletion:^{
    [weakSelf
        showRemoteActorCredentialBottomSheetAfterModalDismissWithRequest:
            requestCopy
                                                               requestID:
                                                                   requestID];
  }];
  _preservingPendingRemoteActorRequest = NO;
}

#pragma mark - Properties

- (void)setTabGridDelegate:(id<TabGridCoordinatorDelegate>)delegate {
  _tabGridDelegate = delegate;
  _tabGridCoordinator.delegate = delegate;
}

- (UIViewController*)activeViewController {
  return _tabGridCoordinator.activeViewController;
}

- (SceneState*)sceneState {
  return _regularBrowser->GetSceneState();
}

- (ProfileIOS*)profile {
  return self.sceneState.profileState.profile;
}

- (Browser*)currentBrowser {
  return self.sceneState.browserProviderInterface.currentBrowser;
}

#pragma mark - SigninModalHostDelegate

- (UIViewController*)activeViewControllerForSigninModalHost:
    (SigninModalHost*)signinModalHost {
  return self.activeViewController;
}

- (BOOL)isTabAvailableToPresentViewControllerForSigninModalHost:
    (SigninModalHost*)signinModalHost {
  return [self isTabAvailableToPresentViewController];
}

#pragma mark - AccountMenuCoordinatorDelegate

- (void)accountMenuCoordinatorWantsToBeStopped:
    (AccountMenuCoordinator*)coordinator {
  CHECK_EQ(_accountMenuCoordinator, coordinator);
  [self stopAccountMenu];
}

#pragma mark - SafariDataImportMainCoordinatorDelegate

- (void)safariImportWorkflowDidEndForCoordinator:
    (SafariDataImportMainCoordinator*)coordinator {
  CHECK_EQ(coordinator, _safariDataImportCoordinator);
  [self stopSafariDataImportCoordinatorAnimated:YES];
}

#pragma mark - IncognitoInterstitialCoordinatorDelegate

- (void)shouldStopIncognitoInterstitial:
    (IncognitoInterstitialCoordinator*)incognitoInterstitial {
  DCHECK(incognitoInterstitial == _incognitoInterstitialCoordinator);
  [self stopIncognitoInterstitialCoordinator];
  [self closePresentedViews];
}

#pragma mark - YoutubeIncognitoCoordinatorDelegate

- (void)shouldStopYoutubeIncognitoCoordinator:
    (YoutubeIncognitoCoordinator*)youtubeIncognitoCoordinator {
  DCHECK(youtubeIncognitoCoordinator == _youtubeIncognitoCoordinator);
  [self stopYoutubeIncognitoCoordinator];
  [self closePresentedViews];
}

#pragma mark - PasswordCheckupCoordinatorDelegate

- (void)passwordCheckupCoordinatorDidRemove:
    (PasswordCheckupCoordinator*)coordinator {
  CHECK_EQ(_passwordCheckupCoordinator, coordinator);
  [self stopPasswordCheckupCoordinator];
}

#pragma mark - PasswordSettingsCoordinatorDelegate

- (void)passwordSettingsCoordinatorDidRemove:
    (PasswordSettingsCoordinator*)coordinator {
  CHECK_EQ(_passwordSettingsCoordinator, coordinator);
  [self stopPasswordSettingsCoordinator];
}

#pragma mark - GeminiWebModalCoordinatorDelegate

// TODO(crbug.com/573186211): Remove once `IOSGeminiBottomSheetMigration`
// completes rollout.
- (void)geminiWebModalCoordinatorDidDismiss:
    (GeminiWebModalCoordinator*)coordinator {
  CHECK_EQ(_geminiWebModalCoordinator, coordinator);
  [_geminiWebModalCoordinator stop];
  _geminiWebModalCoordinator = nil;
}

#pragma mark - HistoryCoordinatorDelegate

- (void)closeHistoryWithCompletion:(ProceduralBlock)completion {
  __weak __typeof(self) weakSelf = self;
  [_historyCoordinator dismissWithCompletion:^{
    if (completion) {
      completion();
    }
    [weakSelf stopHistoryCoordinator];
  }];
}

- (void)closeHistory {
  [self closeHistoryWithCompletion:nil];
}

#pragma mark - PasswordManagerReauthenticationDelegate

- (void)dismissPasswordManagerAfterFailedReauthentication {
  [self closePresentedViews];
}

#pragma mark - SettingsNavigationControllerDelegate

- (void)closeSettings {
  [self closePresentedViews];
}

- (void)settingsWasDismissed {
  [_settingsNavigationController cleanUpSettings];
  _settingsNavigationController = nil;
  [self stopPasswordCheckupCoordinator];
  if (_settingsDismissalCompletion) {
    _settingsDismissalCompletion();
    _settingsDismissalCompletion = nil;
  }
}

#pragma mark - UndoSignoutCoordinatorDelegate

- (void)undoSignoutCoordinatorDidFinish:(UndoSignoutCoordinator*)coordinator {
  CHECK_EQ(_undoSignoutCoordinator, coordinator);
  [self stopUndoSignoutCoordinator];
}

#pragma mark - Private

// Starts handling the scene-level commands sent through `browser`'s dispatcher.
// No-op if `browser` is null.
- (void)startDispatchingForBrowser:(Browser*)browser {
  if (!browser) {
    return;
  }
  CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
  [dispatcher startDispatchingToTarget:self
                           forProtocol:@protocol(SceneCommands)];
  [dispatcher startDispatchingToTarget:self
                           forProtocol:@protocol(SettingsCommands)];
  [dispatcher startDispatchingToTarget:self
                           forProtocol:@protocol(GeminiCommands)];
}

// Stops handling the commands sent through `browser`'s dispatcher. No-op if
// `browser` is null.
- (void)stopDispatchingForBrowser:(Browser*)browser {
  if (!browser) {
    return;
  }
  [browser->GetCommandDispatcher() stopDispatchingToTarget:self];
}

// Presents the Settings UI using the regular browser, base view controller,
// and blue dot promo state.
- (void)presentSettingsWithBaseViewController:
            (UIViewController*)baseViewController
                     hasDefaultBrowserBlueDot:(BOOL)hasDefaultBrowserBlueDot
              shouldShowLevelUpWalkthroughIPH:
                  (BOOL)shouldShowLevelUpWalkthroughIPH {
  [self.sceneState.profileState.appState.deferredRunner
      runBlockNamed:kStartupInitPrefObservers];

  _settingsNavigationController = [SettingsNavigationController
      mainSettingsControllerForBrowser:_regularBrowser.get()
                              delegate:self
              hasDefaultBrowserBlueDot:hasDefaultBrowserBlueDot
       shouldShowLevelUpWalkthroughIPH:shouldShowLevelUpWalkthroughIPH];
  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

// Callbacks for `stopSettingsAnimated:completion:`. It releases the navigation
// controller and call the completion if it is non nil.
- (void)stopSettingsCallbackWithCompletion:(ProceduralBlock)completion {
  _settingsNavigationController = nil;
  if (_settingsDismissalCompletion) {
    _settingsDismissalCompletion();
    _settingsDismissalCompletion = nil;
  }
  if (completion) {
    completion();
  }
}

// Returns YES if incognito mode is disabled.
- (BOOL)isIncognitoModeDisabled {
  return IsIncognitoModeDisabled(_regularBrowser->GetProfile()->GetPrefs());
}

// Returns whether incognito is forced by policy.
- (BOOL)isIncognitoForced {
  return IsIncognitoModeForced(_incognitoBrowser->GetProfile()->GetPrefs());
}

// Stops the account menu coordinator.
- (void)stopAccountMenu {
  [_accountMenuCoordinator stop];
  _accountMenuCoordinator.delegate = nil;
  _accountMenuCoordinator = nil;
}

// Shows the saved passwords settings in the settings UI.
- (void)showSavedPasswordsSettingsAfterModalDismissFromViewController:
            (UIViewController*)baseViewController
                                      shouldShowLevelUpWalkthroughIPH:
                                          (BOOL)
                                              shouldShowLevelUpWalkthroughIPH {
  if (!baseViewController) {
    // TODO(crbug.com/41352590): Don't pass base view controller through
    // dispatched command.
    baseViewController = self.activeViewController;
  }

  if (_settingsNavigationController) {
    [_settingsNavigationController
        showSavedPasswordsSettingsFromViewController:baseViewController
                     shouldShowLevelUpWalkthroughIPH:
                         shouldShowLevelUpWalkthroughIPH];
    return;
  }
  _settingsNavigationController = [SettingsNavigationController
      savePasswordsControllerForBrowser:_regularBrowser.get()
        shouldShowLevelUpWalkthroughIPH:shouldShowLevelUpWalkthroughIPH
                               delegate:self];
  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

// Shows the Password Settings in the settings UI.
- (void)showPasswordSettingsAfterModalDismissFromViewController:
    (UIViewController*)baseViewController {
  if (!baseViewController) {
    // TODO(crbug.com/41352590): Don't pass base view controller through
    // dispatched command.
    baseViewController = self.activeViewController;
  }

  if (_settingsNavigationController) {
    [_settingsNavigationController
        showPasswordSettingsFromViewController:baseViewController];
    return;
  }

  [self stopPasswordSettingsCoordinator];
  _passwordSettingsCoordinator = [[PasswordSettingsCoordinator alloc]
      initWithBaseViewController:baseViewController
                         browser:_regularBrowser.get()];
  _passwordSettingsCoordinator.delegate = self;
  [_passwordSettingsCoordinator start];
}

// Shows the Autofill and Passwords settings in the settings UI.
- (void)showAutofillAndPasswordsSettingsAfterModalDismissWithReferrer:
    (autofill::autofill_metrics::AutofillSettingsReferrer)referrer {
  if (_settingsNavigationController) {
    [_settingsNavigationController
        showAutofillAndPasswordsSettingsWithReferrer:referrer];
    return;
  }
  _settingsNavigationController = [SettingsNavigationController
      autofillAndPasswordsControllerForBrowser:_regularBrowser.get()
                                      referrer:referrer
                                      delegate:self];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

// Shows the Universal Opt-Out settings in the settings UI.
- (void)showUniversalOptOutSettingsAfterModalDismiss {
  if (_settingsNavigationController) {
    [_settingsNavigationController showUniversalOptOutSettings];
    return;
  }
  _settingsNavigationController = [SettingsNavigationController
      universalOptOutControllerForBrowser:_regularBrowser.get()
                                 delegate:self];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

// Shows the Autofill settings in the settings UI from an Autofill notice (no
// back button).
- (void)showAutofillSettingsFromNoticeAfterModalDismiss {
  if (_settingsNavigationController) {
    [_settingsNavigationController showAutofillSettingsFromNotice];
    return;
  }
  _settingsNavigationController = [[SettingsNavigationController alloc]
      initWithRootViewController:nil
                         browser:_regularBrowser.get()
                        delegate:self];
  [_settingsNavigationController showAutofillSettingsFromNotice];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

// Stops the Incognito interstitial coordinator.
- (void)stopIncognitoInterstitialCoordinator {
  [_incognitoInterstitialCoordinator stop];
  _incognitoInterstitialCoordinator = nil;
}

// Stops the Youtube Incognito coordinator.
- (void)stopYoutubeIncognitoCoordinator {
  [_youtubeIncognitoCoordinator stop];
  _youtubeIncognitoCoordinator.delegate = nil;
  _youtubeIncognitoCoordinator = nil;
}

// Stops the AssistantContainerCoordinator.
- (void)stopAssistantContainerCoordinator {
  [_assistantContainerCoordinator stopAnimated:NO completion:nil];
  _assistantContainerCoordinator = nil;
}

// Stops the AssistantAIMCoordinator.
- (void)stopAssistantAIMCoordinator {
  [_assistantAIMCoordinator stop];
  _assistantAIMCoordinator = nil;
}

// Stops the History coordinator.
- (void)stopHistoryCoordinator {
  [_historyCoordinator stop];
  _historyCoordinator.delegate = nil;
  _historyCoordinator = nil;
}

// Stops the Safari Data Import coordinator.
- (void)stopSafariDataImportCoordinatorAnimated:(BOOL)animated {
  // Clear `delegate` and `_safariDataImportCoordinator` before stopping because
  // `-stopAnimated:` can synchronously invoke `[UIHandler
  // safariDataImportDidDismiss]` and re-enter `SceneCoordinator`.
  SafariDataImportMainCoordinator* coordinator = _safariDataImportCoordinator;
  coordinator.delegate = nil;
  _safariDataImportCoordinator = nil;
  [coordinator stopAnimated:animated];
}

// Stops all child coordinators then calls `completion`. `completion` is called
// whether or not child coordinators exist.
- (void)stopChildCoordinatorsWithCompletion:(ProceduralBlock)completion {
  [_tabGridCoordinator stopChildCoordinatorsWithCompletion:completion];
}

// Stops `_undoSignoutCoordinator`.
- (void)stopUndoSignoutCoordinator {
  _undoSignoutCoordinator.delegate = nil;
  [_undoSignoutCoordinator stop];
  _undoSignoutCoordinator = nil;
}

// Presents the Report an Issue UI.
- (void)presentReportAnIssueViewController:(UIViewController*)baseViewController
                                    sender:(UserFeedbackSender)sender
                       specificProductData:(NSDictionary<NSString*, NSString*>*)
                                               specificProductData
                                   timeout:(base::TimeDelta)timeout
                                completion:
                                    (UserFeedbackDataCallback)completion {
  UserFeedbackData* userFeedbackData =
      [self createUserFeedbackDataForSender:sender
                        specificProductData:specificProductData];
  [self presentReportAnIssueViewController:baseViewController
                                    sender:sender
                          userFeedbackData:userFeedbackData
                                   timeout:timeout
                                completion:std::move(completion)];
}

// Presents the Report an Issue UI using `data`.
- (void)presentReportAnIssueViewController:(UIViewController*)baseViewController
                                    sender:(UserFeedbackSender)sender
                          userFeedbackData:(UserFeedbackData*)data
                                   timeout:(base::TimeDelta)timeout
                                completion:
                                    (UserFeedbackDataCallback)completion {
  if (_settingsNavigationController) {
    return;
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(self.profile);
  CoreAccountInfo primary_account =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);

  // Retrieve the Family Link member role for the signed-in account and
  // populates the corresponding `UserFeedbackData` property.
  if (!primary_account.IsEmpty()) {
    __weak SceneCoordinator* weakSelf = self;
    _familyMembersFetcher = supervised_user::FetchListFamilyMembers(
        *identity_manager, self.profile->GetSharedURLLoaderFactory(),
        base::BindOnce(&OnListFamilyMembersResponse, primary_account.gaia, data)
            .Then(base::BindOnce(^{
              [weakSelf presentUserFeedbackViewController:baseViewController
                                     withUserFeedbackData:data
                                               completion:completion];
            })));

    // Timeout the request to list family members.
    _familyMembersTimeoutClosure.Reset(base::BindOnce(^{
      [weakSelf presentUserFeedbackViewController:baseViewController
                             withUserFeedbackData:data
                                       completion:completion];
    }));
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, _familyMembersTimeoutClosure.callback(), timeout);
    return;
  }

  [self presentUserFeedbackViewController:baseViewController
                     withUserFeedbackData:data
                               completion:completion];
}

// Presents the Report an Issue UI using `data`. Cancels the family members
// fetcher, and `_familyMembersTimeoutClosure`.
- (void)presentUserFeedbackViewController:(UIViewController*)baseViewController
                     withUserFeedbackData:(UserFeedbackData*)data
                               completion:(UserFeedbackDataCallback)completion {
  // Cancel any timeout.
  _familyMembersTimeoutClosure.Cancel();
  // Cancel any list family member requests in progress.
  _familyMembersFetcher.reset();

  UserFeedbackConfiguration* configuration =
      [[UserFeedbackConfiguration alloc] init];
  configuration.data = data;
  configuration.sceneHandler = self;
  configuration.singleSignOnService =
      GetApplicationContext()->GetSingleSignOnService();
  if (IsDisableFeedbackForIneligibleUsersEnabled()) {
    AuthenticationService* authenticationService =
        AuthenticationServiceFactory::GetForProfile(self.profile);
    configuration.primaryIdentity = authenticationService->GetPrimaryIdentity();
  }

  NSError* error;
  ios::provider::StartUserFeedbackFlow(configuration, baseViewController,
                                       &error);
  UMA_HISTOGRAM_BOOLEAN("IOS.FeedbackKit.UserFlowStartedSuccess", error == nil);
  std::move(completion).Run(data);
}

// Creates a UserFeedbackData object with the given sender and product specific
// data.
- (UserFeedbackData*)createUserFeedbackDataForSender:(UserFeedbackSender)sender
                                 specificProductData:
                                     (NSDictionary<NSString*, NSString*>*)
                                         specificProductData {
  UserFeedbackData* data = [[UserFeedbackData alloc] init];
  data.origin = sender;
  data.currentPageIsIncognito =
      self.currentBrowser->GetProfile()->IsOffTheRecord();

  CGFloat scale = 0.0;
  if (self.isTabGridActive) {
    // For screenshots of the tab switcher we need to use a scale of 1.0 to
    // avoid spending too much time since the tab switcher can have lots of
    // subviews.
    scale = 1.0;
  }

  UIView* lastView = self.activeViewController.view;
  DCHECK(lastView);
  data.currentPageScreenshot = CaptureView(lastView, scale);

  data.productSpecificData = specificProductData;
  return data;
}

// Shows the tab switcher UI.
- (void)showTabSwitcherAtPage:(TabGridPage)page {
  [self setActiveMode:TabGridMode::kNormal];
  [self showTabGridPage:page];
}

// Ensures that a non-incognito NTP tab is open. If incognito is forced, then
// it will ensure an incognito NTP tab is open.
- (void)ensureNTP {
  // If the tab does not exist, open a new tab.
  UrlLoadParams params = UrlLoadParams::InCurrentTab(GURL(kChromeUINewTabURL));
  ApplicationMode mode =
      (self.currentBrowser->type() == Browser::Type::kIncognito)
          ? ApplicationMode::INCOGNITO
          : ApplicationMode::NORMAL;
  [self.UIHandler openOrReuseTabInMode:mode
                     withUrlLoadParams:params
                   tabOpenedCompletion:nil];
}

// Stops the PasswordCheckupCoordinator.
- (void)stopPasswordCheckupCoordinator {
  [_passwordCheckupCoordinator stop];
  _passwordCheckupCoordinator.delegate = nil;
  _passwordCheckupCoordinator = nil;
}

// Stops the PasswordSettingsCoordinator.
- (void)stopPasswordSettingsCoordinator {
  [_passwordSettingsCoordinator stop];
  _passwordSettingsCoordinator.delegate = nil;
  _passwordSettingsCoordinator = nil;
}

// Creates the settings navigation controller for the safety check if it doesn't
// exist.
- (void)createSafetyCheckSettingsWithReferrer:
    (password_manager::PasswordCheckReferrer)referrer {
  if (_settingsNavigationController) {
    return;
  }
  _settingsNavigationController = [SettingsNavigationController
      safetyCheckControllerForBrowser:_regularBrowser.get()
                             delegate:self
                             referrer:referrer];
}

// Shows the settings navigation controller.
- (void)presentSettingsFromViewController:
    (UIViewController*)baseViewController {
  [baseViewController presentViewController:_settingsNavigationController
                                   animated:YES
                                 completion:nil];
}

// Stops the settings navigation controller.
- (void)stopSettingsAnimated:(BOOL)animated
                  completion:(ProceduralBlock)completion {
  if (_settingsNavigationController) {
    // Clean-up and then dismiss the view controller if it is presented.
    [_settingsNavigationController cleanUpSettings];
    UIViewController* presentingViewController =
        _settingsNavigationController.presentingViewController;

    __weak __typeof(self) weakSelf = self;
    ProceduralBlock cleanup = ^{
      [weakSelf stopSettingsCallbackWithCompletion:completion];
    };

    if (presentingViewController) {
      [presentingViewController dismissViewControllerAnimated:animated
                                                   completion:cleanup];
    } else {
      cleanup();
    }
  } else if (completion) {
    completion();
  }
}

// Stops the managed confirmation screen coordinator.
- (void)stopManagedConfirmationScreenCoordinator {
  _managedConfirmationScreenCoordinator.delegate = nil;
  [_managedConfirmationScreenCoordinator stop];
  _managedConfirmationScreenCoordinator = nil;
}

// Stops `_remoteActorCredentialBottomSheetCoordinator` without triggering a
// callback URL when torn down externally, and cancels any in-flight modal
// dismissal continuation unless initiated by the current request.
- (void)stopRemoteActorCredentialBottomSheetCoordinator {
  if (_preservingPendingRemoteActorRequest) {
    _preservingPendingRemoteActorRequest = NO;
  } else {
    ++_remoteActorRequestID;
  }
  RemoteActorCredentialBottomSheetCoordinator* coordinator =
      _remoteActorCredentialBottomSheetCoordinator;
  _remoteActorCredentialBottomSheetCoordinator = nil;
  [coordinator stop];
}

// Presents the Remote Actor credential bottom sheet for `request` if
// `requestID` still matches `_remoteActorRequestID` after modal dialogs have
// been dismissed, or reports a failure callback if the scene or active view
// controller cannot present UI.
- (void)
    showRemoteActorCredentialBottomSheetAfterModalDismissWithRequest:
        (const remote_actor::proto::RemoteActorPasswordUploadRequest&)request
                                                           requestID:
                                                               (uint64_t)
                                                                   requestID {
  if (requestID != _remoteActorRequestID) {
    return;
  }
  [self stopRemoteActorCredentialBottomSheetCoordinator];

  UIViewController* baseViewController = self.activeViewController;
  Browser* currentBrowser = _regularBrowser ? self.currentBrowser : nullptr;
  if (!_regularBrowser ||
      self.sceneState.activationLevel == SceneActivationLevelDisconnected ||
      currentBrowser != _regularBrowser.get() ||
      !baseViewController.view.window ||
      baseViewController.presentedViewController ||
      baseViewController.beingDismissed) {
    RecordRemoteActorPresentationFailed();
    OpenGeminiCallbackURL(request.task_id(), RemoteActorCallbackStatus::kFailed,
                          RemoteActorCallbackReason::kUploadFailed,
                          base::DoNothing());
    return;
  }

  std::string taskID = request.task_id();
  __weak __typeof(self) weakSelf = self;
  RemoteActorCredentialBottomSheetCompletion completion =
      ^(password_manager::RemoteActorCredentialSharingResult result) {
        [weakSelf remoteActorCredentialBottomSheetDidFinishWithResult:result
                                                               taskID:taskID];
      };
  _remoteActorCredentialBottomSheetCoordinator =
      [[RemoteActorCredentialBottomSheetCoordinator alloc]
          initWithBaseViewController:baseViewController
                             browser:currentBrowser
                             request:request
                          completion:completion];
  [_remoteActorCredentialBottomSheetCoordinator start];
}

// Handles completion of `_remoteActorCredentialBottomSheetCoordinator` and
// reports the outcome back to Gemini.
- (void)remoteActorCredentialBottomSheetDidFinishWithResult:
            (password_manager::RemoteActorCredentialSharingResult)result
                                                     taskID:
                                                         (std::string)taskID {
  if (!_remoteActorCredentialBottomSheetCoordinator) {
    return;
  }
  [self stopRemoteActorCredentialBottomSheetCoordinator];

  using password_manager::RemoteActorCredentialSharingResult;
  RemoteActorCallbackStatus status;
  std::optional<RemoteActorCallbackReason> reason;
  switch (result) {
    case RemoteActorCredentialSharingResult::kSuccess:
      status = RemoteActorCallbackStatus::kSuccess;
      break;
    case RemoteActorCredentialSharingResult::kUserCancelledDialog:
      status = RemoteActorCallbackStatus::kCancelled;
      break;
    case RemoteActorCredentialSharingResult::kOtherError:
    case RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid:
    case RemoteActorCredentialSharingResult::kNoSyncOrAccountStorage:
    case RemoteActorCredentialSharingResult::kNoPasswordsFound:
    case RemoteActorCredentialSharingResult::kAuthenticatorFailed:
    case RemoteActorCredentialSharingResult::kSharingServiceUnavailable:
    case RemoteActorCredentialSharingResult::kSharingFailed:
    case RemoteActorCredentialSharingResult::kRequestAlreadyInProgress:
    case RemoteActorCredentialSharingResult::kBlockedByPolicy:
      status = RemoteActorCallbackStatus::kFailed;
      reason = RemoteActorCallbackReason::kUploadFailed;
      break;
  }
  OpenGeminiCallbackURL(taskID, status, reason, base::DoNothing());
}

// Opens the price tracking notification settings view.
- (void)openPriceTrackingNotificationsSettings {
  Browser* browser = _regularBrowser.get();
  _settingsNavigationController = [SettingsNavigationController
      priceNotificationsControllerForBrowser:browser
                                    delegate:self];
  [self.activeViewController presentViewController:_settingsNavigationController
                                          animated:YES
                                        completion:nil];
}

// Returns whether the Safari Data Import UI can currently be displayed from
// `baseViewController` on this scene.
- (BOOL)canDisplaySafariDataImportFromViewController:
    (UIViewController*)baseViewController {
  if (_safariDataImportCoordinator || !_regularBrowser || !baseViewController ||
      baseViewController.beingDismissed) {
    return NO;
  }
  if (baseViewController == _settingsNavigationController &&
      _dismissingSettings) {
    return NO;
  }
  SceneState* sceneState = self.sceneState;
  if (sceneState.activationLevel == SceneActivationLevelDisconnected ||
      sceneState.uiBlocked) {
    return NO;
  }
  // Check `currentUIBlocker` in addition to `uiBlocked`, which can be stale NO
  // on inactive scenes. Same-scene stacking (such as FRE) is permitted when
  // `currentUIBlocker == sceneState`.
  id<UIBlockerTarget> currentUIBlocker =
      sceneState.profileState.currentUIBlocker;
  if (currentUIBlocker && currentUIBlocker != sceneState) {
    return NO;
  }
  Browser* currentBrowser = self.currentBrowser;
  if (!currentBrowser) {
    return NO;
  }
  return ShouldShowSafariDataImportEntryPoint(
      currentBrowser->GetProfile()->GetPrefs());
}

// Notifies `UIHandler` that Safari Data Import was dismissed unless `UIHandler`
// belongs to the active coordinator.
- (void)notifySafariDataImportSkippedForUIHandler:
    (id<SafariDataImportUIHandler>)UIHandler {
  if (UIHandler != _safariDataImportCoordinator.UIHandler) {
    [UIHandler safariDataImportDidDismiss];
  }
}

- (void)displaySafariDataImportFromEntryPoint:
            (SafariDataImportEntryPoint)entryPoint
                                withUIHandler:
                                    (id<SafariDataImportUIHandler>)UIHandler
                           baseViewController:
                               (UIViewController*)baseViewController {
  if (baseViewController.presentedViewController ||
      ![self canDisplaySafariDataImportFromViewController:baseViewController]) {
    [self notifySafariDataImportSkippedForUIHandler:UIHandler];
    return;
  }

  _safariDataImportCoordinator = [[SafariDataImportMainCoordinator alloc]
          initFromEntryPoint:entryPoint
      withBaseViewController:baseViewController
                     browser:self.currentBrowser];
  _safariDataImportCoordinator.delegate = self;
  _safariDataImportCoordinator.UIHandler = UIHandler;
  [_safariDataImportCoordinator start];
}

// Shows the password checkup page.
- (void)showPasswordCheckupPageForReferrer:
    (password_manager::PasswordCheckReferrer)referrer {
  [self startPasswordCheckupCoordinator:referrer];
  [self presentSettingsFromViewController:self.activeViewController];
}

// Starts the PasswordCheckupCoordinator.
- (void)startPasswordCheckupCoordinator:
    (password_manager::PasswordCheckReferrer)referrer {
  [self createSafetyCheckSettingsWithReferrer:referrer];

  _passwordCheckupCoordinator = [[PasswordCheckupCoordinator alloc]
      initWithBaseNavigationController:_settingsNavigationController
                               browser:_regularBrowser.get()
                              referrer:referrer];
  _passwordCheckupCoordinator.delegate = self;
  [_passwordCheckupCoordinator start];
}

// Closes any presented views and calls `completion`.
- (void)closePresentedViews:(BOOL)animated
                 completion:(ProceduralBlock)completion {
  // If the Incognito interstitial is active, stop it.
  [self stopIncognitoInterstitialCoordinator];
  [self stopYoutubeIncognitoCoordinator];

  // If History is active, stop it.
  [self stopHistoryCoordinator];

  // If AIM Assistant is active, stop it.
  [self stopAssistantAIMCoordinator];

  // Stop Safari Data Import if active. Skip animation when
  // `_settingsNavigationController` is active, since dismissing Settings right
  // below can abort the dismissal animation and cause UIKit to drop its
  // completion block.
  [self stopSafariDataImportCoordinatorAnimated:animated &&
                                                !_settingsNavigationController];

  // Stop the password settings.
  [self stopPasswordSettingsCoordinator];

  // If the remote actor credential bottom sheet is active, stop it. Gemini is
  // intentionally not notified: this path is reached when the sheet itself
  // requests to open a URL or when the presented UI is torn down externally.
  [self stopRemoteActorCredentialBottomSheetCoordinator];

  // If the guided tour is active, stop it.
  [self hideGuidedTour];

  // If the Gemini entry flow or Live FRE is active, stop it so its modal sheet
  // is cleaned up before presented-state teardown or completion runs.
  [self stopGeminiEntryFlowCoordinatorWithCompletion:nil];
  [self stopGeminiLiveFirstRunCoordinator];
  [self stopGeminiActorFirstRunCoordinatorWithCompletion:nil];

  __weak __typeof(self) weakSelf = self;
  ProceduralBlock resetAndDismiss = ^{
    __typeof(self) strongSelf = weakSelf;
    // Cleanup Password Checkup after its UI was dismissed.
    [strongSelf stopPasswordCheckupCoordinator];
    if (completion) {
      completion();
    }
  };

  if (_settingsNavigationController && !_dismissingSettings) {
    _dismissingSettings = YES;
    // The sign-in coordinator can be presented on top of the settings, to
    // present the Trusted Vault reauthentication. It has to be closed first.
    // If it is already dismissing, completion execution will happen when it is
    // done animating.
    [_signinModalHost clearPresentedStateAnimated:animated];
    [self stopSettingsAnimated:animated completion:resetAndDismiss];
    _dismissingSettings = NO;
  } else {
    // The sign-in coordinator can be presented without settings, from the
    // bookmarks or the recent tabs view.
    [_signinModalHost clearPresentedStateAnimated:animated];
    resetAndDismiss();
  }
}

#pragma mark - SceneViewControllerDelegate

- (void)sceneViewControllerShowGeminiFloatyIfInvoked:
    (SceneViewController*)viewController {
  if (IsPageActionMenuEnabled()) {
    [self updateFloatyVisibilityIfEligibleAnimated:NO
                                        fromSource:gemini::FloatyUpdateSource::
                                                       ViewTransition];
  }
}

- (void)sceneViewControllerHideGeminiFloatyIfInvoked:
    (SceneViewController*)viewController {
  if (IsPageActionMenuEnabled()) {
    [self
        hideFloatyIfInvokedAnimated:YES
                         fromSource:gemini::FloatyUpdateSource::ViewTransition];
  }
}

#pragma mark - GeminiCommands

- (void)startGeminiFlowWithStartupState:(GeminiStartupState*)startupState {
  [self startGeminiSessionWithStartupState:startupState];
}

- (void)
    startGeminiEntryFlowWithStartupState:(GeminiStartupState*)startupState
                      baseViewController:(UIViewController*)baseViewController
                showSnackbarOnCompletion:(BOOL)showSnackbar
                              completion:(GeminiEntryFlowCompletion)completion {
  if (!IsGeneralizedGeminiEntryFlowEnabled()) {
    // Nothing is shown, but the caller still expects a result.
    if (completion) {
      completion(kGeminiEntryFlowResultCancelled);
    }
    return;
  }

  // Cancels the previous flow, if any.
  [self stopGeminiEntryFlowCoordinatorWithCompletion:nil];
  // A completion must not start a new flow. If one did, keep it and cancel this
  // request.
  CHECK(!_geminiEntryFlowCoordinator, base::NotFatalUntil::M164);
  if (_geminiEntryFlowCoordinator) {
    if (completion) {
      completion(kGeminiEntryFlowResultCancelled);
    }
    return;
  }

  UIViewController* presenter = baseViewController;
  if (!presenter) {
    presenter = IsUseSceneViewControllerEnabled() ? _viewController
                                                  : self.activeViewController;
  }

  __weak __typeof(self) weakSelf = self;
  _geminiEntryFlowCoordinator = [[GeminiEntryFlowCoordinator alloc]
      initWithBaseViewController:presenter
                         browser:_regularBrowser.get()
                    startupState:startupState
        showSnackbarOnCompletion:showSnackbar
                      completion:^(GeminiEntryFlowResult result) {
                        [weakSelf
                            geminiEntryFlowDidFinishWithResult:result
                                                    completion:completion];
                      }];

  [_geminiEntryFlowCoordinator start];
}

- (void)dismissGeminiFlowWithCompletion:(ProceduralBlock)completion {
  if (_geminiEntryFlowCoordinator) {
    [self stopGeminiEntryFlowCoordinatorWithCompletion:completion];
    return;
  }

  // If the user is still in the FRE, dismiss it.
  if (_geminiLiveFirstRunCoordinator) {
    [self stopGeminiLiveFirstRunCoordinatorAndStartBlock:completion];
    return;
  }
  if (_geminiActorFirstRunCoordinator) {
    [self stopGeminiActorFirstRunCoordinatorWithCompletion:completion];
    return;
  }

  if (IsIOSGeminiBottomSheetMigrationEnabled()) {
    if (_geminiContainerCoordinator) {
      __weak __typeof(self) weakSelf = self;
      [_geminiContainerCoordinator dismissWithCompletion:^{
        [weakSelf geminiContainerCoordinatorDidDismiss];
        if (completion) {
          completion();
        }
      }];
      return;
    }
    // If feature flag is enabled but container is not present then just run the
    // completion block.
    if (completion) {
      completion();
    }
    return;
  }

  GeminiBrowserAgent* geminiBrowserAgent =
      GeminiBrowserAgent::FromBrowser(_regularBrowser.get());
  if (geminiBrowserAgent) {
    geminiBrowserAgent->DismissFloaty();
  }
  if (completion) {
    completion();
  }
}

- (void)updateFloatyWithTraitCollection:(UITraitCollection*)traitCollection {
  GeminiBrowserAgent* geminiBrowserAgent =
      GeminiBrowserAgent::FromBrowser(_regularBrowser.get());
  if (!geminiBrowserAgent) {
    return;
  }

  geminiBrowserAgent->UpdateForTraitCollection(traitCollection);
}

- (void)startGeminiLiveFirstRunWithBaseViewController:
            (UIViewController*)baseViewController
                                           completion:(void (^)(BOOL success))
                                                          completion {
  __weak SceneCoordinator* weakSelf = self;
  void (^completionWrapper)(BOOL) =
      [self geminiCompletionWrapperForCompletion:completion];

  ProceduralBlock startCoordinatorBlock = ^{
    [weakSelf
        startGeminiLiveFirstRunCoordinatorWithBaseViewController:
            baseViewController
                                                      completion:
                                                          completionWrapper];
  };

  [self stopGeminiLiveFirstRunCoordinatorAndStartBlock:startCoordinatorBlock];
}

- (void)startGeminiActorFirstRunWithCompletion:
    (void (^)(BOOL granted))completion {
  CHECK(IsGeminiActorFREEnabled());
  __weak __typeof(self) weakSelf = self;
  void (^coordinatorCompletion)(BOOL) = ^(BOOL success) {
    // Block to make sure `completion` is invoked whether the scene is active or
    // not.
    ProceduralBlock invokeCompletion = ^{
      if (completion) {
        completion(success);
      }
    };
    __strong __typeof(weakSelf) strongSelf = weakSelf;
    if (!strongSelf) {
      invokeCompletion();
      return;
    }
    [strongSelf
        stopGeminiActorFirstRunCoordinatorWithCompletion:invokeCompletion];
  };

  ProceduralBlock startCoordinatorBlock = ^{
    __strong __typeof(weakSelf) strongSelf = weakSelf;
    if (!strongSelf) {
      coordinatorCompletion(NO);
      return;
    }
    [strongSelf startGeminiActorFirstRunCoordinatorWithCompletion:
                    coordinatorCompletion];
  };

  // If `_geminiActorFirstRunCoordinator` has already been started, the
  // following call will stop and restart the coordinator. Otherwise, it would
  // directly invoke `startCoordinatorBlock` and show the actor first run
  // screen.
  [self stopGeminiActorFirstRunCoordinatorWithCompletion:startCoordinatorBlock];
}

- (void)showGeminiLiveMicrophoneAlertWithBaseViewController:
            (UIViewController*)baseViewController
                                                 completion:
                                                     (void (^)(BOOL granted))
                                                         completion {
  GeminiBrowserAgent* geminiBrowserAgent =
      GeminiBrowserAgent::FromBrowser(_regularBrowser.get());
  if (geminiBrowserAgent) {
    geminiBrowserAgent->ShowGeminiLiveMicrophoneAlert(baseViewController,
                                                      completion);
  } else {
    if (completion) {
      completion(NO);
    }
  }
}

- (void)hideFloatyIfInvokedAnimated:(BOOL)animated
                         fromSource:(gemini::FloatyUpdateSource)source {
  GeminiBrowserAgent* geminiBrowserAgent =
      GeminiBrowserAgent::FromBrowser(_regularBrowser.get());
  if (!geminiBrowserAgent) {
    return;
  }

  geminiBrowserAgent->HideFloatyIfInvoked(animated, source);
}

- (void)updateFloatyVisibilityIfEligibleAnimated:(BOOL)animated
                                      fromSource:
                                          (gemini::FloatyUpdateSource)source {
  if (!_regularBrowser) {
    return;
  }
  web::WebState* activeWebState =
      _regularBrowser->GetWebStateList()->GetActiveWebState();
  if (!activeWebState) {
    return;
  }

  GeminiBrowserAgent* geminiBrowserAgent =
      GeminiBrowserAgent::FromBrowser(_regularBrowser.get());
  GeminiTabHelper* geminiTabHelper =
      GeminiTabHelper::FromWebState(activeWebState);
  if (!geminiBrowserAgent || !geminiTabHelper) {
    return;
  }

  bool isFloatyVisible = geminiBrowserAgent->IsFloatyVisible();
  if (!isFloatyVisible) {
    geminiTabHelper->UpdatePresentedSource(source, /*is_presented=*/false);
    geminiBrowserAgent->HideFloatyIfInvoked(
        animated, gemini::FloatyUpdateSource::IneligibleSite);
  } else {
    geminiBrowserAgent->ShowFloatyIfInvoked(animated, source);
  }
}


- (void)minimizeGeminiIfInvoked {
  if (IsIOSGeminiBottomSheetMigrationEnabled()) {
    [_geminiContainerCoordinator minimize];
    return;
  }

  // Calling CollapseFloatyIfInvoked would minimize the floaty for the overlay
  // use case.
  GeminiBrowserAgent* geminiBrowserAgent =
      GeminiBrowserAgent::FromBrowser(_regularBrowser.get());
  if (geminiBrowserAgent) {
    geminiBrowserAgent->CollapseFloatyIfInvoked();
  }
}

- (void)showGeminiWebModalForURL:(const GURL&)URL {
  CHECK(IsPageActionMenuEnabled());
  if (IsIOSGeminiBottomSheetMigrationEnabled()) {
    [_geminiContainerCoordinator showWebModalForURL:URL];
    return;
  }
  // TODO(crbug.com/573186211): Remove once `IOSGeminiBottomSheetMigration`
  // rolls out, and dispatch to `GeminiContainerCoordinator` directly instead of
  // via `SceneCoordinator`.
  if (_geminiWebModalCoordinator) {
    return;
  }

  UIViewController* baseViewController = IsUseSceneViewControllerEnabled()
                                             ? _viewController
                                             : self.activeViewController;
  _geminiWebModalCoordinator = [[GeminiWebModalCoordinator alloc]
      initWithBaseViewController:baseViewController
                         browser:_regularBrowser.get()
                             URL:URL];
  _geminiWebModalCoordinator.delegate = self;
  [_geminiWebModalCoordinator start];
}

- (void)showGeminiContextualCueSettingsModal {
  if (_geminiContextualCueSettingsCoordinator) {
    return;
  }

  UIViewController* baseViewController = IsUseSceneViewControllerEnabled()
                                             ? _viewController
                                             : self.activeViewController;
  _geminiContextualCueSettingsCoordinator =
      [[GeminiContextualCueSettingsCoordinator alloc]
          initWithBaseViewController:baseViewController
                             browser:_regularBrowser.get()];
  [_geminiContextualCueSettingsCoordinator start];
}

- (void)hideGeminiContextualCueSettingsModal {
  [_geminiContextualCueSettingsCoordinator stop];
  _geminiContextualCueSettingsCoordinator = nil;
}

#pragma mark - Helper methods for Gemini entry flow

// Called when the Gemini container coordinator is dismissed.
- (void)geminiContainerCoordinatorDidDismiss {
  [_geminiContainerCoordinator stop];
  _geminiContainerCoordinator = nil;
}

// Called when the Gemini entry flow coordinator finishes.
- (void)geminiEntryFlowDidFinishWithResult:(GeminiEntryFlowResult)result
                                completion:
                                    (GeminiEntryFlowCompletion)completion {
  GeminiStartupState* startupState = _geminiEntryFlowCoordinator.startupState;

  [self stopGeminiEntryFlowCoordinatorWithCompletion:nil];

  // Notify the caller first so they can handle their own UI.
  if (completion) {
    completion(result);
  }

  // Start the Gemini session on success.
  if (result == kGeminiEntryFlowResultSuccess) {
    [self startGeminiSessionWithStartupState:startupState];
  }
}

// Starts the Gemini session directly via the browser agent.
- (void)startGeminiSessionWithStartupState:(GeminiStartupState*)startupState {
  // Close any active assistant aim session.
  [self closeAssistant];

  UIViewController* baseViewController = IsUseSceneViewControllerEnabled()
                                             ? _viewController
                                             : self.activeViewController;
  if (IsIOSGeminiBottomSheetMigrationEnabled()) {
    if (!_geminiContainerCoordinator) {
      _geminiContainerCoordinator = [[GeminiContainerCoordinator alloc]
          initWithBaseViewController:baseViewController
                             browser:_regularBrowser.get()];
    }
    _geminiContainerCoordinator.startupState = startupState;
    [_geminiContainerCoordinator start];
    return;
  }

  GeminiBrowserAgent* geminiBrowserAgent =
      GeminiBrowserAgent::FromBrowser(_regularBrowser.get());
  if (!geminiBrowserAgent) {
    return;
  }

  geminiBrowserAgent->StartGeminiFlow(baseViewController, startupState);
}

// Stops `_geminiEntryFlowCoordinator` and runs `completion` once its UI is
// dismissed.
- (void)stopGeminiEntryFlowCoordinatorWithCompletion:
    (ProceduralBlock)completion {
  if (!_geminiEntryFlowCoordinator) {
    if (completion) {
      completion();
    }
    return;
  }
  GeminiEntryFlowCoordinator* coordinator = _geminiEntryFlowCoordinator;
  // Cleared first, as stopping the flow can call back into this class.
  _geminiEntryFlowCoordinator = nil;
  [coordinator stopWithCompletion:completion];
}

// Stops `_geminiLiveFirstRunCoordinator`.
- (void)stopGeminiLiveFirstRunCoordinator {
  GeminiFirstRunCoordinator* coordinator = _geminiLiveFirstRunCoordinator;
  _geminiLiveFirstRunCoordinator = nil;
  [coordinator stopWithCompletion:nil];
}

// Stops the existing first run coordinator (if any) and runs `startBlock`.
- (void)stopGeminiLiveFirstRunCoordinatorAndStartBlock:
    (ProceduralBlock)startBlock {
  if (_geminiLiveFirstRunCoordinator) {
    GeminiFirstRunCoordinator* coordinatorToStop =
        _geminiLiveFirstRunCoordinator;
    _geminiLiveFirstRunCoordinator = nil;
    [coordinatorToStop stopWithCompletion:startBlock];
  } else {
    startBlock();
  }
}

// Returns a completion block wrapper that resets
// `_geminiLiveFirstRunCoordinator` when executed.
- (void (^)(BOOL))geminiCompletionWrapperForCompletion:
    (void (^)(BOOL))completion {
  __weak SceneCoordinator* weakSelf = self;
  return ^(BOOL success) {
    if (completion) {
      completion(success);
    }
    SceneCoordinator* strongSelf = weakSelf;
    if (strongSelf) {
      strongSelf->_geminiLiveFirstRunCoordinator = nil;
    }
  };
}

// Starts the Gemini Live First Run Experience (FRE) coordinator.
- (void)
    startGeminiLiveFirstRunCoordinatorWithBaseViewController:
        (UIViewController*)baseViewController
                                                  completion:
                                                      (void (^)(BOOL success))
                                                          completion {
  gemini::EntryPoint entryPoint = gemini::EntryPoint::Unknown;
  GeminiBrowserAgent* geminiBrowserAgent =
      GeminiBrowserAgent::FromBrowser(_regularBrowser.get());
  if (geminiBrowserAgent) {
    entryPoint = geminiBrowserAgent->GetEntryPoint();
  }
  _geminiLiveFirstRunCoordinator = [[GeminiFirstRunCoordinator alloc]
      initWithBaseViewController:baseViewController
                         browser:_regularBrowser.get()
                  fromEntryPoint:entryPoint
                    firstRunType:GeminiFirstRunType::kLive
               completionHandler:completion];
  [_geminiLiveFirstRunCoordinator start];
}

// Stops `_geminiActorFirstRunCoordinator` and invokes `completion` once
// dismissed (or immediately if no coordinator is active).
- (void)stopGeminiActorFirstRunCoordinatorWithCompletion:
    (ProceduralBlock)completion {
  if (!_geminiActorFirstRunCoordinator) {
    if (completion) {
      completion();
    }
    return;
  }
  GeminiFirstRunCoordinator* coordinator = _geminiActorFirstRunCoordinator;
  _geminiActorFirstRunCoordinator = nil;
  [coordinator stopWithCompletion:completion];
}

// Starts the Gemini Actor First Run Experience (FRE) coordinator and invokes
// `completion` with whether the user has granted auto browsing. `completion`
// should NOT be `nil`.
- (void)startGeminiActorFirstRunCoordinatorWithCompletion:
    (void (^)(BOOL success))completion {
  CHECK(completion);
  UIViewController* baseViewController = IsUseSceneViewControllerEnabled()
                                             ? _viewController
                                             : self.activeViewController;
  if (baseViewController.presentedViewController) {
    completion(NO);
    return;
  }

  Browser* currentBrowser = self.currentBrowser;
  if (!currentBrowser || currentBrowser != _regularBrowser.get()) {
    completion(NO);
    return;
  }

  gemini::EntryPoint entryPoint = gemini::EntryPoint::Unknown;
  GeminiBrowserAgent* geminiBrowserAgent =
      GeminiBrowserAgent::FromBrowser(currentBrowser);
  if (geminiBrowserAgent) {
    entryPoint = geminiBrowserAgent->GetEntryPoint();
  }
  _geminiActorFirstRunCoordinator = [[GeminiFirstRunCoordinator alloc]
      initWithBaseViewController:baseViewController
                         browser:currentBrowser
                  fromEntryPoint:entryPoint
                    firstRunType:GeminiFirstRunType::kActor
               completionHandler:completion];
  [_geminiActorFirstRunCoordinator start];
}

@end
