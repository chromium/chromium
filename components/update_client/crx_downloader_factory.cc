// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/crx_downloader_factory.h"

#include <optional>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "components/update_client/crx_downloader.h"
#include "components/update_client/network.h"
#include "components/update_client/task_traits.h"
#include "components/update_client/url_fetcher_downloader.h"

#if BUILDFLAG(IS_WIN)
#include "components/update_client/background_downloader_win.h"
#include "components/update_client/delivery_optimization_downloader_win.h"
#elif BUILDFLAG(IS_MAC)
#include "components/update_client/background_downloader_mac.h"
#endif

namespace update_client {
namespace {

class CrxDownloaderFactoryChromium : public CrxDownloaderFactory {
 public:
  explicit CrxDownloaderFactoryChromium(
      scoped_refptr<NetworkFetcherFactory> network_fetcher_factory,
      std::optional<base::FilePath> download_cache_root)
      : network_fetcher_factory_(std::move(network_fetcher_factory)),
        download_cache_root_(std::move(download_cache_root)) {
#if BUILDFLAG(IS_MAC)
    if (download_cache_root_) {
      background_sequence_ = base::ThreadPool::CreateSequencedTaskRunner(
          kTaskTraitsBackgroundDownloader);
      background_downloader_shared_session_ =
          MakeBackgroundDownloaderSharedSession(background_sequence_,
                                                *download_cache_root_);
    }
#endif
  }

  // Overrides for CrxDownloaderFactory.
  scoped_refptr<CrxDownloader> MakeCrxDownloader(
      const std::string& app_id,
      const std::string& prod_id,
      bool background_download_enabled,
      bool allow_updates_on_metered_connection) const override;

 private:
  ~CrxDownloaderFactoryChromium() override = default;

  scoped_refptr<NetworkFetcherFactory> network_fetcher_factory_;
  std::optional<base::FilePath> download_cache_root_;
#if BUILDFLAG(IS_MAC)
  scoped_refptr<base::SequencedTaskRunner> background_sequence_;
  scoped_refptr<BackgroundDownloaderSharedSession>
      background_downloader_shared_session_;
#endif
};

scoped_refptr<CrxDownloader> CrxDownloaderFactoryChromium::MakeCrxDownloader(
    const std::string& app_id,
    const std::string& prod_id,
    bool background_download_enabled,
    [[maybe_unused]] bool allow_updates_on_metered_connection) const {
  scoped_refptr<CrxDownloader> url_fetcher_downloader =
      base::MakeRefCounted<UrlFetcherDownloader>(
          nullptr, network_fetcher_factory_, app_id, prod_id,
          download_cache_root_);
  if (background_download_enabled) {
#if BUILDFLAG(IS_MAC)
    return base::MakeRefCounted<BackgroundDownloader>(
        url_fetcher_downloader, background_downloader_shared_session_,
        background_sequence_);
#elif BUILDFLAG(IS_WIN)
    scoped_refptr<CrxDownloader> bits_downloader =
        base::MakeRefCounted<BackgroundDownloader>(
            url_fetcher_downloader, prod_id,
            allow_updates_on_metered_connection);
    if (base::FeatureList::IsEnabled(kDeliveryOptimizationDownloader)) {
      // Delivery Optimization -> BITS -> URL fetcher. If DO is unavailable
      // on the host, the DO downloader fails fast and the download falls
      // through to BITS.
      return base::MakeRefCounted<DeliveryOptimizationDownloader>(
          bits_downloader, prod_id, allow_updates_on_metered_connection);
    }
    return bits_downloader;
#endif
  }

  return url_fetcher_downloader;
}

}  // namespace

scoped_refptr<CrxDownloaderFactory> MakeCrxDownloaderFactory(
    scoped_refptr<NetworkFetcherFactory> network_fetcher_factory,
    std::optional<base::FilePath> download_cache_root) {
  return base::MakeRefCounted<CrxDownloaderFactoryChromium>(
      std::move(network_fetcher_factory), std::move(download_cache_root));
}

}  // namespace update_client
