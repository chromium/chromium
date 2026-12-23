// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SAFE_BROWSING_ANDROID_SUSPICIOUS_SITE_CONTROLLER_ANDROID_H_
#define CHROME_BROWSER_SAFE_BROWSING_ANDROID_SUSPICIOUS_SITE_CONTROLLER_ANDROID_H_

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
#include "ui/android/modal_dialog_wrapper.h"

namespace content {
class NavigationEntry;
class NavigationHandle;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace safe_browsing {

class SuspiciousSiteDialogViewAndroid;

// A tab helper controller responsible for displaying a suspicious site warning
// dialog on Android for a specific navigation ID. Observes WebContents and
// AsyncCheckTracker to defer displaying the warning until Safe Browsing checks
// complete and the navigation commits, while prioritizing full-page
// interstitials. When `kSuspiciousSiteWarningPersistOnNonHttpNavigation` is
// enabled, also persists the warning across matching hostless non-HTTP(S)
// navigations, BFCache restores of `flagged_document_`, and aborted-navigation
// restorations.
class SuspiciousSiteControllerAndroid
    : public content::WebContentsObserver,
      public content::WebContentsUserData<SuspiciousSiteControllerAndroid>,
      public AsyncCheckTracker::Observer {
 public:
  using WarningOutcome = safe_browsing::SuspiciousSiteWarningOutcome;
  using UserInteraction = safe_browsing::SuspiciousSiteWarningUserInteraction;
  using UserChoice = safe_browsing::SuspiciousSiteWarningUserChoice;

  SuspiciousSiteControllerAndroid(const SuspiciousSiteControllerAndroid&) =
      delete;
  SuspiciousSiteControllerAndroid& operator=(
      const SuspiciousSiteControllerAndroid&) = delete;

  ~SuspiciousSiteControllerAndroid() override;

  // Displays or stages the suspicious site warning dialog for the given
  // navigation.
  static void ShowForWebContents(
      content::WebContents* web_contents,
      const security_interstitials::UnsafeResource& resource);

  // WebContentsObserver overrides:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void OnVisibilityChanged(content::Visibility visibility) override;
  void WebContentsDestroyed() override;

  // AsyncCheckTracker::Observer overrides:
  void OnAsyncSafeBrowsingCheckCompleted() override;
  void OnAsyncSafeBrowsingCheckTrackerDestructed() override;

  // Called by the dialog view when the dialog is dismissed.
  void CloseDialog(ui::ModalDialogWrapper::DismissalCause dismissal_cause);

  // Button and link event handlers from the dialog UI:
  void HandleBackNavigation(UserInteraction interaction_type);
  void OnContinueButtonClicked();
  void OnHelpCenterLinkClicked();

  // Text getters for the dialog UI:
  std::u16string GetPrimaryButtonText() const;
  std::u16string GetSecondaryButtonText() const;
  std::u16string GetTitle() const;
  std::u16string GetWarningDetailText() const;

  // Creates and renders the dialog view on the window.
  void ShowDialog();

  // Testing helpers:
  static void SetDialogShownCallbackForTesting(base::OnceClosure callback);
  static void SetDialogDismissedCallbackForTesting(base::OnceClosure callback);
  bool HasDialogViewForTesting() const { return dialog_view_ != nullptr; }
  bool HasPendingResourceForTesting() const {
    return pending_resource_.has_value();
  }

 private:
  friend class content::WebContentsUserData<SuspiciousSiteControllerAndroid>;
  friend class SuspiciousSiteControllerAndroidTest;
  WEB_CONTENTS_USER_DATA_KEY_DECL();

  explicit SuspiciousSiteControllerAndroid(content::WebContents* web_contents);

  enum class DialogState {
    // The warning dialog is currently showing on screen.
    kShowing,
    // Waiting to show or re-show (checks/commit/visibility/window pending).
    kSuspended,
    // Java's TabModalLifetimeHandler dismissed the dialog on navigation start
    // (`DismissalCause::NAVIGATE`), pending the navigation's outcome.
    kDismissedByNavigation,
    // The user explicitly dismissed the dialog; keep the controller attached
    // for Omnibox/Page Info state without re-showing.
    kDismissed,
  };

  // Validates all preconditions and triggers ShowDialog if all gates pass.
  void MaybeShowDialog();

  // Records `kManualNavigation` / `kAdhered` if the warning outcome is still
  // undecided, optionally triggering the HaTS survey.
  void RecordManualNavigationIfPending(bool trigger_hats);

  // Restores the warning dialog after an aborted navigation once
  // `FrameTreeNode` has finished discarding any speculative RenderFrameHost or
  // installing a superseding NavigationRequest.
  void MaybeRestoreDialogAfterAbortedNavigation();

  // Returns true if the flagged navigation has already committed.
  bool HasFlaggedNavigationCommitted() const;

  // Records that the flagged primary main-frame navigation committed, saving a
  // weak reference to `committed_rfh` when it matches the warning host so
  // BFCache restores keep the warning active.
  void MarkFlaggedNavigationCommitted(content::RenderFrameHost& committed_rfh);

  // Captures the original referrer once when the last committed entry is
  // HTTP(S), before a persisted non-HTTP(S) navigation can replace it.
  void CaptureOriginalReferrer();

  // Adds elapsed time since `dialog_shown_time_` to `survey_state_` and resets
  // `dialog_shown_time_`.
  void AccumulateVisibleTime();

  // Returns true if `AsyncCheckTracker` reports that `navigation_id_` has been
  // superseded by a newer navigation.
  bool IsFlaggedNavigationSuperseded() const;

  // Returns the last committed entry if it is HTTP(S) and `navigation_id_` has
  // not been superseded by a newer navigation, or nullptr otherwise.
  const content::NavigationEntry* GetUnsupersededHttpCommittedEntry() const;

  // Returns the host of the active suspicious site warning, or empty if unset.
  std::string_view GetWarningSiteHost() const;

  // Returns true (when `kSuspiciousSiteWarningPersistOnNonHttpNavigation` is
  // enabled) if `render_frame_host` is either the committed HTTP(S)
  // `flagged_document_` (BFCache restore) or a non-error, hostless,
  // non-HTTP(S), non-`view-source:` document whose HTTP(S) origin tuple or
  // opaque precursor tuple matches the active warning host.
  bool ShouldPersistWarningForDocument(
      const content::RenderFrameHost& render_frame_host) const;

  // Triggers HaTS survey for suspicious site warnings if feature enabled.
  void MaybeTriggerHatsSurvey(UserChoice user_choice);

  // Queries HistoryService to check if user has visited the host before.
  void FetchRepeatVisitCount();
  void OnGetVisibleVisitCount(history::VisibleVisitCountToHostResult result);

  // Timestamp when the warning dialog was shown.
  base::TimeTicks dialog_shown_time_;

  // Survey state for the current warning presentation.
  SuspiciousSiteWarningSurveyState survey_state_;

  // Tracker for async history queries.
  base::CancelableTaskTracker history_task_tracker_;

  // The UnsafeResource that triggered the suspicious site warning. This is
  // std::nullopt when the controller is first created, before
  // ShowForWebContents() is called for a specific navigation.
  std::optional<security_interstitials::UnsafeResource> resource_;

  // Incoming uncommitted flagged navigation observed while `resource_` is
  // already committed, promoted only if it commits without error on its
  // flagged host.
  std::optional<security_interstitials::UnsafeResource> pending_resource_;

  // Navigation ID of the main frame navigation that triggered the suspicious
  // site warning. This is std::nullopt when the controller is first created,
  // before ShowForWebContents() is called for a specific navigation.
  std::optional<int64_t> navigation_id_;

  // Weak reference to the committed flagged HTTP(S) document so restoring it
  // from BFCache does not dismiss the warning. Remains invalid if the document
  // is destroyed/evicted or if the verdict arrives after a fast non-HTTP(S)
  // navigation has already committed.
  content::WeakDocumentPtr flagged_document_;

  // Tracks whether the target navigation has committed.
  bool navigation_committed_ = false;

  // Lifecycle state of the warning dialog UI.
  DialogState state_ = DialogState::kSuspended;

  // Tracks whether the dialog is in the process of closing to prevent
  // re-entrancy.
  bool is_closing_ = false;

  // Tracks whether the dialog has been shown on screen.
  bool has_shown_ = false;

  // Tracks the warning outcome decision as the user interacts with the warning.
  WarningOutcome warning_outcome_ = WarningOutcome::kUnknown;

  // Tracks if this controller is observing AsyncCheckTracker.
  base::ScopedObservation<AsyncCheckTracker, AsyncCheckTracker::Observer>
      async_check_observation_{this};

  // The suspicious URL currently added to the allowlist for this warning.
  GURL current_suspicious_url_;

  // The referrer URL of the suspicious navigation, captured once
  // (`std::nullopt` until captured; empty `GURL` if there was no HTTP(S)
  // referrer).
  std::optional<GURL> current_referrer_url_;

  // View bridge for the Android modal dialog.
  std::unique_ptr<SuspiciousSiteDialogViewAndroid> dialog_view_;

  base::WeakPtrFactory<SuspiciousSiteControllerAndroid> weak_ptr_factory_{this};
};

}  // namespace safe_browsing

#endif  // CHROME_BROWSER_SAFE_BROWSING_ANDROID_SUSPICIOUS_SITE_CONTROLLER_ANDROID_H_
