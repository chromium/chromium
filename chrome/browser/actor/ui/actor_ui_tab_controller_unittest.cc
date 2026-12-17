// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/ui/actor_ui_tab_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/ui/actor_border_view_controller.h"
#include "chrome/browser/actor/ui/actor_ui_metrics_types.h"
#include "chrome/browser/actor/ui/actor_ui_tab_controller_interface.h"
#include "chrome/browser/actor/ui/actor_ui_window_controller.h"
#include "chrome/browser/actor/ui/states/actor_overlay_state.h"
#include "chrome/browser/actor/ui/states/handoff_button_state.h"
#include "chrome/browser/actor/ui/test_support/mock_handoff_button_controller.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/frame/mock_immersive_mode_controller.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/test_renderer_host.h"
#include "content/test/test_web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/views/controls/webview/webview.h"

namespace actor::ui {
namespace {
using ::tabs::MockTabInterface;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::MockFunction;
using ::testing::Return;
using ::testing::ReturnRef;

class MockWebContents : public content::TestWebContents {
 public:
  explicit MockWebContents(content::BrowserContext* browser_context);
  ~MockWebContents() override;

  static std::unique_ptr<MockWebContents> Create(
      content::BrowserContext* browser_context) {
    auto mock_web_contents = std::make_unique<MockWebContents>(browser_context);
    mock_web_contents->Init(
        CreateParams(browser_context,
                     content::SiteInstance::Create(browser_context)),
        blink::FramePolicy());
    return mock_web_contents;
  }

