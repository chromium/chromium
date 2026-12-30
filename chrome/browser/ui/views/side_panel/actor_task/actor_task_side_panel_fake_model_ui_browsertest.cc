// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Browser UI tests for the actor task side panel backed by
// `FakeActorTaskUiModel`, covering worklog updates and pre-protocol UI states
// (confirmation, sign-in, reply, multi-task) without non-testonly CLI switches.
//
// Worklog and user-request scenarios live here until their backing protos and
// model bridge land, at which point they should migrate onto
// `ActorTaskSidePanelUiTest`, leaving this fixture for pure UI edge cases
// (such as multi-task ordering) and future pre-protocol states.
//
// Run headlessly on CQ:
//   out/Default/browser_tests \
//     --gtest_filter="ActorTaskSidePanelFakeModelUiTest.*"
//
// Run interactively for local UI development (stays open until browser closes):
//   out/Default/browser_tests \
//     --gtest_filter="ActorTaskSidePanelFakeModelUiTest.InvokeUi_Reply" \
//     --test-launcher-interactive

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/actor/task_ui/test/fake_actor_task_ui_model.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/test/test_browser_ui.h"
#include "chrome/browser/ui/views/side_panel/actor_task/actor_task_side_panel_coordinator.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_test.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using Control = actor::ActorTaskUiModel::Control;
using Controls = actor::ActorTaskUiModel::Controls;
using Lifecycle = actor::ActorTaskUiModel::Lifecycle;
using TaskUiId = actor::ActorTaskUiModel::TaskUiId;
using TaskView = actor::ActorTaskUiModel::TaskView;
using UserRequest = actor::UserRequest;

constexpr auto kWorklogSteps = std::to_array<std::string_view>({
    "Navigating to account security settings",
    "Generating a new password",
    "Saving updated credentials",
});

