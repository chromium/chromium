// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/metrics/glic_invoke_metrics.h"

#include "base/metrics/histogram_functions.h"
#include "base/rand_util.h"
#include "base/strings/stringprintf.h"
#include "chrome/browser/glic/public/glic_cui_tracker.h"
#include "chrome/browser/glic/service/glic_invoke_task.h"
#include "chrome/browser/glic/service/metrics/glic_structured_metrics_conversions.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "components/metrics/structured/buildflags/buildflags.h"

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
#include "components/metrics/structured/structured_events.h"
#include "components/metrics/structured/structured_metrics_client.h"
#endif

namespace glic {

namespace {

constexpr char kInvokeResultHistogramName[] = "Glic.InvokeResult2";
constexpr char kInvokeSourceHistogramName[] = "Glic.Invoke.InvocationSource";
constexpr char kInvokeDurationHistogramName[] = "Glic.Invoke.Duration";
constexpr char kInvokeTimeoutStageHistogramName[] = "Glic.Invoke.TimeoutStage";

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
// Translates the browser-side enum into the structured metrics enum generated
// from structured.xml. Written as an exhaustive switch with no default so that
// adding an EmbedderType without adding the matching structured.xml variant is
// a compile error rather than a silently mislabelled metric.
metrics::structured::events::v2::glic::GlicEmbedderType
ToStructuredEmbedderType(EmbedderType embedder_type) {
  using StructuredEmbedderType =
      metrics::structured::events::v2::glic::GlicEmbedderType;
  switch (embedder_type) {
    case EmbedderType::kSidePanel:
      return StructuredEmbedderType::SIDE_PANEL;
    case EmbedderType::kFloaty:
      return StructuredEmbedderType::FLOATY;
    case EmbedderType::kTab:
      return StructuredEmbedderType::TAB;
    case EmbedderType::kUnknown:
      return StructuredEmbedderType::UNKNOWN;
  }
}

// As above, for ClientLoadState.
metrics::structured::events::v2::glic::GlicClientLoadState
ToStructuredClientLoadState(ClientLoadState state) {
  using StructuredClientLoadState =
      metrics::structured::events::v2::glic::GlicClientLoadState;
  switch (state) {
    case ClientLoadState::kLoading:
      return StructuredClientLoadState::LOADING;
    case ClientLoadState::kReady:
      return StructuredClientLoadState::READY;
    case ClientLoadState::kError:
      // Not ERROR: that is a macro on Windows (see base/logging.h).
      return StructuredClientLoadState::LOAD_ERROR;
  }
}

// As above, for mojom::WebClientState.
// LINT.IfChange(ToStructuredWebClientState)
metrics::structured::events::v2::glic::GlicWebClientState
ToStructuredWebClientState(mojom::WebClientState state) {
  using StructuredWebClientState =
      metrics::structured::events::v2::glic::GlicWebClientState;
  switch (state) {
    case mojom::WebClientState::kUninitialized:
      return StructuredWebClientState::UNINITIALIZED;
    case mojom::WebClientState::kWarmed:
      return StructuredWebClientState::WARMED;
    case mojom::WebClientState::kResponsive:
      return StructuredWebClientState::RESPONSIVE;
    case mojom::WebClientState::kUnresponsive:
      return StructuredWebClientState::UNRESPONSIVE;
    case mojom::WebClientState::kError:
      // Not ERROR: that is a macro on Windows (see base/logging.h).
      return StructuredWebClientState::CLIENT_ERROR;
  }
}
// LINT.ThenChange(//chrome/browser/glic/host/glic_webui.mojom:WebClientState,//tools/metrics/structured/sync/structured.xml)

// As above, for GuestState.
// LINT.IfChange(ToStructuredGuestState)
metrics::structured::events::v2::glic::GlicGuestState ToStructuredGuestState(
    GuestState state) {
  using StructuredGuestState =
      metrics::structured::events::v2::glic::GlicGuestState;
  switch (state) {
    case GuestState::kLoading:
      return StructuredGuestState::LOADING;
    case GuestState::kReady:
      return StructuredGuestState::READY;
    case GuestState::kLogin:
      return StructuredGuestState::LOGIN;
    case GuestState::kGuestError:
      return StructuredGuestState::GUEST_ERROR;
    case GuestState::kSecurityInterstitial:
      return StructuredGuestState::SECURITY_INTERSTITIAL;
  }
}
// LINT.ThenChange(//chrome/browser/glic/glic_enums.h:GuestState,//tools/metrics/structured/sync/structured.xml)

metrics::structured::events::v2::glic::GlicInvokeEntryPath
ToStructuredEntryPath(GlicInvokeEntryPath entry_path) {
  using StructuredEntryPath =
      metrics::structured::events::v2::glic::GlicInvokeEntryPath;
  switch (entry_path) {
    case GlicInvokeEntryPath::kUnknown:
      return StructuredEntryPath::UNKNOWN;
    case GlicInvokeEntryPath::kToggle:
      return StructuredEntryPath::TOGGLE;
    case GlicInvokeEntryPath::kInvoke:
      return StructuredEntryPath::INVOKE;
    case GlicInvokeEntryPath::kInvokeWithAutoSubmit:
      return StructuredEntryPath::INVOKE_WITH_AUTO_SUBMIT;
  }
}

// As above, for prefs::FreStatus.
metrics::structured::events::v2::glic::GlicFreStatus ToStructuredFreStatus(
    prefs::FreStatus status) {
  using StructuredFreStatus =
      metrics::structured::events::v2::glic::GlicFreStatus;
  switch (status) {
    case prefs::FreStatus::kNotStarted:
      return StructuredFreStatus::NOT_STARTED;
    case prefs::FreStatus::kCompleted:
      return StructuredFreStatus::COMPLETED;
    case prefs::FreStatus::kIncomplete:
      return StructuredFreStatus::INCOMPLETE;
  }
}

// As above, for mojom::FreOverride.
metrics::structured::events::v2::glic::GlicFreOverride ToStructuredFreOverride(
    mojom::FreOverride fre_override) {
  using StructuredFreOverride =
      metrics::structured::events::v2::glic::GlicFreOverride;
  switch (fre_override) {
    case mojom::FreOverride::kUnspecified:
      return StructuredFreOverride::UNSPECIFIED;
    case mojom::FreOverride::kTrustFirstText:
      return StructuredFreOverride::TRUST_FIRST_TEXT;
    case mojom::FreOverride::kTrustFirstClick:
      return StructuredFreOverride::TRUST_FIRST_CLICK;
    case mojom::FreOverride::kTrustFirstInline:
      return StructuredFreOverride::TRUST_FIRST_INLINE;
    case mojom::FreOverride::kNativeFre:
      return StructuredFreOverride::NATIVE_FRE;
  }
}

// As above, for FreCompletionWaitMode.
metrics::structured::events::v2::glic::GlicFreWaitMode ToStructuredFreWaitMode(
    FreCompletionWaitMode mode) {
  using StructuredFreWaitMode =
      metrics::structured::events::v2::glic::GlicFreWaitMode;
  switch (mode) {
    case FreCompletionWaitMode::kDefault:
      return StructuredFreWaitMode::DEFAULT;
    case FreCompletionWaitMode::kNever:
      return StructuredFreWaitMode::NEVER;
    case FreCompletionWaitMode::kAlways:
      return StructuredFreWaitMode::ALWAYS;
  }
}

void SetStartedFreMetrics(
    metrics::structured::events::v2::glic::InvokeStarted& event,
    const GlicInvokeFreState& fre_state) {
  event
      .SetFreStatusAtStart(
          ToStructuredFreStatus(fre_state.preexisting_fre_status))
      .SetFreOverride(ToStructuredFreOverride(fre_state.fre_override))
      .SetFreWaitMode(ToStructuredFreWaitMode(fre_state.wait_mode))
      .SetRequiresClientInvoke(fre_state.requires_client_invoke ? 1 : 0)
      .SetWaitsForFre(fre_state.waits_for_fre ? 1 : 0);
}

// InvokeTerminated carries only FreStatusAtStart and WaitsForFre for join-free
// outcome slicing; the remaining inputs live on the matching InvokeStarted.
void SetTerminatedFreMetrics(
    metrics::structured::events::v2::glic::InvokeTerminated& event,
    const GlicInvokeFreState& fre_state) {
  event
      .SetFreStatusAtStart(
          ToStructuredFreStatus(fre_state.preexisting_fre_status))
      .SetWaitsForFre(fre_state.waits_for_fre ? 1 : 0);
}

void SetTerminatedHostMetrics(
    metrics::structured::events::v2::glic::InvokeTerminated& event,
    const GlicInvokeTerminalState& terminal_state) {
  event
      .SetClientLoadState(
          ToStructuredClientLoadState(terminal_state.client_load_state))
      .SetWebClientState(
          ToStructuredWebClientState(terminal_state.web_client_state))
      .SetPanelVisible(terminal_state.panel_visible ? 1 : 0);
  if (terminal_state.guest_state.has_value()) {
    event.SetGuestState(ToStructuredGuestState(*terminal_state.guest_state));
  }
}
#endif

}  // namespace

glic::GlicCuiOutcome MapInvokeErrorToCuiOutcome(GlicInvokeError error) {
  switch (error) {
    case GlicInvokeError::kCancelled:
    case GlicInvokeError::kInstanceHibernated:
      return glic::GlicCuiOutcome::kUnknownCancel;
    case GlicInvokeError::kTabClosed:
    case GlicInvokeError::kInstanceDestroyedBlankInstanceClosed:
    case GlicInvokeError::kInstanceDestroyedUnbound:
    case GlicInvokeError::kInstanceDestroyedArchived:
    case GlicInvokeError::kInstanceDestroyedSignedOut:
    case GlicInvokeError::kInstanceDestroyedShutdown:
    case GlicInvokeError::kPanelClosed:
    case GlicInvokeError::kSignInRequired:
      return glic::GlicCuiOutcome::kAbandoned;
    default:
      // Including kTimeout: an invocation that gave up waiting failed. How
      // long invocations take is tracked by the latency histograms, not by
      // the outcome.
      return glic::GlicCuiOutcome::kFailed;
  }
}

GlicInvokeMetrics::GlicInvokeMetrics(mojom::InvocationSource source)
    : source_(source),
      invoke_start_time_(base::TimeTicks::Now()),
      invocation_id_(base::RandUint64()) {
  base::UmaHistogramEnumeration(kInvokeSourceHistogramName, source_);
}

GlicInvokeMetrics::~GlicInvokeMetrics() = default;

void GlicInvokeMetrics::SetCuiTracker(
    std::unique_ptr<GlicCuiTracker> cui_tracker) {
  cui_tracker_ = std::move(cui_tracker);
}

void GlicInvokeMetrics::RecordStarted() const {
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  metrics::structured::events::v2::glic::InvokeStarted event;
  event.SetInvocationId(invocation_id_)
      .SetInvocationSource(static_cast<int>(source_))
      .SetEntryPath(ToStructuredEntryPath(entry_path_));
  if (feature_mode_.has_value()) {
    event.SetFeatureMode(static_cast<int>(*feature_mode_));
  }
  if (embedder_type_.has_value()) {
    event.SetEmbedderType(ToStructuredEmbedderType(*embedder_type_));
  }
  if (fre_state_at_start_.has_value()) {
    SetStartedFreMetrics(event, *fre_state_at_start_);
  }
  metrics::structured::StructuredMetricsClient::Record(std::move(event));
#endif
}

void GlicInvokeMetrics::RecordTaskPhaseCompleted(
    std::optional<GlicTaskType> task_type,
    base::TimeDelta duration) const {
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  metrics::structured::StructuredMetricsClient::Record(
      metrics::structured::events::v2::glic::InvokeTaskPhaseCompleted()
          .SetInvocationId(invocation_id_)
          .SetTaskType(
              task_type.has_value() ? static_cast<int>(task_type.value()) : 0)
          .SetDurationTimeDelta(duration.InMilliseconds()));
#endif
}

void GlicInvokeMetrics::RecordSuccess(
    std::optional<GlicTaskType> final_task_type) const {
  base::UmaHistogramEnumeration(kInvokeResultHistogramName,
                                GlicInvokeResult::kSuccess);
  base::UmaHistogramEnumeration(
      base::StringPrintf("%s.%s", kInvokeResultHistogramName,
                         GetInvocationSourceString(source_)),
      GlicInvokeResult::kSuccess);

  base::TimeDelta duration = base::TimeTicks::Now() - invoke_start_time_;
  base::UmaHistogramLongTimes100(kInvokeDurationHistogramName, duration);
  base::UmaHistogramLongTimes100(
      base::StringPrintf("%s.%s", kInvokeDurationHistogramName,
                         GetInvocationSourceString(source_)),
      duration);

  if (cui_tracker_) {
    cui_tracker_->Resolve(glic::GlicCuiOutcome::kSuccess);
  }
  RecordTerminated(/*error=*/std::nullopt, final_task_type, duration,
                   /*in_progress_invocation_id=*/std::nullopt);
}

void GlicInvokeMetrics::RecordError(
    GlicInvokeError result,
    std::optional<GlicTaskType> stopped_task) const {
  RecordErrorInternal(result, stopped_task,
                      /*in_progress_invocation_id=*/std::nullopt);
}

void GlicInvokeMetrics::RecordInvokeInProgressError(
    uint64_t in_progress_invocation_id) const {
  RecordErrorInternal(GlicInvokeError::kInvokeInProgress,
                      /*stopped_task=*/std::nullopt, in_progress_invocation_id);
}

void GlicInvokeMetrics::RecordErrorInternal(
    GlicInvokeError result,
    std::optional<GlicTaskType> stopped_task,
    std::optional<uint64_t> in_progress_invocation_id) const {
  base::UmaHistogramEnumeration(kInvokeResultHistogramName, result);
  base::UmaHistogramEnumeration(
      base::StringPrintf("%s.%s", kInvokeResultHistogramName,
                         GetInvocationSourceString(source_)),
      result);

  base::TimeDelta duration = base::TimeTicks::Now() - invoke_start_time_;
  base::UmaHistogramLongTimes100(kInvokeDurationHistogramName, duration);
  base::UmaHistogramLongTimes100(
      base::StringPrintf("%s.%s", kInvokeDurationHistogramName,
                         GetInvocationSourceString(source_)),
      duration);
  if (result == GlicInvokeError::kTimeout) {
    RecordTimeoutStage(stopped_task);
  }

  if (cui_tracker_) {
    cui_tracker_->Resolve(MapInvokeErrorToCuiOutcome(result));
  }
  RecordTerminated(result, stopped_task, duration, in_progress_invocation_id);
}

void GlicInvokeMetrics::RecordTerminated(
    std::optional<GlicInvokeError> error,
    std::optional<GlicTaskType> task_type,
    base::TimeDelta duration,
    std::optional<uint64_t> in_progress_invocation_id) const {
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  const glic::GlicCuiOutcome outcome = error
                                           ? MapInvokeErrorToCuiOutcome(*error)
                                           : glic::GlicCuiOutcome::kSuccess;
  metrics::structured::events::v2::glic::InvokeTerminated event;
  event.SetInvocationId(invocation_id_)
      .SetInvocationSource(static_cast<int>(source_))
      .SetEntryPath(ToStructuredEntryPath(entry_path_))
      .SetOutcome(
          static_cast<metrics::structured::events::v2::glic::GlicCuiOutcome>(
              static_cast<int>(outcome)))
      .SetStoppedTaskType(
          task_type.has_value() ? static_cast<int>(task_type.value()) : 0)
      .SetTimeSinceStart(duration.InMilliseconds());
  if (error.has_value()) {
    event.SetInvokeError(static_cast<int>(*error));
  }
  if (feature_mode_.has_value()) {
    event.SetFeatureMode(static_cast<int>(*feature_mode_));
  }
  if (embedder_type_.has_value()) {
    event.SetEmbedderType(ToStructuredEmbedderType(*embedder_type_));
  }
  if (in_progress_invocation_id.has_value()) {
    event.SetInProgressInvocationId(*in_progress_invocation_id);
  }
  if (client_load_state_at_start_.has_value()) {
    event.SetClientLoadStateAtStart(
        ToStructuredClientLoadState(*client_load_state_at_start_));
  }
  if (client_load_error_reason_.has_value()) {
    event.SetClientLoadErrorReason(
        ToStructuredClientLoadErrorReason(*client_load_error_reason_));
  }
  if (fre_state_at_start_.has_value()) {
    SetTerminatedFreMetrics(event, *fre_state_at_start_);
  }
  if (terminal_state_.has_value()) {
    SetTerminatedHostMetrics(event, *terminal_state_);
  }
  metrics::structured::StructuredMetricsClient::Record(std::move(event));
#endif
}

void GlicInvokeMetrics::RecordTimeoutStage(
    std::optional<GlicTaskType> stage) const {
  GlicTaskType stage_to_record = stage.value_or(GlicTaskType::kUnknown);
  base::UmaHistogramEnumeration(kInvokeTimeoutStageHistogramName,
                                stage_to_record);
  base::UmaHistogramEnumeration(
      base::StringPrintf("%s.%s", kInvokeTimeoutStageHistogramName,
                         GetInvocationSourceString(source_)),
      stage_to_record);
}

}  // namespace glic
