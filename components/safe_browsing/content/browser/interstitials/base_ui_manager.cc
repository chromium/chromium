// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/content/browser/interstitials/base_ui_manager.h"

#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/icubridge/default_icu_locale.h"
#include "base/i18n/rtl.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "components/safe_browsing/content/browser/interstitials/base_blocking_page.h"
#include "components/safe_browsing/content/browser/interstitials/content_unsafe_resource_util.h"
#include "components/safe_browsing/content/browser/url_checker/async_check_tracker.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/scheme_logger.h"
#include "components/security_interstitials/content/security_interstitial_page.h"
#include "components/security_interstitials/content/security_interstitial_tab_helper.h"
#include "components/security_interstitials/core/unsafe_resource.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/common/url_constants.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"

using content::BrowserThread;
using content::NavigationEntry;
using content::WebContents;
using safe_browsing::ClientSafeBrowsingReportRequest;
using safe_browsing::SBThreatType;

namespace {

using safe_browsing::ThreatSeverity;

// Returns the key that should be used in a AllowlistUrlSet.
std::string GetAllowlistEntryKey(const GURL& url) {
  // Embedders (such as Android WebView) can pass empty or uninitialized
  // GURLs before a navigation commits. Guard against them here to prevent
  // crashes during allowlist key generation.
  if (!url.is_valid()) {
    return std::string();
  }
  // The allowlist needs to store 'view-source' URLs and regular URLs separately
  // because the rules for displaying 'view-source' might be different from
  // regular domains. For example, an admin might want to disallow viewing the
  // source of a site, but allow navigating to the site itself.
  if (url.SchemeIs(content::kViewSourceScheme)) {
    return url.spec();
  }
  if (url.HostIsIPAddress()) {
    return url.GetHost();
  } else {
    std::string canon_host;
    safe_browsing::SBProtocolManagerUtil::CanonicalizeUrl(url, &canon_host,
                                                          nullptr, nullptr);
    return canon_host;
  }
}

// A AllowlistUrlSet holds the set of URL entries that have been allowlisted
// for a specific WebContents, along with pending entries that are still
// undecided. Each entry is associated with the first SBThreatType that was seen
// for that entry. The entries in this set should be from the actual URL that
// was flagged by Safe Browsing, not the final URL in the redirect chain.
class AllowlistUrlSet : public content::WebContentsUserData<AllowlistUrlSet> {
 public:
  ~AllowlistUrlSet() override = default;
  AllowlistUrlSet(const AllowlistUrlSet&) = delete;
  AllowlistUrlSet& operator=(const AllowlistUrlSet&) = delete;

