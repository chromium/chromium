// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_area_account_metrics.h"

#include <string>

#include "base/test/metrics/histogram_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_connectors {
namespace {

constexpr char kPrefix[] = "Enterprise.ContentAnalysis.ContentAreaAccount.";

TEST(ContentAreaAccountMetricsTest, SiteSuffix) {
  struct {
    const char* url;
    const char* suffix;
  } kCases[] = {
      {"https://mail.google.com/mail/u/0/", "Mail"},
      {"https://meet.google.com/abc-defg-hij", "Meet"},
      {"https://calendar.google.com/calendar/u/0/r", "Calendar"},
      {"https://drive.google.com/drive/u/1/", "Drive"},
      {"https://docs.google.com/document/d/1", "Docs"},
      {"https://sites.google.com/view/site", "Sites"},
      {"https://keep.google.com/u/0/", "Keep"},
      {"https://script.google.com/home", "Script"},
      {"https://cloudsearch.google.com/cloudsearch", "Cloudsearch"},
      {"https://console.cloud.google.com/", "Console"},
      {"https://datastudio.google.com/", "Datastudio"},
      {"https://gemini.google.com/app", "Gemini"},
      {"https://accounts.google.com/", "OtherGoogle"},
      {"https://lookerstudio.google.com/", "OtherGoogle"},
      {"https://cloud.google.com/", "OtherGoogle"},
      // A host that only contains a site's domain isn't that site.
      {"https://mail.google.com.example.com/", "OtherGoogle"},
  };
  for (const auto& test_case : kCases) {
    EXPECT_EQ(test_case.suffix,
              GetContentAreaAccountSiteSuffix(GURL(test_case.url)))
        << test_case.url;
  }
}

TEST(ContentAreaAccountMetricsTest, ResultAndFallbackReasonAreSplitBySite) {
  base::HistogramTester histograms;
  const GURL gmail("https://mail.google.com/mail/u/0/");
  const GURL other("https://accounts.google.com/");

  RecordContentAreaAccountResult(
      gmail, ContentAreaAccountResult::kTagMatchesUrlHeuristic);
  RecordContentAreaAccountResult(other,
                                 ContentAreaAccountResult::kUrlHeuristicOnly);
  RecordContentAreaAccountFallbackReason(
      other, ContentAreaAccountFallbackReason::kTagNotAnEmail);

  const std::string prefix = kPrefix;
  histograms.ExpectUniqueSample(
      prefix + "Result.Mail", ContentAreaAccountResult::kTagMatchesUrlHeuristic,
      1);
  histograms.ExpectUniqueSample(prefix + "Result.OtherGoogle",
                                ContentAreaAccountResult::kUrlHeuristicOnly, 1);
  histograms.ExpectUniqueSample(
      prefix + "FallbackReason.OtherGoogle",
      ContentAreaAccountFallbackReason::kTagNotAnEmail, 1);
  EXPECT_EQ(3u, histograms.GetTotalCountsForPrefix(kPrefix).size());
}

TEST(ContentAreaAccountMetricsTest, UrlHeuristicStepIsSplitByComparison) {
  base::HistogramTester histograms;

  RecordContentAreaAccountUrlHeuristicStep(
      ContentAreaAccountResult::kTagMatchesUrlHeuristic,
      ContentAreaAccountUrlHeuristicStep::kUrlIndex);
  RecordContentAreaAccountUrlHeuristicStep(
      ContentAreaAccountResult::kTagDiffersFromUrlHeuristic,
      ContentAreaAccountUrlHeuristicStep::kOgsFrame);
  RecordContentAreaAccountUrlHeuristicStep(
      ContentAreaAccountResult::kUrlHeuristicOnly,
      ContentAreaAccountUrlHeuristicStep::kDefaultAccount);

  const std::string prefix = kPrefix;
  histograms.ExpectUniqueSample(prefix + "UrlHeuristicStep.Match",
                                ContentAreaAccountUrlHeuristicStep::kUrlIndex,
                                1);
  histograms.ExpectUniqueSample(prefix + "UrlHeuristicStep.Mismatch",
                                ContentAreaAccountUrlHeuristicStep::kOgsFrame,
                                1);
  histograms.ExpectUniqueSample(
      prefix + "UrlHeuristicStep.Fallback",
      ContentAreaAccountUrlHeuristicStep::kDefaultAccount, 1);
  EXPECT_EQ(3u, histograms.GetTotalCountsForPrefix(kPrefix).size());
}

}  // namespace
}  // namespace enterprise_connectors
