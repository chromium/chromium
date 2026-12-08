/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Computer, Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_AUDIO_BIQUAD_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_AUDIO_BIQUAD_H_

#include <cstdint>

#include "base/containers/span.h"
#include "build/build_config.h"
#include "third_party/blink/renderer/platform/audio/audio_array.h"
#include "third_party/blink/renderer/platform/platform_export.h"

namespace blink {

// Filter coefficients for a basic biquad (two-zero / two-pole digital filter).
//
// Coefficients depend only on the filter type and parameters, not on channel
// state, so a single BiquadCoefficients instance can be shared across all
// per-channel Biquad filters.
//
// It can be configured to a number of common and very useful filters:
//    lowpass, highpass, shelving, peaking, notch, allpass, ...
class PLATFORM_EXPORT BiquadCoefficients final {
 public:
  explicit BiquadCoefficients(unsigned render_quantum_frames);
  ~BiquadCoefficients();

  BiquadCoefficients(const BiquadCoefficients&) = delete;
  BiquadCoefficients& operator=(const BiquadCoefficients&) = delete;

  bool HasSampleAccurateValues() const { return has_sample_accurate_values_; }
  void SetHasSampleAccurateValues(bool is_sample_accurate) {
    has_sample_accurate_values_ = is_sample_accurate;
  }

  // `frequency` is 0 - 1 normalized, `resonance` and `db_gain` are in decibels.
  // `q` is a unitless quality factor.
  void SetLowpassParams(int index, double frequency, double resonance);
  void SetHighpassParams(int index, double frequency, double resonance);
  void SetBandpassParams(int index, double frequency, double q);
  void SetLowShelfParams(int index, double frequency, double db_gain);
  void SetHighShelfParams(int index, double frequency, double db_gain);
  void SetPeakingParams(int index, double frequency, double q, double db_gain);
  void SetAllpassParams(int index, double frequency, double q);
  void SetNotchParams(int index, double frequency, double q);

  // Compute tail frame based on the filter coefficients at index
  // `coef_index`. The tail frame is the frame number where the impulse
  // response of the filter falls below a threshold value. The maximum allowed
  // frame value is given by `max_frame`. This limits how much work is done in
  // computing the frame number.
  double TailFrame(int coef_index, double max_frame) const;

  // Filter response at a set of n frequencies. The magnitude and
  // phase response are returned in `mag_response` and `phase_response`.
  // The phase response is in radians.
  void GetFrequencyResponse(base::span<const float> frequency,
                            base::span<float> mag_response,
                            base::span<float> phase_response) const;

  base::span<const double> b0() const { return b0_.as_span(); }
  base::span<const double> b1() const { return b1_.as_span(); }
  base::span<const double> b2() const { return b2_.as_span(); }
  base::span<const double> a1() const { return a1_.as_span(); }
  base::span<const double> a2() const { return a2_.as_span(); }

 private:
  void SetNormalizedCoefficients(int index,
                                 double b0,
                                 double b1,
                                 double b2,
                                 double a0,
                                 double a1,
                                 double a2);

  // If true, the filter coefficients are (possibly) time-varying due to a
  // timeline automation on at least one filter parameter.
  bool has_sample_accurate_values_ = false;

  // Filter coefficients. The filter is defined as
  //
  // y[n] + a1*y[n-1] + a2*y[n-2] = b0*x[n] + b1*x[n-1] + b2*x[n-2].
  AudioDoubleArray b0_;
  AudioDoubleArray b1_;
  AudioDoubleArray b2_;
  AudioDoubleArray a1_;
  AudioDoubleArray a2_;
};

// Per-channel filter state for a basic biquad (two-zero / two-pole digital
// filter), driven by shared read-only BiquadCoefficients.
class PLATFORM_EXPORT Biquad final {
 public:
  Biquad();
  ~Biquad();

  Biquad(const Biquad&) = delete;
  Biquad& operator=(const Biquad&) = delete;

  void Process(const BiquadCoefficients& coefficients,
               base::span<const float> source,
               base::span<float> dest);

  // Resets filter state.
  void Reset();

 private:
#if BUILDFLAG(IS_MAC)
  void ProcessFast(const BiquadCoefficients& coefficients,
                   base::span<const float> source,
                   base::span<float> dest);
  void ProcessSliceFast(base::span<double> source,
                        base::span<double> dest,
                        base::span<const double, 5> coefficients,
                        uint32_t frames_to_process);

  AudioDoubleArray input_buffer_;
  AudioDoubleArray output_buffer_;
#endif

  // Filter memory
  double x1_ = 0.0;  // input delayed by 1 sample
  double x2_ = 0.0;  // input delayed by 2 samples
  double y1_ = 0.0;  // output delayed by 1 sample
  double y2_ = 0.0;  // output delayed by 2 samples
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_AUDIO_BIQUAD_H_
