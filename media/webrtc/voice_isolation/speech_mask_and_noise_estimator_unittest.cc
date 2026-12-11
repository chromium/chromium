// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/webrtc/voice_isolation/speech_mask_and_noise_estimator.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/memory/aligned_memory.h"
#include "base/test/gtest_util.h"
#include "base/test/insecure_random_generator.h"
#include "media/webrtc/voice_isolation/stft_voice_isolation.h"
#include "media/webrtc/voice_isolation/voice_isolation_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {
namespace {

using ::testing::AllOf;
using ::testing::DoubleEq;
using ::testing::DoubleNear;
using ::testing::Each;
using ::testing::FloatNear;
using ::testing::Ge;
using ::testing::Gt;
using ::testing::Le;
using ::testing::Optional;

// Layout of TfLiteVoiceIsolation: two 50%-overlapping 16 kHz DFTs of 20 ms
// per call.
constexpr size_t kDftSize = 320;
constexpr size_t kNumDfts = 2;
constexpr size_t kFrameSize = kNumDfts * kDftSize;

// One mask value per bin, from DC to Nyquist.
constexpr size_t kMaskSize = kDftSize / 2 + 1;

// Number of calls of each test signal. The first call primes the overlap-add
// history, so the checks of the mask values start at the second one.
constexpr size_t kNumCalls = 4;
constexpr size_t kFirstCheckedCall = 1;

// Seeds of two different white noise test signals.
constexpr uint64_t kFirstSeed = 1;
constexpr uint64_t kSecondSeed = 2;

// Tolerance of the mask against its exact or closed-form value: the
// overlap-add and the second analysis add float rounding errors, and the
// closed forms neglect leakage that changes the mask by less than 1e-6.
constexpr float kMaskTolerance = 1e-4f;

// One cosine of the frequency-selective test signal, at the center of DFT bin
// `bin`, and the gain of that cosine in the denoised signal. Bin 0 is a
// constant (DC) and bin `kDftSize / 2` alternates in sign (Nyquist).
struct Tone {
  size_t bin;
  float denoised_gain;
};

// The periodic Hann window spreads a bin-centered cosine over its own bin and
// its two neighbors only. With the bins at least 2 apart, and 2 away from DC
// and Nyquist, where the mirrored halves of the spectrum meet, no cosine leaks
// into the center bin of another one, so the mask of each center bin is
// exactly the gain of its cosine. The gains differ from each other and stay
// below the cap at 1, so a mask value read from the wrong bin shows up.
constexpr auto kTones = std::to_array<Tone>({
    {.bin = 0, .denoised_gain = 0.9f},
    {.bin = 2, .denoised_gain = 0.1f},
    {.bin = 41, .denoised_gain = 0.6f},
    {.bin = 100, .denoised_gain = 0.3f},
    {.bin = 158, .denoised_gain = 0.75f},
    {.bin = kDftSize / 2, .denoised_gain = 0.2f},
});

// Amplitude of each cosine of the frequency-selective test signal.
constexpr float kToneAmplitude = 0.1f;

// Phase of each cosine per bin, in radians, so that the interior bins have
// both real and imaginary parts.
constexpr float kTonePhasePerBin = 1.0f;

// Which signal MakeToneDfts() analyzes.
enum class ToneSignal {
  // The sum of the cosines of `kTones`.
  kInput,
  // The same sum with each cosine scaled by its `denoised_gain`.
  kDenoised,
};

// Returns the DFTs of `kNumCalls` consecutive calls for `signal`, aligned for
// SpeechMaskAndNoiseEstimator::Estimate(). Analyzing a waveform, rather than
// scaling the input DFTs bin by bin, keeps the denoised DFTs consistent, so
// that their overlap-add is exact.
std::vector<base::AlignedHeapArray<float>> MakeToneDfts(ToneSignal signal) {
  WindowedFft windowed_fft(/*fft_size=*/kDftSize);
  std::vector<float> audio(kDftSize);
  std::vector<base::AlignedHeapArray<float>> dfts;
  dfts.reserve(kNumCalls);
  for (size_t call = 0; call < kNumCalls; ++call) {
    // Each call adds `kDftSize` new samples.
    for (size_t i = 0; i < kDftSize; ++i) {
      const size_t sample_index = call * kDftSize + i;
      audio[i] = 0.0f;
      for (const Tone& tone : kTones) {
        const float gain =
            signal == ToneSignal::kDenoised ? tone.denoised_gain : 1.0f;
        const double phase = 2.0 * std::numbers::pi *
                                 static_cast<double>(tone.bin) *
                                 static_cast<double>(sample_index) / kDftSize +
                             kTonePhasePerBin * static_cast<double>(tone.bin);
        audio[i] += gain * kToneAmplitude * static_cast<float>(std::cos(phase));
      }
    }
    dfts.push_back(base::AlignedUninit<float>(
        kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment));
    windowed_fft.ForwardTransform(audio, dfts.back());
  }
  return dfts;
}

// Feeds `estimator` the calls of `input_dfts`, with denoised DFTs equal to the
// input DFTs times `denoised_gain`, and returns the mask after each call.
std::vector<std::vector<float>> EstimateMasks(
    SpeechMaskAndNoiseEstimator& estimator,
    const std::vector<std::vector<float>>& input_dfts,
    float denoised_gain) {
  std::vector<std::vector<float>> masks;
  base::AlignedHeapArray<float> denoised_dfts = base::AlignedUninit<float>(
      kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment);
  for (const std::vector<float>& call_dfts : input_dfts) {
    for (size_t i = 0; i < kFrameSize; ++i) {
      denoised_dfts[i] = denoised_gain * call_dfts[i];
    }
    estimator.Estimate(call_dfts, denoised_dfts);
    masks.push_back(base::ToVector(estimator.mask()));
  }
  return masks;
}

// Returns `num_samples` of deterministic zero-mean uniform white noise in
// [-0.5, 0.5).
std::vector<float> MakeWhiteNoiseWaveform(size_t num_samples, uint64_t seed) {
  constexpr double kZeroMeanOffset = 0.5;
  base::test::InsecureRandomGenerator generator;
  generator.ReseedForTesting(seed);
  std::vector<float> waveform(num_samples);
  for (float& sample : waveform) {
    sample = static_cast<float>(generator.RandDouble() - kZeroMeanOffset);
  }
  return waveform;
}

double SumOfSquares(base::span<const float> values) {
  double sum = 0.0;
  for (float value : values) {
    const double v = static_cast<double>(value);
    sum += v * v;
  }
  return sum;
}

// Returns the energy sum((slice[i] * window[i])^2) in double precision.
double WindowedEnergy(base::span<const float> slice,
                      base::span<const float> window) {
  double sum = 0.0;
  for (size_t i = 0; i < window.size(); ++i) {
    const double weighted =
        static_cast<double>(slice[i]) * static_cast<double>(window[i]);
    sum += weighted * weighted;
  }
  return sum;
}

}  // namespace

