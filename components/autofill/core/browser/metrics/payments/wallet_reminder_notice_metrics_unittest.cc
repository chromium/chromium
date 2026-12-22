// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/metrics/payments/wallet_reminder_notice_metrics.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill::autofill_metrics {

namespace {

using FlowType =
    payments::RecordLegalReminderAcknowledgmentRequestDetails::FlowType;

std::string_view GetFlowTypeSuffix(FlowType flow_type) {
  switch (flow_type) {
    case FlowType::kChromeDownstream:
      return "ChromeDownstream";
    case FlowType::kWalletPass:
      return "WalletPass";
    case FlowType::kUnknown:
      NOTREACHED();
  }
  NOTREACHED();
}

std::string GetFlowTypeHistogramName(FlowType flow_type) {
  return base::StrCat({"Autofill.WalletReminderNotice.ShowResult.",
                       GetFlowTypeSuffix(flow_type)});
}

TEST(WalletReminderNoticeMetricsTest, LogWalletReminderNoticeInteraction) {
  base::HistogramTester histogram_tester;

  LogWalletReminderNoticeInteraction(
      WalletReminderNoticeInteraction::kAcknowledgedCta);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WalletReminderNotice.Interaction",
      WalletReminderNoticeInteraction::kAcknowledgedCta, 1);

  LogWalletReminderNoticeInteraction(
      WalletReminderNoticeInteraction::kClickedLink);
  histogram_tester.ExpectBucketCount(
      "Autofill.WalletReminderNotice.Interaction",
      WalletReminderNoticeInteraction::kClickedLink, 1);

  LogWalletReminderNoticeInteraction(
      WalletReminderNoticeInteraction::kDismissed);
  histogram_tester.ExpectBucketCount(
      "Autofill.WalletReminderNotice.Interaction",
      WalletReminderNoticeInteraction::kDismissed, 1);

  histogram_tester.ExpectTotalCount("Autofill.WalletReminderNotice.Interaction",
                                    3);
}

class WalletReminderNoticeShowResultMetricsTest
    : public testing::TestWithParam<FlowType> {};

INSTANTIATE_TEST_SUITE_P(All,
                         WalletReminderNoticeShowResultMetricsTest,
                         testing::Values(FlowType::kChromeDownstream,
                                         FlowType::kWalletPass),
                         [](const testing::TestParamInfo<FlowType>& info) {
                           return std::string(GetFlowTypeSuffix(info.param));
                         });

TEST_P(WalletReminderNoticeShowResultMetricsTest,
       LogWalletReminderNoticeShowResult) {
  const FlowType flow_type = GetParam();
  const std::string flow_histogram = GetFlowTypeHistogramName(flow_type);

  constexpr auto kAllResults = std::to_array({
      WalletReminderNoticeShowResult::kShown,
      WalletReminderNoticeShowResult::
          kNotShownAlreadyAcknowledgedAccordingToServer,
      WalletReminderNoticeShowResult::
          kNotShownAlreadyAcknowledgedAccordingToPref,
      WalletReminderNoticeShowResult::kNotShownNetworkOrServerError,
      WalletReminderNoticeShowResult::kNotShownDueToMandatoryReauth,
      WalletReminderNoticeShowResult::kNotShownDueToVcnEnrollment,
      WalletReminderNoticeShowResult::kNotShownDueToCardOrCvcSave,
      WalletReminderNoticeShowResult::kNotShownDueToCardholderNameUpdate,
      WalletReminderNoticeShowResult::kNotShownDueToAutofillAi,
      WalletReminderNoticeShowResult::kNotShownDueToIbanSave,
      WalletReminderNoticeShowResult::kNotShownDueToAddressSave,
  });
  static_assert(kAllResults.size() ==
                static_cast<size_t>(WalletReminderNoticeShowResult::kMaxValue) +
                    1);

  base::HistogramTester histogram_tester;
  for (WalletReminderNoticeShowResult result : kAllResults) {
    SCOPED_TRACE(testing::Message()
                 << "show_result=" << static_cast<int>(result));
    LogWalletReminderNoticeShowResult(result, flow_type);
    histogram_tester.ExpectBucketCount(
        "Autofill.WalletReminderNotice.ShowResult", result, 1);
    histogram_tester.ExpectBucketCount(flow_histogram, result, 1);
  }
  histogram_tester.ExpectTotalCount("Autofill.WalletReminderNotice.ShowResult",
                                    kAllResults.size());
  histogram_tester.ExpectTotalCount(flow_histogram, kAllResults.size());
}

}  // namespace

}  // namespace autofill::autofill_metrics
