// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/upstream_replay_buffer.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "base/numerics/safe_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/time/time.h"
#include "components/stream_transport/internal/features.h"
#include "components/stream_transport/internal/metrics_utils.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace stream_transport {
namespace {

using ::testing::ElementsAreArray;
using Unavailable = browser_actuator::ControlCommand::UpstreamUnavailable;

constexpr char kEvictionReasonHistogram[] =
    "StreamTransport.UpstreamReplay.EvictionReason";

browser_actuator::ActuatorUpstreamMessage MakeEnvelope(
    int64_t seq,
    size_t payload_bytes = 16,
    std::string_view session_id = "s1") {
  browser_actuator::ActuatorUpstreamMessage msg;
  msg.set_session_id(std::string(session_id));
  msg.set_client_sequence_number(seq);
  browser_actuator::ActuatorUpstreamTypedPayload* typed =
      msg.add_typed_payloads();
  typed->set_payload_type(
      browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_PROBE);
  typed->mutable_proto_payload()->set_value(std::string(payload_bytes, 'a'));
  return msg;
}

void ExpectStats(const UpstreamReplayBuffer& buffer,
                 size_t entries,
                 size_t bytes,
                 int64_t oldest,
                 int64_t newest,
                 size_t evicted) {
  const UpstreamReplayBuffer::Stats stats = buffer.GetStats();
  EXPECT_EQ(stats.buffered_entries, entries);
  EXPECT_EQ(stats.buffered_bytes, bytes);
  EXPECT_EQ(stats.oldest_sequence_number, oldest);
  EXPECT_EQ(stats.newest_sequence_number, newest);
  EXPECT_EQ(stats.evicted_entries, evicted);
}

void ExpectBufferedSequences(UpstreamReplayBuffer& buffer,
                             int64_t from,
                             int64_t to,
                             const std::vector<int64_t>& expected_present) {
  buffer.PruneExpired();
  std::vector<int64_t> present;
  for (int64_t seq = from; seq <= to; ++seq) {
    if (buffer.Contains(seq)) {
      const browser_actuator::ActuatorUpstreamMessage* found = buffer.Find(seq);
      ASSERT_NE(found, nullptr);
      EXPECT_EQ(found->client_sequence_number(), seq);
      present.push_back(seq);
    } else {
      EXPECT_EQ(buffer.Find(seq), nullptr);
    }
  }
  EXPECT_THAT(present, ElementsAreArray(expected_present));
}

class UpstreamReplayBufferTest : public testing::Test {
 protected:
  UpstreamReplayBufferTest() {
    clock_.SetNowTicks(base::TimeTicks() + base::Seconds(100));
  }

  UpstreamReplayBuffer MakeBuffer(UpstreamReplayBuffer::Config config = {}) {
    return UpstreamReplayBuffer(config, &clock_);
  }

  base::HistogramTester histograms_;
  base::SimpleTestTickClock clock_;
};

TEST_F(UpstreamReplayBufferTest, DefaultConfigReadsFeatureParams) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kBrowserActuatorUpstreamReplay,
        {{kUpstreamReplayBufferMaxEntries.name, "12"},
         {kUpstreamReplayBufferMaxBytes.name, "4096"},
         {kUpstreamReplayBufferMaxAge.name, "5m"}}}},
      {});

  UpstreamReplayBuffer::Config config =
      UpstreamReplayBuffer::Config::FromFeatureParams();
  EXPECT_EQ(config.max_entries, 12u);
  EXPECT_EQ(config.max_bytes, 4096u);
  EXPECT_EQ(config.max_age, base::Minutes(5));
}

