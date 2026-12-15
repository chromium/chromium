// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_keyed_service.h"

#include <optional>
#include <string_view>

#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_actions_runner.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_browsertest.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_task_metadata.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/navigate_tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/optimization_guide/browser_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/actor/core/actor_surface_handle.h"
#if !BUILDFLAG(IS_ANDROID)
#include "chrome/test/base/ui_test_utils.h"
#endif
#include "components/actor/core/task_source_info.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/core/filters/optimization_hints_component_update_listener.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "third_party/blink/public/common/features.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#include "chrome/browser/actor/android/actor_task_android.h"
#include "chrome/browser/actor/android/ui/actor_ui_tab_controller_android.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#else
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#endif

using ::base::test::TestFuture;

namespace actor {

ActorKeyedServiceBrowserTest::ActorKeyedServiceBrowserTest() {
  scoped_feature_list_.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {
          {features::kGlic, {}},
          {features::kGlicActor, {}},
          {blink::features::kAIPageContentTrackedElementsIframe, {}},
          {page_content_annotations::kGlicTabScreenshotExperiment,
           {{"screenshot_timeout_ms", "30s"}}},
      },
      /*disabled_features=*/{features::kGlicWarming});
}

ActorKeyedServiceBrowserTest::~ActorKeyedServiceBrowserTest() = default;

void ActorKeyedServiceBrowserTest::SetUpCommandLine(
    base::CommandLine* command_line) {
  PlatformBrowserTest::SetUpCommandLine(command_line);
  SetUpBlocklist(command_line, "blocked.example.com");
#if BUILDFLAG(IS_CHROMEOS)
  command_line->AppendSwitch(ash::switches::kIgnoreUserProfileMappingForTests);
#endif
}

void ActorKeyedServiceBrowserTest::SetUpOnMainThread() {
#if BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/517619366): Decouple test from Glic eligibility criteria.
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_S) {
    GTEST_SKIP() << "Actor requires Android S+ to run";
  }
#endif
  PlatformBrowserTest::SetUpOnMainThread();
  host_resolver()->AddRule("*", "127.0.0.1");
  embedded_test_server()->ServeFilesFromSourceDirectory("components/test/data");
  embedded_https_test_server().ServeFilesFromSourceDirectory(
      "components/test/data");
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(embedded_https_test_server().Start());

  // Optimization guide uses this histogram to signal initialization in tests.
  auto* optimization_guide_init_histogram =
      "OptimizationGuide.HintsManager.HintCacheInitialized";
  if (histogram_tester_for_init_.GetTotalSum(
          optimization_guide_init_histogram) == 0) {
    optimization_guide::RetryForHistogramUntilCountReached(
        &histogram_tester_for_init_, optimization_guide_init_histogram, 1);
  }

  ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
  optimization_guide::OptimizationHintsComponentUpdateListener::GetInstance()
      ->MaybeUpdateHintsComponent(
          {base::Version("123"),
           temp_dir_.GetPath().Append(FILE_PATH_LITERAL("dont_care"))});
}

tabs::TabInterface* ActorKeyedServiceBrowserTest::active_tab() {
  return chrome_test_utils::GetActiveTab(this);
}

content::WebContents* ActorKeyedServiceBrowserTest::web_contents() {
  return active_tab()->GetContents();
}

content::RenderFrameHost* ActorKeyedServiceBrowserTest::main_frame() {
  return web_contents()->GetPrimaryMainFrame();
}

ActorKeyedService* ActorKeyedServiceBrowserTest::actor_keyed_service() {
  return ActorKeyedService::Get(GetProfile());
}

MockActorTaskDelegate& ActorKeyedServiceBrowserTest::mock_task_delegate() {
  return mock_task_delegate_;
}

void ActorKeyedServiceBrowserTest::StubNavigationConfirmationRequestHandler(
    TaskId task_id) {
  actor_keyed_service()->GetTask(task_id)->SetDelegateForTesting(
      mock_task_delegate().GetWeakPtr());
  ON_CALL(mock_task_delegate(), RequestToConfirmNavigation)
      .WillByDefault([](TaskId, const url::Origin&,
                        ActorTaskDelegate::NavigationConfirmationCallback
                            callback) {
        std::move(callback).Run(
            webui::mojom::NavigationConfirmationResponse::New(
                webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                    true)));
      });
}

namespace {

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest, StartStopTask) {
  TaskId first_task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  EXPECT_FALSE(first_task_id.is_null());

  actor_keyed_service()->StopTask(first_task_id,
                                  ActorTask::StoppedReason::kTaskComplete);

  TaskId second_task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  EXPECT_FALSE(first_task_id.is_null());
  EXPECT_NE(first_task_id, second_task_id);
}

