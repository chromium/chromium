// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/audio/biquad.h"

#include <array>

#include "base/containers/span.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/audio/denormal_disabler.h"

namespace blink {

// Sweeps a standard range of parameters (frequency, Q, gain) for all filter
// types to ensure no regressions or crashes under typical/moderate values.
// The check ensures that TailFrame does not return NaN.
TEST(BiquadTailFrameTest, AllFiltersSweep) {
  BiquadCoefficients biquad(128);

  for (double freq = 0.001; freq < 0.99; freq += 0.05) {
    for (double param = -20.0; param < 20.0; param += 0.1) {
      biquad.SetLowpassParams(0, freq, param);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

      biquad.SetHighpassParams(0, freq, param);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

      biquad.SetPeakingParams(0, freq, 1.0, param);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

      biquad.SetLowShelfParams(0, freq, param);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

      biquad.SetHighShelfParams(0, freq, param);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));
    }

    for (double q = 0.01; q < 100.0; q *= 1.5) {
      biquad.SetBandpassParams(0, freq, q);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

      biquad.SetNotchParams(0, freq, q);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

      biquad.SetAllpassParams(0, freq, q);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));
    }
  }
}

// Sweeps extreme parameters to test the robustness of TailFrame math.
// - Extreme frequencies close to 0 and Nyquist (0.0001, 0.4999).
// - Extreme gain/Q values (e.g. -1000, 1000, 1e300, 1e-300) to trigger
//   underflow, overflow, and negative root scenarios.
// The test verifies that TailFrame safely returns a non-NaN value (finite or
// infinity for unstable filters) and does not crash.
TEST(BiquadTailFrameTest, ExtremeParametersAllFilters) {
  BiquadCoefficients biquad(128);

  constexpr auto kExtremeParams =
      std::to_array<double>({-1000.0, -500.0, -100.0, 100.0, 500.0, 1000.0,
                             1e-300, 1e-150, 1e-100, 1e100, 1e150, 1e300});

  for (double freq : {0.0001, 0.001, 0.1, 0.25, 0.49, 0.4999}) {
    for (double param : kExtremeParams) {
      biquad.SetLowpassParams(0, freq, param);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

      biquad.SetHighpassParams(0, freq, param);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

      if (param > 0) {
        biquad.SetPeakingParams(0, freq, param, 10.0);
        EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));
      }

      biquad.SetPeakingParams(0, freq, 1.0, param);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

      biquad.SetLowShelfParams(0, freq, param);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

      biquad.SetHighShelfParams(0, freq, param);
      EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

      if (param > 0) {
        biquad.SetBandpassParams(0, freq, param);
        EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

        biquad.SetNotchParams(0, freq, param);
        EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));

        biquad.SetAllpassParams(0, freq, param);
        EXPECT_FALSE(std::isnan(biquad.TailFrame(0, 30 * 48000)));
      }
    }
  }
}

// Multiple channels sharing one BiquadCoefficients must maintain independent
// filter state across both sample-accurate and constant-coefficient processing.
TEST(BiquadTest, SharedCoefficientsKeepIndependentChannelState) {
  static constexpr unsigned kFrames = 128;
  BiquadCoefficients shared_coefs(kFrames);
  BiquadCoefficients left_coefs(kFrames);
  BiquadCoefficients right_coefs(kFrames);

  Biquad shared_left;
  Biquad shared_right;
  Biquad independent_left;
  Biquad independent_right;

  std::array<float, kFrames> left_input;
  std::array<float, kFrames> right_input;
  for (unsigned k = 0; k < kFrames; ++k) {
    left_input[k] = (k % 7) / 7.0f - 0.5f;
    right_input[k] = -0.3f * ((k % 11) / 11.0f) + 0.1f;
  }

  // First quantum: sample-accurate sweep.
  shared_coefs.SetHasSampleAccurateValues(true);
  left_coefs.SetHasSampleAccurateValues(true);
  right_coefs.SetHasSampleAccurateValues(true);
  for (unsigned k = 0; k < kFrames; ++k) {
    const double frequency = 0.01 + 0.3 * k / kFrames;
    const double q = 1.0 + 0.05 * k;
    shared_coefs.SetPeakingParams(k, frequency, q, 6.0);
    left_coefs.SetPeakingParams(k, frequency, q, 6.0);
    right_coefs.SetPeakingParams(k, frequency, q, 6.0);
  }

  std::array<float, kFrames> shared_left_out;
  std::array<float, kFrames> shared_right_out;
  std::array<float, kFrames> independent_left_out;
  std::array<float, kFrames> independent_right_out;

  shared_left.Process(shared_coefs, left_input, shared_left_out);
  shared_right.Process(shared_coefs, right_input, shared_right_out);
  independent_left.Process(left_coefs, left_input, independent_left_out);
  independent_right.Process(right_coefs, right_input, independent_right_out);
  EXPECT_EQ(shared_left_out, independent_left_out);
  EXPECT_EQ(shared_right_out, independent_right_out);
  EXPECT_NE(shared_left_out, shared_right_out);

  // Second quantum: constant coefficients carrying over per-channel state.
  shared_coefs.SetHasSampleAccurateValues(false);
  left_coefs.SetHasSampleAccurateValues(false);
  right_coefs.SetHasSampleAccurateValues(false);
  shared_coefs.SetLowpassParams(0, 0.15, 2.0);
  left_coefs.SetLowpassParams(0, 0.15, 2.0);
  right_coefs.SetLowpassParams(0, 0.15, 2.0);

  shared_left.Process(shared_coefs, left_input, shared_left_out);
  shared_right.Process(shared_coefs, right_input, shared_right_out);
  independent_left.Process(left_coefs, left_input, independent_left_out);
  independent_right.Process(right_coefs, right_input, independent_right_out);
  EXPECT_EQ(shared_left_out, independent_left_out);
  EXPECT_EQ(shared_right_out, independent_right_out);
}

