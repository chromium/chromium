// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/tools/model/tool_controller.h"

#import <optional>
#import <utility>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/pending_task.h"
#import "base/run_loop.h"
#import "base/strings/strcat.h"
#import "base/task/common/task_annotator.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_task_form_filling_handler.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_factory.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_request.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/tool_delegate.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/metrics.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace actor {
namespace {

// Forwards the currently executing task's posting location to `callback`.
// Assumes `callback` is non-null.
void ForwardCurrentTaskLocation(
    base::OnceCallback<void(std::optional<base::Location>)> callback) {
  const base::PendingTask* current_task =
      base::TaskAnnotator::CurrentTaskForThread();
  std::optional<base::Location> posted_from =
      current_task ? std::make_optional(current_task->posted_from)
                   : std::nullopt;
  std::move(callback).Run(std::move(posted_from));
}

// A test tool that completes synchronously and tracks whether it was destroyed
// before it finished executing, to verify UAF protection.
class SyncActorTool : public ActorTool {
 public:
  SyncActorTool(bool* tool_destroyed_flag, bool* callback_completed_flag)
      : tool_destroyed_flag_(tool_destroyed_flag),
        callback_completed_flag_(callback_completed_flag) {}

  ~SyncActorTool() override {
    if (tool_destroyed_flag_) {
      *tool_destroyed_flag_ = true;
    }
  }

  void Validate(ToolExecutionCallback callback) override {
    std::move(callback).Run(ToolExecutionResult::Ok());
  }

  void Execute(ToolExecutionCallback callback) override {
    // Copy members to local variables on the stack BEFORE running the callback,
    // so we don't access 'this' members if we are deleted inside the callback.
    bool* callback_completed_flag = callback_completed_flag_;
    bool* tool_destroyed_flag = tool_destroyed_flag_;

    std::move(callback).Run(ToolExecutionResult::Ok());

    if (tool_destroyed_flag && *tool_destroyed_flag) {
      if (callback_completed_flag) {
        *callback_completed_flag = false;
      }
    } else {
      if (callback_completed_flag) {
        *callback_completed_flag = true;
      }
    }
  }

  base::WeakPtr<web::WebState> GetTargetWebState() const override {
    return nullptr;
  }
  ToolType GetToolType() const override { return ToolType::kWait; }
  std::string DebugString() const override { return "SyncActorTool"; }

 private:
  bool* tool_destroyed_flag_;
  bool* callback_completed_flag_;
};

class SyncActorToolFactory : public ActorToolFactory {
 public:
  explicit SyncActorToolFactory(ProfileIOS* profile,
                                bool* tool_destroyed_flag,
                                bool* callback_completed_flag)
      : ActorToolFactory(profile),
        tool_destroyed_flag_(tool_destroyed_flag),
        callback_completed_flag_(callback_completed_flag) {}

  base::expected<std::unique_ptr<ActorTool>, ToolExecutionResult> CreateTool(
      const ActorToolRequest& request,
      ToolDelegate* tool_delegate) override {
    return std::make_unique<SyncActorTool>(tool_destroyed_flag_,
                                           callback_completed_flag_);
  }

 private:
  bool* tool_destroyed_flag_;
  bool* callback_completed_flag_;
};

// A test tool that never completes and optionally records when it is cancelled.
class AsyncActorTool : public ActorTool {
 public:
  AsyncActorTool(bool* cancelled_flag,
                 base::RepeatingClosure on_cancel,
                 bool* paused_flag,
                 bool* resumed_flag)
      : cancelled_flag_(cancelled_flag),
        on_cancel_(std::move(on_cancel)),
        paused_flag_(paused_flag),
        resumed_flag_(resumed_flag) {}

  void Validate(ToolExecutionCallback callback) override {
    std::move(callback).Run(ToolExecutionResult::Ok());
  }
  void Execute(ToolExecutionCallback callback) override {
    // Do not run the callback, simulating an async operation that gets
    // cancelled.
  }
  void Cancel() override {
    if (cancelled_flag_) {
      *cancelled_flag_ = true;
    }
    if (on_cancel_) {
      on_cancel_.Run();
    }
    ActorTool::Cancel();
  }
  void NotifyPaused() override {
    if (paused_flag_) {
      *paused_flag_ = true;
    }
  }
  void NotifyResumed() override {
    if (resumed_flag_) {
      *resumed_flag_ = true;
    }
  }
  base::WeakPtr<web::WebState> GetTargetWebState() const override {
    return nullptr;
  }
  ToolType GetToolType() const override { return ToolType::kWait; }
  std::string DebugString() const override { return "AsyncActorTool"; }

 private:
  raw_ptr<bool> cancelled_flag_ = nullptr;
  base::RepeatingClosure on_cancel_;
  raw_ptr<bool> paused_flag_ = nullptr;
  raw_ptr<bool> resumed_flag_ = nullptr;
};

class AsyncActorToolFactory : public ActorToolFactory {
 public:
  explicit AsyncActorToolFactory(ProfileIOS* profile,
                                 bool* cancelled_flag = nullptr,
                                 base::RepeatingClosure on_cancel = {},
                                 bool* paused_flag = nullptr,
                                 bool* resumed_flag = nullptr)
      : ActorToolFactory(profile),
        cancelled_flag_(cancelled_flag),
        on_cancel_(std::move(on_cancel)),
        paused_flag_(paused_flag),
        resumed_flag_(resumed_flag) {}
  base::expected<std::unique_ptr<ActorTool>, ToolExecutionResult> CreateTool(
      const ActorToolRequest& request,
      ToolDelegate* tool_delegate) override {
    return std::make_unique<AsyncActorTool>(cancelled_flag_, on_cancel_,
                                            paused_flag_, resumed_flag_);
  }

 private:
  raw_ptr<bool> cancelled_flag_ = nullptr;
  base::RepeatingClosure on_cancel_;
  raw_ptr<bool> paused_flag_ = nullptr;
  raw_ptr<bool> resumed_flag_ = nullptr;
};

// A test tool that completes by requiring page stabilization.
class StabilizingActorTool : public ActorTool {
 public:
  void Validate(ToolExecutionCallback callback) override {
    std::move(callback).Run(ToolExecutionResult::Ok());
  }
  void Execute(ToolExecutionCallback callback) override {
    std::move(callback).Run(ToolExecutionResult(
        mojom::ActionResultCode::kOk, /*requires_page_stabilization=*/true));
  }
  base::WeakPtr<web::WebState> GetTargetWebState() const override {
    return web_state_;
  }
  ToolType GetToolType() const override { return ToolType::kWait; }
  std::string DebugString() const override { return "StabilizingActorTool"; }

