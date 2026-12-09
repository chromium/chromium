// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/load_and_extract_content_tool.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/barrier_callback.h"
#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/validate_url_util.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

using TabObservation = ::optimization_guide::proto::TabObservation;

namespace actor {

namespace {

// TODO(b/484078735): Remove this once we can hook into existing tab
// observation infra.
void FillInTabObservationMetadata(
    const blink::mojom::PageMetadataPtr& mojom_metadata,
    TabObservation& tab_observation) {
  if (!mojom_metadata) {
    return;
  }

  auto* proto_metadata = tab_observation.mutable_metadata();
  for (const auto& mojom_frame_metadata : mojom_metadata->frame_metadata) {
    auto* proto_frame_metadata = proto_metadata->add_frame_metadata();
    proto_frame_metadata->set_url(mojom_frame_metadata->url.spec());
    for (const auto& mojom_meta_tag : mojom_frame_metadata->meta_tags) {
      auto* proto_meta_tag = proto_frame_metadata->add_meta_tags();
      proto_meta_tag->set_name(mojom_meta_tag->name);
      proto_meta_tag->set_content(mojom_meta_tag->content);
    }
  }
}

void OnValidatedAllUrls(DeprecatedToolCallback overall_callback,
                        std::vector<mojom::ActionResultPtr> results) {
  for (auto& result : results) {
    // In the case of multiple errors, we arbitrarily return the first.
    if (!IsOk(result->code)) {
      PostResponseTask(std::move(overall_callback), std::move(result));
      return;
    }
  }
  PostResponseTask(std::move(overall_callback), MakeOkResult());
}

mojom::ActionResultPtr LogIfValidationFailed(AggregatedJournal& journal,
                                             TaskId task_id,
                                             const GURL& url,
                                             mojom::ActionResultPtr result) {
  if (!IsOk(result->code)) {
    journal.Log(url, task_id, "LoadAndExtractContentTool::ValidateUrlFailed",
                JournalDetailsBuilder()
                    .Add("action_result_code", static_cast<int>(result->code))
                    .Build());
  }
  return result;
}

// Closes the page backing `actor_surface_handle`, if it still exists. The tool
// only creates tabs; a headless page is instead destroyed by dropping the
// ScopedHeadlessActorSurface that owns it.
void CloseActorSurface(ActorSurfaceHandle actor_surface_handle) {
  ActorSurface* actor_surface = actor_surface_handle.Get();
  if (!actor_surface) {
    return;
  }
  std::optional<tabs::TabHandle> tab_handle = actor_surface->GetTabHandle();
  if (tabs::TabInterface* tab = tab_handle ? tab_handle->Get() : nullptr) {
    tab->Close();
  }
}

}  // namespace

// The internal result for a single tab.
enum class LoadAndExtractContentTool::PerTabResultCode {
  kOk,
  kNewTabCreationFailed,
  kNavigateCommittedErrorPage,
  kLoadAndExtractContentExtractionFailed,
  kUrlChangedDuringExtraction,
  kPageContextNotEligible,
  kTabWentAway,
  kWindowWentAway,
  kToolTimeout,
};

// Manages waiting for a tab to finish navigating and then delegation to the
// `ObservationDelayController` to wait for page stability. Begins waiting after
// initial navigation to about:blank is complete. Invokes the callback once the
// page is stable (or an error occurs).
class LoadAndExtractContentTool::TabObservationDelayer
    : public content::WebContentsObserver {
 public:
  TabObservationDelayer(
      content::WebContents* web_contents,
      ActorSurfaceHandle actor_surface_handle,
      TaskId task_id,
      AggregatedJournal& journal,
      ObservationDelayController::PageStabilityConfig page_stability_config,
      bool target_is_about_blank,
      base::OnceCallback<void(LoadAndExtractContentTool::PerTabResultCode)>
          callback);
  ~TabObservationDelayer() override = default;

 private:
  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

  void OnObservationDelayComplete(ObservationDelayController::Result result);
  void OnTimeout();

  ActorSurfaceHandle actor_surface_handle_;
  TaskId task_id_;
  AggregatedJournal& journal_;
  ObservationDelayController::PageStabilityConfig page_stability_config_;
  const bool target_is_about_blank_;
  base::OnceCallback<void(LoadAndExtractContentTool::PerTabResultCode)>
      callback_;

  std::unique_ptr<ObservationDelayController> observation_delay_controller_;
  bool has_finished_main_frame_navigation_ = false;
  base::OneShotTimer timeout_timer_;
  base::WeakPtrFactory<TabObservationDelayer> weak_ptr_factory_{this};
};

LoadAndExtractContentTool::TabObservationDelayer::TabObservationDelayer(
    content::WebContents* web_contents,
    ActorSurfaceHandle actor_surface_handle,
    TaskId task_id,
    AggregatedJournal& journal,
    ObservationDelayController::PageStabilityConfig page_stability_config,
    bool target_is_about_blank,
    base::OnceCallback<void(PerTabResultCode)> callback)
    : content::WebContentsObserver(web_contents),
      actor_surface_handle_(actor_surface_handle),
      task_id_(task_id),
      journal_(journal),
      page_stability_config_(page_stability_config),
      target_is_about_blank_(target_is_about_blank),
      callback_(std::move(callback)) {
  observation_delay_controller_ = std::make_unique<ObservationDelayController>(
      *web_contents->GetPrimaryMainFrame(), task_id_, journal_,
      page_stability_config_);
  timeout_timer_.Start(FROM_HERE,
                       kGlicActorLoadAndExtractContentToolTimeout.Get(),
                       base::BindOnce(&TabObservationDelayer::OnTimeout,
                                      base::Unretained(this)));
}

void LoadAndExtractContentTool::TabObservationDelayer::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInMainFrame()) {
    return;
  }

  if (has_finished_main_frame_navigation_) {
    // Only wait for the first main frame navigation to start the
    // ObservationDelayController.
    return;
  }

  if (!target_is_about_blank_ &&
      navigation_handle->GetURL() == GURL(url::kAboutBlankURL)) {
    // Don't count the initial about:blank navigation (unless the target is
    // about:blank).
    return;
  }

  has_finished_main_frame_navigation_ = true;

  if (!navigation_handle->HasCommitted() || navigation_handle->IsErrorPage()) {
    journal_.Log(navigation_handle->GetURL(), task_id_,
                 "LoadAndExtractContentTool::TabObservationDelayer::"
                 "DidFinishNavigationFailed",
                 JournalDetailsBuilder()
                     .Add("navigation_id", navigation_handle->GetNavigationId())
                     .Add("is_error_page", navigation_handle->IsErrorPage())
                     .Build());
    if (callback_) {
      std::move(callback_).Run(PerTabResultCode::kNavigateCommittedErrorPage);
    }
    return;
  }

  ActorSurface* actor_surface = actor_surface_handle_.Get();
  if (!actor_surface) {
    if (callback_) {
      std::move(callback_).Run(PerTabResultCode::kTabWentAway);
    }
    return;
  }

  observation_delay_controller_->Wait(
      *actor_surface,
      base::BindOnce(&TabObservationDelayer::OnObservationDelayComplete,
                     weak_ptr_factory_.GetWeakPtr()));
}

