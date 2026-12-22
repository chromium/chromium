// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/fenced_frame/fenced_frame_config.h"

namespace blink {

// static
FencedFrameConfig* FencedFrameConfig::Create(
    const KURL url,
    std::optional<KURL> urn_uuid,
    std::optional<gfx::Size> container_size,
    std::optional<gfx::Size> content_size,
    AttributeVisibility url_visibility,
    bool freeze_initial_size) {
  return MakeGarbageCollected<FencedFrameConfig>(url, urn_uuid, container_size,
                                                 content_size, url_visibility,
                                                 freeze_initial_size);
}

FencedFrameConfig::FencedFrameConfig(const KURL url,
                                     std::optional<KURL> urn_uuid,
                                     std::optional<gfx::Size> container_size,
                                     std::optional<gfx::Size> content_size,
                                     AttributeVisibility url_visibility,
                                     bool freeze_initial_size)
    : url_(url),
      url_attribute_visibility_(url_visibility),
      urn_uuid_(urn_uuid),
      container_size_(container_size),
      content_size_(content_size),
      deprecated_should_freeze_initial_size_(freeze_initial_size) {}

V8UnionOpaquePropertyOrUSVString* FencedFrameConfig::url() const {
  return Get<Attribute::kURL>();
}

}  // namespace blink
