// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_mediator.h"

#import <CoreLocation/CoreLocation.h>
#import <Foundation/Foundation.h>

#import <optional>
#import <vector>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "components/signin/public/identity_manager/primary_account_change_event.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/assistant/coordinator/assistant_container_commands.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_view_controller.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/geolocation/model/geolocation_manager.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_actor_task_data_source.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actor_task_store.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actor_task_store_manager.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actuation_header_source.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_header_manager.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_mediator_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_mediator_event_handler.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_snackbar_manager.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_session_metrics_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_configuration.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_gateway_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_page_context.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_shared_tabs_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_picker_handler.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_container_consumer.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/fake_page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/fake_page_context_wrapper_factory.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/zero_state_suggestions/ui/gemini_zero_state_consumer.h"
#import "ios/chrome/browser/intelligence/zero_state_suggestions/zero_state_suggestions_service.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/lens_overlay_state_notifier.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/public/provider/chrome/browser/bwg/bwg_gateway_protocol.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

@interface GeminiContainerMediator (Testing) <
    GeminiActorTaskStoreDelegate,
    GeminiActorTaskStoreManagerObserver,
    IdentityManagerObserving,
    IncognitoStateObserver>
- (void)cancelPageContextGeneration;
- (void)setActuationActive:(BOOL)actuationActive;
- (void)propagatePageContext:(GeminiPageContext*)pageContext;
@end

namespace {

// Task ID used for actuation lifecycle tests.
constexpr actor::ActorTaskId kTaskId = actor::ActorTaskId(1);

// Session and conversation IDs used in processing status tests.
NSString* const kTestSessionID = @"session_id";
NSString* const kTestConversationID = @"conversation_id";

// Mirrors `kAutoSubmitPageContextTimeout` in `gemini_container_mediator.mm`.
constexpr base::TimeDelta kAutoSubmitPageContextTimeout = base::Seconds(2);

// Prompt used in auto-submit presentation tests.
NSString* const kAutoSubmitPrompt = @"Explain this page";

}  // namespace

// Fake consumer for testing zero state updates.
@interface FakeGeminiContainerConsumer : NSObject <GeminiContainerConsumer>
@property(nonatomic, assign, getter=isZeroState) BOOL zeroState;
@property(nonatomic, assign) NSInteger zeroStateChangeCount;
@property(nonatomic, assign) ActuationWorklogDisplayMode worklogDisplayMode;
@property(nonatomic, assign, getter=isActuationActive) BOOL actuationActive;
@property(nonatomic, assign) CGFloat contentHeight;
@property(nonatomic, strong) UIViewController* geminiViewController;
@property(nonatomic, strong) GeminiHeaderConfigurations* headerConfigurations;
@property(nonatomic, assign) AssistantContainerDetent detent;
@property(nonatomic, assign) CGFloat actuationMinimizedDetentHeight;
@property(nonatomic, assign, readonly)
    BOOL hadHeaderConfigurationsOnMinimizedHeightRead;
@property(nonatomic, assign, readonly)
    BOOL wasActuationActiveOnMinimizedHeightRead;
@property(nonatomic, assign) BOOL hasPadding;
@end

@implementation FakeGeminiContainerConsumer
- (instancetype)init {
  self = [super init];
  if (self) {
    _hasPadding = YES;
  }
  return self;
}
- (void)setHeaderConfigurations:(GeminiHeaderConfigurations*)configurations
                         detent:(AssistantContainerDetent)detent {
  self.headerConfigurations = configurations;
  self.detent = detent;
}

- (void)updateZeroStateVisibility:(BOOL)visible {
  _zeroState = visible;
  _zeroStateChangeCount++;
}

- (void)setActuationActive:(BOOL)active {
  _actuationActive = active;
}

- (CGFloat)actuationMinimizedDetentHeight {
  _hadHeaderConfigurationsOnMinimizedHeightRead =
      (self.headerConfigurations != nil);
  _wasActuationActiveOnMinimizedHeightRead = self.actuationActive;
  return _actuationMinimizedDetentHeight;
}
@end

// Fake zero-state consumer recording whether suggestions are hidden (i.e. set
// to an empty array).
@interface FakeGeminiZeroStateConsumer : NSObject <GeminiZeroStateConsumer>
@property(nonatomic, assign, getter=isHidden) BOOL hidden;
@end

@implementation FakeGeminiZeroStateConsumer
- (void)setZeroStateSuggestions:(NSArray<ZeroStateSuggestion*>*)suggestions {
  _hidden = suggestions && suggestions.count == 0;
}
@end

// Fake delegate recording actuation task notifications and the consumer's
// actuation state at the time of each notification.
@interface FakeGeminiContainerMediatorDelegate
    : NSObject <GeminiContainerMediatorDelegate>
@property(nonatomic, weak) FakeGeminiContainerConsumer* consumer;
@property(nonatomic, readonly) BOOL taskStopped;
@property(nonatomic, weak, readonly) id<ActorTaskDataSource> startedDataSource;
@property(nonatomic, weak, readonly) id<ActorTaskActionHandler>
    startedActionHandler;
@property(nonatomic, readonly) BOOL actuationActiveOnStart;
@property(nonatomic, readonly) BOOL actuationActiveOnStop;
@property(nonatomic, readonly) NSInteger readyForPresentationCallCount;
@property(nonatomic, assign) BOOL deferDidPresentContainer;
@end

@implementation FakeGeminiContainerMediatorDelegate
- (void)geminiContainerMediatorReadyForPresentation:
    (GeminiContainerMediator*)mediator {
  _readyForPresentationCallCount++;
  if (!self.deferDidPresentContainer) {
    [mediator didPresentContainer];
  }
}

- (void)geminiContainerMediator:(GeminiContainerMediator*)mediator
    didStartActuationTaskWithDataSource:(id<ActorTaskDataSource>)dataSource
                          actionHandler:
                              (id<ActorTaskActionHandler>)actionHandler {
  _startedDataSource = dataSource;
  _startedActionHandler = actionHandler;
  _actuationActiveOnStart = _consumer.isActuationActive;
}

- (void)geminiContainerMediatorDidStopActuationTask:
    (GeminiContainerMediator*)mediator {
  _taskStopped = YES;
  _actuationActiveOnStop = _consumer.isActuationActive;
}
@end

// Fake command handler for testing `AssistantContainerCommands` methods that
// take `std::optional` arguments, which `NSInvocation` and `OCMock` cannot
// unbox.
@interface FakeAssistantContainerCommandsHandler
    : NSObject <AssistantContainerCommands>
@property(nonatomic, assign) std::optional<NSInteger> mediumDetentHeight;
@property(nonatomic, assign) NSInteger setMediumDetentHeightCallCount;
@property(nonatomic, assign) std::optional<AssistantContainerDetent>
    largestUndimmedDetent;
@property(nonatomic, assign) NSInteger setLargestUndimmedDetentCallCount;
@property(nonatomic, assign) std::optional<NSInteger> minimizedDetentHeight;
@property(nonatomic, assign) NSInteger setMinimizedDetentHeightCallCount;
@end

@implementation FakeAssistantContainerCommandsHandler

- (void)showAssistantContainerWithContent:(UIViewController*)viewController
                                 delegate:
                                     (id<AssistantContainerDelegate>)delegate {
}

- (void)dismissAssistantContainerAnimated:(BOOL)animated
                               completion:(ProceduralBlock)completion {
}

- (void)setAssistantContainerDetents:
    (std::vector<AssistantContainerDetent>)detents {
}

- (void)setAssistantContainerLargestUndimmedDetent:
    (AssistantContainerDetent)detent {
  self.largestUndimmedDetent = detent;
  self.setLargestUndimmedDetentCallCount++;
}

- (void)animateAssistantContainerToDetent:(AssistantContainerDetent)detent {
}

- (void)animateAssistantContainerToDetent:(AssistantContainerDetent)detent
                                 duration:(NSTimeInterval)duration
                                    curve:(UIViewAnimationCurve)curve {
}

- (void)setAssistantContainerMinimizedDetentHeight:(NSInteger)height {
  self.minimizedDetentHeight = height;
  self.setMinimizedDetentHeightCallCount++;
}

- (void)setAssistantContainerMediumDetentHeight:
    (std::optional<NSInteger>)height {
  self.mediumDetentHeight = height;
  self.setMediumDetentHeightCallCount++;
}

- (void)setAssistantContainerMediumDetentPercentage:(NSInteger)percentage {
}

- (void)setAssistantContainerGrabberHidden:(BOOL)hidden
                                  animated:(BOOL)animated {
}

@end

namespace ios::provider {
GeminiConfiguration* GetLastFloatyViewControllerConfiguration();
std::optional<gemini::EntryPoint> GetLastUpdatePromptActionEntryPoint();
std::optional<gemini::InputType> GetLastUpdatePromptActionInputType();
NSString* GetLastUpdatePromptActionPrompt();
BOOL GetLastUpdatePromptActionShouldAutoSubmit();
int GetUpdateActivePageContextCallCount();
UIImage* GetLastAttachedImage();
std::optional<bool> GetLastShouldShowSuggestionChips();
std::optional<bool> GetLastShouldShowInputPlate();
bool WasFocusInputPlateCalled();
std::optional<bool> GetLastShouldShowHeader();
std::optional<bool> GetLastBlockQuerySubmissionWhileLoading();
std::optional<bool> GetLastShowPageLoadingSnackbarOnOpeningInvocation();
bool WasShowAccountSnackbarCalled();
}  // namespace ios::provider

namespace {

// OS location authorization statuses considered authorized for Gemini.
constexpr CLAuthorizationStatus kAuthorizedStatuses[] = {
    kCLAuthorizationStatusAuthorizedWhenInUse,
    kCLAuthorizationStatusAuthorizedAlways,
};

// OS location authorization statuses considered unauthorized for Gemini.
constexpr CLAuthorizationStatus kUnauthorizedStatuses[] = {
    kCLAuthorizationStatusNotDetermined,
    kCLAuthorizationStatusDenied,
    kCLAuthorizationStatusRestricted,
};

// A test spy for tracking delegate callbacks from GeminiContainerMediator.
class FakeGeminiContainerMediatorEventHandler
    : public GeminiContainerMediatorEventHandler {
 public:
  void OnViewStateChanged(ios::provider::GeminiViewState view_state) override {
    last_view_state_changed_ = view_state;
  }
  void OnProcessingStatusChanged(
      ios::provider::GeminiClientMode processing_status,
      ios::provider::GeminiDormantReason dormant_reason) override {
    last_processing_status_changed_ = processing_status;
    last_dormant_reason_changed_ = dormant_reason;
  }
  void SetLastShownViewState(
      ios::provider::GeminiViewState view_state) override {
    last_shown_view_state_ = view_state;
  }
  void OnLiveButtonTapped() override { live_button_tapped_called_ = true; }
  void OnGeminiLiveUserDidBargeIn() override { barge_in_called_ = true; }
  void OnGeminiLiveUserDidPressStopButton() override {
    stop_button_pressed_called_ = true;
  }
  void OnModeChanged(ios::provider::GeminiViewMode mode) override {
    last_mode_changed_ = mode;
  }
  void OnGeminiUIDidAppear() override { ui_did_appear_called_ = true; }
  void ForceDismissFloaty() override { force_dismiss_floaty_called_ = true; }

  std::optional<ios::provider::GeminiViewState> last_view_state_changed_;
  std::optional<ios::provider::GeminiClientMode>
      last_processing_status_changed_;
  std::optional<ios::provider::GeminiDormantReason>
      last_dormant_reason_changed_;
  std::optional<ios::provider::GeminiViewState> last_shown_view_state_;
  bool live_button_tapped_called_ = false;
  bool barge_in_called_ = false;
  bool stop_button_pressed_called_ = false;
  std::optional<ios::provider::GeminiViewMode> last_mode_changed_;
  bool ui_did_appear_called_ = false;
  bool force_dismiss_floaty_called_ = false;
};

// A test spy for `GeminiSharedTabsManager`.
class FakeGeminiSharedTabsManager : public GeminiSharedTabsManager {
 public:
  NSArray<GeminiPageContext*>* GetInactiveSharedTabs() const override {
    return inactive_shared_tabs_;
  }
  void SaveActivePageContextToSharedTabs(
      GeminiPageContext* active_page_context) override {
    last_saved_active_page_context_ = active_page_context;
    save_active_page_context_call_count_++;
  }
  void UpdateSharedTabsForActiveWebState(
      web::WebState* active_web_state) override {
    last_updated_active_web_state_ = active_web_state;
    update_shared_tabs_for_active_web_state_call_count_++;
  }
  void DetachTabWithID(NSString* tab_id) override {
    last_detached_tab_id_ = tab_id;
  }
  void UpdateLocalTabAttachmentState(
      NSString* tab_id,
      ios::provider::GeminiPageContextAttachmentState new_state) override {
    last_local_attachment_tab_id_ = tab_id;
    last_local_attachment_state_ = new_state;
  }
  NSUInteger SharedTabsCount() const override { return shared_tabs_count_; }
  void OnTabPickerSelectionChanged(
      std::set<web::WebStateID> selected_tabs) override {}
  std::set<web::WebStateID> GetSelectedTabsForTabPicker() const override {
    return {};
  }

  NSArray<GeminiPageContext*>* inactive_shared_tabs_ = @[];
  GeminiPageContext* last_saved_active_page_context_ = nil;
  int save_active_page_context_call_count_ = 0;
  raw_ptr<web::WebState> last_updated_active_web_state_ = nullptr;
  int update_shared_tabs_for_active_web_state_call_count_ = 0;
  NSString* last_detached_tab_id_ = nil;
  NSString* last_local_attachment_tab_id_ = nil;
  std::optional<ios::provider::GeminiPageContextAttachmentState>
      last_local_attachment_state_;
  NSUInteger shared_tabs_count_ = 0;
};

class GeminiContainerMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<feature_engagement::test::MockTracker>));
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    profile_ = std::move(builder).Build();

    gemini::test::SetUpEligibleAccount(profile_.get());

    scene_state_ = [[SceneState alloc] init];
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    mock_settings_handler_ = OCMProtocolMock(@protocol(SettingsCommands));
    [dispatcher startDispatchingToTarget:mock_settings_handler_
                             forProtocol:@protocol(SettingsCommands)];
    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    [dispatcher startDispatchingToTarget:mock_gemini_handler_
                             forProtocol:@protocol(GeminiCommands)];
    mock_container_handler_ =
        OCMProtocolMock(@protocol(AssistantContainerCommands));
    mock_fullscreen_handler_ = OCMProtocolMock(@protocol(FullscreenCommands));
    mock_snackbar_handler_ = OCMProtocolMock(@protocol(SnackbarCommands));

    startup_state_ = [[GeminiStartupState alloc]
        initWithEntryPoint:gemini::EntryPoint::OverflowMenu];

    session_metrics_manager_ = [[GeminiSessionMetricsManager alloc] init];

    mediator_ = [[GeminiContainerMediator alloc]
              initWithBrowser:browser_.get()
                 actorService:nullptr
        authenticationService:AuthenticationServiceFactory::GetForProfile(
                                  profile_.get())
                 eventHandler:&delegate_
            sharedTabsManager:&shared_tabs_manager_
        sessionMetricsManager:session_metrics_manager_];
    mediator_.containerHandler = mock_container_handler_;
    mediator_.fullscreenHandler = mock_fullscreen_handler_;
    mediator_.geminiHandler = mock_gemini_handler_;
    mediator_.snackbarHandler = mock_snackbar_handler_;

    mock_geolocation_manager_ = OCMClassMock([GeolocationManager class]);
    CLAuthorizationStatus* status_ptr = &location_authorization_status_;
    OCMStub([mock_geolocation_manager_ authorizationStatus])
        .andDo(^(NSInvocation* invocation) {
          CLAuthorizationStatus status = *status_ptr;
          [invocation setReturnValue:&status];
        });
    GeolocationManager* mock_geolocation_manager = mock_geolocation_manager_;
    geolocation_manager_swizzler_.emplace(
        [GeolocationManager class], @selector(sharedInstance),
        ^GeolocationManager*(id) {
          return mock_geolocation_manager;
        },
        /*class_method=*/YES);
  }

  void TearDown() override {
    geolocation_manager_swizzler_.reset();
    mock_geolocation_manager_ = nil;
    [mediator_ disconnect];
    scene_state_ = nil;
    PlatformTest::TearDown();
  }

  web::FakeWebState* AppendActiveWebState() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web::FakeWebState* web_state_ptr = web_state.get();
    web_state->SetBrowserState(profile_.get());
    web_state->SetCurrentURL(GURL("chrome://newtab/"));
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    NewTabPageTabHelper::CreateForWebState(web_state.get());
    GeminiTabHelper::CreateForWebState(web_state.get(),
                                       &fake_page_context_wrapper_factory_);
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate(true));
    return web_state_ptr;
  }

  // Configures `scoped_feature_list` with `kAssistantContainer` and
  // `kIOSGeminiBottomSheetMigration` using `focus_mode`.
  void EnableBottomSheetWithInputPlateFocusMode(
      base::test::ScopedFeatureList& scoped_feature_list,
      const char* focus_mode) {
    scoped_feature_list.InitWithFeaturesAndParameters(
        {{kAssistantContainer, {}},
         {kIOSGeminiBottomSheetMigration,
          {{kIOSGeminiBottomSheetMigrationInitialInputPlateFocusParam,
            focus_mode}}}},
        {});
  }

  // Returns an auto-submit startup state with a non-empty prompt.
  GeminiStartupState* CreateAutoSubmitStartupState() {
    GeminiStartupState* startup_state = [[GeminiStartupState alloc]
        initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
    startup_state.prepopulatedPrompt = kAutoSubmitPrompt;
    startup_state.shouldAutoSubmit = YES;
    return startup_state;
  }

  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  FakePageContextWrapperFactory fake_page_context_wrapper_factory_;
  SceneState* scene_state_;
  std::unique_ptr<TestBrowser> browser_;
  GeminiStartupState* startup_state_;
  FakeGeminiContainerMediatorEventHandler delegate_;
  FakeGeminiSharedTabsManager shared_tabs_manager_;
  GeminiSessionMetricsManager* session_metrics_manager_;
  GeminiContainerMediator* mediator_;
  CLAuthorizationStatus location_authorization_status_ =
      kCLAuthorizationStatusNotDetermined;
  GeolocationManager* mock_geolocation_manager_;
  std::optional<ScopedBlockSwizzler> geolocation_manager_swizzler_;
  id mock_settings_handler_;
  id mock_gemini_handler_;
  id mock_container_handler_;
  id mock_fullscreen_handler_;
  id mock_snackbar_handler_;
};

// Tests that createGeminiConfigurationForActiveWebState:pageContext: returns
// nil when no active web state exists.
TEST_F(GeminiContainerMediatorTest, TestCreateConfigurationNoActiveWebState) {
  EXPECT_EQ(nil,
            [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                      pageContext:nil]);
}

// Tests that createGeminiConfigurationForActiveWebState:pageContext: returns a
// valid configuration when an active web state is present.
TEST_F(GeminiContainerMediatorTest, TestCreateConfigurationActiveWebState) {
  AppendActiveWebState();

  GeminiConfiguration* config =
      [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                pageContext:nil];
  EXPECT_NE(nil, config);
  EXPECT_EQ(mediator_.gateway, config.gateway);
  EXPECT_FALSE(config.shouldAutoSubmit);
}

