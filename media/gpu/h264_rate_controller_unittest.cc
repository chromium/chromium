// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/h264_rate_controller.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

#include "base/logging.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {
namespace {
constexpr uint32_t kCommonAvgBitrate = 1000000;   // bits per second
constexpr uint32_t kCommonPeakBitrate = 2000000;  // bits per second
constexpr int kCommonFps = 30;
constexpr int kCommonFpsMax = 30;
constexpr uint32_t kCommonFrameHeight = 600;
constexpr uint32_t kCommonFrameWidth = 800;
constexpr size_t kCommonHRDBufferSize = 40000;  // bytes
constexpr base::TimeDelta kCommonGopMaxDuration = base::Seconds(4);
constexpr uint32_t kCommonQpMax = 51u;
constexpr uint32_t kCommonQpMin = 1u;
constexpr size_t kLayer0Index = 0;
constexpr size_t kLayer1Index = 1;
constexpr size_t kLayer2Index = 2;
constexpr size_t kL1T3NumTemporalLayers = 3;

// Temporal layer of each frame in the L1T3 pattern.
constexpr auto kL1T3LayerPattern = std::to_array<size_t>(
    {kLayer0Index, kLayer2Index, kLayer1Index, kLayer2Index});

// Test H264RateControllerTest executes various operations on the H264 Rate
// Controller component. A test sequence of predefined frames is filled into the
// rate controller and the controller state is compared with the expected
// values.
class H264RateControllerTest : public testing::Test {
 public:
  struct RateControllerTestValues {
    bool is_buffer_full;
    size_t buffer_size;
    size_t buffer_bytes;
    size_t buffer_bytes_remaining;
    size_t last_frame_buffer_bytes;
    float frame_rate_mean_min;
    float frame_rate_mean_max;
    size_t last_frame_size_target;
    int buffer_fullness;
  };

  H264RateControllerTest() = default;

  void SetUp() override {
    rate_controller_settings_.content_type =
        VideoEncodeAccelerator::Config::ContentType::kCamera;
    rate_controller_settings_.frame_size.SetSize(kCommonFrameWidth,
                                                 kCommonFrameHeight);
    rate_controller_settings_.num_temporal_layers = 1;
    rate_controller_settings_.gop_max_duration = kCommonGopMaxDuration;
    rate_controller_settings_.frame_rate_max = kCommonFpsMax;
    rate_controller_settings_.layer_settings.emplace_back();
    rate_controller_settings_.layer_settings[0].avg_bitrate = kCommonAvgBitrate;
    rate_controller_settings_.layer_settings[0].hrd_buffer_size =
        kCommonHRDBufferSize;
    rate_controller_settings_.layer_settings[0].min_qp = kCommonQpMin;
    rate_controller_settings_.layer_settings[0].max_qp = kCommonQpMax;
    rate_controller_settings_.layer_settings[0].frame_rate = kCommonFps;

    // Copy operation test
    H264RateControllerSettings rate_controller_settings_copy =
        rate_controller_settings_;
    rate_controller_settings_ = rate_controller_settings_copy;
  }

 protected:
  // Configures three temporal layers in the L1T3 pattern. The layers take 50%,
  // 20% and 30% of the bitrate. Like the bitrate, the HRD buffer size and the
  // frame rate of a layer include all the lower layers.
  void SetUpThreeTemporalLayers() {
    constexpr auto kLayerBitrateShares =
        std::to_array<float>({0.5f, 0.7f, 1.0f});
    rate_controller_settings_.num_temporal_layers = kL1T3NumTemporalLayers;
    rate_controller_settings_.layer_settings.resize(kL1T3NumTemporalLayers);
    for (size_t i = 0; i < kL1T3NumTemporalLayers; ++i) {
      H264RateControllerLayerSettings& layer =
          rate_controller_settings_.layer_settings[i];
      layer.avg_bitrate =
          static_cast<uint32_t>(kCommonAvgBitrate * kLayerBitrateShares[i]);
      layer.peak_bitrate = layer.avg_bitrate;
      layer.hrd_buffer_size =
          static_cast<size_t>(kCommonHRDBufferSize * kLayerBitrateShares[i]);
      layer.min_qp = kCommonQpMin;
      layer.max_qp = kCommonQpMax;
      layer.frame_rate =
          kCommonFps /
          static_cast<float>(1 << (kL1T3NumTemporalLayers - 1 - i));
    }
  }

  // Runs a loop of predefined encoded frames. The default frame sequence
  // contains two intra frames at the beginning and in the middle of the
  // sequence. There are custom test sequences provided (identified by
  // `test_sequence_number`) which are used to set the Rate Controller into
  // specific state during QP estimation. In each cycle the following methods
  // are executed on the rate controller:
  // 1. ShrinkHRDBuffers()
  // 2. EstimateIntraFrameQP() or EstimateInterFrameQP()
  // 3. FinishIntraFrame() or FinishInterFrame()
  int RunTestSequence(uint32_t avg_bitrate,
                      int fps,
                      int frame_count,
                      size_t num_temporal_layers,
                      int test_sequence_number,
                      int start_frame_index,
                      int& last_intra_frame_qp,
                      int& last_inter_frame_qp) {
    constexpr size_t kFirstIntraFrameIndex = 0;
    const size_t kSecondIntraFrameIndex = frame_count / 2;
    size_t frame_size = avg_bitrate / 8 / fps;
    std::vector<size_t> frames;
    // Two temporal layers test.
    std::vector<size_t> custom_frames_1{12500, 3000,  4000, 3000, 4000,
                                        15000, 13000, 2500, 3700, 3200,
                                        3500,  3000,  3500, 3000, 2000};
    // Two temporal layers test with Fixed Delta QP mode enabled.
    std::vector<size_t> custom_frames_2{12500, 3000, 4000, 3000, 4000, 15000,
                                        13000, 2500, 3700, 3200, 0,    0};
    for (int i = 0; i < frame_count; ++i) {
      if (test_sequence_number == 1) {
        if (i < 14) {
          frames.push_back(custom_frames_1[i]);
        } else {
          frames.push_back(custom_frames_1[14]);
        }
      } else if (test_sequence_number == 2) {
        if (i < 10) {
          frames.push_back(custom_frames_2[i]);
        } else {
          frames.push_back(custom_frames_2[10]);
        }
      } else if (test_sequence_number == 3) {
        frames.push_back(0);
      } else {
        frames.push_back(frame_size);
      }
    }

    if (test_sequence_number <= 0) {
      frames[kFirstIntraFrameIndex] = frames[kFirstIntraFrameIndex] * 3;
      frames[kSecondIntraFrameIndex] = frames[kSecondIntraFrameIndex] * 3;
    }

    base::TimeDelta timestamp = base::Microseconds(
        start_frame_index * base::Time::kMicrosecondsPerSecond / fps);
    size_t layer_index = 0;
    size_t frame_index = 0;
    for (size_t encoded_size : frames) {
      if (num_temporal_layers > 1) {
        if (frame_index == kFirstIntraFrameIndex ||
            (test_sequence_number <= 0 &&
             frame_index == kSecondIntraFrameIndex) ||
            layer_index == 1) {
          layer_index = 0;
        } else {
          layer_index = 1;
        }
      }

      for (size_t i = 0; i < num_temporal_layers; ++i) {
        rate_controller_->temporal_layers(i).ShrinkHRDBuffer(timestamp);
      }

      if (frame_index == kFirstIntraFrameIndex ||
          (test_sequence_number <= 0 &&
           frame_index == kSecondIntraFrameIndex)) {
        rate_controller_->EstimateIntraFrameQP(timestamp);
        last_intra_frame_qp =
            rate_controller_->temporal_layers(layer_index).curr_frame_qp();
        rate_controller_->FinishIntraFrame(encoded_size, timestamp);
      } else {
        rate_controller_->EstimateInterFrameQP(layer_index, timestamp);
        last_inter_frame_qp =
            rate_controller_->temporal_layers(layer_index).curr_frame_qp();
        rate_controller_->FinishInterFrame(layer_index, encoded_size,
                                           timestamp);
      }

      ++frame_index;
      timestamp += base::Microseconds(base::Time::kMicrosecondsPerSecond / fps);
    }

    return start_frame_index + frame_count;
  }

