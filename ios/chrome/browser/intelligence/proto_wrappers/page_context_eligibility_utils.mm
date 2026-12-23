// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_eligibility_utils.h"

#import <algorithm>
#import <set>
#import <string_view>
#import <tuple>

#import "base/barrier_callback.h"
#import "base/check.h"
#import "base/containers/span.h"
#import "base/functional/bind.h"
#import "base/location.h"
#import "base/memory/ref_counted.h"
#import "base/memory/weak_ptr.h"
#import "base/task/sequenced_task_runner.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/public/provider/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_api.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state.h"
#import "url/origin.h"

namespace {

// Returns `web_state`'s WebFramesManager for
// `PageContextExtractorJavaScriptFeature`, or nullptr when unavailable.
web::WebFramesManager* GetWebFramesManagerForWebState(
    web::WebState* web_state) {
  if (!web_state) {
    return nullptr;
  }
  return web_state->GetWebFramesManager(
      PageContextExtractorJavaScriptFeature::GetInstance()
          ->GetSupportedContentWorld());
}

// Posts `callback` asynchronously with an initialized
// `PageContextEligibilityCheckResult` so callers remain insulated from inline
// re-entrant mutations.
void PostEligibilityCheckResult(
    bool is_eligible,
    PageContextEligibilitySnapshot snapshot,
    base::OnceCallback<void(PageContextEligibilityCheckResult)> callback) {
  PageContextEligibilityCheckResult result;
  result.is_eligible = is_eligible;
  result.snapshot = std::move(snapshot);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), std::move(result)));
}

// Returns a sorted `(frame_id, eligibility_url)` snapshot of `web_state`'s
// current WebFrames for detecting frame additions/navigations across async
// checks.
std::vector<std::pair<std::string, GURL>> GetFrameEligibilitySnapshot(
    web::WebState* web_state) {
  std::vector<std::pair<std::string, GURL>> snapshot;
  web::WebFramesManager* manager = GetWebFramesManagerForWebState(web_state);
  if (!manager) {
    return snapshot;
  }
  for (web::WebFrame* frame : manager->GetAllWebFrames()) {
    if (frame) {
      snapshot.emplace_back(
          frame->GetFrameId(),
          PageContextExtractorJavaScriptFeature::GetEligibilityUrlForFrame(
              frame));
    }
  }
  std::sort(snapshot.begin(), snapshot.end(), [](const auto& a, const auto& b) {
    return std::tie(a.first, a.second) < std::tie(b.first, b.second);
  });
  return snapshot;
}

// Returns true if `url` has not yet been tested in `checked_urls` and fails
// URL-level `IsPageContextEligible()` for `active_account_email`.
bool IsUrlIneligible(const GURL& url,
                     std::string_view active_account_email,
                     std::set<GURL>& checked_urls) {
  if (!checked_urls.insert(url).second) {
    return false;
  }
  return !ios::provider::IsPageContextEligible(url, /*meta_tags=*/std::nullopt,
                                               active_account_email);
}

// Coordinates the outer fail-closed timeout, inspected-frame snapshot
// tracking, and per-frame barrier for `CheckWebStatePageContextEligibility`,
// posting completion to keep callers insulated from inline destruction.
class EligibilityCheckState : public base::RefCounted<EligibilityCheckState> {
 public:
  EligibilityCheckState(
      base::WeakPtr<web::WebState> web_state,
      PageContextEligibilitySnapshot snapshot,
      base::OnceCallback<void(PageContextEligibilityCheckResult)> callback)
      : web_state_(std::move(web_state)),
        snapshot_(std::move(snapshot)),
        callback_(std::move(callback)) {
    CHECK(callback_);
  }

  const std::string& account_email() const { return snapshot_.account_email; }
  bool is_completed() const { return completed_; }