// Tests that createGeminiConfigurationForActiveWebState:pageContext: sets
// shouldAutoSubmit on configuration when requested by startup state.
TEST_F(GeminiContainerMediatorTest, TestCreateConfigurationWithAutoSubmit) {
  AppendActiveWebState();

  startup_state_.shouldAutoSubmit = YES;
  GeminiConfiguration* config =
      [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                pageContext:nil];
  EXPECT_NE(nil, config);
  EXPECT_TRUE(config.shouldAutoSubmit);
}

// Tests that createGeminiConfigurationForActiveWebState:pageContext: uses the
// given page context, with user preferences applied, instead of the partial
// page context of the active web state.
TEST_F(GeminiContainerMediatorTest, TestCreateConfigurationWithPageContext) {
  AppendActiveWebState();

  GeminiPageContext* page_context = [[GeminiPageContext alloc] init];
  page_context.geminiPageContextComputationState =
      ios::provider::GeminiPageContextComputationState::kSuccess;
  GeminiConfiguration* config =
      [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                pageContext:page_context];
  ASSERT_TRUE(config);
  EXPECT_EQ(page_context, config.pageContext);
  EXPECT_EQ(ios::provider::GeminiPageContextComputationState::kSuccess,
            config.pageContext.geminiPageContextComputationState);
  EXPECT_EQ(ios::provider::GeminiPageContextAttachmentState::kAttached,
            config.pageContext.geminiPageContextAttachmentState);
}

// Tests that kIPHiOSGeminiLiveIPHFeature and kIPHiOSGeminiLiveNewBadgeFeature
// are successfully triggered when creating configuration and dismissed when
// disconnect is called.
TEST_F(GeminiContainerMediatorTest, TestGeminiLiveIPHAndNewBadgeFET) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kGeminiLive, kPageActionMenu}, {});

  auto* mock_tracker = static_cast<feature_engagement::test::MockTracker*>(
      feature_engagement::TrackerFactory::GetForProfile(profile_.get()));

  EXPECT_CALL(*mock_tracker,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiLiveIPHFeature)))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*mock_tracker,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiLiveNewBadgeFeature)))
      .WillOnce(testing::Return(true));

  AppendActiveWebState();

  GeminiConfiguration* config =
      [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                pageContext:nil];
  EXPECT_TRUE(config.shouldShowGeminiLiveTooltip);
  EXPECT_TRUE(config.shouldShowGeminiLiveNewBadge);

  EXPECT_CALL(
      *mock_tracker,
      Dismissed(testing::Ref(feature_engagement::kIPHiOSGeminiLiveIPHFeature)))
      .Times(1);
  EXPECT_CALL(*mock_tracker,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiLiveNewBadgeFeature)))
      .Times(1);

  [mediator_ disconnect];
}

// Tests that IPH features are not shown when kGeminiLive feature is disabled.
TEST_F(GeminiContainerMediatorTest,
       TestGeminiLiveIPHAndNewBadgeFETNotTriggered) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({}, {kGeminiLive});

  auto* mock_tracker = static_cast<feature_engagement::test::MockTracker*>(
      feature_engagement::TrackerFactory::GetForProfile(profile_.get()));

  EXPECT_CALL(*mock_tracker,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiLiveIPHFeature)))
      .Times(0);
  EXPECT_CALL(*mock_tracker,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiLiveNewBadgeFeature)))
      .Times(0);

  AppendActiveWebState();

  GeminiConfiguration* config =
      [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                pageContext:nil];
  EXPECT_FALSE(config.shouldShowGeminiLiveTooltip);
  EXPECT_FALSE(config.shouldShowGeminiLiveNewBadge);

  EXPECT_CALL(
      *mock_tracker,
      Dismissed(testing::Ref(feature_engagement::kIPHiOSGeminiLiveIPHFeature)))
      .Times(0);
  EXPECT_CALL(*mock_tracker,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiLiveNewBadgeFeature)))
      .Times(0);

  [mediator_ disconnect];
}

// Test that Live IPH and New badge are not triggered when
// `kGeminiLiveDisableIPHParam` is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestGeminiLiveIPHAndNewBadgeDisabledByFlag) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kGeminiLive, {{kGeminiLiveDisableIPHParam, "true"}}},
       {kPageActionMenu, {}}},
      {});

  auto* mock_tracker = static_cast<feature_engagement::test::MockTracker*>(
      feature_engagement::TrackerFactory::GetForProfile(profile_.get()));

  EXPECT_CALL(*mock_tracker,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiLiveIPHFeature)))
      .Times(0);
  EXPECT_CALL(*mock_tracker,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiLiveNewBadgeFeature)))
      .Times(0);

  AppendActiveWebState();

  GeminiConfiguration* config =
      [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                pageContext:nil];
  EXPECT_FALSE(config.shouldShowGeminiLiveTooltip);
  EXPECT_FALSE(config.shouldShowGeminiLiveNewBadge);

  [mediator_ disconnect];
}

// Tests that suggestion chips are hidden when coming from
// AppSwitcherAISummarization.
TEST_F(GeminiContainerMediatorTest,
       TestShouldShowSuggestionChipsForAppSwitcherAISummarization) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAppSwitcherAISummarization, kPageActionMenu}, {});

  AppendActiveWebState();

  GeminiStartupState* app_switcher_startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::AppSwitcherAISummarization];

  GeminiConfiguration* config = [mediator_
      createGeminiConfigurationForActiveWebState:app_switcher_startup_state
                                     pageContext:nil];
  EXPECT_FALSE(config.shouldShowSuggestionChips);
}

// Tests that shouldShowSuggestionChipsForEntryPoint returns false for
// AppSwitcherAISummarization.
TEST_F(GeminiContainerMediatorTest,
       TestShouldShowSuggestionChipsForEntryPointAppSwitcher) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAppSwitcherAISummarization, kPageActionMenu}, {});

  AppendActiveWebState();

  EXPECT_FALSE([mediator_ shouldShowSuggestionChipsForEntryPoint:
                              gemini::EntryPoint::AppSwitcherAISummarization]);
  EXPECT_TRUE([mediator_
      shouldShowSuggestionChipsForEntryPoint:gemini::EntryPoint::OverflowMenu]);
}

// Tests that the mediator correctly notifies the delegate when the view state
// switches to expanded.
TEST_F(GeminiContainerMediatorTest, TestDidSwitchToViewStateExpanded) {
  [mediator_ didSwitchToViewState:ios::provider::GeminiViewState::kExpanded];
  EXPECT_THAT(delegate_.last_view_state_changed_,
              testing::Optional(ios::provider::GeminiViewState::kExpanded));
  EXPECT_THAT(delegate_.last_shown_view_state_,
              testing::Optional(ios::provider::GeminiViewState::kExpanded));
}

// Tests that the mediator correctly updates the last shown view state when
// switching to collapsed.
TEST_F(GeminiContainerMediatorTest, TestDidSwitchToViewStateCollapsed) {
  [mediator_ didSwitchToViewState:ios::provider::GeminiViewState::kCollapsed];
  EXPECT_THAT(delegate_.last_view_state_changed_,
              testing::Optional(ios::provider::GeminiViewState::kCollapsed));
  EXPECT_THAT(delegate_.last_shown_view_state_,
              testing::Optional(ios::provider::GeminiViewState::kCollapsed));
}

// Tests that the mediator correctly notifies the delegate when processing
// status changes in live mode.
TEST_F(GeminiContainerMediatorTest, TestDidUpdateProcessingStatusInLiveMode) {
  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kLive];
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kListening
                      sessionID:@"session_id"
                 conversationID:@"conversation_id"];
  EXPECT_THAT(delegate_.last_processing_status_changed_,
              testing::Optional(ios::provider::GeminiClientMode::kListening));
  EXPECT_THAT(delegate_.last_dormant_reason_changed_,
              testing::Optional(ios::provider::GeminiDormantReason::kUnknown));
}

// Tests that the mediator correctly notifies the delegate when processing
// status changes with a dormant reason.
TEST_F(GeminiContainerMediatorTest,
       TestDidUpdateProcessingStatusWithDormantReason) {
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kDormant
                  dormantReason:ios::provider::GeminiDormantReason::kUserStop
                          error:nil
                      errorCode:ios::provider::GeminiErrorCode::kNone
                      sessionID:@"session_id"
                 conversationID:@"conversation_id"];
  EXPECT_THAT(delegate_.last_processing_status_changed_,
              testing::Optional(ios::provider::GeminiClientMode::kDormant));
  EXPECT_THAT(delegate_.last_dormant_reason_changed_,
              testing::Optional(ios::provider::GeminiDormantReason::kUserStop));
}

// Tests that an immediate `kDormant` status in Live mode is forwarded to the
// event handler even if `kDormant` was the last status before switching modes.
TEST_F(GeminiContainerMediatorTest,
       TestDidUpdateProcessingStatusDormantForwardedAfterModeSwitchToLive) {
  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kFloaty];
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kDormant
                  dormantReason:ios::provider::GeminiDormantReason::kUnknown
                          error:nil
                      errorCode:ios::provider::GeminiErrorCode::kNone
                      sessionID:kTestSessionID
                 conversationID:kTestConversationID];

  delegate_.last_processing_status_changed_.reset();
  delegate_.last_dormant_reason_changed_.reset();

  // Switch to Live mode and immediately receive `kDormant` (e.g., Live startup
  // failure before reaching `kListening`).
  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kLive];
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kDormant
                  dormantReason:ios::provider::GeminiDormantReason::kServerPause
                          error:nil
                      errorCode:ios::provider::GeminiErrorCode::kNone
                      sessionID:kTestSessionID
                 conversationID:kTestConversationID];

  EXPECT_THAT(delegate_.last_processing_status_changed_,
              testing::Optional(ios::provider::GeminiClientMode::kDormant));
  EXPECT_THAT(
      delegate_.last_dormant_reason_changed_,
      testing::Optional(ios::provider::GeminiDormantReason::kServerPause));

  // A subsequent `kDormant` in the same mode is deduplicated and ignored.
  delegate_.last_processing_status_changed_.reset();
  delegate_.last_dormant_reason_changed_.reset();
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kDormant
                  dormantReason:ios::provider::GeminiDormantReason::kServerPause
                          error:nil
                      errorCode:ios::provider::GeminiErrorCode::kNone
                      sessionID:kTestSessionID
                 conversationID:kTestConversationID];
  EXPECT_FALSE(delegate_.last_processing_status_changed_.has_value());
  EXPECT_FALSE(delegate_.last_dormant_reason_changed_.has_value());
}

// Tests that the mediator handles a null delegate gracefully without crashing.
TEST_F(GeminiContainerMediatorTest, TestNullDelegate) {
  GeminiContainerMediator* null_delegate_mediator =
      [[GeminiContainerMediator alloc]
                initWithBrowser:browser_.get()
                   actorService:nullptr
          authenticationService:AuthenticationServiceFactory::GetForProfile(
                                    profile_.get())
                   eventHandler:nullptr
              sharedTabsManager:nullptr
          sessionMetricsManager:session_metrics_manager_];

  // Verify that calling delegate methods does not crash when delegate is null.
  [null_delegate_mediator
      didSwitchToViewState:ios::provider::GeminiViewState::kExpanded];

  SUCCEED();
}

// Tests that the mediator stops forwarding events after disconnect.
TEST_F(GeminiContainerMediatorTest, TestDisconnectDelegate) {
  [mediator_ disconnect];

  [mediator_ didSwitchToViewState:ios::provider::GeminiViewState::kExpanded];
  EXPECT_FALSE(delegate_.last_view_state_changed_.has_value());
  EXPECT_FALSE(delegate_.last_shown_view_state_.has_value());

  [mediator_ geminiLiveUserDidBargeIn];
  EXPECT_FALSE(delegate_.barge_in_called_);
}

// Tests that `disconnect` records session dismissal metrics when the bottom
// sheet migration is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestDisconnectRecordsSessionDismissMetrics) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  AppendActiveWebState();
  [mediator_ didPresentContainer];

  // Switch active web state once during the session.
  auto web_state2 = std::make_unique<web::FakeWebState>();
  web_state2->SetBrowserState(profile_.get());
  GeminiTabHelper::CreateForWebState(web_state2.get());
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state2),
      WebStateList::InsertionParams::Automatic().Activate(true));

  [mediator_ disconnect];

  histogram_tester.ExpectUniqueSample(kSessionTabSwitchCountHistogram, 1, 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "MobileGeminiFloatyExpandedToDismissed"));
}

// Tests that the mediator correctly notifies the delegate when the user barges
// in.
TEST_F(GeminiContainerMediatorTest, TestGeminiLiveUserDidBargeIn) {
  [mediator_ geminiLiveUserDidBargeIn];
  EXPECT_TRUE(delegate_.barge_in_called_);
}

// Tests that the mediator correctly forwards live button taps.
TEST_F(GeminiContainerMediatorTest, TestLiveButtonTapped) {
  [mediator_ geminiLiveUserDidTapLiveButton];
  EXPECT_TRUE(delegate_.live_button_tapped_called_);
}

// Tests that the mediator correctly forwards geminiUIDidAppear calls.
TEST_F(GeminiContainerMediatorTest, TestGeminiUIDidAppear) {
  [mediator_ geminiUIDidAppear];
  EXPECT_TRUE(delegate_.ui_did_appear_called_);
}

// Tests that the mediator correctly forwards didSwitchToMode calls.
TEST_F(GeminiContainerMediatorTest, TestDidSwitchToMode) {
  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kLive];
  EXPECT_THAT(delegate_.last_mode_changed_,
              testing::Optional(ios::provider::GeminiViewMode::kLive));
}

// Tests that the mediator correctly forwards geminiLiveUserDidPressStopButton
// calls.
TEST_F(GeminiContainerMediatorTest, TestGeminiLiveUserDidPressStopButton) {
  [mediator_ geminiLiveUserDidPressStopButton];
  EXPECT_TRUE(delegate_.stop_button_pressed_called_);
}

// Tests that `connect` configures initial UI state, updates shared tabs for the
// active web state, sets the Gemini view controller on the consumer, notifies
// `containerHandler`, and requests active page context generation.
TEST_F(GeminiContainerMediatorTest, TestConnectTriggersInitialUIState) {
  @autoreleasepool {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

    web::FakeWebState* active_web_state = AppendActiveWebState();

    FakeGeminiContainerConsumer* consumer =
        [[FakeGeminiContainerConsumer alloc] init];
    mediator_.consumer = consumer;

    OCMExpect([mock_container_handler_
        animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
    OCMExpect([mock_container_handler_ setAssistantContainerGrabberHidden:NO
                                                                 animated:YES]);

    id mediator_mock = OCMPartialMock(mediator_);
    OCMExpect([mediator_mock requestActivePageContextGeneration]);

    ios::provider::ResetGemini();
    [mediator_mock didPresentContainer];

    EXPECT_EQ(1, shared_tabs_manager_
                     .update_shared_tabs_for_active_web_state_call_count_);
    EXPECT_EQ(active_web_state,
              shared_tabs_manager_.last_updated_active_web_state_);
    EXPECT_NE(nil, consumer.geminiViewController);
    EXPECT_TRUE(consumer.isZeroState);
    EXPECT_EQ(1, consumer.zeroStateChangeCount);
    EXPECT_FALSE(ios::provider::WasFocusInputPlateCalled());
    EXPECT_OCMOCK_VERIFY(mock_container_handler_);
    EXPECT_OCMOCK_VERIFY(mediator_mock);
    [mediator_mock stopMocking];
  }
}

// Test that `connect` configures the initial UI state with zero state hidden
// when a conversation ID is stored in prefs.
TEST_F(GeminiContainerMediatorTest,
       TestConnectTriggersInitialUIStateWithConversation) {
  @autoreleasepool {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

    AppendActiveWebState();

    gemini::CreateOrUpdateConversationIdPrefs(
        "conversation_123", "https://example.com", profile_->GetPrefs());

    FakeGeminiContainerConsumer* consumer =
        [[FakeGeminiContainerConsumer alloc] init];
    consumer.zeroState = YES;
    mediator_.consumer = consumer;

    OCMExpect([mock_container_handler_
        animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
    OCMExpect([mock_container_handler_ setAssistantContainerGrabberHidden:NO
                                                                 animated:YES]);

    id mediator_mock = OCMPartialMock(mediator_);
    OCMExpect([mediator_mock requestActivePageContextGeneration]);

    ios::provider::ResetGemini();
    [mediator_mock didPresentContainer];

    EXPECT_NE(nil, consumer.geminiViewController);
    EXPECT_FALSE(consumer.isZeroState);
    EXPECT_EQ(1, consumer.zeroStateChangeCount);
    EXPECT_FALSE(ios::provider::WasFocusInputPlateCalled());
    EXPECT_OCMOCK_VERIFY(mock_container_handler_);
    EXPECT_OCMOCK_VERIFY(mediator_mock);
    [mediator_mock stopMocking];
  }
}

// Tests that `FocusInputPlate()` is called in zero state when the `always` arm
// is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestInitialInvocationFocusesInputPlateWhenAlways) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusAlways);

  AppendActiveWebState();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  mediator_.startupState = startup_state_;

  ios::provider::ResetGemini();
  [mediator_ didPresentContainer];

  EXPECT_TRUE(consumer.isZeroState);
  EXPECT_TRUE(ios::provider::WasFocusInputPlateCalled());
}

// Tests that `FocusInputPlate()` is called with an existing conversation ID
// when the `always` arm is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestInitialInvocationWithConversationFocusesInputPlateWhenAlways) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusAlways);

  AppendActiveWebState();
  gemini::CreateOrUpdateConversationIdPrefs(
      "conversation_123", "https://example.com", profile_->GetPrefs());

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  consumer.zeroState = YES;
  mediator_.consumer = consumer;
  mediator_.startupState = startup_state_;

  ios::provider::ResetGemini();
  [mediator_ didPresentContainer];

  EXPECT_FALSE(consumer.isZeroState);
  EXPECT_TRUE(ios::provider::WasFocusInputPlateCalled());
}

// Tests that `FocusInputPlate()` is not called in zero state when the
// `with_conversation` arm is enabled.
TEST_F(
    GeminiContainerMediatorTest,
    TestInitialInvocationZeroStateDoesNotFocusInputPlateWithConversationArm) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusWithConversation);

  AppendActiveWebState();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  mediator_.startupState = startup_state_;

  ios::provider::ResetGemini();
  [mediator_ didPresentContainer];

  EXPECT_TRUE(consumer.isZeroState);
  EXPECT_FALSE(ios::provider::WasFocusInputPlateCalled());
}

// Tests that `FocusInputPlate()` is called with an existing conversation ID
// when the `with_conversation` arm is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestInitialInvocationWithConversationFocusesInputPlate) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusWithConversation);

  AppendActiveWebState();
  gemini::CreateOrUpdateConversationIdPrefs(
      "conversation_123", "https://example.com", profile_->GetPrefs());

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  consumer.zeroState = YES;
  mediator_.consumer = consumer;
  mediator_.startupState = startup_state_;

  ios::provider::ResetGemini();
  [mediator_ didPresentContainer];

  EXPECT_FALSE(consumer.isZeroState);
  EXPECT_TRUE(ios::provider::WasFocusInputPlateCalled());
}

