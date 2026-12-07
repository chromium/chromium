// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_DISCARDS_SITE_DATA_PROVIDER_IMPL_H_
#define CHROME_BROWSER_UI_WEBUI_DISCARDS_SITE_DATA_PROVIDER_IMPL_H_

#include <memory>

#include "base/containers/flat_map.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/webui/discards/site_data.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace performance_manager {
class SiteDataReader;
}  // namespace performance_manager

// Services `receiver` with the site data of `browser_context`, which must
// outlive this object.
class SiteDataProviderImpl : public discards::mojom::SiteDataProvider {
 public:
  SiteDataProviderImpl(
      mojo::PendingReceiver<discards::mojom::SiteDataProvider> receiver,
      content::BrowserContext* browser_context);
  ~SiteDataProviderImpl() override;
  SiteDataProviderImpl(const SiteDataProviderImpl& other) = delete;
  SiteDataProviderImpl& operator=(const SiteDataProviderImpl&) = delete;

  void GetSiteDataArray(
      const std::vector<std::string>& explicitly_requested_origins,
      GetSiteDataArrayCallback callback) override;
  void GetSiteDataDatabaseSize(
      GetSiteDataDatabaseSizeCallback callback) override;

 private:
  using SiteDataReader = performance_manager::SiteDataReader;
  using OriginToReaderMap =
      base::flat_map<std::string, std::unique_ptr<SiteDataReader>>;

  // This map pins requested readers and their associated data in memory until
  // after the next read finishes. This is necessary to allow the database reads
  // to go through and populate the requested entries.
  OriginToReaderMap requested_origins_;

  const raw_ref<content::BrowserContext> browser_context_;

  mojo::Receiver<discards::mojom::SiteDataProvider> receiver_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_DISCARDS_SITE_DATA_PROVIDER_IMPL_H_