// TODO(crbug.com/439247740): Fails on Win ASan and Android.
#if (BUILDFLAG(IS_WIN) && defined(ADDRESS_SANITIZER)) || BUILDFLAG(IS_ANDROID)
#define MAYBE_StartNavigateStopTask DISABLED_StartNavigateStopTask
#else
#define MAYBE_StartNavigateStopTask StartNavigateStopTask
#endif
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       MAYBE_StartNavigateStopTask) {
  TaskId first_task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  StubNavigationConfirmationRequestHandler(first_task_id);
  EXPECT_FALSE(first_task_id.is_null());

  PerformActionsFuture result_future;
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  std::unique_ptr<ToolRequest> action_request =
      std::make_unique<NavigateToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()), url);
  actor_keyed_service()->PerformActions(
      first_task_id, ToRequestList(action_request), ActorTaskMetadata(),
      result_future.GetCallback());
  ExpectOkResult(result_future);
  EXPECT_EQ(result_future.Get().size(), 1u);
  EXPECT_EQ(web_contents()->GetURL(), url);

  actor_keyed_service()->StopTask(first_task_id,
                                  ActorTask::StoppedReason::kTaskComplete);

  TaskId second_task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  EXPECT_FALSE(first_task_id.is_null());
  EXPECT_NE(first_task_id, second_task_id);
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       RequestTabObservation_HasMetadata) {
  const GURL url(
      "data:text/html,<html><head>"
      "<meta name=\"sis\" content=\"rose\">"
      "<meta name=\"sis\" content=\"ruth\">"
      "<meta name=\"sis\" content=\"val\">"
      "</head><body>Hello</body></html>");
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents(), url));

  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  TestFuture<ActorKeyedService::TabObservationResult> future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), task_id,
      std::nullopt, future.GetCallback());

  const ActorKeyedService::TabObservationResult& result = future.Get();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result.value());

  optimization_guide::proto::TabObservation observation;
  FillInTabObservation(**result, observation);

  ASSERT_TRUE(observation.has_metadata());
  const auto& metadata = observation.metadata();
  ASSERT_EQ(metadata.frame_metadata_size(), 1);
  const auto& frame_metadata = metadata.frame_metadata(0);
  ASSERT_EQ(frame_metadata.meta_tags_size(), 3);
  EXPECT_EQ(frame_metadata.meta_tags(0).name(), "sis");
  EXPECT_EQ(frame_metadata.meta_tags(0).content(), "rose");
  EXPECT_EQ(frame_metadata.meta_tags(1).name(), "sis");
  EXPECT_EQ(frame_metadata.meta_tags(1).content(), "ruth");
  EXPECT_EQ(frame_metadata.meta_tags(2).name(), "sis");
  EXPECT_EQ(frame_metadata.meta_tags(2).content(), "val");

  actor_keyed_service()->StopTask(task_id,
                                  ActorTask::StoppedReason::kTaskComplete);
}

// TODO(b/484011242): Fix flakiness and re-enable this test on Android.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_RequestTabObservation_HasScreenshotInfo \
  DISABLED_RequestTabObservation_HasScreenshotInfo
#else
#define MAYBE_RequestTabObservation_HasScreenshotInfo \
  RequestTabObservation_HasScreenshotInfo
