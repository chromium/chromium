// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/metrics/glic_invoke_metrics.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/values.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_cui_tracker.h"
#include "chrome/browser/glic/public/glic_window_invocation_tracker.h"
#include "chrome/browser/glic/service/glic_invoke_task.h"
#include "chrome/browser/glic/test_support/structured_metrics_test_util.h"
#include "components/metrics/structured/buildflags/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
#include "components/metrics/structured/event.h"
#endif

namespace glic {
namespace {

TEST(GlicInvokeMetricsTest, ConstructorRecordsSource) {
  base::HistogramTester histogram_tester;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);

  histogram_tester.ExpectUniqueSample("Glic.Invoke.InvocationSource",
                                      mojom::InvocationSource::kOsButton, 1);
}

TEST(GlicInvokeMetricsTest, RecordSuccess) {
  base::HistogramTester histogram_tester;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordSuccess();

  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeResult::kSuccess, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeResult::kSuccess, 1);
}

TEST(GlicInvokeMetricsTest, RecordError) {
  base::HistogramTester histogram_tester;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordError(GlicInvokeError::kInvalidTab);

  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kInvalidTab, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeError::kInvalidTab, 1);
  histogram_tester.ExpectTotalCount("Glic.Invoke.TimeoutStage", 0);
  histogram_tester.ExpectTotalCount("Glic.Invoke.TimeoutStage.OsButton", 0);
}

TEST(GlicInvokeMetricsTest, RecordDurationIsCaptured) {
  base::HistogramTester histogram_tester;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);

  // Note: Since time advances inside the method, we test that SOME sample is
  // recorded.
  metrics.RecordSuccess();

  histogram_tester.ExpectTotalCount("Glic.Invoke.Duration", 1);
  histogram_tester.ExpectTotalCount("Glic.Invoke.Duration.OsButton", 1);
}

TEST(GlicInvokeMetricsTest, RecordErrorTimeoutRecordsTimeoutStage) {
  base::HistogramTester histogram_tester;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordError(GlicInvokeError::kTimeout, GlicTaskType::kSendToClient);

  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kTimeout, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeError::kTimeout, 1);
  histogram_tester.ExpectUniqueSample("Glic.Invoke.TimeoutStage",
                                      GlicTaskType::kSendToClient, 1);
  histogram_tester.ExpectUniqueSample("Glic.Invoke.TimeoutStage.OsButton",
                                      GlicTaskType::kSendToClient, 1);
}

TEST(GlicInvokeMetricsTest, RecordErrorTimeoutNulloptRecordsUnknown) {
  base::HistogramTester histogram_tester;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordError(GlicInvokeError::kTimeout, std::nullopt);

  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kTimeout, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeError::kTimeout, 1);
  histogram_tester.ExpectUniqueSample("Glic.Invoke.TimeoutStage",
                                      GlicTaskType::kUnknown, 1);
  histogram_tester.ExpectUniqueSample("Glic.Invoke.TimeoutStage.OsButton",
                                      GlicTaskType::kUnknown, 1);
}

TEST(GlicInvokeMetricsTest, RecordErrorTimeoutDefaultArgumentRecordsUnknown) {
  base::HistogramTester histogram_tester;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordError(GlicInvokeError::kTimeout);

  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kTimeout, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeError::kTimeout, 1);
  histogram_tester.ExpectUniqueSample("Glic.Invoke.TimeoutStage",
                                      GlicTaskType::kUnknown, 1);
  histogram_tester.ExpectUniqueSample("Glic.Invoke.TimeoutStage.OsButton",
                                      GlicTaskType::kUnknown, 1);
}

TEST(GlicInvokeMetricsTest, RecordInvokeInProgressErrorRecordsHistograms) {
  base::HistogramTester histogram_tester;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordInvokeInProgressError(/*in_progress_invocation_id=*/1234);

  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kInvokeInProgress, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeError::kInvokeInProgress, 1);
  histogram_tester.ExpectTotalCount("Glic.Invoke.TimeoutStage", 0);
}

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)

