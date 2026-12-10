// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/containers/to_value_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/ui/actor_task_unload_handler.h"
#include "chrome/browser/glic/actor/glic_actor_functional_browsertest.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/safety_list_manager.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/no_response_ai_page_content_agent.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom-test-utils.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/gfx/geometry/point.h"
#include "url/gurl.h"

namespace glic::actor {
namespace {

using ::actor::ActorSurfaceHandle;
using ::actor::ScopedMockTabObservationResult;
using ::base::test::ValueIs;
using ::optimization_guide::proto::Actions;
using ::optimization_guide::proto::ActionsResult;
using ::optimization_guide::proto::ClickAction;
using ::optimization_guide::proto::TabObservation;
using ::page_content_annotations::FetchPageContextResult;

using GlicActorContextFetchFunctionalBrowserTest =
    GlicActorFunctionalBrowserTestBase;

IN_PROC_BROWSER_TEST_F(GlicActorContextFetchFunctionalBrowserTest,
                       RetryFailedContextFetchAfterPerformActions) {
  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  ASSERT_NE(task_id, TaskId());

  // Perform a click action.
  Actions action =
      ::actor::MakeClick(active_tab()->GetHandle(), gfx::Point(1, 1),
                         ClickAction::LEFT, ClickAction::SINGLE, task_id);

  // Mock the context fetch so that the first time the TabObservationResult is a
  // failure. This should result in a retry which then succeeds.
  int num_calls = 0;
  ScopedMockTabObservationResult mock_result(base::BindLambdaForTesting(
      [&](TabObservation* observation, const FetchPageContextResult&) {
        ++num_calls;
        if (num_calls == 1) {
          observation->set_result(TabObservation::TAB_OBSERVATION_FETCH_ERROR);
          observation->set_annotated_page_content_result(
              TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
        } else {
          observation->set_result(TabObservation::TAB_OBSERVATION_OK);
          observation->set_annotated_page_content_result(
              TabObservation::ANNOTATED_PAGE_CONTENT_OK);
          observation->set_screenshot_result(TabObservation::SCREENSHOT_OK);
        }
      }));

  EXPECT_THAT(PerformActions(action),
              ValueIs(HasResultCode(::actor::mojom::ActionResultCode::kOk)));
  EXPECT_EQ(num_calls, 2);
}

IN_PROC_BROWSER_TEST_F(GlicActorContextFetchFunctionalBrowserTest,
                       FailedContextFetchOnlyRetriesOnce) {
  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  ASSERT_NE(task_id, TaskId());

  // Perform a click action.
  Actions action =
      ::actor::MakeClick(active_tab()->GetHandle(), gfx::Point(1, 1),
                         ClickAction::LEFT, ClickAction::SINGLE, task_id);

  int num_calls = 0;
  ScopedMockTabObservationResult mock_result(base::BindLambdaForTesting(
      [&](TabObservation* observation, const FetchPageContextResult&) {
        ++num_calls;
        observation->set_result(TabObservation::TAB_OBSERVATION_FETCH_ERROR);
        observation->set_annotated_page_content_result(
            TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
      }));

  ActionsResult result = PerformActions(action).value();
  EXPECT_THAT(result, HasResultCode(::actor::mojom::ActionResultCode::kOk));
  ASSERT_EQ(result.tabs_size(), 1);
  ASSERT_TRUE(result.tabs().at(0).has_result());
  EXPECT_EQ(result.tabs().at(0).result(),
            TabObservation::TAB_OBSERVATION_FETCH_ERROR);

  EXPECT_EQ(num_calls, 2);
}

IN_PROC_BROWSER_TEST_F(GlicActorContextFetchFunctionalBrowserTest,
                       DoesNotRetryWhenPageContextNotEligible) {
  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  ASSERT_NE(task_id, TaskId());

  Actions action =
      ::actor::MakeClick(active_tab()->GetHandle(), gfx::Point(1, 1),
                         ClickAction::LEFT, ClickAction::SINGLE, task_id);

  int num_calls = 0;
  ScopedMockTabObservationResult mock_result(base::BindLambdaForTesting(
      [&](TabObservation* observation, const FetchPageContextResult&) {
        ++num_calls;
        observation->set_result(
            TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE);
      }));

  ActionsResult result = PerformActions(action).value();
  EXPECT_THAT(result, HasResultCode(::actor::mojom::ActionResultCode::kOk));
  ASSERT_EQ(result.tabs_size(), 1);
  ASSERT_TRUE(result.tabs().at(0).has_result());
  EXPECT_EQ(result.tabs().at(0).result(),
            TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE);

  EXPECT_EQ(num_calls, 1);
}

class GlicActorEnterpriseContextFetchBrowserTest
    : public GlicActorContextFetchFunctionalBrowserTest {
 protected:
  testing::AssertionResult SetListPrefAndWait(
      const char* pref_name,
      const std::vector<std::string>& values) {
    PrefService* prefs = GetProfile()->GetPrefs();
    base::ListValue new_list = base::ToValueList(values);
    if (prefs->GetList(pref_name) == new_list) {
      return testing::AssertionSuccess();
    }

    auto* glic_service =
        GlicKeyedServiceFactory::GetGlicKeyedService(GetProfile());
    if (!glic_service || !glic_service->HasActorPolicyChecker()) {
      return testing::AssertionFailure()
             << "Missing GlicKeyedService or ActorPolicyChecker";
    }

    base::test::TestFuture<void> on_url_lists_updated;
    base::CallbackListSubscription list_update_subscription =
        glic_service->actor_policy_checker()
            .AddUrlListsUpdateObserverForTesting(
                on_url_lists_updated.GetRepeatingCallback());
    prefs->SetList(pref_name, std::move(new_list));
    if (!on_url_lists_updated.Wait()) {
      return testing::AssertionFailure() << "Timed out waiting for URL lists";
    }
    return testing::AssertionSuccess();
  }

  testing::AssertionResult SetEnterpriseUrlLists(
      const std::vector<std::string>& url_blocklist,
      const std::vector<std::string>& url_allowlist) {
    testing::AssertionResult block_res = SetListPrefAndWait(
        prefs::kGlicActuationOnWebBlockedForURLs, url_blocklist);
    if (!block_res) {
      return block_res;
    }
    return SetListPrefAndWait(prefs::kGlicActuationOnWebAllowedForURLs,
                              url_allowlist);
  }

  mojom::TabContextOptions BuildContextOptions() {
    mojom::TabContextOptions options;
    options.viewport_screenshot = true;
    options.annotated_page_content = true;
    options.annotated_page_content_mode = optimization_guide::proto::
        ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS;
    return options;
  }

  GlicSharingManagerInternal& sharing_manager() {
    auto* instance = ::glic::GetOnlyGlicInstance(GetProfile());
    CHECK(instance);
    return *static_cast<GlicSharingManagerInternal*>(
        instance->GetSharingManager());
  }

  GlicGetContextResult GetContextForActor(tabs::TabHandle tab_handle) {
    base::test::TestFuture<GlicGetContextResult> future;
    sharing_manager().GetContextForActorFromTab(
        tab_handle, BuildContextOptions(), future.GetCallback());
    return future.Take();
  }

  GlicGetContextResult GetRegularTabContext(tabs::TabHandle tab_handle) {
    base::test::TestFuture<GlicGetContextResult> future;
    sharing_manager().GetContextFromTab(tab_handle, BuildContextOptions(),
                                        future.GetCallback());
    return future.Take();
  }

  void ExpectTabContextHasScreenshotAndApc(const GlicGetContextResult& result) {
    ASSERT_TRUE(result.has_value()) << result.error().message;
    ASSERT_TRUE(result.value()->is_tab_context());
    const mojom::TabContextResultPtr& tab_context =
        result.value()->get_tab_context();
    ASSERT_TRUE(tab_context->viewport_screenshot);
    EXPECT_FALSE(tab_context->viewport_screenshot->data.empty());
    ASSERT_TRUE(tab_context->annotated_page_data);
    EXPECT_TRUE(tab_context->annotated_page_data->annotated_page_content);
  }

  void ExpectObservationHasScreenshotAndApc(const TabObservation& observation) {
    EXPECT_EQ(observation.result(), TabObservation::TAB_OBSERVATION_OK);
    EXPECT_TRUE(observation.has_screenshot());
    EXPECT_TRUE(observation.has_annotated_page_content());
  }
};

class JournalContentObserver : public ::actor::AggregatedJournal::Observer {
 public:
  void WillAddJournalEntry(
      const ::actor::AggregatedJournal::Entry& entry) override {
    if (entry.screenshot.has_value() || entry.iframe_screenshot.has_value()) {
      saw_screenshot_ = true;
    }
    if (entry.annotated_page_content.has_value()) {
      saw_apc_ = true;
    }
    if (entry.data && entry.data->event == "RequestTabObservation") {
      for (const auto& detail : entry.data->details) {
        if (detail->key == "error") {
          observation_errors_.push_back(detail->value);
        }
      }
    }
  }

  bool saw_screenshot() const { return saw_screenshot_; }
  bool saw_apc() const { return saw_apc_; }
  const std::vector<std::string>& observation_errors() const {
    return observation_errors_;
  }

 private:
  bool saw_screenshot_ = false;
  bool saw_apc_ = false;
  std::vector<std::string> observation_errors_;
};

// Holds Blink's `AIPageContentAgent` requests without keeping a `raw_ptr` to
// `RenderFrameHost` so the test can safely close the tab mid-fetch.
class TabCloseSafeAIPageContentBlocker
    : public blink::mojom::AIPageContentAgentInterceptorForTesting {
 public:
  explicit TabCloseSafeAIPageContentBlocker(content::RenderFrameHost* rfh) {
    service_manager::InterfaceProvider::TestApi(rfh->GetRemoteInterfaces())
        .SetBinderForName(
            blink::mojom::AIPageContentAgent::Name_,
            base::BindRepeating(&TabCloseSafeAIPageContentBlocker::Bind,
                                base::Unretained(this)));
  }

  void WaitForRequest() {
    if (!saved_callbacks_.empty()) {
      return;
    }
    base::RunLoop loop;
    on_request_ = loop.QuitClosure();
    loop.Run();
  }

  void GetAIPageContent(blink::mojom::AIPageContentOptionsPtr options,
                        GetAIPageContentCallback callback) override {
    saved_callbacks_.push_back(std::move(callback));
    if (on_request_) {
      std::move(on_request_).Run();
    }
  }

  blink::mojom::AIPageContentAgent* GetForwardingInterface() override {
    NOTREACHED();
  }

  void Disconnect() { receivers_.Clear(); }

 private:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this,
                   mojo::PendingReceiver<blink::mojom::AIPageContentAgent>(
                       std::move(handle)));
  }

  std::vector<GetAIPageContentCallback> saved_callbacks_;
  base::OnceClosure on_request_;
  mojo::ReceiverSet<blink::mojom::AIPageContentAgent> receivers_;
};

IN_PROC_BROWSER_TEST_F(
    GlicActorEnterpriseContextFetchBrowserTest,
    WithholdsContextForActorOnBlockedUrlWithoutAffectingRegularSharing) {
  const GURL blocked_url =
      embedded_https_test_server().GetURL("bar.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), blocked_url));
  content::WaitForCopyableViewInWebContents(web_contents());

  ASSERT_TRUE(SetEnterpriseUrlLists(/*url_blocklist=*/{"bar.com"},
                                    /*url_allowlist=*/{}));

  // Actor context read before any task exists is withheld.
  GlicGetContextResult actor_result =
      GetContextForActor(active_tab()->GetHandle());
  ASSERT_FALSE(actor_result.has_value());
  EXPECT_EQ(actor_result.error().error_code,
            GlicGetContextFromTabError::kPageContextNotEligible);
  EXPECT_EQ(actor_result.error().message, "blocked by enterprise policy");

  // Regular chat sharing (`GetContextFromTab()`) on the same tab still
  // succeeds.
  GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicTabContextEnabled, true);
  if (!sharing_manager().IsTabPinned(active_tab()->GetHandle())) {
    sharing_manager().SetMaxPinnedTabs(5);
    ASSERT_TRUE(sharing_manager().PinTabs({active_tab()->GetHandle()}));
  }
  GlicGetContextResult regular_result =
      GetRegularTabContext(active_tab()->GetHandle());
  ASSERT_NO_FATAL_FAILURE(ExpectTabContextHasScreenshotAndApc(regular_result));

  // Renderer-initiated `about:blank` popup opened from the blocked origin
  // inherits the blocked precursor and is also withheld.
  ui_test_utils::AllBrowserTabAddedWaiter tab_waiter;
  ASSERT_TRUE(
      content::ExecJs(web_contents(), "window.open('about:blank', '_blank');"));
  content::WebContents* popup_contents = tab_waiter.Wait();
  ASSERT_TRUE(popup_contents);
  tabs::TabInterface* popup_tab =
      tabs::TabInterface::GetFromContents(popup_contents);
  ASSERT_TRUE(popup_tab);
  GlicGetContextResult popup_result =
      GetContextForActor(popup_tab->GetHandle());
  ASSERT_FALSE(popup_result.has_value());
  EXPECT_EQ(popup_result.error().error_code,
            GlicGetContextFromTabError::kPageContextNotEligible);
}

IN_PROC_BROWSER_TEST_F(GlicActorEnterpriseContextFetchBrowserTest,
                       WithholdsActionObservationOnBlockedUrl) {
  const GURL blocked_url =
      embedded_https_test_server().GetURL("bar.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), blocked_url));

  ASSERT_TRUE(SetEnterpriseUrlLists(/*url_blocklist=*/{"bar.com"},
                                    /*url_allowlist=*/{}));

  base::HistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  Actions action =
      ::actor::MakeClick(active_tab()->GetHandle(), gfx::Point(1, 1),
                         ClickAction::LEFT, ClickAction::SINGLE, task_id);

  ASSERT_OK_AND_ASSIGN(ActionsResult result, PerformActions(action));
  EXPECT_THAT(
      result,
      HasResultCode(
          ::actor::mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy));
  ASSERT_EQ(result.tabs_size(), 1);
  EXPECT_EQ(result.tabs(0).id(), active_tab()->GetHandle().raw_value());
  EXPECT_EQ(result.tabs(0).result(),
            TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE);
  EXPECT_FALSE(result.tabs(0).has_screenshot());
  EXPECT_FALSE(result.tabs(0).has_annotated_page_content());
  // Enterprise-blocked refusal is deterministic and must not trigger retry.
  histogram_tester.ExpectUniqueSample(
      ::actor::kActorPageContextObservationOutcome,
      ::actor::ActorObservationOutcome::kFailure, 1);

  // Direct observation requests (with or without an active task) are withheld.
  base::test::TestFuture<::actor::ActorKeyedService::TabObservationResult>
      obs_future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), task_id,
      std::nullopt, obs_future.GetCallback());
  const auto& obs_result = obs_future.Get();
  ASSERT_FALSE(obs_result.has_value());
  EXPECT_EQ(
      obs_result.error().error_code,
      page_content_annotations::FetchPageContextError::kPageContextNotEligible);
  EXPECT_EQ(obs_result.error().message,
            "Tab observation blocked by enterprise policy");