TEST(SpeechMaskAndNoiseEstimatorTest, MaskIsOneBeforeFirstEstimate) {
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  EXPECT_EQ(estimator.mask().size(), kMaskSize);
  EXPECT_THAT(base::ToVector(estimator.mask()), Each(1.0f));
}

TEST(SpeechMaskAndNoiseEstimatorTest, IdentityGivesUnitMask) {
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  const std::vector<std::vector<float>> masks = EstimateMasks(
      estimator,
      MakeNoiseDfts(kFirstSeed, /*dft_size=*/kDftSize, /*num_calls=*/kNumCalls),
      /*denoised_gain=*/1.0f);

  for (size_t call = kFirstCheckedCall; call < kNumCalls; ++call) {
    EXPECT_THAT(masks[call], Each(FloatNear(1.0f, kMaskTolerance)))
        << "call " << call;
  }
}

TEST(SpeechMaskAndNoiseEstimatorTest, ScaledDenoisedGivesScaledMask) {
  constexpr float kDenoisedGain = 0.25f;
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  const std::vector<std::vector<float>> masks = EstimateMasks(
      estimator,
      MakeNoiseDfts(kFirstSeed, /*dft_size=*/kDftSize, /*num_calls=*/kNumCalls),
      kDenoisedGain);

  for (size_t call = kFirstCheckedCall; call < kNumCalls; ++call) {
    EXPECT_THAT(masks[call], Each(FloatNear(kDenoisedGain, kMaskTolerance)))
        << "call " << call;
  }
}

TEST(SpeechMaskAndNoiseEstimatorTest, MaskIsCappedAtOne) {
  constexpr float kDenoisedGain = 4.0f;
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  const std::vector<std::vector<float>> masks = EstimateMasks(
      estimator,
      MakeNoiseDfts(kFirstSeed, /*dft_size=*/kDftSize, /*num_calls=*/kNumCalls),
      kDenoisedGain);

  for (size_t call = kFirstCheckedCall; call < kNumCalls; ++call) {
    EXPECT_THAT(masks[call], Each(1.0f)) << "call " << call;
  }
}

