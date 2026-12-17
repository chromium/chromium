// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_TEXT_TAB_SIZE_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_TEXT_TAB_SIZE_H_

#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace blink {

enum class TabSizeValueType { kLength, kSpace };

struct TabSize {
  DISALLOW_NEW();
  TabSize(float num_or_length,
          TabSizeValueType is_spaces = TabSizeValueType::kSpace)
      : float_value_(num_or_length),
        is_spaces_(static_cast<uint32_t>(is_spaces)) {}

  bool IsSpaces() const { return is_spaces_; }

  float GetPixelSize(float space_width,
                     float letter_spacing = 0.0f,
                     float word_spacing = 0.0f) const {
    return is_spaces_
               ? float_value_ * (space_width + letter_spacing + word_spacing)
               : float_value_;
  }

  float float_value_;
  uint32_t is_spaces_ : 1;

  friend bool operator==(const TabSize&, const TabSize&) = default;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_TEXT_TAB_SIZE_H_
