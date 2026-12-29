// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Browser UI tests for the actor task side panel driven by real actuation
// transport protos (`ServerToBrowserPayload`) through
// `ChromeActuationTransportHandlerFactory`, `ActorKeyedService`,
// `ActorTaskUiModelImpl`, and `ActorTaskSidePanelCoordinator`.
//
// Run headlessly on CQ:
//   out/Default/browser_tests --gtest_filter="ActorTaskSidePanelUiTest.*"
//
// Run interactively for local UI inspection (stays open until browser closes):
//   out/Default/browser_tests \
//     --gtest_filter="ActorTaskSidePanelUiTest.InvokeUi_NeedsUser" \
//     --test-launcher-interactive

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/actor/transport/chrome_actuation_transport_handler_factory.h"
#include "chrome/browser/actor/transport/test_support/fake_transport_session.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/test/test_browser_ui.h"
#include "chrome/browser/ui/views/side_panel/actor_task/actor_task_side_panel_coordinator.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_handler.h"
#include "content/public/test/browser_test.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using Control = actor::ActorTaskUiModel::Control;
using Lifecycle = actor::ActorTaskUiModel::Lifecycle;
using UserRequest = actor::UserRequest;

constexpr char kServerTaskId[] = "server-task-1";

std::unique_ptr<net::test_server::HttpResponse> HandleDemoPageRequest(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != "/checkout") {
    return nullptr;
  }
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html; charset=utf-8");
  response->set_content(R"(<!doctype html>
<html>
<head>
  <title>Checkout - Example Store</title>
  <style>
    body { font-family: system-ui, sans-serif; margin: 40px auto; max-width: 680px; color: #202124; }
    .card { border: 1px solid #dadce0; border-radius: 12px; padding: 20px; margin-top: 16px; }
    .row { display: flex; justify-content: space-between; margin: 8px 0; }
    .total { border-top: 1px solid #dadce0; font-weight: 600; padding-top: 12px; margin-top: 12px; }
    button { background: #1a73e8; color: #fff; border: 0; border-radius: 20px; padding: 10px 20px; font-size: 14px; }
  </style>
</head>
<body>
  <h1>Checkout</h1>
  <div class="card">
    <h2>Order summary</h2>
    <div class="row"><span>Wireless headphones</span><span>$129.00</span></div>
    <div class="row"><span>Standard shipping</span><span>Free</span></div>
    <div class="row total"><span>Total</span><span>$129.00</span></div>
  </div>
  <div class="card">
    <h2>Shipping address</h2>
    <p>1600 Amphitheatre Pkwy, Mountain View, CA 94043</p>
    <button type="button">Place order</button>
  </div>
</body>
</html>)");
  return response;
}

class ActorTaskSidePanelUiTest : public UiBrowserTest {
 public:
  ActorTaskSidePanelUiTest() {
    features_.InitWithFeatures({features::kActorTaskUi, features::kGlicActor},
                               {});
  }
  ~ActorTaskSidePanelUiTest() override = default;

  void SetUpOnMainThread() override {
    UiBrowserTest::SetUpOnMainThread();
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleDemoPageRequest));
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL("/checkout")));
    auto* actor_service =
        actor::ActorKeyedService::Get(browser()->GetProfile());
    ASSERT_TRUE(actor_service);
    factory_ = std::make_unique<actor::ChromeActuationTransportHandlerFactory>(
        actor_service);
    handler_ = factory_->OnNewSession(&session_);
    ASSERT_TRUE(handler_);
    if (!IsInteractiveUi()) {
      if (SidePanelUI* side_panel_ui = SidePanelUI::From(browser())) {
        side_panel_ui->SetNoDelaysForTesting(true);
        side_panel_ui->DisableAnimationsForTesting();
      }
    }
  }

  void TearDownOnMainThread() override {
    journey_timer_.Stop();
    handler_.reset();
    // Wait for `ActorKeyedService`'s posted deletion of stopped tasks to run
    // before destroying the policy checker owned by `factory_`.
    base::RunLoop flush_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, flush_loop.QuitClosure());
    flush_loop.Run();
    factory_.reset();
    UiBrowserTest::TearDownOnMainThread();
  }

  // UiBrowserTest:
  void ShowUi(const std::string& name) override {
    current_scenario_ = name;

    ASSERT_NO_FATAL_FAILURE(StartServerTask("Checkout"));

    if (name == "NeedsUser") {
      ASSERT_NO_FATAL_FAILURE(
          PauseServerTask(actor::proto::PauseTaskRequest::YIELD_TO_USER));
    } else if (name == "TaskCompleted") {
      ASSERT_NO_FATAL_FAILURE(
          StopServerTask(actor::proto::StopTaskRequest::TASK_COMPLETED));
    } else if (name == "TaskCancelled") {
      ASSERT_NO_FATAL_FAILURE(
          StopServerTask(actor::proto::StopTaskRequest::USER_CANCELLED));
    } else if (name == "PolicyAborted") {
      ASSERT_NO_FATAL_FAILURE(
          StopServerTask(actor::proto::StopTaskRequest::POLICY_ABORT));
    } else if (name == "FullJourney" && !IsInteractiveUi()) {
      // On CQ, execute all transitions synchronously with no timer.
      ASSERT_NO_FATAL_FAILURE(
          PauseServerTask(actor::proto::PauseTaskRequest::YIELD_TO_USER));
      ASSERT_NO_FATAL_FAILURE(ResumeServerTask());
      ASSERT_NO_FATAL_FAILURE(
          StopServerTask(actor::proto::StopTaskRequest::TASK_COMPLETED));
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
    if (tasks.size() != 1u) {
      ADD_FAILURE() << "Expected 1 task in ActorTaskUiModel, got "
                    << tasks.size();
      return false;
    }

    const auto& task = tasks.front();
    if (current_scenario_ == "StartingTask") {
      EXPECT_EQ(task.lifecycle, Lifecycle::kStarting);
      EXPECT_FALSE(task.user_request.has_value());
      EXPECT_EQ(task.allowed_controls,
                actor::ActorTaskUiModel::Controls({Control::kStop}));
    } else if (current_scenario_ == "NeedsUser") {
      EXPECT_EQ(task.lifecycle, Lifecycle::kNeedsUser);
      EXPECT_TRUE(task.user_request.has_value());
      if (task.user_request.has_value()) {
        EXPECT_EQ(task.user_request->kind, UserRequest::Kind::kActOnPage);
      }
      EXPECT_TRUE(task.allowed_controls.Has(Control::kResume));
    } else if (current_scenario_ == "TaskCompleted" ||
               (current_scenario_ == "FullJourney" && !IsInteractiveUi())) {
      EXPECT_EQ(task.lifecycle, Lifecycle::kSucceeded);
      EXPECT_FALSE(task.user_request.has_value());
      EXPECT_TRUE(task.allowed_controls.empty());
    } else if (current_scenario_ == "TaskCancelled") {
      EXPECT_EQ(task.lifecycle, Lifecycle::kCancelled);
      EXPECT_FALSE(task.user_request.has_value());
      EXPECT_TRUE(task.allowed_controls.empty());
    } else if (current_scenario_ == "PolicyAborted") {
      EXPECT_EQ(task.lifecycle, Lifecycle::kFailed);
      EXPECT_FALSE(task.user_request.has_value());
      EXPECT_TRUE(task.allowed_controls.empty());
    } else if (current_scenario_ == "FullJourney" && IsInteractiveUi()) {
      EXPECT_EQ(task.lifecycle, Lifecycle::kStarting);
    } else {
      ADD_FAILURE() << "Unknown scenario: " << current_scenario_;
      return false;
    }
    return !testing::Test::HasFailure();
  }

  void WaitForUserDismissal() override {
    // Start interactive step playback only after `VerifyUi()` has verified the
    // initial state, and post commands without spinning nested RunLoops inside
    // `WaitForBrowserToClose()`.
    if (current_scenario_ == "FullJourney") {
      journey_step_ = 0;
      journey_timer_.Start(
          FROM_HERE, base::Seconds(2),
          base::BindRepeating(&ActorTaskSidePanelUiTest::AdvanceJourneyStep,
                              base::Unretained(this)));
    }
    ui_test_utils::WaitForBrowserToClose(browser());
    journey_timer_.Stop();
  }

 protected:
  // Starts a server task from a Gemini conversation, so its client allows
  // every control.
  void StartServerTask(std::string_view title) {
    actor::proto::ServerToBrowserPayload payload;
    payload.mutable_start_task()->set_task_title(std::string(title));
    payload.mutable_start_task()
        ->mutable_conversation_context()
        ->mutable_gemini()
        ->set_conversation_id("conversation");
    const auto* reply = SendFromServer(std::move(payload));
    ASSERT_TRUE(reply);
    ASSERT_EQ(reply->start_task().status(),
              actor::proto::StartTaskResponse::STATUS_OK);
  }

  void PauseServerTask(actor::proto::PauseTaskRequest::Reason reason) {
    actor::proto::ServerToBrowserPayload payload;
    payload.mutable_pause_task()->set_reason(reason);
    const auto* reply = SendFromServer(std::move(payload));
    ASSERT_TRUE(reply);
    ASSERT_EQ(reply->pause_task().status(),
              actor::proto::PauseTaskResponse::STATUS_OK);
  }

  void ResumeServerTask() {
    actor::proto::ServerToBrowserPayload payload;
    payload.mutable_resume_task();
    const auto* reply = SendFromServer(std::move(payload));
    ASSERT_TRUE(reply);
    ASSERT_EQ(reply->resume_task().status(),
              actor::proto::ResumeTaskResponse::STATUS_OK);
  }

  void StopServerTask(actor::proto::StopTaskRequest::Reason reason) {
    actor::proto::ServerToBrowserPayload payload;
    payload.mutable_stop_task()->set_reason(reason);
    const auto* reply = SendFromServer(std::move(payload));
    ASSERT_TRUE(reply);
    ASSERT_EQ(reply->stop_task().status(),
              actor::proto::StopTaskResponse::STATUS_OK);
  }

 private:
  // Non-blocking send used by `journey_timer_` inside `WaitForUserDismissal()`
  // to avoid spinning a nested `base::RunLoop` while `WaitForBrowserToClose()`
  // is active.
  void PostFromServer(actor::proto::ServerToBrowserPayload payload) {
    payload.set_task_id(kServerTaskId);
    payload.set_request_id(
        base::StrCat({"req_", base::NumberToString(++request_count_)}));
    handler_->OnMessage(stream_transport::PayloadType::kActuation,
                        payload.SerializeAsString());
  }

  const actor::proto::BrowserToServerPayload* SendFromServer(
      actor::proto::ServerToBrowserPayload payload) {
    const std::string request_id =
        base::StrCat({"req_", base::NumberToString(++request_count_)});
    payload.set_task_id(kServerTaskId);
    payload.set_request_id(request_id);
    const size_t sent_before = session_.sent_messages().size();
    handler_->OnMessage(stream_transport::PayloadType::kActuation,
                        payload.SerializeAsString());
    session_.WaitForSentMessages(sent_before + 1);
    EXPECT_EQ(session_.sent_messages().size(), sent_before + 1);
    if (session_.sent_messages().size() <= sent_before) {
      return nullptr;
    }
    const auto& reply = session_.sent_messages().back();
    EXPECT_EQ(reply.request_id(), request_id);
    return &reply;
  }

  void AdvanceJourneyStep() {
    switch (journey_step_++) {
      case 0: {
        actor::proto::ServerToBrowserPayload payload;
        payload.mutable_pause_task()->set_reason(
            actor::proto::PauseTaskRequest::YIELD_TO_USER);
        PostFromServer(std::move(payload));
        break;
      }
      case 1: {
        actor::proto::ServerToBrowserPayload payload;
        payload.mutable_resume_task();
        PostFromServer(std::move(payload));
        break;
      }
      case 2: {
        actor::proto::ServerToBrowserPayload payload;
        payload.mutable_stop_task()->set_reason(
            actor::proto::StopTaskRequest::TASK_COMPLETED);
        PostFromServer(std::move(payload));
        journey_timer_.Stop();
        break;
      }
      default:
        journey_timer_.Stop();
        break;
    }
  }

  base::test::ScopedFeatureList features_;
  std::unique_ptr<actor::ChromeActuationTransportHandlerFactory> factory_;
  actor::FakeTransportSession session_;
  std::unique_ptr<stream_transport::TransportHandler> handler_;
  std::string current_scenario_;
  base::RepeatingTimer journey_timer_;
  int journey_step_ = 0;
  int request_count_ = 0;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelUiTest, InvokeUi_StartingTask) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelUiTest, InvokeUi_NeedsUser) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelUiTest, InvokeUi_TaskCompleted) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelUiTest, InvokeUi_FullJourney) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelUiTest, InvokeUi_TaskCancelled) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelUiTest, InvokeUi_PolicyAborted) {
  ShowAndVerifyUi();
}

}  // namespace