  base::test::TestFuture<::actor::ActorKeyedService::TabObservationResult>
      null_task_obs_future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), TaskId(),
      std::nullopt, null_task_obs_future.GetCallback());
  const auto& null_task_obs_result = null_task_obs_future.Get();
  ASSERT_FALSE(null_task_obs_result.has_value());
  EXPECT_EQ(
      null_task_obs_result.error().error_code,
      page_content_annotations::FetchPageContextError::kPageContextNotEligible);
  EXPECT_EQ(null_task_obs_result.error().message,
            "Tab observation blocked by enterprise policy");
}

IN_PROC_BROWSER_TEST_F(
    GlicActorEnterpriseContextFetchBrowserTest,
    AllowsContextAndObservationForAllowedOriginAndAllowlistException) {
  ASSERT_TRUE(SetEnterpriseUrlLists(
      /*url_blocklist=*/{"bar.com"},
      /*url_allowlist=*/{"https://bar.com/actor/link.html"}));

  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());

  // Unlisted origin remains allowed.
  const GURL allowed_url =
      embedded_https_test_server().GetURL("example.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), allowed_url));
  content::WaitForCopyableViewInWebContents(web_contents());

  GlicGetContextResult allowed_context =
      GetContextForActor(active_tab()->GetHandle());
  ASSERT_NO_FATAL_FAILURE(ExpectTabContextHasScreenshotAndApc(allowed_context));

  Actions allowed_action =
      ::actor::MakeClick(active_tab()->GetHandle(), gfx::Point(1, 1),
                         ClickAction::LEFT, ClickAction::SINGLE, task_id);
  ASSERT_OK_AND_ASSIGN(ActionsResult allowed_result,
                       PerformActions(allowed_action));
  EXPECT_THAT(allowed_result,
              HasResultCode(::actor::mojom::ActionResultCode::kOk));
  ASSERT_EQ(allowed_result.tabs_size(), 1);
  ExpectObservationHasScreenshotAndApc(allowed_result.tabs(0));
  StopActorTask(task_id, glic::mojom::ActorTaskStopReason::kTaskComplete);

  // Allowlist exception overrides the host-level blocklist.
  const GURL allowlisted_url =
      embedded_https_test_server().GetURL("bar.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), allowlisted_url));
  content::WaitForCopyableViewInWebContents(web_contents());

  GlicGetContextResult allowlisted_context =
      GetContextForActor(active_tab()->GetHandle());
  ASSERT_NO_FATAL_FAILURE(
      ExpectTabContextHasScreenshotAndApc(allowlisted_context));

  ASSERT_OK_AND_ASSIGN(TaskId allowlisted_task_id, CreateTask());
  Actions allowlisted_action = ::actor::MakeClick(
      active_tab()->GetHandle(), gfx::Point(1, 1), ClickAction::LEFT,
      ClickAction::SINGLE, allowlisted_task_id);
  ASSERT_OK_AND_ASSIGN(ActionsResult allowlisted_result,
                       PerformActions(allowlisted_action));
  EXPECT_THAT(allowlisted_result,
              HasResultCode(::actor::mojom::ActionResultCode::kOk));
  ASSERT_EQ(allowlisted_result.tabs_size(), 1);
  ExpectObservationHasScreenshotAndApc(allowlisted_result.tabs(0));
  StopActorTask(allowlisted_task_id,
                glic::mojom::ActorTaskStopReason::kTaskComplete);

  // Other paths on the blocked host remain withheld.
  const GURL blocked_other_path =
      embedded_https_test_server().GetURL("bar.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), blocked_other_path));
  GlicGetContextResult still_blocked =
      GetContextForActor(active_tab()->GetHandle());
  ASSERT_FALSE(still_blocked.has_value());
  EXPECT_EQ(still_blocked.error().error_code,
            GlicGetContextFromTabError::kPageContextNotEligible);
}

class GlicActorWithholdEnterpriseBlockedObservationsDisabledBrowserTest
    : public GlicActorEnterpriseContextFetchBrowserTest {
 public:
  GlicActorWithholdEnterpriseBlockedObservationsDisabledBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        ::actor::kGlicActorWithholdEnterpriseBlockedObservations);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicActorWithholdEnterpriseBlockedObservationsDisabledBrowserTest,
    CapturesBlockedUrlWhenFeatureDisabled) {
  const GURL blocked_url =
      embedded_https_test_server().GetURL("bar.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), blocked_url));
  content::WaitForCopyableViewInWebContents(web_contents());

  ASSERT_TRUE(SetEnterpriseUrlLists(/*url_blocklist=*/{"bar.com"},
                                    /*url_allowlist=*/{}));

  GlicGetContextResult actor_result =
      GetContextForActor(active_tab()->GetHandle());
  ASSERT_NO_FATAL_FAILURE(ExpectTabContextHasScreenshotAndApc(actor_result));

  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  Actions action =
      ::actor::MakeClick(active_tab()->GetHandle(), gfx::Point(1, 1),
                         ClickAction::LEFT, ClickAction::SINGLE, task_id);

  ASSERT_OK_AND_ASSIGN(ActionsResult result, PerformActions(action));
  EXPECT_THAT(
      result,
      HasResultCode(
          ::actor::mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy));
  ASSERT_EQ(result.tabs_size(), 1);
  ExpectObservationHasScreenshotAndApc(result.tabs(0));
}

IN_PROC_BROWSER_TEST_F(GlicActorEnterpriseContextFetchBrowserTest,
                       WithholdsContextOnSameDocumentPushStateToBlockedPath) {
  ASSERT_TRUE(SetEnterpriseUrlLists(/*url_blocklist=*/{"example.com/blocked"},
                                    /*url_allowlist=*/{}));

  const GURL allowed_url =
      embedded_https_test_server().GetURL("example.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), allowed_url));
  content::WaitForCopyableViewInWebContents(web_contents());

  JournalContentObserver journal_observer;
  base::ScopedObservation<::actor::AggregatedJournal,
                          ::actor::AggregatedJournal::Observer>
      journal_observation(&journal_observer);
  journal_observation.Observe(&actor_keyed_service()->GetJournal());

  // Hold `FetchPageContext()` in flight via a fake renderer
  // `AIPageContentAgent`, transition to a blocked path via `pushState()`, then
  // let the fetch finish.
  optimization_guide::NoResponseAIPageContentAgent actor_context_interceptor(
      web_contents()->GetPrimaryMainFrame());
  base::test::TestFuture<GlicGetContextResult> actor_future;
  sharing_manager().GetContextForActorFromTab(active_tab()->GetHandle(),
                                              BuildContextOptions(),
                                              actor_future.GetCallback());
  actor_context_interceptor.WaitForRequest();
  EXPECT_FALSE(actor_future.IsReady());
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "history.pushState({}, '', '/blocked');"));
  EXPECT_EQ(web_contents()->GetLastCommittedURL().path(), "/blocked");
  ASSERT_TRUE(actor_future.Wait());
  actor_context_interceptor.Disconnect();

  GlicGetContextResult actor_result = actor_future.Take();
  ASSERT_FALSE(actor_result.has_value());
  EXPECT_EQ(actor_result.error().error_code,
            GlicGetContextFromTabError::kWebContentsChanged);

  // Use a fresh tab/`RenderFrameHost` for the second interceptor on
  // `RequestActorSurfaceObservation()`.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), allowed_url,
      ::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WaitForCopyableViewInWebContents(web_contents());
  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());

  optimization_guide::NoResponseAIPageContentAgent obs_interceptor(
      web_contents()->GetPrimaryMainFrame());
  base::test::TestFuture<::actor::ActorKeyedService::TabObservationResult>
      obs_future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), task_id,
      std::nullopt, obs_future.GetCallback());
  obs_interceptor.WaitForRequest();
  EXPECT_FALSE(obs_future.IsReady());
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "history.pushState({}, '', '/blocked');"));
  EXPECT_EQ(web_contents()->GetLastCommittedURL().path(), "/blocked");
  ASSERT_TRUE(obs_future.Wait());
  obs_interceptor.Disconnect();

  const auto& obs_result = obs_future.Get();
  ASSERT_FALSE(obs_result.has_value());
  EXPECT_EQ(
      obs_result.error().error_code,
      page_content_annotations::FetchPageContextError::kPageContextNotEligible);
  EXPECT_EQ(obs_result.error().message,
            "Tab observation blocked by enterprise policy");
  EXPECT_FALSE(journal_observer.saw_screenshot());
  EXPECT_FALSE(journal_observer.saw_apc());
}

