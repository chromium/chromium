// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/internals/browser_actuator_internals_mojom_traits.h"

#include <cstdint>
#include <limits>

#include "base/time/time.h"
#include "chrome/browser/browser_actuator/internals/browser_actuator_internals.mojom.h"
#include "components/stream_transport/internal/client_session_start_recorder.h"
#include "components/stream_transport/internal/session_stream_recorder.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_actuator {
namespace {

namespace mojom = browser_actuator_internals::mojom;

stream_transport::SessionEventSnapshot MakeEvent(bool is_downstream) {
  stream_transport::SessionEventSnapshot event;
  event.timestamp = base::Time::FromMillisecondsSinceUnixEpoch(1'000'000);
  event.is_downstream = is_downstream;
  event.payload_types = {"Control", "Unspecified"};
  event.message = R"({"session_id":"s1"})";
  event.message_truncated = true;
  event.http_response_code = is_downstream ? 0 : 200;
  event.downstream_status =
      is_downstream ? stream_transport::DownstreamDeliveryStatus::kSuccess
                    : stream_transport::DownstreamDeliveryStatus::kUnknown;
  return event;
}

TEST(BrowserActuatorInternalsMojomTraitsTest, RecordedEventRoundTrip) {
  // Test upstream round-trips with pending status (0), success, error, and -1.
  for (int http_code : {0, 200, 500, -1}) {
    stream_transport::SessionEventSnapshot input =
        MakeEvent(/*is_downstream=*/false);
    input.http_response_code = http_code;
    stream_transport::SessionEventSnapshot output;
    ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::RecordedEvent>(
        input, output));
    EXPECT_EQ(output.timestamp, input.timestamp);
    EXPECT_FALSE(output.is_downstream);
    EXPECT_THAT(output.payload_types,
                testing::ElementsAre("Control", "Unspecified"));
    EXPECT_EQ(output.message, input.message);
    EXPECT_TRUE(output.message_truncated);
    EXPECT_EQ(output.http_response_code, http_code);
    EXPECT_EQ(output.downstream_status,
              stream_transport::DownstreamDeliveryStatus::kUnknown);
  }

  // Test downstream round-trips with kUnknown, kSuccess, and kFailure.
  for (auto status : {stream_transport::DownstreamDeliveryStatus::kUnknown,
                      stream_transport::DownstreamDeliveryStatus::kSuccess,
                      stream_transport::DownstreamDeliveryStatus::kFailure}) {
    stream_transport::SessionEventSnapshot input =
        MakeEvent(/*is_downstream=*/true);
    input.downstream_status = status;
    stream_transport::SessionEventSnapshot output;
    ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::RecordedEvent>(
        input, output));
    EXPECT_EQ(output.timestamp, input.timestamp);
    EXPECT_TRUE(output.is_downstream);
    EXPECT_THAT(output.payload_types,
                testing::ElementsAre("Control", "Unspecified"));
    EXPECT_EQ(output.message, input.message);
    EXPECT_TRUE(output.message_truncated);
    EXPECT_EQ(output.http_response_code, 0);
    EXPECT_EQ(output.downstream_status, status);
  }
}

TEST(BrowserActuatorInternalsMojomTraitsTest,
     DownstreamDeliveryStatusEnumTraits) {
  for (auto status : {stream_transport::DownstreamDeliveryStatus::kUnknown,
                      stream_transport::DownstreamDeliveryStatus::kSuccess,
                      stream_transport::DownstreamDeliveryStatus::kFailure}) {
    auto mojom_status = mojo::EnumTraits<
        mojom::DownstreamDeliveryStatus,
        stream_transport::DownstreamDeliveryStatus>::ToMojom(status);
    auto round_trip = mojo::EnumTraits<
        mojom::DownstreamDeliveryStatus,
        stream_transport::DownstreamDeliveryStatus>::FromMojom(mojom_status);
    ASSERT_TRUE(round_trip.has_value());
    EXPECT_EQ(*round_trip, status);
  }
}

TEST(BrowserActuatorInternalsMojomTraitsTest, SessionSummaryRoundTrip) {
  stream_transport::SessionSnapshot input;
  input.session_id = "session_1";
  input.start_wall_time = base::Time::FromMillisecondsSinceUnixEpoch(500'000);
  input.end_wall_time = input.start_wall_time + base::Seconds(10);
  input.total_downstream_messages = 3;
  input.total_upstream_messages = 2;
  input.total_events = 5;
  input.events.push_back(MakeEvent(/*is_downstream=*/true));
  input.events.push_back(MakeEvent(/*is_downstream=*/false));

  stream_transport::SessionSnapshot output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::SessionSummary>(
      input, output));
  EXPECT_EQ(output.session_id, "session_1");
  EXPECT_EQ(output.start_wall_time, input.start_wall_time);
  EXPECT_EQ(output.end_wall_time, input.end_wall_time);
  EXPECT_EQ(output.total_downstream_messages, 3u);
  EXPECT_EQ(output.total_upstream_messages, 2u);
  EXPECT_EQ(output.total_events, 5u);
  ASSERT_EQ(output.events.size(), 2u);
  EXPECT_TRUE(output.events[0].is_downstream);
  EXPECT_FALSE(output.events[1].is_downstream);
}

