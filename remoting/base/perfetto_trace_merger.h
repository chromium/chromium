// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_PERFETTO_TRACE_MERGER_H_
#define REMOTING_BASE_PERFETTO_TRACE_MERGER_H_

// Utilities for merging serialized Perfetto `.pftrace` buffers across
// independent in-process producers and gzip-compressing merged traces into
// `.pftrace.gz` format. Keep this header focused on wire-level trace merging
// and compression; session coordination and capture policies belong elsewhere.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/span.h"

namespace remoting {

// Default maximum serialized output size for merged or compressed Perfetto
// traces (128 MiB).
inline constexpr size_t kDefaultMaxMergedPerfettoTraceBytes = 128 * 1024 * 1024;

struct PerfettoTraceMergeOptions {
  // Maximum byte size of the merged uncompressed output trace. Merging fails
  // (`std::nullopt`) if exceeded or if `max_output_bytes == 0`.
  size_t max_output_bytes = kDefaultMaxMergedPerfettoTraceBytes;
};

// Merges serialized uncompressed `.pftrace` buffers from one or more
// independent in-process Perfetto producers into a single valid `.pftrace`
// buffer.
//
// Each non-zero `(trace_index, trusted_packet_sequence_id)` pair is remapped to
// a globally unique non-zero `trusted_packet_sequence_id` so `InternedData`,
// `TracePacketDefaults`, and sequence-scoped clocks never collide across
// processes.
//
// To preserve Perfetto `TraceProcessor` invariants when merging concurrent
// traces:
//   - Input traces must be uncompressed `.pftrace` streams; packets carrying
//     `compressed_packets` or `zstd_compressed_packets` wrappers are dropped
//     rather than forwarded un-remapped.
//   - Global `ClockSnapshot` packets (those containing no sequence-scoped
//     clocks in `[64, 127]`) are emitted only from the first trace that
//     contains one so machine-scoped clocks stay monotonic in
//     `ClockSynchronizer`, while sequence-scoped `ClockSnapshot` packets are
//     preserved on their remapped sequences.
//   - Per-session service packets (`service_event`, `trace_stats`, and
//     `trace_provenance`) are stripped so `TraceSorter` full-sorts all merged
//     traces at EOF and sequence statistics are not cross-attributed.
//
// Malformed trailing bytes or truncated packets are skipped safely without
// crashing. Returns `std::nullopt` if `options` is invalid, if the merged
// output exceeds `options.max_output_bytes`, or if per-trace sequence or
// clock-snapshot safety limits are exceeded. Returns an empty vector if no
// valid packets are present.
std::optional<std::vector<uint8_t>> MergePerfettoTraces(
    base::span<const base::span<const uint8_t>> traces,
    const PerfettoTraceMergeOptions& options = {});

// Gzip-compresses serialized `.pftrace` bytes into `.pftrace.gz` format.
// Returns `std::nullopt` on compression failure, if `max_output_bytes == 0`,
// if `trace_bytes.size()` exceeds 32-bit gzip `ISIZE` bounds, or if the
// compressed output exceeds `max_output_bytes`.
std::optional<std::vector<uint8_t>> GzipCompressPerfettoTrace(
    base::span<const uint8_t> trace_bytes,
    size_t max_output_bytes = kDefaultMaxMergedPerfettoTraceBytes);

}  // namespace remoting

#endif  // REMOTING_BASE_PERFETTO_TRACE_MERGER_H_