void LoadAndExtractContentTool::TabObservationDelayer::OnTimeout() {
  if (callback_) {
    std::move(callback_).Run(PerTabResultCode::kToolTimeout);
  }
}

void LoadAndExtractContentTool::TabObservationDelayer::
    OnObservationDelayComplete(ObservationDelayController::Result result) {
  switch (result) {
    case ObservationDelayController::Result::kOk:
      if (callback_) {
        std::move(callback_).Run(PerTabResultCode::kOk);
      }
      return;
    case ObservationDelayController::Result::kPageNavigated: {
      if (ActorSurface* actor_surface = actor_surface_handle_.Get()) {
        size_t last_navigation_count =
            observation_delay_controller_->NavigationCount();
        // The page navigated, restart the observation.
        observation_delay_controller_ =
            std::make_unique<ObservationDelayController>(
                *actor_surface->GetWebContents()->GetPrimaryMainFrame(),
                task_id_, journal_, page_stability_config_);
        observation_delay_controller_->SetNavigationCount(
            last_navigation_count + 1);
        observation_delay_controller_->Wait(
            *actor_surface,
            base::BindOnce(&TabObservationDelayer::OnObservationDelayComplete,
                           weak_ptr_factory_.GetWeakPtr()));
      } else {
        if (callback_) {
          std::move(callback_).Run(PerTabResultCode::kTabWentAway);
        }
        return;
      }
    }
  }
}

