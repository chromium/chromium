// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/suspicious_site_warnings/suspicious_site_controller_desktop.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/strings/stringprintf.h"
#include "base/types/pass_key.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/safe_browsing/safe_browsing_service.h"
#include "chrome/browser/safe_browsing/suspicious_site_warnings/suspicious_site_ui.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/safe_browsing/content/browser/interstitials/ui_manager.h"
#include "components/safe_browsing/core/browser/suspicious_site_warning_allowlist.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/security_interstitials/content/security_interstitial_tab_helper.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/common/url_constants.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"

namespace safe_browsing {
namespace {

void LogUserInteraction(SuspiciousSiteWarningUserInteraction interaction) {
  base::UmaHistogramEnumeration(
      "SafeBrowsing.SuspiciousSiteWarning.UserInteraction", interaction);
}

base::OnceClosure* GetShownCallback() {
  static base::NoDestructor<base::OnceClosure> callback;
  return callback.get();
}

base::OnceClosure* GetDestroyedCallback() {
  static base::NoDestructor<base::OnceClosure> callback;
  return callback.get();
}

bool ShouldSkipNonHttpHistoryEntry(
    const GURL& entry_url,
    base::FunctionRef<bool(const url::Origin&)> matches_warning_origin) {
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
    return entry_origin.opaque() || matches_warning_origin(entry_origin);
  }
  // `about:blank`, `about:srcdoc`, and `data:` carry no origin in the URL
  // itself, so NavigationEntry cannot tell whether the flagged page pushed
  // them; skip them conservatively without skipping `file:` or other non-web
  // hostless schemes.
  return entry_url.IsAboutBlank() || entry_url.IsAboutSrcdoc() ||
         entry_url.SchemeIs(url::kDataScheme);
}

}  // namespace

void ShowSuspiciousSiteWarning(
    content::WebContents* web_contents,
    const security_interstitials::UnsafeResource& resource) {
  SuspiciousSiteControllerDesktop::ShowForWebContents(web_contents, resource);
}

GURL GetEffectiveSuspiciousSiteUrl(content::WebContents* web_contents) {
  const GURL& committed_url = web_contents->GetLastCommittedURL();
  // Normal HTTP(S) pages already have a host on `GetLastCommittedURL()`, and
  // when the persistence kill switch is disabled we preserve that baseline.
  if (!base::FeatureList::IsEnabled(
          kSuspiciousSiteWarningPersistOnNonHttpNavigation) ||
      (committed_url.is_valid() && committed_url.has_host())) {
    return committed_url;
  }
  // When a flagged page navigates to a hostless non-HTTP(S) document (`blob:`,
  // `filesystem:`, `about:blank`, `about:srcdoc`, `data:`),
  // `GetLastCommittedURL().host()` is empty, so host-keyed allowlisting and
  // back-navigation site comparisons cannot use it directly. Recover the
  // creating HTTP(S) site from the active document's origin (e.g., `blob:`) or
  // opaque precursor tuple (e.g., `about:blank`, `data:`, sandboxed `blob:`).
  if (content::RenderFrameHost* main_frame =
          web_contents->GetPrimaryMainFrame()) {
    const url::SchemeHostPort& tuple =
        main_frame->GetLastCommittedOrigin().GetTupleOrPrecursorTupleIfOpaque();
    if (tuple.IsValid() && (tuple.scheme() == url::kHttpScheme ||
                            tuple.scheme() == url::kHttpsScheme)) {
      return tuple.GetURL();
    }
  }
  return committed_url;
}

