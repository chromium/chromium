// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_area_account_metrics.h"

#include <string>
#include <string_view>

#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "components/enterprise/connectors/core/content_area_user_provider.h"
#include "url/gurl.h"

namespace enterprise_connectors {

namespace {

constexpr char kHistogramPrefix[] =
    "Enterprise.ContentAnalysis.ContentAreaAccount.";

constexpr std::string_view kOtherGoogleSuffix = "OtherGoogle";

// LINT.IfChange(ContentAreaAccountComparison)
std::string_view GetComparisonSuffix(ContentAreaAccountResult result) {
  switch (result) {
    case ContentAreaAccountResult::kTagMatchesUrlHeuristic:
      return "Match";
    case ContentAreaAccountResult::kTagDiffersFromUrlHeuristic:
      return "Mismatch";
    case ContentAreaAccountResult::kUrlHeuristicOnly:
      return "Fallback";
  }
  NOTREACHED();
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/histograms.xml:ContentAreaAccountComparison)

}  // namespace

std::string GetContentAreaAccountSiteSuffix(const GURL& tab_url) {
  for (std::string_view domain : GetTabWorkspaceDomains()) {
    if (tab_url.DomainIs(domain)) {
      // The first label of the domain, capitalized: "mail.google.com" gives
      // "Mail". Each result must be a variant of ContentAreaAccountSite in
      // //tools/metrics/histograms/metadata/enterprise/histograms.xml.
      std::string suffix(domain.substr(0, domain.find('.')));
      suffix[0] = base::ToUpperASCII(suffix[0]);
      return suffix;
    }
  }
  return std::string(kOtherGoogleSuffix);
}

void RecordContentAreaAccountResult(const GURL& tab_url,
                                    ContentAreaAccountResult result) {
  base::UmaHistogramEnumeration(
      base::StrCat({kHistogramPrefix, "Result.",
                    GetContentAreaAccountSiteSuffix(tab_url)}),
      result);
}

void RecordContentAreaAccountFallbackReason(
    const GURL& tab_url,
    ContentAreaAccountFallbackReason reason) {
  base::UmaHistogramEnumeration(
      base::StrCat({kHistogramPrefix, "FallbackReason.",
                    GetContentAreaAccountSiteSuffix(tab_url)}),
      reason);
}

void RecordContentAreaAccountUrlHeuristicStep(
    ContentAreaAccountResult result,
    ContentAreaAccountUrlHeuristicStep step) {
  base::UmaHistogramEnumeration(
      base::StrCat(
          {kHistogramPrefix, "UrlHeuristicStep.", GetComparisonSuffix(result)}),
      step);
}

}  // namespace enterprise_connectors
