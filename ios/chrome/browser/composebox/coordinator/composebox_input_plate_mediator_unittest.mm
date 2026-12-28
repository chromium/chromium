// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/coordinator/composebox_input_plate_mediator.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <atomic>
#import <memory>
#import <string>
#import <string_view>
#import <unordered_set>
#import <vector>

#import "base/files/file.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/raw_ref.h"
#import "base/memory/ref_counted.h"
#import "base/memory/scoped_refptr.h"
#import "base/no_destructor.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "components/contextual_search/contextual_search_context_controller.h"
#import "components/contextual_search/contextual_search_service.h"
#import "components/contextual_search/contextual_search_types.h"
#import "components/contextual_search/internal/ios/composebox_query_controller_ios.h"
#import "components/contextual_search/internal/test_composebox_query_controller.h"
#import "components/contextual_search/mock_contextual_search_context_controller.h"
#import "components/contextual_search/mock_contextual_search_session_handle.h"
#import "components/contextual_tasks/public/features.h"
#import "components/lens/contextual_input.h"
#import "components/lens/lens_overlay_mime_type.h"
#import "components/omnibox/browser/mock_aim_eligibility_service.h"
#import "components/omnibox/browser/omnibox_prefs.h"
#import "components/omnibox/browser/searchbox_utils.h"
#import "components/omnibox/common/composebox_features.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "components/prefs/testing_pref_service.h"
#import "components/search_engines/search_engines_test_environment.h"
#import "components/search_engines/template_url_service.h"
#import "components/search_engines/template_url_service_test_util.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "components/variations/scoped_variations_ids_provider.h"
#import "components/variations/variations_client.h"
#import "components/version_info/channel.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_browser_agent.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_context.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_constants.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_recorder.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_constants.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_drag_and_drop_test_utils.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_input_plate_mediator+testing.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_url_loader.h"
#import "ios/chrome/browser/composebox/debugger/composebox_debugger_event.h"
#import "ios/chrome/browser/composebox/debugger/composebox_debugger_logger.h"
#import "ios/chrome/browser/composebox/menu/coordinator/composebox_menu_shared_tab.h"
#import "ios/chrome/browser/composebox/public/composebox_attachment_selection.h"
#import "ios/chrome/browser/composebox/public/composebox_focus_params.h"
#import "ios/chrome/browser/composebox/public/composebox_input_plate_controls.h"
#import "ios/chrome/browser/composebox/public/features.h"
#import "ios/chrome/browser/composebox/shared/coordinator/composebox_picker_image_result.h"
#import "ios/chrome/browser/composebox/shared/metrics/composebox_metrics_recorder.h"
#import "ios/chrome/browser/composebox/ui/composebox_input_item.h"
#import "ios/chrome/browser/composebox/ui/composebox_input_plate_consumer.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_input_state.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/fake_page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/fake_page_context_wrapper_factory.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_factory.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_availability.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/ntp/shared/metrics/home_metrics.h"
#import "ios/chrome/browser/ntp/shared/metrics/new_tab_page_metrics_constants.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/voice/model/voice_search_metrics_constants.h"
#import "ios/chrome/browser/voice/model/voice_search_navigations_tab_helper.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/url_util.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#import "third_party/omnibox_proto/searchbox_config.pb.h"
#import "ui/base/test/ios/ui_image_test_utils.h"
#import "url/gurl.h"

@interface FakeComposeboxURLLoader : NSObject <ComposeboxURLLoader>
@property(nonatomic, assign) GURL loadedURL;
@property(nonatomic, assign) BOOL prepareLoadCalled;
// Number of times `loadURLParams:` was called.
@property(nonatomic, readonly) NSUInteger loadURLCallCount;
@end

@implementation FakeComposeboxURLLoader
- (void)prepareLoadWithClientToAimMessage:
    (const lens::ClientToAimMessage&)message {
  _prepareLoadCalled = YES;
}
- (void)loadURLParams:(const UrlLoadParams&)params {
  _loadURLCallCount++;
  _loadedURL = params.web_params.url;
}
@end

// Mock delegate for the mediator.
@interface TestComposeboxInputPlateMediatorDelegate
    : NSObject <ComposeboxInputPlateMediatorDelegate>
@property(nonatomic, assign) BOOL showedSnackbarForItemUploadDidFail;
@property(nonatomic, assign) NSUInteger reloadAutocompleteCallCount;
@property(nonatomic, assign) BOOL lastReloadAutocompleteRestarting;
// The mediator's input state when suggestions were last reloaded.
@property(nonatomic, assign) std::optional<contextual_search::InputState>
    lastReloadInputState;
@property(nonatomic, weak) ComposeboxInputPlateMediator* mediator;
@property(nonatomic, strong) ComposeboxUIInputState* lastDelegateUIInputState;
@property(nonatomic, assign) NSUInteger uiStateUpdateCallCount;
@end

@implementation TestComposeboxInputPlateMediatorDelegate
- (void)reloadAutocompleteSuggestionsRestarting:(BOOL)restart {
  _reloadAutocompleteCallCount++;
  _lastReloadAutocompleteRestarting = restart;
  _lastReloadInputState = [self.mediator inputState];
}
- (void)refineWithText:(NSString*)text {
}
- (void)showAttachmentLimitError {
}
- (void)showSnackbarForItemUploadDidFail {
  _showedSnackbarForItemUploadDidFail = YES;
}
- (void)inputStateManagerDidUpdateUIState {
  _uiStateUpdateCallCount++;
  _lastDelegateUIInputState = [self.mediator currentUIInputState];
}
@end

// Mock consumer for the mediator.
@interface TestComposeboxInputPlateConsumer
    : NSObject <ComposeboxInputPlateConsumer>

// Plus menu actions.
@property(nonatomic, readonly) bool createImageHidden;
@property(nonatomic, readonly) bool createImageDisabled;
@property(nonatomic, readonly) bool canvasHidden;
@property(nonatomic, readonly) bool deepSearchHidden;

// Stored items for testing.
@property(nonatomic, strong) NSArray<ComposeboxInputItem*>* items;

// Number of times `updateState:forItemWithIdentifier:` was called.
@property(nonatomic, readonly) NSUInteger updateStateCallCount;

// Whether a send is pending, as last set by the mediator.
@property(nonatomic, assign) BOOL sendPending;

// Whether the given control(s) are shown.
- (BOOL)showsControls:(ComposeboxInputPlateControls)controls;

@end

@implementation TestComposeboxInputPlateConsumer {
  ComposeboxInputPlateControls _visibleControls;
}

- (void)setItems:(NSArray<ComposeboxInputItem*>*)items {
  _items = items;
}
- (void)updateState:(ComposeboxInputItemState)state
    forItemWithIdentifier:(const base::UnguessableToken&)identifier {
  _updateStateCallCount++;
}
- (void)setUIInputState:(ComposeboxUIInputState*)state {
  using enum ComposeboxMode;
  _createImageHidden =
      state.allowedTools.find(kImageGeneration) == state.allowedTools.end();
  _createImageDisabled =
      state.disabledTools.find(kImageGeneration) != state.disabledTools.end();
  _canvasHidden = state.allowedTools.find(kCanvas) == state.allowedTools.end();
  _deepSearchHidden =
      state.allowedTools.find(kDeepSearch) == state.allowedTools.end();
}
- (void)setCompact:(BOOL)compact {
}

- (void)updateVisibleControls:(ComposeboxInputPlateControls)visibleControls {
  _visibleControls = visibleControls;
}

- (BOOL)showsControls:(ComposeboxInputPlateControls)controls {
  return (_visibleControls & controls) != ComposeboxInputPlateControls::kNone;
}

- (void)updatePreferredContentSizeForNewTextFieldHeight {
}

- (void)disableSending:(BOOL)disableSending {
}

@end

// Fake debugger logger that records the logged events.
@interface FakeComposeboxDebuggerLogger : NSObject <ComposeboxDebuggerLogger>

// Returns the number of logged `QueryAttachment` events of type `event`.
- (NSUInteger)countForQueryAttachmentEvent:
    (composebox_debugger::event::QueryAttachment)event;

@end

@implementation FakeComposeboxDebuggerLogger {
  NSCountedSet<NSString*>* _eventDescriptions;
}

- (instancetype)init {
  self = [super init];
  if (self) {
    _eventDescriptions = [[NSCountedSet alloc] init];
  }
  return self;
}

- (void)logEvent:(ComposeboxDebuggerEvent*)event {
  [_eventDescriptions addObject:event.eventDescription];
}

- (NSUInteger)countForQueryAttachmentEvent:
    (composebox_debugger::event::QueryAttachment)event {
  // `ComposeboxDebuggerEvent` only exposes its type through its description, so
  // match the description of a reference event of the same type.
  ComposeboxDebuggerEvent* referenceEvent = [ComposeboxDebuggerEvent
      queryAttachmentEvent:event
                  withType:composebox_debugger::AttachmentType::kUnknown
                     title:@""];
  return [_eventDescriptions countForObject:referenceEvent.eventDescription];
}

@end

namespace {

// The URL of a page whose context can be extracted.
constexpr std::string_view kExtractablePageURL = "https://www.example.com/";

// The MIME type of an HTML page.
constexpr std::string_view kHTMLMimeType = "text/html";

// Maximum number of inputs allowed by the searchbox config, so that the
// server-side input state does not block attachments.
constexpr int kMaxTotalInputs = 5;

// How long a send waits for a lazily uploaded auto-added tab before dropping
// it. Matches `kLazyTabUploadTimeout` in the mediator.
constexpr base::TimeDelta kLazyTabUploadTimeout = base::Seconds(10);

class TestContextualSearchSessionHandle
    : public contextual_search::MockContextualSearchSessionHandle {
 public:
  TestContextualSearchSessionHandle() {
    ON_CALL(*this, DeleteFile)
        .WillByDefault([this](const base::UnguessableToken& file_token) {
          return ContextualSearchSessionHandle::DeleteFile(file_token);
        });
    ON_CALL(*this, RemoveUploadedContextToken)
        .WillByDefault([this](const base::UnguessableToken& file_token) {
          return ContextualSearchSessionHandle::RemoveUploadedContextToken(
              file_token);
        });
    ON_CALL(*this, OnTabClosedOrNavigated)
        .WillByDefault([this](SessionID tab_session_id,
                              std::optional<GURL> current_url,
                              std::optional<std::string> current_title) {
          return ContextualSearchSessionHandle::OnTabClosedOrNavigated(
              tab_session_id, std::move(current_url), std::move(current_title));
        });
  }

  MOCK_METHOD(void, SetIsBackgrounded, (bool), (override));
  MOCK_METHOD(bool, DeleteFile, (const base::UnguessableToken&), (override));
  MOCK_METHOD(bool,
              RemoveUploadedContextToken,
              (const base::UnguessableToken&),
              (override));
  MOCK_METHOD(std::vector<base::UnguessableToken>,
              OnTabClosedOrNavigated,
              (SessionID, std::optional<GURL>, std::optional<std::string>),
              (override));
};

class ComposeboxInputPlateMediatorTest : public PlatformTest {
 public:
  ComposeboxInputPlateMediatorTest()
      : ComposeboxInputPlateMediatorTest(
            web::WebTaskEnvironment::TimeSource::DEFAULT) {}

 protected:
  explicit ComposeboxInputPlateMediatorTest(
      web::WebTaskEnvironment::TimeSource time_source)
      : scoped_variations_ids_provider_(
            variations::VariationsIdsProvider::Mode::kUseSignedInState),
        task_environment_(time_source) {}
  void SetUp() override {
    PlatformTest::SetUp();
    omnibox::RegisterProfilePrefs(pref_service_.registry());
    contextual_search::ContextualSearchService::RegisterProfilePrefs(
        pref_service_.registry());
    AimEligibilityService::RegisterProfilePrefs(pref_service_.registry());
    profile_ = TestProfileIOS::Builder().Build();
    shared_url_loader_factory_ = test_factory_.GetSafeWeakWrapper();
    fake_variations_client_ = std::make_unique<FakeVariationsClient>();
    service_ = std::make_unique<contextual_search::ContextualSearchService>(
        nullptr, shared_url_loader_factory_, template_url_service(),
        fake_variations_client_.get(), version_info::Channel::STABLE, "en-US",
        /*tab_validator=*/nullptr,
        base::BindRepeating(
            [](std::optional<size_t>,
               base::OnceCallback<void(std::vector<std::string>)>) {}));
    auto config_params = std::make_unique<
        contextual_search::ContextualSearchContextController::ConfigParams>();
    static base::NoDestructor<network::TestURLLoaderFactory>
        test_url_loader_factory;

    web_state_list_delegate_ = std::make_unique<FakeWebStateListDelegate>();
    web_state_list_ =
        std::make_unique<WebStateList>(web_state_list_delegate_.get());
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state_list_->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::AtIndex(0).Activate());

    searchbox_config_.Clear();
    aim_eligibility_service_ =
        std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
            pref_service_, template_url_service(),
            test_url_loader_factory->GetSafeWeakWrapper(),
            IdentityManagerFactory::GetForProfile(profile_.get()));

    ON_CALL(*aim_eligibility_service_,
            RegisterEligibilityChangedCallback(testing::_))
        .WillByDefault([this](base::RepeatingClosure callback) {
          this->aim_eligibility_callback_ = callback;
          return base::CallbackListSubscription();
        });
    ON_CALL(*aim_eligibility_service_, GetMostRecentResponse())
        .WillByDefault(testing::ReturnRef(aim_eligibility_response_));

    omnibox::RuleSet* rule_set = searchbox_config_.mutable_rule_set();
    rule_set->set_max_total_inputs(kMaxTotalInputs);
    for (omnibox::InputType input_type :
         {omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
          omnibox::InputType::INPUT_TYPE_LENS_FILE,
          omnibox::InputType::INPUT_TYPE_BROWSER_TAB}) {
      searchbox_config_.add_input_type_configs()->set_input_type(input_type);
      omnibox::InputTypeRule* input_rule = rule_set->add_input_type_rules();
      input_rule->set_input_type(input_type);
      input_rule->set_max_instance(kMaxTotalInputs);
      input_rule->set_allow_all_input_types(true);
    }
    ForwardSearchboxConfig();

    auto session_handle = service_->CreateSession(
        std::move(config_params),
        contextual_search::ContextualSearchSource::kUnknown,
        /*invocation_source=*/std::nullopt);
    // Check the search content sharing settings to notify the session handle
    // that the client is properly checking the pref value.
    session_handle->CheckSearchContentSharingSettings(&pref_service_);
    mediator_ =
        CreateMediator(std::move(session_handle), ComposeboxEntrypoint::kOther);
    consumer_ = [[TestComposeboxInputPlateConsumer alloc] init];
    mediator_.consumer = consumer_;

    template_url_service()->Load();
    TemplateURLServiceLoadWaiter waiter;
    waiter.WaitForLoadComplete(*template_url_service());
    EnableInputPlateFeatures({});
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    consumer_ = nil;
    aim_eligibility_service_.reset();
    service_.reset();
    fake_variations_client_.reset();
    shared_url_loader_factory_.reset();
    web_state_list_.reset();
    web_state_list_delegate_.reset();
    profile_.reset();
    PlatformTest::TearDown();
  }

 protected:
  struct InputPlateFeatures {
    bool aimNudge;
  };

  // `PageContextWrapperFactory` implementation that records weak references to
  // created `FakePageContextWrapper` instances without retaining them, so tests
  // can verify when the mediator releases an in-flight wrapper.
  class RecordingFakePageContextWrapperFactory final
      : public PageContextWrapperFactory {
   public:
    explicit RecordingFakePageContextWrapperFactory(
        std::vector<__weak PageContextWrapper*>& started_wrappers)
        : started_wrappers_(started_wrappers) {}

    // PageContextWrapperFactory:
    PageContextWrapper* Create(web::WebState* web_state,
                               PageContextWrapperConfig config,
                               CompletionCallback completion) final {
      FakePageContextWrapper* wrapper = [[FakePageContextWrapper alloc]
            initWithWebState:web_state
                      config:std::move(config)
          completionCallback:std::move(completion)];
      started_wrappers_->push_back(wrapper);
      return wrapper;
    }

   private:
    const raw_ref<std::vector<__weak PageContextWrapper*>> started_wrappers_;
  };

  TemplateURLService* template_url_service() {
    return search_engines_test_environment_.template_url_service();
  }

  void SetDSEGoogle(bool isGoogleDSE) {
    TemplateURLService* template_url_service = this->template_url_service();
    TemplateURLData data;

    if (isGoogleDSE) {
      data.SetURL("https://www.google.com/search?q={searchTerms}");
      data.safe_for_autoreplace = true;
      data.prepopulate_id = 1;
    } else {
      data.SetURL("https://www.bing.com/search?q={searchTerms}");
      data.safe_for_autoreplace = false;
      data.prepopulate_id = 2;
    }

    TemplateURL* template_url =
        template_url_service->Add(std::make_unique<TemplateURL>(data));
    template_url_service->SetUserSelectedDefaultSearchProvider(template_url);
  }

  void SetAIMEligible(bool AIMEligible) {
    EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
        .WillRepeatedly(testing::Return(AIMEligible));
    EXPECT_CALL(*aim_eligibility_service_, IsFuseboxEligible())
        .WillRepeatedly(testing::Return(AIMEligible));
  }

  // Marks `web_state` as loading so that page context extraction for it stays
  // pending, as the mediator waits for a tab to load before extracting its
  // content (see `-attachWebState:identifier:isCached:`). This keeps the
  // attached tab item from being removed by a failed extraction, and lets the
  // test drive the extraction result itself, if needed, via
  // `handlePageContextResponse:webState:identifier:` or
  // `handleFailedAttachment:`.
  void KeepPageContextExtractionPending(web::FakeWebState* web_state) {
    web_state->SetLoading(true);
  }

  // Configures `web_state` with an extractable URL and MIME type so that it is
  // eligible for Co-browse auto-attachment.
  void PrepareForAutoAttachment(web::FakeWebState* web_state) {
    web_state->SetVisibleURL(GURL(kExtractablePageURL));
    web_state->SetContentsMimeType(std::string(kHTMLMimeType));
  }

  // Stubs page context extraction so that each `PageContextWrapper` created by
  // the mediator stays in flight for as long as the mediator owns it. Records
  // the wrappers weakly, in creation order, in `started_page_context_wrappers_`
  // so that tests can check whether the mediator still owns them.
  void StubPageContextExtraction() {
    page_context_wrapper_factory_ = &fake_page_context_wrapper_factory_;
    [mediator_
        setPageContextWrapperFactoryForTesting:page_context_wrapper_factory_];
  }

  // Makes `session` reference the context token it creates in queries until the
  // token is deleted, like the real
  // `ContextualSearchSessionHandle::CreateContextToken()`.
  void TrackUploadedContextToken(TestContextualSearchSessionHandle* session,
                                 const base::UnguessableToken& token) {
    ON_CALL(*session, CreateContextToken()).WillByDefault([session, token]() {
      session->GetUploadedContextTokensForTesting().push_back(token);
      return token;
    });
  }

  // Expects `controller` to create one Client to AIM request, whose file tokens
  // don't include `token`.
  void ExpectClientToAimRequestWithoutToken(
      contextual_search::MockContextualSearchContextController& controller,
      const base::UnguessableToken& token) {
    EXPECT_CALL(controller, CreateClientToAimRequest(testing::_))
        .WillOnce([token](const std::unique_ptr<
                          contextual_search::ContextualSearchContextController::
                              CreateClientToAimRequestInfo>& info) {
          EXPECT_THAT(info->file_tokens,
                      testing::Not(testing::Contains(token)));
          return lens::ClientToAimMessage();
        });
  }

  // Outcome of `RemoveSubmittedTabAndSendAIMFollowup()`.
  struct SubmittedTabRemovalResult {
    // Whether the tab was removed from the input items.
    bool removed_from_ui = false;
    // Whether the session marked the tab as deselected.
    bool deselected_in_session = false;
    // Whether the session still tracks the tab as submitted context.
    bool persisted_in_session = false;
    // Whether the follow-up created a Client to AIM request.
    bool follow_up_sent = false;
    // The removed contexts of the follow-up's Client to AIM request.
    std::vector<lens::LensOverlayRequestId> removed_contexts;
  };

  // Creates a Co-browse mediator whose session already submitted the active
  // tab, with `request_id`, in a previous query. Then removes the tab from
  // Shared tabs, sends a follow-up, and returns the outcome.
  SubmittedTabRemovalResult RemoveSubmittedTabAndSendAIMFollowup(
      const lens::LensOverlayRequestId& request_id) {
    SetAIMEligible(true);
    SetDSEGoogle(true);
    ForwardSearchboxConfig();
    web::FakeWebState* active_web_state =
        static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
    PrepareForAutoAttachment(active_web_state);
    const SessionID tab_session_id =
        active_web_state->GetUniqueIdentifier().ToSessionID();

    auto mock_session = std::make_unique<
        testing::NiceMock<TestContextualSearchSessionHandle>>();
    TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
    testing::NiceMock<contextual_search::MockContextualSearchContextController>
        mock_controller;
    ON_CALL(*raw_mock_session, GetController())
        .WillByDefault(testing::Return(&mock_controller));

    // Simulates the upload of the tab, submitted in a previous query.
    const base::UnguessableToken server_token =
        base::UnguessableToken::Create();
    contextual_search::FileInfo file_info;
    file_info.file_token = server_token;
    file_info.mime_type = lens::MimeType::kAnnotatedPageContent;
    file_info.tab_session_id = tab_session_id;
    file_info.tab_url = GURL(kExtractablePageURL);
    file_info.tab_title = "Example";
    file_info.request_id = request_id;
    ON_CALL(mock_controller, GetFileInfo(server_token))
        .WillByDefault(testing::Return(&file_info));
    raw_mock_session->SetPersistedTabs(
        {{tab_session_id, {server_token, request_id}}});

    ComposeboxInputPlateMediator* mediator =
        CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kCobrowse,
                       ComposeboxMode::kAIM);
    TestComposeboxInputPlateConsumer* consumer =
        [[TestComposeboxInputPlateConsumer alloc] init];
    mediator.consumer = consumer;
    FakeComposeboxURLLoader* url_loader =
        [[FakeComposeboxURLLoader alloc] init];
    mediator.URLLoader = url_loader;
    base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
      [mediator disconnect];
    }));

    // Hands the submitted tab over to the Co-browse mediator so that it shows
    // in Shared tabs, as `AssistantAIMCoordinator` does with the tabs attached
    // to the query that opened Co-browse.
    ComposeboxInputItem* submitted_tab = [[ComposeboxInputItem alloc]
        initWithComposeboxInputItemType:ComposeboxInputItemType::
                                            kComposeboxInputItemTypeTab
                                 source:ComposeboxInputItemSource::kCurrentTab];
    submitted_tab.title = @"Example";
    submitted_tab.tabURL = GURL(kExtractablePageURL);
    submitted_tab.webStateID = active_web_state->GetUniqueIdentifier();
    submitted_tab.serverToken = server_token;
    submitted_tab.state = ComposeboxInputItemState::kLoaded;
    ComposeboxFocusParams* focus_params = [[ComposeboxFocusParams alloc]
        initWithEntrypoint:ComposeboxEntrypoint::kCobrowse];
    focus_params.attachedTabItems = @[ submitted_tab ];
    [mediator applyFocusParams:focus_params];
    EXPECT_EQ(consumer.items.count, 1U);

    [mediator removeSharedTabWithInputItemIdentifier:submitted_tab.identifier];

    SubmittedTabRemovalResult result;
    result.removed_from_ui = consumer.items.count == 0;
    result.deselected_in_session =
        raw_mock_session->deselected_tabs_urls().contains(tab_session_id);
    result.persisted_in_session =
        raw_mock_session->GetPersistedTabs().contains(tab_session_id);

    EXPECT_CALL(mock_controller, CreateClientToAimRequest(testing::_))
        .WillOnce(
            [&result](const std::unique_ptr<
                      contextual_search::ContextualSearchContextController::
                          CreateClientToAimRequestInfo>& info) {
              result.follow_up_sent = true;
              result.removed_contexts = info->removed_contexts;
              return lens::ClientToAimMessage();
            });
    [mediator sendAIMFollowup:@"followup query"];
    return result;
  }

  // Returns whether the `index`-th `PageContextWrapper` recorded by
  // `StubPageContextExtraction()` is still alive.
  bool IsPageContextWrapperAlive(size_t index) const {
    return started_page_context_wrappers_[index] != nil;
  }

  // Inserts a new tab after the existing ones, without activating it, and
  // returns it.
  web::FakeWebState* InsertBackgroundWebState() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web::FakeWebState* web_state_ptr = web_state.get();
    web_state_list_->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::AtIndex(web_state_list_->count()));
    return web_state_ptr;
  }

  // Returns the `omnibox::ToolMode` corresponding to `mode`.
  omnibox::ToolMode ToolModeForComposeboxMode(ComposeboxMode mode) {
    switch (mode) {
      case ComposeboxMode::kAIM:
        return omnibox::ToolMode::TOOL_MODE_AIM;
      case ComposeboxMode::kImageGeneration:
        return omnibox::ToolMode::TOOL_MODE_IMAGE_GEN;
      case ComposeboxMode::kCanvas:
        return omnibox::ToolMode::TOOL_MODE_CANVAS;
      case ComposeboxMode::kDeepSearch:
        return omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH;
      case ComposeboxMode::kPTM:
        return omnibox::ToolMode::TOOL_MODE_GEMINI_PRO;
      case ComposeboxMode::kRegularSearch:
        return omnibox::ToolMode::TOOL_MODE_UNSPECIFIED;
    }
  }

  // Writes `contents` to `file_name` inside `temp_dir` (creating it if needed)
  // and returns the corresponding file URL.
  NSURL* WriteTempFile(base::ScopedTempDir& temp_dir,
                       std::string_view file_name,
                       std::string_view contents) {
    if (!temp_dir.IsValid()) {
      EXPECT_TRUE(temp_dir.CreateUniqueTempDir());
    }
    base::FilePath file_path = temp_dir.GetPath().AppendASCII(file_name);
    EXPECT_TRUE(base::WriteFile(file_path, contents));
    return [NSURL fileURLWithPath:base::SysUTF8ToNSString(file_path.value())];
  }

  // Writes a test PNG image inside `temp_dir` and returns a selection with that
  // image in `files`.
  ComposeboxAttachmentSelection* CreateImageFileAttachmentSelection(
      base::ScopedTempDir& temp_dir) {
    UIImage* image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
        CGSizeMake(4, 4), UIColor.whiteColor);
    NSData* png_data = UIImagePNGRepresentation(image);
    EXPECT_TRUE(png_data);
    NSURL* image_url =
        WriteTempFile(temp_dir, "picked_photo.png",
                      std::string_view(static_cast<const char*>(png_data.bytes),
                                       png_data.length));
    return [[ComposeboxAttachmentSelection alloc]
        initWithTabSelection:{}
                      images:@[]
                       files:@[ image_url ]
                  driveItems:@[]];
  }

  // Creates a `ComposeboxInputPlateMediator` configured with `session`,
  // `entrypoint`, and `mode`. The caller is responsible for calling
  // `-disconnect` on the returned mediator before teardown.
  ComposeboxInputPlateMediator* CreateMediator(
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle> session,
      ComposeboxEntrypoint entrypoint = ComposeboxEntrypoint::kCobrowse,
      ComposeboxMode mode = ComposeboxMode::kRegularSearch,
      CobrowseBrowserAgent* cobrowse_browser_agent = nullptr,
      id<BrowserCoordinatorCommands> browser_coordinator_handler = nil,
      id<SceneCommands> scene_handler = nil) {
    ComposeboxInputPlateMediator* mediator =
        [[ComposeboxInputPlateMediator alloc]
            initWithContextualSearchSession:std::move(session)
                               webStateList:web_state_list_.get()
                              faviconLoader:nullptr
                     persistTabContextAgent:nullptr
                                isIncognito:NO
                         templateURLService:template_url_service()
                      aimEligibilityService:aim_eligibility_service_.get()
                                prefService:&pref_service_
                                    profile:profile_.get()
                       cobrowseBrowserAgent:cobrowse_browser_agent
                  browserCoordinatorHandler:browser_coordinator_handler
                               sceneHandler:scene_handler
                                 entrypoint:entrypoint];
    [mediator
        setPageContextWrapperFactoryForTesting:page_context_wrapper_factory_];
    if (mode != ComposeboxMode::kRegularSearch) {
      [mediator setToolMode:ToolModeForComposeboxMode(mode)];
      EXPECT_EQ([mediator composeboxMode], mode);
    }
    return mediator;
  }

  // Creates a `ComposeboxInputPlateMediator` configured with `entrypoint` and
  // `mode`. Creates a backing contextual search session when `mode` requires
  // server input state initialization. The caller is responsible for calling
  // `-disconnect` on the returned mediator before teardown.
  ComposeboxInputPlateMediator* CreateMediator(
      ComposeboxEntrypoint entrypoint = ComposeboxEntrypoint::kCobrowse,
      ComposeboxMode mode = ComposeboxMode::kRegularSearch) {
    std::unique_ptr<contextual_search::ContextualSearchSessionHandle> session;
    if (mode != ComposeboxMode::kRegularSearch) {
      auto config_params = std::make_unique<
          contextual_search::ContextualSearchContextController::ConfigParams>();
      session = service_->CreateSession(
          std::move(config_params),
          contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
      session->CheckSearchContentSharingSettings(&pref_service_);
    }
    return CreateMediator(std::move(session), entrypoint, mode);
  }

  void SetCreateImageEligible(bool createImagesEligible,
                              bool add_tool_rule = true) {
    if (createImagesEligible) {
      SetToolAllowed(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN, add_tool_rule);
    }

    ForwardSearchboxConfig();
  }

  void SetCanvasEligible(bool canvasEligible) {
    if (canvasEligible) {
      SetToolAllowed(omnibox::ToolMode::TOOL_MODE_CANVAS);
    }
    ForwardSearchboxConfig();
  }

  void SetDeepSearchEligible(bool deepSearchEligible) {
    if (deepSearchEligible) {
      SetToolAllowed(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
    }
    ForwardSearchboxConfig();
  }

  void SetOmniboxText(const std::u16string& text) {
    [mediator_ omniboxDidChangeText:text
                      isSearchQuery:NO
                userInputInProgress:NO];
  }

  void SetToolAllowed(omnibox::ToolMode tool, bool add_tool_rule = true) {
    auto* tool_config = searchbox_config_.add_tool_configs();
    tool_config->set_tool(tool);
    tool_config->set_menu_label("Tool");

    if (add_tool_rule) {
      auto* rule = tool_config->mutable_rule();
      rule->set_tool(tool);
      rule->set_allow_all_input_types(true);
    }
  }

  void ForwardSearchboxConfig() {
    EXPECT_CALL(*aim_eligibility_service_, GetSearchboxConfig())
        .WillRepeatedly(testing::Return(&searchbox_config_));
    if (aim_eligibility_callback_) {
      aim_eligibility_callback_.Run();
    }
  }

  void EraseOmniboxText() { SetOmniboxText(u""); }

  void EnableInputPlateFeatures(InputPlateFeatures features) {
    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    // Matches the Co-browse field trial config, which enables tab deselection
    // so that removed submitted tabs are reported to AIM.
    enabled_features.push_back(omnibox::kContextManagementInComposebox);

    if (features.aimNudge) {
      enabled_features.push_back(kComposeboxAIMNudge);
    } else {
      disabled_features.push_back(kComposeboxAIMNudge);
    }

    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_;
  web::WebTaskEnvironment task_environment_;
  TestingPrefServiceSimple pref_service_;
  base::RepeatingClosure aim_eligibility_callback_;
  std::unique_ptr<TestProfileIOS> profile_;
  network::TestURLLoaderFactory test_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory_;
  std::unique_ptr<FakeVariationsClient> fake_variations_client_;
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  std::unique_ptr<contextual_search::ContextualSearchService> service_;
  omnibox::AimEligibilityResponse aim_eligibility_response_;
  std::unique_ptr<testing::NiceMock<MockAimEligibilityService>>
      aim_eligibility_service_;
  std::unique_ptr<FakeWebStateListDelegate> web_state_list_delegate_;
  std::unique_ptr<WebStateList> web_state_list_;
  TestComposeboxInputPlateConsumer* consumer_;
  // The `PageContextWrapper`s whose extraction started, in creation order.
  // Weak, so that they only stay alive while the mediator owns them.
  std::vector<__weak PageContextWrapper*> started_page_context_wrappers_;
  RecordingFakePageContextWrapperFactory fake_page_context_wrapper_factory_{
      started_page_context_wrappers_};
  // Factory used to stub page context extraction when non-null. See
  // `StubPageContextExtraction()`.
  raw_ptr<PageContextWrapperFactory> page_context_wrapper_factory_ = nullptr;
  ComposeboxInputPlateMediator* mediator_;
  base::test::ScopedFeatureList scoped_feature_list_;
  omnibox::SearchboxConfig searchbox_config_;
};

TEST_F(ComposeboxInputPlateMediatorTest, ShowsSendButtonWithAttachments) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  EraseOmniboxText();
  EXPECT_FALSE([consumer_ showsControls:ComposeboxInputPlateControls::kSend]);
  UIImage* image = [[UIImage alloc] init];
  NSItemProvider* provider = [[NSItemProvider alloc] initWithObject:image];
  [mediator_
      processImageItemProvider:provider
                       assetID:@"123"
                        source:ComposeboxInputItemSource::kGalleryPicker];
  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kSend]);
}

