// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_engine.h"

#import <optional>
#import <string>
#import <string_view>
#import <vector>

#import "base/containers/span.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/memory/weak_ptr.h"
#import "base/run_loop.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_command_line.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/values.h"
#import "components/actor/core/actor_switches.h"
#import "components/actor/core/aggregated_journal.h"
#import "components/actor/core/safety_list_manager.h"
#import "components/actor/core/task_source_info.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/optimization_guide/core/hints/optimization_guide_decision.h"
#import "components/optimization_guide/core/hints/optimization_guide_store.h"
#import "components/optimization_guide/core/hints/optimization_metadata.h"
#import "components/optimization_guide/core/optimization_guide_features.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/optimization_guide/proto/hints.pb.h"
#import "components/origin_gating/core/decision_source.h"
#import "components/origin_gating/core/gateable_event.h"
#import "components/origin_gating/core/gating_decision.h"
#import "components/origin_gating/core/origin_gating_checker.h"
#import "components/origin_gating/core/origin_gating_configuration.h"
#import "components/origin_gating/core/origin_gating_registration.h"
#import "components/origin_gating/core/origin_gating_service.h"
#import "components/password_manager/core/browser/actor_login/actor_login_types.h"
#import "components/prefs/pref_service.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_web_state_policy_decider.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/test/controllable_actor_tool.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_task_form_filling_handler.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_factory.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_request.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/tool_controller.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/tool_delegate.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/metrics.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/profile_context_resolver.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/origin_gating/model/origin_gating_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/providers/intelligence/proto_wrappers/test_page_context_wrapper_api.h"
#import "ios/components/security_interstitials/ios_blocking_page_tab_helper.h"
#import "ios/components/security_interstitials/ios_security_interstitial_page.h"
#import "ios/public/provider/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_api.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace actor {
namespace {

constexpr char kSourceUrl[] = "https://safe.com";
constexpr char kSensitiveOptGuideHost[] = "sensitive-opt-guide.com";
constexpr char kSensitiveOptGuideLoginUrl[] =
    "https://sensitive-opt-guide.com/login";
constexpr char kCheckShouldDetachFunction[] =
    "pageContextExtractor.checkShouldDetach";
constexpr char kShouldDetachPageContextKey[] = "shouldDetachPageContext";
constexpr char kEligibilityMetaTagsKey[] = "eligibilityMetaTags";
constexpr char kTestEligibilityTagName[] = "test-eligibility-tag";
constexpr char kTestAccountEmail[] = "user@example.com";
constexpr char kSensitiveOptGuidePageUrl[] =
    "https://sensitive-opt-guide.com/page";

// Test eligibility predicate requiring present metadata and rejecting any
// `test-eligibility-tag` value that mismatches `account_email`.
bool CheckTestAccountMetaTagEligibility(
    std::vector<std::string>* observed_emails,
    const GURL& url,
    std::optional<base::span<const ios::provider::PageContextMetaTag>> tags,
    std::string_view account_email) {
  observed_emails->push_back(std::string(account_email));
  if (!tags.has_value()) {
    return false;
  }
  for (const auto& tag : *tags) {
    if (tag.name == kTestEligibilityTagName &&
        !base::EqualsCaseInsensitiveASCII(tag.content, account_email)) {
      return false;
    }
  }
  return true;
}

// Removes `frame_id` from `web_state`'s PageContextExtractor frames manager.
void RemoveWebFrameNow(base::WeakPtr<web::WebState> web_state,
                       const std::string& frame_id) {
  if (!web_state) {
    return;
  }
  if (auto* mgr = static_cast<web::FakeWebFramesManager*>(
          web_state->GetWebFramesManager(
              PageContextExtractorJavaScriptFeature::GetInstance()
                  ->GetSupportedContentWorld()))) {
    mgr->RemoveWebFrame(frame_id);
  }
}

// Schedules asynchronous removal of `frame_id`. Defers removal past
// `FakeWebFrameImpl::CallJavaScriptFunction()` so the frame outlives the
// synchronous call, while running before the posted JS reply executes.
void PostRemoveWebFrame(base::WeakPtr<web::WebState> web_state,
                        const std::string& frame_id) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&RemoveWebFrameNow, std::move(web_state), frame_id));
}

// Runs `action` once with `web_state` when `checkShouldDetach` is dispatched on
// `frame`.
void RunOnceOnCheckShouldDetach(
    web::FakeWebFrame* frame,
    web::FakeWebState* web_state,
    base::RepeatingCallback<void(web::FakeWebState*)> action) {
  frame->SetJavaScriptFunctionCallback(kCheckShouldDetachFunction,
                                       base::NullCallback());
  action.Run(web_state);
}

// Returns the provenance attributed to tasks created by these tests.
TaskSourceInfo TestSource() {
  return TaskSourceInfo(TaskSourceInfo::Client::kTest);
}

struct DelegateCall {
  ToolType tool_type;
  web::WebStateID web_state_id;
};

// A mock ActorEngine::ExecutionUpdatesDelegate for testing.
class MockActorEngineExecutionUpdatesDelegate
    : public ActorEngine::ExecutionUpdatesDelegate {
 public:
  MockActorEngineExecutionUpdatesDelegate() = default;
  ~MockActorEngineExecutionUpdatesDelegate() override = default;

  void OnWillExecuteTool(ToolType tool_type,
                         web::WebStateID web_state_id) override {
    calls_.push_back({tool_type, web_state_id});
    on_will_execute_called_ = true;
  }

  std::vector<DelegateCall> calls_;
  bool on_will_execute_called_ = false;
};

// Test `OptimizationGuideService` returning `kFalse` for
// `GLIC_ACTION_PAGE_BLOCK` on a configured sensitive URL and `kUnknown`
// otherwise.
class TestOptimizationGuideService : public OptimizationGuideService {
 public:
  explicit TestOptimizationGuideService(ProfileIOS& profile)
      : OptimizationGuideService(
            profile.GetProtoDatabaseProvider(),
            profile.GetStatePath(),
            profile.IsOffTheRecord(),
            "en",
            base::WeakPtr<optimization_guide::OptimizationGuideStore>(),
            profile.GetPrefs(),
            /*browser_list=*/nullptr,
            /*url_loader_factory=*/nullptr,
            IdentityManagerFactory::GetForProfile(profile),
            /*delegate=*/nullptr,
            /*network_context_getter=*/{}) {}

  void CanApplyOptimization(
      const GURL& url,
      optimization_guide::proto::OptimizationType optimization_type,
      optimization_guide::OptimizationGuideDecisionCallback callback) override {
    if (optimization_type ==
            optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK &&
        url == sensitive_url_) {
      ++sensitive_query_count_;
      std::move(callback).Run(
          optimization_guide::OptimizationGuideDecision::kFalse,
          optimization_guide::OptimizationMetadata());
      return;
    }
    std::move(callback).Run(
        optimization_guide::OptimizationGuideDecision::kUnknown,
        optimization_guide::OptimizationMetadata());
  }

  void set_sensitive_url(const GURL& url) { sensitive_url_ = url; }
  int sensitive_query_count() const { return sensitive_query_count_; }

 private:
  GURL sensitive_url_;
  int sensitive_query_count_ = 0;
};

class TestSecurityInterstitialPage
    : public security_interstitials::IOSSecurityInterstitialPage {
 public:
  TestSecurityInterstitialPage(web::WebState* web_state,
                               const GURL& request_url)
      : IOSSecurityInterstitialPage(web_state,
                                    request_url,
                                    /*client=*/nullptr) {}

 private:
  void HandleCommand(
      security_interstitials::SecurityInterstitialCommand command) override {
    // No-op.
  }
  bool ShouldCreateNewNavigation() const override { return false; }
  void PopulateInterstitialStrings(
      base::DictValue& load_time_data) const override {
    // No-op.
  }
};

void CommitSecurityInterstitial(web::FakeWebState* web_state, const GURL& url) {
  security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
      web_state);
  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  context.SetUrl(url);
  security_interstitials::IOSBlockingPageTabHelper::FromWebState(web_state)
      ->AssociateBlockingPage(
          context.GetNavigationId(),
          std::make_unique<TestSecurityInterstitialPage>(web_state, url));
  web_state->OnNavigationFinished(&context);
}

void CommitNavigation(web::FakeWebState* web_state,
                      const GURL& url,
                      NSError* error) {
  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  context.SetUrl(url);
  context.SetError(error);
  web_state->OnNavigationFinished(&context);
}

enum class TestTool {
  kClick = 1,
};

}  // namespace
}  // namespace actor

template <>
const origin_gating::ToolDomain
    origin_gating::ToolDomain::kInstance<actor::TestTool>{};

namespace actor {

// Test fixture for ActorEngine.
class ActorEngineTest : public PlatformTest {
 protected:
  explicit ActorEngineTest(base::test::TaskEnvironment::TimeSource time_source =
                               base::test::TaskEnvironment::TimeSource::DEFAULT)
      : task_environment_(time_source) {
    scoped_feature_list_.InitAndEnableFeature(kActorTools);
  }

  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    ConfigureProfileBuilder(builder);
    profile_ = std::move(builder).Build();
    journal_ = std::make_unique<AggregatedJournal>();
    tool_factory_ = CreateToolFactory();
    profile_context_resolver_ =
        std::make_unique<ProfileContextResolver>(profile_.get());
    task_ =
        CreateTask(ActorTaskId(1), "Test Task", policy_checker_.GetWeakPtr());
    engine_ = std::make_unique<ActorEngine>(&execution_updates_delegate_,
                                            task_.get());
  }

  // Creates an `ActorTask` wired with this fixture's dependencies.
  std::unique_ptr<ActorTask> CreateTask(
      ActorTaskId task_id,
      const std::string& title,
      base::WeakPtr<EnterprisePolicyChecker> policy_checker,
      std::vector<HostSuffix> preapproved_sensitive_sites = {}) {
    return std::make_unique<ActorTask>(
        task_id, title, TestSource(),
        /*allow_incognito_web_states=*/false, journal_.get(),
        tool_factory_.get(), profile_context_resolver_.get(),
        BrowserListFactory::GetForProfile(profile_.get()),
        std::move(policy_checker), base::DoNothing(), base::DoNothing(),
        std::move(preapproved_sensitive_sites));
  }

  void TearDown() override {
    engine_.reset();
    task_.reset();
    profile_context_resolver_.reset();
    tool_factory_.reset();
    journal_.reset();
    profile_.reset();
    PlatformTest::TearDown();
  }

  // Hook for subclasses to register additional testing factories on `builder`
  // before `profile_` is built.
  virtual void ConfigureProfileBuilder(TestProfileIOS::Builder& builder) {
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
  }

  // Returns the factory used by the task to create tools. Overridden by
  // fixtures that drive tool validation and execution by hand.
  virtual std::unique_ptr<ActorToolFactory> CreateToolFactory() {
    return std::make_unique<ActorToolFactory>(profile_.get());
  }

  void SetNextActionIndex(size_t index) { engine_->next_action_index_ = index; }

  size_t InProgressActionIndex() const {
    return engine_->InProgressActionIndex();
  }

  void PushActionResult(ActionResult result) {
    engine_->action_results_.push_back(std::move(result));
  }

  void PushActionToSequence(std::unique_ptr<ActorToolRequest> action) {
    engine_->action_sequence_.push_back(std::move(action));
  }

  const std::vector<ActionResult>& GetActionResults() const {
    return engine_->action_results_;
  }

  ActorEngine::State GetState() const { return engine_->state_; }

  ToolController* GetToolController() const {
    return engine_->tool_controller_.get();
  }

  bool HasTaskDeferredFinishToolInvoke() const {
    return !task_->engine().deferred_finish_tool_invoke_.is_null();
  }

  // Runs tasks until the current tool is executing. Returns false on timeout.
  [[nodiscard]] bool WaitForToolInvoking() {
    return base::test::RunUntil([this]() {
      return GetToolController()->state() == ToolController::State::kInvoking;
    });
  }

  void CompleteActions(ActionResult&& result) {
    engine_->CompleteActions(std::move(result));
  }

  void SetOriginGatingRegistration(
      std::unique_ptr<origin_gating::OriginGatingRegistration> registration) {
    engine_->origin_gating_registration_ = std::move(registration);
  }

  void SetIsHintsComponentLoadedCallbackForTesting(
      ActorOriginGatingCheckerDelegateIOS::IsHintsComponentLoadedCallback
          callback) {
    engine_->origin_gating_delegate_
        .SetIsHintsComponentLoadedCallbackForTesting(callback);
    task_->engine()
        .origin_gating_delegate_.SetIsHintsComponentLoadedCallbackForTesting(
            std::move(callback));
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  NullEnterprisePolicyChecker policy_checker_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<AggregatedJournal> journal_;
  std::unique_ptr<ActorToolFactory> tool_factory_;
  std::unique_ptr<ProfileContextResolver> profile_context_resolver_;
  std::unique_ptr<ActorTask> task_;
  MockActorEngineExecutionUpdatesDelegate execution_updates_delegate_;
  std::unique_ptr<ActorEngine> engine_;
};

// Tests that ToolDelegate methods on ActorEngine properly forward to the task
// and own handler objects.
TEST_F(ActorEngineTest, ToolDelegateForwardingAndOwnership) {
  ToolDelegate* tool_delegate = engine_.get();
  EXPECT_EQ(tool_delegate->GetTaskId(), ActorTaskId(1));
  EXPECT_EQ(&tool_delegate->GetJournal(), journal_.get());
  EXPECT_EQ(&tool_delegate->GetToolFactory(), tool_factory_.get());
  EXPECT_NE(tool_delegate->GetActorTaskFormFillingHandler(), nullptr);
}

// Tests that `ActorTask` forwards its intervention delegate to the form filling
// handler of its engine.
TEST_F(ActorEngineTest, SetInterventionDelegateForwarding) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  ActorTaskFormFillingHandler* handler =
      task_->engine().GetActorTaskFormFillingHandler();
  actor_login::Credential credential;
  credential.id = actor_login::Credential::Id(1);

  handler->PromptToSelectCredential({credential}, base::DoNothing());
  EXPECT_TRUE(delegate.selectFromSuggestionsCalled);

  handler->CancelPendingPrompt();
  EXPECT_TRUE(delegate.cancelSuggestionSelectionCalled);

  task_->SetInterventionDelegate(nil);
}

// Tests that a single action executing successfully completes the engine
// sequence with a success result.
TEST_F(ActorEngineTest, ActSuccess) {
  base::HistogramTester histogram_tester;
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::RunLoop run_loop;
  std::vector<ActionResult> results;
  bool callback_called = false;

  engine_->Act(std::move(actions),
               base::BindOnce(
                   [](bool* called, std::vector<ActionResult>* res_out,
                      base::RunLoop* loop, std::vector<ActionResult> res) {
                     *called = true;
                     res_out->swap(res);
                     loop->Quit();
                   },
                   &callback_called, &results, &run_loop));

  run_loop.Run();

  EXPECT_TRUE(callback_called);
  EXPECT_EQ(results.size(), 1U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  histogram_tester.ExpectUniqueSample(
      kIOSActorExecutionEngineActionResultCodeMetricName,
      mojom::ActionResultCode::kOk, 1);
}

// Tests that a single action failing aborts the engine sequence and returns a
// failure result.
TEST_F(ActorEngineTest, ActFailure) {
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeFailingActorToolRequest());

  base::RunLoop run_loop;
  std::vector<ActionResult> results;
  bool callback_called = false;

  engine_->Act(std::move(actions),
               base::BindOnce(
                   [](bool* called, std::vector<ActionResult>* res_out,
                      base::RunLoop* loop, std::vector<ActionResult> res) {
                     *called = true;
                     res_out->swap(res);
                     loop->Quit();
                   },
                   &callback_called, &results, &run_loop));

  run_loop.Run();

  EXPECT_TRUE(callback_called);
  EXPECT_EQ(results.size(), 1U);
  EXPECT_FALSE(results[0].tool_result.IsOk());
}