TEST(SpeechMaskAndNoiseEstimatorTest, FrequencySelectiveGainsMapToTheirBins) {
  const std::vector<base::AlignedHeapArray<float>> input_dfts =
      MakeToneDfts(ToneSignal::kInput);
  const std::vector<base::AlignedHeapArray<float>> denoised_dfts =
      MakeToneDfts(ToneSignal::kDenoised);
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  for (size_t call = 0; call < kNumCalls; ++call) {
    estimator.Estimate(input_dfts[call], denoised_dfts[call]);

    // Check the center bin of every cosine once the overlap-add is primed.
    if (call >= kFirstCheckedCall) {
      for (const Tone& tone : kTones) {
        EXPECT_NEAR(estimator.mask()[tone.bin], tone.denoised_gain,
                    kMaskTolerance)
            << "call " << call << ", bin " << tone.bin;
      }
    }
  }
}

// A denoiser that keeps the first DFT of every call and zeroes the second one
// returns DFTs that the overlapping windows disagree on: a ratio of the raw
// first DFTs would report a mask of 1. Overlap-add multiplies each inverse DFT
// by w / (w^2 + w'^2), where w' is the Hann window `w` shifted by half a DFT.
// Each DFT is already windowed by `w`, so it contributes the share
// w^2 / (w^2 + w'^2) of every sample, and the shares of two overlapping DFTs
// add up to 1. Only the share of the first DFT is left, so the second analysis
// sees each cosine through the window w^3 / (w^2 + w'^2) instead of `w`, and
// its center bin keeps
// sum(w^3 / (w^2 + w'^2)) / sum(w) = (3 - sqrt(2)) / 2 of its magnitude.
TEST(SpeechMaskAndNoiseEstimatorTest,
     OverlapAddAttenuatesInconsistentNeighboringDfts) {
  constexpr float kExpectedMask = (3.0f - std::numbers::sqrt2_v<float>) / 2.0f;

  // The window w^3 / (w^2 + w'^2) is narrower than the Hann window, so its
  // spectrum is wider: the cosines near DC and Nyquist (bins 0, 2, 158 and
  // 160) leak into each other's center bins, and only the interior ones, far
  // from every other cosine, match the closed form. From 8 bins away from DC
  // and Nyquist on, the mirror image of a cosine changes its mask by less than
  // 1e-6.
  constexpr size_t kMinBinsFromDcAndNyquist = 8;

  const std::vector<base::AlignedHeapArray<float>> input_dfts =
      MakeToneDfts(ToneSignal::kInput);
  base::AlignedHeapArray<float> denoised_dfts = base::AlignedZeroed<float>(
      kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment);
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  for (size_t call = 0; call < kNumCalls; ++call) {
    // Keep the first DFT. The second one stays zero.
    denoised_dfts.first(kDftSize).copy_from_nonoverlapping(
        input_dfts[call].first(kDftSize));
    estimator.Estimate(input_dfts[call], denoised_dfts);
    // The first DFT of call 0 spans half a DFT of silence before the cosines.
    if (call < kFirstCheckedCall) {
      continue;
    }

    for (const Tone& tone : kTones) {
      if (tone.bin < kMinBinsFromDcAndNyquist ||
          tone.bin + kMinBinsFromDcAndNyquist > kDftSize / 2) {
        continue;
      }
      EXPECT_NEAR(estimator.mask()[tone.bin], kExpectedMask, kMaskTolerance)
          << "call " << call << ", bin " << tone.bin;
    }
  }
}

TEST(SpeechMaskAndNoiseEstimatorTest, SilentInputGivesUnitMask) {
  constexpr float kDenoisedGain = 0.25f;
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  // Drive the mask away from its initial 1.0f values first so that the check
  // below verifies that silent bins reset the mask to 1.0f.
  EstimateMasks(
      estimator,
      MakeNoiseDfts(kFirstSeed, /*dft_size=*/kDftSize, /*num_calls=*/kNumCalls),
      kDenoisedGain);

  // Without the silence threshold, the ratio would be 0 / (0 + epsilon) = 0.
  const std::vector<std::vector<float>> silent_dfts(
      kNumCalls, std::vector<float>(kFrameSize, 0.0f));
  const std::vector<std::vector<float>> masks =
      EstimateMasks(estimator, silent_dfts, /*denoised_gain=*/1.0f);

  for (size_t call = 0; call < kNumCalls; ++call) {
    EXPECT_THAT(masks[call], Each(1.0f)) << "call " << call;
  }
}

