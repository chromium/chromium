// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/security_state/ios/security_state_utils.h"

#include <memory>
#include <optional>

#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#include "components/security_state/core/security_state.h"
#include "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#include "ios/web/public/security/security_style.h"
#include "ios/web/public/security/ssl_status.h"
#import "ios/web/public/web_state.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace security_state {

namespace {

// Returns the URL to evaluate for security state on `item`. Falls back to the
// virtual URL when the actual URL is empty or file-backed, and uses the actual
// URL otherwise so rewritten items (e.g. `view-source:`) evaluate the loaded
// URL.
const GURL& GetSecurityUrlForItem(const web::NavigationItem& item) {
  const GURL& url = item.GetURL();
  return (url.is_empty() || url.SchemeIsFile()) ? item.GetVirtualURL() : url;
}

MaliciousContentStatus GetMaliciousContentStatusForItem(
    const web::WebState* web_state,
    const web::NavigationItem* item) {
  using enum safe_browsing::SBThreatType;

  // There is no known malicious content if there is no allow list or no item.
  const SafeBrowsingUrlAllowList* allow_list =
      SafeBrowsingUrlAllowList::FromWebState(web_state);
  if (!allow_list || !item) {
    return security_state::MALICIOUS_CONTENT_STATUS_NONE;
  }

  // There is no malicious content if there is no allowed unsafe resource and no
  // pending decision.
  const GURL& url = GetSecurityUrlForItem(*item);
  safe_browsing::SBThreatTypeSet threats;
  bool is_unsafe_resource_allowed_or_pending =
      allow_list->AreUnsafeNavigationsAllowed(url, &threats) ||
      allow_list->IsUnsafeNavigationDecisionPending(url, &threats);
  if (!is_unsafe_resource_allowed_or_pending) {
    return security_state::MALICIOUS_CONTENT_STATUS_NONE;
  }

  // Return the appropriate MaliciousContentStatus from the allowed or pending
  // threat type.
  DCHECK(!threats.empty());
  switch (*threats.begin()) {
    case SB_THREAT_TYPE_UNUSED:
    case SB_THREAT_TYPE_SAFE:
    case SB_THREAT_TYPE_URL_PHISHING:
    case SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING:
      return security_state::MALICIOUS_CONTENT_STATUS_SOCIAL_ENGINEERING;
    case SB_THREAT_TYPE_URL_MALWARE:
      return security_state::MALICIOUS_CONTENT_STATUS_MALWARE;
    case SB_THREAT_TYPE_URL_UNWANTED:
      return security_state::MALICIOUS_CONTENT_STATUS_UNWANTED_SOFTWARE;
    case SB_THREAT_TYPE_SAVED_PASSWORD_REUSE:
    case SB_THREAT_TYPE_SIGNED_IN_SYNC_PASSWORD_REUSE:
    case SB_THREAT_TYPE_SIGNED_IN_NON_SYNC_PASSWORD_REUSE:
    case SB_THREAT_TYPE_ENTERPRISE_PASSWORD_REUSE:
    case SB_THREAT_TYPE_BILLING:
      return security_state::MALICIOUS_CONTENT_STATUS_BILLING;
    case SB_THREAT_TYPE_MANAGED_POLICY_WARN:
      return security_state::MALICIOUS_CONTENT_STATUS_MANAGED_POLICY_WARN;
    case SB_THREAT_TYPE_MANAGED_POLICY_BLOCK:
      return security_state::MALICIOUS_CONTENT_STATUS_MANAGED_POLICY_BLOCK;
    case DEPRECATED_SB_THREAT_TYPE_URL_PASSWORD_PROTECTION_PHISHING:
    case DEPRECATED_SB_THREAT_TYPE_URL_CLIENT_SIDE_MALWARE:
    case DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_POPUP:
    case DEPRECATED_SB_THREAT_TYPE_BLOCKED_AD_REDIRECT:
    case SB_THREAT_TYPE_URL_BINARY_MALWARE:
    case SB_THREAT_TYPE_EXTENSION:
    case SB_THREAT_TYPE_API_ABUSE:
    case SB_THREAT_TYPE_SUBRESOURCE_FILTER:
    case SB_THREAT_TYPE_CSD_ALLOWLIST:
    case SB_THREAT_TYPE_AD_SAMPLE:
    case SB_THREAT_TYPE_SUSPICIOUS_SITE:
    case SB_THREAT_TYPE_APK_DOWNLOAD:
    case SB_THREAT_TYPE_HIGH_CONFIDENCE_ALLOWLIST:
    case SB_THREAT_TYPE_CSD_DOWNLOAD_ALLOWLIST:
    case SB_THREAT_TYPE_WARNABLE_SUSPICIOUS_SITE:
      // These threat types are not currently associated with
      // interstitials, and thus resources with these threat types are
      // not ever whitelisted or pending whitelisting.
      NOTREACHED();
  }
  return security_state::MALICIOUS_CONTENT_STATUS_NONE;
}

security_state::VisibleSecurityState GetSecurityStateForItem(
    const web::WebState* web_state,
    const web::NavigationItem* item) {
  security_state::VisibleSecurityState state;

  state.malicious_content_status =
      GetMaliciousContentStatusForItem(web_state, item);

  if (!item || item->GetSSL().security_style == web::SECURITY_STYLE_UNKNOWN) {
    return state;
  }

  state.connection_info_initialized = true;
  state.url = GetSecurityUrlForItem(*item);
  state.is_view_source = item->GetVirtualURL().SchemeIs(url::kViewSourceScheme);
  const web::SSLStatus& ssl = item->GetSSL();
  state.certificate = ssl.certificate;
  state.cert_status = ssl.cert_status;
  state.displayed_mixed_content =
      (ssl.content_status & web::SSLStatus::DISPLAYED_INSECURE_CONTENT) ? true
                                                                        : false;

  return state;
}

}  // namespace