  void StartTimer(base::TimeDelta timeout) {
    // Post directly to the task queue rather than owning a timer so queue
    // shutdown drops pending delayed tasks instead of leaking via a cycle.
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&EligibilityCheckState::Complete,
                       base::WrapRefCounted(this),
                       /*is_eligible=*/false),
        timeout);
  }

  void RecordInspectedFrame(const std::string& frame_id,
                            bool is_main_frame,
                            const GURL& latched_url) {
    if (completed_) {
      return;
    }
    snapshot_.inspected_frame_urls[frame_id] = latched_url;
    if (is_main_frame) {
      snapshot_.inspected_main_frame_url = latched_url;
    }
  }

  void OnBarrierComplete(const std::vector<bool>& blocked_results) {
    if (completed_) {
      return;
    }
    for (bool is_blocked : blocked_results) {
      if (is_blocked) {
        Complete(/*is_eligible=*/false);
        return;
      }
    }
    // Fail closed if the WebState disappeared, any protected URL is present
    // (including a same-origin pending visible URL), or an uninspected URL
    // fails URL-level eligibility.
    if (!web_state_ || web_state_->IsBeingDestroyed() ||
        HasProtectedUrlInWebState(web_state_.get()) ||
        HasUninspectedIneligibleUrlInWebState(web_state_.get(), snapshot_)) {
      Complete(/*is_eligible=*/false);
      return;
    }
    Complete(/*is_eligible=*/true);
  }

 private:
  friend class base::RefCounted<EligibilityCheckState>;
  ~EligibilityCheckState() = default;

  void Complete(bool is_eligible) {
    if (completed_) {
      return;
    }
    completed_ = true;
    web_state_.reset();
    PostEligibilityCheckResult(is_eligible, std::move(snapshot_),
                               std::move(callback_));
  }

  bool completed_ = false;
  base::WeakPtr<web::WebState> web_state_;
  PageContextEligibilitySnapshot snapshot_;
  base::OnceCallback<void(PageContextEligibilityCheckResult)> callback_;
};

// Evaluates a single frame's `CheckShouldDetach()` result against both the
// latched URL at dispatch time and the frame's current URL, recording verified
// frames on `state` and returning whether the frame blocks eligibility.
bool EvaluateAndRecordFrameDetachResult(
    base::WeakPtr<web::WebState> web_state,
    scoped_refptr<EligibilityCheckState> state,
    bool is_main_frame,
    const GURL& latched_url,
    const std::string& frame_id,
    std::optional<PageContextExtractorJavaScriptFeature::DetachCheckResult>
        result) {
  if (state->is_completed() || !web_state || web_state->IsBeingDestroyed()) {
    return true;
  }
  const std::string& active_account_email = state->account_email();
  if (GetActiveAccountEmailForWebState(web_state.get()) !=
      active_account_email) {
    return true;
  }
  if (result.has_value() && result->should_detach) {
    return true;
  }
  std::optional<base::span<const ios::provider::PageContextMetaTag>> meta_tags;
  if (result.has_value()) {
    meta_tags = base::span(result->meta_tags);
  }
  if (!ios::provider::IsPageContextEligible(latched_url, meta_tags,
                                            active_account_email)) {
    return true;
  }
  web::WebFramesManager* manager =
      GetWebFramesManagerForWebState(web_state.get());
  web::WebFrame* current_frame =
      manager ? manager->GetFrameWithId(frame_id) : nullptr;
  if (current_frame) {
    const GURL current_url =
        PageContextExtractorJavaScriptFeature::GetEligibilityUrlForFrame(
            current_frame);
    // Non-timeout missing JS results (e.g. non-HTML frames where WKWebView
    // cannot execute JS) pass `std::nullopt` metadata above and are allowed
    // only after passing URL-level eligibility while the frame remains live;
    // timeouts fail closed via `EligibilityCheckState`. Do not reuse
    // `latched_url`'s meta tags if the live frame navigated to another URL.
    if (current_url != latched_url &&
        !ios::provider::IsPageContextEligible(
            current_url, /*meta_tags=*/std::nullopt, active_account_email)) {
      return true;
    }
    if (result.has_value()) {
      state->RecordInspectedFrame(frame_id, is_main_frame, latched_url);
    }
    return false;
  }
  // Fail closed whenever the main frame disappeared during inspection (even if
  // JS already replied, e.g. on a same-URL reload or frame swap).
  // For removed subframes (e.g., transient ad iframes), rely on the provider
  // `IsPageContextEligible()` verdict above (which already fails closed on
  // `std::nullopt` for hosts that require DOM metadata).
  return is_main_frame;
}

}  // namespace

PageContextEligibilitySnapshot::PageContextEligibilitySnapshot() = default;
PageContextEligibilitySnapshot::PageContextEligibilitySnapshot(
    const PageContextEligibilitySnapshot&) = default;
