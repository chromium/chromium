// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_DEBUG_TTC_DEBUG_MOJOM_TRAITS_H_
#define CHROME_BROWSER_TTC_DEBUG_TTC_DEBUG_MOJOM_TRAITS_H_

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "base/time/time.h"
#include "chrome/browser/ttc/debug/ttc_debug.mojom-shared.h"
#include "chrome/browser/ttc/debug/ttc_debug_session.h"
#include "mojo/public/cpp/bindings/struct_traits.h"

// Maps the tool call structs of ttc_debug.mojom to the types of the debug
// record (TtcDebugSession), so that tool calls are sent as the record holds
// them, without a copy in between.
// TODO(crbug.com/589848044): Map the other types of the mojom as well, and
// drop their conversions in TtcDebugPageHandler.

namespace mojo {

template <>
struct StructTraits<ttc_debug::mojom::TabSnapshotDataView,
                    ttc::TtcDebugSession::TabSnapshot> {
  using TabSnapshot = ttc::TtcDebugSession::TabSnapshot;

  static std::optional<int32_t> tab_id(const TabSnapshot& tab) {
    return tab.tab_id;
  }
  static const std::string& url(const TabSnapshot& tab) { return tab.url; }
  static const std::string& title(const TabSnapshot& tab) { return tab.title; }
  static bool visible(const TabSnapshot& tab) { return tab.visible; }
  static bool active_in_window(const TabSnapshot& tab) {
    return tab.active_in_window;
  }
  static bool Read(ttc_debug::mojom::TabSnapshotDataView data,
                   TabSnapshot* out);
};

template <>
struct StructTraits<ttc_debug::mojom::ToolCallDataView,
                    ttc::TtcDebugSession::ToolCall> {
  using ToolCall = ttc::TtcDebugSession::ToolCall;

  static int32_t id(const ToolCall& call) { return call.id; }
  static const std::string& call_id(const ToolCall& call) {
    return call.call_id;
  }
  static const std::string& name(const ToolCall& call) { return call.name; }
  static const std::string& arguments_json(const ToolCall& call) {
    return call.arguments_json;
  }
  static int32_t turn_index(const ToolCall& call) { return call.turn_index; }
  static base::TimeDelta received_time(const ToolCall& call) {
    return call.received_time;
  }
  static std::optional<base::TimeDelta> dispatched_time(const ToolCall& call) {
    return call.dispatched_time;
  }
  static std::optional<base::TimeDelta> finished_time(const ToolCall& call) {
    return call.finished_time;
  }
  static std::optional<base::TimeDelta> response_sent_time(
      const ToolCall& call) {
    return call.response_sent_time;
  }
  static ttc_debug::mojom::ToolStatus status(const ToolCall& call) {
    return call.status;
  }
  static ttc_debug::mojom::ToolEffect effect(const ToolCall& call) {
    return call.effect;
  }
  static const std::string& effect_detail(const ToolCall& call) {
    return call.effect_detail;
  }
  static const std::optional<ttc::TtcDebugSession::TabSnapshot>& target_before(
      const ToolCall& call) {
    return call.target_before;
  }
  static const std::optional<ttc::TtcDebugSession::TabSnapshot>& target_after(
      const ToolCall& call) {
    return call.target_after;
  }
  static const std::string& result_code(const ToolCall& call) {
    return call.result_code;
  }
  static const std::string& result_message(const ToolCall& call) {
    return call.result_message;
  }
  static const std::string& response_json(const ToolCall& call) {
    return call.response_json;
  }
  static bool response_dropped(const ToolCall& call) {
    return call.response_dropped;
  }
  static const std::vector<std::string>& actor_steps(const ToolCall& call) {
    return call.actor_steps;
  }
  static bool model_followed_up(const ToolCall& call) {
    return call.model_followed_up;
  }
  static bool text_dropped(const ToolCall& call) { return call.text_dropped; }
  static bool Read(ttc_debug::mojom::ToolCallDataView data, ToolCall* out);
};

}  // namespace mojo

#endif  // CHROME_BROWSER_TTC_DEBUG_TTC_DEBUG_MOJOM_TRAITS_H_