  MOCK_METHOD(base::ScopedClosureRunner,
              IncrementCapturerCount,
              (const gfx::Size&, bool, bool, bool),
              (override));
};

MockWebContents::MockWebContents(content::BrowserContext* browser_context)
    : TestWebContents(browser_context) {}

MockWebContents::~MockWebContents() = default;

ACTION(ReturnNewScopedClosureRunner) {
  return base::ScopedClosureRunner(base::DoNothing());
}

class ActorUiTabControllerTest : public ChromeRenderViewHostTestHarness {
 public:
  ActorUiTabControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kGlicActorUi,
                               {{features::kGlicActorUiHandoffButtonName,
                                 "true"},
                                {features::kGlicActorUiOverlayName, "true"}}},
                              {features::kGlicActor, {}},
                              {features::kGlicActorPolicyControlExemption, {}}},
        /*disabled_features=*/{});
  }
  ~ActorUiTabControllerTest() override = default;

  // testing::Test:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    ON_CALL(mock_tab_, GetProfile).WillByDefault(Return(profile()));
    ON_CALL(mock_tab_, GetBrowserWindowInterface())
        .WillByDefault(Return(&mock_browser_window_interface_));
    ON_CALL(mock_tab_, GetUnownedUserDataHost())
        .WillByDefault(::testing::ReturnRef(user_data_host_));
    ON_CALL(mock_browser_window_interface_, GetProfile())
        .WillByDefault(Return(static_cast<TestingProfile*>(browser_context())));
    ON_CALL(mock_browser_window_interface_, GetUnownedUserDataHost)
        .WillByDefault(ReturnRef(user_data_host_));

    immersive_mode_controller_ =
        std::make_unique<MockImmersiveModeController>(user_data_host_);
    ON_CALL(*immersive_mode_controller(), IsEnabled())
        .WillByDefault(Return(false));

    window_controller_ = std::make_unique<ActorUiWindowController>(
        &mock_browser_window_interface_,
        std::vector<std::pair<views::WebView*, ActorOverlayWebView*>>{});

    border_view_controller_ = std::make_unique<ActorBorderViewController>(
        &mock_browser_window_interface_);

    auto mock_web_contents = MockWebContents::Create(browser_context());
    mock_web_contents_ = mock_web_contents.get();
    SetContents(std::move(mock_web_contents));

    ON_CALL(mock_tab_, GetContents).WillByDefault(Return(mock_web_contents_));
    ON_CALL(mock_tab_, IsSelected).WillByDefault(Return(true));
    ON_CALL(mock_tab_, CanShowModalUI()).WillByDefault(Return(true));
    ON_CALL(mock_tab_, RegisterModalUIChanged)
        .WillByDefault(
            [this](base::RepeatingCallback<void(tabs::TabInterface*)> cb) {
              modal_ui_changed_callback_ = cb;
              return base::CallbackListSubscription();
            });
    ON_CALL(*mock_web_contents_, IncrementCapturerCount)
        .WillByDefault(ReturnNewScopedClosureRunner());

    actor_ui_tab_controller_ = std::make_unique<ActorUiTabController>(
        mock_tab_, actor_keyed_service());

    mock_handoff_button_controller_ =
        std::make_unique<MockHandoffButtonController>(
            /*anchor_view=*/nullptr, /*window_controller*/ nullptr);
    handoff_button_controller_registration_ =
        actor_ui_tab_controller_->RegisterHandoffButtonController(
            mock_handoff_button_controller_.get());

    // Creates task for testing.
    actor_keyed_service()->GetSurfaceRegistry().OnTabCreated(mock_tab_);
    task_id_ = actor_keyed_service()->CreateTaskForTesting();
    base::RunLoop loop;
    actor_keyed_service()->GetTask(task_id_)->AddActorSurface(
        ActorSurfaceHandle::From(mock_tab_.GetHandle()),
        /*stop_task_on_detach=*/true,
        base::BindLambdaForTesting([&](::actor::mojom::ActionResultPtr result) {
          EXPECT_TRUE(IsOk(*result));
          loop.Quit();
        }));
    loop.Run();

    SetUpDefaultHandoffButtonExpectations();
    SetUpDefaultOverlayExpectations();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {TestingProfile::TestingFactory{
        ActorKeyedServiceFactory::GetInstance(),
        base::BindOnce(&ActorUiTabControllerTest::BuildActorKeyedService,
                       base::Unretained(this))}};
  }

  ActorKeyedServiceFake* actor_keyed_service() {
    return static_cast<ActorKeyedServiceFake*>(
        ActorKeyedService::Get(profile()));
  }

  std::unique_ptr<KeyedService> BuildActorKeyedService(
      content::BrowserContext* context) const {
    Profile* profile = Profile::FromBrowserContext(context);
    return std::make_unique<ActorKeyedServiceFake>(profile);
  }

  ActorUiTabControllerInterface* tab_controller() {
    return actor_ui_tab_controller_.get();
  }

  MockHandoffButtonController* handoff_button_controller() {
    return mock_handoff_button_controller_.get();
  }

  ActorBorderViewController* actor_border_view_controller() {
    return border_view_controller_.get();
  }

  MockImmersiveModeController* immersive_mode_controller() {
    return immersive_mode_controller_.get();
  }

  void TearDown() override {
    border_view_controller_.reset();
    actor_ui_tab_controller_.reset();
    mock_handoff_button_controller_.reset();
    window_controller_.reset();
    immersive_mode_controller_.reset();

    testing::Mock::VerifyAndClear(&mock_tab_);
    mock_web_contents_ = nullptr;
    content::RenderViewHostTestHarness::TearDown();
  }

  TaskId task_id() { return task_id_; }

  MockTabInterface& mock_tab() { return mock_tab_; }

  void Debounce() {
    task_environment()->FastForwardBy(
        features::kGlicActorUiDebounceTimer.Get() + base::Milliseconds(1));
  }

 protected:
  // Sets the default ON_CALL action for the mock handoff button controller.
  // This ensures that any test calling UpdateState will automatically run the
  // barrier closure, preventing timeouts.
  void SetUpDefaultHandoffButtonExpectations() {
    ON_CALL(*handoff_button_controller(), UpdateState)
        .WillByDefault(
            [](const HandoffButtonState&, bool, base::OnceClosure callback) {
              std::move(callback).Run();
            });
  }

  // Subscribes a mock callback to overlay state changes and sets its default
  // ON_CALL action. This ensures the barrier closure passed via the
  // notification is always run, preventing timeouts.
  void SetUpDefaultOverlayExpectations() {
    overlay_subscription_ =
        tab_controller()->RegisterActorOverlayStateChange(base::BindRepeating(
            [](base::WeakPtr<ActorUiTabControllerTest> test, bool visibility,
               ActorOverlayState state, base::OnceClosure callback) {
              if (!test) {
                return;
              }
              test->mock_overlay_callback_.Call(visibility, state,
                                                std::move(callback));
            },
            weak_factory_.GetWeakPtr()));

    ON_CALL(mock_overlay_callback_, Call)
        .WillByDefault([](bool, ActorOverlayState, base::OnceClosure callback) {
          std::move(callback).Run();
        });
  }

  MockFunction<void(bool, ActorOverlayState, base::OnceClosure)>
      mock_overlay_callback_;

  const base::RepeatingCallback<void(tabs::TabInterface*)>&
  modal_ui_changed_callback() const {
    return modal_ui_changed_callback_;
  }

 private:
  ::ui::UnownedUserDataHost user_data_host_;
  base::RepeatingCallback<void(tabs::TabInterface*)> modal_ui_changed_callback_;
  MockTabInterface mock_tab_;
  MockBrowserWindowInterface mock_browser_window_interface_;
  std::unique_ptr<MockImmersiveModeController> immersive_mode_controller_;
  std::unique_ptr<ActorUiWindowController> window_controller_;
  base::test::ScopedFeatureList scoped_feature_list_;
  raw_ptr<MockWebContents> mock_web_contents_ = nullptr;
  TaskId task_id_;
  std::unique_ptr<ActorUiTabController> actor_ui_tab_controller_;
  std::unique_ptr<MockHandoffButtonController> mock_handoff_button_controller_;
  std::unique_ptr<ActorBorderViewController> border_view_controller_;
  base::ScopedClosureRunner overlay_subscription_;
  base::ScopedClosureRunner handoff_button_controller_registration_;
  base::WeakPtrFactory<ActorUiTabControllerTest> weak_factory_{this};
};