  bool ContainsEntry(const std::string& canonicalized_entry,
                     SBThreatType* threat_type) {
    if (canonicalized_entry.empty()) {
      return false;
    }
    auto found = allowlisted_entries_.find(canonicalized_entry);
    if (found == allowlisted_entries_.end()) {
      return false;
    }
    if (threat_type) {
      *threat_type = found->second;
    }
    return true;
  }
  bool Contains(const GURL& url, SBThreatType* threat_type) {
    std::string canonicalized_entry = GetAllowlistEntryKey(url);
    return ContainsEntry(canonicalized_entry, threat_type);
  }
  // Removes the pending entry associated with `navigation_id` (if specified and
  // tracked) or the most recent pending entry for `url` (when `navigation_id`
  // is not specified), provided its stored threat type matches `threat_type`
  // when specified.
  void RemovePending(const GURL& url,
                     const std::optional<int64_t> navigation_id,
                     std::optional<SBThreatType> threat_type) {
    if (navigation_id.has_value()) {
      for (auto it = pending_entries_.begin(); it != pending_entries_.end();
           ++it) {
        if (it->navigation_id == navigation_id) {
          if (!threat_type.has_value() ||
              it->threat_type == threat_type.value()) {
            pending_entries_.erase(it);
          }
          return;
        }
      }
      return;
    }

    std::string canonicalized_entry = GetAllowlistEntryKey(url);
    if (canonicalized_entry.empty()) {
      return;
    }
    // Prefer removing a matching entry that also has no `navigation_id` so a
    // `std::nullopt` dismissal cannot steal a navigation-tracked entry (which
    // would otherwise leak the `std::nullopt` entry when the navigation later
    // dismisses by `navigation_id`). Fall back to any matching entry so callers
    // like `ChromePasswordProtectionService` can still clear a host to
    // intentionally override showing a dangerous security state.
    std::optional<std::vector<PendingEntry>::reverse_iterator> fallback;
    for (auto it = pending_entries_.rbegin(); it != pending_entries_.rend();
         ++it) {
      if (it->entry == canonicalized_entry &&
          (!threat_type.has_value() ||
           it->threat_type == threat_type.value())) {
        if (!it->navigation_id.has_value()) {
          pending_entries_.erase(std::next(it).base());
          return;
        }
        if (!fallback.has_value()) {
          fallback = it;
        }
      }
    }
    if (fallback.has_value()) {
      pending_entries_.erase(std::next(fallback.value()).base());
    }
  }
  void Remove(const GURL& url) {
    std::string canonicalized_entry = GetAllowlistEntryKey(url);
    if (canonicalized_entry.empty()) {
      return;
    }
    allowlisted_entries_.erase(canonicalized_entry);
  }
  void Insert(const GURL& url,
              const std::optional<int64_t> navigation_id,
              SBThreatType threat_type) {
    std::string canonicalized_entry = GetAllowlistEntryKey(url);
    if (canonicalized_entry.empty()) {
      return;
    }
    if (!ContainsEntry(canonicalized_entry, nullptr)) {
      allowlisted_entries_[canonicalized_entry] = threat_type;
    }
    RemoveAllPending(canonicalized_entry, navigation_id);
  }
  bool ContainsPending(const GURL& url, SBThreatType* threat_type) {
    std::string canonicalized_entry = GetAllowlistEntryKey(url);
    if (canonicalized_entry.empty()) {
      return false;
    }
    for (const PendingEntry& pending : std::views::reverse(pending_entries_)) {
      if (pending.entry == canonicalized_entry) {
        if (threat_type) {
          *threat_type = pending.threat_type;
        }
        return true;
      }
    }
    return false;
  }
  void InsertPending(const GURL& url,
                     const std::optional<int64_t> navigation_id,
                     SBThreatType threat_type) {
    std::string canonicalized_entry = GetAllowlistEntryKey(url);
    if (canonicalized_entry.empty()) {
      return;
    }
    if (navigation_id.has_value()) {
      for (const PendingEntry& pending : pending_entries_) {
        if (pending.navigation_id == navigation_id) {
          // Do not add a pending entry for the same navigation ID more than
          // once. Otherwise, the security indicator may not be cleared properly
          // when navigating away.
          return;
        }
      }
    }
    pending_entries_.push_back(
        {std::move(canonicalized_entry), navigation_id, threat_type});
  }

 private:
  friend class content::WebContentsUserData<AllowlistUrlSet>;
  WEB_CONTENTS_USER_DATA_KEY_DECL();

  struct PendingEntry {
    // Non-empty key determined by `GetAllowlistEntryKey()`.
    std::string entry;
    // Navigation ID associated with this pending warning, or `std::nullopt` for
    // non-navigation warnings (e.g. password protection).
    std::optional<int64_t> navigation_id;
    // Threat type that triggered the pending warning.
    SBThreatType threat_type;
  };

  explicit AllowlistUrlSet(content::WebContents* web_contents)
      : content::WebContentsUserData<AllowlistUrlSet>(*web_contents) {}

  // Removes all entries in `pending_entries_` matching `canonicalized_entry` or
  // `navigation_id` (if specified). Used when adding a site to
  // `allowlisted_entries_`.
  void RemoveAllPending(const std::string& canonicalized_entry,
                        const std::optional<int64_t> navigation_id) {
    std::erase_if(pending_entries_, [&](const PendingEntry& pending) {
      return pending.entry == canonicalized_entry ||
             (navigation_id.has_value() &&
              pending.navigation_id == navigation_id);
    });
  }