IN_PROC_BROWSER_TEST_F(GlicActorEnterpriseContextFetchBrowserTest,
                       WithholdsContextOnSameDocumentABARoundTrip) {
  ASSERT_TRUE(SetEnterpriseUrlLists(/*url_blocklist=*/{"example.com/blocked"},
                                    /*url_allowlist=*/{}));

  const GURL allowed_url =
      embedded_https_test_server().GetURL("example.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), allowed_url));
  content::WaitForCopyableViewInWebContents(web_contents());

  JournalContentObserver journal_observer;
  base::ScopedObservation<::actor::AggregatedJournal,
                          ::actor::AggregatedJournal::Observer>
      journal_observation(&journal_observer);
  journal_observation.Observe(&actor_keyed_service()->GetJournal());

  // Visit a blocked URL via `pushState()` and navigate back to the allowed URL
  // (A -> B -> A) before waiting: fail-fast aborts immediately on B before A
  // can pass, so `GetContextForActorFromTab()` fails with
  // `kWebContentsChanged`.
  optimization_guide::NoResponseAIPageContentAgent actor_context_interceptor(
      web_contents()->GetPrimaryMainFrame());
  base::test::TestFuture<GlicGetContextResult> actor_future;
  sharing_manager().GetContextForActorFromTab(active_tab()->GetHandle(),
                                              BuildContextOptions(),
                                              actor_future.GetCallback());
  actor_context_interceptor.WaitForRequest();
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              R"js(
                        history.pushState({}, '', '/blocked');
                        history.pushState({}, '', '/actor/link.html');
                      )js"));
  EXPECT_EQ(web_contents()->GetLastCommittedURL().path(), "/actor/link.html");
  ASSERT_TRUE(actor_future.Wait());
  actor_context_interceptor.Disconnect();

  GlicGetContextResult actor_result = actor_future.Take();
  ASSERT_FALSE(actor_result.has_value());
  EXPECT_EQ(actor_result.error().error_code,
            GlicGetContextFromTabError::kWebContentsChanged);

  // A mid-fetch `pushState()` to another unblocked path fails fast with
  // `kWebContentsChanged` when an enterprise URL policy is configured.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), allowed_url,
      ::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WaitForCopyableViewInWebContents(web_contents());
  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());

  optimization_guide::NoResponseAIPageContentAgent unblocked_obs_interceptor(
      web_contents()->GetPrimaryMainFrame());
  base::test::TestFuture<::actor::ActorKeyedService::TabObservationResult>
      unblocked_obs_future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), task_id,
      std::nullopt, unblocked_obs_future.GetCallback());
  unblocked_obs_interceptor.WaitForRequest();
  ASSERT_TRUE(
      content::ExecJs(web_contents(), "history.pushState({}, '', '/other');"));
  ASSERT_TRUE(unblocked_obs_future.Wait());
  unblocked_obs_interceptor.Disconnect();

  const auto& unblocked_obs_result = unblocked_obs_future.Get();
  ASSERT_FALSE(unblocked_obs_result.has_value());
  EXPECT_EQ(
      unblocked_obs_result.error().error_code,
      page_content_annotations::FetchPageContextError::kWebContentsChanged);
  EXPECT_EQ(unblocked_obs_result.error().message, "same-document URL changed");
  EXPECT_FALSE(journal_observer.saw_screenshot());
  EXPECT_FALSE(journal_observer.saw_apc());
}

