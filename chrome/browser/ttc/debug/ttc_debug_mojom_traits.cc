// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/debug/ttc_debug_mojom_traits.h"

#include "mojo/public/cpp/base/time_mojom_traits.h"

namespace mojo {

namespace {

using Session = ttc::TtcDebugSession;

}  // namespace

// static
bool StructTraits<ttc_debug::mojom::TabSnapshotDataView, Session::TabSnapshot>::
    Read(ttc_debug::mojom::TabSnapshotDataView data, TabSnapshot* out) {
  if (!data.ReadUrl(&out->url) || !data.ReadTitle(&out->title)) {
    return false;
  }
  out->tab_id = data.tab_id();
  out->visible = data.visible();
  out->active_in_window = data.active_in_window();
  return true;
}

// static
bool StructTraits<ttc_debug::mojom::ToolCallDataView, Session::ToolCall>::Read(
    ttc_debug::mojom::ToolCallDataView data,
    ToolCall* out) {
  if (!data.ReadCallId(&out->call_id) || !data.ReadName(&out->name) ||
      !data.ReadArgumentsJson(&out->arguments_json) ||
      !data.ReadReceivedTime(&out->received_time) ||
      !data.ReadDispatchedTime(&out->dispatched_time) ||
      !data.ReadFinishedTime(&out->finished_time) ||
      !data.ReadResponseSentTime(&out->response_sent_time) ||
      !data.ReadStatus(&out->status) || !data.ReadEffect(&out->effect) ||
      !data.ReadEffectDetail(&out->effect_detail) ||
      !data.ReadTargetBefore(&out->target_before) ||
      !data.ReadTargetAfter(&out->target_after) ||
      !data.ReadResultCode(&out->result_code) ||
      !data.ReadResultMessage(&out->result_message) ||
      !data.ReadResponseJson(&out->response_json) ||
      !data.ReadActorSteps(&out->actor_steps)) {
    return false;
  }
  out->id = data.id();
  out->turn_index = data.turn_index();
  out->response_dropped = data.response_dropped();
  out->model_followed_up = data.model_followed_up();
  out->text_dropped = data.text_dropped();
  return true;
}

}  // namespace mojo