// Tests that a sequence where the first action succeeds and the second fails
// returns both results, with the second one indicating failure.
TEST_F(ActorEngineTest, ActSequenceSuccessFailure) {
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  actions.push_back(MakeFailingActorToolRequest());

  base::RunLoop run_loop;
  std::vector<ActionResult> results;
  bool callback_called = false;

  engine_->Act(std::move(actions),
               base::BindOnce(
                   [](bool* called, std::vector<ActionResult>* res_out,
                      base::RunLoop* loop, std::vector<ActionResult> res) {
                     *called = true;
                     res_out->swap(res);
                     loop->Quit();
                   },
                   &callback_called, &results, &run_loop));

  run_loop.Run();

  EXPECT_TRUE(callback_called);
  EXPECT_EQ(results.size(), 2U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_FALSE(results[1].tool_result.IsOk());
}

// Tests that an empty sequence of actions completes immediately with success
// and empty results.
TEST_F(ActorEngineTest, ActEmptySequence) {
  std::vector<std::unique_ptr<ActorToolRequest>> actions;

  base::RunLoop run_loop;
  std::vector<ActionResult> results;
  bool callback_called = false;

  engine_->Act(std::move(actions),
               base::BindOnce(
                   [](bool* called, std::vector<ActionResult>* res_out,
                      base::RunLoop* loop, std::vector<ActionResult> res) {
                     *called = true;
                     res_out->swap(res);
                     loop->Quit();
                   },
                   &callback_called, &results, &run_loop));

  run_loop.Run();

  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(results.empty());
}

// Tests that multiple actions all executing successfully return success results
// for all actions.
TEST_F(ActorEngineTest, ActMultipleSuccess) {
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::RunLoop run_loop;
  std::vector<ActionResult> results;
  bool callback_called = false;

  engine_->Act(std::move(actions),
               base::BindOnce(
                   [](bool* called, std::vector<ActionResult>* res_out,
                      base::RunLoop* loop, std::vector<ActionResult> res) {
                     *called = true;
                     res_out->swap(res);
                     loop->Quit();
                   },
                   &callback_called, &results, &run_loop));

  run_loop.Run();

  EXPECT_TRUE(callback_called);
  EXPECT_EQ(results.size(), 2U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_TRUE(results[1].tool_result.IsOk());
  EXPECT_EQ(ToolController::State::kReady, GetToolController()->state());
}

// Tests that a failed tool creation leaves the `ToolController` ready for the
// next `Act()`.
TEST_F(ActorEngineTest, ActRecoversAfterToolCreationFailure) {
  std::vector<std::unique_ptr<ActorToolRequest>> failing_actions;
  // An action with no case set fails tool creation.
  failing_actions.push_back(
      std::make_unique<ActorToolRequest>(optimization_guide::proto::Action()));
  base::test::TestFuture<std::vector<ActionResult>> failing_future;
  engine_->Act(std::move(failing_actions), failing_future.GetCallback());

  std::vector<ActionResult> failing_results = failing_future.Take();
  ASSERT_EQ(1U, failing_results.size());
  EXPECT_FALSE(failing_results[0].tool_result.IsOk());
  EXPECT_EQ(ToolController::State::kReady, GetToolController()->state());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(1U, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(ToolController::State::kReady, GetToolController()->state());
}

// Tests that a failed tool validation leaves the `ToolController` ready for the
// next `Act()`.
TEST_F(ActorEngineTest, ActRecoversAfterToolValidationFailure) {
  std::vector<std::unique_ptr<ActorToolRequest>> failing_actions;
  failing_actions.push_back(MakeFailingActorToolRequest());
  base::test::TestFuture<std::vector<ActionResult>> failing_future;
  engine_->Act(std::move(failing_actions), failing_future.GetCallback());

  std::vector<ActionResult> failing_results = failing_future.Take();
  ASSERT_EQ(1U, failing_results.size());
  EXPECT_FALSE(failing_results[0].tool_result.IsOk());
  EXPECT_EQ(ToolController::State::kReady, GetToolController()->state());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(1U, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(ToolController::State::kReady, GetToolController()->state());
}

// Tests the helper method that maps the 1-based `next_action_index_` to the
// 0-based current action index.
TEST_F(ActorEngineTest, InProgressActionIndex) {
  SetNextActionIndex(1);
  EXPECT_EQ(InProgressActionIndex(), 0U);

  SetNextActionIndex(2);
  EXPECT_EQ(InProgressActionIndex(), 1U);
}

// Tests the specific codepath in `CompleteActions` where a failure result
// overwrites a previously recorded success for the same action (e.g., if a
// post-invoke step fails).
TEST_F(ActorEngineTest, CompleteActionsOverwrite) {
  PushActionToSequence(MakeSuccessfulActorToolRequest());
  PushActionResult(ActionResult(ToolExecutionResult::Ok()));
  SetNextActionIndex(1);

  CompleteActions(ActionResult(
      ToolExecutionResult(mojom::ActionResultCode::kArgumentsInvalid)));

  EXPECT_EQ(GetActionResults().size(), 1U);
  EXPECT_FALSE(GetActionResults()[0].tool_result.IsOk());
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that the delegate's OnWillExecuteTool callback is fired
// just before tool execution with correct, unique parameters for every tool in
// the sequence.
TEST_F(ActorEngineTest, OnWillExecuteToolCalled) {
  TestProfileIOS* profile = profile_.get();
  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile);
  auto browser = std::make_unique<TestBrowser>(profile);
  browser_list->AddBrowser(browser.get());

  auto web_state1 = std::make_unique<web::FakeWebState>();
  web_state1->SetBrowserState(profile);
  web::WebStateID id1 = web_state1->GetUniqueIdentifier();
  browser->GetWebStateList()->InsertWebState(
      std::move(web_state1),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  auto web_state2 = std::make_unique<web::FakeWebState>();
  web_state2->SetBrowserState(profile);
  web::WebStateID id2 = web_state2->GetUniqueIdentifier();
  browser->GetWebStateList()->InsertWebState(
      std::move(web_state2),
      WebStateList::InsertionParams::AtIndex(1).Activate());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;

  optimization_guide::proto::Action action1;
  auto* wait1 = action1.mutable_wait();
  wait1->set_observe_tab_id(id1.identifier());
  wait1->set_wait_time_ms(0);
  actions.push_back(std::make_unique<ActorToolRequest>(action1));

  optimization_guide::proto::Action action2;
  auto* wait2 = action2.mutable_wait();
  wait2->set_observe_tab_id(id2.identifier());
  wait2->set_wait_time_ms(0);
  actions.push_back(std::make_unique<ActorToolRequest>(action2));

  base::RunLoop run_loop;
  engine_->Act(
      std::move(actions),
      base::BindOnce([](base::RunLoop* loop,
                        std::vector<ActionResult> res) { loop->Quit(); },
                     &run_loop));

  run_loop.Run();

  EXPECT_TRUE(execution_updates_delegate_.on_will_execute_called_);
  ASSERT_GE(execution_updates_delegate_.calls_.size(), 2U);

  EXPECT_EQ(execution_updates_delegate_.calls_[0].tool_type, ToolType::kWait);
  EXPECT_EQ(execution_updates_delegate_.calls_[0].web_state_id, id1);

  EXPECT_EQ(execution_updates_delegate_.calls_[1].tool_type, ToolType::kWait);
  EXPECT_EQ(execution_updates_delegate_.calls_[1].web_state_id, id2);
}

// Tests that executing a sequence containing a null tool completes
// with a failure result code (kToolUnknown) instead of crashing.
TEST_F(ActorEngineTest, ActWithNullTool) {
  base::HistogramTester histogram_tester;
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(nullptr);

  base::RunLoop run_loop;
  std::vector<ActionResult> results;
  bool callback_called = false;

  engine_->Act(std::move(actions),
               base::BindOnce(
                   [](bool* called, std::vector<ActionResult>* res_out,
                      base::RunLoop* loop, std::vector<ActionResult> res) {
                     *called = true;
                     res_out->swap(res);
                     loop->Quit();
                   },
                   &callback_called, &results, &run_loop));

  run_loop.Run();

  EXPECT_TRUE(callback_called);
  EXPECT_EQ(results.size(), 1U);
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kToolUnknown);
  EXPECT_TRUE(HasJournalEntryWithDetail(*journal_, "ExecutionEngine::Act",
                                        "Actions[0]", "null tool"));
  histogram_tester.ExpectUniqueSample(
      kIOSActorExecutionEngineActionResultCodeMetricName,
      mojom::ActionResultCode::kToolUnknown, 1);
}

// Test that FailCurrentTool is a safe no-op when the engine is not in the
// kToolInvoke state.
TEST_F(ActorEngineTest, FailCurrentToolWhenNotInToolInvoke) {
  EXPECT_EQ(GetState(), ActorEngine::State::kInit);
  engine_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);
  EXPECT_EQ(GetState(), ActorEngine::State::kInit);
}

// Test that IsAcceptableNavigationDestination returns Ok when
// kActorOriginGating is disabled.
TEST_F(ActorEngineTest, IsAcceptableNavigationDestination_FeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(kActorOriginGating);

  base::test::TestFuture<ToolExecutionResult> future;
  engine_->IsAcceptableNavigationDestination(GURL("https://example.com"),
                                             future.GetCallback());

  EXPECT_TRUE(future.Get().IsOk());
}

// Tests that `AddWritableMainframeOrigins` does not populate
// `OriginGatingCache` when `kActorOriginGating` is disabled.
TEST_F(ActorEngineTest, AddWritableMainframeOrigins_FeatureDisabled) {
  static constexpr char kGrantedOriginUrl[] = "https://granted.com";
  static constexpr char kDestinationUrl[] = "https://granted.com/checkout";

  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(kActorOriginGating);

  engine_->AddWritableMainframeOrigins(
      {url::Origin::Create(GURL(kGrantedOriginUrl))});

  origin_gating::OriginGatingChecker* checker =
      engine_->GetOriginGatingChecker();
  ASSERT_NE(checker, nullptr);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSourceUrl), .destination = GURL(kDestinationUrl)}),
      future.GetCallback());

  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution, origin_gating::DecisionSource::kNoVerdict);
}

// Tests that `ActorEngine::Act` does not pre-approve `NavigateAction` target
// origins in `OriginGatingCache` when `kActorOriginGating` is disabled.
TEST_F(ActorEngineTest,
       Act_NavigateActionDoesNotPreApproveOriginWhenFeatureDisabled) {
  static constexpr char kDestinationUrl[] =
      "https://new-destination.com/welcome";
  static constexpr int kMissingTabId = 99999;

  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(kActorOriginGating);

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url(kDestinationUrl);
  action.mutable_navigate()->set_tab_id(kMissingTabId);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<std::vector<ActionResult>> act_future;
  engine_->Act(std::move(actions), act_future.GetCallback());
  ASSERT_TRUE(act_future.Wait());

  origin_gating::OriginGatingChecker* checker =
      engine_->GetOriginGatingChecker();
  ASSERT_NE(checker, nullptr);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      decision_future;
  checker->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSourceUrl), .destination = GURL(kDestinationUrl)}),
      decision_future.GetCallback());

  const origin_gating::GatingDecision& decision = decision_future.Get<1>();
  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution, origin_gating::DecisionSource::kNoVerdict);
}

// Test fixture for `FailCurrentTool()` and tool interrupts, driving a tool
// whose validation and execution are completed by hand.
class ActorEngineFailCurrentToolTest : public ActorEngineTest {
 protected:
  std::unique_ptr<ActorToolFactory> CreateToolFactory() override {
    return std::make_unique<ControllableActorToolFactory>(profile_.get(),
                                                          hooks_);
  }

  // Starts a batch and returns when its first tool awaits validation.
  void StartAction(ActCallback callback, size_t action_count = 1) {
    std::vector<std::unique_ptr<ActorToolRequest>> actions;
    for (size_t i = 0; i < action_count; ++i) {
      actions.push_back(MakeSuccessfulActorToolRequest());
    }
    engine_->Act(std::move(actions), std::move(callback));
    ASSERT_FALSE(hooks_.validate_callback.is_null());
  }

  // Starts a batch and waits for its first tool to execute.
  void StartActionAndWaitForInvoking(ActCallback callback,
                                     size_t action_count = 1) {
    ASSERT_NO_FATAL_FAILURE(StartAction(std::move(callback), action_count));
    CompleteValidation(ToolExecutionResult::Ok());
    ASSERT_TRUE(WaitForToolInvoking());
  }

  // Starts a single-action sequence through `task_`, so that the task is
  // acting. Returns once the tool is executing.
  void StartTaskActionAndWaitForExecuting() {
    std::vector<std::unique_ptr<ActorToolRequest>> actions;
    actions.push_back(MakeSuccessfulActorToolRequest());
    task_->Act(std::move(actions), "test update", base::DoNothing());
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return !hooks_.validate_callback.is_null(); }));
    CompleteValidation(ToolExecutionResult::Ok());
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return !hooks_.execute_callback.is_null(); }));
    ASSERT_EQ(task_->GetState(), ActorTaskState::kActing);
  }

  // Starts two actions and finishes the first while awaiting confirmation.
  void StartBatchWithDeferredResult(
      FakeActorTaskInterventionDelegate* intervention_delegate,
      base::test::TestFuture<PerformActionsResult>& act_future,
      base::test::TestFuture<UserConfirmationDialogDecision>& confirm_future) {
    task_->SetInterventionDelegate(intervention_delegate);

    std::vector<std::unique_ptr<ActorToolRequest>> actions;
    actions.push_back(MakeSuccessfulActorToolRequest());
    actions.push_back(MakeSuccessfulActorToolRequest());
    task_->Act(std::move(actions), "Acting", act_future.GetCallback());

    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return !hooks_.validate_callback.is_null(); }));
    CompleteValidation(ToolExecutionResult::Ok());
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return !hooks_.execute_callback.is_null(); }));

    task_->RequestUserConfirmationForNavigation(
        url::Origin::Create(GURL("https://example.com")),
        /*for_blocklisted_origin=*/true, confirm_future.GetCallback());
    ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
    CompleteExecution(ToolExecutionResult::Ok());
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return HasTaskDeferredFinishToolInvoke(); }));
  }

  void CompleteValidation(ToolExecutionResult result) {
    std::move(hooks_.validate_callback).Run(std::move(result));
  }

  void CompleteExecution(ToolExecutionResult result) {
    std::move(hooks_.execute_callback).Run(std::move(result));
  }

  ControllableToolHooks hooks_;
};

// Test that `FailCurrentTool` fails an executing tool without waiting for it to
// complete.
TEST_F(ActorEngineFailCurrentToolTest, FailCurrentToolMidExecution) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForInvoking(future.GetCallback()));

  engine_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);

  EXPECT_FALSE(hooks_.tool_destroyed);
  EXPECT_EQ(GetToolController()->state(), ToolController::State::kInvoking);
  EXPECT_FALSE(future.IsReady());

  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
  EXPECT_TRUE(hooks_.tool_destroyed);
}

// Test that `FailCurrentTool` can be called from within the tool.
TEST_F(ActorEngineFailCurrentToolTest, FailCurrentToolFromWithinTool) {
  hooks_.on_execute = base::BindLambdaForTesting([this]() {
    engine_->FailCurrentTool(
        mojom::ActionResultCode::kTriggeredNavigationBlocked);
    EXPECT_FALSE(hooks_.tool_destroyed);
  });

  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartAction(future.GetCallback()));
  CompleteValidation(ToolExecutionResult::Ok());

  std::vector<ActionResult> results = future.Take();
  ASSERT_TRUE(hooks_.on_execute.is_null());
  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Test that the failure wins over a tool result reported after it.
TEST_F(ActorEngineFailCurrentToolTest, FailCurrentToolBeforeToolResult) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForInvoking(future.GetCallback()));

  engine_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);
  CompleteExecution(ToolExecutionResult::Ok());

  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Test that a tool result reported before the failure wins.
TEST_F(ActorEngineFailCurrentToolTest, ToolResultBeforeFailCurrentTool) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForInvoking(future.GetCallback()));

  CompleteExecution(ToolExecutionResult::Ok());
  engine_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);

  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(GetState(), ActorEngine::State::kCompleted);
}

// Test that a failure reported while the tool is being validated is dropped,
// since the tool has not acted yet.
TEST_F(ActorEngineFailCurrentToolTest, FailCurrentToolDuringValidationIgnored) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartAction(future.GetCallback()));
  ASSERT_EQ(GetState(), ActorEngine::State::kToolVerify);

  engine_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);
  CompleteValidation(ToolExecutionResult::Ok());
  ASSERT_TRUE(WaitForToolInvoking());
  EXPECT_EQ(GetState(), ActorEngine::State::kToolInvoke);
  CompleteExecution(ToolExecutionResult::Ok());

  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
}

// Test that a failure reported during validation does not replace the tool's
// own validation error.
TEST_F(ActorEngineFailCurrentToolTest,
       FailCurrentToolDuringValidationKeepsValidationError) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartAction(future.GetCallback()));

  engine_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);
  CompleteValidation(
      ToolExecutionResult(mojom::ActionResultCode::kArgumentsInvalid));

  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kArgumentsInvalid);
}

// Test that a failure posted for a cancelled tool does not leak into the
// result of the next tool.
TEST_F(ActorEngineFailCurrentToolTest, FailCurrentToolDoesNotLeakIntoNextTool) {
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForInvoking(base::DoNothing()));
  engine_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);
  engine_->CancelOngoingAndPendingActions(
      ActorEngine::EngineResult::kCancelled);

  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForInvoking(future.GetCallback()));
  CompleteExecution(ToolExecutionResult::Ok());

  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
}

// Tests that `FailActiveBatch()` is a no-op when no batch is active.
TEST_F(ActorEngineFailCurrentToolTest, FailActiveBatchWithoutBatchIsNoOp) {
  ASSERT_EQ(GetState(), ActorEngine::State::kInit);

  engine_->FailActiveBatch(mojom::ActionResultCode::kFrameWentAway);

  EXPECT_EQ(GetState(), ActorEngine::State::kInit);
}

// Tests that `FailActiveBatch()` completes the batch at once while the tool is
// still being validated.
TEST_F(ActorEngineFailCurrentToolTest, FailActiveBatchDuringValidation) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartAction(future.GetCallback()));

  engine_->FailActiveBatch(mojom::ActionResultCode::kFrameWentAway);

  ASSERT_TRUE(future.IsReady());
  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that `FailActiveBatch()` fails an executing tool without waiting for it
// to complete.
TEST_F(ActorEngineFailCurrentToolTest, FailActiveBatchMidExecution) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForInvoking(future.GetCallback()));

  engine_->FailActiveBatch(mojom::ActionResultCode::kFrameWentAway);
  EXPECT_FALSE(future.IsReady());

  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that when the executing tool reports its result before
// `FailActiveBatch()`, that result is kept and the next action of the batch
// fails instead of starting.
TEST_F(ActorEngineFailCurrentToolTest, FailActiveBatchAfterToolResult) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(
      StartActionAndWaitForInvoking(future.GetCallback(), /*action_count=*/2));

  CompleteExecution(ToolExecutionResult::Ok());
  engine_->FailActiveBatch(mojom::ActionResultCode::kFrameWentAway);

  // The second action awaits validation if the batch carries on.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return future.IsReady() || !hooks_.validate_callback.is_null();
  }));
  ASSERT_TRUE(future.IsReady());
  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 2U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[1].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that when the executing tool's result has reached `ToolController` (so
// it is `kReady`) but has not yet been delivered to `ActorEngine`,
// `FailActiveBatch()` keeps the completed result and fails the next action
// instead of cancelling the first or starting the second.
TEST_F(ActorEngineFailCurrentToolTest,
       FailActiveBatchAfterToolResultDeliveredToController) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(
      StartActionAndWaitForInvoking(future.GetCallback(), /*action_count=*/2));

  CompleteExecution(ToolExecutionResult::Ok());
  // First post delivers the tool result to `ToolController`, which transitions
  // to `kReady` and posts delivery to `ActorEngine`.
  RunAlreadyPostedTasks();
  ASSERT_EQ(GetToolController()->state(), ToolController::State::kReady);
  ASSERT_FALSE(future.IsReady());

  engine_->FailActiveBatch(mojom::ActionResultCode::kFrameWentAway);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return future.IsReady() || !hooks_.validate_callback.is_null();
  }));
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(hooks_.validate_callback.is_null());
  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 2U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[1].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that when a batch's sole tool's result has reached `ToolController` but
// has not yet been delivered to `ActorEngine`, `FailActiveBatch()` preserves
// the completed result instead of reporting the action as failed.
TEST_F(ActorEngineFailCurrentToolTest,
       FailActiveBatchAfterSoleToolResultDeliveredToController) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForInvoking(future.GetCallback()));

  CompleteExecution(ToolExecutionResult::Ok());
  // First post delivers the tool result to `ToolController`, leaving delivery
  // to `ActorEngine` queued.
  RunAlreadyPostedTasks();
  ASSERT_EQ(GetToolController()->state(), ToolController::State::kReady);
  ASSERT_FALSE(future.IsReady());

  engine_->FailActiveBatch(mojom::ActionResultCode::kFrameWentAway);

  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(GetState(), ActorEngine::State::kCompleted);
}

// Tests that when `ToolController` is `kReady` only because a validation
// failure is queued to `ActorEngine`, `FailActiveBatch()` cancels synchronously
// with the requested reason rather than waiting on it as a completed execution.
TEST_F(ActorEngineFailCurrentToolTest,
       FailActiveBatchDuringPostedValidationFailure) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartAction(future.GetCallback()));

  CompleteValidation(
      ToolExecutionResult(mojom::ActionResultCode::kArgumentsInvalid));
  // First post delivers the validation error to `ToolController`, which
  // transitions to `kReady` and posts delivery to `ActorEngine`.
  RunAlreadyPostedTasks();
  ASSERT_EQ(GetToolController()->state(), ToolController::State::kReady);
  ASSERT_FALSE(future.IsReady());

  engine_->FailActiveBatch(mojom::ActionResultCode::kFrameWentAway);

  ASSERT_TRUE(future.IsReady());
  std::vector<ActionResult> results = future.Take();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that a tool interrupt posted after the tool is failed is dropped once
// the tool completes.
TEST_F(ActorEngineFailCurrentToolTest, InterruptFromToolDroppedAfterFailure) {
  base::test::TestFuture<std::vector<ActionResult>> future;
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForInvoking(future.GetCallback()));
  ASSERT_EQ(task_->GetState(), ActorTaskState::kInit);

  engine_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);
  engine_->InterruptFromTool();

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(task_->GetState(), ActorTaskState::kInit);
}

// Tests that tool interrupts move an acting task to `kWaitingOnUser` and back
// only once the posted tasks run.
TEST_F(ActorEngineFailCurrentToolTest, ToolDelegateInterruptAndUninterrupt) {
  ASSERT_NO_FATAL_FAILURE(StartTaskActionAndWaitForExecuting());
  ToolDelegate& tool_delegate = task_->engine();

  tool_delegate.InterruptFromTool();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kActing);
  ASSERT_TRUE(base::test::RunUntil([this]() {
    return task_->GetState() == ActorTaskState::kWaitingOnUser;
  }));

  tool_delegate.UninterruptFromTool();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  EXPECT_TRUE(base::test::RunUntil(
      [this]() { return task_->GetState() == ActorTaskState::kActing; }));
}

// Tests that a tool interrupt posted before the engine is cancelled is dropped.
TEST_F(ActorEngineFailCurrentToolTest,
       ToolDelegateInterruptDroppedAfterCancel) {
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForInvoking(base::DoNothing()));
  ASSERT_EQ(task_->GetState(), ActorTaskState::kInit);

  engine_->InterruptFromTool();
  engine_->CancelOngoingAndPendingActions(
      ActorEngine::EngineResult::kCancelled);
  // Drain the sequence, since dropped work has no observable signal.
  FlushCurrentSequence();

  EXPECT_EQ(task_->GetState(), ActorTaskState::kInit);
}

// Tests that a tool uninterrupt posted before the engine is cancelled is
// dropped.
TEST_F(ActorEngineFailCurrentToolTest,
       ToolDelegateUninterruptDroppedAfterCancel) {
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForInvoking(base::DoNothing()));
  engine_->InterruptFromTool();
  ASSERT_TRUE(base::test::RunUntil([this]() {
    return task_->GetState() == ActorTaskState::kWaitingOnUser;
  }));

  engine_->UninterruptFromTool();
  engine_->CancelOngoingAndPendingActions(
      ActorEngine::EngineResult::kCancelled);
  // Drain the sequence, since dropped work has no observable signal.
  FlushCurrentSequence();

  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
}

// Tests that a tool interrupt and uninterrupt posted back-to-back run in order.
TEST_F(ActorEngineFailCurrentToolTest,
       ToolDelegateInterruptAndUninterruptRunInOrder) {
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForInvoking(base::DoNothing()));
  ASSERT_EQ(task_->GetState(), ActorTaskState::kInit);

  engine_->InterruptFromTool();
  engine_->UninterruptFromTool();

  // If run in reverse, the uninterrupt is ignored and the task never acts.
  EXPECT_TRUE(base::test::RunUntil(
      [this]() { return task_->GetState() == ActorTaskState::kActing; }));
}