IN_PROC_BROWSER_TEST_F(
    GlicActorEnterpriseContextFetchBrowserTest,
    AllowsContextOnFragmentChangeAndKeepsRegularSharingUnchanged) {
  ASSERT_TRUE(SetEnterpriseUrlLists(/*url_blocklist=*/{"example.com/blocked"},
                                    /*url_allowlist=*/{}));

  const GURL allowed_url =
      embedded_https_test_server().GetURL("example.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), allowed_url));
  content::WaitForCopyableViewInWebContents(web_contents());

  // Fragment-only navigation mid-fetch keeps URL-without-ref unchanged, so
  // actor context capture succeeds. Scope the interceptor so it detaches before
  // the cross-origin navigation below replaces the `RenderFrameHost`.
  {
    optimization_guide::NoResponseAIPageContentAgent actor_interceptor(
        web_contents()->GetPrimaryMainFrame());
    base::test::TestFuture<GlicGetContextResult> actor_future;
    sharing_manager().GetContextForActorFromTab(active_tab()->GetHandle(),
                                                BuildContextOptions(),
                                                actor_future.GetCallback());
    actor_interceptor.WaitForRequest();
    ASSERT_TRUE(content::ExecJs(web_contents(), "location.hash = '#section';"));
    EXPECT_EQ(web_contents()->GetLastCommittedURL().GetRef(), "section");
    actor_interceptor.Respond();

    GlicGetContextResult actor_result = actor_future.Take();
    ASSERT_NO_FATAL_FAILURE(ExpectTabContextHasScreenshotAndApc(actor_result));
  }

  // Regular chat sharing (`GetContextFromTab()`) is unchanged and still
  // succeeds across a same-document `pushState()` (navigate cross-origin so the
  // frame gets a fresh `RenderFrameHost` without creating a second Glic
  // instance).
  const GURL other_allowed_url =
      embedded_https_test_server().GetURL("bar.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), other_allowed_url));
  content::WaitForCopyableViewInWebContents(web_contents());

  GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicTabContextEnabled, true);
  if (!sharing_manager().IsTabPinned(active_tab()->GetHandle())) {
    sharing_manager().SetMaxPinnedTabs(5);
    ASSERT_TRUE(sharing_manager().PinTabs({active_tab()->GetHandle()}));
  }

  optimization_guide::NoResponseAIPageContentAgent regular_interceptor(
      web_contents()->GetPrimaryMainFrame());
  base::test::TestFuture<GlicGetContextResult> regular_future;
  sharing_manager().GetContextFromTab(active_tab()->GetHandle(),
                                      BuildContextOptions(),
                                      regular_future.GetCallback());
  regular_interceptor.WaitForRequest();
  ASSERT_TRUE(
      content::ExecJs(web_contents(), "history.pushState({}, '', '/other');"));
  regular_interceptor.Respond();

  GlicGetContextResult regular_result = regular_future.Take();
  ASSERT_NO_FATAL_FAILURE(ExpectTabContextHasScreenshotAndApc(regular_result));
}

IN_PROC_BROWSER_TEST_F(
    GlicActorEnterpriseContextFetchBrowserTest,
    AllowsSameDocumentReplaceStateWithoutEnterpriseUrlPolicy) {
  const GURL initial_url =
      embedded_https_test_server().GetURL("example.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), initial_url));
  content::WaitForCopyableViewInWebContents(web_contents());

  optimization_guide::NoResponseAIPageContentAgent actor_interceptor(
      web_contents()->GetPrimaryMainFrame());
  base::test::TestFuture<GlicGetContextResult> actor_future;
  sharing_manager().GetContextForActorFromTab(active_tab()->GetHandle(),
                                              BuildContextOptions(),
                                              actor_future.GetCallback());
  actor_interceptor.WaitForRequest();
  ASSERT_TRUE(content::ExecJs(
      web_contents(), "history.replaceState({}, '', '/actor/link.html?q=1');"));
  EXPECT_FALSE(actor_future.IsReady());
  actor_interceptor.Respond();

  GlicGetContextResult actor_result = actor_future.Take();
  ASSERT_NO_FATAL_FAILURE(ExpectTabContextHasScreenshotAndApc(actor_result));

  // Use a fresh tab/`RenderFrameHost` for `RequestActorSurfaceObservation()`.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), initial_url,
      ::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WaitForCopyableViewInWebContents(web_contents());
  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());

  optimization_guide::NoResponseAIPageContentAgent obs_interceptor(
      web_contents()->GetPrimaryMainFrame());
  base::test::TestFuture<::actor::ActorKeyedService::TabObservationResult>
      obs_future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), task_id,
      std::nullopt, obs_future.GetCallback());
  obs_interceptor.WaitForRequest();
  ASSERT_TRUE(content::ExecJs(
      web_contents(), "history.replaceState({}, '', '/actor/link.html?q=2');"));
  EXPECT_FALSE(obs_future.IsReady());
  obs_interceptor.Respond();

  const auto& obs_result = obs_future.Get();
  ASSERT_TRUE(obs_result.has_value()) << obs_result.error().message;
  EXPECT_TRUE(obs_result.value()->screenshot_result.has_value());
  EXPECT_TRUE(obs_result.value()->annotated_page_content_result.has_value());
}

