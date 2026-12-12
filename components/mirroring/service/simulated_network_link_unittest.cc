// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/mirroring/service/simulated_network_link.h"

#include <stddef.h>
#include <stdint.h>

#include <cmath>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace mirroring {
namespace {

class SimulatedNetworkLinkTest : public ::testing::Test {
 protected:
  struct DeliveredPacket {
    std::vector<uint8_t> data;
    base::TimeTicks arrival_time;
  };

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(SimulatedNetworkLinkTest,
       SerializesPacketsAndTailDropsWhenQueueExceedsLimit) {
  SimulatedNetworkLink::Config config;
  config.capacity_bps = 1'000'000;
  config.per_packet_overhead_bytes = 28;
  config.queue_limit_bytes = 2500;
  config.propagation_delay = base::Milliseconds(5);
  config.max_jitter = base::TimeDelta();

  std::vector<DeliveredPacket> delivered;
  const base::TimeTicks start_time = base::TimeTicks::Now();
  SimulatedNetworkLink link(
      config, task_environment_.GetMockTickClock(),
      task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& packet) {
        delivered.push_back({packet, base::TimeTicks::Now()});
      }));

  // Each packet adds 1028 bytes on the wire (1000 payload + 28 overhead). At
  // 1 Mbps that takes 8224 us to serialize. Two fit in the 2500-byte queue
  // (2056 bytes), and the third exceeds it (3084 > 2500) and is tail-dropped.
  const std::vector<uint8_t> packet1(1000, 1);
  const std::vector<uint8_t> packet2(1000, 2);
  const std::vector<uint8_t> packet3(1000, 3);
  link.Send(packet1);
  link.Send(packet2);
  link.Send(packet3);

  EXPECT_EQ(link.stats().packets_sent, 3);
  EXPECT_EQ(link.stats().packets_dropped_by_queue, 1);
  EXPECT_EQ(link.GetQueuedBytes(), 2056u);

  task_environment_.FastForwardBy(base::Milliseconds(50));

  ASSERT_EQ(delivered.size(), 2u);
  EXPECT_EQ(delivered[0].data[0], 1);
  EXPECT_EQ(delivered[1].data[0], 2);
  EXPECT_EQ(delivered[0].arrival_time - start_time, base::Microseconds(13224));
  EXPECT_EQ(delivered[1].arrival_time - start_time, base::Microseconds(21448));
  EXPECT_EQ(link.stats().packets_delivered, 2);
  EXPECT_EQ(link.stats().bytes_delivered, 2000);
  EXPECT_EQ(link.stats().max_queueing_delay, base::Microseconds(8224));
}

TEST_F(SimulatedNetworkLinkTest, JitterNeverReordersPackets) {
  SimulatedNetworkLink::Config config;
  config.capacity_bps = 100'000'000;
  config.propagation_delay = base::Milliseconds(5);
  config.max_jitter = base::Milliseconds(25);
  config.seed = 123;

  std::vector<DeliveredPacket> delivered;
  SimulatedNetworkLink link(
      config, task_environment_.GetMockTickClock(),
      task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& packet) {
        delivered.push_back({packet, base::TimeTicks::Now()});
      }));

  constexpr int kNumPackets = 40;
  for (int i = 0; i < kNumPackets; ++i) {
    const uint8_t payload = static_cast<uint8_t>(i);
    link.Send(base::span_from_ref(payload));
  }

  task_environment_.FastForwardBy(base::Seconds(1));

  ASSERT_EQ(delivered.size(), static_cast<size_t>(kNumPackets));
  for (int i = 0; i < kNumPackets; ++i) {
    EXPECT_EQ(delivered[i].data, std::vector<uint8_t>{static_cast<uint8_t>(i)});
    if (i > 0) {
      EXPECT_GE(delivered[i].arrival_time, delivered[i - 1].arrival_time);
    }
  }
}