  // Entries of URLs that have been allowlisted (i.e. bypassed by the user).
  // The key is determined by `GetAllowlistEntryKey(const GURL& url)`.
  std::map<std::string, SBThreatType> allowlisted_entries_;
  // Entries of URLs that are pending to be allowlisted (i.e. actively showing
  // warnings). Stored as a vector since a `WebContents` typically has at most a
  // couple of pending entries at a time; each pending warning is tracked
  // separately so reloading an interstitial or concurrent redirect checks can
  // clean up the exact entry that was added.
  std::vector<PendingEntry> pending_entries_;
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(AllowlistUrlSet);

// Returns the corresponding ThreatSeverity to a SBThreatType.
// v4: Keep the same as sb_local_database_manager GetThreatSeverity().
// v5: Keep the severity values in sync with GetThreatSeverity() in
// v5_search_hashes_util.cc.
// TODO(crbug.com/372395685): deprecate v4 part of this comment.
// LINT.IfChange(ThreatTypeSeverity)
ThreatSeverity GetThreatSeverity(safe_browsing::SBThreatType threat_type) {
  using enum SBThreatType;
  switch (threat_type) {
    case SB_THREAT_TYPE_URL_MALWARE:
    case SB_THREAT_TYPE_URL_BINARY_MALWARE:
    case SB_THREAT_TYPE_URL_PHISHING:
    case SB_THREAT_TYPE_MANAGED_POLICY_BLOCK:
    case SB_THREAT_TYPE_MANAGED_POLICY_WARN:
      return 0;
    case SB_THREAT_TYPE_URL_UNWANTED:
      return 1;
    case SB_THREAT_TYPE_API_ABUSE:
    case SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING:
    case SB_THREAT_TYPE_SUBRESOURCE_FILTER:
    case SB_THREAT_TYPE_SIGNED_IN_SYNC_PASSWORD_REUSE:
    case SB_THREAT_TYPE_ENTERPRISE_PASSWORD_REUSE:
    case SB_THREAT_TYPE_SAVED_PASSWORD_REUSE:
    case SB_THREAT_TYPE_SIGNED_IN_NON_SYNC_PASSWORD_REUSE:
      return 2;
    case SB_THREAT_TYPE_CSD_ALLOWLIST:
    case SB_THREAT_TYPE_HIGH_CONFIDENCE_ALLOWLIST:
      return 3;
    case SB_THREAT_TYPE_SUSPICIOUS_SITE:
    case SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE:
      return 7;
    case SB_THREAT_TYPE_BILLING:
      return 15;
    case SB_THREAT_TYPE_UNUSED:
    case SB_THREAT_TYPE_SAFE:
      return std::numeric_limits<ThreatSeverity>::max();
    case SB_THREAT_TYPE_EXTENSION:
    case DEPRECATED_SB_THREAT_TYPE_URL_CLIENT_SIDE_MALWARE:
    case DEPRECATED_SB_THREAT_TYPE_URL_PASSWORD_PROTECTION_PHISHING:
    case DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_REDIRECT:
    case DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_POPUP:
    case SB_THREAT_TYPE_AD_SAMPLE:
    case SB_THREAT_TYPE_APK_DOWNLOAD:
    case SB_THREAT_TYPE_CSD_DOWNLOAD_ALLOWLIST:
      NOTREACHED();
  }
}
// LINT.ThenChange(//components/safe_browsing/core/browser/db/v5_search_hashes_util.cc:ThreatTypeSeverity)

// Whether the warning triggered by this threat type can be bypassed.
bool IsWarningBypassable(safe_browsing::SBThreatType threat_type) {
  using enum SBThreatType;
  switch (threat_type) {
    case SB_THREAT_TYPE_MANAGED_POLICY_BLOCK:
      return false;
    case SB_THREAT_TYPE_URL_MALWARE:
    case SB_THREAT_TYPE_URL_BINARY_MALWARE:
    case SB_THREAT_TYPE_URL_PHISHING:
    case SB_THREAT_TYPE_MANAGED_POLICY_WARN:
    case SB_THREAT_TYPE_URL_UNWANTED:
    case SB_THREAT_TYPE_API_ABUSE:
    case SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING:
    case SB_THREAT_TYPE_SUBRESOURCE_FILTER:
    case SB_THREAT_TYPE_SIGNED_IN_SYNC_PASSWORD_REUSE:
    case SB_THREAT_TYPE_ENTERPRISE_PASSWORD_REUSE:
    case SB_THREAT_TYPE_SAVED_PASSWORD_REUSE:
    case SB_THREAT_TYPE_SIGNED_IN_NON_SYNC_PASSWORD_REUSE:
    case SB_THREAT_TYPE_CSD_ALLOWLIST:
    case SB_THREAT_TYPE_HIGH_CONFIDENCE_ALLOWLIST:
    case SB_THREAT_TYPE_SUSPICIOUS_SITE:
    case SB_THREAT_TYPE_BILLING:
    case SB_THREAT_TYPE_UNUSED:
    case SB_THREAT_TYPE_SAFE:
      return true;
    case SB_THREAT_TYPE_EXTENSION:
    case DEPRECATED_SB_THREAT_TYPE_URL_CLIENT_SIDE_MALWARE:
    case DEPRECATED_SB_THREAT_TYPE_URL_PASSWORD_PROTECTION_PHISHING:
    case DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_REDIRECT:
    case DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_POPUP:
    case SB_THREAT_TYPE_AD_SAMPLE:
    case SB_THREAT_TYPE_APK_DOWNLOAD:
    case SB_THREAT_TYPE_CSD_DOWNLOAD_ALLOWLIST:
    case SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE:
      NOTREACHED();
  }
}

}  // namespace

namespace safe_browsing {

BaseUIManager::BaseUIManager() = default;

BaseUIManager::~BaseUIManager() = default;

bool BaseUIManager::IsAllowlisted(
    const GURL& url,
    const security_interstitials::UnsafeResourceLocator& rfh_locator,
    const std::optional<int64_t>& navigation_id,
    safe_browsing::SBThreatType threat_type,
    safe_browsing::ThreatSource threat_source) {
  // If the warning is not bypassable, it won't be allowlisted.
  if (!IsWarningBypassable(threat_type)) {
    return false;
  }

  NavigationEntry* entry = unsafe_resource_util::GetNavigationEntryForLocator(
      rfh_locator, navigation_id, threat_type, threat_source);

  content::WebContents* web_contents =
      unsafe_resource_util::GetWebContentsForLocator(rfh_locator);
  // |web_contents| can be null after RenderFrameHost is destroyed.
  if (!web_contents) {
    return false;
  }

  SBThreatType unused_threat_type;
  return IsUrlAllowlistedOrPendingForWebContents(url, entry, web_contents, true,
                                                 &unused_threat_type);
}

// Check if the user has already seen and/or ignored a SB warning for this
// WebContents and top-level domain.
bool BaseUIManager::IsUrlAllowlistedOrPendingForWebContents(
    const GURL& url,
    NavigationEntry* entry,
    WebContents* web_contents,
    bool allowlist_only,
    SBThreatType* threat_type) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  AllowlistUrlSet* site_list = AllowlistUrlSet::FromWebContents(web_contents);
  if (!site_list) {
    return false;
  }

