// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_ELIGIBILITY_UTILS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_ELIGIBILITY_UTILS_H_

// Shared WebState page-context eligibility helpers (active account lookup,
// protected-URL detection, frame/URL snapshot drift detection, and async DOM
// detach/eligibility inspection). Intended to be shared across callers such as
// ActorEngine and, in a follow-up, PageContextWrapper.

#import <optional>
#import <string>
#import <utility>
#import <vector>

#import "base/containers/flat_map.h"
#import "base/functional/callback_forward.h"
#import "base/time/time.h"
#import "url/gurl.h"

namespace web {
class WebState;
}  // namespace web

// Snapshot of the active account, URLs, and frames captured when page-context
// eligibility is evaluated so post-wait state transitions and uninspected URLs
// can be detected.
struct PageContextEligibilitySnapshot {
  PageContextEligibilitySnapshot();
  PageContextEligibilitySnapshot(const PageContextEligibilitySnapshot&);
  PageContextEligibilitySnapshot& operator=(
      const PageContextEligibilitySnapshot&);
  PageContextEligibilitySnapshot(PageContextEligibilitySnapshot&&) noexcept;
  PageContextEligibilitySnapshot& operator=(
      PageContextEligibilitySnapshot&&) noexcept;
  ~PageContextEligibilitySnapshot();

  // Primary signed-in account email at snapshot capture time, or empty when
  // signed out or unavailable.
  std::string account_email;
  // Last committed WebState URL at snapshot capture time.
  GURL committed_url;
  // Visible WebState URL at snapshot capture time.
  GURL visible_url;
  // Sorted list of `(frame_id, eligibility_url)` pairs across all WebFrames in
  // the snapshot.
  std::vector<std::pair<std::string, GURL>> frames;
  // Maps each frame ID whose DOM metadata passed `IsPageContextEligible()` to
  // the eligibility URL inspected for that frame.
  base::flat_map<std::string, GURL> inspected_frame_urls;
  // Eligibility URL of the main frame once its DOM metadata has been inspected
  // and passed `IsPageContextEligible()`.
  std::optional<GURL> inspected_main_frame_url;
  // Main frame ID at snapshot capture time, when a main WebFrame exists.
  std::optional<std::string> main_frame_id;
};

// Result of `CheckWebStatePageContextEligibility()`.
struct PageContextEligibilityCheckResult {
  PageContextEligibilityCheckResult();
  PageContextEligibilityCheckResult(const PageContextEligibilityCheckResult&);
  PageContextEligibilityCheckResult& operator=(
      const PageContextEligibilityCheckResult&);
  PageContextEligibilityCheckResult(
      PageContextEligibilityCheckResult&&) noexcept;
  PageContextEligibilityCheckResult& operator=(
      PageContextEligibilityCheckResult&&) noexcept;
  ~PageContextEligibilityCheckResult();

  bool is_eligible = false;
  PageContextEligibilitySnapshot snapshot;
};

// Returns the primary signed-in account email for `web_state`'s profile, or
// an empty string when signed out or unavailable.
std::string GetActiveAccountEmailForWebState(const web::WebState* web_state);

// Returns true if `web_state`'s committed URL, visible URL, or any of its
// `WebFrame`s' URLs (or inherited-origin eligibility URLs) is protected per
// `ios::provider::IsProtectedUrl()`.
bool HasProtectedUrlInWebState(web::WebState* web_state);

// Returns true if any uninspected `web_state` URL (different origin from
// `snapshot.inspected_main_frame_url`) or uninspected `WebFrame` eligibility
// URL fails URL-level `ios::provider::IsPageContextEligible()` with
// `std::nullopt` meta tags for `snapshot.account_email`.
bool HasUninspectedIneligibleUrlInWebState(
    web::WebState* web_state,
    const PageContextEligibilitySnapshot& snapshot);

// Returns true if `web_state` is null or its active account email, committed
// URL, visible URL, snapshotted main frame presence/ID, or any live frame
// (added or navigated relative to `snapshot`, ignoring removed subframes)
// differs from `snapshot`.
bool HasWebStateEligibilitySnapshotChanged(
    web::WebState* web_state,
    const PageContextEligibilitySnapshot& snapshot);

// Evaluates `PageContextExtractorJavaScriptFeature::CheckShouldDetach()` and
// native `ios::provider::IsPageContextEligible()` across all frames in
// `web_state`, failing closed on protected URLs, timeout, or uninspected
// ineligible URLs. Always invokes `callback` asynchronously on the current
// sequence.
void CheckWebStatePageContextEligibility(
    web::WebState* web_state,
    base::TimeDelta timeout,
    base::OnceCallback<void(PageContextEligibilityCheckResult)> callback);

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_PROTO_WRAPPERS_PAGE_CONTEXT_ELIGIBILITY_UTILS_H_