PageContextEligibilitySnapshot& PageContextEligibilitySnapshot::operator=(
    const PageContextEligibilitySnapshot&) = default;
PageContextEligibilitySnapshot::PageContextEligibilitySnapshot(
    PageContextEligibilitySnapshot&&) noexcept = default;
PageContextEligibilitySnapshot& PageContextEligibilitySnapshot::operator=(
    PageContextEligibilitySnapshot&&) noexcept = default;
PageContextEligibilitySnapshot::~PageContextEligibilitySnapshot() = default;

PageContextEligibilityCheckResult::PageContextEligibilityCheckResult() =
    default;
PageContextEligibilityCheckResult::PageContextEligibilityCheckResult(
    const PageContextEligibilityCheckResult&) = default;
PageContextEligibilityCheckResult& PageContextEligibilityCheckResult::operator=(
    const PageContextEligibilityCheckResult&) = default;
PageContextEligibilityCheckResult::PageContextEligibilityCheckResult(
    PageContextEligibilityCheckResult&&) noexcept = default;
PageContextEligibilityCheckResult& PageContextEligibilityCheckResult::operator=(
    PageContextEligibilityCheckResult&&) noexcept = default;
PageContextEligibilityCheckResult::~PageContextEligibilityCheckResult() =
    default;

std::string GetActiveAccountEmailForWebState(const web::WebState* web_state) {
  if (!web_state) {
    return std::string();
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state->GetBrowserState());
  if (!profile) {
    return std::string();
  }
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager) {
    return std::string();
  }
  return identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
      .email;
}

bool HasProtectedUrlInWebState(web::WebState* web_state) {
  if (!web_state) {
    return false;
  }
  if (ios::provider::IsProtectedUrl(web_state->GetLastCommittedURL()) ||
      ios::provider::IsProtectedUrl(web_state->GetVisibleURL())) {
    return true;
  }
  web::WebFramesManager* manager = GetWebFramesManagerForWebState(web_state);
  if (!manager) {
    return false;
  }
  for (web::WebFrame* frame : manager->GetAllWebFrames()) {
    if (!frame) {
      continue;
    }
    const GURL eligibility_url =
        PageContextExtractorJavaScriptFeature::GetEligibilityUrlForFrame(frame);
    if (ios::provider::IsProtectedUrl(frame->GetUrl()) ||
        (eligibility_url != frame->GetUrl() &&
         ios::provider::IsProtectedUrl(eligibility_url))) {
      return true;
    }
  }
  return false;
}

bool HasUninspectedIneligibleUrlInWebState(
    web::WebState* web_state,
    const PageContextEligibilitySnapshot& snapshot) {
  if (!web_state) {
    return false;
  }
  std::set<GURL> checked_urls;
  const GURL& committed_url = web_state->GetLastCommittedURL();
  const bool committed_url_uninspected =
      !snapshot.inspected_main_frame_url.has_value() ||
      !url::IsSameOriginWith(committed_url, *snapshot.inspected_main_frame_url);
  if (committed_url_uninspected &&
      IsUrlIneligible(committed_url, snapshot.account_email, checked_urls)) {
    return true;
  }
  const GURL& visible_url = web_state->GetVisibleURL();
  const bool visible_url_uninspected =
      !snapshot.inspected_main_frame_url.has_value() ||
      !url::IsSameOriginWith(visible_url, *snapshot.inspected_main_frame_url);
  if (visible_url_uninspected &&
      IsUrlIneligible(visible_url, snapshot.account_email, checked_urls)) {
    return true;
  }
  web::WebFramesManager* manager = GetWebFramesManagerForWebState(web_state);
  if (!manager) {
    return false;
  }
  for (web::WebFrame* frame : manager->GetAllWebFrames()) {
    if (!frame) {
      continue;
    }
    const GURL frame_url =
        PageContextExtractorJavaScriptFeature::GetEligibilityUrlForFrame(frame);
    const auto it = snapshot.inspected_frame_urls.find(frame->GetFrameId());
    const bool frame_url_uninspected =
        it == snapshot.inspected_frame_urls.end() || it->second != frame_url;
    if (frame_url_uninspected &&
        IsUrlIneligible(frame_url, snapshot.account_email, checked_urls)) {
      return true;
    }
  }
  return false;
}