  // To cover the case of redirect urls, we set the threat type to the most
  // severe one in the current navigation chain.
  bool any_allowlisted = false;
  ThreatSeverity min_severity = std::numeric_limits<ThreatSeverity>::max();

  auto proposed_allowed_urls = entry && !entry->GetRedirectChain().empty()
                                   ? entry->GetRedirectChain()
                                   : std::vector<GURL>{url};
  // The redirect chain from the navigation entry doesn't include the
  // view-source: prefix, but in a case of ViewSourceNavigationThrottle the
  // allowlist check needs to consider the full view-source:URL. Url argument
  // comes from an UnsafeResource that contains url with view-source prefix
  if (url.SchemeIs(content::kViewSourceScheme)) {
    proposed_allowed_urls.push_back(url);
  }

  for (const auto& redirect : proposed_allowed_urls) {
    if (redirect.is_empty()) {
      continue;
    }

    SBThreatType url_threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
    bool allowlisted = site_list->Contains(redirect, &url_threat_type);
    // We only check if the url is in the non-pending allowlist if
    // allowlist_only is true.
    if (!allowlist_only) {
      allowlisted |= site_list->ContainsPending(redirect, &url_threat_type);
    }
    if (allowlisted) {
      any_allowlisted = true;
      ThreatSeverity severity =
          url_threat_type == SBThreatType::SB_THREAT_TYPE_SAFE
              ? std::numeric_limits<ThreatSeverity>::max()
              : GetThreatSeverity(url_threat_type);
      if (severity > min_severity) {
        continue;
      }
      min_severity = severity;
      *threat_type = std::move(url_threat_type);
    }
  }
  return any_allowlisted;
}

void BaseUIManager::OnBlockingPageDone(
    const std::vector<UnsafeResource>& resources,
    bool proceed,
    WebContents* web_contents,
    const GURL& main_frame_url,
    bool showed_interstitial) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  for (const auto& resource : resources) {
    resource.DispatchCallback(FROM_HERE, proceed, showed_interstitial,
                              false /* has_post_commit_interstitial_skipped */);

    if (proceed) {
      AddToAllowlistUrlSet(main_frame_url, resource.navigation_id, web_contents,
                           false /* Pending -> permanent */,
                           resource.threat_type);
      if (web_contents && GetAllowlistEntryKey(resource.url) !=
                              GetAllowlistEntryKey(main_frame_url)) {
        RemoveAllowlistUrlSet(resource.url, resource.navigation_id,
                              web_contents, /*from_pending_only=*/true);
      }
    } else if (web_contents) {
      // |web_contents| doesn't exist if the tab has been closed.
      RemoveAllowlistUrlSet(resource.url, resource.navigation_id, web_contents,
                            /*from_pending_only=*/true);
      if (GetAllowlistEntryKey(resource.url) !=
          GetAllowlistEntryKey(main_frame_url)) {
        RemoveAllowlistUrlSet(main_frame_url, resource.navigation_id,
                              web_contents, /*from_pending_only=*/true);
      }
    }
  }
}