// Tests that if a tool finishes while the owning task is in `kWaitingOnUser`,
// `FinishedToolInvoke` is deferred until the task exits `kWaitingOnUser`.
TEST_F(ActorEngineFailCurrentToolTest,
       ToolCompletionWhileWaitingOnUserIsDeferredUntilUninterrupted) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Acting", act_future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !hooks_.validate_callback.is_null(); }));
  CompleteValidation(ToolExecutionResult::Ok());
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !hooks_.execute_callback.is_null(); }));

  // Enter `kWaitingOnUser` via navigation confirmation request.
  base::test::TestFuture<UserConfirmationDialogDecision> confirm_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://example.com")),
      /*for_blocklisted_origin=*/true, confirm_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  // Complete the tool while the task is still waiting on the user.
  CompleteExecution(ToolExecutionResult::Ok());
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return HasTaskDeferredFinishToolInvoke(); }));
  EXPECT_FALSE(act_future.IsReady());

  // Once the user confirms, the deferred tool completion runs and finishes
  // `Act()`.
  [intervention_delegate runNavigationConfirmationCompletion:YES];
  EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser,
            confirm_future.Get());
  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
}

// Tests that a completed tool keeps its result across a reload and the next
// action fails without starting once the user confirms.
TEST_F(ActorEngineFailCurrentToolTest, FailActiveBatchKeepsDeferredToolResult) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  base::test::TestFuture<PerformActionsResult> act_future;
  base::test::TestFuture<UserConfirmationDialogDecision> confirm_future;
  ASSERT_NO_FATAL_FAILURE(
      StartBatchWithDeferredResult(delegate, act_future, confirm_future));

  task_->engine().FailActiveBatch(mojom::ActionResultCode::kFrameWentAway);
  EXPECT_FALSE(act_future.IsReady());
  [delegate runNavigationConfirmationCompletion:YES];
  EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser,
            confirm_future.Get());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return act_future.IsReady() || !hooks_.validate_callback.is_null();
  }));
  ASSERT_TRUE(act_future.IsReady());
  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(results.size(), 2u);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[1].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
}

// Tests that a reload between the user's denial and the posted tool
// completion does not replace the navigation error.
TEST_F(ActorEngineFailCurrentToolTest, FailActiveBatchKeepsNavigationDenial) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  base::test::TestFuture<PerformActionsResult> act_future;
  base::test::TestFuture<UserConfirmationDialogDecision> confirm_future;
  ASSERT_NO_FATAL_FAILURE(
      StartBatchWithDeferredResult(delegate, act_future, confirm_future));

  [delegate runNavigationConfirmationCompletion:NO];
  ASSERT_EQ(UserConfirmationDialogDecision::kDenied, confirm_future.Get());
  ASSERT_TRUE(HasTaskDeferredFinishToolInvoke());
  task_->engine().FailActiveBatch(mojom::ActionResultCode::kFrameWentAway);

  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Tests that if the task re-enters `kWaitingOnUser` before
// `FlushDeferredFinishToolInvoke` runs, the next action remains deferred until
// the second confirmation resolves.
TEST_F(ActorEngineFailCurrentToolTest,
       ToolCompletionDeferredAcrossReenteredWaitingOnUser) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Acting", act_future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !hooks_.validate_callback.is_null(); }));
  CompleteValidation(ToolExecutionResult::Ok());
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !hooks_.execute_callback.is_null(); }));

  // Enter `kWaitingOnUser` via the first navigation confirmation request.
  base::test::TestFuture<UserConfirmationDialogDecision> first_confirm_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://example.com")),
      /*for_blocklisted_origin=*/true, first_confirm_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  // Complete the first tool while the task is waiting on the user.
  CompleteExecution(ToolExecutionResult::Ok());
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return HasTaskDeferredFinishToolInvoke(); }));
  EXPECT_FALSE(act_future.IsReady());

  // Resolve the first confirmation, which transitions back to `kActing`,
  // delivers the decision, and posts `FlushDeferredFinishToolInvoke()`.
  [intervention_delegate runNavigationConfirmationCompletion:YES];
  EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser,
            first_confirm_future.Get());
  ASSERT_EQ(ActorTaskState::kActing, task_->GetState());
  ASSERT_TRUE(HasTaskDeferredFinishToolInvoke());

  // Re-enter `kWaitingOnUser` before `FlushDeferredFinishToolInvoke()` runs.
  base::test::TestFuture<UserConfirmationDialogDecision> second_confirm_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://other.example")),
      /*for_blocklisted_origin=*/true, second_confirm_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  // Allow the queued `FlushDeferredFinishToolInvoke()` task to run; it must
  // keep the completion (and therefore the next action) deferred.
  RunAlreadyPostedTasks();
  EXPECT_TRUE(HasTaskDeferredFinishToolInvoke());
  EXPECT_TRUE(hooks_.validate_callback.is_null());
  EXPECT_FALSE(act_future.IsReady());

  // Once the second confirmation resolves, the deferred completion runs and
  // starts the next action.
  [intervention_delegate runNavigationConfirmationCompletion:YES];
  EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser,
            second_confirm_future.Get());

  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !hooks_.validate_callback.is_null(); }));
  EXPECT_FALSE(HasTaskDeferredFinishToolInvoke());
  CompleteValidation(ToolExecutionResult::Ok());
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !hooks_.execute_callback.is_null(); }));
  CompleteExecution(ToolExecutionResult::Ok());

  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(2u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_TRUE(results[1].tool_result.IsOk());
}

class ActorEngineOriginGatingTest : public ActorEngineTest {
 public:
  ActorEngineOriginGatingTest() = default;
  explicit ActorEngineOriginGatingTest(
      base::test::TaskEnvironment::TimeSource time_source)
      : ActorEngineTest(time_source) {}

  void SetUp() override {
    ActorEngineTest::SetUp();
    web::test::OverrideJavaScriptFeatures(
        profile_.get(), {PageContextExtractorJavaScriptFeature::GetInstance()});
    checker_ = engine_->GetOriginGatingChecker();
    ASSERT_NE(checker_, nullptr);
  }

  void TearDown() override {
    // Clear raw_ptr before ActorEngineTest::TearDown() destroys engine_.
    checker_ = nullptr;
    // Destroy `test_browser_` before `ActorEngineTest::TearDown()` destroys
    // `profile_`.
    test_browser_.reset();
    // Reset the singleton to prevent safety list rules from leaking into
    // subsequent tests.
    actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                    "{}");
    ios::provider::test::ResetPageContextWrapperApiForTesting();
    stubbed_js_results_.clear();
    ActorEngineTest::TearDown();
  }

 protected:
  // Attaches a `FakeWebFramesManager` with a single main frame at `url` (and
  // optional `security_origin`, defaulting to `url`'s origin) to `web_state`
  // and returns the main frame pointer.
  web::FakeWebFrame* AttachFakeMainFrame(
      web::FakeWebState* web_state,
      const GURL& url,
      std::optional<url::Origin> security_origin = std::nullopt) {
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    std::unique_ptr<web::FakeWebFrame> main_frame =
        web::FakeWebFrame::CreateMainWebFrame(
            security_origin.value_or(url::Origin::Create(url)));
    main_frame->set_browser_state(profile_.get());
    main_frame->set_url(url);
    web::FakeWebFrame* main_frame_ptr = main_frame.get();
    frames_manager->AddWebFrame(std::move(main_frame));
    web_state->SetWebFramesManager(
        PageContextExtractorJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld(),
        std::move(frames_manager));
    return main_frame_ptr;
  }

  // Appends a child `FakeWebFrame` at `url` to `web_state`'s existing
  // `FakeWebFramesManager` and returns the child frame pointer.
  web::FakeWebFrame* AttachFakeChildFrame(web::FakeWebState* web_state,
                                          const GURL& url) {
    std::unique_ptr<web::FakeWebFrame> child_frame =
        web::FakeWebFrame::CreateChildWebFrame(url);
    child_frame->set_browser_state(profile_.get());
    child_frame->set_url(url);
    web::FakeWebFrame* child_frame_ptr = child_frame.get();
    static_cast<web::FakeWebFramesManager*>(
        web_state->GetWebFramesManager(
            PageContextExtractorJavaScriptFeature::GetInstance()
                ->GetSupportedContentWorld()))
        ->AddWebFrame(std::move(child_frame));
    return child_frame_ptr;
  }

  // Stubs `kCheckShouldDetachFunction` on `frame` to return `result`, keeping
  // the underlying `base::Value` alive until `TearDown()`.
  void StubCheckShouldDetachResult(web::FakeWebFrame* frame,
                                   base::DictValue result) {
    stubbed_js_results_.push_back(
        std::make_unique<base::Value>(std::move(result)));
    frame->AddJsResultForFunctionCall(stubbed_js_results_.back().get(),
                                      kCheckShouldDetachFunction);
  }

  // Convenience overload stubbing `kShouldDetachPageContextKey` to
  // `should_detach`.
  void StubCheckShouldDetachResult(web::FakeWebFrame* frame,
                                   bool should_detach) {
    StubCheckShouldDetachResult(
        frame,
        base::DictValue().Set(kShouldDetachPageContextKey, should_detach));
  }

  // Executes a single `ActivateTab` action on `tab_id` and returns its
  // `ToolExecutionResult`, or `std::nullopt` (recording a test failure) if an
  // unexpected number of results is returned.
  std::optional<ToolExecutionResult> PerformActivateTabAction(int tab_id) {
    optimization_guide::proto::Action activate_action;
    activate_action.mutable_activate_tab()->set_tab_id(tab_id);
    std::vector<std::unique_ptr<ActorToolRequest>> actions;
    actions.push_back(std::make_unique<ActorToolRequest>(activate_action));
    base::test::TestFuture<PerformActionsResult> future;
    task_->Act(std::move(actions), "Acting", future.GetCallback());
    std::vector<ActionResult> results = std::move(future.Take().action_results);
    EXPECT_EQ(1u, results.size());
    if (results.size() != 1u) {
      return std::nullopt;
    }
    return std::move(results[0].tool_result);
  }
  struct ControlledTab {
    int tab_id = 0;
    raw_ptr<web::FakeWebState> web_state = nullptr;
    raw_ptr<ResponseSimulatingNavigationManager> navigation_manager = nullptr;
  };

  // Lazily initializes `test_browser_` with URL loading agents, inserts an
  // active `FakeWebState` at `current_url` backed by
  // `ResponseSimulatingNavigationManager`, and registers it on `task_`.
  ControlledTab AddControlledTab(const GURL& current_url) {
    if (!test_browser_) {
      test_browser_ = std::make_unique<TestBrowser>(profile_.get());
      BrowserListFactory::GetForProfile(profile_.get())
          ->AddBrowser(test_browser_.get());
      UrlLoadingNotifierBrowserAgent::CreateForBrowser(test_browser_.get());
      UrlLoadingBrowserAgent::CreateForBrowser(test_browser_.get());
    }
    auto fake_web_state = std::make_unique<web::FakeWebState>();
    web::FakeWebState* web_state_ptr = fake_web_state.get();
    fake_web_state->SetBrowserState(profile_.get());
    auto navigation_manager =
        std::make_unique<ResponseSimulatingNavigationManager>(web_state_ptr);
    ResponseSimulatingNavigationManager* navigation_manager_ptr =
        navigation_manager.get();
    fake_web_state->SetNavigationManager(std::move(navigation_manager));
    fake_web_state->SetCurrentURL(current_url);
    int tab_id = fake_web_state->GetUniqueIdentifier().identifier();
    test_browser_->GetWebStateList()->InsertWebState(
        std::move(fake_web_state),
        WebStateList::InsertionParams::AtIndex(0).Activate());
    task_->AddControlledWebState(web_state_ptr);
    return {.tab_id = tab_id,
            .web_state = web_state_ptr,
            .navigation_manager = navigation_manager_ptr};
  }

  // Evaluates `event` on `checker` with `context` (which may be null) and
  // returns the resulting `GatingDecision`.
  origin_gating::GatingDecision ComputeDecision(
      origin_gating::OriginGatingChecker* checker,
      origin_gating::GateableEvent event,
      std::unique_ptr<origin_gating::GatingDecisionContext> context) {
    base::test::TestFuture<
        std::unique_ptr<origin_gating::GatingDecisionContext>,
        origin_gating::GatingDecision>
        future;
    checker->ComputeGatingDecision(std::move(context), std::move(event),
                                   future.GetCallback());
    return future.Get<1>();
  }

  // Evaluates `event` on `checker` using a default context matching `event`'s
  // type and returns the resulting `GatingDecision`.
  origin_gating::GatingDecision ComputeDecision(
      origin_gating::OriginGatingChecker* checker,
      origin_gating::GateableEvent event) {
    std::unique_ptr<origin_gating::GatingDecisionContext> context;
    if (event.is_navigation_response()) {
      context = std::make_unique<NavigationResponseGatingContext>(
          /*response_mime_type=*/std::nullopt);
    } else if (event.is_page_action()) {
      context =
          std::make_unique<PageActionGatingContext>(/*web_state=*/nullptr);
    } else {
      context = std::make_unique<origin_gating::GatingDecisionContext>();
    }
    return ComputeDecision(checker, std::move(event), std::move(context));
  }

  // Owns stubbed JS results referenced by raw pointer from `FakeWebFrame`;
  // must outlive `test_browser_` (cleared after `test_browser_.reset()` in
  // `TearDown()`).
  std::vector<std::unique_ptr<base::Value>> stubbed_js_results_;
  // Bound to `profile_`; must be destroyed before `profile_` (and reset in
  // `TearDown()` before `ActorEngineTest::TearDown()`).
  std::unique_ptr<TestBrowser> test_browser_;
  // Owned by `OriginGatingService` via `engine_`; declared after owning members
  // and cleared in `TearDown()` before `engine_` is destroyed.
  raw_ptr<origin_gating::OriginGatingChecker> checker_ = nullptr;
};

// Verify the checker is created and available.
TEST_F(ActorEngineOriginGatingTest, CheckerInitialized) {
  // Verify non-null in SetUp().
  EXPECT_NE(checker_, nullptr);
}

// Verify that each engine receives its own isolated OriginGatingChecker
// instance and registration ID.
TEST_F(ActorEngineOriginGatingTest, EnginesHaveIsolatedCheckers) {
  ActorEngine engine_2(&execution_updates_delegate_, task_.get());
  EXPECT_NE(engine_->GetOriginGatingCheckerId(),
            engine_2.GetOriginGatingCheckerId());
  EXPECT_NE(engine_->GetOriginGatingChecker(),
            engine_2.GetOriginGatingChecker());
}

// Verify that destroying an engine unregisters its checker from
// OriginGatingService.
TEST_F(ActorEngineOriginGatingTest,
       DestroyEngine_UnregistersOriginGatingChecker) {
  origin_gating::CheckerId checker_id = engine_->GetOriginGatingCheckerId();
  origin_gating::OriginGatingService* gating_service =
      origin_gating::OriginGatingServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(gating_service, nullptr);
  EXPECT_NE(gating_service->GetChecker(checker_id), nullptr);

  checker_ = nullptr;
  engine_.reset();
  EXPECT_EQ(gating_service->GetChecker(checker_id), nullptr);
}

// Verify that a blocked URL in the safety list triggers kBlocked.
TEST_F(ActorEngineOriginGatingTest, BlocksListedUrl) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://safe.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker_->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com"),
          .destination = GURL("https://malicious.com")}),
      future.GetCallback());

  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution, ActorCustomPredicate::kSafetyList);
}

// Verify that an unlisted URL on kNavigationRequest fails open (kAllowed).
TEST_F(ActorEngineOriginGatingTest, NavigationRequestFailsOpenForUnlistedUrl) {
  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker_->ComputeGatingDecision(
      std::make_unique<origin_gating::GatingDecisionContext>(),
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = GURL("https://random-source.com"),
          .destination = GURL("https://random-dest.com")}),
      future.GetCallback());

  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_TRUE(decision.is_allowed);
  EXPECT_EQ(decision.attribution, origin_gating::DecisionSource::kNoVerdict);
}

// Verify that an allowlisted URL in the safety list is allowed.
TEST_F(ActorEngineOriginGatingTest, AllowsListedUrl) {
  const std::string mock_rules_json = R"({
    "navigation_allowed":[
      {"from": "https://safe.com", "to": "https://trusted.com"}
    ]
  })";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker_->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com"),
          .destination = GURL("https://trusted.com")}),
      future.GetCallback());

  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_TRUE(decision.is_allowed);
  EXPECT_EQ(decision.attribution, ActorCustomPredicate::kSafetyList);
}

// Verify that kPageAction events are checked against the safety list.
TEST_F(ActorEngineOriginGatingTest, BlocksActionOnBlockedUrl) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://malicious.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker_->ComputeGatingDecision(
      std::make_unique<PageActionGatingContext>(/*web_state=*/nullptr),
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = GURL("https://malicious.com"),
          .tool = origin_gating::ClientTool(TestTool::kClick)}),
      future.GetCallback());

  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution, ActorCustomPredicate::kSafetyList);
}

// Verify that an empty source URL falls back to destination.
TEST_F(ActorEngineOriginGatingTest, HandlesEmptySourceUrl) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://malicious.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker_->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(), .destination = GURL("https://malicious.com")}),
      future.GetCallback());

  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution, ActorCustomPredicate::kSafetyList);
}

// Test that a NavigateAction executed through ActorEngine succeeds at request
// time (since kNavigationRequest fails open) and is aborted with
// kTriggeredNavigationBlocked when ShouldAllowResponse blocks the response.
TEST_F(ActorEngineOriginGatingTest, Act_NavigationBlockedByOriginGating) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://safe.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  ControlledTab tab = AddControlledTab(GURL("https://safe.com"));

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("https://malicious.com");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));

  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());
  const std::vector<ActionResult>& results = future.Get().action_results;

  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTriggeredNavigationBlocked,
            results[0].tool_result.code());
  ASSERT_TRUE(tab.navigation_manager->last_response_decision().has_value());
  EXPECT_TRUE(tab.navigation_manager->last_response_decision()
                  ->ShouldCancelNavigation());
}

// Tests that a `NavigateAction` redirecting to a cross-origin destination not
// pre-seeded in `OriginGatingCache` succeeds when allowed by the safety list.
TEST_F(ActorEngineOriginGatingTest, Act_NavigationAllowedByOriginGating) {
  const std::string mock_rules_json = R"json({
    "navigation_allowed": [
      {"from": "https://safe.com", "to": "https://trusted.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  ControlledTab tab = AddControlledTab(GURL("https://safe.com"));

  tab.navigation_manager->set_simulated_response_url(
      GURL("https://trusted.com"));

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("https://initial.com");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));

  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());
  const std::vector<ActionResult>& results = future.Get().action_results;

  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_TRUE(tab.navigation_manager->LoadURLWithParamsWasCalled());
  EXPECT_EQ(GURL("https://initial.com"),
            tab.navigation_manager->GetLastLoadURLWithParams()->url);
  ASSERT_TRUE(tab.navigation_manager->last_response_decision().has_value());
  EXPECT_TRUE(tab.navigation_manager->last_response_decision()
                  ->ShouldAllowNavigation());
}

// Test that an implicit navigation (e.g. link click / redirect) on a controlled
// WebState is cancelled by origin gating and does not terminate the ActorTask.
TEST_F(
    ActorEngineOriginGatingTest,
    ImplicitNavigation_BlockedByOriginGating_CancelsNavigationWithoutStoppingTask) {
  // Configure safety list rules.
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://safe.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  // Set up browser and WebState.
  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  fake_web_state->SetBrowserState(profile_.get());
  fake_web_state->SetCurrentURL(GURL("https://safe.com"));
  web::FakeWebState* web_state_ptr = fake_web_state.get();

  test_browser->GetWebStateList()->InsertWebState(
      std::move(fake_web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  // Register the WebState as controlled by the task.
  // This instantiates ActorWebStatePolicyDecider and attaches it to the
  // WebState.
  task_->AddControlledWebState(web_state_ptr);

  // Simulate an implicit main-frame navigation request (e.g. link click).
  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_LINK,
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/false,
      /*user_tapped_recently=*/false,
      /*source_frame_origin=*/std::nullopt);

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  web_state_ptr->ShouldAllowRequest(request, request_info,
                                    decision_future.GetCallback());

  // 1. Request phase fails open.
  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());

  // 2. Response phase cancels the navigation.
  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://malicious.com"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  const web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      response_future;
  web_state_ptr->ShouldAllowResponse(response, response_info,
                                     response_future.GetCallback());
  EXPECT_TRUE(response_future.Get().ShouldCancelNavigation());
  // Verify that the task was not stopped; it remains alive so Gemini can handle
  // the block.
  EXPECT_EQ(task_->GetState(), ActorTaskState::kInit);
}

// Tests that a `FORWARD_BACK` navigation (e.g. page-initiated `history.back()`
// restoring from WKWebView BFCache without firing `ShouldAllowResponse`) to a
// safety-list-blocked destination is cancelled at `ShouldAllowRequest` time.
TEST_F(ActorEngineOriginGatingTest,
       ForwardBackNavigation_BlockedBySafetyListAtRequestTime) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://safe.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  ControlledTab tab = AddControlledTab(GURL("https://safe.com"));

  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransitionFromInt(
          ui::PageTransition::PAGE_TRANSITION_LINK |
          ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK),
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/false,
      /*user_tapped_recently=*/false,
      /*source_frame_origin=*/std::nullopt);

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  tab.web_state->ShouldAllowRequest(request, request_info,
                                    decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
}

