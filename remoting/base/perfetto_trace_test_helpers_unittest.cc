// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/perfetto_trace_test_helpers.h"

#include <array>
#include <cstdint>
#include <vector>

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/perfetto/include/perfetto/protozero/scattered_heap_buffer.h"
#include "third_party/perfetto/include/perfetto/tracing/tracing.h"
#include "third_party/perfetto/protos/perfetto/common/builtin_clock.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/clock_snapshot.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet_defaults.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_descriptor.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_event.pbzero.h"

namespace remoting {

namespace {

using ::testing::ElementsAre;
using ::testing::UnorderedElementsAre;

TEST(PerfettoTraceTestHelpersTest, BuildsAndDecodesSyntheticTracePackets) {
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace;

  // Orphan `SEQ_NEEDS_INCREMENTAL_STATE` packet with a large timestamp before
  // any state clear must be ignored without recording its `seq_id` or
  // inflating `max_timestamp_ns`.
  {
    auto* orphan_packet = trace->add_packet();
    orphan_packet->set_trusted_packet_sequence_id(99);
    orphan_packet->set_timestamp(999'999'999ULL);
    orphan_packet->set_sequence_flags(
        perfetto::protos::pbzero::TracePacket::SEQ_NEEDS_INCREMENTAL_STATE);
    auto* event = orphan_packet->set_track_event();
    event->set_type(perfetto::protos::pbzero::TrackEvent::TYPE_INSTANT);
    event->set_name("IgnoredBeforeClear");
  }

  // Track descriptors do not require incremental state and decode even when
  // emitted before any `SEQ_INCREMENTAL_STATE_CLEARED` packet on the sequence.
  AddProcessTrackDescriptorPacket(*trace.get(), /*seq_id=*/1,
                                  /*track_uuid=*/10, /*pid=*/42, "CRD Host");
  AddNamedTrackDescriptorPacket(*trace.get(), /*seq_id=*/1, /*track_uuid=*/11,
                                "Screen 0");
  {
    auto* static_track_packet = trace->add_packet();
    static_track_packet->set_trusted_packet_sequence_id(1);
    auto* descriptor = static_track_packet->set_track_descriptor();
    descriptor->set_uuid(12);
    descriptor->set_static_name("StaticTrack");
  }

  AddInternedEventSegment(*trace.get(), /*seq_id=*/1, /*intern_iid=*/1,
                          "InternedEvent", std::array<uint64_t, 1>{1000});
  AddResetSegmentWithIncrementalClock(
      *trace.get(), /*seq_id=*/1, /*base_monotonic_ns=*/10'000,
      /*intern_iid=*/2, "ClockEvent", std::array<uint64_t, 2>{500, 750});

  // Explicit `timestamp_clock_id == kTestIncrementalClockId` advances the
  // sequence's incremental clock identically to `TracePacketDefaults`.
  {
    auto* explicit_incremental_packet = trace->add_packet();
    explicit_incremental_packet->set_trusted_packet_sequence_id(1);
    explicit_incremental_packet->set_timestamp(250);
    explicit_incremental_packet->set_timestamp_clock_id(
        kTestIncrementalClockId);
    explicit_incremental_packet->set_sequence_flags(
        perfetto::protos::pbzero::TracePacket::SEQ_NEEDS_INCREMENTAL_STATE);
    auto* event = explicit_incremental_packet->set_track_event();
    event->set_type(perfetto::protos::pbzero::TrackEvent::TYPE_INSTANT);
    event->set_name_iid(2);
  }

  const std::vector<uint8_t> bytes = trace.SerializeAsArray();
  DecodedPerfettoTrace decoded = DecodePerfettoTrace(bytes);

  EXPECT_THAT(decoded.sequence_ids, ElementsAre(1u));
  EXPECT_THAT(
      ExtractPerfettoEventNames(decoded),
      ElementsAre("InternedEvent", "ClockEvent", "ClockEvent", "ClockEvent"));
  ASSERT_EQ(decoded.events.size(), 4u);
  EXPECT_EQ(decoded.events[0].segment_index, 0u);
  EXPECT_EQ(decoded.events[1].segment_index, 1u);
  EXPECT_EQ(decoded.events[1].timestamp_ns, 10'500u);
  EXPECT_EQ(decoded.events[2].timestamp_ns, 11'250u);
  EXPECT_EQ(decoded.events[3].timestamp_ns, 11'500u);
  EXPECT_EQ(decoded.max_timestamp_ns, 11'500u);
  EXPECT_EQ(decoded.clock_snapshot_count, 1u);
  EXPECT_THAT(decoded.process_names, UnorderedElementsAre("CRD Host"));
  EXPECT_THAT(decoded.track_names,
              UnorderedElementsAre("Screen 0", "StaticTrack"));
}

TEST(PerfettoTraceTestHelpersTest,
     IsolatesPerSequenceInterningAndDecodesMultiClockPackets) {
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace;

  // Sequences 1 and 2 both intern `iid = 1` to different names; clearing
  // sequence 1 must not clobber sequence 2's interning table.
  AddResetSegmentWithIncrementalClock(
      *trace.get(), /*seq_id=*/1, /*base_monotonic_ns=*/10'000,
      /*intern_iid=*/1, "Seq1First", std::array<uint64_t, 1>{100});
  AddInternedEventSegment(*trace.get(), /*seq_id=*/2, /*intern_iid=*/1,
                          "Seq2Event", std::array<uint64_t, 1>{10'200});
  AddInternedEventSegment(*trace.get(), /*seq_id=*/1, /*intern_iid=*/1,
                          "Seq1AfterReset", std::array<uint64_t, 1>{10'300});

  // Sequence 2 emits another event using `iid = 1` with explicit `BOOTTIME`
  // clock (must decode even after sequence 1's `MONOTONIC`-only snapshot),
  // plus a `REALTIME` packet that must be ignored for `max_timestamp_ns`.
  {
    auto* boottime_packet = trace->add_packet();
    boottime_packet->set_trusted_packet_sequence_id(2);
    boottime_packet->set_timestamp(12'000);
    boottime_packet->set_timestamp_clock_id(
        perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME);
    boottime_packet->set_sequence_flags(
        perfetto::protos::pbzero::TracePacket::SEQ_NEEDS_INCREMENTAL_STATE);
    auto* event = boottime_packet->set_track_event();
    event->set_type(perfetto::protos::pbzero::TrackEvent::TYPE_INSTANT);
    event->set_name_iid(1);
  }
  {
    auto* realtime_packet = trace->add_packet();
    realtime_packet->set_trusted_packet_sequence_id(2);
    realtime_packet->set_timestamp(1'800'000'000'000'000'000ULL);
    realtime_packet->set_timestamp_clock_id(
        perfetto::protos::pbzero::BUILTIN_CLOCK_REALTIME);
    realtime_packet->set_sequence_flags(
        perfetto::protos::pbzero::TracePacket::SEQ_NEEDS_INCREMENTAL_STATE);
    auto* event = realtime_packet->set_track_event();
    event->set_type(perfetto::protos::pbzero::TrackEvent::TYPE_INSTANT);
    event->set_name("RealtimeIgnoredForMax");
  }

  const std::vector<uint8_t> bytes = trace.SerializeAsArray();
  DecodedPerfettoTrace decoded = DecodePerfettoTrace(bytes);

  EXPECT_THAT(decoded.sequence_ids, ElementsAre(1u, 2u));
  EXPECT_THAT(ExtractPerfettoEventNames(decoded),
              ElementsAre("Seq1First", "Seq2Event", "Seq1AfterReset",
                          "Seq2Event", "RealtimeIgnoredForMax"));
  ASSERT_EQ(decoded.events.size(), 5u);
  EXPECT_EQ(decoded.events[0].seq_id, 1u);
  EXPECT_EQ(decoded.events[1].seq_id, 2u);
  EXPECT_EQ(decoded.events[2].seq_id, 1u);
  EXPECT_EQ(decoded.events[2].segment_index, 1u);
  EXPECT_EQ(decoded.events[3].seq_id, 2u);
  EXPECT_EQ(decoded.events[3].timestamp_ns, 12'000u);
  EXPECT_EQ(decoded.events[4].timestamp_ns, 0u);
  EXPECT_EQ(decoded.max_timestamp_ns, 12'000u);
}

TEST(PerfettoTraceTestHelpersTest,
     InvalidatesStateOnPacketDropAndHandlesSnapshotEdgeCases) {
  protozero::HeapBuffered<perfetto::protos::pbzero::Trace> trace;

  // Set primary clock explicitly to MONOTONIC, then emit a snapshot with
  // `BUILTIN_CLOCK_UNKNOWN` (0) which must NOT clear `trace_primary_clock`.
  {
    auto* primary_packet = trace->add_packet();
    auto* snapshot = primary_packet->set_clock_snapshot();
    snapshot->set_primary_trace_clock(
        perfetto::protos::pbzero::BUILTIN_CLOCK_MONOTONIC);
    auto* monotonic_clock = snapshot->add_clocks();
    monotonic_clock->set_clock_id(
        perfetto::protos::pbzero::BUILTIN_CLOCK_MONOTONIC);
    monotonic_clock->set_timestamp(5'000);
  }
  {
    auto* unknown_primary_packet = trace->add_packet();
    auto* snapshot = unknown_primary_packet->set_clock_snapshot();
    snapshot->set_primary_trace_clock(
        perfetto::protos::pbzero::BUILTIN_CLOCK_UNKNOWN);
  }

  // `ClockSnapshot` packet carrying a non-zero timestamp while
  // `TracePacketDefaults` selects `kTestIncrementalClockId` must not
  // double-advance the incremental anchor.
  {
    auto* snapshot_packet = trace->add_packet();
    snapshot_packet->set_trusted_packet_sequence_id(1);
    snapshot_packet->set_timestamp(999);
    snapshot_packet->set_sequence_flags(
        perfetto::protos::pbzero::TracePacket::SEQ_INCREMENTAL_STATE_CLEARED);
    snapshot_packet->set_trace_packet_defaults()->set_timestamp_clock_id(
        kTestIncrementalClockId);
    auto* snapshot = snapshot_packet->set_clock_snapshot();
    auto* monotonic_clock = snapshot->add_clocks();
    monotonic_clock->set_clock_id(
        perfetto::protos::pbzero::BUILTIN_CLOCK_MONOTONIC);
    monotonic_clock->set_timestamp(20'000);
    auto* incremental_clock = snapshot->add_clocks();
    incremental_clock->set_clock_id(kTestIncrementalClockId);
    incremental_clock->set_timestamp(20'000);
    incremental_clock->set_is_incremental(true);
  }
  {
    auto* delta_packet = trace->add_packet();
    delta_packet->set_trusted_packet_sequence_id(1);
    delta_packet->set_timestamp(500);
    delta_packet->set_sequence_flags(
        perfetto::protos::pbzero::TracePacket::SEQ_NEEDS_INCREMENTAL_STATE);
    auto* event = delta_packet->set_track_event();
    event->set_type(perfetto::protos::pbzero::TrackEvent::TYPE_INSTANT);
    event->set_name("AfterSnapshot");
  }

  // A packet with `previous_packet_dropped = true` and no state clear
  // invalidates incremental state so it (and following `SEQ_NEEDS_*` packets)
  // are ignored until the next `SEQ_INCREMENTAL_STATE_CLEARED`.
  {
    auto* dropped_packet = trace->add_packet();
    dropped_packet->set_trusted_packet_sequence_id(1);
    dropped_packet->set_previous_packet_dropped(true);
    dropped_packet->set_timestamp(50'000);
    dropped_packet->set_sequence_flags(
        perfetto::protos::pbzero::TracePacket::SEQ_NEEDS_INCREMENTAL_STATE);
    auto* event = dropped_packet->set_track_event();
    event->set_type(perfetto::protos::pbzero::TrackEvent::TYPE_INSTANT);
    event->set_name("DroppedAfterLoss");
  }
  // BOOTTIME packet while `trace_primary_clock` remains MONOTONIC must not
  // advance `max_timestamp_ns`.
  {
    auto* boottime_packet = trace->add_packet();
    boottime_packet->set_trusted_packet_sequence_id(2);
    boottime_packet->set_timestamp(80'000);
    boottime_packet->set_timestamp_clock_id(
        perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME);
    auto* event = boottime_packet->set_track_event();
    event->set_type(perfetto::protos::pbzero::TrackEvent::TYPE_INSTANT);
    event->set_name("BoottimeIgnoredWhenMonotonicPrimary");
  }

  const std::vector<uint8_t> bytes = trace.SerializeAsArray();
  DecodedPerfettoTrace decoded = DecodePerfettoTrace(bytes);

  EXPECT_THAT(
      ExtractPerfettoEventNames(decoded),
      ElementsAre("AfterSnapshot", "BoottimeIgnoredWhenMonotonicPrimary"));
  ASSERT_EQ(decoded.events.size(), 2u);
  EXPECT_EQ(decoded.events[0].timestamp_ns, 20'500u);
  EXPECT_EQ(decoded.events[1].timestamp_ns, 0u);
  EXPECT_EQ(decoded.max_timestamp_ns, 20'500u);
}

TEST(PerfettoTraceTestHelpersTest,
     FlushPerfettoTaskRunnerIsNoOpWhenUninitialized) {
  ASSERT_FALSE(perfetto::Tracing::IsInitialized());
  FlushPerfettoTaskRunnerForTesting();
}

}  // namespace

}  // namespace remoting
