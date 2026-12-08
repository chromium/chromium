// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/style_image_cache.h"

#include "third_party/blink/renderer/core/loader/resource/image_resource_content.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_parameters.h"
#include "third_party/blink/renderer/platform/loader/fetch/memory_cache.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

namespace {

bool CanReuseImageContent(const ImageResourceContent& image_content,
                          FetchParameters& params) {
  if (image_content.ErrorOccurred()) {
    return false;
  }
  if (params.GetCrossOriginAttributeValue() != kCrossOriginAttributeNotSet &&
      !image_content.IsCorsSameOrigin()) {
    return false;
  }
  return true;
}

}  // namespace

ImageResourceContent* StyleImageCache::CacheImageContent(
    ResourceFetcher* fetcher,
    FetchParameters& params) {
  CHECK(!params.Url().IsNull());

  const KURL url_without_fragment =
      MemoryCache::RemoveFragmentIdentifierIfNeeded(params.Url());
  if (RuntimeEnabledFeatures::StyleImageCacheSetAfterFetchEnabled()) {
    const auto it = fetched_image_map_.find(url_without_fragment.GetString());
    if (it != fetched_image_map_.end() && it->value &&
        !it->value->ErrorOccurred()) {
      if (CanReuseImageContent(*it->value, params)) {
        return it->value.Get();
      }
    }
    // Fetch() can synchronously lay out an SVG image, which can resolve style
    // for this document and insert into fetched_image_map_. Don't hold an
    // iterator or reference into the map across it.
    ImageResourceContent* image_content =
        ImageResourceContent::Fetch(params, fetcher);
    fetched_image_map_.Set(url_without_fragment.GetString(), image_content);
    return image_content;
  }
  auto& image_content =
      fetched_image_map_.insert(url_without_fragment.GetString(), nullptr)
          .stored_value->value;
  if (!image_content || !CanReuseImageContent(*image_content, params)) {
    image_content = ImageResourceContent::Fetch(params, fetcher);
  }
  return image_content.Get();
}

void StyleImageCache::Trace(Visitor* visitor) const {
  visitor->Trace(fetched_image_map_);
}

}  // namespace blink