void BaseUIManager::DisplayBlockingPage(const UnsafeResource& resource) {
  using enum SBThreatType;
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  // The tab might have been closed. If it was closed, just act as if "Don't
  // Proceed" had been chosen.
  content::WebContents* web_contents =
      unsafe_resource_util::GetWebContentsForResource(resource);
  if (!web_contents) {
    OnBlockingPageDone(std::vector<UnsafeResource>{resource},
                       false /* proceed */, web_contents, resource.url,
                       false /* showed_interstitial */);
    return;
  }

  // Check if the user has already ignored a SB warning for the same WebContents
  // and top-level domain.
  if (IsAllowlisted(resource.url, resource.rfh_locator, resource.navigation_id,
                    resource.threat_type, resource.threat_source)) {
    resource.DispatchCallback(FROM_HERE, true /* proceed */,
                              false /* showed_interstitial */,
                              false /* has_post_commit_interstitial_skipped */);
    return;
  }

  // We don't want to send reports for the same navigation_id. Without this
  // check, duplicate reports can happen for sync and async checks that both
  // call into DisplayBlockingPage. This can happen if:
  // 1. Both checks finish at around the same time and post a task to display a
  //    blocking page at the same time, or
  // 2. The async check finishes between WillProcessResponse and
  //    DidFinishNavigation.
  bool already_reported =
      resource.navigation_id.has_value() &&
      report_sent_navigation_ids_.contains(resource.navigation_id.value());
  if (resource.threat_type != SB_THREAT_TYPE_SAFE &&
      resource.threat_type != SB_THREAT_TYPE_MANAGED_POLICY_BLOCK &&
      resource.threat_type != SB_THREAT_TYPE_MANAGED_POLICY_WARN &&
      !already_reported) {
    if (base::FeatureList::IsEnabled(
            safe_browsing::kCreateWarningShownClientSafeBrowsingReports)) {
      CreateAndSendClientSafeBrowsingWarningShownReport(resource);
    }
    if (resource.navigation_id.has_value()) {
      report_sent_navigation_ids_.insert(resource.navigation_id.value());
    }
  }

  AddToAllowlistUrlSet(resource.url, resource.navigation_id, web_contents,
                       true /* A decision is now pending */,
                       resource.threat_type);

  GURL unsafe_url = resource.url;

  // If the top-level navigation is still pending, we just mark the resource
  // unsafe and cancel the load from here, the actual interstitial will be shown
  // from the SafeBrowsingNavigationThrottle when the navigation fails.
  //
  // In other cases, the error interstitial is manually loaded here, after the
  // load is canceled:
  // - Async check: If the check is not able to complete before
  //   DidFinishNavigation, it won't hit the throttle.
  // - Client side detection phishing warning: CSD check starts after the
  //   navigation has completed, so the throttle cannot be used.
  const bool load_post_commit_error_page =
      !AsyncCheckTracker::IsMainPageResourceLoadPending(resource);
  if (!load_post_commit_error_page) {
    AddUnsafeResource(unsafe_url, resource);
  }

  // `showed_interstitial` is only set to true if the top-document navigation
  // has not yet committed. For other cases, the cancellation doesn't correspond
  // to the navigation that triggers the error page (the call to
  // LoadPostCommitErrorPage creates another navigation).
  resource.DispatchCallback(
      FROM_HERE, false /* proceed */,
      !load_post_commit_error_page /* showed_interstitial */,
      !load_post_commit_error_page /* has_post_commit_interstitial_skipped */);

  if (load_post_commit_error_page) {
    DCHECK(!IsAllowlisted(resource.url, resource.rfh_locator,
                          resource.navigation_id, resource.threat_type,
                          resource.threat_source));

    security_interstitials::SecurityInterstitialTabHelper* helper =
        security_interstitials::SecurityInterstitialTabHelper::FromWebContents(
            web_contents);
    if (helper && helper->HasPendingOrActiveInterstitial()) {
      // If a blocking page exists for the current navigation or an interstitial
      // is being displayed, do not create a new error page. This is to ensure
      // at most one blocking page is created for one single page so that the
      // SHOW bucket in the histogram does not log more than once. See
      // https://crbug.com/1195411 for details.
      return;
    }

    // In some cases the interstitial must be loaded here since there will be
    // no navigation to intercept in the throttle.
    std::unique_ptr<security_interstitials::SecurityInterstitialPage>
        blocking_page = base::WrapUnique(CreateBlockingPage(
            web_contents, unsafe_url, resource,
            /*forward_extension_event=*/true,
            AsyncCheckTracker::GetBlockedPageCommittedTimestamp(resource)));
    base::WeakPtr<content::NavigationHandle> error_page_navigation_handle =
        web_contents->GetController().LoadPostCommitErrorPage(
            web_contents->GetPrimaryMainFrame(), unsafe_url,
            blocking_page->GetHTMLContents());
    if (error_page_navigation_handle) {
      blocking_page->CreatedPostCommitErrorPageNavigation(
          error_page_navigation_handle.get());
      security_interstitials::SecurityInterstitialTabHelper::
          AssociateBlockingPage(error_page_navigation_handle.get(),
                                std::move(blocking_page));
    }
  }
}