// Tests that with Voice Plate Phase 1 enabled, the mic stays visible alongside
// Send when attachments are present and there is no typed text, and hides once
// the user types.
TEST_F(ComposeboxInputPlateMediatorTest,
       ShowsMicAlongsideSendWithAttachmentsWhenVoicePlateEnabled) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeature(kVoiceSearchEvolutionPhase1);
  SetAIMEligible(true);
  SetDSEGoogle(true);
  EraseOmniboxText();

  UIImage* image = [[UIImage alloc] init];
  NSItemProvider* provider = [[NSItemProvider alloc] initWithObject:image];
  [mediator_
      processImageItemProvider:provider
                       assetID:@"123"
                        source:ComposeboxInputItemSource::kGalleryPicker];

  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kSend]);
  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kVoice]);
  EXPECT_FALSE([consumer_ showsControls:ComposeboxInputPlateControls::kLens]);
  EXPECT_FALSE(
      [consumer_ showsControls:ComposeboxInputPlateControls::kQRScanner]);

  SetOmniboxText(u"some text");
  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kSend]);
  EXPECT_FALSE([consumer_ showsControls:ComposeboxInputPlateControls::kVoice]);

  EraseOmniboxText();
  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kSend]);
  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kVoice]);
}

// Tests that in Cobrowse, the mic stays hidden when attachments are added even
// with Voice Plate Phase 1 enabled.
TEST_F(ComposeboxInputPlateMediatorTest,
       HidesMicWithAttachmentsInCobrowseWhenVoicePlateEnabled) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndEnableFeature(kVoiceSearchEvolutionPhase1);
  [mediator_ disconnect];
  SetAIMEligible(true);
  SetDSEGoogle(true);
  mediator_ =
      CreateMediator(ComposeboxEntrypoint::kCobrowse, ComposeboxMode::kAIM);
  mediator_.consumer = consumer_;
  EraseOmniboxText();

  UIImage* image = [[UIImage alloc] init];
  NSItemProvider* provider = [[NSItemProvider alloc] initWithObject:image];
  [mediator_
      processImageItemProvider:provider
                       assetID:@"123"
                        source:ComposeboxInputItemSource::kGalleryPicker];

  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kSend]);
  EXPECT_FALSE([consumer_ showsControls:ComposeboxInputPlateControls::kVoice]);
}

// Tests that, with dynamic AIM fulfillment, an image in regular search keeps
// the input plate expanded with the Send button and without the AI Mode pill.
TEST_F(ComposeboxInputPlateMediatorTest,
       DynamicAimFulfillmentKeepsImageInExpandedRegularSearch) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures({omnibox::kDynamicAimFulfillment},
                                        {kComposeboxAIMNudge});
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ForwardSearchboxConfig();
  SetOmniboxText(u"some text");

  UIImage* image = [[UIImage alloc] init];
  NSItemProvider* provider = [[NSItemProvider alloc] initWithObject:image];
  [mediator_
      processImageItemProvider:provider
                       assetID:@"123"
                        source:ComposeboxInputItemSource::kGalleryPicker];

  EXPECT_TRUE(
      [consumer_ showsControls:ComposeboxInputPlateControls::kLeadingImage]);
  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kSend]);
  EXPECT_FALSE([consumer_ showsControls:ComposeboxInputPlateControls::kAIM]);
}

// Tests that, with dynamic AIM fulfillment, closing Create Images reloads the
// suggestions once the input state has left the tool.
TEST_F(ComposeboxInputPlateMediatorTest,
       DynamicAimFulfillmentClosingToolReloadsSuggestionsWithoutTool) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures({omnibox::kDynamicAimFulfillment},
                                        {kComposeboxAIMNudge});
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetCreateImageEligible(true);
  TestComposeboxInputPlateMediatorDelegate* delegate =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  delegate.mediator = mediator_;
  mediator_.delegate = delegate;
  [mediator_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN
           activationSource:AiModeActivationSource::kToolMenu];
  ASSERT_EQ([mediator_ inputState]->active_tool,
            omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  [mediator_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN
           activationSource:AiModeActivationSource::kToolMenu];

  ASSERT_TRUE(delegate.lastReloadInputState.has_value());
  EXPECT_EQ(delegate.lastReloadInputState->active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

// Tests that, with dynamic AIM fulfillment, accepting a search suggestion with
// an image in regular search keeps the image rather than loading the plain
// suggestion URL.
TEST_F(ComposeboxInputPlateMediatorTest,
       DynamicAimFulfillmentSearchSuggestionKeepsAttachments) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures({omnibox::kDynamicAimFulfillment}, {});
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ForwardSearchboxConfig();
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator_.URLLoader = fake_loader;
  NSItemProvider* provider =
      [[NSItemProvider alloc] initWithObject:[[UIImage alloc] init]];
  [mediator_
      processImageItemProvider:provider
                       assetID:@"123"
                        source:ComposeboxInputItemSource::kGalleryPicker];

  GURL suggestion_url("https://www.google.com/search?q=query");
  [mediator_ omniboxDidAcceptText:u"query"
                   destinationURL:suggestion_url
                    URLLoadParams:UrlLoadParams::InCurrentTab(suggestion_url)
                     isSearchType:YES];

  EXPECT_NE(fake_loader.loadedURL, suggestion_url);
}

// Tests that, with dynamic AIM fulfillment, accepting a URL suggestion with an
// image in regular search navigates to the URL.
TEST_F(ComposeboxInputPlateMediatorTest,
       DynamicAimFulfillmentURLSuggestionNavigatesDirectly) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures({omnibox::kDynamicAimFulfillment}, {});
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ForwardSearchboxConfig();
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator_.URLLoader = fake_loader;
  NSItemProvider* provider =
      [[NSItemProvider alloc] initWithObject:[[UIImage alloc] init]];
  [mediator_
      processImageItemProvider:provider
                       assetID:@"123"
                        source:ComposeboxInputItemSource::kGalleryPicker];

  GURL page_url("https://example.com/");
  [mediator_ omniboxDidAcceptText:u"example.com"
                   destinationURL:page_url
                    URLLoadParams:UrlLoadParams::InCurrentTab(page_url)
                     isSearchType:NO];

  EXPECT_EQ(fake_loader.loadedURL, page_url);
}

// Tests that, with dynamic AIM fulfillment, sending an image with no text in
// regular search goes through the contextual session rather than loading the
// empty URL of the thumbnail-only accept.
TEST_F(ComposeboxInputPlateMediatorTest,
       DynamicAimFulfillmentImageWithoutTextUsesContextualSession) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures({omnibox::kDynamicAimFulfillment}, {});
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ForwardSearchboxConfig();
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator_.URLLoader = fake_loader;
  NSItemProvider* provider =
      [[NSItemProvider alloc] initWithObject:[[UIImage alloc] init]];
  [mediator_
      processImageItemProvider:provider
                       assetID:@"123"
                        source:ComposeboxInputItemSource::kGalleryPicker];

  [mediator_ omniboxDidAcceptText:u""
                   destinationURL:GURL()
                    URLLoadParams:UrlLoadParams::InCurrentTab(GURL())
                     isSearchType:NO];

  // The empty thumbnail-only URL isn't loaded directly.
  EXPECT_EQ(fake_loader.loadURLCallCount, 0u);
}

// Disables multimodal options when not eligible.
TEST_F(ComposeboxInputPlateMediatorTest,
       DisablesMultimodalActionsWhenAIMNotEligible) {
  SetAIMEligible(false);
  SetDSEGoogle(true);
  EXPECT_TRUE(
      [consumer_ showsControls:ComposeboxInputPlateControls::kLeadingImage]);
  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kVoice]);
  EXPECT_FALSE([consumer_ showsControls:ComposeboxInputPlateControls::kPlus]);
}

// Tests that extended controls are shown when Google is the default search
// engine.
TEST_F(ComposeboxInputPlateMediatorTest, ShowsExtendedControlsWithGoogleDSE) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kVoice]);
  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kPlus]);
}

// Tests that extended controls are hidden when Google is not the default search
// engine.
TEST_F(ComposeboxInputPlateMediatorTest,
       HidesExtendedControlsWithNonGoogleDSE) {
  SetAIMEligible(true);
  SetDSEGoogle(false);
  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kVoice]);
  EXPECT_TRUE(
      [consumer_ showsControls:ComposeboxInputPlateControls::kLeadingImage]);
  EXPECT_FALSE([consumer_ showsControls:ComposeboxInputPlateControls::kPlus]);
}

// Tests that the send button is hidden when there is no text in the omnibox.
TEST_F(ComposeboxInputPlateMediatorTest, HidesSendButtonWithoutText) {
  EraseOmniboxText();
  SetAIMEligible(true);
  SetDSEGoogle(true);
  EXPECT_FALSE([consumer_ showsControls:ComposeboxInputPlateControls::kSend]);
}

// Tests that the leading image is hidden when in compact mode with Google DSE.
TEST_F(ComposeboxInputPlateMediatorTest,
       HidesLeadingImageForCompactModeWithGoogleDSE) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  // A text short enough it does not wrap and leds to compact mode.
  SetOmniboxText(u"some text");

  EXPECT_FALSE(
      [consumer_ showsControls:ComposeboxInputPlateControls::kLeadingImage]);
  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kPlus]);
}

// Tests that QR code button is shown with non Google DSE.
TEST_F(ComposeboxInputPlateMediatorTest, ShowsQRScannerButtonWithNonGoogleDSE) {
  SetAIMEligible(false);
  SetDSEGoogle(false);
  EXPECT_TRUE(
      [consumer_ showsControls:ComposeboxInputPlateControls::kQRScanner]);
  EXPECT_FALSE([consumer_ showsControls:ComposeboxInputPlateControls::kLens]);
}

// Tests create image not shown when not eligible.
TEST_F(ComposeboxInputPlateMediatorTest,
       CreateImageOptionHiddenWhenNotEligible) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetCreateImageEligible(false);

  EXPECT_TRUE(consumer_.createImageHidden);
}

// Tests create image shown when eligible.
TEST_F(ComposeboxInputPlateMediatorTest, CreateImageOptionShownWhenEligible) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetCreateImageEligible(true);

  EXPECT_FALSE(consumer_.createImageHidden);
}

// Tests canvas not shown when not eligible.
TEST_F(ComposeboxInputPlateMediatorTest, CanvasOptionHiddenWhenNotEligible) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetCanvasEligible(false);

  EXPECT_TRUE(consumer_.canvasHidden);
}

// Tests canvas shown when eligible.
TEST_F(ComposeboxInputPlateMediatorTest, CanvasOptionShownWhenEligible) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetCanvasEligible(true);

  EXPECT_FALSE(consumer_.canvasHidden);
}

// Tests deep search not shown when not eligible.
TEST_F(ComposeboxInputPlateMediatorTest,
       DeepSearchOptionHiddenWhenNotEligible) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetDeepSearchEligible(false);

  EXPECT_TRUE(consumer_.deepSearchHidden);
}

// Tests deep search shown when eligible.
TEST_F(ComposeboxInputPlateMediatorTest, DeepSearchOptionShownWhenEligible) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetDeepSearchEligible(true);

  EXPECT_FALSE(consumer_.deepSearchHidden);
}

// Tests tools without rule in config are marked as disabled
TEST_F(ComposeboxInputPlateMediatorTest, ToolWithoutRuleIsMarkedDisabled) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetCreateImageEligible(/*createImagesEligible=*/true,
                         /*add_tool_rule=*/false);

  EXPECT_FALSE(consumer_.createImageHidden);
  EXPECT_TRUE(consumer_.createImageDisabled);
}

// Tests that the plus button is hidden in compact mode for URL queries.
TEST_F(ComposeboxInputPlateMediatorTest,
       HidePlusButtonInCompactModeForURLQuery) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  [mediator_ omniboxDidChangeText:u"http://example.com"
                    isSearchQuery:NO
              userInputInProgress:YES];

  EXPECT_FALSE([consumer_ showsControls:ComposeboxInputPlateControls::kPlus]);
}

// Tests that the plus button is visible in compact mode for pre-edit URL state.
TEST_F(ComposeboxInputPlateMediatorTest,
       ShowPlusButtonInCompactModeForPreEdit) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  [mediator_ omniboxDidChangeText:u"http://example.com"
                    isSearchQuery:NO
              userInputInProgress:NO];

  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kPlus]);
}

// Tests that selecting a tool leaves compact mode, which shows the leading
// image again.
TEST_F(ComposeboxInputPlateMediatorTest, SelectingToolLeavesCompactMode) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetCanvasEligible(true);
  SetOmniboxText(u"some text");
  ASSERT_FALSE(
      [consumer_ showsControls:ComposeboxInputPlateControls::kLeadingImage]);

  [mediator_ setToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS];

  EXPECT_TRUE(
      [consumer_ showsControls:ComposeboxInputPlateControls::kLeadingImage]);
}

// Tests that the composebox microphone is attributed to `kComposebox` for a
// regular search without attachments.
TEST_F(ComposeboxInputPlateMediatorTest, VoiceSearchEntryPointWithoutContext) {
  EXPECT_EQ(VoiceSearchEntryPoint::kComposebox,
            mediator_.voiceSearchEntryPoint);
}

// Tests that the composebox microphone is attributed to
// `kComposeboxWithContext` while a tool is active.
TEST_F(ComposeboxInputPlateMediatorTest, VoiceSearchEntryPointWithTool) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetCanvasEligible(true);

  [mediator_ setToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS];

  EXPECT_EQ(VoiceSearchEntryPoint::kComposeboxWithContext,
            mediator_.voiceSearchEntryPoint);
}

// Tests that the composebox microphone is attributed to
// `kComposeboxWithContext` while an attachment is present.
TEST_F(ComposeboxInputPlateMediatorTest, VoiceSearchEntryPointWithAttachment) {
  base::ScopedTempDir temp_dir;
  ComposeboxAttachmentSelection* selection =
      CreateImageFileAttachmentSelection(temp_dir);

  [mediator_ updateAttachments:selection];
  ASSERT_EQ(consumer_.items.count, 1U);

  EXPECT_EQ(VoiceSearchEntryPoint::kComposeboxWithContext,
            mediator_.voiceSearchEntryPoint);
}

// Tests that toggling a server tool without a dedicated `ComposeboxMode` in
// Cobrowse leaves compact mode, enabling multimodal controls.
TEST_F(ComposeboxInputPlateMediatorTest,
       TogglingServerToolInCobrowseLeavesCompactMode) {
  [mediator_ disconnect];
  SetAIMEligible(true);
  SetDSEGoogle(true);
  mediator_ =
      CreateMediator(ComposeboxEntrypoint::kCobrowse, ComposeboxMode::kAIM);
  mediator_.consumer = consumer_;
  SetToolAllowed(omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);
  ForwardSearchboxConfig();
  SetOmniboxText(u"some text");
  ASSERT_FALSE([consumer_ showsControls:ComposeboxInputPlateControls::kPlus]);

  [mediator_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE
           activationSource:AiModeActivationSource::kToolMenu];

  EXPECT_TRUE([consumer_ showsControls:ComposeboxInputPlateControls::kPlus]);
}

// Tests that the mediator forwards background/foreground notifications to the
// contextual search session.
TEST_F(ComposeboxInputPlateMediatorTest,
       HandleBackgroundForegroundNotifications) {
  auto config_params = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  auto real_session = service_->CreateSession(
      std::move(config_params),
      contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
  auto* real_controller = real_session->GetController();

  auto mock_session = std::make_unique<TestContextualSearchSessionHandle>();
  TestContextualSearchSessionHandle* raw_mock = mock_session.get();

  ON_CALL(*raw_mock, GetController())
      .WillByDefault(testing::Return(real_controller));

  ComposeboxInputPlateMediator* test_mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther);

  EXPECT_CALL(*raw_mock, SetIsBackgrounded(true)).Times(1);
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidEnterBackgroundNotification
                    object:nil];

  EXPECT_CALL(*raw_mock, SetIsBackgrounded(false)).Times(1);
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillEnterForegroundNotification
                    object:nil];

  [test_mediator disconnect];
}