#endif
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       MAYBE_RequestTabObservation_HasScreenshotInfo) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/simple_iframe.html");
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents(), url));

  content::RenderFrameHost* main_frame = web_contents()->GetPrimaryMainFrame();

  // Wait for main frame layout/render.
  {
    TestFuture<bool> future;
    main_frame->GetRenderWidgetHost()->InsertVisualStateCallback(
        future.GetCallback());
    ASSERT_TRUE(future.Wait()) << "Timeout waiting for syncing with renderer";
  }

  // Wait for child frame layout/render.
  {
    content::RenderFrameHost* child_frame =
        content::ChildFrameAt(main_frame, 0);
    ASSERT_TRUE(child_frame);

    TestFuture<bool> future;
    child_frame->GetRenderWidgetHost()->InsertVisualStateCallback(
        future.GetCallback());
    ASSERT_TRUE(future.Wait())
        << "Timeout waiting for syncing with subframe renderer";
  }

  content::WaitForCopyableViewInWebContents(web_contents());

  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  TestFuture<ActorKeyedService::TabObservationResult> future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), task_id,
      std::nullopt, future.GetCallback());

  const ActorKeyedService::TabObservationResult& result = future.Get();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result.value());

  optimization_guide::proto::TabObservation observation;
  FillInTabObservation(**result, observation);

  ASSERT_TRUE(observation.has_screenshot_info());
  const auto& screenshot_info = observation.screenshot_info();
  ASSERT_EQ(screenshot_info.iframe_info_size(), 1);
  const auto& iframe_info = screenshot_info.iframe_info(0);
  EXPECT_EQ(iframe_info.url(), embedded_https_test_server()
                                   .GetURL("example.com", "/actor/blank.html")
                                   .spec());
  EXPECT_TRUE(iframe_info.has_bounding_box());
  EXPECT_GE(iframe_info.bounding_box().x(), 0);
  EXPECT_GE(iframe_info.bounding_box().y(), 0);
  EXPECT_GT(iframe_info.bounding_box().width(), 0);
  EXPECT_GT(iframe_info.bounding_box().height(), 0);

  actor_keyed_service()->StopTask(task_id,
                                  ActorTask::StoppedReason::kTaskComplete);
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       RequestTabObservationSkipCrashedMainFrame) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  // Crash the main frame.
  {
    auto* main_frame_proc = web_contents()->GetPrimaryMainFrame()->GetProcess();
    if (!main_frame_proc->IsReady()) {
      // Wait for ChildProcessLauncher to finish launching before shutting down;
      // RenderProcessHost::Shutdown() returns false while the child process is
      // still starting (e.g. under slower HWASan startup).
      content::RenderProcessHostWatcher ready_obs(
          main_frame_proc,
          content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_READY);
      ASSERT_TRUE(ready_obs.Wait());
    }
    content::RenderProcessHostWatcher crashed_obs(
        main_frame_proc,
        content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    ASSERT_TRUE(main_frame_proc->Shutdown(content::RESULT_CODE_KILLED));
    crashed_obs.Wait();
  }

  TestFuture<ActorKeyedService::TabObservationResult> future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(active_tab()->GetHandle()), task_id,
      std::nullopt, future.GetCallback());

  const ActorKeyedService::TabObservationResult& result = future.Get();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->annotated_page_content_result.has_value());
  EXPECT_EQ(
      result.value()->annotated_page_content_result.error().status,
      optimization_guide::AIPageContentExtractionStatus::kMainFrameNotLive);
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(
      result.value()->screenshot_result.error().status,
      page_content_annotations::ScreenshotCaptureStatus::kNoViewOrSurface);

  // Crashing the main frame does not destroy the `WebContents`, so
  // `PageContextFetcher` still returns a `FetchPageContextResult` rather than
  // the error `FetchPageContextError::kWebContentsWentAway`. However, the APC
  // extraction fails because the main frame is not live. So the page context
  // fetch resolves to a different error.
  std::optional<std::string> error_message =
      ActorKeyedService::ExtractErrorMessageIfFailed(result);
  ASSERT_TRUE(error_message.has_value());
  EXPECT_THAT(error_message.value(), testing::HasSubstr("Main frame not live"));
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       CreateActorTabInBackground) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  StubNavigationConfirmationRequestHandler(task_id);

  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html")));

  actor::ActorTask* task = actor_keyed_service()->GetTask(task_id);
  actor::AddTabToTask(*active_tab(), *task);

  TestFuture<tabs::TabInterface*> future;
  SessionID initiator_window_id =
      sessions::SessionTabHelper::IdForTab(web_contents());

  // Call CreateActorTab to open a background tab.
  actor_keyed_service()->CreateActorTab(
      task_id, /* open_in_background = */ true, active_tab()->GetHandle(),
      initiator_window_id, future.GetCallback());

  tabs::TabInterface* new_tab = future.Get();

  // Make sure we can run actions on this new tab (this also ensures all new tab
  // animations are completed).
  PerformActionsFuture result_future;
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/simple.html");
  std::unique_ptr<ToolRequest> action_request =
      std::make_unique<NavigateToolRequest>(
          ActorSurfaceHandle::From(new_tab->GetHandle()), url);
  actor_keyed_service()->PerformActions(task_id, ToRequestList(action_request),
                                        ActorTaskMetadata(),
                                        result_future.GetCallback());
  ExpectOkResult(result_future);

  // New tab should remain in the background.
  ASSERT_NE(active_tab()->GetHandle(), new_tab->GetHandle());
  ASSERT_FALSE(new_tab->IsActivated());
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       RequestTabObservationSkipAsyncObservationInformation) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  // Navigate the active tab to a new page.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html")));

  actor::ActorTask* task = actor_keyed_service()->GetTask(task_id);
  actor::AddTabToTask(*active_tab(), *task);

  TestFuture<base::TimeTicks /*start_time*/,
             std::vector<actor::ToolResultWithLatencyInfo>, actor::TaskId,
             bool /*skip_async_observation_information*/,
             std::optional<page_content_annotations::ScreenshotOptions::
                               ScreenshotCollectionOptions>,
             std::unique_ptr<optimization_guide::proto::ActionsResult>,
             std::unique_ptr<actor::AggregatedJournal::PendingAsyncEntry>>
      future;
  actor::BuildActionsResultWithObservations(
      *GetProfile(), base::TimeTicks::Now(),
      std::vector<actor::ToolResultWithLatencyInfo>(), *task, true,
      std::nullopt, future.GetCallback());
  const std::unique_ptr<optimization_guide::proto::ActionsResult>&
      actions_result = future.Get<5>();
  ASSERT_TRUE(actions_result);
  EXPECT_EQ(actions_result->action_result(),
            static_cast<int32_t>(mojom::ActionResultCode::kOk));
  EXPECT_EQ(actions_result->tabs_size(), 1);
  EXPECT_FALSE(actions_result->tabs()[0].has_annotated_page_content());
  EXPECT_FALSE(actions_result->tabs()[0].has_screenshot());
}

