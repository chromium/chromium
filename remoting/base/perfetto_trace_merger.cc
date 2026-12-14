// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/perfetto_trace_merger.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/perfetto/include/perfetto/protozero/field.h"
#include "third_party/perfetto/include/perfetto/protozero/proto_decoder.h"
#include "third_party/perfetto/include/perfetto/protozero/proto_utils.h"
#include "third_party/perfetto/protos/perfetto/trace/clock_snapshot.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"
#include "third_party/zlib/zlib.h"

namespace remoting {

namespace {

using ::perfetto::protos::pbzero::ClockSnapshot;
using ::perfetto::protos::pbzero::Trace;
using ::perfetto::protos::pbzero::TracePacket;
using ::protozero::proto_utils::ProtoWireType;

base::span<const uint8_t> FieldSubspan(base::span<const uint8_t> source,
                                       const protozero::ProtoDecoder& decoder,
                                       const protozero::Field& field) {
  const size_t size = field.size();
  const size_t offset = decoder.read_offset() - size;
  return source.subspan(offset, size);
}

void AppendVarInt(uint64_t value, std::vector<uint8_t>& out) {
  std::array<uint8_t, protozero::proto_utils::kMaxSimpleFieldEncodedSize> buf{};
  uint8_t* end = protozero::proto_utils::WriteVarInt(value, buf.data());
  const size_t len = static_cast<size_t>(end - buf.data());
  auto written = base::span(buf).first(len);
  out.insert(out.end(), written.begin(), written.end());
}

void AppendVarIntField(uint32_t field_id,
                       uint64_t value,
                       std::vector<uint8_t>& out) {
  AppendVarInt(protozero::proto_utils::MakeTagVarInt(field_id), out);
  AppendVarInt(value, out);
}

// Appends a length-delimited `Trace.packet` (field 1) carrying `payload` to
// `out`, returning false without modifying `out` if `max_output_bytes` would
// be exceeded.
bool AppendTracePacket(base::span<const uint8_t> payload,
                       size_t max_output_bytes,
                       std::vector<uint8_t>& out) {
  std::array<uint8_t, protozero::proto_utils::kMaxSimpleFieldEncodedSize>
      header{};
  uint8_t* ptr = protozero::proto_utils::WriteVarInt(
      protozero::proto_utils::MakeTagLengthDelimited(Trace::kPacketFieldNumber),
      header.data());
  ptr = protozero::proto_utils::WriteVarInt(payload.size(), ptr);
  const size_t header_len = static_cast<size_t>(ptr - header.data());

  if (header_len > max_output_bytes ||
      payload.size() > max_output_bytes - header_len ||
      out.size() > max_output_bytes - header_len - payload.size()) {
    return false;
  }

  auto header_span = base::span(header).first(header_len);
  out.insert(out.end(), header_span.begin(), header_span.end());
  out.insert(out.end(), payload.begin(), payload.end());
  return true;
}

enum class RewriteStatus {
  kOk,
  kMalformed,
  kTooLarge,
};

RewriteStatus RewritePacketSequenceId(base::span<const uint8_t> packet_bytes,
                                      uint32_t remapped_seq_id,
                                      size_t max_packet_bytes,
                                      std::vector<uint8_t>& rewritten_packet) {
  rewritten_packet.clear();
  protozero::ProtoDecoder decoder(packet_bytes.data(), packet_bytes.size());
  size_t prev_offset = decoder.read_offset();
  while (protozero::Field field = decoder.ReadField()) {
    const size_t next_offset = decoder.read_offset();
    if (field.id() == TracePacket::kTrustedPacketSequenceIdFieldNumber &&
        field.type() == ProtoWireType::kVarInt) {
      AppendVarIntField(TracePacket::kTrustedPacketSequenceIdFieldNumber,
                        remapped_seq_id, rewritten_packet);
    } else {
      const base::span<const uint8_t> raw_field =
          packet_bytes.subspan(prev_offset, next_offset - prev_offset);
      if (raw_field.size() > max_packet_bytes - rewritten_packet.size()) {
        return RewriteStatus::kTooLarge;
      }
      rewritten_packet.insert(rewritten_packet.end(), raw_field.begin(),
                              raw_field.end());
    }
    if (rewritten_packet.size() > max_packet_bytes) {
      return RewriteStatus::kTooLarge;
    }
    prev_offset = next_offset;
  }
  return decoder.bytes_left() == 0 ? RewriteStatus::kOk
                                   : RewriteStatus::kMalformed;
}

bool EmitPacket(base::span<const uint8_t> packet_bytes,
                uint32_t original_seq_id,
                uint32_t remapped_seq_id,
                size_t max_output_bytes,
                std::vector<uint8_t>& scratch_packet,
                std::vector<uint8_t>& output) {
  if (original_seq_id == 0 || remapped_seq_id == original_seq_id) {
    return AppendTracePacket(packet_bytes, max_output_bytes, output);
  }
  const size_t remaining_bytes = max_output_bytes - output.size();
  switch (RewritePacketSequenceId(packet_bytes, remapped_seq_id,
                                  remaining_bytes, scratch_packet)) {
    case RewriteStatus::kOk:
      return AppendTracePacket(scratch_packet, max_output_bytes, output);
    case RewriteStatus::kMalformed:
      // Callers pre-validate every packet before calling EmitPacket().
      NOTREACHED();
    case RewriteStatus::kTooLarge:
      return false;
  }
}

struct SequenceAllocState {
  uint32_t next_seq_id = 1;