// Test that an implicit navigation (e.g. link click) to an allowed destination
// is permitted by origin gating and does not stop the ActorTask.
TEST_F(ActorEngineOriginGatingTest,
       ImplicitNavigation_AllowedByOriginGating_PermitsNavigation) {
  const std::string mock_rules_json = R"json({
    "navigation_allowed": [
      {"from": "https://safe.com", "to": "https://trusted.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  fake_web_state->SetBrowserState(profile_.get());
  fake_web_state->SetCurrentURL(GURL("https://safe.com"));
  web::FakeWebState* web_state_ptr = fake_web_state.get();

  test_browser->GetWebStateList()->InsertWebState(
      std::move(fake_web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  task_->AddControlledWebState(web_state_ptr);

  // 1. Request phase is allowed.
  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://trusted.com"]];
  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_LINK,
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/false,
      /*user_tapped_recently=*/false,
      /*source_frame_origin=*/std::nullopt);

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  web_state_ptr->ShouldAllowRequest(request, request_info,
                                    decision_future.GetCallback());

  // Verify that the navigation was allowed.
  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());

  // 2. Response phase is also allowed.
  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://trusted.com"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  const web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      response_future;
  web_state_ptr->ShouldAllowResponse(response, response_info,
                                     response_future.GetCallback());
  EXPECT_TRUE(response_future.Get().ShouldAllowNavigation());
  // Verify that the task was not stopped.
  EXPECT_EQ(task_->GetState(), ActorTaskState::kInit);
}

// Test that IsAcceptableNavigationDestination returns Ok when the
// OriginGatingChecker allows the navigation request.
TEST_F(ActorEngineOriginGatingTest, IsAcceptableNavigationDestination_Allowed) {
  base::test::TestFuture<ToolExecutionResult> future;
  engine_->IsAcceptableNavigationDestination(GURL("https://example.com"),
                                             future.GetCallback());
  EXPECT_TRUE(future.Get().IsOk());
}

// Test that IsAcceptableNavigationDestination returns
// kTriggeredNavigationBlocked when the OriginGatingChecker blocks the
// navigation request.
TEST_F(ActorEngineOriginGatingTest, IsAcceptableNavigationDestination_Blocked) {
  // Clear `checker_` before replacing `origin_gating_registration_` to avoid a
  // dangling raw_ptr.
  checker_ = nullptr;

  FakeOriginGatingCheckerDelegate blocking_delegate(/*is_allowed=*/false);
  origin_gating::OriginGatingService* gating_service =
      origin_gating::OriginGatingServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(gating_service, nullptr);
  SetOriginGatingRegistration(gating_service->CreateAndRegisterChecker(
      blocking_delegate.GetWeakPtr(),
      origin_gating::OriginGatingConfiguration(
          /*predicates=*/{},
          origin_gating::OriginGatingConfiguration::CacheScope::kOrigin)));

  base::test::TestFuture<ToolExecutionResult> future;
  engine_->IsAcceptableNavigationDestination(GURL("https://malicious.com"),
                                             future.GetCallback());
  ToolExecutionResult result = future.Get();
  ASSERT_FALSE(result.IsOk());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            result.code());
}

// Tests that `PageActionGatingContext` carries the target `WebState` through
// `ComputeGatingDecision`.
TEST_F(ActorEngineOriginGatingTest,
       PageActionGatingContext_CarriesTargetWebState) {
  web::FakeWebState fake_web_state;
  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker_->ComputeGatingDecision(
      std::make_unique<PageActionGatingContext>(fake_web_state.GetWeakPtr()),
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = GURL("https://safe.com"),
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      future.GetCallback());

  const std::unique_ptr<origin_gating::GatingDecisionContext>& context =
      future.Get<0>();
  ASSERT_NE(context, nullptr);
  const PageActionGatingContext* page_action_context =
      static_cast<const PageActionGatingContext*>(context.get());
  EXPECT_EQ(page_action_context->web_state.get(), &fake_web_state);
  EXPECT_TRUE(future.Get<1>().is_allowed);
}

// Tests that a tab-scoped non-navigation tool fails in `kPreExecutionChecks`
// with `kUrlBlocked` when the target tab's last committed URL is blocked by
// origin gating, without invoking the tool.
TEST_F(ActorEngineOriginGatingTest, Act_PageActionBlockedByOriginGating) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://malicious.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  fake_web_state->SetBrowserState(profile_.get());
  fake_web_state->SetCurrentURL(GURL("https://malicious.com"));
  int tab_id = fake_web_state->GetUniqueIdentifier().identifier();
  test_browser->GetWebStateList()->InsertWebState(
      std::move(fake_web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  optimization_guide::proto::Action action;
  action.mutable_activate_tab()->set_tab_id(tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());
  const std::vector<ActionResult>& results = future.Get();

  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(mojom::ActionResultCode::kUrlBlocked,
            results[0].tool_result.code());
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that a tab-scoped non-navigation tool passes `kPreExecutionChecks`
// and executes when the target tab's last committed URL is allowed by origin
// gating.
TEST_F(ActorEngineOriginGatingTest, Act_PageActionAllowedByOriginGating) {
  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  fake_web_state->SetBrowserState(profile_.get());
  fake_web_state->SetCurrentURL(GURL("https://safe.com"));
  int tab_id = fake_web_state->GetUniqueIdentifier().identifier();
  test_browser->GetWebStateList()->InsertWebState(
      std::move(fake_web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  optimization_guide::proto::Action action;
  action.mutable_activate_tab()->set_tab_id(tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());
  const std::vector<ActionResult>& results = future.Get();

  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(GetState(), ActorEngine::State::kCompleted);
}

// Tests that a tab-scoped non-navigation tool fails in `kPreExecutionChecks`
// with `kTabWentAway` when the target `tab_id` cannot be resolved.
TEST_F(ActorEngineOriginGatingTest, Act_PageActionMissingTabFails) {
  optimization_guide::proto::Action action;
  action.mutable_click()->set_tab_id(9999);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());
  const std::vector<ActionResult>& results = future.Get();

  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(mojom::ActionResultCode::kTabWentAway,
            results[0].tool_result.code());
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that `OriginGatingChecker` blocks a URL rejected by the task's
// enterprise policy checker with `DecisionSource::kEnterprisePolicy`.
TEST_F(ActorEngineOriginGatingTest, BlocksUrlBlockedByEnterprisePolicy) {
  FakeEnterprisePolicyChecker policy_checker;
  policy_checker.SetDefaultUrlBlockReason(
      EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);

  std::unique_ptr<ActorTask> task =
      CreateTask(ActorTaskId(2), "Policy Task", policy_checker.GetWeakPtr());
  origin_gating::OriginGatingChecker* checker =
      task->engine().GetOriginGatingChecker();
  ASSERT_NE(checker, nullptr);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com"),
          .destination = GURL("https://blocked.example.com")}),
      future.GetCallback());

  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution,
            origin_gating::DecisionSource::kEnterprisePolicy);
}

// Tests that `DecisionSource::kEnterprisePolicy` runs before `kSafetyList` so
// an enterprise allowlisted URL overrides a safety list block.
TEST_F(ActorEngineOriginGatingTest,
       EnterprisePolicyAllowlistOverridesSafetyListBlock) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://safe.com", "to": "https://internal.example.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  FakeEnterprisePolicyChecker policy_checker;
  policy_checker.SetDefaultUrlBlockReason(
      EnterprisePolicyUrlBlockReason::kExplicitlyAllowed);

  std::unique_ptr<ActorTask> task =
      CreateTask(ActorTaskId(2), "Policy Task", policy_checker.GetWeakPtr());
  origin_gating::OriginGatingChecker* checker =
      task->engine().GetOriginGatingChecker();
  ASSERT_NE(checker, nullptr);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com"),
          .destination = GURL("https://internal.example.com")}),
      future.GetCallback());

  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_TRUE(decision.is_allowed);
  EXPECT_EQ(decision.attribution,
            origin_gating::DecisionSource::kEnterprisePolicy);
}

// Tests that same-origin navigation responses are allowed by
// `DecisionSource::kAllowSameOrigin`.
TEST_F(ActorEngineOriginGatingTest, SameOriginAllowed) {
  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker_->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com/page1"),
          .destination = GURL("https://safe.com/page2")}),
      future.GetCallback());
  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_TRUE(decision.is_allowed);
  EXPECT_EQ(decision.attribution,
            origin_gating::DecisionSource::kAllowSameOrigin);
}

// Tests that uncached cross-origin navigation responses fail closed in
// `OnNoVerdict`.
TEST_F(ActorEngineOriginGatingTest, UncachedCrossOriginBlocked) {
  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker_->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com/page1"),
          .destination = GURL("https://uncached.com/page")}),
      future.GetCallback());
  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution, origin_gating::DecisionSource::kNoVerdict);
}

// Tests that an allowed `kPageAction` seeds `OriginGatingCache` so subsequent
// cross-origin navigation responses back to that origin are allowed.
TEST_F(ActorEngineOriginGatingTest,
       PageActionSeedsCacheForCrossOriginNavigationResponse) {
  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      page_action_future;
  checker_->ComputeGatingDecision(
      std::make_unique<PageActionGatingContext>(/*web_state=*/nullptr),
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = GURL("https://visited.com/start"),
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      page_action_future.GetCallback());
  ASSERT_TRUE(page_action_future.Get<1>().is_allowed);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      nav_future;
  checker_->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://other.com"),
          .destination = GURL("https://visited.com/next")}),
      nav_future.GetCallback());
  const origin_gating::GatingDecision& decision = nav_future.Get<1>();
  EXPECT_TRUE(decision.is_allowed);
  EXPECT_EQ(decision.attribution,
            origin_gating::DecisionSource::kCacheWithoutUserConfirmation);
}

// Tests that `ActorEngine::Act` pre-approves `NavigateAction` target origins in
// `OriginGatingCache` even when the destination is not on the static safety
// allowlist.
TEST_F(ActorEngineOriginGatingTest,
       Act_NavigateActionPreApprovesCrossOriginDestination) {
  ControlledTab tab = AddControlledTab(GURL("https://safe.com"));

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("https://new-destination.com/welcome");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());
  const std::vector<ActionResult>& results = future.Get().action_results;

  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  ASSERT_TRUE(tab.navigation_manager->last_response_decision().has_value());
  EXPECT_TRUE(tab.navigation_manager->last_response_decision()
                  ->ShouldAllowNavigation());
}

// Tests that when a `NavigateAction` redirects to a different cross-origin URL
// that was never granted, `ShouldAllowResponse` cancels the navigation and
// fails the action with `kTriggeredNavigationBlocked`.
TEST_F(ActorEngineOriginGatingTest,
       Act_NavigateActionBlocksCrossOriginRedirectToUngrantedOrigin) {
  ControlledTab tab = AddControlledTab(GURL("https://safe.com"));
  tab.navigation_manager->set_simulated_response_url(
      GURL("https://untrusted-redirect.com/landing"));

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("https://new-destination.com/welcome");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());
  const std::vector<ActionResult>& results = future.Get().action_results;

  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTriggeredNavigationBlocked,
            results[0].tool_result.code());
  ASSERT_TRUE(tab.navigation_manager->last_response_decision().has_value());
  EXPECT_TRUE(tab.navigation_manager->last_response_decision()
                  ->ShouldCancelNavigation());
}

// Tests that `AddWritableMainframeOrigins` grants cross-origin navigation
// responses via `DecisionSource::kCacheWithoutUserConfirmation`.
TEST_F(ActorEngineOriginGatingTest,
       AddWritableMainframeOrigins_AllowsCrossOriginNavigationResponse) {
  engine_->AddWritableMainframeOrigins(
      {url::Origin::Create(GURL("https://granted.com"))});

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker_->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com"),
          .destination = GURL("https://granted.com/checkout")}),
      future.GetCallback());

  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_TRUE(decision.is_allowed);
  EXPECT_EQ(decision.attribution,
            origin_gating::DecisionSource::kCacheWithoutUserConfirmation);
}

// Tests that when the navigation confirmation callback approves an ungranted
// cross-origin redirect, the navigation succeeds and the approved origin is
// cached in `OriginGatingCache` so subsequent navigations to that origin do not
// re-query the callback.
TEST_F(ActorEngineOriginGatingTest,
       Act_NavigationConfirmationApprovedCachesOrigin) {
  int confirmation_call_count = 0;
  task_->SetNavigationConfirmationCallback(base::BindLambdaForTesting(
      [&](const url::Origin& origin,
          NavigationConfirmationDecisionCallback callback) {
        ++confirmation_call_count;
        EXPECT_EQ(origin,
                  url::Origin::Create(GURL("https://critic-approved.com")));
        std::move(callback).Run(/*permission_granted=*/true);
      }));

  ControlledTab tab = AddControlledTab(GURL("https://safe.com"));
  tab.navigation_manager->set_simulated_response_url(
      GURL("https://critic-approved.com/landing"));

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("https://new-destination.com/welcome");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());
  const std::vector<ActionResult>& results = future.Get().action_results;

  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(1, confirmation_call_count);

  origin_gating::OriginGatingChecker* task_checker =
      task_->engine().GetOriginGatingChecker();
  ASSERT_NE(task_checker, nullptr);

  // A subsequent navigation response to the same origin should be resolved by
  // `kCacheWithoutUserConfirmation` without invoking the callback again.
  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      cached_future;
  task_checker->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com"),
          .destination = GURL("https://critic-approved.com/checkout")}),
      cached_future.GetCallback());

  const origin_gating::GatingDecision& cached_decision = cached_future.Get<1>();
  EXPECT_TRUE(cached_decision.is_allowed);
  EXPECT_EQ(cached_decision.attribution,
            origin_gating::DecisionSource::kCacheWithoutUserConfirmation);
  EXPECT_EQ(1, confirmation_call_count);
}

// Tests that origins pre-approved via `AddWritableMainframeOrigins` resolve via
// `kCacheWithoutUserConfirmation` without invoking the navigation confirmation
// callback.
TEST_F(ActorEngineOriginGatingTest,
       AddWritableMainframeOrigins_SkipsNavigationConfirmationCallback) {
  task_->SetNavigationConfirmationCallback(base::BindLambdaForTesting(
      [](const url::Origin& origin,
         NavigationConfirmationDecisionCallback callback) { FAIL(); }));

  engine_->AddWritableMainframeOrigins(
      {url::Origin::Create(GURL("https://granted.com"))});

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;

  checker_->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com"),
          .destination = GURL("https://granted.com/checkout")}),
      future.GetCallback());

  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_TRUE(decision.is_allowed);
  EXPECT_EQ(decision.attribution,
            origin_gating::DecisionSource::kCacheWithoutUserConfirmation);
}

// Tests that when `kActorOriginGatingPromptUserForNavigationToNewOriginsParam`
// is enabled and the user confirms the prompt, the navigation succeeds and
// caches the origin under `DecisionSource::kCacheWithUserConfirmation`.
TEST_F(ActorEngineOriginGatingTest,
       Act_UserConfirmationApprovedCachesOriginWithUserConfirmation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kActorOriginGating,
      {{kActorOriginGatingPromptUserForNavigationToNewOriginsParam, "true"}});

  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  intervention_delegate.autoConfirmInterventions = YES;
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL("https://safe.com"));
  tab.navigation_manager->set_simulated_response_url(
      GURL("https://user-approved.com/landing"));

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("https://new-destination.com/welcome");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());
  const std::vector<ActionResult>& results = future.Get().action_results;

  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);

  origin_gating::OriginGatingChecker* task_checker =
      task_->engine().GetOriginGatingChecker();
  ASSERT_NE(task_checker, nullptr);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      cached_future;
  task_checker->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com"),
          .destination = GURL("https://user-approved.com/checkout")}),
      cached_future.GetCallback());

  const origin_gating::GatingDecision& cached_decision = cached_future.Get<1>();
  EXPECT_TRUE(cached_decision.is_allowed);
  EXPECT_EQ(cached_decision.attribution,
            origin_gating::DecisionSource::kCacheWithUserConfirmation);
}

// Tests that when `kActorOriginGatingPromptUserForNavigationToNewOriginsParam`
// is enabled and the user declines the prompt, the navigation is cancelled, the
// action fails with `kTriggeredNavigationBlocked`, and the origin is not
// cached.
TEST_F(ActorEngineOriginGatingTest,
       Act_UserConfirmationDeclinedCancelsNavigationAndDoesNotCacheOrigin) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kActorOriginGating,
      {{kActorOriginGatingPromptUserForNavigationToNewOriginsParam, "true"}});

  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL("https://safe.com"));
  tab.navigation_manager->set_simulated_response_url(
      GURL("https://user-declined.com/landing"));

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("https://new-destination.com/welcome");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([intervention_delegate]() {
    return intervention_delegate.hasPendingNavigationConfirmation;
  }));
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
  EXPECT_FALSE(future.IsReady());

  [intervention_delegate runNavigationConfirmationCompletion:NO];

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            results[0].tool_result.code());
  ASSERT_TRUE(tab.navigation_manager->last_response_decision().has_value());
  EXPECT_TRUE(tab.navigation_manager->last_response_decision()
                  ->ShouldCancelNavigation());

  origin_gating::OriginGatingChecker* task_checker =
      task_->engine().GetOriginGatingChecker();
  ASSERT_NE(task_checker, nullptr);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      uncached_future;
  task_checker->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com"),
          .destination = GURL("https://user-declined.com/checkout")}),
      uncached_future.GetCallback());

  const origin_gating::GatingDecision& decision = uncached_future.Get<1>();
  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution, origin_gating::DecisionSource::kNoVerdict);
}

// Tests that navigating to a sensitive site still prompts the user for
// confirmation even when `GrantAssociatedOrigins` pre-caches the destination
// origin as unconfirmed, and caches it under `kCacheWithUserConfirmation` once
// approved.
TEST_F(ActorEngineOriginGatingTest,
       Act_SensitiveNavigateAction_PromptsUserDespiteAssociatedOriginGrant) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kActorSensitiveSites, "https://sensitive.com");

  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  intervention_delegate.autoConfirmInterventions = YES;
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL("https://safe.com"));
  tab.navigation_manager->set_simulated_response_url(
      GURL("https://sensitive.com/login"));

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("https://sensitive.com/login");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());
  const std::vector<ActionResult>& results = future.Get().action_results;

  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);

  origin_gating::OriginGatingChecker* task_checker =
      task_->engine().GetOriginGatingChecker();
  ASSERT_NE(task_checker, nullptr);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      cached_future;
  task_checker->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com"),
          .destination = GURL("https://sensitive.com/account")}),
      cached_future.GetCallback());

  const origin_gating::GatingDecision& cached_decision = cached_future.Get<1>();
  EXPECT_TRUE(cached_decision.is_allowed);
  EXPECT_EQ(cached_decision.attribution,
            origin_gating::DecisionSource::kCacheWithUserConfirmation);
}

// Tests that a page action on a sensitive tab prompts the user and fails with
// `kUrlBlocked` when the user declines.
TEST_F(ActorEngineOriginGatingTest,
       Act_SensitivePageAction_DeclinedFailsWithUrlBlocked) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kActorSensitiveSites, "https://sensitive.com");

  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  intervention_delegate.autoConfirmInterventions = NO;
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL("https://sensitive.com/account"));

  optimization_guide::proto::Action action;
  action.mutable_activate_tab()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Acting", future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([intervention_delegate]() {
    return intervention_delegate.hasPendingNavigationConfirmation;
  }));
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);
  [intervention_delegate runNavigationConfirmationCompletion:NO];

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(mojom::ActionResultCode::kUrlBlocked,
            results[0].tool_result.code());
}

// Tests that `about:blank` is allowed for navigation requests and page actions
// via `DecisionSource::kAllowAboutBlank` before scheme checks run.
TEST_F(ActorEngineOriginGatingTest,
       AboutBlankAllowedForRequestsAndPageActions) {
  const origin_gating::GatingDecision request_decision = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = GURL(kSourceUrl), .destination = GURL("about:blank")}));
  EXPECT_TRUE(request_decision.is_allowed);
  EXPECT_EQ(request_decision.attribution,
            origin_gating::DecisionSource::kAllowAboutBlank);

  const origin_gating::GatingDecision action_decision = ComputeDecision(
      checker_, origin_gating::GateableEvent(origin_gating::PageActionEvent{
                    .destination = GURL("about:blank"),
                    .tool = origin_gating::ClientTool(ToolType::kClick)}));
  EXPECT_TRUE(action_decision.is_allowed);
  EXPECT_EQ(action_decision.attribution,
            origin_gating::DecisionSource::kAllowAboutBlank);
}

