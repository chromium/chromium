// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/persist_tab_context/model/page_content_cache_service.h"

#import <utility>

#import "base/check.h"
#import "base/feature_list.h"
#import "base/files/file_util.h"
#import "base/functional/bind.h"
#import "base/task/task_traits.h"
#import "base/task/thread_pool.h"
#import "components/page_content_annotations/core/page_content_annotations_features.h"
#import "components/page_content_annotations/core/page_content_cache.h"
#import "ios/chrome/browser/intelligence/features/features.h"

namespace {

// Returns true if the SQLite-backed `PageContentCache` should be initialized.
bool IsPageContentCacheEnabled() {
  return base::FeatureList::IsEnabled(
             page_content_annotations::features::kPageContentCache) &&
         IsPersistTabContextEnabled() &&
         GetPersistTabContextStorageType() == PersistTabStorageType::kSQLite;
}

}  // namespace

PageContentCacheService::PageContentCacheService(
    os_crypt_async::OSCryptAsync* os_crypt_async,
    const base::FilePath& storage_path,
    base::TimeDelta max_context_age) {
  if (!IsPageContentCacheEnabled()) {
    return;
  }

  // Post a task to create the directory on a background thread.
  // When done, initialize the cache on the UI thread.
  base::ThreadPool::PostTaskAndReply(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(
          ^(base::FilePath path) {
            if (!base::DirectoryExists(path)) {
              base::CreateDirectory(path);
            }
          },
          storage_path),
      base::BindOnce(&PageContentCacheService::InitializePageContentCache,
                     weak_ptr_factory_.GetWeakPtr(), os_crypt_async,
                     storage_path, max_context_age));
}

PageContentCacheService::~PageContentCacheService() = default;

void PageContentCacheService::InitializePageContentCache(
    os_crypt_async::OSCryptAsync* os_crypt_async,
    const base::FilePath& storage_path,
    base::TimeDelta max_context_age) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Now that the directory exists, we can safely create the cache.
  page_content_cache_ =
      std::make_unique<page_content_annotations::PageContentCache>(
          os_crypt_async, storage_path, max_context_age);
  std::vector<base::OnceClosure> callbacks =
      std::move(pending_delete_callbacks_);
  for (base::OnceClosure& callback : callbacks) {
    page_content_cache_->DeleteAllEntries(std::move(callback));
  }
}

void PageContentCacheService::GetPageContentForTab(
    int64_t tab_id,
    GetPageContentCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsCacheInitialized()) {
    page_content_cache_->GetPageContentForTab(tab_id, std::move(callback));
  } else {
    std::move(callback).Run(std::nullopt);
  }
}

void PageContentCacheService::CachePageContent(
    int64_t tab_id,
    const GURL& url,
    base::Time visit_timestamp,
    base::Time extraction_timestamp,
    optimization_guide::proto::PageContext page_context) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsCacheInitialized()) {
    page_content_cache_->CachePageContent(tab_id, url, visit_timestamp,
                                          extraction_timestamp,
                                          std::move(page_context));
  }
}

void PageContentCacheService::RemovePageContentForTab(int64_t tab_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsCacheInitialized()) {
    page_content_cache_->RemovePageContentForTab(tab_id);
  }
}

void PageContentCacheService::DeleteAllEntries(base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);
  if (IsCacheInitialized()) {
    page_content_cache_->DeleteAllEntries(std::move(callback));
    return;
  }
  // When enabled, storage directory creation is still in flight; queue
  // `callback` so `InitializePageContentCache()` forwards the deletion once
  // `page_content_cache_` exists.
  if (IsPageContentCacheEnabled()) {
    pending_delete_callbacks_.push_back(std::move(callback));
    return;
  }
  // Cache is disabled (or using filesystem storage), so
  // `InitializePageContentCache()` will never run. Invoke `callback`
  // immediately so callers waiting on completion (e.g. `BrowsingDataRemover`)
  // do not hang.
  std::move(callback).Run();
}

void PageContentCacheService::GetAllTabIds(
    base::OnceCallback<void(std::vector<int64_t>)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsCacheInitialized()) {
    page_content_cache_->GetAllTabIds(std::move(callback));
  } else {
    std::move(callback).Run({});
  }
}

void PageContentCacheService::RunCleanUpTasksWithActiveTabs(
    const std::set<int64_t>& all_active_tab_ids) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsCacheInitialized()) {
    page_content_cache_->RunCleanUpTasksWithActiveTabs(all_active_tab_ids);
  }
}

bool PageContentCacheService::IsCacheInitialized() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return page_content_cache_ != nullptr;
}