TEST_F(SimulatedNetworkLinkTest, DeterministicSeededLossAndDynamicUpdates) {
  SimulatedNetworkLink::Config config;
  config.capacity_bps = 10'000'000;
  config.propagation_delay = base::Milliseconds(2);
  config.max_jitter = base::TimeDelta();
  config.random_loss_rate = 0.05;
  config.loss_bursts_per_second = 10.0;
  config.max_loss_burst_packets = 4;
  config.loss_burst_duration = base::Milliseconds(20);
  config.seed = 7;

  std::vector<uint8_t> delivered_a;
  std::vector<uint8_t> delivered_b;
  SimulatedNetworkLink link_a(
      config, task_environment_.GetMockTickClock(),
      task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& packet) {
        delivered_a.push_back(packet[0]);
      }));
  SimulatedNetworkLink link_b(
      config, task_environment_.GetMockTickClock(),
      task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& packet) {
        delivered_b.push_back(packet[0]);
      }));

  constexpr int kNumPackets = 200;
  for (int i = 0; i < kNumPackets; ++i) {
    const uint8_t payload = static_cast<uint8_t>(i);
    link_a.Send(base::span_from_ref(payload));
    link_b.Send(base::span_from_ref(payload));
    task_environment_.FastForwardBy(base::Milliseconds(5));
  }
  task_environment_.FastForwardBy(base::Milliseconds(50));

  EXPECT_GT(link_a.stats().packets_lost_randomly, 0);
  EXPECT_LT(delivered_a.size(), static_cast<size_t>(kNumPackets));
  EXPECT_EQ(delivered_a, delivered_b);

  // Verify dynamic capacity and random loss updates take effect cleanly.
  SimulatedNetworkLink::Config dynamic_config;
  dynamic_config.capacity_bps = 5'000'000;
  dynamic_config.propagation_delay = base::Milliseconds(2);
  dynamic_config.max_jitter = base::TimeDelta();
  dynamic_config.random_loss_rate = 0.5;
  dynamic_config.seed = 9;

  int dynamic_delivered = 0;
  SimulatedNetworkLink dynamic_link(
      dynamic_config, task_environment_.GetMockTickClock(),
      task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting(
          [&](const std::vector<uint8_t>& packet) { ++dynamic_delivered; }));

  for (int i = 0; i < 40; ++i) {
    const uint8_t payload = static_cast<uint8_t>(i);
    dynamic_link.Send(base::span_from_ref(payload));
  }
  task_environment_.FastForwardBy(base::Milliseconds(50));
  EXPECT_GT(dynamic_link.stats().packets_lost_randomly, 0);

  const int64_t losses_before_update =
      dynamic_link.stats().packets_lost_randomly;
  const int delivered_before_update = dynamic_delivered;
  dynamic_link.SetRandomLossRate(0.0);
  dynamic_link.SetCapacityBps(50'000'000);

  for (int i = 0; i < 20; ++i) {
    const uint8_t payload = static_cast<uint8_t>(i);
    dynamic_link.Send(base::span_from_ref(payload));
  }
  task_environment_.FastForwardBy(base::Milliseconds(50));
  EXPECT_EQ(dynamic_link.stats().packets_lost_randomly, losses_before_update);
  EXPECT_EQ(dynamic_delivered - delivered_before_update, 20);
}

TEST_F(SimulatedNetworkLinkTest, DropsOversizedPacketsWhenMtuHandlingIsDrop) {
  SimulatedNetworkLink::Config config;
  config.capacity_bps = 10'000'000;
  config.propagation_delay = base::Milliseconds(2);
  config.max_jitter = base::TimeDelta();
  config.path_mtu_bytes = 1420;
  config.mtu_handling = SimulatedNetworkLink::MtuHandling::kDropOversized;

  std::vector<size_t> delivered_sizes;
  SimulatedNetworkLink link(
      config, task_environment_.GetMockTickClock(),
      task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& packet) {
        delivered_sizes.push_back(packet.size());
      }));

  // Wire sizes = payload + 28 bytes overhead (1028, 1420, 1421, 1500).
  link.Send(std::vector<uint8_t>(1000, 1));
  link.Send(std::vector<uint8_t>(1392, 2));
  link.Send(std::vector<uint8_t>(1393, 3));
  link.Send(std::vector<uint8_t>(1472, 4));

  task_environment_.FastForwardBy(base::Milliseconds(50));

  EXPECT_EQ(link.stats().packets_sent, 4);
  EXPECT_EQ(link.stats().packets_dropped_by_mtu, 2);
  EXPECT_EQ(link.stats().packets_fragmented, 0);
  EXPECT_EQ(link.stats().fragments_sent, 0);
  EXPECT_EQ(link.stats().packets_delivered, 2);
  EXPECT_EQ(delivered_sizes, (std::vector<size_t>{1000, 1392}));
}