bool HasWebStateEligibilitySnapshotChanged(
    web::WebState* web_state,
    const PageContextEligibilitySnapshot& snapshot) {
  if (!web_state) {
    return true;
  }
  if (GetActiveAccountEmailForWebState(web_state) != snapshot.account_email ||
      web_state->GetLastCommittedURL() != snapshot.committed_url ||
      web_state->GetVisibleURL() != snapshot.visible_url) {
    return true;
  }
  if (snapshot.main_frame_id.has_value() ||
      snapshot.inspected_main_frame_url.has_value()) {
    web::WebFramesManager* manager = GetWebFramesManagerForWebState(web_state);
    web::WebFrame* main_frame = manager ? manager->GetMainWebFrame() : nullptr;
    if (!main_frame || (snapshot.main_frame_id.has_value() &&
                        main_frame->GetFrameId() != *snapshot.main_frame_id)) {
      return true;
    }
  }
  // Ignore benign subframe removals after snapshot capture (allowed by
  // `EvaluateAndRecordFrameDetachResult`), while flagging any newly added or
  // navigated live frame.
  const std::vector<std::pair<std::string, GURL>> current_frames =
      GetFrameEligibilitySnapshot(web_state);
  return !std::includes(snapshot.frames.begin(), snapshot.frames.end(),
                        current_frames.begin(), current_frames.end());
}

void CheckWebStatePageContextEligibility(
    web::WebState* web_state,
    base::TimeDelta timeout,
    base::OnceCallback<void(PageContextEligibilityCheckResult)> callback) {
  CHECK(callback);
  PageContextEligibilitySnapshot snapshot;
  if (!web_state || web_state->IsBeingDestroyed()) {
    PostEligibilityCheckResult(/*is_eligible=*/false, std::move(snapshot),
                               std::move(callback));
    return;
  }

  snapshot.account_email = GetActiveAccountEmailForWebState(web_state);
  snapshot.committed_url = web_state->GetLastCommittedURL();
  snapshot.visible_url = web_state->GetVisibleURL();
  snapshot.frames = GetFrameEligibilitySnapshot(web_state);
  if (web::WebFramesManager* manager =
          GetWebFramesManagerForWebState(web_state)) {
    if (web::WebFrame* main_frame = manager->GetMainWebFrame()) {
      snapshot.main_frame_id = main_frame->GetFrameId();
    }
  }

  if (HasProtectedUrlInWebState(web_state)) {
    PostEligibilityCheckResult(/*is_eligible=*/false, std::move(snapshot),
                               std::move(callback));
    return;
  }

  PageContextExtractorJavaScriptFeature* extractor =
      PageContextExtractorJavaScriptFeature::GetInstance();
  web::WebFramesManager* manager = GetWebFramesManagerForWebState(web_state);
  std::set<web::WebFrame*> frames =
      manager ? manager->GetAllWebFrames() : std::set<web::WebFrame*>{};
  if (frames.empty()) {
    const bool is_eligible =
        !HasUninspectedIneligibleUrlInWebState(web_state, snapshot);
    PostEligibilityCheckResult(is_eligible, std::move(snapshot),
                               std::move(callback));
    return;
  }

  auto state = base::MakeRefCounted<EligibilityCheckState>(
      web_state->GetWeakPtr(), std::move(snapshot), std::move(callback));
  state->StartTimer(timeout);
  auto barrier = base::BarrierCallback<bool>(
      frames.size(),
      base::BindOnce(&EligibilityCheckState::OnBarrierComplete, state));
  for (web::WebFrame* frame : frames) {
    if (!frame) {
      barrier.Run(false);
      continue;
    }
    // Match `PageContextWrapper` by doubling the per-frame JS timeout relative
    // to `timeout` so slow/unresponsive frames fail closed via the outer timer
    // rather than resolving early with empty metadata.
    extractor->CheckShouldDetach(
        frame, timeout * 2,
        base::BindOnce(
            &EvaluateAndRecordFrameDetachResult, web_state->GetWeakPtr(), state,
            frame->IsMainFrame(),
            PageContextExtractorJavaScriptFeature::GetEligibilityUrlForFrame(
                frame),
            frame->GetFrameId())
            .Then(barrier));
  }
}