  void SetWebState(base::WeakPtr<web::WebState> web_state) {
    web_state_ = web_state;
  }

 private:
  base::WeakPtr<web::WebState> web_state_;
};

class StabilizingActorToolFactory : public ActorToolFactory {
 public:
  explicit StabilizingActorToolFactory(ProfileIOS* profile,
                                       base::WeakPtr<web::WebState> web_state)
      : ActorToolFactory(profile), web_state_(web_state) {}

  base::expected<std::unique_ptr<ActorTool>, ToolExecutionResult> CreateTool(
      const ActorToolRequest& request,
      ToolDelegate* tool_delegate) override {
    auto tool = std::make_unique<StabilizingActorTool>();
    tool->SetWebState(web_state_);
    return tool;
  }

 private:
  base::WeakPtr<web::WebState> web_state_;
};

// Mock `ActorTool` for verifying `TimeOfUseValidation()` and `Execute()`
// interactions with `ToolController`.
class MockActorTool : public ActorTool {
 public:
  explicit MockActorTool(base::WeakPtr<web::WebState> web_state)
      : web_state_(web_state) {
    ON_CALL(*this, Validate).WillByDefault([](ToolExecutionCallback callback) {
      std::move(callback).Run(ToolExecutionResult::Ok());
    });
  }

  MOCK_METHOD(void, Validate, (ToolExecutionCallback callback), (override));
  MOCK_METHOD(
      void,
      TimeOfUseValidation,
      (const optimization_guide::proto::AnnotatedPageContent* last_observation,
       ToolExecutionCallback callback),
      (override));
  MOCK_METHOD(void, Execute, (ToolExecutionCallback callback), (override));
  MOCK_METHOD(void, Cancel, (), (override));
  MOCK_METHOD(void, NotifyPaused, (), (override));
  MOCK_METHOD(void, NotifyResumed, (), (override));

  base::WeakPtr<web::WebState> GetTargetWebState() const override {
    return web_state_;
  }
  ToolType GetToolType() const override { return ToolType::kClick; }
  std::string DebugString() const override { return "MockActorTool"; }

 private:
  base::WeakPtr<web::WebState> web_state_;
};

// Factory that hands ownership of a pre-configured `ActorTool` to
// `ToolController`.
class SingleToolActorToolFactory : public ActorToolFactory {
 public:
  SingleToolActorToolFactory(ProfileIOS* profile,
                             std::unique_ptr<ActorTool> tool)
      : ActorToolFactory(profile), tool_(std::move(tool)) {}

  base::expected<std::unique_ptr<ActorTool>, ToolExecutionResult> CreateTool(
      const ActorToolRequest& request,
      ToolDelegate* tool_delegate) override {
    return std::move(tool_);
  }

 private:
  std::unique_ptr<ActorTool> tool_;
};

class ToolControllerTest : public PlatformTest, public ToolDelegate {
 protected:
  ToolControllerTest() {
    profile_ = TestProfileIOS::Builder().Build();
    journal_ = std::make_unique<AggregatedJournal>();
    tool_factory_ = std::make_unique<ActorToolFactory>(profile_.get());
    scoped_feature_list_.InitAndEnableFeature(kActorTools);
  }

  void SetUp() override {
    PlatformTest::SetUp();
    controller_ = std::make_unique<ToolController>(this);
  }

  // ToolDelegate overrides.
  ActorTaskId GetTaskId() const override { return ActorTaskId(1); }
  bool IsWindowIdValid(int32_t window_id) override { return false; }
  web::WebState* InsertWebState(
      int32_t window_id,
      const web::NavigationManager::WebLoadParams& load_params,
      bool in_background) override {
    return nullptr;
  }
  AggregatedJournal& GetJournal() const override { return *journal_; }
  ActorToolFactory& GetToolFactory() const override { return *tool_factory_; }
  ActorTaskFormFillingHandler* GetActorTaskFormFillingHandler() override {
    return nullptr;
  }
  void InterruptFromTool() override {}
  void UninterruptFromTool() override {}
  void IsAcceptableNavigationDestination(
      const GURL& url,
      ToolExecutionCallback callback) override {
    std::move(callback).Run(ToolExecutionResult::Ok());
  }
  void EnqueueFollowupAction(
      std::unique_ptr<ActorToolRequest> action) override {}

