// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/codec/webrtc_video_encoder.h"

#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/system/sys_info.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "remoting/base/perfetto_trace_producer.h"
#include "remoting/base/perfetto_tracing.h"
#include "remoting/codec/webrtc_video_encoder_vpx.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/perfetto/protos/perfetto/trace/interned_data/interned_data.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_event.pbzero.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace remoting {

namespace {

struct ThreadCountTestCase {
  const char* name;
  int frame_size;
  int num_processors;
  int expected_threads;
};

}  // namespace

TEST(WebrtcVideoEncoderTest, GetEncoderThreadCount_ResolutionTiers) {
  // With 64 logical CPUs, `(num_processors + 1) / 2 == 32`, so none of the
  // resolution tiers are capped by core count.
  constexpr ThreadCountTestCase kCases[] = {
      {"Sub720p_Min", 320, 64, 1},
      {"Sub720p_UpperBoundary", 719, 64, 1},
      {"720p_LowerBoundary", 720, 64, 2},
      {"720p_Portrait1080Width", 1080, 64, 2},
      {"720p_UpperBoundary", 1279, 64, 2},
      {"1280_LowerBoundary", 1280, 64, 4},
      {"1280_UpperBoundary", 1919, 64, 4},
      {"1080p_LowerBoundary", 1920, 64, 8},
      {"1440p", 2560, 64, 8},
      {"1440p_UpperBoundary", 3839, 64, 8},
      {"4K_LowerBoundary", 3840, 64, 16},
      {"4K_UpperBoundary", 5119, 64, 16},
      {"5K_LowerBoundary", 5120, 64, 32},
      {"8K", 7680, 64, 32},
  };

  for (const auto& tc : kCases) {
    SCOPED_TRACE(tc.name);
    EXPECT_EQ(WebrtcVideoEncoder::GetEncoderThreadCountForTesting(
                  tc.frame_size, tc.num_processors),
              tc.expected_threads);
  }
}

TEST(WebrtcVideoEncoderTest, GetEncoderThreadCount_ProcessorCountCap) {
  constexpr ThreadCountTestCase kCases[] = {
      // Single-core and dual-core hosts never drop below 1 thread.
      {"1Cpu_1080p", 1920, 1, 1},
      {"2Cpus_1080p", 1920, 2, 1},
      {"4Cpus_1080p", 1920, 4, 2},
      {"8Cpus_1080p", 1920, 8, 4},
      // 10-14 logical CPUs yield 5-7 threads at 1080p.
      {"10Cpus_1080p", 1920, 10, 5},
      {"12Cpus_1080p", 1920, 12, 6},
      {"14Cpus_1080p", 1920, 14, 7},
      // 15 logical CPUs reach the full 8-thread 1080p tier while capping 4K.
      {"15Cpus_1080p", 1920, 15, 8},
      {"15Cpus_4K", 3840, 15, 8},
      {"31Cpus_4K", 3840, 31, 16},
      {"31Cpus_5K", 5120, 31, 16},
      {"63Cpus_5K", 5120, 63, 32},
  };

  for (const auto& tc : kCases) {
    SCOPED_TRACE(tc.name);
    EXPECT_EQ(WebrtcVideoEncoder::GetEncoderThreadCountForTesting(
                  tc.frame_size, tc.num_processors),
              tc.expected_threads);
  }

  // Verify the production entry point matches the host processor count.
  const int host_cpus = base::SysInfo::NumberOfProcessors();
  EXPECT_EQ(
      WebrtcVideoEncoder::GetEncoderThreadCount(1920),
      WebrtcVideoEncoder::GetEncoderThreadCountForTesting(1920, host_cpus));
}

TEST(WebrtcVideoEncoderTest, FrameStats_AssignsUniqueTraceIdsAndRefreshes) {
  WebrtcVideoEncoder::FrameStats stats1;
  WebrtcVideoEncoder::FrameStats stats2;
  EXPECT_NE(stats1.trace_id, 0u);
  EXPECT_GT(stats2.trace_id, stats1.trace_id);

  std::unique_ptr<WebrtcVideoEncoder::FrameStats> cloned = stats1.Clone();
  EXPECT_EQ(cloned->trace_id, stats1.trace_id);

  stats1.ResetTimestamps(base::TimeTicks::Now());
  EXPECT_GT(stats1.trace_id, stats2.trace_id);
}

