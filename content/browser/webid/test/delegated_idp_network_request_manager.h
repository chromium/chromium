// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEBID_TEST_DELEGATED_IDP_NETWORK_REQUEST_MANAGER_H_
#define CONTENT_BROWSER_WEBID_TEST_DELEGATED_IDP_NETWORK_REQUEST_MANAGER_H_

#include "base/memory/raw_ptr.h"
#include "content/browser/webid/test/mock_idp_network_request_manager.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"

namespace net {
class HttpRequestHeaders;
}  // namespace net

namespace url {
class Origin;
}  // namespace url

namespace content {

// Forwards IdpNetworkRequestManager calls to delegate. The purpose of this
// class is to enable querying the delegate after Request destroys the
// DelegatedIdpNetworkRequestManager.
class DelegatedIdpNetworkRequestManager : public MockIdpNetworkRequestManager {
 public:
  explicit DelegatedIdpNetworkRequestManager(
      IdpNetworkRequestManager* delegate);
  ~DelegatedIdpNetworkRequestManager() override;

  DelegatedIdpNetworkRequestManager(const DelegatedIdpNetworkRequestManager&) =
      delete;
  DelegatedIdpNetworkRequestManager& operator=(
      const DelegatedIdpNetworkRequestManager&) = delete;

  void FetchWellKnown(const GURL& provider,
                      int brand_icon_ideal_size,
                      int brand_icon_minimum_size,
                      FetchWellKnownCallback callback) override;
  void FetchConfig(const GURL& provider,
                   int idp_brand_icon_ideal_size,
                   int idp_brand_icon_minimum_size,
                   FetchConfigCallback callback) override;
  void FetchClientMetadata(const GURL& endpoint,
                           const std::string& client_id,
                           int rp_brand_icon_ideal_size,
                           int rp_brand_icon_minimum_size,
                           FetchClientMetadataCallback callback) override;
  bool SendAccountsRequest(const url::Origin& idp_origin,
                           const GURL& accounts_url,
                           AccountsRequestCallback callback) override;
  void SendTokenRequest(
      const GURL& token_url,
      const std::string& account,
      const std::string& post_data,
      const net::HttpRequestHeaders& extra_headers,
      bool idp_blindness,
      TokenRequestCallback callback,
      ContinueOnCallback continue_on,
      RedirectToCallback redirect_to,
      RecordErrorMetricsCallback record_error_metrics_callback) override;
  void SendSuccessfulTokenRequestMetrics(
      const GURL& metrics_endpoint_url,
      base::TimeDelta api_call_to_show_dialog_time,
      base::TimeDelta show_dialog_to_continue_clicked_time,
      base::TimeDelta account_selected_to_token_response_time,
      base::TimeDelta api_call_to_token_response_time) override;
  void SendFailedTokenRequestMetrics(
      const GURL& metrics_endpoint_url,
      bool did_show_ui,
      webid::MetricsEndpointErrorCode error_code) override;
  void SendDisconnectRequest(const GURL& disconnect_url,
                             const std::string& account_hint,
                             const std::string& client_id,
                             DisconnectCallback callback) override;

  void DownloadAndDecodeImage(const GURL& url, ImageCallback callback) override;

  void DownloadAndDecodeCachedImage(const url::Origin& idp_origin,
                                    const GURL& url,
                                    ImageCallback callback) override;

  void CacheAccountPictures(const url::Origin& idp_origin,
                            const std::vector<GURL>& picture_urls) override;

 private:
  raw_ptr<IdpNetworkRequestManager, DanglingUntriaged> delegate_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_WEBID_TEST_DELEGATED_IDP_NETWORK_REQUEST_MANAGER_H_
