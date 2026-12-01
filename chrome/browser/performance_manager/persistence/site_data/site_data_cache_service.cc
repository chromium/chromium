// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/performance_manager/persistence/site_data/site_data_cache_service.h"

#include <utility>
#include <vector>

#include "base/check.h"
#include "base/run_loop.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/incognito_helpers.h"
#include "chrome/browser/profiles/profile.h"
#include "components/performance_manager/persistence/site_data/non_recording_site_data_cache.h"
#include "components/performance_manager/persistence/site_data/site_data_cache_impl.h"
#include "components/performance_manager/persistence/site_data/site_data_cache_registry.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"

namespace performance_manager {

SiteDataCacheService::SiteDataCacheService(
    content::BrowserContext* browser_context)
    : browser_context_id_(browser_context->UniqueToken()) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);

  if (browser_context->IsOffTheRecord()) {
    SiteDataCache* parent_cache = SiteDataCacheRegistry::Get(
        GetBrowserContextRedirectedInIncognito(browser_context)->UniqueToken());
    CHECK(parent_cache);
    cache_ = std::make_unique<NonRecordingSiteDataCache>(*parent_cache);
  } else {
    auto recording_cache =
        std::make_unique<SiteDataCacheImpl>(browser_context->GetPath());
    recording_cache_ = recording_cache.get();
    cache_ = std::move(recording_cache);
  }
  SiteDataCacheRegistry::Register(browser_context_id_, cache_.get());

  history::HistoryService* history =
      HistoryServiceFactory::GetForProfileWithoutCreating(
          Profile::FromBrowserContext(browser_context));
  if (history) {
    history_observation_.Observe(history);
  }
}

SiteDataCacheService::~SiteDataCacheService() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  SiteDataCacheRegistry::Unregister(browser_context_id_);
}

bool SiteDataCacheService::IsDataCacheRecordingForTesting() const {
  return cache_->IsRecording();
}

void SiteDataCacheService::WaitUntilCacheInitializedForTesting() {
  CHECK(recording_cache_);
  base::RunLoop run_loop;
  recording_cache_->SetInitializationCallbackForTesting(  // IN-TEST
      run_loop.QuitClosure());
  run_loop.Run();
}

void SiteDataCacheService::SetCacheForTesting(
    std::unique_ptr<SiteDataCacheImpl> cache) {
  SiteDataCacheRegistry::Unregister(browser_context_id_);
  recording_cache_ = cache.get();
  cache_ = std::move(cache);
  SiteDataCacheRegistry::Register(browser_context_id_, cache_.get());
}

void SiteDataCacheService::OnHistoryDeletions(
    history::HistoryService* history_service,
    const history::DeletionInfo& deletion_info) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (!recording_cache_) {
    return;
  }

  if (deletion_info.IsAllHistory()) {
    ClearAllSiteData();
    return;
  }

  std::vector<url::Origin> origins_to_remove;

  for (const auto& it : deletion_info.deleted_urls_origin_map()) {
    const url::Origin origin = url::Origin::Create(it.first);
    const int remaining_visits_in_history = it.second.first;

    // If the origin is no longer exists in history, clear the site data.
    CHECK_GE(remaining_visits_in_history, 0, base::NotFatalUntil::M163);
    if (remaining_visits_in_history == 0) {
      origins_to_remove.emplace_back(origin);
    }
  }

  if (!origins_to_remove.empty()) {
    recording_cache_->ClearSiteDataForOrigins(origins_to_remove);
  }
}

void SiteDataCacheService::HistoryServiceBeingDeleted(
    history::HistoryService* history_service) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  CHECK(history_observation_.IsObservingSource(history_service),
        base::NotFatalUntil::M163);
  history_observation_.Reset();
}

void SiteDataCacheService::ClearAllSiteData() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (recording_cache_) {
    recording_cache_->ClearAllSiteData();
  }
}

}  // namespace performance_manager