// Resetting one channel's Biquad clears its filter memory without affecting
// the shared coefficients or another channel.
TEST(BiquadTest, ResetClearsFilterStateOnly) {
  static constexpr unsigned kFrames = 128;
  BiquadCoefficients coefs(kFrames);
  coefs.SetLowpassParams(0, 0.1, 4.0);

  Biquad reset_channel;
  Biquad fresh_channel;
  std::array<float, kFrames> impulse = {};
  impulse[0] = 1.0f;
  std::array<float, kFrames> warmup_out;
  reset_channel.Process(coefs, impulse, warmup_out);

  reset_channel.Reset();

  std::array<float, kFrames> after_reset_out;
  std::array<float, kFrames> fresh_out;
  reset_channel.Process(coefs, impulse, after_reset_out);
  fresh_channel.Process(coefs, impulse, fresh_out);
  EXPECT_EQ(after_reset_out, fresh_out);
}

// A 1-frame BiquadCoefficients (used by GetFrequencyResponse) produces the
// same response as a full-quantum coefficient set.
TEST(BiquadTest, SingleFrameCoefficientsFrequencyResponse) {
  BiquadCoefficients single(1);
  BiquadCoefficients full(128);
  single.SetPeakingParams(0, 0.25, 2.5, 4.0);
  full.SetPeakingParams(0, 0.25, 2.5, 4.0);

  static constexpr std::array<float, 4> kFreqs = {0.05f, 0.25f, 0.5f, 0.9f};
  std::array<float, 4> single_mag;
  std::array<float, 4> single_phase;
  std::array<float, 4> full_mag;
  std::array<float, 4> full_phase;

  single.GetFrequencyResponse(kFreqs, single_mag, single_phase);
  full.GetFrequencyResponse(kFreqs, full_mag, full_phase);
  EXPECT_EQ(single_mag, full_mag);
  EXPECT_EQ(single_phase, full_phase);
}

TEST(BiquadTest, InPlaceMatchesOutOfPlace) {
  static constexpr unsigned kFrames = 128;
  BiquadCoefficients coefs(kFrames);
  coefs.SetLowpassParams(0, 0.2, 6.0);

  std::array<float, kFrames> input;
  for (unsigned k = 0; k < kFrames; ++k) {
    input[k] = (k % 7) / 7.0f - 0.5f;
  }

  std::array<float, kFrames> in_place = input;
  std::array<float, kFrames> out_of_place;
  Biquad in_place_biquad;
  Biquad out_of_place_biquad;

  in_place_biquad.Process(coefs, in_place, in_place);
  out_of_place_biquad.Process(coefs, input, out_of_place);
  EXPECT_EQ(in_place, out_of_place);

  coefs.SetHasSampleAccurateValues(true);
  for (unsigned k = 0; k < kFrames; ++k) {
    coefs.SetPeakingParams(k, 0.05 + 0.3 * k / kFrames, 1.0 + 0.05 * k, 6.0);
  }
  in_place = input;
  in_place_biquad.Process(coefs, in_place, in_place);
  out_of_place_biquad.Process(coefs, input, out_of_place);
  EXPECT_EQ(in_place, out_of_place);
}