// Tests that PDF files are uploaded with the PDF MIME type.
TEST_F(ComposeboxInputPlateMediatorTest, UploadsPDFFilesWithPDFMimeType) {
  auto config_params = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  auto real_session = service_->CreateSession(
      std::move(config_params),
      contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
  auto* real_controller = real_session->GetController();

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::MockContextualSearchSessionHandle* raw_mock =
      mock_session.get();

  ON_CALL(*raw_mock, GetController())
      .WillByDefault(testing::Return(real_controller));

  ComposeboxInputPlateMediator* test_mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath file_path = temp_dir.GetPath().AppendASCII("test.pdf");
  ASSERT_TRUE(base::WriteFile(file_path, "dummy pdf content"));

  NSURL* file_url =
      [NSURL fileURLWithPath:base::SysUTF8ToNSString(file_path.value())];
  GURL file_gurl = net::GURLWithNSURL(file_url);

  bool called = false;
  EXPECT_CALL(*raw_mock, StartFileContextUploadFlow(testing::_, testing::_,
                                                    "application/pdf",
                                                    testing::_, testing::_))
      .WillOnce([&called]() { called = true; });

  [test_mediator processFileURL:file_gurl isPDF:YES];
  ASSERT_TRUE(base::test::RunUntil([&]() { return called; }));

  [test_mediator disconnect];
}

// Tests that `processFileURL:isPDF:completion:` rejects a file whose
// `NSURLFileSizeKey` lookup fails, shows the upload-failed snackbar, and
// invokes the completion handler without attaching an item.
TEST_F(ComposeboxInputPlateMediatorTest, ProcessFileURLRejectsMissingFileSize) {
  TestComposeboxInputPlateMediatorDelegate* delegate =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  mediator_.delegate = delegate;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath missing_path = temp_dir.GetPath().AppendASCII("missing.pdf");
  NSURL* missing_url =
      [NSURL fileURLWithPath:base::SysUTF8ToNSString(missing_path.value())];

  __block BOOL completion_called = NO;
  [mediator_ processFileURL:net::GURLWithNSURL(missing_url)
                      isPDF:YES
                 completion:^{
                   completion_called = YES;
                 }];

  EXPECT_TRUE(delegate.showedSnackbarForItemUploadDidFail);
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(consumer_.items.count, 0U);
}

// Tests that `processFileURL:isPDF:completion:` rejects a file larger than
// `kMaxFileAttachmentSize`, shows the upload-failed snackbar, and invokes the
// completion handler without attaching an item.
TEST_F(ComposeboxInputPlateMediatorTest,
       ProcessFileURLRejectsFileExceedingMaxSize) {
  TestComposeboxInputPlateMediatorDelegate* delegate =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  mediator_.delegate = delegate;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath oversized_path =
      temp_dir.GetPath().AppendASCII("oversized.pdf");
  base::File file(oversized_path,
                  base::File::FLAG_CREATE | base::File::FLAG_WRITE);
  ASSERT_TRUE(file.IsValid());
  ASSERT_TRUE(file.SetLength(kMaxFileAttachmentSize + 1));
  file.Close();
  NSURL* oversized_url =
      [NSURL fileURLWithPath:base::SysUTF8ToNSString(oversized_path.value())];

  __block BOOL completion_called = NO;
  [mediator_ processFileURL:net::GURLWithNSURL(oversized_url)
                      isPDF:YES
                 completion:^{
                   completion_called = YES;
                 }];

  EXPECT_TRUE(delegate.showedSnackbarForItemUploadDidFail);
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(consumer_.items.count, 0U);
}

// Tests that raw files are uploaded with their dynamically computed MIME type.
TEST_F(ComposeboxInputPlateMediatorTest, UploadsRawFilesWithDynamicMimeType) {
  auto config_params = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  auto real_session = service_->CreateSession(
      std::move(config_params),
      contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
  auto* real_controller = real_session->GetController();

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::MockContextualSearchSessionHandle* raw_mock =
      mock_session.get();

  ON_CALL(*raw_mock, GetController())
      .WillByDefault(testing::Return(real_controller));

  ComposeboxInputPlateMediator* test_mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath file_path = temp_dir.GetPath().AppendASCII("test.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "dummy plain text content"));

  NSURL* file_url =
      [NSURL fileURLWithPath:base::SysUTF8ToNSString(file_path.value())];
  GURL file_gurl = net::GURLWithNSURL(file_url);

  bool called = false;
  EXPECT_CALL(*raw_mock,
              StartFileContextUploadFlow(testing::_, testing::_, "text/plain",
                                         testing::_, testing::_))
      .WillOnce([&called]() { called = true; });

  [test_mediator processFileURL:file_gurl isPDF:NO];
  ASSERT_TRUE(base::test::RunUntil([&]() { return called; }));

  [test_mediator disconnect];
}

namespace {

// Captured metadata and bytes from `StartFileContextUploadFlow`.
struct CapturedFileUpload {
  std::string file_name;
  std::string mime_type;
  std::string bytes;
};

// Captures uploaded files from `mock_session->StartFileContextUploadFlow`.
void CaptureFileUploads(
    contextual_search::MockContextualSearchSessionHandle* mock_session,
    std::vector<CapturedFileUpload>* uploads) {
  ON_CALL(*mock_session, StartFileContextUploadFlow)
      .WillByDefault([uploads](const base::UnguessableToken&,
                               std::string file_name, std::string mime_type,
                               mojo_base::BigBuffer bytes,
                               std::optional<lens::ImageEncodingOptions>) {
        uploads->push_back({std::move(file_name), std::move(mime_type),
                            std::string(bytes.begin(), bytes.end())});
      });
}

// Drains any callbacks already posted to the current sequence.
void FlushCurrentSequence() {
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

}  // namespace

// Fixture providing a mediator backed by a mock session handle for dropped-file
// attachment tests.
class ComposeboxInputPlateMediatorDroppedFileTest
    : public ComposeboxInputPlateMediatorTest {
 protected:
  void SetUp() override {
    ComposeboxInputPlateMediatorTest::SetUp();
    real_session_ = service_->CreateSession(
        std::make_unique<contextual_search::ContextualSearchContextController::
                             ConfigParams>(),
        contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
    auto mock_session = std::make_unique<testing::NiceMock<
        contextual_search::MockContextualSearchSessionHandle>>();
    mock_session_ = mock_session.get();
    ON_CALL(*mock_session_, GetController())
        .WillByDefault(testing::Return(real_session_->GetController()));

    dropped_file_mediator_ =
        CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther);
    dropped_file_consumer_ = [[TestComposeboxInputPlateConsumer alloc] init];
    dropped_file_delegate_ =
        [[TestComposeboxInputPlateMediatorDelegate alloc] init];
    dropped_file_mediator_.consumer = dropped_file_consumer_;
    dropped_file_mediator_.delegate = dropped_file_delegate_;
  }

  void TearDown() override {
    DisconnectDroppedFileMediator();
    real_session_.reset();
    ComposeboxInputPlateMediatorTest::TearDown();
  }

  void DisconnectDroppedFileMediator() {
    mock_session_ = nullptr;
    [dropped_file_mediator_ disconnect];
    dropped_file_mediator_ = nil;
  }

  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      real_session_;
  raw_ptr<contextual_search::MockContextualSearchSessionHandle> mock_session_ =
      nullptr;
  ComposeboxInputPlateMediator* dropped_file_mediator_ = nil;
  TestComposeboxInputPlateConsumer* dropped_file_consumer_ = nil;
  TestComposeboxInputPlateMediatorDelegate* dropped_file_delegate_ = nil;
};

// Tests that a dropped PDF `NSItemProvider` is read into memory and uploaded as
// a PDF drag-and-drop item without setting a local `fileURL`.
TEST_F(ComposeboxInputPlateMediatorDroppedFileTest,
       DropsPDFItemProviderInMemoryWithoutTempCopy) {
  base::ScopedTempDir source_dir;
  NSURL* file_url =
      WriteTempFile(source_dir, "dropped_report.pdf", "pdf drop payload");

  std::vector<CapturedFileUpload> uploads;
  CaptureFileUploads(mock_session_, &uploads);

  NSItemProvider* provider =
      MakeComposeboxTestFileItemProvider(file_url, UTTypePDF);
  [dropped_file_mediator_ processFileItemProvider:provider isPDF:YES];
  ASSERT_TRUE(base::test::RunUntil([&]() { return uploads.size() == 1U; }));

  EXPECT_EQ(uploads[0].file_name, "dropped_report.pdf");
  EXPECT_EQ(uploads[0].mime_type, "application/pdf");
  EXPECT_EQ(uploads[0].bytes, "pdf drop payload");
  ASSERT_EQ(dropped_file_consumer_.items.count, 1U);
  EXPECT_NSEQ(dropped_file_consumer_.items[0].title, @"dropped_report.pdf");
  EXPECT_EQ(dropped_file_consumer_.items[0].type,
            ComposeboxInputItemType::kComposeboxInputItemTypePDF);
  EXPECT_EQ(dropped_file_consumer_.items[0].source,
            ComposeboxInputItemSource::kDragAndDrop);
  EXPECT_EQ(dropped_file_consumer_.items[0].fileURL, nil);
}

// Tests that dropping a file larger than `kMaxFileAttachmentSize` shows the
// failure snackbar and skips uploading.
TEST_F(ComposeboxInputPlateMediatorDroppedFileTest,
       RejectsOversizedDroppedFileAndShowsFailureSnackbar) {
  base::ScopedTempDir source_dir;
  ASSERT_TRUE(source_dir.CreateUniqueTempDir());
  base::FilePath file_path =
      source_dir.GetPath().AppendASCII("dropped_oversized.pdf");
  base::File sparse_file(
      file_path, base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  ASSERT_TRUE(sparse_file.IsValid());
  ASSERT_TRUE(
      sparse_file.SetLength(static_cast<int64_t>(kMaxFileAttachmentSize) + 1));
  sparse_file.Close();

  NSURL* file_url =
      [NSURL fileURLWithPath:base::SysUTF8ToNSString(file_path.value())];
  EXPECT_CALL(*mock_session_, StartFileContextUploadFlow).Times(0);

  NSItemProvider* provider =
      MakeComposeboxTestFileItemProvider(file_url, UTTypePDF);
  [dropped_file_mediator_ processFileItemProvider:provider isPDF:YES];
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return dropped_file_delegate_.showedSnackbarForItemUploadDidFail;
  }));

  EXPECT_EQ(dropped_file_consumer_.items.count, 0U);
}

// Tests that a dropped-file load completing after `-disconnect` is ignored
// safely without crashing or uploading.
TEST_F(ComposeboxInputPlateMediatorDroppedFileTest,
       IgnoresDroppedFileAfterDisconnect) {
  base::ScopedTempDir source_dir;
  NSURL* file_url =
      WriteTempFile(source_dir, "dropped_late.pdf", "late pdf payload");

  // No upload expectation: `-disconnect` destroys the mock session, so the
  // consumer and delegate assertions below are the post-disconnect oracle.
  auto load_started =
      base::MakeRefCounted<base::RefCountedData<std::atomic<bool>>>();
  __block void (^pending_completion)(NSURL*, BOOL, NSError*) = nil;
  NSItemProvider* provider = [[NSItemProvider alloc] init];
  RegisterComposeboxTestFileRepresentation(
      provider, UTTypePDF,
      ^NSProgress*(void (^completion_handler)(NSURL*, BOOL, NSError*)) {
        pending_completion = [completion_handler copy];
        load_started->data.store(true);
        return nil;
      });

  [dropped_file_mediator_ processFileItemProvider:provider isPDF:YES];
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return load_started->data.load(); }));
  DisconnectDroppedFileMediator();

  auto completion_finished =
      base::MakeRefCounted<base::RefCountedData<std::atomic<bool>>>();
  void (^completion_to_run)(NSURL*, BOOL, NSError*) = pending_completion;
  pending_completion = nil;
  base::ThreadPool::PostTask(FROM_HERE, {base::MayBlock()}, base::BindOnce(^{
                               completion_to_run(file_url, NO, nil);
                               completion_finished->data.store(true);
                             }));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return completion_finished->data.load(); }));
  FlushCurrentSequence();

  EXPECT_EQ(dropped_file_consumer_.items.count, 0U);
  EXPECT_FALSE(dropped_file_delegate_.showedSnackbarForItemUploadDidFail);
}

#pragma mark - Awaiting Attachments Signals

// Tests that the `awaitingAttachmentSignals` flag is set to `YES` when the
// composebox is initialized with attachments during the focus flow.
TEST_F(ComposeboxInputPlateMediatorTest, AwaitingSignalsSetOnFocus) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  base::ScopedTempDir temp_dir;
  NSURL* url = WriteTempFile(temp_dir, "test.pdf", "dummy pdf content");
  ComposeboxAttachmentSelection* selection =
      [[ComposeboxAttachmentSelection alloc] initWithTabSelection:{}
                                                           images:@[]
                                                            files:@[ url ]
                                                       driveItems:@[]];

  ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kOther
                   query:nil
                toolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:selection];

  [mediator_ applyFocusParams:params];

  id<ComposeboxOmniboxClientDelegate> delegate =
      (id<ComposeboxOmniboxClientDelegate>)mediator_;
  EXPECT_TRUE([delegate awaitingAttachmentSignals]);
}

// Tests that an image URL in `attachments.files` is routed through the image
// attachment flow with `kFilePicker` source.
TEST_F(ComposeboxInputPlateMediatorTest,
       UpdateAttachmentsRoutesImageFileToImagePath) {
  base::ScopedTempDir temp_dir;
  ComposeboxAttachmentSelection* selection =
      CreateImageFileAttachmentSelection(temp_dir);

  [mediator_ updateAttachments:selection];

  ASSERT_EQ(consumer_.items.count, 1U);
  EXPECT_EQ(consumer_.items[0].type,
            ComposeboxInputItemType::kComposeboxInputItemTypeImage);
  EXPECT_EQ(consumer_.items[0].source, ComposeboxInputItemSource::kFilePicker);
}

// Tests that an unreadable file URL in `attachments.files` shows the failure
// snackbar and skips attaching an item.
TEST_F(ComposeboxInputPlateMediatorTest,
       UpdateAttachmentsShowsFailureSnackbarWhenFileUnreadable) {
  TestComposeboxInputPlateMediatorDelegate* mediator_delegate =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  mediator_.delegate = mediator_delegate;

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath missing_path = temp_dir.GetPath().AppendASCII("missing.png");
  NSURL* missing_url =
      [NSURL fileURLWithPath:base::SysUTF8ToNSString(missing_path.value())];
  ComposeboxAttachmentSelection* selection =
      [[ComposeboxAttachmentSelection alloc]
          initWithTabSelection:{}
                        images:@[]
                         files:@[ missing_url ]
                    driveItems:@[]];

  [mediator_ updateAttachments:selection];

  EXPECT_EQ(consumer_.items.count, 0U);
  EXPECT_TRUE(mediator_delegate.showedSnackbarForItemUploadDidFail);
}

// Tests that `awaitingAttachmentSignals` stays `YES` and autocomplete is not
// prematurely reloaded when `applyFocusParams:` sets an AIM tool mode alongside
// initial image attachments.
TEST_F(ComposeboxInputPlateMediatorTest,
       AwaitingSignalsPreservedOnFocusWithAimToolModeAndImage) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  TestComposeboxInputPlateMediatorDelegate* mediator_delegate =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  mediator_.delegate = mediator_delegate;

  UIImage* image = [[UIImage alloc] init];
  NSItemProvider* provider = [[NSItemProvider alloc] initWithObject:image];
  ComposeboxPickerImageResult* image_result =
      [[ComposeboxPickerImageResult alloc]
          initWithImageProvider:provider
                        assetID:@"asset-1"
                         source:ComposeboxInputItemSource::kGalleryPicker];
  ComposeboxAttachmentSelection* selection =
      [[ComposeboxAttachmentSelection alloc]
          initWithTabSelection:{}
                        images:@[ image_result ]
                         files:@[]
                    driveItems:@[]];

  ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kNTPAttachImageButton
                   query:nil
                toolMode:omnibox::ToolMode::TOOL_MODE_AIM
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:selection];

  [mediator_ applyFocusParams:params];

  id<ComposeboxOmniboxClientDelegate> omnibox_delegate =
      (id<ComposeboxOmniboxClientDelegate>)mediator_;
  EXPECT_EQ(mediator_delegate.reloadAutocompleteCallCount, 0U);
  EXPECT_TRUE([omnibox_delegate awaitingAttachmentSignals]);
  EXPECT_EQ(consumer_.items.count, 1U);
}

// Tests that `awaitingAttachmentSignals` is cleared at the end of
// `applyFocusParams:` if no initial attachments could be added.
TEST_F(ComposeboxInputPlateMediatorTest,
       AwaitingSignalsClearedWhenInitialAttachmentsFailToAdd) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  // An empty `NSItemProvider` cannot load a `UIImage`, so no item is added.
  NSItemProvider* invalid_provider = [[NSItemProvider alloc] init];
  ComposeboxPickerImageResult* image_result =
      [[ComposeboxPickerImageResult alloc]
          initWithImageProvider:invalid_provider
                        assetID:@"invalid-asset"
                         source:ComposeboxInputItemSource::kGalleryPicker];
  ComposeboxAttachmentSelection* selection =
      [[ComposeboxAttachmentSelection alloc]
          initWithTabSelection:{}
                        images:@[ image_result ]
                         files:@[]
                    driveItems:@[]];

  ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kNTPAttachImageButton
                   query:nil
                toolMode:omnibox::ToolMode::TOOL_MODE_AIM
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:selection];

  [mediator_ applyFocusParams:params];

  id<ComposeboxOmniboxClientDelegate> omnibox_delegate =
      (id<ComposeboxOmniboxClientDelegate>)mediator_;
  EXPECT_FALSE([omnibox_delegate awaitingAttachmentSignals]);
  EXPECT_EQ(consumer_.items.count, 0U);
}

// Tests that the `awaitingAttachmentSignals` flag is cleared (set to `NO`)
// when the last pending attachment is removed.
TEST_F(ComposeboxInputPlateMediatorTest, AwaitingSignalsClearedOnItemRemoval) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  base::ScopedTempDir temp_dir;
  NSURL* url = WriteTempFile(temp_dir, "test.pdf", "dummy pdf content");
  ComposeboxAttachmentSelection* selection =
      [[ComposeboxAttachmentSelection alloc] initWithTabSelection:{}
                                                           images:@[]
                                                            files:@[ url ]
                                                       driveItems:@[]];

  ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kOther
                   query:nil
                toolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:selection];

  [mediator_ applyFocusParams:params];

  id<ComposeboxOmniboxClientDelegate> delegate =
      (id<ComposeboxOmniboxClientDelegate>)mediator_;
  EXPECT_TRUE([delegate awaitingAttachmentSignals]);

  // Get the item from consumer.
  NSArray<ComposeboxInputItem*>* items = consumer_.items;
  ASSERT_EQ(items.count, 1U);
  ComposeboxInputItem* item = items.firstObject;

  // Remove the item.
  [mediator_ removeItem:item];

  EXPECT_FALSE([delegate awaitingAttachmentSignals]);
}

// Tests that the `awaitingAttachmentSignals` flag is cleared (set to `NO`)
// when the last pending attachment enters an error state.
TEST_F(ComposeboxInputPlateMediatorTest, AwaitingSignalsClearedOnItemError) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  base::ScopedTempDir temp_dir;
  NSURL* url = WriteTempFile(temp_dir, "test.pdf", "dummy pdf content");
  ComposeboxAttachmentSelection* selection =
      [[ComposeboxAttachmentSelection alloc] initWithTabSelection:{}
                                                           images:@[]
                                                            files:@[ url ]
                                                       driveItems:@[]];

  ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kOther
                   query:nil
                toolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:selection];

  [mediator_ applyFocusParams:params];

  id<ComposeboxOmniboxClientDelegate> delegate =
      (id<ComposeboxOmniboxClientDelegate>)mediator_;
  EXPECT_TRUE([delegate awaitingAttachmentSignals]);

  // Get the item from consumer.
  NSArray<ComposeboxInputItem*>* items = consumer_.items;
  ASSERT_EQ(items.count, 1U);
  ComposeboxInputItem* item = items.firstObject;

  // Set state to error.
  [mediator_ setState:ComposeboxInputItemState::kError onItem:item];

  EXPECT_FALSE([delegate awaitingAttachmentSignals]);
}

// Tests that the `awaitingAttachmentSignals` flag is cleared (set to `NO`)
// when AI Mode is removed and attachments are invalidated before they load.
TEST_F(ComposeboxInputPlateMediatorTest,
       AwaitingSignalsClearedOnModeChangeWithInvalidation) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  base::ScopedTempDir temp_dir;
  NSURL* url = WriteTempFile(temp_dir, "test.pdf", "dummy pdf content");
  ComposeboxAttachmentSelection* selection =
      [[ComposeboxAttachmentSelection alloc] initWithTabSelection:{}
                                                           images:@[]
                                                            files:@[ url ]
                                                       driveItems:@[]];

  ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kOther
                   query:nil
                toolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:selection];

  [mediator_ applyFocusParams:params];

  id<ComposeboxOmniboxClientDelegate> delegate =
      (id<ComposeboxOmniboxClientDelegate>)mediator_;
  EXPECT_TRUE([delegate awaitingAttachmentSignals]);

  // Get the item from consumer.
  NSArray<ComposeboxInputItem*>* items = consumer_.items;
  ASSERT_EQ(items.count, 1U);
  ComposeboxInputItem* item = items.firstObject;

  // Simulate mode change to RegularSearch and invalidation of the item.
  [mediator_ inputStateManager:nil
                 didChangeMode:ComposeboxMode::kRegularSearch
        invalidatedAttachments:@[ item ]];

  EXPECT_FALSE([delegate awaitingAttachmentSignals]);
}

// Tests that kOmnibox is logged when a regular search is accepted while on the
// NTP.
TEST_F(ComposeboxInputPlateMediatorTest, LogsOmniboxMetricOnNTP) {
  base::HistogramTester histogram_tester;

  // Set active web state to NTP.
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  active_web_state->SetVisibleURL(GURL("chrome://newtab"));
  NewTabPageTabHelper::CreateForWebState(active_web_state);
  NewTabPageTabHelper::FromWebState(active_web_state)
      ->SetShowStartSurface(false);

  // Set mode to RegularSearch.
  ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kOther
                   query:nil
                toolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:nil];
  [mediator_ applyFocusParams:params];

  UrlLoadParams load_params =
      UrlLoadParams::InCurrentTab(GURL("https://google.com"));

  [mediator_ omniboxDidAcceptText:u"query"
                   destinationURL:GURL("https://google.com")
                    URLLoadParams:load_params
                     isSearchType:YES];

  histogram_tester.ExpectUniqueSample(
      kActionOnHomeHistogram, static_cast<int>(IOSHomeActionType::kOmnibox), 1);
  histogram_tester.ExpectUniqueSample(
      kActionOnNTPHistogram, static_cast<int>(IOSHomeActionType::kOmnibox), 1);
  histogram_tester.ExpectTotalCount(kActionOnStartHistogram, 0);
}

// Tests that kOmnibox is logged when a regular search is accepted while on the
// Start Surface.
TEST_F(ComposeboxInputPlateMediatorTest, LogsOmniboxMetricOnStartSurface) {
  base::HistogramTester histogram_tester;

  // Set active web state to NTP with Start Surface.
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  active_web_state->SetVisibleURL(GURL("chrome://newtab"));
  NewTabPageTabHelper::CreateForWebState(active_web_state);
  NewTabPageTabHelper::FromWebState(active_web_state)
      ->SetShowStartSurface(true);

  ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kOther
                   query:nil
                toolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:nil];
  [mediator_ applyFocusParams:params];

  UrlLoadParams load_params =
      UrlLoadParams::InCurrentTab(GURL("https://google.com"));

  [mediator_ omniboxDidAcceptText:u"query"
                   destinationURL:GURL("https://google.com")
                    URLLoadParams:load_params
                     isSearchType:YES];

  histogram_tester.ExpectUniqueSample(
      kActionOnHomeHistogram, static_cast<int>(IOSHomeActionType::kOmnibox), 1);
  histogram_tester.ExpectUniqueSample(
      kActionOnStartHistogram, static_cast<int>(IOSHomeActionType::kOmnibox),
      1);
  histogram_tester.ExpectTotalCount(kActionOnNTPHistogram, 0);
}

