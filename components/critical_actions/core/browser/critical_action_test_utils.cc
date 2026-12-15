// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/critical_actions/core/browser/critical_action_test_utils.h"

#include <cstddef>
#include <string>
#include <string_view>

#include "base/check_op.h"

namespace critical_actions {

std::string MakeJsonObjectOfSize(size_t total_size) {
  constexpr std::string_view kPrefix = R"({"k":")";
  constexpr std::string_view kSuffix = R"("})";
  CHECK_GE(total_size, kPrefix.size() + kSuffix.size());
  std::string result;
  result.reserve(total_size);
  result.append(kPrefix);
  result.append(total_size - kPrefix.size() - kSuffix.size(), 'a');
  result.append(kSuffix);
  return result;
}

}  // namespace critical_actions