IN_PROC_BROWSER_TEST_F(
    GlicActorEnterpriseContextFetchBrowserTest,
    GetContextForActorRejectsNonShareableTabWithPermissionDenied) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(),
                                     GURL(chrome::kChromeUISettingsURL)));

  GlicGetContextResult actor_result =
      GetContextForActor(active_tab()->GetHandle());
  ASSERT_FALSE(actor_result.has_value());
  EXPECT_EQ(actor_result.error().error_code,
            GlicGetContextFromTabError::kPermissionDenied);
  EXPECT_EQ(actor_result.error().message, "permission denied");
}

IN_PROC_BROWSER_TEST_F(
    GlicActorEnterpriseContextFetchBrowserTest,
    RequestTabObservationFallsBackForMissingTaskAndHandlesClosedTab) {
  const GURL allowed_url =
      embedded_https_test_server().GetURL("example.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), allowed_url));
  content::WaitForCopyableViewInWebContents(web_contents());
  tabs::TabInterface* first_tab = active_tab();

  // 1. Pre-check with non-existent non-null `TaskId` falls back to profile
  // policy checker and succeeds on an allowed URL.
  base::test::TestFuture<::actor::ActorKeyedService::TabObservationResult>
      missing_task_future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(first_tab->GetHandle()), TaskId(9999),
      std::nullopt, missing_task_future.GetCallback());
  const auto& missing_task_result = missing_task_future.Get();
  ASSERT_TRUE(missing_task_result.has_value())
      << missing_task_result.error().message;
  EXPECT_TRUE(missing_task_result.value()->screenshot_result.has_value());
  EXPECT_TRUE(
      missing_task_result.value()->annotated_page_content_result.has_value());

  // 2. Task stopped while `RequestActorSurfaceObservation()` is in flight on an
  // allowed tab falls back to profile policy checker and completes the
  // observation.
  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  optimization_guide::NoResponseAIPageContentAgent stopped_task_interceptor(
      first_tab->GetContents()->GetPrimaryMainFrame());
  base::test::TestFuture<::actor::ActorKeyedService::TabObservationResult>
      stopped_task_future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(first_tab->GetHandle()), task_id, std::nullopt,
      stopped_task_future.GetCallback());
  stopped_task_interceptor.WaitForRequest();
  StopActorTask(task_id, glic::mojom::ActorTaskStopReason::kTaskComplete);
  stopped_task_interceptor.Respond();

  const auto& stopped_task_result = stopped_task_future.Get();
  ASSERT_TRUE(stopped_task_result.has_value())
      << stopped_task_result.error().message;
  EXPECT_TRUE(stopped_task_result.value()->screenshot_result.has_value());
  EXPECT_TRUE(
      stopped_task_result.value()->annotated_page_content_result.has_value());

  // 3. Tab closed while `RequestActorSurfaceObservation()` is in flight (which
  // also stops the attached task). Attach the tab via `PerformActions()` before
  // observing so only the refused observation is checked.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), allowed_url,
      ::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WaitForCopyableViewInWebContents(web_contents());
  tabs::TabInterface* second_tab = active_tab();
  ASSERT_OK_AND_ASSIGN(TaskId close_tab_task_id, CreateTask());
  ASSERT_OK(PerformActions(::actor::MakeClick(
      second_tab->GetHandle(), gfx::Point(1, 1), ClickAction::LEFT,
      ClickAction::SINGLE, close_tab_task_id)));

  JournalContentObserver closed_tab_journal;
  base::ScopedObservation<::actor::AggregatedJournal,
                          ::actor::AggregatedJournal::Observer>
      closed_tab_journal_observation(&closed_tab_journal);
  closed_tab_journal_observation.Observe(&actor_keyed_service()->GetJournal());

  TabCloseSafeAIPageContentBlocker close_tab_blocker(
      second_tab->GetContents()->GetPrimaryMainFrame());
  base::test::TestFuture<::actor::ActorKeyedService::TabObservationResult>
      closed_tab_future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(second_tab->GetHandle()), close_tab_task_id,
      std::nullopt, closed_tab_future.GetCallback());
  close_tab_blocker.WaitForRequest();
  content::WebContentsDestroyedWatcher second_tab_destroyed_watcher(
      second_tab->GetContents());
  ::actor::ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(true);
  base::ScopedClosureRunner restore_close_dialog(base::BindOnce([]() {
    ::actor::ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(false);
  }));
  second_tab->Close();
  second_tab_destroyed_watcher.Wait();
  close_tab_blocker.Disconnect();

  const auto& closed_tab_result = closed_tab_future.Get();
  ASSERT_FALSE(closed_tab_result.has_value());
  EXPECT_EQ(
      closed_tab_result.error().error_code,
      page_content_annotations::FetchPageContextError::kWebContentsWentAway);
  EXPECT_NE(closed_tab_result.error().message,
            "Tab observation blocked by enterprise policy");
  EXPECT_FALSE(closed_tab_journal.saw_screenshot());
  EXPECT_FALSE(closed_tab_journal.saw_apc());
  EXPECT_THAT(closed_tab_journal.observation_errors(),
              ::testing::Not(::testing::Contains(
                  "Tab observation blocked by enterprise policy")));
}

