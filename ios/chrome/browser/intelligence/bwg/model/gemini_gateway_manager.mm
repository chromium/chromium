// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_gateway_manager.h"

#import "base/memory/raw_ptr.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_browser_agent.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_camera_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_consent_provider_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_custom_ui_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_page_state_change_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_suggestion_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_picker_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_task_approval_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_view_state_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_feature_availability.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_picker_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/public/provider/chrome/browser/bwg/bwg_gateway_protocol.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"

@implementation GeminiGatewayManager

- (instancetype)initWithBrowser:(Browser*)browser
              viewStateDelegate:(id<GeminiViewStateDelegate>)viewStateDelegate {
  self = [super init];
  if (self) {
    _gateway = ios::provider::CreateGeminiGateway();
    if (_gateway && browser) {
      [self setUpHandlersWithBrowser:browser
                   viewStateDelegate:viewStateDelegate];
    }
  }
  return self;
}

- (void)setUpHandlersWithBrowser:(Browser*)browser
               viewStateDelegate:
                   (id<GeminiViewStateDelegate>)viewStateDelegate {
  CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
  WebStateList* webStateList = browser->GetWebStateList();
  ProfileIOS* profile = browser->GetProfile();

  _pageStateChangeHandler = [[GeminiPageStateChangeHandler alloc]
      initWithPrefService:profile->GetPrefs()];
  _gateway.pageStateChangeHandler = _pageStateChangeHandler;

  _sessionHandler = [[GeminiSessionHandler alloc]
      initWithWebStateList:webStateList
                   tracker:feature_engagement::TrackerFactory::GetForProfile(
                               profile)
               prefService:profile->GetPrefs()];

  if (viewStateDelegate) {
    _sessionHandler.geminiViewStateDelegate = viewStateDelegate;
  }

  _gateway.sessionHandler = _sessionHandler;

  _suggestionHandler =
      [[GeminiSuggestionHandler alloc] initWithWebStateList:webStateList];
  _gateway.suggestionHandler = _suggestionHandler;

  _consentProviderHandler = [[GeminiConsentProviderHandler alloc]
      initWithPrefService:profile->GetPrefs()];
  _gateway.consentProviderHandler = _consentProviderHandler;

  _customUIHandler = [[GeminiCustomUIHandler alloc] init];
  _gateway.customUIHandler = _customUIHandler;

  if (gemini::IsFeatureAvailable(gemini::Feature::kImageRemix, profile)) {
    _cameraHandler =
        [[GeminiCameraHandler alloc] initWithPrefService:profile->GetPrefs()];
    _gateway.cameraHandler = _cameraHandler;
  }

  if (IsGeminiMultiTabContextEnabled()) {
    _tabPickerHandler = [[GeminiTabPickerHandler alloc] init];
    _tabPickerHandler.tabPickerHandler =
        static_cast<id<TabPickerCommands>>(dispatcher);
    _tabPickerHandler.snackbarHandler =
        static_cast<id<SnackbarCommands>>(dispatcher);
    _gateway.tabPickerHandler = _tabPickerHandler;
  }

  if (IsGeminiActorEnabled()) {
    ActorBrowserAgent* actor_browser_agent =
        ActorBrowserAgent::FromBrowser(browser);
    GeminiService* gemini_service =
        GeminiServiceFactory::GetForProfile(profile);
    actor::EnterprisePolicyChecker* policy_checker =
        gemini_service ? gemini_service->GetActuationPolicyChecker() : nullptr;
    _taskApprovalHandler = [[GeminiTaskApprovalHandler alloc]
        initWithPrefService:profile->GetPrefs()
               webStateList:webStateList];
    _taskApprovalHandler.geminiHandler =
        static_cast<id<GeminiCommands>>(dispatcher);
    _sessionHandler.chatMessageHandler = _taskApprovalHandler;

    _actuationHandler = [[GeminiActuationHandler alloc]
         initWithActorService:actor::ActorServiceFactory::GetForProfile(profile)
                policyChecker:policy_checker
                  prefService:profile->GetPrefs()
                 webStateList:webStateList
        authenticationService:AuthenticationServiceFactory::GetForProfile(
                                  profile)
                    browserId:actor_browser_agent
                                  ? actor_browser_agent->browser_id()
                                  : SessionID::InvalidValue()
          taskApprovalHandler:_taskApprovalHandler];
    _gateway.actuationHandler = _actuationHandler;
  }
}

- (void)disconnect {
  [_consentProviderHandler disconnect];
  _consentProviderHandler = nil;
  _sessionHandler = nil;
  _pageStateChangeHandler = nil;
  _cameraHandler = nil;
  _tabPickerHandler.sharedTabsManager = nullptr;
  _tabPickerHandler = nil;
  [_actuationHandler disconnect];
  _actuationHandler = nil;
  [_taskApprovalHandler disconnect];
  _taskApprovalHandler = nil;
  _suggestionHandler = nil;
  _customUIHandler = nil;
  _gateway = nil;
}

@end
