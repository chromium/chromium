// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_metrics.h"

#include <optional>
#include <string_view>
#include <utility>

#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"

namespace actor {

namespace {

std::string_view ToString(ActorTask::StoppedReason stopped_reason) {
  switch (stopped_reason) {
    case ActorTask::StoppedReason::kStoppedByUser:
      return "Cancelled";
    case ActorTask::StoppedReason::kTaskComplete:
      return "Completed";
    case ActorTask::StoppedReason::kModelError:
      return "ModelError";
    case ActorTask::StoppedReason::kChromeFailure:
      return "ChromeFailure";
    case ActorTask::StoppedReason::kTabDetached:
      return "TabDetached";
    case ActorTask::StoppedReason::kShutdown:
      return "Shutdown";
    case ActorTask::StoppedReason::kUserStartedNewChat:
      return "NewChat";
    case ActorTask::StoppedReason::kUserLoadedPreviousChat:
      return "PreviousChat";
    case ActorTask::StoppedReason::kUserNavigatedAway:
      return "UserNavigatedAway";
    case ActorTask::StoppedReason::kTimeout:
      return "Timeout";
    case ActorTask::StoppedReason::kAbortedByPolicy:
      return "AbortedByPolicy";
  }
  NOTREACHED();
}

std::string_view ToString(ApcSource source) {
  switch (source) {
    case ApcSource::kActor:
      return "Actor";
    case ApcSource::kGlic:
      return "Glic";
  }
  NOTREACHED();
}

// LINT.IfChange(ToString)
// Not using GetInvocationSourceString from metrics_types.h here because only a
// subset of invocation sources are recorded.
std::string_view ToString(glic::mojom::InvocationSource invocation_source) {
  switch (invocation_source) {
    case glic::mojom::InvocationSource::kUniversalCart:
      return "UniversalCart";
    default:
      return "Other";
  }
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/actor/histograms.xml:GlicInvocationSourceForActor)

}  // namespace

void RecordActorTaskStateTransitionActionCount(size_t action_count,
                                               ActorTask::State from_state,
                                               ActorTask::State to_state) {
  base::UmaHistogramCounts1000(
      base::StrCat({"Actor.Task.StateTransition.ActionCount.",
                    ToString(from_state), "_", ToString(to_state)}),
      action_count);
}

void RecordActorTaskStateTransitionDuration(base::TimeDelta duration,
                                            ActorTask::State state) {
  base::UmaHistogramLongTimes100(
      base::StrCat({"Actor.Task.StateTransition.Duration.", ToString(state)}),
      duration);
}

void RecordToolTimings(
    std::string_view tool_name,
    base::TimeDelta execution_duration,
    std::optional<base::TimeDelta> page_stabilization_duration) {
  base::UmaHistogramMediumTimes(
      base::StrCat({"Actor.Tools.ExecutionDuration.", tool_name}),
      execution_duration);
  if (page_stabilization_duration) {
    base::UmaHistogramMediumTimes(
        base::StrCat({"Actor.Tools.PageStabilization.", tool_name}),
        *page_stabilization_duration);
  }
}

void RecordActorActActionCount(size_t action_count) {
  base::UmaHistogramCounts100("Actor.ExecutionEngine.Act.ActionCount",
                              action_count);
}

void RecordActorBundleSkippedWaits(size_t skipped_waits) {
  base::UmaHistogramCounts100("Actor.ExecutionEngine.Bundle.SkippedWaits",
                              skipped_waits);
}

void RecordActionResultCodePerAction(
    actor::mojom::ActionResultCode action_result_code) {
  base::UmaHistogramSparse("Actor.ExecutionEngine.Action.ResultCode.PerAction",
                           std::to_underlying(action_result_code));
}

void RecordActTotalStabilizationWait(base::TimeDelta total_wait) {
  base::UmaHistogramMediumTimes(
      "Actor.ExecutionEngine.Act.TotalStabilizationWait", total_wait);
}

void RecordActionResultCodeAfterSkippedWait(
    actor::mojom::ActionResultCode action_result_code) {
  base::UmaHistogramSparse(
      "Actor.ExecutionEngine.Action.ResultCode.AfterSkippedWait",
      std::to_underlying(action_result_code));
}

void RecordActorBundleBoundaryReason(ActorBundleBoundaryReason reason) {
  base::UmaHistogramEnumeration("Actor.ExecutionEngine.Bundle.BoundaryReason",
                                reason);
}

void RecordActorTaskVisibilityDurationHistograms(
    base::TimeDelta visible_duration,
    base::TimeDelta non_visible_duration,
    ActorTask::StoppedReason stopped_reason) {
  base::UmaHistogramLongTimes100(
      base::StrCat({"Actor.Task.Duration.Visible.", ToString(stopped_reason)}),
      visible_duration);

  base::UmaHistogramLongTimes100(
      base::StrCat(
          {"Actor.Task.Duration.NotVisible.", ToString(stopped_reason)}),
      non_visible_duration);
}

void RecordActorTaskCompletion(
    ActorTask::StoppedReason stopped_reason,
    base::TimeDelta total_time,
    base::TimeDelta controlled_time,
    size_t interruptions_count,
    size_t actions_count,
    std::optional<glic::mojom::InvocationSource> invocation_source) {
  base::UmaHistogramLongTimes100(base::StrCat({"Actor.Task.Duration.WallClock.",
                                               ToString(stopped_reason)}),
                                 total_time);
  base::UmaHistogramLongTimes100(
      base::StrCat({"Actor.Task.Duration.", ToString(stopped_reason)}),
      controlled_time);
  base::UmaHistogramCounts1000(
      base::StrCat({"Actor.Task.Interruptions.", ToString(stopped_reason)}),
      interruptions_count);
  base::UmaHistogramCounts1000(
      base::StrCat({"Actor.Task.Count.", ToString(stopped_reason)}),
      actions_count);
  base::UmaHistogramEnumeration("Actor.Task.StoppedReason", stopped_reason);

  if (base::FeatureList::IsEnabled(
          kActorRecordInvocationSourceCompletionMetrics) &&
      invocation_source.has_value()) {
    glic::mojom::InvocationSource invocation_source_value =
        invocation_source.value();
    base::UmaHistogramLongTimes100(
        base::StrCat({"Actor.Task.Duration.WallClock.",
                      ToString(stopped_reason), ".",
                      ToString(invocation_source_value)}),
        total_time);
    base::UmaHistogramLongTimes100(
        base::StrCat({"Actor.Task.Duration.", ToString(stopped_reason), ".",
                      ToString(invocation_source_value)}),
        controlled_time);
    base::UmaHistogramCounts1000(
        base::StrCat({"Actor.Task.Count.", ToString(stopped_reason), ".",
                      ToString(invocation_source_value)}),
        actions_count);
  }
}

void RecordActorTaskCreated(bool success) {
  base::UmaHistogramBoolean("Actor.Task.Created", success);
}

void RecordActionResultCode(actor::mojom::ActionResultCode action_result_code) {
  // Note: Uses a sparse histogram instead of a linear (i.e. enumeration)
  // histogram here because, the linear histograms are limited to 1000 values in
  // base/metrics/histogram.cc.
  base::UmaHistogramSparse("Actor.ExecutionEngine.Action.ResultCode",
                           std::to_underlying(action_result_code));
}

void RecordPageContextApcDuration(base::TimeDelta duration) {
  base::UmaHistogramMediumTimes("Actor.PageContext.APC.Duration", duration);
}

void RecordPageContextApcStatus(
    optimization_guide::AIPageContentExtractionStatus status) {
  base::UmaHistogramEnumeration(kActorPageContextApcStatus, status);
}

void RecordPageContextScreenshotDuration(base::TimeDelta duration) {
  base::UmaHistogramMediumTimes("Actor.PageContext.Screenshot.Duration",
                                duration);
}

void RecordPageContextScreenshotStatus(
    page_content_annotations::ScreenshotCaptureStatus status) {
  base::UmaHistogramEnumeration(kActorPageContextScreenshotStatus, status);
}

void RecordPageContextTabCount(size_t tab_count) {
  base::UmaHistogramCounts1000("Actor.PageContext.TabCount", tab_count);
}

void RecordDirectDownloadTriggered(bool success) {
  base::UmaHistogramBoolean("Actor.Download.DirectDownloadTriggered", success);
}

void RecordDownloadSaveAsDialogTriggered(bool success) {
  base::UmaHistogramBoolean("Actor.Download.SaveAsDialogTriggered", success);
}

void RecordApcComparisonIdentical(ApcSource source, bool identical) {
  base::UmaHistogramBoolean(
      base::StrCat({"Actor.PageContext.APC.Comparison.", ToString(source),
                    ".IsIdenticalToPreviousFetch"}),
      identical);
}

void RecordScriptToolActionResultCode(
    actor::mojom::ActionResultCode action_result_code) {
  base::UmaHistogramSparse("Actor.Tools.ScriptTool.ActionResultCode",
                           std::to_underlying(action_result_code));
  base::UmaHistogramBoolean("Actor.Tools.ScriptTool.InvocationResult",
                            action_result_code == mojom::ActionResultCode::kOk);
}

void RecordScriptToolInputSizeBytes(size_t size_bytes) {
  base::UmaHistogramCounts10M("Actor.Tools.ScriptTool.InputSizeBytes",
                              size_bytes);
}

void RecordScriptToolOutputSizeBytes(size_t size_bytes) {
  base::UmaHistogramCounts10M("Actor.Tools.ScriptTool.OutputSizeBytes",
                              size_bytes);
}

void RecordNavigationGatingDecision(ExecutionEngine::GatingDecision decision) {
  base::UmaHistogramEnumeration("Actor.NavigationGating.GatingDecision2",
                                decision);
}

void RecordPageActionTargetFrameType(PageActionTargetFrameType type) {
  base::UmaHistogramEnumeration("Actor.OriginGating.TargetFrameType", type);
}

void RecordSubframeGatingDryRunOutcome(SubframeGatingDryRunOutcome outcome) {
  base::UmaHistogramEnumeration("Actor.OriginGating.SubframeDryRun.Outcome",
                                outcome);
}

void RecordSubframeGatingDryRunBlockReason(
    MayActOnUrlBlockReason block_reason) {
  base::UmaHistogramEnumeration("Actor.OriginGating.SubframeDryRun.BlockReason",
                                block_reason);
}

// Records the outcome of an post-performActions observation fetch.
void RecordObservationOutcomeHistogram(
    const optimization_guide::proto::ActionsResult& result,
    bool is_for_retry) {
  using optimization_guide::proto::TabObservation;

  bool success = true;
  for (const TabObservation& tab_observation : result.tabs()) {
    CHECK(tab_observation.has_result());
    if (tab_observation.result() != TabObservation::TAB_OBSERVATION_OK) {
      success = false;
      break;
    }
  }

  std::optional<ActorObservationOutcome> outcome;
  if (success) {
    outcome = is_for_retry ? ActorObservationOutcome::kSuccessAfterRetry
                           : ActorObservationOutcome::kSuccess;
  } else {
    outcome = is_for_retry ? ActorObservationOutcome::kFailureAfterRetry
                           : ActorObservationOutcome::kFailure;
  }

  base::UmaHistogramEnumeration(kActorPageContextObservationOutcome, *outcome);
}

// Records the outcome of an post-performActions observation fetch.
void RecordTabObservationResultHistogram(
    const optimization_guide::proto::ActionsResult& result) {
  using optimization_guide::proto::TabObservation;

  for (const TabObservation& tab_observation : result.tabs()) {
    std::optional<ActorTabObservationResult> tab_result;
    CHECK(tab_observation.has_result());
    switch (tab_observation.result()) {
      case TabObservation::TAB_OBSERVATION_OK:
        tab_result = ActorTabObservationResult::kSuccess;
        break;
      case TabObservation::TAB_OBSERVATION_TAB_WENT_AWAY:
        tab_result = ActorTabObservationResult::kTabWentAway;
        break;
      case TabObservation::TAB_OBSERVATION_SCREENSHOT_TIMEOUT:
        // Deprecated and unused
        NOTREACHED();
      case TabObservation::TAB_OBSERVATION_PAGE_CRASHED:
        tab_result = ActorTabObservationResult::kPageCrashed;
        break;
      case TabObservation::TAB_OBSERVATION_UNKNOWN_ERROR:
        tab_result = ActorTabObservationResult::kUnknown;
        break;
      case TabObservation::TAB_OBSERVATION_WEB_CONTENTS_CHANGED:
        tab_result = ActorTabObservationResult::kWebContentsChanged;
        break;
      case TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE:
        tab_result = ActorTabObservationResult::kPageContextNotEligible;
        break;
      case TabObservation::TAB_OBSERVATION_FETCH_ERROR: {
        CHECK(tab_observation.has_annotated_page_content_result());
        CHECK(tab_observation.has_screenshot_result());
        TabObservation::AnnotatedPageContentResult apc_result =
            tab_observation.annotated_page_content_result();
        TabObservation::ScreenshotResult screenshot_result =
            tab_observation.screenshot_result();

        if (apc_result != TabObservation::ANNOTATED_PAGE_CONTENT_OK &&
            screenshot_result != TabObservation::SCREENSHOT_OK) {
          // If both APC and Screenshot failed record it as a single result to
          // avoid combinatorial results. This should be rare.
          tab_result = ActorTabObservationResult::kApcAndScreenshotNotOk;
        } else {
          switch (apc_result) {
            case TabObservation::ANNOTATED_PAGE_CONTENT_OK:
              break;
            case TabObservation::ANNOTATED_PAGE_CONTENT_TIMEOUT:
              tab_result = ActorTabObservationResult::kApcTimeout;
              break;
            case TabObservation::ANNOTATED_PAGE_CONTENT_ERROR:
              tab_result = ActorTabObservationResult::kApcError;
              break;
            case optimization_guide::proto::
                TabObservation_AnnotatedPageContentResult_TabObservation_AnnotatedPageContentResult_INT_MIN_SENTINEL_DO_NOT_USE_:
            case optimization_guide::proto::
                TabObservation_AnnotatedPageContentResult_TabObservation_AnnotatedPageContentResult_INT_MAX_SENTINEL_DO_NOT_USE_:
              NOTREACHED();
          }

          switch (screenshot_result) {
            case TabObservation::SCREENSHOT_OK:
              break;
            case TabObservation::SCREENSHOT_TIMEOUT:
              tab_result = ActorTabObservationResult::kScreenshotTimeout;
              break;
            case TabObservation::SCREENSHOT_ERROR:
              tab_result = ActorTabObservationResult::kScreenshotError;
              break;
            case optimization_guide::proto::
                TabObservation_ScreenshotResult_TabObservation_ScreenshotResult_INT_MIN_SENTINEL_DO_NOT_USE_:
            case optimization_guide::proto::
                TabObservation_ScreenshotResult_TabObservation_ScreenshotResult_INT_MAX_SENTINEL_DO_NOT_USE_:
              NOTREACHED();
          }

          // We already ensured one of APC and screenshot has a failure.
          CHECK(tab_result.has_value());
        }
        break;
      }
      case optimization_guide::proto::
          TabObservation_TabObservationResult_TabObservation_TabObservationResult_INT_MIN_SENTINEL_DO_NOT_USE_:
      case optimization_guide::proto::
          TabObservation_TabObservationResult_TabObservation_TabObservationResult_INT_MAX_SENTINEL_DO_NOT_USE_:
        NOTREACHED();
    }

    CHECK(tab_result.has_value());
    base::UmaHistogramEnumeration(kActorPageContextTabObservationResult,
                                  *tab_result);
  }
}

void RecordSplitModeTimeOfUseFrameStatus(SplitModeTimeOfUseFrameStatus status) {
  base::UmaHistogramEnumeration("Actor.PageTool.SplitModeTimeOfUseFrameStatus",
                                status);
}

void RecordTimeOfUseObservationSuccess(bool success) {
  base::UmaHistogramBoolean("Actor.PageTool.TimeOfUseObservationSuccess",
                            success);
}

void RecordJavaScriptDialogIntercepted(JavaScriptDialogType type) {
  base::UmaHistogramEnumeration(kActorJavaScriptDialogInterceptedType, type);
}

void RecordExistingJavaScriptDialogDismissed() {
  base::UmaHistogramBoolean(kActorJavaScriptDialogExistingDialogDismissed,
                            true);
}

}  // namespace actor