TabObservation::TabObservationResult
LoadAndExtractContentTool::ToTabObservationResult(
    LoadAndExtractContentTool::PerTabResultCode result_code) {
  switch (result_code) {
    case PerTabResultCode::kOk:
      return TabObservation::TAB_OBSERVATION_OK;
    case PerTabResultCode::kNewTabCreationFailed:
      // New tab creation failure results in no tab observation.
      NOTREACHED();
    case PerTabResultCode::kNavigateCommittedErrorPage:
      return TabObservation::TAB_OBSERVATION_UNKNOWN_ERROR;
    case PerTabResultCode::kLoadAndExtractContentExtractionFailed:
    case PerTabResultCode::kUrlChangedDuringExtraction:
      return TabObservation::TAB_OBSERVATION_FETCH_ERROR;
    case PerTabResultCode::kPageContextNotEligible:
      return TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE;
    case PerTabResultCode::kTabWentAway:
    case PerTabResultCode::kWindowWentAway:
      return TabObservation::TAB_OBSERVATION_TAB_WENT_AWAY;
    case PerTabResultCode::kToolTimeout:
      return TabObservation::TAB_OBSERVATION_UNKNOWN_ERROR;
    default:
      // This switch should be exhaustive.
      NOTREACHED();
  }
}

mojom::ActionResultCode LoadAndExtractContentTool::ToActionResultCode(
    LoadAndExtractContentTool::PerTabResultCode result_code) {
  switch (result_code) {
    case PerTabResultCode::kNewTabCreationFailed:
      return mojom::ActionResultCode::kNewTabCreationFailed;
    case PerTabResultCode::kOk:
    case PerTabResultCode::kNavigateCommittedErrorPage:
    case PerTabResultCode::kLoadAndExtractContentExtractionFailed:
    case PerTabResultCode::kUrlChangedDuringExtraction:
    case PerTabResultCode::kPageContextNotEligible:
    case PerTabResultCode::kTabWentAway:
    case PerTabResultCode::kWindowWentAway:
    case PerTabResultCode::kToolTimeout:
      // As long as tab creation succeeds, ignore all subsequent failures in the
      // overall result code so that we don't prevent any further actions or
      // drop successful tab observations. See also b/409333494.
      return mojom::ActionResultCode::kOk;
    default:
      // This switch should be exhaustive.
      NOTREACHED();
  }
}

struct LoadAndExtractContentTool::PerTabState {
  const GURL url;
  // The actor surface (tab or headless page) used to load `url`. Null before it
  // is opened and after it is removed from the task.
  ActorSurfaceHandle actor_surface_handle;
  std::unique_ptr<LoadAndExtractContentTool::TabObservationDelayer>
      tab_observation_delayer;
  std::unique_ptr<PrimaryMainFrameUrlChangeObserver> url_change_observer;

  // Only empty if the tab was never opened.
  std::optional<TabObservation> tab_observation;

  // After invocation for this tab, it should have a kOk result code if all
  // phases succeeded, otherwise it should be the first error encountered.
  std::optional<PerTabResultCode> result_code;
};

LoadAndExtractContentTool::LoadAndExtractContentTool(
    TaskId task_id,
    ToolDelegate& tool_delegate,
    SessionID window_id,
    base::span<const GURL> urls)
    : Tool(task_id, tool_delegate),
      window_id_(window_id),
      per_tab_state_(base::ToVector(urls, [](const GURL& url) {
        return PerTabState{.url = url};
      })) {
  per_url_completion_closure_ = base::BarrierClosure(
      per_tab_state_.size(),
      base::BindOnce(&LoadAndExtractContentTool::OnAllUrlsCompleted,
                     weak_ptr_factory_.GetWeakPtr()));
}

LoadAndExtractContentTool::~LoadAndExtractContentTool() {
  // In the case of a tool being destroyed before completion without Cancel()
  // (e.g. the task itself is going away), ensure we close any remaining opened
  // tabs.
  for (auto& per_tab_state : per_tab_state_) {
    // TODO(b/565820285): Add support for headless.
    CloseActorSurface(per_tab_state.actor_surface_handle);
  }
}

void LoadAndExtractContentTool::Cancel() {
  // The task may continue after this (e.g. it was paused, or the user took
  // over), so remove the tabs from it as well as closing them.
  for (auto& per_tab_state : per_tab_state_) {
    RemoveAndCloseTab(per_tab_state);
  }
}

