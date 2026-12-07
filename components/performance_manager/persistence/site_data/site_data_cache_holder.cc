// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/performance_manager/persistence/site_data/site_data_cache_holder.h"

#include <memory>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/memory/raw_ref.h"
#include "base/supports_user_data.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"

namespace performance_manager {

namespace {

const void* const kSiteDataCacheUserDataKey = &kSiteDataCacheUserDataKey;

class SiteDataCacheUserData : public base::SupportsUserData::Data {
 public:
  explicit SiteDataCacheUserData(SiteDataCache* cache)
      : cache_(CHECK_DEREF(cache)) {}
  ~SiteDataCacheUserData() override = default;

  SiteDataCache* cache() { return &cache_.get(); }

 private:
  const raw_ref<SiteDataCache> cache_;
};

SiteDataCacheUserData* GetUserData(content::BrowserContext* browser_context) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  CHECK(browser_context);
  return static_cast<SiteDataCacheUserData*>(
      browser_context->GetUserData(kSiteDataCacheUserDataKey));
}

}  // namespace

// static
void SiteDataCacheHolder::Set(content::BrowserContext* browser_context,
                              SiteDataCache* cache) {
  CHECK(cache);
  CHECK(!GetUserData(browser_context));
  browser_context->SetUserData(kSiteDataCacheUserDataKey,
                               std::make_unique<SiteDataCacheUserData>(cache));
}

// static
void SiteDataCacheHolder::Clear(content::BrowserContext* browser_context) {
  CHECK(GetUserData(browser_context));
  browser_context->RemoveUserData(kSiteDataCacheUserDataKey);
}

// static
SiteDataCache* SiteDataCacheHolder::Get(
    content::BrowserContext* browser_context) {
  SiteDataCacheUserData* user_data = GetUserData(browser_context);
  return user_data ? user_data->cache() : nullptr;
}

}  // namespace performance_manager