void NavigateBackFromSuspiciousSiteFallback(
    content::WebContents* web_contents) {
  auto& controller = web_contents->GetController();
  const GURL current_url = GetEffectiveSuspiciousSiteUrl(web_contents);
  const bool persist_non_http = base::FeatureList::IsEnabled(
      kSuspiciousSiteWarningPersistOnNonHttpNavigation);

  // Find the most recent navigation entry that belongs to a different site.
  if (const std::optional<int> back_index = controller.GetIndexForGoBack();
      back_index.has_value()) {
    const int start_index =
        std::min(*back_index, controller.GetLastCommittedEntryIndex() - 1);
    for (int i = start_index; i >= 0; --i) {
      content::NavigationEntry* entry = controller.GetEntryAtIndex(i);
      if (!entry || entry->GetURL().is_empty()) {
        continue;
      }
      const GURL& entry_url = entry->GetURL();
      if (persist_non_http &&
          ShouldSkipNonHttpHistoryEntry(
              entry_url, [&current_url](const url::Origin& entry_origin) {
                return current_url.is_valid() && current_url.has_host() &&
                       net::registry_controlled_domains::SameDomainOrHost(
                           current_url, entry_origin,
                           net::registry_controlled_domains::
                               INCLUDE_PRIVATE_REGISTRIES);
              })) {
        continue;
      }
      if (!net::registry_controlled_domains::SameDomainOrHost(
              current_url, entry_url,
              net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES)) {
        if (i == *back_index) {
          controller.GoBack();
        } else {
          controller.GoToIndex(i);
        }
        return;
      }
    }
  }

  // If there is no previous entry on a different site, navigate to the New Tab
  // Page.
  controller.LoadURLWithParams(content::NavigationController::LoadURLParams(
      GURL(chrome::kChromeUINewTabURL)));
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(SuspiciousSiteControllerDesktop);

SuspiciousSiteControllerDesktop::SuspiciousSiteControllerDesktop(
    content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<SuspiciousSiteControllerDesktop>(
          *web_contents) {}

SuspiciousSiteControllerDesktop::~SuspiciousSiteControllerDesktop() {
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
          base::PassKey<SuspiciousSiteControllerDesktop>(),
          current_suspicious_url_, navigation_id_, web_contents(),
          /*from_pending_only=*/true,
          SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
    }
  }
}

// static
void SuspiciousSiteControllerDesktop::ShowForWebContents(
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
    if (existing->navigation_id_.has_value() &&
        resource.navigation_id == existing->navigation_id_ &&
        (existing->has_shown_ || existing->navigation_committed_) &&
        !existing->GetWarningSiteHost().empty() && resource.url.is_valid() &&
        resource.url.has_host() &&
        existing->GetWarningSiteHost() == resource.url.host()) {
      return;
    }
    if (base::FeatureList::IsEnabled(
            kSuspiciousSiteWarningPersistOnNonHttpNavigation) &&
        (existing->has_shown_ || existing->navigation_committed_) &&
        resource.navigation_id.has_value() &&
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
  controller->is_suspended_ = true;

  if (tracker && !controller->async_check_observation_.IsObserving()) {
    controller->async_check_observation_.Observe(tracker);
  }

  controller->MaybeShowBubble();
}

void SuspiciousSiteControllerDesktop::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }
  if (!navigation_handle->HasCommitted()) {
    if (pending_resource_.has_value() &&
        pending_resource_->navigation_id.has_value() &&
        navigation_handle->GetNavigationId() ==
            pending_resource_->navigation_id.value()) {
      pending_resource_.reset();
    }
    return;
  }
  if (!navigation_handle->IsErrorPage() && pending_resource_.has_value() &&
      pending_resource_->navigation_id.has_value() &&
      navigation_handle->GetNavigationId() ==
          pending_resource_->navigation_id.value()) {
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
        next_controller->DidFinishNavigation(navigation_handle);
      }
      return;
    }
    pending_resource_.reset();
  }

  if ((has_shown_ || navigation_committed_) &&
      !navigation_handle->IsErrorPage() && navigation_id_.has_value() &&
      navigation_handle->GetNavigationId() != navigation_id_.value() &&
      ShouldPersistWarningForDocument(
          *navigation_handle->GetRenderFrameHost())) {
    navigation_committed_ = true;
    web_contents()->DidChangeVisibleSecurityState();
    if (!is_dismissed_ && (is_suspended_ || !has_shown_)) {
      MaybeShowBubble();
    }
    return;
  }

  // If this navigation failed or if a different navigation completed, clean up.
  if (navigation_handle->IsErrorPage() || !navigation_id_.has_value() ||
      navigation_handle->GetNavigationId() != navigation_id_.value()) {
    RecordManualNavigationIfPending(/*trigger_hats=*/true);
    web_contents()->RemoveUserData(UserDataKey());
    return;
  }

  MarkFlaggedNavigationCommitted(*navigation_handle->GetRenderFrameHost());
  MaybeShowBubble();
}

void SuspiciousSiteControllerDesktop::OnVisibilityChanged(
    content::Visibility visibility) {
  if (visibility == content::Visibility::HIDDEN) {
    if (!is_dismissed_) {
      if (!bubble_shown_time_.is_null()) {
        survey_state_.accumulated_visible_time +=
            base::TimeTicks::Now() - bubble_shown_time_;
        bubble_shown_time_ = base::TimeTicks();
      }
      is_suspended_ = true;
    }
  } else if (visibility == content::Visibility::VISIBLE && is_suspended_) {
    MaybeShowBubble();
  }
}