using metrics::structured::Event;

TEST(GlicInvokeMetricsTest, InvokeTerminatedOnSuccessHasInvocationSource) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordSuccess();

  auto events = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(GetIntMetric(*events[0], "InvocationSource"),
            static_cast<int>(mojom::InvocationSource::kOsButton));
  EXPECT_EQ(GetIntMetric(*events[0], "InvokeError"), std::nullopt);
  EXPECT_EQ(GetIntMetric(*events[0], "InProgressInvocationId"), std::nullopt);
}

TEST(GlicInvokeMetricsTest, InvokeTerminatedOnErrorHasInvocationSource) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordError(GlicInvokeError::kInvalidTab);

  auto events = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(GetIntMetric(*events[0], "InvocationSource"),
            static_cast<int>(mojom::InvocationSource::kOsButton));
  EXPECT_EQ(GetIntMetric(*events[0], "InvokeError"),
            static_cast<int>(GlicInvokeError::kInvalidTab));
  EXPECT_EQ(GetIntMetric(*events[0], "InProgressInvocationId"), std::nullopt);
}

TEST(GlicInvokeMetricsTest,
     InvokeTerminatedOmitsFeatureModeAndEmbedderTypeWhenUnknown) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordError(GlicInvokeError::kProfileNotEnabled);

  auto events = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(GetIntMetric(*events[0], "FeatureMode"), std::nullopt);
  EXPECT_EQ(GetIntMetric(*events[0], "EmbedderType"), std::nullopt);
}

// InvokeStarted.EmbedderType was recorded as a raw int (0 = side panel,
// 1 = floaty) before GlicEmbedderType existed. These values must not change.
constexpr int kSidePanelWireValue = 0;
constexpr int kFloatyWireValue = 1;

TEST(GlicInvokeMetricsTest,
     StartedAndTerminatedHaveFeatureModeAndEmbedderType) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.SetFeatureMode(mojom::FeatureMode::kActuation);
  metrics.SetEmbedderType(EmbedderType::kFloaty);
  metrics.RecordStarted();
  metrics.RecordSuccess();

  for (std::string_view event_name : {"InvokeStarted", "InvokeTerminated"}) {
    SCOPED_TRACE(event_name);
    auto events = capture.GetEvents(event_name);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(GetIntMetric(*events[0], "FeatureMode"),
              static_cast<int>(mojom::FeatureMode::kActuation));
    EXPECT_EQ(GetIntMetric(*events[0], "EmbedderType"), kFloatyWireValue);
  }
}

TEST(GlicInvokeMetricsTest,
     InvokeTerminatedOnInvokeInProgressHasMetadataAndBlockingId) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics blocking(mojom::InvocationSource::kOsButton);
  GlicInvokeMetrics rejected(mojom::InvocationSource::kOsHotkey);
  rejected.SetFeatureMode(mojom::FeatureMode::kImageGeneration);
  rejected.SetEmbedderType(EmbedderType::kSidePanel);
  rejected.RecordInvokeInProgressError(blocking.GetInvocationId());

  // A rejected invocation never records InvokeStarted, so InvokeTerminated
  // must carry the metadata on its own.
  EXPECT_TRUE(capture.GetEvents("InvokeStarted").empty());
  auto events = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(GetIntMetric(*events[0], "InvocationId"),
            static_cast<int64_t>(rejected.GetInvocationId()));
  EXPECT_EQ(GetIntMetric(*events[0], "InvocationSource"),
            static_cast<int>(mojom::InvocationSource::kOsHotkey));
  EXPECT_EQ(GetIntMetric(*events[0], "FeatureMode"),
            static_cast<int>(mojom::FeatureMode::kImageGeneration));
  EXPECT_EQ(GetIntMetric(*events[0], "EmbedderType"), kSidePanelWireValue);
  EXPECT_EQ(GetIntMetric(*events[0], "InvokeError"),
            static_cast<int>(GlicInvokeError::kInvokeInProgress));
  EXPECT_EQ(GetIntMetric(*events[0], "InProgressInvocationId"),
            static_cast<int64_t>(blocking.GetInvocationId()));
}