  std::unique_ptr<H264RateController> rate_controller_;
  H264RateControllerSettings rate_controller_settings_;
};

// Test Cases

// The test runs a predefined sequence of frame sizes and checks the Rate
// Controller status after running the sequence.
TEST_F(H264RateControllerTest, RunH264RateController1TemporalLayerTest) {
  constexpr size_t kTestSequenceFrameCount = 30;
  constexpr RateControllerTestValues kExpectedValues1 = {
      false, 40000, 0, 40000, 0, 29.9f, 30.1f, 0, 0};
  constexpr RateControllerTestValues kExpectedValues2 = {
      false, 40000, 16633, 23367, 20801, 29.9f, 30.1f, 4104, 41};
  constexpr int kExpectedIntraFrameQP2 = 34;
  constexpr int kExpectedInterFrameQP2 = 36;

  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  rate_controller_->reset_frame_number();

  std::array<int, 1> buffer_fullness_array = {0};
  base::span<int> buffer_fullness_values(buffer_fullness_array);

  EXPECT_EQ(kExpectedValues1.buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesAtTime(base::TimeDelta()));
  EXPECT_EQ(kExpectedValues1.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesRemainingAtTime(base::TimeDelta()));
  EXPECT_LT(kExpectedValues1.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValues1.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValues1.is_buffer_full,
            rate_controller_->temporal_layers(kLayer0Index).is_buffer_full());
  EXPECT_EQ(kExpectedValues1.buffer_size,
            rate_controller_->temporal_layers(kLayer0Index).buffer_size());
  EXPECT_EQ(kExpectedValues1.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValues1.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values,
                                         base::TimeDelta());
  EXPECT_EQ(kExpectedValues1.buffer_fullness,
            buffer_fullness_values[kLayer0Index]);

  int start_frame_index = 0;
  int last_intra_frame_qp;
  int last_inter_frame_qp;
  int last_frame_index = RunTestSequence(
      kCommonAvgBitrate, kCommonFps, kTestSequenceFrameCount,
      rate_controller_settings_.num_temporal_layers, 0, start_frame_index,
      last_intra_frame_qp, last_inter_frame_qp);
  base::TimeDelta timestamp = base::Microseconds(
      last_frame_index * base::Time::kMicrosecondsPerSecond / kCommonFps);

  EXPECT_EQ(kExpectedIntraFrameQP2, last_intra_frame_qp);
  EXPECT_EQ(kExpectedInterFrameQP2, last_inter_frame_qp);

  EXPECT_EQ(kExpectedValues2.buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(kExpectedValues2.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesRemainingAtTime(timestamp));
  EXPECT_LT(kExpectedValues2.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValues2.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValues2.is_buffer_full,
            rate_controller_->temporal_layers(kLayer0Index).is_buffer_full());
  EXPECT_EQ(kExpectedValues2.buffer_size,
            rate_controller_->temporal_layers(kLayer0Index).buffer_size());
  EXPECT_EQ(kExpectedValues2.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValues2.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values, timestamp);
  EXPECT_EQ(kExpectedValues2.buffer_fullness,
            buffer_fullness_values[kLayer0Index]);
}

TEST_F(H264RateControllerTest, RunH264RateController2TemporalLayersTest) {
  constexpr size_t kTestSequenceFrameCount = 30;
  constexpr RateControllerTestValues kExpectedValuesLayer01 = {
      false, 26666, 0, 26666, 0, 29.9f, 30.1f, 0, 0};
  constexpr RateControllerTestValues kExpectedValuesLayer11 = {
      false, 40000, 0, 40000, 0, 29.9f, 30.1f, 0, 0};
  constexpr RateControllerTestValues kExpectedValuesLayer02 = {
      false, 26666, 1387, 25279, 4166, 15.0f, 15.1f, 6344, 5};
  constexpr RateControllerTestValues kExpectedValuesLayer12 = {
      false, 40000, 16633, 23367, 20801, 15.0f, 15.1f, 3214, 41};
  constexpr int kExpectedIntraFrameQP2 = 34;
  constexpr int kExpectedInterFrameQP2 = 29;
  constexpr RateControllerTestValues kExpectedValuesLayer03 = {
      false, 26666, 0, 26666, 2000, 15.0f, 15.1f, 8011, 0};
  constexpr RateControllerTestValues kExpectedValuesLayer13 = {
      false, 40000, 522, 39478, 4690, 15.0f, 15.1f, 4821, 1};
  constexpr int kExpectedIntraFrameQP3 = 34;
  constexpr int kExpectedInterFrameQP3 = 44;

  rate_controller_settings_.num_temporal_layers = 2;
  rate_controller_settings_.layer_settings[0].avg_bitrate =
      kCommonAvgBitrate * 2 / 3;
  rate_controller_settings_.layer_settings[0].hrd_buffer_size =
      kCommonHRDBufferSize * 2 / 3;
  rate_controller_settings_.layer_settings[0].frame_rate = kCommonFps / 2;
  rate_controller_settings_.layer_settings.emplace_back();
  rate_controller_settings_.layer_settings[1].avg_bitrate = kCommonAvgBitrate;
  rate_controller_settings_.layer_settings[1].hrd_buffer_size =
      kCommonHRDBufferSize;
  rate_controller_settings_.layer_settings[1].min_qp = kCommonQpMin;
  rate_controller_settings_.layer_settings[1].max_qp = kCommonQpMax;
  rate_controller_settings_.layer_settings[1].frame_rate = kCommonFps;

  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  std::array<int, 2> buffer_fullness_array = {0, 0};
  base::span<int> buffer_fullness_values(buffer_fullness_array);

  EXPECT_EQ(kExpectedValuesLayer01.buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesAtTime(base::TimeDelta()));
  EXPECT_EQ(kExpectedValuesLayer01.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesRemainingAtTime(base::TimeDelta()));
  EXPECT_LT(kExpectedValuesLayer01.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer01.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer01.is_buffer_full,
            rate_controller_->temporal_layers(kLayer0Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer01.buffer_size,
            rate_controller_->temporal_layers(kLayer0Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer01.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer01.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values,
                                         base::TimeDelta());
  EXPECT_EQ(kExpectedValuesLayer01.buffer_fullness,
            buffer_fullness_values[kLayer0Index]);
  EXPECT_EQ(kExpectedValuesLayer11.buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesAtTime(base::TimeDelta()));
  EXPECT_EQ(kExpectedValuesLayer11.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesRemainingAtTime(base::TimeDelta()));
  EXPECT_LT(kExpectedValuesLayer11.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer11.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer11.is_buffer_full,
            rate_controller_->temporal_layers(kLayer1Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer11.buffer_size,
            rate_controller_->temporal_layers(kLayer1Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer11.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer11.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values,
                                         base::TimeDelta());
  EXPECT_EQ(kExpectedValuesLayer11.buffer_fullness,
            buffer_fullness_values[kLayer1Index]);

  int start_frame_index = 0;
  int last_intra_frame_qp;
  int last_inter_frame_qp;
  int last_frame_index = RunTestSequence(
      kCommonAvgBitrate, kCommonFps, kTestSequenceFrameCount,
      rate_controller_settings_.num_temporal_layers, 0, start_frame_index,
      last_intra_frame_qp, last_inter_frame_qp);
  base::TimeDelta timestamp = base::Microseconds(
      last_frame_index * base::Time::kMicrosecondsPerSecond / kCommonFps);

  EXPECT_EQ(kExpectedIntraFrameQP2, last_intra_frame_qp);
  EXPECT_EQ(kExpectedInterFrameQP2, last_inter_frame_qp);

  EXPECT_EQ(kExpectedValuesLayer02.buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(kExpectedValuesLayer02.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesRemainingAtTime(timestamp));
  EXPECT_LT(kExpectedValuesLayer02.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer02.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer02.is_buffer_full,
            rate_controller_->temporal_layers(kLayer0Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer02.buffer_size,
            rate_controller_->temporal_layers(kLayer0Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer02.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer02.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values, timestamp);
  EXPECT_EQ(kExpectedValuesLayer02.buffer_fullness,
            buffer_fullness_values[kLayer0Index]);
  EXPECT_EQ(kExpectedValuesLayer12.buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(kExpectedValuesLayer12.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesRemainingAtTime(timestamp));
  EXPECT_LT(kExpectedValuesLayer12.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer12.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer12.is_buffer_full,
            rate_controller_->temporal_layers(kLayer1Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer12.buffer_size,
            rate_controller_->temporal_layers(kLayer1Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer12.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer12.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values, timestamp);
  EXPECT_EQ(kExpectedValuesLayer12.buffer_fullness,
            buffer_fullness_values[kLayer1Index]);

  // Run test sequence 1
  // The following use cases are tested:
  //   1. Start Limit Base QP procedure in ClipInterFrameQP(). The buffer size
  //      gradually decreases and the Limit Base QP is turned off when the
  //      buffer fullness of the enhanced layer reaches 35%.
  //   2. Adjusting the min_qp value in ClipInterFrameQP() method when the
  //      buffer reaches full capacity.
  //   3. Setting the overshooting timestamp and increasing min_qp and max_qp in
  //      ClipInterFrameQP().
  //   4. The QP is set to maximum value when the buffer is full in
  //      EstimateInterFrameQP() method.
  start_frame_index = last_frame_index;
  last_frame_index = RunTestSequence(
      kCommonAvgBitrate, kCommonFps, kTestSequenceFrameCount,
      rate_controller_settings_.num_temporal_layers, 1, start_frame_index,
      last_intra_frame_qp, last_inter_frame_qp);
  timestamp = base::Microseconds(
      last_frame_index * base::Time::kMicrosecondsPerSecond / kCommonFps);

  EXPECT_EQ(kExpectedIntraFrameQP3, last_intra_frame_qp);
  EXPECT_EQ(kExpectedInterFrameQP3, last_inter_frame_qp);

  EXPECT_EQ(kExpectedValuesLayer03.buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(kExpectedValuesLayer03.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesRemainingAtTime(timestamp));
  EXPECT_LT(kExpectedValuesLayer03.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer03.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer03.is_buffer_full,
            rate_controller_->temporal_layers(kLayer0Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer03.buffer_size,
            rate_controller_->temporal_layers(kLayer0Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer03.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer03.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values, timestamp);
  EXPECT_EQ(kExpectedValuesLayer03.buffer_fullness,
            buffer_fullness_values[kLayer0Index]);
  EXPECT_EQ(kExpectedValuesLayer13.buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(kExpectedValuesLayer13.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesRemainingAtTime(timestamp));
  EXPECT_LT(kExpectedValuesLayer13.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer13.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer13.is_buffer_full,
            rate_controller_->temporal_layers(kLayer1Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer13.buffer_size,
            rate_controller_->temporal_layers(kLayer1Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer13.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer13.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values, timestamp);
  EXPECT_EQ(kExpectedValuesLayer13.buffer_fullness,
            buffer_fullness_values[kLayer1Index]);
}

TEST_F(H264RateControllerTest,
       RunH264RateController2TemporalLayersBelow3FpsTest) {
  constexpr int kFps = 2;
  constexpr int kTestSequenceFrameCount = 60;

  rate_controller_settings_.num_temporal_layers = 2;
  rate_controller_settings_.layer_settings[0].avg_bitrate =
      kCommonAvgBitrate * 2 / 3;
  rate_controller_settings_.layer_settings[0].hrd_buffer_size =
      kCommonHRDBufferSize * 2 / 3;
  rate_controller_settings_.layer_settings[0].frame_rate = kFps / 2;
  rate_controller_settings_.layer_settings.emplace_back();
  rate_controller_settings_.layer_settings[1].avg_bitrate = kCommonAvgBitrate;
  rate_controller_settings_.layer_settings[1].hrd_buffer_size =
      kCommonHRDBufferSize;
  rate_controller_settings_.layer_settings[1].min_qp = kCommonQpMin;
  rate_controller_settings_.layer_settings[1].max_qp = kCommonQpMax;
  rate_controller_settings_.layer_settings[1].frame_rate = kFps;

  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  int last_intra_frame_qp;
  int last_inter_frame_qp;
  // All-zero frame sizes drain the HRD buffers and walk the base layer QP
  // down toward the minimum.
  RunTestSequence(kCommonAvgBitrate, kFps, kTestSequenceFrameCount,
                  rate_controller_settings_.num_temporal_layers, 3, 0,
                  last_intra_frame_qp, last_inter_frame_qp);
  EXPECT_GE(last_inter_frame_qp, static_cast<int>(kCommonQpMin));
}

TEST_F(H264RateControllerTest,
       RunH264RateController2TemporalLayersFixedDeltaQPTest) {
  constexpr size_t kTestSequenceFrameCount = 30;
  constexpr uint32_t kQpMin = 25;
  constexpr RateControllerTestValues kExpectedValuesLayer01 = {
      false, 26666, 0, 26666, 0, 29.9f, 30.1f, 0, 0};
  constexpr RateControllerTestValues kExpectedValuesLayer11 = {
      false, 40000, 0, 40000, 0, 29.9f, 30.1f, 0, 0};
  constexpr int kExpectedIntraFrameQP2 = 28;
  constexpr int kExpectedInterFrameQP2 = 30;
  constexpr RateControllerTestValues kExpectedValuesLayer02 = {
      false, 26666, 1387, 25279, 4166, 15.0f, 15.1f, 3790, 5};
  constexpr RateControllerTestValues kExpectedValuesLayer12 = {
      false, 40000, 16633, 23367, 20801, 15.0f, 15.1f, 0, 41};
  constexpr int kExpectedIntraFrameQP3 = 39;
  constexpr int kExpectedInterFrameQP3 = 25;
  constexpr RateControllerTestValues kExpectedValuesLayer03 = {
      false, 26666, 0, 26666, 0, 15.0f, 15.1f, 8007, 0};
  constexpr RateControllerTestValues kExpectedValuesLayer13 = {
      false, 40000, 0, 40000, 0, 15.0f, 15.1f, 1333, 0};

  rate_controller_settings_.content_type =
      VideoEncodeAccelerator::Config::ContentType::kDisplay;
  rate_controller_settings_.fixed_delta_qp = 0;
  rate_controller_settings_.num_temporal_layers = 2;
  rate_controller_settings_.layer_settings[0].avg_bitrate =
      kCommonAvgBitrate * 2 / 3;
  rate_controller_settings_.layer_settings[0].hrd_buffer_size =
      kCommonHRDBufferSize * 2 / 3;
  rate_controller_settings_.layer_settings[0].min_qp = kQpMin;
  rate_controller_settings_.layer_settings[0].frame_rate = kCommonFps / 2;
  rate_controller_settings_.layer_settings.emplace_back();
  rate_controller_settings_.layer_settings[1].avg_bitrate = kCommonAvgBitrate;
  rate_controller_settings_.layer_settings[1].hrd_buffer_size =
      kCommonHRDBufferSize;
  rate_controller_settings_.layer_settings[1].min_qp = kQpMin;
  rate_controller_settings_.layer_settings[1].max_qp = kCommonQpMax;
  rate_controller_settings_.layer_settings[1].frame_rate = kCommonFps;

  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  std::array<int, 2> buffer_fullness_array = {0, 0};
  base::span<int> buffer_fullness_values(buffer_fullness_array);

  EXPECT_EQ(kExpectedValuesLayer01.buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesAtTime(base::TimeDelta()));
  EXPECT_EQ(kExpectedValuesLayer01.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesRemainingAtTime(base::TimeDelta()));
  EXPECT_LT(kExpectedValuesLayer01.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer01.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer01.is_buffer_full,
            rate_controller_->temporal_layers(kLayer0Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer01.buffer_size,
            rate_controller_->temporal_layers(kLayer0Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer01.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer01.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values,
                                         base::TimeDelta());
  EXPECT_EQ(kExpectedValuesLayer01.buffer_fullness,
            buffer_fullness_values[kLayer0Index]);
  EXPECT_EQ(kExpectedValuesLayer11.buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesAtTime(base::TimeDelta()));
  EXPECT_EQ(kExpectedValuesLayer11.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesRemainingAtTime(base::TimeDelta()));
  EXPECT_LT(kExpectedValuesLayer11.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer11.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer11.is_buffer_full,
            rate_controller_->temporal_layers(kLayer1Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer11.buffer_size,
            rate_controller_->temporal_layers(kLayer1Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer11.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer11.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values,
                                         base::TimeDelta());
  EXPECT_EQ(kExpectedValuesLayer11.buffer_fullness,
            buffer_fullness_values[kLayer1Index]);

  int start_frame_index = 0;
  int last_intra_frame_qp;
  int last_inter_frame_qp;
  int last_frame_index = RunTestSequence(
      kCommonAvgBitrate, kCommonFps, kTestSequenceFrameCount,
      rate_controller_settings_.num_temporal_layers, 0, start_frame_index,
      last_intra_frame_qp, last_inter_frame_qp);
  base::TimeDelta timestamp = base::Microseconds(
      last_frame_index * base::Time::kMicrosecondsPerSecond / kCommonFps);

  EXPECT_EQ(kExpectedIntraFrameQP2, last_intra_frame_qp);
  EXPECT_EQ(kExpectedInterFrameQP2, last_inter_frame_qp);

  EXPECT_EQ(kExpectedValuesLayer02.buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(kExpectedValuesLayer02.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesRemainingAtTime(timestamp));
  EXPECT_LT(kExpectedValuesLayer02.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer02.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer02.is_buffer_full,
            rate_controller_->temporal_layers(kLayer0Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer02.buffer_size,
            rate_controller_->temporal_layers(kLayer0Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer02.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer02.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values, timestamp);
  EXPECT_EQ(kExpectedValuesLayer02.buffer_fullness,
            buffer_fullness_values[kLayer0Index]);
  EXPECT_EQ(kExpectedValuesLayer12.buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(kExpectedValuesLayer12.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesRemainingAtTime(timestamp));
  EXPECT_LT(kExpectedValuesLayer12.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer12.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer12.is_buffer_full,
            rate_controller_->temporal_layers(kLayer1Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer12.buffer_size,
            rate_controller_->temporal_layers(kLayer1Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer12.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer12.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values, timestamp);
  EXPECT_EQ(kExpectedValuesLayer12.buffer_fullness,
            buffer_fullness_values[kLayer1Index]);

  // Run test sequences 2 and 3
  // The following use cases are tested:
  //   1. The QP difference between enhanced and base layers is more than 4.
  //      This indicates the HRD overflow and the min_qp is increased. The
  //      ClipInterFrameQP() method handles this scenario.
  //   2. The test sequence triggers the setting of undershoot_delta_qp. Under
  //      this condition, the QP for the enhanced layer is reduced by the
  //      undershoot value within the EstimateInterFrameQP() method.
  start_frame_index = last_frame_index;
  last_frame_index = RunTestSequence(
      kCommonAvgBitrate, kCommonFps, kTestSequenceFrameCount,
      rate_controller_settings_.num_temporal_layers, 2, start_frame_index,
      last_intra_frame_qp, last_inter_frame_qp);
  timestamp = base::Microseconds(
      last_frame_index * base::Time::kMicrosecondsPerSecond / kCommonFps);

  start_frame_index = last_frame_index;
  last_frame_index = RunTestSequence(
      kCommonAvgBitrate, kCommonFps, kTestSequenceFrameCount,
      rate_controller_settings_.num_temporal_layers, 3, start_frame_index,
      last_intra_frame_qp, last_inter_frame_qp);
  timestamp = base::Microseconds(
      last_frame_index * base::Time::kMicrosecondsPerSecond / kCommonFps);

  EXPECT_EQ(kExpectedIntraFrameQP3, last_intra_frame_qp);
  EXPECT_EQ(kExpectedInterFrameQP3, last_inter_frame_qp);

  EXPECT_EQ(kExpectedValuesLayer03.buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(kExpectedValuesLayer03.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesRemainingAtTime(timestamp));
  EXPECT_LT(kExpectedValuesLayer03.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer03.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer03.is_buffer_full,
            rate_controller_->temporal_layers(kLayer0Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer03.buffer_size,
            rate_controller_->temporal_layers(kLayer0Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer03.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer03.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values, timestamp);
  EXPECT_EQ(kExpectedValuesLayer03.buffer_fullness,
            buffer_fullness_values[kLayer0Index]);
  EXPECT_EQ(kExpectedValuesLayer13.buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(kExpectedValuesLayer13.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer1Index)
                .GetBufferBytesRemainingAtTime(timestamp));
  EXPECT_LT(kExpectedValuesLayer13.frame_rate_mean_min,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_GT(kExpectedValuesLayer13.frame_rate_mean_max,
            rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean());
  EXPECT_EQ(kExpectedValuesLayer13.is_buffer_full,
            rate_controller_->temporal_layers(kLayer1Index).is_buffer_full());
  EXPECT_EQ(kExpectedValuesLayer13.buffer_size,
            rate_controller_->temporal_layers(kLayer1Index).buffer_size());
  EXPECT_EQ(kExpectedValuesLayer13.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_buffer_bytes());
  EXPECT_EQ(kExpectedValuesLayer13.last_frame_size_target,
            rate_controller_->temporal_layers(kLayer1Index)
                .last_frame_size_target_for_testing());
  rate_controller_->GetHRDBufferFullness(buffer_fullness_values, timestamp);
  EXPECT_EQ(kExpectedValuesLayer13.buffer_fullness,
            buffer_fullness_values[kLayer1Index]);
}

TEST_F(H264RateControllerTest, RunH264RateControllerFramerateMeanTest) {
  constexpr auto kFrameRateExpectedValues =
      std::to_array<float>({29.9f, 30.1f});

  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  size_t frame_size = kCommonAvgBitrate / 8 / kCommonFps;
  base::TimeDelta timestamp;

  rate_controller_->temporal_layers(kLayer0Index).AddFrameTimestamp(timestamp);
  rate_controller_->temporal_layers(kLayer0Index)
      .AddFrameBytes(frame_size, timestamp);

  timestamp +=
      base::Microseconds(base::Time::kMicrosecondsPerSecond / kCommonFps);

  rate_controller_->temporal_layers(kLayer0Index).AddFrameTimestamp(timestamp);
  rate_controller_->temporal_layers(kLayer0Index)
      .AddFrameBytes(frame_size, timestamp);

  EXPECT_LT(kFrameRateExpectedValues[0],
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_GT(kFrameRateExpectedValues[1],
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());

  timestamp += base::Microseconds(100);

  rate_controller_->temporal_layers(kLayer0Index).AddFrameTimestamp(timestamp);
  rate_controller_->temporal_layers(kLayer0Index)
      .AddFrameBytes(frame_size, timestamp);

  timestamp += base::Microseconds(100);

  rate_controller_->temporal_layers(kLayer0Index).AddFrameTimestamp(timestamp);
  rate_controller_->temporal_layers(kLayer0Index)
      .AddFrameBytes(frame_size, timestamp);

  EXPECT_LT(kFrameRateExpectedValues[0],
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
  EXPECT_GT(kFrameRateExpectedValues[1],
            rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean());
}

TEST_F(H264RateControllerTest, RunH264RateControllerSetBufferParametersTest) {
  constexpr RateControllerTestValues kExpectedValues = {
      false, 80000, 4166, 75834, 4166, 0.0f, 0.0f, 0, 0};

  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  size_t frame_size = kCommonAvgBitrate / 8 / kCommonFps;
  base::TimeDelta timestamp;

  rate_controller_->temporal_layers(kLayer0Index).AddFrameTimestamp(timestamp);
  rate_controller_->temporal_layers(kLayer0Index)
      .AddFrameBytes(frame_size, timestamp);

  timestamp +=
      base::Microseconds(base::Time::kMicrosecondsPerSecond / kCommonFps);

  rate_controller_->temporal_layers(kLayer0Index)
      .SetBufferParameters(kCommonHRDBufferSize * 2, kCommonAvgBitrate * 2,
                           kCommonPeakBitrate * 2, false);

  rate_controller_->temporal_layers(0).AddFrameTimestamp(timestamp);
  rate_controller_->temporal_layers(0).AddFrameBytes(frame_size, timestamp);

  EXPECT_EQ(kExpectedValues.buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(kExpectedValues.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesRemainingAtTime(timestamp));
  EXPECT_EQ(kExpectedValues.is_buffer_full,
            rate_controller_->temporal_layers(kLayer0Index).is_buffer_full());
  EXPECT_EQ(kExpectedValues.buffer_size,
            rate_controller_->temporal_layers(kLayer0Index).buffer_size());
  EXPECT_EQ(kExpectedValues.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_buffer_bytes());
}

// The test verifies the following conditions:
// 1. The first intra encoded frame fills up the buffer more than 50%. This is
//    handled in FinishIntraFrame() method.
// 2. QP adjustment in EstimateIntraFrameQP() method when the previous encoded
//    frame is an intra frame.
// 3. Modifying QP value in EstimateIntraFrameQP() method when the buffer is
//    full.
TEST_F(H264RateControllerTest, RunH264RateControllerIntraEncodedFrameTest) {
  constexpr RateControllerTestValues kExpectedValues = {
      true, 40000, 53499, 0, 53499, 0.0f, 0.0f, 0, 0};
  constexpr float kExpectedTargetFpsMin = 4.9f;
  constexpr float kExpectedTargetFpsMax = 5.1f;

  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  size_t kFrameSize1 = 21000;
  size_t kFrameSize2 = 25000;
  size_t kFrameSize3 = 10000;
  size_t kFrameSize4 = 10000;
  base::TimeDelta timestamp;

  rate_controller_->UpdateFrameSize(gfx::Size(1920, 1080));

  rate_controller_->EstimateIntraFrameQP(timestamp);

  rate_controller_->FinishIntraFrame(kFrameSize1, timestamp);

  timestamp +=
      base::Microseconds(base::Time::kMicrosecondsPerSecond / kCommonFps);

  rate_controller_->UpdateFrameSize(gfx::Size(1280, 720));

  rate_controller_->EstimateIntraFrameQP(timestamp);

  rate_controller_->FinishIntraFrame(kFrameSize2, timestamp);

  timestamp +=
      base::Microseconds(base::Time::kMicrosecondsPerSecond / kCommonFps);

  rate_controller_->UpdateFrameSize(gfx::Size(1920, 1080));

  rate_controller_->EstimateIntraFrameQP(timestamp);

  rate_controller_->FinishIntraFrame(kFrameSize3, timestamp);

  timestamp +=
      base::Microseconds(base::Time::kMicrosecondsPerSecond / kCommonFps);

  rate_controller_->EstimateIntraFrameQP(timestamp);

  rate_controller_->FinishIntraFrame(kFrameSize4, timestamp);

  EXPECT_EQ(kExpectedValues.buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(kExpectedValues.buffer_bytes_remaining,
            rate_controller_->temporal_layers(kLayer0Index)
                .GetBufferBytesRemainingAtTime(timestamp));
  EXPECT_EQ(kExpectedValues.is_buffer_full,
            rate_controller_->temporal_layers(kLayer0Index).is_buffer_full());
  EXPECT_EQ(kExpectedValues.buffer_size,
            rate_controller_->temporal_layers(kLayer0Index).buffer_size());
  EXPECT_EQ(kExpectedValues.last_frame_buffer_bytes,
            rate_controller_->temporal_layers(kLayer0Index)
                .last_frame_buffer_bytes());
  EXPECT_LT(kExpectedTargetFpsMin, rate_controller_->target_fps_for_testing());
  EXPECT_GT(kExpectedTargetFpsMax, rate_controller_->target_fps_for_testing());
}

// With three temporal layers, the HRD buffer of a layer models the sub-stream
// that holds the layer and all the lower layers, so every encoded frame is
// added to the buffer of its own layer and to the buffers of all the higher
// layers.
TEST_F(H264RateControllerTest, RunH264RateController3TemporalLayersHRDTest) {
  SetUpThreeTemporalLayers();
  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  // All the frames share the timestamp, so no data leaves the buffers.
  const base::TimeDelta timestamp;
  rate_controller_->EstimateIntraFrameQP(timestamp);
  rate_controller_->FinishIntraFrame(10000, timestamp);
  struct InterFrame {
    size_t layer;
    size_t size;
  };
  constexpr auto kInterFrames = std::to_array<InterFrame>({
      {kLayer2Index, 1000},
      {kLayer1Index, 3000},
      {kLayer2Index, 500},
  });
  for (const InterFrame& frame : kInterFrames) {
    rate_controller_->EstimateInterFrameQP(frame.layer, timestamp);
    rate_controller_->FinishInterFrame(frame.layer, frame.size, timestamp);
  }

  EXPECT_EQ(10000u, rate_controller_->temporal_layers(kLayer0Index)
                        .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(13000u, rate_controller_->temporal_layers(kLayer1Index)
                        .GetBufferBytesAtTime(timestamp));
  EXPECT_EQ(14500u, rate_controller_->temporal_layers(kLayer2Index)
                        .GetBufferBytesAtTime(timestamp));

  std::array<int, kL1T3NumTemporalLayers> buffer_fullness_array = {};
  rate_controller_->GetHRDBufferFullness(buffer_fullness_array, timestamp);
  EXPECT_EQ(50, buffer_fullness_array[kLayer0Index]);
  EXPECT_EQ(46, buffer_fullness_array[kLayer1Index]);
  EXPECT_EQ(36, buffer_fullness_array[kLayer2Index]);
}

// Encodes an L1T3 sequence where every frame matches the budget of its layer.
// The frame rate of every layer follows the L1T3 pattern and the HRD buffers
// never overflow.
TEST_F(H264RateControllerTest, RunH264RateController3TemporalLayersTest) {
  SetUpThreeTemporalLayers();
  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  // The per frame budget of each layer: the bitrate of the layer without the
  // lower layers, divided by the frame rate of the layer without the lower
  // layers (7.5, 7.5 and 15 fps).
  constexpr auto kFrameSizes = std::to_array<size_t>({8333, 3333, 2500});
  constexpr int kFrameCount = 120;
  for (int i = 0; i < kFrameCount; ++i) {
    const base::TimeDelta timestamp = base::Seconds(i) / kCommonFps;
    const size_t layer = kL1T3LayerPattern[i % kL1T3LayerPattern.size()];
    rate_controller_->temporal_layers(layer).ShrinkHRDBuffer(timestamp);
    if (i == 0) {
      rate_controller_->EstimateIntraFrameQP(timestamp);
      rate_controller_->FinishIntraFrame(kFrameSizes[kLayer0Index] * 3 / 2,
                                         timestamp);
      continue;
    }
    rate_controller_->EstimateInterFrameQP(layer, timestamp);
    const uint32_t qp =
        rate_controller_->temporal_layers(layer).curr_frame_qp();
    if (layer != kLayer0Index) {
      // The enhancement layer QP stays within kMaxDeltaQP of the base layer.
      const uint32_t base_qp =
          rate_controller_->temporal_layers(kLayer0Index).curr_frame_qp();
      EXPECT_GE(qp, base_qp);
      EXPECT_LE(qp, base_qp + 6);
    }
    rate_controller_->FinishInterFrame(layer, kFrameSizes[layer], timestamp);
    for (size_t tl = layer; tl < kL1T3NumTemporalLayers; ++tl) {
      EXPECT_FALSE(rate_controller_->temporal_layers(tl).is_buffer_full())
          << "frame " << i << " layer " << tl;
    }
  }

  EXPECT_NEAR(
      7.5f, rate_controller_->temporal_layers(kLayer0Index).GetFrameRateMean(),
      0.1f);
  EXPECT_NEAR(
      7.5f, rate_controller_->temporal_layers(kLayer1Index).GetFrameRateMean(),
      0.1f);
  EXPECT_NEAR(
      15.0f, rate_controller_->temporal_layers(kLayer2Index).GetFrameRateMean(),
      0.1f);
}

// The top layer needs a QP far above the base layer QP to stay within its
// budget, but its QP cannot exceed the base layer QP by more than 6. Its frames
// fill up the HRD buffer of the top layer, which also holds the frames of both
// lower layers. The lower layers yield bitrate to the top layer, so that the
// buffer stays clear of overflow.
TEST_F(H264RateControllerTest,
       RunH264RateController3TemporalLayersLimitLowerLayersQPTest) {
  SetUpThreeTemporalLayers();
  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  // Frame sizes at QP 26. Every 6 QP halves the frame size. Within their
  // budgets, TL0 takes QP 32, TL1 QP 35 and TL2 QP 44.
  constexpr auto kFrameSizesAtQP26 =
      std::to_array<double>({16666.0, 9428.0, 20000.0});
  auto frame_size = [&](size_t layer, uint32_t qp) {
    return static_cast<size_t>(kFrameSizesAtQP26[layer] *
                               std::pow(2.0, (26.0 - qp) / 6.0));
  };
  constexpr int kFrameCount = 300;
  constexpr int kWarmUpFrameCount = 30;
  int max_top_layer_buffer_fullness = 0;
  uint32_t base_layer_qp_sum = 0;
  int base_layer_frame_count = 0;
  for (int i = 0; i < kFrameCount; ++i) {
    const base::TimeDelta timestamp = base::Seconds(i) / kCommonFps;
    const size_t layer = kL1T3LayerPattern[i % kL1T3LayerPattern.size()];
    rate_controller_->temporal_layers(layer).ShrinkHRDBuffer(timestamp);
    if (i == 0) {
      rate_controller_->EstimateIntraFrameQP(timestamp);
      rate_controller_->FinishIntraFrame(
          frame_size(
              kLayer0Index,
              rate_controller_->temporal_layers(kLayer0Index).curr_frame_qp()),
          timestamp);
      continue;
    }
    rate_controller_->EstimateInterFrameQP(layer, timestamp);
    rate_controller_->FinishInterFrame(
        layer,
        frame_size(layer,
                   rate_controller_->temporal_layers(layer).curr_frame_qp()),
        timestamp);
    if (i >= kWarmUpFrameCount) {
      if (layer == kLayer0Index) {
        base_layer_qp_sum +=
            rate_controller_->temporal_layers(kLayer0Index).curr_frame_qp();
        ++base_layer_frame_count;
      }
      EXPECT_FALSE(
          rate_controller_->temporal_layers(kLayer2Index).is_buffer_full())
          << "frame " << i;
      std::array<int, kL1T3NumTemporalLayers> buffer_fullness_array = {};
      rate_controller_->GetHRDBufferFullness(buffer_fullness_array, timestamp);
      max_top_layer_buffer_fullness = std::max(
          max_top_layer_buffer_fullness, buffer_fullness_array[kLayer2Index]);
    }
  }
  // The top layer buffer stays clear of overflow, and the base layer QP is well
  // above the QP 32 that fits its own budget.
  EXPECT_LT(max_top_layer_buffer_fullness, 70);
  EXPECT_GE(static_cast<double>(base_layer_qp_sum) / base_layer_frame_count,
            34.0);
}

TEST_F(H264RateControllerTest,
       RunH264RateController3TemporalLayersCappedMaxQpTest) {
  SetUpThreeTemporalLayers();
  for (H264RateControllerLayerSettings& layer :
       rate_controller_settings_.layer_settings) {
    layer.max_qp = 35;
  }
  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  constexpr auto kFrameSizesAtQP26 =
      std::to_array<double>({16666.0, 9428.0, 8500.0});
  auto frame_size = [&](size_t layer, uint32_t qp) {
    return static_cast<size_t>(kFrameSizesAtQP26[layer] *
                               std::pow(2.0, (26.0 - qp) / 6.0));
  };
  constexpr int kFrameCount = 300;
  constexpr int kWarmUpFrameCount = 30;
  int max_top_layer_buffer_fullness = 0;
  for (int i = 0; i < kFrameCount; ++i) {
    const base::TimeDelta timestamp = base::Seconds(i) / kCommonFps;
    const size_t layer = kL1T3LayerPattern[i % kL1T3LayerPattern.size()];
    rate_controller_->temporal_layers(layer).ShrinkHRDBuffer(timestamp);
    if (i == 0) {
      rate_controller_->EstimateIntraFrameQP(timestamp);
      rate_controller_->FinishIntraFrame(
          frame_size(
              kLayer0Index,
              rate_controller_->temporal_layers(kLayer0Index).curr_frame_qp()),
          timestamp);
      continue;
    }
    rate_controller_->EstimateInterFrameQP(layer, timestamp);
    rate_controller_->FinishInterFrame(
        layer,
        frame_size(layer,
                   rate_controller_->temporal_layers(layer).curr_frame_qp()),
        timestamp);
    if (i >= kWarmUpFrameCount) {
      std::array<int, kL1T3NumTemporalLayers> buffer_fullness_array = {};
      rate_controller_->GetHRDBufferFullness(buffer_fullness_array, timestamp);
      max_top_layer_buffer_fullness = std::max(
          max_top_layer_buffer_fullness, buffer_fullness_array[kLayer2Index]);
    }
  }
  EXPECT_LT(max_top_layer_buffer_fullness, 100);
}

TEST_F(H264RateControllerTest,
       RunH264RateController3TemporalLayersSteadyBitrateTest) {
  SetUpThreeTemporalLayers();
  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  constexpr auto kFrameSizesAtQP26 =
      std::to_array<double>({16666.0, 9428.0, 20000.0});
  auto frame_size = [&](size_t layer, uint32_t qp) {
    return static_cast<size_t>(kFrameSizesAtQP26[layer] *
                               std::pow(2.0, (26.0 - qp) / 6.0));
  };
  constexpr int kSeconds = 20;
  constexpr int kSettleSeconds = 3;
  std::array<size_t, kSeconds> bytes_per_second = {};
  for (int i = 0; i < kSeconds * kCommonFps; ++i) {
    const base::TimeDelta timestamp = base::Seconds(i) / kCommonFps;
    const size_t layer = kL1T3LayerPattern[i % kL1T3LayerPattern.size()];
    rate_controller_->temporal_layers(layer).ShrinkHRDBuffer(timestamp);
    size_t encoded_size;
    if (i == 0) {
      rate_controller_->EstimateIntraFrameQP(timestamp);
      encoded_size = frame_size(
          kLayer0Index,
          rate_controller_->temporal_layers(kLayer0Index).curr_frame_qp());
      rate_controller_->FinishIntraFrame(encoded_size, timestamp);
    } else {
      rate_controller_->EstimateInterFrameQP(layer, timestamp);
      encoded_size = frame_size(
          layer, rate_controller_->temporal_layers(layer).curr_frame_qp());
      rate_controller_->FinishInterFrame(layer, encoded_size, timestamp);
    }
    bytes_per_second[i / kCommonFps] += encoded_size;
  }
  for (int second = kSettleSeconds; second < kSeconds; ++second) {
    const double bitrate_ratio =
        8.0 * bytes_per_second[second] / kCommonAvgBitrate;
    EXPECT_GT(bitrate_ratio, 0.9) << "second " << second;
    EXPECT_LT(bitrate_ratio, 1.1) << "second " << second;
  }
}

TEST_F(H264RateControllerTest,
       RunH264RateController3TemporalLayersBaseLayerQPRampTest) {
  SetUpThreeTemporalLayers();
  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  constexpr size_t kSmallFrameSize = 500;
  constexpr int kFrameCount = 33;
  uint32_t previous_base_layer_qp = 0;
  int num_lowered_base_layer_qps = 0;
  for (int i = 0; i < kFrameCount; ++i) {
    const base::TimeDelta timestamp = base::Seconds(i) / kCommonFps;
    const size_t layer = kL1T3LayerPattern[i % kL1T3LayerPattern.size()];
    rate_controller_->temporal_layers(layer).ShrinkHRDBuffer(timestamp);
    if (i == 0) {
      rate_controller_->EstimateIntraFrameQP(timestamp);
      rate_controller_->FinishIntraFrame(kSmallFrameSize, timestamp);
      continue;
    }
    rate_controller_->EstimateInterFrameQP(layer, timestamp);
    const uint32_t qp =
        rate_controller_->temporal_layers(layer).curr_frame_qp();
    if (layer == kLayer0Index) {
      // The first base layer inter frame starts from the intra frame.
      if (previous_base_layer_qp > 0) {
        EXPECT_EQ(previous_base_layer_qp - 4, qp) << "frame " << i;
        ++num_lowered_base_layer_qps;
      }
      previous_base_layer_qp = qp;
    } else {
      EXPECT_EQ(rate_controller_->temporal_layers(kLayer0Index).curr_frame_qp(),
                qp)
          << "frame " << i;
    }
    rate_controller_->FinishInterFrame(layer, kSmallFrameSize, timestamp);
  }
  EXPECT_EQ(7, num_lowered_base_layer_qps);
}

TEST_F(H264RateControllerTest,
       RunH264RateController3TemporalLayersBaseLayerQPRampAtLowFpsTest) {
  constexpr size_t kSmallFrameSize = 500;
  constexpr int kFrameCount = 17;
  for (const auto& [fps, qp_step] : {std::pair(8, 4u), std::pair(2, 8u)}) {
    SCOPED_TRACE(testing::Message() << fps << " fps");
    SetUpThreeTemporalLayers();
    rate_controller_ =
        std::make_unique<H264RateController>(rate_controller_settings_);

    uint32_t previous_base_layer_qp = 0;
    int num_lowered_base_layer_qps = 0;
    for (int i = 0; i < kFrameCount; ++i) {
      const base::TimeDelta timestamp = base::Seconds(i) / fps;
      const size_t layer = kL1T3LayerPattern[i % kL1T3LayerPattern.size()];
      rate_controller_->temporal_layers(layer).ShrinkHRDBuffer(timestamp);
      if (i == 0) {
        rate_controller_->EstimateIntraFrameQP(timestamp);
        rate_controller_->FinishIntraFrame(kSmallFrameSize, timestamp);
        continue;
      }
      rate_controller_->EstimateInterFrameQP(layer, timestamp);
      const uint32_t qp =
          rate_controller_->temporal_layers(layer).curr_frame_qp();
      if (layer == kLayer0Index) {
        // The first base layer inter frame starts from the intra frame.
        if (previous_base_layer_qp > 0) {
          EXPECT_EQ(previous_base_layer_qp - qp_step, qp) << "frame " << i;
          ++num_lowered_base_layer_qps;
        }
        previous_base_layer_qp = qp;
      }
      rate_controller_->FinishInterFrame(layer, kSmallFrameSize, timestamp);
    }
    EXPECT_EQ(3, num_lowered_base_layer_qps);
  }
}

// The top layer frames suddenly grow twelvefold, much faster than the lower
// layers yield bitrate through their frame size targets. The top layer QP
// reaches the base layer QP + 6 while its HRD buffer fills up, and the QP of
// the lower layers follows the top layer QP: once the top layer buffer is more
// than 95% full, the next base layer frame takes at most 2 QP below the top
// layer.
TEST_F(H264RateControllerTest,
       RunH264RateController3TemporalLayersBurstRaisesLowerLayersQPTest) {
  SetUpThreeTemporalLayers();
  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  // Frame sizes at QP 26. Every 6 QP halves the frame size.
  constexpr auto kFrameSizesAtQP26 =
      std::to_array<double>({16666.0, 9428.0, 4000.0});
  constexpr int kBurstStartFrame = 150;
  constexpr double kBurstGrowth = 12.0;
  auto frame_size = [&](int frame, size_t layer, uint32_t qp) {
    const double growth =
        layer == kLayer2Index && frame >= kBurstStartFrame ? kBurstGrowth : 1.0;
    return static_cast<size_t>(kFrameSizesAtQP26[layer] * growth *
                               std::pow(2.0, (26.0 - qp) / 6.0));
  };
  constexpr int kFrameCount = 200;
  bool lower_layers_qp_raised = false;
  for (int i = 0; i < kFrameCount; ++i) {
    const base::TimeDelta timestamp = base::Seconds(i) / kCommonFps;
    const size_t layer = kL1T3LayerPattern[i % kL1T3LayerPattern.size()];
    rate_controller_->temporal_layers(layer).ShrinkHRDBuffer(timestamp);
    if (i == 0) {
      rate_controller_->EstimateIntraFrameQP(timestamp);
      rate_controller_->FinishIntraFrame(
          frame_size(
              i, kLayer0Index,
              rate_controller_->temporal_layers(kLayer0Index).curr_frame_qp()),
          timestamp);
      continue;
    }
    std::array<int, kL1T3NumTemporalLayers> buffer_fullness_array = {};
    rate_controller_->GetHRDBufferFullness(buffer_fullness_array, timestamp);
    rate_controller_->EstimateInterFrameQP(layer, timestamp);
    const uint32_t qp =
        rate_controller_->temporal_layers(layer).curr_frame_qp();
    if (layer == kLayer0Index && !lower_layers_qp_raised &&
        buffer_fullness_array[kLayer2Index] > 95) {
      EXPECT_GE(qp + 2,
                rate_controller_->temporal_layers(kLayer2Index).curr_frame_qp())
          << "frame " << i;
      lower_layers_qp_raised = true;
    }
    rate_controller_->FinishInterFrame(layer, frame_size(i, layer, qp),
                                       timestamp);
  }
  EXPECT_TRUE(lower_layers_qp_raised);
}

// In fixed delta QP mode with three temporal layers, the QP of both
// enhancement layers is the base layer QP plus the fixed delta.
TEST_F(H264RateControllerTest,
       RunH264RateController3TemporalLayersFixedDeltaQPTest) {
  constexpr int kFixedDeltaQP = 2;
  SetUpThreeTemporalLayers();
  rate_controller_settings_.fixed_delta_qp = kFixedDeltaQP;
  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  constexpr auto kFrameSizes = std::to_array<size_t>({8333, 3333, 2500});
  constexpr int kFrameCount = 60;
  for (int i = 0; i < kFrameCount; ++i) {
    const base::TimeDelta timestamp = base::Seconds(i) / kCommonFps;
    const size_t layer = kL1T3LayerPattern[i % kL1T3LayerPattern.size()];
    rate_controller_->temporal_layers(layer).ShrinkHRDBuffer(timestamp);
    if (i == 0) {
      rate_controller_->EstimateIntraFrameQP(timestamp);
      rate_controller_->FinishIntraFrame(kFrameSizes[kLayer0Index], timestamp);
      continue;
    }
    rate_controller_->EstimateInterFrameQP(layer, timestamp);
    if (layer != kLayer0Index) {
      EXPECT_EQ(
          rate_controller_->temporal_layers(layer).curr_frame_qp(),
          rate_controller_->temporal_layers(kLayer0Index).curr_frame_qp() +
              kFixedDeltaQP)
          << "frame " << i << " layer " << layer;
    }
    rate_controller_->FinishInterFrame(layer, kFrameSizes[layer], timestamp);
  }
}

// In fixed delta QP mode with three temporal layers, a TL1 frame overflows the
// HRD buffer of the top layer, which raises the QP of the next top layer frame
// to the maximum QP. The QP of the next base layer frame follows the top layer
// QP.
TEST_F(H264RateControllerTest,
       RunH264RateController3TemporalLayersFixedDeltaQPBaseLayerFollowsTest) {
  constexpr int kFixedDeltaQP = 0;
  SetUpThreeTemporalLayers();
  rate_controller_settings_.fixed_delta_qp = kFixedDeltaQP;
  rate_controller_ =
      std::make_unique<H264RateController>(rate_controller_settings_);

  constexpr auto kFrameSizes = std::to_array<size_t>({8333, 3333, 2500});
  // The TL1 frame fills the top layer buffer 6000 bytes beyond its size. The
  // buffer is still full when the next frame (TL2) is encoded, but not when the
  // base layer frame after it is encoded.
  constexpr int kOverflowFrameIndex = 42;
  constexpr size_t kOverflowBufferBytes = kCommonHRDBufferSize + 6000;
  constexpr size_t kSmallFrameSize = 500;
  uint32_t top_layer_qp = 0;
  for (int i = 0; i <= kOverflowFrameIndex + 2; ++i) {
    const base::TimeDelta timestamp = base::Seconds(i) / kCommonFps;
    const size_t layer = kL1T3LayerPattern[i % kL1T3LayerPattern.size()];
    rate_controller_->temporal_layers(layer).ShrinkHRDBuffer(timestamp);
    if (i == 0) {
      rate_controller_->EstimateIntraFrameQP(timestamp);
      rate_controller_->FinishIntraFrame(kFrameSizes[kLayer0Index], timestamp);
      continue;
    }
    rate_controller_->EstimateInterFrameQP(layer, timestamp);
    const uint32_t qp =
        rate_controller_->temporal_layers(layer).curr_frame_qp();
    size_t frame_size = kFrameSizes[layer];
    if (i == kOverflowFrameIndex) {
      ASSERT_EQ(kLayer1Index, layer);
      frame_size =
          kOverflowBufferBytes - rate_controller_->temporal_layers(kLayer2Index)
                                     .GetBufferBytesAtTime(timestamp);
    } else if (i == kOverflowFrameIndex + 1) {
      ASSERT_EQ(kLayer2Index, layer);
      EXPECT_EQ(kCommonQpMax, qp);
      top_layer_qp = qp;
      frame_size = kSmallFrameSize;
    } else if (i == kOverflowFrameIndex + 2) {
      ASSERT_EQ(kLayer0Index, layer);
      EXPECT_LT(rate_controller_->temporal_layers(kLayer2Index)
                    .GetBufferBytesAtTime(timestamp),
                kCommonHRDBufferSize);
      EXPECT_GE(qp, top_layer_qp - kFixedDeltaQP);
    }
    rate_controller_->FinishInterFrame(layer, frame_size, timestamp);
  }
}
}  // namespace

}  // namespace media