// Tests that HTTP navigation requests fail open (to allow HTTPS upgrades) while
// non-HTTP(S) schemes are blocked by `DecisionSource::kRequireHttpsOrHttp`.
TEST_F(ActorEngineOriginGatingTest, NavigationRequestRequiresHttpsOrHttp) {
  const origin_gating::GatingDecision http_decision = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = GURL(kSourceUrl),
          .destination = GURL("http://example.com/page")}));
  EXPECT_TRUE(http_decision.is_allowed);
  EXPECT_EQ(http_decision.attribution,
            origin_gating::DecisionSource::kNoVerdict);

  for (const std::string_view blocked_url :
       {"file:///etc/passwd", "chrome://settings", "javascript:alert(1)"}) {
    SCOPED_TRACE(blocked_url);
    const origin_gating::GatingDecision decision = ComputeDecision(
        checker_,
        origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
            .source = GURL(kSourceUrl), .destination = GURL(blocked_url)}));
    EXPECT_FALSE(decision.is_allowed);
    EXPECT_EQ(decision.attribution,
              origin_gating::DecisionSource::kRequireHttpsOrHttp);
  }

  base::test::TestFuture<ToolExecutionResult> future;
  engine_->IsAcceptableNavigationDestination(GURL("file:///etc/passwd"),
                                             future.GetCallback());
  ToolExecutionResult result = future.Get();
  EXPECT_FALSE(result.IsOk());
  EXPECT_EQ(result.code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Tests that page actions on non-localhost HTTP URLs are blocked by
// `DecisionSource::kRequireHttpsOrLocalhost` and fail `Act()` with
// `kUrlBlocked`.
TEST_F(ActorEngineOriginGatingTest, PageActionRequiresHttpsOrLocalhost) {
  const origin_gating::GatingDecision decision = ComputeDecision(
      checker_, origin_gating::GateableEvent(origin_gating::PageActionEvent{
                    .destination = GURL("http://example.com/page"),
                    .tool = origin_gating::ClientTool(ToolType::kClick)}));
  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution,
            origin_gating::DecisionSource::kRequireHttpsOrLocalhost);

  ControlledTab tab = AddControlledTab(GURL("http://example.com/page"));
  optimization_guide::proto::Action action;
  action.mutable_activate_tab()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Acting", future.GetCallback());

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kUrlBlocked);
}

// Tests that non-localhost IP address destinations are blocked for both
// navigation requests and page actions by
// `DecisionSource::kForbidNonLocalhostIpAddress`.
TEST_F(ActorEngineOriginGatingTest, ForbidsNonLocalhostIpAddress) {
  for (const std::string_view ip_url :
       {"https://1.2.3.4/page", "https://[2001:db8::1]/page"}) {
    SCOPED_TRACE(ip_url);

    const origin_gating::GatingDecision request_decision = ComputeDecision(
        checker_,
        origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
            .source = GURL(kSourceUrl), .destination = GURL(ip_url)}));
    EXPECT_FALSE(request_decision.is_allowed);
    EXPECT_EQ(request_decision.attribution,
              origin_gating::DecisionSource::kForbidNonLocalhostIpAddress);

    const origin_gating::GatingDecision action_decision = ComputeDecision(
        checker_, origin_gating::GateableEvent(origin_gating::PageActionEvent{
                      .destination = GURL(ip_url),
                      .tool = origin_gating::ClientTool(ToolType::kClick)}));
    EXPECT_FALSE(action_decision.is_allowed);
    EXPECT_EQ(action_decision.attribution,
              origin_gating::DecisionSource::kForbidNonLocalhostIpAddress);
  }
}

// Tests that localhost navigation requests are allowed via
// `DecisionSource::kAllowHttpLocalhost`.
TEST_F(ActorEngineOriginGatingTest, LocalhostNavigationRequestAllowed) {
  for (const std::string_view localhost_url :
       {"http://localhost:8080/page", "http://127.0.0.1:8080/page",
        "http://[::1]:8080/page", "http://foo.localhost:8080/page"}) {
    SCOPED_TRACE(localhost_url);
    const origin_gating::GatingDecision decision = ComputeDecision(
        checker_,
        origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
            .source = GURL(kSourceUrl), .destination = GURL(localhost_url)}));
    EXPECT_TRUE(decision.is_allowed);
    EXPECT_EQ(decision.attribution,
              origin_gating::DecisionSource::kAllowHttpLocalhost);
  }
}

// Tests that a page action on localhost prompts the user and fails with
// `kUrlBlocked` when declined.
TEST_F(ActorEngineOriginGatingTest,
       Act_LocalhostPageAction_DeclinedFailsWithUrlBlocked) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  intervention_delegate.autoConfirmInterventions = NO;
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL("http://localhost:8080/page"));

  optimization_guide::proto::Action action;
  action.mutable_activate_tab()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Acting", future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([intervention_delegate]() {
    return intervention_delegate.hasPendingNavigationConfirmation;
  }));
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);
  [intervention_delegate runNavigationConfirmationCompletion:NO];

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kUrlBlocked);
}

// Tests that a page action fails with `kCrossOriginNavigation` if the tab
// navigates to a different origin while the async pre-execution gating check
// is in flight, even when the user approves the prompt.
TEST_F(ActorEngineOriginGatingTest,
       Act_PageAction_CrossOriginNavigationDuringAsyncGatingFails) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  intervention_delegate.autoConfirmInterventions = NO;
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL("http://localhost:8080/page"));

  optimization_guide::proto::Action action;
  action.mutable_activate_tab()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Acting", future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([intervention_delegate]() {
    return intervention_delegate.hasPendingNavigationConfirmation;
  }));

  // Navigate to a different origin before the gating decision returns.
  tab.web_state->SetCurrentURL(GURL("https://other.com/page"));
  [intervention_delegate runNavigationConfirmationCompletion:YES];

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kCrossOriginNavigation);
}

// Tests that a page action still succeeds if the tab navigates to a different
// path on the same origin while the async pre-execution gating check is in
// flight.
TEST_F(ActorEngineOriginGatingTest,
       Act_PageAction_SameOriginNavigationDuringAsyncGatingSucceeds) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  intervention_delegate.autoConfirmInterventions = NO;
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL("http://localhost:8080/page"));

  optimization_guide::proto::Action action;
  action.mutable_activate_tab()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Acting", future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([intervention_delegate]() {
    return intervention_delegate.hasPendingNavigationConfirmation;
  }));

  tab.web_state->SetCurrentURL(GURL("http://localhost:8080/other"));
  [intervention_delegate runNavigationConfirmationCompletion:YES];

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
}

// Tests that a page action fails with `kCrossOriginNavigation` if the tab
// navigates from a non-blank origin to `about:blank` while the async
// pre-execution gating check is in flight.
TEST_F(ActorEngineOriginGatingTest,
       Act_PageAction_NavigationToAboutBlankDuringAsyncGatingFails) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  intervention_delegate.autoConfirmInterventions = NO;
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL("http://localhost:8080/page"));

  optimization_guide::proto::Action action;
  action.mutable_activate_tab()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Acting", future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([intervention_delegate]() {
    return intervention_delegate.hasPendingNavigationConfirmation;
  }));

  tab.web_state->SetCurrentURL(GURL("about:blank"));
  [intervention_delegate runNavigationConfirmationCompletion:YES];

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kCrossOriginNavigation);
}

// Tests that a page action on `about:blank` succeeds despite `about:blank`
// having an opaque origin.
TEST_F(ActorEngineOriginGatingTest, Act_PageAction_AboutBlankSucceeds) {
  ControlledTab tab = AddControlledTab(GURL("about:blank"));

  optimization_guide::proto::Action action;
  action.mutable_activate_tab()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Acting", future.GetCallback());

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
}

// Tests that approving a localhost page action prompt succeeds and caches the
// origin under `DecisionSource::kCacheWithUserConfirmation`.
TEST_F(ActorEngineOriginGatingTest,
       Act_LocalhostPageAction_ApprovedCachesOriginWithUserConfirmation) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  intervention_delegate.autoConfirmInterventions = YES;
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL("http://localhost:8080/page"));

  optimization_guide::proto::Action action;
  action.mutable_activate_tab()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Acting", future.GetCallback());

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);

  origin_gating::OriginGatingChecker* task_checker =
      task_->engine().GetOriginGatingChecker();
  ASSERT_NE(task_checker, nullptr);

  const origin_gating::GatingDecision cached_decision = ComputeDecision(
      task_checker, origin_gating::GateableEvent(origin_gating::PageActionEvent{
                        .destination = GURL("http://localhost:8080/other"),
                        .tool = origin_gating::ClientTool(ToolType::kClick)}));
  EXPECT_TRUE(cached_decision.is_allowed);
  EXPECT_EQ(cached_decision.attribution,
            origin_gating::DecisionSource::kCacheWithUserConfirmation);
}

// Tests that navigating to localhost still prompts the user despite
// `GrantAssociatedOrigins()`, and caches under `kCacheWithUserConfirmation`
// when approved.
TEST_F(ActorEngineOriginGatingTest,
       Act_LocalhostNavigateAction_ApprovedCachesOriginWithUserConfirmation) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  intervention_delegate.autoConfirmInterventions = YES;
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL(kSourceUrl));
  tab.navigation_manager->set_simulated_response_url(
      GURL("http://localhost:8080/page"));

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("http://localhost:8080/page");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);

  origin_gating::OriginGatingChecker* task_checker =
      task_->engine().GetOriginGatingChecker();
  ASSERT_NE(task_checker, nullptr);

  const origin_gating::GatingDecision cached_decision = ComputeDecision(
      task_checker,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSourceUrl),
          .destination = GURL("http://localhost:8080/other")}));
  EXPECT_TRUE(cached_decision.is_allowed);
  EXPECT_EQ(cached_decision.attribution,
            origin_gating::DecisionSource::kCacheWithUserConfirmation);
}

// Tests that declining the user prompt for a localhost navigation cancels the
// navigation and fails with `kTriggeredNavigationBlocked`.
TEST_F(
    ActorEngineOriginGatingTest,
    Act_LocalhostNavigateAction_DeclinedFailsWithTriggeredNavigationBlocked) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  intervention_delegate.autoConfirmInterventions = NO;
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL(kSourceUrl));
  tab.navigation_manager->set_simulated_response_url(
      GURL("http://localhost:8080/page"));

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("http://localhost:8080/page");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([intervention_delegate]() {
    return intervention_delegate.hasPendingNavigationConfirmation;
  }));
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);
  [intervention_delegate runNavigationConfirmationCompletion:NO];

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
  ASSERT_TRUE(tab.navigation_manager->last_response_decision().has_value());
  EXPECT_TRUE(tab.navigation_manager->last_response_decision()
                  ->ShouldCancelNavigation());
}

// Tests that disabling Safe Browsing blocks navigation requests and page
// actions via `ActorCustomPredicate::kSafeBrowsing`, and re-enabling it
// dynamically allows subsequent checks.
TEST_F(ActorEngineOriginGatingTest,
       SafeBrowsingDisabledBlocksRequestsAndPageActions) {
  profile_->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnabled, false);
  const GURL target_url("https://example.com/page");

  const origin_gating::GatingDecision request_decision = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = GURL(kSourceUrl), .destination = target_url}));
  EXPECT_FALSE(request_decision.is_allowed);
  EXPECT_EQ(request_decision.attribution, ActorCustomPredicate::kSafeBrowsing);

  const origin_gating::GatingDecision action_decision = ComputeDecision(
      checker_, origin_gating::GateableEvent(origin_gating::PageActionEvent{
                    .destination = target_url,
                    .tool = origin_gating::ClientTool(ToolType::kClick)}));
  EXPECT_FALSE(action_decision.is_allowed);
  EXPECT_EQ(action_decision.attribution, ActorCustomPredicate::kSafeBrowsing);

  base::test::TestFuture<ToolExecutionResult> nav_future;
  engine_->IsAcceptableNavigationDestination(target_url,
                                             nav_future.GetCallback());
  ToolExecutionResult nav_result = nav_future.Get();
  EXPECT_FALSE(nav_result.IsOk());
  EXPECT_EQ(nav_result.code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);

  ControlledTab tab = AddControlledTab(target_url);
  optimization_guide::proto::Action action;
  action.mutable_activate_tab()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Acting", act_future.GetCallback());

  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kUrlBlocked);

  // Re-enabling Safe Browsing should take effect immediately on live prefs.
  profile_->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnabled, true);
  const origin_gating::GatingDecision reenabled_decision = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = GURL(kSourceUrl), .destination = target_url}));
  EXPECT_TRUE(reenabled_decision.is_allowed);
  EXPECT_EQ(reenabled_decision.attribution,
            origin_gating::DecisionSource::kNoVerdict);
}

// Tests that disabling Safe Browsing still respects earlier allow rules
// (`kAllowAboutBlank` and `kAllowHttpLocalhost`), while blocking page actions
// on localhost.
TEST_F(ActorEngineOriginGatingTest,
       SafeBrowsingDisabledPreservesEarlierAllowRules) {
  profile_->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnabled, false);

  const origin_gating::GatingDecision about_blank_request = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = GURL(kSourceUrl), .destination = GURL("about:blank")}));
  EXPECT_TRUE(about_blank_request.is_allowed);
  EXPECT_EQ(about_blank_request.attribution,
            origin_gating::DecisionSource::kAllowAboutBlank);

  const origin_gating::GatingDecision about_blank_action = ComputeDecision(
      checker_, origin_gating::GateableEvent(origin_gating::PageActionEvent{
                    .destination = GURL("about:blank"),
                    .tool = origin_gating::ClientTool(ToolType::kClick)}));
  EXPECT_TRUE(about_blank_action.is_allowed);
  EXPECT_EQ(about_blank_action.attribution,
            origin_gating::DecisionSource::kAllowAboutBlank);

  const origin_gating::GatingDecision localhost_request = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = GURL(kSourceUrl),
          .destination = GURL("http://localhost:8080/page")}));
  EXPECT_TRUE(localhost_request.is_allowed);
  EXPECT_EQ(localhost_request.attribution,
            origin_gating::DecisionSource::kAllowHttpLocalhost);

  const origin_gating::GatingDecision localhost_action = ComputeDecision(
      checker_, origin_gating::GateableEvent(origin_gating::PageActionEvent{
                    .destination = GURL("http://localhost:8080/page"),
                    .tool = origin_gating::ClientTool(ToolType::kClick)}));
  EXPECT_FALSE(localhost_action.is_allowed);
  EXPECT_EQ(localhost_action.attribution, ActorCustomPredicate::kSafeBrowsing);
}

struct DangerousMimeTestCase {
  const char* name;
  std::optional<std::string_view> mime_type;
  bool expected_allowed;
};

class ActorEngineDangerousMimeTypeTest
    : public ActorEngineOriginGatingTest,
      public testing::WithParamInterface<DangerousMimeTestCase> {};

// Tests that `BlockDangerousMimeType` blocks JSON, XML, JavaScript, and
// CSV/TSV navigation responses while allowing safe or unparseable MIME types.
TEST_P(ActorEngineDangerousMimeTypeTest, EvaluatesMimeType) {
  const DangerousMimeTestCase& test_case = GetParam();
  std::optional<std::string> mime_type =
      test_case.mime_type.has_value()
          ? std::make_optional<std::string>(*test_case.mime_type)
          : std::nullopt;

  const origin_gating::GatingDecision decision = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSourceUrl),
          .destination = GURL("https://safe.com/api")}),
      std::make_unique<NavigationResponseGatingContext>(std::move(mime_type)));

  EXPECT_EQ(decision.is_allowed, test_case.expected_allowed);
  if (test_case.expected_allowed) {
    EXPECT_EQ(decision.attribution,
              origin_gating::DecisionSource::kAllowSameOrigin);
  } else {
    EXPECT_EQ(decision.attribution, ActorCustomPredicate::kDangerousMimeType);
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ActorEngineDangerousMimeTypeTest,
    testing::ValuesIn(std::initializer_list<DangerousMimeTestCase>{
        // JSON
        {"ApplicationJson", "application/json", false},
        {"TextJson", "text/json", false},
        {"ApplicationLdJson", "application/ld+json", false},
        {"ApplicationHalJson", "application/hal+json", false},
        // XML
        {"ApplicationXml", "application/xml", false},
        {"TextXml", "text/xml", false},
        {"ImageSvgXml", "image/svg+xml", false},
        {"ApplicationXhtmlXml", "application/xhtml+xml", false},
        // JavaScript
        {"TextJavascript", "text/javascript", false},
        {"ApplicationJavascript", "application/javascript", false},
        {"ApplicationXJavascript", "application/x-javascript", false},
        {"TextEcmascript", "text/ecmascript", false},
        {"TextJavascript15", "text/javascript1.5", false},
        // CSV / TSV
        {"TextCsv", "text/csv", false},
        {"TextCommaSeparatedValues", "text/comma-separated-values", false},
        {"TextTsv", "text/tsv", false},
        {"TextTabSeparatedValues", "text/tab-separated-values", false},
        // Case-insensitivity and parameters
        {"UppercaseJsonWithCharset", "Application/JSON; charset=utf-8", false},
        {"UppercaseCsvWithParam", "TEXT/CSV; header=present", false},
        // Safe / absent / malformed
        {"TextHtml", "text/html", true},
        {"TextPlain", "text/plain", true},
        {"ApplicationPdf", "application/pdf", true},
        {"NullMimeType", std::nullopt, true},
        {"EmptyMimeType", "", true},
        {"MalformedMimeType", "not-a-mime-type", true},
    }),
    [](const testing::TestParamInfo<DangerousMimeTestCase>& info) {
      return info.param.name;
    });

// Tests that `BlockDangerousMimeType` runs before enterprise policy, safety
// list, and origin cache allow rules.
TEST_F(ActorEngineOriginGatingTest,
       DangerousMimeTypeOverridesAllowRulesAndCache) {
  const std::string mock_rules_json = R"json({
    "navigation_allowed": [
      {"from": "https://safe.com", "to": "https://trusted.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  FakeEnterprisePolicyChecker policy_checker;
  policy_checker.SetDefaultUrlBlockReason(
      EnterprisePolicyUrlBlockReason::kExplicitlyAllowed);

  std::unique_ptr<ActorTask> task =
      CreateTask(ActorTaskId(2), "Policy Task", policy_checker.GetWeakPtr());
  origin_gating::OriginGatingChecker* checker =
      task->engine().GetOriginGatingChecker();
  ASSERT_NE(checker, nullptr);

  // Even when the origin is also user-confirmed in the cache, a dangerous MIME
  // response must still be blocked.
  checker->AllowNavigationTo(url::Origin::Create(GURL("https://trusted.com")),
                             /*is_user_confirmed=*/true);

  const origin_gating::GatingDecision decision = ComputeDecision(
      checker,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSourceUrl),
          .destination = GURL("https://trusted.com/api")}),
      std::make_unique<NavigationResponseGatingContext>("application/json"));

  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution, ActorCustomPredicate::kDangerousMimeType);
}

// Tests that `BlockDangerousMimeType` fails open without crashing when a
// `kNavigationResponse` event is evaluated with a null context.
TEST_F(ActorEngineOriginGatingTest, DangerousMimeTypeAllowsNullContext) {
  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      future;
  checker_->ComputeGatingDecision(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSourceUrl),
          .destination = GURL("https://safe.com/page")}),
      future.GetCallback());

  const origin_gating::GatingDecision& decision = future.Get<1>();
  EXPECT_TRUE(decision.is_allowed);
  EXPECT_EQ(decision.attribution,
            origin_gating::DecisionSource::kAllowSameOrigin);
}

// Tests that a `NavigateAction` whose response carries a dangerous MIME type
// is cancelled by `ActorWebStatePolicyDecider` and fails with
// `kTriggeredNavigationBlocked`.
TEST_F(ActorEngineOriginGatingTest, Act_DangerousMimeTypeBlocksNavigation) {
  ControlledTab tab = AddControlledTab(GURL(kSourceUrl));
  tab.navigation_manager->set_simulated_response_mime_type("application/json");

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("https://safe.com/data.json");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
  ASSERT_TRUE(tab.navigation_manager->last_response_decision().has_value());
  EXPECT_TRUE(tab.navigation_manager->last_response_decision()
                  ->ShouldCancelNavigation());
}

// Tests that a tab showing a committed security interstitial blocks page
// actions via `ActorCustomPredicate::kTabErrorDocument`, and allows them again
// once a non-interstitial navigation commits.
TEST_F(ActorEngineOriginGatingTest,
       TabShowingSecurityInterstitialBlocksPageAction) {
  const GURL url("https://example.com/page");
  web::FakeWebState fake_web_state;
  CommitSecurityInterstitial(&fake_web_state, url);

  const origin_gating::GatingDecision blocked = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = url,
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      std::make_unique<PageActionGatingContext>(fake_web_state.GetWeakPtr()));
  EXPECT_FALSE(blocked.is_allowed);
  EXPECT_EQ(blocked.attribution, ActorCustomPredicate::kTabErrorDocument);

  // Navigating away clears the blocking page and allows page actions again.
  CommitNavigation(&fake_web_state, url, /*error=*/nil);
  const origin_gating::GatingDecision allowed = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = url,
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      std::make_unique<PageActionGatingContext>(fake_web_state.GetWeakPtr()));
  EXPECT_TRUE(allowed.is_allowed);
}

