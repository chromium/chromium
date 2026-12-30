// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <vector>

#include "base/containers/span.h"
#include "base/time/time.h"
#include "media/gpu/h264_rate_control_util.h"
#include "media/gpu/h264_rate_controller.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"
#include "ui/gfx/geometry/size.h"

namespace media {

namespace {

constexpr size_t kMaxFrameBytes = 32u << 20;
constexpr size_t kMaxFramesPerInput = 512;

// Structured fuzzing parameters. The domains below honor the controller's
// input contract: positive HRD buffer sizes and bitrates, frame rates of at
// least 1 fps, and ascending QP ranges, so that fuzzing spends its budget on
// the frame flow rather than on rejected configurations.
struct SettingsFuzz {
  int frame_size_width;
  int frame_size_height;
  float frame_rate_max;
  uint32_t num_temporal_layers;
  int fixed_delta_qp;            // 0 selects an absent fixed_delta_qp.
  int64_t gop_duration_seconds;  // 0 selects an infinite GOP.
  uint8_t content_type;          // 0: camera, 1: display.
  bool ease_hrd_reduction;
};

struct LayerFuzz {
  uint32_t avg_bitrate_increment;
  uint32_t peak_bitrate_increment;
  uint32_t hrd_buffer_size;
  uint32_t min_qp;
  uint32_t max_qp_increment;
  float frame_rate;
};

struct FrameFuzz {
  uint32_t temporal_id;  // Modulo num_temporal_layers at use.
  uint32_t access_unit_bytes;
  uint8_t flags;
  int64_t timestamp_delta_us;
  int resize_width;  // Used when flags has the resize bit set.
  int resize_height;
};

fuzztest::Domain<SettingsFuzz> SettingsDomain() {
  return fuzztest::StructOf<SettingsFuzz>(
      fuzztest::InRange<int>(16, 4096), fuzztest::InRange<int>(16, 4096),
      fuzztest::InRange<float>(1.0f, 240.0f),
      fuzztest::InRange<uint32_t>(
          1u, h264_rate_control_util::kMaxNumTemporalLayers),
      fuzztest::InRange<int>(0, 6), fuzztest::InRange<int64_t>(0, 120),
      fuzztest::InRange<uint8_t>(0, 1), fuzztest::Arbitrary<bool>());
}

fuzztest::Domain<LayerFuzz> LayerDomain() {
  return fuzztest::StructOf<LayerFuzz>(
      fuzztest::InRange<uint32_t>(1u, 100'000'000u),
      fuzztest::InRange<uint32_t>(0u, 100'000'000u),
      fuzztest::InRange<uint32_t>(1u, 64u << 20),
      fuzztest::InRange<uint32_t>(h264_rate_control_util::kQPMin,
                                  h264_rate_control_util::kQPMax),
      fuzztest::InRange<uint32_t>(
          0u, h264_rate_control_util::kQPMax - h264_rate_control_util::kQPMin),
      fuzztest::InRange<float>(1.0f, 240.0f));
}

fuzztest::Domain<FrameFuzz> FrameDomain() {
  return fuzztest::StructOf<FrameFuzz>(
      fuzztest::InRange<uint32_t>(
          0u, h264_rate_control_util::kMaxNumTemporalLayers - 1u),
      fuzztest::InRange<uint32_t>(0u, kMaxFrameBytes),
      fuzztest::Arbitrary<uint8_t>(), fuzztest::InRange<int64_t>(100, 100'000),
      fuzztest::InRange<int>(16, 4096), fuzztest::InRange<int>(16, 4096));
}

// Runs a sequence of QP estimation and frame completion calls. The first
// frame is intra; afterwards a frame is intra with probability 1/64. The
// controller is occasionally reset, always followed by a new intra frame.
void SettingsAndFramesDoNotCrash(SettingsFuzz settings_fuzz,
                                 std::vector<LayerFuzz> layers,
                                 std::vector<FrameFuzz> frames) {
  H264RateControllerSettings settings;
  settings.frame_size = gfx::Size(settings_fuzz.frame_size_width,
                                  settings_fuzz.frame_size_height);
  settings.frame_rate_max = settings_fuzz.frame_rate_max;
  settings.num_temporal_layers = settings_fuzz.num_temporal_layers;
  if (settings_fuzz.fixed_delta_qp != 0) {
    settings.fixed_delta_qp = settings_fuzz.fixed_delta_qp;
  }
  // Zero duration selects an infinite GOP.
  settings.gop_max_duration =
      settings_fuzz.gop_duration_seconds == 0
          ? base::TimeDelta()
          : base::Seconds(settings_fuzz.gop_duration_seconds);
  settings.content_type =
      settings_fuzz.content_type == 0
          ? VideoEncodeAccelerator::Config::ContentType::kCamera
          : VideoEncodeAccelerator::Config::ContentType::kDisplay;
  settings.ease_hrd_reduction = settings_fuzz.ease_hrd_reduction;

  // The average bitrate of a layer includes the bits of all lower layers, so
  // the values are non-decreasing across layers.
  uint32_t avg_bitrate = 0;
  for (size_t i = 0; i < settings.num_temporal_layers; ++i) {
    const LayerFuzz& layer_fuzz = layers[i];
    H264RateControllerLayerSettings layer;
    avg_bitrate += layer_fuzz.avg_bitrate_increment;
    layer.avg_bitrate = avg_bitrate;
    layer.peak_bitrate = avg_bitrate + layer_fuzz.peak_bitrate_increment;
    layer.hrd_buffer_size = layer_fuzz.hrd_buffer_size;
    layer.min_qp = layer_fuzz.min_qp;
    layer.max_qp = std::min(layer_fuzz.min_qp + layer_fuzz.max_qp_increment,
                            h264_rate_control_util::kQPMax);
    layer.frame_rate = layer_fuzz.frame_rate;
    settings.layer_settings.push_back(layer);
  }

  H264RateController rate_controller(settings);

  base::TimeDelta timestamp;
  bool force_intra = true;
  for (const FrameFuzz& frame : frames) {
    const size_t temporal_id = frame.temporal_id % settings.num_temporal_layers;
    timestamp += base::Microseconds(frame.timestamp_delta_us);

    const bool intra = force_intra || (frame.flags & 0x3f) == 0;
    force_intra = false;
    if (intra) {
      rate_controller.EstimateIntraFrameQP(timestamp);
      rate_controller.FinishIntraFrame(frame.access_unit_bytes, timestamp);
    } else {
      rate_controller.EstimateInterFrameQP(temporal_id, timestamp);
      rate_controller.FinishInterFrame(temporal_id, frame.access_unit_bytes,
                                       timestamp);
    }

    // Occasionally change the frame size and restart the controller.
    if ((frame.flags & 0x40) != 0) {
      rate_controller.UpdateFrameSize(
          gfx::Size(frame.resize_width, frame.resize_height));
    }
    if ((frame.flags & 0x80) != 0) {
      rate_controller.reset_frame_number();
      force_intra = true;
    }
  }

  std::array<int, h264_rate_control_util::kMaxNumTemporalLayers> fullness = {};
  rate_controller.GetHRDBufferFullness(base::span<int>(fullness), timestamp);
}

FUZZ_TEST(H264RateControllerFuzzTest, SettingsAndFramesDoNotCrash)
    .WithDomains(SettingsDomain(),
                 fuzztest::VectorOf(LayerDomain())
                     .WithSize(h264_rate_control_util::kMaxNumTemporalLayers),
                 fuzztest::VectorOf(FrameDomain())
                     .WithMinSize(1)
                     .WithMaxSize(kMaxFramesPerInput));

}  // namespace

}  // namespace media