  // Installs `tool` as the next factory-created tool and runs
  // `CreateToolAndValidate()`, asserting that validation succeeds.
  void CreateAndValidateWithTool(std::unique_ptr<ActorTool> tool) {
    tool_factory_ = std::make_unique<SingleToolActorToolFactory>(
        profile_.get(), std::move(tool));
    base::test::TestFuture<ToolExecutionResult> validation_future;
    controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                       validation_future.GetCallback());
    ASSERT_TRUE(validation_future.Get().IsOk());
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<ActorToolFactory> tool_factory_;
  std::unique_ptr<AggregatedJournal> journal_;
  std::unique_ptr<ToolController> controller_;
};

// Tests that a tool can be created, validated, and invoked successfully.
TEST_F(ToolControllerTest, SuccessfulExecutionFlow) {
  base::HistogramTester histograms;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  std::unique_ptr<ActorToolRequest> request = MakeSuccessfulActorToolRequest();

  base::RunLoop run_loop;
  bool callback_called = false;
  std::optional<ToolExecutionResult> validation_result;

  controller_->CreateToolAndValidate(
      *request, base::BindOnce(
                    [](bool* called, std::optional<ToolExecutionResult>* out,
                       base::RunLoop* loop, ToolExecutionResult result) {
                      *called = true;
                      *out = result;
                      loop->Quit();
                    },
                    &callback_called, &validation_result, &run_loop));

  run_loop.Run();
  EXPECT_TRUE(callback_called);
  ASSERT_TRUE(validation_result.has_value());
  EXPECT_TRUE(validation_result->IsOk());

  base::RunLoop run_loop2;
  bool invoke_callback_called = false;
  std::optional<ToolExecutionResult> invoke_result;

  controller_->Invoke(base::BindOnce(
      [](bool* called, std::optional<ToolExecutionResult>* out,
         base::RunLoop* loop, ToolExecutionResult result) {
        *called = true;
        *out = result;
        loop->Quit();
      },
      &invoke_callback_called, &invoke_result, &run_loop2));

  run_loop2.Run();
  EXPECT_TRUE(invoke_callback_called);
  ASSERT_TRUE(invoke_result.has_value());
  EXPECT_TRUE(invoke_result->IsOk());

  histograms.ExpectUniqueSample(
      kIOSActorExecutionEngineActionResultCodeMetricName,
      mojom::ActionResultCode::kOk, 1);
  histograms.ExpectUniqueSample(
      base::StrCat(
          {kIOSActorToolsActionResultCodePrefixMetricName, "WaitTool"}),
      mojom::ActionResultCode::kOk, 1);
  histograms.ExpectTotalCount(
      base::StrCat(
          {kIOSActorToolsExecutionDurationPrefixMetricName, "WaitTool"}),
      1);
  histograms.ExpectTotalCount(
      base::StrCat(
          {kIOSActorToolsPageStabilizationPrefixMetricName, "WaitTool"}),
      1);
}

// Tests that if tool validation fails the ToolController returns the error.
TEST_F(ToolControllerTest, ValidationFailure) {
  base::HistogramTester histograms;
  // A request that will pass creation but fail validation.
  std::unique_ptr<ActorToolRequest> request = MakeFailingActorToolRequest();

  base::test::TestFuture<ToolExecutionResult> future;
  controller_->CreateToolAndValidate(*request, future.GetCallback());

  ToolExecutionResult result = future.Get();
  EXPECT_FALSE(result.IsOk());
  EXPECT_EQ(result.code(), mojom::ActionResultCode::kArgumentsInvalid);
  histograms.ExpectUniqueSample(
      kIOSActorExecutionEngineActionResultCodeMetricName,
      mojom::ActionResultCode::kArgumentsInvalid, 1);
}

// Tests that if tool creation fails synchronously, it transitions back to READY
// and doesn't crash the state machine during Cancel.
TEST_F(ToolControllerTest, SyncCreationFailure) {
  base::HistogramTester histograms;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  // An invalid request that will fail tool creation
  optimization_guide::proto::Action action;
  // action has action_case == ACTION_NOT_SET, which will fail creation
  ActorToolRequest request(action);

  base::RunLoop run_loop;
  bool callback_called = false;
  std::optional<ToolExecutionResult> creation_result;

  controller_->CreateToolAndValidate(
      request, base::BindOnce(
                   [](bool* called, std::optional<ToolExecutionResult>* out,
                      base::RunLoop* loop, ToolExecutionResult result) {
                     *called = true;
                     *out = result;
                     loop->Quit();
                   },
                   &callback_called, &creation_result, &run_loop));

  run_loop.Run();
  EXPECT_TRUE(callback_called);
  ASSERT_TRUE(creation_result.has_value());
  EXPECT_FALSE(creation_result->IsOk());
  EXPECT_EQ(ToolController::State::kReady, controller_->state());

  histograms.ExpectUniqueSample(
      kIOSActorExecutionEngineActionResultCodeMetricName,
      mojom::ActionResultCode::kToolUnknown, 1);
  histograms.ExpectTotalCount(
      base::StrCat(
          {kIOSActorToolsActionResultCodePrefixMetricName, "UnknownTool"}),
      0);

  // The controller accepts the next tool.
  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  EXPECT_TRUE(validation_future.Get().IsOk());

  // Cancels the validated tool.
  controller_->Cancel();
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

// Tests that a tool can be canceled during execution.
TEST_F(ToolControllerTest, CancelMidExecution) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  tool_factory_ = std::make_unique<AsyncActorToolFactory>(profile_.get());

  std::unique_ptr<ActorToolRequest> request = MakeSuccessfulActorToolRequest();

  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*request, validation_future.GetCallback());
  EXPECT_TRUE(validation_future.Get().IsOk());

  controller_->Invoke(base::BindOnce([](ToolExecutionResult result) {
    FAIL() << "Callback should not be called when cancelled.";
  }));

  controller_->Cancel();
}

// Tests that destroying the controller during execution cancels the tool.
TEST_F(ToolControllerTest, DestroyingControllerCancelsActiveTool) {
  bool tool_cancelled = false;
  tool_factory_ =
      std::make_unique<AsyncActorToolFactory>(profile_.get(), &tool_cancelled);

  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  ASSERT_TRUE(validation_future.Get().IsOk());
  controller_->Invoke(base::BindOnce([](ToolExecutionResult result) {
    FAIL() << "Callback should not be called after destruction.";
  }));

  controller_.reset();
  EXPECT_TRUE(tool_cancelled);
}

// Tests that if a navigation occurs during the observation delay, the
// observation is restarted.
TEST_F(ToolControllerTest, RestartObservationOnNavigation) {
  base::HistogramTester histograms;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{"PageStabilityEnabled", "true"}});
  auto fake_web_state = std::make_unique<web::FakeWebState>();
  fake_web_state->SetLoading(true);

  tool_factory_ = std::make_unique<StabilizingActorToolFactory>(
      profile_.get(), fake_web_state->GetWeakPtr());
  controller_ = std::make_unique<ToolController>(this);

  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  EXPECT_TRUE(validation_future.Get().IsOk());

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());
  EXPECT_FALSE(invoke_future.IsReady());

  // Advance virtual time by 5 seconds (observation delay timeout is 10s).
  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_FALSE(invoke_future.IsReady());

  // Now, simulate a cross-document navigation. This should restart the
  // observation delay.
  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);
  fake_web_state->OnNavigationStarted(&context);

  // Fast forward by 6 seconds.
  // The first timer would have fired at 10s, but it was restarted, so it
  // shouldn't fire yet.
  task_environment_.FastForwardBy(base::Seconds(6));
  EXPECT_FALSE(invoke_future.IsReady());

  // Fast forward by another 4 seconds (total 10s after the navigation).
  task_environment_.FastForwardBy(base::Seconds(4));
  EXPECT_TRUE(invoke_future.Get().IsOk());

  histograms.ExpectUniqueSample(
      kIOSActorExecutionEngineActionResultCodeMetricName,
      mojom::ActionResultCode::kOk, 1);
  histograms.ExpectUniqueSample(
      base::StrCat(
          {kIOSActorToolsActionResultCodePrefixMetricName, "WaitTool"}),
      mojom::ActionResultCode::kOk, 1);
}