// Verify that optimization_guide::proto::ActionsResult::extra_information is
// populated with extra information from the action results.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       BuildActionsResultWithExtraInformation) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  actor::ActorTask* task = actor_keyed_service()->GetTask(task_id);

  std::vector<actor::ToolResultWithLatencyInfo> action_results;

  // Add a successful result with an extra_information message
  // "Some extra info".
  auto ok_result = MakeOkResultWithMessage(/*requires_page_stabilization=*/true,
                                           "Some extra info");
  const base::TimeTicks now = base::TimeTicks::Now();
  action_results.emplace_back(now, now, std::move(ok_result));

  // Add a failed result.
  auto fail_result = mojom::ActionResult::New(
      mojom::ActionResultCode::kFormFillingDialogError,
      /*requires_page_stabilization=*/false, "Error message",
      /*script_tool_response=*/nullptr,
      /*execute_js_response=*/nullptr,
      /*execution_end_time=*/now, mojom::ScreenshotPolicy::kRequested,
      mojom::PageContentExtractionPolicy::kRequested,
      /*attempt_login_status=*/std::nullopt);
  action_results.emplace_back(now, now, std::move(fail_result));

  TestFuture<base::TimeTicks, std::vector<actor::ToolResultWithLatencyInfo>,
             actor::TaskId, bool,
             std::optional<page_content_annotations::ScreenshotOptions::
                               ScreenshotCollectionOptions>,
             std::unique_ptr<optimization_guide::proto::ActionsResult>,
             std::unique_ptr<actor::AggregatedJournal::PendingAsyncEntry>>
      future;

  actor::BuildActionsResultWithObservations(
      *GetProfile(), base::TimeTicks::Now(), std::move(action_results), *task,
      /*skip_async_observation_information=*/true, std::nullopt,
      future.GetCallback());

  const std::unique_ptr<optimization_guide::proto::ActionsResult>&
      actions_result = future.Get<5>();
  ASSERT_TRUE(actions_result);

  // We expect 2 entries in extra_information.
  // The first one should be "Some extra info".
  // The second one should be empty because it failed.
  ASSERT_EQ(actions_result->extra_information_size(), 2);
  EXPECT_EQ(actions_result->extra_information(0), "Some extra info");
  EXPECT_EQ(actions_result->extra_information(1), "");

  // The error message should be "Error message".
  EXPECT_EQ(actions_result->error_message(), "Error message");
  EXPECT_EQ(
      actions_result->action_result(),
      static_cast<int32_t>(mojom::ActionResultCode::kFormFillingDialogError));
}

#if !BUILDFLAG(IS_ANDROID)
// Reuses the initiator tab when it is showing the NTP.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       CreateActorTabReusesNtpInitiatorTab) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  tabs::TabInterface* tab = active_tab();
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(),
                                     GURL(chrome::kChromeUINewTabURL)));
  ASSERT_TRUE(search::IsNTPURL(main_frame()->GetLastCommittedURL()));
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  const int tab_count_before = window->GetTabStripModel()->count();

  TestFuture<tabs::TabInterface*> future;
  actor_keyed_service()->CreateActorTab(
      task_id, /*open_in_background=*/false, tab->GetHandle(),
      window->GetSessionID(), future.GetCallback());

  EXPECT_EQ(future.Take(), tab);
  EXPECT_EQ(tab_count_before, window->GetTabStripModel()->count());
}

// Reuses the initiator tab when it is showing about:blank.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       CreateActorTabReusesAboutBlankInitiatorTab) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  tabs::TabInterface* tab = active_tab();
  ASSERT_TRUE(
      content::NavigateToURL(tab->GetContents(), GURL(url::kAboutBlankURL)));
  ASSERT_TRUE(main_frame()->GetLastCommittedURL().IsAboutBlank());
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  const int tab_count_before = window->GetTabStripModel()->count();

  TestFuture<tabs::TabInterface*> future;
  actor_keyed_service()->CreateActorTab(
      task_id, /*open_in_background=*/false, tab->GetHandle(),
      window->GetSessionID(), future.GetCallback());

  EXPECT_EQ(future.Take(), tab);
  EXPECT_EQ(tab_count_before, window->GetTabStripModel()->count());

  // The reused tab now belongs to the task, so asking for another tab from it
  // must create a new one even though it is still about:blank.
  TestFuture<tabs::TabInterface*> second_future;
  actor_keyed_service()->CreateActorTab(
      task_id, /*open_in_background=*/false, tab->GetHandle(),
      window->GetSessionID(), second_future.GetCallback());

  tabs::TabInterface* second_tab = second_future.Take();
  ASSERT_NE(second_tab, nullptr);
  EXPECT_NE(second_tab, tab);
  EXPECT_EQ(tab_count_before + 1, window->GetTabStripModel()->count());
}

// Does not reuse an empty initiator tab that is owned by a different task.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       CreateActorTabDoesNotReuseEmptyTabOwnedByOtherTask) {
  TaskId first_task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  TaskId second_task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  tabs::TabInterface* tab = active_tab();
  ASSERT_TRUE(
      content::NavigateToURL(tab->GetContents(), GURL(url::kAboutBlankURL)));
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();

  // The first task reuses the empty tab and now owns it.
  TestFuture<tabs::TabInterface*> first_future;
  actor_keyed_service()->CreateActorTab(
      first_task_id, /*open_in_background=*/false, tab->GetHandle(),
      window->GetSessionID(), first_future.GetCallback());
  ASSERT_EQ(first_future.Take(), tab);
  ASSERT_TRUE(
      actor_keyed_service()
          ->GetTask(first_task_id)
          ->HasActorSurface(ActorSurfaceHandle::From(tab->GetHandle())));
  const int tab_count_before = window->GetTabStripModel()->count();

  // The second task must get a distinct tab even though the initiator is still
  // about:blank.
  TestFuture<tabs::TabInterface*> second_future;
  actor_keyed_service()->CreateActorTab(
      second_task_id, /*open_in_background=*/false, tab->GetHandle(),
      window->GetSessionID(), second_future.GetCallback());

  tabs::TabInterface* second_tab = second_future.Take();
  ASSERT_NE(second_tab, nullptr);
  EXPECT_NE(second_tab, tab);
  EXPECT_EQ(tab_count_before + 1, window->GetTabStripModel()->count());
}