TEST(SpeechMaskAndNoiseEstimatorTest, ClearMatchesFreshInstance) {
  // A quarter of the input keeps the mask away from the cap at 1, which could
  // hide differences.
  constexpr float kDenoisedGain = 0.25f;
  const std::vector<std::vector<float>> first_signal =
      MakeNoiseDfts(kFirstSeed, /*dft_size=*/kDftSize, /*num_calls=*/kNumCalls);
  const std::vector<std::vector<float>> second_signal = MakeNoiseDfts(
      kSecondSeed, /*dft_size=*/kDftSize, /*num_calls=*/kNumCalls);

  // Reference: a fresh instance fed the second signal.
  SpeechMaskAndNoiseEstimator fresh_estimator(/*dft_size=*/kDftSize);
  const std::vector<std::vector<float>> expected_masks =
      EstimateMasks(fresh_estimator, second_signal, kDenoisedGain);

  // Without Clear(), the overlap-add history of the first signal changes the
  // mask of the second one. Otherwise this test could not detect whether
  // Clear() resets anything.
  SpeechMaskAndNoiseEstimator uncleared_estimator(/*dft_size=*/kDftSize);
  EstimateMasks(uncleared_estimator, first_signal, kDenoisedGain);
  ASSERT_NE(EstimateMasks(uncleared_estimator, second_signal, kDenoisedGain),
            expected_masks);

  // Clear() resets the mask to all ones and the estimator behaves as a fresh
  // one.
  SpeechMaskAndNoiseEstimator cleared_estimator(/*dft_size=*/kDftSize);
  EstimateMasks(cleared_estimator, first_signal, kDenoisedGain);
  cleared_estimator.Clear();
  EXPECT_THAT(base::ToVector(cleared_estimator.mask()), Each(1.0f));
  EXPECT_EQ(EstimateMasks(cleared_estimator, second_signal, kDenoisedGain),
            expected_masks);
}

TEST(SpeechMaskAndNoiseEstimatorTest, NoisePowerIsNulloptUntilSecondEstimate) {
  constexpr size_t kTwoCalls = 2;
  constexpr double kExpectedZeroNoisePower = 0.0;
  const std::vector<std::vector<float>> input_dfts =
      MakeNoiseDfts(kFirstSeed, /*dft_size=*/kDftSize, /*num_calls=*/kTwoCalls);
  const base::AlignedHeapArray<float> zero_dfts = base::AlignedZeroed<float>(
      kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment);
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  EXPECT_EQ(estimator.noise_power(), std::nullopt);

  estimator.Estimate(input_dfts[0], zero_dfts);
  EXPECT_EQ(estimator.noise_power(), std::nullopt);

  estimator.Estimate(input_dfts[1], zero_dfts);
  EXPECT_THAT(estimator.noise_power(), Optional(Gt(kExpectedZeroNoisePower)));
}

TEST(SpeechMaskAndNoiseEstimatorTest, IdentityDenoiserGivesNearZeroNoisePower) {
  // Single-precision overlap-add and forward FFT round-trip noise scales
  // `E_in - E_den` by about 1e-7 * E_in.
  constexpr double kExpectedZeroNoisePower = 0.0;
  constexpr double kIdentityNoisePowerTolerance = 1e-6;
  const std::vector<std::vector<float>> input_dfts =
      MakeNoiseDfts(kFirstSeed, /*dft_size=*/kDftSize, /*num_calls=*/kNumCalls);
  base::AlignedHeapArray<float> denoised_dfts = base::AlignedUninit<float>(
      kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment);
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  for (size_t call = 0; call < kNumCalls; ++call) {
    base::span(denoised_dfts).copy_from_nonoverlapping(input_dfts[call]);
    estimator.Estimate(input_dfts[call], denoised_dfts);
    if (call < kFirstCheckedCall) {
      EXPECT_EQ(estimator.noise_power(), std::nullopt) << "call " << call;
      continue;
    }
    EXPECT_THAT(estimator.noise_power(),
                Optional(AllOf(Ge(kExpectedZeroNoisePower),
                               Le(kIdentityNoisePowerTolerance))))
        << "call " << call;
  }
}