IN_PROC_BROWSER_TEST_F(GlicActorEnterpriseContextFetchBrowserTest,
                       WithholdsOnlyBlockedTabInMultiTabActions) {
  ASSERT_TRUE(SetEnterpriseUrlLists(/*url_blocklist=*/{"bar.com"},
                                    /*url_allowlist=*/{}));

  const GURL allowed_url =
      embedded_https_test_server().GetURL("example.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), allowed_url));
  content::WaitForCopyableViewInWebContents(web_contents());
  tabs::TabHandle allowed_tab = active_tab()->GetHandle();

  const GURL blocked_url =
      embedded_https_test_server().GetURL("bar.com", "/actor/link.html");
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), blocked_url,
      ::ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WaitForCopyableViewInWebContents(web_contents());
  tabs::TabHandle blocked_tab = active_tab()->GetHandle();
  ASSERT_NE(allowed_tab, blocked_tab);

  browser()->tab_strip_model()->ActivateTabAt(0);
  content::WaitForCopyableViewInWebContents(web_contents());

  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  Actions actions =
      ::actor::MakeClick(allowed_tab, gfx::Point(1, 1), ClickAction::LEFT,
                         ClickAction::SINGLE, task_id);
  *actions.add_actions() =
      ::actor::MakeClick(blocked_tab, gfx::Point(1, 1), ClickAction::LEFT,
                         ClickAction::SINGLE, task_id)
          .actions(0);

  base::HistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(ActionsResult result, PerformActions(actions));
  EXPECT_THAT(
      result,
      HasResultCode(
          ::actor::mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy));
  EXPECT_EQ(result.index_of_failed_action(), 1);
  ASSERT_EQ(result.tabs_size(), 2);

  const TabObservation* allowed_obs = nullptr;
  const TabObservation* blocked_obs = nullptr;
  for (const TabObservation& obs : result.tabs()) {
    if (obs.id() == allowed_tab.raw_value()) {
      allowed_obs = &obs;
    } else if (obs.id() == blocked_tab.raw_value()) {
      blocked_obs = &obs;
    }
  }
  ASSERT_TRUE(allowed_obs);
  ExpectObservationHasScreenshotAndApc(*allowed_obs);

  ASSERT_TRUE(blocked_obs);
  EXPECT_EQ(blocked_obs->result(),
            TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE);
  EXPECT_FALSE(blocked_obs->has_screenshot());
  EXPECT_FALSE(blocked_obs->has_annotated_page_content());

  histogram_tester.ExpectUniqueSample(
      ::actor::kActorPageContextObservationOutcome,
      ::actor::ActorObservationOutcome::kFailure, 1);
}

