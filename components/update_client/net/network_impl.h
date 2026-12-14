// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_NET_NETWORK_IMPL_H_
#define COMPONENTS_UPDATE_CLIENT_NET_NETWORK_IMPL_H_

#include <stdint.h>

#include <memory>
#include <string>

#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/update_client/net/network_chromium.h"
#include "components/update_client/network.h"
#include "services/network/public/mojom/url_response_head.mojom-forward.h"

class GURL;

namespace network {
class SharedURLLoaderFactory;
class SimpleURLLoader;
}  // namespace network

namespace update_client {

class NetworkFetcherImpl : public NetworkFetcher {
 public:
  // Maximum time a download may go without receiving response headers or
  // additional bytes before being aborted with `net::ERR_TIMED_OUT`.
  static constexpr base::TimeDelta kDownloadNoProgressTimeout =
      base::Minutes(15);

  explicit NetworkFetcherImpl(
      scoped_refptr<network::SharedURLLoaderFactory> shared_url_network_factory,
      SendCookiesPredicate cookie_predicate);

  NetworkFetcherImpl(const NetworkFetcherImpl&) = delete;
  NetworkFetcherImpl& operator=(const NetworkFetcherImpl&) = delete;

  ~NetworkFetcherImpl() override;

  // NetworkFetcher overrides.
  void PostRequest(
      const GURL& url,
      const std::string& post_data,
      const std::string& content_type,
      const base::flat_map<std::string, std::string>& post_additional_headers,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      PostRequestCompleteCallback post_request_complete_callback) override;
  base::OnceClosure DownloadToFile(
      const GURL& url,
      const base::FilePath& file_path,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      DownloadToFileCompleteCallback download_to_file_complete_callback)
      override;
  base::OnceClosure DownloadToFileResumable(
      const GURL& url,
      const base::FilePath& file_path,
      int64_t initial_offset,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      DownloadToFileResumableCompleteCallback complete_callback) override;

 private:
  class ResumableStreamDownloader;

  void OnResponseStartedCallback(
      ResponseStartedCallback response_started_callback,
      const GURL& final_url,
      const network::mojom::URLResponseHead& response_head);

  void OnProgressCallback(ProgressCallback response_started_callback,
                          uint64_t current);
  void OnDownloadResponseStartedCallback(
      ResponseStartedCallback response_started_callback,
      const GURL& final_url,
      const network::mojom::URLResponseHead& response_head);
  void OnDownloadProgressCallback(ProgressCallback progress_callback,
                                  uint64_t current);

  static constexpr int kMaxRetriesOnNetworkChange = 3;

  void OnDownloadToFileComplete(base::FilePath file_path);
  void CancelDownloadToFile();
  void OnDownloadNoProgressTimeout();
  void OnResumableDownloadComplete(
      DownloadToFileResumableCompleteCallback complete_callback,
      ResumableDownloadResult result);

  scoped_refptr<network::SharedURLLoaderFactory> shared_url_network_factory_;
  SendCookiesPredicate cookie_predicate_;
  // The loader and the completion callback of the download in progress, if
  // any. Both are reset when the download completes or is cancelled.
  std::unique_ptr<network::SimpleURLLoader> simple_url_loader_;
  DownloadToFileCompleteCallback download_to_file_complete_callback_;
  base::OneShotTimer download_no_progress_timer_;
  uint64_t last_download_progress_bytes_ = 0;

  // The resumable download in progress, if any. Cleared before its completion
  // callback runs.
  std::unique_ptr<ResumableStreamDownloader> resumable_downloader_;
  base::WeakPtrFactory<NetworkFetcherImpl> weak_ptr_factory_{this};
};

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_NET_NETWORK_IMPL_H_