// Tests that deleting the ToolController synchronously inside its completion
// callback does not cause a Use-After-Free (UAF) crash when executing a tool.
TEST_F(ToolControllerTest, DeletingControllerInCompletionCallbackDoesNotUAF) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  bool tool_destroyed = false;
  bool callback_completed_safely = false;

  tool_factory_ = std::make_unique<SyncActorToolFactory>(
      profile_.get(), &tool_destroyed, &callback_completed_safely);
  controller_ = std::make_unique<ToolController>(this);

  std::unique_ptr<ActorToolRequest> request = MakeSuccessfulActorToolRequest();

  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*request, validation_future.GetCallback());
  EXPECT_TRUE(validation_future.Get().IsOk());

  base::RunLoop run_loop;

  // We invoke the tool and inside the completion callback, we synchronously
  // delete the ToolController instance.
  controller_->Invoke(base::BindOnce(
      [](std::unique_ptr<ToolController>* controller, base::RunLoop* loop,
         ToolExecutionResult result) {
        controller->reset();
        loop->Quit();
      },
      &controller_, &run_loop));

  run_loop.Run();

  EXPECT_EQ(controller_, nullptr);
  EXPECT_TRUE(tool_destroyed);
  EXPECT_TRUE(callback_completed_safely);
}

// Tests that deleting the ToolController synchronously inside its validation
// completion callback does not cause a Use-After-Free (UAF) crash.
TEST_F(ToolControllerTest, DeletingControllerInValidationCallbackDoesNotUAF) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  controller_ = std::make_unique<ToolController>(this);

  std::unique_ptr<ActorToolRequest> request = MakeSuccessfulActorToolRequest();

  base::RunLoop run_loop;

  // We validate the tool and inside the validation callback, we synchronously
  // delete the ToolController instance.
  controller_->CreateToolAndValidate(
      *request, base::BindOnce(
                    [](std::unique_ptr<ToolController>* controller,
                       base::RunLoop* loop, ToolExecutionResult result) {
                      controller->reset();
                      loop->Quit();
                    },
                    &controller_, &run_loop));

  run_loop.Run();

  EXPECT_EQ(controller_, nullptr);
}

// Tests that a tool can be failed during execution with an error code.
TEST_F(ToolControllerTest, FailCurrentToolMidExecution) {
  tool_factory_ = std::make_unique<AsyncActorToolFactory>(profile_.get());

  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  ASSERT_TRUE(validation_future.Get().IsOk());

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());
  controller_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);
  EXPECT_FALSE(invoke_future.IsReady());
  EXPECT_EQ(ToolController::State::kInvoking, controller_->state());

  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            invoke_future.Get().code());
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

// Tests that failing a tool interrupts the observation delay.
TEST_F(ToolControllerTest, FailCurrentToolInterruptsObservationDelay) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{"PageStabilityEnabled", "true"}});
  auto fake_web_state = std::make_unique<web::FakeWebState>();
  fake_web_state->SetLoading(true);
  tool_factory_ = std::make_unique<StabilizingActorToolFactory>(
      profile_.get(), fake_web_state->GetWeakPtr());
  controller_ = std::make_unique<ToolController>(this);

  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  ASSERT_TRUE(validation_future.Get().IsOk());

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());
  // Wait until the observation delay is running.
  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_FALSE(invoke_future.IsReady());
  ASSERT_EQ(ToolController::State::kInvoking, controller_->state());

  const base::TimeTicks fail_time = task_environment_.NowTicks();
  controller_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);

  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            invoke_future.Get().code());
  EXPECT_EQ(fail_time, task_environment_.NowTicks());
}

// Tests that cancelling the tool drops a failure posted before the cancel.
TEST_F(ToolControllerTest, CancelDropsPendingFailCurrentTool) {
  tool_factory_ = std::make_unique<AsyncActorToolFactory>(profile_.get());

  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  ASSERT_TRUE(validation_future.Get().IsOk());

  controller_->Invoke(base::BindOnce([](ToolExecutionResult result) {
    FAIL() << "Callback should not be called when cancelled.";
  }));
  controller_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);
  controller_->Cancel();

  // Flush the posted failure.
  FlushCurrentSequence();
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

// Tests that a task posted for the executing tool runs asynchronously.
TEST_F(ToolControllerTest, PostTaskForActiveToolRunsWhileInvoking) {
  tool_factory_ = std::make_unique<AsyncActorToolFactory>(profile_.get());
  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  ASSERT_TRUE(validation_future.Get().IsOk());
  controller_->Invoke(base::DoNothing());

  base::test::TestFuture<void> task_future;
  controller_->PostTaskForActiveTool(task_future.GetCallback());

  EXPECT_FALSE(task_future.IsReady());
  EXPECT_TRUE(task_future.Wait());
}

// Tests that a task posted while no tool is executing is ignored.
TEST_F(ToolControllerTest, PostTaskForActiveToolIgnoredWhenNotInvoking) {
  tool_factory_ = std::make_unique<AsyncActorToolFactory>(profile_.get());
  bool task_ran = false;
  controller_->PostTaskForActiveTool(
      base::BindLambdaForTesting([&task_ran]() { task_ran = true; }));
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     base::DoNothing());
  ASSERT_EQ(ToolController::State::kValidating, controller_->state());
  controller_->PostTaskForActiveTool(
      base::BindLambdaForTesting([&task_ran]() { task_ran = true; }));

  // Drain the sequence, since ignored work has no observable signal.
  FlushCurrentSequence();
  EXPECT_FALSE(task_ran);
}