// Wire values of GlicClientLoadState in structured.xml. These must not change.
constexpr int kLoadingWireValue = 0;
constexpr int kReadyWireValue = 1;
constexpr int kErrorWireValue = 2;

TEST(GlicInvokeMetricsTest, InvokeTerminatedHasClientLoadStateAtStart) {
  struct {
    ClientLoadState state;
    int wire_value;
  } const kCases[] = {
      {ClientLoadState::kLoading, kLoadingWireValue},
      {ClientLoadState::kReady, kReadyWireValue},
      {ClientLoadState::kError, kErrorWireValue},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(static_cast<int>(test_case.state));
    ScopedStructuredEventCapture capture;
    GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
    metrics.SetClientLoadStateAtStart(test_case.state);
    metrics.RecordStarted();
    metrics.RecordError(GlicInvokeError::kClientLoadError,
                        GlicTaskType::kWaitForClientReady);

    auto events = capture.GetEvents("InvokeTerminated");
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(GetIntMetric(*events[0], "ClientLoadStateAtStart"),
              test_case.wire_value);
  }
}

TEST(GlicInvokeMetricsTest,
     InvokeTerminatedOmitsClientLoadStateAtStartWhenNeverStarted) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordError(GlicInvokeError::kProfileNotEnabled);

  auto events = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(GetIntMetric(*events[0], "ClientLoadStateAtStart"), std::nullopt);
}

TEST(GlicInvokeMetricsTest, InvokeTerminatedHasClientLoadErrorReason) {
  struct {
    ClientLoadErrorReason reason;
    int wire_value;
  } const kCases[] = {
      {ClientLoadErrorReason::kUnknown, 0},
      {ClientLoadErrorReason::kUnavailable, 1},
      {ClientLoadErrorReason::kIneligibleAccount, 2},
      {ClientLoadErrorReason::kLocationMismatch, 3},
      {ClientLoadErrorReason::kDisabledByAdmin, 4},
      {ClientLoadErrorReason::kOffline, 5},
      {ClientLoadErrorReason::kSignIn, 6},
      {ClientLoadErrorReason::kCookieSyncFailed, 7},
      {ClientLoadErrorReason::kGuestLoadFailed, 8},
      {ClientLoadErrorReason::kGuestProcessGone, 9},
      {ClientLoadErrorReason::kClientError, 10},
      {ClientLoadErrorReason::kClientLoadTimeout, 11},
      {ClientLoadErrorReason::kWarmedTimeout, 12},
      {ClientLoadErrorReason::kGuestOriginBlocked, 13},
      {ClientLoadErrorReason::kGuestApiNotAllowed, 14},
      {ClientLoadErrorReason::kPendingProviderChange, 15},
      {ClientLoadErrorReason::kGuestHttpClientError, 16},
      {ClientLoadErrorReason::kGuestHttpServerError, 17},
      {ClientLoadErrorReason::kGuestProcessCrashed, 18},
      {ClientLoadErrorReason::kGuestProcessKilled, 19},
      {ClientLoadErrorReason::kGuestProcessOom, 20},
      {ClientLoadErrorReason::kGuestProcessLaunchFailed, 21},
      {ClientLoadErrorReason::kGuestProcessIntegrityFailure, 22},
      {ClientLoadErrorReason::kClientLoadTimeoutNavigationInProgress, 23},
      {ClientLoadErrorReason::kClientLoadTimeoutNavigationNotCommitted, 24},
      {ClientLoadErrorReason::kClientLoadTimeoutBeforeOnload, 25},
      {ClientLoadErrorReason::kClientLoadTimeoutAfterOnload, 26},
      {ClientLoadErrorReason::kProviderSwitchNotice, 27},
      {ClientLoadErrorReason::kGuestOriginBlockedGuestOrigin, 28},
      {ClientLoadErrorReason::kGuestOriginBlockedNonHttp, 29},
      {ClientLoadErrorReason::kGuestOriginBlockedGoogleDomain, 30},
      {ClientLoadErrorReason::kGuestErrorPage, 31},
      {ClientLoadErrorReason::kAssistantChoicePrompt, 32},
  };
  static_assert(std::size(kCases) ==
                static_cast<size_t>(ClientLoadErrorReason::kMaxValue) + 1);
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(static_cast<int>(test_case.reason));
    ScopedStructuredEventCapture capture;
    GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
    metrics.SetClientLoadErrorReason(test_case.reason);
    metrics.RecordStarted();
    metrics.RecordError(GlicInvokeError::kClientLoadError,
                        GlicTaskType::kWaitForClientReady);

    auto events = capture.GetEvents("InvokeTerminated");
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(GetIntMetric(*events[0], "ClientLoadErrorReason"),
              test_case.wire_value);
  }
}

