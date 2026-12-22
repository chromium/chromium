// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_conversation_util.h"

#include <optional>
#include <string_view>

#include "base/notreached.h"
#include "components/actor/core/task_source_info.h"

namespace glic {

std::optional<std::string_view> GetGeminiConversationId(
    const actor::TaskSourceInfo& source_info) {
  if (!source_info.conversation.has_value()) {
    return std::nullopt;
  }
  switch (source_info.conversation->provider) {
    case actor::TaskSourceInfo::Conversation::Provider::kGemini:
      return actor::GetConversationId(source_info);
  }
  NOTREACHED();
}

}  // namespace glic
