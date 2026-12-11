// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_WTF_TEXT_STRING_SPLIT_INTERNAL_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_WTF_TEXT_STRING_SPLIT_INTERNAL_H_

#include <optional>
#include <type_traits>

#include "third_party/blink/renderer/platform/wtf/forward.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink::string_internal {

template <typename Finder>
concept SplitFinder = requires(Finder& finder,
                               const StringView& s,
                               wtf_size_t pos) {
  requires std::is_same_v<decltype(finder(s, pos)), std::optional<wtf_size_t>>;
};

template <bool allow_empty_entries, typename StringType, typename FinderType>
Vector<StringType> SplitByFinder(const StringType& input, FinderType& finder) {
  Vector<StringType> result;
  using size_type = typename StringType::size_type;
  const size_type length = input.length();
  if (length == 0) {
    if constexpr (allow_empty_entries) {
      result.push_back(input);
    }
    return result;
  }

  const StringView& input_view = input;
  size_type start_pos = 0;
  size_type current_pos = 0;

  while (current_pos < length) {
    auto separator_length = finder(input_view, current_pos);
    if (separator_length) {
      if (allow_empty_entries || start_pos != current_pos) {
        result.push_back(input.substr(start_pos, current_pos - start_pos));
      }
      if (*separator_length == 0) {
        start_pos = current_pos;
        current_pos++;
      } else {
        current_pos += *separator_length;
        start_pos = current_pos;
      }
    } else {
      current_pos++;
    }
  }

  if (allow_empty_entries || start_pos != length) {
    result.push_back(input.substr(start_pos));
  }

  return result;
}

}  // namespace blink::string_internal

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_WTF_TEXT_STRING_SPLIT_INTERNAL_H_
