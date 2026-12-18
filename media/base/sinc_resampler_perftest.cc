// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/sinc_resampler.h"

#include <cmath>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/cpu.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/perf/perf_result_reporter.h"

namespace media {

static constexpr int kBenchmarkIterations = 50000000;

static constexpr double kSampleRateRatio = 192000.0 / 44100.0;
static constexpr double kKernelInterpolationFactor = 0.5;

static void RunConvolveBenchmark(
    float (*convolve_fn)(const base::span<const float>&,
                         const base::span<const float>&,
                         const base::span<const float>&,
                         double),
    bool aligned,
    const std::string& trace_name) {
  SincResampler resampler(kSampleRateRatio, SincResampler::kDefaultRequestSize,
                          base::DoNothing());

  size_t kernel_size = resampler.KernelSize();
  auto kernel = resampler.get_kernel_for_testing().first(kernel_size);
  auto kernel_aligned = resampler.get_kernel_for_testing().subspan(
      aligned ? 0u : 1u, kernel_size);
  base::TimeTicks start = base::TimeTicks::Now();
  for (int i = 0; i < kBenchmarkIterations; ++i) {
    convolve_fn(kernel_aligned, kernel, kernel, kKernelInterpolationFactor);
  }
  double total_time_seconds = (base::TimeTicks::Now() - start).InSecondsF();

  perf_test::PerfResultReporter reporter("sinc_resampler", trace_name);
  reporter.RegisterImportantMetric("_convolve", "runs/s");
  reporter.AddResult("_convolve", kBenchmarkIterations / total_time_seconds);
}

// Benchmark for the various Convolve() methods.  Make sure to build with
// branding=Chrome so that DCHECKs are compiled out when benchmarking.
TEST(SincResamplerPerfTest, Convolve_unoptimized_aligned) {
  RunConvolveBenchmark(SincResampler::Convolve_C, true, "unoptimized_aligned");
}

TEST(SincResamplerPerfTest, Convolve_optimized_aligned) {
#if defined(ARCH_CPU_X86_FAMILY)
  base::CPU cpu;
  if (cpu.has_avx2()) {
    RunConvolveBenchmark(SincResampler::Convolve_AVX2, true,
                         "optimized_aligned");
  } else if (cpu.has_sse2()) {
    RunConvolveBenchmark(SincResampler::Convolve_SSE, true,
                         "optimized_aligned");
  }
#elif defined(ARCH_CPU_ARM_FAMILY) && defined(USE_NEON)
  RunConvolveBenchmark(SincResampler::Convolve_NEON, true, "optimized_aligned");
#endif
}

TEST(SincResamplerPerfTest, Convolve_optimized_unaligned) {
#if defined(ARCH_CPU_X86_FAMILY)
  base::CPU cpu;
  if (cpu.has_avx2()) {
    RunConvolveBenchmark(SincResampler::Convolve_AVX2, false,
                         "optimized_unaligned");
  } else if (cpu.has_sse2()) {
    RunConvolveBenchmark(SincResampler::Convolve_SSE, false,
                         "optimized_unaligned");
  }
#elif defined(ARCH_CPU_ARM_FAMILY) && defined(USE_NEON)
  RunConvolveBenchmark(SincResampler::Convolve_NEON, false,
                       "optimized_unaligned");
#endif
}

// Alternates SetRatio() between two ratios, as drift correction in
// AudioShifter and playback rate changes do.
static void RunSetRatioBenchmark(double ratio_a,
                                 double ratio_b,
                                 const std::string& trace_name) {
  static constexpr int kSetRatioIterations = 20000;
  SincResampler resampler(ratio_a, SincResampler::kDefaultRequestSize,
                          base::DoNothing());
  base::TimeTicks start = base::TimeTicks::Now();
  for (int i = 0; i < kSetRatioIterations; ++i) {
    resampler.SetRatio(i % 2 ? ratio_a : ratio_b);
  }
  double total_time_seconds = (base::TimeTicks::Now() - start).InSecondsF();

  perf_test::PerfResultReporter reporter("sinc_resampler_set_ratio",
                                         trace_name);
  reporter.RegisterImportantMetric("_set_ratio", "runs/s");
  reporter.AddResult("_set_ratio", kSetRatioIterations / total_time_seconds);
}

// Both ratios are <= 1, so the kernel does not change.
TEST(SincResamplerPerfTest, SetRatio_same_kernel) {
  RunSetRatioBenchmark(0.99, 1.0, "same_kernel");
}

// The ratios straddle 1, so the kernel changes on every call.
TEST(SincResamplerPerfTest, SetRatio_kernel_changes) {
  RunSetRatioBenchmark(0.99, 1.01, "kernel_changes");
}

namespace {

// Resamples 60 s of 48 kHz audio to 44.1 kHz through Resample(), the path
// every sample-rate conversion takes. `request_frames` selects the kernel:
// kDefaultRequestSize uses the 64-tap kernel, small requests the 32-tap one.
void RunResampleBenchmark(int request_frames, const std::string& trace_name) {
  constexpr double kRatio = 48000.0 / 44100.0;
  constexpr int kOutputFrames = 441;  // 10 ms at 44.1 kHz.
  constexpr int kIterations = 6000;   // 60 s of output.
  SincResampler resampler(
      kRatio, request_frames,
      base::BindRepeating([](base::span<float> destination) {
        float phase = 0;
        for (float& sample : destination) {
          sample = std::sin(phase);
          phase += 0.0627f;
        }
      }));
  std::vector<float> output(kOutputFrames);
  base::TimeTicks start = base::TimeTicks::Now();
  for (int i = 0; i < kIterations; ++i) {
    resampler.Resample(output);
  }
  double total_time_ms = (base::TimeTicks::Now() - start).InMillisecondsF();

  perf_test::PerfResultReporter reporter("sinc_resampler_resample", trace_name);
  reporter.RegisterImportantMetric("_per_minute_mono", "ms");
  reporter.AddResult("_per_minute_mono", total_time_ms);
}

}  // namespace

TEST(SincResamplerPerfTest, Resample_48k_to_44k_kernel64) {
  RunResampleBenchmark(SincResampler::kDefaultRequestSize, "kernel64");
}

TEST(SincResamplerPerfTest, Resample_48k_to_44k_kernel32) {
  RunResampleBenchmark(64, "kernel32");
}

} // namespace media