TEST(WebrtcVideoEncoderTest, EncodeEmitsFeatureScopedPerfettoSlicesAndFlow) {
  using ::testing::Contains;

  base::test::TaskEnvironment task_environment;
  InitPerfettoTracing("CRD Codec UnitTest");
  base::ScopedClosureRunner reset_perfetto(
      base::BindOnce(&ResetPerfettoTracingForTesting));

  PerfettoTraceProducer producer;
  PerfettoTraceConfig config;
  config.enabled_categories = {"remoting.video", "remoting.debug"};
  base::test::TestFuture<std::vector<uint8_t>> trace_future;
  auto session = producer.StartTracing(config, trace_future.GetCallback());
  ASSERT_NE(session, nullptr);

  std::unique_ptr<WebrtcVideoEncoder> encoder =
      WebrtcVideoEncoderVpx::CreateForVP9();
  auto frame = std::make_unique<webrtc::BasicDesktopFrame>(
      webrtc::DesktopSize(960, 640));
  frame->mutable_updated_region()->SetRect(
      webrtc::DesktopRect::MakeWH(960, 640));

  const uint64_t expected_flow_id = NextPerfettoFrameTraceId();
  WebrtcVideoEncoder::FrameParams params;
  params.bitrate_kbps = 4000;
  params.duration = base::Milliseconds(33);
  params.fps = 30;
  params.key_frame = true;
  params.clear_active_map = true;
  params.screen_id = 0;
  params.trace_id = expected_flow_id;

  bool encode_called = false;
  encoder->Encode(
      std::move(frame), params,
      base::BindOnce(
          [](bool* called, WebrtcVideoEncoder::EncodeResult result,
             std::unique_ptr<WebrtcVideoEncoder::EncodedFrame> encoded) {
            *called = true;
            EXPECT_EQ(result, WebrtcVideoEncoder::EncodeResult::SUCCEEDED);
            EXPECT_NE(encoded, nullptr);
          },
          &encode_called));
  EXPECT_TRUE(encode_called);

  session->StopAndFlush();
  std::vector<uint8_t> trace_bytes = trace_future.Take();
  ASSERT_FALSE(trace_bytes.empty());

  std::set<std::string> event_names;
  std::set<uint64_t> flow_ids;
  perfetto::protos::pbzero::Trace::Decoder trace(trace_bytes.data(),
                                                 trace_bytes.size());
  for (auto packet_it = trace.packet(); packet_it; ++packet_it) {
    perfetto::protos::pbzero::TracePacket::Decoder packet(*packet_it);
    if (packet.has_interned_data()) {
      perfetto::protos::pbzero::InternedData::Decoder interned(
          packet.interned_data());
      for (auto name_it = interned.event_names(); name_it; ++name_it) {
        perfetto::protos::pbzero::EventName::Decoder name(*name_it);
        if (name.has_name()) {
          event_names.insert(name.name().ToStdString());
        }
      }
    }
    if (packet.has_track_event()) {
      perfetto::protos::pbzero::TrackEvent::Decoder event(packet.track_event());
      if (event.has_name()) {
        event_names.insert(event.name().ToStdString());
      }
      for (auto flow_it = event.flow_ids(); flow_it; ++flow_it) {
        flow_ids.insert(*flow_it);
      }
    }
  }

  EXPECT_THAT(event_names, Contains("WebrtcVideoEncoderVpx::EncodeVP9"));
  EXPECT_THAT(event_names, Contains("WebrtcVideoEncoderVpx::Configure"));
  EXPECT_THAT(event_names, Contains("WebrtcVideoEncoderVpx::PrepareImage"));
  EXPECT_THAT(event_names, Contains("ConvertDesktopFrameRegionToYuv"));
  EXPECT_THAT(event_names, Contains("vpx_codec_encode"));
  EXPECT_THAT(event_names, Contains("WebrtcVideoEncoderVpx::ReadEncodedData"));
  EXPECT_THAT(flow_ids, Contains(expected_flow_id));
}

}  // namespace remoting