TEST_F(UpstreamReplayBufferTest, EntryCountCapEvictsOldest) {
  UpstreamReplayBuffer buffer = MakeBuffer({.max_entries = 3});

  const browser_actuator::ActuatorUpstreamMessage env1 = MakeEnvelope(1);
  const browser_actuator::ActuatorUpstreamMessage env2 = MakeEnvelope(2);
  const browser_actuator::ActuatorUpstreamMessage env3 = MakeEnvelope(3);
  const browser_actuator::ActuatorUpstreamMessage env4 = MakeEnvelope(4);
  for (const browser_actuator::ActuatorUpstreamMessage& env :
       {env1, env2, env3, env4}) {
    buffer.Add(env);
  }

  ExpectStats(buffer, /*entries=*/3,
              env2.ByteSizeLong() + env3.ByteSizeLong() + env4.ByteSizeLong(),
              /*oldest=*/2, /*newest=*/4, /*evicted=*/1);
  ExpectBufferedSequences(buffer, /*from=*/1, /*to=*/4, {2, 3, 4});
  histograms_.ExpectUniqueSample(kEvictionReasonHistogram,
                                 UpstreamReplayEvictionReason::kCountCap, 1);
  histograms_.ExpectTotalCount("StreamTransport.UpstreamReplay.BufferEntries",
                               4);
  histograms_.ExpectTotalCount("StreamTransport.UpstreamReplay.BufferBytes", 4);
}

TEST_F(UpstreamReplayBufferTest, ByteCapEvictsOldestEntriesUntilUnderLimit) {
  const browser_actuator::ActuatorUpstreamMessage env1 =
      MakeEnvelope(1, /*payload_bytes=*/100);
  const browser_actuator::ActuatorUpstreamMessage env2 =
      MakeEnvelope(2, /*payload_bytes=*/100);
  const browser_actuator::ActuatorUpstreamMessage env3 =
      MakeEnvelope(3, /*payload_bytes=*/200);
  const size_t cap = env2.ByteSizeLong() + env3.ByteSizeLong();

  UpstreamReplayBuffer buffer = MakeBuffer({.max_bytes = cap});
  buffer.Add(env1);
  buffer.Add(env2);
  EXPECT_EQ(buffer.GetStats().buffered_entries, 2u);

  // Adding env3 pushes total bytes over `cap`, evicting env1 (oldest).
  buffer.Add(env3);

  ExpectStats(buffer, /*entries=*/2, cap, /*oldest=*/2, /*newest=*/3,
              /*evicted=*/1);
  histograms_.ExpectUniqueSample(kEvictionReasonHistogram,
                                 UpstreamReplayEvictionReason::kByteCap, 1);
}

TEST_F(UpstreamReplayBufferTest, OversizedSingleEnvelopeIsNotKept) {
  const browser_actuator::ActuatorUpstreamMessage small =
      MakeEnvelope(1, /*payload_bytes=*/32);
  const browser_actuator::ActuatorUpstreamMessage huge =
      MakeEnvelope(2, /*payload_bytes=*/512);

  UpstreamReplayBuffer buffer =
      MakeBuffer({.max_bytes = small.ByteSizeLong() + 64});
  buffer.Add(small);
  buffer.Add(huge);

  // Existing valid entry must remain buffered intact.
  ExpectStats(buffer, /*entries=*/1, small.ByteSizeLong(), /*oldest=*/1,
              /*newest=*/1, /*evicted=*/1);
  ExpectBufferedSequences(buffer, /*from=*/1, /*to=*/2, {1});
  histograms_.ExpectUniqueSample(kEvictionReasonHistogram,
                                 UpstreamReplayEvictionReason::kOversized, 1);
}

