// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_PERFETTO_TRACE_TEST_HELPERS_H_
#define REMOTING_BASE_PERFETTO_TRACE_TEST_HELPERS_H_

// Shared test utilities for inspecting and constructing serialized Perfetto
// `.pftrace` buffers in `//remoting` unit tests. Provides:
//   - A lightweight protozero `.pftrace` decoder (`DecodePerfettoTrace`) that
//     models per-sequence incremental state, interned event names, track
//     descriptors, and sequence-scoped incremental clocks.
//   - Synthetic `TracePacket` builders (`Add*`) for constructing deterministic
//     multi-sequence test traces without running a live Perfetto session.
//   - A task-runner barrier (`FlushPerfettoTaskRunnerForTesting`) for tearing
//     down real in-process Perfetto test fixtures cleanly.
//
// Keep this header limited to generic `.pftrace` test primitives; test-specific
// fixtures, matchers, and production tracing helpers belong elsewhere.

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"

namespace perfetto::protos::pbzero {
class Trace;
}  // namespace perfetto::protos::pbzero

namespace remoting {

// Sequence-scoped incremental clock ID matching Perfetto's track-event SDK.
inline constexpr uint32_t kTestIncrementalClockId = 64;

struct DecodedPerfettoEvent {
  uint32_t seq_id = 0;
  uint32_t segment_index = 0;
  std::string name;
  uint64_t timestamp_ns = 0;
};

struct DecodedPerfettoTrace {
  DecodedPerfettoTrace();
  DecodedPerfettoTrace(const DecodedPerfettoTrace&);
  DecodedPerfettoTrace& operator=(const DecodedPerfettoTrace&);
  DecodedPerfettoTrace(DecodedPerfettoTrace&&) noexcept;
  DecodedPerfettoTrace& operator=(DecodedPerfettoTrace&&);
  ~DecodedPerfettoTrace();

  std::vector<DecodedPerfettoEvent> events;
  std::set<std::string> process_names;
  std::set<std::string> track_names;
  std::set<uint32_t> sequence_ids;
  size_t packet_count = 0;
  size_t clock_snapshot_count = 0;
  size_t system_info_count = 0;
  uint64_t max_timestamp_ns = 0;
};

// Decodes a serialized `.pftrace` verifying per-sequence `InternedData` scoping
// (matching Perfetto TraceProcessor semantics: `SEQ_INCREMENTAL_STATE_CLEARED`
// resets a sequence's interning table, and `SEQ_NEEDS_INCREMENTAL_STATE`
// packets without valid incremental state are ignored).
DecodedPerfettoTrace DecodePerfettoTrace(base::span<const uint8_t> trace_bytes);

// Extracts event names in emission order from `decoded.events`.
std::vector<std::string> ExtractPerfettoEventNames(
    const DecodedPerfettoTrace& decoded);

// Appends to `trace` a `SEQ_INCREMENTAL_STATE_CLEARED` packet defining
// `intern_iid` -> `intern_name`, followed by one `SEQ_NEEDS_INCREMENTAL_STATE`
// instant `TrackEvent` per entry in `timestamps_ns`.
void AddInternedEventSegment(perfetto::protos::pbzero::Trace& trace,
                             uint32_t seq_id,
                             uint64_t intern_iid,
                             std::string_view intern_name,
                             base::span<const uint64_t> timestamps_ns);

// Appends to `trace` a `SEQ_INCREMENTAL_STATE_CLEARED` packet with
// `TracePacketDefaults` and `ClockSnapshot` anchoring
// `kTestIncrementalClockId` at `base_monotonic_ns` (matching Perfetto's
// `TrackEventInternal::ResetIncrementalState`), followed by one instant
// `TrackEvent` per incremental delta in `delta_timestamps_ns`.
void AddResetSegmentWithIncrementalClock(
    perfetto::protos::pbzero::Trace& trace,
    uint32_t seq_id,
    uint64_t base_monotonic_ns,
    uint64_t intern_iid,
    std::string_view intern_name,
    base::span<const uint64_t> delta_timestamps_ns);

// Appends to `trace` a `TrackDescriptor` packet describing a process track.
// Does not require incremental state and may be emitted in any order relative
// to `SEQ_INCREMENTAL_STATE_CLEARED` packets.
void AddProcessTrackDescriptorPacket(perfetto::protos::pbzero::Trace& trace,
                                     uint32_t seq_id,
                                     uint64_t track_uuid,
                                     int32_t pid,
                                     std::string_view process_name);

// Appends to `trace` a `TrackDescriptor` packet describing a named track. Does
// not require incremental state and may be emitted in any order relative to
// `SEQ_INCREMENTAL_STATE_CLEARED` packets.
void AddNamedTrackDescriptorPacket(perfetto::protos::pbzero::Trace& trace,
                                   uint32_t seq_id,
                                   uint64_t track_uuid,
                                   std::string_view track_name);

// Posts a barrier onto `PerfettoPlatform`'s FIFO task runner so queued
// `DestroyTracingSession` tasks finish before resetting Perfetto in tests.
// Intentionally a no-op if Perfetto tracing or `PerfettoPlatform`'s task runner
// is not initialized (for example, during fixture teardown when tracing was
// never started).
void FlushPerfettoTaskRunnerForTesting();

}  // namespace remoting

#endif  // REMOTING_BASE_PERFETTO_TRACE_TEST_HELPERS_H_
