// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/cast/sender/performance_metrics_overlay.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <limits>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "media/base/video_codecs.h"
#include "media/base/video_frame.h"
#include "media/base/video_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace media::cast {
namespace {

scoped_refptr<VideoFrame> CreateFilledFrame(VideoPixelFormat format,
                                            const gfx::Size& size,
                                            uint8_t y_val,
                                            uint8_t u_val,
                                            uint8_t v_val) {
  scoped_refptr<VideoFrame> frame =
      VideoFrame::CreateFrame(format, size, gfx::Rect(size), size,
                              base::Seconds(12) + base::Milliseconds(340));
  CHECK(frame);
  std::ranges::fill(frame->GetWritableVisiblePlaneData(VideoFrame::Plane::kY),
                    y_val);
  if (format == PIXEL_FORMAT_I420) {
    std::ranges::fill(frame->GetWritableVisiblePlaneData(VideoFrame::Plane::kU),
                      u_val);
    std::ranges::fill(frame->GetWritableVisiblePlaneData(VideoFrame::Plane::kV),
                      v_val);
  } else if (format == PIXEL_FORMAT_NV12) {
    base::span<uint8_t> uv =
        frame->GetWritableVisiblePlaneData(VideoFrame::Plane::kUV);
    for (size_t i = 0; i + 1 < uv.size(); i += 2) {
      uv[i] = u_val;
      uv[i + 1] = v_val;
    }
  }
  return frame;
}

uint8_t LumaAt(const VideoFrame& frame, int x, int y) {
  const size_t stride =
      static_cast<size_t>(frame.stride(VideoFrame::Plane::kY));
  return frame.GetVisiblePlaneData(
      VideoFrame::Plane::kY)[static_cast<size_t>(y) * stride +
                             static_cast<size_t>(x)];
}

uint8_t MaxLumaInRect(const VideoFrame& frame, const gfx::Rect& rect) {
  uint8_t max_luma = 0;
  for (int y = rect.y(); y < rect.bottom(); ++y) {
    for (int x = rect.x(); x < rect.right(); ++x) {
      max_luma = std::max(max_luma, LumaAt(frame, x, y));
    }
  }
  return max_luma;
}

base::TimeTicks BaseTime() {
  return base::TimeTicks() + base::Seconds(10);
}

PerformanceOverlayMetrics SampleMetrics() {
  return PerformanceOverlayMetrics{
      .video_codec = VideoCodec::kVP8,
      .is_hardware_encoder = false,
      .in_low_latency_mode = false,
      .fps = 30.0,
      .stream_timecode = base::Seconds(12) + base::Milliseconds(340),
      .capture_duration = base::Milliseconds(4),
      .target_bitrate_bps = 4500000,
      .estimated_bandwidth_bps = 6200000,
      .rtt = base::Milliseconds(12),
      .target_playout_delay = base::Milliseconds(400),
      .in_flight_frames = 3,
      .frames_in_encoder = 1,
      .dropped_frames = 0,
      .encode_time = base::Milliseconds(11),
      .encoded_frame_bytes = 18432,
      .encoder_utilization = 0.42,
      .lossiness = 0.68,
  };
}

TEST(PerformanceMetricsOverlayTest, RendersI420WithoutMutatingSource) {
  scoped_refptr<VideoFrame> source =
      CreateFilledFrame(PIXEL_FORMAT_I420, gfx::Size(1280, 720), 180, 40, 220);
  const std::vector<uint8_t> orig_y(
      source->GetVisiblePlaneData(VideoFrame::Plane::kY).begin(),
      source->GetVisiblePlaneData(VideoFrame::Plane::kY).end());

  PerformanceOverlay overlay;
  scoped_refptr<VideoFrame> rendered =
      overlay.Render(BaseTime(), SampleMetrics(), source);
  ASSERT_TRUE(rendered);
  EXPECT_NE(rendered.get(), source.get());

  // Source frame pixels must remain untouched.
  EXPECT_TRUE(std::ranges::equal(
      orig_y, source->GetVisiblePlaneData(VideoFrame::Plane::kY)));

  const PerformanceOverlayLayout layout =
      ComputePerformanceOverlayLayout(1280, 720);
  // Top-left border pixel uses kBorderLuma (72); pixel outside the box is 180.
  EXPECT_EQ(LumaAt(*rendered, layout.margin, layout.margin), 72);
  EXPECT_EQ(LumaAt(*rendered, layout.margin + layout.box_width, layout.margin),
            180);

  // Chroma inside the card is pulled toward neutral gray (128).
  const int uv_x = (layout.margin + layout.padding) / 2;
  const int uv_y = (layout.margin + layout.padding) / 2;
  const size_t u_stride =
      static_cast<size_t>(rendered->stride(VideoFrame::Plane::kU));
  const size_t v_stride =
      static_cast<size_t>(rendered->stride(VideoFrame::Plane::kV));
  EXPECT_GT(rendered->GetVisiblePlaneData(
                VideoFrame::Plane::kU)[static_cast<size_t>(uv_y) * u_stride +
                                       static_cast<size_t>(uv_x)],
            40);
  EXPECT_LT(rendered->GetVisiblePlaneData(
                VideoFrame::Plane::kV)[static_cast<size_t>(uv_y) * v_stride +
                                       static_cast<size_t>(uv_x)],
            220);
}

TEST(PerformanceMetricsOverlayTest, RendersNv12AndNeutralizesChroma) {
  scoped_refptr<VideoFrame> source =
      CreateFilledFrame(PIXEL_FORMAT_NV12, gfx::Size(1920, 1080), 160, 40, 220);
  PerformanceOverlay overlay;
  scoped_refptr<VideoFrame> rendered =
      overlay.Render(BaseTime(), SampleMetrics(), source);
  ASSERT_TRUE(rendered);
  EXPECT_NE(rendered.get(), source.get());

  const PerformanceOverlayLayout layout =
      ComputePerformanceOverlayLayout(1920, 1080);
  EXPECT_EQ(LumaAt(*rendered, layout.margin, layout.margin), 72);
  EXPECT_EQ(LumaAt(*rendered, layout.margin + layout.box_width, layout.margin),
            160);

  const int uv_x = (layout.margin + layout.padding) / 2;
  const int uv_y = (layout.margin + layout.padding) / 2;
  const size_t uv_stride =
      static_cast<size_t>(rendered->stride(VideoFrame::Plane::kUV));
  base::span<const uint8_t> uv =
      rendered->GetVisiblePlaneData(VideoFrame::Plane::kUV);
  const size_t idx =
      static_cast<size_t>(uv_y) * uv_stride + static_cast<size_t>(uv_x) * 2;
  EXPECT_GT(uv[idx], 40);
  EXPECT_LT(uv[idx + 1], 220);
}

TEST(PerformanceMetricsOverlayTest, TooSmallFrameReturnsSourceUnchanged) {
  scoped_refptr<VideoFrame> tiny =
      CreateFilledFrame(PIXEL_FORMAT_I420, gfx::Size(64, 64), 120, 128, 128);
  PerformanceOverlay overlay;
  scoped_refptr<VideoFrame> result =
      overlay.Render(BaseTime(), SampleMetrics(), tiny);
  EXPECT_EQ(result.get(), tiny.get());
  EXPECT_EQ(LumaAt(*result, 0, 0), 120);
}

TEST(PerformanceMetricsOverlayTest, OverloadUtilizationHighlighted) {
  scoped_refptr<VideoFrame> source =
      CreateFilledFrame(PIXEL_FORMAT_I420, gfx::Size(1280, 720), 100, 128, 128);
  PerformanceOverlayMetrics metrics = SampleMetrics();
  metrics.encoder_utilization = 1.25;
  metrics.lossiness = 0.5;

  PerformanceOverlay overlay;
  scoped_refptr<VideoFrame> rendered =
      overlay.Render(BaseTime(), metrics, source);
  ASSERT_TRUE(rendered);

  const PerformanceOverlayLayout layout =
      ComputePerformanceOverlayLayout(1280, 720);
  const int bar_x = layout.margin + layout.padding + 2;
  // Bar 0 (encode > 100%) uses kOverloadBarLuma (255).
  EXPECT_EQ(LumaAt(*rendered, bar_x, layout.first_bar_y + 1), 255);
  // Bar 1 (lossiness 50%) uses kNormalBarLuma (220).
  EXPECT_EQ(LumaAt(*rendered, bar_x, layout.first_bar_y + layout.bar_pitch + 1),
            220);
}

TEST(PerformanceMetricsOverlayTest, FitsAcrossStandardResolutions) {
  const gfx::Size kResolutions[] = {
      {320, 240},   {640, 360},   {1278, 718},  {1280, 720},
      {1918, 1078}, {1920, 1080}, {2560, 1440}, {3840, 2160},
  };
  for (const gfx::Size& size : kResolutions) {
    const PerformanceOverlayLayout layout =
        ComputePerformanceOverlayLayout(size.width(), size.height());
    EXPECT_LE(layout.margin + layout.box_width, size.width())
        << size.ToString();
    EXPECT_LE(layout.margin + layout.box_height, size.height())
        << size.ToString();
  }
  // Slightly cropped tab-capture frames should match nominal 720p/1080p size.
  EXPECT_NEAR(ComputePerformanceOverlayLayout(1278, 718).font_size,
              ComputePerformanceOverlayLayout(1280, 720).font_size, 0.5f);
  EXPECT_NEAR(ComputePerformanceOverlayLayout(1918, 1078).font_size,
              ComputePerformanceOverlayLayout(1920, 1080).font_size, 0.5f);
}

TEST(PerformanceMetricsSmootherTest, HoldsBetweenRefreshesAndAveragesWindow) {
  PerformanceMetricsSmoother smoother({
      .smoothing_window = base::Seconds(1),
      .refresh_interval = base::Milliseconds(500),
  });
  const base::TimeTicks t0 = base::TimeTicks() + base::Seconds(10);

  PerformanceOverlayMetrics m1 = SampleMetrics();
  m1.fps = 20.0;
  m1.encoder_utilization = 0.2;
  const PerformanceOverlayMetrics s1 = smoother.Update(t0, m1);
  EXPECT_DOUBLE_EQ(s1.fps, 20.0);
  EXPECT_DOUBLE_EQ(s1.encoder_utilization, 0.2);

  // Before refresh_interval elapses, the displayed snapshot stays steady.
  PerformanceOverlayMetrics m2 = SampleMetrics();
  m2.fps = 40.0;
  m2.encoder_utilization = 0.6;
  const PerformanceOverlayMetrics s2 =
      smoother.Update(t0 + base::Milliseconds(250), m2);
  EXPECT_DOUBLE_EQ(s2.fps, 20.0);
  EXPECT_DOUBLE_EQ(s2.encoder_utilization, 0.2);

  // At 500 ms, the snapshot refreshes with the average of all 3 samples.
  PerformanceOverlayMetrics m3 = SampleMetrics();
  m3.fps = 60.0;
  m3.encoder_utilization = 1.0;
  const PerformanceOverlayMetrics s3 =
      smoother.Update(t0 + base::Milliseconds(500), m3);
  EXPECT_DOUBLE_EQ(s3.fps, 40.0);
  EXPECT_NEAR(s3.encoder_utilization, 0.6, 1e-6);

  // Structural change (low-latency toggle) refreshes immediately.
  PerformanceOverlayMetrics m4 = SampleMetrics();
  m4.in_low_latency_mode = true;
  m4.fps = 60.0;
  const PerformanceOverlayMetrics s4 =
      smoother.Update(t0 + base::Milliseconds(600), m4);
  EXPECT_TRUE(s4.in_low_latency_mode);

  // Non-finite inputs are sanitized without poisoning averages.
  PerformanceOverlayMetrics m5 = SampleMetrics();
  m5.in_low_latency_mode = true;
  m5.fps = std::numeric_limits<double>::quiet_NaN();
  m5.encoder_utilization = std::numeric_limits<double>::infinity();
  m5.lossiness = std::numeric_limits<double>::quiet_NaN();
  const PerformanceOverlayMetrics s5 =
      smoother.Update(t0 + base::Milliseconds(2000), m5);
  EXPECT_DOUBLE_EQ(s5.fps, 0.0);
  EXPECT_DOUBLE_EQ(s5.encoder_utilization, -1.0);
  EXPECT_FALSE(s5.lossiness.has_value());
}

TEST(PerformanceOverlayTest, TracksEncodedFramesAndRendersOverlay) {
  PerformanceOverlay overlay;
  const base::TimeTicks t0 = base::TimeTicks() + base::Seconds(5);

  overlay.OnFrameEncoded(t0, t0 - base::Milliseconds(10),
                         t0 - base::Milliseconds(2), 16000);
  overlay.OnFrameEncoded(t0 + base::Milliseconds(33),
                         t0 + base::Milliseconds(23),
                         t0 + base::Milliseconds(31), 18000);

  auto source =
      CreateFilledFrame(PIXEL_FORMAT_I420, gfx::Size(1280, 720), 180, 128, 128);
  source->metadata().capture_begin_time = t0 + base::Milliseconds(30);
  source->metadata().capture_end_time = t0 + base::Milliseconds(34);

  auto rendered =
      overlay.Render(t0 + base::Milliseconds(35), SampleMetrics(), source);
  ASSERT_TRUE(rendered);
  EXPECT_NE(rendered.get(), source.get());

  const PerformanceOverlayLayout layout =
      ComputePerformanceOverlayLayout(1280, 720);
  EXPECT_LT(LumaAt(*rendered, layout.margin + 2, layout.margin + 2), 180);

  // Verify real glyphs rasterized in the header region (catches silent
  // SkTypeface::MakeEmpty() fallback, where every interior pixel stays near
  // the darkened backdrop luma ~49).
  const gfx::Rect header_rect(
      layout.margin + layout.padding, layout.margin + layout.padding,
      layout.box_width - 2 * layout.padding, layout.line_height);
  EXPECT_GT(MaxLumaInRect(*rendered, header_rect), 180);

  // Feedback metadata written onto the rendered copy must propagate back to
  // `source` when the copy is destroyed.
  rendered->metadata().processing_time = base::Milliseconds(7);
  EXPECT_FALSE(source->metadata().processing_time.has_value());
  rendered.reset();
  EXPECT_EQ(source->metadata().processing_time, base::Milliseconds(7));
}

TEST(PerformanceOverlayTest, ClearsStaleFpsAndEncodeStatsAfterStall) {
  const base::TimeTicks t0 = BaseTime();
  auto source_no_duration =
      CreateFilledFrame(PIXEL_FORMAT_I420, gfx::Size(1280, 720), 180, 128, 128);
  auto source_with_duration =
      CreateFilledFrame(PIXEL_FORMAT_I420, gfx::Size(1280, 720), 180, 128, 128);
  source_with_duration->metadata().frame_duration = base::Milliseconds(33);

  // Baseline HUD with zero FPS and no encode stats.
  PerformanceOverlay idle_overlay;
  auto idle_frame =
      idle_overlay.Render(t0, SampleMetrics(), source_no_duration);
  ASSERT_TRUE(idle_frame);

  // Before the first encoded frame, `frame_duration` provides fallback FPS.
  PerformanceOverlay fallback_overlay;
  auto fallback_frame =
      fallback_overlay.Render(t0, SampleMetrics(), source_with_duration);
  ASSERT_TRUE(fallback_frame);
  EXPECT_FALSE(std::ranges::equal(
      fallback_frame->GetVisiblePlaneData(VideoFrame::Plane::kY),
      idle_frame->GetVisiblePlaneData(VideoFrame::Plane::kY)));

  // Active encoding populates FPS, encode duration, and encoded frame size.
  PerformanceOverlay overlay;
  overlay.OnFrameEncoded(t0, t0 - base::Milliseconds(10),
                         t0 - base::Milliseconds(2), 16000);
  overlay.OnFrameEncoded(t0 + base::Milliseconds(33),
                         t0 + base::Milliseconds(23),
                         t0 + base::Milliseconds(31), 18000);
  auto active_frame = overlay.Render(t0 + base::Milliseconds(35),
                                     SampleMetrics(), source_with_duration);
  ASSERT_TRUE(active_frame);
  EXPECT_FALSE(std::ranges::equal(
      active_frame->GetVisiblePlaneData(VideoFrame::Plane::kY),
      idle_frame->GetVisiblePlaneData(VideoFrame::Plane::kY)));

  // After >1 s without an encoded frame (plus the 1 s smoothing window), stale
  // FPS and encode stats must clear to zero rather than staying frozen or
  // falling back to `frame_duration`.
  auto stalled_frame = overlay.Render(t0 + base::Milliseconds(2500),
                                      SampleMetrics(), source_with_duration);
  ASSERT_TRUE(stalled_frame);
  EXPECT_TRUE(std::ranges::equal(
      stalled_frame->GetVisiblePlaneData(VideoFrame::Plane::kY),
      idle_frame->GetVisiblePlaneData(VideoFrame::Plane::kY)));
  EXPECT_FALSE(std::ranges::equal(
      stalled_frame->GetVisiblePlaneData(VideoFrame::Plane::kY),
      active_frame->GetVisiblePlaneData(VideoFrame::Plane::kY)));
}

}  // namespace
}  // namespace media::cast