void LoadAndExtractContentTool::Validate(
    DeprecatedToolCallback overall_callback) {
  // TODO(b/478282022): Consider imposing a limit on the number of URLs.
  if (per_tab_state_.empty()) {
    journal().Log(GURL::EmptyGURL(), task_id(),
                  "LoadAndExtractContentTool::EmptyUrlsFailedValidation", {});
    PostResponseTask(std::move(overall_callback),
                     MakeResult(mojom::ActionResultCode::kArgumentsInvalid));
    return;
  }

  mojom::ActionResultPtr window_result = ValidateWindowId(window_id_);
  if (!IsOk(*window_result)) {
    journal().Log(GURL::EmptyGURL(), task_id(),
                  "LoadAndExtractContentTool::WindowValidationFailed", {});
    PostResponseTask(std::move(overall_callback), std::move(window_result));
    return;
  }

  // TODO(b/478282022): If any URL is invalid, we could fail immediately instead
  // of waiting for all URLs to return.
  base::RepeatingCallback<void(mojom::ActionResultPtr)> per_url_callback =
      base::BarrierCallback<mojom::ActionResultPtr>(
          per_tab_state_.size(),
          base::BindOnce(&OnValidatedAllUrls, std::move(overall_callback)));

  for (const auto& state : per_tab_state_) {
    ValidateUrlIsAcceptableNavigationDestination(
        state.url, tool_delegate(),
        base::BindOnce(&LogIfValidationFailed, std::ref(journal()), task_id(),
                       state.url)
            .Then(per_url_callback));
  }
}

void LoadAndExtractContentTool::Invoke(ToolResultCallback callback) {
  CHECK(!invoke_callback_);
  invoke_callback_ = std::move(callback);

  journal().Log(
      GURL::EmptyGURL(), task_id(), "LoadAndExtractContentTool::Invoke",
      JournalDetailsBuilder().Add("url_count", per_tab_state_.size()).Build());

  mojom::ActionResultPtr window_result = ValidateWindowId(window_id_);
  if (!IsOk(*window_result)) {
    journal().Log(GURL::EmptyGURL(), task_id(),
                  "LoadAndExtractContentTool::WindowValidationFailed", {});
    PostResponseTask(
        std::move(invoke_callback_),
        ToolResult::FromDeprecatedActionResult(std::move(window_result)));
    return;
  }

  BrowserWindowInterface* browser_window_interface =
      BrowserWindowInterface::FromSessionID(window_id_);
  const GURL about_blank(url::kAboutBlankURL);
  for (size_t i = 0; i < per_tab_state_.size(); ++i) {
    PerTabState& per_tab_state = per_tab_state_.at(i);
    const GURL& url = per_tab_state.url;

    constexpr int kIndexAppendToEnd = -1;
    // We start the tab on about:blank and ensure the tab is "controlled" before
    // performing the "real" navigation, to avoid racing with the navigation
    // itself.
    // TODO(b/565820285): Add support for headless.
    content::WebContents* web_contents = chrome::AddAndReturnTabAt(
        browser_window_interface, about_blank, kIndexAppendToEnd,
        /*foreground=*/false);
    if (!web_contents) {
      journal().Log(url, task_id(),
                    "LoadAndExtractContentTool::NewTabCreationFailed",
                    JournalDetailsBuilder().Add("url_index", i).Build());
      per_tab_state.result_code = PerTabResultCode::kNewTabCreationFailed;
      per_url_completion_closure_.Run();
      continue;
    }

    per_tab_state.actor_surface_handle = ActorSurfaceHandle::From(web_contents);

    journal().Log(url, task_id(), "LoadAndExtractContentTool::TabCreated",
                  JournalDetailsBuilder().Add("url_index", i).Build());
    CHECK(page_stability_config_.has_value());

    TabObservation tab_observation;
    // TODO(b/565820285): Observations identify pages by tab id. A headless page
    // needs an id the model accepts, e.g. its surface id.
    tab_observation.set_id(
        per_tab_state.actor_surface_handle.GetTabHandle().raw_value());

    // This tool doesn't support screenshots, so set it to error.
    // TODO(b/478282022): Consider adding a new enum value for this case.
    tab_observation.set_screenshot_result(TabObservation::SCREENSHOT_ERROR);

    const bool target_is_about_blank = url == about_blank;
    per_tab_state.tab_observation_delayer =
        std::make_unique<TabObservationDelayer>(
            web_contents, per_tab_state.actor_surface_handle, task_id(),
            journal(), page_stability_config_.value(), target_is_about_blank,
            base::BindOnce(
                &LoadAndExtractContentTool::OnTabObservationDelayComplete,
                weak_ptr_factory_.GetWeakPtr(), i));
    per_tab_state.tab_observation = std::move(tab_observation);
    tool_delegate().AddActorSurface(per_tab_state.actor_surface_handle,
                                    /*stop_task_on_detach=*/false,
                                    base::DoNothing());
    CHECK(tool_delegate().HasActorSurface(per_tab_state.actor_surface_handle));

    if (target_is_about_blank) {
      // No need to issue another navigation, since the tab is already
      // navigating to about:blank.
      return;
    }

    content::NavigationController::LoadURLParams params(url);
    params.transition_type = ::ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
    params.initiator_origin = url::Origin();
    web_contents->GetController().LoadURLWithParams(params);
  }
}