// Tests that auto-submit invocations do not call `FocusInputPlate()` even when
// the `always` arm is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestAutoSubmitDoesNotFocusInputPlateWhenAlways) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusAlways);

  AppendActiveWebState();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  mediator_.startupState = CreateAutoSubmitStartupState();

  ios::provider::ResetGemini();
  [mediator_ didPresentContainer];

  EXPECT_FALSE(ios::provider::WasFocusInputPlateCalled());
}

// Tests that auto-submit invocations with an existing conversation ID do not
// call `FocusInputPlate()` when the `with_conversation` arm is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestAutoSubmitWithConversationDoesNotFocusInputPlate) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusWithConversation);

  AppendActiveWebState();
  gemini::CreateOrUpdateConversationIdPrefs(
      "conversation_123", "https://example.com", profile_->GetPrefs());

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  mediator_.startupState = CreateAutoSubmitStartupState();

  ios::provider::ResetGemini();
  [mediator_ didPresentContainer];

  EXPECT_FALSE(ios::provider::WasFocusInputPlateCalled());
}

// Tests that `FocusInputPlate()` is called in zero state when the
// `zero_state_only` arm is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestInitialInvocationZeroStateFocusesInputPlateWhenZeroStateOnly) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusZeroStateOnly);

  AppendActiveWebState();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  mediator_.startupState = startup_state_;

  ios::provider::ResetGemini();
  [mediator_ didPresentContainer];

  EXPECT_TRUE(consumer.isZeroState);
  EXPECT_TRUE(ios::provider::WasFocusInputPlateCalled());
}

// Tests that `FocusInputPlate()` is not called with an existing conversation ID
// when the `zero_state_only` arm is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestInitialInvocationWithConversationDoesNotFocusWhenZeroStateOnly) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusZeroStateOnly);

  AppendActiveWebState();
  gemini::CreateOrUpdateConversationIdPrefs(
      "conversation_123", "https://example.com", profile_->GetPrefs());

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  consumer.zeroState = YES;
  mediator_.consumer = consumer;
  mediator_.startupState = startup_state_;

  ios::provider::ResetGemini();
  [mediator_ didPresentContainer];

  EXPECT_FALSE(consumer.isZeroState);
  EXPECT_FALSE(ios::provider::WasFocusInputPlateCalled());
}

// Tests that auto-submit invocations do not call `FocusInputPlate()` even in
// zero state when the `zero_state_only` arm is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestAutoSubmitDoesNotFocusInputPlateWhenZeroStateOnly) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableBottomSheetWithInputPlateFocusMode(
      scoped_feature_list,
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusZeroStateOnly);

  AppendActiveWebState();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  mediator_.startupState = CreateAutoSubmitStartupState();

  ios::provider::ResetGemini();
  [mediator_ didPresentContainer];

  EXPECT_FALSE(ios::provider::WasFocusInputPlateCalled());
}

// Tests that blockQuerySubmissionWhileLoading and
// showPageLoadingSnackbarOnOpeningInvocation are YES when
// kAppSwitcherAISummarization is enabled and entry point is
// AppSwitcherAISummarization.
TEST_F(GeminiContainerMediatorTest,
       TestLoadingConfigurationEnabledForAppSwitcher) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAppSwitcherAISummarization, kPageActionMenu}, {});
  base::HistogramTester histogram_tester;

  AppendActiveWebState();

  GeminiStartupState* app_switcher_startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::AppSwitcherAISummarization];

  GeminiConfiguration* config = [mediator_
      createGeminiConfigurationForActiveWebState:app_switcher_startup_state
                                     pageContext:nil];
  EXPECT_TRUE(config.blockQuerySubmissionWhileLoading);
  EXPECT_TRUE(config.showPageLoadingSnackbarOnOpeningInvocation);
  histogram_tester.ExpectUniqueSample(
      kBlockQuerySubmissionWhileLoadingHistogram, true, 1);
  histogram_tester.ExpectUniqueSample(
      kShowPageLoadingSnackbarOnOpeningInvocationHistogram, true, 1);
}

// Tests that blockQuerySubmissionWhileLoading and
// showPageLoadingSnackbarOnOpeningInvocation are NO when
// kAppSwitcherAISummarization is enabled but entry point is not
// AppSwitcherAISummarization.
TEST_F(GeminiContainerMediatorTest,
       TestLoadingConfigurationDisabledForOtherEntryPoints) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAppSwitcherAISummarization, kPageActionMenu}, {});
  base::HistogramTester histogram_tester;

  AppendActiveWebState();

  GeminiStartupState* overflow_startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::OverflowMenu];

  GeminiConfiguration* config = [mediator_
      createGeminiConfigurationForActiveWebState:overflow_startup_state
                                     pageContext:nil];
  EXPECT_FALSE(config.blockQuerySubmissionWhileLoading);
  EXPECT_FALSE(config.showPageLoadingSnackbarOnOpeningInvocation);
  histogram_tester.ExpectUniqueSample(
      kBlockQuerySubmissionWhileLoadingHistogram, false, 1);
  histogram_tester.ExpectUniqueSample(
      kShowPageLoadingSnackbarOnOpeningInvocationHistogram, false, 1);
}

// Tests that shouldBlockQuerySubmissionWhileLoadingForEntryPoint returns true
// for AppSwitcherAISummarization when feature is enabled and false otherwise.
TEST_F(GeminiContainerMediatorTest,
       TestShouldBlockQuerySubmissionWhileLoadingForEntryPoint) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAppSwitcherAISummarization, kPageActionMenu}, {});

  EXPECT_TRUE([mediator_ shouldBlockQuerySubmissionWhileLoadingForEntryPoint:
                             gemini::EntryPoint::AppSwitcherAISummarization]);
  EXPECT_FALSE([mediator_ shouldBlockQuerySubmissionWhileLoadingForEntryPoint:
                              gemini::EntryPoint::OverflowMenu]);
}

// Tests that shouldShowPageLoadingSnackbarOnOpeningInvocationForEntryPoint
// returns true for AppSwitcherAISummarization when feature is enabled and false
// otherwise.
TEST_F(GeminiContainerMediatorTest,
       TestShouldShowPageLoadingSnackbarOnOpeningInvocationForEntryPoint) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAppSwitcherAISummarization, kPageActionMenu}, {});

  EXPECT_TRUE(
      [mediator_ shouldShowPageLoadingSnackbarOnOpeningInvocationForEntryPoint:
                     gemini::EntryPoint::AppSwitcherAISummarization]);
  EXPECT_FALSE(
      [mediator_ shouldShowPageLoadingSnackbarOnOpeningInvocationForEntryPoint:
                     gemini::EntryPoint::OverflowMenu]);
}

// Tests that changing detent to minimized when container is in zero state
// dismisses the Gemini flow, while changing detent otherwise does not.
TEST_F(GeminiContainerMediatorTest, TestDidChangeDetentDismissesInZeroState) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  AppendActiveWebState();
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  [mediator_ didPresentContainer];

  OCMExpect([mock_gemini_handler_ dismissGeminiFlowWithCompletion:nil]);
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);

  // When there is an active conversation, changing detent to minimized should
  // not dismiss.
  [mediator_ didUpdateProcessingStatus:ios::provider::GeminiClientMode::
                                           kPreviousConversationLoading
                             sessionID:@"session"
                        conversationID:@"conv"];
  [[mock_gemini_handler_ reject] dismissGeminiFlowWithCompletion:nil];
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that accessibility escape request dismisses the Gemini flow.
TEST_F(GeminiContainerMediatorTest, TestAssistantContainerDidRequestDismissal) {
  OCMExpect([mock_gemini_handler_ dismissGeminiFlowWithCompletion:nil]);
  [mediator_ assistantContainerDidRequestDismissal:nil];
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that when detent size is updated during a transition out of zero state
// (e.g., switching to Live view mode) and the container delegate notifies of
// the detent change, the Gemini flow is not dismissed.
TEST_F(GeminiContainerMediatorTest,
       TestDidChangeDetentWhenSwitchingOutOfZeroStateDoesNotDismiss) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  AppendActiveWebState();
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  [mediator_ didPresentContainer];

  OCMStub([mock_container_handler_ animateAssistantContainerToDetent:
                                       AssistantContainerDetent::kMinimized])
      .andDo(^(NSInvocation* invocation) {
        [mediator_ assistantContainer:nil
                      didChangeDetent:AssistantContainerDetent::kMinimized];
      });

  __block BOOL dismissed = NO;
  OCMStub([mock_gemini_handler_ dismissGeminiFlowWithCompletion:nil])
      .andDo(^(NSInvocation* invocation) {
        dismissed = YES;
      });

  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kLive];
  EXPECT_FALSE(dismissed);
}

// Tests that changing detent updates the consumer's hasPadding property.
TEST_F(GeminiContainerMediatorTest,
       TestDidChangeDetentUpdatesConsumerHasPadding) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  AppendActiveWebState();
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  [mediator_ didPresentContainer];

  EXPECT_TRUE(consumer.hasPadding);

  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_FALSE(consumer.hasPadding);

  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMedium];
  EXPECT_TRUE(consumer.hasPadding);
}

// Tests that container detent changes outside of actuation leave the
// consumer's worklog display mode untouched, since the worklog is hidden.
TEST_F(GeminiContainerMediatorTest,
       TestDidChangeDetentIgnoresWorklogDisplayModeOutsideActuation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  AppendActiveWebState();
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  [mediator_ didPresentContainer];
  // Seed a non-default value so an unexpected update is detectable.
  consumer.worklogDisplayMode = ActuationWorklogDisplayModeExpanded;

  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_EQ(ActuationWorklogDisplayModeExpanded, consumer.worklogDisplayMode);

  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMedium];
  EXPECT_EQ(ActuationWorklogDisplayModeExpanded, consumer.worklogDisplayMode);

  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kLarge];
  EXPECT_EQ(ActuationWorklogDisplayModeExpanded, consumer.worklogDisplayMode);
}

// Tests that while actuating, the minimized detent shows only the header, the
// medium detent shows the compact worklog and the large detent shows the
// header above the conversation.
TEST_F(GeminiContainerMediatorTest,
       TestDidChangeDetentUpdatesWorklogDisplayModeWhileActuating) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  AppendActiveWebState();
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  [mediator_ didPresentContainer];

  [mediator_ setActuationActive:YES];
  EXPECT_EQ(ActuationWorklogDisplayModeCompact, consumer.worklogDisplayMode);

  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_EQ(ActuationWorklogDisplayModeMinimized, consumer.worklogDisplayMode);

  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kLarge];
  EXPECT_EQ(ActuationWorklogDisplayModeExpanded, consumer.worklogDisplayMode);

  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMedium];
  EXPECT_EQ(ActuationWorklogDisplayModeCompact, consumer.worklogDisplayMode);
}

// Tests that didSelectSuggestion calls UpdatePromptAction with the input type
// from suggestion, the suggestion's query, and shouldAutoSubmit set to YES.
TEST_F(GeminiContainerMediatorTest,
       TestDidSelectSuggestionUpdatesPromptAction) {
  ios::provider::ResetGemini();
  mediator_.startupState = startup_state_;

  ZeroStateSuggestion* suggestion = [[ZeroStateSuggestion alloc] init];
  suggestion.query = @"What is this page about?";
  suggestion.type = gemini::InputType::kSummarize;

  [mediator_ geminiZeroStateViewController:nil didSelectSuggestion:suggestion];

  EXPECT_THAT(ios::provider::GetLastUpdatePromptActionInputType(),
              testing::Optional(gemini::InputType::kSummarize));
  EXPECT_NSEQ(@"What is this page about?",
              ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_TRUE(ios::provider::GetLastUpdatePromptActionShouldAutoSubmit());
}

// Tests that didSelectSuggestion calls UpdatePromptAction for a model-led
// suggestion.
TEST_F(GeminiContainerMediatorTest,
       TestDidSelectSuggestionUpdatesPromptActionModelLed) {
  ios::provider::ResetGemini();
  mediator_.startupState = startup_state_;

  ZeroStateSuggestion* suggestion = [[ZeroStateSuggestion alloc] init];
  suggestion.query = @"Summarize the main points";
  suggestion.type = gemini::InputType::kZeroStateModelSuggestion;

  [mediator_ geminiZeroStateViewController:nil didSelectSuggestion:suggestion];

  EXPECT_THAT(ios::provider::GetLastUpdatePromptActionInputType(),
              testing::Optional(gemini::InputType::kZeroStateModelSuggestion));
  EXPECT_NSEQ(@"Summarize the main points",
              ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_TRUE(ios::provider::GetLastUpdatePromptActionShouldAutoSubmit());
}

// Tests that didSelectSuggestion does not call UpdatePromptAction when the
// suggestion query is empty.
TEST_F(GeminiContainerMediatorTest, TestDidSelectSuggestionEmptyQuery) {
  ios::provider::ResetGemini();
  mediator_.startupState = startup_state_;

  ZeroStateSuggestion* suggestion = [[ZeroStateSuggestion alloc] init];
  suggestion.query = @"";
  suggestion.type = gemini::InputType::kSummarize;

  [mediator_ geminiZeroStateViewController:nil didSelectSuggestion:suggestion];

  EXPECT_EQ(std::nullopt, ios::provider::GetLastUpdatePromptActionInputType());
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_FALSE(ios::provider::GetLastUpdatePromptActionShouldAutoSubmit());
}

// Tests that didTapZeroStateCloseButton dismisses the Gemini flow.
TEST_F(GeminiContainerMediatorTest,
       TestDidTapZeroStateCloseButtonDismissesGeminiFlow) {
  OCMExpect([mock_gemini_handler_ dismissGeminiFlowWithCompletion:nil]);
  [mediator_ didTapZeroStateCloseButton];
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that `propagatePageContext:` queries `sharedTabsManager` and
// updates the active attached tab context.
TEST_F(GeminiContainerMediatorTest,
       TestPropagatePageContextQueriesSharedTabsManager) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kGeminiMultiTabContext, kPageActionMenu}, {});

  web::FakeWebState* web_state =
      static_cast<web::FakeWebState*>(AppendActiveWebState());
  web_state->WasShown();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");

  GeminiPageContext* shared_context = [[GeminiPageContext alloc] init];
  shared_tabs_manager_.inactive_shared_tabs_ = @[ shared_context ];
  GeminiPageContext* active_context = [[GeminiPageContext alloc] init];

  [mediator_ propagatePageContext:active_context];

  EXPECT_EQ(ios::provider::GeminiPageContextAttachmentState::kAttached,
            active_context.geminiPageContextAttachmentState);
  EXPECT_NE(ios::provider::GeminiPageContextComputationState::kBlocked,
            active_context.geminiPageContextComputationState);
  EXPECT_EQ(1, shared_tabs_manager_.save_active_page_context_call_count_);
  EXPECT_EQ(active_context,
            shared_tabs_manager_.last_saved_active_page_context_);
}

// Tests that requestActivePageContextGeneration triggers page context
// generation on the active tab helper.
TEST_F(GeminiContainerMediatorTest, TestRequestActivePageContextGeneration) {
  web::FakeWebState* web_state =
      static_cast<web::FakeWebState*>(AppendActiveWebState());
  web_state->WasShown();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");

  [mediator_ requestActivePageContextGeneration];

  ASSERT_NE(nil, fake_page_context_wrapper_factory_.last_wrapper());
  EXPECT_TRUE(fake_page_context_wrapper_factory_.last_wrapper().populateCalled);
}

// Tests that onFloatyDismiss calls cancelPageContextGeneration.
TEST_F(GeminiContainerMediatorTest,
       TestOnFloatyDismissCallsCancelPageContextGeneration) {
  @autoreleasepool {
    id mediator_mock = OCMPartialMock(mediator_);
    OCMExpect([mediator_mock cancelPageContextGeneration]);

    [mediator_mock onFloatyDismiss];

    EXPECT_OCMOCK_VERIFY(mediator_mock);
    [mediator_mock stopMocking];
  }
}

// Tests that onFloatyDismiss cancels ongoing page context generation if the
// page is loading.
TEST_F(GeminiContainerMediatorTest,
       TestOnFloatyDismissCancelsOngoingPageContextGeneration) {
  web::FakeWebState* web_state =
      static_cast<web::FakeWebState*>(AppendActiveWebState());
  web_state->WasShown();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");
  web_state->SetLoading(true);

  [mediator_ requestActivePageContextGeneration];
  EXPECT_EQ(nil, fake_page_context_wrapper_factory_.last_wrapper());

  [mediator_ onFloatyDismiss];

  GeminiTabHelper* tab_helper = GeminiTabHelper::FromWebState(web_state);
  tab_helper->PageLoaded(web_state, web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_EQ(nil, fake_page_context_wrapper_factory_.last_wrapper());
}

// Tests the actuation lifecycle: activating actuation, updating height, and
// deactivating actuation back to the expanded response.
TEST_F(GeminiContainerMediatorTest, TestActuationLifecycle) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  consumer.actuationMinimizedDetentHeight = 80.0;
  mediator_.consumer = consumer;

  // Actuation begins: minimized detent shows only the header, the medium
  // detent stays undimmed and the sheet lands on the compact worklog.
  OCMExpect([mock_container_handler_ setAssistantContainerLargestUndimmedDetent:
                                         AssistantContainerDetent::kMedium]);
  OCMExpect(
      [mock_container_handler_ setAssistantContainerMinimizedDetentHeight:80]);
  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
  OCMExpect([mock_container_handler_ setAssistantContainerGrabberHidden:NO
                                                               animated:YES]);
  [mediator_ setActuationActive:YES];
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
  EXPECT_TRUE(consumer.isActuationActive);

  // Worklog reports height: the sheet follows it at the medium detent.
  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
  [mediator_ containerDidChangeActuationHeight:120];
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);

  // Actuation ends: detent configuration resets and expands to response.
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kResponding
                      sessionID:nil
                 conversationID:nil];
  OCMExpect([mock_container_handler_ setAssistantContainerLargestUndimmedDetent:
                                         AssistantContainerDetent::kMinimized]);
  OCMExpect(
      [mock_container_handler_ setAssistantContainerMinimizedDetentHeight:
                                   kAssistantContainerMinimizedDetentHeight]);
  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
  OCMExpect([mock_container_handler_ setAssistantContainerGrabberHidden:NO
                                                               animated:YES]);
  [mediator_ setActuationActive:NO];
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
  EXPECT_FALSE(consumer.isActuationActive);
}