// Tests that cancelling the tool drops a task posted before the cancel.
TEST_F(ToolControllerTest, CancelDropsPendingTaskForActiveTool) {
  tool_factory_ = std::make_unique<AsyncActorToolFactory>(profile_.get());
  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  ASSERT_TRUE(validation_future.Get().IsOk());
  controller_->Invoke(base::DoNothing());

  bool task_ran = false;
  controller_->PostTaskForActiveTool(
      base::BindLambdaForTesting([&task_ran]() { task_ran = true; }));
  controller_->Cancel();

  // Drain the sequence, since dropped work has no observable signal.
  FlushCurrentSequence();
  EXPECT_FALSE(task_ran);
}

// Tests that a task posted by the tool from its own `Cancel()` is dropped.
TEST_F(ToolControllerTest, TaskPostedFromCancellingToolDropped) {
  bool task_ran = false;
  tool_factory_ = std::make_unique<AsyncActorToolFactory>(
      profile_.get(), /*cancelled_flag=*/nullptr,
      base::BindLambdaForTesting([this, &task_ran]() {
        controller_->PostTaskForActiveTool(
            base::BindLambdaForTesting([&task_ran]() { task_ran = true; }));
      }));
  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  ASSERT_TRUE(validation_future.Get().IsOk());
  controller_->Invoke(base::DoNothing());

  controller_->Cancel();

  // Drain the sequence, since dropped work has no observable signal.
  FlushCurrentSequence();
  EXPECT_FALSE(task_ran);
}

// Tests that `PostTaskForActiveTool()` forwards both explicit and defaulted
// caller locations.
TEST_F(ToolControllerTest, PostTaskForActiveToolForwardsCallerLocation) {
  tool_factory_ = std::make_unique<AsyncActorToolFactory>(profile_.get());
  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  ASSERT_TRUE(validation_future.Get().IsOk());
  controller_->Invoke(base::DoNothing());

  base::test::TestFuture<std::optional<base::Location>> explicit_future;
  const base::Location expected = FROM_HERE;
  controller_->PostTaskForActiveTool(
      base::BindOnce(&ForwardCurrentTaskLocation,
                     explicit_future.GetCallback()),
      expected);

  const std::optional<base::Location>& explicit_actual = explicit_future.Get();
  ASSERT_TRUE(explicit_actual.has_value());
  EXPECT_EQ(expected, *explicit_actual);

  base::test::TestFuture<std::optional<base::Location>> default_future;
  const base::Location caller = FROM_HERE;
  controller_->PostTaskForActiveTool(base::BindOnce(
      &ForwardCurrentTaskLocation, default_future.GetCallback()));

  const std::optional<base::Location>& default_actual = default_future.Get();
  ASSERT_TRUE(default_actual.has_value());
  EXPECT_STREQ(caller.file_name(), default_actual->file_name());
  EXPECT_STREQ(caller.function_name(), default_actual->function_name());
}

// Tests that cancelling drops a validation result that is posted but not yet
// delivered.
TEST_F(ToolControllerTest, CancelDropsPostedValidationResult) {
  tool_factory_ = std::make_unique<AsyncActorToolFactory>(profile_.get());

  controller_->CreateToolAndValidate(
      *MakeSuccessfulActorToolRequest(),
      base::BindOnce([](ToolExecutionResult result) {
        FAIL() << "Callback should not be called when cancelled.";
      }));

  // Runs only the posted validation, so that its posted result is still pending
  // when the controller is cancelled.
  RunAlreadyPostedTasks();
  ASSERT_EQ(ToolController::State::kInvokable, controller_->state());

  controller_->Cancel();

  // Flushes the posted validation result.
  FlushCurrentSequence();
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

// Tests that cancelling an idle controller drops a result that is posted but
// not yet delivered.
TEST_F(ToolControllerTest, CancelWhenReadyDropsPostedResult) {
  // An action with no case set fails tool creation.
  ActorToolRequest request{optimization_guide::proto::Action()};
  controller_->CreateToolAndValidate(
      request, base::BindOnce([](ToolExecutionResult result) {
        FAIL() << "Callback should not be called when cancelled.";
      }));
  ASSERT_EQ(ToolController::State::kReady, controller_->state());

  controller_->Cancel();

  // Flushes the posted creation failure.
  FlushCurrentSequence();
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

// Test that CreateToolAndValidate logs the tool's DebugString in the
// AggregatedJournal rather than duplicating the generic tool name.
TEST_F(ToolControllerTest, LogsToolDebugStringToJournal) {
  tool_factory_ = std::make_unique<SyncActorToolFactory>(
      profile_.get(), /*tool_destroyed_flag=*/nullptr,
      /*callback_completed_flag=*/nullptr);
  controller_ = std::make_unique<ToolController>(this);
  std::unique_ptr<ActorToolRequest> request = MakeSuccessfulActorToolRequest();

  base::test::TestFuture<ToolExecutionResult> future;
  controller_->CreateToolAndValidate(*request, future.GetCallback());
  ASSERT_TRUE(future.Get().IsOk());

  EXPECT_TRUE(HasJournalEntryWithDetail(*journal_, "Execute Tool: WaitTool",
                                        "tool", "SyncActorTool"));
  controller_->Cancel();
}

// Tests that a reused controller gives each tool its own observation delay.
TEST_F(ToolControllerTest, ReusedForConsecutiveTools) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{"PageStabilityEnabled", "true"}});
  auto fake_web_state = std::make_unique<web::FakeWebState>();
  fake_web_state->SetLoading(true);
  tool_factory_ = std::make_unique<StabilizingActorToolFactory>(
      profile_.get(), fake_web_state->GetWeakPtr());

  // First tool.
  base::test::TestFuture<ToolExecutionResult> first_validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     first_validation_future.GetCallback());
  ASSERT_TRUE(first_validation_future.Get().IsOk());

  base::test::TestFuture<ToolExecutionResult> first_invoke_future;
  controller_->Invoke(first_invoke_future.GetCallback());

  // The observation delay holds the result until it times out.
  task_environment_.FastForwardBy(GetActorObservationDelayTimeout() / 2);
  EXPECT_FALSE(first_invoke_future.IsReady());
  task_environment_.FastForwardBy(GetActorObservationDelayTimeout() / 2);
  EXPECT_TRUE(first_invoke_future.Get().IsOk());
  EXPECT_EQ(ToolController::State::kReady, controller_->state());

  // Second tool, which gets a new observation delay.
  base::test::TestFuture<ToolExecutionResult> second_validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     second_validation_future.GetCallback());
  ASSERT_TRUE(second_validation_future.Get().IsOk());

  base::test::TestFuture<ToolExecutionResult> second_invoke_future;
  controller_->Invoke(second_invoke_future.GetCallback());

  task_environment_.FastForwardBy(GetActorObservationDelayTimeout() / 2);
  EXPECT_FALSE(second_invoke_future.IsReady());
  task_environment_.FastForwardBy(GetActorObservationDelayTimeout() / 2);
  EXPECT_TRUE(second_invoke_future.Get().IsOk());
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