std::unique_ptr<net::test_server::HttpResponse> HandleDemoPageRequest(
    const net::test_server::HttpRequest& request) {
  std::string_view content;
  if (request.relative_url == "/groceries") {
    content = R"(<!doctype html>
<html>
<head>
  <title>Cart - Example Groceries</title>
  <style>
    body { font-family: system-ui, sans-serif; margin: 40px auto; max-width: 680px; color: #202124; }
    .card { border: 1px solid #dadce0; border-radius: 12px; padding: 20px; margin-top: 16px; }
    .row { display: flex; justify-content: space-between; margin: 8px 0; }
  </style>
</head>
<body>
  <h1>Delivery cart</h1>
  <div class="card">
    <div class="row"><span>Organic milk (1 gal)</span><span>$5.49</span></div>
    <div class="row"><span>Sourdough bread</span><span>$4.99</span></div>
    <div class="row"><span>Fresh berries</span><span>$6.29</span></div>
  </div>
</body>
</html>)";
  } else if (request.relative_url == "/account-security") {
    content = R"(<!doctype html>
<html>
<head>
  <title>Security Settings - Example Account</title>
  <style>
    body { font-family: system-ui, sans-serif; margin: 40px auto; max-width: 680px; color: #202124; }
    .card { border: 1px solid #dadce0; border-radius: 12px; padding: 20px; margin-top: 16px; }
    label { display: block; font-size: 13px; color: #5f6368; margin-top: 12px; }
    input { width: 100%; box-sizing: border-box; padding: 8px 10px; margin-top: 4px; border: 1px solid #dadce0; border-radius: 6px; }
  </style>
</head>
<body>
  <h1>Account security</h1>
  <div class="card">
    <h2>Update password</h2>
    <label>Current password<input type="password" value="••••••••••••" readonly></label>
    <label>New password<input type="password" value="••••••••••••••••" readonly></label>
  </div>
</body>
</html>)";
  } else {
    return nullptr;
  }
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html; charset=utf-8");
  response->set_content(content);
  return response;
}

class ActorTaskSidePanelFakeModelUiTest : public UiBrowserTest {
 public:
  ActorTaskSidePanelFakeModelUiTest() {
    features_.InitWithFeatures({features::kActorTaskUi, features::kGlicActor},
                               {});
  }
  ~ActorTaskSidePanelFakeModelUiTest() override = default;

  void SetUpInProcessBrowserTestFixture() override {
    UiBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&ActorTaskSidePanelFakeModelUiTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void SetUpOnMainThread() override {
    UiBrowserTest::SetUpOnMainThread();
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleDemoPageRequest));
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(fake_model_);
    auto* actor_service =
        actor::ActorKeyedService::Get(browser()->GetProfile());
    ASSERT_TRUE(actor_service);
    EXPECT_EQ(actor_service->GetActorTaskUiModel(), fake_model_.get());
    if (!IsInteractiveUi()) {
      if (SidePanelUI* side_panel_ui = SidePanelUI::From(browser())) {
        side_panel_ui->SetNoDelaysForTesting(true);
        side_panel_ui->DisableAnimationsForTesting();
      }
    }
  }

  void TearDownOnMainThread() override {
    worklog_timer_.Stop();
    fake_model_ = nullptr;
    UiBrowserTest::TearDownOnMainThread();
  }

  // UiBrowserTest:
  void ShowUi(const std::string& name) override {
    current_scenario_ = name;
    const std::string_view demo_path =
        name == "Reply" ? "/groceries" : "/account-security";
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL(demo_path)));

    if (name == "Worklog") {
      TaskView view;
      view.caller_id = "auto_password_change";
      view.title = "Change password";
      view.lifecycle = Lifecycle::kRunning;
      view.allowed_controls =
          actor::FakeActorTaskUiModel::DefaultControlsForLifecycle(
              Lifecycle::kRunning);
      worklog_task_id_ = fake_model_->AddTask(std::move(view));
      worklog_step_ = 0;
      // Seed the first worklog step immediately so interactive launches and
      // screenshots show live task progress right away.
      AdvanceWorklogStep();

      if (!IsInteractiveUi()) {
        for (size_t i = worklog_step_; i <= kWorklogSteps.size(); ++i) {
          AdvanceWorklogStep();
        }
      }
    } else if (name == "Confirmation") {
      TaskView view;
      view.caller_id = "auto_password_change";
      view.title = "Change password";
      view.lifecycle = Lifecycle::kRunning;
      const TaskUiId id = fake_model_->AddTask(std::move(view));
      fake_model_->AppendWorklog(id, "Ready to submit new password");
      fake_model_->SetUserRequest(
          id,
          UserRequest{.kind = UserRequest::Kind::kConfirmation,
                      .title = "Approve password update",
                      .message = "Approve submitting the updated password?"},
          Controls({Control::kStop}));
    } else if (name == "SignIn") {
      TaskView view;
      view.caller_id = "auto_password_change";
      view.title = "Change password";
      view.lifecycle = Lifecycle::kRunning;
      const TaskUiId id = fake_model_->AddTask(std::move(view));
      fake_model_->AppendWorklog(id, "Reached sign-in prompt");
      fake_model_->SetUserRequest(
          id,
          UserRequest{.kind = UserRequest::Kind::kSignIn,
                      .title = "Sign in to continue",
                      .message = "Sign in to your account to continue.",
                      .options = {"alex@example.com", "alex.work@example.com"}},
          Controls({Control::kStop, Control::kTakeOver, Control::kResume}));
    } else if (name == "Reply") {
      TaskView view;
      view.caller_id = "gemini";
      view.title = "Order groceries";
      view.lifecycle = Lifecycle::kRunning;
      const TaskUiId id = fake_model_->AddTask(std::move(view));
      fake_model_->AppendWorklog(id, "Found two saved addresses");
      fake_model_->SetUserRequest(
          id,
          UserRequest{.kind = UserRequest::Kind::kReply,
                      .title = "Choose shipping address",
                      .message = "Which shipping address should I use?",
                      .options = {"123 Main St", "456 Market St"},
                      .allows_free_text = true},
          Controls({Control::kStop}));
    } else if (name == "MultiTask") {
      const base::Time now = base::Time::Now();

      TaskView completed;
      completed.caller_id = "auto_password_change";
      completed.title = "Update account password";
      completed.lifecycle = Lifecycle::kSucceeded;
      completed.outcome_code = "password_updated";
      completed.start_time = now - base::Minutes(5);
      fake_model_->AddTask(std::move(completed));

      TaskView needs_user;
      needs_user.caller_id = "gemini";
      needs_user.title = "Complete checkout";
      needs_user.lifecycle = Lifecycle::kRunning;
      needs_user.start_time = now - base::Minutes(2);
      const TaskUiId needs_user_id =
          fake_model_->AddTask(std::move(needs_user));
      fake_model_->SetUserRequest(
          needs_user_id,
          UserRequest{.kind = UserRequest::Kind::kConfirmation,
                      .title = "Confirm checkout",
                      .message = "Confirm checkout total?"},
          Controls({Control::kStop}));

      TaskView running;
      running.caller_id = "auto_password_change";
      running.title = "Review security settings";
      running.lifecycle = Lifecycle::kRunning;
      running.allowed_controls =
          actor::FakeActorTaskUiModel::DefaultControlsForLifecycle(
              Lifecycle::kRunning);
      running.start_time = now;
      const TaskUiId running_id = fake_model_->AddTask(std::move(running));
      fake_model_->AppendWorklog(running_id, "Updating security settings");
    }

    auto* coordinator = ActorTaskSidePanelCoordinator::From(browser());
    ASSERT_TRUE(coordinator);
    auto* side_panel_ui = SidePanelUI::From(browser());
    ASSERT_TRUE(side_panel_ui);
    coordinator->Show();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return side_panel_ui->IsSidePanelEntryShowing(
          SidePanelEntryKey(SidePanelEntryId::kActorTask));
    }));
  }

  bool VerifyUi() override {
    auto* side_panel_ui = SidePanelUI::From(browser());
    if (!side_panel_ui ||
        !side_panel_ui->IsSidePanelEntryShowing(
            SidePanelEntryKey(SidePanelEntryId::kActorTask))) {
      ADD_FAILURE() << "Expected actor task side panel to be showing.";
      return false;
    }

    auto* actor_service =
        actor::ActorKeyedService::Get(browser()->GetProfile());
    if (!actor_service) {
      ADD_FAILURE() << "Expected ActorKeyedService to exist.";
      return false;
    }
    auto* model = actor_service->GetActorTaskUiModel();
    if (!model) {
      ADD_FAILURE() << "Expected ActorTaskUiModel to exist.";
      return false;
    }
    const auto tasks = model->GetTasks();

    if (current_scenario_ == "MultiTask") {
      EXPECT_EQ(tasks.size(), 3u);
      if (tasks.size() == 3u) {
        EXPECT_EQ(tasks[0].lifecycle, Lifecycle::kRunning);
        EXPECT_EQ(tasks[1].lifecycle, Lifecycle::kNeedsUser);
        ExpectAnswerableUserRequest(tasks[1].user_request,
                                    UserRequest::Kind::kConfirmation,
                                    "Confirm checkout");
        EXPECT_EQ(tasks[2].lifecycle, Lifecycle::kSucceeded);
        EXPECT_EQ(tasks[2].outcome_code, "password_updated");
      }
      return !testing::Test::HasFailure();
    }

    if (tasks.size() != 1u) {
      ADD_FAILURE() << "Expected 1 task in ActorTaskUiModel, got "
                    << tasks.size();
      return false;
    }

    const auto& task = tasks.front();
    if (current_scenario_ == "Worklog") {
      if (IsInteractiveUi()) {
        EXPECT_EQ(task.lifecycle, Lifecycle::kRunning);
        EXPECT_EQ(task.worklog.size(), 1u);
      } else {
        EXPECT_EQ(task.lifecycle, Lifecycle::kSucceeded);
        EXPECT_EQ(task.worklog.size(), kWorklogSteps.size());
        EXPECT_EQ(task.outcome_code, "password_updated");
        EXPECT_TRUE(task.allowed_controls.empty());
      }
    } else if (current_scenario_ == "Confirmation") {
      EXPECT_EQ(task.lifecycle, Lifecycle::kNeedsUser);
      ExpectAnswerableUserRequest(task.user_request,
                                  UserRequest::Kind::kConfirmation,
                                  "Approve password update");
      EXPECT_EQ(task.allowed_controls, Controls({Control::kStop}));
    } else if (current_scenario_ == "SignIn") {
      EXPECT_EQ(task.lifecycle, Lifecycle::kNeedsUser);
      ExpectAnswerableUserRequest(task.user_request, UserRequest::Kind::kSignIn,
                                  "Sign in to continue",
                                  {"alex@example.com", "alex.work@example.com"});
      EXPECT_TRUE(task.allowed_controls.Has(Control::kTakeOver));
      EXPECT_TRUE(task.allowed_controls.Has(Control::kResume));
    } else if (current_scenario_ == "Reply") {
      EXPECT_EQ(task.lifecycle, Lifecycle::kNeedsUser);
      ExpectAnswerableUserRequest(task.user_request, UserRequest::Kind::kReply,
                                  "Choose shipping address",
                                  {"123 Main St", "456 Market St"},
                                  /*allows_free_text=*/true);
      EXPECT_EQ(task.allowed_controls, Controls({Control::kStop}));
    } else {
      ADD_FAILURE() << "Unknown scenario: " << current_scenario_;
      return false;
    }
    return !testing::Test::HasFailure();
  }

  static void ExpectAnswerableUserRequest(
      const std::optional<UserRequest>& request,
      UserRequest::Kind kind,
      std::string_view title,
      std::vector<std::string> options = {},
      bool allows_free_text = false) {
    EXPECT_TRUE(request.has_value());
    if (!request.has_value()) {
      return;
    }
    EXPECT_FALSE(request->id.is_null());
    EXPECT_EQ(request->kind, kind);
    EXPECT_EQ(request->title, title);
    EXPECT_EQ(request->options, options);
    EXPECT_EQ(request->allows_free_text, allows_free_text);
  }

  void WaitForUserDismissal() override {
    // Continue interactive worklog playback from the remaining steps after
    // `VerifyUi()` has verified the initial state.
    if (current_scenario_ == "Worklog") {
      worklog_timer_.Start(
          FROM_HERE, base::Seconds(2),
          base::BindRepeating(
              &ActorTaskSidePanelFakeModelUiTest::AdvanceWorklogStep,
              base::Unretained(this)));
    }
    ui_test_utils::WaitForBrowserToClose(browser());
    worklog_timer_.Stop();
  }

 private:
  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(
                     &ActorTaskSidePanelFakeModelUiTest::BuildActorKeyedService,
                     base::Unretained(this)));
  }

  std::unique_ptr<KeyedService> BuildActorKeyedService(
      content::BrowserContext* context) {
    auto service = std::make_unique<actor::ActorKeyedService>(
        Profile::FromBrowserContext(context));
    auto fake_model = std::make_unique<actor::FakeActorTaskUiModel>();
    fake_model_ = fake_model.get();
    service->SetActorTaskUiModelForTesting(std::move(fake_model));
    return service;
  }

  void AdvanceWorklogStep() {
    if (worklog_step_ < kWorklogSteps.size()) {
      fake_model_->AppendWorklog(worklog_task_id_,
                                 std::string(kWorklogSteps[worklog_step_++]));
      return;
    }
    fake_model_->SetLifecycle(worklog_task_id_, Lifecycle::kSucceeded,
                              "password_updated");
    worklog_timer_.Stop();
  }

  base::test::ScopedFeatureList features_;
  base::CallbackListSubscription create_services_subscription_;
  raw_ptr<actor::FakeActorTaskUiModel> fake_model_ = nullptr;
  std::string current_scenario_;
  TaskUiId worklog_task_id_;
  base::RepeatingTimer worklog_timer_;
  size_t worklog_step_ = 0;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelFakeModelUiTest, InvokeUi_Worklog) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelFakeModelUiTest,
                       InvokeUi_Confirmation) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelFakeModelUiTest, InvokeUi_SignIn) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelFakeModelUiTest, InvokeUi_Reply) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelFakeModelUiTest, InvokeUi_MultiTask) {
  ShowAndVerifyUi();
}

}  // namespace
