// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/buckets/bucket_utils.h"

#include <algorithm>
#include <string_view>

namespace blink {

bool IsValidCustomBucketName(std::string_view name) {
  auto is_lower_or_digit = [](char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
  };
  if (name.empty() || name.length() >= 64 || !is_lower_or_digit(name[0])) {
    return false;
  }
  return std::ranges::all_of(name.substr(1), [&](char ch) {
    return is_lower_or_digit(ch) || ch == '_' || ch == '-';
  });
}

}  // namespace blink
