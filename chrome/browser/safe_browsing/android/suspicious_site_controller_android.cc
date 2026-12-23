// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/android/suspicious_site_controller_android.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/types/pass_key.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/safe_browsing/android/safe_browsing_referring_app_bridge_android.h"
#include "chrome/browser/safe_browsing/safe_browsing_service.h"
#include "chrome/browser/ui/android/safe_browsing/suspicious_site_dialog_view_android.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/safe_browsing/content/browser/interstitials/ui_manager.h"
#include "components/safe_browsing/core/browser/suspicious_site_warning_allowlist.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/security_interstitials/content/security_interstitial_tab_helper.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "ui/android/window_android.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"

namespace safe_browsing {
namespace {

base::OnceClosure* GetShownCallback() {
  static base::NoDestructor<base::OnceClosure> callback;
  return callback.get();
}

base::OnceClosure* GetDismissedCallback() {
  static base::NoDestructor<base::OnceClosure> callback;
  return callback.get();
}

bool ShouldSkipNonHttpHistoryEntry(const GURL& entry_url,
                                   std::string_view warning_host) {
  // Only hostless non-HTTP(S) URLs can be persisted without a Safe Browsing
  // check (matching `ShouldPersistWarningForDocument()`).
  if (entry_url.SchemeIsHTTPOrHTTPS() || entry_url.has_host()) {
    return false;
  }
  // `blob:` and `filesystem:` encode their creator's origin in the URL when
  // non-opaque; skip opaque ones (precursor is not stored in NavigationEntry)
  // or ones matching the flagged site so unrelated sites' blob pages remain
  // reachable.
  if (entry_url.SchemeIsBlob() || entry_url.SchemeIsFileSystem()) {
    const url::Origin entry_origin = url::Origin::Create(entry_url);
    return entry_origin.opaque() ||
           (!warning_host.empty() && entry_origin.host() == warning_host);
  }
  // `about:blank`, `about:srcdoc`, and `data:` carry no origin in the URL
  // itself, so NavigationEntry cannot tell whether the flagged page pushed
  // them; skip them conservatively without skipping `file:` or other non-web
  // hostless schemes.
  return entry_url.IsAboutBlank() || entry_url.IsAboutSrcdoc() ||
         entry_url.SchemeIs(url::kDataScheme);
}

}  // namespace

WEB_CONTENTS_USER_DATA_KEY_IMPL(SuspiciousSiteControllerAndroid);

SuspiciousSiteControllerAndroid::SuspiciousSiteControllerAndroid(
    content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<SuspiciousSiteControllerAndroid>(
          *web_contents) {
  CHECK(web_contents->GetPrimaryMainFrame());
}

SuspiciousSiteControllerAndroid::~SuspiciousSiteControllerAndroid() {
  // If the dialog was shown, log the tracked warning outcome directly.
  if (has_shown_) {
    base::UmaHistogramEnumeration(
        "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome", warning_outcome_);
  }

  // Remove the active suspicious site entry from AllowlistUrlSet when this
  // controller is destroyed (e.g. when navigating away or closing the tab) so
  // that the security state is restored.
  if (!current_suspicious_url_.is_empty() && web_contents()) {
    SafeBrowsingService* sb_service =
        g_browser_process->safe_browsing_service();
    if (sb_service && sb_service->ui_manager()) {
      sb_service->ui_manager()->RemoveAllowlistUrlSetThreatType(
          base::PassKey<SuspiciousSiteControllerAndroid>(),
          current_suspicious_url_, navigation_id_, web_contents(),
          /*from_pending_only=*/true,
          SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
    }
  }
}

// static
void SuspiciousSiteControllerAndroid::ShowForWebContents(
    content::WebContents* web_contents,
    const security_interstitials::UnsafeResource& resource) {
  if (web_contents->IsPrerenderedFrame(
          content::FrameTreeNodeId(resource.rfh_locator.frame_tree_node_id))) {
    return;
  }
  auto* tracker = AsyncCheckTracker::FromWebContents(web_contents);
  if (auto* existing = FromWebContents(web_contents)) {
    // Do not let a verdict for an already-committed navigation (such as a
    // retained earlier hop or a subsequent already-committed same-origin hop)
    // tear down an existing active, dismissed, or newly staged controller.
    if (tracker && resource.navigation_id.has_value() &&
        !tracker->IsNavigationPending(resource.navigation_id.value())) {
      return;
    }
    // Fallback when `AsyncCheckTracker` is absent (e.g., `NoStatePrefetch` or
    // enterprise RT lookup on a non-`TabFeatures` `WebContents`).
    if (existing->navigation_id_.has_value() &&
        resource.navigation_id == existing->navigation_id_ &&
        existing->navigation_committed_) {
      return;
    }
    if (base::FeatureList::IsEnabled(
            kSuspiciousSiteWarningPersistOnNonHttpNavigation) &&
        existing->navigation_committed_ && resource.navigation_id.has_value() &&
        resource.navigation_id != existing->navigation_id_) {
      existing->pending_resource_ = resource;
      return;
    }
    existing->RecordManualNavigationIfPending(/*trigger_hats=*/false);
    web_contents->RemoveUserData(UserDataKey());
  }
  CreateForWebContents(web_contents);
  auto* controller = FromWebContents(web_contents);
  controller->resource_ = resource;
  controller->navigation_id_ = resource.navigation_id;
  controller->state_ = DialogState::kSuspended;

  if (tracker && !controller->async_check_observation_.IsObserving()) {
    controller->async_check_observation_.Observe(tracker);
  }

  controller->MaybeShowDialog();
}

void SuspiciousSiteControllerAndroid::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }

  const bool is_pending_resource_nav =
      pending_resource_.has_value() &&
      pending_resource_->navigation_id == navigation_handle->GetNavigationId();

  if (navigation_handle->IsSameDocument() ||
      !navigation_handle->HasCommitted()) {
    if (!navigation_handle->HasCommitted() && is_pending_resource_nav) {
      pending_resource_.reset();
    }
    if (state_ == DialogState::kDismissedByNavigation &&
        !web_contents()->IsBeingDestroyed()) {
      // Defer checking for an in-flight navigation until after FrameTreeNode
      // finishes discarding any speculative RenderFrameHost or installing a
      // superseding NavigationRequest.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&SuspiciousSiteControllerAndroid::
                             MaybeRestoreDialogAfterAbortedNavigation,
                         weak_ptr_factory_.GetWeakPtr()));
    }
    return;
  }

  if (!navigation_handle->IsErrorPage() && is_pending_resource_nav) {
    const GURL& committed_url = navigation_handle->GetURL();
    const bool matches_pending_host =
        committed_url.is_valid() && committed_url.has_host() &&
        pending_resource_->url.is_valid() &&
        pending_resource_->url.has_host() &&
        committed_url.host() == pending_resource_->url.host();
    if (matches_pending_host) {
      security_interstitials::UnsafeResource next_resource =
          std::move(*pending_resource_);
      pending_resource_.reset();
      RecordManualNavigationIfPending(/*trigger_hats=*/false);
      content::WebContents* contents = web_contents();
      contents->RemoveUserData(UserDataKey());
      ShowForWebContents(contents, next_resource);
      if (auto* next_controller = FromWebContents(contents);
          next_controller && !next_controller->navigation_committed_) {
        next_controller->MarkFlaggedNavigationCommitted(
            *navigation_handle->GetRenderFrameHost());
        next_controller->MaybeShowDialog();
      }
      return;
    }
    pending_resource_.reset();
  }

  if (navigation_committed_ && !navigation_handle->IsErrorPage() &&
      navigation_id_.has_value() &&
      navigation_handle->GetNavigationId() != navigation_id_.value() &&
      ShouldPersistWarningForDocument(
          *navigation_handle->GetRenderFrameHost())) {
    if (state_ == DialogState::kDismissedByNavigation) {
      state_ = DialogState::kSuspended;
    }
    web_contents()->DidChangeVisibleSecurityState();
    MaybeShowDialog();
    return;
  }

  // If this navigation failed or if a different navigation completed, clean
  // up.
  if (navigation_handle->IsErrorPage() || !navigation_id_.has_value() ||
      navigation_handle->GetNavigationId() != navigation_id_.value()) {
    RecordManualNavigationIfPending(/*trigger_hats=*/true);
    web_contents()->RemoveUserData(UserDataKey());
    return;
  }

  // `WebContentsImpl::observers_` uses `ObserverListPolicy::ALL`, so a
  // controller promoted from `pending_resource_` above will also receive this
  // in-progress `DidFinishNavigation()` broadcast. Avoid calling `ShowDialog()`
  // a second time if it already showed, while still retrying if
  // `MaybeShowDialog()` was deferred (e.g., if `AsyncCheckTracker` observed
  // commit after the old controller).
  if (navigation_committed_) {
    if (!has_shown_) {
      MaybeShowDialog();
    }
    return;
  }

  MarkFlaggedNavigationCommitted(*navigation_handle->GetRenderFrameHost());
  MaybeShowDialog();
}

