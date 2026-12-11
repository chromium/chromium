// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_ANDROID_CHARACTER_FALLBACK_CACHE_ANDROID_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_ANDROID_CHARACTER_FALLBACK_CACHE_ANDROID_H_

#include <cstdint>

#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/hash_functions.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/hash_traits.h"
#include "third_party/blink/renderer/platform/wtf/text/string_hash.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_uchar.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "third_party/skia/include/core/SkTypeface.h"

namespace blink {

// Key for cached Android system font fallback lookups. Constructed via
// `MakeCharacterFallbackKey()` in font_cache_android.cc, which packs Skia
// style fields into `packed_skia_style` (never 0 or 0xFFFFFFFF), joins BCP47
// locale tags with '\n', and packs `is_serif` and `FontFallbackPriority` into
// `flags`.
struct AndroidCharacterFallbackKey {
  // Non-negative values are exact Unicode codepoints; negative values encode
  // shared script slots.
  UChar32 character = 0;
  // Valid packed styles are never 0 (empty) or 0xFFFFFFFF (deleted).
  uint32_t packed_skia_style = 0;
  String bcp47_locales;
  uint8_t flags = 0;

  friend bool operator==(const AndroidCharacterFallbackKey&,
                         const AndroidCharacterFallbackKey&) = default;
};

struct AndroidCharacterFallbackKeyHashTraits
    : GenericHashTraits<AndroidCharacterFallbackKey> {
  STATIC_ONLY(AndroidCharacterFallbackKeyHashTraits);

  static constexpr bool kEmptyValueIsZero = true;

  static uint32_t GetHash(const AndroidCharacterFallbackKey& key) {
    uint32_t hash =
        HashInts(static_cast<uint32_t>(key.character), key.packed_skia_style);
    AddIntToHash(hash, key.bcp47_locales.IsNull()
                           ? 0u
                           : blink::GetHash(key.bcp47_locales));
    AddIntToHash(hash, key.flags);
    return hash;
  }

  static bool IsEmptyValue(const AndroidCharacterFallbackKey& key) {
    return key.packed_skia_style == 0;
  }

  static AndroidCharacterFallbackKey DeletedValue() {
    // PackSkiaFontStyle clamps width >= 1 and leaves bits 26..31 clear, so 0
    // and 0xFFFFFFFF cannot collide with any valid packed style.
    static constexpr uint32_t kDeletedPackedStyle = 0xFFFFFFFFu;
    AndroidCharacterFallbackKey key;
    key.packed_skia_style = kDeletedPackedStyle;
    return key;
  }
};

struct AndroidCharacterFallbackValue {
  // For exact codepoint keys, nullptr caches a last-resort fallback hit. For
  // shared script keys, nullptr caches that no primary font was found for the
  // exemplar.
  sk_sp<SkTypeface> typeface;
  // Re-probes GMSCore emoji on cache hits so async font prefetch can upgrade
  // a missing system fallback or firmware Noto Color Emoji without re-running
  // Skia fallback scans.
  bool should_prefer_gmscore_emoji = false;
};

using AndroidCharacterFallbackCache =
    HashMap<AndroidCharacterFallbackKey,
            AndroidCharacterFallbackValue,
            AndroidCharacterFallbackKeyHashTraits>;

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_FONTS_ANDROID_CHARACTER_FALLBACK_CACHE_ANDROID_H_