// Tests that `kOmnibox` is logged when an AIM query is submitted while on the
// NTP from the Fakebox entrypoint.
TEST_F(ComposeboxInputPlateMediatorTest,
       LogsOmniboxMetricOnNTPForAIMFromFakebox) {
  base::HistogramTester histogram_tester;

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  active_web_state->SetVisibleURL(GURL("chrome://newtab"));
  NewTabPageTabHelper::CreateForWebState(active_web_state);
  NewTabPageTabHelper::FromWebState(active_web_state)
      ->SetShowStartSurface(false);

  SetAIMEligible(true);
  ComposeboxInputPlateMediator* test_mediator =
      CreateMediator(ComposeboxEntrypoint::kNTPFakebox, ComposeboxMode::kAIM);
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  test_mediator.URLLoader = fake_loader;

  UrlLoadParams load_params =
      UrlLoadParams::InCurrentTab(GURL("https://google.com"));

  [test_mediator omniboxDidAcceptText:u"query"
                       destinationURL:GURL("https://google.com")
                        URLLoadParams:load_params
                         isSearchType:YES];
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return fake_loader.loadedURL.is_valid(); }));

  histogram_tester.ExpectUniqueSample(
      kActionOnHomeHistogram, static_cast<int>(IOSHomeActionType::kOmnibox), 1);
  histogram_tester.ExpectUniqueSample(
      kActionOnNTPHistogram, static_cast<int>(IOSHomeActionType::kOmnibox), 1);
  histogram_tester.ExpectTotalCount(kActionOnStartHistogram, 0);

  [test_mediator disconnect];
}

// Tests that `kOmnibox` is not logged when a search is submitted on the NTP
// from a dedicated entrypoint that already logs its own home action on tap.
TEST_F(ComposeboxInputPlateMediatorTest,
       DoesNotLogOmniboxMetricOnNTPForDedicatedEntrypoints) {
  base::HistogramTester histogram_tester;

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  active_web_state->SetVisibleURL(GURL("chrome://newtab"));
  NewTabPageTabHelper::CreateForWebState(active_web_state);
  NewTabPageTabHelper::FromWebState(active_web_state)
      ->SetShowStartSurface(false);

  UrlLoadParams load_params =
      UrlLoadParams::InCurrentTab(GURL("https://google.com"));

  for (ComposeboxEntrypoint entrypoint :
       {ComposeboxEntrypoint::kNTPAIMButton,
        ComposeboxEntrypoint::kNTPPlusButton}) {
    ComposeboxInputPlateMediator* test_mediator =
        CreateMediator(entrypoint, ComposeboxMode::kRegularSearch);
    FakeComposeboxURLLoader* fake_loader =
        [[FakeComposeboxURLLoader alloc] init];
    test_mediator.URLLoader = fake_loader;

    [test_mediator omniboxDidAcceptText:u"query"
                         destinationURL:GURL("https://google.com")
                          URLLoadParams:load_params
                           isSearchType:YES];

    [test_mediator disconnect];
  }

  histogram_tester.ExpectTotalCount(kActionOnHomeHistogram, 0);
  histogram_tester.ExpectTotalCount(kActionOnNTPHistogram, 0);
  histogram_tester.ExpectTotalCount(kActionOnStartHistogram, 0);
}

// Tests that disconnecting a non-Cobrowse mediator without navigating records
// the focus as abandoned.
TEST_F(ComposeboxInputPlateMediatorTest,
       DisconnectWithoutNavigationRecordsAbandonedFocus) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* mediator =
      CreateMediator(ComposeboxEntrypoint::kOther, ComposeboxMode::kAIM);
  mediator.metricsRecorder = [[ComposeboxMetricsRecorder alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kOther];
  base::HistogramTester histogram_tester;

  [mediator disconnect];

  histogram_tester.ExpectUniqueSample(
      "Omnibox.FocusResultedInNavigation",
      searchbox::FocusResultedInNavigationType::kNoNavigationNoAttachments, 1);
  histogram_tester.ExpectTotalCount("ContextualSearch.Entrypoint.Abandoned", 1);
}

// Tests that disconnecting a Cobrowse mediator records no focus or navigation
// outcome metrics, since the Cobrowse input plate lives as long as the bottom
// sheet and its follow-ups never navigate.
TEST_F(ComposeboxInputPlateMediatorTest,
       DisconnectInCobrowseRecordsNoFocusOutcomeMetrics) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* mediator =
      CreateMediator(ComposeboxEntrypoint::kCobrowse, ComposeboxMode::kAIM);
  mediator.metricsRecorder = [[ComposeboxMetricsRecorder alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kCobrowse];
  base::HistogramTester histogram_tester;

  [mediator disconnect];

  histogram_tester.ExpectTotalCount("Omnibox.FocusResultedInNavigation", 0);
  histogram_tester.ExpectTotalCount(
      "Omnibox.FocusResultedInNavigation.Cobrowse", 0);
  histogram_tester.ExpectTotalCount("ContextualSearch.Entrypoint.Abandoned", 0);
}

// Tests that a query sent by Voice Search marks the navigation as a Voice
// Search result.
TEST_F(ComposeboxInputPlateMediatorTest,
       SendVoiceSearchQueryMarksNavigationAsVoiceSearch) {
  web::WebState* web_state = web_state_list_->GetActiveWebState();
  VoiceSearchNavigationTabHelper::CreateForWebState(web_state);
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator_.URLLoader = fake_loader;

  [mediator_ sendVoiceSearchQuery:@"voice query"];

  EXPECT_TRUE(fake_loader.loadedURL.is_valid());
  EXPECT_TRUE(VoiceSearchNavigationTabHelper::FromWebState(web_state)
                  ->IsExpectingVoiceSearch());
}

// Tests that submitting the unchanged transcript of a Voice Search handoff
// records `kSubmittedUnmodifiedSRP` exactly once.
TEST_F(ComposeboxInputPlateMediatorTest,
       ManualHandoffSubmittedUnmodifiedSRPRecordedOnce) {
  base::test::ScopedFeatureList feature_list(kVoiceSearchEvolutionPhase1);
  base::HistogramTester histogram_tester;
  ComposeboxInputPlateMediator* mediator = CreateMediator(
      ComposeboxEntrypoint::kVoiceSearch, ComposeboxMode::kRegularSearch);
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator.URLLoader = fake_loader;
  GURL search_url("https://www.google.com/search?q=weather+today");

  [mediator notifyVoiceSearchTranscriptForEditingInserted:@"weather today"];
  [mediator omniboxDidAcceptText:u"weather today"
                  destinationURL:search_url
                   URLLoadParams:UrlLoadParams::InCurrentTab(search_url)
                    isSearchType:YES];
  [mediator omniboxDidAcceptText:u"weather today"
                  destinationURL:search_url
                   URLLoadParams:UrlLoadParams::InCurrentTab(search_url)
                    isSearchType:YES];
  [mediator disconnect];

  histogram_tester.ExpectUniqueSample(
      kVoiceSearchManualHandoffOutcomeHistogram,
      VoiceSearchManualHandoffOutcome::kSubmittedUnmodifiedSRP, 1);
}

// Tests that clearing the transcript is not terminal, and that submitting a
// retyped query after an in-Composebox Stop-to-Edit records
// `kEditedAndSubmittedSRP`.
TEST_F(ComposeboxInputPlateMediatorTest,
       ManualHandoffEditedAndSubmittedSRPAfterClearingText) {
  base::test::ScopedFeatureList feature_list(kVoiceSearchEvolutionPhase1);
  base::HistogramTester histogram_tester;
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator_.URLLoader = fake_loader;
  GURL search_url("https://www.google.com/search?q=weather+tomorrow");

  [mediator_ notifyVoiceSearchTranscriptForEditingInserted:@"weather today"];
  EraseOmniboxText();
  histogram_tester.ExpectTotalCount(kVoiceSearchManualHandoffOutcomeHistogram,
                                    0);
  SetOmniboxText(u"weather tomorrow");
  [mediator_ omniboxDidAcceptText:u"weather tomorrow"
                   destinationURL:search_url
                    URLLoadParams:UrlLoadParams::InCurrentTab(search_url)
                     isSearchType:YES];

  histogram_tester.ExpectUniqueSample(
      kVoiceSearchManualHandoffOutcomeHistogram,
      VoiceSearchManualHandoffOutcome::kEditedAndSubmittedSRP, 1);
}

// Tests that adding an image after a handoff records
// `kAddedContextAndSubmitted`, even when AI Mode is already active (so the
// outcome comes from the attachment rather than a tool change).
TEST_F(ComposeboxInputPlateMediatorTest, ManualHandoffAddedAttachment) {
  base::test::ScopedFeatureList feature_list(kVoiceSearchEvolutionPhase1);
  base::HistogramTester histogram_tester;
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* mediator =
      CreateMediator(ComposeboxEntrypoint::kOther, ComposeboxMode::kAIM);
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator.URLLoader = fake_loader;
  GURL search_url("https://www.google.com/search?q=weather+today");

  [mediator notifyVoiceSearchTranscriptForEditingInserted:@"weather today"];
  NSItemProvider* provider =
      [[NSItemProvider alloc] initWithObject:[[UIImage alloc] init]];
  [mediator processImageItemProvider:provider
                             assetID:@"123"
                              source:ComposeboxInputItemSource::kGalleryPicker];
  [mediator omniboxDidAcceptText:u"weather today"
                  destinationURL:search_url
                   URLLoadParams:UrlLoadParams::InCurrentTab(search_url)
                    isSearchType:YES];
  [mediator disconnect];

  histogram_tester.ExpectUniqueSample(
      kVoiceSearchManualHandoffOutcomeHistogram,
      VoiceSearchManualHandoffOutcome::kAddedContextAndSubmitted, 1);
}

// Tests that selecting AI Mode after a handoff records
// `kAddedContextAndSubmitted` rather than `kSubmittedUnmodifiedAIM`.
TEST_F(ComposeboxInputPlateMediatorTest, ManualHandoffAddedToolChip) {
  base::test::ScopedFeatureList feature_list(kVoiceSearchEvolutionPhase1);
  base::HistogramTester histogram_tester;
  SetAIMEligible(true);
  SetDSEGoogle(true);
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator_.URLLoader = fake_loader;
  GURL search_url("https://www.google.com/search?q=weather+today");

  [mediator_ notifyVoiceSearchTranscriptForEditingInserted:@"weather today"];
  [mediator_ setToolMode:omnibox::ToolMode::TOOL_MODE_AIM];
  ASSERT_EQ(mediator_.composeboxMode, ComposeboxMode::kAIM);
  [mediator_ omniboxDidAcceptText:u"weather today"
                   destinationURL:search_url
                    URLLoadParams:UrlLoadParams::InCurrentTab(search_url)
                     isSearchType:YES];

  histogram_tester.ExpectUniqueSample(
      kVoiceSearchManualHandoffOutcomeHistogram,
      VoiceSearchManualHandoffOutcome::kAddedContextAndSubmitted, 1);
}

// Tests that dismissing Composebox without submitting records `kAbandoned`.
TEST_F(ComposeboxInputPlateMediatorTest, ManualHandoffAbandonedOnDisconnect) {
  base::test::ScopedFeatureList feature_list(kVoiceSearchEvolutionPhase1);
  base::HistogramTester histogram_tester;
  ComposeboxInputPlateMediator* mediator = CreateMediator(
      ComposeboxEntrypoint::kVoiceSearch, ComposeboxMode::kRegularSearch);

  [mediator notifyVoiceSearchTranscriptForEditingInserted:@"weather today"];
  [mediator disconnect];

  histogram_tester.ExpectUniqueSample(
      kVoiceSearchManualHandoffOutcomeHistogram,
      VoiceSearchManualHandoffOutcome::kAbandoned, 1);
}

// Tests that restarting Voice Search records `kAbandoned`, and that a later
// submission records nothing more.
TEST_F(ComposeboxInputPlateMediatorTest,
       ManualHandoffAbandonedOnVoiceSearchRestart) {
  base::test::ScopedFeatureList feature_list(kVoiceSearchEvolutionPhase1);
  base::HistogramTester histogram_tester;
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator_.URLLoader = fake_loader;
  GURL search_url("https://www.google.com/search?q=weather+today");

  [mediator_ notifyVoiceSearchTranscriptForEditingInserted:@"weather today"];
  [mediator_ notifyVoiceSearchStarting];
  [mediator_ omniboxDidAcceptText:u"weather today"
                   destinationURL:search_url
                    URLLoadParams:UrlLoadParams::InCurrentTab(search_url)
                     isSearchType:YES];
  [mediator_ disconnect];
  mediator_ = nil;

  histogram_tester.ExpectUniqueSample(
      kVoiceSearchManualHandoffOutcomeHistogram,
      VoiceSearchManualHandoffOutcome::kAbandoned, 1);
}

// Tests that manual handoff outcomes are not recorded when Voice Search
// Evolution Phase 1 is disabled.
TEST_F(ComposeboxInputPlateMediatorTest,
       ManualHandoffNotRecordedWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kVoiceSearchEvolutionPhase1);
  base::HistogramTester histogram_tester;
  ComposeboxInputPlateMediator* mediator = CreateMediator(
      ComposeboxEntrypoint::kVoiceSearch, ComposeboxMode::kRegularSearch);
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator.URLLoader = fake_loader;
  GURL search_url("https://www.google.com/search?q=weather+today");

  [mediator notifyVoiceSearchTranscriptForEditingInserted:@"weather today"];
  [mediator omniboxDidAcceptText:u"weather today"
                  destinationURL:search_url
                   URLLoadParams:UrlLoadParams::InCurrentTab(search_url)
                    isSearchType:YES];
  [mediator disconnect];

  histogram_tester.ExpectTotalCount(kVoiceSearchManualHandoffOutcomeHistogram,
                                    0);
}

// Tests that `sendVoiceSearchQuery:` appends `inm=vs` (and not `vse=1`) for
// Google DSE regular search, leaves non-voice `sendText:` untagged, and omits
// `inm` for non-Google DSEs.
TEST_F(ComposeboxInputPlateMediatorTest,
       SendVoiceSearchQueryTagsGoogleSearchWithInmVsOnly) {
  VoiceSearchNavigationTabHelper::CreateForWebState(
      web_state_list_->GetActiveWebState());
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator_.URLLoader = fake_loader;

  SetDSEGoogle(true);
  [mediator_ sendVoiceSearchQuery:@"weather today"];

  ASSERT_TRUE(fake_loader.loadedURL.is_valid());
  std::string inm_value;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(fake_loader.loadedURL, "inm", &inm_value));
  EXPECT_EQ("vs", inm_value);
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(fake_loader.loadedURL, "vse", &inm_value));

  [mediator_ sendText:@"weather today"];
  ASSERT_TRUE(fake_loader.loadedURL.is_valid());
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(fake_loader.loadedURL, "inm", &inm_value));

  SetDSEGoogle(false);
  [mediator_ sendVoiceSearchQuery:@"weather today"];

  ASSERT_TRUE(fake_loader.loadedURL.is_valid());
  EXPECT_EQ("search.yahoo.com", fake_loader.loadedURL.host());
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(fake_loader.loadedURL, "inm", &inm_value));
}

// Tests that a query received through the legacy `VoiceSearchDelegate` is
// tagged with `inm=vs` and marks the navigation as a Voice Search result,
// without relying on Text-To-Speech.
TEST_F(ComposeboxInputPlateMediatorTest,
       VoiceSearchDelegateQueryIsTaggedAsVoiceSearch) {
  web::WebState* web_state = web_state_list_->GetActiveWebState();
  VoiceSearchNavigationTabHelper::CreateForWebState(web_state);
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator_.URLLoader = fake_loader;
  SetDSEGoogle(true);

  [mediator_ voiceSearchDidReceiveSearchQuery:@"weather today"];

  ASSERT_TRUE(fake_loader.loadedURL.is_valid());
  std::string inm_value;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(fake_loader.loadedURL, "inm", &inm_value));
  EXPECT_EQ("vs", inm_value);
  EXPECT_TRUE(VoiceSearchNavigationTabHelper::FromWebState(web_state)
                  ->IsExpectingVoiceSearch());
}

// Tests that `sendVoiceSearchQuery:` in AIM mode appends `inm=vs` to the
// generated Google Search URL.
TEST_F(ComposeboxInputPlateMediatorTest,
       SendVoiceSearchQueryInAimAppendsInmVs) {
  VoiceSearchNavigationTabHelper::CreateForWebState(
      web_state_list_->GetActiveWebState());
  auto config_params = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      real_session = service_->CreateSession(
          std::move(config_params),
          contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
  contextual_search::ContextualSearchContextController* real_controller =
      real_session->GetController();

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::MockContextualSearchSessionHandle* raw_mock =
      mock_session.get();
  ON_CALL(*raw_mock, GetController())
      .WillByDefault(testing::Return(real_controller));

  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* test_mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther,
                     ComposeboxMode::kAIM);
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  test_mediator.URLLoader = fake_loader;
  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [test_mediator disconnect];
  }));

  EXPECT_CALL(*raw_mock, CreateSearchUrl(testing::_, testing::_))
      .WillOnce([](std::unique_ptr<
                       contextual_search::ContextualSearchContextController::
                           CreateSearchUrlRequestInfo> info,
                   base::OnceCallback<void(GURL)> callback) {
        std::move(callback).Run(
            GURL("https://www.google.com/search?q=voice+aim&udm=50"));
      });

  [test_mediator sendVoiceSearchQuery:@"voice aim"];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_loader.loadURLCallCount == 1u; }));

  std::string inm_value;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(fake_loader.loadedURL, "inm", &inm_value));
  EXPECT_EQ("vs", inm_value);
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(fake_loader.loadedURL, "vse", &inm_value));
}

// Tests that `didCreateSearchURL:fromVoiceSearch:YES` in Cobrowse AIM mode
// sets `inm=vs` on the `CobrowseContext` URL before handing off to Assistant.
TEST_F(ComposeboxInputPlateMediatorTest,
       DidCreateSearchURLFromVoiceSearchInCobrowseAppendsInmVs) {
  base::test::ScopedFeatureList cobrowse_features;
  cobrowse_features.InitWithFeatures(
      {contextual_tasks::kContextualTasks, kAimCobrowse}, {});

  SetAIMEligible(true);
  EXPECT_CALL(*aim_eligibility_service_, IsCobrowseEligible())
      .WillRepeatedly(testing::Return(true));
  SetDSEGoogle(true);

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  PrepareForAutoAttachment(active_web_state);

  TestBrowser browser(profile_.get());
  CobrowseBrowserAgent::CreateForBrowser(&browser);
  CobrowseBrowserAgent* cobrowse_agent =
      CobrowseBrowserAgent::FromBrowser(&browser);

  id mock_browser_coordinator_handler =
      OCMProtocolMock(@protocol(BrowserCoordinatorCommands));
  id mock_scene_handler = OCMProtocolMock(@protocol(SceneCommands));

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther,
                     ComposeboxMode::kAIM, cobrowse_agent,
                     mock_browser_coordinator_handler, mock_scene_handler);
  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;
  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  base::UnguessableToken identifier = [mediator
      createInputItemForWebState:active_web_state
                          source:ComposeboxInputItemSource::kCurrentTab];
  ComposeboxInputItem* tab_item = consumer.items.firstObject;
  ASSERT_TRUE(tab_item);
  EXPECT_EQ(tab_item.identifier, identifier);
  tab_item.serverToken = base::UnguessableToken::Create();
  [mediator setState:ComposeboxInputItemState::kLoaded onItem:tab_item];

  GURL search_url("https://www.google.com/search?q=voice+cobrowse&udm=50");
  [mediator didCreateSearchURL:search_url fromVoiceSearch:YES];

  CobrowseContext* context = cobrowse_agent->GetCobrowseContext();
  ASSERT_TRUE(context);
  std::string inm_value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(context.url, "inm", &inm_value));
  EXPECT_EQ("vs", inm_value);
  EXPECT_FALSE(net::GetValueForKeyInQuery(context.url, "vse", &inm_value));
}

// Tests that sending text in regular search mode with no attachments bypasses
// the session and loads a standard search URL.
TEST_F(ComposeboxInputPlateMediatorTest,
       SendText_RegularSearch_NoAttachments_BypassesSession) {
  auto config_params = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  auto real_session = service_->CreateSession(
      std::move(config_params),
      contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
  auto* real_controller = real_session->GetController();

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::MockContextualSearchSessionHandle* raw_mock =
      mock_session.get();

  ON_CALL(*raw_mock, GetController())
      .WillByDefault(testing::Return(real_controller));

  // Expect that the session is NOT used to create the URL.
  EXPECT_CALL(*raw_mock, CreateSearchUrl(testing::_, testing::_)).Times(0);

  ComposeboxInputPlateMediator* test_mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther,
                     ComposeboxMode::kRegularSearch);

  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  test_mediator.URLLoader = fake_loader;

  [test_mediator sendText:@"test query"];

  // Verify that a standard search URL was loaded.
  GURL loaded_url = fake_loader.loadedURL;
  EXPECT_TRUE(loaded_url.is_valid());
  std::string query_param;
  EXPECT_TRUE(net::GetValueForKeyInQuery(loaded_url, "q", &query_param));
  EXPECT_EQ(query_param, "test query");

  // Verify no udm parameter is present.
  std::string udm_param;
  EXPECT_FALSE(net::GetValueForKeyInQuery(loaded_url, "udm", &udm_param));

  [test_mediator disconnect];
}

// Tests that sending text in AIM mode (even without attachments) uses the
// session and sets the search URL type to kAim.
TEST_F(ComposeboxInputPlateMediatorTest,
       SendText_AimSearch_SetsAimSearchUrlType) {
  auto config_params = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  auto real_session = service_->CreateSession(
      std::move(config_params),
      contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
  auto* real_controller = real_session->GetController();

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::MockContextualSearchSessionHandle* raw_mock =
      mock_session.get();

  ON_CALL(*raw_mock, GetController())
      .WillByDefault(testing::Return(real_controller));

  SetAIMEligible(true);
  ComposeboxInputPlateMediator* test_mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther,
                     ComposeboxMode::kAIM);

  bool called = false;
  EXPECT_CALL(*raw_mock, CreateSearchUrl(testing::_, testing::_))
      .WillOnce(
          [&called](std::unique_ptr<
                        contextual_search::ContextualSearchContextController::
                            CreateSearchUrlRequestInfo> info,
                    base::OnceCallback<void(GURL)> callback) {
            EXPECT_EQ(info->search_url_type,
                      contextual_search::ContextualSearchContextController::
                          SearchUrlType::kAim);
            called = true;
          });

  [test_mediator sendText:@"test query"];
  ASSERT_TRUE(base::test::RunUntil([&]() { return called; }));

  [test_mediator disconnect];
}

// Tests that, with dynamic AIM fulfillment, a search accepted in regular search
// while AI Mode is on and nothing is attached opens AI Mode through the session
// rather than loading the plain search URL.
TEST_F(ComposeboxInputPlateMediatorTest,
       DynamicAimFulfillmentSearchInAIModeWithoutAttachmentsUsesSession) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures({omnibox::kDynamicAimFulfillment}, {});
  SetAIMEligible(true);
  SetDSEGoogle(true);
  auto real_session = service_->CreateSession(
      std::make_unique<
          contextual_search::ContextualSearchContextController::ConfigParams>(),
      contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  contextual_search::MockContextualSearchSessionHandle* raw_mock =
      mock_session.get();
  ON_CALL(*raw_mock, GetController())
      .WillByDefault(testing::Return(real_session->GetController()));
  ComposeboxInputPlateMediator* test_mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther,
                     ComposeboxMode::kRegularSearch);
  base::ScopedClosureRunner disconnect_runner(base::BindOnce(
      [](ComposeboxInputPlateMediator* mediator) { [mediator disconnect]; },
      test_mediator));
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  test_mediator.URLLoader = fake_loader;
  omnibox::ModelConfig* model_config = searchbox_config_.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  model_config->mutable_rule()->set_allow_all_input_types(true);
  searchbox_config_.mutable_rule_set()->add_allowed_models(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  ForwardSearchboxConfig();
  // Picking a model enters AI Mode, shown as the AI Mode tool in the UI.
  [test_mediator setModel:omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR
       explicitUserAction:YES];
  ASSERT_EQ([test_mediator composeboxMode], ComposeboxMode::kAIM);

  bool called = false;
  EXPECT_CALL(*raw_mock, CreateSearchUrl(testing::_, testing::_))
      .WillOnce(
          [&called](std::unique_ptr<
                        contextual_search::ContextualSearchContextController::
                            CreateSearchUrlRequestInfo> info,
                    base::OnceCallback<void(GURL)> callback) {
            EXPECT_EQ(info->search_url_type,
                      contextual_search::ContextualSearchContextController::
                          SearchUrlType::kAim);
            called = true;
          });

  GURL search_url("https://www.google.com/search?q=query");
  [test_mediator omniboxDidAcceptText:u"query"
                       destinationURL:search_url
                        URLLoadParams:UrlLoadParams::InCurrentTab(search_url)
                         isSearchType:YES];

  ASSERT_TRUE(base::test::RunUntil([&]() { return called; }));
  EXPECT_EQ(fake_loader.loadURLCallCount, 0u);
}

