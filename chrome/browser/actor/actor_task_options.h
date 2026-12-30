// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ACTOR_TASK_OPTIONS_H_
#define CHROME_BROWSER_ACTOR_ACTOR_TASK_OPTIONS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/actuation_flow_logger.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/common/actor_webui.mojom-forward.h"
#include "chrome/common/glic_enums.mojom.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"

namespace actor {

class ActorFlowDelegate;
class ActorTaskDelegate;

// Options for creating an ActorTask.
struct ActorTaskOptions {
  ActorTaskOptions();
  ActorTaskOptions(const ActorTaskOptions&) = delete;
  ActorTaskOptions& operator=(const ActorTaskOptions&) = delete;
  ActorTaskOptions(ActorTaskOptions&&);
  ActorTaskOptions& operator=(ActorTaskOptions&&);
  ~ActorTaskOptions();

  // Optional task options from a WebUI client (e.g. title, duration, feature
  // mode, actuation tab ID).
  webui::mojom::TaskOptionsPtr webui_task_options;

  // Surfaces the task binds at creation, after the surface in
  // `webui_task_options->actuation_tab_id`, if any.
  std::vector<ActorSurfaceHandle> initial_actor_surfaces;

  // Optional delegate for handling user interventions and task events.
  base::WeakPtr<ActorTaskDelegate> delegate;

  // Decides which UI the task shows. Uses default ActorTaskUiOptions if null.
  base::WeakPtr<ActorFlowDelegate> flow_delegate;

  // Invocation source that first opened the Glic instance this task was
  // created from. std::nullopt for tasks not created via Glic.
  std::optional<glic::mojom::InvocationSource> glic_initial_invocation_source;

  // URL schemes the task is permitted to act on.
  ExecutionEngine::AllowedSchemes allowed_schemes =
      ExecutionEngine::AllowedSchemes::kRequireHttpsOrHttp;

  // Optional task-level origin gating policy configuration.
  std::optional<optimization_guide::proto::AgentContainerConfig>
      agent_container_config;

  // Initial surface creation mode when no initial surface is provided.
  // HEADLESS creates a headless surface for the task. Other values create no
  // surface.
  proto::TargetSurface::ExecutionMode execution_mode =
      proto::TargetSurface::HEADED;

  // Whether navigations and critical actions performed during the task should
  // be excluded from Chrome history and critical action logging.
  bool skip_history_recording = false;

  // Whether the task operates in exclusive mode on its target tabs. When true
  // (default), the task retains its controlled surfaces across calls to Act()
  // and prevents the user from navigating away without confirmation or origin
  // gating. When false (e.g. TTC), the task clears its controlled surfaces,
  // observed surfaces, and additional tab observations each time Act()
  // completes (including when a pause cancels the call), and allows
  // browser-initiated user UI navigations (Omnibox, bookmarks, Home, untagged
  // Back/Forward) to proceed without origin gating or stopping the task by
  // cancelling any in-flight Act() with kUserNavigatedAway and detaching the
  // surface. Actor-initiated navigations (ui::PAGE_TRANSITION_AUTO_TOPLEVEL and
  // HistoryTool) remain gated.
  bool is_exclusive = true;

  // Whether tools may interrupt the task to prompt the user to focus a tab
  // (for example, to satisfy a device reauth prompt). Tasks without a UI
  // capable of prompting for focus should set this to false so tools fail
  // immediately instead of waiting indefinitely.
  bool can_interrupt_for_focus = true;
  // ID of the browser actuator transport session that started the task. Set
  // only for tasks created through the transport layer. Frontend logs for the
  // task are uploaded against this session.
  std::optional<std::string> transport_session_id;

  // Browser actuator flow telemetry. Session-scoped turn index of the turn
  // that created the task, and the sink receiving flushed flow batches.
  //
  // `~ActuationFlowLogger()` flushes open steps to `flow_log_sink`, so the sink
  // can run during `ActorTask` teardown and during profile service shutdown.
  // Callers must bind the sink safely, for example with a `base::WeakPtr` or
  // with a keyed service factory `DependsOn()` that keeps the receiver alive.
  std::optional<int32_t> initial_flow_turn_index;
  ActuationFlowLogger::FlowSink flow_log_sink;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTOR_TASK_OPTIONS_H_
