// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/interstitials/enterprise_util.h"

#include "chrome/browser/profiles/profile.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/connectors/core/reporting_utils.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/buildflags.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/web_contents.h"
#include "extensions/buildflags/buildflags.h"

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/safe_browsing/navigation_observer/safe_browsing_navigation_observer_manager_factory.h"
#include "components/safe_browsing/content/browser/navigation_observer/safe_browsing_navigation_observer_manager.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

#if BUILDFLAG(ENABLE_EXTENSIONS) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/extensions/api/safe_browsing_private/safe_browsing_private_event_router.h"
#include "chrome/browser/extensions/api/safe_browsing_private/safe_browsing_private_event_router_factory.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/connectors/reporting/event_initiator_utils.h"
#include "chrome/browser/enterprise/connectors/reporting/reporting_event_router_factory.h"
#include "components/enterprise/connectors/core/reporting_event_router.h"
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
#include "components/enterprise/connectors/core/features.h"
#endif

namespace {

#if BUILDFLAG(ENABLE_EXTENSIONS) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)
extensions::SafeBrowsingPrivateEventRouter* GetSafeBrowsingEventRouter(
    content::WebContents* web_contents) {
  // |web_contents| can be null in tests.
  if (!web_contents) {
    return nullptr;
  }

  content::BrowserContext* browser_context = web_contents->GetBrowserContext();
  Profile* profile = Profile::FromBrowserContext(browser_context);
  // `IsOffTheRecord()` also returns true for guest and enterprise isolated mode
  // profiles. Explicitly allow them to ensure events are still sent in those
  // modes.
  if (profile->IsOffTheRecord() && !profile->IsGuestSession() &&
      !profile->IsEnterpriseIsolatedModeProfile()) {
    return nullptr;
  }

  return extensions::SafeBrowsingPrivateEventRouterFactory::GetForProfile(
      browser_context);
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
enterprise_connectors::ReportingEventRouter* GetReportingEventRouter(
    content::WebContents* web_contents) {
  // |web_contents| can be null in tests.
  if (!web_contents) {
    return nullptr;
  }

  content::BrowserContext* browser_context = web_contents->GetBrowserContext();
  Profile* profile = Profile::FromBrowserContext(browser_context);
  // `IsOffTheRecord()` also returns true for guest and enterprise isolated mode
  // profiles. Explicitly allow them to ensure events are still sent in those
  // modes.
  if (profile->IsOffTheRecord() && !profile->IsGuestSession() &&
      !profile->IsEnterpriseIsolatedModeProfile()) {
    return nullptr;
  }

  return enterprise_connectors::ReportingEventRouterFactory::
      GetForBrowserContext(browser_context);
}

void SetReferrerChain(
    content::WebContents* web_contents,
    const GURL& page_url,
    google::protobuf::RepeatedPtrField<safe_browsing::ReferrerChainEntry>&
        referrer_chain) {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  safe_browsing::SafeBrowsingNavigationObserverManager*
      navigation_observer_manager =
          safe_browsing::SafeBrowsingNavigationObserverManagerFactory::
              GetForBrowserContext(web_contents->GetBrowserContext());
  SessionID tab_id = sessions::SessionTabHelper::IdForTab(web_contents);
  safe_browsing::ReferrerChainProvider::AttributionResult attribution_result =
      navigation_observer_manager->IdentifyReferrerChainByPendingEventURL(
          page_url, enterprise_connectors::kReferrerUserGestureLimit,
          &referrer_chain);
  if (attribution_result ==
      safe_browsing::ReferrerChainProvider::NAVIGATION_EVENT_NOT_FOUND) {
    CHECK(referrer_chain.empty());
    navigation_observer_manager->IdentifyReferrerChainByEventURL(
        page_url, tab_id, enterprise_connectors::kReferrerUserGestureLimit,
        &referrer_chain);
  }
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

}  // namespace

void MaybeTriggerSecurityInterstitialShownEvent(
    content::WebContents* web_contents,
    const GURL& page_url,
    const std::string& reason,
    int net_error_code,
    const std::string& tab_title) {
#if BUILDFLAG(ENABLE_EXTENSIONS) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  extensions::SafeBrowsingPrivateEventRouter* safe_browsing_event_router =
      GetSafeBrowsingEventRouter(web_contents);
  if (!safe_browsing_event_router) {
    return;
  }

  safe_browsing_event_router->OnSecurityInterstitialShown(page_url, reason,
                                                          net_error_code);
#endif  // BUILDFLAG(ENABLE_EXTENSIONS) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  enterprise_connectors::ReportingEventRouter* reporting_event_router =
      GetReportingEventRouter(web_contents);

  if (!reporting_event_router) {
    return;
  }

  google::protobuf::RepeatedPtrField<safe_browsing::ReferrerChainEntry>
      referrer_chain;
  if (base::FeatureList::IsEnabled(safe_browsing::kEnhancedFieldsForSecOps)) {
    SetReferrerChain(web_contents, page_url, referrer_chain);
  }

  // Safe Browsing prefs are only registered when Safe Browsing is available.
  bool proceed_anyway_disabled = false;
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  proceed_anyway_disabled =
      Profile::FromBrowserContext(web_contents->GetBrowserContext())
          ->GetPrefs()
          ->GetBoolean(prefs::kSafeBrowsingProceedAnywayDisabled);
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

  reporting_event_router->OnSecurityInterstitialShown(
      page_url, reason, net_error_code, proceed_anyway_disabled, referrer_chain,
      tab_title,
      enterprise_connectors::GetActiveEventInitiatorInfo(web_contents));

#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
}

void MaybeTriggerSecurityInterstitialProceededEvent(
    content::WebContents* web_contents,
    const GURL& page_url,
    const std::string& reason,
    int net_error_code,
    const std::string& tab_title) {
#if BUILDFLAG(ENABLE_EXTENSIONS) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  extensions::SafeBrowsingPrivateEventRouter* safe_browsing_event_router =
      GetSafeBrowsingEventRouter(web_contents);
  if (!safe_browsing_event_router) {
    return;
  }
  safe_browsing_event_router->OnSecurityInterstitialProceeded(page_url, reason,
                                                              net_error_code);
#endif  // BUILDFLAG(ENABLE_EXTENSIONS) && BUILDFLAG(SAFE_BROWSING_AVAILABLE)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  enterprise_connectors::ReportingEventRouter* reporting_event_router =
      GetReportingEventRouter(web_contents);
  if (!reporting_event_router) {
    return;
  }

  google::protobuf::RepeatedPtrField<safe_browsing::ReferrerChainEntry>
      referrer_chain;
  if (base::FeatureList::IsEnabled(safe_browsing::kEnhancedFieldsForSecOps)) {
    SetReferrerChain(web_contents, page_url, referrer_chain);
  }

  reporting_event_router->OnSecurityInterstitialProceeded(
      page_url, reason, net_error_code, referrer_chain, tab_title,
      enterprise_connectors::GetActiveEventInitiatorInfo(web_contents));
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
void MaybeTriggerUrlFilteringInterstitialEvent(
    content::WebContents* web_contents,
    const GURL& page_url,
    const std::string& threat_type,
    safe_browsing::RTLookupResponse rt_lookup_response,
    const std::string& tab_title) {
#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
  google::protobuf::RepeatedPtrField<safe_browsing::ReferrerChainEntry>
      referrer_chain;
  enterprise_connectors::ReportingEventRouter* router =
      GetReportingEventRouter(web_contents);

  if (base::FeatureList::IsEnabled(safe_browsing::kEnhancedFieldsForSecOps)) {
    SetReferrerChain(web_contents, page_url, referrer_chain);
  }

  router->OnUrlFilteringInterstitial(
      page_url, threat_type, rt_lookup_response, referrer_chain, tab_title,
      enterprise_connectors::GetActiveEventInitiatorInfo(web_contents));
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)

#if BUILDFLAG(IS_ANDROID)
  google::protobuf::RepeatedPtrField<safe_browsing::ReferrerChainEntry>
      referrer_chain;
  enterprise_connectors::ReportingEventRouter* router =
      GetReportingEventRouter(web_contents);

  if (base::FeatureList::IsEnabled(safe_browsing::kEnhancedFieldsForSecOps)) {
    SetReferrerChain(web_contents, page_url, referrer_chain);
  }

  router->OnUrlFilteringInterstitial(
      page_url, threat_type, rt_lookup_response, referrer_chain, tab_title,
      enterprise_connectors::GetActiveEventInitiatorInfo(web_contents));
#endif  // BUILDFLAG(IS_ANDROID)
}
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)