// Tests that `Pause()` and `Resume()` notify the active tool when invoking
// and are no-ops when idle.
TEST_F(ToolControllerTest, PauseAndResumeForwardsToInvokingTool) {
  bool tool_paused = false;
  bool tool_resumed = false;
  tool_factory_ = std::make_unique<AsyncActorToolFactory>(
      profile_.get(), /*cancelled_flag=*/nullptr,
      /*on_cancel=*/base::RepeatingClosure(), &tool_paused, &tool_resumed);

  // Calling Pause/Resume in `kReady` is a no-op.
  controller_->Pause();
  controller_->Resume();
  EXPECT_FALSE(tool_paused);
  EXPECT_FALSE(tool_resumed);

  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  ASSERT_TRUE(validation_future.Get().IsOk());

  controller_->Invoke(base::DoNothing());
  ASSERT_EQ(ToolController::State::kInvoking, controller_->state());

  controller_->Pause();
  EXPECT_TRUE(tool_paused);
  EXPECT_FALSE(tool_resumed);
  controller_->Resume();
  EXPECT_TRUE(tool_resumed);
  controller_->Cancel();
}

// Tests that `Pause()` and `Resume()` suspend and restore the
// `ObservationDelayController` timeout while waiting for page stability.
TEST_F(ToolControllerTest, PauseAndResumeSuspendsObservationDelayTimeout) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{"PageStabilityEnabled", "true"}});
  auto fake_web_state = std::make_unique<web::FakeWebState>();
  fake_web_state->SetLoading(true);
  tool_factory_ = std::make_unique<StabilizingActorToolFactory>(
      profile_.get(), fake_web_state->GetWeakPtr());

  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  ASSERT_TRUE(validation_future.Get().IsOk());

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());

  // Enter observation delay and consume half the timeout budget.
  task_environment_.FastForwardBy(GetActorObservationDelayTimeout() / 2);
  ASSERT_FALSE(invoke_future.IsReady());

  // Pausing prevents the timeout from firing while waiting on the user.
  controller_->Pause();
  task_environment_.FastForwardBy(GetActorObservationDelayTimeout() * 2);
  EXPECT_FALSE(invoke_future.IsReady());

  // Resuming restores the remaining half of the timeout budget.
  controller_->Resume();
  task_environment_.FastForwardBy(GetActorObservationDelayTimeout() / 2 -
                                  base::Milliseconds(1));
  EXPECT_FALSE(invoke_future.IsReady());

  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_TRUE(invoke_future.Get().IsOk());
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

// Tests that if a navigation restarts `ObservationDelayController` while
// `ToolController` is paused, the new observation delay also stays paused until
// `Resume()`.
TEST_F(ToolControllerTest, ObservationDelayRestartedWhilePausedStaysPaused) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{"PageStabilityEnabled", "true"}});
  auto fake_web_state = std::make_unique<web::FakeWebState>();
  fake_web_state->SetLoading(true);
  tool_factory_ = std::make_unique<StabilizingActorToolFactory>(
      profile_.get(), fake_web_state->GetWeakPtr());

  base::test::TestFuture<ToolExecutionResult> validation_future;
  controller_->CreateToolAndValidate(*MakeSuccessfulActorToolRequest(),
                                     validation_future.GetCallback());
  ASSERT_TRUE(validation_future.Get().IsOk());

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());
  FlushCurrentSequence();
  ASSERT_FALSE(invoke_future.IsReady());

  controller_->Pause();

  // Trigger a main-frame navigation so `ToolController` recreates
  // `observation_delayer_` while still paused.
  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);
  fake_web_state->OnNavigationStarted(&context);
  FlushCurrentSequence();

  task_environment_.FastForwardBy(GetActorObservationDelayTimeout() * 2);
  EXPECT_FALSE(invoke_future.IsReady());

  controller_->Resume();
  task_environment_.FastForwardBy(GetActorObservationDelayTimeout());
  EXPECT_TRUE(invoke_future.Get().IsOk());
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

// Tests that `ToolController::Invoke()` passes the tab's cached APC to
// `TimeOfUseValidation()`, aborts before `Execute()` when TOCTOU fails, and
// logs `"TOCTOU Check Failed"` to the journal.
TEST_F(ToolControllerTest, TimeOfUseValidationFailureAbortsExecution) {
  web::FakeWebState fake_web_state;
  ActorTabHelper::CreateForWebState(&fake_web_state);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(&fake_web_state);
  tab_helper->DidObserveContent(BuildAnnotatedPageContent(
      "doc-1", optimization_guide::proto::
                   ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));
  const optimization_guide::proto::AnnotatedPageContent* expected_observation =
      tab_helper->GetLastObservedPageContent();
  ASSERT_NE(expected_observation, nullptr);

  auto mock_tool = std::make_unique<testing::NiceMock<MockActorTool>>(
      fake_web_state.GetWeakPtr());
  EXPECT_CALL(*mock_tool, TimeOfUseValidation(expected_observation, testing::_))
      .WillOnce([](const optimization_guide::proto::AnnotatedPageContent*,
                   ToolExecutionCallback callback) {
        std::move(callback).Run(ToolExecutionResult(
            mojom::ActionResultCode::kFrameLocationChangedSinceObservation));
      });
  EXPECT_CALL(*mock_tool, Execute).Times(0);
  ASSERT_NO_FATAL_FAILURE(CreateAndValidateWithTool(std::move(mock_tool)));

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());

  ToolExecutionResult result = invoke_future.Get();
  EXPECT_EQ(result.code(),
            mojom::ActionResultCode::kFrameLocationChangedSinceObservation);
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
  EXPECT_TRUE(HasJournalEntryWithDetail(*journal_, "TOCTOU Check Failed",
                                        "error",
                                        GetToolExecutionResultMessage(result)));
}