TEST(GlicInvokeMetricsTest,
     InvokeTerminatedOmitsClientLoadErrorReasonWhenNotSet) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordStarted();
  metrics.RecordSuccess();

  auto events = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(GetIntMetric(*events[0], "ClientLoadErrorReason"), std::nullopt);
}

// structured.xml GlicInvokeEntryPath wire values.
constexpr int kEntryPathUnknownWireValue = 0;
constexpr int kEntryPathToggleWireValue = 1;
constexpr int kEntryPathInvokeWireValue = 2;
constexpr int kEntryPathInvokeWithAutoSubmitWireValue = 3;

TEST(GlicInvokeMetricsTest, StartedAndTerminatedHaveEntryPath) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kToolbarButton);
  metrics.SetEntryPath(GlicInvokeEntryPath::kToggle);
  metrics.RecordStarted();
  metrics.RecordSuccess();

  for (std::string_view event_name : {"InvokeStarted", "InvokeTerminated"}) {
    SCOPED_TRACE(event_name);
    auto events = capture.GetEvents(event_name);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(GetIntMetric(*events[0], "EntryPath"), kEntryPathToggleWireValue);
  }
}

TEST(GlicInvokeMetricsTest, EntryPathWireValuesAreStable) {
  const struct {
    GlicInvokeEntryPath entry_path;
    int wire_value;
  } kCases[] = {
      {GlicInvokeEntryPath::kUnknown, kEntryPathUnknownWireValue},
      {GlicInvokeEntryPath::kToggle, kEntryPathToggleWireValue},
      {GlicInvokeEntryPath::kInvoke, kEntryPathInvokeWireValue},
      {GlicInvokeEntryPath::kInvokeWithAutoSubmit,
       kEntryPathInvokeWithAutoSubmitWireValue},
  };
  for (const auto& c : kCases) {
    SCOPED_TRACE(static_cast<int>(c.entry_path));
    ScopedStructuredEventCapture capture;
    GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
    metrics.SetEntryPath(c.entry_path);
    metrics.RecordError(GlicInvokeError::kInvalidTab);
    auto events = capture.GetEvents("InvokeTerminated");
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(GetIntMetric(*events[0], "EntryPath"), c.wire_value);
  }
}

// A rejected invocation only records InvokeTerminated, which must therefore
// say which entry point it came from on its own.
TEST(GlicInvokeMetricsTest, RejectedInvocationTerminatedHasEntryPath) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kToolbarButton);
  metrics.SetEntryPath(GlicInvokeEntryPath::kToggle);
  metrics.RecordError(GlicInvokeError::kTabClosed);

  EXPECT_TRUE(capture.GetEvents("InvokeStarted").empty());
  auto events = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(GetIntMetric(*events[0], "EntryPath"), kEntryPathToggleWireValue);
}

