// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tab_observation_controller.h"

#include "base/barrier_closure.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#else
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#endif

namespace actor {

namespace {

// TODO(bokan): These should probably be shared constants.
BASE_FEATURE(kGlicReloadAfterPerformActionsCrash,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kGlicRetryFailedObservations, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<base::TimeDelta> kObservationRetryDelay{
    &kGlicRetryFailedObservations, "delay", base::Seconds(5)};

// Returns the ID a page is observed under: a tab's tab ID, which window
// observations and clients also use, or a headless page's surface ID, since it
// has no tab.
int32_t GetObservationId(ActorSurfaceHandle actor_surface_handle) {
  const tabs::TabHandle tab_handle = actor_surface_handle.GetTabHandle();
  return tab_handle != tabs::TabHandle::Null()
             ? tab_handle.raw_value()
             : actor_surface_handle.raw_value();
}

ActorSurface* GetCrashedSurface(actor::ActorTask& task) {
  for (ActorSurfaceHandle actor_surface_handle :
       task.GetLastActedActorSurfaces()) {
    ActorSurface* actor_surface = actor_surface_handle.Get();
    if (!actor_surface) {
      continue;
    }

    content::WebContents* contents = actor_surface->GetWebContents();
    if (contents && contents->IsCrashed()) {
      return actor_surface;
    }
  }

  return nullptr;
}

optimization_guide::proto::TabObservation::TabObservationResult
ToTabObservationResult(page_content_annotations::FetchPageContextError error) {
  using optimization_guide::proto::TabObservation;
  switch (error) {
    case page_content_annotations::FetchPageContextError::kUnknown:
      return TabObservation::TAB_OBSERVATION_UNKNOWN_ERROR;
    case page_content_annotations::FetchPageContextError::kWebContentsChanged:
      return TabObservation::TAB_OBSERVATION_WEB_CONTENTS_CHANGED;
    case page_content_annotations::FetchPageContextError::
        kPageContextNotEligible:
      return TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE;
    case page_content_annotations::FetchPageContextError::kWebContentsWentAway:
      return TabObservation::TAB_OBSERVATION_TAB_WENT_AWAY;
  }
}

bool HasScriptToolResults(
    const std::vector<actor::ToolResultWithLatencyInfo>& action_results) {
  for (const auto& res : action_results) {
    const auto& action_result = res.tool_result.deprecated_action_result();
    if (action_result && action_result->script_tool_response &&
        action_result->script_tool_response->result) {
      return true;
    }
  }
  return false;
}

}  // namespace

ObservationResult::ObservationResult() = default;
ObservationResult::~ObservationResult() = default;

TabObservationController::TabObservationController(
    Profile* profile,
    TaskId task_id,
    base::TimeTicks start_time,
    bool skip_async_observation_information,
    std::vector<actor::ToolResultWithLatencyInfo> action_results,
    TabObservationStrategy observation_strategy,
    DoneCallback done_callback)
    : profile_(profile),
      task_id_(task_id),
      start_time_(start_time),
      skip_async_observation_information_(skip_async_observation_information),
      action_results_(std::move(action_results)),
      observation_strategy_(std::move(observation_strategy)),
      done_callback_(std::move(done_callback)) {
  observation_strategy_.Lock();
}

TabObservationController::~TabObservationController() = default;

void TabObservationController::Start() {
  CHECK(!result_);
  CHECK(GetActorTask());
  result_ = std::make_unique<ObservationResult>();
  StartImpl();
}

void TabObservationController::OnTabObservationFetchedForTesting(
    ActorSurfaceHandle actor_surface_handle,
    optimization_guide::proto::TabObservation* observation,
    ActorKeyedService::TabObservationResult result) {
  if (!result_) {
    result_ = std::make_unique<ObservationResult>();
  }
  OnTabObservationFetched(actor_surface_handle, observation,
                          base::TimeTicks::Now(), base::DoNothing(),
                          std::move(result));
}

void TabObservationController::StartImpl() {
  ActorTask* task = GetActorTask();
  if (!task) {
    OnAllObservationsDone();
    return;
  }

  if (base::FeatureList::IsEnabled(kGlicReloadAfterPerformActionsCrash) &&
      !attempted_reload_after_crash_) {
    if (ActorSurface* crashed_surface = GetCrashedSurface(*task)) {
      attempted_reload_after_crash_ = true;
      if (ReloadCrashedSurface(*crashed_surface)) {
        return;
      }
    }
  }

  PerformObservation();
}

void TabObservationController::PerformObservation() {
  ActorTask* task = GetActorTask();
  if (!task) {
    OnAllObservationsDone();
    return;
  }

  // Reset the result object if this is a retry.
  result_ = std::make_unique<ObservationResult>();

  PopulateWindowObservations(task);
  std::vector<ActorSurfaceHandle> tabs_to_fetch = PopulateTabObservations(task);

  StartFetchingObservations(tabs_to_fetch);
}

void TabObservationController::PopulateWindowObservations(ActorTask* task) {
#if !BUILDFLAG(IS_ANDROID)
  ProfileBrowserCollection::GetForProfile(profile_)->ForEach(
      [this](BrowserWindowInterface* browser) {
        optimization_guide::proto::WindowObservation window_observation;
        window_observation.set_id(browser->GetSessionID().id());
        window_observation.set_active(browser->IsActive());

        if (tabs::TabInterface* tab = browser->GetActiveTabInterface()) {
          window_observation.set_activated_tab_id(tab->GetHandle().raw_value());
        }

        for (const tabs::TabInterface* tab : *browser->GetTabStripModel()) {
          window_observation.add_tab_ids(tab->GetHandle().raw_value());
        }
        result_->window_observations.push_back(std::move(window_observation));
        return true;
      });
#else
  GlobalBrowserCollection* browser_collection =
      GlobalBrowserCollection::GetInstance();
  browser_collection->ForEach(
      [this](BrowserWindowInterface* browser) {
        if (browser->GetProfile() != profile_) {
          return true;
        }

        optimization_guide::proto::WindowObservation window_observation;
        window_observation.set_id(browser->GetSessionID().id());
        window_observation.set_active(result_->window_observations.empty());

        if (TabListInterface* tab_list = TabListInterface::From(browser)) {
          if (tabs::TabInterface* active_tab = tab_list->GetActiveTab()) {
            window_observation.set_activated_tab_id(
                active_tab->GetHandle().raw_value());
          }

          for (const tabs::TabInterface* tab : tab_list->GetAllTabs()) {
            window_observation.add_tab_ids(tab->GetHandle().raw_value());
          }
        }

        result_->window_observations.push_back(std::move(window_observation));
        return true;
      },
      BrowserCollection::Order::kActivation);

  // Background actor tabs are detached from their TabModel, so they are not in
  // any BrowserWindowInterface. GlobalBrowserCollection on Android only tracks
  // Activity-backed windows (via ChromeAndroidTaskTracker), so report these
  // tabs separately.
  PopulateAndroidOffscreenWindowObservations(task);
#endif
  PopulateHeadlessWindowObservations(task);
}

void TabObservationController::PopulateHeadlessWindowObservations(
    ActorTask* task) {
  // Clients expect every observed page to be in a window, so report each
  // headless page in a virtual window with the page's own ID. That ID is
  // negative while `kUseTabHandleAsSurfaceHandle` is enabled, so it can't
  // collide with a real window's ID.
  for (const ActorSurfaceHandle& handle : task->GetLastActedActorSurfaces()) {
    const ActorSurface* surface = handle.Get();
    if (!surface || surface->IsTab()) {
      continue;
    }
    const int32_t id = GetObservationId(handle);
    optimization_guide::proto::WindowObservation window_observation;
    window_observation.set_id(id);
    // Mark the window active (most recently used) so actuation on the page
    // continues.
    window_observation.set_active(true);
    window_observation.set_activated_tab_id(id);
    window_observation.add_tab_ids(id);
    result_->window_observations.push_back(std::move(window_observation));
  }
}

#if BUILDFLAG(IS_ANDROID)
void TabObservationController::PopulateAndroidOffscreenWindowObservations(
    ActorTask* task) {
  for (const ActorSurfaceHandle& actor_surface_handle :
       task->GetLastActedActorSurfaces()) {
    const tabs::TabHandle handle = actor_surface_handle.GetTabHandle();
    tabs::TabInterface* tab = handle.Get();
    if (!tab) {
      continue;
    }
    TabAndroid* tab_android = TabAndroid::FromTabHandle(handle);
    if (tab_android && tab_android->IsOffscreenRendering()) {
      SessionID virtual_window_id = tab_android->GetWindowId();

      // Check if we already have a window observation for this virtual window.
      optimization_guide::proto::WindowObservation* existing_observer = nullptr;
      for (auto& observer : result_->window_observations) {
        if (observer.id() == virtual_window_id.id()) {
          existing_observer = &observer;
          break;
        }
      }

      if (existing_observer) {
        // If the window already exists in observations, append this tab to it.
        existing_observer->add_tab_ids(handle.raw_value());
      } else {
        // Create a new window observation for the virtual window.
        optimization_guide::proto::WindowObservation window_observation;
        window_observation.set_id(virtual_window_id.id());
        // Offscreen tabs are only kept around for running the actor tasks.
        // Any acted tabs should be marked active for the actuation to continue.
        window_observation.set_active(true);
        // TODO: This code assumes single tab actuation. Track active tab ID in
        // offscreen manager for multi tab support.
        window_observation.set_activated_tab_id(handle.raw_value());
        window_observation.add_tab_ids(handle.raw_value());
        result_->window_observations.push_back(std::move(window_observation));
      }
    }
  }
}
#endif

std::vector<ActorSurfaceHandle>
TabObservationController::PopulateTabObservations(ActorTask* task) {
  std::vector<ActorSurfaceHandle> tabs_to_fetch;
  const ActorTask::ActorSurfaceHandleSet last_acted_actor_surfaces =
      task->GetLastActedActorSurfaces();
  for (ActorSurfaceHandle actor_surface_handle : last_acted_actor_surfaces) {
    ActorSurface* actor_surface = actor_surface_handle.Get();
    optimization_guide::proto::TabObservation tab_observation;
    tab_observation.set_id(GetObservationId(actor_surface_handle));

    if (!actor_surface) {
      tab_observation.set_result(optimization_guide::proto::TabObservation::
                                     TAB_OBSERVATION_TAB_WENT_AWAY);
    } else if (!actor_surface->GetWebContents()
                    ->GetPrimaryMainFrame()
                    ->IsRenderFrameLive()) {
      tab_observation.set_result(optimization_guide::proto::TabObservation::
                                     TAB_OBSERVATION_PAGE_CRASHED);
    } else {
      bool take_screenshot = ShouldTakeScreenshot(actor_surface_handle);
      bool extract_apc = ShouldExtractPageContent(actor_surface_handle);

      if (skip_async_observation_information_ ||
          (!take_screenshot && !extract_apc)) {
        tab_observation.set_result(
            optimization_guide::proto::TabObservation::TAB_OBSERVATION_OK);
        if (!skip_async_observation_information_ &&
            HasScriptToolResults(action_results_)) {
          actor::CopyScriptToolResults(
              *tab_observation.mutable_annotated_page_content()
                   ->mutable_main_frame_data(),
              action_results_);
        }
      } else {
        tabs_to_fetch.push_back(actor_surface_handle);
      }
    }

    result_->tab_observations.push_back(std::move(tab_observation));
  }

  // Add additional observations (e.g. from LoadAndExtractTool).
  for (const auto& additional_obs : task->GetAdditionalTabObservations()) {
    if (last_acted_actor_surfaces.contains(
            ActorSurfaceHandle::From(tabs::TabHandle(additional_obs.id())))) {
      continue;
    }
    result_->tab_observations.push_back(additional_obs);
  }

  return tabs_to_fetch;
}

void TabObservationController::StartFetchingObservations(
    const std::vector<ActorSurfaceHandle>& tabs_to_fetch) {
  actor::RecordPageContextTabCount(tabs_to_fetch.size());

  if (tabs_to_fetch.empty()) {
    OnAllObservationsDone();
    return;
  }

  base::RepeatingClosure barrier = base::BarrierClosure(
      tabs_to_fetch.size(),
      base::BindOnce(&TabObservationController::OnAllObservationsDone,
                     weak_ptr_factory_.GetWeakPtr()));

  for (ActorSurfaceHandle actor_surface_handle : tabs_to_fetch) {
    // Find the observation we just added.
    optimization_guide::proto::TabObservation* observation = nullptr;
    for (auto& obs : result_->tab_observations) {
      if (obs.id() == GetObservationId(actor_surface_handle)) {
        observation = &obs;
        break;
      }
    }
    CHECK(observation);

    FetchObservation(actor_surface_handle, observation, barrier);
  }
}

void TabObservationController::FetchObservation(
    ActorSurfaceHandle actor_surface_handle,
    optimization_guide::proto::TabObservation* observation,
    base::RepeatingClosure barrier) {
  auto* actor_service = actor::ActorKeyedService::Get(profile_);

  actor_service->RequestActorSurfaceObservation(
      actor_surface_handle, task_id_, screenshot_collection_options_,
      base::BindOnce(&TabObservationController::OnTabObservationFetched,
                     weak_ptr_factory_.GetWeakPtr(), actor_surface_handle,
                     observation, base::TimeTicks::Now(), barrier));
}

void TabObservationController::OnTabObservationFetched(
    ActorSurfaceHandle actor_surface_handle,
    optimization_guide::proto::TabObservation* observation,
    base::TimeTicks fetch_start_time,
    base::RepeatingClosure barrier,
    ActorKeyedService::TabObservationResult result) {
  base::ScopedClosureRunner run_barrier_at_return(barrier);

  ActorSurface* const actor_surface = actor_surface_handle.Get();

  if (!actor_surface || !actor_surface->GetWebContents()) {
    observation->set_result(optimization_guide::proto::TabObservation::
                                TAB_OBSERVATION_TAB_WENT_AWAY);
  } else if (actor_surface->GetWebContents()->IsCrashed()) {
    observation->set_result(optimization_guide::proto::TabObservation::
                                TAB_OBSERVATION_PAGE_CRASHED);
  } else if (!result.has_value()) {
    observation->set_result(ToTabObservationResult(result.error().error_code));
  } else {
    bool take_screenshot = ShouldTakeScreenshot(actor_surface_handle);
    bool extract_apc = ShouldExtractPageContent(actor_surface_handle);

    page_content_annotations::FetchPageContextResult& fetch_result = **result;
    bool has_apc = fetch_result.annotated_page_content_result.has_value();
    if (extract_apc) {
      actor::RecordPageContextApcStatus(
          has_apc ? optimization_guide::AIPageContentExtractionStatus::kSuccess
                  : fetch_result.annotated_page_content_result.error().status);
    }
    observation->set_annotated_page_content_result(
        has_apc || !extract_apc
            ? optimization_guide::proto::TabObservation::
                  ANNOTATED_PAGE_CONTENT_OK
            : ToAnnotatedPageContentResult(
                  fetch_result.annotated_page_content_result.error().status));

    bool has_screenshot = fetch_result.screenshot_result.has_value();
    bool screenshot_required =
        !base::FeatureList::IsEnabled(actor::kGlicActorSkipScreenshot) &&
        take_screenshot;
    if (screenshot_required) {
      actor::RecordPageContextScreenshotStatus(
          has_screenshot
              ? page_content_annotations::ScreenshotCaptureStatus::kSuccess
              : fetch_result.screenshot_result.error().status);
    }
    observation->set_screenshot_result(
        has_screenshot || !screenshot_required
            ? optimization_guide::proto::TabObservation::SCREENSHOT_OK
            : ToScreenshotResult(
                  fetch_result.screenshot_result.error().status));

    if ((!has_apc && extract_apc) || (screenshot_required && !has_screenshot)) {
      observation->set_result(optimization_guide::proto::TabObservation::
                                  TAB_OBSERVATION_FETCH_ERROR);
    } else {
      observation->set_result(
          optimization_guide::proto::TabObservation::TAB_OBSERVATION_OK);
    }

    // Populate latency steps.
    if (has_apc) {
      optimization_guide::proto::ActionsResult_LatencyInformation_LatencyStep
          latency_step;
      latency_step.mutable_annotated_page_content()->set_id(observation->id());
      latency_step.set_latency_start_ms(
          (fetch_start_time - start_time_).InMilliseconds());
      latency_step.set_latency_stop_ms(
          (fetch_result.annotated_page_content_result.value().end_time -
           start_time_)
              .InMilliseconds());
      result_->latency_steps.push_back(std::move(latency_step));
      actor::RecordPageContextApcDuration(
          fetch_result.annotated_page_content_result.value().end_time -
          fetch_start_time);
    }

    if (has_screenshot) {
      optimization_guide::proto::ActionsResult_LatencyInformation_LatencyStep
          latency_step;
      latency_step.mutable_screenshot()->set_id(observation->id());
      latency_step.set_latency_start_ms(
          (fetch_start_time - start_time_).InMilliseconds());
      latency_step.set_latency_stop_ms(
          (fetch_result.screenshot_result.value().end_time - start_time_)
              .InMilliseconds());
      result_->latency_steps.push_back(std::move(latency_step));
      RecordPageContextScreenshotDuration(
          fetch_result.screenshot_result.value().end_time - fetch_start_time);
    }

    if (!GetTabObservationResultOverrideForTesting().is_null()) {  // IN-TEST
      GetTabObservationResultOverrideForTesting().Run(             // IN-TEST
          observation, **result);
    }

    if (has_apc) {
      // Copy script tool results if any.
      //
      // TODO(b/489841640): Remove this once migration to
      // ActionsResult.script_tool_results is done.
      CopyScriptToolResults(*fetch_result.annotated_page_content_result->proto
                                 .mutable_main_frame_data(),
                            action_results_);
    }

    FillInTabObservation(fetch_result, *observation);

    if (!take_screenshot) {
      observation->clear_screenshot();
      observation->clear_screenshot_mime_type();
    }
    if (!extract_apc) {
      observation->clear_annotated_page_content();
      if (HasScriptToolResults(action_results_)) {
        actor::CopyScriptToolResults(
            *observation->mutable_annotated_page_content()
                 ->mutable_main_frame_data(),
            action_results_);
      }
    }
  }
}

void TabObservationController::OnAllObservationsDone() {
  if (base::FeatureList::IsEnabled(kGlicRetryFailedObservations) &&
      !attempted_observation_retry_) {
    bool has_failure = false;
    for (const auto& obs : result_->tab_observations) {
      if (obs.result() !=
              optimization_guide::proto::TabObservation::TAB_OBSERVATION_OK &&
          obs.result() != optimization_guide::proto::TabObservation::
                              TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE) {
        has_failure = true;
        break;
      }
    }

    if (has_failure) {
      attempted_observation_retry_ = true;
      ScheduleRetry();
      return;
    }
  }

  result_->attempted_observation_retry = attempted_observation_retry_;
  std::move(done_callback_).Run(this, std::move(result_));
}

bool TabObservationController::ReloadCrashedSurface(
    ActorSurface& crashed_surface) {
  content::WebContents* contents = crashed_surface.GetWebContents();
  if (!contents) {
    return false;
  }

  auto* actor_service = actor::ActorKeyedService::Get(profile_);
  reload_observer_ = std::make_unique<actor::ObservationDelayController>(
      task_id_, actor_service->GetJournal());

  contents->GetController().Reload(content::ReloadType::NORMAL, true);
  reload_observer_->Wait(crashed_surface,
                         base::BindOnce(&TabObservationController::OnReloadDone,
                                        weak_ptr_factory_.GetWeakPtr(),
                                        crashed_surface.GetHandle()));
  return true;
}

void TabObservationController::OnReloadDone(
    ActorSurfaceHandle actor_surface_handle,
    ObservationDelayController::Result reload_result) {
  if (reload_result ==
      actor::ObservationDelayController::Result::kPageNavigated) {
    ActorSurface* actor_surface = actor_surface_handle.Get();
    if (actor_surface) {
      size_t last_navigation_count = reload_observer_->NavigationCount();
      auto* actor_service = actor::ActorKeyedService::Get(profile_);
      reload_observer_ = std::make_unique<actor::ObservationDelayController>(
          task_id_, actor_service->GetJournal());
      reload_observer_->SetNavigationCount(last_navigation_count + 1);
      reload_observer_->Wait(
          *actor_surface,
          base::BindOnce(&TabObservationController::OnReloadDone,
                         weak_ptr_factory_.GetWeakPtr(), actor_surface_handle));
      return;
    }
  }

  reload_observer_.reset();
  StartImpl();
}

void TabObservationController::ScheduleRetry() {
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&TabObservationController::PerformObservation,
                     weak_ptr_factory_.GetWeakPtr()),
      kObservationRetryDelay.Get());
}

ActorTask* TabObservationController::GetActorTask() const {
  auto* actor_service = actor::ActorKeyedService::Get(profile_);
  return actor_service ? actor_service->GetTask(task_id_) : nullptr;
}

bool TabObservationController::ShouldTakeScreenshot(
    ActorSurfaceHandle actor_surface_handle) const {
  switch (observation_strategy_.GetScreenshotPolicy(actor_surface_handle)) {
    case ScreenshotPolicy::kSkipped:
      return false;
    case ScreenshotPolicy::kRequested:
      return base::FeatureList::IsEnabled(
          actor::kActorObserveScreenshotDefault);
    case ScreenshotPolicy::kRequired:
      return true;
  }
}

bool TabObservationController::ShouldExtractPageContent(
    ActorSurfaceHandle actor_surface_handle) const {
  switch (observation_strategy_.GetPageContentExtractionPolicy(
      actor_surface_handle)) {
    case PageContentExtractionPolicy::kSkipped:
      return false;
    case PageContentExtractionPolicy::kRequested:
      return base::FeatureList::IsEnabled(
          actor::kActorObservePageContentDefault);
    case PageContentExtractionPolicy::kRequired:
      return true;
  }
}

}  // namespace actor