// Tests that an asynchronous `TimeOfUseValidation()` receives `nullptr` when no
// observation is cached, holds the controller in `kPreInvoke` until it
// completes with `Ok()`, proceeds to `Execute()`, and excludes validation time
// from the execution duration histogram.
TEST_F(ToolControllerTest, AsyncTimeOfUseValidationSuccessProceedsToExecute) {
  base::HistogramTester histograms;
  web::FakeWebState fake_web_state;
  ToolExecutionCallback pending_toctou_callback;
  ToolExecutionCallback pending_execute_callback;
  auto mock_tool = std::make_unique<testing::NiceMock<MockActorTool>>(
      fake_web_state.GetWeakPtr());
  EXPECT_CALL(*mock_tool, TimeOfUseValidation(nullptr, testing::_))
      .WillOnce([&](const optimization_guide::proto::AnnotatedPageContent*,
                    ToolExecutionCallback callback) {
        pending_toctou_callback = std::move(callback);
      });
  EXPECT_CALL(*mock_tool, Execute)
      .WillOnce([&](ToolExecutionCallback callback) {
        pending_execute_callback = std::move(callback);
      });
  ASSERT_NO_FATAL_FAILURE(CreateAndValidateWithTool(std::move(mock_tool)));

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());
  ASSERT_TRUE(pending_toctou_callback);
  EXPECT_EQ(ToolController::State::kPreInvoke, controller_->state());
  EXPECT_FALSE(invoke_future.IsReady());

  task_environment_.FastForwardBy(base::Milliseconds(500));
  std::move(pending_toctou_callback).Run(ToolExecutionResult::Ok());
  ASSERT_TRUE(pending_execute_callback);
  EXPECT_EQ(ToolController::State::kInvoking, controller_->state());

  task_environment_.FastForwardBy(base::Milliseconds(50));
  std::move(pending_execute_callback).Run(ToolExecutionResult::Ok());
  EXPECT_TRUE(invoke_future.Get().IsOk());
  EXPECT_EQ(ToolController::State::kReady, controller_->state());

  histograms.ExpectUniqueTimeSample(
      base::StrCat(
          {kIOSActorToolsExecutionDurationPrefixMetricName, "ClickTool"}),
      base::Milliseconds(50), 1);
}

// Tests that calling `Cancel()` while an asynchronous `TimeOfUseValidation()`
// is in flight cancels the tool, returns to `kReady`, and drops any later
// validation callback.
TEST_F(ToolControllerTest,
       CancelDuringAsyncTimeOfUseValidationCancelsToolAndDropsLateCallback) {
  web::FakeWebState fake_web_state;
  ToolExecutionCallback pending_toctou_callback;
  auto mock_tool = std::make_unique<testing::NiceMock<MockActorTool>>(
      fake_web_state.GetWeakPtr());
  EXPECT_CALL(*mock_tool, TimeOfUseValidation(nullptr, testing::_))
      .WillOnce([&](const optimization_guide::proto::AnnotatedPageContent*,
                    ToolExecutionCallback callback) {
        pending_toctou_callback = std::move(callback);
      });
  EXPECT_CALL(*mock_tool, Execute).Times(0);
  EXPECT_CALL(*mock_tool, Cancel).Times(1);
  ASSERT_NO_FATAL_FAILURE(CreateAndValidateWithTool(std::move(mock_tool)));

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());
  ASSERT_TRUE(pending_toctou_callback);
  EXPECT_EQ(ToolController::State::kPreInvoke, controller_->state());

  controller_->Cancel();
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
  EXPECT_FALSE(invoke_future.IsReady());

  // Running the stale TOCTOU callback after `Cancel()` is a no-op.
  std::move(pending_toctou_callback).Run(ToolExecutionResult::Ok());
  FlushCurrentSequence();
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
  EXPECT_FALSE(invoke_future.IsReady());
}

// Tests that calling `Pause()` while an asynchronous `TimeOfUseValidation()` is
// in flight defers `NotifyPaused()` until after `Execute()`, keeps the
// `ObservationDelayController` paused, and pairs it with `NotifyResumed()` on
// `Resume()`.
TEST_F(ToolControllerTest,
       PauseDuringAsyncTimeOfUseValidationNotifiesToolAndPausesDelayer) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{"PageStabilityEnabled", "true"}});
  web::FakeWebState fake_web_state;
  fake_web_state.SetLoading(true);

  ToolExecutionCallback pending_toctou_callback;
  auto mock_tool = std::make_unique<testing::NiceMock<MockActorTool>>(
      fake_web_state.GetWeakPtr());
  {
    testing::InSequence seq;
    EXPECT_CALL(*mock_tool, TimeOfUseValidation(nullptr, testing::_))
        .WillOnce([&](const optimization_guide::proto::AnnotatedPageContent*,
                      ToolExecutionCallback callback) {
          pending_toctou_callback = std::move(callback);
        });
    EXPECT_CALL(*mock_tool, Execute)
        .WillOnce([](ToolExecutionCallback callback) {
          std::move(callback).Run(
              ToolExecutionResult(mojom::ActionResultCode::kOk,
                                  /*requires_page_stabilization=*/true));
        });
    EXPECT_CALL(*mock_tool, NotifyPaused).Times(1);
    EXPECT_CALL(*mock_tool, NotifyResumed).Times(1);
  }
  ASSERT_NO_FATAL_FAILURE(CreateAndValidateWithTool(std::move(mock_tool)));

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());
  ASSERT_TRUE(pending_toctou_callback);
  ASSERT_EQ(ToolController::State::kPreInvoke, controller_->state());

  controller_->Pause();
  std::move(pending_toctou_callback).Run(ToolExecutionResult::Ok());
  FlushCurrentSequence();
  ASSERT_EQ(ToolController::State::kInvoking, controller_->state());
  ASSERT_FALSE(invoke_future.IsReady());

  // The observation delay must remain paused until `Resume()` is called.
  task_environment_.FastForwardBy(GetActorObservationDelayTimeout() * 2);
  EXPECT_FALSE(invoke_future.IsReady());

  controller_->Resume();
  task_environment_.FastForwardBy(GetActorObservationDelayTimeout());
  EXPECT_TRUE(invoke_future.Get().IsOk());
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

