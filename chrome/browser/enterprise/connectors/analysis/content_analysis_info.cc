// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_analysis_info.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/types/expected.h"
#include "chrome/browser/enterprise/connectors/analysis/content_area_account_metrics.h"
#include "chrome/browser/enterprise/connectors/common.h"
#include "chrome/browser/enterprise/connectors/connectors_service.h"
#include "chrome/browser/enterprise/connectors/referrer_cache_utils.h"
#include "chrome/browser/enterprise/connectors/reporting/event_initiator_utils.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/download/public/common/download_item.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/deep_scanning_utils.h"
#include "components/enterprise/connectors/core/content_area_user_provider.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/connectors/core/reporting_utils.h"
#include "components/safe_browsing/buildflags.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "net/base/url_util.h"
#include "third_party/re2/src/re2/re2.h"

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
#include "chrome/browser/enterprise/connectors/analysis/content_area_account_tab_helper.h"
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/safe_browsing/download_protection/download_protection_util.h"
#endif

namespace enterprise_connectors {

namespace {

// Returns the referrer chain used to find the account of `download_item`. It
// includes the URL of the download.
google::protobuf::RepeatedPtrField<::safe_browsing::ReferrerChainEntry>
GetDownloadReferrerChain(download::DownloadItem& download_item) {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  if (base::FeatureList::IsEnabled(safe_browsing::kEnhancedFieldsForSecOps)) {
    return safe_browsing::GetOrIdentifyReferrerChainForEnterprise(
        download_item);
  }
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  return {};
}

// Returns the tab that opened `tab` if `tab` never loaded a page of its own
// and that opener shows a Google page whose account can be retrieved. A page
// can open a download in a new tab, which stays blank; the user then acted in
// the opener. A tab the user browsed in is its own source.
content::WebContents* GetGoogleOpenerOfBlankTab(content::WebContents& tab) {
  content::WebContents* opener =
      tab.GetController().IsInitialBlankNavigation()
          ? tab.GetFirstWebContentsInLiveOriginalOpenerChain()
          : nullptr;
  return opener && CanRetrieveActiveUser(opener->GetLastCommittedURL())
             ? opener
             : nullptr;
}

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
// Returns the email of the account in `identity_manager` that is signed in on
// the web and is the same account as `email`, or `std::nullopt` if there is
// none.
std::optional<std::string> FindSignedInAccountEmail(
    signin::IdentityManager* identity_manager,
    const std::string& email) {
  if (!identity_manager) {
    return std::nullopt;
  }
  for (const gaia::ListedAccount& account :
       identity_manager->GetAccountsInCookieJar().GetValidSignedInAccounts()) {
    if (gaia::AreEmailsSame(account.email, email)) {
      return account.email;
    }
  }
  return std::nullopt;
}

// Returns whether the page shown in `tab` has an account tag that names an
// account signed in on the web.
bool HasUsableAccountTag(content::WebContents* tab,
                         signin::IdentityManager* identity_manager) {
  auto* helper = ContentAreaAccountTabHelper::FromWebContents(
      tab->GetOutermostWebContents());
  std::optional<std::string> email =
      helper ? helper->GetActiveAccountEmail() : std::nullopt;
  return email && FindSignedInAccountEmail(identity_manager, *email);
}

// Returns the helper of the tab that `web_contents` is in, or null. The tag is
// only read while the tab still shows the site of the action, `tab_url`.
ContentAreaAccountTabHelper* GetHelperForTabUrl(
    content::WebContents* web_contents,
    const GURL& tab_url) {
  if (!web_contents) {
    return nullptr;
  }
  content::WebContents* outermost_contents =
      web_contents->GetOutermostWebContents();
  if (outermost_contents->GetLastCommittedURL().host() != tab_url.host()) {
    return nullptr;
  }
  return ContentAreaAccountTabHelper::FromWebContents(outermost_contents);
}

// Returns the email of the account signed in on the web that the tag read by
// `helper` names, in that account's own spelling, or why the tag can't be
// used. A tab without a helper has no tag to read.
base::expected<std::string, ContentAreaAccountFallbackReason> ReadTagAccount(
    ContentAreaAccountTabHelper* helper,
    signin::IdentityManager* identity_manager) {
  using Reason = ContentAreaAccountFallbackReason;
  using TagStatus = ContentAreaAccountTabHelper::TagStatus;

  if (!helper) {
    return base::unexpected(Reason::kNoLivePage);
  }
  const ContentAreaAccountTabHelper::TagResult& tag = helper->ReadTag();
  switch (tag.status) {
    case TagStatus::kValid: {
      // The tag can only select one of the accounts signed in on the web.
      std::optional<std::string> signed_in_email =
          FindSignedInAccountEmail(identity_manager, tag.email);
      if (!signed_in_email) {
        return base::unexpected(Reason::kTagNotInCookieJar);
      }
      return std::move(*signed_in_email);
    }
    case TagStatus::kMissing:
      return base::unexpected(Reason::kTagMissing);
    case TagStatus::kEmpty:
      return base::unexpected(Reason::kTagEmpty);
    case TagStatus::kTooLong:
      return base::unexpected(Reason::kTagTooLong);
    case TagStatus::kNotAnEmail:
      return base::unexpected(Reason::kTagNotAnEmail);
  }
  NOTREACHED();
}

// Records where the account of an action in `tab_url` came from: the tag, if
// `tag_account` holds an account, and `url_heuristic` otherwise.
void RecordContentAreaAccountSource(
    const GURL& tab_url,
    const base::expected<std::string, ContentAreaAccountFallbackReason>&
        tag_account,
    const UrlHeuristicAccount& url_heuristic) {
  if (!tag_account.has_value()) {
    RecordContentAreaAccountResult(tab_url,
                                   ContentAreaAccountResult::kUrlHeuristicOnly);
    RecordContentAreaAccountFallbackReason(tab_url, tag_account.error());
    RecordContentAreaAccountUrlHeuristicStep(
        ContentAreaAccountResult::kUrlHeuristicOnly, url_heuristic.step);
    return;
  }

  // A guess of the first signed-in account is compared with the tag like any
  // other step. The step histogram shows how often the guess was right.
  ContentAreaAccountResult result =
      gaia::AreEmailsSame(url_heuristic.email, tag_account.value())
          ? ContentAreaAccountResult::kTagMatchesUrlHeuristic
          : ContentAreaAccountResult::kTagDiffersFromUrlHeuristic;
  RecordContentAreaAccountResult(tab_url, result);
  RecordContentAreaAccountUrlHeuristicStep(result, url_heuristic.step);
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

}  // namespace

ContentAnalysisInfo::ContentAnalysisInfo() = default;

ContentAnalysisInfo::~ContentAnalysisInfo() = default;

void ContentAnalysisInfo::InitializeRequest(
    BinaryUploadRequest* request,
    bool include_enterprise_only_fields) {
  InitializeBinaryUploadRequest(request, *this, include_enterprise_only_fields);
}

std::string ContentAnalysisInfo::GetContentAreaAccountEmail() const {
  if (content_area_account_email_) {
    return *content_area_account_email_;
  }

  if (!CanRetrieveActiveUser(tab_url())) {
    return "";
  }

  if (base::FeatureList::IsEnabled(kEnterpriseActiveAccountMetaTag)) {
    // An empty result is kept too. A later call that found an account would
    // make a report name an account that the request didn't.
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
    content_area_account_email_ = ComputeAccountEmailWithMetaTag();
#else
    // `ContentAreaAccountTabHelper` isn't built in this configuration, so
    // the account comes from the URL heuristic.
    std::optional<UrlHeuristicAccount> account = GetUrlHeuristicAccount();
    content_area_account_email_ =
        account ? std::move(account->email) : std::string();
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
    return *content_area_account_email_;
  }

  std::optional<UrlHeuristicAccount> account = GetUrlHeuristicAccount();
  if (!account) {
    return "";
  }
  return std::move(account->email);
}

std::optional<UrlHeuristicAccount> ContentAnalysisInfo::GetUrlHeuristicAccount()
    const {
  DCHECK(CanRetrieveActiveUser(tab_url()));

  using Step = ContentAreaAccountUrlHeuristicStep;

  if (std::optional<UrlHeuristicAccount> account =
          GetActiveContentAreaAccount(identity_manager(), tab_url())) {
    return account;
  }

  std::string email;
  if (web_contents()) {
    web_contents()->GetOutermostWebContents()->ForEachRenderFrameHost(
        [&email, this](content::RenderFrameHost* rfh) {
          if (email.empty()) {
            email = GetActiveFrameUser(identity_manager(), tab_url(),
                                       rfh->GetLastCommittedURL());
          }
        });
  }

  if (!email.empty()) {
    return UrlHeuristicAccount{std::move(email), Step::kOgsFrame};
  }

  auto referrers = referrer_chain();
  for (const auto& referrer : referrers) {
    GURL referrer_url(referrer.url());
    if (referrer_url.is_valid()) {
      email = GetActiveContentAreaUser(identity_manager(), referrer_url);

      if (!email.empty()) {
        return UrlHeuristicAccount{std::move(email), Step::kReferrerChain};
      }
    }
  }

  email = GetDefaultActiveUser(identity_manager(), tab_url());
  if (!email.empty()) {
    return UrlHeuristicAccount{std::move(email), Step::kDefaultAccount};
  }
  return std::nullopt;
}

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
std::string ContentAnalysisInfo::ComputeAccountEmailWithMetaTag() const {
  // The URL heuristic is always computed: it is the fallback, and it is
  // compared with the tag to measure how often the tag changes the answer.
  std::optional<UrlHeuristicAccount> url_heuristic = GetUrlHeuristicAccount();

  base::expected<std::string, ContentAreaAccountFallbackReason> tag_account =
      ReadTagAccount(GetHelperForTabUrl(web_contents(), tab_url()),
                     identity_manager());

  // Without an answer from the URL heuristic there is nothing to compare, so
  // nothing is recorded.
  if (!url_heuristic) {
    return std::move(tag_account).value_or(std::string());
  }

  RecordContentAreaAccountSource(tab_url(), tag_account, *url_heuristic);
  return tag_account.has_value() ? std::move(tag_account.value())
                                 : std::move(url_heuristic->email);
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

std::optional<::safe_browsing::ExtensionTelemetryReportRequest::ExtensionInfo>
ContentAnalysisInfo::extension_initiator() const {
  return std::nullopt;
}

// static
std::string ContentAreaUserProvider::GetUser(
    Profile* profile,
    content::WebContents* web_contents,
    const GURL& tab_url,
    std::optional<
        google::protobuf::RepeatedPtrField<::safe_browsing::ReferrerChainEntry>>
        referrer_chain) {
  return ContentAreaUserProvider(IdentityManagerFactory::GetForProfile(profile),
                                 web_contents, tab_url,
                                 std::move(referrer_chain))
      .GetContentAreaAccountEmail();
}

// static
std::string ContentAreaUserProvider::GetUser(
    const content::ClipboardEndpoint& endpoint) {
  if (!endpoint.data_transfer_endpoint() ||
      !endpoint.data_transfer_endpoint()->IsUrlType() ||
      !endpoint.data_transfer_endpoint()->GetURL() ||
      !endpoint.browser_context()) {
    return "";
  }

  return GetUser(Profile::FromBrowserContext(endpoint.browser_context()),
                 endpoint.web_contents(),
                 *endpoint.data_transfer_endpoint()->GetURL());
}

const GURL& ContentAreaUserProvider::tab_url() const {
  return *tab_url_;
}

signin::IdentityManager* ContentAreaUserProvider::identity_manager() const {
  return im_;
}

const enterprise_connectors::AnalysisSettings&
ContentAreaUserProvider::settings() const {
  NOTREACHED();
}

int ContentAreaUserProvider::user_action_requests_count() const {
  NOTREACHED();
}

std::string ContentAreaUserProvider::tab_title() const {
  NOTREACHED();
}

std::string ContentAreaUserProvider::user_action_id() const {
  NOTREACHED();
}

std::string ContentAreaUserProvider::email() const {
  NOTREACHED();
}

const GURL& ContentAreaUserProvider::url() const {
  NOTREACHED();
}

enterprise_connectors::ContentAnalysisRequest::Reason
ContentAreaUserProvider::reason() const {
  NOTREACHED();
}

google::protobuf::RepeatedPtrField<::safe_browsing::ReferrerChainEntry>
ContentAreaUserProvider::referrer_chain() const {
  return referrer_chain_;
}

google::protobuf::RepeatedPtrField<std::string>
ContentAreaUserProvider::frame_url_chain() const {
  NOTREACHED();
}

content::WebContents* ContentAreaUserProvider::web_contents() const {
  return web_contents_.get();
}

ContentAreaUserProvider::ContentAreaUserProvider(
    signin::IdentityManager* im,
    content::WebContents* web_contents,
    const GURL& tab_url,
    std::optional<
        google::protobuf::RepeatedPtrField<::safe_browsing::ReferrerChainEntry>>
        referrer_chain)
    : im_(im),
      web_contents_(web_contents ? web_contents->GetWeakPtr() : nullptr),
      tab_url_(tab_url) {
  if (referrer_chain) {
    referrer_chain_ = std::move(*referrer_chain);
  } else if (web_contents) {
    referrer_chain_ =
        enterprise_connectors::GetReferrerChain(tab_url, *web_contents);
  }
}

ContentAreaUserProvider::~ContentAreaUserProvider() = default;

// static
std::optional<std::string> DownloadContentAreaAccountData::GetCapturedEmail(
    const download::DownloadItem& item) {
  const auto* data = static_cast<const DownloadContentAreaAccountData*>(
      item.GetUserData(kKey));
  return data ? std::make_optional(data->email) : std::nullopt;
}

DownloadContentAreaAccountData::DownloadContentAreaAccountData(
    std::string email)
    : email(std::move(email)) {}

DownloadContentAreaAccountData::~DownloadContentAreaAccountData() = default;

DownloadContentAreaUserProvider::DownloadContentAreaUserProvider(
    download::DownloadItem& download_item)
    : url_(download_item.GetURL()),
      tab_url_(download_item.GetTabUrl()),
      im_(IdentityManagerFactory::GetForProfile(Profile::FromBrowserContext(
          content::DownloadItemUtils::GetBrowserContext(&download_item)))),
      web_contents_(
          content::DownloadItemUtils::GetOriginalWebContents(&download_item)
              ? content::DownloadItemUtils::GetOriginalWebContents(
                    &download_item)
                    ->GetWeakPtr()
              : nullptr) {
  if (std::optional<std::string> captured_email =
          DownloadContentAreaAccountData::GetCapturedEmail(download_item)) {
    set_content_area_account_email(std::move(*captured_email));
  }
  referrer_chain_ = GetDownloadReferrerChain(download_item);
  frame_url_chain_ = enterprise_connectors::CollectFrameUrls(
      web_contents_.get(), enterprise_connectors::DeepScanAccessPoint::DOWNLOAD,
      std::make_optional(
          content::DownloadItemUtils::GetRenderFrameHostId(&download_item)));
  extension_initiator_ = GetExtensionInitiatorInfo(&download_item);
}

DownloadContentAreaUserProvider::~DownloadContentAreaUserProvider() = default;

// static
void DownloadContentAreaUserProvider::CaptureAccount(
    download::DownloadItem& download_item) {
  // The account of a page the download didn't start in is never captured:
  // the frame it started in must be active and the tab still at its URL. A
  // tab that never loaded a page has no URL to compare and no page of another
  // account.
  content::WebContents* tab =
      content::DownloadItemUtils::GetWebContents(&download_item);
  content::RenderFrameHost* frame =
      content::DownloadItemUtils::GetRenderFrameHost(&download_item);
  if (!base::FeatureList::IsEnabled(kEnterpriseActiveAccountMetaTag) || !tab ||
      !frame || !frame->IsActive() ||
      (!tab->GetController().IsInitialBlankNavigation() &&
       tab->GetLastCommittedURL().GetWithoutRef() !=
           download_item.GetTabUrl().GetWithoutRef()) ||
      DownloadContentAreaAccountData::GetCapturedEmail(download_item)) {
    return;
  }

  // The account is only used by download scans and reporting events, so
  // profiles that have neither don't pay for computing it.
  content::BrowserContext* browser_context =
      content::DownloadItemUtils::GetBrowserContext(&download_item);
  ConnectorsService* connectors_service =
      ConnectorsServiceFactory::GetForBrowserContext(browser_context);
  if (!connectors_service || (!connectors_service->IsConnectorEnabled(
                                  AnalysisConnector::FILE_DOWNLOADED) &&
                              !connectors_service->GetReportingSettings())) {
    return;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context);
  content::WebContents* opener = GetGoogleOpenerOfBlankTab(*tab);
  const bool own_tab_has_account =
      CanRetrieveActiveUser(download_item.GetTabUrl());
  // The opener is asked when the download's own tab has no account to offer.
  bool use_opener = opener && !own_tab_has_account;
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
  // A blank tab has no page and so no account tag. The tag of the page that
  // opened it is a better source than the URL of the blank tab.
  use_opener =
      use_opener ||
      (opener && HasUsableAccountTag(
                     opener, IdentityManagerFactory::GetForProfile(profile)));
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

  // `ContentAreaUserProvider` only computes the account. A
  // `DownloadContentAreaUserProvider` would also compute what reporting events
  // need, and record histograms about it, for a download that may never be
  // scanned or reported.
  std::string email;
  if (use_opener) {
    email = ContentAreaUserProvider::GetUser(profile, opener,
                                             opener->GetLastCommittedURL());
  } else if (own_tab_has_account) {
    email = ContentAreaUserProvider::GetUser(
        profile, tab, download_item.GetTabUrl(),
        GetDownloadReferrerChain(download_item));
  } else {
    return;
  }

  download_item.SetUserData(
      DownloadContentAreaAccountData::kKey,
      std::make_unique<DownloadContentAreaAccountData>(std::move(email)));
}

const GURL& DownloadContentAreaUserProvider::url() const {
  return url_;
}

const GURL& DownloadContentAreaUserProvider::tab_url() const {
  return tab_url_;
}

signin::IdentityManager* DownloadContentAreaUserProvider::identity_manager()
    const {
  return im_;
}

content::WebContents* DownloadContentAreaUserProvider::web_contents() const {
  return web_contents_.get();
}

const enterprise_connectors::AnalysisSettings&
DownloadContentAreaUserProvider::settings() const {
  NOTREACHED();
}

int DownloadContentAreaUserProvider::user_action_requests_count() const {
  NOTREACHED();
}

std::string DownloadContentAreaUserProvider::tab_title() const {
  NOTREACHED();
}

std::string DownloadContentAreaUserProvider::user_action_id() const {
  NOTREACHED();
}

std::string DownloadContentAreaUserProvider::email() const {
  NOTREACHED();
}

enterprise_connectors::ContentAnalysisRequest::Reason
DownloadContentAreaUserProvider::reason() const {
  NOTREACHED();
}

google::protobuf::RepeatedPtrField<::safe_browsing::ReferrerChainEntry>
DownloadContentAreaUserProvider::referrer_chain() const {
  return referrer_chain_;
}

google::protobuf::RepeatedPtrField<std::string>
DownloadContentAreaUserProvider::frame_url_chain() const {
  return frame_url_chain_;
}

std::optional<::safe_browsing::ExtensionTelemetryReportRequest::ExtensionInfo>
DownloadContentAreaUserProvider::extension_initiator() const {
  return extension_initiator_;
}

}  // namespace enterprise_connectors