void BaseUIManager::EnsureAllowlistCreated(WebContents* web_contents) {
  AllowlistUrlSet::CreateForWebContents(web_contents);
}

void BaseUIManager::CreateAndSendClientSafeBrowsingWarningShownReport(
    const UnsafeResource& resource) {}

security_interstitials::SecurityInterstitialPage*
BaseUIManager::CreateBlockingPage(
    content::WebContents* contents,
    const GURL& blocked_url,
    const UnsafeResource& unsafe_resource,
    bool forward_extension_event,
    std::optional<base::TimeTicks> blocked_page_shown_timestamp) {
  // TODO(carlosil): This can be removed once all implementations of SB use
  // committed interstitials. In the meantime, there is no create method for the
  // non-committed implementations, and this code won't be called if committed
  // interstitials are disabled.
  NOTREACHED();
}

// A client safe browsing report is sent after a blocking page for
// malware/phishing or after the warning dialog for download urls, only for
// extended_reporting users who are not in incognito mode.
void BaseUIManager::MaybeSendClientSafeBrowsingWarningShownReport(
    std::unique_ptr<ClientSafeBrowsingReportRequest> report,
    content::WebContents* web_contents) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  return;
}

// If the user had opted-in to send ThreatDetails, this gets called
// when the report is ready.
void BaseUIManager::SendThreatDetails(
    content::BrowserContext* browser_context,
    std::unique_ptr<ClientSafeBrowsingReportRequest> report) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  return;
}