void LoadAndExtractContentTool::RunFromDelayForTesting(
    ActorSurfaceHandle handle,
    ToolResultCallback callback) {
  CHECK_EQ(per_tab_state_.size(), 1u);
  invoke_callback_ = std::move(callback);
  PerTabState& state = per_tab_state_.at(0);
  state.actor_surface_handle = handle;
  state.tab_observation.emplace();
  state.tab_observation->set_id(handle.GetTabHandle().raw_value());
  state.tab_observation->set_screenshot_result(
      TabObservation::SCREENSHOT_ERROR);
  tool_delegate().AddActorSurface(handle, /*stop_task_on_detach=*/false,
                                  base::DoNothing());
  OnTabObservationDelayComplete(0, PerTabResultCode::kOk);
}

void LoadAndExtractContentTool::OnTabObservationDelayComplete(
    size_t index,
    PerTabResultCode result_code) {
  PerTabState& per_tab_state = per_tab_state_.at(index);
  if (result_code != PerTabResultCode::kOk) {
    journal().Log(per_tab_state.url, task_id(),
                  "LoadAndExtractContentTool::OnTabObservationDelayComplete",
                  JournalDetailsBuilder()
                      .Add("per_tab_result_code", static_cast<int>(result_code))
                      .Build());
    PostFinishedTask(
        base::BindOnce(&LoadAndExtractContentTool::OnTabReadyToClose,
                       weak_ptr_factory_.GetWeakPtr(), index, result_code));
    return;
  }

  // TODO(b/484078735): Consider hooking into existing tab observation
  // infrastructure rather than re-implementing it here. This would require
  // extending the existing infra to support multiple tabs and to support a new
  // 'finalization' phase after observation where we can close the tabs.
  content::WebContents* web_contents =
      GetWebContentsIfSurfaceAlive(per_tab_state.actor_surface_handle.Get());
  if (!web_contents || web_contents->IsBeingDestroyed()) {
    // The tab is gone, but the task still holds it; remove it.
    RemoveAndCloseTab(per_tab_state);
    per_tab_state.result_code = PerTabResultCode::kTabWentAway;
    per_url_completion_closure_.Run();
    return;
  }

  if (base::FeatureList::IsEnabled(
          kGlicActorWithholdEnterpriseBlockedObservations)) {
    const EnterprisePolicyChecker& policy_checker =
        tool_delegate().GetEnterprisePolicyChecker();
    if (IsWebContentsBlockedByEnterprisePolicy(policy_checker, *web_contents)) {
      journal().Log(GURL(), task_id(),
                    "LoadAndExtractContentTool::BlockedByEnterprisePolicy",
                    JournalDetailsBuilder().Add("url_index", index).Build());
      PostFinishedTask(
          base::BindOnce(&LoadAndExtractContentTool::OnTabReadyToClose,
                         weak_ptr_factory_.GetWeakPtr(), index,
                         PerTabResultCode::kPageContextNotEligible));
      return;
    }
    if (policy_checker.HasUrlPolicy()) {
      per_tab_state.url_change_observer =
          std::make_unique<PrimaryMainFrameUrlChangeObserver>(*web_contents);
    }
  }

  journal().Log(GURL(), task_id(),
                "LoadAndExtractContentTool::ExtractingPageContent",
                JournalDetailsBuilder().Add("url_index", index).Build());
  optimization_guide::GetAIPageContent(
      web_contents,
      optimization_guide::DefaultAIPageContentOptions(
          /*on_critical_path=*/true),
      base::BindOnce(&LoadAndExtractContentTool::OnGotAIPageContent,
                     weak_ptr_factory_.GetWeakPtr(), index));
}