// Tests that the mediator forwards UI state transitions, detent changes, and
// header item taps to `headerManager`, pushes actuation header configurations
// before reading `actuationMinimizedDetentHeight`, and clears `headerManager`
// on disconnect.
TEST_F(GeminiContainerMediatorTest,
       TestHeaderManagerReceivesUIStateDetentAndItemTaps) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});
  AppendActiveWebState();
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  consumer.actuationMinimizedDetentHeight = 80.0;
  FakeActorTaskDataSource* data_source = [[FakeActorTaskDataSource alloc] init];
  GeminiActuationHeaderSource* header_source =
      [[GeminiActuationHeaderSource alloc] init];
  [header_source startObservingDataSource:data_source
                            actionHandler:data_source];
  GeminiContainerHeaderManager* header_manager =
      [[GeminiContainerHeaderManager alloc]
          initWithActuationHeaderSource:header_source];
  header_manager.consumer = consumer;
  mediator_.consumer = consumer;
  mediator_.headerManager = header_manager;

  [mediator_ didPresentContainer];
  EXPECT_EQ(consumer.detent, AssistantContainerDetent::kMedium);
  EXPECT_EQ(consumer.headerConfigurations, nil);

  // Header item taps are ignored while no header source is active.
  [mediator_ containerDidTriggerHeaderItemWithIdentifier:
                 kActuationHeaderPauseItemIdentifier];
  EXPECT_FALSE(data_source.taskPaused);

  // Entering actuation pushes header configurations before measuring the
  // minimized detent height.
  OCMExpect(
      [mock_container_handler_ setAssistantContainerMinimizedDetentHeight:80]);
  [mediator_ setActuationActive:YES];
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
  EXPECT_NE(consumer.headerConfigurations, nil);
  EXPECT_TRUE(consumer.hadHeaderConfigurationsOnMinimizedHeightRead);
  EXPECT_FALSE(consumer.wasActuationActiveOnMinimizedHeightRead);

  // User-driven detent changes update the header manager's detent.
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_EQ(consumer.detent, AssistantContainerDetent::kMinimized);

  // Header item taps route through the header manager to the active source.
  [mediator_ containerDidTriggerHeaderItemWithIdentifier:
                 kActuationHeaderPauseItemIdentifier];
  EXPECT_TRUE(data_source.taskPaused);

  // Exiting actuation clears the header configurations and stops routing taps.
  [mediator_ setActuationActive:NO];
  EXPECT_EQ(consumer.headerConfigurations, nil);
  [mediator_ containerDidTriggerHeaderItemWithIdentifier:
                 kActuationHeaderCloseItemIdentifier];
  EXPECT_FALSE(data_source.taskStopped);

  [mediator_ disconnect];
  EXPECT_EQ(mediator_.headerManager, nil);
  [header_manager disconnect];
  [header_source stopObservingDataSource];
}

// Tests that a Gemini actuation task start/stop is forwarded to the delegate,
// with actuation active while the delegate is notified of both transitions.
TEST_F(GeminiContainerMediatorTest, TestGeminiActuationTaskNotifiesDelegate) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  FakeGeminiContainerMediatorDelegate* delegate =
      [[FakeGeminiContainerMediatorDelegate alloc] init];
  delegate.consumer = consumer;
  mediator_.delegate = delegate;

  GeminiActorTaskStore* store =
      [[GeminiActorTaskStore alloc] initWithTaskID:kTaskId
                                      actorService:nullptr];
  [mediator_ actorTaskStoreManager:nil didCreateStore:store];
  EXPECT_EQ(delegate.startedDataSource, store);
  EXPECT_EQ(delegate.startedActionHandler, store);
  EXPECT_TRUE(delegate.actuationActiveOnStart);

  [mediator_ actorTaskStoreManager:nil didDisconnectStore:store];
  EXPECT_TRUE(delegate.taskStopped);
  EXPECT_FALSE(delegate.actuationActiveOnStop);
}

// Tests that the container is minimized when the user takes over the actuation
// task, so that they can act on the page, and not once the task stopped.
TEST_F(GeminiContainerMediatorTest, TestUserTakeoverMinimizesContainer) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;

  GeminiActorTaskStore* store =
      [[GeminiActorTaskStore alloc] initWithTaskID:kTaskId
                                      actorService:nullptr];
  [mediator_ actorTaskStoreManager:nil didCreateStore:store];
  EXPECT_EQ(store.delegate, mediator_);

  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized]);
  [mediator_ actorTaskStoreDidStartUserTakeover:store];
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);

  [mediator_ actorTaskStoreManager:nil didDisconnectStore:store];
  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized];
  [mediator_ actorTaskStoreDidStartUserTakeover:store];
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
  [mediator_ onFloatyDismiss];
}

// Tests that the container returns to the compact worklog once the keyboard
// hides while it is expanded during actuation, e.g. after the user answered a
// clarification, and is left as is when it is not expanded.
TEST_F(GeminiContainerMediatorTest,
       TestKeyboardDidHideReturnsActuationToCompact) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  AppendActiveWebState();
  [mediator_ didPresentContainer];
  GeminiActorTaskStore* store =
      [[GeminiActorTaskStore alloc] initWithTaskID:kTaskId
                                      actorService:nullptr];
  [mediator_ actorTaskStoreManager:nil didCreateStore:store];
  AssistantContainerViewController* container = nil;

  [mediator_ assistantContainer:container
                didChangeDetent:AssistantContainerDetent::kLarge];
  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
  [mediator_ keyboardDidHide];
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);

  [mediator_ assistantContainer:container
                didChangeDetent:AssistantContainerDetent::kMinimized];
  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium];
  [mediator_ keyboardDidHide];
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);

  // Stopping the task moves the container, which the mock now rejects.
  mediator_.containerHandler = nil;
  [mediator_ actorTaskStoreManager:nil didDisconnectStore:store];
  [mediator_ onFloatyDismiss];
}

// Tests that the input plate and header are hidden while a Gemini actuation
// task runs, and shown again once it stops.
TEST_F(GeminiContainerMediatorTest, TestActuationTaskTogglesInputPlate) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});
  ios::provider::ResetGemini();
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;

  GeminiActorTaskStore* store =
      [[GeminiActorTaskStore alloc] initWithTaskID:kTaskId
                                      actorService:nullptr];
  [mediator_ actorTaskStoreManager:nil didCreateStore:store];
  EXPECT_EQ(std::make_optional(false),
            ios::provider::GetLastShouldShowInputPlate());
  EXPECT_EQ(std::make_optional(false),
            ios::provider::GetLastShouldShowHeader());

  [mediator_ actorTaskStoreManager:nil didDisconnectStore:store];
  EXPECT_EQ(std::make_optional(true),
            ios::provider::GetLastShouldShowInputPlate());
  EXPECT_EQ(std::make_optional(true), ios::provider::GetLastShouldShowHeader());
}

// Tests that the input plate and header are left untouched during actuation
// without the bottom sheet migration, as no worklog replaces them.
TEST_F(GeminiContainerMediatorTest,
       TestActuationTaskKeepsInputPlateWithoutMigration) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kAssistantContainer},
                                       {kIOSGeminiBottomSheetMigration});
  ios::provider::ResetGemini();

  GeminiActorTaskStore* store =
      [[GeminiActorTaskStore alloc] initWithTaskID:kTaskId
                                      actorService:nullptr];
  [mediator_ actorTaskStoreManager:nil didCreateStore:store];
  EXPECT_FALSE(ios::provider::GetLastShouldShowInputPlate().has_value());
  EXPECT_FALSE(ios::provider::GetLastShouldShowHeader().has_value());
}

// Tests that presenting the container shows the input plate and header.
// Reopening Gemini after a dismissal during actuation presents a new mediator,
// and the SDK reset on dismissal discards the hidden input plate and header.
TEST_F(GeminiContainerMediatorTest, TestPresentingContainerShowsInputPlate) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});
  ios::provider::ResetGemini();
  AppendActiveWebState();
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;

  [mediator_ didPresentContainer];
  EXPECT_EQ(std::make_optional(true),
            ios::provider::GetLastShouldShowInputPlate());
  EXPECT_EQ(std::make_optional(true), ios::provider::GetLastShouldShowHeader());
}

// Tests that the reported actuation height drives the medium detent height and
// is cleared once actuation ends.
TEST_F(GeminiContainerMediatorTest, TestActuationMediumDetentHeight) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  FakeAssistantContainerCommandsHandler* fake_handler =
      [[FakeAssistantContainerCommandsHandler alloc] init];
  mediator_.containerHandler = fake_handler;
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;

  [mediator_ setActuationActive:YES];
  [mediator_ containerDidChangeActuationHeight:119.5];
  ASSERT_TRUE(fake_handler.mediumDetentHeight.has_value());
  EXPECT_EQ(120, *fake_handler.mediumDetentHeight);

  // Actuation ends: the medium detent falls back to its default height,
  // regardless of the post-actuation state.
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kResponding
                      sessionID:nil
                 conversationID:nil];
  [mediator_ setActuationActive:NO];
  EXPECT_FALSE(fake_handler.mediumDetentHeight.has_value());

  // Entering actuation leaves the medium detent height untouched until the
  // worklog reports its height.
  [mediator_ setActuationActive:YES];
  EXPECT_FALSE(fake_handler.mediumDetentHeight.has_value());

  [mediator_ containerDidChangeActuationHeight:150];
  ASSERT_TRUE(fake_handler.mediumDetentHeight.has_value());
  EXPECT_EQ(150, *fake_handler.mediumDetentHeight);
}

// Test that switching the active `WebState` updates the page context via
// `ios::provider::UpdateActivePageContext`, notifies `sharedTabsManager`, and
// transfers the `GeminiTabHelper` observer from the old `WebState` to the new
// active `WebState` only while floaty is invoked.
TEST_F(GeminiContainerMediatorTest,
       TestActiveWebStateChangedUpdatesPageContextAndObservers) {
  // Insert and activate the first `WebState` before floaty is invoked.
  web::FakeWebState* first_web_state = AppendActiveWebState();
  first_web_state->SetTitle(u"Initial Title Before Invoke");
  EXPECT_EQ(0, ios::provider::GetUpdateActivePageContextCallCount());

  // Invoke floaty to attach observers.
  [mediator_ onFloatyInvoked];

  // Updating the active `WebState` while invoked should trigger a page context
  // update.
  first_web_state->SetTitle(u"First WebState Title While Invoked");
  EXPECT_EQ(1, ios::provider::GetUpdateActivePageContextCallCount());

  // Insert and activate a second `WebState`.
  auto second_web_state_owned = std::make_unique<web::FakeWebState>();
  web::FakeWebState* second_web_state = second_web_state_owned.get();
  second_web_state->SetBrowserState(profile_.get());
  second_web_state->SetCurrentURL(GURL("chrome://newtab/"));
  second_web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  GeminiTabHelper::CreateForWebState(second_web_state);

  browser_->GetWebStateList()->InsertWebState(
      std::move(second_web_state_owned),
      WebStateList::InsertionParams::Automatic().Activate(true));
  EXPECT_EQ(
      1,
      shared_tabs_manager_.update_shared_tabs_for_active_web_state_call_count_);
  EXPECT_EQ(second_web_state,
            shared_tabs_manager_.last_updated_active_web_state_);
  EXPECT_EQ(2, ios::provider::GetUpdateActivePageContextCallCount());

  // Updating the title on the inactive first `WebState` should not trigger
  // a page context update on the mediator.
  first_web_state->SetTitle(u"First WebState Updated Title");
  EXPECT_EQ(2, ios::provider::GetUpdateActivePageContextCallCount());

  // Updating the title on the active second `WebState` should trigger a page
  // context update on the mediator.
  second_web_state->SetTitle(u"Second WebState Updated Title");
  EXPECT_EQ(3, ios::provider::GetUpdateActivePageContextCallCount());

  // Dismissing floaty resets Gemini provider state, detaches observers, and
  // stops further updates.
  [mediator_ onFloatyDismiss];
  second_web_state->SetTitle(u"Title Update After Dismiss");
  browser_->GetWebStateList()->ActivateWebStateAt(0);
  EXPECT_EQ(0, ios::provider::GetUpdateActivePageContextCallCount());
}

// Test that `OnPageContextUpdated` skips updating page context when in Live
// mode and the processing status in `_stateManager` is `kTranscribing`, and
// resumes updating once `kTranscribing` ends.
TEST_F(GeminiContainerMediatorTest,
       TestPageContextUpdatedSkipsUpdateWhenTranscribing) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kGeminiLive, kPageActionMenu}, {});

  web::FakeWebState* web_state = AppendActiveWebState();
  [mediator_ onFloatyInvoked];

  web_state->SetTitle(u"Initial Title While Invoked");
  EXPECT_EQ(1, ios::provider::GetUpdateActivePageContextCallCount());

  // Switch to Live mode and transition processing status to `kTranscribing`.
  // Transitioning to `kTranscribing` requests active page context generation.
  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kLive];
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kTranscribing
                      sessionID:@"session"
                 conversationID:@"conv"];
  EXPECT_EQ(2, ios::provider::GetUpdateActivePageContextCallCount());

  // Updating the page context while transcribing in Live mode should be
  // ignored.
  web_state->SetTitle(u"Ignored Title While Transcribing");
  EXPECT_EQ(2, ios::provider::GetUpdateActivePageContextCallCount());

  // Transitioning processing status out of `kTranscribing` allows updates
  // again.
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kListening
                      sessionID:@"session"
                 conversationID:@"conv"];
  web_state->SetTitle(u"Updated Title After Listening");
  EXPECT_EQ(3, ios::provider::GetUpdateActivePageContextCallCount());
}

// Test that `didUpdateProcessingStatus` requests full page context generation
// (`GeneratePageContext`) on `kTranscribing` and updates partial page context
// (`GetPartialPageContext`) on `kResponding` only when in Gemini Live mode.
TEST_F(GeminiContainerMediatorTest,
       TestDidUpdateProcessingStatusUpdatesPageContextInLiveMode) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kGeminiLive, kPageActionMenu}, {});

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->WasShown();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");

  // In non-Live mode (`kFloaty`), `kTranscribing` and `kResponding` should not
  // trigger full or partial page context updates.
  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kFloaty];
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kTranscribing
                      sessionID:@"session"
                 conversationID:@"conv"];
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kResponding
                      sessionID:@"session"
                 conversationID:@"conv"];
  EXPECT_EQ(nil, fake_page_context_wrapper_factory_.last_wrapper());
  EXPECT_EQ(0, ios::provider::GetUpdateActivePageContextCallCount());

  // Switch to Live mode.
  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kLive];

  // Transitioning to `kTranscribing` in Live mode requests full page context
  // generation via `tabHelper->GeneratePageContext`, which completes and calls
  // `propagatePageContext` with `geminiPageContextComputationState ==
  // kSuccess`.
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kTranscribing
                      sessionID:@"session"
                 conversationID:@"conv"];
  FakePageContextWrapper* first_wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_NE(nil, first_wrapper);
  EXPECT_TRUE(first_wrapper.populateCalled);
  [first_wrapper completeWithEmptyPageContext];
  EXPECT_EQ(1, ios::provider::GetUpdateActivePageContextCallCount());
  EXPECT_EQ(1, shared_tabs_manager_.save_active_page_context_call_count_);
  ASSERT_NE(nil, shared_tabs_manager_.last_saved_active_page_context_);
  EXPECT_EQ(ios::provider::GeminiPageContextComputationState::kSuccess,
            shared_tabs_manager_.last_saved_active_page_context_
                .geminiPageContextComputationState);
  EXPECT_NE(
      nullptr,
      shared_tabs_manager_.last_saved_active_page_context_.uniquePageContext);

  // Transitioning to `kThinking` does not update page context.
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:@"session"
                 conversationID:@"conv"];
  EXPECT_EQ(first_wrapper, fake_page_context_wrapper_factory_.last_wrapper());
  EXPECT_EQ(1, ios::provider::GetUpdateActivePageContextCallCount());

  // Transitioning to `kResponding` in Live mode updates partial page context
  // via `tabHelper->GetPartialPageContext` (`geminiPageContextComputationState
  // == kPending`) without triggering `PageContextWrapper`.
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kResponding
                      sessionID:@"session"
                 conversationID:@"conv"];
  EXPECT_EQ(first_wrapper, fake_page_context_wrapper_factory_.last_wrapper());
  EXPECT_EQ(2, ios::provider::GetUpdateActivePageContextCallCount());
  EXPECT_EQ(2, shared_tabs_manager_.save_active_page_context_call_count_);
  ASSERT_NE(nil, shared_tabs_manager_.last_saved_active_page_context_);
  EXPECT_EQ(ios::provider::GeminiPageContextComputationState::kPending,
            shared_tabs_manager_.last_saved_active_page_context_
                .geminiPageContextComputationState);
  EXPECT_NE(
      nullptr,
      shared_tabs_manager_.last_saved_active_page_context_.uniquePageContext);
}

// Test that `assistantContainer:didChangeDetent:` requests full page context
// generation when the detent changes from `kMinimized` to `kMedium` or
// `kLarge`, but not for other detent transitions.
TEST_F(
    GeminiContainerMediatorTest,
    TestDidChangeDetentRequestsPageContextGenerationWhenExpandingFromMinimized) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration, kPageActionMenu},
      {});

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->WasShown();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  [mediator_ didPresentContainer];
  FakePageContextWrapper* first_wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_NE(nil, first_wrapper);
  EXPECT_TRUE(first_wrapper.populateCalled);

  // Transitioning from `kMedium` to `kLarge` should not request context
  // generation.
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kLarge];
  EXPECT_EQ(first_wrapper, fake_page_context_wrapper_factory_.last_wrapper());

  // Transitioning from `kLarge` to `kMinimized` should not request context
  // generation.
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_EQ(first_wrapper, fake_page_context_wrapper_factory_.last_wrapper());

  // Transitioning from `kMinimized` to `kMedium` should request full page
  // context generation.
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMedium];
  FakePageContextWrapper* second_wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_NE(nil, second_wrapper);
  EXPECT_NE(first_wrapper, second_wrapper);
  EXPECT_TRUE(second_wrapper.populateCalled);

  // Transitioning back to `kMinimized` and then to `kLarge` should also request
  // full page context generation.
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_EQ(second_wrapper, fake_page_context_wrapper_factory_.last_wrapper());

  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kLarge];
  FakePageContextWrapper* third_wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_NE(nil, third_wrapper);
  EXPECT_NE(second_wrapper, third_wrapper);
  EXPECT_TRUE(third_wrapper.populateCalled);
}

// Test that `didChangeUIState:` queries `contentHeight` from the consumer and
// updates `mediumDetentHeight` in points when entering zero state, and resets
// it to `std::nullopt` when leaving zero state.
TEST_F(GeminiContainerMediatorTest,
       TestUpdatesZeroStateMediumDetentHeightInPoints) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  constexpr CGFloat kZeroStateHeight = 382.4;
  constexpr NSInteger kExpectedMediumDetentHeight = 383;

  FakeAssistantContainerCommandsHandler* fake_container_handler =
      [[FakeAssistantContainerCommandsHandler alloc] init];
  mediator_.containerHandler = fake_container_handler;

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  consumer.contentHeight = kZeroStateHeight;
  mediator_.consumer = consumer;

  AppendActiveWebState();
  [mediator_ didPresentContainer];
  EXPECT_EQ(std::optional<NSInteger>(kExpectedMediumDetentHeight),
            fake_container_handler.mediumDetentHeight);
  NSInteger call_count = fake_container_handler.setMediumDetentHeightCallCount;

  // Changing page context or Nano Banana attachment in zero state updates
  // `mediumDetentHeight` from the consumer's `contentHeight` without resetting
  // container configuration.
  consumer.contentHeight = 420.2;
  [mediator_ inputPlateDidChangePageContextAttachment:YES];
  EXPECT_EQ(call_count + 1,
            fake_container_handler.setMediumDetentHeightCallCount);
  EXPECT_EQ(std::optional<NSInteger>(421),
            fake_container_handler.mediumDetentHeight);

  consumer.contentHeight = 450.6;
  [mediator_ inputPlateDidChangeNanoBananaAttachment:YES];
  EXPECT_EQ(call_count + 2,
            fake_container_handler.setMediumDetentHeightCallCount);
  EXPECT_EQ(std::optional<NSInteger>(451),
            fake_container_handler.mediumDetentHeight);

  // Transitioning out of zero state resets `mediumDetentHeight` to
  // `std::nullopt`.
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kResponding
                      sessionID:nil
                 conversationID:nil];
  EXPECT_EQ(call_count + 3,
            fake_container_handler.setMediumDetentHeightCallCount);
  EXPECT_EQ(std::nullopt, fake_container_handler.mediumDetentHeight);

  // Attachment changes when not in zero state do not update
  // `mediumDetentHeight`.
  consumer.contentHeight = 480.0;
  [mediator_ inputPlateDidChangePageContextAttachment:NO];
  [mediator_ inputPlateDidChangeNanoBananaAttachment:NO];
  EXPECT_EQ(call_count + 3,
            fake_container_handler.setMediumDetentHeightCallCount);
  EXPECT_EQ(std::nullopt, fake_container_handler.mediumDetentHeight);
}