TEST_F(SimulatedNetworkLinkTest, FragmentsAtExactMtuBoundary) {
  SimulatedNetworkLink::Config config;
  config.capacity_bps = 10'000'000;
  config.propagation_delay = base::Milliseconds(2);
  config.max_jitter = base::TimeDelta();
  config.path_mtu_bytes = 1420;
  config.mtu_handling = SimulatedNetworkLink::MtuHandling::kFragment;

  std::vector<size_t> delivered_sizes;
  SimulatedNetworkLink link(
      config, task_environment_.GetMockTickClock(),
      task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& packet) {
        delivered_sizes.push_back(packet.size());
      }));

  // 1392 + 28 == 1420 (exact MTU, unfragmented); 1393 + 28 == 1421 (2 frags).
  link.Send(std::vector<uint8_t>(1392, 1));
  EXPECT_EQ(link.stats().packets_fragmented, 0);
  EXPECT_EQ(link.stats().fragments_sent, 0);

  link.Send(std::vector<uint8_t>(1393, 2));
  task_environment_.FastForwardBy(base::Milliseconds(50));

  EXPECT_EQ(link.stats().packets_sent, 2);
  EXPECT_EQ(link.stats().packets_dropped_by_mtu, 0);
  EXPECT_EQ(link.stats().packets_fragmented, 1);
  EXPECT_EQ(link.stats().fragments_sent, 2);
  EXPECT_EQ(link.stats().packets_delivered, 2);
  EXPECT_EQ(delivered_sizes, (std::vector<size_t>{1392, 1393}));
}

TEST_F(SimulatedNetworkLinkTest, AlignsNonFinalFragmentsToEightBytesPerRfc791) {
  SimulatedNetworkLink::Config config;
  config.capacity_bps = 1'000'000;
  config.propagation_delay = base::Milliseconds(5);
  config.max_jitter = base::TimeDelta();
  config.ip_header_bytes = 20;
  config.per_packet_overhead_bytes = 28;
  config.path_mtu_bytes = 1425;
  config.mtu_handling = SimulatedNetworkLink::MtuHandling::kFragment;

  std::vector<DeliveredPacket> delivered;
  const base::TimeTicks first_send_time = base::TimeTicks::Now();
  SimulatedNetworkLink link(
      config, task_environment_.GetMockTickClock(),
      task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& packet) {
        delivered.push_back({packet, base::TimeTicks::Now()});
      }));

  // `max_last_frag_payload` = 1425 - 20 = 1405 B, while
  // `max_non_final_payload` = (1405 / 8) * 8 = 1400 B. A 2793 B UDP payload
  // has 2801 B of IP payload (2793 + 8 UDP), so it fits in 2 fragments (1400
  // + 1401 IP payload -> 1420 + 1421 = 2841 wire bytes -> 22728 us at 1 Mbps +
  // 5000 us propagation = 27728 us).
  const std::vector<uint8_t> two_frag_packet(2793, 0x5a);
  link.Send(two_frag_packet);
  task_environment_.FastForwardBy(base::Milliseconds(50));

  EXPECT_EQ(link.stats().packets_fragmented, 1);
  EXPECT_EQ(link.stats().fragments_sent, 2);
  ASSERT_EQ(delivered.size(), 1u);
  EXPECT_EQ(delivered[0].data, two_frag_packet);
  EXPECT_EQ(delivered[0].arrival_time - first_send_time,
            base::Microseconds(27728));

  // A 2798 B UDP payload has 2806 B of IP payload, so the remainder after the
  // first 1400 B fragment (1406 B) exceeds 1405 B and forces 3 fragments (1420
  // + 1420 + 26 = 2866 wire bytes -> 22928 us + 5000 us = 27928 us).
  const base::TimeTicks second_send_time = base::TimeTicks::Now();
  const std::vector<uint8_t> three_frag_packet(2798, 0x6b);
  link.Send(three_frag_packet);
  task_environment_.FastForwardBy(base::Milliseconds(50));

  EXPECT_EQ(link.stats().packets_fragmented, 2);
  EXPECT_EQ(link.stats().fragments_sent, 5);
  ASSERT_EQ(delivered.size(), 2u);
  EXPECT_EQ(delivered[1].data, three_frag_packet);
  EXPECT_EQ(delivered[1].arrival_time - second_send_time,
            base::Microseconds(27928));
}