// structured.xml GlicFreStatus, GlicFreOverride, and GlicFreWaitMode wire
// values.
constexpr int kFreStatusNotStartedWireValue = 0;
constexpr int kFreStatusCompletedWireValue = 1;
constexpr int kFreStatusIncompleteWireValue = 2;
constexpr int kFreOverrideUnspecifiedWireValue = 0;
constexpr int kFreOverrideTrustFirstTextWireValue = 1;
constexpr int kFreOverrideTrustFirstClickWireValue = 2;
constexpr int kFreOverrideTrustFirstInlineWireValue = 3;
constexpr int kFreOverrideNativeFreWireValue = 4;
constexpr int kFreWaitModeDefaultWireValue = 0;
constexpr int kFreWaitModeNeverWireValue = 1;
constexpr int kFreWaitModeAlwaysWireValue = 2;

TEST(GlicInvokeMetricsTest, StartedAndTerminatedHaveFreState) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kToolbarButton);
  metrics.SetFreStateAtStart(GlicInvokeFreState{
      .preexisting_fre_status = prefs::FreStatus::kNotStarted,
      .fre_override = mojom::FreOverride::kTrustFirstInline,
      .wait_mode = FreCompletionWaitMode::kAlways,
      .requires_client_invoke = true,
      .waits_for_fre = true,
  });
  metrics.RecordStarted();
  metrics.RecordError(GlicInvokeError::kPanelClosed,
                      GlicTaskType::kWaitForFreCompletion);

  auto started = capture.GetEvents("InvokeStarted");
  ASSERT_EQ(started.size(), 1u);
  EXPECT_EQ(GetIntMetric(*started[0], "FreStatusAtStart"),
            kFreStatusNotStartedWireValue);
  EXPECT_EQ(GetIntMetric(*started[0], "FreOverride"),
            kFreOverrideTrustFirstInlineWireValue);
  EXPECT_EQ(GetIntMetric(*started[0], "FreWaitMode"),
            kFreWaitModeAlwaysWireValue);
  EXPECT_EQ(GetIntMetric(*started[0], "RequiresClientInvoke"), 1);
  EXPECT_EQ(GetIntMetric(*started[0], "WaitsForFre"), 1);

  auto terminated = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(terminated.size(), 1u);
  EXPECT_EQ(GetIntMetric(*terminated[0], "FreStatusAtStart"),
            kFreStatusNotStartedWireValue);
  EXPECT_EQ(GetIntMetric(*terminated[0], "WaitsForFre"), 1);
  EXPECT_EQ(GetIntMetric(*terminated[0], "FreOverride"), std::nullopt);
  EXPECT_EQ(GetIntMetric(*terminated[0], "FreWaitMode"), std::nullopt);
  EXPECT_EQ(GetIntMetric(*terminated[0], "RequiresClientInvoke"), std::nullopt);
}

TEST(GlicInvokeMetricsTest, FreStateWireValuesAreStable) {
  const struct {
    prefs::FreStatus fre_status;
    mojom::FreOverride fre_override;
    FreCompletionWaitMode wait_mode;
    int status_wire_value;
    int override_wire_value;
    int wait_mode_wire_value;
  } kCases[] = {
      {prefs::FreStatus::kNotStarted, mojom::FreOverride::kUnspecified,
       FreCompletionWaitMode::kDefault, kFreStatusNotStartedWireValue,
       kFreOverrideUnspecifiedWireValue, kFreWaitModeDefaultWireValue},
      {prefs::FreStatus::kCompleted, mojom::FreOverride::kTrustFirstText,
       FreCompletionWaitMode::kNever, kFreStatusCompletedWireValue,
       kFreOverrideTrustFirstTextWireValue, kFreWaitModeNeverWireValue},
      {prefs::FreStatus::kIncomplete, mojom::FreOverride::kTrustFirstClick,
       FreCompletionWaitMode::kAlways, kFreStatusIncompleteWireValue,
       kFreOverrideTrustFirstClickWireValue, kFreWaitModeAlwaysWireValue},
      {prefs::FreStatus::kNotStarted, mojom::FreOverride::kTrustFirstInline,
       FreCompletionWaitMode::kDefault, kFreStatusNotStartedWireValue,
       kFreOverrideTrustFirstInlineWireValue, kFreWaitModeDefaultWireValue},
      {prefs::FreStatus::kNotStarted, mojom::FreOverride::kNativeFre,
       FreCompletionWaitMode::kDefault, kFreStatusNotStartedWireValue,
       kFreOverrideNativeFreWireValue, kFreWaitModeDefaultWireValue},
  };
  for (const auto& c : kCases) {
    SCOPED_TRACE(static_cast<int>(c.fre_override));
    ScopedStructuredEventCapture capture;
    GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
    metrics.SetFreStateAtStart(GlicInvokeFreState{
        .preexisting_fre_status = c.fre_status,
        .fre_override = c.fre_override,
        .wait_mode = c.wait_mode,
    });
    metrics.RecordStarted();
    auto events = capture.GetEvents("InvokeStarted");
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(GetIntMetric(*events[0], "FreStatusAtStart"),
              c.status_wire_value);
    EXPECT_EQ(GetIntMetric(*events[0], "FreOverride"), c.override_wire_value);
    EXPECT_EQ(GetIntMetric(*events[0], "FreWaitMode"), c.wait_mode_wire_value);
    EXPECT_EQ(GetIntMetric(*events[0], "RequiresClientInvoke"), 0);
    EXPECT_EQ(GetIntMetric(*events[0], "WaitsForFre"), 0);
  }
}