// Records `OnTaskTakenOver()` calls.
class RecordingTakeOverFlowDelegate final : public ActorFlowDelegate {
 public:
  // ActorFlowDelegate:
  void OnTaskTakenOver(TaskId task_id, tabs::TabHandle tab_handle) override {
    ++takeover_count_;
    takeover_task_id_ = task_id;
    takeover_tab_handle_ = tab_handle;
  }

  base::WeakPtr<ActorFlowDelegate> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

  int takeover_count() const { return takeover_count_; }
  TaskId takeover_task_id() const { return takeover_task_id_; }
  tabs::TabHandle takeover_tab_handle() const { return takeover_tab_handle_; }

 private:
  int takeover_count_ = 0;
  TaskId takeover_task_id_;
  tabs::TabHandle takeover_tab_handle_;
  base::WeakPtrFactory<RecordingTakeOverFlowDelegate> weak_ptr_factory_{this};
};

TEST_F(ActorUiTabControllerTest, SetActorTaskStatePaused_SetsStateCorrectly) {
  tab_controller()->SetActorTaskPaused();
  EXPECT_EQ(actor_keyed_service()->GetTask(task_id())->GetState(),
            ActorTask::State::kPausedByUser);
}

class ActorUiTabControllerFlowDelegateTest : public ActorUiTabControllerTest {
 protected:
  // Replaces the fixture's task with one acting on `mock_tab()` whose flow
  // delegate is `flow_delegate`.
  TaskId CreateTaskWithFlowDelegate(ActorFlowDelegate& flow_delegate) {
    actor_keyed_service()->StopTask(task_id(),
                                    ActorTask::StoppedReason::kTaskComplete);
    ActorTaskOptions options;
    options.flow_delegate = flow_delegate.GetWeakPtr();
    TaskId delegated_task_id =
        actor_keyed_service()->CreateTaskWithOptionsForTesting(
            TestTaskSourceInfo(), NoEnterprisePolicyChecker(),
            std::move(options));
    base::test::TestFuture<mojom::ActionResultPtr> add_tab_future;
    actor_keyed_service()
        ->GetTask(delegated_task_id)
        ->AddActorSurface(ActorSurfaceHandle::From(mock_tab().GetHandle()),
                          /*stop_task_on_detach=*/true,
                          add_tab_future.GetCallback());
    EXPECT_TRUE(IsOk(*add_tab_future.Get()));
    return delegated_task_id;
  }
};