// If HaTS surveys are enabled, then this gets called when the report is ready.
void BaseUIManager::AttachThreatDetailsAndLaunchSurvey(
    content::BrowserContext* browser_context,
    std::unique_ptr<ClientSafeBrowsingReportRequest> report,
    bool is_tab_closed) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  return;
}

// Record this domain in the given WebContents as either allowlisted or
// pending allowlisted (if an interstitial is currently displayed). If an
// existing AllowlistUrlSet does not yet exist, create a new AllowlistUrlSet.
void BaseUIManager::AddToAllowlistUrlSet(
    const GURL& allowlist_url,
    const std::optional<int64_t> navigation_id,
    WebContents* web_contents,
    bool pending,
    SBThreatType threat_type) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  // A WebContents might not exist if the tab has been closed.
  if (!web_contents) {
    return;
  }

  AllowlistUrlSet::CreateForWebContents(web_contents);
  AllowlistUrlSet* site_list = AllowlistUrlSet::FromWebContents(web_contents);

  if (allowlist_url.is_empty()) {
    return;
  }

  if (pending) {
    site_list->InsertPending(allowlist_url, navigation_id, threat_type);
  } else {
    site_list->Insert(allowlist_url, navigation_id, threat_type);
  }

  // Notify security UI that security state has changed.
  web_contents->DidChangeVisibleSecurityState();
}

const std::string BaseUIManager::app_locale() const {
  return std::string(base::i18n::GetDefaultIcuLocale().tag_string());
}

history::HistoryService* BaseUIManager::history_service(
    content::WebContents* web_contents) {
  return nullptr;
}

const GURL BaseUIManager::default_safe_page() const {
  return GURL(url::kAboutBlankURL);
}

void BaseUIManager::AddUnsafeResource(
    GURL url,
    security_interstitials::UnsafeResource resource) {
  unsafe_resources_.push_back(std::make_pair(url, resource));
}

bool BaseUIManager::PopUnsafeResourceForNavigation(
    GURL url,
    int64_t navigation_id,
    security_interstitials::UnsafeResource* resource) {
  for (auto it = unsafe_resources_.begin(); it != unsafe_resources_.end();
       it++) {
    if (it->first == url) {
      bool match_navigation_id =
          it->second.navigation_id.has_value() &&
          it->second.navigation_id.value() == navigation_id;
      base::UmaHistogramBoolean(
          "SafeBrowsing.NavigationIdMatchedInUnsafeResource",
          match_navigation_id);
      if (match_navigation_id) {
        *resource = it->second;
        unsafe_resources_.erase(it);
        return true;
      }
    }
  }
  return false;
}

ThreatSeverity BaseUIManager::GetSeverestThreatForNavigation(
    content::NavigationHandle* handle,
    security_interstitials::UnsafeResource& severest_resource) {
  // Default is safe
  // Smaller numbers are more severe for ThreatSeverity
  ThreatSeverity min_severity = std::numeric_limits<ThreatSeverity>::max();
  if (!handle) {
    return min_severity;
  }

  return GetSeverestThreatForRedirectChain(
      handle->GetRedirectChain(), handle->GetNavigationId(), severest_resource);
}

ThreatSeverity BaseUIManager::GetSeverestThreatForRedirectChain(
    const std::vector<GURL>& redirect_chain,
    int64_t navigation_id,
    security_interstitials::UnsafeResource& severest_resource) {
  // Default is safe
  // Smaller numbers are more severe for ThreatSeverity
  ThreatSeverity min_severity = std::numeric_limits<ThreatSeverity>::max();

  for (auto&& url : redirect_chain) {
    security_interstitials::UnsafeResource resource;
    if (PopUnsafeResourceForNavigation(url, navigation_id, &resource)) {
      ThreatSeverity severity = GetThreatSeverity(resource.threat_type);
      if (severity > min_severity) {
        continue;
      }
      min_severity = severity;
      severest_resource = std::move(resource);
    }
  }
  return min_severity;
}