// FRE state is captured when the invocation starts, so a rejected invocation
// has none to report.
TEST(GlicInvokeMetricsTest, RejectedInvocationTerminatedOmitsFreState) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordError(GlicInvokeError::kProfileNotEnabled);

  auto events = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(GetIntMetric(*events[0], "FreStatusAtStart"), std::nullopt);
  EXPECT_EQ(GetIntMetric(*events[0], "WaitsForFre"), std::nullopt);
}

// structured.xml GlicCuiOutcome wire values.
constexpr int kOutcomeAbandonedWireValue = 2;
constexpr int kOutcomeFailedWireValue = 3;

TEST(GlicInvokeMetricsTest, PanelClosedIsAbandoned) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kToolbarButton);
  metrics.RecordError(GlicInvokeError::kPanelClosed);

  auto events = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(GetIntMetric(*events[0], "Outcome"), kOutcomeAbandonedWireValue);
  EXPECT_EQ(GetIntMetric(*events[0], "InvokeError"),
            static_cast<int>(GlicInvokeError::kPanelClosed));
}

TEST(GlicInvokeMetricsTest, ClientLoadErrorIsFailed) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kToolbarButton);
  metrics.RecordError(GlicInvokeError::kClientLoadError);

  auto events = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(GetIntMetric(*events[0], "Outcome"), kOutcomeFailedWireValue);
}