TEST_F(ActorUiTabControllerFlowDelegateTest,
       SetActorTaskPausedTakesOverAndNotifiesFlowDelegate) {
  RecordingTakeOverFlowDelegate flow_delegate;
  TaskId delegated_task_id = CreateTaskWithFlowDelegate(flow_delegate);

  tab_controller()->SetActorTaskPaused();

  ActorTask* task = actor_keyed_service()->GetTask(delegated_task_id);
  EXPECT_EQ(task->GetState(), ActorTask::State::kPausedByUser);
  EXPECT_TRUE(task->IsTakenOver());
  EXPECT_EQ(flow_delegate.takeover_count(), 1);
  EXPECT_EQ(flow_delegate.takeover_task_id(), delegated_task_id);
  EXPECT_EQ(flow_delegate.takeover_tab_handle(), mock_tab().GetHandle());

  actor_keyed_service()->StopTask(delegated_task_id,
                                  ActorTask::StoppedReason::kTaskComplete);
}

TEST_F(ActorUiTabControllerFlowDelegateTest,
       SetActorTaskPausedAfterFlowDelegateDestroyedStillPauses) {
  auto flow_delegate = std::make_unique<RecordingTakeOverFlowDelegate>();
  TaskId delegated_task_id = CreateTaskWithFlowDelegate(*flow_delegate);
  flow_delegate.reset();

  tab_controller()->SetActorTaskPaused();

  ActorTask* task = actor_keyed_service()->GetTask(delegated_task_id);
  EXPECT_EQ(task->GetState(), ActorTask::State::kPausedByUser);
  EXPECT_TRUE(task->IsTakenOver());
  actor_keyed_service()->StopTask(delegated_task_id,
                                  ActorTask::StoppedReason::kTaskComplete);
}

TEST_F(ActorUiTabControllerTest, SetActorTaskStateResume_SetsStateCorrectly) {
  // Must pause before resume.
  tab_controller()->SetActorTaskPaused();
  tab_controller()->SetActorTaskResume();
  EXPECT_EQ(actor_keyed_service()->GetTask(task_id())->GetState(),
            ActorTask::State::kReflecting);
}

TEST_F(ActorUiTabControllerTest,
       SetActorTaskStateResume_UninterruptsUserControlledInterrupt) {
  ActorTask* task = actor_keyed_service()->GetTask(task_id());
  task->SetState(ActorTask::State::kReflecting);
  task->Interrupt(/*retain_user_control=*/true,
                  ActorTask::InterruptReason::kWaitingUserTakeOver);
  ASSERT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);

  tab_controller()->SetActorTaskResume();
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_EQ(task->GetInterruptReason(), std::nullopt);
}

TEST_F(ActorUiTabControllerTest,
       SetActorTaskStateResume_DoesNotUninterruptActorControlledInterrupt) {
  ActorTask* task = actor_keyed_service()->GetTask(task_id());
  task->SetState(ActorTask::State::kReflecting);
  task->Interrupt(/*retain_user_control=*/false,
                  ActorTask::InterruptReason::kWaitingUserConfirmation);
  ASSERT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);

  tab_controller()->SetActorTaskResume();
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(task->GetInterruptReason(),
            ActorTask::InterruptReason::kWaitingUserConfirmation);
}

TEST_F(ActorUiTabControllerTest,
       UpdateButtonVisibility_TrueWhenTabIsSelectedAndButtonActive) {
  HandoffButtonState handoff_button_state(
      true, HandoffButtonState::ControlOwnership::kActor);
  // Expect UpdateState to be called with is_visible set to true.
  EXPECT_CALL(*handoff_button_controller(),
              UpdateState(handoff_button_state, true, _));

  UiTabState ui_tab_state(ActorOverlayState(), handoff_button_state);
  tab_controller()->OnUiTabStateChange(ui_tab_state, base::DoNothing());
}

TEST_F(ActorUiTabControllerTest, UpdateButtonVisibility_FalseWhenModalUIShown) {
  HandoffButtonState handoff_button_state(
      true, HandoffButtonState::ControlOwnership::kActor);
  UiTabState ui_tab_state(ActorOverlayState(), handoff_button_state);

  ON_CALL(mock_tab(), CanShowModalUI()).WillByDefault(Return(false));
  EXPECT_CALL(*handoff_button_controller(),
              UpdateState(handoff_button_state, /*is_visible=*/false, _));

  tab_controller()->OnUiTabStateChange(ui_tab_state, base::DoNothing());
}