TEST_F(UpstreamReplayBufferTest, AgeEvictionWithClock) {
  UpstreamReplayBuffer buffer = MakeBuffer({.max_age = base::Minutes(10)});

  buffer.Add(MakeEnvelope(1));
  clock_.Advance(base::Minutes(5));
  const browser_actuator::ActuatorUpstreamMessage env2 = MakeEnvelope(2);
  buffer.Add(env2);

  // Just before env1 expires, both are still present.
  clock_.Advance(base::Minutes(5) - base::Seconds(1));
  ExpectBufferedSequences(buffer, /*from=*/1, /*to=*/2, {1, 2});

  // At exact `max_age` (10m since env1), `PruneExpired()` lazily evicts env1
  // only.
  clock_.Advance(base::Seconds(1));
  buffer.PruneExpired();
  EXPECT_EQ(buffer.Find(1), nullptr);
  EXPECT_NE(buffer.Find(2), nullptr);
  ExpectStats(buffer, /*entries=*/1, env2.ByteSizeLong(), /*oldest=*/2,
              /*newest=*/2, /*evicted=*/1);
  histograms_.ExpectUniqueSample(kEvictionReasonHistogram,
                                 UpstreamReplayEvictionReason::kAge, 1);

  // Advancing another 5 minutes expires env2 on the next `Add()`.
  clock_.Advance(base::Minutes(5));
  const browser_actuator::ActuatorUpstreamMessage env3 = MakeEnvelope(3);
  buffer.Add(env3);
  ExpectStats(buffer, /*entries=*/1, env3.ByteSizeLong(), /*oldest=*/3,
              /*newest=*/3, /*evicted=*/2);
  histograms_.ExpectUniqueSample(kEvictionReasonHistogram,
                                 UpstreamReplayEvictionReason::kAge, 2);
}

TEST_F(UpstreamReplayBufferTest, ContainsAndFindHandleNonPositiveAndMissing) {
  UpstreamReplayBuffer buffer = MakeBuffer();
  buffer.Add(MakeEnvelope(1));
  buffer.Add(MakeEnvelope(3));

  constexpr int64_t kMin = std::numeric_limits<int64_t>::min();
  for (int64_t seq : {kMin, int64_t{-1}, int64_t{0}, int64_t{2}, int64_t{4}}) {
    EXPECT_FALSE(buffer.Contains(seq));
    EXPECT_EQ(buffer.Find(seq), nullptr);
  }
  EXPECT_TRUE(buffer.Contains(1));
  EXPECT_TRUE(buffer.Contains(3));
  const browser_actuator::ActuatorUpstreamMessage* found3 = buffer.Find(3);
  ASSERT_NE(found3, nullptr);
  EXPECT_EQ(found3->client_sequence_number(), 3);
}

TEST_F(UpstreamReplayBufferTest, PruneExpiredEvictsBeforeContainsChecks) {
  UpstreamReplayBuffer buffer = MakeBuffer({.max_age = base::Minutes(10)});
  buffer.Add(MakeEnvelope(1));
  clock_.Advance(base::Minutes(6));
  buffer.Add(MakeEnvelope(2));

  // Neither `Contains()` nor `Find()` mutates; `PruneExpired()` lazily evicts
  // expired rows.
  clock_.Advance(base::Minutes(5));
  EXPECT_TRUE(buffer.Contains(1));
  EXPECT_NE(buffer.Find(1), nullptr);
  buffer.PruneExpired();
  EXPECT_FALSE(buffer.Contains(1));
  EXPECT_EQ(buffer.Find(1), nullptr);
  EXPECT_TRUE(buffer.Contains(2));
  EXPECT_NE(buffer.Find(2), nullptr);
}

