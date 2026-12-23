// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/actor/transport/chrome_actuation_transport_handler_factory.h"
#include "chrome/browser/actor/transport/test_support/fake_transport_session.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/actor_switches.h"
#include "components/actor/core/task_id.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_handler.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {
namespace {

class ActorKeyedServiceAdapterUserConfirmationBrowserTest
    : public ActorToolsTest {
 public:
  ActorKeyedServiceAdapterUserConfirmationBrowserTest()
      : ActorKeyedServiceAdapterUserConfirmationBrowserTest(
            std::vector<base::test::FeatureRefAndParams>{}) {}

  explicit ActorKeyedServiceAdapterUserConfirmationBrowserTest(
      const std::vector<base::test::FeatureRefAndParams>&
          additional_enabled_features) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kGlicActor, {}},
        {kActorTransportUserConfirmationYield, {}},
        {kGlicCrossOriginNavigationGating,
         {{kGlicConfirmNavigationToNewOrigins.name, "false"}}},
    };
    for (const auto& feature : additional_enabled_features) {
      enabled_features.push_back(feature);
    }
    scoped_feature_list_.InitWithFeaturesAndParameters(
        enabled_features, /*disabled_features=*/{});
  }
  ~ActorKeyedServiceAdapterUserConfirmationBrowserTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ActorToolsTest::SetUpCommandLine(command_line);
    // Mark `b.com` as a sensitive site so cross-origin navigations to `b.com`
    // prompt via `RequestToShowUserConfirmationDialog(..., true)`.
    command_line->AppendSwitchASCII(switches::kActorSensitiveSites,
                                    "https://b.com");
  }

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());

    factory_ = std::make_unique<ChromeActuationTransportHandlerFactory>(
        &actor_keyed_service());
    session_ = std::make_unique<FakeTransportSession>();
    handler_ = factory_->OnNewSession(session_.get());
    ASSERT_TRUE(handler_);
    next_message_index_ = 0;
  }

  void TearDownOnMainThread() override {
    handler_.reset();
    session_.reset();
    ActorToolsTest::TearDownOnMainThread();
    factory_.reset();
  }

 protected:
  void SendDownstream(const proto::ServerToBrowserPayload& downstream) {
    handler_->OnMessage(stream_transport::PayloadType::kActuation,
                        downstream.SerializeAsString());
  }

  proto::BrowserToServerPayload TakeNextMessage() {
    session_->WaitForSentMessages(next_message_index_ + 1);
    if (session_->sent_messages().size() <= next_message_index_) {
      ADD_FAILURE() << "Timed out waiting for sent message "
                    << next_message_index_;
      return {};
    }
    return session_->sent_messages()[next_message_index_++];
  }

  void StartTransportTaskBoundToActiveTab(std::string_view server_task_id) {
    proto::ServerToBrowserPayload downstream;
    downstream.set_task_id(std::string(server_task_id));
    downstream.set_request_id("req_start");
    proto::TargetSurface* surface =
        downstream.mutable_start_task()->add_target_surfaces();
    surface->set_tab_id(
        ActorSurfaceHandle::From(active_tab()->GetHandle()).raw_value());
    surface->set_execution_mode(proto::TargetSurface::HEADED);

    SendDownstream(downstream);
    const proto::BrowserToServerPayload start_reply = TakeNextMessage();
    ASSERT_TRUE(start_reply.has_start_task());
    ASSERT_EQ(start_reply.start_task().status(),
              proto::StartTaskResponse::STATUS_OK);
  }

  void SendNavigateAction(
      std::string_view server_task_id,
      std::string_view request_id,
      const GURL& url,
      proto::ObservationConfig::ObservationLevel level =
          proto::ObservationConfig::OBSERVATION_LEVEL_NONE) {
    proto::ServerToBrowserPayload downstream;
    downstream.set_task_id(std::string(server_task_id));
    downstream.set_request_id(std::string(request_id));
    proto::PerformActionsRequest* act = downstream.mutable_perform_actions();
    act->mutable_observation_config()->set_level(level);
    auto* nav = act->add_actions()->mutable_navigate();
    nav->set_tab_id(
        ActorSurfaceHandle::From(active_tab()->GetHandle()).raw_value());
    nav->set_url(url.spec());
    SendDownstream(downstream);
  }

  void SendZeroWaitAction(std::string_view server_task_id,
                          std::string_view request_id) {
    proto::ServerToBrowserPayload downstream;
    downstream.set_task_id(std::string(server_task_id));
    downstream.set_request_id(std::string(request_id));
    proto::PerformActionsRequest* act = downstream.mutable_perform_actions();
    act->mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    act->add_actions()->mutable_wait()->set_wait_time_ms(0);
    SendDownstream(downstream);
  }

  void SendUserConfirmationResolve(
      std::string_view server_task_id,
      std::string_view request_id,
      std::string_view yield_id,
      bool permission_granted,
      proto::ObservationConfig::ObservationLevel level =
          proto::ObservationConfig::OBSERVATION_LEVEL_NONE) {
    proto::ServerToBrowserPayload resolve;
    resolve.set_task_id(std::string(server_task_id));
    resolve.set_request_id(std::string(request_id));
    resolve.mutable_resolve_yield()->set_yield_id(std::string(yield_id));
    resolve.mutable_resolve_yield()->mutable_observation_config()->set_level(
        level);
    resolve.mutable_resolve_yield()
        ->mutable_user_confirmation()
        ->set_permission_granted(permission_granted);
    SendDownstream(resolve);
  }

  ActorTask* GetTransportTaskForActiveTab() {
    return actor_keyed_service().GetTaskFromActorSurface(
        ActorSurfaceHandle::From(active_tab()->GetHandle()));
  }

  void WaitForDuration(base::TimeDelta duration) {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), duration);
    run_loop.Run();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<ChromeActuationTransportHandlerFactory> factory_;
  std::unique_ptr<FakeTransportSession> session_;
  std::unique_ptr<stream_transport::TransportHandler> handler_;
  size_t next_message_index_ = 0;
};