TEST_F(ActorUiTabControllerTest,
       UpdateButtonVisibility_RespondsToModalUIChanged) {
  HandoffButtonState handoff_button_state(
      true, HandoffButtonState::ControlOwnership::kActor);
  UiTabState ui_tab_state(ActorOverlayState(), handoff_button_state);
  tab_controller()->OnUiTabStateChange(ui_tab_state, base::DoNothing());

  ASSERT_TRUE(modal_ui_changed_callback());

  // Modal UI is shown on active tab (CanShowModalUI returns false).
  ON_CALL(mock_tab(), CanShowModalUI()).WillByDefault(Return(false));
  EXPECT_CALL(*handoff_button_controller(),
              UpdateState(handoff_button_state, /*is_visible=*/false, _));
  modal_ui_changed_callback().Run(&mock_tab());

  // Modal UI closes on active tab (CanShowModalUI returns true).
  ON_CALL(mock_tab(), CanShowModalUI()).WillByDefault(Return(true));
  EXPECT_CALL(*handoff_button_controller(),
              UpdateState(handoff_button_state, /*is_visible=*/true, _));
  modal_ui_changed_callback().Run(&mock_tab());
}

TEST_F(ActorUiTabControllerTest,
       UpdateButtonVisibility_ButtonHidesWhenClientIsInControl) {
  HandoffButtonState prev_client_control_state(
      false, HandoffButtonState::ControlOwnership::kActor);
  UiTabState prev_ui_tab_state(ActorOverlayState(), prev_client_control_state);
  tab_controller()->OnUiTabStateChange(prev_ui_tab_state, base::DoNothing());
  HandoffButtonState client_control_state(
      false, HandoffButtonState::ControlOwnership::kClient);

  EXPECT_CALL(*handoff_button_controller(),
              UpdateState(client_control_state, /*is_visible=*/false, _));

  UiTabState new_ui_tab_state(ActorOverlayState(), client_control_state);
  tab_controller()->OnUiTabStateChange(new_ui_tab_state, base::DoNothing());
}

TEST_F(ActorUiTabControllerTest, BorderGlowChangesOnUiTabStateChange) {
  MockFunction<void(tabs::TabInterface*, bool)> callback;
  auto subscription =
      actor_border_view_controller()->AddOnActorBorderGlowUpdatedCallback(
          base::BindRepeating(
              &testing::MockFunction<void(tabs::TabInterface*, bool)>::Call,
              base::Unretained(&callback)));

  HandoffButtonState handoff_button_state(
      true, HandoffButtonState::ControlOwnership::kActor);
  ActorOverlayState actor_overlay_state{.is_active = true};
  UiTabState ui_tab_state_glow_on(
      actor_overlay_state, handoff_button_state,
      /*tab_indicator_visible=*/TabIndicatorStatus::kNone,
      /*border_glow_visible=*/true);

  EXPECT_CALL(callback, Call(&mock_tab(), true));
  tab_controller()->OnUiTabStateChange(ui_tab_state_glow_on, base::DoNothing());

  testing::Mock::VerifyAndClearExpectations(&callback);

  UiTabState ui_tab_state_glow_off(
      actor_overlay_state, handoff_button_state,
      /*tab_indicator_visible=*/TabIndicatorStatus::kNone,
      /*border_glow_visible=*/false);
  EXPECT_CALL(callback, Call(&mock_tab(), false));
  tab_controller()->OnUiTabStateChange(ui_tab_state_glow_off,
                                       base::DoNothing());

  testing::Mock::VerifyAndClearExpectations(&callback);

  // Test that the glow is not shown when the tab is not selected.
  ON_CALL(mock_tab(), IsSelected).WillByDefault(Return(false));
  EXPECT_CALL(callback, Call(&mock_tab(), false));
  tab_controller()->OnUiTabStateChange(ui_tab_state_glow_on, base::DoNothing());
}

