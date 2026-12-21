// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SAFE_BROWSING_SUSPICIOUS_SITE_WARNINGS_SUSPICIOUS_SITE_CONTROLLER_DESKTOP_H_
#define CHROME_BROWSER_SAFE_BROWSING_SUSPICIOUS_SITE_WARNINGS_SUSPICIOUS_SITE_CONTROLLER_DESKTOP_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/time/time.h"
#include "components/history/core/browser/history_service.h"
#include "components/safe_browsing/content/browser/url_checker/async_check_tracker.h"
#include "components/safe_browsing/core/browser/suspicious_site_warning_allowlist.h"
#include "components/security_interstitials/core/unsafe_resource.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "url/gurl.h"

namespace content {
class NavigationHandle;
class Page;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace safe_browsing {

// A tab helper controller responsible for displaying a suspicious site warning
// bubble on Desktop for a specific navigation ID. Observes WebContents and
// AsyncCheckTracker to defer displaying the warning until Safe Browsing checks
// complete and the navigation commits, while prioritizing full-page
// interstitials.
class SuspiciousSiteControllerDesktop
    : public content::WebContentsObserver,
      public content::WebContentsUserData<SuspiciousSiteControllerDesktop>,
      public AsyncCheckTracker::Observer {
 public:
  using WarningOutcome = safe_browsing::SuspiciousSiteWarningOutcome;
  using UserInteraction = safe_browsing::SuspiciousSiteWarningUserInteraction;
  using UserChoice = safe_browsing::SuspiciousSiteWarningUserChoice;

  SuspiciousSiteControllerDesktop(const SuspiciousSiteControllerDesktop&) =
      delete;
  SuspiciousSiteControllerDesktop& operator=(
      const SuspiciousSiteControllerDesktop&) = delete;

  ~SuspiciousSiteControllerDesktop() override;

  // Displays or stages the suspicious site warning bubble for the given
  // navigation.
  static void ShowForWebContents(
      content::WebContents* web_contents,
      const security_interstitials::UnsafeResource& resource);

  // WebContentsObserver overrides:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void OnVisibilityChanged(content::Visibility visibility) override;

  // AsyncCheckTracker::Observer overrides:
  void OnAsyncSafeBrowsingCheckCompleted() override;
  void OnAsyncSafeBrowsingCheckTrackerDestructed() override;

  // Button and link event handlers from the bubble UI:
  void OnBackToSafetyClicked();
  void OnMarkAsSafeClicked();
  void OnLearnMoreClicked();
  void OnBubbleDismissed();
  void OnBubbleDestroyed();

  // Shows the bubble view on the window.
  void ShowBubble();

  // Returns true if the warning should remain active across a navigation to
  // `page` (e.g., a same-host/precursor `blob:`, `filesystem:`, or
  // `about:blank` document).
  bool ShouldPersistWarningForPage(content::Page& page) const;

  base::WeakPtr<SuspiciousSiteControllerDesktop> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // Testing helpers:
  static void SetBubbleShownCallbackForTesting(base::OnceClosure callback);
  static void SetBubbleDestroyedCallbackForTesting(base::OnceClosure callback);
  bool HasPendingResourceForTesting() const {
    return pending_resource_.has_value();
  }

 private:
  friend class content::WebContentsUserData<SuspiciousSiteControllerDesktop>;
  friend class SuspiciousSiteControllerDesktopTest;
  WEB_CONTENTS_USER_DATA_KEY_DECL();

  explicit SuspiciousSiteControllerDesktop(content::WebContents* web_contents);

  // Validates all preconditions and triggers ShowBubble if all gates pass.
  void MaybeShowBubble();

  // Returns true if the flagged navigation has already committed.
  bool HasFlaggedNavigationCommitted() const;

  // Records that the flagged primary main-frame navigation committed, saving a
  // weak reference to `committed_rfh` when it matches the warning host so
  // BFCache restores keep the warning active.
  void MarkFlaggedNavigationCommitted(content::RenderFrameHost& committed_rfh);

  // Captures the original referrer once the flagged navigation commits, before
  // any persisted non-HTTP(S) navigation can replace the last committed entry.
  void CaptureOriginalReferrer();

  // Returns the host of the active suspicious site warning, or empty if unset.
  std::string_view GetWarningSiteHost() const;

  // Returns true if `render_frame_host` is either the cached flagged document
  // restored from BFCache or a non-error, non-`view-source:`, hostless
  // non-HTTP(S) document whose origin tuple or opaque precursor tuple matches
  // the active warning host.
  bool ShouldPersistWarningForDocument(
      const content::RenderFrameHost& render_frame_host) const;

  // Records `kManualNavigation` / `kAdhered` if the warning was shown and no
  // outcome has been decided yet, optionally triggering the HaTS survey.
  void RecordManualNavigationIfPending(bool trigger_hats);

  // Triggers HaTS survey for suspicious site warnings if feature enabled.
  void MaybeTriggerHatsSurvey(UserChoice user_choice);

  // Queries HistoryService to check if user has visited the host before.
  void FetchRepeatVisitCount();
  void OnGetVisibleVisitCount(history::VisibleVisitCountToHostResult result);

  // Timestamp when the warning bubble was shown.
  base::TimeTicks bubble_shown_time_;

  // Survey state for the current warning presentation.
  SuspiciousSiteWarningSurveyState survey_state_;

  // Tracker for async history queries.
  base::CancelableTaskTracker history_task_tracker_;

  // The UnsafeResource that triggered the suspicious site warning. This is
  // std::nullopt when the controller is first created, before
  // ShowForWebContents() is called for a specific navigation.
  std::optional<security_interstitials::UnsafeResource> resource_;

  // Incoming uncommitted flagged navigation observed while `resource_` is
  // already committed, promoted only if it commits without error.
  std::optional<security_interstitials::UnsafeResource> pending_resource_;

  // Navigation ID of the main frame navigation that triggered the suspicious
  // site warning. This is std::nullopt when the controller is first created,
  // before ShowForWebContents() is called for a specific navigation.
  std::optional<int64_t> navigation_id_;

  // Weak reference to the committed flagged HTTP(S) document so restoring it
  // from BFCache does not dismiss the warning.
  content::WeakDocumentPtr flagged_document_;

  // Tracks whether the target navigation has committed.
  bool navigation_committed_ = false;

  // Whether the bubble display is currently suspended or waiting for checks to
  // finish.
  bool is_suspended_ = false;

  // Tracks whether the user has explicitly dismissed the warning bubble
  // (e.g. by clicking the close 'X' button or pressing Esc).
  bool is_dismissed_ = false;

  // Tracks whether the bubble has been shown on screen.
  bool has_shown_ = false;

  // Tracks the warning outcome decision as the user interacts with the warning.
  WarningOutcome warning_outcome_ = WarningOutcome::kUnknown;

  // Tracks if this controller is observing AsyncCheckTracker.
  base::ScopedObservation<AsyncCheckTracker, AsyncCheckTracker::Observer>
      async_check_observation_{this};

  // The suspicious URL currently added to the allowlist for this warning.
  GURL current_suspicious_url_;

  // The referrer URL captured once when the flagged navigation committed
  // (`std::nullopt` before capture; empty `GURL` when the original referrer was
  // empty or unavailable).
  std::optional<GURL> current_referrer_url_;

  base::WeakPtrFactory<SuspiciousSiteControllerDesktop> weak_ptr_factory_{this};
};

}  // namespace safe_browsing

#endif  // CHROME_BROWSER_SAFE_BROWSING_SUSPICIOUS_SITE_WARNINGS_SUSPICIOUS_SITE_CONTROLLER_DESKTOP_H_