class ActorKeyedServiceAdapterUserConfirmationNavigateTimeoutBrowserTest
    : public ActorKeyedServiceAdapterUserConfirmationBrowserTest {
 public:
  // Use a larger timeout on sanitizer/debug builds so navigation has headroom.
#if defined(ADDRESS_SANITIZER) || defined(MEMORY_SANITIZER) || \
    defined(THREAD_SANITIZER) || !defined(NDEBUG)
  static constexpr int kNavigateTimeoutSeconds = 5;
#else
  static constexpr int kNavigateTimeoutSeconds = 2;
#endif
  static constexpr base::TimeDelta kNavigateTimeout =
      base::Seconds(kNavigateTimeoutSeconds);

  ActorKeyedServiceAdapterUserConfirmationNavigateTimeoutBrowserTest()
      : ActorKeyedServiceAdapterUserConfirmationBrowserTest(
            /*additional_enabled_features=*/{
                {kActorNavigateToolTimeout,
                 {{kActorNavigateToolTimeoutParam.name,
                   base::NumberToString(kNavigateTimeoutSeconds) + "s"}}},
            }) {}
  ~ActorKeyedServiceAdapterUserConfirmationNavigateTimeoutBrowserTest()
      override = default;
};

// Verifies that yielding a NavigateTool navigation to a sensitive origin
// freezes the navigate timeout timer, preserves `!has_yield_screenshot()` and a
// ~24h expiry, and commits with fresh post-commit observations on approval.
IN_PROC_BROWSER_TEST_F(
    ActorKeyedServiceAdapterUserConfirmationNavigateTimeoutBrowserTest,
    NavigateToolToSensitiveSiteSurvivesNavigateTimeoutAndCommits) {
  static constexpr base::TimeDelta kPostTimeoutWait =
      kNavigateTimeout + base::Seconds(1);
  static_assert(kPostTimeoutWait > kNavigateTimeout);
  base::HistogramTester histogram_tester;
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  const GURL sensitive_url =
      embedded_https_test_server().GetURL("b.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  StartTransportTaskBoundToActiveTab("task-allow");
  const base::Time request_time = base::Time::Now();
  SendNavigateAction("task-allow", "req_nav", sensitive_url);

  const proto::BrowserToServerPayload yield_msg = TakeNextMessage();
  const base::Time after_yield_time = base::Time::Now();
  EXPECT_EQ(yield_msg.request_id(), "req_nav");
  ASSERT_TRUE(yield_msg.has_perform_actions());
  EXPECT_EQ(yield_msg.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER)
      << "action_status_code="
      << yield_msg.perform_actions().action_status_code();
  ASSERT_TRUE(yield_msg.perform_actions().has_user_yield());
  const proto::UserYield& user_yield = yield_msg.perform_actions().user_yield();
  EXPECT_FALSE(user_yield.has_yield_screenshot());
  ASSERT_TRUE(user_yield.has_user_confirmation());
  ASSERT_TRUE(user_yield.user_confirmation().has_sensitive_site());
  EXPECT_EQ(user_yield.user_confirmation().sensitive_site().navigation_origin(),
            url::Origin::Create(sensitive_url).Serialize());

  const base::Time expiration = base::Time::FromSecondsSinceUnixEpoch(
      user_yield.expiration_timestamp_sec());
  EXPECT_GE(expiration, request_time + base::Hours(24) - base::Seconds(1));
  EXPECT_LE(expiration, after_yield_time + base::Hours(24));

  // Wait past `kActorNavigateToolTimeout` to confirm the yield freezes the
  // NavigateTool timeout timer and does not emit a premature response.
  WaitForDuration(kPostTimeoutWait);
  EXPECT_EQ(session_->sent_messages().size(), next_message_index_);
  ActorTask* task = GetTransportTaskForActiveTab();
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(task->GetInterruptReason(),
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);

  // Approve and request APC observations to verify
  // `BrowserObservation.current_url`.
  SendUserConfirmationResolve(
      "task-allow", "req_resolve", user_yield.yield_id(),
      /*permission_granted=*/true,
      proto::ObservationConfig::OBSERVATION_LEVEL_APC_ONLY);

  const proto::BrowserToServerPayload resolve_reply = TakeNextMessage();
  EXPECT_EQ(resolve_reply.request_id(), "req_resolve");
  ASSERT_TRUE(resolve_reply.has_resolve_yield());
  EXPECT_EQ(resolve_reply.resolve_yield().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  const proto::PerformActionsResponse& act_reply =
      resolve_reply.resolve_yield().perform_actions();
  EXPECT_EQ(act_reply.status(), proto::PerformActionsResponse::STATUS_OK);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), sensitive_url);
  ASSERT_EQ(act_reply.observations_size(), 1);
  EXPECT_EQ(act_reply.observations(0).current_url(), sensitive_url.spec());

  histogram_tester.ExpectUniqueSample(
      "Actor.NavigationGating.PermissionGranted", true, 1);
}