TEST_F(ActorUiTabControllerTest, TabIndicatorChangesOnUiTabStateChange) {
  MockFunction<void(TabIndicatorStatus)> callback;
  auto subscription =
      tab_controller()->RegisterActorTabIndicatorStateChangedCallback(
          base::BindRepeating(
              &testing::MockFunction<void(TabIndicatorStatus)>::Call,
              base::Unretained(&callback)));

  UiTabState ui_tab_state_dynamic(
      ActorOverlayState(), HandoffButtonState(),
      /*tab_indicator=*/TabIndicatorStatus::kDynamic,
      /*border_glow_visible=*/false);
  EXPECT_CALL(callback, Call(TabIndicatorStatus::kDynamic));
  tab_controller()->OnUiTabStateChange(ui_tab_state_dynamic, base::DoNothing());
  testing::Mock::VerifyAndClearExpectations(&callback);

  UiTabState ui_tab_state_static(ActorOverlayState(), HandoffButtonState(),
                                 /*tab_indicator=*/TabIndicatorStatus::kStatic,
                                 /*border_glow_visible=*/false);
  EXPECT_CALL(callback, Call(TabIndicatorStatus::kStatic));
  tab_controller()->OnUiTabStateChange(ui_tab_state_static, base::DoNothing());
  testing::Mock::VerifyAndClearExpectations(&callback);

  UiTabState ui_tab_state_none(ActorOverlayState(), HandoffButtonState(),
                               /*tab_indicator=*/TabIndicatorStatus::kNone,
                               /*border_glow_visible=*/false);
  EXPECT_CALL(callback, Call(TabIndicatorStatus::kNone));
  tab_controller()->OnUiTabStateChange(ui_tab_state_none, base::DoNothing());
  testing::Mock::VerifyAndClearExpectations(&callback);
}

TEST_F(ActorUiTabControllerTest,
       OnUiTabStateChange_SameStateRunsCallbackOnceAndDoesNotUpdateState) {
  ActorOverlayState actor_overlay_state{.is_active = true};
  HandoffButtonState handoff_button_state(
      /*is_active=*/true,
      /*control_ownership=*/HandoffButtonState::ControlOwnership::kActor);
  UiTabState ui_tab_state(actor_overlay_state, handoff_button_state);

  EXPECT_CALL(*handoff_button_controller(),
              UpdateState(handoff_button_state, /*is_visible=*/true, _));

  base::test::TestFuture<bool> future1;
  tab_controller()->OnUiTabStateChange(ui_tab_state, future1.GetCallback());
  EXPECT_TRUE(future1.Get());

  // On second call, the callback should be run and the state shouldn't be
  // updated.
  EXPECT_CALL(*handoff_button_controller(),
              UpdateState(handoff_button_state, /*is_visible=*/true, _))
      .Times(0);

  base::test::TestFuture<bool> future2;
  tab_controller()->OnUiTabStateChange(ui_tab_state, future2.GetCallback());
  EXPECT_TRUE(future2.Get());
}

TEST_F(ActorUiTabControllerTest, OnUiTabStateChange_CallsCallbacks) {
  HandoffButtonState handoff_button_state(
      true, HandoffButtonState::ControlOwnership::kActor);
  UiTabState ui_tab_state(ActorOverlayState(), handoff_button_state);

  base::test::TestFuture<bool> future1;
  tab_controller()->OnUiTabStateChange(ui_tab_state, future1.GetCallback());
  EXPECT_TRUE(future1.Get());

  // Creates a new state to trigger another update ui call.
  handoff_button_state.is_active = false;
  UiTabState ui_tab_state1(ActorOverlayState(), handoff_button_state);

  base::test::TestFuture<bool> future2;
  tab_controller()->OnUiTabStateChange(ui_tab_state1, future2.GetCallback());
  EXPECT_TRUE(future2.Get());

  handoff_button_state.is_active = true;
  UiTabState ui_tab_state2(ActorOverlayState(), handoff_button_state);
  tab_controller()->OnUiTabStateChange(ui_tab_state2,
                                       base::OnceCallback<void(bool)>());
}

