// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_BROWSING_DATA_CLEAR_SITE_DATA_UTILS_INTERNAL_H_
#define CONTENT_BROWSER_BROWSING_DATA_CLEAR_SITE_DATA_UTILS_INTERNAL_H_

#include <optional>
#include <set>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "content/public/browser/clear_site_data_utils.h"
#include "net/cookies/cookie_partition_key.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"

namespace url {
class Origin;
}  // namespace url

namespace content {

class BrowserContext;
class StoragePartitionConfig;

// Same as `ClearSiteData()`, but also accepts `storage_partition_unknown`. Set
// it (with `storage_key` == `std::nullopt`) when it's unknown whether the
// response was received in a first- or third-party context, to skip data that
// is only cleared in first-party contexts (e.g. client hints).
void ClearSiteDataInternal(
    base::WeakPtr<BrowserContext> browser_context,
    std::optional<StoragePartitionConfig> storage_partition_config,
    const url::Origin& origin,
    ClearSiteDataTypeSet clear_site_data_types,
    const std::set<std::string>& storage_buckets_to_remove,
    bool avoid_closing_connections,
    std::optional<net::CookiePartitionKey> cookie_partition_key,
    std::optional<blink::StorageKey> storage_key,
    bool storage_partition_unknown,
    bool partitioned_state_allowed_only,
    base::OnceClosure callback);

}  // namespace content

#endif  // CONTENT_BROWSER_BROWSING_DATA_CLEAR_SITE_DATA_UTILS_INTERNAL_H_