void SuspiciousSiteControllerAndroid::OnVisibilityChanged(
    content::Visibility visibility) {
  if (visibility == content::Visibility::VISIBLE &&
      state_ == DialogState::kSuspended) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&SuspiciousSiteControllerAndroid::MaybeShowDialog,
                       weak_ptr_factory_.GetWeakPtr()));
  } else if (visibility == content::Visibility::HIDDEN &&
             state_ == DialogState::kShowing) {
    AccumulateVisibleTime();
    state_ = DialogState::kSuspended;
  }
}

void SuspiciousSiteControllerAndroid::WebContentsDestroyed() {
  if (has_shown_ && state_ == DialogState::kDismissedByNavigation &&
      warning_outcome_ == WarningOutcome::kUnknown) {
    warning_outcome_ = WarningOutcome::kAdhered;
    base::UmaHistogramEnumeration(
        "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
        UserInteraction::kCloseTab);
  }
}

void SuspiciousSiteControllerAndroid::OnAsyncSafeBrowsingCheckCompleted() {
  MaybeShowDialog();
}

void SuspiciousSiteControllerAndroid::
    OnAsyncSafeBrowsingCheckTrackerDestructed() {
  async_check_observation_.Reset();
}

void SuspiciousSiteControllerAndroid::MaybeShowDialog() {
  if (!web_contents() || !navigation_id_.has_value() ||
      state_ != DialogState::kSuspended) {
    return;
  }

  // 1. Interstitials take precedence: suppress and clean up if an
  // interstitial is pending/active.
  auto* interstitial_helper =
      security_interstitials::SecurityInterstitialTabHelper::FromWebContents(
          web_contents());
  if (interstitial_helper &&
      interstitial_helper->HasPendingOrActiveInterstitial()) {
    web_contents()->RemoveUserData(UserDataKey());
    return;
  }

  // 2. Defer if background async Safe Browsing checks are still in-flight.
  auto* tracker = AsyncCheckTracker::FromWebContents(web_contents());
  if (tracker && tracker->IsNavigationPending(navigation_id_.value())) {
    return;
  }

  // 3. Defer if target navigation has not committed yet.
  if (!navigation_committed_) {
    if (HasFlaggedNavigationCommitted()) {
      content::RenderFrameHost* main_frame =
          web_contents()->GetPrimaryMainFrame();
      if (main_frame && !main_frame->IsErrorDocument()) {
        MarkFlaggedNavigationCommitted(*main_frame);
      } else {
        web_contents()->RemoveUserData(UserDataKey());
        return;
      }
    } else {
      return;
    }
  }

  // 4. Suppress and clean up if the committed document does not belong to the
  // flagged URL's host (e.g., a cross-host redirect from a flagged hop to a
  // clean destination), while allowing persisted non-HTTP(S) documents whose
  // origin or opaque precursor matches the flagged host.
  const GURL& committed_url = web_contents()->GetLastCommittedURL();
  content::RenderFrameHost* main_frame = web_contents()->GetPrimaryMainFrame();
  const bool matches_flagged_host =
      resource_.has_value() && resource_->url.is_valid() &&
      resource_->url.has_host() &&
      ((committed_url.is_valid() && committed_url.has_host() &&
        committed_url.host() == resource_->url.host()) ||
       (main_frame && ShouldPersistWarningForDocument(*main_frame)));
  if (!matches_flagged_host) {
    web_contents()->RemoveUserData(UserDataKey());
    return;
  }

  // 5. Suppress and clean up if the site has been allowlisted by the user.
  if (web_contents()->GetBrowserContext()) {
    Profile* profile =
        Profile::FromBrowserContext(web_contents()->GetBrowserContext());
    if (profile) {
      HostContentSettingsMap* hcsm =
          HostContentSettingsMapFactory::GetForProfile(profile);
      if (hcsm && SuspiciousSiteWarningAllowlist(hcsm).IsSiteAllowedForHost(
                      std::string(resource_->url.host()))) {
        web_contents()->RemoveUserData(UserDataKey());
        return;
      }
    }
  }

  // If a late verdict arrives after the flagged navigation was superseded
  // (e.g., by a history-pushing non-HTTP(S) or same-host HTTP(S) navigation),
  // `flagged_document_` was never recorded for the earlier HTTP(S) page; flush
  // BFCache so a subsequent `history.back()` reloads and re-checks it.
  if (!has_shown_ && !flagged_document_.AsRenderFrameHostIfValid()) {
    web_contents()->GetController().GetBackForwardCache().Flush();
  }

  // 6. Defer if native Android window is not attached or web contents is
  // hidden.
  ui::WindowAndroid* window_android = web_contents()->GetTopLevelNativeWindow();
  if (!window_android ||
      web_contents()->GetVisibility() != content::Visibility::VISIBLE) {
    return;
  }

  state_ = DialogState::kShowing;
  ShowDialog();
}