TEST_F(ActorUiTabControllerTest, SetScrimBackgroundOnHoverChanges) {
  int callback_count = 0;
  auto* mock_handoff_button_controller = handoff_button_controller();

  std::vector<base::ScopedClosureRunner> subscriptions;
  ON_CALL(*mock_handoff_button_controller, IsHovering())
      .WillByDefault(Return(false));
  subscriptions.push_back(
      tab_controller()->RegisterActorOverlayBackgroundChange(
          base::BindLambdaForTesting([&callback_count](bool is_visible) {
            callback_count++;
            EXPECT_TRUE(is_visible);
          })));
  tab_controller()->OnOverlayHoverStatusChanged(/*is_hovering=*/true);
  Debounce();
  EXPECT_EQ(callback_count, 1);

  ON_CALL(*mock_handoff_button_controller, IsHovering())
      .WillByDefault(Return(true));
  tab_controller()->OnHandoffButtonHoverStatusChanged();
  tab_controller()->OnOverlayHoverStatusChanged(/*is_hovering=*/true);
  Debounce();
  EXPECT_EQ(callback_count, 1);

  ON_CALL(*mock_handoff_button_controller, IsHovering())
      .WillByDefault(Return(true));
  tab_controller()->OnOverlayHoverStatusChanged(/*is_hovering=*/false);
  Debounce();
  EXPECT_EQ(callback_count, 1);
  subscriptions.clear();
  callback_count = 0;

  ON_CALL(*mock_handoff_button_controller, IsHovering())
      .WillByDefault(Return(false));
  subscriptions.push_back(
      tab_controller()->RegisterActorOverlayBackgroundChange(
          base::BindLambdaForTesting([&callback_count](bool is_visible) {
            callback_count++;
            EXPECT_FALSE(is_visible);
          })));
  tab_controller()->OnHandoffButtonHoverStatusChanged();
  tab_controller()->OnOverlayHoverStatusChanged(/*is_hovering=*/false);
  Debounce();
  EXPECT_EQ(callback_count, 1);

  ON_CALL(*mock_handoff_button_controller, IsHovering())
      .WillByDefault(Return(false));
  tab_controller()->OnOverlayHoverStatusChanged(/*is_hovering=*/false);
  tab_controller()->OnHandoffButtonHoverStatusChanged();
  Debounce();
  EXPECT_EQ(callback_count, 1);
  subscriptions.clear();
}

TEST_F(ActorUiTabControllerTest, SetScrimBackgroundOnFocusChanges) {
  int callback_count = 0;
  auto* mock_handoff_button_controller = handoff_button_controller();

  std::vector<base::ScopedClosureRunner> subscriptions;

  ON_CALL(*mock_handoff_button_controller, IsHovering())
      .WillByDefault(Return(false));
  ON_CALL(*mock_handoff_button_controller, IsFocused())
      .WillByDefault(Return(false));

  subscriptions.push_back(
      tab_controller()->RegisterActorOverlayBackgroundChange(
          base::BindLambdaForTesting([&callback_count](bool is_visible) {
            callback_count++;
            EXPECT_TRUE(is_visible);
          })));

  ON_CALL(*mock_handoff_button_controller, IsFocused())
      .WillByDefault(Return(true));
  tab_controller()->OnHandoffButtonFocusStatusChanged();
  Debounce();
  EXPECT_EQ(callback_count, 1);

  subscriptions.clear();
  callback_count = 0;

  subscriptions.push_back(
      tab_controller()->RegisterActorOverlayBackgroundChange(
          base::BindLambdaForTesting([&callback_count](bool is_visible) {
            callback_count++;
            EXPECT_FALSE(is_visible);
          })));

  ON_CALL(*mock_handoff_button_controller, IsFocused())
      .WillByDefault(Return(false));
  tab_controller()->OnHandoffButtonFocusStatusChanged();
  Debounce();
  EXPECT_EQ(callback_count, 1);
}

TEST_F(ActorUiTabControllerTest, From_RecordsHistogramWhenTabDoesNotExist) {
  base::HistogramTester histogram_tester;
  ActorUiTabControllerInterface::From(nullptr);
  histogram_tester.ExpectBucketCount(
      "Actor.Ui.TabController.Error",
      ActorUiTabControllerError::kRequestedForNonExistentTab, 1);
}

// TODO(crbug.com/489697430): Test times out flakily under Asan and UBSan.
#if defined(ADDRESS_SANITIZER) || defined(UNDEFINED_SANITIZER)
#define MAYBE_RegisterNullCallbackDeathTest \
  DISABLED_RegisterNullCallbackDeathTest
#else
#define MAYBE_RegisterNullCallbackDeathTest RegisterNullCallbackDeathTest
#endif
TEST_F(ActorUiTabControllerTest, MAYBE_RegisterNullCallbackDeathTest) {
  EXPECT_DEATH_IF_SUPPORTED(
      (void)tab_controller()->RegisterActorOverlayStateChange(
          ActorUiTabControllerInterface::ActorOverlayStateChangeCallback()),
      "");
  EXPECT_DEATH_IF_SUPPORTED(
      (void)tab_controller()->RegisterActorOverlayBackgroundChange(
          ActorUiTabControllerInterface::
              ActorOverlayBackgroundChangeCallback()),
      "");
  EXPECT_DEATH_IF_SUPPORTED(
      (void)tab_controller()->RegisterActorTabIndicatorStateChangedCallback(
          ActorUiTabControllerInterface::
              ActorTabIndicatorStateChangedCallback()),
      "");
}