// Creates a new tab when the initiator tab is showing a non-empty page.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       CreateActorTabDoesNotReuseNonEmptyInitiatorTab) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  tabs::TabInterface* tab = active_tab();
  ASSERT_TRUE(content::NavigateToURL(
      tab->GetContents(), embedded_test_server()->GetURL("/actor/blank.html")));
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  const int tab_count_before = window->GetTabStripModel()->count();

  TestFuture<tabs::TabInterface*> future;
  actor_keyed_service()->CreateActorTab(
      task_id, /*open_in_background=*/false, tab->GetHandle(),
      window->GetSessionID(), future.GetCallback());

  tabs::TabInterface* new_tab = future.Take();
  ASSERT_NE(new_tab, nullptr);
  EXPECT_NE(new_tab, tab);
  EXPECT_EQ(tab_count_before + 1, window->GetTabStripModel()->count());
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       AddsTabBlockedByCrossProfileCheck) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath profile_path =
      profile_manager->GenerateNextProfileDirectoryPath();
  Profile& profile2 =
      profiles::testing::CreateProfileSync(profile_manager, profile_path);

  BrowserWindowInterface* browser2 = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(&profile2, /*from_user_gesture=*/true));
  chrome::NewTab(browser2, NewTabTypes::kNoUserAction);
  tabs::TabInterface* tab2 = browser2->GetActiveTabInterface();

  ActorTask* task = actor_keyed_service()->GetTask(task_id);

  base::test::TestFuture<mojom::ActionResultPtr> future;
  task->AddActorSurface(ActorSurfaceHandle::From(tab2->GetHandle()),
                        /*stop_task_on_detach=*/true, future.GetCallback());

  auto result = future.Take();
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kActionTargetCrossProfile);

  browser2->GetWindow()->Close();
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       ObserveTabBlockedByCrossProfileCheck) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath profile_path =
      profile_manager->GenerateNextProfileDirectoryPath();
  Profile& profile2 =
      profiles::testing::CreateProfileSync(profile_manager, profile_path);

  BrowserWindowInterface* browser2 = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(&profile2, /*from_user_gesture=*/true));
  chrome::NewTab(browser2, NewTabTypes::kNoUserAction);
  tabs::TabInterface* tab2 = browser2->GetActiveTabInterface();

  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  task->SetState(ActorTask::State::kActing);

  task->ObserveActorSurfaceOnce(ActorSurfaceHandle::From(tab2->GetHandle()));

  EXPECT_FALSE(task->GetLastActedActorSurfaces().contains(
      ActorSurfaceHandle::From(tab2->GetHandle())));

  browser2->GetWindow()->Close();
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       AddTabRejectsUnissuedTabHandle) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);

  tabs::TabHandle unissued_handle(99999);
  base::test::TestFuture<mojom::ActionResultPtr> future;
  task->AddActorSurface(ActorSurfaceHandle::From(unissued_handle),
                        /*stop_task_on_detach=*/true, future.GetCallback());

  auto result = future.Take();
  ASSERT_TRUE(result);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kTabWentAway);
  EXPECT_FALSE(
      task->HasActorSurface(ActorSurfaceHandle::From(unissued_handle)));
  EXPECT_FALSE(task->GetActorSurfaces().contains(
      ActorSurfaceHandle::From(unissued_handle)));
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       CreateActorTabRejectsCrossProfileInitiatorWindow) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath profile_path =
      profile_manager->GenerateNextProfileDirectoryPath();
  Profile& profile2 =
      profiles::testing::CreateProfileSync(profile_manager, profile_path);

  BrowserWindowInterface* browser2 = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(&profile2, /*from_user_gesture=*/true));
  chrome::NewTab(browser2, NewTabTypes::kNoUserAction);
  const int profile2_tab_count_before = browser2->GetTabStripModel()->count();

  base::test::TestFuture<tabs::TabInterface*> future;
  actor_keyed_service()->CreateActorTab(
      task_id, /*open_in_background=*/false,
      /*initiator_tab_handle=*/tabs::TabHandle::Null(),
      browser2->GetSessionID(), future.GetCallback());

  tabs::TabInterface* new_tab = future.Take();
  ASSERT_NE(new_tab, nullptr);
  EXPECT_EQ(new_tab->GetProfile(), GetProfile());
  EXPECT_EQ(profile2_tab_count_before, browser2->GetTabStripModel()->count());

  browser2->GetWindow()->Close();
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       CreateActorTabRejectsCrossProfileInitiatorTab) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath profile_path =
      profile_manager->GenerateNextProfileDirectoryPath();
  Profile& profile2 =
      profiles::testing::CreateProfileSync(profile_manager, profile_path);

  BrowserWindowInterface* browser2 = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(&profile2, /*from_user_gesture=*/true));
  chrome::NewTab(browser2, NewTabTypes::kNoUserAction);
  tabs::TabInterface* tab2 = browser2->GetActiveTabInterface();
  ASSERT_NE(tab2, nullptr);
  ASSERT_TRUE(content::NavigateToURL(tab2->GetContents(),
                                     GURL(chrome::kChromeUINewTabURL)));
  ASSERT_TRUE(search::IsNTPURL(
      tab2->GetContents()->GetPrimaryMainFrame()->GetLastCommittedURL()));
  const int profile2_tab_count_before = browser2->GetTabStripModel()->count();

  base::test::TestFuture<tabs::TabInterface*> future;
  actor_keyed_service()->CreateActorTab(
      task_id, /*open_in_background=*/false, tab2->GetHandle(),
      browser2->GetSessionID(), future.GetCallback());

  tabs::TabInterface* new_tab = future.Take();
  EXPECT_EQ(new_tab, nullptr);
  EXPECT_EQ(profile2_tab_count_before, browser2->GetTabStripModel()->count());

  browser2->GetWindow()->Close();
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       RequestTabObservationRejectsCrossProfileTab) {
  TaskId task_id = actor_keyed_service()->CreateTask(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker());

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath profile_path =
      profile_manager->GenerateNextProfileDirectoryPath();
  Profile& profile2 =
      profiles::testing::CreateProfileSync(profile_manager, profile_path);

  BrowserWindowInterface* browser2 = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(&profile2, /*from_user_gesture=*/true));
  chrome::NewTab(browser2, NewTabTypes::kNoUserAction);
  tabs::TabInterface* tab2 = browser2->GetActiveTabInterface();

  base::test::TestFuture<ActorKeyedService::TabObservationResult> future;
  actor_keyed_service()->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(tab2->GetHandle()), task_id,
      /*screenshot_collection_options=*/std::nullopt, future.GetCallback());

  auto result = future.Take();
  EXPECT_FALSE(result.has_value());

  browser2->GetWindow()->Close();
}
#endif