// Tests that `keyboardDidHide` updates `mediumDetentHeight` from the
// consumer's `contentHeight` while in zero state, and is a no-op outside zero
// state.
TEST_F(GeminiContainerMediatorTest,
       TestKeyboardDidHideUpdatesZeroStateMediumDetentHeight) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  FakeAssistantContainerCommandsHandler* fake_container_handler =
      [[FakeAssistantContainerCommandsHandler alloc] init];
  mediator_.containerHandler = fake_container_handler;

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  consumer.contentHeight = 382.4;
  mediator_.consumer = consumer;

  AppendActiveWebState();
  [mediator_ didPresentContainer];
  ASSERT_EQ(std::optional<NSInteger>(383),
            fake_container_handler.mediumDetentHeight);
  NSInteger call_count = fake_container_handler.setMediumDetentHeightCallCount;

  // Dismissing the keyboard in zero state recalculates `mediumDetentHeight`
  // without resetting container configuration.
  consumer.contentHeight = 410.2;
  [mediator_ keyboardDidHide];
  EXPECT_EQ(call_count + 1,
            fake_container_handler.setMediumDetentHeightCallCount);
  EXPECT_EQ(std::optional<NSInteger>(411),
            fake_container_handler.mediumDetentHeight);

  // Transitioning out of zero state resets `mediumDetentHeight` to
  // `std::nullopt`, and subsequent keyboard dismissals are ignored.
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kResponding
                      sessionID:nil
                 conversationID:nil];
  ASSERT_EQ(call_count + 2,
            fake_container_handler.setMediumDetentHeightCallCount);
  ASSERT_EQ(std::nullopt, fake_container_handler.mediumDetentHeight);

  consumer.contentHeight = 460.0;
  [mediator_ keyboardDidHide];
  EXPECT_EQ(call_count + 2,
            fake_container_handler.setMediumDetentHeightCallCount);
  EXPECT_EQ(std::nullopt, fake_container_handler.mediumDetentHeight);
}

// Tests that fetching zero-state suggestions updates the consumer and adapts
// the medium detent height of the assistant container when in zero state.
TEST_F(GeminiContainerMediatorTest,
       TestFetchZeroStateSuggestionsAdaptsMediumDetentHeight) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration,
       kZeroStateSuggestions},
      {});

  constexpr CGFloat kInitialHeight = 388.0;
  constexpr CGFloat kReducedHeight = 330.0;

  FakeAssistantContainerCommandsHandler* fake_container_handler =
      [[FakeAssistantContainerCommandsHandler alloc] init];
  mediator_.containerHandler = fake_container_handler;

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  consumer.contentHeight = kInitialHeight;
  mediator_.consumer = consumer;

  id mock_zero_state_consumer =
      OCMProtocolMock(@protocol(GeminiZeroStateConsumer));
  mediator_.zeroStateConsumer = mock_zero_state_consumer;

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetVisibleURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");
  web_state->WasShown();
  web_state->SetLoading(true);

  [mediator_ didPresentContainer];
  EXPECT_EQ(std::optional<NSInteger>(kInitialHeight),
            fake_container_handler.mediumDetentHeight);

  // Simulate consumer content height shrinking when fewer suggestions arrive on
  // a subsequent fetch (e.g. New Chat).
  OCMExpect([mock_zero_state_consumer setZeroStateSuggestions:nil]);
  OCMExpect([mock_zero_state_consumer
      setZeroStateSuggestions:[OCMArg checkWithBlock:^BOOL(id value) {
        consumer.contentHeight = kReducedHeight;
        return value != nil;
      }]]);

  [mediator_ fetchZeroStateSuggestions];
  EXPECT_OCMOCK_VERIFY(mock_zero_state_consumer);
  EXPECT_EQ(std::optional<NSInteger>(kReducedHeight),
            fake_container_handler.mediumDetentHeight);
}

// Tests that the "What can Gemini do" trigger event is recorded exactly once
// per Gemini session in which the suggestion was shown, regardless of how many
// times suggestions are fetched during that session.
TEST_F(GeminiContainerMediatorTest,
       TestWhatCanGeminiDoTriggerRecordedOncePerSession) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration,
       kZeroStateSuggestions, kZeroStateSuggestionsWCGD},
      {});

  auto* mock_tracker = static_cast<feature_engagement::test::MockTracker*>(
      feature_engagement::TrackerFactory::GetForProfile(profile_.get()));
  ON_CALL(*mock_tracker, WouldTriggerHelpUI(testing::Ref(
                             feature_engagement::kIPHiOSGeminiWhatCanGeminiDo)))
      .WillByDefault(testing::Return(true));

  FakeGeminiZeroStateConsumer* zero_state_consumer =
      [[FakeGeminiZeroStateConsumer alloc] init];
  mediator_.zeroStateConsumer = zero_state_consumer;

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetVisibleURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");
  web_state->WasShown();
  web_state->SetLoading(true);

  // Nothing is recorded while the session is ongoing, so the suggestion stays
  // visible across fetches within the session.
  EXPECT_CALL(
      *mock_tracker,
      NotifyEvent(
          feature_engagement::events::kIOSGeminiWhatCanGeminiDoTriggered))
      .Times(0);
  [mediator_ didPresentContainer];
  [mediator_ fetchZeroStateSuggestions];
  [mediator_ fetchZeroStateSuggestions];
  testing::Mock::VerifyAndClearExpectations(mock_tracker);

  EXPECT_CALL(
      *mock_tracker,
      NotifyEvent(
          feature_engagement::events::kIOSGeminiWhatCanGeminiDoTriggered))
      .Times(1);
  [mediator_ onFloatyDismiss];
  testing::Mock::VerifyAndClearExpectations(mock_tracker);

  // A later dismissal without the suggestion being shown again records
  // nothing.
  EXPECT_CALL(
      *mock_tracker,
      NotifyEvent(
          feature_engagement::events::kIOSGeminiWhatCanGeminiDoTriggered))
      .Times(0);
  [mediator_ onFloatyDismiss];
}

// Tests that the "What can Gemini do" trigger event is not recorded when the
// suggestion was not shown during the Gemini session.
TEST_F(GeminiContainerMediatorTest,
       TestWhatCanGeminiDoTriggerNotRecordedWhenNotShown) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration,
       kZeroStateSuggestions, kZeroStateSuggestionsWCGD},
      {});

  auto* mock_tracker = static_cast<feature_engagement::test::MockTracker*>(
      feature_engagement::TrackerFactory::GetForProfile(profile_.get()));
  // The user already tapped the suggestion or saw it in 5 sessions.
  ON_CALL(*mock_tracker, WouldTriggerHelpUI(testing::Ref(
                             feature_engagement::kIPHiOSGeminiWhatCanGeminiDo)))
      .WillByDefault(testing::Return(false));

  FakeGeminiZeroStateConsumer* zero_state_consumer =
      [[FakeGeminiZeroStateConsumer alloc] init];
  mediator_.zeroStateConsumer = zero_state_consumer;

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetVisibleURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");
  web_state->WasShown();
  web_state->SetLoading(true);

  EXPECT_CALL(
      *mock_tracker,
      NotifyEvent(
          feature_engagement::events::kIOSGeminiWhatCanGeminiDoTriggered))
      .Times(0);
  [mediator_ didPresentContainer];
  [mediator_ fetchZeroStateSuggestions];
  [mediator_ onFloatyDismiss];
}

// Test that entering the Tab Grid minimizes the assistant container and stops
// observing after `disconnect`.
TEST_F(GeminiContainerMediatorTest, TestWillEnterTabGridMinimizesContainer) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  [mediator_ didPresentContainer];

  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized]);
  scene_state_.tabGridState.tabGridVisible = YES;
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);

  scene_state_.tabGridState.tabGridVisible = NO;
  [mediator_ disconnect];

  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized];
  scene_state_.tabGridState.tabGridVisible = YES;
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Tests that entering Incognito mode dismisses the Gemini flow via
// `geminiHandler` when the bottom sheet migration is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestForceDismissOnWillEnterIncognitoBottomSheet) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  [mediator_ didPresentContainer];

  OCMExpect([mock_gemini_handler_ forceDismissGeminiFlow]);
  scene_state_.incognitoState.incognitoContentVisible = YES;
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that entering Incognito mode calls `ForceDismissFloaty` on the event
// handler when the bottom sheet migration is disabled.
TEST_F(GeminiContainerMediatorTest,
       TestForceDismissOnWillEnterIncognitoLegacy) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({}, {kIOSGeminiBottomSheetMigration});

  [mediator_ onFloatyInvoked];

  scene_state_.incognitoState.incognitoContentVisible = YES;
  EXPECT_TRUE(delegate_.force_dismiss_floaty_called_);
}

// Tests that entering Incognito mode does not trigger dismissal after the
// floaty is dismissed and observers are detached.
TEST_F(GeminiContainerMediatorTest,
       TestNoForceDismissOnWillEnterIncognitoWhenDetached) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({}, {kIOSGeminiBottomSheetMigration});

  [mediator_ onFloatyInvoked];
  [mediator_ onFloatyDismiss];

  scene_state_.incognitoState.incognitoContentVisible = YES;
  EXPECT_FALSE(delegate_.force_dismiss_floaty_called_);
}

// Tests that a primary account change dismisses the Gemini flow via
// `geminiHandler` when the bottom sheet migration is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestForceDismissOnPrimaryAccountChangedBottomSheet) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  [mediator_ didPresentContainer];

  signin::PrimaryAccountChangeEvent::State previous_state;
  CoreAccountInfo account_info;
  account_info.account_id = CoreAccountId::FromGaiaId(GaiaId("gaia_id"));
  account_info.gaia = GaiaId("gaia_id");
  account_info.email = "test@test.com";
  signin::PrimaryAccountChangeEvent::State current_state(
      account_info, signin::ConsentLevel::kSignin);
  signin::PrimaryAccountChangeEvent event(
      previous_state, current_state, signin_metrics::AccessPoint::kSettings);

  OCMExpect([mock_gemini_handler_ forceDismissGeminiFlow]);
  [mediator_ primaryAccountDidChange:event];
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a primary account change calls `ForceDismissFloaty` on the event
// handler when the bottom sheet migration is disabled.
TEST_F(GeminiContainerMediatorTest,
       TestForceDismissOnPrimaryAccountChangedLegacy) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({}, {kIOSGeminiBottomSheetMigration});

  [mediator_ onFloatyInvoked];

  signin::PrimaryAccountChangeEvent::State previous_state;
  CoreAccountInfo account_info;
  account_info.account_id = CoreAccountId::FromGaiaId(GaiaId("gaia_id"));
  account_info.gaia = GaiaId("gaia_id");
  account_info.email = "test@test.com";
  signin::PrimaryAccountChangeEvent::State current_state(
      account_info, signin::ConsentLevel::kSignin);
  signin::PrimaryAccountChangeEvent event(
      previous_state, current_state, signin_metrics::AccessPoint::kSettings);

  [mediator_ primaryAccountDidChange:event];
  EXPECT_TRUE(delegate_.force_dismiss_floaty_called_);
}

// Tests that `IdentityManager` shutdown dismisses the Gemini flow via
// `geminiHandler` when the bottom sheet migration is enabled.
TEST_F(GeminiContainerMediatorTest,
       TestForceDismissOnIdentityManagerShutdownBottomSheet) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  [mediator_ didPresentContainer];

  OCMExpect([mock_gemini_handler_ forceDismissGeminiFlow]);
  [mediator_ identityManagerDidShutdown:IdentityManagerFactory::GetForProfile(
                                            profile_.get())];
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that `IdentityManager` shutdown calls `ForceDismissFloaty` on the event
// handler when the bottom sheet migration is disabled.
TEST_F(GeminiContainerMediatorTest,
       TestForceDismissOnIdentityManagerShutdownLegacy) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({}, {kIOSGeminiBottomSheetMigration});

  [mediator_ onFloatyInvoked];

  [mediator_ identityManagerDidShutdown:IdentityManagerFactory::GetForProfile(
                                            profile_.get())];
  EXPECT_TRUE(delegate_.force_dismiss_floaty_called_);
}

// Tests that `updateWithStartupState:` updates shared tabs for the active web
// state, updates the provider with the image attachment, partial page
// context, prompt action, suggestion chips, loading configuration, and account
// snackbar, and requests active page context generation.
TEST_F(GeminiContainerMediatorTest, TestUpdateWithStartupState) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAppSwitcherAISummarization, kPageActionMenu}, {});

  ios::provider::ResetGemini();
  web::FakeWebState* active_web_state = AppendActiveWebState();

  UIImage* dummy_image = [[UIImage alloc] init];
  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::AppSwitcherAISummarization];
  startup_state.imageAttachment = dummy_image;
  startup_state.prepopulatedPrompt = @"Summarize this page";
  startup_state.shouldAutoSubmit = YES;
  startup_state.isMismatchedAccount = YES;

  id mediator_mock = OCMPartialMock(mediator_);
  OCMExpect([mediator_mock requestActivePageContextGeneration]);

  [mediator_mock updateWithStartupState:startup_state];

  EXPECT_EQ(startup_state, mediator_.startupState);
  EXPECT_EQ(
      1,
      shared_tabs_manager_.update_shared_tabs_for_active_web_state_call_count_);
  EXPECT_EQ(active_web_state,
            shared_tabs_manager_.last_updated_active_web_state_);
  EXPECT_EQ(dummy_image, ios::provider::GetLastAttachedImage());
  EXPECT_EQ(1, ios::provider::GetUpdateActivePageContextCallCount());
  EXPECT_THAT(
      ios::provider::GetLastUpdatePromptActionEntryPoint(),
      testing::Optional(gemini::EntryPoint::AppSwitcherAISummarization));
  EXPECT_NSEQ(@"Summarize this page",
              ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_TRUE(ios::provider::GetLastUpdatePromptActionShouldAutoSubmit());
  EXPECT_THAT(ios::provider::GetLastShouldShowSuggestionChips(),
              testing::Optional(false));
  EXPECT_THAT(ios::provider::GetLastBlockQuerySubmissionWhileLoading(),
              testing::Optional(true));
  EXPECT_THAT(
      ios::provider::GetLastShowPageLoadingSnackbarOnOpeningInvocation(),
      testing::Optional(true));
  EXPECT_TRUE(ios::provider::WasShowAccountSnackbarCalled());
  EXPECT_OCMOCK_VERIFY(mediator_mock);
  [mediator_mock stopMocking];
}

// Test that `updateWithStartupState:` animates the assistant container to the
// medium detent when `IsIOSGeminiBottomSheetMigrationEnabled()` is true.
TEST_F(GeminiContainerMediatorTest,
       TestUpdateWithStartupStateAnimatesToMediumDetent) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);

  [mediator_ updateWithStartupState:startup_state_];

  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Tests that `didFinishLoadingConversationWithID:error:` switches the container
// to zero state when an error is passed, and keeps it out of zero state when
// error is nil.
TEST_F(GeminiContainerMediatorTest,
       TestDidFinishLoadingConversationWithErrorSwitchesToZeroState) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  AppendActiveWebState();
  gemini::CreateOrUpdateConversationIdPrefs(
      "conversation_123", "https://example.com", profile_->GetPrefs());

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  [mediator_ didPresentContainer];
  EXPECT_FALSE(consumer.isZeroState);

  // Finishing without error does not switch to zero state.
  [mediator_ didFinishLoadingConversationWithID:@"conversation_123" error:nil];
  EXPECT_FALSE(consumer.isZeroState);

  // Finishing with an error switches to zero state.
  NSError* error = [NSError errorWithDomain:@"TestDomain" code:1 userInfo:nil];
  [mediator_ didFinishLoadingConversationWithID:@"conversation_123"
                                          error:error];
  EXPECT_TRUE(consumer.isZeroState);
}

// Tests that inserting and activating a New Tab Page `WebState` minimizes the
// assistant container, whereas inserting a non-NTP `WebState`, inserting a
// background `WebState`, or switching between existing `WebState`s does not.
TEST_F(GeminiContainerMediatorTest, TestNewTabPageInsertedMinimizesContainer) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  AppendActiveWebState();
  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  [mediator_ didPresentContainer];

  // Inserting and activating a New Tab Page `WebState` should minimize the
  // container.
  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized]);
  AppendActiveWebState();
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);

  // Inserting and activating a non-NTP `WebState` should not minimize the
  // container.
  auto non_ntp_web_state = std::make_unique<web::FakeWebState>();
  non_ntp_web_state->SetBrowserState(profile_.get());
  non_ntp_web_state->SetCurrentURL(GURL("https://example.com"));
  non_ntp_web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  NewTabPageTabHelper::CreateForWebState(non_ntp_web_state.get());
  GeminiTabHelper::CreateForWebState(non_ntp_web_state.get());
  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized];
  browser_->GetWebStateList()->InsertWebState(
      std::move(non_ntp_web_state),
      WebStateList::InsertionParams::Automatic().Activate(true));

  // Inserting a background NTP `WebState` should not minimize the container.
  auto background_web_state = std::make_unique<web::FakeWebState>();
  background_web_state->SetBrowserState(profile_.get());
  background_web_state->SetCurrentURL(GURL("chrome://newtab/"));
  background_web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  NewTabPageTabHelper::CreateForWebState(background_web_state.get());
  GeminiTabHelper::CreateForWebState(background_web_state.get());
  browser_->GetWebStateList()->InsertWebState(
      std::move(background_web_state),
      WebStateList::InsertionParams::Automatic().Activate(false));

  // Switching to an existing `WebState` should not minimize the container.
  browser_->GetWebStateList()->ActivateWebStateAt(0);
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Tests that preparing the Lens Overlay dismisses the Gemini flow via
// `geminiHandler` and notifications are ignored after `disconnect`.
TEST_F(GeminiContainerMediatorTest, TestLensOverlayDismissesContainer) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  [mediator_ didPresentContainer];

  OCMExpect([mock_gemini_handler_ dismissGeminiFlowWithCompletion:nil]);
  [scene_state_.lensOverlayStateNotifier lensOverlayDidPrepare];
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);

  [mediator_ disconnect];

  [[mock_gemini_handler_ reject] dismissGeminiFlowWithCompletion:nil];
  [scene_state_.lensOverlayStateNotifier lensOverlayDidPrepare];
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that `GeminiViewStateDelegate` tab methods on `GeminiContainerMediator`
// route tab attachment and multi-tab queries to `sharedTabsManager`.
TEST_F(GeminiContainerMediatorTest,
       TestViewStateDelegateTabMethodsRouteToSharedTabsManager) {
  [mediator_ didRequestToDetachTabWithID:@"123"];
  EXPECT_NSEQ(@"123", shared_tabs_manager_.last_detached_tab_id_);

  [mediator_ didAttachTabWithID:@"456"];
  EXPECT_NSEQ(@"456", shared_tabs_manager_.last_local_attachment_tab_id_);
  EXPECT_EQ(ios::provider::GeminiPageContextAttachmentState::kAttached,
            shared_tabs_manager_.last_local_attachment_state_);

  [mediator_ didDetachTabWithID:@"789"];
  EXPECT_NSEQ(@"789", shared_tabs_manager_.last_local_attachment_tab_id_);
  EXPECT_EQ(ios::provider::GeminiPageContextAttachmentState::kDetached,
            shared_tabs_manager_.last_local_attachment_state_);

  shared_tabs_manager_.shared_tabs_count_ = 3u;
  EXPECT_EQ(3u, [mediator_ attachedTabsCount]);

  GeminiPageContext* inactive_context = [[GeminiPageContext alloc] init];
  shared_tabs_manager_.inactive_shared_tabs_ = @[ inactive_context ];
  EXPECT_TRUE([mediator_ isMultiTabUsed]);
}