TEST_F(SimulatedNetworkLinkTest, SupportsIpv6HeaderOverheadAndMtuChecks) {
  // 1. kDropOversized with IPv6+UDP overhead (48 B) and 1500 B path MTU:
  //    1452 B payload == 1500 wire B (passes); 1453 B and 1472 B drop.
  {
    SimulatedNetworkLink::Config config;
    config.capacity_bps = 10'000'000;
    config.propagation_delay = base::Milliseconds(2);
    config.max_jitter = base::TimeDelta();
    config.per_packet_overhead_bytes = 48;
    config.ip_header_bytes = 40;
    config.path_mtu_bytes = 1500;
    config.mtu_handling = SimulatedNetworkLink::MtuHandling::kDropOversized;

    std::vector<size_t> delivered_sizes;
    SimulatedNetworkLink link(
        config, task_environment_.GetMockTickClock(),
        task_environment_.GetMainThreadTaskRunner(),
        base::BindLambdaForTesting([&](const std::vector<uint8_t>& packet) {
          delivered_sizes.push_back(packet.size());
        }));

    link.Send(std::vector<uint8_t>(1452, 1));
    link.Send(std::vector<uint8_t>(1453, 2));
    link.Send(std::vector<uint8_t>(1472, 3));
    task_environment_.FastForwardBy(base::Milliseconds(50));

    EXPECT_EQ(link.stats().packets_sent, 3);
    EXPECT_EQ(link.stats().packets_dropped_by_mtu, 2);
    EXPECT_EQ(link.stats().packets_delivered, 1);
    EXPECT_EQ(delivered_sizes, (std::vector<size_t>{1452}));
  }

  // 2. kFragment with IPv6 overhead (40 B IP, 48 B IP+UDP, 1500 B MTU):
  //    `max_frag_payload` rounds down to an 8-byte boundary (matching RFC 8200
  //    / RFC 791 fragment offset alignment): ((1500 - 40) / 8) * 8 = 1456 B,
  //    with `ip_header_bytes` (40 B) modeled per fragment. A 1472 B payload
  //    (1480 B IP payload) splits into 1496 B + 64 B = 1560 wire bytes.
  {
    SimulatedNetworkLink::Config config;
    config.capacity_bps = 1'000'000;
    config.propagation_delay = base::Milliseconds(5);
    config.max_jitter = base::TimeDelta();
    config.per_packet_overhead_bytes = 48;
    config.ip_header_bytes = 40;
    config.path_mtu_bytes = 1500;
    config.mtu_handling = SimulatedNetworkLink::MtuHandling::kFragment;

    std::vector<DeliveredPacket> delivered;
    SimulatedNetworkLink link(
        config, task_environment_.GetMockTickClock(),
        task_environment_.GetMainThreadTaskRunner(),
        base::BindLambdaForTesting([&](const std::vector<uint8_t>& packet) {
          delivered.push_back({packet, base::TimeTicks::Now()});
        }));

    link.Send(std::vector<uint8_t>(1452, 4));
    task_environment_.FastForwardBy(base::Milliseconds(50));
    EXPECT_EQ(link.stats().packets_fragmented, 0);
    EXPECT_EQ(link.stats().fragments_sent, 0);

    const base::TimeTicks frag_send_time = base::TimeTicks::Now();
    link.Send(std::vector<uint8_t>(1472, 5));
    task_environment_.FastForwardBy(base::Milliseconds(50));

    EXPECT_EQ(link.stats().packets_fragmented, 1);
    EXPECT_EQ(link.stats().fragments_sent, 2);
    EXPECT_EQ(link.stats().packets_delivered, 2);
    ASSERT_EQ(delivered.size(), 2u);
    EXPECT_EQ(delivered[1].data.size(), 1472u);
    // 1560 wire bytes at 1 Mbps = 12480 us + 5000 us propagation = 17480 us.
    EXPECT_EQ(delivered[1].arrival_time - frag_send_time,
              base::Microseconds(17480));
  }
}

