// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/performance_manager/persistence/site_data/site_data_cache_service.h"

#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/types/pass_key.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/performance_manager/persistence/site_data/site_data_cache_service_factory.h"
#include "chrome/browser/profiles/incognito_helpers.h"
#include "chrome/browser/profiles/profile.h"
#include "components/performance_manager/persistence/site_data/site_data_cache_factory.h"
#include "components/performance_manager/persistence/site_data/site_data_cache_impl.h"
#include "components/performance_manager/public/performance_manager.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"

namespace performance_manager {

class GraphImpl;
using PassKey = base::PassKey<SiteDataCacheService>;

SiteDataCacheService::SiteDataCacheService(
    content::BrowserContext* browser_context)
    : browser_context_(browser_context) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  SiteDataCacheServiceFactory::GetInstance()->OnBeforeServiceCreated(PassKey());

  std::optional<base::UnguessableToken> parent_context_id;
  if (browser_context->IsOffTheRecord()) {
    content::BrowserContext* parent_context =
        GetBrowserContextRedirectedInIncognito(browser_context);
    parent_context_id = parent_context->UniqueToken();
  }

  // Creates the real cache on the SiteDataCache's sequence.
  SiteDataCacheServiceFactory::GetInstance()
      ->cache_factory()
      ->OnBrowserContextCreated(browser_context->UniqueToken(),
                                browser_context->GetPath(), parent_context_id);

  history::HistoryService* history =
      HistoryServiceFactory::GetForProfileWithoutCreating(
          Profile::FromBrowserContext(browser_context_));
  if (history) {
    history_observation_.Observe(history);
  }
}

SiteDataCacheService::~SiteDataCacheService() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  SiteDataCacheServiceFactory::GetInstance()
      ->cache_factory()
      ->OnBrowserContextDestroyed(browser_context_->UniqueToken());
  SiteDataCacheServiceFactory::GetInstance()->OnServiceDestroyed(PassKey());
}

bool SiteDataCacheService::IsDataCacheRecordingForTesting() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  return SiteDataCacheServiceFactory::GetInstance()
      ->cache_factory()
      ->IsDataCacheRecordingForTesting(  // IN-TEST
          browser_context_->UniqueToken());
}

void SiteDataCacheService::WaitUntilCacheInitializedForTesting() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  base::RunLoop run_loop;

  auto* cache =
      SiteDataCacheServiceFactory::GetInstance()
          ->cache_factory()
          ->GetDataCacheForBrowserContext(browser_context_->UniqueToken());
  if (cache->IsRecording()) {
    static_cast<SiteDataCacheImpl*>(cache)
        ->SetInitializationCallbackForTesting(  // IN-TEST
            run_loop.QuitClosure());
  }
  run_loop.Run();
}

void SiteDataCacheService::OnHistoryDeletions(
    history::HistoryService* history_service,
    const history::DeletionInfo& deletion_info) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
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

  if (origins_to_remove.empty()) {
    return;
  }

  auto* cache =
      SiteDataCacheServiceFactory::GetInstance()
          ->cache_factory()
          ->GetDataCacheForBrowserContext(browser_context_->UniqueToken());
  if (cache->IsRecording()) {
    static_cast<SiteDataCacheImpl*>(cache)->ClearSiteDataForOrigins(
        origins_to_remove);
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

  auto* cache =
      SiteDataCacheServiceFactory::GetInstance()
          ->cache_factory()
          ->GetDataCacheForBrowserContext(browser_context_->UniqueToken());
  if (cache->IsRecording()) {
    static_cast<SiteDataCacheImpl*>(cache)->ClearAllSiteData();
  }
}

}  // namespace performance_manager
