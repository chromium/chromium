// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_FONT_DATA_LOOKUP_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_FONT_DATA_LOOKUP_H_

#include <stdint.h>

namespace blink {

// Controls whether a font query is allowed to resolve font data that is not
// already cached.
enum class FontDataLookup : uint8_t {
  // Resolve font data if needed. This can do a synchronous FontCache lookup
  // (and platform font manager setup) and can start a web font load.
  kLoadIfNeeded,
  // Only use font data that is already cached on the Font's fallback list.
  // Never starts a FontCache lookup or a font load.
  kCachedOnly,
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_FONT_DATA_LOOKUP_H_