#if BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       AndroidTaskExposesGeminiConversationId) {
  ActorTask* gemini_task =
      actor_keyed_service()->GetTask(actor_keyed_service()->CreateTask(
          TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator, std::nullopt,
                         TaskSourceInfo::Conversation{
                             TaskSourceInfo::Conversation::Provider::kGemini,
                             "conversation"}),
          NoEnterprisePolicyChecker()));
  ActorTask* glic_task =
      actor_keyed_service()->GetTask(actor_keyed_service()->CreateTask(
          TaskSourceInfo(TaskSourceInfo::Client::kGlic,
                         TaskSourceInfo::Conversation{
                             TaskSourceInfo::Conversation::Provider::kGemini,
                             "glic-conversation"}),
          NoEnterprisePolicyChecker()));
  ActorTask* other_task =
      actor_keyed_service()->GetTask(actor_keyed_service()->CreateTask(
          TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator, "session"),
          NoEnterprisePolicyChecker()));

  EXPECT_EQ(ActorTaskAndroid::GetForTask(gemini_task)->GetGlicConversationId(),
            "conversation");
  EXPECT_EQ(ActorTaskAndroid::GetForTask(glic_task)->GetGlicConversationId(),
            "glic-conversation");
  EXPECT_EQ(ActorTaskAndroid::GetForTask(other_task)->GetGlicConversationId(),
            std::nullopt);
}
#endif

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       ActorActionsRunnerExecuteWaitAction) {
  optimization_guide::proto::Actions actions;
  auto* action = actions.add_actions();
  auto* wait = action->mutable_wait();
  wait->set_wait_time_ms(10);
  actions.set_skip_async_observation_collection(true);

  base::RunLoop run_loop;
  auto runner = std::make_unique<ActorActionsRunner>(
      *GetProfile(), TestTaskSourceInfo(), std::move(actions),
      run_loop.QuitClosure());

  EXPECT_EQ(runner->result(), nullptr);
  runner->Start();
  run_loop.Run();

  std::unique_ptr<optimization_guide::proto::ActionsResult> result =
      runner->TakeResult();
  ASSERT_TRUE(result != nullptr);
  EXPECT_EQ(result->action_result(), 0);
  EXPECT_EQ(runner->TakeResult(), nullptr);
}

// Returns the index of the entry the tab's page is on.
int CurrentIndex(content::WebContents* web_contents) {
  return web_contents->GetController().GetLastCommittedEntryIndex();
}

// Returns whether the entry at `index` in `web_contents` is shared with `task`.
bool IsReached(ActorTask* task, content::WebContents* web_contents, int index) {
  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
  return task->IsHistoryEntryReachedByTask(
      ActorSurfaceHandle::From(tab->GetHandle()),
      *web_contents->GetController().GetEntryAtIndex(index));
}