// This test cross-checks the DFT-domain Parseval estimate against a direct
// time-domain calculation on random white noise. Unlike the stationary tone
// test, white noise activates every DFT bin (DC, Nyquist, and all complex
// pairs) and gives each overlapping slice a distinct energy. That allows the
// test to catch bin-indexing errors, 2x symmetry mistakes, and half-window
// alignment bugs in `prev_input_energy_`.
TEST(SpeechMaskAndNoiseEstimatorTest,
     NoisePowerMatchesHannWindowedWaveformEnergyOnWhiteNoise) {
  constexpr uint64_t kSeed = 42;
  constexpr float kDenoisedGain = 0.6f;
  constexpr double kNoisePowerTolerance = 1e-6;
  constexpr size_t kHalfDftSize = kDftSize / 2;

  const std::vector<float> waveform =
      MakeWhiteNoiseWaveform(kNumCalls * kDftSize, kSeed);

  // Compute the reference directly from WindowedFft's actual window weights
  // without using FFTs, Parseval's theorem, or the hardcoded 3/8 constant.
  // This ensures that any future window change in WindowedFft will also be
  // caught.
  WindowedFft windowed_fft(/*fft_size=*/kDftSize);
  const base::span<const float> window = windowed_fft.fft_window_for_testing();
  const double window_energy = SumOfSquares(window);

  std::vector<float> input_dfts(kFrameSize);
  base::AlignedHeapArray<float> denoised_dfts = base::AlignedUninit<float>(
      kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment);
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  for (size_t call = 0; call < kNumCalls; ++call) {
    windowed_fft.ForwardTransform(
        base::span(waveform).subspan(call * kDftSize, kDftSize), input_dfts);
    for (size_t i = 0; i < kFrameSize; ++i) {
      denoised_dfts[i] = kDenoisedGain * input_dfts[i];
    }
    estimator.Estimate(input_dfts, denoised_dfts);

    // Call 0 only primes `prev_input_energy_` and the overlap-add state, so
    // `noise_power()` stays std::nullopt. Starting on call 1, the two
    // reanalyzed windows cover `[(call - 1) * kDftSize, call * kDftSize)`
    // (`e_prev`) and the half-window-shifted slice `kHalfDftSize` samples later
    // (`e_curr`). Dividing by `kNumDfts * window_energy` converts the summed
    // windowed energy into mean-square power per sample (undoing Hann
    // attenuation) and averages across the `kNumDfts` windows.
    if (call < kFirstCheckedCall) {
      EXPECT_EQ(estimator.noise_power(), std::nullopt) << "call " << call;
      continue;
    }
    const double e_prev = WindowedEnergy(
        base::span(waveform).subspan((call - 1) * kDftSize, kDftSize), window);
    const double e_curr = WindowedEnergy(
        base::span(waveform).subspan(call * kDftSize - kHalfDftSize, kDftSize),
        window);
    const double removed_fraction =
        1.0 - static_cast<double>(kDenoisedGain) * kDenoisedGain;
    const double expected_mean_square =
        removed_fraction * (e_prev + e_curr) / (kNumDfts * window_energy);
    EXPECT_THAT(
        estimator.noise_power(),
        Optional(DoubleNear(expected_mean_square, kNoisePowerTolerance)))
        << "call " << call;
  }
}