// Fixture for submits with dynamic AIM fulfillment, in regular search with an
// uploaded Drive file, which the Search results page takes in the
// `any_combination_all_types` mode.
class ComposeboxInputPlateMediatorDynamicAimFulfillmentSubmitTest
    : public ComposeboxInputPlateMediatorTest {
 protected:
  void SetUp() override {
    ComposeboxInputPlateMediatorTest::SetUp();
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        omnibox::kDynamicAimFulfillment,
        {{"srp_input_mode", "any_combination_all_types"}});
    SetAIMEligible(true);
    SetDSEGoogle(true);

    real_session_ = service_->CreateSession(
        std::make_unique<contextual_search::ContextualSearchContextController::
                             ConfigParams>(),
        contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
    auto session = std::make_unique<
        testing::NiceMock<TestContextualSearchSessionHandle>>();
    session_ = session.get();
    ON_CALL(*session_, GetController())
        .WillByDefault(testing::Return(real_session_->GetController()));
    ON_CALL(*session_, CreateContextToken())
        .WillByDefault(testing::Return(server_token_));
    contextual_search::FileInfo drive_file;
    drive_file.file_token = server_token_;
    drive_file.input_data = std::make_unique<lens::ContextualInputData>();
    drive_file.input_data->drive_id = "drive_file_id";
    ON_CALL(*session_, GetUploadedContextFileInfos())
        .WillByDefault(testing::Return(
            std::vector<contextual_search::FileInfo>{drive_file}));
    submit_mediator_ =
        CreateMediator(std::move(session), ComposeboxEntrypoint::kOther,
                       ComposeboxMode::kRegularSearch);
    omnibox::ModelConfig* model_config = searchbox_config_.add_model_configs();
    model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
    model_config->mutable_rule()->set_allow_all_input_types(true);
    searchbox_config_.mutable_rule_set()->add_allowed_models(
        omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
    ForwardSearchboxConfig();

    [submit_mediator_ processDriveFileWithIdentifier:@"drive_file_id"
                                                name:@"drive_file_name"
                                            mimeType:@"application/pdf"
                                                icon:nil];
    [submit_mediator_
        onContextUploadStatusChanged:server_token_
                            mimeType:lens::MimeType::kPdf
                 contextUploadStatus:contextual_search::ContextUploadStatus::
                                         kUploadSuccessful
                           errorType:std::nullopt];
  }

  void TearDown() override {
    session_ = nullptr;
    [submit_mediator_ disconnect];
    submit_mediator_ = nil;
    real_session_.reset();
    ComposeboxInputPlateMediatorTest::TearDown();
  }

  // Expects one `CreateSearchUrl` call and stores its request in
  // `search_url_request_` and its callback in `search_url_callback_`.
  void ExpectCreateSearchUrl() {
    EXPECT_CALL(*session_, CreateSearchUrl(testing::_, testing::_))
        .WillOnce(
            [this](std::unique_ptr<
                       contextual_search::ContextualSearchContextController::
                           CreateSearchUrlRequestInfo> info,
                   base::OnceCallback<void(GURL)> callback) {
              search_url_request_ = std::move(info);
              search_url_callback_ = std::move(callback);
            });
  }

  // Waits for the `CreateSearchUrl` call set up by `ExpectCreateSearchUrl()`.
  [[nodiscard]] bool WaitForCreateSearchUrl() {
    return base::test::RunUntil([&]() { return !!search_url_request_; });
  }

  const base::UnguessableToken server_token_ = base::UnguessableToken::Create();
  // Outlives `submit_mediator_`, which records session end metrics on
  // disconnect.
  contextual_search::ContextualSearchMetricsRecorder metrics_recorder_{
      contextual_search::ContextualSearchSource::kOmnibox};
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      real_session_;
  raw_ptr<TestContextualSearchSessionHandle> session_ = nullptr;
  ComposeboxInputPlateMediator* submit_mediator_;
  std::unique_ptr<contextual_search::ContextualSearchContextController::
                      CreateSearchUrlRequestInfo>
      search_url_request_;
  base::OnceCallback<void(GURL)> search_url_callback_;
};

// Tests that a query with attachments that the Search results page takes is
// sent there, without the AI Mode `udm` param.
TEST_F(ComposeboxInputPlateMediatorDynamicAimFulfillmentSubmitTest,
       SendsTextToSearchResultsPage) {
  ExpectCreateSearchUrl();

  [submit_mediator_ sendText:@"test query"];

  ASSERT_TRUE(WaitForCreateSearchUrl());
  EXPECT_EQ(search_url_request_->search_url_type,
            contextual_search::ContextualSearchContextController::
                SearchUrlType::kSrp);
  EXPECT_FALSE(search_url_request_->additional_params.contains("udm"));
}

// Tests that an AI Mode suggestion accepted in regular search opens AI Mode
// even though routing chose the Search results page.
TEST_F(ComposeboxInputPlateMediatorDynamicAimFulfillmentSubmitTest,
       AIModeSuggestionOpensAIMode) {
  ExpectCreateSearchUrl();

  GURL suggestion_url("https://www.google.com/search?q=query&udm=50");
  [submit_mediator_
      omniboxDidAcceptText:u"query"
            destinationURL:suggestion_url
             URLLoadParams:UrlLoadParams::InCurrentTab(suggestion_url)
              isSearchType:YES];

  ASSERT_TRUE(WaitForCreateSearchUrl());
  EXPECT_EQ(search_url_request_->search_url_type,
            contextual_search::ContextualSearchContextController::
                SearchUrlType::kAim);
  EXPECT_EQ(search_url_request_->additional_params["udm"], "50");
}

// Tests that a query in AI Mode, here entered by picking a model, is sent to AI
// Mode with the `udm` param.
TEST_F(ComposeboxInputPlateMediatorDynamicAimFulfillmentSubmitTest,
       SendsTextInAIModeToAIMode) {
  [submit_mediator_ setModel:omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR
          explicitUserAction:YES];
  ExpectCreateSearchUrl();

  [submit_mediator_ sendText:@"test query"];

  ASSERT_TRUE(WaitForCreateSearchUrl());
  EXPECT_EQ(search_url_request_->search_url_type,
            contextual_search::ContextualSearchContextController::
                SearchUrlType::kAim);
  EXPECT_EQ(search_url_request_->additional_params["udm"], "50");
}

// Tests that a query sent to the Search results page records that destination.
TEST_F(ComposeboxInputPlateMediatorDynamicAimFulfillmentSubmitTest,
       RecordsSearchResultsPageDestination) {
  base::HistogramTester histogram_tester;
  ON_CALL(*session_, GetMetricsRecorder())
      .WillByDefault(testing::Return(&metrics_recorder_));
  ExpectCreateSearchUrl();

  [submit_mediator_ sendText:@"test query"];

  ASSERT_TRUE(WaitForCreateSearchUrl());
  // Nothing is recorded until the query is sent.
  histogram_tester.ExpectTotalCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox", 0);

  std::move(search_url_callback_)
      .Run(GURL("https://www.google.com/search?q=test+query"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester
               .GetAllSamples(
                   "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox")
               .size() > 0;
  }));
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox",
      contextual_search::ContextualSearchDynamicAimFulfillmentDestination::kSrp,
      1);
}

// Tests that a query sent to AI Mode records that destination.
TEST_F(ComposeboxInputPlateMediatorDynamicAimFulfillmentSubmitTest,
       RecordsAIModeDestination) {
  base::HistogramTester histogram_tester;
  ON_CALL(*session_, GetMetricsRecorder())
      .WillByDefault(testing::Return(&metrics_recorder_));
  [submit_mediator_ setModel:omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR
          explicitUserAction:YES];
  ExpectCreateSearchUrl();

  [submit_mediator_ sendText:@"test query"];

  ASSERT_TRUE(WaitForCreateSearchUrl());
  // Nothing is recorded until the query is sent.
  histogram_tester.ExpectTotalCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox", 0);

  std::move(search_url_callback_)
      .Run(GURL("https://www.google.com/search?q=test+query"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester
               .GetAllSamples(
                   "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox")
               .size() > 0;
  }));
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox",
      contextual_search::ContextualSearchDynamicAimFulfillmentDestination::kAim,
      1);
}

// Tests that, with dynamic AIM fulfillment and an attachment present before the
// handoff, accepting an AI Mode suggestion for the unchanged transcript records
// `kSubmittedUnmodifiedAIM`.
TEST_F(ComposeboxInputPlateMediatorDynamicAimFulfillmentSubmitTest,
       ManualHandoffWithExistingAttachmentSubmittedToAIMode) {
  base::test::ScopedFeatureList feature_list(kVoiceSearchEvolutionPhase1);
  base::HistogramTester histogram_tester;
  GURL suggestion_url("https://www.google.com/search?q=test+query&udm=50");

  [submit_mediator_
      notifyVoiceSearchTranscriptForEditingInserted:@"test query"];
  [submit_mediator_
      omniboxDidAcceptText:u"test query"
            destinationURL:suggestion_url
             URLLoadParams:UrlLoadParams::InCurrentTab(suggestion_url)
              isSearchType:YES];

  histogram_tester.ExpectUniqueSample(
      kVoiceSearchManualHandoffOutcomeHistogram,
      VoiceSearchManualHandoffOutcome::kSubmittedUnmodifiedAIM, 1);
}

// Fixture with dynamic AIM fulfillment enabled and a regular search mediator
// whose session has a metrics recorder, with nothing attached.
class ComposeboxInputPlateMediatorDestinationMetricsTest
    : public ComposeboxInputPlateMediatorTest {
 protected:
  void SetUp() override {
    ComposeboxInputPlateMediatorTest::SetUp();
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeatures({omnibox::kDynamicAimFulfillment},
                                          {});
    SetAIMEligible(true);
    SetDSEGoogle(true);
    auto session = std::make_unique<
        testing::NiceMock<TestContextualSearchSessionHandle>>();
    ON_CALL(*session, GetController())
        .WillByDefault(testing::Return(&controller_));
    ON_CALL(*session, GetMetricsRecorder())
        .WillByDefault(testing::Return(&metrics_recorder_));
    plain_mediator_ =
        CreateMediator(std::move(session), ComposeboxEntrypoint::kOther,
                       ComposeboxMode::kRegularSearch);
    url_loader_ = [[FakeComposeboxURLLoader alloc] init];
    plain_mediator_.URLLoader = url_loader_;
  }

  void TearDown() override {
    [plain_mediator_ disconnect];
    plain_mediator_ = nil;
    ComposeboxInputPlateMediatorTest::TearDown();
  }

  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      controller_;
  contextual_search::ContextualSearchMetricsRecorder metrics_recorder_{
      contextual_search::ContextualSearchSource::kOmnibox};
  ComposeboxInputPlateMediator* plain_mediator_;
  FakeComposeboxURLLoader* url_loader_;
};

// Tests that a search accepted in regular search with nothing attached records
// the Search results page destination.
TEST_F(ComposeboxInputPlateMediatorDestinationMetricsTest,
       PlainSearchRecordsSearchResultsPageDestination) {
  base::HistogramTester histogram_tester;

  GURL search_url("https://www.google.com/search?q=query");
  [plain_mediator_ omniboxDidAcceptText:u"query"
                         destinationURL:search_url
                          URLLoadParams:UrlLoadParams::InCurrentTab(search_url)
                           isSearchType:YES];

  EXPECT_EQ(url_loader_.loadedURL, search_url);
  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox",
      contextual_search::ContextualSearchDynamicAimFulfillmentDestination::kSrp,
      1);
}

// Tests that a URL suggestion accepted in regular search doesn't record a
// destination, since it isn't a query.
TEST_F(ComposeboxInputPlateMediatorDestinationMetricsTest,
       URLSuggestionDoesNotRecordDestination) {
  base::HistogramTester histogram_tester;

  GURL page_url("https://example.com/");
  [plain_mediator_ omniboxDidAcceptText:u"example.com"
                         destinationURL:page_url
                          URLLoadParams:UrlLoadParams::InCurrentTab(page_url)
                           isSearchType:NO];

  EXPECT_EQ(url_loader_.loadedURL, page_url);
  histogram_tester.ExpectTotalCount(
      "ContextualSearch.DynamicAimFulfillment.Destination.Omnibox", 0);
}

// Tests that closing an attached tab in cobrowse mode removes the item and
// notifies `OnTabClosedOrNavigated` rather than `DeleteFile`.
TEST_F(ComposeboxInputPlateMediatorTest, RemovesAttachedTabOnCloseInCobrowse) {
  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;

  ON_CALL(*raw_mock_session, CreateContextToken()).WillByDefault([]() {
    return base::UnguessableToken::Create();
  });
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);
  SessionID tab_session_id =
      active_web_state->GetUniqueIdentifier().ToSessionID();

  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kTabPicker];

  ASSERT_EQ(consumer.items.count, 1U);
  EXPECT_EQ(consumer.items.firstObject.type,
            ComposeboxInputItemType::kComposeboxInputItemTypeTab);

  base::UnguessableToken server_token = base::UnguessableToken::Create();
  consumer.items.firstObject.serverToken = server_token;

  EXPECT_CALL(
      *raw_mock_session,
      OnTabClosedOrNavigated(tab_session_id, std::optional<GURL>(std::nullopt),
                             std::optional<std::string>(std::nullopt)))
      .Times(1);
  EXPECT_CALL(*raw_mock_session, DeleteFile(testing::_)).Times(0);

  // Close the attached tab.
  web_state_list_->CloseWebStateAt(0, WebStateList::ClosingReason::kUserAction);

  // In cobrowse mode, the attached tab must be removed.
  EXPECT_EQ(consumer.items.count, 0U);
}

// Tests that closing an attached tab in Cobrowse mode after its visible URL
// changed still removes stale items for that WebStateID and clears its
// user-removed state.
TEST_F(ComposeboxInputPlateMediatorTest,
       CloseAttachedTabAfterURLChangeRemovesStaleItem) {
  ComposeboxInputPlateMediator* mediator = CreateMediator();

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  web::WebStateID web_state_id = active_web_state->GetUniqueIdentifier();
  const GURL page_1_url("https://www.example.com/page1");
  const GURL page_2_url("https://www.example.com/page2");

  active_web_state->SetVisibleURL(page_1_url);
  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);

  // Simulate a pending browser-initiated navigation that updated the tab's
  // visible URL before `didFinishNavigation:` committed, leaving `page_1_url`
  // attached for `web_state_id`. Also attach and user-remove an item for
  // `page_2_url` so `isWebStateIDRemovedByUser:` returns `YES`.
  active_web_state->SetVisibleURL(page_2_url);
  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kCurrentTab];
  ASSERT_EQ(consumer.items.count, 2U);
  [mediator removeItem:consumer.items[1]];
  ASSERT_EQ(consumer.items.count, 1U);
  ASSERT_EQ(consumer.items[0].tabURL, page_1_url);
  ASSERT_TRUE([mediator isWebStateIDRemovedByUser:web_state_id]);

  // Closing the tab must remove all items for `web_state_id` regardless of
  // URL and reset `isWebStateIDRemovedByUser:`.
  web_state_list_->CloseWebStateAt(0, WebStateList::ClosingReason::kUserAction);

  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_FALSE([mediator isWebStateIDRemovedByUser:web_state_id]);
}

// Tests that removing an auto-added tab in Co-browse mode prevents it from
// being automatically re-added when the omnibox is focused or re-focused.
TEST_F(ComposeboxInputPlateMediatorTest,
       AutoAddedTabRemovedStaysRemovedOnRefocus) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* mediator = CreateMediator();

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* fake_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(fake_web_state);
  // Make the tab eligible for auto-attachment. Otherwise auto-attachment
  // returns at the eligibility check before checking whether the tab was
  // removed, and the expectations below would pass vacuously.
  PrepareForAutoAttachment(fake_web_state);
  web::WebStateID web_state_id = fake_web_state->GetUniqueIdentifier();

  // Create an auto-added item for the active tab.
  [mediator createInputItemForWebState:fake_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  ASSERT_TRUE(item != nil);
  item.isAutoAdded = YES;

  EXPECT_FALSE([mediator isWebStateIDRemovedByUser:web_state_id]);

  // Explicitly remove the item.
  [mediator removeItem:item];
  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_TRUE([mediator isWebStateIDRemovedByUser:web_state_id]);

  // Refocusing the omnibox must not clear removed state or trigger
  // auto-attachment.
  [mediator setOmniboxFocused:NO];
  [mediator setOmniboxFocused:YES];
  EXPECT_TRUE([mediator isWebStateIDRemovedByUser:web_state_id]);
  EXPECT_EQ(consumer.items.count, 0U);

  // Page load completion events must also not clear removed state.
  fake_web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_TRUE([mediator isWebStateIDRemovedByUser:web_state_id]);
  EXPECT_EQ(consumer.items.count, 0U);
}

// Tests that navigating to a new URL re-enables auto-attachment for the tab
// even if it was previously removed.
TEST_F(ComposeboxInputPlateMediatorTest,
       AutoAddedTabRemovedReaddedAfterCommittedNavigation) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* mediator = CreateMediator();

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);
  web::WebStateID web_state_id = active_web_state->GetUniqueIdentifier();

  // Create an auto-added item for the active tab.
  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  ASSERT_TRUE(item != nil);
  item.isAutoAdded = YES;

  // User explicitly removes the tab.
  [mediator removeItem:item];
  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_TRUE([mediator isWebStateIDRemovedByUser:web_state_id]);

  // Simulate navigating the web state to a same-document URL (should stay
  // removed).
  web::FakeWebState* fake_web_state =
      static_cast<web::FakeWebState*>(active_web_state);
  web::FakeNavigationContext same_doc_context;
  same_doc_context.SetHasCommitted(true);
  same_doc_context.SetIsSameDocument(true);
  fake_web_state->OnNavigationFinished(&same_doc_context);
  EXPECT_TRUE([mediator isWebStateIDRemovedByUser:web_state_id]);

  // Simulate navigating the web state to a new document (committed).
  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  context.SetIsSameDocument(false);
  fake_web_state->OnNavigationFinished(&context);

  // The new page navigation clears the removed state, re-enabling
  // auto-attachment.
  EXPECT_FALSE([mediator isWebStateIDRemovedByUser:web_state_id]);
}

// Tests that deselecting a tab in the tab picker prevents it from being
// auto-added on subsequent focus in Co-browse mode.
TEST_F(ComposeboxInputPlateMediatorTest,
       TabPickerDeselectedTabStaysRemovedOnFocus) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* mediator = CreateMediator();

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);
  web::WebStateID web_state_id = active_web_state->GetUniqueIdentifier();

  // Create an item for the active tab.
  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  EXPECT_FALSE([mediator isWebStateIDRemovedByUser:web_state_id]);

  // Deselect the tab via tab picker removal.
  [mediator removeDeselectedIDs:{web_state_id}];
  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_TRUE([mediator isWebStateIDRemovedByUser:web_state_id]);

  // Explicitly attaching the tab clears its removed status.
  [mediator attachTabSelection:ComposeboxTabSelection{
                                   .selected_ids = {web_state_id}}];
  EXPECT_FALSE([mediator isWebStateIDRemovedByUser:web_state_id]);
}

// Tests that in Co-browse mode, auto-attachment is not triggered when
// unfocused, and changing active WebState while unfocused removes stale
// auto-added items without attaching new ones.
TEST_F(ComposeboxInputPlateMediatorTest,
       AutoAddedTabOnlyAttachedWhenOmniboxFocused) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* mediator = CreateMediator();

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* fake_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(fake_web_state);
  // Make the tab eligible for auto-attachment so that the expectations below
  // exercise the omnibox focus check rather than eligibility.
  PrepareForAutoAttachment(fake_web_state);

  // 1. Navigation / page load events when unfocused do NOT auto-attach.
  fake_web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_EQ(consumer.items.count, 0U);

  // 2. Create an auto-added item for the active tab to simulate an attached
  // tab.
  [mediator createInputItemForWebState:fake_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  item.isAutoAdded = YES;

  // 3. Changing active WebState while unfocused removes any auto-added items
  // without attaching the new one.
  [mediator setOmniboxFocused:NO];

  auto second_web_state = std::make_unique<web::FakeWebState>();
  // Make the new tab eligible too, so that step 3 exercises the focus check.
  PrepareForAutoAttachment(second_web_state.get());
  web_state_list_->InsertWebState(
      std::move(second_web_state),
      WebStateList::InsertionParams::AtIndex(1).Activate());

  EXPECT_EQ(consumer.items.count, 0U);
}

// Tests that auto-adding a tab ignores ineligible web states (e.g., NTP) and
// removes any previously auto-added items.
TEST_F(ComposeboxInputPlateMediatorTest,
       AutoAddedTabIgnoredOnIneligibleWebState) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* mediator = CreateMediator();

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);

  // Create an auto-added item for the initial active tab.
  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  ASSERT_TRUE(item != nil);
  item.isAutoAdded = YES;

  // Change active tab's URL to NTP (an ineligible web state).
  web::FakeWebState* fake_web_state =
      static_cast<web::FakeWebState*>(active_web_state);
  fake_web_state->SetVisibleURL(GURL("chrome://newtab/"));

  // Attempt to auto-attach the current tab content on NTP.
  [mediator updateAutoAttachedCurrentTab];

  // The previously auto-added item should be removed, and no new item added.
  EXPECT_EQ(consumer.items.count, 0U);
}

// Tests that failed attachments do not trigger the error snackbar for
// auto-added items, but do trigger it for manual user attachments.
TEST_F(ComposeboxInputPlateMediatorTest,
       AutoAddedFailedAttachmentDoesNotShowSnackbar) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* mediator = CreateMediator();

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  TestComposeboxInputPlateMediatorDelegate* delegate =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  mediator.delegate = delegate;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);

  // 1. Auto-added item failure: should NOT trigger the snackbar.
  base::UnguessableToken auto_item_id = [mediator
      createInputItemForWebState:active_web_state
                          source:ComposeboxInputItemSource::kTabPicker];
  ComposeboxInputItem* auto_item = consumer.items.firstObject;
  ASSERT_TRUE(auto_item != nil);
  auto_item.isAutoAdded = YES;

  [mediator handleFailedAttachment:auto_item_id];
  EXPECT_FALSE(delegate.showedSnackbarForItemUploadDidFail);
  EXPECT_EQ(consumer.items.count, 0U);

  // 2. User-attached item failure: SHOULD trigger the snackbar.
  base::UnguessableToken user_item_id = [mediator
      createInputItemForWebState:active_web_state
                          source:ComposeboxInputItemSource::kTabPicker];
  ComposeboxInputItem* user_item = consumer.items.firstObject;
  ASSERT_TRUE(user_item != nil);
  user_item.isAutoAdded = NO;

  [mediator handleFailedAttachment:user_item_id];
  EXPECT_TRUE(delegate.showedSnackbarForItemUploadDidFail);
  EXPECT_EQ(consumer.items.count, 0U);
}

// Tests that `handlePageContextResponse:webState:identifier:` uploads the tab
// context even when the WebState has no `SnapshotTabHelper` attached.
TEST_F(ComposeboxInputPlateMediatorTest,
       HandlePageContextResponseWithoutSnapshotTabHelperUploadsTab) {
  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;

  base::UnguessableToken expected_server_token =
      base::UnguessableToken::Create();
  ON_CALL(*raw_mock_session, CreateContextToken())
      .WillByDefault(testing::Return(expected_server_token));
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);

  base::UnguessableToken identifier = [mediator
      createInputItemForWebState:active_web_state
                          source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);

  EXPECT_CALL(*raw_mock_session,
              StartTabContextUploadFlow(testing::Eq(expected_server_token),
                                        testing::NotNull(), testing::_))
      .Times(1);

  auto page_context =
      std::make_unique<optimization_guide::proto::PageContext>();
  page_context->mutable_annotated_page_content();
  [mediator handlePageContextResponse:std::move(page_context)
                             webState:active_web_state
                           identifier:identifier];

  EXPECT_EQ(consumer.items.firstObject.serverToken, expected_server_token);
}