// Creates a task and adds the active tab to it.
ActorTask* StartTaskOnActiveTab(ActorKeyedService* service,
                                tabs::TabInterface* tab) {
  ActorTask* task = service->GetTask(
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker()));
  TestFuture<mojom::ActionResultPtr> add_tab_result;
  task->AddActorSurface(ActorSurfaceHandle::From(tab->GetHandle()),
                        /*stop_task_on_detach=*/true,
                        add_tab_result.GetCallback());
  ExpectOkResult(add_tab_result);
  return task;
}

// Shared entries: the task's start entry and every entry the page is on while
// the actor controls it.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       HistoryEntriesReachedByTask_WhileActorControls) {
#if BUILDFLAG(IS_ANDROID)
  const bool prev_suppress = ui::ActorUiTabControllerAndroid::
      ShouldSuppressNavigationDialogsForTesting();
  ui::ActorUiTabControllerAndroid::SetSuppressNavigationDialogsForTesting(true);
  base::ScopedClosureRunner restore_suppress(base::BindOnce(
      &ui::ActorUiTabControllerAndroid::SetSuppressNavigationDialogsForTesting,
      prev_suppress));
#endif
  const GURL url_before =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html?a");
  const GURL url_start =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html?b");
  const GURL url_in_task =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html?c");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_before));
  const int before = CurrentIndex(web_contents());
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const int start = CurrentIndex(web_contents());

  ActorTask* task = StartTaskOnActiveTab(actor_keyed_service(), active_tab());

  // Only the entry the task started on is shared.
  EXPECT_TRUE(IsReached(task, web_contents(), start));
  EXPECT_FALSE(IsReached(task, web_contents(), before));

  // A navigation while the actor controls the tab is shared.
  ASSERT_TRUE(content::NavigateToURLFromRenderer(web_contents(), url_in_task));
  EXPECT_TRUE(IsReached(task, web_contents(), CurrentIndex(web_contents())));

  // Navigating back to an earlier entry while the actor controls the tab also
  // marks that entry as shared.
  content::TestNavigationObserver back_observer(web_contents());
#if BUILDFLAG(IS_ANDROID)
  web_contents()->GetController().GoToIndex(before);
#else
  ASSERT_TRUE(content::ExecJs(web_contents(), "history.go(-2);"));
#endif
  back_observer.Wait();
  ASSERT_EQ(web_contents()->GetURL(), url_before);
  EXPECT_TRUE(IsReached(task, web_contents(), before));

  actor_keyed_service()->StopTask(task->id(),
                                  ActorTask::StoppedReason::kTaskComplete);
}

// Of the pages visited while paused, only the one current at resume is shared.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       HistoryEntriesReachedByTask_UserNavigationWhilePaused) {
  const GURL url_start =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html?a");
  const GURL url_user_left =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html?b");
  const GURL url_at_resume =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html?c");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  ActorTask* task = StartTaskOnActiveTab(actor_keyed_service(), active_tab());

  task->Pause(/*from_actor=*/false);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_user_left));
  const int user_left = CurrentIndex(web_contents());
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_at_resume));
  const int at_resume = CurrentIndex(web_contents());
  EXPECT_FALSE(IsReached(task, web_contents(), at_resume));

  task->Resume();
  EXPECT_TRUE(IsReached(task, web_contents(), at_resume));
  EXPECT_FALSE(IsReached(task, web_contents(), user_left));

  actor_keyed_service()->StopTask(task->id(),
                                  ActorTask::StoppedReason::kTaskComplete);
}

// After an interrupt with user control, navigations are tracked again.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       HistoryEntriesReachedByTask_InterruptWithUserControl) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html")));
  ActorTask* task = StartTaskOnActiveTab(actor_keyed_service(), active_tab());
  task->SetState(ActorTask::State::kReflecting);

  task->Interrupt(/*retain_user_control=*/true);
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_https_test_server().GetURL(
                          "example.com", "/actor/blank.html?user_left")));
  const int user_left = CurrentIndex(web_contents());
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_https_test_server().GetURL(
                          "example.com", "/actor/blank.html?at_uninterrupt")));
  const int at_uninterrupt = CurrentIndex(web_contents());
  task->Uninterrupt(ActorTask::State::kReflecting);

  ASSERT_TRUE(content::NavigateToURLFromRenderer(
      web_contents(), embedded_https_test_server().GetURL(
                          "example.com", "/actor/blank.html?actor")));
  EXPECT_TRUE(IsReached(task, web_contents(), CurrentIndex(web_contents())));
  EXPECT_TRUE(IsReached(task, web_contents(), at_uninterrupt));
  EXPECT_FALSE(IsReached(task, web_contents(), user_left));

  actor_keyed_service()->StopTask(task->id(),
                                  ActorTask::StoppedReason::kTaskComplete);
}

// An entry whose URL is replaced while the task is paused is no longer shared.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       HistoryEntriesReachedByTask_ReplacedWhilePaused) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html")));
  const int start = CurrentIndex(web_contents());
  ActorTask* task = StartTaskOnActiveTab(actor_keyed_service(), active_tab());
  ASSERT_TRUE(IsReached(task, web_contents(), start));

  task->Pause(/*from_actor=*/false);
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "history.replaceState({}, '', '?code=secret');"
                              "history.pushState({}, '', '?next');"));
  task->Resume();

  EXPECT_FALSE(IsReached(task, web_contents(), start));
  EXPECT_TRUE(IsReached(task, web_contents(), CurrentIndex(web_contents())));

  actor_keyed_service()->StopTask(task->id(),
                                  ActorTask::StoppedReason::kTaskComplete);
}

