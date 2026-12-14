// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_AREA_ACCOUNT_METRICS_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_AREA_ACCOUNT_METRICS_H_

#include <string>

class GURL;

namespace enterprise_connectors {

// Histograms describing where the content area account of a Google web page
// came from: the page's `og-profile-acct` meta tag or the URL heuristic. None
// of them records an email.
//
// They are meant to be recorded together, once per computation of the account:
//  - `RecordContentAreaAccountResult()` always;
//  - `RecordContentAreaAccountFallbackReason()` if the tag wasn't used;
//  - `RecordContentAreaAccountUrlHeuristicStep()` always.
// Nothing is recorded if the Gaia cookie jar is empty, because neither source
// can name an account then.

// Which source the content area account came from, and how the two sources
// compare.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ContentAreaAccountResult)
enum class ContentAreaAccountResult {
  // The meta tag was used, and the URL heuristic named the same account.
  kTagMatchesUrlHeuristic = 0,
  // The meta tag was used, and the URL heuristic named a different account.
  kTagDiffersFromUrlHeuristic = 1,
  // The meta tag wasn't used. The account came from the URL heuristic.
  kUrlHeuristicOnly = 2,
  kMaxValue = kUrlHeuristicOnly,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseContentAreaAccountResult)

// Why the meta tag wasn't used.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ContentAreaAccountFallbackReason)
enum class ContentAreaAccountFallbackReason {
  // The page has no tag, or it hasn't arrived yet.
  kTagMissing = 0,
  // The tag's content is empty.
  kTagEmpty = 1,
  // The tag's content is too long to be an email.
  kTagTooLong = 2,
  // The tag's content doesn't match the pattern of an email.
  kTagNotAnEmail = 3,
  // The tag's email isn't one of the accounts signed in on the web.
  kTagNotInCookieJar = 4,
  // There was no page to read the tag from.
  kNoLivePage = 5,
  kMaxValue = kNoLivePage,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseContentAreaAccountFallbackReason)

// The step of the URL heuristic that produced its answer.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ContentAreaAccountUrlHeuristicStep)
enum class ContentAreaAccountUrlHeuristicStep {
  // Only one account is signed in on the web.
  kSingleAccount = 0,
  // The account index in the tab URL.
  kUrlIndex = 1,
  // The account index in the URL of the OneGoogle Bar frame.
  kOgsFrame = 2,
  // The account index in a URL of the referrer chain.
  kReferrerChain = 3,
  // No index was found, so the first signed-in account was guessed.
  kDefaultAccount = 4,
  kMaxValue = kDefaultAccount,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseContentAreaAccountUrlHeuristicStep)

// Returns the histogram suffix for the site shown at `tab_url`. For a
// Workspace site it is the first label of the site's domain, capitalized, for
// example "Mail" for mail.google.com. For any other URL it is "OtherGoogle".
std::string GetContentAreaAccountSiteSuffix(const GURL& tab_url);

// Records Enterprise.ContentAnalysis.ContentAreaAccount.Result.<site>, where
// <site> is the site shown at `tab_url`.
void RecordContentAreaAccountResult(const GURL& tab_url,
                                    ContentAreaAccountResult result);

// Records Enterprise.ContentAnalysis.ContentAreaAccount.FallbackReason.<site>,
// where <site> is the site shown at `tab_url`.
void RecordContentAreaAccountFallbackReason(
    const GURL& tab_url,
    ContentAreaAccountFallbackReason reason);

// Records which step of the URL heuristic produced its answer, in
// Enterprise.ContentAnalysis.ContentAreaAccount.UrlHeuristicStep.<comparison>:
//  - ".Match" if `result` is `kTagMatchesUrlHeuristic`;
//  - ".Mismatch" if `result` is `kTagDiffersFromUrlHeuristic`;
//  - ".Fallback" if `result` is `kUrlHeuristicOnly`.
// A guess of the first signed-in account (`kDefaultAccount`) is compared with
// the tag like any other step, so the split shows how often the guess is right.
void RecordContentAreaAccountUrlHeuristicStep(
    ContentAreaAccountResult result,
    ContentAreaAccountUrlHeuristicStep step);

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_AREA_ACCOUNT_METRICS_H_