// Test that adding image items assigns sequential `uploadIndex` values, and
// removing an earlier image does not reuse its index for subsequent images.
TEST_F(ComposeboxInputPlateMediatorTest, ImageAttachmentUploadIndex) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  UIImage* image = [[UIImage alloc] init];
  NSItemProvider* provider = [[NSItemProvider alloc] initWithObject:image];
  provider.suggestedName = @"IMG_0001";

  [mediator_
      processImageItemProvider:provider
                       assetID:@"1"
                        source:ComposeboxInputItemSource::kGalleryPicker];
  [mediator_
      processImageItemProvider:provider
                       assetID:@"2"
                        source:ComposeboxInputItemSource::kGalleryPicker];

  ASSERT_EQ(consumer_.items.count, 2U);
  EXPECT_TRUE([consumer_.items[0].title isEqualToString:@"IMG_0001"]);
  EXPECT_EQ(consumer_.items[0].uploadIndex, 0);
  EXPECT_EQ(consumer_.items[1].uploadIndex, 1);

  [mediator_ removeItem:consumer_.items[0]];
  ASSERT_EQ(consumer_.items.count, 1U);
  EXPECT_EQ(consumer_.items[0].uploadIndex, 1);

  [mediator_
      processImageItemProvider:provider
                       assetID:@"3"
                        source:ComposeboxInputItemSource::kGalleryPicker];

  ASSERT_EQ(consumer_.items.count, 2U);
  EXPECT_EQ(consumer_.items[0].uploadIndex, 1);
  EXPECT_EQ(consumer_.items[1].uploadIndex, 2);
}

// Test that removing or invalidating an attachment item whose server upload has
// not started (`serverToken` is empty) does not call `DeleteFile`.
TEST_F(ComposeboxInputPlateMediatorTest,
       RemovingOrInvalidatingItemWithEmptyServerTokenDoesNotCallDeleteFile) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;

  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));
  EXPECT_CALL(*raw_mock_session, DeleteFile(testing::_)).Times(0);

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);

  // 1. Removing an item with an empty `serverToken` via `removeItem:` must not
  // call `DeleteFile`.
  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  ASSERT_TRUE(item.serverToken.is_empty());

  [mediator removeItem:item];
  EXPECT_EQ(consumer.items.count, 0U);

  // 2. Invalidating an item with an empty `serverToken` on mode change must not
  // call `DeleteFile`.
  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* invalidated_item = consumer.items.firstObject;
  ASSERT_TRUE(invalidated_item.serverToken.is_empty());

  [mediator inputStateManager:nil
                didChangeMode:ComposeboxMode::kImageGeneration
       invalidatedAttachments:@[ invalidated_item ]];
  EXPECT_EQ(consumer.items.count, 0U);
}

// Tests that adding and removing the image of Create Images reloads the
// suggestions with the input state up to date.
TEST_F(ComposeboxInputPlateMediatorTest,
       CreateImagesImageChangesReloadSuggestionsWithUpToDateState) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetCreateImageEligible(true);
  auto real_session = service_->CreateSession(
      std::make_unique<
          contextual_search::ContextualSearchContextController::ConfigParams>(),
      contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(real_session->GetController()));
  std::vector<contextual_search::FileInfo> uploaded_files;
  ON_CALL(*raw_mock_session, GetUploadedContextFileInfos())
      .WillByDefault(testing::ReturnPointee(&uploaded_files));
  ON_CALL(*raw_mock_session, DeleteFile(testing::_))
      .WillByDefault([&uploaded_files](const base::UnguessableToken&) {
        uploaded_files.clear();
        return true;
      });
  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther,
                     ComposeboxMode::kImageGeneration);
  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));
  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;
  TestComposeboxInputPlateMediatorDelegate* delegate =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  delegate.mediator = mediator;
  mediator.delegate = delegate;
  [mediator createInputItemForWebState:web_state_list_->GetActiveWebState()
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  item.serverToken = base::UnguessableToken::Create();

  // The signals can be ready before the context change is notified.
  uploaded_files.resize(1);
  uploaded_files[0].mime_type = lens::MimeType::kImage;
  [mediator
      onContextUploadStatusChanged:item.serverToken
                          mimeType:lens::MimeType::kImage
               contextUploadStatus:contextual_search::ContextUploadStatus::
                                       kProcessingSuggestSignalsReady
                         errorType:std::nullopt];
  ASSERT_TRUE(delegate.lastReloadInputState.has_value());
  EXPECT_TRUE(delegate.lastReloadInputState->image_gen_upload_active);

  [mediator removeItem:item];

  ASSERT_TRUE(delegate.lastReloadInputState.has_value());
  EXPECT_FALSE(delegate.lastReloadInputState->image_gen_upload_active);
}

// Test that removing or invalidating an attachment item with a non-empty
// `serverToken` calls `DeleteFile`.
TEST_F(ComposeboxInputPlateMediatorTest,
       RemovingOrInvalidatingItemWithServerTokenCallsDeleteFile) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;

  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));
  EXPECT_CALL(*raw_mock_session,
              OnTabClosedOrNavigated(testing::_, testing::_, testing::_))
      .Times(0);

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);

  // 1. Removing an item with a non-empty `serverToken` via `removeItem:` calls
  // `DeleteFile`.
  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  base::UnguessableToken server_token_1 = base::UnguessableToken::Create();
  item.serverToken = server_token_1;

  EXPECT_CALL(*raw_mock_session, DeleteFile(server_token_1))
      .WillOnce(testing::Return(true));

  [mediator removeItem:item];
  EXPECT_EQ(consumer.items.count, 0U);

  // 2. Invalidating an item with a non-empty `serverToken` on mode change calls
  // `DeleteFile`.
  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* invalidated_item = consumer.items.firstObject;
  base::UnguessableToken server_token_2 = base::UnguessableToken::Create();
  invalidated_item.serverToken = server_token_2;

  EXPECT_CALL(*raw_mock_session, DeleteFile(server_token_2))
      .WillOnce(testing::Return(true));

  [mediator inputStateManager:nil
                didChangeMode:ComposeboxMode::kImageGeneration
       invalidatedAttachments:@[ invalidated_item ]];
  EXPECT_EQ(consumer.items.count, 0U);
}

// Tests that confirming a tab picker selection that adds another tab preserves
// `isAutoAdded` on the preselected auto-added tab, and that deselecting and
// then reselecting that tab re-attaches it as a manual attachment.
TEST_F(ComposeboxInputPlateMediatorTest,
       TabPickerPreservesAutoAddedStateForPreselectedTab) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* mediator = CreateMediator();

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  web::WebStateID active_id = active_web_state->GetUniqueIdentifier();

  auto second_web_state = std::make_unique<web::FakeWebState>();
  web::WebStateID second_id = second_web_state->GetUniqueIdentifier();

  // Page context extraction fails synchronously for a `FakeWebState` without
  // an HTTP(S) URL, which would remove the attached items.
  KeepPageContextExtractionPending(active_web_state);
  KeepPageContextExtractionPending(second_web_state.get());

  web_state_list_->InsertWebState(std::move(second_web_state),
                                  WebStateList::InsertionParams::AtIndex(1));

  // Create an auto-added item for the active tab.
  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kCurrentTab];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* auto_added_item = consumer.items.firstObject;
  auto_added_item.isAutoAdded = YES;

  // 1. Selecting a second tab in the tab picker while keeping the preselected
  // auto-added tab checked must preserve `isAutoAdded == YES` on the first tab.
  [mediator attachTabSelection:ComposeboxTabSelection{
                                   .selected_ids = {active_id, second_id}}];
  ASSERT_EQ(consumer.items.count, 2U);
  EXPECT_TRUE([consumer.items containsObject:auto_added_item]);
  EXPECT_TRUE(auto_added_item.isAutoAdded);

  // 2. Deselecting the auto-added tab in the tab picker removes its item.
  [mediator
      attachTabSelection:ComposeboxTabSelection{.selected_ids = {second_id}}];
  ASSERT_EQ(consumer.items.count, 1U);
  EXPECT_FALSE([consumer.items containsObject:auto_added_item]);

  // 3. Reselecting the tab attaches it as a manual attachment
  // (`isAutoAdded == NO`).
  [mediator attachTabSelection:ComposeboxTabSelection{
                                   .selected_ids = {active_id, second_id}}];
  ASSERT_EQ(consumer.items.count, 2U);
  for (NSUInteger i = 0; i < consumer.items.count; ++i) {
    EXPECT_FALSE(consumer.items[i].isAutoAdded) << "Item at index " << i;
  }
}

// Tests that when an upload fails in `onContextUploadStatusChanged:`, the item
// is removed via `handleFailedAttachment:` and
// `updateState:forItemWithIdentifier:` is not called for the removed item.
TEST_F(ComposeboxInputPlateMediatorTest,
       UploadFailureDoesNotUpdateRemovedItemState) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  ComposeboxInputPlateMediator* mediator = CreateMediator();

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);

  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  base::UnguessableToken server_token = base::UnguessableToken::Create();
  item.serverToken = server_token;
  ASSERT_EQ(consumer.updateStateCallCount, 0U);

  [mediator onContextUploadStatusChanged:server_token
                                mimeType:lens::MimeType::kAnnotatedPageContent
                     contextUploadStatus:contextual_search::
                                             ContextUploadStatus::kUploadFailed
                               errorType:std::nullopt];

  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_EQ(consumer.updateStateCallCount, 0U);
}

// Tests that when tab page context extraction or tab upload fails early, the
// tab attachment is cleaned up via `handleFailedAttachment:` instead of
// remaining in `consumer.items`, and is logged to the debugger as a failed
// upload.
TEST_F(ComposeboxInputPlateMediatorTest,
       FailedTabExtractionAndUploadCleanUpAttachment) {
  using composebox_debugger::event::QueryAttachment;
  SetAIMEligible(true);
  SetDSEGoogle(true);

  ComposeboxInputPlateMediator* mediator = CreateMediator();

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;
  // Keep a strong reference, as `debugLogger` is weak.
  FakeComposeboxDebuggerLogger* logger =
      [[FakeComposeboxDebuggerLogger alloc] init];
  mediator.debugLogger = logger;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);

  // 1. Null `page_context` in `handlePageContextResponse:webState:identifier:`
  // removes the item.
  base::UnguessableToken id_1 = [mediator
      createInputItemForWebState:active_web_state
                          source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  [mediator handlePageContextResponse:nullptr
                             webState:active_web_state
                           identifier:id_1];
  EXPECT_EQ(consumer.items.count, 0U);
  // Page context extraction is part of the upload, so its failure is logged
  // as a failed upload. The removal is logged too.
  // TODO(crbug.com/571041300): Revisit if extraction gets its own event.
  EXPECT_EQ(
      [logger countForQueryAttachmentEvent:QueryAttachment::kUploadFailed], 1U);
  EXPECT_EQ([logger countForQueryAttachmentEvent:QueryAttachment::kRemoved],
            1U);

  // 2. Valid `page_context` when `_contextualSearchSession` is null fails in
  // `uploadTabForIdentifier:inputData:` and removes the item.
  base::UnguessableToken id_2 = [mediator
      createInputItemForWebState:active_web_state
                          source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);
  auto page_context =
      std::make_unique<optimization_guide::proto::PageContext>();
  page_context->mutable_annotated_page_content();
  [mediator handlePageContextResponse:std::move(page_context)
                             webState:active_web_state
                           identifier:id_2];
  EXPECT_EQ(consumer.items.count, 0U);
  // Failing to start the upload is logged as a failed upload too, along with
  // the removal.
  EXPECT_EQ(
      [logger countForQueryAttachmentEvent:QueryAttachment::kUploadFailed], 2U);
  EXPECT_EQ([logger countForQueryAttachmentEvent:QueryAttachment::kRemoved],
            2U);
}

// Tests that `sendText:` promotes an auto-added tab to a committed user
// attachment (`isAutoAdded == NO`), so subsequent focus or page-load updates
// do not remove it via `-removeAutoAddedItems`.
TEST_F(ComposeboxInputPlateMediatorTest, SendTextPromotesAutoAddedTab) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kCurrentTab];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  item.isAutoAdded = YES;
  item.serverToken = base::UnguessableToken::Create();
  item.state = ComposeboxInputItemState::kLoaded;

  EXPECT_CALL(*raw_mock_session, CreateSearchUrl(testing::_, testing::_))
      .Times(1);
  [mediator sendText:@"test query"];
  EXPECT_FALSE(item.isAutoAdded);

  // Unfocusing and completing a page load must not remove the promoted tab.
  [mediator setOmniboxFocused:NO];
  active_web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_EQ(consumer.items.count, 1U);
}

#pragma mark - In-flight tab extractions

// Tests that re-applying the current attachment selection, as the plus menu
// does when the user picks another attachment (e.g. a photo), keeps the
// in-flight page context extraction of an attached tab.
TEST_F(ComposeboxInputPlateMediatorTest,
       ReapplyingSelectionKeepsInFlightTabExtraction) {
  StubPageContextExtraction();
  web::WebStateID tab_id =
      web_state_list_->GetActiveWebState()->GetUniqueIdentifier();
  [mediator_
      attachTabSelection:ComposeboxTabSelection{.selected_ids = {tab_id}}];
  ASSERT_EQ(consumer_.items.count, 1U);
  ASSERT_EQ(started_page_context_wrappers_.size(), 1U);

  @autoreleasepool {
    [mediator_ updateAttachments:mediator_.currentAttachmentSelection];
  }

  // The tab's extraction is still in flight, and no other one started.
  EXPECT_EQ(started_page_context_wrappers_.size(), 1U);
  EXPECT_TRUE(IsPageContextWrapperAlive(0));
  ASSERT_EQ(consumer_.items.count, 1U);
  EXPECT_EQ(consumer_.items.firstObject.state,
            ComposeboxInputItemState::kLoading);
}

// Tests that attaching another tab from the tab picker keeps the in-flight page
// context extraction of an already attached tab.
TEST_F(ComposeboxInputPlateMediatorTest,
       AttachingAnotherTabKeepsInFlightTabExtraction) {
  StubPageContextExtraction();
  web::WebStateID first_tab_id =
      web_state_list_->GetActiveWebState()->GetUniqueIdentifier();
  web::WebStateID second_tab_id =
      InsertBackgroundWebState()->GetUniqueIdentifier();
  [mediator_ attachTabSelection:ComposeboxTabSelection{
                                    .selected_ids = {first_tab_id}}];
  ASSERT_EQ(started_page_context_wrappers_.size(), 1U);

  @autoreleasepool {
    [mediator_
        attachTabSelection:ComposeboxTabSelection{
                               .selected_ids = {first_tab_id, second_tab_id}}];
  }

  ASSERT_EQ(started_page_context_wrappers_.size(), 2U);
  EXPECT_TRUE(IsPageContextWrapperAlive(0));
  EXPECT_TRUE(IsPageContextWrapperAlive(1));
  ASSERT_EQ(consumer_.items.count, 2U);
  EXPECT_EQ(consumer_.items[0].state, ComposeboxInputItemState::kLoading);
  EXPECT_EQ(consumer_.items[1].state, ComposeboxInputItemState::kLoading);
}

// Tests that an attached tab item with an empty URL stays matched to its
// pre-commit WebState while the WebState's visible URL is also empty, and stops
// matching once the WebState navigates to a non-empty URL.
TEST_F(ComposeboxInputPlateMediatorTest,
       EmptyUrlTabItemMatchesPreCommitWebStateUntilNavigated) {
  StubPageContextExtraction();
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  active_web_state->SetVisibleURL(GURL());
  web::WebStateID tab_id = active_web_state->GetUniqueIdentifier();

  [mediator_
      attachTabSelection:ComposeboxTabSelection{.selected_ids = {tab_id}}];
  ASSERT_EQ(consumer_.items.count, 1U);
  EXPECT_TRUE(consumer_.items.firstObject.tabURL.is_empty());
  EXPECT_TRUE([mediator_ attachedWebStateIDsInCurrentContext].contains(tab_id));

  active_web_state->SetVisibleURL(GURL("https://example.com"));
  EXPECT_FALSE(
      [mediator_ attachedWebStateIDsInCurrentContext].contains(tab_id));
}

// Tests that refreshing the auto-attached active tab in Co-browse, as focusing
// the omnibox again does, keeps the in-flight page context extraction of a tab
// attached from the tab picker.
TEST_F(ComposeboxInputPlateMediatorTest,
       CobrowseAutoAttachRefreshKeepsInFlightTabExtraction) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  StubPageContextExtraction();

  // Makes the active tab eligible for auto-attachment.
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  PrepareForAutoAttachment(active_web_state);
  web::WebStateID active_id = active_web_state->GetUniqueIdentifier();
  web::WebStateID background_id =
      InsertBackgroundWebState()->GetUniqueIdentifier();

  // Tabs are only auto-attached when content sharing is enabled, which is
  // checked through the contextual search session.
  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));
  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  // Focusing the omnibox auto-attaches the active tab in the deferred state
  // without starting page context extraction.
  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  ASSERT_TRUE(consumer.items.firstObject.isAutoAdded);
  EXPECT_EQ(consumer.items.firstObject.state,
            ComposeboxInputItemState::kDeferred);
  ASSERT_EQ(started_page_context_wrappers_.size(), 0U);

  // Attaches a background tab from the tab picker, where the auto-attached
  // active tab is preselected.
  [mediator attachTabSelection:ComposeboxTabSelection{
                                   .selected_ids = {active_id, background_id}}];
  ASSERT_EQ(consumer.items.count, 2U);
  ComposeboxInputItem* background_item = consumer.items[1];
  ASSERT_FALSE(background_item.isAutoAdded);
  ASSERT_EQ(started_page_context_wrappers_.size(), 1U);

  // Dismissing the keyboard and focusing the omnibox again replaces the
  // auto-attached item.
  @autoreleasepool {
    [mediator setOmniboxFocused:NO];
    [mediator setOmniboxFocused:YES];
  }

  ASSERT_EQ(started_page_context_wrappers_.size(), 1U);
  EXPECT_TRUE(IsPageContextWrapperAlive(0));
  ASSERT_EQ(consumer.items.count, 2U);
  EXPECT_TRUE([consumer.items containsObject:background_item]);
  EXPECT_EQ(background_item.state, ComposeboxInputItemState::kLoading);
}

// Tests that removing a tab item cancels its in-flight page context extraction.
TEST_F(ComposeboxInputPlateMediatorTest,
       RemovingTabCancelsInFlightTabExtraction) {
  StubPageContextExtraction();
  web::WebStateID tab_id =
      web_state_list_->GetActiveWebState()->GetUniqueIdentifier();
  [mediator_
      attachTabSelection:ComposeboxTabSelection{.selected_ids = {tab_id}}];
  ASSERT_EQ(consumer_.items.count, 1U);
  ASSERT_EQ(started_page_context_wrappers_.size(), 1U);
  ASSERT_TRUE(IsPageContextWrapperAlive(0));
  base::UnguessableToken tab_item_identifier =
      consumer_.items.firstObject.identifier;

  @autoreleasepool {
    [mediator_ removeSharedTabWithInputItemIdentifier:tab_item_identifier];
  }

  EXPECT_EQ(consumer_.items.count, 0U);
  EXPECT_FALSE(IsPageContextWrapperAlive(0));
}

// Tests that a mode change invalidating a tab item cancels its in-flight page
// context extraction.
TEST_F(ComposeboxInputPlateMediatorTest,
       ModeChangeInvalidatingTabCancelsInFlightTabExtraction) {
  StubPageContextExtraction();
  web::WebStateID tab_id =
      web_state_list_->GetActiveWebState()->GetUniqueIdentifier();
  [mediator_
      attachTabSelection:ComposeboxTabSelection{.selected_ids = {tab_id}}];
  ASSERT_EQ(consumer_.items.count, 1U);
  ASSERT_EQ(started_page_context_wrappers_.size(), 1U);
  ASSERT_TRUE(IsPageContextWrapperAlive(0));
  ComposeboxInputItem* tab_item = consumer_.items.firstObject;

  @autoreleasepool {
    [mediator_ inputStateManager:nil
                   didChangeMode:ComposeboxMode::kImageGeneration
          invalidatedAttachments:@[ tab_item ]];
  }

  EXPECT_EQ(consumer_.items.count, 0U);
  EXPECT_FALSE(IsPageContextWrapperAlive(0));
}

// Tests that a failed page context response releases the tab's in-flight
// extraction.
TEST_F(ComposeboxInputPlateMediatorTest,
       FailedPageContextResponseReleasesInFlightTabExtraction) {
  StubPageContextExtraction();
  web::WebState* web_state = web_state_list_->GetActiveWebState();
  [mediator_ attachTabSelection:ComposeboxTabSelection{
                                    .selected_ids = {
                                        web_state->GetUniqueIdentifier()}}];
  ASSERT_EQ(consumer_.items.count, 1U);
  ASSERT_EQ(started_page_context_wrappers_.size(), 1U);
  ASSERT_TRUE(IsPageContextWrapperAlive(0));
  base::UnguessableToken tab_item_identifier =
      consumer_.items.firstObject.identifier;

  @autoreleasepool {
    [mediator_ handlePageContextResponse:nullptr
                                webState:web_state
                              identifier:tab_item_identifier];
  }

  EXPECT_EQ(consumer_.items.count, 0U);
  EXPECT_FALSE(IsPageContextWrapperAlive(0));
}

// Tests that a mode change invalidating a tab item prevents a late page
// context response (e.g. from cached APC retrieval) from uploading the
// invalidated tab.
TEST_F(ComposeboxInputPlateMediatorTest,
       ModeChangeInvalidatingTabPreventsLatePageContextUpload) {
  StubPageContextExtraction();

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(web_state);
  [mediator attachTabSelection:ComposeboxTabSelection{
                                   .selected_ids = {
                                       web_state->GetUniqueIdentifier()}}];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* tab_item = consumer.items.firstObject;
  base::UnguessableToken tab_item_identifier = tab_item.identifier;

  [mediator inputStateManager:nil
                didChangeMode:ComposeboxMode::kImageGeneration
       invalidatedAttachments:@[ tab_item ]];
  ASSERT_EQ(consumer.items.count, 0U);

  EXPECT_CALL(*raw_mock_session, CreateContextToken()).Times(0);
  EXPECT_CALL(*raw_mock_session,
              StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .Times(0);
  [mediator
      handlePageContextResponse:std::make_unique<
                                    optimization_guide::proto::PageContext>()
                       webState:web_state
                     identifier:tab_item_identifier];
}

// Tests that reloadSuggestions restarts autocomplete when items count <= 1,
// and does not restart when items count > 1.
TEST_F(ComposeboxInputPlateMediatorTest,
       ReloadSuggestionsRestartsAutocompleteBasedOnItemCount) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ComposeboxInputPlateMediator* mediator =
      CreateMediator(ComposeboxEntrypoint::kOther, ComposeboxMode::kAIM);

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  TestComposeboxInputPlateMediatorDelegate* delegate =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  mediator.delegate = delegate;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);

  // 1 item attached -> reloadSuggestions restarts autocomplete (restart = YES).
  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 1U);

  [mediator reloadSuggestions];
  EXPECT_EQ(delegate.reloadAutocompleteCallCount, 1U);
  EXPECT_TRUE(delegate.lastReloadAutocompleteRestarting);

  // 2 items attached -> reloadSuggestions does not restart autocomplete
  // (restart = NO).
  auto second_web_state = std::make_unique<web::FakeWebState>();
  [mediator createInputItemForWebState:second_web_state.get()
                                source:ComposeboxInputItemSource::kTabPicker];
  ASSERT_EQ(consumer.items.count, 2U);

  [mediator reloadSuggestions];
  EXPECT_EQ(delegate.reloadAutocompleteCallCount, 2U);
  EXPECT_FALSE(delegate.lastReloadAutocompleteRestarting);
}