// Tests that `sharedTabsManager` passed to `GeminiContainerMediator` is
// forwarded to `gatewayManager.tabPickerHandler`.
TEST_F(GeminiContainerMediatorTest,
       TestSharedTabsManagerForwardedToTabPickerHandler) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kGeminiMultiTabContext, kPageActionMenu}, {});

  GeminiContainerMediator* multi_tab_mediator = [[GeminiContainerMediator alloc]
            initWithBrowser:browser_.get()
               actorService:nullptr
      authenticationService:AuthenticationServiceFactory::GetForProfile(
                                profile_.get())
               eventHandler:&delegate_
          sharedTabsManager:&shared_tabs_manager_
      sessionMetricsManager:session_metrics_manager_];

  EXPECT_EQ(
      &shared_tabs_manager_,
      multi_tab_mediator.gatewayManager.tabPickerHandler.sharedTabsManager);
  [multi_tab_mediator disconnect];
}

// Tests that changing the page content sharing preference updates the partial
// page context attachment state and propagates it to shared tabs.
TEST_F(GeminiContainerMediatorTest, TestOnPageContentPrefChanged) {
  web::FakeWebState* web_state =
      static_cast<web::FakeWebState*>(AppendActiveWebState());
  web_state->WasShown();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");

  [mediator_ didPresentContainer];
  ASSERT_NE(nil, fake_page_context_wrapper_factory_.last_wrapper());
  [fake_page_context_wrapper_factory_.last_wrapper()
      completeWithEmptyPageContext];

  // Preference defaults to true in tests.
  EXPECT_TRUE(
      profile_->GetPrefs()->GetBoolean(prefs::kIOSBWGPageContentSetting));
  EXPECT_EQ(ios::provider::GeminiPageContextAttachmentState::kAttached,
            shared_tabs_manager_.last_saved_active_page_context_
                .geminiPageContextAttachmentState);

  int call_count = shared_tabs_manager_.save_active_page_context_call_count_;

  // Toggle page content preference to false.
  profile_->GetPrefs()->SetBoolean(prefs::kIOSBWGPageContentSetting, false);

  EXPECT_GT(shared_tabs_manager_.save_active_page_context_call_count_,
            call_count);
  EXPECT_EQ(ios::provider::GeminiPageContextAttachmentState::kUserDisabled,
            shared_tabs_manager_.last_saved_active_page_context_
                .geminiPageContextAttachmentState);

  call_count = shared_tabs_manager_.save_active_page_context_call_count_;

  // Toggle page content preference back to true.
  profile_->GetPrefs()->SetBoolean(prefs::kIOSBWGPageContentSetting, true);

  EXPECT_GT(shared_tabs_manager_.save_active_page_context_call_count_,
            call_count);
  EXPECT_EQ(ios::provider::GeminiPageContextAttachmentState::kAttached,
            shared_tabs_manager_.last_saved_active_page_context_
                .geminiPageContextAttachmentState);
}

// Tests that changing the page content sharing preference while in Gemini Live
// transcribing mode does not update partial page context.
TEST_F(GeminiContainerMediatorTest,
       TestOnPageContentPrefChangedIgnoredInLiveTranscribing) {
  AppendActiveWebState();
  [mediator_ didPresentContainer];

  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kLive];
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kTranscribing
                      sessionID:@"test_session"
                 conversationID:@"test_convo"];

  int call_count = shared_tabs_manager_.save_active_page_context_call_count_;

  // Toggle page content preference to false.
  profile_->GetPrefs()->SetBoolean(prefs::kIOSBWGPageContentSetting, false);

  // Partial page context should not be updated while transcribing.
  EXPECT_EQ(call_count,
            shared_tabs_manager_.save_active_page_context_call_count_);
}

// Tests that preference changes are not observed after mediator disconnects.
TEST_F(GeminiContainerMediatorTest, TestPrefChangesIgnoredAfterDisconnect) {
  AppendActiveWebState();
  [mediator_ didPresentContainer];
  [mediator_ disconnect];

  int call_count = shared_tabs_manager_.save_active_page_context_call_count_;

  profile_->GetPrefs()->SetBoolean(prefs::kIOSBWGPageContentSetting, false);

  EXPECT_EQ(call_count,
            shared_tabs_manager_.save_active_page_context_call_count_);
}

// Tests that `kInactivityTimeout` dormant reason exits fullscreen, switches the
// provider to floaty mode, shows a snackbar, and updates container UI when the
// mode switch completes.
TEST_F(GeminiContainerMediatorTest,
       TestLiveDormantHandling_InactivityTimeout_ShowsSnackbar) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration, kPageActionMenu,
       kGeminiLive, kEnableGeminiLiveInBottomSheet, kGeminiLiveDormantReasons},
      {});

  AppendActiveWebState();
  ios::provider::SwitchToMode(ios::provider::GeminiViewMode::kLive,
                              /*animated=*/false);
  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kLive];

  [[mock_gemini_handler_ reject] dismissGeminiFlowWithCompletion:[OCMArg any]];
  OCMExpect([mock_fullscreen_handler_
      exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                       animated:YES]);
  NSString* expected_title =
      l10n_util::GetNSString(IDS_IOS_GEMINI_LIVE_CONTINUE_SESSION_SNACKBAR);
  OCMExpect([mock_snackbar_handler_
      showSnackbarMessage:[OCMArg checkWithBlock:^BOOL(SnackbarMessage* msg) {
        return [msg.title isEqualToString:expected_title];
      }]]);

  [mediator_ didUpdateProcessingStatus:ios::provider::GeminiClientMode::kDormant
                         dormantReason:ios::provider::GeminiDormantReason::
                                           kInactivityTimeout
                                 error:nil
                             errorCode:ios::provider::GeminiErrorCode::kNone
                             sessionID:kTestSessionID
                        conversationID:kTestConversationID];

  EXPECT_EQ(ios::provider::GeminiViewMode::kFloaty,
            ios::provider::GetCurrentMode());
  EXPECT_OCMOCK_VERIFY(mock_fullscreen_handler_);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);

  // Simulate the SDK notifying the delegate after `SwitchToMode` completes.
  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
  OCMExpect([mock_container_handler_ setAssistantContainerGrabberHidden:NO
                                                               animated:YES]);

  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kFloaty];

  EXPECT_THAT(delegate_.last_mode_changed_,
              testing::Optional(ios::provider::GeminiViewMode::kFloaty));
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Tests that `kUserStop` dormant reason exits fullscreen and switches the
// provider to floaty mode without showing a snackbar.
TEST_F(GeminiContainerMediatorTest,
       TestLiveDormantHandling_UserStop_DoesNotShowSnackbar) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration, kPageActionMenu,
       kGeminiLive, kEnableGeminiLiveInBottomSheet, kGeminiLiveDormantReasons},
      {});

  AppendActiveWebState();
  ios::provider::SwitchToMode(ios::provider::GeminiViewMode::kLive,
                              /*animated=*/false);
  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kLive];

  [[mock_gemini_handler_ reject] dismissGeminiFlowWithCompletion:[OCMArg any]];
  OCMExpect([mock_fullscreen_handler_
      exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                       animated:YES]);
  [[mock_snackbar_handler_ reject] showSnackbarMessage:[OCMArg any]];

  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kDormant
                  dormantReason:ios::provider::GeminiDormantReason::kUserStop
                          error:nil
                      errorCode:ios::provider::GeminiErrorCode::kNone
                      sessionID:kTestSessionID
                 conversationID:kTestConversationID];

  EXPECT_EQ(ios::provider::GeminiViewMode::kFloaty,
            ios::provider::GetCurrentMode());
  EXPECT_OCMOCK_VERIFY(mock_fullscreen_handler_);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);

  // Simulate the SDK notifying the delegate after `SwitchToMode` completes.
  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
  OCMExpect([mock_container_handler_ setAssistantContainerGrabberHidden:NO
                                                               animated:YES]);

  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kFloaty];

  EXPECT_THAT(delegate_.last_mode_changed_,
              testing::Optional(ios::provider::GeminiViewMode::kFloaty));
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Fixture for zero-state suggestions visibility tests, with an eligible active
// page and a connected mediator.
class GeminiContainerMediatorZeroStateTest
    : public GeminiContainerMediatorTest {
 protected:
  void SetUp() override {
    GeminiContainerMediatorTest::SetUp();
    scoped_feature_list_.InitWithFeatures(
        {kAssistantContainer, kIOSGeminiBottomSheetMigration,
         kZeroStateSuggestions},
        {});

    zero_state_consumer_ = [[FakeGeminiZeroStateConsumer alloc] init];
    mediator_.zeroStateConsumer = zero_state_consumer_;
    mediator_.startupState = startup_state_;

    container_handler_ = [[FakeAssistantContainerCommandsHandler alloc] init];
    mediator_.containerHandler = container_handler_;
    container_consumer_ = [[FakeGeminiContainerConsumer alloc] init];
    container_consumer_.contentHeight = kContentHeight;
    mediator_.consumer = container_consumer_;

    web_state_ = AppendActiveWebState();
    web_state_->SetCurrentURL(GURL("https://example.com"));
    web_state_->SetVisibleURL(GURL("https://example.com"));
    web_state_->SetContentsMimeType("text/html");
    web_state_->WasShown();
    web_state_->SetLoading(true);

    [mediator_ didPresentContainer];
  }

  // Returns the Gemini tab ID of the active tab.
  NSString* ActiveTabID() {
    return base::SysUTF8ToNSString(
        GeminiTabHelper::FromWebState(web_state_)->GetClientId());
  }

  static constexpr CGFloat kContentHeight = 240.0;

  base::test::ScopedFeatureList scoped_feature_list_;
  FakeGeminiZeroStateConsumer* zero_state_consumer_;
  FakeAssistantContainerCommandsHandler* container_handler_;
  FakeGeminiContainerConsumer* container_consumer_;
  raw_ptr<web::FakeWebState> web_state_ = nullptr;
};

// Tests that detaching the active tab's page context hides zero-state
// suggestions and sizes the medium detent to the remaining content, but at
// least to half of the large detent height reported by the container, and that
// re-attaching it fetches them again and sizes the detent to the content.
TEST_F(GeminiContainerMediatorZeroStateTest,
       TestSuggestionsHiddenWhenActiveTabDetachedAndRestoredOnAttach) {
  ASSERT_FALSE(zero_state_consumer_.hidden);
  ASSERT_EQ(std::optional<NSInteger>(kContentHeight),
            container_handler_.mediumDetentHeight);

  id container = OCMClassMock([AssistantContainerViewController class]);
  OCMStub([container heightForDetent:AssistantContainerDetent::kLarge])
      .andReturn(520);
  [mediator_ assistantContainerDidUpdateDetentHeights:container];

  // Without suggestions, content shorter than the minimum uses the minimum.
  container_consumer_.contentHeight = 180.0;
  [mediator_ didDetachTabWithID:ActiveTabID()];
  EXPECT_TRUE(zero_state_consumer_.hidden);
  EXPECT_EQ(std::optional<NSInteger>(260),
            container_handler_.mediumDetentHeight);

  // A large detent height change (e.g. rotation) re-applies the minimum.
  id resized_container = OCMClassMock([AssistantContainerViewController class]);
  OCMStub([resized_container heightForDetent:AssistantContainerDetent::kLarge])
      .andReturn(400);
  [mediator_ assistantContainerDidUpdateDetentHeights:resized_container];
  EXPECT_EQ(std::optional<NSInteger>(200),
            container_handler_.mediumDetentHeight);

  // Without suggestions, content taller than the minimum uses the content
  // height.
  constexpr CGFloat kNanoBananaContentHeight = 300.0;
  container_consumer_.contentHeight = kNanoBananaContentHeight;
  [mediator_ inputPlateDidChangeNanoBananaAttachment:YES];
  EXPECT_EQ(std::optional<NSInteger>(kNanoBananaContentHeight),
            container_handler_.mediumDetentHeight);
  container_consumer_.contentHeight = kContentHeight;

  // With suggestions, the detent is sized to the content even when shorter
  // than the minimum.
  [mediator_ didAttachTabWithID:ActiveTabID()];
  EXPECT_FALSE(zero_state_consumer_.hidden);
  EXPECT_EQ(std::optional<NSInteger>(kContentHeight),
            container_handler_.mediumDetentHeight);
}

// Tests that detaching a tab other than the active one doesn't hide zero-state
// suggestions.
TEST_F(GeminiContainerMediatorZeroStateTest,
       TestSuggestionsShownWhenInactiveTabDetached) {
  ASSERT_FALSE(zero_state_consumer_.hidden);

  [mediator_ didDetachTabWithID:@"inactive_tab_id"];
  EXPECT_FALSE(zero_state_consumer_.hidden);
}

// Tests that the suggestion chips are hidden while the personalization notice
// is shown, even when suggestions are refetched (e.g. on tab attachment), and
// fetched again once it is dismissed. The zero-state view itself stays visible.
TEST_F(GeminiContainerMediatorZeroStateTest,
       TestSuggestionsHiddenWhilePersonalizationNoticeShown) {
  ASSERT_FALSE(zero_state_consumer_.hidden);
  ASSERT_TRUE(container_consumer_.zeroState);

  [mediator_ didPresentDiscoveryBannerWithType:
                 ios::provider::GeminiDiscoveryBannerType::kPersonalization
                                conversationID:kTestConversationID];
  EXPECT_TRUE(zero_state_consumer_.hidden);
  EXPECT_TRUE(container_consumer_.zeroState);

  [mediator_ didAttachTabWithID:ActiveTabID()];
  EXPECT_TRUE(zero_state_consumer_.hidden);

  [mediator_ didDismissDiscoveryBannerWithType:
                 ios::provider::GeminiDiscoveryBannerType::kPersonalization
                                conversationID:kTestConversationID];
  EXPECT_FALSE(zero_state_consumer_.hidden);
  EXPECT_TRUE(container_consumer_.zeroState);
}

// Tests that discovery banners other than the personalization notice don't
// hide the suggestion chips.
TEST_F(GeminiContainerMediatorZeroStateTest,
       TestSuggestionsShownForUnknownDiscoveryBanner) {
  ASSERT_FALSE(zero_state_consumer_.hidden);

  [mediator_ didPresentDiscoveryBannerWithType:
                 ios::provider::GeminiDiscoveryBannerType::kUnknown
                                conversationID:kTestConversationID];
  EXPECT_FALSE(zero_state_consumer_.hidden);
}

// Tests that zero-state suggestions are hidden when the computed page context
// turns out to be ineligible.
TEST_F(GeminiContainerMediatorZeroStateTest,
       TestSuggestionsHiddenWhenPageContextIneligible) {
  ASSERT_FALSE(zero_state_consumer_.hidden);

  GeminiPageContext* page_context = [[GeminiPageContext alloc] init];
  page_context.geminiPageContextComputationState =
      ios::provider::GeminiPageContextComputationState::kProtected;
  [mediator_ propagatePageContext:page_context];
  EXPECT_TRUE(zero_state_consumer_.hidden);
}

// Tests that zero-state suggestions are hidden when the user disabled page
// content sharing.
TEST_F(GeminiContainerMediatorZeroStateTest,
       TestSuggestionsHiddenWhenPageContentSharingDisabled) {
  ASSERT_FALSE(zero_state_consumer_.hidden);

  profile_->GetPrefs()->SetBoolean(prefs::kIOSBWGPageContentSetting, false);
  EXPECT_TRUE(zero_state_consumer_.hidden);
}

// Tests that `AppSwitcherAISummarization` suppresses zero-state suggestion
// chips across page-context updates and personalization banner dismissal until
// `didTapNewChatButton`, while still respecting tab-level suppression (Google
// Search URLs) and re-applying suppression on `updateWithStartupState:`.
TEST_F(GeminiContainerMediatorTest,
       TestDidTapNewChatButtonRestoresZeroStateSuggestionsAfterAppSwitcher) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration,
       kZeroStateSuggestions, kAppSwitcherAISummarization, kPageActionMenu},
      {});

  FakeGeminiZeroStateConsumer* zero_state_consumer =
      [[FakeGeminiZeroStateConsumer alloc] init];
  mediator_.zeroStateConsumer = zero_state_consumer;
  FakeGeminiContainerConsumer* container_consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = container_consumer;

  GeminiStartupState* app_switcher_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::AppSwitcherAISummarization];
  mediator_.startupState = app_switcher_state;

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetVisibleURL(GURL("https://example.com"));
  web_state->WasShown();
  web_state->SetLoading(true);

  // Present while the page hasn't committed HTML yet (ineligible page context).
  [mediator_ didPresentContainer];
  ASSERT_TRUE(zero_state_consumer.hidden);

  // Committing HTML and propagating an eligible page context keeps chips hidden
  // for `AppSwitcherAISummarization`.
  web_state->SetContentsMimeType("text/html");
  GeminiPageContext* eligible_context = [[GeminiPageContext alloc] init];
  eligible_context.geminiPageContextComputationState =
      ios::provider::GeminiPageContextComputationState::kSuccess;
  [mediator_ propagatePageContext:eligible_context];
  EXPECT_TRUE(zero_state_consumer.hidden);

  // Dismissing the personalization notice does not clear entry-point
  // suppression.
  [mediator_ didPresentDiscoveryBannerWithType:
                 ios::provider::GeminiDiscoveryBannerType::kPersonalization
                                conversationID:kTestConversationID];
  [mediator_ didDismissDiscoveryBannerWithType:
                 ios::provider::GeminiDiscoveryBannerType::kPersonalization
                                conversationID:kTestConversationID];
  EXPECT_TRUE(zero_state_consumer.hidden);

  // Tapping New Chat restores zero-state suggestions.
  [mediator_ didTapNewChatButton];
  EXPECT_FALSE(zero_state_consumer.hidden);

  // Subsequent zero-state refetches keep suggestions visible after New Chat.
  NSString* active_tab_id = base::SysUTF8ToNSString(
      GeminiTabHelper::FromWebState(web_state)->GetClientId());
  [mediator_ didDetachTabWithID:active_tab_id];
  ASSERT_TRUE(zero_state_consumer.hidden);
  [mediator_ didAttachTabWithID:active_tab_id];
  EXPECT_FALSE(zero_state_consumer.hidden);

  // Tab-level suppression (e.g. Google Search URLs) still applies.
  web_state->SetCurrentURL(GURL("https://www.google.com/search?q=test"));
  web_state->SetVisibleURL(GURL("https://www.google.com/search?q=test"));
  [mediator_ didTapNewChatButton];
  EXPECT_TRUE(zero_state_consumer.hidden);

  // Re-invoking `AppSwitcherAISummarization` in zero state suppresses chips
  // again, and re-invoking a non-suppressing entry point restores them.
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetVisibleURL(GURL("https://example.com"));
  [mediator_ didTapNewChatButton];
  ASSERT_FALSE(zero_state_consumer.hidden);

  [mediator_ updateWithStartupState:app_switcher_state];
  EXPECT_TRUE(zero_state_consumer.hidden);

  [mediator_ updateWithStartupState:startup_state_];
  EXPECT_FALSE(zero_state_consumer.hidden);

  // Starting a new chat while both entry-point suppression and the
  // personalization notice are active keeps chips hidden until the notice is
  // dismissed.
  [mediator_ updateWithStartupState:app_switcher_state];
  ASSERT_TRUE(zero_state_consumer.hidden);
  [mediator_ didPresentDiscoveryBannerWithType:
                 ios::provider::GeminiDiscoveryBannerType::kPersonalization
                                conversationID:kTestConversationID];
  [mediator_ didTapNewChatButton];
  EXPECT_TRUE(zero_state_consumer.hidden);
  [mediator_ didDismissDiscoveryBannerWithType:
                 ios::provider::GeminiDiscoveryBannerType::kPersonalization
                                conversationID:kTestConversationID];
  EXPECT_FALSE(zero_state_consumer.hidden);
}