TEST(GlicInvokeMetricsTest, InvokeTerminatedHasTerminalState) {
  {
    ScopedStructuredEventCapture capture;
    GlicInvokeMetrics metrics(mojom::InvocationSource::kOsHotkey);
    metrics.SetTerminalState(GlicInvokeTerminalState{
        .client_load_state = ClientLoadState::kLoading,
        .web_client_state = mojom::WebClientState::kWarmed,
        .guest_state = GuestState::kLoading,
        .panel_visible = true,
    });
    metrics.RecordStarted();
    metrics.RecordError(GlicInvokeError::kTimeout,
                        GlicTaskType::kWaitForClientReady);

    auto started = capture.GetEvents("InvokeStarted");
    ASSERT_EQ(started.size(), 1u);
    EXPECT_EQ(GetIntMetric(*started[0], "ClientLoadState"), std::nullopt);
    EXPECT_EQ(GetIntMetric(*started[0], "WebClientState"), std::nullopt);
    EXPECT_EQ(GetIntMetric(*started[0], "GuestState"), std::nullopt);
    EXPECT_EQ(GetIntMetric(*started[0], "PanelVisible"), std::nullopt);

    auto terminated = capture.GetEvents("InvokeTerminated");
    ASSERT_EQ(terminated.size(), 1u);
    EXPECT_EQ(GetIntMetric(*terminated[0], "ClientLoadState"),
              kLoadingWireValue);
    EXPECT_EQ(GetIntMetric(*terminated[0], "WebClientState"), 1);
    EXPECT_EQ(GetIntMetric(*terminated[0], "GuestState"), 0);
    EXPECT_EQ(GetIntMetric(*terminated[0], "PanelVisible"), 1);
  }

  // When the contents manager does not track the guest state (or after
  // hibernation), GuestState is omitted while the remaining terminal fields
  // are recorded.
  {
    ScopedStructuredEventCapture capture;
    GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
    metrics.SetTerminalState(GlicInvokeTerminalState{
        .client_load_state = ClientLoadState::kReady,
        .web_client_state = mojom::WebClientState::kResponsive,
        .guest_state = std::nullopt,
        .panel_visible = false,
    });
    metrics.RecordStarted();
    metrics.RecordSuccess(GlicTaskType::kWaitForClientReady);

    auto terminated = capture.GetEvents("InvokeTerminated");
    ASSERT_EQ(terminated.size(), 1u);
    EXPECT_EQ(GetIntMetric(*terminated[0], "ClientLoadState"), kReadyWireValue);
    EXPECT_EQ(GetIntMetric(*terminated[0], "WebClientState"), 2);
    EXPECT_EQ(GetIntMetric(*terminated[0], "GuestState"), std::nullopt);
    EXPECT_EQ(GetIntMetric(*terminated[0], "PanelVisible"), 0);
  }
}

TEST(GlicInvokeMetricsTest, WebClientStateWireValuesAreStable) {
  const struct {
    mojom::WebClientState state;
    int wire_value;
  } kCases[] = {
      {mojom::WebClientState::kUninitialized, 0},
      {mojom::WebClientState::kWarmed, 1},
      {mojom::WebClientState::kResponsive, 2},
      {mojom::WebClientState::kUnresponsive, 3},
      {mojom::WebClientState::kError, 4},
  };
  static_assert(std::size(kCases) ==
                static_cast<size_t>(mojom::WebClientState::kMaxValue) + 1);
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(static_cast<int>(test_case.state));
    ScopedStructuredEventCapture capture;
    GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
    metrics.SetTerminalState(GlicInvokeTerminalState{
        .web_client_state = test_case.state,
    });
    metrics.RecordError(GlicInvokeError::kTimeout,
                        GlicTaskType::kWaitForClientReady);

    auto events = capture.GetEvents("InvokeTerminated");
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(GetIntMetric(*events[0], "WebClientState"), test_case.wire_value);
  }
}

TEST(GlicInvokeMetricsTest, GuestStateWireValuesAreStable) {
  const struct {
    GuestState guest_state;
    int wire_value;
  } kCases[] = {
      {GuestState::kLoading, 0},
      {GuestState::kReady, 1},
      {GuestState::kLogin, 2},
      {GuestState::kGuestError, 3},
      {GuestState::kSecurityInterstitial, 4},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(static_cast<int>(test_case.guest_state));
    ScopedStructuredEventCapture capture;
    GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
    metrics.SetTerminalState(GlicInvokeTerminalState{
        .guest_state = test_case.guest_state,
    });
    metrics.RecordError(GlicInvokeError::kTimeout,
                        GlicTaskType::kWaitForClientReady);

    auto events = capture.GetEvents("InvokeTerminated");
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(GetIntMetric(*events[0], "GuestState"), test_case.wire_value);
  }
}

// Terminal state is captured when a started invocation ends, so an invocation
// rejected before starting has none to report.
TEST(GlicInvokeMetricsTest, RejectedInvocationTerminatedOmitsTerminalState) {
  ScopedStructuredEventCapture capture;
  GlicInvokeMetrics metrics(mojom::InvocationSource::kOsButton);
  metrics.RecordError(GlicInvokeError::kProfileNotEnabled);

  auto events = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(GetIntMetric(*events[0], "ClientLoadState"), std::nullopt);
  EXPECT_EQ(GetIntMetric(*events[0], "WebClientState"), std::nullopt);
  EXPECT_EQ(GetIntMetric(*events[0], "GuestState"), std::nullopt);
  EXPECT_EQ(GetIntMetric(*events[0], "PanelVisible"), std::nullopt);
}