  std::optional<uint32_t> Remap(
      uint32_t original_seq_id,
      absl::flat_hash_map<uint32_t, uint32_t>& trace_seq_map) {
    if (original_seq_id == 0) {
      return 0;
    }
    auto it = trace_seq_map.find(original_seq_id);
    if (it != trace_seq_map.end()) {
      return it->second;
    }
    // Upper bound on unique sequence IDs per input trace to guard sequence map
    // allocations against adversarial inputs.
    static constexpr size_t kMaxSequencesPerTrace = 16'384;
    if (trace_seq_map.size() >= kMaxSequencesPerTrace || next_seq_id == 0) {
      return std::nullopt;
    }
    const uint32_t assigned = next_seq_id++;
    trace_seq_map.emplace(original_seq_id, assigned);
    return assigned;
  }
};

// Validates expected wire types for `TracePacket` fields inspected by the
// merger, `ProtoTraceReader`, and `TracePacket::Decoder` so corrupt packets
// with mismatched wire types are skipped rather than forwarded verbatim.
bool IsValidKnownPacketFieldWireType(uint32_t field_id, ProtoWireType type) {
  switch (field_id) {
    case TracePacket::kTrustedUidFieldNumber:
    case TracePacket::kTimestampFieldNumber:
    case TracePacket::kTrustedPacketSequenceIdFieldNumber:
    case TracePacket::kSequenceFlagsFieldNumber:
    case TracePacket::kIncrementalStateClearedFieldNumber:
    case TracePacket::kPreviousPacketDroppedFieldNumber:
    case TracePacket::kTimestampClockIdFieldNumber:
    case TracePacket::kTrustedPidFieldNumber:
    case TracePacket::kFirstPacketOnSequenceFieldNumber:
    case TracePacket::kMachineIdFieldNumber:
      return type == ProtoWireType::kVarInt;
    case TracePacket::kClockSnapshotFieldNumber:
    case TracePacket::kTrackEventFieldNumber:
    case TracePacket::kInternedDataFieldNumber:
    case TracePacket::kTraceConfigFieldNumber:
    case TracePacket::kTraceStatsFieldNumber:
    case TracePacket::kSystemInfoFieldNumber:
    case TracePacket::kCompressedPacketsFieldNumber:
    case TracePacket::kTracePacketDefaultsFieldNumber:
    case TracePacket::kTrackDescriptorFieldNumber:
    case TracePacket::kServiceEventFieldNumber:
    case TracePacket::kTraceProvenanceFieldNumber:
    case TracePacket::kZstdCompressedPacketsFieldNumber:
      return type == ProtoWireType::kLengthDelimited;
    default:
      return true;
  }
}

// Returns true for `TracePacket` payload fields that must be stripped when
// merging traces:
//   - Compressed packet wrappers (`compressed_packets`,
//     `zstd_compressed_packets`) cannot have inner `trusted_packet_sequence_id`
//     values remapped or validated without decompression.
//   - `service_event` packets (`all_data_sources_flushed`,
//     `read_tracing_buffers_completed`) trigger premature `TraceSorter` flushes
//     in `TraceProcessor`, silently dropping events from concurrent traces.
//   - `trace_stats` and `trace_provenance` embed pre-remap sequence IDs and
//     per-session buffer stats that conflict across merged traces.
bool ShouldDropPacketField(uint32_t field_id) {
  switch (field_id) {
    case TracePacket::kCompressedPacketsFieldNumber:
    case TracePacket::kZstdCompressedPacketsFieldNumber:
    case TracePacket::kTraceStatsFieldNumber:
    case TracePacket::kTraceProvenanceFieldNumber:
    case TracePacket::kServiceEventFieldNumber:
      return true;
    default:
      return false;
  }
}

enum class ClockSnapshotKind {
  kMalformed,
  kExceededLimit,
  kGlobal,
  kSequenceScoped,
};

// Validates a `ClockSnapshot` sub-message and classifies it as sequence-scoped
// (contains at least one clock ID in `[64, 127]` per `clock_snapshot.proto`) or
// global (built-in / machine-scoped clocks only).
ClockSnapshotKind ClassifyClockSnapshot(
    base::span<const uint8_t> snapshot_bytes) {
  // Clock IDs in [64, 127] are sequence-scoped custom clocks per
  // `clock_snapshot.proto`.
  static constexpr uint32_t kMinSequenceClockId = 64;
  static constexpr uint32_t kMaxSequenceClockId = 127;
  // Upper bound on clock entries per `ClockSnapshot` packet to guard against
  // adversarial inputs.
  static constexpr size_t kMaxClocksPerSnapshot = 128;

  protozero::ProtoDecoder decoder(snapshot_bytes.data(), snapshot_bytes.size());
  size_t clock_count = 0;
  bool has_sequence_scoped_clock = false;
  while (protozero::Field f = decoder.ReadField()) {
    if (f.id() == ClockSnapshot::kClocksFieldNumber) {
      if (f.type() != ProtoWireType::kLengthDelimited) {
        return ClockSnapshotKind::kMalformed;
      }
      if (++clock_count > kMaxClocksPerSnapshot) {
        return ClockSnapshotKind::kExceededLimit;
      }
      const base::span<const uint8_t> clk_bytes =
          FieldSubspan(snapshot_bytes, decoder, f);
      protozero::ProtoDecoder clk_decoder(clk_bytes.data(), clk_bytes.size());
      while (protozero::Field cf = clk_decoder.ReadField()) {
        switch (cf.id()) {
          case ClockSnapshot::Clock::kClockIdFieldNumber: {
            if (cf.type() != ProtoWireType::kVarInt) {
              return ClockSnapshotKind::kMalformed;
            }
            const uint32_t clock_id = cf.as_uint32();
            if (clock_id >= kMinSequenceClockId &&
                clock_id <= kMaxSequenceClockId) {
              has_sequence_scoped_clock = true;
            }
            break;
          }
          case ClockSnapshot::Clock::kTimestampFieldNumber:
          case ClockSnapshot::Clock::kIsIncrementalFieldNumber:
          case ClockSnapshot::Clock::kUnitMultiplierNsFieldNumber:
            if (cf.type() != ProtoWireType::kVarInt) {
              return ClockSnapshotKind::kMalformed;
            }
            break;
          default:
            break;
        }
      }
      if (clk_decoder.bytes_left() != 0) {
        return ClockSnapshotKind::kMalformed;
      }
    } else if (f.id() == ClockSnapshot::kPrimaryTraceClockFieldNumber) {
      if (f.type() != ProtoWireType::kVarInt) {
        return ClockSnapshotKind::kMalformed;
      }
    }
  }
  if (decoder.bytes_left() != 0) {
    return ClockSnapshotKind::kMalformed;
  }
  return has_sequence_scoped_clock ? ClockSnapshotKind::kSequenceScoped
                                   : ClockSnapshotKind::kGlobal;
}

}  // namespace

std::optional<std::vector<uint8_t>> MergePerfettoTraces(
    base::span<const base::span<const uint8_t>> traces,
    const PerfettoTraceMergeOptions& options) {
  if (options.max_output_bytes == 0) {
    return std::nullopt;
  }

  std::vector<uint8_t> output;
  std::vector<uint8_t> scratch_packet;
  SequenceAllocState seq_alloc;
  std::optional<size_t> global_clock_snapshot_trace_index;

  for (size_t trace_index = 0; trace_index < traces.size(); ++trace_index) {
    const base::span<const uint8_t> trace = traces[trace_index];
    absl::flat_hash_map<uint32_t, uint32_t> trace_seq_map;
    protozero::ProtoDecoder trace_decoder(trace.data(), trace.size());
    while (protozero::Field trace_field = trace_decoder.ReadField()) {
      if (trace_field.id() != Trace::kPacketFieldNumber ||
          trace_field.type() != ProtoWireType::kLengthDelimited ||
          trace_field.size() == 0) {
        continue;
      }

      const base::span<const uint8_t> packet_bytes =
          FieldSubspan(trace, trace_decoder, trace_field);
      uint32_t original_seq_id = 0;
      bool malformed_packet = false;
      bool drop_packet = false;
      bool has_clock_snapshot = false;
      bool has_sequence_scoped_clock = false;
      protozero::ProtoDecoder packet_decoder(packet_bytes.data(),
                                             packet_bytes.size());
      while (protozero::Field f = packet_decoder.ReadField()) {
        if (!IsValidKnownPacketFieldWireType(f.id(), f.type())) {
          malformed_packet = true;
          break;
        }
        if (ShouldDropPacketField(f.id())) {
          drop_packet = true;
          break;
        }
        if (f.id() == TracePacket::kTrustedPacketSequenceIdFieldNumber) {
          original_seq_id = f.as_uint32();
        } else if (f.id() == TracePacket::kClockSnapshotFieldNumber) {
          switch (ClassifyClockSnapshot(
              FieldSubspan(packet_bytes, packet_decoder, f))) {
            case ClockSnapshotKind::kMalformed:
              malformed_packet = true;
              break;
            case ClockSnapshotKind::kExceededLimit:
              return std::nullopt;
            case ClockSnapshotKind::kGlobal:
              has_clock_snapshot = true;
              break;
            case ClockSnapshotKind::kSequenceScoped:
              has_clock_snapshot = true;
              has_sequence_scoped_clock = true;
              break;
          }
          if (malformed_packet) {
            break;
          }
        }
      }
      if (malformed_packet || drop_packet || packet_decoder.bytes_left() != 0) {
        continue;  // Skip malformed, truncated, or stripped packet.
      }

      if (has_clock_snapshot) {
        if (has_sequence_scoped_clock) {
          if (original_seq_id == 0) {
            // Perfetto rejects sequence-scoped clocks without a sequence ID.
            continue;
          }
        } else if (!global_clock_snapshot_trace_index.has_value()) {
          global_clock_snapshot_trace_index = trace_index;
        } else if (*global_clock_snapshot_trace_index != trace_index) {
          // Emit global `ClockSnapshot` packets only from the first trace that
          // contains one so machine-scoped clocks stay monotonic across
          // concurrent processes.
          continue;
        }
      }

      std::optional<uint32_t> remapped =
          seq_alloc.Remap(original_seq_id, trace_seq_map);
      if (!remapped.has_value()) {
        return std::nullopt;
      }

      if (!EmitPacket(packet_bytes, original_seq_id, *remapped,
                      options.max_output_bytes, scratch_packet, output)) {
        return std::nullopt;
      }
    }
  }

  return output;
}

std::optional<std::vector<uint8_t>> GzipCompressPerfettoTrace(
    base::span<const uint8_t> trace_bytes,
    size_t max_output_bytes) {
  if (max_output_bytes == 0 ||
      !base::IsValueInRangeForNumericType<uint32_t>(trace_bytes.size()) ||
      !base::IsValueInRangeForNumericType<uInt>(trace_bytes.size())) {
    return std::nullopt;
  }

  z_stream stream = {};
  constexpr int kGzipWindowBits = MAX_WBITS + 16;
  constexpr int kZlibMemLevel = 8;
  if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, kGzipWindowBits,
                   kZlibMemLevel, Z_DEFAULT_STRATEGY) != Z_OK) {
    return std::nullopt;
  }
  absl::Cleanup deflate_cleanup = [&stream] { deflateEnd(&stream); };

  stream.next_in = const_cast<Bytef*>(trace_bytes.data());
  stream.avail_in = static_cast<uInt>(trace_bytes.size());

  // Stream compressed output in fixed-size chunks so callers compressing large
  // traces avoid pre-allocating or zero-initializing up to `max_output_bytes`.
  constexpr size_t kGzipChunkBytes = 64 * 1024;
  auto chunk = base::HeapArray<uint8_t>::Uninit(kGzipChunkBytes);
  std::vector<uint8_t> compressed;
  int status = Z_OK;
  do {
    stream.next_out = chunk.data();
    stream.avail_out = static_cast<uInt>(chunk.size());
    status = deflate(&stream, Z_FINISH);
    if (status != Z_OK && status != Z_STREAM_END && status != Z_BUF_ERROR) {
      return std::nullopt;
    }
    const size_t produced = chunk.size() - stream.avail_out;
    if (produced > max_output_bytes - compressed.size()) {
      return std::nullopt;
    }
    auto produced_span = chunk.first(produced);
    compressed.insert(compressed.end(), produced_span.begin(),
                      produced_span.end());
    if (status == Z_BUF_ERROR && produced == 0) {
      return std::nullopt;
    }
  } while (status != Z_STREAM_END);

  return compressed;
}

}  // namespace remoting