// Tests that a tab showing a committed network error page blocks page actions
// via `ActorCustomPredicate::kTabErrorDocument`, and allows them again once a
// non-error navigation commits.
TEST_F(ActorEngineOriginGatingTest,
       TabShowingNetworkErrorPageBlocksPageAction) {
  const GURL url("https://example.com/page");
  web::FakeWebState fake_web_state;
  ActorTabHelper::CreateForWebState(&fake_web_state);
  CommitNavigation(&fake_web_state, url,
                   [NSError errorWithDomain:NSURLErrorDomain
                                       code:NSURLErrorCannotFindHost
                                   userInfo:nil]);

  const origin_gating::GatingDecision blocked = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = url,
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      std::make_unique<PageActionGatingContext>(fake_web_state.GetWeakPtr()));
  EXPECT_FALSE(blocked.is_allowed);
  EXPECT_EQ(blocked.attribution, ActorCustomPredicate::kTabErrorDocument);

  CommitNavigation(&fake_web_state, url, /*error=*/nil);
  const origin_gating::GatingDecision allowed = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = url,
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      std::make_unique<PageActionGatingContext>(fake_web_state.GetWeakPtr()));
  EXPECT_TRUE(allowed.is_allowed);
}

// Tests that `BlockTabErrorDocument` takes precedence over user-confirmed
// cached origins and `about:blank` allow rules when a tab shows an
// interstitial.
TEST_F(ActorEngineOriginGatingTest,
       TabErrorDocumentOverridesAllowRulesAndCache) {
  web::FakeWebState fake_web_state;
  CommitSecurityInterstitial(&fake_web_state, GURL("https://trusted.com"));

  checker_->AllowNavigationTo(url::Origin::Create(GURL("https://trusted.com")),
                              /*is_user_confirmed=*/true);

  const origin_gating::GatingDecision cached_decision = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = GURL("https://trusted.com/page"),
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      std::make_unique<PageActionGatingContext>(fake_web_state.GetWeakPtr()));
  EXPECT_FALSE(cached_decision.is_allowed);
  EXPECT_EQ(cached_decision.attribution,
            ActorCustomPredicate::kTabErrorDocument);

  const origin_gating::GatingDecision about_blank_decision = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = GURL("about:blank"),
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      std::make_unique<PageActionGatingContext>(fake_web_state.GetWeakPtr()));
  EXPECT_FALSE(about_blank_decision.is_allowed);
  EXPECT_EQ(about_blank_decision.attribution,
            ActorCustomPredicate::kTabErrorDocument);
}

// Tests that `BlockTabErrorDocument` fails open without crashing when a page
// action is evaluated with a null context or an expired `WebState` weak
// pointer.
TEST_F(ActorEngineOriginGatingTest,
       TabErrorDocumentAllowsNullContextAndExpiredWebState) {
  const GURL url("https://safe.com/page");
  const origin_gating::GatingDecision null_context = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = url,
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      /*context=*/nullptr);
  EXPECT_TRUE(null_context.is_allowed);

  base::WeakPtr<web::WebState> expired_web_state;
  {
    web::FakeWebState scoped_web_state;
    CommitSecurityInterstitial(&scoped_web_state, url);
    expired_web_state = scoped_web_state.GetWeakPtr();
  }
  const origin_gating::GatingDecision expired_decision = ComputeDecision(
      checker_,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = url,
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      std::make_unique<PageActionGatingContext>(expired_web_state));
  EXPECT_TRUE(expired_decision.is_allowed);
}

// Tests that `Act` fails a page action (`ActivateTab`) with `kUrlBlocked` on a
// tab showing a security interstitial, while still allowing a `Navigate` action
// to leave the tab.
TEST_F(ActorEngineOriginGatingTest,
       Act_SecurityInterstitialBlocksPageActionButAllowsNavigate) {
  const GURL url("https://safe.com/page");
  ControlledTab tab = AddControlledTab(url);
  CommitSecurityInterstitial(tab.web_state, url);

  // Page action (ActivateTab requires URL check) is blocked before invoke.
  optimization_guide::proto::Action activate_action;
  activate_action.mutable_activate_tab()->set_tab_id(tab.tab_id);
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(activate_action));

  base::test::TestFuture<PerformActionsResult> activate_future;
  task_->Act(std::move(actions), "Acting", activate_future.GetCallback());

  const std::vector<ActionResult>& activate_results =
      activate_future.Get().action_results;
  ASSERT_EQ(1u, activate_results.size());
  EXPECT_FALSE(activate_results[0].tool_result.IsOk());
  EXPECT_EQ(activate_results[0].tool_result.code(),
            mojom::ActionResultCode::kUrlBlocked);

  // Navigate is exempt from `kPageAction` gating so the actor can leave.
  optimization_guide::proto::Action navigate_action;
  navigate_action.mutable_navigate()->set_url("https://safe.com/other");
  navigate_action.mutable_navigate()->set_tab_id(tab.tab_id);
  std::vector<std::unique_ptr<ActorToolRequest>> nav_actions;
  nav_actions.push_back(std::make_unique<ActorToolRequest>(navigate_action));

  base::test::TestFuture<PerformActionsResult> nav_future;
  task_->Act(std::move(nav_actions), "Navigating", nav_future.GetCallback());

  const std::vector<ActionResult>& nav_results =
      nav_future.Get().action_results;
  ASSERT_EQ(1u, nav_results.size());
  EXPECT_TRUE(nav_results[0].tool_result.IsOk());
}

// Tests that `IsAcceptableNavigationDestination` blocks a protected URL
// even when its origin was previously allowed and cached.
TEST_F(ActorEngineOriginGatingTest,
       IsAcceptableNavigationDestinationProtectedUrlBlockedEvenWhenCached) {
  ios::provider::test::SetProtectedUrlCallbackForTesting(
      base::BindRepeating([](const GURL& url) {
        return url.path().find("/restricted/") != std::string::npos;
      }));
  checker_->AllowNavigationTo(url::Origin::Create(GURL("https://example.com")),
                              /*is_user_confirmed=*/true);

  base::test::TestFuture<ToolExecutionResult> allowed_dest_future;
  engine_->IsAcceptableNavigationDestination(
      GURL("https://example.com/allowed"), allowed_dest_future.GetCallback());
  EXPECT_TRUE(allowed_dest_future.Get().IsOk());

  // Protected URL on the same cached origin must still be blocked.
  base::test::TestFuture<ToolExecutionResult> blocked_dest_future;
  engine_->IsAcceptableNavigationDestination(
      GURL("https://example.com/restricted/item"),
      blocked_dest_future.GetCallback());
  EXPECT_FALSE(blocked_dest_future.Get().IsOk());
  EXPECT_EQ(blocked_dest_future.Get().code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Tests that `kNavigationResponse` gating blocks a protected URL even on
// a same-origin navigation where `kAllowSameOrigin` would otherwise allow it.
TEST_F(ActorEngineOriginGatingTest,
       ImplicitNavigationProtectedUrlBlockedEvenSameOrigin) {
  ios::provider::test::SetProtectedUrlCallbackForTesting(
      base::BindRepeating([](const GURL& url) {
        return url.path().find("/restricted/") != std::string::npos;
      }));

  ControlledTab tab = AddControlledTab(GURL("https://example.com/page"));
  tab.navigation_manager->set_simulated_response_url(
      GURL("https://example.com/restricted/page"));

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("https://example.com/allowed");
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));

  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());
  const std::vector<ActionResult>& results = future.Get().action_results;

  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
  ASSERT_TRUE(tab.navigation_manager->last_response_decision().has_value());
  EXPECT_TRUE(tab.navigation_manager->last_response_decision()
                  ->ShouldCancelNavigation());
}

// Tests that pre-execution `kPageAction` gating blocks a page action when the
// target tab's main-frame URL is a protected URL.
TEST_F(ActorEngineOriginGatingTest, ActProtectedMainFrameUrlBlocksPageAction) {
  ControlledTab tab = AddControlledTab(GURL("https://example.com/page"));

  std::optional<ToolExecutionResult> allowed_result =
      PerformActivateTabAction(tab.tab_id);
  ASSERT_TRUE(allowed_result.has_value());
  EXPECT_TRUE(allowed_result->IsOk());

  ios::provider::test::SetProtectedUrlForTesting(true);
  std::optional<ToolExecutionResult> blocked_result =
      PerformActivateTabAction(tab.tab_id);
  ASSERT_TRUE(blocked_result.has_value());
  EXPECT_FALSE(blocked_result->IsOk());
  EXPECT_EQ(blocked_result->code(), mojom::ActionResultCode::kUrlBlocked);
}

// Tests that pre-execution `kPageAction` gating blocks a page action when a
// subframe in the target tab has a protected URL.
TEST_F(ActorEngineOriginGatingTest, ActProtectedSubframeUrlBlocksPageAction) {
  ios::provider::test::SetProtectedUrlCallbackForTesting(base::BindRepeating(
      [](const GURL& url) { return url.host() == "restricted.example"; }));

  const GURL host_url("https://safe.com/host");
  ControlledTab tab = AddControlledTab(host_url);
  AttachFakeMainFrame(tab.web_state.get(), host_url);
  AttachFakeChildFrame(tab.web_state.get(),
                       GURL("https://restricted.example/embed"));

  std::optional<ToolExecutionResult> result =
      PerformActivateTabAction(tab.tab_id);
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->IsOk());
  EXPECT_EQ(result->code(), mojom::ActionResultCode::kUrlBlocked);
}

// Tests that pre-execution `kPageAction` gating blocks when
// `checkShouldDetach` signals detachment and allows when false.
TEST_F(ActorEngineOriginGatingTest,
       ActProtectedPageContentBlocksAndAllowedContentPermitsPageAction) {
  const GURL url("https://safe.com/page");
  ControlledTab tab = AddControlledTab(url);
  web::FakeWebFrame* main_frame_ptr =
      AttachFakeMainFrame(tab.web_state.get(), url);

  StubCheckShouldDetachResult(main_frame_ptr, /*should_detach=*/true);
  std::optional<ToolExecutionResult> blocked_result =
      PerformActivateTabAction(tab.tab_id);
  ASSERT_TRUE(blocked_result.has_value());
  EXPECT_FALSE(blocked_result->IsOk());
  EXPECT_EQ(blocked_result->code(), mojom::ActionResultCode::kUrlBlocked);

  StubCheckShouldDetachResult(main_frame_ptr, /*should_detach=*/false);
  std::optional<ToolExecutionResult> allowed_result =
      PerformActivateTabAction(tab.tab_id);
  ASSERT_TRUE(allowed_result.has_value());
  EXPECT_TRUE(allowed_result->IsOk());
}

// Tests that pre-execution `kPageAction` gating blocks when
// `checkShouldDetach` returns eligibility meta tags that fail
// `ios::provider::IsPageContextEligible()` for the active account, and allows
// when eligible.
TEST_F(ActorEngineOriginGatingTest,
       ActIneligibleMetaTagBlocksAndMatchingMetaTagPermitsPageAction) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), kTestAccountEmail,
      signin::ConsentLevel::kSignin);
  std::vector<std::string> observed_emails;
  ios::provider::test::SetPageContextEligibilityCallbackForTesting(
      base::BindRepeating(&CheckTestAccountMetaTagEligibility,
                          &observed_emails));

  const GURL url("https://example.com/item/123");
  ControlledTab tab = AddControlledTab(url);
  web::FakeWebFrame* main_frame_ptr =
      AttachFakeMainFrame(tab.web_state.get(), url);

  StubCheckShouldDetachResult(
      main_frame_ptr, base::DictValue()
                          .Set(kShouldDetachPageContextKey, false)
                          .Set(kEligibilityMetaTagsKey,
                               base::ListValue().Append(
                                   base::DictValue()
                                       .Set("name", kTestEligibilityTagName)
                                       .Set("content", "other@example.com"))));

  std::optional<ToolExecutionResult> blocked_result =
      PerformActivateTabAction(tab.tab_id);
  ASSERT_TRUE(blocked_result.has_value());
  EXPECT_FALSE(blocked_result->IsOk());
  EXPECT_EQ(blocked_result->code(), mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(observed_emails, (std::vector<std::string>{kTestAccountEmail}));

  StubCheckShouldDetachResult(
      main_frame_ptr, base::DictValue()
                          .Set(kShouldDetachPageContextKey, false)
                          .Set(kEligibilityMetaTagsKey,
                               base::ListValue().Append(
                                   base::DictValue()
                                       .Set("name", kTestEligibilityTagName)
                                       .Set("content", kTestAccountEmail))));

  std::optional<ToolExecutionResult> allowed_result =
      PerformActivateTabAction(tab.tab_id);
  ASSERT_TRUE(allowed_result.has_value());
  EXPECT_TRUE(allowed_result->IsOk());
}

// Tests that a fail-closed eligibility provider (returning false when
// `meta_tags` is `std::nullopt`) blocks both frameless tabs and frames whose JS
// check returns no result, while allowing frames with a clean empty JS result.
TEST_F(ActorEngineOriginGatingTest,
       ActFailClosedEligibilityBlocksFramelessTabAndMissingJsResult) {
  ios::provider::test::SetPageContextEligibilityCallbackForTesting(
      base::BindRepeating(
          [](const GURL& url,
             std::optional<base::span<const ios::provider::PageContextMetaTag>>
                 tags,
             std::string_view account_email) { return tags.has_value(); }));

  const GURL url("https://safe.com/page");
  ControlledTab tab = AddControlledTab(url);

  // Frameless tab passes `std::nullopt` and is blocked.
  std::optional<ToolExecutionResult> frameless_result =
      PerformActivateTabAction(tab.tab_id);
  ASSERT_TRUE(frameless_result.has_value());
  EXPECT_FALSE(frameless_result->IsOk());
  EXPECT_EQ(frameless_result->code(), mojom::ActionResultCode::kUrlBlocked);

  // Frame with no stubbed JS result (`std::nullopt`) is also blocked.
  web::FakeWebFrame* main_frame_ptr =
      AttachFakeMainFrame(tab.web_state.get(), url);
  std::optional<ToolExecutionResult> missing_js_result =
      PerformActivateTabAction(tab.tab_id);
  ASSERT_TRUE(missing_js_result.has_value());
  EXPECT_FALSE(missing_js_result->IsOk());
  EXPECT_EQ(missing_js_result->code(), mojom::ActionResultCode::kUrlBlocked);

  // Once `checkShouldDetach` completes cleanly (empty span), execution passes.
  StubCheckShouldDetachResult(main_frame_ptr, /*should_detach=*/false);
  std::optional<ToolExecutionResult> allowed_result =
      PerformActivateTabAction(tab.tab_id);
  ASSERT_TRUE(allowed_result.has_value());
  EXPECT_TRUE(allowed_result->IsOk());
}

// Tests that in a batched `[Navigate, page action]` call, a subsequent page
// action is blocked before execution if the tab has protected content/URL.
TEST_F(ActorEngineOriginGatingTest,
       ActBatchedNavigateThenPageActionBlockedOnProtectedTab) {
  const GURL start_url("https://safe.com/start");
  const GURL dest_url("https://safe.com/page");
  ControlledTab tab = AddControlledTab(start_url);
  web::FakeWebFrame* main_frame_ptr =
      AttachFakeMainFrame(tab.web_state.get(), dest_url);
  StubCheckShouldDetachResult(main_frame_ptr, /*should_detach=*/true);

  optimization_guide::proto::Action navigate_action;
  navigate_action.mutable_navigate()->set_url(dest_url.spec());
  navigate_action.mutable_navigate()->set_tab_id(tab.tab_id);
  optimization_guide::proto::Action activate_action;
  activate_action.mutable_activate_tab()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(navigate_action));
  actions.push_back(std::make_unique<ActorToolRequest>(activate_action));

  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Acting", future.GetCallback());
  const std::vector<ActionResult>& results = future.Get().action_results;

  ASSERT_EQ(2u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_FALSE(results[1].tool_result.IsOk());
  EXPECT_EQ(results[1].tool_result.code(),
            mojom::ActionResultCode::kUrlBlocked);
}

// Tests that `kProtectedUrl` and `kProtectedPageContent` evaluate ahead of
// `kAllowAboutBlank` and `kCacheWithUserConfirmation` on `kPageAction` events.
TEST_F(ActorEngineOriginGatingTest,
       PageActionProtectedContentAndUrlOverrideAboutBlankAndCache) {
  ios::provider::test::SetProtectedUrlCallbackForTesting(base::BindRepeating(
      [](const GURL& url) { return url.host() == "restricted.example"; }));

  // Part 1: `about:blank` tab with inherited protected origin blocks under
  // `kProtectedUrl` rather than allowing under `kAllowAboutBlank`.
  {
    ControlledTab tab = AddControlledTab(GURL("about:blank"));
    AttachFakeMainFrame(
        tab.web_state.get(), GURL("about:blank"),
        url::Origin::Create(GURL("https://restricted.example")));

    const origin_gating::GatingDecision decision = ComputeDecision(
        checker_,
        origin_gating::GateableEvent(origin_gating::PageActionEvent{
            .destination = GURL("about:blank"),
            .tool = origin_gating::ClientTool(ToolType::kClick)}),
        std::make_unique<PageActionGatingContext>(tab.web_state->GetWeakPtr()));
    EXPECT_FALSE(decision.is_allowed);
    EXPECT_EQ(decision.attribution, ActorCustomPredicate::kProtectedUrl);
  }

  // Part 2: `about:blank` tab with non-protected inherited origin whose frame
  // signals `shouldDetachPageContext: true` blocks under
  // `kProtectedPageContent` rather than `kAllowAboutBlank`.
  {
    ControlledTab tab = AddControlledTab(GURL("about:blank"));
    web::FakeWebFrame* clean_origin_main_frame =
        AttachFakeMainFrame(tab.web_state.get(), GURL("about:blank"),
                            url::Origin::Create(GURL("https://safe.com")));
    StubCheckShouldDetachResult(clean_origin_main_frame,
                                /*should_detach=*/true);

    const origin_gating::GatingDecision decision = ComputeDecision(
        checker_,
        origin_gating::GateableEvent(origin_gating::PageActionEvent{
            .destination = GURL("about:blank"),
            .tool = origin_gating::ClientTool(ToolType::kClick)}),
        std::make_unique<PageActionGatingContext>(tab.web_state->GetWeakPtr()));
    EXPECT_FALSE(decision.is_allowed);
    EXPECT_EQ(decision.attribution,
              ActorCustomPredicate::kProtectedPageContent);
  }

  // Part 3: User-confirmed cached origin blocks protected subframe URL under
  // `kProtectedUrl` and `shouldDetachPageContext: true` under
  // `kProtectedPageContent` rather than allowing under
  // `kCacheWithUserConfirmation`.
  const GURL cached_url("https://trusted.com/page");
  checker_->AllowNavigationTo(url::Origin::Create(cached_url),
                              /*is_user_confirmed=*/true);
  {
    ControlledTab tab = AddControlledTab(cached_url);
    web::FakeWebFrame* main_frame_ptr =
        AttachFakeMainFrame(tab.web_state.get(), cached_url);
    StubCheckShouldDetachResult(main_frame_ptr, /*should_detach=*/true);

    const origin_gating::GatingDecision detach_decision = ComputeDecision(
        checker_,
        origin_gating::GateableEvent(origin_gating::PageActionEvent{
            .destination = cached_url,
            .tool = origin_gating::ClientTool(ToolType::kClick)}),
        std::make_unique<PageActionGatingContext>(tab.web_state->GetWeakPtr()));
    EXPECT_FALSE(detach_decision.is_allowed);
    EXPECT_EQ(detach_decision.attribution,
              ActorCustomPredicate::kProtectedPageContent);

    AttachFakeChildFrame(tab.web_state.get(),
                         GURL("https://restricted.example/embed"));
    const origin_gating::GatingDecision url_decision = ComputeDecision(
        checker_,
        origin_gating::GateableEvent(origin_gating::PageActionEvent{
            .destination = cached_url,
            .tool = origin_gating::ClientTool(ToolType::kClick)}),
        std::make_unique<PageActionGatingContext>(tab.web_state->GetWeakPtr()));
    EXPECT_FALSE(url_decision.is_allowed);
    EXPECT_EQ(url_decision.attribution, ActorCustomPredicate::kProtectedUrl);
  }
}