TEST_F(UpstreamReplayBufferTest, AckThroughDropsInOrderAndIgnoresLowerAck) {
  UpstreamReplayBuffer buffer = MakeBuffer();
  const auto env3 = MakeEnvelope(3);
  const auto env4 = MakeEnvelope(4);
  for (int seq = 1; seq <= 4; ++seq) {
    buffer.Add(MakeEnvelope(seq));
  }

  // Non-positive ack is ignored.
  buffer.AckThrough(0);
  buffer.AckThrough(-3);
  EXPECT_EQ(buffer.GetStats().buffered_entries, 4u);
  histograms_.ExpectTotalCount(kEvictionReasonHistogram, 0);

  // Ack through 2 drops seqs 1..2 without bumping `evicted_entries`.
  buffer.AckThrough(2);
  ExpectStats(buffer, /*entries=*/2, env3.ByteSizeLong() + env4.ByteSizeLong(),
              /*oldest=*/3, /*newest=*/4, /*evicted=*/0);
  EXPECT_EQ(buffer.GetStats().acked_through_sequence_number, 2);
  histograms_.ExpectUniqueSample(kEvictionReasonHistogram,
                                 UpstreamReplayEvictionReason::kAcked, 2);

  // Lower/equal ack and adding an already-acked seq are ignored.
  buffer.AckThrough(1);
  buffer.AckThrough(2);
  buffer.Add(MakeEnvelope(2));
  EXPECT_EQ(buffer.GetStats().acked_through_sequence_number, 2);
  EXPECT_EQ(buffer.GetStats().buffered_entries, 2u);
  EXPECT_EQ(buffer.GetStats().oldest_sequence_number, 3);

  // Acking past the end empties the buffer and clears oldest/newest.
  buffer.AckThrough(10);
  ExpectStats(buffer, /*entries=*/0, /*bytes=*/0, /*oldest=*/0, /*newest=*/0,
              /*evicted=*/0);
  EXPECT_EQ(buffer.GetStats().acked_through_sequence_number, 10);
  histograms_.ExpectUniqueSample(kEvictionReasonHistogram,
                                 UpstreamReplayEvictionReason::kAcked, 4);
}

TEST_F(UpstreamReplayBufferTest, IgnoresNonPositiveSequenceAndMaintainsOrder) {
  UpstreamReplayBuffer buffer = MakeBuffer();

  buffer.Add(MakeEnvelope(0));
  buffer.Add(MakeEnvelope(-1));
  ExpectStats(buffer, /*entries=*/0, /*bytes=*/0, /*oldest=*/0, /*newest=*/0,
              /*evicted=*/0);
  histograms_.ExpectTotalCount(kEvictionReasonHistogram, 0);

  // Out-of-order inserts stay sorted by `client_sequence_number`.
  const browser_actuator::ActuatorUpstreamMessage env3 = MakeEnvelope(3);
  const browser_actuator::ActuatorUpstreamMessage env1 = MakeEnvelope(1);
  const browser_actuator::ActuatorUpstreamMessage env2 = MakeEnvelope(2);
  buffer.Add(env3);
  buffer.Add(env1);
  buffer.Add(env2);
  ExpectBufferedSequences(buffer, /*from=*/1, /*to=*/3, {1, 2, 3});

  // Non-positive sequences remain pure no-ops even after existing entries age
  // out, without triggering lazy expiration or eviction histograms.
  clock_.Advance(base::Hours(2));
  buffer.Add(MakeEnvelope(0));
  buffer.Add(MakeEnvelope(-5));
  ExpectStats(buffer, /*entries=*/3,
              env1.ByteSizeLong() + env2.ByteSizeLong() + env3.ByteSizeLong(),
              /*oldest=*/1, /*newest=*/3, /*evicted=*/0);
  histograms_.ExpectTotalCount(kEvictionReasonHistogram, 0);
}

TEST_F(UpstreamReplayBufferTest, RejectsWhenRetentionCapIsZeroOrNonPositive) {
  struct Case {
    UpstreamReplayBuffer::Config config;
    UpstreamReplayEvictionReason expected_reason;
  };
  static constexpr Case kCases[] = {
      {{.max_entries = 0}, UpstreamReplayEvictionReason::kCountCap},
      {{.max_age = base::TimeDelta()}, UpstreamReplayEvictionReason::kAge},
      {{.max_age = -base::Seconds(5)}, UpstreamReplayEvictionReason::kAge},
  };
  for (const Case& test_case : kCases) {
    base::HistogramTester local_histograms;
    UpstreamReplayBuffer buffer = MakeBuffer(test_case.config);
    buffer.Add(MakeEnvelope(1));
    ExpectStats(buffer, /*entries=*/0, /*bytes=*/0, /*oldest=*/0, /*newest=*/0,
                /*evicted=*/1);
    local_histograms.ExpectUniqueSample(kEvictionReasonHistogram,
                                        test_case.expected_reason, 1);
  }
}