// Verifies that an approved sensitive origin is cached in OriginGatingCache so
// revisiting it within the same task succeeds without a second confirmation
// prompt.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceAdapterUserConfirmationBrowserTest,
                       ApprovedOriginCachedInOriginGatingCacheSkipsReprompt) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  const GURL sensitive_url =
      embedded_https_test_server().GetURL("b.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  StartTransportTaskBoundToActiveTab("task-cache");

  // 1. First navigation to `b.com` prompts and gets approved.
  SendNavigateAction("task-cache", "req_nav_1", sensitive_url);
  const proto::BrowserToServerPayload yield_msg = TakeNextMessage();
  ASSERT_EQ(yield_msg.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER)
      << "action_status_code="
      << yield_msg.perform_actions().action_status_code();
  SendUserConfirmationResolve(
      "task-cache", "req_resolve",
      yield_msg.perform_actions().user_yield().yield_id(),
      /*permission_granted=*/true);
  const proto::BrowserToServerPayload resolve_reply = TakeNextMessage();
  ASSERT_EQ(resolve_reply.resolve_yield().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  ASSERT_EQ(web_contents()->GetLastCommittedURL(), sensitive_url);

  // 2. Navigate back to `example.com`.
  SendNavigateAction("task-cache", "req_nav_2", start_url);
  const proto::BrowserToServerPayload back_reply = TakeNextMessage();
  EXPECT_EQ(back_reply.request_id(), "req_nav_2");
  ASSERT_TRUE(back_reply.has_perform_actions());
  EXPECT_EQ(back_reply.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  ASSERT_EQ(web_contents()->GetLastCommittedURL(), start_url);

  // 3. Navigate to `b.com` again -> cached approval skips re-prompting.
  SendNavigateAction("task-cache", "req_nav_3", sensitive_url);
  const proto::BrowserToServerPayload revisit_reply = TakeNextMessage();
  EXPECT_EQ(revisit_reply.request_id(), "req_nav_3");
  ASSERT_TRUE(revisit_reply.has_perform_actions());
  EXPECT_EQ(revisit_reply.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_FALSE(revisit_reply.perform_actions().has_user_yield());
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), sensitive_url);
}

// Verifies that denying a sensitive-site navigation cancels only that
// navigation, leaves the task alive for subsequent actions, and is not cached.
IN_PROC_BROWSER_TEST_F(
    ActorKeyedServiceAdapterUserConfirmationBrowserTest,
    DeniedNavigationCancelsOnlyThatNavigationAndIsNotCached) {
  base::HistogramTester histogram_tester;
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  const GURL sensitive_url =
      embedded_https_test_server().GetURL("b.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  StartTransportTaskBoundToActiveTab("task-deny");
  SendNavigateAction("task-deny", "req_nav_1", sensitive_url);

  const proto::BrowserToServerPayload yield_msg = TakeNextMessage();
  ASSERT_EQ(yield_msg.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER)
      << "action_status_code="
      << yield_msg.perform_actions().action_status_code();

  // Reject the sensitive-site navigation and verify the denial histogram.
  SendUserConfirmationResolve(
      "task-deny", "req_resolve_deny",
      yield_msg.perform_actions().user_yield().yield_id(),
      /*permission_granted=*/false);
  const proto::BrowserToServerPayload resolve_reply = TakeNextMessage();
  EXPECT_EQ(resolve_reply.request_id(), "req_resolve_deny");
  ASSERT_TRUE(resolve_reply.has_resolve_yield());
  EXPECT_EQ(resolve_reply.resolve_yield().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_reply.resolve_yield().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), start_url);
  histogram_tester.ExpectUniqueSample(
      "Actor.NavigationGating.PermissionGranted", false, 1);

  // Task stays alive after denial.
  SendZeroWaitAction("task-deny", "req_wait");
  const proto::BrowserToServerPayload wait_reply = TakeNextMessage();
  EXPECT_EQ(wait_reply.request_id(), "req_wait");
  ASSERT_TRUE(wait_reply.has_perform_actions());
  EXPECT_EQ(wait_reply.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);

  // Denial is not cached: navigating to `b.com` again prompts a second time.
  SendNavigateAction("task-deny", "req_nav_2", sensitive_url);
  const proto::BrowserToServerPayload second_yield_msg = TakeNextMessage();
  EXPECT_EQ(second_yield_msg.request_id(), "req_nav_2");
  ASSERT_TRUE(second_yield_msg.has_perform_actions());
  EXPECT_EQ(second_yield_msg.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER)
      << "action_status_code="
      << second_yield_msg.perform_actions().action_status_code();
  EXPECT_TRUE(
      second_yield_msg.perform_actions().user_yield().has_user_confirmation());
}

// Verifies that ResumeTask fails without disturbing an active sensitive-site
// confirmation yield, and that resolving the yield afterwards still commits.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceAdapterUserConfirmationBrowserTest,
                       ResumeTaskFailsAndLeavesSensitiveSiteYieldActive) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  const GURL sensitive_url =
      embedded_https_test_server().GetURL("b.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  StartTransportTaskBoundToActiveTab("task-resume");
  SendNavigateAction("task-resume", "req_nav", sensitive_url);

  const proto::BrowserToServerPayload yield_msg = TakeNextMessage();
  ASSERT_EQ(yield_msg.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER)
      << "action_status_code="
      << yield_msg.perform_actions().action_status_code();
  const std::string yield_id =
      yield_msg.perform_actions().user_yield().yield_id();

  // `ResumeTask` must fail without clearing the sensitive-site yield.
  proto::ServerToBrowserPayload resume;
  resume.set_task_id("task-resume");
  resume.set_request_id("req_resume");
  resume.mutable_resume_task()->mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  SendDownstream(resume);

  const proto::BrowserToServerPayload resume_reply = TakeNextMessage();
  EXPECT_EQ(resume_reply.request_id(), "req_resume");
  ASSERT_TRUE(resume_reply.has_resume_task());
  EXPECT_EQ(resume_reply.resume_task().status(),
            proto::ResumeTaskResponse::STATUS_FAILED);

  ActorTask* task = GetTransportTaskForActiveTab();
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(task->GetInterruptReason(),
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);

  // Resolving after the failed ResumeTask still completes the navigation.
  SendUserConfirmationResolve("task-resume", "req_resolve", yield_id,
                              /*permission_granted=*/true);
  const proto::BrowserToServerPayload resolve_reply = TakeNextMessage();
  ASSERT_TRUE(resolve_reply.has_resolve_yield());
  EXPECT_EQ(resolve_reply.resolve_yield().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_reply.resolve_yield().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), sensitive_url);
}

