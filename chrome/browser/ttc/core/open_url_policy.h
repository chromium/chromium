// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_OPEN_URL_POLICY_H_
#define CHROME_BROWSER_TTC_CORE_OPEN_URL_POLICY_H_

#include <string>
#include <string_view>

class GURL;

namespace ttc {

// Outcome of evaluating a model-supplied URL against TTC's stateless voice
// navigation policy.
enum class OpenUrlPolicyAction {
  // URL satisfies all scheme, impersonation, and shape constraints and may be
  // opened directly.
  kAllow,
  // Valid HTTP(S) URL exceeds shape constraints (e.g. query parameters,
  // fragment, deep/long path, or long/multi-label subdomain). Fall back to the
  // default search engine using `fallback_search_query`.
  kFallbackToSearch,
  // Disallowed scheme (e.g. file:, javascript:, chrome://settings, data:,
  // about:). Bare WebUI New Tab Page origins (`chrome://newtab`,
  // `chrome://new-tab-page`, `chrome://new-tab-page-third-party`) are allowed.
  kRejectScheme,
  // Structurally invalid or unsafe URL (e.g. invalid `GURL`, missing host, IP
  // literal, trailing dot, embedded credentials, or unsanitizable host).
  kRejectInvalid,
  // Host failed compiled-in IDN or top-10K domain skeleton spoof checks.
  kRejectLookalike,
};

// Machine-readable reason explaining an `OpenUrlPolicyDecision`, for session
// journaling and diagnostics.
enum class OpenUrlPolicyReason {
  kAllowed,
  kInvalidUrl,
  kDisallowedScheme,
  kEmbeddedCredentials,
  kIpAddress,
  kTrailingDotHost,
  kTopDomainSpoof,
  kLookalikeDomain,
  kUnsanitizableHost,
  kDisallowedHostShape,
  kHasQuery,
  kHasRef,
  kDisallowedPathShape,
};

// Returns a stable lowercase token for `reason`, suitable for session
// journaling.
std::string_view ToStringView(OpenUrlPolicyReason reason);

// Result of `EvaluateOpenUrlPolicy()`.
struct OpenUrlPolicyDecision {
  OpenUrlPolicyDecision(OpenUrlPolicyAction action,
                        std::string fallback_search_query,
                        OpenUrlPolicyReason reason);
  OpenUrlPolicyDecision(const OpenUrlPolicyDecision&);
  OpenUrlPolicyDecision& operator=(const OpenUrlPolicyDecision&);
  OpenUrlPolicyDecision(OpenUrlPolicyDecision&&) noexcept;
  OpenUrlPolicyDecision& operator=(OpenUrlPolicyDecision&&) noexcept;
  ~OpenUrlPolicyDecision();

  OpenUrlPolicyAction action;

  // Non-empty iff `action == OpenUrlPolicyAction::kFallbackToSearch`. Contains
  // only a sanitized host and at most one optional clean `/segment`, never
  // scheme, port, credentials, query parameters, or fragments.
  std::string fallback_search_query;

  OpenUrlPolicyReason reason;
};

// Evaluates `url` against TTC's stateless voice-navigation security policy.
OpenUrlPolicyDecision EvaluateOpenUrlPolicy(const GURL& url);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_OPEN_URL_POLICY_H_
