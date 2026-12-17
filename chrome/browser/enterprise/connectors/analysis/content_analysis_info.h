// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_INFO_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_INFO_H_

#include <optional>
#include <string>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "chrome/browser/profiles/profile.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/binary_upload_service.h"
#include "components/enterprise/connectors/core/content_analysis_info_base.h"
#include "components/enterprise/connectors/core/content_area_user_provider.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"
#include "content/public/browser/clipboard_types.h"

namespace download {
class DownloadItem;
}  // namespace download

namespace enterprise_connectors {

// Implementation of `ContentAnalysisInfoBase` for chrome/ platforms.
class ContentAnalysisInfo : public ContentAnalysisInfoBase {
 public:
  ContentAnalysisInfo();
  ~ContentAnalysisInfo() override;

  // Returns the web contents associated to the user action. This can return
  // nullptr, for example in cases where the tab is closed after the content
  // analysis triggering action has happened.
  virtual content::WebContents* web_contents() const = 0;

  // Adds shared fields to `request` before sending it to the binary upload
  // service. Connector-specific fields need to be added to the request
  // separately.
  void InitializeRequest(BinaryUploadRequest* request,
                         bool include_enterprise_only_fields) override;

  // Returns the email of the Google account active in the tab of the user
  // action. Only returns a value for Google sites.
  //
  // When `kEnterpriseActiveAccountMetaTag` is enabled, the email is taken from
  // the `og-profile-acct` meta tag of the page shown in `web_contents()`, if
  // that tag names an account that is signed in on the web. It is computed on
  // the first call and the same value is returned for the lifetime of this
  // object, so that a scan and the events reported for it name the same
  // account even if the page changes in between.
  //
  // Otherwise, and whenever the tag can't be used, the email is inferred from
  // `tab_url()`, the frames of `web_contents()`, `referrer_chain()` and the
  // accounts of `identity_manager()`. That includes a first call made before
  // the page has reported its tag: the inferred email is then the one kept.
  // The frames are only used in tabs that show a Workspace site.
  //
  // Returns the email given to `set_content_area_account_email()`, if any.
  std::string GetContentAreaAccountEmail() const override;

  // Defaults to `std::nullopt`.
  std::optional<::safe_browsing::ExtensionTelemetryReportRequest::ExtensionInfo>
  extension_initiator() const override;

 protected:
  void set_content_area_account_email(std::string email) {
    content_area_account_email_ = std::move(email);
  }

 private:
  // Infers the account from URLs and the Gaia cookie jar. Returns
  // `std::nullopt` if no account was found. Must only be called if
  // `CanRetrieveActiveUser(tab_url())` is true.
  std::optional<UrlHeuristicAccount> GetUrlHeuristicAccount() const;

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
  // Returns the account named by the meta tag of the live page if it can be
  // used, and the result of `GetUrlHeuristicAccount()` otherwise. Records where
  // the account came from. Must only be called if
  // `CanRetrieveActiveUser(tab_url())` is true.
  std::string ComputeAccountEmailWithMetaTag() const;
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

  // The result of `ComputeAccountEmailWithMetaTag()`, once computed, or the
  // email given to `set_content_area_account_email()`.
  mutable std::optional<std::string> content_area_account_email_;
};

// Simple implementation of `ContentAnalysisInfo` meant to obtain the value
// returned by `content_area_account_email`. This class shouldn't expose
// non-static methods unless every other override required to support it are
// implemented.
class ContentAreaUserProvider : public ContentAnalysisInfo {
 public:
  static std::string GetUser(
      Profile* profile,
      content::WebContents* web_contents,
      const GURL& tab_url,
      std::optional<google::protobuf::RepeatedPtrField<
          ::safe_browsing::ReferrerChainEntry>> referrer_chain = std::nullopt);
  static std::string GetUser(const content::ClipboardEndpoint& endpoint);

  ~ContentAreaUserProvider() override;

 private:
  const AnalysisSettings& settings() const override;
  signin::IdentityManager* identity_manager() const override;
  int user_action_requests_count() const override;
  std::string tab_title() const override;
  std::string user_action_id() const override;
  std::string email() const override;
  const GURL& url() const override;
  const GURL& tab_url() const override;
  ContentAnalysisRequest::Reason reason() const override;
  google::protobuf::RepeatedPtrField<::safe_browsing::ReferrerChainEntry>
  referrer_chain() const override;
  google::protobuf::RepeatedPtrField<std::string> frame_url_chain()
      const override;
  content::WebContents* web_contents() const override;