// TODO(crbug.com/489701578): Test times out flakily under Asan and UBSan.
#if defined(ADDRESS_SANITIZER) || defined(UNDEFINED_SANITIZER)
#define MAYBE_RegisterCallbackWhileRegisteredDeathTest \
  DISABLED_RegisterCallbackWhileRegisteredDeathTest
#else
#define MAYBE_RegisterCallbackWhileRegisteredDeathTest \
  RegisterCallbackWhileRegisteredDeathTest
#endif
TEST_F(ActorUiTabControllerTest,
       MAYBE_RegisterCallbackWhileRegisteredDeathTest) {
  auto valid_overlay_state_cb =
      base::BindRepeating([](bool, ActorOverlayState, base::OnceClosure) {});
  auto valid_overlay_bg_cb = base::BindRepeating([](bool) {});
  auto valid_tab_indicator_cb = base::BindRepeating([](TabIndicatorStatus) {});

  // The test fixture's SetUpDefaultOverlayExpectations() method already
  // registers a default overlay callback. This verifies that attempting to
  // register a second callback triggers the CHECK failure.
  EXPECT_DEATH_IF_SUPPORTED(
      (void)tab_controller()->RegisterActorOverlayStateChange(
          valid_overlay_state_cb),
      "");

  auto runner1 = tab_controller()->RegisterActorOverlayBackgroundChange(
      valid_overlay_bg_cb);
  EXPECT_DEATH_IF_SUPPORTED(
      (void)tab_controller()->RegisterActorOverlayBackgroundChange(
          valid_overlay_bg_cb),
      "");

  auto runner2 =
      tab_controller()->RegisterActorTabIndicatorStateChangedCallback(
          valid_tab_indicator_cb);
  EXPECT_DEATH_IF_SUPPORTED(
      (void)tab_controller()->RegisterActorTabIndicatorStateChangedCallback(
          valid_tab_indicator_cb),
      "");
}

TEST_F(ActorUiTabControllerTest, PropagatesMouseTargetToCallback) {
  ActorOverlayState actor_overlay_state;
  actor_overlay_state.is_active = true;
  actor_overlay_state.mouse_target = gfx::Point(123, 456);

  HandoffButtonState handoff_button_state;
  UiTabState ui_tab_state(actor_overlay_state, handoff_button_state);

  EXPECT_CALL(mock_overlay_callback_, Call(/*visibility=*/true, _, _))
      .WillOnce([](bool visibility, ActorOverlayState state,
                   base::OnceClosure callback) {
        EXPECT_TRUE(state.mouse_target.has_value());
        EXPECT_EQ(state.mouse_target.value(), gfx::Point(123, 456));
        std::move(callback).Run();
      });

  base::test::TestFuture<bool> future;
  tab_controller()->OnUiTabStateChange(ui_tab_state, future.GetCallback());
  EXPECT_TRUE(future.Wait());
}

TEST_F(ActorUiTabControllerTest,
       SetCursorChipTextNotifiesChangesWithoutOverlayStateUpdate) {
  std::vector<std::string> chip_texts;
  base::ScopedClosureRunner subscription =
      tab_controller()->RegisterCursorChipTextChange(
          base::BindLambdaForTesting([&](const std::string& text) {
            // The stored text is updated before the callback runs.
            EXPECT_EQ(tab_controller()->GetCursorChipText(), text);
            chip_texts.push_back(text);
          }));
  // A text change must not replay the stored mouse move or click.
  EXPECT_CALL(mock_overlay_callback_, Call).Times(0);

  tab_controller()->SetCursorChipText("Searching");
  tab_controller()->SetCursorChipText("Searching");
  tab_controller()->SetCursorChipText("");

  EXPECT_THAT(chip_texts, ElementsAre("Searching", ""));
  EXPECT_EQ(tab_controller()->GetCursorChipText(), "");
  testing::Mock::VerifyAndClearExpectations(&mock_overlay_callback_);
}

}  // namespace
}  // namespace actor::ui