#endif  // BUILDFLAG(STRUCTURED_METRICS_ENABLED)

// The CUI tracker handed to the metrics resolves with the invocation's
// outcome, so Glic.CUI.WindowEntryPointInvocation.Outcome always agrees with
// InvokeTerminated.Outcome.
class GlicInvokeMetricsCuiTrackerTest : public testing::Test {
 protected:
  static constexpr char kOutcome[] =
      "Glic.CUI.WindowEntryPointInvocation.Outcome";
  base::HistogramTester histogram_tester_;
};

TEST_F(GlicInvokeMetricsCuiTrackerTest, SuccessResolvesSuccess) {
  GlicInvokeMetrics metrics(mojom::InvocationSource::kToolbarButton);
  metrics.SetCuiTracker(std::make_unique<GlicWindowInvocationTracker>());
  metrics.RecordStarted();
  metrics.RecordSuccess();
  histogram_tester_.ExpectUniqueSample(kOutcome, GlicCuiOutcome::kSuccess, 1);
  histogram_tester_.ExpectTotalCount(
      "Glic.CUI.WindowEntryPointInvocation.Latency.Success", 1);
}

TEST_F(GlicInvokeMetricsCuiTrackerTest, ErrorsResolveTheMappedOutcome) {
  const struct {
    GlicInvokeError error;
    GlicCuiOutcome outcome;
  } kCases[] = {
      {GlicInvokeError::kTimeout, GlicCuiOutcome::kFailed},
      {GlicInvokeError::kCancelled, GlicCuiOutcome::kUnknownCancel},
      {GlicInvokeError::kPanelClosed, GlicCuiOutcome::kAbandoned},
      {GlicInvokeError::kTabClosed, GlicCuiOutcome::kAbandoned},
      {GlicInvokeError::kInstanceDestroyedBlankInstanceClosed,
       GlicCuiOutcome::kAbandoned},
      {GlicInvokeError::kSignInRequired, GlicCuiOutcome::kAbandoned},
      {GlicInvokeError::kInstanceHibernated, GlicCuiOutcome::kUnknownCancel},
      {GlicInvokeError::kClientLoadError, GlicCuiOutcome::kFailed},
      {GlicInvokeError::kProfileNotEnabled, GlicCuiOutcome::kFailed},
  };
  for (const auto& c : kCases) {
    SCOPED_TRACE(GlicInvokeErrorToString(c.error));
    base::HistogramTester histogram_tester;
    GlicInvokeMetrics metrics(mojom::InvocationSource::kToolbarButton);
    metrics.SetCuiTracker(std::make_unique<GlicWindowInvocationTracker>());
    metrics.RecordError(c.error);
    histogram_tester.ExpectUniqueSample(kOutcome, c.outcome, 1);
  }
}

// A rejected toggle (no InvokeStarted) still resolves the tracker, so it is
// no longer counted as kUnknownCancel when the tracker is dropped.
TEST_F(GlicInvokeMetricsCuiTrackerTest, RejectionResolvesBeforeDestruction) {
  {
    GlicInvokeMetrics metrics(mojom::InvocationSource::kToolbarButton);
    metrics.SetCuiTracker(std::make_unique<GlicWindowInvocationTracker>());
    metrics.RecordError(GlicInvokeError::kInvalidTab);
  }
  histogram_tester_.ExpectUniqueSample(kOutcome, GlicCuiOutcome::kFailed, 1);
}

TEST_F(GlicInvokeMetricsCuiTrackerTest, NoTrackerRecordsNothing) {
  GlicInvokeMetrics metrics(mojom::InvocationSource::kToolbarButton);
  metrics.RecordSuccess();
  histogram_tester_.ExpectTotalCount(kOutcome, 0);
}

}  // namespace
}  // namespace glic