IN_PROC_BROWSER_TEST_F(
    GlicActorEnterpriseContextFetchBrowserTest,
    DoesNotWithholdContextOrObservationForSafetyListBlockedUrl) {
  ::actor::SetSafetyListsForTesting(::actor::SafetyListManager::GetInstance(),
                                    R"json({
        "navigation_blocked": [
          { "from": "*", "to": "foo.com" }
        ]
      })json");

  const GURL safety_blocked_url =
      embedded_https_test_server().GetURL("foo.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), safety_blocked_url));
  content::WaitForCopyableViewInWebContents(web_contents());

  GlicGetContextResult actor_result =
      GetContextForActor(active_tab()->GetHandle());
  ASSERT_NO_FATAL_FAILURE(ExpectTabContextHasScreenshotAndApc(actor_result));

  ASSERT_OK_AND_ASSIGN(TaskId task_id, CreateTask());
  Actions action =
      ::actor::MakeClick(active_tab()->GetHandle(), gfx::Point(1, 1),
                         ClickAction::LEFT, ClickAction::SINGLE, task_id);

  ASSERT_OK_AND_ASSIGN(ActionsResult result, PerformActions(action));
  EXPECT_THAT(
      result,
      HasResultCode(
          ::actor::mojom::ActionResultCode::kActionsBlockedForSiteRisk));
  ASSERT_EQ(result.tabs_size(), 1);
  ExpectObservationHasScreenshotAndApc(result.tabs(0));

  ::actor::SetSafetyListsForTesting(::actor::SafetyListManager::GetInstance(),
                                    "{}");
}