CommittedSecurityContext::CommittedSecurityContext() = default;
CommittedSecurityContext::CommittedSecurityContext(
    const CommittedSecurityContext& other) = default;
CommittedSecurityContext& CommittedSecurityContext::operator=(
    const CommittedSecurityContext& other) = default;
CommittedSecurityContext::CommittedSecurityContext(
    CommittedSecurityContext&& other) noexcept = default;
CommittedSecurityContext& CommittedSecurityContext::operator=(
    CommittedSecurityContext&& other) noexcept = default;
CommittedSecurityContext::~CommittedSecurityContext() = default;

MaliciousContentStatus GetMaliciousContentStatus(
    const web::WebState* web_state) {
  const web::NavigationManager* navigation_manager =
      web_state ? web_state->GetNavigationManager() : nullptr;
  if (!navigation_manager) {
    return security_state::MALICIOUS_CONTENT_STATUS_NONE;
  }
  return GetMaliciousContentStatusForItem(web_state,
                                          navigation_manager->GetVisibleItem());
}

std::unique_ptr<security_state::VisibleSecurityState>
GetVisibleSecurityStateForWebState(const web::WebState* web_state) {
  const web::NavigationManager* navigation_manager =
      web_state ? web_state->GetNavigationManager() : nullptr;
  if (!navigation_manager) {
    return std::make_unique<security_state::VisibleSecurityState>();
  }
  return std::make_unique<security_state::VisibleSecurityState>(
      GetSecurityStateForItem(web_state, navigation_manager->GetVisibleItem()));
}

security_state::SecurityLevel GetSecurityLevelForWebState(
    const web::WebState* web_state) {
  if (!web_state) {
    return security_state::NONE;
  }
  return security_state::GetSecurityLevel(
      *GetVisibleSecurityStateForWebState(web_state));
}

std::optional<CommittedSecurityContext> GetCommittedSecurityContextForWebState(
    const web::WebState* web_state) {
  const web::NavigationManager* navigation_manager =
      web_state ? web_state->GetNavigationManager() : nullptr;
  if (!navigation_manager) {
    return std::nullopt;
  }
  const web::NavigationItem* item = navigation_manager->GetLastCommittedItem();
  if (!item) {
    return std::nullopt;
  }
  const security_state::VisibleSecurityState visible_state =
      GetSecurityStateForItem(web_state, item);
  CommittedSecurityContext context;
  context.security_level = security_state::GetSecurityLevel(visible_state);
  context.malicious_content_status = visible_state.malicious_content_status;
  context.url = item->GetURL();
  context.ssl_status = item->GetSSL();
  return context;
}

security_state::SecurityLevel GetCommittedSecurityLevelForWebState(
    const web::WebState* web_state) {
  const std::optional<CommittedSecurityContext> context =
      GetCommittedSecurityContextForWebState(web_state);
  return context ? context->security_level : security_state::NONE;
}

}  // namespace security_state
