// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_WEBRTC_VOICE_ISOLATION_SPEECH_MASK_AND_NOISE_ESTIMATOR_H_
#define MEDIA_WEBRTC_VOICE_ISOLATION_SPEECH_MASK_AND_NOISE_ESTIMATOR_H_

#include <cstddef>
#include <optional>

#include "base/component_export.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "media/webrtc/voice_isolation/stft_voice_isolation.h"

namespace media {

// Estimates the speech mask and mean-square removed-noise power of a denoiser
// that processes two 50%-overlapping DFTs per call: per frequency bin, the
// mask is the magnitude of the denoised spectrum divided by that of the noisy
// input, capped at 1.
class COMPONENT_EXPORT(MEDIA_WEBRTC) SpeechMaskAndNoiseEstimator {
 public:
  // Byte alignment required for `denoised_dfts.data()` in Estimate().
  static constexpr size_t kDftAlignment = 16;

  // `dft_size` is the number of samples of each DFT window, which is also the
  // number of floats of each DFT in PFFFT ordered real layout.
  explicit SpeechMaskAndNoiseEstimator(size_t dft_size);
  ~SpeechMaskAndNoiseEstimator();

  SpeechMaskAndNoiseEstimator(const SpeechMaskAndNoiseEstimator&) = delete;
  SpeechMaskAndNoiseEstimator& operator=(const SpeechMaskAndNoiseEstimator&) =
      delete;

  // Updates mask() and noise_power(). `input_dfts` holds the two noisy DFTs
  // of a call and `denoised_dfts` the two matching denoised DFTs,
  // `2 * dft_size` floats each. `input_dfts` and `denoised_dfts` must come
  // from Hann-windowed STFTs with 50% overlap, `denoised_dfts.data()` must be
  // aligned to `kDftAlignment` bytes, and consecutive calls must pass
  // consecutive DFTs.
  //
  // Accuracy limitations: `denoised_dfts` is evaluated after overlap-add
  // reconstruction to reflect the final denoised waveform, so estimates
  // degrade when `input_dfts` is not a consistent STFT, and bypassed bins
  // (such as DC and Nyquist) are still affected by window leakage from
  // modified neighbors. See speech_mask_and_noise_estimator.cc for details
  // and measurements.
  // TODO(crbug.com/572659339): Fix the accuracy limitations of mask() and
  // noise_power().
  void Estimate(base::span<const float> input_dfts,
                base::span<const float> denoised_dfts);

  // Returns the mask for the first input DFT of the last Estimate() call:
  // `dft_size / 2 + 1` values in [0, 1], from DC to Nyquist. All ones before
  // the first call and after Clear(). The span stays valid for the lifetime
  // of this object.
  base::span<const float> mask() const { return mask_; }

  // Returns the estimated mean-square removed-noise power in squared sample
  // units (>= 0.0, matching the input audio scale where nominal full-scale
  // samples lie in [-1.0, 1.0]; for example, 0.5 for a unit-peak sine wave
  // and 1.0 for constant +/-1.0; not capped at 1.0). The estimate covers the
  // two overlapping frames ending with the first frame of the last Estimate()
  // call (spanning 1.5 * dft_size samples, e.g. 30 ms for a 20 ms DFT).
  // Returns std::nullopt until two Estimate() calls have run after
  // construction or Clear().
  std::optional<double> noise_power() const { return noise_power_; }

  // Clears internal state, resets mask() to all ones, and resets
  // noise_power() to std::nullopt until two Estimate() calls have run.
  void Clear();

 private:
  const size_t dft_size_;

  // Overlap-adds the denoised DFTs and analyzes the result again.
  WindowedFft windowed_fft_;

  // Denoised waveform over the window of the first DFT: `dft_size` samples.
  base::HeapArray<float> denoised_waveform_;

  // Output of WindowedFft::ForwardTransform(): the first DFT aligns with the
  // previous call's second input DFT, and the second DFT spans
  // `denoised_waveform_` (aligned with this call's first input DFT).
  base::HeapArray<float> reanalyzed_dfts_;

  base::HeapArray<float> mask_;

  // Energy of the second input DFT from the previous Estimate() call, or
  // std::nullopt before the first call and after Clear().
  std::optional<double> prev_input_energy_;
  std::optional<double> noise_power_;
};

}  // namespace media

#endif  // MEDIA_WEBRTC_VOICE_ISOLATION_SPEECH_MASK_AND_NOISE_ESTIMATOR_H_