void SuspiciousSiteControllerDesktop::OnAsyncSafeBrowsingCheckCompleted() {
  MaybeShowBubble();
}

void SuspiciousSiteControllerDesktop::
    OnAsyncSafeBrowsingCheckTrackerDestructed() {
  async_check_observation_.Reset();
}

void SuspiciousSiteControllerDesktop::MaybeShowBubble() {
  if (!web_contents() || !navigation_id_.has_value() || is_dismissed_) {
    return;
  }

  // 1. Interstitials take precedence: suppress and clean up if an interstitial
  // is pending/active.
  auto* interstitial_helper =
      security_interstitials::SecurityInterstitialTabHelper::FromWebContents(
          web_contents());
  if (interstitial_helper &&
      interstitial_helper->HasPendingOrActiveInterstitial()) {
    web_contents()->RemoveUserData(UserDataKey());
    return;
  }

  if (has_shown_ && !is_suspended_) {
    return;
  }

  // 2. Defer if background async Safe Browsing checks are still in-flight.
  auto* tracker = AsyncCheckTracker::FromWebContents(web_contents());
  if (tracker && tracker->IsNavigationPending(navigation_id_.value())) {
    is_suspended_ = true;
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
      is_suspended_ = true;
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

  if (!has_shown_ && main_frame && !committed_url.SchemeIsHTTPOrHTTPS() &&
      !committed_url.has_host() &&
      !flagged_document_.AsRenderFrameHostIfValid() &&
      base::FeatureList::IsEnabled(
          kSuspiciousSiteWarningPersistOnNonHttpNavigation)) {
    web_contents()->GetController().GetBackForwardCache().Flush();
  }

  // 6. Defer if web contents is hidden.
  if (web_contents()->GetVisibility() != content::Visibility::VISIBLE) {
    is_suspended_ = true;
    return;
  }

  is_suspended_ = false;
  ShowBubble();
}

void SuspiciousSiteControllerDesktop::ShowBubble() {
  // Stop observing AsyncCheckTracker once the warning is shown so a later
  // completion for another navigation cannot spawn a duplicate bubble.
  async_check_observation_.Reset();
  if (GetShownCallback() && !GetShownCallback()->is_null()) {
    std::move(*GetShownCallback()).Run();
  }

  bubble_shown_time_ = base::TimeTicks::Now();

  SafeBrowsingService* sb_service = g_browser_process->safe_browsing_service();
  if (sb_service && sb_service->ui_manager()) {
    if (!current_suspicious_url_.is_empty()) {
      sb_service->ui_manager()->RemoveAllowlistUrlSetThreatType(
          base::PassKey<SuspiciousSiteControllerDesktop>(),
          current_suspicious_url_, navigation_id_, web_contents(),
          /*from_pending_only=*/true,
          SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
    }
  }

  CaptureOriginalReferrer();
  CHECK(resource_.has_value() && resource_->url.is_valid());
  current_suspicious_url_ = resource_->url;

  FetchRepeatVisitCount();

  if (sb_service && sb_service->ui_manager()) {
    sb_service->ui_manager()->AddToAllowlistUrlSet(
        current_suspicious_url_, navigation_id_, web_contents(),
        /*is_pending=*/true,
        SBThreatType::SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE);
  }

  if (!has_shown_) {
    security_interstitials::UnsafeResource report_resource = resource_.value();
    if (report_resource.navigation_url.is_empty()) {
      auto* tracker = AsyncCheckTracker::FromWebContents(web_contents());
      const bool is_superseded =
          tracker && navigation_id_.has_value() &&
          tracker->IsNavigationSuperseded(navigation_id_.value());
      content::NavigationEntry* entry =
          is_superseded
              ? nullptr
              : web_contents()->GetController().GetLastCommittedEntry();
      report_resource.navigation_url =
          (entry && entry->GetURL().SchemeIsHTTPOrHTTPS())
              ? entry->GetURL()
              : report_resource.url;
    }
    if (report_resource.referrer_url.is_empty() &&
        current_referrer_url_.has_value()) {
      report_resource.referrer_url = *current_referrer_url_;
    }
    sb_service->ui_manager()->CreateAndSendClientSafeBrowsingWarningShownReport(
        report_resource);
    LogUserInteraction(UserInteraction::kShown);
    has_shown_ = true;
  }

  ShowSuspiciousSiteBubble(web_contents());
}

bool SuspiciousSiteControllerDesktop::HasFlaggedNavigationCommitted() const {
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

void SuspiciousSiteControllerDesktop::MarkFlaggedNavigationCommitted(
    content::RenderFrameHost& committed_rfh) {
  navigation_committed_ = true;
  if (!committed_rfh.IsErrorDocument()) {
    const GURL& url = committed_rfh.GetLastCommittedURL();
    const std::string_view warning_host = GetWarningSiteHost();
    if (url.is_valid() && url.SchemeIsHTTPOrHTTPS() && url.has_host() &&
        !warning_host.empty() && url.host() == warning_host) {
      flagged_document_ = committed_rfh.GetWeakDocumentPtr();
    }
  }
  CaptureOriginalReferrer();
}

void SuspiciousSiteControllerDesktop::CaptureOriginalReferrer() {
  if (!web_contents() || current_referrer_url_.has_value()) {
    return;
  }
  auto* tracker = AsyncCheckTracker::FromWebContents(web_contents());
  const bool is_superseded =
      tracker && navigation_id_.has_value() &&
      tracker->IsNavigationSuperseded(navigation_id_.value());
  content::NavigationEntry* entry =
      is_superseded ? nullptr
                    : web_contents()->GetController().GetLastCommittedEntry();
  if (entry && entry->GetURL().SchemeIsHTTPOrHTTPS()) {
    current_referrer_url_ = entry->GetReferrer().url;
  } else {
    current_referrer_url_ = GURL();
  }
}

bool SuspiciousSiteControllerDesktop::ShouldPersistWarningForPage(
    content::Page& page) const {
  return (has_shown_ || navigation_committed_) &&
         ShouldPersistWarningForDocument(page.GetMainDocument());
}

std::string_view SuspiciousSiteControllerDesktop::GetWarningSiteHost() const {
  if (resource_.has_value() && resource_->url.is_valid() &&
      resource_->url.has_host()) {
    return resource_->url.host();
  }
  return std::string_view();
}

bool SuspiciousSiteControllerDesktop::ShouldPersistWarningForDocument(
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
  if (web_contents() &&
      &render_frame_host == web_contents()->GetPrimaryMainFrame()) {
    if (content::NavigationEntry* entry =
            web_contents()->GetController().GetLastCommittedEntry();
        entry && (entry->IsViewSourceMode() ||
                  entry->GetURL().SchemeIs(content::kViewSourceScheme))) {
      return false;
    }
  }
  const GURL& url = render_frame_host.GetLastCommittedURL();
  if (!url.is_valid() || url.SchemeIsHTTPOrHTTPS() || url.has_host() ||
      url.SchemeIs(content::kViewSourceScheme)) {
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

void SuspiciousSiteControllerDesktop::RecordManualNavigationIfPending(
    bool trigger_hats) {
  if (has_shown_ && !is_dismissed_ && !is_suspended_ &&
      warning_outcome_ == WarningOutcome::kUnknown) {
    warning_outcome_ = WarningOutcome::kAdhered;
    LogUserInteraction(UserInteraction::kManualNavigation);
    if (trigger_hats) {
      MaybeTriggerHatsSurvey(UserChoice::kManualNavigation);
    }
  }
}

void SuspiciousSiteControllerDesktop::OnBackToSafetyClicked() {
  has_shown_ = true;
  warning_outcome_ = WarningOutcome::kAdhered;
  LogUserInteraction(UserInteraction::kBackToSafetyButton);

  MaybeTriggerHatsSurvey(UserChoice::kBackToSafety);

  content::WebContents* contents = web_contents();
  CHECK(contents);
  auto& controller = contents->GetController();
  if (!base::FeatureList::IsEnabled(
          kSuspiciousSiteWarningPersistOnNonHttpNavigation)) {
    if (controller.CanGoBack()) {
      controller.GoBack();
    } else {
      controller.LoadURLWithParams(content::NavigationController::LoadURLParams(
          GURL(chrome::kChromeUINewTabURL)));
    }
    contents->RemoveUserData(UserDataKey());
    return;
  }
  const std::string_view warning_host = GetWarningSiteHost();
  bool navigated_back = false;
  if (const std::optional<int> back_index = controller.GetIndexForGoBack();
      back_index.has_value()) {
    const int start_index =
        std::min(*back_index, controller.GetLastCommittedEntryIndex() - 1);
    for (int i = start_index; i >= 0; --i) {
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
      const bool is_persisted_non_http_entry = ShouldSkipNonHttpHistoryEntry(
          entry_url, [warning_host](const url::Origin& entry_origin) {
            return !warning_host.empty() && entry_origin.host() == warning_host;
          });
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

  contents->RemoveUserData(UserDataKey());
}

void SuspiciousSiteControllerDesktop::OnMarkAsSafeClicked() {
  has_shown_ = true;
  warning_outcome_ = WarningOutcome::kBypassed;
  LogUserInteraction(UserInteraction::kMarkAsSafe);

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

  web_contents()->RemoveUserData(UserDataKey());
}

void SuspiciousSiteControllerDesktop::OnLearnMoreClicked() {
  if (!survey_state_.learn_more_clicked) {
    survey_state_.learn_more_clicked = true;
    LogUserInteraction(UserInteraction::kLearnMore);
  }

  if (web_contents()) {
    web_contents()->OpenURL(
        content::OpenURLParams::CreateBrowserInitiated(
            GURL(chrome::kSafeBrowsingHelpCenterURL),
            ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            ui::PAGE_TRANSITION_LINK),
        /*navigation_handle_callback=*/{});
  }
}

void SuspiciousSiteControllerDesktop::OnBubbleDismissed() {
  is_dismissed_ = true;
  is_suspended_ = false;
  warning_outcome_ = WarningOutcome::kBypassed;
  LogUserInteraction(UserInteraction::kDismissed);
  MaybeTriggerHatsSurvey(UserChoice::kDismiss);
  bubble_shown_time_ = base::TimeTicks();
}

void SuspiciousSiteControllerDesktop::OnBubbleDestroyed() {
  LogUserInteraction(UserInteraction::kDestroyed);

  if (GetDestroyedCallback() && !GetDestroyedCallback()->is_null()) {
    std::move(*GetDestroyedCallback()).Run();
  }
}

void SuspiciousSiteControllerDesktop::FetchRepeatVisitCount() {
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
        base::BindOnce(&SuspiciousSiteControllerDesktop::OnGetVisibleVisitCount,
                       weak_ptr_factory_.GetWeakPtr()),
        &history_task_tracker_);
  }
}

void SuspiciousSiteControllerDesktop::OnGetVisibleVisitCount(
    history::VisibleVisitCountToHostResult result) {
  if (result.success && result.count > 1) {
    survey_state_.repeat_visit = true;
  }
}

void SuspiciousSiteControllerDesktop::MaybeTriggerHatsSurvey(
    UserChoice user_choice) {
  if (survey_state_.has_triggered_survey) {
    return;
  }
  if (!base::FeatureList::IsEnabled(
          safe_browsing::kSuspiciousSiteWarningSurvey)) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  HatsService* hats_service =
      HatsServiceFactory::GetForProfile(profile, /*create_if_necessary=*/true);
  if (!hats_service) {
    return;
  }

  base::TimeDelta total_visible_time = survey_state_.accumulated_visible_time;
  if (!bubble_shown_time_.is_null()) {
    total_visible_time += base::TimeTicks::Now() - bubble_shown_time_;
  }
  std::string visible_time_str =
      base::StringPrintf("%.2f", total_visible_time.InSecondsF());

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
      {"Referrer origin", referrer_origin}};

  std::string trigger_id =
      warning_outcome_ == WarningOutcome::kBypassed
          ? safe_browsing::kSuspiciousSiteWarningSurveyProceedTriggerId.Get()
          : safe_browsing::kSuspiciousSiteWarningSurveyHeedTriggerId.Get();

  survey_state_.has_triggered_survey = true;
  hats_service->LaunchSurveyForWebContents(
      kHatsSurveyTriggerSuspiciousSiteWarning, web_contents(), bits_data,
      string_data, /*success_callback=*/base::DoNothing(),
      /*failure_callback=*/base::DoNothing(),
      trigger_id.empty() ? std::nullopt : std::make_optional(trigger_id));
}

// static
void SuspiciousSiteControllerDesktop::
    SetBubbleShownCallbackForTesting(  // IN-TEST
        base::OnceClosure callback) {
  *GetShownCallback() = std::move(callback);
}

// static
void SuspiciousSiteControllerDesktop::
    SetBubbleDestroyedCallbackForTesting(  // IN-TEST
        base::OnceClosure callback) {
  *GetDestroyedCallback() = std::move(callback);
}

}  // namespace safe_browsing
