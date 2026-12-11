// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/perfetto_trace_test_helpers.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/tracing/perfetto_platform.h"
#include "third_party/perfetto/include/perfetto/tracing/tracing.h"
#include "third_party/perfetto/protos/perfetto/common/builtin_clock.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/clock_snapshot.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/interned_data/interned_data.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet_defaults.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/process_descriptor.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_descriptor.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_event.pbzero.h"

namespace remoting {

DecodedPerfettoTrace::DecodedPerfettoTrace() = default;
DecodedPerfettoTrace::DecodedPerfettoTrace(const DecodedPerfettoTrace&) =
    default;
DecodedPerfettoTrace& DecodedPerfettoTrace::operator=(
    const DecodedPerfettoTrace&) = default;
DecodedPerfettoTrace::DecodedPerfettoTrace(DecodedPerfettoTrace&&) noexcept =
    default;
DecodedPerfettoTrace& DecodedPerfettoTrace::operator=(DecodedPerfettoTrace&&) =
    default;
DecodedPerfettoTrace::~DecodedPerfettoTrace() = default;

DecodedPerfettoTrace DecodePerfettoTrace(
    base::span<const uint8_t> trace_bytes) {
  DecodedPerfettoTrace result;
  struct SequenceState {
    bool valid = false;
    bool has_incremental_clock = false;
    uint32_t default_clock_id = 0;
    uint32_t segment_index = 0;
    uint64_t last_timestamp_ns = 0;
    std::map<uint64_t, std::string> event_names;
  };
  std::map<uint32_t, SequenceState> sequence_states;
  uint32_t trace_primary_clock = 0;

  perfetto::protos::pbzero::Trace::Decoder trace(trace_bytes.data(),
                                                 trace_bytes.size());
  for (auto it = trace.packet(); it; ++it) {
    ++result.packet_count;
    perfetto::protos::pbzero::TracePacket::Decoder packet(*it);

    const uint32_t seq_id = packet.has_trusted_packet_sequence_id()
                                ? packet.trusted_packet_sequence_id()
                                : 0;
    const uint32_t sequence_flags =
        packet.has_sequence_flags() ? packet.sequence_flags() : 0;
    const bool cleared =
        (sequence_flags & perfetto::protos::pbzero::TracePacket::
                              SEQ_INCREMENTAL_STATE_CLEARED) != 0 ||
        (packet.has_incremental_state_cleared() &&
         packet.incremental_state_cleared());
    const bool needs_state =
        (sequence_flags &
         perfetto::protos::pbzero::TracePacket::SEQ_NEEDS_INCREMENTAL_STATE) !=
        0;

    // Ring-buffer packet loss invalidates incremental state unless this packet
    // also clears it (matching `ProtoTraceReader::ParsePacket()`).
    if (!cleared && packet.has_previous_packet_dropped() &&
        packet.previous_packet_dropped()) {
      auto state_it = sequence_states.find(seq_id);
      if (state_it != sequence_states.end()) {
        state_it->second.valid = false;
      }
    }

    // Drop `SEQ_NEEDS_INCREMENTAL_STATE` packets arriving before any state
    // clear on this sequence so they cannot mutate decoder state or metrics.
    if (!cleared && needs_state) {
      auto state_it = sequence_states.find(seq_id);
      if (state_it == sequence_states.end() || !state_it->second.valid) {
        continue;
      }
    }

    if (seq_id != 0) {
      result.sequence_ids.insert(seq_id);
    }

    auto& sequence_state = sequence_states[seq_id];
    if (cleared) {
      if (sequence_state.valid) {
        ++sequence_state.segment_index;
      }
      sequence_state.valid = true;
      sequence_state.has_incremental_clock = false;
      sequence_state.default_clock_id = 0;
      sequence_state.last_timestamp_ns = 0;
      sequence_state.event_names.clear();
    }

    if (packet.has_trace_packet_defaults()) {
      perfetto::protos::pbzero::TracePacketDefaults::Decoder defaults(
          packet.trace_packet_defaults());
      if (defaults.has_timestamp_clock_id()) {
        sequence_state.default_clock_id = defaults.timestamp_clock_id();
      }
    }

    if (packet.has_clock_snapshot()) {
      ++result.clock_snapshot_count;
      perfetto::protos::pbzero::ClockSnapshot::Decoder clock_snapshot(
          packet.clock_snapshot());
      if (clock_snapshot.has_primary_trace_clock() &&
          clock_snapshot.primary_trace_clock() != 0) {
        trace_primary_clock =
            static_cast<uint32_t>(clock_snapshot.primary_trace_clock());
      }
      std::optional<uint64_t> primary_timestamp;
      std::optional<uint64_t> boottime_timestamp;
      std::optional<uint64_t> monotonic_timestamp;
      bool saw_incremental = false;
      for (auto clock_it = clock_snapshot.clocks(); clock_it; ++clock_it) {
        perfetto::protos::pbzero::ClockSnapshot::Clock::Decoder clock(
            *clock_it);
        if (!clock.has_clock_id() || !clock.has_timestamp()) {
          continue;
        }
        if (trace_primary_clock != 0 &&
            clock.clock_id() == trace_primary_clock) {
          primary_timestamp = clock.timestamp();
        }
        if (clock.clock_id() ==
            perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME) {
          boottime_timestamp = clock.timestamp();
        } else if (clock.clock_id() ==
                   perfetto::protos::pbzero::BUILTIN_CLOCK_MONOTONIC) {
          monotonic_timestamp = clock.timestamp();
        } else if (clock.clock_id() == kTestIncrementalClockId &&
                   clock.is_incremental()) {
          saw_incremental = true;
        }
      }
      // Prefer explicit `primary_trace_clock`, falling back to `BOOTTIME` then
      // `MONOTONIC` without latching global `trace_primary_clock` from
      // sequence-local snapshots.
      std::optional<uint64_t> reference_timestamp_ns = primary_timestamp;
      if (!reference_timestamp_ns.has_value()) {
        if (boottime_timestamp.has_value()) {
          reference_timestamp_ns = boottime_timestamp;
        } else if (monotonic_timestamp.has_value()) {
          reference_timestamp_ns = monotonic_timestamp;
        }
      }
      if (seq_id != 0 && reference_timestamp_ns.has_value()) {
        if (saw_incremental) {
          sequence_state.has_incremental_clock = true;
          sequence_state.last_timestamp_ns = *reference_timestamp_ns;
        }
        result.max_timestamp_ns =
            std::max(result.max_timestamp_ns, *reference_timestamp_ns);
      }
    }
    if (packet.has_system_info()) {
      ++result.system_info_count;
    }

    // Skip packet timestamp resolution on `ClockSnapshot` packets (matching
    // `ProtoTraceReader::ParsePacket()`) so a timestamp on a snapshot packet
    // cannot double-advance an incremental clock just anchored above.
    uint64_t packet_timestamp_ns = 0;
    if (!packet.has_clock_snapshot() && packet.has_timestamp()) {
      const uint32_t effective_clock_id = packet.has_timestamp_clock_id()
                                              ? packet.timestamp_clock_id()
                                              : sequence_state.default_clock_id;
      if (effective_clock_id == kTestIncrementalClockId &&
          sequence_state.has_incremental_clock) {
        sequence_state.last_timestamp_ns += packet.timestamp();
        packet_timestamp_ns = sequence_state.last_timestamp_ns;
      } else if (effective_clock_id == 0) {
        packet_timestamp_ns = packet.timestamp();
      } else if (trace_primary_clock != 0) {
        if (effective_clock_id == trace_primary_clock) {
          packet_timestamp_ns = packet.timestamp();
        }
      } else if (effective_clock_id ==
                     perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME ||
                 effective_clock_id ==
                     perfetto::protos::pbzero::BUILTIN_CLOCK_MONOTONIC) {
        packet_timestamp_ns = packet.timestamp();
      }
      if (seq_id != 0 && packet_timestamp_ns > 0) {
        result.max_timestamp_ns =
            std::max(result.max_timestamp_ns, packet_timestamp_ns);
      }
    }

    if (packet.has_track_descriptor()) {
      perfetto::protos::pbzero::TrackDescriptor::Decoder descriptor(
          packet.track_descriptor());
      if (descriptor.has_name()) {
        result.track_names.insert(descriptor.name().ToStdString());
      } else if (descriptor.has_static_name()) {
        result.track_names.insert(descriptor.static_name().ToStdString());
      }
      if (descriptor.has_process()) {
        perfetto::protos::pbzero::ProcessDescriptor::Decoder process(
            descriptor.process());
        if (process.has_process_name()) {
          result.process_names.insert(process.process_name().ToStdString());
        }
      }
    }

    if (packet.has_interned_data()) {
      perfetto::protos::pbzero::InternedData::Decoder interned(
          packet.interned_data());
      for (auto name_it = interned.event_names(); name_it; ++name_it) {
        perfetto::protos::pbzero::EventName::Decoder event_name(*name_it);
        if (event_name.has_iid() && event_name.has_name()) {
          sequence_state.event_names[event_name.iid()] =
              event_name.name().ToStdString();
        }
      }
    }

    if (packet.has_track_event()) {
      perfetto::protos::pbzero::TrackEvent::Decoder event(packet.track_event());
      if (event.has_name()) {
        result.events.push_back({seq_id, sequence_state.segment_index,
                                 event.name().ToStdString(),
                                 packet_timestamp_ns});
      } else if (event.has_name_iid()) {
        auto found = sequence_state.event_names.find(event.name_iid());
        if (found != sequence_state.event_names.end()) {
          result.events.push_back({seq_id, sequence_state.segment_index,
                                   found->second, packet_timestamp_ns});
        }
      }
    }
  }
  return result;
}

std::vector<std::string> ExtractPerfettoEventNames(
    const DecodedPerfettoTrace& decoded) {
  std::vector<std::string> names;
  names.reserve(decoded.events.size());
  for (const auto& event : decoded.events) {
    names.push_back(event.name);
  }
  return names;
}

void AddInternedEventSegment(perfetto::protos::pbzero::Trace& trace,
                             uint32_t seq_id,
                             uint64_t intern_iid,
                             std::string_view intern_name,
                             base::span<const uint64_t> timestamps_ns) {
  {
    auto* packet = trace.add_packet();
    packet->set_trusted_packet_sequence_id(seq_id);
    packet->set_sequence_flags(
        perfetto::protos::pbzero::TracePacket::SEQ_INCREMENTAL_STATE_CLEARED);
    auto* interned = packet->set_interned_data();
    auto* name = interned->add_event_names();
    name->set_iid(intern_iid);
    name->set_name(intern_name.data(), intern_name.size());
  }

  for (uint64_t timestamp_ns : timestamps_ns) {
    auto* packet = trace.add_packet();
    packet->set_trusted_packet_sequence_id(seq_id);
    packet->set_timestamp(timestamp_ns);
    packet->set_sequence_flags(
        perfetto::protos::pbzero::TracePacket::SEQ_NEEDS_INCREMENTAL_STATE);
    auto* event = packet->set_track_event();
    event->set_type(perfetto::protos::pbzero::TrackEvent::TYPE_INSTANT);
    event->set_name_iid(intern_iid);
  }
}

void AddResetSegmentWithIncrementalClock(
    perfetto::protos::pbzero::Trace& trace,
    uint32_t seq_id,
    uint64_t base_monotonic_ns,
    uint64_t intern_iid,
    std::string_view intern_name,
    base::span<const uint64_t> delta_timestamps_ns) {
  {
    auto* packet = trace.add_packet();
    packet->set_trusted_packet_sequence_id(seq_id);
    packet->set_sequence_flags(
        perfetto::protos::pbzero::TracePacket::SEQ_INCREMENTAL_STATE_CLEARED);
    auto* defaults = packet->set_trace_packet_defaults();
    defaults->set_timestamp_clock_id(kTestIncrementalClockId);
    auto* clocks = packet->set_clock_snapshot();
    auto* monotonic_clock = clocks->add_clocks();
    monotonic_clock->set_clock_id(
        perfetto::protos::pbzero::BUILTIN_CLOCK_MONOTONIC);
    monotonic_clock->set_timestamp(base_monotonic_ns);
    auto* incremental_clock = clocks->add_clocks();
    incremental_clock->set_clock_id(kTestIncrementalClockId);
    incremental_clock->set_timestamp(base_monotonic_ns);
    incremental_clock->set_is_incremental(true);
    incremental_clock->set_unit_multiplier_ns(1);
    auto* interned = packet->set_interned_data();
    auto* name = interned->add_event_names();
    name->set_iid(intern_iid);
    name->set_name(intern_name.data(), intern_name.size());
  }

  for (uint64_t delta_timestamp_ns : delta_timestamps_ns) {
    auto* packet = trace.add_packet();
    packet->set_trusted_packet_sequence_id(seq_id);
    packet->set_timestamp(delta_timestamp_ns);
    packet->set_sequence_flags(
        perfetto::protos::pbzero::TracePacket::SEQ_NEEDS_INCREMENTAL_STATE);
    auto* event = packet->set_track_event();
    event->set_type(perfetto::protos::pbzero::TrackEvent::TYPE_INSTANT);
    event->set_name_iid(intern_iid);
  }
}

void AddProcessTrackDescriptorPacket(perfetto::protos::pbzero::Trace& trace,
                                     uint32_t seq_id,
                                     uint64_t track_uuid,
                                     int32_t pid,
                                     std::string_view process_name) {
  auto* packet = trace.add_packet();
  packet->set_trusted_packet_sequence_id(seq_id);
  auto* descriptor = packet->set_track_descriptor();
  descriptor->set_uuid(track_uuid);
  auto* process = descriptor->set_process();
  process->set_pid(pid);
  process->set_process_name(process_name.data(), process_name.size());
}

void AddNamedTrackDescriptorPacket(perfetto::protos::pbzero::Trace& trace,
                                   uint32_t seq_id,
                                   uint64_t track_uuid,
                                   std::string_view track_name) {
  auto* packet = trace.add_packet();
  packet->set_trusted_packet_sequence_id(seq_id);
  auto* descriptor = packet->set_track_descriptor();
  descriptor->set_uuid(track_uuid);
  descriptor->set_name(track_name.data(), track_name.size());
}

void FlushPerfettoTaskRunnerForTesting() {
  if (!perfetto::Tracing::IsInitialized()) {
    return;
  }
  if (auto platform_runner =
          base::tracing::PerfettoPlatform::Get().task_runner()) {
    base::RunLoop flush_loop;
    if (platform_runner->PostTask(FROM_HERE, flush_loop.QuitClosure())) {
      flush_loop.Run();
    }
  }
}

}  // namespace remoting