// Tracked entries are pruned when NavigationController evicts them, keeping
// the tracked set bounded by the controller's entry count.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       HistoryEntriesReachedByTask_PrunesEvictedEntries) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_https_test_server().GetURL(
                          "example.com", "/actor/blank.html?start")));
  const int start = CurrentIndex(web_contents());
  ActorTask* task = StartTaskOnActiveTab(actor_keyed_service(), active_tab());
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  // Push three forward entries under actor control, then go back to `start`
  // and push a new entry so NavigationController prunes the three forward ones.
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "history.pushState({}, '', '?a');"
                              "history.pushState({}, '', '?b');"
                              "history.pushState({}, '', '?c');"));
  ASSERT_EQ(task->GetHistoryEntriesReachedCountForTesting(surface), 4u);

  content::TestNavigationObserver back_observer(web_contents());
  web_contents()->GetController().GoToIndex(start);
  back_observer.Wait();
  ASSERT_EQ(CurrentIndex(web_contents()), start);

  ASSERT_TRUE(
      content::ExecJs(web_contents(), "history.pushState({}, '', '?d');"));
  const int after_prune = CurrentIndex(web_contents());

  EXPECT_EQ(task->GetHistoryEntriesReachedCountForTesting(surface), 2u);
  EXPECT_LE(
      task->GetHistoryEntriesReachedCountForTesting(surface),
      static_cast<size_t>(web_contents()->GetController().GetEntryCount()));
  EXPECT_TRUE(IsReached(task, web_contents(), start));
  EXPECT_TRUE(IsReached(task, web_contents(), after_prune));

  actor_keyed_service()->StopTask(task->id(),
                                  ActorTask::StoppedReason::kTaskComplete);
}

#if !BUILDFLAG(IS_ANDROID)
// Shared entries carry over to the cloned entries when the tab is discarded.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       HistoryEntriesReachedByTask_Discard) {
  const GURL url_before =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html?a");
  const GURL url_start =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html?b");
  const GURL url_in_task =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html?c");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_before));
  const int before = CurrentIndex(web_contents());
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const int start = CurrentIndex(web_contents());
  ActorTask* task = StartTaskOnActiveTab(actor_keyed_service(), active_tab());
  ASSERT_TRUE(content::NavigateToURLFromRenderer(web_contents(), url_in_task));
  const int in_task = CurrentIndex(web_contents());

  content::WebContents* old_contents = web_contents();
  ASSERT_TRUE(resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
                  old_contents)
                  ->DiscardTab(::mojom::LifecycleUnitDiscardReason::URGENT));
  content::WebContents* new_contents = active_tab()->GetContents();
  if (base::FeatureList::IsEnabled(::features::kWebContentsDiscard)) {
    ASSERT_EQ(new_contents, old_contents);
  } else {
    ASSERT_NE(new_contents, old_contents);
  }
  ASSERT_TRUE(new_contents->WasDiscarded());

  EXPECT_FALSE(IsReached(task, new_contents, before));
  EXPECT_TRUE(IsReached(task, new_contents, start));
  EXPECT_TRUE(IsReached(task, new_contents, in_task));

  actor_keyed_service()->StopTask(task->id(),
                                  ActorTask::StoppedReason::kTaskComplete);
}

// Shared entries survive a discard while the task is paused.
IN_PROC_BROWSER_TEST_F(ActorKeyedServiceBrowserTest,
                       HistoryEntriesReachedByTask_DiscardWhilePaused) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html")));
  ActorTask* task = StartTaskOnActiveTab(actor_keyed_service(), active_tab());
  ASSERT_TRUE(content::NavigateToURLFromRenderer(
      web_contents(), embedded_https_test_server().GetURL(
                          "example.com", "/actor/blank.html?in_task")));
  const int in_task = CurrentIndex(web_contents());

  task->Pause(/*from_actor=*/false);
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_https_test_server().GetURL(
                          "example.com", "/actor/blank.html?user")));
  const int user = CurrentIndex(web_contents());
  content::WebContents* old_contents = web_contents();
  ASSERT_TRUE(resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
                  old_contents)
                  ->DiscardTab(::mojom::LifecycleUnitDiscardReason::URGENT));
  content::WebContents* new_contents = active_tab()->GetContents();
  if (base::FeatureList::IsEnabled(::features::kWebContentsDiscard)) {
    ASSERT_EQ(new_contents, old_contents);
  } else {
    ASSERT_NE(new_contents, old_contents);
  }
  ASSERT_TRUE(new_contents->WasDiscarded());

  EXPECT_TRUE(IsReached(task, new_contents, in_task));
  EXPECT_FALSE(IsReached(task, new_contents, user));

  actor_keyed_service()->StopTask(task->id(),
                                  ActorTask::StoppedReason::kTaskComplete);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace actor