TEST(BrowserActuatorInternalsMojomTraitsTest, ActiveSessionHasNoEndTime) {
  stream_transport::SessionSnapshot input;
  input.session_id = "active";
  input.start_wall_time = base::Time::FromMillisecondsSinceUnixEpoch(500'000);

  stream_transport::SessionSnapshot output;
  output.end_wall_time = base::Time::Now();
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::SessionSummary>(
      input, output));
  EXPECT_FALSE(output.end_wall_time.has_value());
  EXPECT_TRUE(output.events.empty());
}

TEST(BrowserActuatorInternalsMojomTraitsTest, CountsSaturateAtUint32Max) {
  constexpr size_t kHuge =
      static_cast<size_t>(std::numeric_limits<uint32_t>::max()) + 1;
  if constexpr (sizeof(size_t) <= sizeof(uint32_t)) {
    GTEST_SKIP() << "size_t cannot exceed uint32_t on this platform.";
  }
  stream_transport::SessionSnapshot input;
  input.total_downstream_messages = kHuge;
  input.total_upstream_messages = kHuge;
  input.total_events = kHuge;

  stream_transport::SessionSnapshot output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::SessionSummary>(
      input, output));
  EXPECT_EQ(output.total_downstream_messages,
            std::numeric_limits<uint32_t>::max());
  EXPECT_EQ(output.total_upstream_messages,
            std::numeric_limits<uint32_t>::max());
  EXPECT_EQ(output.total_events, std::numeric_limits<uint32_t>::max());
}

TEST(BrowserActuatorInternalsMojomTraitsTest,
     ClientSessionStartStatusEnumTraits) {
  for (auto status : {stream_transport::ClientSessionStartStatus::kPending,
                      stream_transport::ClientSessionStartStatus::kGraduated,
                      stream_transport::ClientSessionStartStatus::kAborted}) {
    auto mojom_status = mojo::EnumTraits<
        mojom::ClientSessionStartStatus,
        stream_transport::ClientSessionStartStatus>::ToMojom(status);
    auto round_trip = mojo::EnumTraits<
        mojom::ClientSessionStartStatus,
        stream_transport::ClientSessionStartStatus>::FromMojom(mojom_status);
    ASSERT_TRUE(round_trip.has_value());
    EXPECT_EQ(*round_trip, status);
  }
}

TEST(BrowserActuatorInternalsMojomTraitsTest,
     ClientSessionStartSummaryRoundTrip) {
  for (int http_code : {0, 200, 503, -106}) {
    stream_transport::ClientSessionStartSnapshot input;
    input.session_id = "start_1";
    input.status = http_code == 200
                       ? stream_transport::ClientSessionStartStatus::kGraduated
                       : stream_transport::ClientSessionStartStatus::kAborted;
    input.http_response_code = http_code;
    input.created_wall_time =
        base::Time::FromMillisecondsSinceUnixEpoch(500'000);
    input.completed_wall_time = input.created_wall_time + base::Seconds(2);
    input.events.push_back(MakeEvent(/*is_downstream=*/false));

    stream_transport::ClientSessionStartSnapshot output;
    ASSERT_TRUE(
        mojo::test::SerializeAndDeserialize<mojom::ClientSessionStartSummary>(
            input, output));
    EXPECT_EQ(output.session_id, "start_1");
    EXPECT_EQ(output.status, input.status);
    EXPECT_EQ(output.http_response_code, http_code);
    EXPECT_EQ(output.created_wall_time, input.created_wall_time);
    EXPECT_EQ(output.completed_wall_time, input.completed_wall_time);
    ASSERT_EQ(output.events.size(), 1u);
    EXPECT_FALSE(output.events[0].is_downstream);
  }
}

TEST(BrowserActuatorInternalsMojomTraitsTest,
     PendingClientSessionStartHasNoCompletedTime) {
  stream_transport::ClientSessionStartSnapshot input;
  input.session_id = "pending_start";
  input.status = stream_transport::ClientSessionStartStatus::kPending;
  input.created_wall_time = base::Time::FromMillisecondsSinceUnixEpoch(500'000);

  stream_transport::ClientSessionStartSnapshot output;
  output.completed_wall_time = base::Time::Now();
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::ClientSessionStartSummary>(
          input, output));
  EXPECT_EQ(output.status,
            stream_transport::ClientSessionStartStatus::kPending);
  EXPECT_EQ(output.http_response_code, 0);
  EXPECT_FALSE(output.completed_wall_time.has_value());
  EXPECT_TRUE(output.events.empty());
}

}  // namespace
}  // namespace browser_actuator