// Test fixture wiring a stub `OptimizationGuideService` through
// `OptimizationGuideServiceFactory` so `ActorEngine` exercises a non-null
// `OptimizationGuideDecider`.
class ActorEngineOptimizationGuideTest : public ActorEngineOriginGatingTest {
 protected:
  void SetUp() override {
    // Explicitly enable `kOptimizationHints` before `TestProfileIOS::Builder`
    // constructs `TestOptimizationGuideService`.
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeatures(
        {kActorTools, optimization_guide::features::kOptimizationHints}, {});
    ActorEngineOriginGatingTest::SetUp();
    optimization_guide_service_ = static_cast<TestOptimizationGuideService*>(
        OptimizationGuideServiceFactory::GetForProfile(profile_.get()));
    ASSERT_NE(optimization_guide_service_, nullptr);
    // Override the component-loaded callback instead of mutating the global
    // `OptimizationHintsComponentUpdateListener` singleton, which would leak
    // across tests in the same process.
    SetIsHintsComponentLoadedCallbackForTesting(
        base::BindRepeating([]() { return true; }));
  }

  void TearDown() override {
    optimization_guide_service_ = nullptr;
    ActorEngineOriginGatingTest::TearDown();
  }

  void ConfigureProfileBuilder(TestProfileIOS::Builder& builder) override {
    ActorEngineTest::ConfigureProfileBuilder(builder);
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        base::BindOnce(
            [](ProfileIOS& profile) -> std::unique_ptr<KeyedService> {
              return std::make_unique<TestOptimizationGuideService>(profile);
            }));
  }

  // Recreates `task_` and `engine_` with `preapproved_sensitive_sites` and
  // re-wires `checker_` and the loaded-hints callback.
  void ResetTaskWithPreapprovedSensitiveSites(
      std::vector<HostSuffix> preapproved_sensitive_sites) {
    // Clear `checker_` before `engine_` is destroyed and unregisters it.
    checker_ = nullptr;
    engine_.reset();
    task_ =
        CreateTask(ActorTaskId(1), "Test Task", policy_checker_.GetWeakPtr(),
                   std::move(preapproved_sensitive_sites));
    engine_ = std::make_unique<ActorEngine>(&execution_updates_delegate_,
                                            task_.get());
    checker_ = engine_->GetOriginGatingChecker();
    EXPECT_NE(checker_, nullptr);
    SetIsHintsComponentLoadedCallbackForTesting(
        base::BindRepeating([]() { return true; }));
  }

  struct PendingSensitiveTabConfirmation {
    ControlledTab tab;
    raw_ptr<web::FakeWebFrame> main_frame = nullptr;
    FakeActorTaskInterventionDelegate* intervention_delegate = nil;
  };

  // Configures `kSensitiveOptGuidePageUrl` in Optimization Guide, attaches a
  // clean `FakeWebFrame` to a controlled tab at that URL, starts an
  // `ActivateTab` action, and waits until the confirmation prompt is pending.
  void StartSensitivePageActionAndWaitForConfirmation(
      base::test::TestFuture<PerformActionsResult>& future,
      PendingSensitiveTabConfirmation* out) {
    const GURL sensitive_url(kSensitiveOptGuidePageUrl);
    optimization_guide_service_->set_sensitive_url(sensitive_url);

    FakeActorTaskInterventionDelegate* intervention_delegate =
        [[FakeActorTaskInterventionDelegate alloc] init];
    task_->SetInterventionDelegate(intervention_delegate);

    ControlledTab tab = AddControlledTab(sensitive_url);
    web::FakeWebFrame* main_frame_ptr =
        AttachFakeMainFrame(tab.web_state.get(), sensitive_url);
    StubCheckShouldDetachResult(main_frame_ptr, /*should_detach=*/false);

    optimization_guide::proto::Action activate_action;
    activate_action.mutable_activate_tab()->set_tab_id(tab.tab_id);
    std::vector<std::unique_ptr<ActorToolRequest>> actions;
    actions.push_back(std::make_unique<ActorToolRequest>(activate_action));

    task_->Act(std::move(actions), "Acting", future.GetCallback());
    ASSERT_TRUE(base::test::RunUntil([intervention_delegate]() {
      return intervention_delegate.hasPendingNavigationConfirmation;
    }));

    out->tab = tab;
    out->main_frame = main_frame_ptr;
    out->intervention_delegate = intervention_delegate;
  }

  // Starts a sensitive-site page action, runs `on_check_should_detach` once
  // when `BlockProtectedPageContent()` dispatches `checkShouldDetach`, drains
  // pending tasks, and verifies that Optimization Guide was not queried and no
  // confirmation prompt was shown.
  ControlledTab StartAndDrainCancelledPageActionGating(
      base::RepeatingCallback<void(web::FakeWebState*)> on_check_should_detach,
      base::test::TestFuture<PerformActionsResult>& future) {
    const GURL sensitive_url(kSensitiveOptGuidePageUrl);
    optimization_guide_service_->set_sensitive_url(sensitive_url);

    FakeActorTaskInterventionDelegate* intervention_delegate =
        [[FakeActorTaskInterventionDelegate alloc] init];
    task_->SetInterventionDelegate(intervention_delegate);

    ControlledTab tab = AddControlledTab(sensitive_url);
    web::FakeWebFrame* main_frame_ptr =
        AttachFakeMainFrame(tab.web_state.get(), sensitive_url);
    StubCheckShouldDetachResult(main_frame_ptr, /*should_detach=*/false);
    main_frame_ptr->SetJavaScriptFunctionCallback(
        kCheckShouldDetachFunction,
        base::BindRepeating(&RunOnceOnCheckShouldDetach, main_frame_ptr,
                            tab.web_state.get(),
                            std::move(on_check_should_detach)));

    optimization_guide::proto::Action action;
    action.mutable_activate_tab()->set_tab_id(tab.tab_id);
    std::vector<std::unique_ptr<ActorToolRequest>> actions;
    actions.push_back(std::make_unique<ActorToolRequest>(action));

    task_->Act(std::move(actions), "Acting", future.GetCallback());

    // A cancelled check has no completion signal. The fake JS reply and
    // subsequent eligibility decision both run on this sequence.
    FlushCurrentSequence();
    EXPECT_EQ(0, optimization_guide_service_->sensitive_query_count());
    EXPECT_FALSE(intervention_delegate.requestNavigationConfirmationCalled);

    return tab;
  }

  // Verifies that `kSensitiveOptGuidePageUrl`'s origin was not cached as
  // user-confirmed on `task_`'s checker.
  void ExpectSensitiveOriginNotUserConfirmedCached() {
    origin_gating::OriginGatingChecker* task_checker =
        task_->engine().GetOriginGatingChecker();
    ASSERT_NE(task_checker, nullptr);
    const origin_gating::GatingDecision cached_decision = ComputeDecision(
        task_checker,
        origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
            .source = GURL(kSourceUrl),
            .destination = GURL("https://sensitive-opt-guide.com/other")}),
        std::make_unique<NavigationResponseGatingContext>(std::nullopt));
    EXPECT_FALSE(cached_decision.is_allowed);
    EXPECT_NE(cached_decision.attribution,
              origin_gating::DecisionSource::kCacheWithUserConfirmation);
  }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  raw_ptr<TestOptimizationGuideService> optimization_guide_service_ = nullptr;
};

// Tests that when `OptimizationGuideService` returns `kFalse` for
// `GLIC_ACTION_PAGE_BLOCK`, `ActorEngine` wires the decider into origin gating
// and prompts the user for confirmation before allowing navigation.
TEST_F(ActorEngineOptimizationGuideTest,
       Act_OptimizationGuideSensitiveSite_PromptsUserForConfirmation) {
  const GURL sensitive_url("https://sensitive-opt-guide.com/login");
  optimization_guide_service_->set_sensitive_url(sensitive_url);

  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL("https://safe.com"));
  tab.navigation_manager->set_simulated_response_url(sensitive_url);

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url(sensitive_url.spec());
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([intervention_delegate]() {
    return intervention_delegate.hasPendingNavigationConfirmation;
  }));
  EXPECT_EQ(1, optimization_guide_service_->sensitive_query_count());
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
  EXPECT_FALSE(future.IsReady());

  [intervention_delegate runNavigationConfirmationCompletion:YES];

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());

  origin_gating::OriginGatingChecker* task_checker =
      task_->engine().GetOriginGatingChecker();
  ASSERT_NE(task_checker, nullptr);

  base::test::TestFuture<std::unique_ptr<origin_gating::GatingDecisionContext>,
                         origin_gating::GatingDecision>
      cached_future;
  task_checker->ComputeGatingDecision(
      std::make_unique<NavigationResponseGatingContext>(std::nullopt),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL("https://safe.com"),
          .destination = GURL("https://sensitive-opt-guide.com/account")}),
      cached_future.GetCallback());

  const origin_gating::GatingDecision& cached_decision = cached_future.Get<1>();
  EXPECT_TRUE(cached_decision.is_allowed);
  EXPECT_EQ(cached_decision.attribution,
            origin_gating::DecisionSource::kCacheWithUserConfirmation);
}

// Tests that when `kActorSkipPreapprovedSensitiveSiteConfirmation` is enabled
// and the destination matches a task's pre-approved sensitive site, a
// `GLIC_ACTION_PAGE_BLOCK` hit auto-approves without prompting the user and
// bypasses `kCacheWithUserConfirmation`.
TEST_F(
    ActorEngineOptimizationGuideTest,
    Act_PreapprovedOptimizationGuideSensitiveSite_AutoApprovesWithoutCaching) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  ResetTaskWithPreapprovedSensitiveSites(
      {*HostSuffix::Parse(kSensitiveOptGuideHost)});

  const GURL sensitive_url("https://www.sensitive-opt-guide.com/login");
  optimization_guide_service_->set_sensitive_url(sensitive_url);

  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL(kSourceUrl));
  tab.navigation_manager->set_simulated_response_url(sensitive_url);

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url(sensitive_url.spec());
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(1, optimization_guide_service_->sensitive_query_count());
  EXPECT_FALSE(intervention_delegate.requestNavigationConfirmationCalled);

  // Verify the auto-approval bypassed `kCacheWithUserConfirmation`: querying
  // the sensitive URL outside `kActing` still queries Optimization Guide and
  // fails closed instead of returning a cached user confirmation.
  origin_gating::OriginGatingChecker* task_checker =
      task_->engine().GetOriginGatingChecker();
  ASSERT_NE(task_checker, nullptr);

  const origin_gating::GatingDecision outside_acting_decision = ComputeDecision(
      task_checker,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSourceUrl), .destination = sensitive_url}));
  EXPECT_FALSE(outside_acting_decision.is_allowed);
  EXPECT_EQ(2, optimization_guide_service_->sensitive_query_count());
}

// Tests that auto-approving a subdomain-scoped pre-approved sensitive site
// (`myaccount.google.com`) does not widen permission via site-scoped
// `kCacheWithUserConfirmation` to sibling (`mail.google.com`) or parent
// (`google.com`) origins, which must still prompt the user.
TEST_F(
    ActorEngineOptimizationGuideTest,
    Act_PreapprovedSubdomainSensitiveSite_DoesNotWidenToSiblingOrParentOrigins) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  ResetTaskWithPreapprovedSensitiveSites(
      {*HostSuffix::Parse("myaccount.google.com")});

  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  ControlledTab tab = AddControlledTab(GURL(kSourceUrl));

  auto start_navigation =
      [&](const GURL& destination,
          base::test::TestFuture<PerformActionsResult>& future) {
        optimization_guide_service_->set_sensitive_url(destination);
        tab.navigation_manager->set_simulated_response_url(destination);

        optimization_guide::proto::Action action;
        action.mutable_navigate()->set_url(destination.spec());
        action.mutable_navigate()->set_tab_id(tab.tab_id);

        std::vector<std::unique_ptr<ActorToolRequest>> actions;
        actions.push_back(std::make_unique<ActorToolRequest>(action));
        task_->Act(std::move(actions), "Navigating", future.GetCallback());
      };

  // Pre-approved subdomain auto-approves without prompting.
  {
    base::test::TestFuture<PerformActionsResult> future;
    start_navigation(GURL("https://myaccount.google.com/security"), future);
    const std::vector<ActionResult>& results = future.Get().action_results;
    ASSERT_EQ(1u, results.size());
    EXPECT_TRUE(results[0].tool_result.IsOk());
    EXPECT_FALSE(intervention_delegate.requestNavigationConfirmationCalled);
  }

  // Sibling subdomain under the same eTLD+1 must still prompt.
  {
    base::test::TestFuture<PerformActionsResult> future;
    start_navigation(GURL("https://mail.google.com/inbox"), future);
    ASSERT_TRUE(base::test::RunUntil([intervention_delegate]() {
      return intervention_delegate.hasPendingNavigationConfirmation;
    }));
    EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
    EXPECT_NSEQ(@"mail.google.com",
                intervention_delegate.promptedNavigationDomain);

    // Decline so `google.com` is not added to `kCacheWithUserConfirmation`
    // before checking the parent origin below.
    [intervention_delegate runNavigationConfirmationCompletion:NO];
    const std::vector<ActionResult>& results = future.Get().action_results;
    ASSERT_EQ(1u, results.size());
    EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
              results[0].tool_result.code());
  }

  // Parent eTLD+1 origin must also still prompt.
  {
    base::test::TestFuture<PerformActionsResult> future;
    start_navigation(GURL("https://google.com/account"), future);
    ASSERT_TRUE(base::test::RunUntil([intervention_delegate]() {
      return intervention_delegate.hasPendingNavigationConfirmation;
    }));
    EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
    EXPECT_NSEQ(@"google.com", intervention_delegate.promptedNavigationDomain);

    [intervention_delegate runNavigationConfirmationCompletion:YES];
    const std::vector<ActionResult>& results = future.Get().action_results;
    ASSERT_EQ(1u, results.size());
    EXPECT_TRUE(results[0].tool_result.IsOk());
  }
}

// Tests that pre-approved sensitive sites are still blocked when Safe Browsing
// is disabled.
TEST_F(ActorEngineOptimizationGuideTest,
       Act_PreapprovedSensitiveSite_StillBlockedWhenSafeBrowsingDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  const GURL sensitive_url(kSensitiveOptGuideLoginUrl);
  optimization_guide_service_->set_sensitive_url(sensitive_url);

  ResetTaskWithPreapprovedSensitiveSites(
      {*HostSuffix::Parse(kSensitiveOptGuideHost)});
  profile_->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnabled, false);

  ControlledTab tab = AddControlledTab(GURL(kSourceUrl));
  tab.navigation_manager->set_simulated_response_url(sensitive_url);

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url(sensitive_url.spec());
  action.mutable_navigate()->set_tab_id(tab.tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(action));
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Navigating", future.GetCallback());

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
  EXPECT_EQ(0, optimization_guide_service_->sensitive_query_count());
}

// Tests that enterprise policy blocks override pre-approved sensitive sites.
TEST_F(ActorEngineOptimizationGuideTest,
       PreapprovedSensitiveSite_StillBlockedByEnterprisePolicy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  const GURL sensitive_url(kSensitiveOptGuideLoginUrl);
  optimization_guide_service_->set_sensitive_url(sensitive_url);

  FakeEnterprisePolicyChecker blocking_policy_checker;
  blocking_policy_checker.SetDefaultUrlBlockReason(
      EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
  std::unique_ptr<ActorTask> policy_task = CreateTask(
      ActorTaskId(2), "Policy Task", blocking_policy_checker.GetWeakPtr(),
      {*HostSuffix::Parse(kSensitiveOptGuideHost)});
  origin_gating::OriginGatingChecker* checker =
      policy_task->engine().GetOriginGatingChecker();
  ASSERT_NE(checker, nullptr);

  const origin_gating::GatingDecision decision = ComputeDecision(
      checker,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSourceUrl), .destination = sensitive_url}));
  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution,
            origin_gating::DecisionSource::kEnterprisePolicy);
}

// Tests that Actor Safety List blocks override pre-approved sensitive sites.
TEST_F(ActorEngineOptimizationGuideTest,
       PreapprovedSensitiveSite_StillBlockedBySafetyList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  const GURL sensitive_url(kSensitiveOptGuideLoginUrl);
  optimization_guide_service_->set_sensitive_url(sensitive_url);

  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  R"json({
    "navigation_blocked": [
      {"from": "https://safe.com", "to": "https://sensitive-opt-guide.com"}
    ]
  })json");
  ResetTaskWithPreapprovedSensitiveSites(
      {*HostSuffix::Parse(kSensitiveOptGuideHost)});

  origin_gating::OriginGatingChecker* checker =
      task_->engine().GetOriginGatingChecker();
  ASSERT_NE(checker, nullptr);

  const origin_gating::GatingDecision decision = ComputeDecision(
      checker,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSourceUrl), .destination = sensitive_url}));
  EXPECT_FALSE(decision.is_allowed);
  EXPECT_EQ(decision.attribution, ActorCustomPredicate::kSafetyList);
}

// Tests that synchronous `kAutoApproved` confirmations for pre-approved
// sensitive sites do not trigger a redundant second JS eligibility recheck.
TEST_F(ActorEngineOptimizationGuideTest,
       ActPreapprovedSensitiveSiteSkipsRedundantEligibilityRecheck) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  const GURL sensitive_url(kSensitiveOptGuideLoginUrl);
  optimization_guide_service_->set_sensitive_url(sensitive_url);

  ResetTaskWithPreapprovedSensitiveSites(
      {*HostSuffix::Parse(kSensitiveOptGuideHost)});

  ControlledTab tab = AddControlledTab(sensitive_url);
  web::FakeWebFrame* main_frame_ptr =
      AttachFakeMainFrame(tab.web_state.get(), sensitive_url);
  StubCheckShouldDetachResult(main_frame_ptr, /*should_detach=*/false);

  std::optional<ToolExecutionResult> result =
      PerformActivateTabAction(tab.tab_id);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->IsOk());
  EXPECT_EQ(1u, main_frame_ptr->GetJavaScriptCallHistory().size());
}

class ActorEngineOriginGatingMockTimeTest : public ActorEngineOriginGatingTest {
 protected:
  ActorEngineOriginGatingMockTimeTest()
      : ActorEngineOriginGatingTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

// Tests that when `CheckShouldDetach` times out (unresponsive page),
// `BlockProtectedPageContent` fails closed with `kUrlBlocked`.
TEST_F(ActorEngineOriginGatingMockTimeTest,
       ActProtectedPageContentTimeoutBlocksPageAction) {
  const GURL url("https://slow.example/page");
  ControlledTab tab = AddControlledTab(url);
  web::FakeWebFrame* main_frame_ptr =
      AttachFakeMainFrame(tab.web_state.get(), url);
  main_frame_ptr->set_force_timeout(true);

  optimization_guide::proto::Action activate_action;
  activate_action.mutable_activate_tab()->set_tab_id(tab.tab_id);
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(activate_action));

  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Acting", future.GetCallback());
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(future.IsReady());

  task_environment_.FastForwardBy(base::Seconds(1));
  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kUrlBlocked);
}

// Tests that switching accounts while waiting for user confirmation blocks
// execution before invoking the page action.
TEST_F(ActorEngineOptimizationGuideTest,
       ActAccountChangeDuringConfirmationBlocksPageAction) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), kTestAccountEmail,
      signin::ConsentLevel::kSignin);

  base::test::TestFuture<PerformActionsResult> future;
  PendingSensitiveTabConfirmation pending;
  ASSERT_NO_FATAL_FAILURE(
      StartSensitivePageActionAndWaitForConfirmation(future, &pending));

  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));
  [pending.intervention_delegate runNavigationConfirmationCompletion:YES];

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kUrlBlocked);
}

// Tests that when DOM detach status becomes blocked while a user confirmation
// prompt is pending, `OnPreExecutionGatingDecision` re-verifies page content
// and blocks execution before running the tool.
TEST_F(ActorEngineOptimizationGuideTest,
       ActProtectedPageContentAfterConfirmationBlocksPageAction) {
  base::test::TestFuture<PerformActionsResult> future;
  PendingSensitiveTabConfirmation pending;
  ASSERT_NO_FATAL_FAILURE(
      StartSensitivePageActionAndWaitForConfirmation(future, &pending));

  StubCheckShouldDetachResult(pending.main_frame, /*should_detach=*/true);
  [pending.intervention_delegate runNavigationConfirmationCompletion:YES];

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kUrlBlocked);
}

// Tests that when a new eligible subframe appears while a user confirmation
// prompt is pending on a fail-closed host, pre-execution gating re-inspects
// page content and allows the page action instead of rejecting it.
TEST_F(ActorEngineOptimizationGuideTest,
       ActNewFrameDuringConfirmationRecheckedOnFailClosedHost) {
  ios::provider::test::SetPageContextEligibilityCallbackForTesting(
      base::BindRepeating(
          [](const GURL& url,
             std::optional<base::span<const ios::provider::PageContextMetaTag>>
                 tags,
             std::string_view account_email) { return tags.has_value(); }));

  base::test::TestFuture<PerformActionsResult> future;
  PendingSensitiveTabConfirmation pending;
  ASSERT_NO_FATAL_FAILURE(
      StartSensitivePageActionAndWaitForConfirmation(future, &pending));

  web::FakeWebFrame* child_frame_ptr =
      AttachFakeChildFrame(pending.tab.web_state.get(),
                           GURL("https://sensitive-opt-guide.com/child"));
  StubCheckShouldDetachResult(child_frame_ptr, /*should_detach=*/false);

  [pending.intervention_delegate runNavigationConfirmationCompletion:YES];

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
}

