// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/performance_manager/scenarios/performance_scenario_data.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/memory/shared_memory_mapper.h"
#include "base/memory/structured_shared_memory.h"
#include "base/trace_event/trace_event.h"
#include "base/types/optional_util.h"
#include "components/performance_manager/graph/process_node_impl.h"
#include "components/performance_manager/scenario_api/performance_scenario_memory.h"
#include "third_party/perfetto/include/perfetto/tracing/string_helpers.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"

namespace performance_manager {

namespace {

perfetto::StateTrack CreateTracingTrack(const ProcessNode* process_node,
                                        perfetto::StaticString name,
                                        uint64_t track_id) {
  if (process_node) {
    return perfetto::StateTrack(
        name, track_id,
        ProcessNodeImpl::FromNode(process_node)->tracing_track());
  }
  return perfetto::StateTrack::Global(name, track_id);
}

}  // namespace

PerformanceScenarioData::TracingTracks::TracingTracks() = default;

PerformanceScenarioData::TracingTracks::~TracingTracks() {
  if (loading_track.has_value()) {
    TRACE_STATE("performance_scenarios", nullptr, *loading_track);
  }
  if (input_track.has_value()) {
    TRACE_STATE("performance_scenarios", nullptr, *input_track);
  }
}

// static
PerformanceScenarioData& PerformanceScenarioData::GetOrCreate(
    const ProcessNode* process_node,
    base::SharedMemoryMapper* mapper) {
  auto* process_node_impl = ProcessNodeImpl::FromNode(process_node);
  if (Exists(process_node_impl)) {
    return Get(process_node_impl);
  }
  return Create(process_node_impl, mapper);
}

// static
PerformanceScenarioData* PerformanceScenarioData::GetIfExists(
    const ProcessNode* process_node) {
  auto* process_node_impl = ProcessNodeImpl::FromNode(process_node);
  return Exists(process_node_impl) ? &Get(process_node_impl) : nullptr;
}

PerformanceScenarioData::PerformanceScenarioData(
    base::SharedMemoryMapper* mapper)
    : shared_state_(mapper ? SharedScenarioState::CreateWithCustomMapper(mapper)
                           : SharedScenarioState::Create()) {}

PerformanceScenarioData::~PerformanceScenarioData() = default;

PerformanceScenarioData::PerformanceScenarioData(PerformanceScenarioData&&) =
    default;

PerformanceScenarioData& PerformanceScenarioData::operator=(
    PerformanceScenarioData&&) = default;

const perfetto::StateTrack* PerformanceScenarioData::loading_tracing_track()
    const {
  return base::OptionalToPtr(tracing_tracks_->loading_track);
}

const perfetto::StateTrack* PerformanceScenarioData::input_tracing_track()
    const {
  return base::OptionalToPtr(tracing_tracks_->input_track);
}

void PerformanceScenarioData::EnsureTracingTracks(
    const ProcessNode* process_node) {
  uint64_t track_id = reinterpret_cast<uint64_t>(tracing_tracks_.get());
  if (!tracing_tracks_->loading_track.has_value()) {
    tracing_tracks_->loading_track.emplace(CreateTracingTrack(
        process_node, "LoadingPerformanceScenario", track_id));
  }
  if (!tracing_tracks_->input_track.has_value()) {
    tracing_tracks_->input_track.emplace(
        CreateTracingTrack(process_node, "InputPerformanceScenario", track_id));
  }
}

}  // namespace performance_manager