void LoadAndExtractContentTool::OnGotAIPageContent(
    size_t index,
    optimization_guide::AIPageContentResultOrError result_or_error) {
  if (base::FeatureList::IsEnabled(
          kGlicActorWithholdEnterpriseBlockedObservations)) {
    std::unique_ptr<PrimaryMainFrameUrlChangeObserver> url_change_observer =
        std::move(per_tab_state_.at(index).url_change_observer);
    content::WebContents* web_contents = GetWebContentsIfSurfaceAlive(
        per_tab_state_.at(index).actor_surface_handle.Get());
    if (!web_contents || web_contents->IsBeingDestroyed()) {
      PostFinishedTask(
          base::BindOnce(&LoadAndExtractContentTool::OnTabReadyToClose,
                         weak_ptr_factory_.GetWeakPtr(), index,
                         PerTabResultCode::kTabWentAway));
      return;
    }
    if (IsWebContentsBlockedByEnterprisePolicy(
            tool_delegate().GetEnterprisePolicyChecker(), *web_contents)) {
      journal().Log(GURL(), task_id(),
                    "LoadAndExtractContentTool::BlockedByEnterprisePolicy",
                    JournalDetailsBuilder().Add("url_index", index).Build());
      PostFinishedTask(
          base::BindOnce(&LoadAndExtractContentTool::OnTabReadyToClose,
                         weak_ptr_factory_.GetWeakPtr(), index,
                         PerTabResultCode::kPageContextNotEligible));
      return;
    }
    if (url_change_observer && url_change_observer->HasUrlChanged()) {
      journal().Log(GURL(), task_id(),
                    "LoadAndExtractContentTool::UrlChangedDuringExtraction",
                    JournalDetailsBuilder().Add("url_index", index).Build());
      PostFinishedTask(
          base::BindOnce(&LoadAndExtractContentTool::OnTabReadyToClose,
                         weak_ptr_factory_.GetWeakPtr(), index,
                         PerTabResultCode::kUrlChangedDuringExtraction));
      return;
    }
  }

  PerTabResultCode result_code = PerTabResultCode::kOk;

  TabObservation& tab_observation =
      per_tab_state_.at(index).tab_observation.value();

  if (result_or_error.has_value()) {
    tab_observation.set_annotated_page_content_result(
        TabObservation::ANNOTATED_PAGE_CONTENT_OK);
    *tab_observation.mutable_annotated_page_content() =
        std::move(result_or_error->proto);
    FillInTabObservationMetadata(result_or_error->metadata, tab_observation);
  } else {
    journal().Log(GURL::EmptyGURL(), task_id(),
                  "LoadAndExtractContentTool::OnGotAIPageContentFailed",
                  JournalDetailsBuilder()
                      .Add("url_index", index)
                      .AddError(result_or_error.error().message)
                      .Build());
    tab_observation.set_annotated_page_content_result(
        ToAnnotatedPageContentResult(result_or_error.error().status));
    result_code = PerTabResultCode::kLoadAndExtractContentExtractionFailed;
  }
  PostFinishedTask(base::BindOnce(&LoadAndExtractContentTool::OnTabReadyToClose,
                                  weak_ptr_factory_.GetWeakPtr(), index,
                                  result_code));
}

void LoadAndExtractContentTool::OnTabReadyToClose(
    size_t index,
    PerTabResultCode result_code) {
  if (result_code != PerTabResultCode::kOk) {
    journal().Log(GURL::EmptyGURL(), task_id(),
                  "LoadAndExtractContentTool::OnTabReadyToCloseWithError",
                  JournalDetailsBuilder()
                      .Add("url_index", index)
                      .Add("per_tab_result_code", static_cast<int>(result_code))
                      .Build());
  }

  PerTabState& state = per_tab_state_.at(index);
  if (!state.actor_surface_handle.Get() &&
      !state.tab_observation->has_annotated_page_content()) {
    // Record an error code if the tab was closed before we could extract the
    // APC.
    result_code = PerTabResultCode::kTabWentAway;
  }
  RemoveAndCloseTab(state);

  state.result_code = result_code;
  per_url_completion_closure_.Run();
}