TEST_F(SimulatedNetworkLinkTest,
       QueueTailDropOnAnyFragmentDropsEntirePacketWithPrecedence) {
  // 1472 B payload over 1420 B MTU produces 1420 B + 100 B fragments.
  // A 1450 B queue accepts fragment 0 (1420 B) and tail-drops fragment 1
  // (1420 + 100 = 1520 > 1450), dropping the entire reassembled packet.
  {
    SimulatedNetworkLink::Config config;
    config.capacity_bps = 1'000'000;
    config.propagation_delay = base::Milliseconds(5);
    config.max_jitter = base::TimeDelta();
    config.queue_limit_bytes = 1450;
    config.path_mtu_bytes = 1420;
    config.mtu_handling = SimulatedNetworkLink::MtuHandling::kFragment;

    size_t delivered_count = 0;
    SimulatedNetworkLink link(
        config, task_environment_.GetMockTickClock(),
        task_environment_.GetMainThreadTaskRunner(),
        base::BindLambdaForTesting(
            [&](const std::vector<uint8_t>& packet) { ++delivered_count; }));

    link.Send(std::vector<uint8_t>(1472, 0x11));
    task_environment_.FastForwardBy(base::Milliseconds(50));

    EXPECT_EQ(link.stats().packets_fragmented, 1);
    EXPECT_EQ(link.stats().fragments_sent, 2);
    EXPECT_EQ(link.stats().packets_dropped_by_queue, 1);
    EXPECT_EQ(link.stats().packets_lost_randomly, 0);
    EXPECT_EQ(link.stats().packets_delivered, 0);
    EXPECT_EQ(delivered_count, 0u);
  }

  // If fragment 0 suffers random loss (consuming queue space) and fragment 1
  // overflows the queue, `packets_dropped_by_queue` takes precedence over
  // `packets_lost_randomly`.
  {
    SimulatedNetworkLink::Config config;
    config.capacity_bps = 1'000'000;
    config.propagation_delay = base::Milliseconds(5);
    config.max_jitter = base::TimeDelta();
    config.queue_limit_bytes = 1450;
    config.random_loss_rate = 0.999999;
    config.seed = 1;
    config.path_mtu_bytes = 1420;
    config.mtu_handling = SimulatedNetworkLink::MtuHandling::kFragment;

    size_t delivered_count = 0;
    SimulatedNetworkLink link(
        config, task_environment_.GetMockTickClock(),
        task_environment_.GetMainThreadTaskRunner(),
        base::BindLambdaForTesting(
            [&](const std::vector<uint8_t>& packet) { ++delivered_count; }));

    link.Send(std::vector<uint8_t>(1472, 0x22));
    task_environment_.FastForwardBy(base::Milliseconds(50));

    EXPECT_EQ(link.stats().packets_fragmented, 1);
    EXPECT_EQ(link.stats().fragments_sent, 2);
    EXPECT_EQ(link.stats().packets_dropped_by_queue, 1);
    EXPECT_EQ(link.stats().packets_lost_randomly, 0);
    EXPECT_EQ(link.stats().packets_delivered, 0);
    EXPECT_EQ(delivered_count, 0u);
  }
}