TEST_F(UpstreamReplayBufferTest,
       DuplicateSequenceReplacesEnvelopeRefreshesAgeAndEnforcesByteCap) {
  const browser_actuator::ActuatorUpstreamMessage env1 =
      MakeEnvelope(1, /*payload_bytes=*/50);
  const browser_actuator::ActuatorUpstreamMessage env2_small =
      MakeEnvelope(2, /*payload_bytes=*/50);
  const browser_actuator::ActuatorUpstreamMessage env2_large =
      MakeEnvelope(2, /*payload_bytes=*/120);
  const size_t cap = env1.ByteSizeLong() + env2_small.ByteSizeLong() + 10;

  UpstreamReplayBuffer buffer =
      MakeBuffer({.max_bytes = cap, .max_age = base::Minutes(10)});
  buffer.Add(env1);
  buffer.Add(env2_small);

  // Replacing seq 2 with a larger envelope after 6 minutes updates `added_at`
  // and evicts seq 1 to stay under `max_bytes`.
  clock_.Advance(base::Minutes(6));
  buffer.Add(env2_large);
  ExpectStats(buffer, /*entries=*/1, env2_large.ByteSizeLong(), /*oldest=*/2,
              /*newest=*/2, /*evicted=*/1);
  histograms_.ExpectUniqueSample(kEvictionReasonHistogram,
                                 UpstreamReplayEvictionReason::kByteCap, 1);

  // Advancing 5 more minutes (11m total since initial add, 5m since replace)
  // keeps seq 2 alive because replacement refreshed its timestamp.
  clock_.Advance(base::Minutes(5));
  buffer.PruneExpired();
  const browser_actuator::ActuatorUpstreamMessage* found = buffer.Find(2);
  ASSERT_NE(found, nullptr);
  EXPECT_EQ(found->ByteSizeLong(), env2_large.ByteSizeLong());
}

TEST_F(UpstreamReplayBufferTest, OutOfOrderAddEvictsOldestAtCountAndByteCaps) {
  const browser_actuator::ActuatorUpstreamMessage env1 =
      MakeEnvelope(1, /*payload_bytes=*/80);
  const browser_actuator::ActuatorUpstreamMessage env2 =
      MakeEnvelope(2, /*payload_bytes=*/80);
  const browser_actuator::ActuatorUpstreamMessage env3 =
      MakeEnvelope(3, /*payload_bytes=*/80);
  const size_t two_bytes = env2.ByteSizeLong() + env3.ByteSizeLong();

  struct Case {
    UpstreamReplayBuffer::Config config;
    UpstreamReplayEvictionReason expected_reason;
  };
  const Case kCases[] = {
      {{.max_entries = 2}, UpstreamReplayEvictionReason::kCountCap},
      {{.max_bytes = two_bytes}, UpstreamReplayEvictionReason::kByteCap},
  };
  for (const Case& test_case : kCases) {
    base::HistogramTester local_histograms;
    UpstreamReplayBuffer buffer = MakeBuffer(test_case.config);
    buffer.Add(env2);
    buffer.Add(env3);
    buffer.Add(env1);
    ExpectStats(buffer, /*entries=*/2, two_bytes, /*oldest=*/2, /*newest=*/3,
                /*evicted=*/1);
    local_histograms.ExpectUniqueSample(kEvictionReasonHistogram,
                                        test_case.expected_reason, 1);
  }
}

