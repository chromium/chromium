// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/perfetto_trace_merger.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/trace_event/trace_event.h"
#include "remoting/base/perfetto_trace_config.h"
#include "remoting/base/perfetto_trace_producer.h"
#include "remoting/base/perfetto_trace_test_helpers.h"
#include "remoting/base/perfetto_tracing.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/perfetto/include/perfetto/protozero/field.h"
#include "third_party/perfetto/include/perfetto/protozero/proto_decoder.h"
#include "third_party/perfetto/include/perfetto/protozero/proto_utils.h"
#include "third_party/perfetto/include/perfetto/protozero/scattered_heap_buffer.h"
#include "third_party/perfetto/protos/perfetto/common/builtin_clock.pbzero.h"
#include "third_party/perfetto/protos/perfetto/common/trace_stats.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/clock_snapshot.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/perfetto/trace_provenance.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/perfetto/tracing_service_event.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"
#include "third_party/zlib/google/compression_utils.h"

namespace remoting {

namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

void AddGlobalClockSnapshotPacket(perfetto::protos::pbzero::Trace& trace,
                                  uint32_t seq_id,
                                  uint64_t monotonic_ns,
                                  uint64_t boottime_ns) {
  auto* packet = trace.add_packet();
  if (seq_id != 0) {
    packet->set_trusted_packet_sequence_id(seq_id);
  }
  auto* snapshot = packet->set_clock_snapshot();
  snapshot->set_primary_trace_clock(
      perfetto::protos::pbzero::BUILTIN_CLOCK_MONOTONIC);
  auto* boottime = snapshot->add_clocks();
  boottime->set_clock_id(perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME);
  boottime->set_timestamp(boottime_ns);
  auto* monotonic = snapshot->add_clocks();
  monotonic->set_clock_id(perfetto::protos::pbzero::BUILTIN_CLOCK_MONOTONIC);
  monotonic->set_timestamp(monotonic_ns);
}

std::vector<uint8_t> MakeSinglePacketWithRawField(
    uint32_t field_id,
    protozero::proto_utils::ProtoWireType wire_type) {
  std::vector<uint8_t> packet_payload;
  auto append_varint = [](uint64_t value, std::vector<uint8_t>& out) {
    std::array<uint8_t, protozero::proto_utils::kMaxSimpleFieldEncodedSize>
        buf{};
    uint8_t* end = protozero::proto_utils::WriteVarInt(value, buf.data());
    auto written = base::span(buf).first(static_cast<size_t>(end - buf.data()));
    out.insert(out.end(), written.begin(), written.end());
  };
  const uint64_t tag =
      (static_cast<uint64_t>(field_id) << 3) | static_cast<uint64_t>(wire_type);
  append_varint(tag, packet_payload);
  if (wire_type == protozero::proto_utils::ProtoWireType::kVarInt) {
    append_varint(1, packet_payload);
  } else {
    append_varint(3, packet_payload);
    packet_payload.insert(packet_payload.end(), {'b', 'a', 'd'});
  }

  std::vector<uint8_t> trace;
  append_varint(protozero::proto_utils::MakeTagLengthDelimited(
                    perfetto::protos::pbzero::Trace::kPacketFieldNumber),
                trace);
  append_varint(packet_payload.size(), trace);
  trace.insert(trace.end(), packet_payload.begin(), packet_payload.end());
  return trace;
}

TEST(PerfettoTraceMergerTest, EmptyAndInvalidOptions) {
  std::optional<std::vector<uint8_t>> empty_result = MergePerfettoTraces({});
  ASSERT_TRUE(empty_result.has_value());
  EXPECT_THAT(*empty_result, IsEmpty());

  const std::array<base::span<const uint8_t>, 2> empty_spans = {
      base::span<const uint8_t>(), base::span<const uint8_t>()};
  std::optional<std::vector<uint8_t>> empty_spans_result =
      MergePerfettoTraces(empty_spans);
  ASSERT_TRUE(empty_spans_result.has_value());
  EXPECT_THAT(*empty_spans_result, IsEmpty());

  PerfettoTraceMergeOptions zero_cap;
  zero_cap.max_output_bytes = 0;
  EXPECT_FALSE(MergePerfettoTraces({}, zero_cap).has_value());
}

TEST(PerfettoTraceMergerTest, RemapsCollidingSequenceIdsAcrossProducers) {
  // Both synthetic producers use `trusted_packet_sequence_id = 1` and intern
  // `iid = 1` to different event names. Without remapping, the second
  // producer's interning table would collide with the first.
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace_a;
  AddInternedEventSegment(*trace_a.get(), /*seq_id=*/1, /*intern_iid=*/1,
                          "DesktopCapture", std::array<uint64_t, 1>{10'000});
  AddProcessTrackDescriptorPacket(*trace_a.get(), /*seq_id=*/1,
                                  /*track_uuid=*/100, /*pid=*/1001,
                                  "CRD Desktop");

  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace_b;
  AddInternedEventSegment(*trace_b.get(), /*seq_id=*/1, /*intern_iid=*/1,
                          "VideoEncode", std::array<uint64_t, 1>{20'000});
  AddProcessTrackDescriptorPacket(*trace_b.get(), /*seq_id=*/1,
                                  /*track_uuid=*/200, /*pid=*/2002,
                                  "CRD PeerConnection");

  const std::vector<uint8_t> bytes_a = trace_a.SerializeAsArray();
  const std::vector<uint8_t> bytes_b = trace_b.SerializeAsArray();
  const std::array<base::span<const uint8_t>, 2> inputs = {bytes_a, bytes_b};

  std::optional<std::vector<uint8_t>> merged = MergePerfettoTraces(inputs);
  ASSERT_TRUE(merged.has_value());

  DecodedPerfettoTrace decoded = DecodePerfettoTrace(*merged);
  EXPECT_EQ(decoded.sequence_ids.size(), 2u);
  EXPECT_THAT(ExtractPerfettoEventNames(decoded),
              UnorderedElementsAre("DesktopCapture", "VideoEncode"));
  EXPECT_THAT(decoded.process_names,
              UnorderedElementsAre("CRD Desktop", "CRD PeerConnection"));
  ASSERT_EQ(decoded.events.size(), 2u);
  EXPECT_NE(decoded.events[0].seq_id, decoded.events[1].seq_id);
}

TEST(PerfettoTraceMergerTest, HandlesMalformedAndTruncatedInputsSafely) {
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> valid_trace;
  AddInternedEventSegment(*valid_trace.get(), /*seq_id=*/1, /*intern_iid=*/1,
                          "ValidEvent", std::array<uint64_t, 1>{1000});

  std::vector<uint8_t> valid_plus_garbage = valid_trace.SerializeAsArray();
  // Append truncated length-delimited packet header claiming 5000 bytes.
  valid_plus_garbage.push_back(0x0A);
  valid_plus_garbage.push_back(0x88);
  valid_plus_garbage.push_back(0x27);
  valid_plus_garbage.push_back(0xFF);

  // Build a trace containing a packet with wrong wire type for field 10
  // (length-delimited instead of varint) and a truncated inner field.
  std::vector<uint8_t> corrupt_packet_trace = {
      0x0A, 0x05,                // Trace.packet length=5
      0x52, 0x03, 'b', 'a', 'd'  // field 10 wire_type=2 (wrong type)
  };
  std::vector<uint8_t> truncated_inner_trace = {
      0x0A, 0x03,       // Trace.packet length=3
      0x50, 0x80, 0x80  // unterminated varint inside packet
  };
  std::vector<uint8_t> empty_packet_trace = {
      0x0A,
      0x00,  // empty Trace.packet (length=0)
      0x0A,
      0x00,
  };

  const std::array<base::span<const uint8_t>, 4> inputs = {
      valid_plus_garbage, corrupt_packet_trace, truncated_inner_trace,
      empty_packet_trace};

  std::optional<std::vector<uint8_t>> merged = MergePerfettoTraces(inputs);
  ASSERT_TRUE(merged.has_value());
  DecodedPerfettoTrace merged_decoded = DecodePerfettoTrace(*merged);
  EXPECT_EQ(merged_decoded.packet_count, 2u);
  EXPECT_THAT(ExtractPerfettoEventNames(merged_decoded),
              UnorderedElementsAre("ValidEvent"));

  // Malformed/empty-only inputs produce an empty trace (0 forwarded packets).
  const std::array<base::span<const uint8_t>, 3> corrupt_only = {
      corrupt_packet_trace, truncated_inner_trace, empty_packet_trace};
  std::optional<std::vector<uint8_t>> corrupt_merged =
      MergePerfettoTraces(corrupt_only);
  ASSERT_TRUE(corrupt_merged.has_value());
  EXPECT_THAT(*corrupt_merged, IsEmpty());
}

TEST(PerfettoTraceMergerTest,
     ValidatesExtendedPacketMetadataWireTypesAndClockSnapshotLimits) {
  using ::perfetto::protos::pbzero::TracePacket;
  using ::protozero::proto_utils::ProtoWireType;

  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> valid_trace;
  AddInternedEventSegment(*valid_trace.get(), /*seq_id=*/1, /*intern_iid=*/1,
                          "SurvivingEvent", std::array<uint64_t, 1>{1000});
  const std::vector<uint8_t> valid_bytes = valid_trace.SerializeAsArray();

  // Wrong wire types on newly validated varint and length-delimited metadata
  // fields must be skipped safely.
  const std::vector<uint8_t> bad_prev_dropped = MakeSinglePacketWithRawField(
      TracePacket::kPreviousPacketDroppedFieldNumber,
      ProtoWireType::kLengthDelimited);
  const std::vector<uint8_t> bad_trusted_pid = MakeSinglePacketWithRawField(
      TracePacket::kTrustedPidFieldNumber, ProtoWireType::kLengthDelimited);
  const std::vector<uint8_t> bad_machine_id = MakeSinglePacketWithRawField(
      TracePacket::kMachineIdFieldNumber, ProtoWireType::kLengthDelimited);
  const std::vector<uint8_t> bad_trace_config = MakeSinglePacketWithRawField(
      TracePacket::kTraceConfigFieldNumber, ProtoWireType::kVarInt);
  const std::vector<uint8_t> bad_system_info = MakeSinglePacketWithRawField(
      TracePacket::kSystemInfoFieldNumber, ProtoWireType::kVarInt);

  // Malformed ClockSnapshot sub-message (Clock.clock_id encoded as
  // length-delimited instead of varint).
  const std::vector<uint8_t> bad_clock_snapshot = {
      0x0A, 0x09,  // Trace.packet length=9
      0x32, 0x07,  // TracePacket.clock_snapshot (field 6) length=7
      0x0A, 0x05,  // ClockSnapshot.clocks (field 1) length=5
      0x0A, 0x03, 'b', 'a', 'd',  // Clock.clock_id (field 1) wrong wire type
  };

  const std::array<base::span<const uint8_t>, 7> inputs = {
      bad_prev_dropped, bad_trusted_pid,    bad_machine_id, bad_trace_config,
      bad_system_info,  bad_clock_snapshot, valid_bytes};
  std::optional<std::vector<uint8_t>> merged = MergePerfettoTraces(inputs);
  ASSERT_TRUE(merged.has_value());
  DecodedPerfettoTrace decoded = DecodePerfettoTrace(*merged);
  EXPECT_EQ(decoded.packet_count, 2u);
  EXPECT_EQ(decoded.clock_snapshot_count, 0u);
  EXPECT_THAT(ExtractPerfettoEventNames(decoded),
              UnorderedElementsAre("SurvivingEvent"));

  // A ClockSnapshot exceeding the 128-clock safety cap fails closed.
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> too_many_clocks;
  auto* snapshot = too_many_clocks->add_packet()->set_clock_snapshot();
  for (uint32_t i = 1; i <= 129; ++i) {
    auto* clk = snapshot->add_clocks();
    clk->set_clock_id(i);
    clk->set_timestamp(i * 1000ULL);
  }
  const std::vector<uint8_t> too_many_clocks_bytes =
      too_many_clocks.SerializeAsArray();
  const std::array<base::span<const uint8_t>, 1> too_many_input = {
      too_many_clocks_bytes};
  EXPECT_FALSE(MergePerfettoTraces(too_many_input).has_value());
}

TEST(PerfettoTraceMergerTest,
     DeduplicatesGlobalClockSnapshotsAndPreservesSequenceScopedSnapshots) {
  // Trace 0 has no global ClockSnapshot (only an event), so Trace 1 should be
  // selected as the authoritative global ClockSnapshot source.
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace0;
  AddInternedEventSegment(*trace0.get(), /*seq_id=*/1, /*intern_iid=*/1,
                          "Event0", std::array<uint64_t, 1>{3000});

  // Trace 1 emits two global ClockSnapshots (later timestamps) plus a valid
  // sequence-scoped incremental ClockSnapshot on seq_id=1.
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace1;
  AddGlobalClockSnapshotPacket(*trace1.get(), /*seq_id=*/99,
                               /*monotonic_ns=*/2000, /*boottime_ns=*/2100);
  AddResetSegmentWithIncrementalClock(*trace1.get(), /*seq_id=*/1,
                                      /*base_monotonic_ns=*/2500,
                                      /*intern_iid=*/1, "Event1",
                                      std::array<uint64_t, 1>{100});
  AddGlobalClockSnapshotPacket(*trace1.get(), /*seq_id=*/99,
                               /*monotonic_ns=*/5000, /*boottime_ns=*/5100);

  // Trace 2 emits earlier global ClockSnapshots (which would regress
  // ClockSynchronizer if forwarded), a valid sequence-scoped snapshot on
  // seq_id=1, and an invalid sequence-scoped snapshot with seq_id=0.
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace2;
  AddGlobalClockSnapshotPacket(*trace2.get(), /*seq_id=*/99,
                               /*monotonic_ns=*/1000, /*boottime_ns=*/1100);
  AddResetSegmentWithIncrementalClock(*trace2.get(), /*seq_id=*/1,
                                      /*base_monotonic_ns=*/1500,
                                      /*intern_iid=*/1, "Event2",
                                      std::array<uint64_t, 1>{50});
  AddGlobalClockSnapshotPacket(*trace2.get(), /*seq_id=*/99,
                               /*monotonic_ns=*/4000, /*boottime_ns=*/4100);
  {
    auto* bad_seq_snapshot = trace2->add_packet()->set_clock_snapshot();
    auto* seq_clk = bad_seq_snapshot->add_clocks();
    seq_clk->set_clock_id(kTestIncrementalClockId);
    seq_clk->set_timestamp(100);
    seq_clk->set_is_incremental(true);
  }

  const std::vector<uint8_t> bytes0 = trace0.SerializeAsArray();
  const std::vector<uint8_t> bytes1 = trace1.SerializeAsArray();
  const std::vector<uint8_t> bytes2 = trace2.SerializeAsArray();
  const std::array<base::span<const uint8_t>, 3> inputs = {bytes0, bytes1,
                                                           bytes2};

  std::optional<std::vector<uint8_t>> merged = MergePerfettoTraces(inputs);
  ASSERT_TRUE(merged.has_value());

  DecodedPerfettoTrace decoded = DecodePerfettoTrace(*merged);
  EXPECT_THAT(ExtractPerfettoEventNames(decoded),
              UnorderedElementsAre("Event0", "Event1", "Event2"));

  // Inspect raw ClockSnapshot packets in the merged output to verify global
  // snapshots came strictly from Trace 1 and sequence-scoped snapshots from
  // both Trace 1 and Trace 2 were preserved on distinct remapped sequences.
  std::vector<uint64_t> global_monotonic_ts;
  std::vector<uint32_t> seq_scoped_seq_ids;
  perfetto::protos::pbzero::Trace::Decoder trace_decoder(merged->data(),
                                                         merged->size());
  for (auto it = trace_decoder.packet(); it; ++it) {
    perfetto::protos::pbzero::TracePacket::Decoder packet(*it);
    if (!packet.has_clock_snapshot()) {
      continue;
    }
    perfetto::protos::pbzero::ClockSnapshot::Decoder snapshot(
        packet.clock_snapshot());
    bool is_seq_scoped = false;
    uint64_t monotonic_ts = 0;
    for (auto clk_it = snapshot.clocks(); clk_it; ++clk_it) {
      perfetto::protos::pbzero::ClockSnapshot::Clock::Decoder clk(*clk_it);
      if (clk.clock_id() >= 64 && clk.clock_id() <= 127) {
        is_seq_scoped = true;
      } else if (clk.clock_id() ==
                 perfetto::protos::pbzero::BUILTIN_CLOCK_MONOTONIC) {
        monotonic_ts = clk.timestamp();
      }
    }
    if (is_seq_scoped) {
      seq_scoped_seq_ids.push_back(packet.trusted_packet_sequence_id());
    } else {
      global_monotonic_ts.push_back(monotonic_ts);
    }
  }

  EXPECT_THAT(global_monotonic_ts, ElementsAre(2000u, 5000u));
  ASSERT_EQ(seq_scoped_seq_ids.size(), 2u);
  EXPECT_NE(seq_scoped_seq_ids[0], 0u);
  EXPECT_NE(seq_scoped_seq_ids[1], 0u);
  EXPECT_NE(seq_scoped_seq_ids[0], seq_scoped_seq_ids[1]);
}

TEST(PerfettoTraceMergerTest,
     DropsCompressedWrapperAndPerSessionServicePackets) {
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace;
  AddInternedEventSegment(*trace.get(), /*seq_id=*/1, /*intern_iid=*/1,
                          "KeptEvent", std::array<uint64_t, 1>{1000});

  // Compressed packet wrappers (fields 50 and 133).
  trace->add_packet()->set_compressed_packets("deflate_payload");
  trace->add_packet()->set_zstd_compressed_packets("zstd_payload");

  // Per-session service packets (fields 69, 35, and 124).
  {
    auto* svc_pkt = trace->add_packet();
    svc_pkt->set_trusted_packet_sequence_id(1);
    svc_pkt->set_service_event()->set_all_data_sources_flushed(true);
  }
  {
    auto* svc_pkt = trace->add_packet();
    svc_pkt->set_trusted_packet_sequence_id(1);
    svc_pkt->set_service_event()->set_read_tracing_buffers_completed(true);
  }
  {
    auto* stats_pkt = trace->add_packet();
    stats_pkt->set_trusted_packet_sequence_id(1);
    stats_pkt->set_trace_stats()->set_producers_connected(1);
  }
  {
    auto* prov_pkt = trace->add_packet();
    prov_pkt->set_trusted_packet_sequence_id(1);
    prov_pkt->set_trace_provenance()->add_buffers()->add_sequences()->set_id(1);
  }

  const std::vector<uint8_t> bytes = trace.SerializeAsArray();
  const std::array<base::span<const uint8_t>, 1> inputs = {bytes};
  std::optional<std::vector<uint8_t>> merged = MergePerfettoTraces(inputs);
  ASSERT_TRUE(merged.has_value());

  DecodedPerfettoTrace decoded = DecodePerfettoTrace(*merged);
  EXPECT_EQ(decoded.packet_count, 2u);
  EXPECT_THAT(ExtractPerfettoEventNames(decoded),
              UnorderedElementsAre("KeptEvent"));

  perfetto::protos::pbzero::Trace::Decoder trace_decoder(merged->data(),
                                                         merged->size());
  for (auto it = trace_decoder.packet(); it; ++it) {
    perfetto::protos::pbzero::TracePacket::Decoder packet(*it);
    EXPECT_FALSE(packet.has_compressed_packets());
    EXPECT_FALSE(packet.has_zstd_compressed_packets());
    EXPECT_FALSE(packet.has_service_event());
    EXPECT_FALSE(packet.has_trace_stats());
    EXPECT_FALSE(packet.has_trace_provenance());
  }
}

TEST(PerfettoTraceMergerTest, EnforcesMaxOutputBytesAndSequenceLimits) {
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace_a;
  AddInternedEventSegment(*trace_a.get(), /*seq_id=*/1, /*intern_iid=*/1,
                          "EventA", std::array<uint64_t, 1>{1000});
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace_b;
  AddInternedEventSegment(*trace_b.get(), /*seq_id=*/1, /*intern_iid=*/1,
                          "EventB", std::array<uint64_t, 1>{2000});
  const std::vector<uint8_t> bytes_a = trace_a.SerializeAsArray();
  const std::vector<uint8_t> bytes_b = trace_b.SerializeAsArray();
  const std::array<base::span<const uint8_t>, 2> inputs = {bytes_a, bytes_b};

  // Exact-size boundary succeeds; exact_size - 1 fails during sequence-ID
  // rewriting of trace B.
  std::optional<std::vector<uint8_t>> full_merged = MergePerfettoTraces(inputs);
  ASSERT_TRUE(full_merged.has_value());
  PerfettoTraceMergeOptions exact_cap;
  exact_cap.max_output_bytes = full_merged->size();
  EXPECT_TRUE(MergePerfettoTraces(inputs, exact_cap).has_value());
  exact_cap.max_output_bytes = full_merged->size() - 1;
  EXPECT_FALSE(MergePerfettoTraces(inputs, exact_cap).has_value());

  // Exceeding per-trace unique sequence cap (`16,384`) fails closed.
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> many_seqs;
  for (uint32_t seq_id = 1; seq_id <= 16'385; ++seq_id) {
    auto* packet = many_seqs->add_packet();
    packet->set_trusted_packet_sequence_id(seq_id);
  }
  const std::vector<uint8_t> many_seqs_bytes = many_seqs.SerializeAsArray();
  const std::array<base::span<const uint8_t>, 1> many_seqs_input = {
      many_seqs_bytes};
  EXPECT_FALSE(MergePerfettoTraces(many_seqs_input).has_value());
}

TEST(PerfettoTraceMergerTest, GzipRoundTripAndCapEnforcement) {
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace;
  AddInternedEventSegment(*trace.get(), /*seq_id=*/1, /*intern_iid=*/1,
                          "CompressibleRepeatedEventName",
                          std::array<uint64_t, 4>{100, 200, 300, 400});
  const std::vector<uint8_t> raw_bytes = trace.SerializeAsArray();

  std::optional<std::vector<uint8_t>> compressed =
      GzipCompressPerfettoTrace(raw_bytes);
  ASSERT_TRUE(compressed.has_value());
  ASSERT_GE(compressed->size(), 2u);
  // Gzip magic bytes: 0x1F 0x8B.
  EXPECT_EQ((*compressed)[0], 0x1F);
  EXPECT_EQ((*compressed)[1], 0x8B);

  std::string uncompressed;
  ASSERT_TRUE(compression::GzipUncompress(*compressed, &uncompressed));
  EXPECT_EQ(uncompressed.size(), raw_bytes.size());
  EXPECT_EQ(std::vector<uint8_t>(uncompressed.begin(), uncompressed.end()),
            raw_bytes);

  // Exact compressed size boundary succeeds; compressed->size() - 1 fails.
  EXPECT_TRUE(
      GzipCompressPerfettoTrace(raw_bytes, compressed->size()).has_value());
  EXPECT_FALSE(
      GzipCompressPerfettoTrace(raw_bytes, compressed->size() - 1).has_value());
  EXPECT_FALSE(
      GzipCompressPerfettoTrace(raw_bytes, /*max_output_bytes=*/0).has_value());
  EXPECT_FALSE(
      GzipCompressPerfettoTrace(raw_bytes, /*max_output_bytes=*/4).has_value());

  std::optional<std::vector<uint8_t>> empty_gzip =
      GzipCompressPerfettoTrace({});
  ASSERT_TRUE(empty_gzip.has_value());
  std::string empty_uncompressed;
  ASSERT_TRUE(compression::GzipUncompress(*empty_gzip, &empty_uncompressed));
  EXPECT_TRUE(empty_uncompressed.empty());

  // Multi-chunk streaming compression (> 64 KiB compressed output) round-trips
  // and enforces exact byte caps across chunk boundaries.
  std::vector<uint8_t> large_incompressible(150 * 1024);
  uint32_t state = 0x12345678u;
  for (uint8_t& byte : large_incompressible) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    byte = static_cast<uint8_t>(state & 0xFFu);
  }
  std::optional<std::vector<uint8_t>> large_compressed =
      GzipCompressPerfettoTrace(large_incompressible);
  ASSERT_TRUE(large_compressed.has_value());
  EXPECT_GT(large_compressed->size(), 64u * 1024u);
  std::string large_uncompressed;
  ASSERT_TRUE(
      compression::GzipUncompress(*large_compressed, &large_uncompressed));
  EXPECT_EQ(std::vector<uint8_t>(large_uncompressed.begin(),
                                 large_uncompressed.end()),
            large_incompressible);
  EXPECT_TRUE(
      GzipCompressPerfettoTrace(large_incompressible, large_compressed->size())
          .has_value());
  EXPECT_FALSE(GzipCompressPerfettoTrace(large_incompressible,
                                         large_compressed->size() - 1)
                   .has_value());
}

class PerfettoTraceMergerRealProducerTest : public testing::Test {
 protected:
  void SetUp() override { InitPerfettoTracing("CRD Merger Real Test"); }
  void TearDown() override {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    FlushPerfettoTaskRunnerForTesting();
    ResetPerfettoTracingForTesting();
  }

  base::test::TaskEnvironment task_environment_;
};

TEST_F(PerfettoTraceMergerRealProducerTest,
       MergesRealPerfettoTraceProducerOutputs) {
  PerfettoTraceProducer producer;
  PerfettoTraceConfig config;
  config.enabled_categories = {kRemotingTraceCategory};

  base::test::TestFuture<std::vector<uint8_t>> trace1_future;
  auto session1 = producer.StartTracing(config, trace1_future.GetCallback());
  ASSERT_NE(session1, nullptr);
  {
    TRACE_EVENT(kRemotingTraceCategory, "RealFirstProcessEvent");
  }
  session1->StopAndFlush();
  const std::vector<uint8_t> trace1 = trace1_future.Take();
  ASSERT_FALSE(trace1.empty());

  // Record a second independent trace simulating a second process (reusing
  // the same SDK sequence IDs) to verify collision-free merging.
  base::test::TestFuture<std::vector<uint8_t>> trace2_future;
  auto session2 = producer.StartTracing(config, trace2_future.GetCallback());
  ASSERT_NE(session2, nullptr);
  {
    TRACE_EVENT(kRemotingTraceCategory, "RealSecondProcessEvent");
  }
  session2->StopAndFlush();
  const std::vector<uint8_t> trace2 = trace2_future.Take();
  ASSERT_FALSE(trace2.empty());

  // Pass the newer trace (`trace2`) before the older trace (`trace1`) to
  // simulate concurrent processes whose IPC collection order puts an earlier
  // trace's initial ClockSnapshot after a later trace's snapshots.
  const std::array<base::span<const uint8_t>, 2> both = {trace2, trace1};
  std::optional<std::vector<uint8_t>> merged = MergePerfettoTraces(both);
  ASSERT_TRUE(merged.has_value());
  DecodedPerfettoTrace full_decoded = DecodePerfettoTrace(*merged);
  EXPECT_THAT(ExtractPerfettoEventNames(full_decoded),
              Contains("RealFirstProcessEvent"));
  EXPECT_THAT(ExtractPerfettoEventNames(full_decoded),
              Contains("RealSecondProcessEvent"));
  EXPECT_THAT(full_decoded.process_names, Contains("CRD Merger Real Test"));

  // Verify global ClockSnapshots remain strictly monotonic and no per-session
  // service/stats/provenance or compressed wrapper packets leaked through.
  size_t global_snapshot_count = 0;
  uint64_t last_monotonic_ns = 0;
  uint64_t last_boottime_ns = 0;
  perfetto::protos::pbzero::Trace::Decoder trace_decoder(merged->data(),
                                                         merged->size());
  for (auto it = trace_decoder.packet(); it; ++it) {
    perfetto::protos::pbzero::TracePacket::Decoder packet(*it);
    EXPECT_FALSE(packet.has_compressed_packets());
    EXPECT_FALSE(packet.has_zstd_compressed_packets());
    EXPECT_FALSE(packet.has_service_event());
    EXPECT_FALSE(packet.has_trace_stats());
    EXPECT_FALSE(packet.has_trace_provenance());
    if (!packet.has_clock_snapshot()) {
      continue;
    }
    perfetto::protos::pbzero::ClockSnapshot::Decoder snapshot(
        packet.clock_snapshot());
    bool is_seq_scoped = false;
    uint64_t monotonic_ns = 0;
    uint64_t boottime_ns = 0;
    for (auto clk_it = snapshot.clocks(); clk_it; ++clk_it) {
      perfetto::protos::pbzero::ClockSnapshot::Clock::Decoder clk(*clk_it);
      if (clk.clock_id() >= 64 && clk.clock_id() <= 127) {
        is_seq_scoped = true;
      } else if (clk.clock_id() ==
                 perfetto::protos::pbzero::BUILTIN_CLOCK_MONOTONIC) {
        monotonic_ns = clk.timestamp();
      } else if (clk.clock_id() ==
                 perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME) {
        boottime_ns = clk.timestamp();
      }
    }
    if (!is_seq_scoped) {
      ++global_snapshot_count;
      EXPECT_GE(monotonic_ns, last_monotonic_ns);
      EXPECT_GE(boottime_ns, last_boottime_ns);
      last_monotonic_ns = monotonic_ns;
      last_boottime_ns = boottime_ns;
    }
  }
  EXPECT_GT(global_snapshot_count, 0u);
}

}  // namespace

}  // namespace remoting