  explicit ContentAreaUserProvider(
      signin::IdentityManager* im,
      content::WebContents* web_contents,
      const GURL& tab_url,
      std::optional<google::protobuf::RepeatedPtrField<
          ::safe_browsing::ReferrerChainEntry>> referrer_chain = std::nullopt);

  raw_ptr<signin::IdentityManager> im_;
  base::WeakPtr<content::WebContents> web_contents_;
  raw_ref<const GURL> tab_url_;
  google::protobuf::RepeatedPtrField<::safe_browsing::ReferrerChainEntry>
      referrer_chain_;
};

// User data holding the email of the Google account that was active in the tab
// when a download was created, attached to the `DownloadItem` by
// `DownloadContentAreaUserProvider::CaptureAccount()`. A download is scanned
// and reported after the tab may have moved to another page or account, so
// code that needs the account later reads this value instead of the tab. It is
// not persisted, so a download restored after a restart has none.
struct DownloadContentAreaAccountData : public base::SupportsUserData::Data {
  static constexpr char kKey[] =
      "enterprise_connectors.download_content_area_account_key";

  // Returns the email captured for `item`, which is empty if the tab had no
  // active account, or `std::nullopt` if none was captured.
  static std::optional<std::string> GetCapturedEmail(
      const download::DownloadItem& item);

  explicit DownloadContentAreaAccountData(std::string email);
  ~DownloadContentAreaAccountData() override;

  std::string email;
};

// Download-specific implementation of `ContentAnalysisInfo`. This is meant to
// be used only for reporting, so only public fields should be called.
class DownloadContentAreaUserProvider : public ContentAnalysisInfo {
 public:
  explicit DownloadContentAreaUserProvider(
      download::DownloadItem& download_item);
  ~DownloadContentAreaUserProvider() override;

  // Computes the content area account of `download_item` and attaches it to
  // the item as `DownloadContentAreaAccountData`, which makes every
  // `DownloadContentAreaUserProvider` created for the item afterwards return
  // it. Must be called when the download is created, which includes pages
  // saved with "Save page as".
  //
  // The account is the one of the tab the download started in. If that tab
  // isn't on a Google site and was opened by a Google page only to hold the
  // download, the account is the one of the page that opened it. When the
  // download's own tab can name an account, the opener is only asked if its
  // page has a usable account tag, which the new tab can't have.
  //
  // Does nothing unless `kEnterpriseActiveAccountMetaTag` is enabled, the tab
  // and frame the download started in are known, the tab still shows the page
  // the download started in, that tab or the page that opened it is on a
  // Google site, and the profile scans or reports downloads. Such a download
  // has its account computed when it is read: nothing for a tab outside
  // Google, and the account the URLs point at for a download restored after a
  // restart.
  static void CaptureAccount(download::DownloadItem& download_item);

  // ContentAnalysisInfo:
  const GURL& url() const override;
  const GURL& tab_url() const override;
  signin::IdentityManager* identity_manager() const override;
  content::WebContents* web_contents() const override;
  google::protobuf::RepeatedPtrField<::safe_browsing::ReferrerChainEntry>
  referrer_chain() const override;
  google::protobuf::RepeatedPtrField<std::string> frame_url_chain()
      const override;
  std::optional<::safe_browsing::ExtensionTelemetryReportRequest::ExtensionInfo>
  extension_initiator() const override;

 private:
  // ContentAnalysisInfo:
  const AnalysisSettings& settings() const override;
  int user_action_requests_count() const override;
  std::string tab_title() const override;
  std::string user_action_id() const override;
  std::string email() const override;
  ContentAnalysisRequest::Reason reason() const override;

  GURL url_;
  GURL tab_url_;
  raw_ptr<signin::IdentityManager> im_;
  google::protobuf::RepeatedPtrField<::safe_browsing::ReferrerChainEntry>
      referrer_chain_;
  google::protobuf::RepeatedPtrField<std::string> frame_url_chain_;
  std::optional<::safe_browsing::ExtensionTelemetryReportRequest::ExtensionInfo>
      extension_initiator_;
  base::WeakPtr<content::WebContents> web_contents_;
};

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_INFO_H_