// Verifies that noise_power() uses the overlap-added, reanalyzed DFTs rather
// than the raw `denoised_dfts` argument. Using raw `denoised_dfts` would miss
// the energy cancelled when overlap-add reconciles inconsistent neighboring
// windows from a neural denoiser, underestimating the noise actually removed
// from the output waveform. Keeping the first DFT of every call and zeroing
// the second is a synthetic input whose overlapping windows disagree (with an
// exact closed form): overlap-add keeps the share `w^2 / (w^2 + w'^2)` of the
// first DFT, so the reconstructed waveform is `y = x * w^2 / (w^2 + w'^2)` and
// noise_power() must match the windowed energy lost between `x` and `y`
// (~0.555 of stationary white-noise power, versus 0.5 for the raw denoised
// DFTs).
TEST(SpeechMaskAndNoiseEstimatorTest,
     NoisePowerReflectsOverlapAddOfInconsistentDfts) {
  constexpr uint64_t kSeed = 42;
  constexpr double kNoisePowerTolerance = 1e-6;
  constexpr double kMinRawDftSeparation = 1e-3;
  constexpr size_t kHalfDftSize = kDftSize / 2;

  const std::vector<float> waveform =
      MakeWhiteNoiseWaveform(kNumCalls * kDftSize, kSeed);

  WindowedFft windowed_fft(/*fft_size=*/kDftSize);
  const base::span<const float> window = windowed_fft.fft_window_for_testing();
  const double window_energy = SumOfSquares(window);

  // Share of the kept first DFT at sample `n`. The first DFT of call `c` spans
  // `[c * kDftSize - kHalfDftSize, c * kDftSize + kHalfDftSize)`.
  auto kept_share = [&](size_t n) {
    const size_t m = (n + kHalfDftSize) % kDftSize;
    const double w = static_cast<double>(window[m]);
    const double w_other =
        static_cast<double>(window[(m + kHalfDftSize) % kDftSize]);
    return w * w / (w * w + w_other * w_other);
  };

  // Windowed energy of `x` minus that of `y` over the window starting at
  // `start`.
  auto removed_energy = [&](size_t start) {
    double removed = 0.0;
    for (size_t i = 0; i < kDftSize; ++i) {
      const double x = static_cast<double>(waveform[start + i]) *
                       static_cast<double>(window[i]);
      const double y = x * kept_share(start + i);
      removed += x * x - y * y;
    }
    return removed;
  };

  std::vector<float> input_dfts(kFrameSize);
  base::AlignedHeapArray<float> denoised_dfts = base::AlignedZeroed<float>(
      kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment);
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  for (size_t call = 0; call < kNumCalls; ++call) {
    windowed_fft.ForwardTransform(
        base::span(waveform).subspan(call * kDftSize, kDftSize), input_dfts);

    // Keep the first DFT; the second stays zero.
    denoised_dfts.first(kDftSize).copy_from_nonoverlapping(
        base::span(input_dfts).first(kDftSize));
    estimator.Estimate(input_dfts, denoised_dfts);
    if (call < kFirstCheckedCall) {
      continue;
    }

    const size_t prev_start = (call - 1) * kDftSize;
    const size_t curr_start = call * kDftSize - kHalfDftSize;
    // Expected removed power with overlap-add and reanalysis: blending adjacent
    // 50%-overlapping frames partially fills in the zeroed `prev_start` frame
    // and partially attenuates the kept `curr_start` frame, so both frames
    // contribute removed energy.
    const double expected =
        (removed_energy(prev_start) + removed_energy(curr_start)) /
        (kNumDfts * window_energy);

    // Removed power an implementation would report if it summed the raw
    // denoised DFTs without overlap-add: `prev_start` is 100% zeroed and
    // `curr_start` is 100% kept (0 removed energy). Verify that this random
    // frame separates the two values well beyond `kNoisePowerTolerance`.
    const double raw_dft_expected =
        WindowedEnergy(base::span(waveform).subspan(prev_start, kDftSize),
                       window) /
        (kNumDfts * window_energy);
    ASSERT_GT(std::abs(expected - raw_dft_expected), kMinRawDftSeparation)
        << "call " << call;

    EXPECT_THAT(estimator.noise_power(),
                Optional(DoubleNear(expected, kNoisePowerTolerance)))
        << "call " << call;
  }
}