// Tests that transitioning from thinking (minimized) to responding (auto-expand
// to medium detent) dispatches `exitFullscreenWithTrigger:animated:`.
TEST_F(GeminiContainerMediatorTest, TestThinkingToRespondingExitsFullscreen) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  [mediator_ didSwitchToMode:ios::provider::GeminiViewMode::kFloaty];

  id strict_fullscreen_handler =
      OCMStrictProtocolMock(@protocol(FullscreenCommands));
  mediator_.fullscreenHandler = strict_fullscreen_handler;

  // Transitioning to thinking sets detent to minimized, so fullscreen should
  // not exit.
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:@"session"
                 conversationID:@"conv"];
  EXPECT_OCMOCK_VERIFY(strict_fullscreen_handler);

  // Transitioning to responding auto-expands to medium detent, which should
  // exit fullscreen via `fullscreenHandler`.
  OCMExpect([strict_fullscreen_handler
      exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                       animated:YES]);
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kResponding
                      sessionID:@"session"
                 conversationID:@"conv"];
  EXPECT_OCMOCK_VERIFY(strict_fullscreen_handler);
}

// Tests that `assistantContainer:didChangeDetent:` does not record collapse
// metrics before `didPresentContainer` initializes the view mode, and records
// them once presented.
TEST_F(GeminiContainerMediatorTest,
       TestDidChangeDetentDoesNotRecordMetricsBeforePresentation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});
  base::UserActionTester user_action_tester;

  // Before `didPresentContainer`, `viewMode` is `kUnknown`. Layout-driven
  // detent callbacks at `kMinimized` should not record collapse metrics.
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "MobileGeminiFloatyExpandedToCollapsed"));

  AppendActiveWebState();
  [mediator_ didPresentContainer];

  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMedium];
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "MobileGeminiFloatyCollapsedToExpanded"));

  // After `didPresentContainer` initializes `viewMode`, minimizing records the
  // collapse metric.
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "MobileGeminiFloatyExpandedToCollapsed"));
}

// Tests that `prepareForPresentation` defers presenting the container for an
// auto-submit invocation until the active page context is generated, then
// presents with that page context without regenerating it.
TEST_F(GeminiContainerMediatorTest,
       TestPrepareForPresentationWithAutoSubmitWaitsForPageContext) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");
  web_state->WasShown();

  ios::provider::ResetGemini();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  FakeGeminiContainerMediatorDelegate* mediator_delegate =
      [[FakeGeminiContainerMediatorDelegate alloc] init];
  mediator_.delegate = mediator_delegate;

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  startup_state.prepopulatedPrompt = kAutoSubmitPrompt;
  startup_state.shouldAutoSubmit = YES;
  mediator_.startupState = startup_state;

  [mediator_ prepareForPresentation];

  // The container is not presented until page context generation completes.
  EXPECT_EQ(0, mediator_delegate.readyForPresentationCallCount);
  EXPECT_EQ(nil, consumer.geminiViewController);
  EXPECT_EQ(nil, ios::provider::GetLastFloatyViewControllerConfiguration());

  FakePageContextWrapper* wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_TRUE(wrapper);
  [wrapper completeWithEmptyPageContext];

  EXPECT_EQ(1, mediator_delegate.readyForPresentationCallCount);
  EXPECT_NE(nil, consumer.geminiViewController);
  GeminiConfiguration* config =
      ios::provider::GetLastFloatyViewControllerConfiguration();
  ASSERT_TRUE(config);
  EXPECT_TRUE(config.shouldAutoSubmit);
  EXPECT_NSEQ(kAutoSubmitPrompt, config.contextualCueChipLabel);
  EXPECT_EQ(ios::provider::GeminiPageContextComputationState::kSuccess,
            config.pageContext.geminiPageContextComputationState);
  EXPECT_NE(nullptr, config.pageContext.uniquePageContext);

  // Presenting with a generated page context skips redundant page context
  // regeneration on initial presentation.
  EXPECT_EQ(wrapper, fake_page_context_wrapper_factory_.last_wrapper());
}

// Tests that `prepareForPresentation` presents an auto-submit invocation with
// partial page context when full page context generation does not complete
// before the timeout.
TEST_F(GeminiContainerMediatorTest,
       TestPrepareForPresentationWithAutoSubmitPresentsOnPageContextTimeout) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");
  web_state->SetLoading(true);
  web_state->WasShown();

  ios::provider::ResetGemini();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  FakeGeminiContainerMediatorDelegate* mediator_delegate =
      [[FakeGeminiContainerMediatorDelegate alloc] init];
  mediator_.delegate = mediator_delegate;

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  startup_state.prepopulatedPrompt = kAutoSubmitPrompt;
  startup_state.shouldAutoSubmit = YES;
  mediator_.startupState = startup_state;

  [mediator_ prepareForPresentation];
  EXPECT_EQ(0, mediator_delegate.readyForPresentationCallCount);

  task_environment_.FastForwardBy(kAutoSubmitPageContextTimeout);

  EXPECT_EQ(1, mediator_delegate.readyForPresentationCallCount);
  GeminiConfiguration* config =
      ios::provider::GetLastFloatyViewControllerConfiguration();
  ASSERT_TRUE(config);
  EXPECT_TRUE(config.shouldAutoSubmit);
  EXPECT_EQ(ios::provider::GeminiPageContextComputationState::kPending,
            config.pageContext.geminiPageContextComputationState);
}

// Tests that a pending auto-submit presentation is superseded when
// `prepareForPresentation` is called again with a new startup state.
TEST_F(GeminiContainerMediatorTest,
       TestPrepareForPresentationSupersedesPendingPresentation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");
  web_state->SetLoading(true);
  web_state->WasShown();

  ios::provider::ResetGemini();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  FakeGeminiContainerMediatorDelegate* mediator_delegate =
      [[FakeGeminiContainerMediatorDelegate alloc] init];
  mediator_.delegate = mediator_delegate;

  GeminiStartupState* auto_submit_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  auto_submit_state.prepopulatedPrompt = kAutoSubmitPrompt;
  auto_submit_state.shouldAutoSubmit = YES;
  mediator_.startupState = auto_submit_state;
  [mediator_ prepareForPresentation];
  EXPECT_EQ(0, mediator_delegate.readyForPresentationCallCount);

  // Starting a non-auto-submit flow presents immediately and supersedes the
  // pending presentation.
  mediator_.startupState = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::OverflowMenu];
  [mediator_ prepareForPresentation];
  EXPECT_EQ(1, mediator_delegate.readyForPresentationCallCount);
  GeminiConfiguration* config =
      ios::provider::GetLastFloatyViewControllerConfiguration();
  ASSERT_TRUE(config);
  EXPECT_FALSE(config.shouldAutoSubmit);

  // Elapsing the original timeout does not present again.
  task_environment_.FastForwardBy(kAutoSubmitPageContextTimeout);
  EXPECT_EQ(1, mediator_delegate.readyForPresentationCallCount);
  EXPECT_EQ(config, ios::provider::GetLastFloatyViewControllerConfiguration());
}

// Tests that switching the active tab while an auto-submit presentation is
// pending drops the presentation and dismisses the Gemini flow.
TEST_F(GeminiContainerMediatorTest, TestSwitchingTabsDropsPendingPresentation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  web::FakeWebState* first_web_state = AppendActiveWebState();
  first_web_state->SetCurrentURL(GURL("https://example.com"));
  first_web_state->SetContentsMimeType("text/html");
  first_web_state->WasShown();

  auto second_web_state = std::make_unique<web::FakeWebState>();
  second_web_state->SetBrowserState(profile_.get());
  second_web_state->SetCurrentURL(GURL("https://example.org"));
  second_web_state->SetContentsMimeType("text/html");
  second_web_state->SetLoading(true);
  second_web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  NewTabPageTabHelper::CreateForWebState(second_web_state.get());
  GeminiTabHelper::CreateForWebState(second_web_state.get(),
                                     &fake_page_context_wrapper_factory_);
  int second_index = browser_->GetWebStateList()->InsertWebState(
      std::move(second_web_state),
      WebStateList::InsertionParams::Automatic().Activate(false));

  ios::provider::ResetGemini();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  FakeGeminiContainerMediatorDelegate* mediator_delegate =
      [[FakeGeminiContainerMediatorDelegate alloc] init];
  mediator_.delegate = mediator_delegate;

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  startup_state.prepopulatedPrompt = kAutoSubmitPrompt;
  startup_state.shouldAutoSubmit = YES;
  mediator_.startupState = startup_state;
  [mediator_ prepareForPresentation];
  ASSERT_EQ(0, mediator_delegate.readyForPresentationCallCount);

  FakePageContextWrapper* first_tab_wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_TRUE(first_tab_wrapper);

  OCMExpect([mock_gemini_handler_ dismissGeminiFlowWithCompletion:nil]);
  browser_->GetWebStateList()->ActivateWebStateAt(second_index);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);

  [first_tab_wrapper completeWithEmptyPageContext];
  task_environment_.FastForwardBy(kAutoSubmitPageContextTimeout);
  EXPECT_EQ(0, mediator_delegate.readyForPresentationCallCount);
  EXPECT_EQ(nil, ios::provider::GetLastFloatyViewControllerConfiguration());
}

// Tests that a primary account change while waiting on page context drops a
// pending auto-submit presentation and force-dismisses the Gemini flow.
TEST_F(GeminiContainerMediatorTest,
       TestPrimaryAccountChangeDropsPendingPresentation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  web::FakeWebState* active_web_state = AppendActiveWebState();
  active_web_state->SetCurrentURL(GURL("https://example.com"));
  active_web_state->SetContentsMimeType("text/html");
  active_web_state->WasShown();

  ios::provider::ResetGemini();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  FakeGeminiContainerMediatorDelegate* mediator_delegate =
      [[FakeGeminiContainerMediatorDelegate alloc] init];
  mediator_.delegate = mediator_delegate;

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  startup_state.prepopulatedPrompt = kAutoSubmitPrompt;
  startup_state.shouldAutoSubmit = YES;
  mediator_.startupState = startup_state;
  [mediator_ prepareForPresentation];
  ASSERT_EQ(0, mediator_delegate.readyForPresentationCallCount);

  FakePageContextWrapper* wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_TRUE(wrapper);

  OCMExpect([mock_gemini_handler_ forceDismissGeminiFlow]);
  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);

  [wrapper completeWithEmptyPageContext];
  task_environment_.FastForwardBy(kAutoSubmitPageContextTimeout);
  EXPECT_EQ(0, mediator_delegate.readyForPresentationCallCount);
  EXPECT_EQ(nil, ios::provider::GetLastFloatyViewControllerConfiguration());
}

// Tests that a primary account change after a non-auto-submit launch becomes
// ready, but before the container is presented (e.g., while waiting on
// cross-window dismissal), force-dismisses the Gemini flow.
TEST_F(GeminiContainerMediatorTest,
       TestPrimaryAccountChangeDuringNonAutoSubmitPreparation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  FakeGeminiContainerMediatorDelegate* mediator_delegate =
      [[FakeGeminiContainerMediatorDelegate alloc] init];
  mediator_delegate.deferDidPresentContainer = YES;
  mediator_.delegate = mediator_delegate;

  mediator_.startupState = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  [mediator_ prepareForPresentation];
  ASSERT_EQ(1, mediator_delegate.readyForPresentationCallCount);

  OCMExpect([mock_gemini_handler_ forceDismissGeminiFlow]);
  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that closing the active tab drops a pending auto-submit presentation
// and dismisses the Gemini flow, whereas closing a background tab does not.
TEST_F(GeminiContainerMediatorTest, TestClosingTabDropsPendingPresentation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  web::FakeWebState* active_web_state = AppendActiveWebState();
  active_web_state->SetCurrentURL(GURL("https://example.com"));
  active_web_state->SetContentsMimeType("text/html");
  active_web_state->SetLoading(true);
  active_web_state->WasShown();

  auto background_web_state = std::make_unique<web::FakeWebState>();
  background_web_state->SetBrowserState(profile_.get());
  background_web_state->SetCurrentURL(GURL("https://example.org"));
  background_web_state->SetContentsMimeType("text/html");
  background_web_state->SetLoading(true);
  background_web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  NewTabPageTabHelper::CreateForWebState(background_web_state.get());
  GeminiTabHelper::CreateForWebState(background_web_state.get(),
                                     &fake_page_context_wrapper_factory_);
  int background_index = browser_->GetWebStateList()->InsertWebState(
      std::move(background_web_state),
      WebStateList::InsertionParams::Automatic().Activate(false));

  ios::provider::ResetGemini();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  FakeGeminiContainerMediatorDelegate* mediator_delegate =
      [[FakeGeminiContainerMediatorDelegate alloc] init];
  mediator_.delegate = mediator_delegate;

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  startup_state.prepopulatedPrompt = kAutoSubmitPrompt;
  startup_state.shouldAutoSubmit = YES;
  mediator_.startupState = startup_state;
  [mediator_ prepareForPresentation];
  ASSERT_EQ(0, mediator_delegate.readyForPresentationCallCount);

  WebStateList* web_state_list = browser_->GetWebStateList();
  // `mock_gemini_handler_` is a strict mock, so closing the background tab
  // would fail if `dismissGeminiFlowWithCompletion:` were called.
  web_state_list->CloseWebStateAt(background_index,
                                  WebStateList::ClosingReason::kUserAction);

  OCMExpect([mock_gemini_handler_ dismissGeminiFlowWithCompletion:nil]);
  web_state_list->CloseWebStateAt(web_state_list->active_index(),
                                  WebStateList::ClosingReason::kUserAction);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);

  task_environment_.FastForwardBy(kAutoSubmitPageContextTimeout);
  EXPECT_EQ(0, mediator_delegate.readyForPresentationCallCount);
  EXPECT_EQ(nil, ios::provider::GetLastFloatyViewControllerConfiguration());
}

// Tests that disconnecting the mediator while an auto-submit presentation is
// still pending cancels the presentation.
TEST_F(GeminiContainerMediatorTest, TestDisconnectCancelsPendingPresentation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");
  web_state->SetLoading(true);
  web_state->WasShown();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  FakeGeminiContainerMediatorDelegate* mediator_delegate =
      [[FakeGeminiContainerMediatorDelegate alloc] init];
  mediator_.delegate = mediator_delegate;

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  startup_state.prepopulatedPrompt = kAutoSubmitPrompt;
  startup_state.shouldAutoSubmit = YES;
  mediator_.startupState = startup_state;
  [mediator_ prepareForPresentation];
  ASSERT_EQ(0, mediator_delegate.readyForPresentationCallCount);

  [mediator_ disconnect];

  task_environment_.FastForwardBy(kAutoSubmitPageContextTimeout);
  EXPECT_EQ(0, mediator_delegate.readyForPresentationCallCount);
}

// Tests that `prepareForPresentation` dispatches
// `exitFullscreenWithTrigger:animated:` once ready to present (deferring while
// waiting on auto-submit page context), and that re-invoking via
// `updateWithStartupState:` also exits fullscreen.
TEST_F(GeminiContainerMediatorTest,
       TestPresentationAndReinvokeExitsFullscreen) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");
  web_state->WasShown();

  id strict_fullscreen_handler =
      OCMStrictProtocolMock(@protocol(FullscreenCommands));
  mediator_.fullscreenHandler = strict_fullscreen_handler;
  id mock_delegate =
      OCMProtocolMock(@protocol(GeminiContainerMediatorDelegate));
  mediator_.delegate = mock_delegate;

  GeminiStartupState* auto_submit_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  auto_submit_state.prepopulatedPrompt = kAutoSubmitPrompt;
  auto_submit_state.shouldAutoSubmit = YES;
  mediator_.startupState = auto_submit_state;

  // Waiting on page context should not exit fullscreen prematurely.
  [mediator_ prepareForPresentation];
  EXPECT_OCMOCK_VERIFY(strict_fullscreen_handler);

  __block BOOL fullscreen_exited = NO;
  __block BOOL exited_before_ready = NO;
  OCMExpect([strict_fullscreen_handler
                exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                              kForcedByCode
                                 animated:YES])
      .andDo(^(NSInvocation* invocation) {
        fullscreen_exited = YES;
      });
  OCMExpect(
      [mock_delegate geminiContainerMediatorReadyForPresentation:mediator_])
      .andDo(^(NSInvocation* invocation) {
        exited_before_ready = fullscreen_exited;
      });

  FakePageContextWrapper* wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_TRUE(wrapper);
  [wrapper completeWithEmptyPageContext];
  EXPECT_OCMOCK_VERIFY(strict_fullscreen_handler);
  EXPECT_OCMOCK_VERIFY(mock_delegate);
  EXPECT_TRUE(exited_before_ready);

  // Presenting minimized for auto-submit should not exit fullscreen again.
  [mediator_ didPresentContainer];
  EXPECT_OCMOCK_VERIFY(strict_fullscreen_handler);

  // Minimizing should not exit fullscreen.
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_OCMOCK_VERIFY(strict_fullscreen_handler);

  // Re-invoking via startup state should exit fullscreen.
  OCMExpect([strict_fullscreen_handler
      exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                       animated:YES]);
  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
  [mediator_ updateWithStartupState:startup_state_];
  EXPECT_OCMOCK_VERIFY(strict_fullscreen_handler);
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Tests that `updateWithStartupState:` skips animating to the medium detent for
// an auto-submit prompt, and falls back to medium when the prompt is empty.
TEST_F(GeminiContainerMediatorTest,
       TestUpdateWithStartupStateAutoSubmitDetent) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  GeminiStartupState* empty_prompt_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  empty_prompt_state.prepopulatedPrompt = @"";
  empty_prompt_state.shouldAutoSubmit = YES;

  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
  [mediator_ updateWithStartupState:empty_prompt_state];
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);

  GeminiStartupState* auto_submit_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  auto_submit_state.prepopulatedPrompt = kAutoSubmitPrompt;
  auto_submit_state.shouldAutoSubmit = YES;

  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium];
  [mediator_ updateWithStartupState:auto_submit_state];
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Tests that an auto-submit flow starts directly in the minimized detent
// without expanding to medium or prematurely dismissing, clears consumer
// padding, and expands to medium with accurate metrics once a response arrives.
TEST_F(GeminiContainerMediatorTest,
       TestAutoSubmitStartsMinimizedAndExpandsOnResponse) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  base::HistogramTester histogram_tester;
  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");
  web_state->WasShown();

  ios::provider::ResetGemini();

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  mediator_.consumer = consumer;
  FakeGeminiContainerMediatorDelegate* delegate =
      [[FakeGeminiContainerMediatorDelegate alloc] init];
  mediator_.delegate = delegate;

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::ContextualCueInfobar];
  startup_state.prepopulatedPrompt = kAutoSubmitPrompt;
  startup_state.shouldAutoSubmit = YES;
  mediator_.startupState = startup_state;

  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium];
  [[mock_gemini_handler_ reject] dismissGeminiFlowWithCompletion:nil];
  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized]);
  OCMExpect([mock_container_handler_ setAssistantContainerGrabberHidden:YES
                                                               animated:YES]);

  [mediator_ prepareForPresentation];
  FakePageContextWrapper* wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_TRUE(wrapper);
  [wrapper completeWithEmptyPageContext];

  EXPECT_EQ(1, delegate.readyForPresentationCallCount);
  EXPECT_FALSE(consumer.zeroState);
  EXPECT_FALSE(consumer.hasPadding);
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);

  // Layout callbacks reporting `kMinimized` right after presentation must not
  // dismiss the flow or record a collapse transition.
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_FALSE(consumer.hasPadding);
  histogram_tester.ExpectTotalCount(kFloatyViewStateTransitionHistogram, 0);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);

  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:kTestSessionID
                 conversationID:kTestConversationID];
  task_environment_.FastForwardBy(base::Seconds(2));

  // Replace the handler mock so the prior `kMedium` rejection does not block
  // the expected expansion on `kResponding`.
  mock_container_handler_ =
      OCMProtocolMock(@protocol(AssistantContainerCommands));
  mediator_.containerHandler = mock_container_handler_;
  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium]);
  OCMExpect([mock_container_handler_ setAssistantContainerGrabberHidden:NO
                                                               animated:YES]);
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kResponding
                      sessionID:kTestSessionID
                 conversationID:kTestConversationID];
  EXPECT_TRUE(consumer.hasPadding);
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);

  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMedium];
  histogram_tester.ExpectBucketCount(
      kFloatyViewStateTransitionHistogram,
      IOSGeminiViewStateTransition::kCollapsedToExpanded, 1);
  histogram_tester.ExpectTotalCount(kFloatyTimeMinimizedHistogram, 0);
}