void SuspiciousSiteControllerAndroid::ShowDialog() {
  if (GetShownCallback() && !GetShownCallback()->is_null()) {
    std::move(*GetShownCallback()).Run();
  }

  // Reset closing state for the current dialog presentation.
  is_closing_ = false;

  ui::WindowAndroid* window_android = web_contents()->GetTopLevelNativeWindow();
  if (!window_android) {
    state_ = DialogState::kSuspended;
    return;
  }

  state_ = DialogState::kShowing;

  // Stop observing AsyncCheckTracker once the warning is shown so a later
  // completion for another navigation cannot recreate or re-open the dialog.
  async_check_observation_.Reset();
  dialog_shown_time_ = base::TimeTicks::Now();
  SafeBrowsingService* sb_service = g_browser_process->safe_browsing_service();
  if (sb_service && sb_service->ui_manager()) {
    // If a previous suspicious site URL was registered for this tab, clear it
    // first before setting the new one.
    if (!current_suspicious_url_.is_empty()) {
      sb_service->ui_manager()->RemoveAllowlistUrlSetThreatType(
          base::PassKey<SuspiciousSiteControllerAndroid>(),
          current_suspicious_url_, navigation_id_, web_contents(),
          /*from_pending_only=*/true,
          SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
    }
  }

  // Populate current_suspicious_url_ and capture the original referrer once
  // for the active warning session.
  CaptureOriginalReferrer();
  CHECK(resource_.has_value() && resource_->url.is_valid());
  current_suspicious_url_ = resource_->url;

  // Pre-fetch repeat visit count right after populating
  // current_suspicious_url_.
  FetchRepeatVisitCount();

  if (sb_service && sb_service->ui_manager()) {
    // Add the suspicious site URL to AllowlistUrlSet with pending=true.
    // AllowlistUrlSet stores the threat type for WebContents, enabling
    // the chrome_security_state computation to return
    // MALICIOUS_CONTENT_STATUS_WARNABLE_SUSPICIOUS_SITE so the red warning
    // icon remains active in the Omnibox and Page Info even if the dialog is
    // closed.
    sb_service->ui_manager()->AddToAllowlistUrlSet(
        current_suspicious_url_, navigation_id_, web_contents(),
        /*is_pending=*/true,
        SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  }
  dialog_view_.reset();
  dialog_view_ = std::make_unique<SuspiciousSiteDialogViewAndroid>(*this);
  // TODO(crbug.com/532598569): Investigate if destroying an existing dialog,
  // creating a new one, and displaying it causes UI flicker.
  dialog_view_->Show(*window_android);
  if (!has_shown_) {
    // Populate both `navigation_url` and `referrer_url` on a copy so a first
    // show over a persisted non-HTTP(S) or superseded entry does not
    // misattribute `page_url` (and because
    // `client_report_utils::GetReferrerUrl()` stops reading `NavigationEntry`
    // once `navigation_url` is non-empty).
    security_interstitials::UnsafeResource report_resource = resource_.value();
    if (report_resource.navigation_url.is_empty()) {
      const content::NavigationEntry* entry =
          GetUnsupersededHttpCommittedEntry();
      report_resource.navigation_url =
          entry ? entry->GetURL() : report_resource.url;
    }
    if (report_resource.referrer_url.is_empty()) {
      report_resource.referrer_url = *current_referrer_url_;
    }
    sb_service->ui_manager()->CreateAndSendClientSafeBrowsingWarningShownReport(
        report_resource);
    base::UmaHistogramEnumeration(
        "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
        UserInteraction::kShown);
    has_shown_ = true;
  }
}

void SuspiciousSiteControllerAndroid::CloseDialog(
    ui::ModalDialogWrapper::DismissalCause dismissal_cause) {
  if (is_closing_) {
    return;
  }

  // Prevent false telemetry/HaTS triggers from phantom interactions while
  // hidden, but allow lifecycle and terminal system events to properly update
  // state and clean up backgrounded tabs.
  if (state_ != DialogState::kShowing &&
      dismissal_cause != ui::ModalDialogWrapper::DismissalCause::TAB_SWITCHED &&
      dismissal_cause !=
          ui::ModalDialogWrapper::DismissalCause::ACTIVITY_DESTROYED &&
      dismissal_cause !=
          ui::ModalDialogWrapper::DismissalCause::DIALOG_INTERACTION_DEFERRED &&
      dismissal_cause !=
          ui::ModalDialogWrapper::DismissalCause::TAB_DESTROYED &&
      dismissal_cause !=
          ui::ModalDialogWrapper::DismissalCause::WEB_CONTENTS_DESTROYED) {
    return;
  }

  if (GetDismissedCallback() && !GetDismissedCallback()->is_null()) {
    std::move(*GetDismissedCallback()).Run();
  }

  switch (dismissal_cause) {
    case ui::ModalDialogWrapper::DismissalCause::NAVIGATE_BACK:
    case ui::ModalDialogWrapper::DismissalCause::NAVIGATE_BACK_OR_TOUCH_OUTSIDE:
      HandleBackNavigation(UserInteraction::kSystemBack);
      return;
    case ui::ModalDialogWrapper::DismissalCause::NAVIGATE:
      is_closing_ = true;
      if (base::FeatureList::IsEnabled(
              kSuspiciousSiteWarningPersistOnNonHttpNavigation)) {
        AccumulateVisibleTime();
        state_ = DialogState::kDismissedByNavigation;
      } else {
        warning_outcome_ = WarningOutcome::kAdhered;
        base::UmaHistogramEnumeration(
            "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
            UserInteraction::kManualNavigation);
        MaybeTriggerHatsSurvey(UserChoice::kManualNavigation);
        state_ = DialogState::kSuspended;
      }
      break;
    case ui::ModalDialogWrapper::DismissalCause::TAB_SWITCHED:
    case ui::ModalDialogWrapper::DismissalCause::DIALOG_INTERACTION_DEFERRED:
    case ui::ModalDialogWrapper::DismissalCause::ACTIVITY_DESTROYED:
    default:
      if (state_ == DialogState::kShowing) {
        AccumulateVisibleTime();
        state_ = DialogState::kSuspended;
      }
      break;
    case ui::ModalDialogWrapper::DismissalCause::TAB_DESTROYED:
    case ui::ModalDialogWrapper::DismissalCause::WEB_CONTENTS_DESTROYED:
      is_closing_ = true;
      warning_outcome_ = WarningOutcome::kAdhered;
      base::UmaHistogramEnumeration(
          "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
          UserInteraction::kCloseTab);
      state_ = DialogState::kSuspended;
      break;
    case ui::ModalDialogWrapper::DismissalCause::TOUCH_OUTSIDE:
    case ui::ModalDialogWrapper::DismissalCause::ACTION_ON_CONTENT:
      is_closing_ = true;
      warning_outcome_ = WarningOutcome::kBypassed;
      base::UmaHistogramEnumeration(
          "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
          UserInteraction::kDismissed);
      MaybeTriggerHatsSurvey(UserChoice::kDismiss);
      state_ = DialogState::kDismissed;
      break;
  }

  dialog_view_.reset();
  is_closing_ = false;
}

void SuspiciousSiteControllerAndroid::HandleBackNavigation(
    UserInteraction interaction_type) {
  if (is_closing_) {
    return;
  }
  is_closing_ = true;
  has_shown_ = true;
  warning_outcome_ = WarningOutcome::kAdhered;
  dialog_view_.reset();

  base::UmaHistogramEnumeration(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction", interaction_type);

  MaybeTriggerHatsSurvey(UserChoice::kBackToSafety);

  content::WebContents* contents = web_contents();
  CHECK(contents);
  auto& controller = contents->GetController();
  bool navigated_back = false;
  if (!base::FeatureList::IsEnabled(
          kSuspiciousSiteWarningPersistOnNonHttpNavigation)) {
    if (controller.CanGoBack()) {
      controller.GoBack();
      navigated_back = true;
    }
  } else if (const std::optional<int> back_index =
                 controller.GetIndexForGoBack();
             back_index.has_value()) {
    const std::string_view warning_host = GetWarningSiteHost();
    for (int i = *back_index; i >= 0; --i) {
      content::NavigationEntry* entry = controller.GetEntryAtIndex(i);
      if (!entry || entry->GetURL().is_empty()) {
        continue;
      }
      const GURL& entry_url = entry->GetURL();
      const bool is_flagged_entry =
          (!warning_host.empty() && entry_url.host() == warning_host) ||
          (resource_.has_value() &&
           (entry_url == resource_->original_url ||
            entry_url == resource_->url ||
            std::ranges::contains(resource_->redirect_urls, entry_url)));
      const bool is_persisted_non_http_entry =
          ShouldSkipNonHttpHistoryEntry(entry_url, warning_host);
      if (is_flagged_entry || is_persisted_non_http_entry) {
        continue;
      }
      if (i == *back_index) {
        controller.GoBack();
      } else {
        controller.GoToIndex(i);
      }
      navigated_back = true;
      break;
    }
  }
  if (!navigated_back) {
    controller.LoadURLWithParams(content::NavigationController::LoadURLParams(
        GURL(chrome::kChromeUINewTabURL)));
  }

  // NOTE: Calling RemoveUserData synchronously destroys this object, so there
  // must be no member accesses after this point.
  contents->RemoveUserData(UserDataKey());
}

void SuspiciousSiteControllerAndroid::RecordManualNavigationIfPending(
    bool trigger_hats) {
  // Record manual navigation if the outcome is still undecided. This covers
  // both deferred DismissalCause::NAVIGATE (when the persistence feature is
  // enabled) and fallback cases where the dialog was not dismissed on
  // navigation start (e.g., navigation already in flight when shown, or no
  // tab-modal lifetime handler).
  if (has_shown_ &&
      (state_ == DialogState::kShowing ||
       state_ == DialogState::kDismissedByNavigation) &&
      warning_outcome_ == WarningOutcome::kUnknown) {
    warning_outcome_ = WarningOutcome::kAdhered;
    base::UmaHistogramEnumeration(
        "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
        UserInteraction::kManualNavigation);
    if (trigger_hats) {
      MaybeTriggerHatsSurvey(UserChoice::kManualNavigation);
    }
  }
}

void SuspiciousSiteControllerAndroid::
    MaybeRestoreDialogAfterAbortedNavigation() {
  if (!web_contents() || web_contents()->IsBeingDestroyed() ||
      state_ != DialogState::kDismissedByNavigation ||
      web_contents()->HasUncommittedNavigationInPrimaryMainFrame()) {
    return;
  }
  state_ = DialogState::kSuspended;
  MaybeShowDialog();
}

bool SuspiciousSiteControllerAndroid::HasFlaggedNavigationCommitted() const {
  if (!navigation_id_.has_value()) {
    return false;
  }
  if (has_shown_ || navigation_committed_) {
    return true;
  }
  if (!web_contents()) {
    return false;
  }
  auto* tracker = AsyncCheckTracker::FromWebContents(web_contents());
  return tracker &&
         tracker->GetNavigationCommittedTimestamp(navigation_id_.value())
             .has_value();
}

void SuspiciousSiteControllerAndroid::MarkFlaggedNavigationCommitted(
    content::RenderFrameHost& committed_rfh) {
  CHECK(!committed_rfh.IsErrorDocument());
  navigation_committed_ = true;
  const GURL& url = committed_rfh.GetLastCommittedURL();
  const std::string_view warning_host = GetWarningSiteHost();
  if (!IsFlaggedNavigationSuperseded() && url.is_valid() &&
      url.SchemeIsHTTPOrHTTPS() && url.has_host() && !warning_host.empty() &&
      url.host() == warning_host) {
    flagged_document_ = committed_rfh.GetWeakDocumentPtr();
  }
  CaptureOriginalReferrer();
}

void SuspiciousSiteControllerAndroid::CaptureOriginalReferrer() {
  if (!web_contents() || current_referrer_url_.has_value()) {
    return;
  }
  const content::NavigationEntry* entry = GetUnsupersededHttpCommittedEntry();
  current_referrer_url_ = entry ? entry->GetReferrer().url : GURL();
}

void SuspiciousSiteControllerAndroid::AccumulateVisibleTime() {
  if (!dialog_shown_time_.is_null()) {
    survey_state_.accumulated_visible_time +=
        base::TimeTicks::Now() - dialog_shown_time_;
    dialog_shown_time_ = base::TimeTicks();
  }
}

bool SuspiciousSiteControllerAndroid::IsFlaggedNavigationSuperseded() const {
  auto* tracker = AsyncCheckTracker::FromWebContents(web_contents());
  return tracker && navigation_id_.has_value() &&
         tracker->IsNavigationSuperseded(navigation_id_.value());
}

const content::NavigationEntry*
SuspiciousSiteControllerAndroid::GetUnsupersededHttpCommittedEntry() const {
  CHECK(web_contents());
  if (IsFlaggedNavigationSuperseded()) {
    return nullptr;
  }
  const content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  return (entry && entry->GetURL().SchemeIsHTTPOrHTTPS()) ? entry : nullptr;
}

std::string_view SuspiciousSiteControllerAndroid::GetWarningSiteHost() const {
  if (resource_.has_value() && resource_->url.is_valid() &&
      resource_->url.has_host()) {
    return resource_->url.host();
  }
  return std::string_view();
}

bool SuspiciousSiteControllerAndroid::ShouldPersistWarningForDocument(
    const content::RenderFrameHost& render_frame_host) const {
  if (!base::FeatureList::IsEnabled(
          kSuspiciousSiteWarningPersistOnNonHttpNavigation)) {
    return false;
  }
  if (render_frame_host.IsErrorDocument()) {
    return false;
  }
  if (flagged_document_.AsRenderFrameHostIfValid() == &render_frame_host) {
    return true;
  }
  CHECK(web_contents());
  CHECK_EQ(&render_frame_host, web_contents()->GetPrimaryMainFrame());
  if (content::NavigationEntry* entry =
          web_contents()->GetController().GetLastCommittedEntry();
      entry && (entry->IsViewSourceMode() ||
                entry->GetURL().SchemeIs(url::kViewSourceScheme))) {
    return false;
  }
  const GURL& url = render_frame_host.GetLastCommittedURL();
  if (!url.is_valid() || url.SchemeIsHTTPOrHTTPS() || url.has_host() ||
      url.SchemeIs(url::kViewSourceScheme)) {
    return false;
  }
  const std::string_view warning_host = GetWarningSiteHost();
  if (warning_host.empty()) {
    return false;
  }
  const url::SchemeHostPort& origin_tuple =
      render_frame_host.GetLastCommittedOrigin()
          .GetTupleOrPrecursorTupleIfOpaque();
  if (!origin_tuple.IsValid() || (origin_tuple.scheme() != url::kHttpScheme &&
                                  origin_tuple.scheme() != url::kHttpsScheme)) {
    return false;
  }
  return origin_tuple.host() == warning_host;
}

void SuspiciousSiteControllerAndroid::OnContinueButtonClicked() {
  if (is_closing_) {
    return;
  }
  is_closing_ = true;
  has_shown_ = true;
  warning_outcome_ = WarningOutcome::kBypassed;
  dialog_view_.reset();

  base::UmaHistogramEnumeration(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
      UserInteraction::kMarkAsSafe);

  MaybeTriggerHatsSurvey(UserChoice::kMarkAsSafe);

  if (web_contents()->GetBrowserContext()) {
    Profile* profile =
        Profile::FromBrowserContext(web_contents()->GetBrowserContext());
    if (profile) {
      HostContentSettingsMap* hcsm =
          HostContentSettingsMapFactory::GetForProfile(profile);
      if (hcsm && resource_.has_value() && resource_->url.is_valid() &&
          resource_->url.has_host()) {
        SuspiciousSiteWarningAllowlist(hcsm).AllowSiteForHost(
            std::string(resource_->url.host()));
      }
    }
  }
  // NOTE: Calling RemoveUserData synchronously destroys this object, so there
  // must be no member accesses after this point.
  web_contents()->RemoveUserData(UserDataKey());
}

void SuspiciousSiteControllerAndroid::FetchRepeatVisitCount() {
  if (survey_state_.has_fetched_history ||
      !current_suspicious_url_.is_valid()) {
    return;
  }

  survey_state_.has_fetched_history = true;
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  // Use IMPLICIT_ACCESS because this history query is an automated background
  // feature check for survey telemetry rather than a direct user interaction
  // with the History UI.
  history::HistoryService* history_service =
      HistoryServiceFactory::GetForProfile(profile,
                                           ServiceAccessType::IMPLICIT_ACCESS);
  if (history_service) {
    history_service->GetVisibleVisitCountToHost(
        current_suspicious_url_,
        base::BindOnce(&SuspiciousSiteControllerAndroid::OnGetVisibleVisitCount,
                       weak_ptr_factory_.GetWeakPtr()),
        &history_task_tracker_);
  }
}

void SuspiciousSiteControllerAndroid::OnGetVisibleVisitCount(
    history::VisibleVisitCountToHostResult result) {
  if (result.success && result.count > 1) {
    survey_state_.repeat_visit = true;
  }
}

void SuspiciousSiteControllerAndroid::MaybeTriggerHatsSurvey(
    UserChoice user_choice) {
  if (survey_state_.has_triggered_survey) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  HatsService* hats_service =
      HatsServiceFactory::GetForProfile(profile, /*create_if_necessary=*/true);
  if (!hats_service) {
    return;
  }
  if (!base::FeatureList::IsEnabled(
          safe_browsing::kSuspiciousSiteWarningSurvey)) {
    return;
  }

  base::TimeDelta total_visible_time = survey_state_.accumulated_visible_time;
  if (!dialog_shown_time_.is_null()) {
    total_visible_time += base::TimeTicks::Now() - dialog_shown_time_;
  }
  std::string visible_time_str =
      base::StringPrintf("%.2f", total_visible_time.InSecondsF());

  std::string referring_app;
  internal::ReferringAppInfo referring_app_info =
      GetReferringAppInfo(web_contents(), /*get_webapk_info=*/false);
  if (referring_app_info.has_referring_app()) {
    referring_app = referring_app_info.referring_app_name;
  }

  // TODO(crbug.com/516759212): Coarsen site origin and referrer origin to
  // eTLD+1.
  std::string referrer_origin;
  if (current_referrer_url_.has_value() && current_referrer_url_->is_valid()) {
    url::Origin origin = url::Origin::Create(*current_referrer_url_);
    if (!origin.opaque()) {
      referrer_origin = origin.Serialize();
    }
  }

  std::string site_origin =
      current_suspicious_url_.is_valid()
          ? url::Origin::Create(current_suspicious_url_).Serialize()
          : "";

  SurveyBitsData bits_data = {
      {"Did proceed", warning_outcome_ == WarningOutcome::kBypassed},
      {"Learn more clicked", survey_state_.learn_more_clicked},
      {"Repeat visit", survey_state_.repeat_visit}};
  SurveyStringData string_data = {
      {"Site origin", site_origin},
      {"User choice", SuspiciousSiteWarningUserChoiceToString(user_choice)},
      {"Time prompt visible", visible_time_str},
      {"Referrer origin", referrer_origin},
      {"Referring app", referring_app}};

  std::string trigger_id =
      warning_outcome_ == WarningOutcome::kBypassed
          ? safe_browsing::kSuspiciousSiteWarningSurveyProceedTriggerId.Get()
          : safe_browsing::kSuspiciousSiteWarningSurveyHeedTriggerId.Get();

  survey_state_.has_triggered_survey = true;
  HatsService::SurveyOptions survey_options(
      /*custom_invitation=*/
      l10n_util::GetStringUTF16(IDS_SAFE_BROWSING_HATS_CUSTOM_INVITATION));
  hats_service->LaunchSurveyForWebContents(
      kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(), bits_data,
      string_data, /*success_callback=*/base::DoNothing(),
      /*failure_callback=*/base::DoNothing(),
      trigger_id.empty() ? std::nullopt : std::make_optional(trigger_id),
      survey_options);
}

void SuspiciousSiteControllerAndroid::OnHelpCenterLinkClicked() {
  if (!survey_state_.learn_more_clicked) {
    survey_state_.learn_more_clicked = true;
    base::UmaHistogramEnumeration(
        "SafeBrowsing.SuspiciousSiteWarning.UserInteraction",
        UserInteraction::kLearnMore);
  }
  content::WebContents* contents = web_contents();
  CHECK(contents);
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL(chrome::kUnsafeSiteWarningHelpCenterURL),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);

  contents->OpenURL(params, /*navigation_handle_callback=*/{});
}

std::u16string SuspiciousSiteControllerAndroid::GetPrimaryButtonText() const {
  return l10n_util::GetStringUTF16(IDS_SUSPICIOUS_SITE_BACK_TO_SAFETY);
}

std::u16string SuspiciousSiteControllerAndroid::GetSecondaryButtonText() const {
  return l10n_util::GetStringUTF16(IDS_SUSPICIOUS_SITE_PROCEED_BUTTON);
}

std::u16string SuspiciousSiteControllerAndroid::GetTitle() const {
  return l10n_util::GetStringUTF16(IDS_SUSPICIOUS_SITE_TITLE);
}

std::u16string SuspiciousSiteControllerAndroid::GetWarningDetailText() const {
  return l10n_util::GetStringUTF16(IDS_SUSPICIOUS_SITE_MESSAGE);
}

// static
void SuspiciousSiteControllerAndroid::SetDialogShownCallbackForTesting(
    base::OnceClosure callback) {
  *GetShownCallback() = std::move(callback);
}

// static
void SuspiciousSiteControllerAndroid::SetDialogDismissedCallbackForTesting(
    base::OnceClosure callback) {
  *GetDismissedCallback() = std::move(callback);
}

}  // namespace safe_browsing
