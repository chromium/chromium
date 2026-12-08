// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_CRX_DOWNLOADER_FACTORY_H_
#define CHROME_UPDATER_CRX_DOWNLOADER_FACTORY_H_

#include <optional>
#include <utility>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "components/update_client/crx_downloader_factory.h"

namespace updater {

// Returns the updater's CRX downloader factory, passing `download_cache_root`
// to `update_client::MakeCrxDownloaderFactory()`. Reimplement this function to
// provide a different download stack.
inline scoped_refptr<update_client::CrxDownloaderFactory>
MakeCrxDownloaderFactory(
    scoped_refptr<update_client::NetworkFetcherFactory> network_fetcher_factory,
    std::optional<base::FilePath> download_cache_root) {
  return update_client::MakeCrxDownloaderFactory(
      std::move(network_fetcher_factory), std::move(download_cache_root));
}

}  // namespace updater

#endif  // CHROME_UPDATER_CRX_DOWNLOADER_FACTORY_H_
