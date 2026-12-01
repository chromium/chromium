// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/sampling_heap_profiler/sampling_heap_churn_profiler.h"

#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/numerics/safe_conversions.h"
#include "base/rand_util.h"

namespace base {

SamplingHeapChurnProfiler::SamplingHeapChurnProfiler() = default;
SamplingHeapChurnProfiler::~SamplingHeapChurnProfiler() = default;

void SamplingHeapChurnProfiler::Start(
    const SamplingHeapProfiler::Session& session,
    double subsampling_chance) {
  // Also rejects NaN.
  CHECK(subsampling_chance > 0.0 && subsampling_chance <= 1.0)
      << subsampling_chance;
  PoissonAllocationSampler::ScopedMuteThreadSamples no_samples_scope;
  AutoLock lock(mutex_);
  auto [it, inserted] = sessions_.emplace(
      session.id, SessionInfo{.subsampling_chance = subsampling_chance});
  CHECK(inserted);
}

void SamplingHeapChurnProfiler::OnSessionStopped(
    const SamplingHeapProfiler::Session& session) {
  PoissonAllocationSampler::ScopedMuteThreadSamples no_samples_scope;
  AutoLock lock(mutex_);
  sessions_.erase(session.id);
}

std::vector<SamplingHeapProfiler::Sample>
SamplingHeapChurnProfiler::TakeSamples(
    const SamplingHeapProfiler::Session& session) {
  PoissonAllocationSampler::ScopedMuteThreadSamples no_samples_scope;
  AutoLock lock(mutex_);
  auto it = sessions_.find(session.id);
  if (it == sessions_.end()) {
    return {};
  }
  return std::exchange(it->second.samples, {});
}

void SamplingHeapChurnProfiler::RecordAllocFreeSubsampled(
    const SamplingHeapProfiler::Sample& sample) {
  PoissonAllocationSampler::ScopedMuteThreadSamples no_samples_scope;
  AutoLock lock(mutex_);
  if (sessions_.empty()) {
    return;
  }
  // Roll once for all sessions. When randomness is suppressed for testing, a
  // roll of 0.0 records the sample in every session with a non-zero chance.
  const double roll = PoissonAllocationSampler::
                              ScopedSuppressRandomnessForTesting::IsSuppressed()
                          ? 0.0
                          : generator_.RandDouble();
  for (auto& [id, info] : sessions_) {
    if (roll >= info.subsampling_chance) {
      continue;
    }
    SamplingHeapProfiler::Sample session_sample = sample;
    // Scale by the inverse subsampling chance to estimate the total churned
    // bytes. Saturate, since this can exceed the range of size_t, e.g. for
    // large samples on 32-bit platforms.
    session_sample.total = saturated_cast<size_t>(
        static_cast<double>(sample.total) / info.subsampling_chance);
    info.samples.push_back(std::move(session_sample));
  }
}

}  // namespace base