// Tests that calling `Pause()` and then `Resume()` while an asynchronous
// `TimeOfUseValidation()` is still in flight leaves the tool unpaused once
// `Execute()` starts without calling `NotifyPaused()` or `NotifyResumed()`.
TEST_F(ToolControllerTest,
       PauseAndResumeDuringAsyncTimeOfUseValidationDoesNotNotifyTool) {
  web::FakeWebState fake_web_state;
  ToolExecutionCallback pending_toctou_callback;
  auto mock_tool = std::make_unique<testing::NiceMock<MockActorTool>>(
      fake_web_state.GetWeakPtr());
  EXPECT_CALL(*mock_tool, TimeOfUseValidation(nullptr, testing::_))
      .WillOnce([&](const optimization_guide::proto::AnnotatedPageContent*,
                    ToolExecutionCallback callback) {
        pending_toctou_callback = std::move(callback);
      });
  EXPECT_CALL(*mock_tool, Execute).WillOnce([](ToolExecutionCallback callback) {
    std::move(callback).Run(ToolExecutionResult::Ok());
  });
  EXPECT_CALL(*mock_tool, NotifyPaused).Times(0);
  EXPECT_CALL(*mock_tool, NotifyResumed).Times(0);
  ASSERT_NO_FATAL_FAILURE(CreateAndValidateWithTool(std::move(mock_tool)));

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());
  ASSERT_TRUE(pending_toctou_callback);
  ASSERT_EQ(ToolController::State::kPreInvoke, controller_->state());

  controller_->Pause();
  controller_->Resume();
  std::move(pending_toctou_callback).Run(ToolExecutionResult::Ok());

  EXPECT_TRUE(invoke_future.Get().IsOk());
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

// Tests that if `Execute()` synchronously destroys `ToolController` after
// `Pause()` arrived during `kPreInvoke`, `PostTimeOfUseValidation()` exits
// safely without touching freed controller state.
TEST_F(ToolControllerTest,
       PauseDuringAsyncTimeOfUseValidationSurvivesControllerDestruction) {
  web::FakeWebState fake_web_state;
  ToolExecutionCallback pending_toctou_callback;
  auto mock_tool = std::make_unique<testing::NiceMock<MockActorTool>>(
      fake_web_state.GetWeakPtr());
  EXPECT_CALL(*mock_tool, TimeOfUseValidation(nullptr, testing::_))
      .WillOnce([&](const optimization_guide::proto::AnnotatedPageContent*,
                    ToolExecutionCallback callback) {
        pending_toctou_callback = std::move(callback);
      });
  EXPECT_CALL(*mock_tool, Execute).WillOnce([&](ToolExecutionCallback) {
    controller_.reset();
  });
  EXPECT_CALL(*mock_tool, NotifyPaused).Times(0);
  ASSERT_NO_FATAL_FAILURE(CreateAndValidateWithTool(std::move(mock_tool)));

  controller_->Invoke(base::DoNothing());
  ASSERT_TRUE(pending_toctou_callback);
  ASSERT_EQ(ToolController::State::kPreInvoke, controller_->state());

  controller_->Pause();
  std::move(pending_toctou_callback).Run(ToolExecutionResult::Ok());
  EXPECT_EQ(controller_, nullptr);
}

// Tests that calling `FailCurrentTool()` while an asynchronous
// `TimeOfUseValidation()` is in flight aborts the tool and drops any later
// validation callback.
TEST_F(ToolControllerTest,
       FailCurrentToolDuringAsyncTimeOfUseValidationDropsLateCallback) {
  web::FakeWebState fake_web_state;
  ToolExecutionCallback pending_toctou_callback;
  auto mock_tool = std::make_unique<testing::NiceMock<MockActorTool>>(
      fake_web_state.GetWeakPtr());
  EXPECT_CALL(*mock_tool, TimeOfUseValidation)
      .WillOnce([&](const optimization_guide::proto::AnnotatedPageContent*,
                    ToolExecutionCallback callback) {
        pending_toctou_callback = std::move(callback);
      });
  EXPECT_CALL(*mock_tool, Execute).Times(0);
  ASSERT_NO_FATAL_FAILURE(CreateAndValidateWithTool(std::move(mock_tool)));

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());
  ASSERT_TRUE(pending_toctou_callback);
  EXPECT_EQ(ToolController::State::kPreInvoke, controller_->state());

  controller_->FailCurrentTool(
      mojom::ActionResultCode::kTriggeredNavigationBlocked);
  EXPECT_EQ(invoke_future.Get().code(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
  EXPECT_EQ(ToolController::State::kReady, controller_->state());

  // Running the stale TOCTOU callback after `FailCurrentTool()` is a no-op.
  std::move(pending_toctou_callback).Run(ToolExecutionResult::Ok());
  FlushCurrentSequence();
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

// Tests that disabling the `kActorToolsTimeOfUseValidationParam` killswitch
// skips `TimeOfUseValidation()` and proceeds directly to `Execute()`.
TEST_F(ToolControllerTest, TimeOfUseValidationSkippedWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{kActorToolsTimeOfUseValidationParam, "false"}});

  web::FakeWebState fake_web_state;
  auto mock_tool = std::make_unique<testing::NiceMock<MockActorTool>>(
      fake_web_state.GetWeakPtr());
  EXPECT_CALL(*mock_tool, TimeOfUseValidation).Times(0);
  EXPECT_CALL(*mock_tool, Execute).WillOnce([](ToolExecutionCallback callback) {
    std::move(callback).Run(ToolExecutionResult::Ok());
  });
  ASSERT_NO_FATAL_FAILURE(CreateAndValidateWithTool(std::move(mock_tool)));

  base::test::TestFuture<ToolExecutionResult> invoke_future;
  controller_->Invoke(invoke_future.GetCallback());

  EXPECT_TRUE(invoke_future.Get().IsOk());
  EXPECT_EQ(ToolController::State::kReady, controller_->state());
}

}  // namespace
}  // namespace actor
