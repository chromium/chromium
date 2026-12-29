// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/critical_actions/core/browser/critical_action_history_utils.h"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/critical_actions/core/browser/critical_action_types.h"

namespace critical_actions {

namespace {

constexpr char kWebMcpToolNameKey[] = "tool_name";
constexpr char kWebMcpToolTitleKey[] = "tool_title";

// Extracts a tool identifier from WebMCP tool metadata so distinct tools are
// not deduplicated against each other within the tolerance window.
std::string GetWebMcpToolKey(const CriticalActionEntry& action) {
  if (action.action_type != ActionType::kWebMcpTool ||
      action.metadata.empty()) {
    return {};
  }
  std::optional<base::DictValue> parsed =
      base::JSONReader::ReadDict(action.metadata, base::JSON_PARSE_RFC);
  if (!parsed) {
    return {};
  }
  if (std::optional<std::string_view> name =
          parsed->FindStr(kWebMcpToolNameKey);
      name && !name->empty()) {
    return std::string(*name);
  }
  if (std::optional<std::string_view> title =
          parsed->FindStr(kWebMcpToolTitleKey);
      title && !title->empty()) {
    return std::string(*title);
  }
  return {};
}

struct ActionGroupKey {
  std::string_view conversation_id;
  std::string_view actor_task_id;
  int64_t visit_id;
  ActionType action_type;
  std::string web_mcp_tool_name;
  auto operator<=>(const ActionGroupKey&) const = default;
};

}  // namespace

CriticalActionsByVisitId GroupCriticalActionsByVisitId(
    const std::vector<CriticalActionEntry>& raw_actions,
    base::TimeDelta dedup_tolerance) {
  CHECK(std::ranges::is_sorted(raw_actions, std::ranges::greater{},
                               &CriticalActionEntry::timestamp));

  CriticalActionsByVisitId result;
  if (raw_actions.empty()) {
    return result;
  }

  struct GroupState {
    base::Time latest_time;
    // Index of the kept action in `result[visit_id]`.
    size_t index = 0;
  };
  // String views in keys borrow from `raw_actions`, which outlives this map.
  base::flat_map<ActionGroupKey, GroupState> groups;
  for (const CriticalActionEntry& action : raw_actions) {
    if (action.action_type == ActionType::kUnknown) {
      continue;
    }

    ActionGroupKey key{.conversation_id = action.conversation_id,
                       .actor_task_id = action.actor_task_id,
                       .visit_id = action.visit_id,
                       .action_type = action.action_type,
                       .web_mcp_tool_name = GetWebMcpToolKey(action)};

    auto it = groups.find(key);

    // The database returns actions sorted by timestamp DESC (latest first).
    // A subsequent action falls into the tolerance window of the previous
    // action if its timestamp is greater than or equal to the
    // (last_accepted_timestamp - dedup_tolerance).
    if (it != groups.end() &&
        action.timestamp >= (it->second.latest_time - dedup_tolerance)) {
      // Duplicate: skip it, but keep its granular form fill attributes on the
      // kept action.
      if (IsGranularFormFill(action.action_type)) {
        result[action.visit_id][it->second.index].AddFormFillTypes(
            action.GetFormFillTypes());
      }
      continue;
    }

    // Remember where `action` lands, so later duplicates can merge into it.
    std::vector<CriticalActionEntry>& visit_actions = result[action.visit_id];
    groups.insert_or_assign(std::move(key),
                            GroupState{.latest_time = action.timestamp,
                                       .index = visit_actions.size()});
    visit_actions.push_back(action);
  }

  return result;
}

std::optional<std::string> PickChatLinkoutActionId(
    base::span<const CriticalActionEntry> actions,
    bool prefer_conversation_anchor) {
  std::optional<std::string_view> fallback_id;
  for (const CriticalActionEntry& action : actions) {
    if (action.critical_action_id.empty() || action.conversation_id.empty()) {
      continue;
    }
    if (!prefer_conversation_anchor) {
      return action.critical_action_id;
    }
    if (!action.conversation_anchor_id.empty()) {
      return action.critical_action_id;
    }
    if (!fallback_id.has_value()) {
      fallback_id = action.critical_action_id;
    }
  }
  if (fallback_id.has_value()) {
    return std::string(*fallback_id);
  }
  return std::nullopt;
}

}  // namespace critical_actions