// This test simulates selective suppression by mixing an untouched "speech"
// tone (gain 1.0) with a partially suppressed "noise" tone (gain 0.6, which
// removes 1 - 0.6^2 = 64% of its power). Because bins 10 and 41 are far enough
// apart to stay orthogonal even after the Hann window widens each bin by +-1,
// the speech power cancels out cleanly in `E_in - E_den`. Comparing the result
// directly against the exact unwindowed power `0.64 * A_noise^2 / 2` also
// verifies that Parseval normalization, frame averaging, and Hann window
// compensation recover squared sample power units.
TEST(SpeechMaskAndNoiseEstimatorTest,
     NoisePowerMatchesPartialSuppressionOfOrthogonalTones) {
  constexpr size_t kSpeechBin = 10;
  constexpr float kSpeechAmplitude = 0.3f;
  constexpr size_t kNoiseBin = 41;
  constexpr float kNoiseAmplitude = 0.25f;
  constexpr float kNoiseResidualGain = 0.6f;
  constexpr double kExpectedRemovedPowerFraction =
      1.0 - static_cast<double>(kNoiseResidualGain) * kNoiseResidualGain;
  constexpr double kCosinePowerFactor = 0.5;
  constexpr double kNoisePowerTolerance = 1e-6;
  // A cosine of amplitude A has a mean-square power of A^2 / 2, and the
  // unattenuated speech tone cancels out completely.
  constexpr double kExpectedNoisePower = kExpectedRemovedPowerFraction *
                                         kCosinePowerFactor * kNoiseAmplitude *
                                         kNoiseAmplitude;

  // Use separate WindowedFft instances for the continuous input and denoised
  // waveforms so that each maintains its own overlap history and overlap-add
  // inside Estimate() reconstructs `speech + 0.6 * noise` without artifacts.
  WindowedFft input_fft(/*fft_size=*/kDftSize);
  WindowedFft denoised_fft(/*fft_size=*/kDftSize);
  std::vector<float> input_audio(kDftSize);
  std::vector<float> denoised_audio(kDftSize);
  std::vector<float> input_dfts(kFrameSize);
  base::AlignedHeapArray<float> denoised_dfts = base::AlignedUninit<float>(
      kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment);
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  for (size_t call = 0; call < kNumCalls; ++call) {
    for (size_t i = 0; i < kDftSize; ++i) {
      const size_t sample_index = call * kDftSize + i;
      const double speech_phase =
          2.0 * std::numbers::pi * static_cast<double>(kSpeechBin) *
              static_cast<double>(sample_index) / kDftSize +
          kTonePhasePerBin * kSpeechBin;
      const double noise_phase =
          2.0 * std::numbers::pi * static_cast<double>(kNoiseBin) *
              static_cast<double>(sample_index) / kDftSize +
          kTonePhasePerBin * kNoiseBin;
      const float speech =
          kSpeechAmplitude * static_cast<float>(std::cos(speech_phase));
      const float noise =
          kNoiseAmplitude * static_cast<float>(std::cos(noise_phase));
      input_audio[i] = speech + noise;
      denoised_audio[i] = speech + kNoiseResidualGain * noise;
    }

    input_fft.ForwardTransform(input_audio, input_dfts);
    denoised_fft.ForwardTransform(denoised_audio, denoised_dfts);
    estimator.Estimate(input_dfts, denoised_dfts);

    // Call 0 only primes `prev_input_energy_` and the overlap-add state.
    if (call < kFirstCheckedCall) {
      EXPECT_EQ(estimator.noise_power(), std::nullopt) << "call " << call;
      continue;
    }
    EXPECT_THAT(estimator.noise_power(),
                Optional(DoubleNear(kExpectedNoisePower, kNoisePowerTolerance)))
        << "call " << call;
  }
}

TEST(SpeechMaskAndNoiseEstimatorTest,
     NoisePowerClampsNegativeEnergyDifferenceToZero) {
  // A denoiser can briefly amplify speech onsets so that denoised energy
  // exceeds input energy; scaling by 2x forces `input_energy < denoised_energy`
  // on every call.
  constexpr float kAmplifiedGain = 2.0f;
  constexpr double kExpectedZeroNoisePower = 0.0;
  const std::vector<std::vector<float>> input_dfts =
      MakeNoiseDfts(kFirstSeed, /*dft_size=*/kDftSize, /*num_calls=*/kNumCalls);
  base::AlignedHeapArray<float> denoised_dfts = base::AlignedUninit<float>(
      kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment);
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);

  // Drive `noise_power()` strictly positive first so the test catches
  // implementations that fail to overwrite a previous positive value with 0.0.
  const base::AlignedHeapArray<float> zero_dfts = base::AlignedZeroed<float>(
      kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment);
  for (const std::vector<float>& call_dfts : input_dfts) {
    estimator.Estimate(call_dfts, zero_dfts);
  }
  ASSERT_THAT(estimator.noise_power(), Optional(Gt(kExpectedZeroNoisePower)));

  for (size_t call = 0; call < kNumCalls; ++call) {
    for (size_t i = 0; i < kFrameSize; ++i) {
      denoised_dfts[i] = kAmplifiedGain * input_dfts[call][i];
    }
    estimator.Estimate(input_dfts[call], denoised_dfts);
    // Call 0 transitions out of the prior all-zero overlap-add history; from
    // call 1 on, both overlapping denoised frames are scaled by 2x.
    if (call >= kFirstCheckedCall) {
      EXPECT_THAT(estimator.noise_power(),
                  Optional(DoubleEq(kExpectedZeroNoisePower)))
          << "call " << call;
    }
  }
}