void LoadAndExtractContentTool::RemoveAndCloseTab(PerTabState& state) {
  if (state.actor_surface_handle.is_null()) {
    // The tab was never opened, or has already been removed.
    return;
  }
  // Remove the tab from the set of controlled tabs before closing it, to
  // avoid tests thinking that something went wrong. Do this even if the tab is
  // already gone (e.g. the user closed it): it was added with
  // stop_task_on_detach=false, so the task would otherwise keep it. Remove it
  // by its surface handle, which still identifies the task's entry once the tab
  // and its surface are gone.
  state.url_change_observer.reset();
  tool_delegate().RemoveActorSurface(state.actor_surface_handle);
  // TODO(b/565820285): For a headless page, destroy its surface instead.
  CloseActorSurface(state.actor_surface_handle);
  state.actor_surface_handle = ActorSurfaceHandle::Null();
}

void LoadAndExtractContentTool::OnAllUrlsCompleted() {
  if (!invoke_callback_) {
    return;
  }

  // Update all tab observations with the final results, even if some tabs
  // encountered errors.
  for (auto& per_tab_state : per_tab_state_) {
    if (per_tab_state.tab_observation.has_value()) {
      TabObservation& tab_observation = per_tab_state.tab_observation.value();

      if (per_tab_state.result_code ==
          PerTabResultCode::kPageContextNotEligible) {
        tab_observation.clear_screenshot_result();
      } else if (!tab_observation.has_annotated_page_content_result()) {
        // Fallback when the tab failed before `OnGotAIPageContent()` ran.
        tab_observation.set_annotated_page_content_result(
            TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
      }

      tab_observation.set_result(
          ToTabObservationResult(per_tab_state.result_code.value()));
    }
  }

  for (size_t i = 0; i < per_tab_state_.size(); ++i) {
    const PerTabState& per_tab_state = per_tab_state_.at(i);
    CHECK(per_tab_state.result_code.has_value());
    const GURL& url = per_tab_state.url;

    journal().Log(url, task_id(), "LoadAndExtractContentTool::PerTabResult",
                  JournalDetailsBuilder()
                      .Add("url_index", i)
                      .Add("per_tab_result_code",
                           static_cast<int>(per_tab_state.result_code.value()))
                      .Build());

    mojom::ActionResultCode action_result_code =
        ToActionResultCode(per_tab_state.result_code.value());
    if (!IsOk(action_result_code)) {
      journal().Log(
          url, task_id(), "LoadAndExtractContentTool::OnAllUrlsCompleted",
          JournalDetailsBuilder()
              .Add("action_result_code", static_cast<int>(action_result_code))
              .Build());
      PostResponseTask(std::move(invoke_callback_),
                       ToolResult(ToolError(action_result_code)));

      return;
    }
  }
  journal().Log(GURL::EmptyGURL(), task_id(),
                "LoadAndExtractContentTool::OnAllUrlsCompleted",
                JournalDetailsBuilder()
                    .Add("action_result_code",
                         static_cast<int>(mojom::ActionResultCode::kOk))
                    .Build());

  PostResponseTask(std::move(invoke_callback_), ToolResult::Success());
}

void LoadAndExtractContentTool::UpdateTaskAfterInvoke(
    ActorTask& task,
    ToolResult result,
    ToolResultCallback callback) const {
  std::vector<TabObservation> tab_observations;
  for (const auto& per_tab_state : per_tab_state_) {
    if (per_tab_state.tab_observation.has_value()) {
      tab_observations.push_back(per_tab_state.tab_observation.value());
    }
  }
  task.AddAdditionalTabObservations(std::move(tab_observations));

  std::move(callback).Run(std::move(result));
}

std::string LoadAndExtractContentTool::DebugString() const {
  return "LoadAndExtractContentTool";
}

std::string LoadAndExtractContentTool::JournalEvent() const {
  return "LoadAndExtractContent";
}

std::unique_ptr<ObservationDelayController>
LoadAndExtractContentTool::GetObservationDelayer(
    ObservationDelayController::PageStabilityConfig page_stability_config) {
  // Save the config to use for the `TabObservationDelayer`s.
  page_stability_config_ = page_stability_config;

  // Any affected tabs will have been closed once the tool invocation is
  // complete, so there's no need to wait for page stability.
  return nullptr;
}

ActorSurfaceHandle LoadAndExtractContentTool::GetTargetActorSurface() const {
  return ActorSurfaceHandle::Null();
}

}  // namespace actor