TEST(BiquadTest, ConstantCoefficientsZeroAndSingleFrame) {
  static constexpr unsigned kFrames = 8;
  BiquadCoefficients coefs(kFrames);
  coefs.SetLowpassParams(0, 0.2, 6.0);

  const std::array<float, kFrames> input = {1.0f,    -0.5f, 0.25f,  0.75f,
                                            -0.125f, 0.5f,  -0.75f, 0.1f};
  std::array<float, kFrames> contiguous_out;
  std::array<float, kFrames> split_out;
  std::array<float, kFrames> single_out;
  std::array<float, kFrames> single_with_empty_out;

  Biquad contiguous;
  Biquad split;
  Biquad single;
  Biquad single_with_empty;

  contiguous.Process(coefs, input, contiguous_out);
  split.Process(coefs, base::span(input).first(3u),
                base::span(split_out).first(3u));
  split.Process(coefs, base::span(input).subspan(3u),
                base::span(split_out).subspan(3u));
  single_with_empty.Process(coefs, {}, {});
  for (size_t k = 0; k < kFrames; ++k) {
    if (k == 3) {
      single_with_empty.Process(coefs, {}, {});
    }
    const base::span<const float> src = base::span(input).subspan(k, 1u);
    single.Process(coefs, src, base::span(single_out).subspan(k, 1u));
    single_with_empty.Process(coefs, src,
                              base::span(single_with_empty_out).subspan(k, 1u));
  }

  EXPECT_EQ(single_with_empty_out, single_out);

  double x1 = 0.0;
  double x2 = 0.0;
  double y1 = 0.0;
  double y2 = 0.0;
  for (size_t k = 0; k < kFrames; ++k) {
    const double x = input[k];
    const double y = coefs.b0()[0] * x + coefs.b1()[0] * x1 +
                     coefs.b2()[0] * x2 - coefs.a1()[0] * y1 -
                     coefs.a2()[0] * y2;
    x2 = x1;
    x1 = x;
    y2 = y1;
    y1 = y;
    EXPECT_FLOAT_EQ(contiguous_out[k], static_cast<float>(y));
    EXPECT_FLOAT_EQ(split_out[k], contiguous_out[k]);
    EXPECT_FLOAT_EQ(single_out[k], contiguous_out[k]);
  }

  coefs.SetHighpassParams(0, 0.3, 4.0);
  std::array<float, kFrames> switched_out;
  contiguous.Process(coefs, input, switched_out);
  for (size_t k = 0; k < kFrames; ++k) {
    const double x = input[k];
    const double y = coefs.b0()[0] * x + coefs.b1()[0] * x1 +
                     coefs.b2()[0] * x2 - coefs.a1()[0] * y1 -
                     coefs.a2()[0] * y2;
    x2 = x1;
    x1 = x;
    y2 = y1;
    y1 = y;
    EXPECT_FLOAT_EQ(switched_out[k], static_cast<float>(y));
  }
}

TEST(BiquadTest, LowCutoffPreservesDoubleFeedbackAcrossQuanta) {
  static constexpr unsigned kQuantum = 128;
  static constexpr unsigned kTotalFrames = 4 * kQuantum;
  BiquadCoefficients coefs(kQuantum);
  coefs.SetLowpassParams(0, 0.001, 0.0);

  std::array<float, kTotalFrames> input;
  input.fill(1.0f);
  std::array<float, kTotalFrames> output;

  Biquad biquad;
  {
    DenormalDisabler denormal_disabler;
    for (size_t offset = 0; offset < kTotalFrames; offset += kQuantum) {
      biquad.Process(coefs, base::span(input).subspan(offset, kQuantum),
                     base::span(output).subspan(offset, kQuantum));
    }
  }

  double x1 = 0.0;
  double x2 = 0.0;
  double y1 = 0.0;
  double y2 = 0.0;
  for (size_t k = 0; k < kTotalFrames; ++k) {
    const double x = input[k];
    const double y = coefs.b0()[0] * x + coefs.b1()[0] * x1 +
                     coefs.b2()[0] * x2 - coefs.a1()[0] * y1 -
                     coefs.a2()[0] * y2;
    x2 = x1;
    x1 = x;
    y2 = y1;
    y1 = y;
    EXPECT_FLOAT_EQ(output[k], static_cast<float>(y));
  }
}

}  // namespace blink