TEST(SpeechMaskAndNoiseEstimatorTest,
     ClearResetsNoisePowerAndInputEnergyHistory) {
  constexpr double kExpectedZeroNoisePower = 0.0;
  const std::vector<std::vector<float>> first_signal =
      MakeNoiseDfts(kFirstSeed, /*dft_size=*/kDftSize, /*num_calls=*/kNumCalls);
  const std::vector<std::vector<float>> second_signal = MakeNoiseDfts(
      kSecondSeed, /*dft_size=*/kDftSize, /*num_calls=*/kNumCalls);
  const base::AlignedHeapArray<float> zero_dfts = base::AlignedZeroed<float>(
      kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment);

  // Record the reference noise power from a fresh instance fed the second
  // signal.
  SpeechMaskAndNoiseEstimator fresh_estimator(/*dft_size=*/kDftSize);
  std::vector<std::optional<double>> expected_power;
  for (size_t call = 0; call < kNumCalls; ++call) {
    fresh_estimator.Estimate(second_signal[call], zero_dfts);
    if (call < kFirstCheckedCall) {
      ASSERT_EQ(fresh_estimator.noise_power(), std::nullopt);
    } else {
      ASSERT_TRUE(fresh_estimator.noise_power().has_value());
    }
    expected_power.push_back(fresh_estimator.noise_power());
  }

  // Without Clear(), the `prev_input_energy_` history of the first signal keeps
  // `noise_power()` populated on the first call of the second signal instead of
  // returning std::nullopt.
  SpeechMaskAndNoiseEstimator uncleared_estimator(/*dft_size=*/kDftSize);
  for (const std::vector<float>& call_dfts : first_signal) {
    uncleared_estimator.Estimate(call_dfts, zero_dfts);
  }
  ASSERT_THAT(uncleared_estimator.noise_power(),
              Optional(Gt(kExpectedZeroNoisePower)));
  uncleared_estimator.Estimate(second_signal[0], zero_dfts);
  ASSERT_TRUE(uncleared_estimator.noise_power().has_value());

  // Clear() resets `noise_power()` and `prev_input_energy_` to std::nullopt so
  // the first call stays std::nullopt and subsequent calls match a fresh
  // estimator.
  SpeechMaskAndNoiseEstimator cleared_estimator(/*dft_size=*/kDftSize);
  for (const std::vector<float>& call_dfts : first_signal) {
    cleared_estimator.Estimate(call_dfts, zero_dfts);
  }
  ASSERT_THAT(cleared_estimator.noise_power(),
              Optional(Gt(kExpectedZeroNoisePower)));
  cleared_estimator.Clear();
  EXPECT_EQ(cleared_estimator.noise_power(), std::nullopt);

  for (size_t call = 0; call < kNumCalls; ++call) {
    cleared_estimator.Estimate(second_signal[call], zero_dfts);
    if (call < kFirstCheckedCall) {
      EXPECT_EQ(cleared_estimator.noise_power(), std::nullopt)
          << "call " << call;
    } else {
      EXPECT_THAT(cleared_estimator.noise_power(),
                  Optional(DoubleEq(*expected_power[call])))
          << "call " << call;
    }
  }
}

TEST(SpeechMaskAndNoiseEstimatorDeathTest, DiesOnWrongInputSize) {
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);
  const std::vector<float> single_dft(kDftSize);
  const base::AlignedHeapArray<float> dfts = base::AlignedZeroed<float>(
      kFrameSize, SpeechMaskAndNoiseEstimator::kDftAlignment);

  EXPECT_CHECK_DEATH(estimator.Estimate(single_dft, dfts));
}

TEST(SpeechMaskAndNoiseEstimatorDeathTest, DiesOnWrongDenoisedSize) {
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);
  const std::vector<float> dfts(kFrameSize);
  const base::AlignedHeapArray<float> single_dft = base::AlignedZeroed<float>(
      kDftSize, SpeechMaskAndNoiseEstimator::kDftAlignment);

  EXPECT_CHECK_DEATH(estimator.Estimate(dfts, single_dft));
}

TEST(SpeechMaskAndNoiseEstimatorDeathTest, DiesOnUnalignedDenoisedDfts) {
  SpeechMaskAndNoiseEstimator estimator(/*dft_size=*/kDftSize);
  const std::vector<float> input_dfts(kFrameSize);
  const base::AlignedHeapArray<float> aligned_buffer =
      base::AlignedZeroed<float>(kFrameSize + 1,
                                 SpeechMaskAndNoiseEstimator::kDftAlignment);

  // Offset by one float (4 bytes) from a 16-byte aligned base.
  EXPECT_CHECK_DEATH(estimator.Estimate(input_dfts, aligned_buffer.subspan(1)));
}

}  // namespace media