// Tests that benign subframe unloading during pre-execution eligibility
// inspection or post-confirmation content recheck does not falsely abort or
// trigger redundant rechecks.
TEST_F(ActorEngineOptimizationGuideTest,
       ActBenignSubframeUnloadDuringCheckPermitsPageAction) {
  // Part 1: Subframe unloads during initial check without prompting.
  {
    const GURL safe_url("https://safe.com/host");
    ControlledTab tab = AddControlledTab(safe_url);
    web::FakeWebFrame* main_frame_ptr =
        AttachFakeMainFrame(tab.web_state.get(), safe_url);
    StubCheckShouldDetachResult(main_frame_ptr, /*should_detach=*/false);

    web::FakeWebFrame* child_frame_ptr =
        AttachFakeChildFrame(tab.web_state.get(), GURL("https://safe.com/ad"));
    StubCheckShouldDetachResult(child_frame_ptr, /*should_detach=*/false);
    child_frame_ptr->SetJavaScriptFunctionCallback(
        kCheckShouldDetachFunction,
        base::BindRepeating(&PostRemoveWebFrame, tab.web_state->GetWeakPtr(),
                            child_frame_ptr->GetFrameId()));

    std::optional<ToolExecutionResult> result =
        PerformActivateTabAction(tab.tab_id);
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->IsOk());
    // Must not run a second recheck solely because the subframe unloaded.
    EXPECT_EQ(1u, main_frame_ptr->GetJavaScriptCallHistory().size());
  }

  // Part 2: Subframe unloads during post-confirmation recheck.
  {
    base::test::TestFuture<PerformActionsResult> future;
    PendingSensitiveTabConfirmation pending;
    ASSERT_NO_FATAL_FAILURE(
        StartSensitivePageActionAndWaitForConfirmation(future, &pending));

    web::FakeWebFrame* child_frame_ptr =
        AttachFakeChildFrame(pending.tab.web_state.get(),
                             GURL("https://sensitive-opt-guide.com/ad"));
    StubCheckShouldDetachResult(child_frame_ptr, /*should_detach=*/false);
    child_frame_ptr->SetJavaScriptFunctionCallback(
        kCheckShouldDetachFunction,
        base::BindRepeating(&PostRemoveWebFrame,
                            pending.tab.web_state->GetWeakPtr(),
                            child_frame_ptr->GetFrameId()));

    [pending.intervention_delegate runNavigationConfirmationCompletion:YES];

    const std::vector<ActionResult>& results = future.Get().action_results;
    ASSERT_EQ(1u, results.size());
    EXPECT_TRUE(results[0].tool_result.IsOk());
  }
}

// Tests that `ActorTask::Pause()` -> `CancelOngoingAndPendingActions()`
// invalidates an in-flight `kPageAction` origin-gating evaluation while
// `BlockProtectedPageContent()` is waiting on JS, so draining the cancelled
// check neither queries Optimization Guide / prompts nor seeds
// `OriginGatingCache`.
TEST_F(ActorEngineOptimizationGuideTest,
       PauseCancelsInFlightPageActionGatingEvaluation) {
  base::test::TestFuture<PerformActionsResult> future;
  StartAndDrainCancelledPageActionGating(
      base::BindLambdaForTesting(
          [this](web::FakeWebState*) { task_->Pause(); }),
      future);

  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());
  ExpectSensitiveOriginNotUserConfirmedCached();
}

// Tests that a reload during the page check fails the batch without a
// sensitive-site query or prompt for the old page.
TEST_F(ActorEngineOptimizationGuideTest,
       FailActiveBatchCancelsInFlightPageActionGatingEvaluation) {
  base::test::TestFuture<PerformActionsResult> future;
  ControlledTab tab = StartAndDrainCancelledPageActionGating(
      base::BindLambdaForTesting([this](web::FakeWebState* web_state) {
        web_state->SetLoading(true);
        task_->engine().FailActiveBatch(
            mojom::ActionResultCode::kFrameWentAway);
      }),
      future);

  ASSERT_EQ(ActorTaskState::kActing, task_->GetState());
  EXPECT_FALSE(future.IsReady());

  tab.web_state->SetLoading(false);
  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kFrameWentAway,
            results[0].tool_result.code());
  ExpectSensitiveOriginNotUserConfirmedCached();
}

// Test fixture for `EnqueueFollowupAction()` using `ControllableActorTool`.
class ActorEngineFollowupTest : public ActorEngineTest {
 protected:
  void TearDown() override {
    actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                    "{}");
    ActorEngineTest::TearDown();
  }

  std::unique_ptr<ActorToolFactory> CreateToolFactory() override {
    return std::make_unique<ControllableActorToolFactory>(profile_.get(),
                                                          hooks_);
  }

  [[nodiscard]] bool WaitForToolValidating() {
    return base::test::RunUntil(
        [this]() { return !hooks_.validate_callback.is_null(); });
  }

  // Executes the next tool in the engine that returns `result`, optionally
  // running a callback during the execution.
  void ExecuteNextTool(
      ToolExecutionResult result,
      base::OnceClosure during_execute = base::NullCallback()) {
    ASSERT_TRUE(WaitForToolValidating());
    std::move(hooks_.validate_callback).Run(ToolExecutionResult::Ok());
    ASSERT_TRUE(WaitForToolInvoking());
    if (during_execute) {
      ASSERT_NO_FATAL_FAILURE(std::move(during_execute).Run());
    }
    ASSERT_NE(hooks_.tool_delegate, nullptr);
    ASSERT_FALSE(hooks_.execute_callback.is_null());
    std::move(hooks_.execute_callback).Run(std::move(result));
  }

  ControllableToolHooks hooks_;
};

// Tests that a follow-up action enqueued during an action executes before the
// next top-level action and merges into the enqueuing action's result.
TEST_F(ActorEngineFollowupTest, RunsBeforeNextTopLevelAction) {
  const web::WebStateID action_0 = web::WebStateID::NewUnique();
  const web::WebStateID action_1 = web::WebStateID::NewUnique();
  const web::WebStateID followup_1 = web::WebStateID::NewUnique();

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest(action_0));
  actions.push_back(MakeSuccessfulActorToolRequest(action_1));

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(
      ToolExecutionResult::Ok(), base::BindLambdaForTesting([&]() {
        hooks_.tool_delegate->EnqueueFollowupAction(
            MakeSuccessfulActorToolRequest(followup_1));
      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult::Ok()));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult::Ok()));

  std::vector<ActionResult> results = future.Take();

  EXPECT_EQ(hooks_.executed_action_ids,
            (std::vector<web::WebStateID>{action_0, followup_1, action_1}));
  ASSERT_EQ(results.size(), 2U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_TRUE(results[1].tool_result.IsOk());
  EXPECT_EQ(GetState(), ActorEngine::State::kCompleted);
}

// Tests that multiple follow-up actions enqueued during a single tool are
// inserted before subsequent top-level actions in LIFO order (matching
// Desktop's insertion at `next_action_index_`).
TEST_F(ActorEngineFollowupTest, MultipleFollowupsRunLifo) {
  const web::WebStateID action_0 = web::WebStateID::NewUnique();
  const web::WebStateID followup_1 = web::WebStateID::NewUnique();
  const web::WebStateID followup_2 = web::WebStateID::NewUnique();
  const web::WebStateID action_1 = web::WebStateID::NewUnique();

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest(action_0));
  actions.push_back(MakeSuccessfulActorToolRequest(action_1));

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(
      ToolExecutionResult::Ok(), base::BindLambdaForTesting([&]() {
        hooks_.tool_delegate->EnqueueFollowupAction(
            MakeSuccessfulActorToolRequest(followup_1));
        hooks_.tool_delegate->EnqueueFollowupAction(
            MakeSuccessfulActorToolRequest(followup_2));
      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult::Ok()));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult::Ok()));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult::Ok()));

  std::vector<ActionResult> results = future.Take();

  EXPECT_EQ(hooks_.executed_action_ids,
            (std::vector<web::WebStateID>{action_0, followup_2, followup_1,
                                          action_1}));
  ASSERT_EQ(results.size(), 2U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_TRUE(results[1].tool_result.IsOk());
  EXPECT_EQ(GetState(), ActorEngine::State::kCompleted);
}

// Tests that chained follow-up actions (`A0` -> `F1` -> `F2`) all merge into
// the single top-level result.
TEST_F(ActorEngineFollowupTest, ChainedFollowupsMergeIntoSingleResult) {
  const web::WebStateID action_0 = web::WebStateID::NewUnique();
  const web::WebStateID followup_1 = web::WebStateID::NewUnique();
  const web::WebStateID followup_2 = web::WebStateID::NewUnique();

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest(action_0));

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(
      ExecuteNextTool(ToolExecutionResult(mojom::ActionResultCode::kOk,
                                          /*requires_page_stabilization=*/false,
                                          "initial message"),
                      base::BindLambdaForTesting([&]() {
                        hooks_.tool_delegate->EnqueueFollowupAction(
                            MakeSuccessfulActorToolRequest(followup_1));
                      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(
      ToolExecutionResult(mojom::ActionResultCode::kOk,
                          /*requires_page_stabilization=*/true, std::nullopt),
      base::BindLambdaForTesting([&]() {
        hooks_.tool_delegate->EnqueueFollowupAction(
            MakeSuccessfulActorToolRequest(followup_2));
      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult::Ok()));

  std::vector<ActionResult> results = future.Take();

  EXPECT_EQ(hooks_.executed_action_ids,
            (std::vector<web::WebStateID>{action_0, followup_1, followup_2}));
  ASSERT_EQ(results.size(), 1U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_TRUE(results[0].tool_result.requires_page_stabilization());
  EXPECT_EQ(results[0].tool_result.message(), "initial message");
  EXPECT_EQ(GetState(), ActorEngine::State::kCompleted);
}

// Tests that a parent's message is preserved when a follow-up succeeds with
// `std::nullopt` or an empty message.
TEST_F(ActorEngineFollowupTest,
       SuccessWithNullOrEmptyMessagePreservesParentMessage) {
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(
      ExecuteNextTool(ToolExecutionResult(mojom::ActionResultCode::kOk,
                                          /*requires_page_stabilization=*/false,
                                          "parent message"),
                      base::BindLambdaForTesting([&]() {
                        hooks_.tool_delegate->EnqueueFollowupAction(
                            MakeSuccessfulActorToolRequest());
                        hooks_.tool_delegate->EnqueueFollowupAction(
                            MakeSuccessfulActorToolRequest());
                      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult(
      mojom::ActionResultCode::kOk,
      /*requires_page_stabilization=*/false, std::nullopt)));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(
      ToolExecutionResult(mojom::ActionResultCode::kOk,
                          /*requires_page_stabilization=*/false, "")));

  std::vector<ActionResult> results = future.Take();

  ASSERT_EQ(results.size(), 1U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.message(), "parent message");
}

// Tests that a follow-up's non-empty message is used when the parent has no
// message, and overwrites a parent's message on success.
TEST_F(ActorEngineFollowupTest, SuccessWithMessageUpdatesParentMessage) {
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(
      ToolExecutionResult::Ok(), base::BindLambdaForTesting([&]() {
        hooks_.tool_delegate->EnqueueFollowupAction(
            MakeSuccessfulActorToolRequest());
      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult(
      mojom::ActionResultCode::kOk,
      /*requires_page_stabilization=*/false, "followup only")));
  ASSERT_NO_FATAL_FAILURE(
      ExecuteNextTool(ToolExecutionResult(mojom::ActionResultCode::kOk,
                                          /*requires_page_stabilization=*/false,
                                          "parent message"),
                      base::BindLambdaForTesting([&]() {
                        hooks_.tool_delegate->EnqueueFollowupAction(
                            MakeSuccessfulActorToolRequest());
                      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult(
      mojom::ActionResultCode::kOk,
      /*requires_page_stabilization=*/false, "followup override")));

  std::vector<ActionResult> results = future.Take();

  ASSERT_EQ(results.size(), 2U);
  EXPECT_EQ(results[0].tool_result.message(), "followup only");
  EXPECT_EQ(results[1].tool_result.message(), "followup override");
}

// Tests that `requires_page_stabilization` is OR-ed across parent and follow-up
// actions in both orders (`true || false` and `false || true`).
TEST_F(ActorEngineFollowupTest, MergesRequiresPageStabilization) {
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(
      ExecuteNextTool(ToolExecutionResult(mojom::ActionResultCode::kOk,
                                          /*requires_page_stabilization=*/true),
                      base::BindLambdaForTesting([&]() {
                        hooks_.tool_delegate->EnqueueFollowupAction(
                            MakeSuccessfulActorToolRequest());
                      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult(
      mojom::ActionResultCode::kOk, /*requires_page_stabilization=*/false)));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(
      ToolExecutionResult(mojom::ActionResultCode::kOk,
                          /*requires_page_stabilization=*/false),
      base::BindLambdaForTesting([&]() {
        hooks_.tool_delegate->EnqueueFollowupAction(
            MakeSuccessfulActorToolRequest());
      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult(
      mojom::ActionResultCode::kOk, /*requires_page_stabilization=*/true)));

  std::vector<ActionResult> results = future.Take();

  ASSERT_EQ(results.size(), 2U);
  EXPECT_TRUE(results[0].tool_result.requires_page_stabilization());
  EXPECT_TRUE(results[1].tool_result.requires_page_stabilization());
}

// Tests that a follow-up failure overwrites the parent result's codes and
// message, preserves `requires_page_stabilization`, fails the engine, and
// aborts remaining top-level actions.
TEST_F(ActorEngineFollowupTest,
       FailureOverwritesResultPreservesStabilizationAndAbortsSequence) {
  const web::WebStateID action_0 = web::WebStateID::NewUnique();
  const web::WebStateID followup_1 = web::WebStateID::NewUnique();
  const web::WebStateID action_1 = web::WebStateID::NewUnique();

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest(action_0));
  actions.push_back(MakeSuccessfulActorToolRequest(action_1));

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(
      ExecuteNextTool(ToolExecutionResult(mojom::ActionResultCode::kOk,
                                          /*requires_page_stabilization=*/true,
                                          "parent message"),
                      base::BindLambdaForTesting([&]() {
                        hooks_.tool_delegate->EnqueueFollowupAction(
                            MakeSuccessfulActorToolRequest(followup_1));
                      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult(
      mojom::ActionResultCode::kArgumentsInvalid,
      InternalToolErrorCode::kCreationMissingRequiredFields,
      /*requires_page_stabilization=*/false, "followup error")));

  std::vector<ActionResult> results = future.Take();

  EXPECT_EQ(hooks_.executed_action_ids,
            (std::vector<web::WebStateID>{action_0, followup_1}));
  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_EQ(results[0].tool_result.internal_code(),
            InternalToolErrorCode::kCreationMissingRequiredFields);
  EXPECT_EQ(results[0].tool_result.message(), "followup error");
  EXPECT_TRUE(results[0].tool_result.requires_page_stabilization());
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that a follow-up failure with `std::nullopt` message clears any
// message recorded by the parent action.
TEST_F(ActorEngineFollowupTest, FailureWithNullMessageClearsParentMessage) {
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(
      ExecuteNextTool(ToolExecutionResult(mojom::ActionResultCode::kOk,
                                          /*requires_page_stabilization=*/false,
                                          "parent message"),
                      base::BindLambdaForTesting([&]() {
                        hooks_.tool_delegate->EnqueueFollowupAction(
                            MakeSuccessfulActorToolRequest());
                      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(
      ToolExecutionResult(mojom::ActionResultCode::kElementDisabled,
                          /*requires_page_stabilization=*/false,
                          /*message=*/std::nullopt)));

  std::vector<ActionResult> results = future.Take();

  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kElementDisabled);
  EXPECT_EQ(results[0].tool_result.message(), std::nullopt);
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that when a subsequent top-level action `A1` fails after `A0` + `F1`
// succeeded, `GetResultIndexForAction` maps `A1` to `results[1]`.
TEST_F(ActorEngineFollowupTest,
       SubsequentTopLevelFailureMapsToCorrectResultIndex) {
  const web::WebStateID action_0 = web::WebStateID::NewUnique();
  const web::WebStateID followup_1 = web::WebStateID::NewUnique();
  const web::WebStateID action_1 = web::WebStateID::NewUnique();

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest(action_0));
  actions.push_back(MakeSuccessfulActorToolRequest(action_1));

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(
      ToolExecutionResult::Ok(), base::BindLambdaForTesting([&]() {
        hooks_.tool_delegate->EnqueueFollowupAction(
            MakeSuccessfulActorToolRequest(followup_1));
      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult::Ok()));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(
      ToolExecutionResult(mojom::ActionResultCode::kTabWentAway)));

  std::vector<ActionResult> results = future.Take();

  EXPECT_EQ(hooks_.executed_action_ids,
            (std::vector<web::WebStateID>{action_0, followup_1, action_1}));
  ASSERT_EQ(results.size(), 2U);
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[1].tool_result.code(),
            mojom::ActionResultCode::kTabWentAway);
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that a follow-up page action targeting a tab on a blocked URL fails in
// `kPreExecutionChecks` with `kUrlBlocked` and merges into the parent result.
TEST_F(ActorEngineFollowupTest, FollowupPageActionBlockedByOriginGating) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://malicious.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  fake_web_state->SetBrowserState(profile_.get());
  fake_web_state->SetCurrentURL(GURL("https://malicious.com"));
  int blocked_tab_id = fake_web_state->GetUniqueIdentifier().identifier();
  test_browser->GetWebStateList()->InsertWebState(
      std::move(fake_web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(
      ToolExecutionResult(mojom::ActionResultCode::kOk,
                          /*requires_page_stabilization=*/true),
      base::BindLambdaForTesting([&]() {
        optimization_guide::proto::Action followup;
        followup.mutable_activate_tab()->set_tab_id(blocked_tab_id);
        hooks_.tool_delegate->EnqueueFollowupAction(
            std::make_unique<ActorToolRequest>(std::move(followup)));
      })));

  std::vector<ActionResult> results = future.Take();

  EXPECT_EQ(hooks_.executed_action_ids.size(), 1U);
  ASSERT_EQ(results.size(), 1U);
  EXPECT_FALSE(results[0].tool_result.IsOk());
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kUrlBlocked);
  EXPECT_TRUE(results[0].tool_result.requires_page_stabilization());
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}

// Tests that a follow-up takeover result replaces the parent result, clears
// `requires_page_stabilization`, preserves takeover/fallback data, fails the
// engine, and aborts remaining top-level actions.
TEST_F(ActorEngineFollowupTest,
       FollowupTakeoverOverwritesParentClearsStabilizationAndAbortsSequence) {
  const web::WebStateID action_0 = web::WebStateID::NewUnique();
  const web::WebStateID followup_1 = web::WebStateID::NewUnique();
  const web::WebStateID action_1 = web::WebStateID::NewUnique();

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest(action_0));
  actions.push_back(MakeSuccessfulActorToolRequest(action_1));

  base::test::TestFuture<std::vector<ActionResult>> future;
  engine_->Act(std::move(actions), future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(
      ExecuteNextTool(ToolExecutionResult(mojom::ActionResultCode::kOk,
                                          /*requires_page_stabilization=*/true,
                                          "parent message"),
                      base::BindLambdaForTesting([&]() {
                        hooks_.tool_delegate->EnqueueFollowupAction(
                            MakeSuccessfulActorToolRequest(followup_1));
                      })));
  ASSERT_NO_FATAL_FAILURE(ExecuteNextTool(ToolExecutionResult::Takeover(
      mojom::ActionResultCode::kArgumentsInvalid)));

  std::vector<ActionResult> results = future.Take();

  EXPECT_EQ(hooks_.executed_action_ids,
            (std::vector<web::WebStateID>{action_0, followup_1}));
  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskPaused);
  EXPECT_EQ(results[0].tool_result.message(), std::nullopt);
  EXPECT_FALSE(results[0].tool_result.requires_page_stabilization());
  ASSERT_TRUE(results[0].tool_result.requests_takeover());
  ToolExecutionResult fallback =
      results[0].tool_result.TakeoverFallbackResult();
  EXPECT_EQ(fallback.code(), mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_FALSE(fallback.requests_takeover());
  EXPECT_EQ(GetState(), ActorEngine::State::kFailed);
}
}  // namespace actor