TEST_F(UpstreamReplayBufferTest,
       ByteCapEvictsMultipleEntriesAndAllowsExactBoundary) {
  const browser_actuator::ActuatorUpstreamMessage exact_cap_env =
      MakeEnvelope(4, /*payload_bytes=*/200);
  const browser_actuator::ActuatorUpstreamMessage over_cap_env =
      MakeEnvelope(5, /*payload_bytes=*/201);
  const size_t cap = exact_cap_env.ByteSizeLong();

  UpstreamReplayBuffer buffer = MakeBuffer({.max_bytes = cap});
  for (int seq = 1; seq <= 3; ++seq) {
    buffer.Add(MakeEnvelope(seq, /*payload_bytes=*/40));
  }
  ASSERT_EQ(buffer.GetStats().buffered_entries, 3u);

  // Exact `max_bytes` envelope is accepted and evicts all 3 older entries.
  buffer.Add(exact_cap_env);
  ExpectStats(buffer, /*entries=*/1, cap, /*oldest=*/4, /*newest=*/4,
              /*evicted=*/3);
  histograms_.ExpectBucketCount(kEvictionReasonHistogram,
                                UpstreamReplayEvictionReason::kByteCap, 3);

  // `max_bytes + 1` envelope is rejected as oversized without disturbing seq 4.
  buffer.Add(over_cap_env);
  ExpectStats(buffer, /*entries=*/1, cap, /*oldest=*/4, /*newest=*/4,
              /*evicted=*/4);
  histograms_.ExpectBucketCount(kEvictionReasonHistogram,
                                UpstreamReplayEvictionReason::kOversized, 1);
}

TEST_F(UpstreamReplayBufferTest,
       RequestedWindowHandlesBoundariesInt64MaxAndZeroLimit) {
  EXPECT_EQ(UpstreamReplayBuffer::SequenceWindow{}.Size(), 0u);

  constexpr int64_t kMax = std::numeric_limits<int64_t>::max();
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min();
  constexpr size_t kDefaultLimit = UpstreamReplayBuffer::kMaxSequencesPerLookup;

  for (const auto& [from, max_sent, limit] :
       std::vector<std::tuple<int64_t, int64_t, size_t>>{{0, 5, 10},
                                                         {-1, 5, 10},
                                                         {kMin, 5, 10},
                                                         {6, 5, 10},
                                                         {1, 0, 10},
                                                         {1, -5, 10},
                                                         {0, 5, 0},
                                                         {6, 5, 0}}) {
    EXPECT_FALSE(UpstreamReplayBuffer::RequestedWindow(from, max_sent, limit)
                     .has_value());
  }

  struct ValidCase {
    int64_t from;
    int64_t max_sent;
    size_t limit;
    int64_t expected_first;
    int64_t expected_last;
    size_t expected_size;
    bool expected_truncated;
  };
  static constexpr ValidCase kValidCases[] = {
      {3, 7, 5, 3, 7, 5u, false},
      {3, 10, 4, 3, 6, 4u, true},
      {1, 5, 0, 1, 0, 0u, true},
      {kMax, kMax, 10, kMax, kMax, 1u, false},
      {kMax - 2, kMax, 2, kMax - 2, kMax - 1, 2u, true},
      {1, kMax, kDefaultLimit, 1, base::checked_cast<int64_t>(kDefaultLimit),
       kDefaultLimit, true},
  };
  for (const ValidCase& tc : kValidCases) {
    const std::optional<UpstreamReplayBuffer::SequenceWindow> window =
        UpstreamReplayBuffer::RequestedWindow(tc.from, tc.max_sent, tc.limit);
    ASSERT_TRUE(window.has_value());
    EXPECT_EQ(window->first, tc.expected_first);
    EXPECT_EQ(window->last, tc.expected_last);
    EXPECT_EQ(window->Size(), tc.expected_size);
    EXPECT_EQ(window->truncated, tc.expected_truncated);
  }
}

TEST_F(UpstreamReplayBufferTest, FindAndContainsHandleInt64MaxBounds) {
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max();
  UpstreamReplayBuffer buffer = MakeBuffer();
  buffer.Add(MakeEnvelope(kMax - 1));
  buffer.Add(MakeEnvelope(kMax));

  EXPECT_FALSE(buffer.Contains(kMax - 2));
  EXPECT_TRUE(buffer.Contains(kMax - 1));
  EXPECT_TRUE(buffer.Contains(kMax));
  const browser_actuator::ActuatorUpstreamMessage* found = buffer.Find(kMax);
  ASSERT_NE(found, nullptr);
  EXPECT_EQ(found->client_sequence_number(), kMax);
}

