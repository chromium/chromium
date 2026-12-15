// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CRITICAL_ACTIONS_CORE_BROWSER_CRITICAL_ACTION_TEST_UTILS_H_
#define COMPONENTS_CRITICAL_ACTIONS_CORE_BROWSER_CRITICAL_ACTION_TEST_UTILS_H_

#include <cstddef>
#include <string>

namespace critical_actions {

// Builds a valid RFC-8259 JSON object string `{"k":"aaa..."}` of exact byte
// length `total_size` (which must be at least 8 bytes).
std::string MakeJsonObjectOfSize(size_t total_size);

}  // namespace critical_actions

#endif  // COMPONENTS_CRITICAL_ACTIONS_CORE_BROWSER_CRITICAL_ACTION_TEST_UTILS_H_