// Tests that an auto-added tab stays in `kDeferred` without starting an upload,
// and that removing it does not call `DeleteFile` on the session.
TEST_F(ComposeboxInputPlateMediatorTest,
       AutoAddedTabDefersUploadAndRemovesCleanlyWithoutDeleteFile) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  PrepareForAutoAttachment(active_web_state);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;

  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));
  EXPECT_CALL(*raw_mock_session, CreateContextToken()).Times(0);
  EXPECT_CALL(*raw_mock_session,
              StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(*raw_mock_session, DeleteFile(testing::_)).Times(0);

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  EXPECT_TRUE(item.isAutoAdded);
  EXPECT_EQ(item.state, ComposeboxInputItemState::kDeferred);
  EXPECT_TRUE(item.serverToken.is_empty());

  // `removeSharedTabWithInputItemIdentifier:` removes the un-uploaded tab
  // without calling `DeleteFile`.
  ComposeboxUIInputState* ui_state = [mediator currentUIInputState];
  ASSERT_EQ(ui_state.sharedTabs.count, 1U);
  EXPECT_EQ(ui_state.sharedTabs.firstObject.inputItemIdentifier,
            item.identifier);

  [mediator
      removeSharedTabWithInputItemIdentifier:ui_state.sharedTabs.firstObject
                                                 .inputItemIdentifier];
  EXPECT_EQ(consumer.items.count, 0U);
}

// Tests that `sendText:` promotes an auto-added tab, starts lazy extraction and
// upload, and waits for `kUploadSuccessful` before calling `CreateSearchUrl`.
TEST_F(ComposeboxInputPlateMediatorTest,
       SendTextLazilyUploadsAutoAddedTabBeforeCreatingSearchUrl) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  StubPageContextExtraction();
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  PrepareForAutoAttachment(active_web_state);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;

  base::UnguessableToken expected_server_token =
      base::UnguessableToken::Create();
  ON_CALL(*raw_mock_session, CreateContextToken())
      .WillByDefault(testing::Return(expected_server_token));
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kCobrowse,
                     ComposeboxMode::kAIM);

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  ASSERT_TRUE(item.isAutoAdded);
  ASSERT_EQ(item.state, ComposeboxInputItemState::kDeferred);
  ASSERT_TRUE(item.serverToken.is_empty());

  bool create_search_url_called = false;
  EXPECT_CALL(*raw_mock_session, CreateSearchUrl(testing::_, testing::_))
      .WillOnce(
          [&create_search_url_called]() { create_search_url_called = true; });

  [mediator sendText:@"test query"];

  // `sendText:` promotes the auto-added tab (`kDeferred` -> `kLoading`) and
  // starts extraction, holding `CreateSearchUrl` until extraction and upload
  // finish.
  EXPECT_FALSE(item.isAutoAdded);
  EXPECT_EQ(item.state, ComposeboxInputItemState::kLoading);
  EXPECT_FALSE(create_search_url_called);
  EXPECT_TRUE(consumer.sendPending);

  EXPECT_CALL(*raw_mock_session,
              StartTabContextUploadFlow(testing::Eq(expected_server_token),
                                        testing::NotNull(), testing::_))
      .Times(1);

  auto page_context =
      std::make_unique<optimization_guide::proto::PageContext>();
  page_context->mutable_annotated_page_content();
  [mediator handlePageContextResponse:std::move(page_context)
                             webState:active_web_state
                           identifier:item.identifier];

  EXPECT_EQ(item.state, ComposeboxInputItemState::kLoading);
  EXPECT_EQ(item.serverToken, expected_server_token);
  EXPECT_FALSE(create_search_url_called);
  EXPECT_TRUE(consumer.sendPending);

  [mediator
      onContextUploadStatusChanged:expected_server_token
                          mimeType:lens::MimeType::kAnnotatedPageContent
               contextUploadStatus:contextual_search::ContextUploadStatus::
                                       kUploadSuccessful
                         errorType:std::nullopt];

  EXPECT_EQ(item.state, ComposeboxInputItemState::kLoaded);
  EXPECT_TRUE(base::test::RunUntil([&]() { return create_search_url_called; }));
  EXPECT_FALSE(consumer.sendPending);
}

// Tests that `sendText:` still proceeds if lazy page context extraction for an
// auto-added tab fails.
TEST_F(ComposeboxInputPlateMediatorTest,
       SendTextProceedsWhenAutoAddedTabExtractionFails) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  StubPageContextExtraction();
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  PrepareForAutoAttachment(active_web_state);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;

  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kCobrowse,
                     ComposeboxMode::kAIM);

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  base::UnguessableToken identifier = item.identifier;

  bool create_search_url_called = false;
  EXPECT_CALL(*raw_mock_session, CreateSearchUrl(testing::_, testing::_))
      .WillOnce(
          [&create_search_url_called]() { create_search_url_called = true; });

  [mediator sendText:@"test query"];
  EXPECT_EQ(item.state, ComposeboxInputItemState::kLoading);
  EXPECT_FALSE(create_search_url_called);
  EXPECT_TRUE(consumer.sendPending);

  [mediator handleFailedAttachment:identifier];

  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_TRUE(base::test::RunUntil([&]() { return create_search_url_called; }));
  EXPECT_FALSE(consumer.sendPending);
}

// Tests that `sendAIMFollowup:` promotes an auto-added tab, starts lazy
// extraction and upload, and waits for both extraction and server upload to
// complete before calling `CreateClientToAimRequest` and `prepareLoad`.
TEST_F(ComposeboxInputPlateMediatorTest,
       SendAIMFollowupWaitsForAutoAddedTabExtractionAndUpload) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  StubPageContextExtraction();
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  PrepareForAutoAttachment(active_web_state);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;

  base::UnguessableToken expected_server_token =
      base::UnguessableToken::Create();
  ON_CALL(*raw_mock_session, CreateContextToken())
      .WillByDefault(testing::Return(expected_server_token));
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator.URLLoader = fake_loader;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  ASSERT_TRUE(item.isAutoAdded);
  ASSERT_EQ(item.state, ComposeboxInputItemState::kDeferred);
  EXPECT_FALSE(consumer.sendPending);

  [mediator sendAIMFollowup:@"followup query"];

  // 1. Extraction is in flight (`kLoading`);
  // `prepareLoadWithClientToAimMessage:` must not be called yet, and the send
  // is pending.
  EXPECT_FALSE(item.isAutoAdded);
  EXPECT_EQ(item.state, ComposeboxInputItemState::kLoading);
  EXPECT_FALSE(fake_loader.prepareLoadCalled);
  EXPECT_TRUE(consumer.sendPending);

  EXPECT_CALL(*raw_mock_session,
              StartTabContextUploadFlow(testing::Eq(expected_server_token),
                                        testing::NotNull(), testing::_))
      .Times(1);

  auto page_context =
      std::make_unique<optimization_guide::proto::PageContext>();
  page_context->mutable_annotated_page_content();
  [mediator handlePageContextResponse:std::move(page_context)
                             webState:active_web_state
                           identifier:item.identifier];

  // 2. Extraction finished and upload started (`kLoading`), but upload has not
  // completed yet so `prepareLoadWithClientToAimMessage:` must still wait.
  EXPECT_EQ(item.state, ComposeboxInputItemState::kLoading);
  EXPECT_EQ(item.serverToken, expected_server_token);
  EXPECT_FALSE(fake_loader.prepareLoadCalled);
  EXPECT_TRUE(consumer.sendPending);

  // 3. Server upload succeeds (`kLoaded`); `CreateClientToAimRequest` and
  // `prepareLoadWithClientToAimMessage:` now execute.
  EXPECT_CALL(mock_controller, CreateClientToAimRequest(testing::_)).Times(1);
  [mediator
      onContextUploadStatusChanged:expected_server_token
                          mimeType:lens::MimeType::kAnnotatedPageContent
               contextUploadStatus:contextual_search::ContextUploadStatus::
                                       kUploadSuccessful
                         errorType:std::nullopt];

  EXPECT_EQ(item.state, ComposeboxInputItemState::kLoaded);
  EXPECT_TRUE(fake_loader.prepareLoadCalled);
  EXPECT_FALSE(consumer.sendPending);
}

// Tests that `sendAIMFollowup:` still proceeds if the lazy upload for an
// auto-added tab fails.
TEST_F(ComposeboxInputPlateMediatorTest,
       SendAIMFollowupProceedsWhenAutoAddedTabUploadFails) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  StubPageContextExtraction();
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  PrepareForAutoAttachment(active_web_state);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;

  base::UnguessableToken expected_server_token =
      base::UnguessableToken::Create();
  ON_CALL(*raw_mock_session, CreateContextToken())
      .WillByDefault(testing::Return(expected_server_token));
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator.URLLoader = fake_loader;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* item = consumer.items.firstObject;
  TestComposeboxInputPlateMediatorDelegate* delegate =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  mediator.delegate = delegate;
  TrackUploadedContextToken(raw_mock_session, expected_server_token);
  contextual_search::FileInfo file_info;
  file_info.file_token = expected_server_token;
  ON_CALL(mock_controller, GetFileInfo(expected_server_token))
      .WillByDefault(testing::Return(&file_info));

  [mediator sendAIMFollowup:@"followup query"];
  EXPECT_EQ(item.state, ComposeboxInputItemState::kLoading);
  EXPECT_FALSE(fake_loader.prepareLoadCalled);
  EXPECT_TRUE(consumer.sendPending);

  auto page_context =
      std::make_unique<optimization_guide::proto::PageContext>();
  page_context->mutable_annotated_page_content();
  [mediator handlePageContextResponse:std::move(page_context)
                             webState:active_web_state
                           identifier:item.identifier];
  EXPECT_EQ(item.state, ComposeboxInputItemState::kLoading);
  EXPECT_FALSE(fake_loader.prepareLoadCalled);
  EXPECT_TRUE(consumer.sendPending);

  // The failed upload is deleted before the follow-up is sent, so that the
  // follow-up doesn't reference it.
  EXPECT_CALL(mock_controller, DeleteFile(expected_server_token))
      .WillOnce(testing::Return(true));
  ExpectClientToAimRequestWithoutToken(mock_controller, expected_server_token);
  [mediator onContextUploadStatusChanged:expected_server_token
                                mimeType:lens::MimeType::kAnnotatedPageContent
                     contextUploadStatus:contextual_search::
                                             ContextUploadStatus::kUploadFailed
                               errorType:std::nullopt];

  // The tab is dropped with the error snackbar, and the follow-up is sent
  // without it.
  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_TRUE(delegate.showedSnackbarForItemUploadDidFail);
  EXPECT_TRUE(fake_loader.prepareLoadCalled);
  EXPECT_FALSE(consumer.sendPending);
}

// Tests that `sendAIMFollowup:` records a follow-up submission on the
// assistant metrics recorder.
TEST_F(ComposeboxInputPlateMediatorTest,
       SendAIMFollowupRecordsFollowupSubmitted) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  ForwardSearchboxConfig();
  id assistant_recorder = OCMClassMock([AssistantAIMMetricsRecorder class]);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));
  mediator.assistantMetricsRecorder = assistant_recorder;

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  OCMExpect([assistant_recorder recordFollowupSubmittedWithAttachmentCount:0]);
  EXPECT_CALL(mock_controller, CreateClientToAimRequest(testing::_)).Times(1);
  [mediator sendAIMFollowup:@"test followup without attachment"];

  raw_mock_session->GetUploadedContextTokensForTesting().push_back(
      base::UnguessableToken::Create());
  raw_mock_session->GetUploadedContextTokensForTesting().push_back(
      base::UnguessableToken::Create());
  OCMExpect([assistant_recorder recordFollowupSubmittedWithAttachmentCount:2]);
  EXPECT_CALL(mock_controller, CreateClientToAimRequest(testing::_)).Times(1);
  [mediator sendAIMFollowup:@"test followup with attachments"];

  EXPECT_OCMOCK_VERIFY(assistant_recorder);
}

// Tests that explicitly removing an auto-added tab records
// `recordAutoAddedTabRemoved` on the assistant metrics recorder, whereas
// removing a manually added tab does not.
TEST_F(ComposeboxInputPlateMediatorTest,
       RemoveAutoAddedTabRecordsMetricOnlyForAutoAdded) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  StubPageContextExtraction();
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  PrepareForAutoAttachment(active_web_state);

  id assistant_recorder = OCMClassMock([AssistantAIMMetricsRecorder class]);
  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));
  mediator.assistantMetricsRecorder = assistant_recorder;

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  // 1. Focus to auto-attach the active tab, then remove it: should record.
  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  ASSERT_TRUE(consumer.items[0].isAutoAdded);

  OCMExpect([assistant_recorder recordAutoAddedTabRemoved]);
  [mediator removeItem:consumer.items[0]];
  EXPECT_OCMOCK_VERIFY(assistant_recorder);

  // 2. Manually attach the tab, then remove it: should not record.
  OCMReject([assistant_recorder recordAutoAddedTabRemoved]);
  [mediator attachCurrentTabContent];
  ASSERT_EQ(consumer.items.count, 1U);
  ASSERT_FALSE(consumer.items[0].isAutoAdded);

  [mediator removeItem:consumer.items[0]];
  EXPECT_OCMOCK_VERIFY(assistant_recorder);
}

// Tests that in Co-browse mode, after sending a follow-up query (which promotes
// the auto-added initial page in the active tab) and navigating the same tab to
// a new URL, the stale initial page is immediately removed from Shared tabs and
// focusing the omnibox auto-attaches only the new page.
TEST_F(ComposeboxInputPlateMediatorTest,
       CobrowseAutoAttachesNewPageAfterSameTabNavigationAndFollowup) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  StubPageContextExtraction();

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  const GURL page_a_url("https://www.example.com/page1");
  const GURL page_b_url("https://www.example.com/page2");
  active_web_state->SetVisibleURL(page_a_url);
  active_web_state->SetTitle(u"Page 1");
  active_web_state->SetContentIsHTML(true);
  active_web_state->SetContentsMimeType("text/html");

  // 1. Focus the omnibox in Co-browse mode: Page A is auto-attached.
  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  EXPECT_EQ(consumer.items[0].tabURL, page_a_url);
  EXPECT_TRUE(consumer.items[0].isAutoAdded);

  // 2. Send a follow-up query: Page A is promoted (`isAutoAdded == NO`), and
  // the omnibox unfocuses.
  [mediator sendText:@"Summarize Page 1"];
  EXPECT_FALSE(consumer.items[0].isAutoAdded);
  [mediator setOmniboxFocused:NO];
  ASSERT_EQ(consumer.items.count, 1U);

  // 3. Navigate the same active tab to Page B while the omnibox is unfocused.
  active_web_state->SetVisibleURL(page_b_url);
  active_web_state->SetTitle(u"Page 2");
  web::FakeNavigationContext nav_context;
  nav_context.SetHasCommitted(true);
  nav_context.SetIsSameDocument(false);
  active_web_state->OnNavigationFinished(&nav_context);
  active_web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  // While unfocused, stale Page A is removed immediately and Page B is not
  // auto-added yet.
  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_EQ(mediator.currentUIInputState.sharedTabs.count, 0U);

  // 4. Focus the omnibox again: only Page B is auto-attached.
  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  EXPECT_EQ(consumer.items[0].tabURL, page_b_url);
  EXPECT_TRUE(consumer.items[0].isAutoAdded);
  ASSERT_EQ(mediator.currentUIInputState.sharedTabs.count, 1U);
  EXPECT_EQ(mediator.currentUIInputState.sharedTabs[0].URL, page_b_url);
}

// Tests that when an attached tab navigates from Page A to Page B, Page A is
// replaced by Page B on focus, and deselecting the tab in the Tab Picker leaves
// zero shared tabs.
TEST_F(ComposeboxInputPlateMediatorTest,
       TabPickerDeselectAfterSameTabNavigationRemovesCurrentPage) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  StubPageContextExtraction();

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));

  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  web::WebStateID active_id = active_web_state->GetUniqueIdentifier();
  const GURL page_a_url("https://www.example.com/page1");
  const GURL page_b_url("https://www.example.com/page2");
  active_web_state->SetVisibleURL(page_a_url);
  active_web_state->SetTitle(u"Page 1");
  active_web_state->SetContentIsHTML(true);
  active_web_state->SetContentsMimeType("text/html");

  // Attach Page A and promote it via a query.
  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  [mediator sendText:@"Summarize Page 1"];
  [mediator setOmniboxFocused:NO];

  // Navigate the same tab to Page B and focus to auto-attach Page B.
  active_web_state->SetVisibleURL(page_b_url);
  active_web_state->SetTitle(u"Page 2");
  web::FakeNavigationContext nav_context;
  nav_context.SetHasCommitted(true);
  nav_context.SetIsSameDocument(false);
  active_web_state->OnNavigationFinished(&nav_context);
  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  EXPECT_EQ(consumer.items[0].tabURL, page_b_url);

  // Deselecting the tab in the Tab Picker removes Page B, leaving zero items.
  [mediator attachTabSelection:ComposeboxTabSelection{}];
  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_EQ(mediator.currentUIInputState.sharedTabs.count, 0U);
  EXPECT_TRUE([mediator isWebStateIDRemovedByUser:active_id]);
}

// Tests that navigating an attached Cobrowse tab to an ineligible URL (such as
// the New Tab Page) removes the promoted page from Shared tabs, does not attach
// the NTP, and notifies `OnTabClosedOrNavigated` rather than `DeleteFile`.
TEST_F(ComposeboxInputPlateMediatorTest,
       CobrowseNavigationToIneligibleURLRemovesPromotedPageAndExpiresContext) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));
  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  web::WebStateID active_id = active_web_state->GetUniqueIdentifier();
  const GURL page_1_url("https://www.example.com/page1");
  active_web_state->SetVisibleURL(page_1_url);
  active_web_state->SetTitle(u"Page 1");
  active_web_state->SetContentIsHTML(true);
  active_web_state->SetContentsMimeType("text/html");

  [mediator createInputItemForWebState:active_web_state
                                source:ComposeboxInputItemSource::kCurrentTab];
  ASSERT_EQ(consumer.items.count, 1U);
  consumer.items[0].serverToken = base::UnguessableToken::Create();
  consumer.items[0].isAutoAdded = NO;
  [mediator setState:ComposeboxInputItemState::kLoaded
              onItem:consumer.items[0]];
  ASSERT_EQ(mediator.currentUIInputState.sharedTabs.count, 1U);

  EXPECT_CALL(
      *raw_mock_session,
      OnTabClosedOrNavigated(active_id.ToSessionID(),
                             std::optional<GURL>(GURL("chrome://newtab/")),
                             std::optional<std::string>("New Tab")))
      .Times(1);
  EXPECT_CALL(*raw_mock_session, DeleteFile(testing::_)).Times(0);

  // Navigate the tab to an ineligible NTP URL.
  active_web_state->SetVisibleURL(GURL("chrome://newtab/"));
  active_web_state->SetTitle(u"New Tab");
  web::FakeNavigationContext nav_context;
  nav_context.SetHasCommitted(true);
  nav_context.SetIsSameDocument(false);
  active_web_state->OnNavigationFinished(&nav_context);

  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_EQ(mediator.currentUIInputState.sharedTabs.count, 0U);

  // Focusing on the NTP must not auto-attach the ineligible page.
  [mediator setOmniboxFocused:YES];
  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_EQ(mediator.currentUIInputState.sharedTabs.count, 0U);
}

// Tests that a same-document `#fragment` navigation keeps the existing page in
// Shared tabs and does not attach a duplicate item when refocusing.
TEST_F(ComposeboxInputPlateMediatorTest,
       CobrowseSameDocumentFragmentNavigationKeepsPromotedPage) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  StubPageContextExtraction();

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));
  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  const GURL page_1_url("https://www.example.com/page1");
  const GURL page_1_fragment_url("https://www.example.com/page1#section2");
  active_web_state->SetVisibleURL(page_1_url);
  active_web_state->SetTitle(u"Page 1");
  active_web_state->SetContentIsHTML(true);
  active_web_state->SetContentsMimeType("text/html");

  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  base::UnguessableToken original_identifier = consumer.items[0].identifier;
  [mediator sendText:@"Summarize Page 1"];
  [mediator setOmniboxFocused:NO];

  // Commit a same-document `#fragment` navigation.
  active_web_state->SetVisibleURL(page_1_fragment_url);
  web::FakeNavigationContext fragment_nav;
  fragment_nav.SetHasCommitted(true);
  fragment_nav.SetIsSameDocument(true);
  active_web_state->OnNavigationFinished(&fragment_nav);

  ASSERT_EQ(consumer.items.count, 1U);
  EXPECT_EQ(consumer.items[0].identifier, original_identifier);
  EXPECT_EQ(mediator.currentUIInputState.sharedTabs.count, 1U);

  // Refocusing must recognize the `#fragment` URL as equivalent and not attach
  // a duplicate item.
  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  EXPECT_EQ(consumer.items[0].identifier, original_identifier);
  EXPECT_EQ(mediator.currentUIInputState.sharedTabs.count, 1U);
}

// Tests that reloading the same URL (`IsSameDocument() == false` with an
// equivalent URL) preserves the existing item in Shared tabs.
TEST_F(ComposeboxInputPlateMediatorTest,
       CobrowseSameURLReloadPreservesPromotedPage) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  StubPageContextExtraction();

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));
  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  const GURL page_1_url("https://www.example.com/page1");
  active_web_state->SetVisibleURL(page_1_url);
  active_web_state->SetTitle(u"Page 1");
  active_web_state->SetContentIsHTML(true);
  active_web_state->SetContentsMimeType("text/html");

  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  base::UnguessableToken original_identifier = consumer.items[0].identifier;
  [mediator sendText:@"Summarize Page 1"];
  [mediator setOmniboxFocused:NO];

  // Reload the same URL (committed cross-document navigation to `page_1_url`).
  web::FakeNavigationContext reload_nav;
  reload_nav.SetHasCommitted(true);
  reload_nav.SetIsSameDocument(false);
  active_web_state->OnNavigationFinished(&reload_nav);

  ASSERT_EQ(consumer.items.count, 1U);
  EXPECT_EQ(consumer.items[0].identifier, original_identifier);
  EXPECT_EQ(mediator.currentUIInputState.sharedTabs.count, 1U);
}

// Tests that when a background attached tab commits a cross-document
// navigation to a new URL in Cobrowse mode, its stale page is removed and
// notifies `OnTabClosedOrNavigated` without auto-attaching its new URL, while
// the active tab stays attached.
TEST_F(ComposeboxInputPlateMediatorTest,
       BackgroundAttachedTabNavigationRemovesStaleItemWithoutAutoAttaching) {
  SetAIMEligible(true);
  SetDSEGoogle(true);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));
  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* active_tab =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_tab);
  const GURL tab_a_url("https://www.example.com/a1");
  active_tab->SetVisibleURL(tab_a_url);
  active_tab->SetTitle(u"Tab A1");
  active_tab->SetContentIsHTML(true);
  active_tab->SetContentsMimeType("text/html");

  web::FakeWebState* background_tab = InsertBackgroundWebState();
  ASSERT_TRUE(background_tab);
  web::WebStateID background_id = background_tab->GetUniqueIdentifier();
  const GURL tab_b1_url("https://www.example.com/b1");
  const GURL tab_b2_url("https://www.example.com/b2");
  background_tab->SetVisibleURL(tab_b1_url);
  background_tab->SetTitle(u"Tab B1");
  background_tab->SetContentIsHTML(true);
  background_tab->SetContentsMimeType("text/html");

  // Attach active Tab A (`A1`) and background Tab B (`B1`).
  [mediator createInputItemForWebState:active_tab
                                source:ComposeboxInputItemSource::kCurrentTab];
  base::UnguessableToken active_server_token = base::UnguessableToken::Create();
  consumer.items[0].serverToken = active_server_token;
  consumer.items[0].isAutoAdded = NO;
  [mediator setState:ComposeboxInputItemState::kLoaded
              onItem:consumer.items[0]];

  [mediator createInputItemForWebState:background_tab
                                source:ComposeboxInputItemSource::kTabPicker];
  consumer.items[1].serverToken = base::UnguessableToken::Create();
  consumer.items[1].isAutoAdded = NO;
  [mediator setState:ComposeboxInputItemState::kLoaded
              onItem:consumer.items[1]];

  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 2U);
  ASSERT_EQ(mediator.currentUIInputState.sharedTabs.count, 2U);

  EXPECT_CALL(*raw_mock_session,
              OnTabClosedOrNavigated(background_id.ToSessionID(),
                                     std::optional<GURL>(tab_b2_url),
                                     std::optional<std::string>("Tab B2")))
      .Times(1);
  EXPECT_CALL(*raw_mock_session, DeleteFile(testing::_)).Times(0);

  // Background Tab B commits a cross-document navigation to `B2`.
  background_tab->SetVisibleURL(tab_b2_url);
  background_tab->SetTitle(u"Tab B2");
  web::FakeNavigationContext nav_context;
  nav_context.SetHasCommitted(true);
  nav_context.SetIsSameDocument(false);
  background_tab->OnNavigationFinished(&nav_context);
  background_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  // `B1` is removed, `B2` is not auto-attached, and `A1` remains.
  ASSERT_EQ(consumer.items.count, 1U);
  EXPECT_EQ(consumer.items[0].tabURL, tab_a_url);
  EXPECT_EQ(consumer.items[0].serverToken, active_server_token);
  ASSERT_EQ(mediator.currentUIInputState.sharedTabs.count, 1U);
  EXPECT_EQ(mediator.currentUIInputState.sharedTabs[0].URL, tab_a_url);
}