TEST_F(UpstreamReplayBufferTest,
       ClassifyMissingDistinguishesOversizedEvictedAndNotBuffered) {
  const browser_actuator::ActuatorUpstreamMessage small =
      MakeEnvelope(1, /*payload_bytes=*/16);
  const browser_actuator::ActuatorUpstreamMessage huge =
      MakeEnvelope(2, /*payload_bytes=*/512);
  UpstreamReplayBuffer buffer =
      MakeBuffer({.max_entries = 2,
                  .max_bytes = small.ByteSizeLong() * 3,
                  .max_age = base::Minutes(10)});

  EXPECT_EQ(buffer.ClassifyMissing(1), Unavailable::REASON_NOT_BUFFERED);

  // Seq 1 buffered, seq 2 oversized, seqs 3..4 buffered (evicting seq 1).
  buffer.Add(small);
  buffer.Add(huge);
  buffer.Add(MakeEnvelope(3));
  buffer.Add(MakeEnvelope(4));

  EXPECT_EQ(buffer.ClassifyMissing(1), Unavailable::REASON_EVICTED);
  EXPECT_EQ(buffer.ClassifyMissing(2), Unavailable::REASON_OVERSIZED);
  EXPECT_EQ(buffer.ClassifyMissing(5), Unavailable::REASON_NOT_BUFFERED);

  // Age-evicting seqs 3..4 advances max_evicted to 4; seq 2 stays oversized.
  clock_.Advance(base::Minutes(10));
  buffer.PruneExpired();
  EXPECT_EQ(buffer.GetStats().buffered_entries, 0u);
  EXPECT_EQ(buffer.ClassifyMissing(2), Unavailable::REASON_OVERSIZED);
  EXPECT_EQ(buffer.ClassifyMissing(3), Unavailable::REASON_EVICTED);
  EXPECT_EQ(buffer.ClassifyMissing(4), Unavailable::REASON_EVICTED);
  EXPECT_EQ(buffer.ClassifyMissing(5), Unavailable::REASON_NOT_BUFFERED);
}

TEST_F(UpstreamReplayBufferTest, OversizedTrackingIsBoundedAndPrunedOnAck) {
  UpstreamReplayBuffer buffer = MakeBuffer({.max_bytes = 8});

  constexpr int64_t kTotal =
      base::checked_cast<int64_t>(
          UpstreamReplayBuffer::kMaxTrackedOversizedSequences) +
      5;
  for (int64_t seq = 1; seq <= kTotal; ++seq) {
    buffer.Add(MakeEnvelope(seq, /*payload_bytes=*/64));
  }
  ExpectStats(buffer, /*entries=*/0, /*bytes=*/0, /*oldest=*/0, /*newest=*/0,
              /*evicted=*/base::checked_cast<size_t>(kTotal));
  histograms_.ExpectUniqueSample(kEvictionReasonHistogram,
                                 UpstreamReplayEvictionReason::kOversized,
                                 base::checked_cast<int>(kTotal));

  // Oldest 5 fell off the bounded tracking set; newest 64 remain tracked.
  EXPECT_EQ(buffer.ClassifyMissing(1), Unavailable::REASON_NOT_BUFFERED);
  EXPECT_EQ(buffer.ClassifyMissing(5), Unavailable::REASON_NOT_BUFFERED);
  EXPECT_EQ(buffer.ClassifyMissing(6), Unavailable::REASON_OVERSIZED);
  EXPECT_EQ(buffer.ClassifyMissing(kTotal), Unavailable::REASON_OVERSIZED);

  // `AckThrough()` prunes tracked oversized seqs up through the watermark.
  buffer.AckThrough(10);
  EXPECT_EQ(buffer.ClassifyMissing(10), Unavailable::REASON_NOT_BUFFERED);
  EXPECT_EQ(buffer.ClassifyMissing(11), Unavailable::REASON_OVERSIZED);
}

}  // namespace
}  // namespace stream_transport