// Tests that SDK-side account and page-loading snackbar flags are disabled on
// `GeminiConfiguration` when `IsIOSGeminiBottomSheetMigrationEnabled()` is
// true, while the page-loading histogram still records eligibility.
TEST_F(GeminiContainerMediatorTest,
       TestMigrationOpeningSnackbarConfigurationDisabledForSDK) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration,
       kAppSwitcherAISummarization, kPageActionMenu},
      {});
  base::HistogramTester histogram_tester;

  AppendActiveWebState();

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::AppSwitcherAISummarization];
  startup_state.isMismatchedAccount = YES;

  GeminiConfiguration* config =
      [mediator_ createGeminiConfigurationForActiveWebState:startup_state
                                                pageContext:nil];
  EXPECT_FALSE(config.shouldShowAccountSnackbar);
  EXPECT_FALSE(config.showPageLoadingSnackbarOnOpeningInvocation);
  histogram_tester.ExpectUniqueSample(
      kShowPageLoadingSnackbarOnOpeningInvocationHistogram, true, 1);
}

// Tests that when `IsIOSGeminiBottomSheetMigrationEnabled()` is true,
// `GeminiContainerMediator` delegates startup snackbars, page-context pending
// and container expansion signals, and reset to `snackbarManager` in order
// instead of calling the SDK snackbar APIs.
TEST_F(GeminiContainerMediatorTest,
       TestMigrationOpeningSnackbarsDelegatedToSnackbarManager) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration,
       kAppSwitcherAISummarization, kPageActionMenu},
      {});
  ios::provider::ResetGemini();

  web::FakeWebState* web_state = AppendActiveWebState();
  web_state->SetCurrentURL(GURL("https://example.com"));
  web_state->SetContentsMimeType("text/html");
  web_state->WasShown();

  id mock_snackbar_manager =
      OCMClassMock([GeminiContainerSnackbarManager class]);
  [mock_snackbar_manager setExpectationOrderMatters:YES];
  mediator_.snackbarManager = mock_snackbar_manager;

  GeminiStartupState* startup_state = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::AppSwitcherAISummarization];
  startup_state.isMismatchedAccount = YES;
  mediator_.startupState = startup_state;

  // Mirror `AssistantContainerViewController`: `animateToDetent:` synchronously
  // notifies `didChangeDetent:` after `setupInitialUIState` initializes
  // `_stateManager`.
  GeminiContainerMediator* mediator = mediator_;
  OCMExpect([mock_snackbar_manager setPageContextPending:YES]);
  OCMExpect([mock_snackbar_manager showSnackbarsForStartupState:startup_state]);
  OCMExpect(
      [mock_container_handler_
          animateAssistantContainerToDetent:AssistantContainerDetent::kMedium])
      .andDo(^(NSInvocation* invocation) {
        [mediator assistantContainer:nil
                     didChangeDetent:AssistantContainerDetent::kMedium];
      });
  OCMExpect([mock_snackbar_manager setContainerExpanded:YES]);
  [mediator_ didPresentContainer];
  EXPECT_OCMOCK_VERIFY(mock_snackbar_manager);
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);

  OCMExpect([mock_snackbar_manager setContainerExpanded:NO]);
  [mediator_ assistantContainer:nil
                didChangeDetent:AssistantContainerDetent::kMinimized];
  EXPECT_OCMOCK_VERIFY(mock_snackbar_manager);

  OCMExpect([mock_snackbar_manager setPageContextPending:YES]);
  OCMExpect([mock_snackbar_manager showSnackbarsForStartupState:startup_state]);
  // Mirror `AssistantContainerViewController`: `animateToDetent:` synchronously
  // notifies `didChangeDetent:`, so `showSnackbarsForStartupState:` must run
  // first to clear any stale queue before `setContainerExpanded:YES`.
  OCMExpect(
      [mock_container_handler_
          animateAssistantContainerToDetent:AssistantContainerDetent::kMedium])
      .andDo(^(NSInvocation* invocation) {
        [mediator assistantContainer:nil
                     didChangeDetent:AssistantContainerDetent::kMedium];
      });
  OCMExpect([mock_snackbar_manager setContainerExpanded:YES]);
  [mediator_ updateWithStartupState:startup_state];

  EXPECT_FALSE(ios::provider::WasShowAccountSnackbarCalled());
  EXPECT_THAT(
      ios::provider::GetLastShowPageLoadingSnackbarOnOpeningInvocation(),
      testing::Optional(false));
  EXPECT_OCMOCK_VERIFY(mock_snackbar_manager);
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);

  GeminiPageContext* page_context = [[GeminiPageContext alloc] init];
  page_context.geminiPageContextComputationState =
      ios::provider::GeminiPageContextComputationState::kSuccess;
  OCMExpect([mock_snackbar_manager setPageContextPending:NO]);
  [mediator_ propagatePageContext:page_context];
  EXPECT_OCMOCK_VERIFY(mock_snackbar_manager);

  // Closing the active tab clears the page-context pending signal. Clear the
  // spy's cached pointer first so closing the WebState does not leave it
  // dangling.
  shared_tabs_manager_.last_updated_active_web_state_ = nullptr;
  OCMExpect([mock_snackbar_manager setPageContextPending:NO]);
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);
  EXPECT_OCMOCK_VERIFY(mock_snackbar_manager);

  OCMExpect([mock_snackbar_manager reset]);
  [mediator_ onFloatyDismiss];
  EXPECT_OCMOCK_VERIFY(mock_snackbar_manager);
}

// Tests that `geminiLocationPermissionState` is `kFullyGranted` when
// `IsGeminiPreciseLocationEnabled()` is enabled, the Gemini precise location
// pref is on, and Chrome has OS location authorization.
TEST_F(GeminiContainerMediatorTest, TestLocationPermissionStateFullyGranted) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kGeminiPreciseLocation, kPageActionMenu}, {});

  profile_->GetPrefs()->SetBoolean(prefs::kIOSBWGPreciseLocationSetting, true);
  AppendActiveWebState();

  for (CLAuthorizationStatus status : kAuthorizedStatuses) {
    SCOPED_TRACE(testing::Message() << "CLAuthorizationStatus=" << status);
    location_authorization_status_ = status;

    GeminiConfiguration* config =
        [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                  pageContext:nil];
    ASSERT_TRUE(config);
    EXPECT_EQ(ios::provider::GeminiLocationPermissionState::kFullyGranted,
              config.geminiLocationPermissionState);
  }
}

// Tests that `geminiLocationPermissionState` is `kBWGDisabled` when
// `IsGeminiPreciseLocationEnabled()` is enabled, OS location authorization is
// granted, and the Gemini precise location pref is off.
TEST_F(GeminiContainerMediatorTest, TestLocationPermissionStateBWGDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kGeminiPreciseLocation, kPageActionMenu}, {});

  profile_->GetPrefs()->SetBoolean(prefs::kIOSBWGPreciseLocationSetting, false);
  AppendActiveWebState();

  for (CLAuthorizationStatus status : kAuthorizedStatuses) {
    SCOPED_TRACE(testing::Message() << "CLAuthorizationStatus=" << status);
    location_authorization_status_ = status;

    GeminiConfiguration* config =
        [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                  pageContext:nil];
    ASSERT_TRUE(config);
    EXPECT_EQ(ios::provider::GeminiLocationPermissionState::kBWGDisabled,
              config.geminiLocationPermissionState);
  }
}

// Tests that `geminiLocationPermissionState` is `kBWGAndOSDisabled` when
// `IsGeminiPreciseLocationEnabled()` is enabled, OS location authorization is
// not granted, and the Gemini precise location pref is off.
TEST_F(GeminiContainerMediatorTest,
       TestLocationPermissionStateBWGAndOSDisabledWhenPrefOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kGeminiPreciseLocation, kPageActionMenu}, {});

  profile_->GetPrefs()->SetBoolean(prefs::kIOSBWGPreciseLocationSetting, false);
  AppendActiveWebState();

  for (CLAuthorizationStatus status : kUnauthorizedStatuses) {
    SCOPED_TRACE(testing::Message() << "CLAuthorizationStatus=" << status);
    location_authorization_status_ = status;

    GeminiConfiguration* config =
        [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                  pageContext:nil];
    ASSERT_TRUE(config);
    EXPECT_EQ(ios::provider::GeminiLocationPermissionState::kBWGAndOSDisabled,
              config.geminiLocationPermissionState);
  }
}

// Tests that `geminiLocationPermissionState` is `kBWGAndOSDisabled` when
// `IsGeminiPreciseLocationEnabled()` is enabled and the Gemini precise location
// pref is on, but OS location authorization is not granted.
TEST_F(GeminiContainerMediatorTest,
       TestLocationPermissionStateBWGAndOSDisabledWhenPrefOnAndOSNotGranted) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kGeminiPreciseLocation, kPageActionMenu}, {});

  profile_->GetPrefs()->SetBoolean(prefs::kIOSBWGPreciseLocationSetting, true);
  AppendActiveWebState();

  for (CLAuthorizationStatus status : kUnauthorizedStatuses) {
    SCOPED_TRACE(testing::Message() << "CLAuthorizationStatus=" << status);
    location_authorization_status_ = status;

    GeminiConfiguration* config =
        [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                  pageContext:nil];
    ASSERT_TRUE(config);
    EXPECT_EQ(ios::provider::GeminiLocationPermissionState::kBWGAndOSDisabled,
              config.geminiLocationPermissionState);
  }
}

// Tests that `geminiLocationPermissionState` follows Chrome's OS location
// authorization (`kFullyGranted`) when `IsGeminiPreciseLocationEnabled()` is
// disabled, even though `prefs::kIOSBWGPreciseLocationSetting` is false.
TEST_F(GeminiContainerMediatorTest,
       TestLocationPermissionStatePreciseLocationFlagDisabledOSAuthorized) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu},
      /*disabled_features=*/{kGeminiPreciseLocation});

  profile_->GetPrefs()->SetBoolean(prefs::kIOSBWGPreciseLocationSetting, false);
  AppendActiveWebState();

  for (CLAuthorizationStatus status : kAuthorizedStatuses) {
    SCOPED_TRACE(testing::Message() << "CLAuthorizationStatus=" << status);
    location_authorization_status_ = status;

    GeminiConfiguration* config =
        [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                  pageContext:nil];
    ASSERT_TRUE(config);
    EXPECT_EQ(ios::provider::GeminiLocationPermissionState::kFullyGranted,
              config.geminiLocationPermissionState);
  }
}

// Tests that `geminiLocationPermissionState` is `kBWGAndOSDisabled` when
// `IsGeminiPreciseLocationEnabled()` is disabled and Chrome does not have OS
// location authorization.
TEST_F(GeminiContainerMediatorTest,
       TestLocationPermissionStatePreciseLocationFlagDisabledOSNotAuthorized) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu},
      /*disabled_features=*/{kGeminiPreciseLocation});

  AppendActiveWebState();

  for (CLAuthorizationStatus status : kUnauthorizedStatuses) {
    SCOPED_TRACE(testing::Message() << "CLAuthorizationStatus=" << status);
    location_authorization_status_ = status;

    GeminiConfiguration* config =
        [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                  pageContext:nil];
    ASSERT_TRUE(config);
    EXPECT_EQ(ios::provider::GeminiLocationPermissionState::kBWGAndOSDisabled,
              config.geminiLocationPermissionState);
  }
}

// Tests that `geminiLocationPermissionState` fails closed to
// `kBWGAndOSDisabled` for unrecognized `CLAuthorizationStatus` values.
TEST_F(GeminiContainerMediatorTest,
       TestLocationPermissionStateUnrecognizedOSAuthorizationFailsClosed) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kGeminiPreciseLocation, kPageActionMenu}, {});

  profile_->GetPrefs()->SetBoolean(prefs::kIOSBWGPreciseLocationSetting, true);
  AppendActiveWebState();

  constexpr CLAuthorizationStatus kUnrecognizedStatuses[] = {
      static_cast<CLAuthorizationStatus>(-1),
      static_cast<CLAuthorizationStatus>(99),
  };
  for (CLAuthorizationStatus status : kUnrecognizedStatuses) {
    SCOPED_TRACE(testing::Message() << "CLAuthorizationStatus=" << status);
    location_authorization_status_ = status;

    GeminiConfiguration* config =
        [mediator_ createGeminiConfigurationForActiveWebState:startup_state_
                                                  pageContext:nil];
    ASSERT_TRUE(config);
    EXPECT_EQ(ios::provider::GeminiLocationPermissionState::kBWGAndOSDisabled,
              config.geminiLocationPermissionState);
  }
}

// Tests that assistant container configuration is reset on initial setup,
// when leaving zero state, and when entering or leaving actuation, and is not
// reset on other UI state transitions.
TEST_F(GeminiContainerMediatorTest,
       TestResetsContainerConfigurationOnlyWhenStateCategoryChanges) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  FakeAssistantContainerCommandsHandler* fake_container_handler =
      [[FakeAssistantContainerCommandsHandler alloc] init];
  mediator_.containerHandler = fake_container_handler;

  FakeGeminiContainerConsumer* consumer =
      [[FakeGeminiContainerConsumer alloc] init];
  consumer.contentHeight = 382.4;
  consumer.actuationMinimizedDetentHeight = 80.0;
  mediator_.consumer = consumer;

  // Initial presentation in zero state resets configuration (including
  // `mediumDetentHeight` to `std::nullopt`) and then applies the zero-state
  // height.
  AppendActiveWebState();
  [mediator_ didPresentContainer];
  EXPECT_EQ(1, fake_container_handler.setLargestUndimmedDetentCallCount);
  EXPECT_EQ(std::optional<AssistantContainerDetent>(
                AssistantContainerDetent::kMinimized),
            fake_container_handler.largestUndimmedDetent);
  EXPECT_EQ(1, fake_container_handler.setMinimizedDetentHeightCallCount);
  EXPECT_EQ(std::optional<NSInteger>(kAssistantContainerMinimizedDetentHeight),
            fake_container_handler.minimizedDetentHeight);
  EXPECT_EQ(2, fake_container_handler.setMediumDetentHeightCallCount);
  EXPECT_EQ(std::optional<NSInteger>(383),
            fake_container_handler.mediumDetentHeight);

  // Leaving zero state resets configuration and clears `mediumDetentHeight`.
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:nil
                 conversationID:nil];
  EXPECT_EQ(2, fake_container_handler.setLargestUndimmedDetentCallCount);
  EXPECT_EQ(2, fake_container_handler.setMinimizedDetentHeightCallCount);
  EXPECT_EQ(3, fake_container_handler.setMediumDetentHeightCallCount);
  EXPECT_EQ(std::nullopt, fake_container_handler.mediumDetentHeight);

  // Subsequent non-actuating transitions outside zero state do not reset
  // configuration.
  [mediator_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kResponding
                      sessionID:nil
                 conversationID:nil];
  EXPECT_EQ(2, fake_container_handler.setLargestUndimmedDetentCallCount);
  EXPECT_EQ(2, fake_container_handler.setMinimizedDetentHeightCallCount);
  EXPECT_EQ(3, fake_container_handler.setMediumDetentHeightCallCount);

  // Entering actuation resets configuration to actuation values without
  // overwriting `mediumDetentHeight`.
  [mediator_ setActuationActive:YES];
  EXPECT_EQ(3, fake_container_handler.setLargestUndimmedDetentCallCount);
  EXPECT_EQ(std::optional<AssistantContainerDetent>(
                AssistantContainerDetent::kMedium),
            fake_container_handler.largestUndimmedDetent);
  EXPECT_EQ(3, fake_container_handler.setMinimizedDetentHeightCallCount);
  EXPECT_EQ(std::optional<NSInteger>(80),
            fake_container_handler.minimizedDetentHeight);
  EXPECT_EQ(3, fake_container_handler.setMediumDetentHeightCallCount);

  // Leaving actuation resets configuration back to defaults and clears
  // `mediumDetentHeight`.
  [mediator_ containerDidChangeActuationHeight:150.0];
  EXPECT_EQ(4, fake_container_handler.setMediumDetentHeightCallCount);
  [mediator_ setActuationActive:NO];
  EXPECT_EQ(4, fake_container_handler.setLargestUndimmedDetentCallCount);
  EXPECT_EQ(std::optional<AssistantContainerDetent>(
                AssistantContainerDetent::kMinimized),
            fake_container_handler.largestUndimmedDetent);
  EXPECT_EQ(4, fake_container_handler.setMinimizedDetentHeightCallCount);
  EXPECT_EQ(std::optional<NSInteger>(kAssistantContainerMinimizedDetentHeight),
            fake_container_handler.minimizedDetentHeight);
  EXPECT_EQ(5, fake_container_handler.setMediumDetentHeightCallCount);
  EXPECT_EQ(std::nullopt, fake_container_handler.mediumDetentHeight);
}

}  // namespace