IN_PROC_BROWSER_TEST_F(
    GlicActorEnterpriseContextFetchBrowserTest,
    RequestTabObservationWithNullTaskIdChecksEnterprisePolicy) {
  ASSERT_TRUE(SetEnterpriseUrlLists(/*url_blocklist=*/{"bar.com"},
                                    /*url_allowlist=*/{}));

  // Null `TaskId` (used by taskless observation callers) succeeds on allowed
  // URLs.
  const GURL allowed_url =
      embedded_https_test_server().GetURL("example.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), allowed_url));
  content::WaitForCopyableViewInWebContents(web_contents());

  base::test::TestFuture<::actor::ActorKeyedService::TabObservationResult>
      allowed_future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), TaskId(),
      std::nullopt, allowed_future.GetCallback());
  const auto& allowed_result = allowed_future.Get();
  ASSERT_TRUE(allowed_result.has_value()) << allowed_result.error().message;
  EXPECT_TRUE(allowed_result.value()->screenshot_result.has_value());
  EXPECT_TRUE(
      allowed_result.value()->annotated_page_content_result.has_value());

  // Null `TaskId` still checks enterprise policy on blocked URLs and does not
  // invoke the callback synchronously.
  const GURL blocked_url =
      embedded_https_test_server().GetURL("bar.com", "/actor/link.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), blocked_url));

  JournalContentObserver journal_observer;
  base::ScopedObservation<::actor::AggregatedJournal,
                          ::actor::AggregatedJournal::Observer>
      journal_observation(&journal_observer);
  journal_observation.Observe(&actor_keyed_service()->GetJournal());

  base::test::TestFuture<::actor::ActorKeyedService::TabObservationResult>
      blocked_future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), TaskId(),
      std::nullopt, blocked_future.GetCallback());
  EXPECT_FALSE(blocked_future.IsReady());
  const auto& blocked_result = blocked_future.Get();
  ASSERT_FALSE(blocked_result.has_value());
  EXPECT_EQ(
      blocked_result.error().error_code,
      page_content_annotations::FetchPageContextError::kPageContextNotEligible);
  EXPECT_EQ(blocked_result.error().message,
            "Tab observation blocked by enterprise policy");
  EXPECT_FALSE(journal_observer.saw_screenshot());
  EXPECT_FALSE(journal_observer.saw_apc());
}

}  // namespace
}  // namespace glic::actor