void BaseUIManager::RemoveAllowlistUrlSet(
    base::PassKey<ChromePasswordProtectionService>,
    const GURL& allowlist_url,
    const std::optional<int64_t> navigation_id,
    WebContents* web_contents,
    bool from_pending_only) {
  RemoveAllowlistUrlSet(allowlist_url, navigation_id, web_contents,
                        from_pending_only);
}

void BaseUIManager::RemoveAllowlistUrlSetThreatType(
    base::PassKey<SuspiciousSiteControllerAndroid,
                  SuspiciousSiteControllerDesktop>,
    const GURL& allowlist_url,
    const std::optional<int64_t> navigation_id,
    WebContents* web_contents,
    bool from_pending_only,
    SBThreatType threat_type) {
  RemoveAllowlistUrlSetThreatType(allowlist_url, navigation_id, web_contents,
                                  from_pending_only, threat_type);
}

void BaseUIManager::RemoveAllowlistUrlSet(
    const GURL& allowlist_url,
    const std::optional<int64_t> navigation_id,
    WebContents* web_contents,
    bool from_pending_only) {
  RemoveAllowlistUrlSetInternal(allowlist_url, navigation_id, web_contents,
                                from_pending_only,
                                /*threat_type=*/std::nullopt);
}

void BaseUIManager::RemoveAllowlistUrlSetThreatType(
    const GURL& allowlist_url,
    const std::optional<int64_t> navigation_id,
    WebContents* web_contents,
    bool from_pending_only,
    SBThreatType threat_type) {
  RemoveAllowlistUrlSetInternal(allowlist_url, navigation_id, web_contents,
                                from_pending_only, threat_type);
}

void BaseUIManager::RemoveAllowlistUrlSetInternal(
    const GURL& allowlist_url,
    const std::optional<int64_t> navigation_id,
    WebContents* web_contents,
    bool from_pending_only,
    std::optional<SBThreatType> threat_type) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  // A WebContents might not exist if the tab has been closed.
  if (!web_contents || allowlist_url.is_empty()) {
    return;
  }

  // Use |web_contents| rather than |resource.web_contents_getter|
  // here. By this point, a "Back" navigation could have already been
  // committed, so the page loading |resource| might be gone and
  // |web_contents_getter| may no longer be valid.
  AllowlistUrlSet* site_list = AllowlistUrlSet::FromWebContents(web_contents);

  // Note that this function does not DCHECK that |allowlist_url|
  // appears in the pending allowlist. In the common case, it's expected
  // that a URL is in the pending allowlist when it is removed, but it's
  // not always the case. For example, if there are several blocking
  // pages queued up for different resources on the same page, and the
  // user goes back to dimiss the first one, the subsequent blocking
  // pages get dismissed as well (as if the user had clicked "Back to
  // safety" on each of them). In this case, the first dismissal will
  // remove the main-frame URL from the pending allowlist, so the
  // main-frame URL will have already been removed when the subsequent
  // blocking pages are dismissed.
  // Only remove the entry if |threat_type| is not specified or if the stored
  // threat type matches |threat_type|. This prevents accidentally removing an
  // entry belonging to a different threat type (e.g., a severe interstitial).
  if (site_list) {
    site_list->RemovePending(allowlist_url, navigation_id, threat_type);
  }

  SBThreatType existing_threat_type = SBThreatType::SB_THREAT_TYPE_SAFE;
  if (!from_pending_only && site_list &&
      site_list->Contains(allowlist_url, &existing_threat_type) &&
      (!threat_type.has_value() ||
       existing_threat_type == threat_type.value())) {
    site_list->Remove(allowlist_url);
  }

  // Notify security UI that security state has changed.
  web_contents->DidChangeVisibleSecurityState();
}

}  // namespace safe_browsing
