// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/webrtc/voice_isolation/speech_mask_and_noise_estimator.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/memory/aligned_memory.h"
#include "base/numerics/safe_conversions.h"

namespace media {

namespace {

// WindowedFft processes two DFTs per call, with a hop of half a DFT.
constexpr size_t kNumDfts = 2;

// PFFFT ordered real layout: [0] = DC, [1] = Nyquist, then (re, im) pairs.
constexpr size_t kDcIndex = 0;
constexpr size_t kNyquistIndex = 1;
constexpr size_t kFirstComplexIndex = 2;

// Mean-square (RMS^2) of the periodic Hann window w[n] = sin^2(pi * n / N),
// exact for any even N >= 4.
constexpr double kPeriodicHannWindowMeanSquare = 3.0 / 8.0;

// Input bins below -120 dB relative to an unnormalized DFT magnitude of 1.0
// (roughly -148 to -158 dBFS for a 320-point Hann DFT) keep a mask value of 1
// rather than a ratio of rounding noise.
constexpr float kSilentBinMagnitude = 1e-6f;

// Returns the Parseval energy (1 / N) * sum(|X[k]|^2) of an unnormalized real
// DFT in PFFFT ordered layout, matching sum(x[n]^2) of the windowed time-domain
// frame. Complex bins are weighted by 2 for conjugate symmetry so negative
// frequencies are counted without double-counting DC and Nyquist.
double DftEnergy(base::span<const float> dft) {
  const double dc = dft[kDcIndex];
  const double nyquist = dft[kNyquistIndex];
  double complex_squared_sum = 0.0;
  for (float value : dft.subspan(kFirstComplexIndex)) {
    const double coeff = value;
    complex_squared_sum += coeff * coeff;
  }
  return (dc * dc + nyquist * nyquist + 2.0 * complex_squared_sum) /
         static_cast<double>(dft.size());
}

}  // namespace

SpeechMaskAndNoiseEstimator::SpeechMaskAndNoiseEstimator(size_t dft_size)
    : dft_size_(dft_size),
      windowed_fft_(base::checked_cast<int>(dft_size)),
      denoised_waveform_(base::HeapArray<float>::WithSize(dft_size)),
      reanalyzed_dfts_(base::HeapArray<float>::WithSize(kNumDfts * dft_size)),
      mask_(base::HeapArray<float>::WithSize(dft_size / 2 + 1)) {
  std::fill(mask_.begin(), mask_.end(), 1.0f);
}

SpeechMaskAndNoiseEstimator::~SpeechMaskAndNoiseEstimator() = default;

// The denoised DFTs are overlap-added first, and the resulting waveform is
// analyzed again with Hann-windowed DFTs. Overlap-add cancels the parts of the
// per-DFT denoiser outputs that the overlapping windows do not agree on, which
// a ratio of the raw denoised DFTs would count as speech. Overlap-add carries
// state from the second DFT of each call into the next call and delays
// reconstruction by one hop, so each call produces two reanalyzed denoised
// frames: one aligned with the previous call's second input frame and one
// aligned with this call's first input frame. mask() uses the second frame
// (matching this call's first input frame, with no extra delay). noise_power()
// is derived from the clamped energy difference between the input and
// overlap-added denoised spectra across both Hann-windowed frames (spanning
// 1.5 * dft_size_ samples, e.g. 30 ms for a 20 ms DFT), starting on the second
// call once two full overlapping frames are available.
//
// Accuracy limitations: Even for valid 50%-overlapping Hann-windowed STFTs,
// accuracy depends on `input_dfts` being a consistent STFT (so that
// overlap-add followed by Hann reanalysis is an identity transform on
// unmodified audio) and on window leakage between adjacent bins. When DC and
// Nyquist bypass the denoiser and are copied from `input_dfts`, `mask()[0]`
// and `mask()[dft_size_ / 2]` reflect pass-through gain rather than denoiser
// attenuation, and after overlap-add and Hann reanalysis will not be exactly 1
// due to window leakage from adjacent bins. In addition, when the DFTs are
// produced by truncating a wider-band Hann STFT (as BandSplitVoiceIsolation
// does at 8 kHz, placing the real part of the 8 kHz bin into the 16 kHz
// Nyquist slot), overlap-add followed by Hann reanalysis is not an identity
// transform within the Hann main lobe of the 8 kHz cut (bins 158..160 for
// 320-point 16 kHz DFTs): for an identity denoiser on 48 kHz white noise, the
// mask stays >= 0.999 across bins 1..152 (up to 7.6 kHz) but drops to ~0.7 at
// bins 158..159 and down to ~0.18 at bin 160. Callers under
// BandSplitVoiceIsolation should therefore stay at or below ~7.6 kHz
// (bin 152).
//
// Under BandSplitVoiceIsolation, the same inconsistency biases noise_power()
// upward because the input energy comes from the raw truncated DFTs while the
// denoised energy goes through overlap-add and Hann reanalysis. For an
// identity denoiser on 48 kHz white noise, noise_power() is about -30 dB
// relative to the 0..8 kHz low-band input power (about -35 dB relative to the
// full-band 48 kHz input power). For tones within the Hann main lobe around
// the 8 kHz cut (strictly between 7.9 and 8.1 kHz), the bias is larger and
// phase-dependent, reaching about -8.6 dB relative to full-band tone power
// (about -0.8 dB relative to the low-band input power) for an 8 kHz sine
// whose 8 kHz bin is purely imaginary.
void SpeechMaskAndNoiseEstimator::Estimate(
    base::span<const float> input_dfts,
    base::span<const float> denoised_dfts) {
  CHECK_EQ(input_dfts.size(), kNumDfts * dft_size_);
  CHECK_EQ(denoised_dfts.size(), kNumDfts * dft_size_);
  // Matches the PFFFT (SSE) alignment requirement of
  // WindowedFft::InverseTransform().
  CHECK(base::IsAligned(denoised_dfts.data(), kDftAlignment));

  // Overlap-add the denoised DFTs into the waveform of the window of the first
  // DFT.
  windowed_fft_.InverseTransform(denoised_dfts, denoised_waveform_);

  // Analyze that waveform again with Hann-windowed DFTs: the first DFT spans
  // the window of the previous call's second input DFT, and the second spans
  // `denoised_waveform_` (the window of this call's first input DFT).
  windowed_fft_.ForwardTransform(denoised_waveform_, reanalyzed_dfts_);
  const base::span<const float> prev_denoised_dft =
      base::span(reanalyzed_dfts_).first(dft_size_);
  const base::span<const float> denoised_dft =
      base::span(reanalyzed_dfts_).last(dft_size_);
  const base::span<const float> input_dft = input_dfts.first(dft_size_);

  // Mask value of one bin: the magnitude ratio, capped at 1. Silent input bins
  // keep 1, which also rules out a division by zero.
  const auto bin_mask = [](float input_magnitude, float denoised_magnitude) {
    if (input_magnitude < kSilentBinMagnitude) {
      return 1.0f;
    } else {
      return std::min(denoised_magnitude / input_magnitude, 1.0f);
    }
  };

  // DC and Nyquist are real-valued and live in the first two slots of the
  // PFFFT ordered layout, so handle them outside the loop over complex bins.
  const size_t nyquist_bin = dft_size_ / 2;
  mask_[0] =
      bin_mask(std::abs(input_dft[kDcIndex]), std::abs(denoised_dft[kDcIndex]));
  mask_[nyquist_bin] = bin_mask(std::abs(input_dft[kNyquistIndex]),
                                std::abs(denoised_dft[kNyquistIndex]));

  // Complex bins are stored as (re, im) pairs from index 2 on.
  for (size_t bin = 1; bin < nyquist_bin; ++bin) {
    const float input_re = input_dft[2 * bin];
    const float input_im = input_dft[2 * bin + 1];
    const float denoised_re = denoised_dft[2 * bin];
    const float denoised_im = denoised_dft[2 * bin + 1];
    mask_[bin] = bin_mask(
        std::sqrt(input_re * input_re + input_im * input_im),
        std::sqrt(denoised_re * denoised_re + denoised_im * denoised_im));
  }

  // Estimate mean-square removed-noise power across the two overlapping
  // Hann-windowed frames (1.5 * dft_size_ samples total) via Parseval's
  // theorem. On the first call after construction or Clear(), only prime
  // `prev_input_energy_` and the overlap-add history so `noise_power_` stays
  // std::nullopt instead of averaging over leading zero-padding.
  const double next_prev_input_energy = DftEnergy(input_dfts.last(dft_size_));
  if (!prev_input_energy_.has_value()) {
    prev_input_energy_ = next_prev_input_energy;
    return;
  }

  const double input_energy = *prev_input_energy_ + DftEnergy(input_dft);
  prev_input_energy_ = next_prev_input_energy;
  const double denoised_energy =
      DftEnergy(prev_denoised_dft) + DftEnergy(denoised_dft);

  // Clamp at zero when denoised energy exceeds input energy (for example, at
  // speech onsets).
  const double total_removed_windowed_energy =
      std::max(0.0, input_energy - denoised_energy);
  const double removed_windowed_energy_per_frame =
      total_removed_windowed_energy / kNumDfts;
  const double removed_windowed_power =
      removed_windowed_energy_per_frame / static_cast<double>(dft_size_);
  noise_power_ = removed_windowed_power / kPeriodicHannWindowMeanSquare;
}

void SpeechMaskAndNoiseEstimator::Clear() {
  windowed_fft_.Clear();
  std::fill(mask_.begin(), mask_.end(), 1.0f);
  prev_input_energy_.reset();
  noise_power_.reset();
}

}  // namespace media
