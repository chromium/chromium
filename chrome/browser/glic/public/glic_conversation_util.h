// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_GLIC_CONVERSATION_UTIL_H_
#define CHROME_BROWSER_GLIC_PUBLIC_GLIC_CONVERSATION_UTIL_H_

#include <optional>
#include <string_view>

#include "base/compiler_specific.h"

namespace actor {
struct TaskSourceInfo;
}  // namespace actor

namespace glic {

// Returns the Gemini conversation ID from `source_info` if present and
// non-empty, or std::nullopt otherwise.
std::optional<std::string_view> GetGeminiConversationId(
    const actor::TaskSourceInfo& source_info LIFETIME_BOUND);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_PUBLIC_GLIC_CONVERSATION_UTIL_H_