TEST_F(SimulatedNetworkLinkTest, FragmentsOversizedPacketsAndAmplifiesLoss) {
  SimulatedNetworkLink::Config config;
  config.capacity_bps = 1'000'000;
  config.propagation_delay = base::Milliseconds(5);
  config.max_jitter = base::TimeDelta();
  config.path_mtu_bytes = 1420;
  config.mtu_handling = SimulatedNetworkLink::MtuHandling::kFragment;

  std::vector<DeliveredPacket> delivered;
  const base::TimeTicks start_time = base::TimeTicks::Now();
  SimulatedNetworkLink link(
      config, task_environment_.GetMockTickClock(),
      task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& packet) {
        delivered.push_back({packet, base::TimeTicks::Now()});
      }));

  // 1472 B UDP payload + 20 B IP + 8 B UDP = 1500 B datagram (1480 B IP
  // payload). Over a 1420 B MTU (max 8-byte-aligned payload 1400 B), this
  // splits into 1420 B + 100 B = 1520 wire bytes (12160 us at 1 Mbps) + 5000 us
  // delay.
  link.Send(std::vector<uint8_t>(1472, 0xab));
  task_environment_.FastForwardBy(base::Milliseconds(50));

  EXPECT_EQ(link.stats().packets_fragmented, 1);
  EXPECT_EQ(link.stats().fragments_sent, 2);
  ASSERT_EQ(delivered.size(), 1u);
  EXPECT_EQ(delivered[0].data.size(), 1472u);
  EXPECT_EQ(delivered[0].arrival_time - start_time, base::Microseconds(17160));

  constexpr int kNumPackets = 1000;
  constexpr double kLossRate = 0.05;
  auto measure_losses = [&](size_t path_mtu_bytes, int expected_fragments) {
    SimulatedNetworkLink::Config lossy_config;
    lossy_config.capacity_bps = 100'000'000'000;
    lossy_config.propagation_delay = base::Milliseconds(1);
    lossy_config.max_jitter = base::TimeDelta();
    lossy_config.queue_limit_bytes = 16 * 1024 * 1024;
    lossy_config.random_loss_rate = kLossRate;
    lossy_config.seed = 42;
    lossy_config.path_mtu_bytes = path_mtu_bytes;
    lossy_config.mtu_handling = SimulatedNetworkLink::MtuHandling::kFragment;

    SimulatedNetworkLink lossy_link(
        lossy_config, task_environment_.GetMockTickClock(),
        task_environment_.GetMainThreadTaskRunner(), base::DoNothing());
    const std::vector<uint8_t> packet(1472, 0xcd);
    for (int i = 0; i < kNumPackets; ++i) {
      lossy_link.Send(packet);
    }
    task_environment_.FastForwardBy(base::Milliseconds(100));
    EXPECT_EQ(lossy_link.stats().packets_dropped_by_queue, 0);
    EXPECT_EQ(lossy_link.stats().fragments_sent,
              int64_t{expected_fragments} * kNumPackets);
    return lossy_link.stats().packets_lost_randomly;
  };

  // Unfragmented (1500 B MTU -> 1 unit), 2-frag (1420 B MTU -> max 1400 B),
  // 3-frag (720 B MTU -> max 696 B -> 696 + 696 + 88).
  const int64_t loss_1 = measure_losses(1500, 0);
  const int64_t loss_2 = measure_losses(1420, 2);
  const int64_t loss_3 = measure_losses(720, 3);

  const double rate_1 = static_cast<double>(loss_1) / kNumPackets;
  const double rate_2 = static_cast<double>(loss_2) / kNumPackets;
  const double rate_3 = static_cast<double>(loss_3) / kNumPackets;
  EXPECT_NEAR(rate_1, 1.0 - std::pow(1.0 - kLossRate, 1), 0.02);
  EXPECT_NEAR(rate_2, 1.0 - std::pow(1.0 - kLossRate, 2), 0.025);
  EXPECT_NEAR(rate_3, 1.0 - std::pow(1.0 - kLossRate, 3), 0.025);
  EXPECT_GT(loss_2, loss_1 * 3 / 2);
  EXPECT_GT(loss_3, loss_2);
}

TEST_F(SimulatedNetworkLinkTest, AllowsZeroOverheadWhenPathMtuIsUnset) {
  SimulatedNetworkLink::Config config;
  config.capacity_bps = 10'000'000;
  config.propagation_delay = base::Milliseconds(2);
  config.max_jitter = base::TimeDelta();
  config.per_packet_overhead_bytes = 0;

  std::vector<size_t> delivered_sizes;
  SimulatedNetworkLink link(
      config, task_environment_.GetMockTickClock(),
      task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& packet) {
        delivered_sizes.push_back(packet.size());
      }));

  link.Send(std::vector<uint8_t>(1500, 0x77));
  task_environment_.FastForwardBy(base::Milliseconds(20));

  EXPECT_EQ(link.stats().packets_delivered, 1);
  EXPECT_EQ(delivered_sizes, (std::vector<size_t>{1500}));
}

}  // namespace
}  // namespace mirroring