// Tests that an unrelated background tab finishing page load does not churn the
// active tab's auto-added item while the omnibox is focused.
TEST_F(ComposeboxInputPlateMediatorTest,
       BackgroundTabFinishLoadingDoesNotChurnActiveAutoAddedTab) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  StubPageContextExtraction();

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session));
  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* active_tab =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_tab);
  PrepareForAutoAttachment(active_tab);

  web::FakeWebState* background_tab = InsertBackgroundWebState();
  ASSERT_TRUE(background_tab);
  PrepareForAutoAttachment(background_tab);

  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(consumer.items.count, 1U);
  ASSERT_TRUE(consumer.items[0].isAutoAdded);
  base::UnguessableToken active_item_identifier = consumer.items[0].identifier;

  // Unrelated background tab finishes loading; active tab's auto-added item
  // must not be removed and re-created with a new identifier.
  background_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  ASSERT_EQ(consumer.items.count, 1U);
  EXPECT_TRUE(consumer.items[0].isAutoAdded);
  EXPECT_EQ(consumer.items[0].identifier, active_item_identifier);
}

// Tests that `didCreateSearchURL:` in AIM mode with the active tab attached
// transfers the `ContextualSearchSessionHandle` and attached tab items into
// `CobrowseBrowserAgent`'s `CobrowseContext`.
TEST_F(ComposeboxInputPlateMediatorTest,
       DidCreateSearchURLTransfersSessionAndTabItemsToCobrowseContext) {
  base::test::ScopedFeatureList cobrowse_features;
  cobrowse_features.InitWithFeatures(
      {contextual_tasks::kContextualTasks, kAimCobrowse}, {});

  SetAIMEligible(true);
  EXPECT_CALL(*aim_eligibility_service_, IsCobrowseEligible())
      .WillRepeatedly(testing::Return(true));
  SetDSEGoogle(true);

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  PrepareForAutoAttachment(active_web_state);

  TestBrowser browser(profile_.get());
  CobrowseBrowserAgent::CreateForBrowser(&browser);
  CobrowseBrowserAgent* cobrowse_agent =
      CobrowseBrowserAgent::FromBrowser(&browser);

  id mock_browser_coordinator_handler =
      OCMProtocolMock(@protocol(BrowserCoordinatorCommands));
  id mock_scene_handler = OCMProtocolMock(@protocol(SceneCommands));

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther,
                     ComposeboxMode::kAIM, cobrowse_agent,
                     mock_browser_coordinator_handler, mock_scene_handler);
  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  base::UnguessableToken identifier = [mediator
      createInputItemForWebState:active_web_state
                          source:ComposeboxInputItemSource::kCurrentTab];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* tab_item = consumer.items.firstObject;
  EXPECT_EQ(tab_item.identifier, identifier);
  EXPECT_EQ(tab_item.webStateID, active_web_state->GetUniqueIdentifier());

  base::UnguessableToken expected_server_token =
      base::UnguessableToken::Create();
  tab_item.serverToken = expected_server_token;
  [mediator setState:ComposeboxInputItemState::kLoaded onItem:tab_item];

  OCMExpect([mock_browser_coordinator_handler hideComposebox]);
  OCMExpect([mock_scene_handler showAssistantWithNewSession]);

  GURL search_url("https://www.google.com/search?q=test&udm=50");
  [mediator didCreateSearchURL:search_url fromVoiceSearch:NO];

  EXPECT_OCMOCK_VERIFY(mock_browser_coordinator_handler);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler);

  CobrowseContext* context = cobrowse_agent->GetCobrowseContext();
  ASSERT_TRUE(context);
  EXPECT_TRUE(cobrowse_agent->IsSessionActive());
  EXPECT_EQ(context.entrypoint, AssistantAimEntrypoint::kAskAboutCurrentPage);
  EXPECT_TRUE(context.hasContextualSearchSession);
  ASSERT_EQ(context.attachedTabItems.count, 1U);
  EXPECT_EQ(context.attachedTabItems.firstObject.serverToken,
            expected_server_token);
  EXPECT_EQ(context.attachedTabItems.firstObject.webStateID,
            active_web_state->GetUniqueIdentifier());

  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      transferred_session = [context takeContextualSearchSession];
  EXPECT_EQ(transferred_session.get(), raw_mock_session);
}

// Tests that `didCreateSearchURL:` in AIM mode with the active tab attached
// routes through the standard search navigation flow instead of invoking the
// Assistant when the `kAimCobrowseAddTabEntrypointParam` parameter is `false`.
TEST_F(ComposeboxInputPlateMediatorTest,
       DidCreateSearchURLLoadsInTabWhenAddTabEntrypointDisabled) {
  base::test::ScopedFeatureList cobrowse_features;
  cobrowse_features.InitWithFeaturesAndParameters(
      {{contextual_tasks::kContextualTasks, {}},
       {kAimCobrowse, {{kAimCobrowseAddTabEntrypointParam, "false"}}}},
      {});

  SetAIMEligible(true);
  EXPECT_CALL(*aim_eligibility_service_, IsCobrowseEligible())
      .WillRepeatedly(testing::Return(true));
  SetDSEGoogle(true);

  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  PrepareForAutoAttachment(active_web_state);

  TestBrowser browser(profile_.get());
  CobrowseBrowserAgent::CreateForBrowser(&browser);
  CobrowseBrowserAgent* cobrowse_agent =
      CobrowseBrowserAgent::FromBrowser(&browser);

  id mock_browser_coordinator_handler =
      OCMProtocolMock(@protocol(BrowserCoordinatorCommands));
  id mock_scene_handler = OCMProtocolMock(@protocol(SceneCommands));

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kOther,
                     ComposeboxMode::kAIM, cobrowse_agent,
                     mock_browser_coordinator_handler, mock_scene_handler);
  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;
  FakeComposeboxURLLoader* fake_loader = [[FakeComposeboxURLLoader alloc] init];
  mediator.URLLoader = fake_loader;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  base::UnguessableToken identifier = [mediator
      createInputItemForWebState:active_web_state
                          source:ComposeboxInputItemSource::kCurrentTab];
  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* tab_item = consumer.items.firstObject;
  EXPECT_EQ(tab_item.identifier, identifier);

  tab_item.serverToken = base::UnguessableToken::Create();
  [mediator setState:ComposeboxInputItemState::kLoaded onItem:tab_item];

  __block BOOL composebox_hidden = NO;
  __block BOOL assistant_shown = NO;
  OCMStub([mock_browser_coordinator_handler hideComposebox])
      .andDo(^(NSInvocation*) {
        composebox_hidden = YES;
      });
  OCMStub([mock_scene_handler showAssistantWithNewSession])
      .andDo(^(NSInvocation*) {
        assistant_shown = YES;
      });

  GURL search_url("https://www.google.com/search?q=test&udm=50");
  [mediator didCreateSearchURL:search_url fromVoiceSearch:NO];

  EXPECT_FALSE(composebox_hidden);
  EXPECT_FALSE(assistant_shown);
  EXPECT_FALSE(cobrowse_agent->IsSessionActive());
  EXPECT_FALSE(cobrowse_agent->GetCobrowseContext());
  EXPECT_EQ(fake_loader.loadedURL, search_url);
}

// Tests that applying `ComposeboxFocusParams` with `attachedTabItems` in a
// `kCobrowse` mediator restores the tabs, prevents duplicate auto-attachment on
// focus, and deletes the file from the session handle when removed.
TEST_F(ComposeboxInputPlateMediatorTest,
       ApplyFocusParamsRestoresTransferredTabItemsAndAllowsDeletion) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  web::FakeWebState* active_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(active_web_state);
  PrepareForAutoAttachment(active_web_state);

  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));
  contextual_search::ContextualSearchMetricsRecorder metrics_recorder(
      contextual_search::ContextualSearchSource::kOmnibox);
  ON_CALL(*raw_mock_session, GetMetricsRecorder())
      .WillByDefault(testing::Return(&metrics_recorder));

  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(mock_session), ComposeboxEntrypoint::kCobrowse,
                     ComposeboxMode::kAIM);
  EXPECT_EQ(metrics_recorder.source(),
            contextual_search::ContextualSearchSource::kContextualTasks);
  TestComposeboxInputPlateConsumer* consumer =
      [[TestComposeboxInputPlateConsumer alloc] init];
  mediator.consumer = consumer;

  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  base::UnguessableToken expected_server_token =
      base::UnguessableToken::Create();
  ComposeboxInputItem* transferred_tab = [[ComposeboxInputItem alloc]
      initWithComposeboxInputItemType:ComposeboxInputItemType::
                                          kComposeboxInputItemTypeTab
                               source:ComposeboxInputItemSource::kCurrentTab];
  transferred_tab.title = @"Example";
  transferred_tab.tabURL = GURL(kExtractablePageURL);
  transferred_tab.webStateID = active_web_state->GetUniqueIdentifier();
  transferred_tab.serverToken = expected_server_token;
  transferred_tab.state = ComposeboxInputItemState::kLoaded;

  ComposeboxFocusParams* focus_params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kCobrowse];
  focus_params.attachedTabItems = @[ transferred_tab ];
  [mediator applyFocusParams:focus_params];

  ASSERT_EQ(consumer.items.count, 1U);
  ComposeboxInputItem* restored_item = consumer.items.firstObject;
  EXPECT_EQ(restored_item.identifier, transferred_tab.identifier);
  EXPECT_EQ(restored_item.serverToken, expected_server_token);
  EXPECT_EQ(restored_item.webStateID, active_web_state->GetUniqueIdentifier());
  EXPECT_EQ(restored_item.state, ComposeboxInputItemState::kLoaded);
  EXPECT_FALSE(restored_item.isAutoAdded);
  EXPECT_TRUE([mediator attachedWebStateIDsInCurrentContext].contains(
      active_web_state->GetUniqueIdentifier()));

  // Focusing the omnibox must not attach a duplicate chip for the active tab.
  [mediator setOmniboxFocused:YES];
  EXPECT_EQ(consumer.items.count, 1U);

  // Removing the shared tab deletes the file from the session handle and marks
  // the WebStateID as user-removed.
  EXPECT_CALL(*raw_mock_session, DeleteFile(expected_server_token))
      .WillOnce(testing::Return(true));
  [mediator removeSharedTabWithInputItemIdentifier:restored_item.identifier];
  EXPECT_EQ(consumer.items.count, 0U);
  EXPECT_TRUE([mediator
      isWebStateIDRemovedByUser:active_web_state->GetUniqueIdentifier()]);
}

// Tests that removing a submitted Co-browse tab from Shared tabs deselects it
// in the session, so that the next follow-up reports it in `removed_contexts`
// for AIM to drop it from the conversation context. Relies on
// `omnibox::kContextManagementInComposebox`, enabled by the fixture.
TEST_F(ComposeboxInputPlateMediatorTest,
       RemovingSubmittedSharedTabReportsRemovedContextInNextFollowup) {
  lens::LensOverlayRequestId request_id;
  request_id.set_uuid(12345);

  SubmittedTabRemovalResult result =
      RemoveSubmittedTabAndSendAIMFollowup(request_id);

  EXPECT_TRUE(result.removed_from_ui);
  EXPECT_TRUE(result.deselected_in_session);
  EXPECT_FALSE(result.persisted_in_session);
  ASSERT_TRUE(result.follow_up_sent);
  ASSERT_EQ(result.removed_contexts.size(), 1U);
  EXPECT_EQ(result.removed_contexts[0].uuid(), request_id.uuid());
}

// Tests that when `omnibox::kContextManagementInComposebox` is disabled,
// removing a submitted Co-browse tab only hides it from Shared tabs: the
// session keeps it as submitted context, and the next follow-up doesn't report
// it in `removed_contexts`. This test fails if the feature is enabled, which
// guards that the feature override is effective.
TEST_F(ComposeboxInputPlateMediatorTest,
       RemovingSubmittedSharedTabWithoutContextManagementKeepsContext) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kContextManagementInComposebox);
  lens::LensOverlayRequestId request_id;
  request_id.set_uuid(12345);

  SubmittedTabRemovalResult result =
      RemoveSubmittedTabAndSendAIMFollowup(request_id);

  EXPECT_TRUE(result.removed_from_ui);
  EXPECT_FALSE(result.deselected_in_session);
  EXPECT_TRUE(result.persisted_in_session);
  ASSERT_TRUE(result.follow_up_sent);
  EXPECT_TRUE(result.removed_contexts.empty());
}

// Fixture for tests that depend on timers, using mock time.
class ComposeboxInputPlateMediatorMockTimeTest
    : public ComposeboxInputPlateMediatorTest {
 protected:
  ComposeboxInputPlateMediatorMockTimeTest()
      : ComposeboxInputPlateMediatorTest(
            web::WebTaskEnvironment::TimeSource::MOCK_TIME) {}

  // Creates a Co-browse mediator using `session`, wired to
  // `cobrowse_consumer_`, `delegate_`, and `url_loader_`, with the active tab
  // eligible for auto-attachment. The caller is responsible for calling
  // `-disconnect`.
  ComposeboxInputPlateMediator* CreateCobrowseMediator(
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session) {
    SetAIMEligible(true);
    SetDSEGoogle(true);
    StubPageContextExtraction();
    PrepareForAutoAttachment(active_web_state());
    ComposeboxInputPlateMediator* mediator = CreateMediator(std::move(session));
    mediator.consumer = cobrowse_consumer_;
    mediator.delegate = delegate_;
    mediator.URLLoader = url_loader_;
    return mediator;
  }

  web::FakeWebState* active_web_state() {
    return static_cast<web::FakeWebState*>(
        web_state_list_->GetActiveWebState());
  }

  // Consumer of the mediator created by `CreateCobrowseMediator()`, separate
  // from the fixture's `consumer_` used by `mediator_`.
  TestComposeboxInputPlateConsumer* cobrowse_consumer_ =
      [[TestComposeboxInputPlateConsumer alloc] init];
  TestComposeboxInputPlateMediatorDelegate* delegate_ =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  FakeComposeboxURLLoader* url_loader_ = [[FakeComposeboxURLLoader alloc] init];
};

// Tests that when the lazy upload of an auto-added tab doesn't complete within
// the timeout, the pending follow-up drops the tab with the error snackbar,
// deletes its upload, and is sent without it.
TEST_F(ComposeboxInputPlateMediatorMockTimeTest,
       SendAIMFollowupDropsAutoAddedTabWhenUploadTimesOut) {
  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  base::UnguessableToken expected_server_token =
      base::UnguessableToken::Create();
  ON_CALL(*raw_mock_session, CreateContextToken())
      .WillByDefault(testing::Return(expected_server_token));
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));
  contextual_search::FileInfo file_info;
  file_info.file_token = expected_server_token;
  ON_CALL(mock_controller, GetFileInfo(expected_server_token))
      .WillByDefault(testing::Return(&file_info));

  ComposeboxInputPlateMediator* mediator =
      CreateCobrowseMediator(std::move(mock_session));
  base::ScopedClosureRunner disconnect_runner(base::BindOnce(
      [](ComposeboxInputPlateMediator* mediator) { [mediator disconnect]; },
      mediator));
  TrackUploadedContextToken(raw_mock_session, expected_server_token);

  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(cobrowse_consumer_.items.count, 1U);
  ComposeboxInputItem* item = cobrowse_consumer_.items.firstObject;

  [mediator sendAIMFollowup:@"followup query"];
  ASSERT_TRUE(cobrowse_consumer_.sendPending);

  // Extraction completes and the upload starts, but never completes.
  auto page_context =
      std::make_unique<optimization_guide::proto::PageContext>();
  page_context->mutable_annotated_page_content();
  [mediator handlePageContextResponse:std::move(page_context)
                             webState:active_web_state()
                           identifier:item.identifier];
  ASSERT_EQ(item.serverToken, expected_server_token);

  // The follow-up keeps waiting until the timeout elapses.
  task_environment_.FastForwardBy(kLazyTabUploadTimeout - base::Seconds(1));
  EXPECT_EQ(cobrowse_consumer_.items.count, 1U);
  EXPECT_FALSE(url_loader_.prepareLoadCalled);
  EXPECT_TRUE(cobrowse_consumer_.sendPending);

  EXPECT_CALL(mock_controller, DeleteFile(expected_server_token))
      .WillOnce(testing::Return(true));
  ExpectClientToAimRequestWithoutToken(mock_controller, expected_server_token);
  task_environment_.FastForwardBy(base::Seconds(1));

  EXPECT_EQ(cobrowse_consumer_.items.count, 0U);
  EXPECT_TRUE(delegate_.showedSnackbarForItemUploadDidFail);
  EXPECT_TRUE(url_loader_.prepareLoadCalled);
  EXPECT_FALSE(cobrowse_consumer_.sendPending);
}

// Tests that once the lazy upload of an auto-added tab completes and the
// follow-up is sent, the upload timeout no longer drops the tab.
TEST_F(ComposeboxInputPlateMediatorMockTimeTest,
       SendAIMFollowupKeepsAutoAddedTabUploadedBeforeTimeout) {
  auto mock_session =
      std::make_unique<testing::NiceMock<TestContextualSearchSessionHandle>>();
  TestContextualSearchSessionHandle* raw_mock_session = mock_session.get();
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  base::UnguessableToken expected_server_token =
      base::UnguessableToken::Create();
  ON_CALL(*raw_mock_session, CreateContextToken())
      .WillByDefault(testing::Return(expected_server_token));
  ON_CALL(*raw_mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  ComposeboxInputPlateMediator* mediator =
      CreateCobrowseMediator(std::move(mock_session));
  base::ScopedClosureRunner disconnect_runner(base::BindOnce(
      [](ComposeboxInputPlateMediator* mediator) { [mediator disconnect]; },
      mediator));

  [mediator setOmniboxFocused:YES];
  ASSERT_EQ(cobrowse_consumer_.items.count, 1U);
  ComposeboxInputItem* item = cobrowse_consumer_.items.firstObject;

  [mediator sendAIMFollowup:@"followup query"];
  auto page_context =
      std::make_unique<optimization_guide::proto::PageContext>();
  page_context->mutable_annotated_page_content();
  [mediator handlePageContextResponse:std::move(page_context)
                             webState:active_web_state()
                           identifier:item.identifier];
  [mediator
      onContextUploadStatusChanged:expected_server_token
                          mimeType:lens::MimeType::kAnnotatedPageContent
               contextUploadStatus:contextual_search::ContextUploadStatus::
                                       kUploadSuccessful
                         errorType:std::nullopt];
  ASSERT_TRUE(url_loader_.prepareLoadCalled);

  EXPECT_CALL(*raw_mock_session, DeleteFile(testing::_)).Times(0);
  task_environment_.FastForwardBy(kLazyTabUploadTimeout);

  EXPECT_EQ(cobrowse_consumer_.items.count, 1U);
  EXPECT_EQ(item.state, ComposeboxInputItemState::kLoaded);
  EXPECT_FALSE(delegate_.showedSnackbarForItemUploadDidFail);
  EXPECT_FALSE(cobrowse_consumer_.sendPending);
}

// Tests that applying `ComposeboxFocusParams` with a non-unspecified `toolMode`
// selects that tool in the mediator.
TEST_F(ComposeboxInputPlateMediatorTest, ApplyFocusParamsSelectsToolMode) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetCreateImageEligible(true);
  ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kNTPImageGenerationButton
                   query:nil
                toolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:nil];

  [mediator_ applyFocusParams:params];

  EXPECT_EQ([mediator_ composeboxMode], ComposeboxMode::kImageGeneration);
}

// Tests that `currentUIInputState` returns the cached `ComposeboxUIInputState`
// snapshot and updates it before notifying the delegate.
TEST_F(ComposeboxInputPlateMediatorTest,
       CurrentUIInputStateReturnsCachedSnapshotUpdatedBeforeDelegateCallback) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  SetCreateImageEligible(true);
  TestComposeboxInputPlateMediatorDelegate* delegate =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  delegate.mediator = mediator_;
  mediator_.delegate = delegate;
  ComposeboxUIInputState* initial_state = [mediator_ currentUIInputState];
  ASSERT_EQ(initial_state, [mediator_ currentUIInputState]);
  ASSERT_EQ(initial_state.activeTool, ComposeboxMode::kRegularSearch);

  [mediator_ setToolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN];

  ComposeboxUIInputState* updated_state = [mediator_ currentUIInputState];
  EXPECT_EQ(updated_state, [mediator_ currentUIInputState]);
  EXPECT_EQ(delegate.lastDelegateUIInputState, updated_state);
  EXPECT_EQ(updated_state.activeTool, ComposeboxMode::kImageGeneration);
}

// Tests that omnibox text changes update input-plate controls without
// recomputing `currentUIInputState` or re-notifying the delegate.
TEST_F(ComposeboxInputPlateMediatorTest,
       CurrentUIInputStatePreservedAcrossOmniboxTextUpdates) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  TestComposeboxInputPlateMediatorDelegate* delegate =
      [[TestComposeboxInputPlateMediatorDelegate alloc] init];
  delegate.mediator = mediator_;
  mediator_.delegate = delegate;
  ComposeboxUIInputState* initial_state = [mediator_ currentUIInputState];
  ASSERT_EQ(delegate.uiStateUpdateCallCount, 0u);

  SetOmniboxText(u"some text");

  EXPECT_EQ([mediator_ currentUIInputState], initial_state);
  EXPECT_EQ(delegate.uiStateUpdateCallCount, 0u);
  EXPECT_FALSE(
      [consumer_ showsControls:ComposeboxInputPlateControls::kLeadingImage]);
}

// Tests that `currentUIInputState` refreshes current-tab attachment eligibility
// when switching the active tab in Cobrowse while unfocused.
TEST_F(ComposeboxInputPlateMediatorTest,
       CurrentUIInputStateRefreshesOnUnfocusedCobrowseActiveTabSwitch) {
  SetAIMEligible(true);
  SetDSEGoogle(true);
  searchbox_config_.mutable_rule_set()->add_allowed_input_types(
      omnibox::INPUT_TYPE_BROWSER_TAB);
  ForwardSearchboxConfig();

  auto config_params = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  auto session = service_->CreateSession(
      std::move(config_params),
      contextual_search::ContextualSearchSource::kUnknown, std::nullopt);
  session->CheckSearchContentSharingSettings(&pref_service_);
  ComposeboxInputPlateMediator* mediator =
      CreateMediator(std::move(session), ComposeboxEntrypoint::kCobrowse,
                     ComposeboxMode::kAIM);
  mediator.consumer = consumer_;
  ForwardSearchboxConfig();
  base::ScopedClosureRunner disconnect_runner(base::BindOnce(^{
    [mediator disconnect];
  }));

  web::FakeWebState* ntp_tab =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  ASSERT_TRUE(ntp_tab);
  ntp_tab->SetVisibleURL(GURL("chrome://newtab/"));
  web::FakeNavigationContext ntp_nav;
  ntp_nav.SetHasCommitted(true);
  ntp_tab->OnNavigationFinished(&ntp_nav);
  ASSERT_TRUE([[mediator currentUIInputState]
      isAttachmentHidden:ComposeboxAttachmentOption::kCurrentTab]);

  auto extractable_tab = std::make_unique<web::FakeWebState>();
  PrepareForAutoAttachment(extractable_tab.get());
  web_state_list_->InsertWebState(
      std::move(extractable_tab),
      WebStateList::InsertionParams::AtIndex(1).Activate());

  EXPECT_FALSE([[mediator currentUIInputState]
      isAttachmentHidden:ComposeboxAttachmentOption::kCurrentTab]);
}

// Tests that `recordPlusMenuOpenedWithVisibleInternalButtons:uiInputState:`
// records that the attachments menu was shown.
TEST_F(ComposeboxInputPlateMediatorTest,
       RecordPlusMenuOpenedRecordsAttachmentsMenuShown) {
  mediator_.metricsRecorder = [[ComposeboxMetricsRecorder alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kOther];
  ComposeboxUIInputState* input_state = [[ComposeboxUIInputState alloc] init];
  base::HistogramTester histogram_tester;

  [mediator_ recordPlusMenuOpenedWithVisibleInternalButtons:
                 {FuseboxAttachmentButtonType::kCamera}
                                               uiInputState:input_state];

  histogram_tester.ExpectUniqueSample(
      "Omnibox.MobileFusebox.AttachmentsPopupToggled", true, 1);
}

}  // namespace