// Verifies that disconnecting the transport session mid-yield cancels the
// deferred navigation and deletes the task cleanly without hanging the tab.
IN_PROC_BROWSER_TEST_F(
    ActorKeyedServiceAdapterUserConfirmationBrowserTest,
    TransportDisconnectUnwindsDeferredNavigationWithoutHangingTab) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  const GURL sensitive_url =
      embedded_https_test_server().GetURL("b.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  StartTransportTaskBoundToActiveTab("task-disconnect");
  SendNavigateAction("task-disconnect", "req_nav", sensitive_url);

  const proto::BrowserToServerPayload yield_msg = TakeNextMessage();
  ASSERT_EQ(yield_msg.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER)
      << "action_status_code="
      << yield_msg.perform_actions().action_status_code();
  ActorTask* task = GetTransportTaskForActiveTab();
  ASSERT_TRUE(task);
  const TaskId task_id = task->id();
  base::WeakPtr<ActorTask> weak_task = task->GetWeakPtr();
  ASSERT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);

  // Disconnect transport mid-yield: deferred navigation must unwind cleanly
  // and release the task without dereferencing `task` after `WaitForLoadStop()`
  // pumps its pending deletion.
  handler_.reset();
  session_.reset();
  if (weak_task) {
    EXPECT_NE(weak_task->GetState(), ActorTask::State::kWaitingOnUser);
  }

  EXPECT_TRUE(content::WaitForLoadStop(web_contents()));
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), start_url);
  EXPECT_EQ(actor_keyed_service().GetTask(task_id), nullptr);
  EXPECT_EQ(GetTransportTaskForActiveTab(), nullptr);
}

// Verifies that stopping the task via StopTask mid-yield cancels the deferred
// navigation and tears down the task cleanly without hanging the tab.
IN_PROC_BROWSER_TEST_F(
    ActorKeyedServiceAdapterUserConfirmationBrowserTest,
    StopTaskMidYieldUnwindsDeferredNavigationWithoutHangingTab) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  const GURL sensitive_url =
      embedded_https_test_server().GetURL("b.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  StartTransportTaskBoundToActiveTab("task-stop");
  SendNavigateAction("task-stop", "req_nav", sensitive_url);

  const proto::BrowserToServerPayload yield_msg = TakeNextMessage();
  ASSERT_EQ(yield_msg.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER)
      << "action_status_code="
      << yield_msg.perform_actions().action_status_code();
  ActorTask* task = GetTransportTaskForActiveTab();
  ASSERT_TRUE(task);
  const TaskId task_id = task->id();

  // Request an explicit task stop while the confirmation yield is active.
  proto::ServerToBrowserPayload stop;
  stop.set_task_id("task-stop");
  stop.set_request_id("req_stop");
  stop.mutable_stop_task()->set_reason(proto::StopTaskRequest::USER_CANCELLED);
  SendDownstream(stop);

  const proto::BrowserToServerPayload stop_reply = TakeNextMessage();
  EXPECT_EQ(stop_reply.request_id(), "req_stop");
  ASSERT_TRUE(stop_reply.has_stop_task());
  EXPECT_EQ(stop_reply.stop_task().status(),
            proto::StopTaskResponse::STATUS_OK);

  // Confirm the deferred navigation unwound and the stopped task was removed.
  EXPECT_TRUE(content::WaitForLoadStop(web_contents()));
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), start_url);
  EXPECT_EQ(actor_keyed_service().GetTask(task_id), nullptr);
  EXPECT_EQ(GetTransportTaskForActiveTab(), nullptr);
}

}  // namespace
}  // namespace actor
