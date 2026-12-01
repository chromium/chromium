// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_SAMPLING_HEAP_PROFILER_SAMPLING_HEAP_CHURN_PROFILER_H_
#define BASE_SAMPLING_HEAP_PROFILER_SAMPLING_HEAP_CHURN_PROFILER_H_

#include <vector>

#include "base/base_export.h"
#include "base/rand_util.h"
#include "base/sampling_heap_profiler/sampling_heap_profiler.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace base {

// The class implements sampling profiling of alloc-free memory churn.
// It is called directly by SamplingHeapProfiler when a sampled allocation
// is freed, and records a subsampled stream of alloc-free stack traces.
class BASE_EXPORT SamplingHeapChurnProfiler {
 public:
  static constexpr double kDefaultSubsamplingChance = 0.005;

  SamplingHeapChurnProfiler(const SamplingHeapChurnProfiler&) = delete;
  SamplingHeapChurnProfiler& operator=(const SamplingHeapChurnProfiler&) =
      delete;

  // Starts collecting churn samples for the given profiling session. Churn
  // collection for `session` stops automatically, and its pending samples are
  // discarded, when SamplingHeapProfiler::Stop(session) is called.
  void Start(const SamplingHeapProfiler::Session& session,
             double subsampling_chance = kDefaultSubsamplingChance);

  // Returns churn samples accumulated since `session` started or since the
  // previous call to TakeSamples() for `session`.
  std::vector<SamplingHeapProfiler::Sample> TakeSamples(
      const SamplingHeapProfiler::Session& session);

  // Called by SamplingHeapProfiler when a live sample is removed. Records
  // `sample` in each session with probability equal to that session's
  // subsampling chance. A single random roll is shared by all sessions, so
  // sessions with equal chances record identical samples, and sessions with a
  // lower chance record a subset of the samples recorded by sessions with a
  // higher chance.
  void RecordAllocFreeSubsampled(const SamplingHeapProfiler::Sample& sample);

 private:
  struct SessionInfo {
    double subsampling_chance = kDefaultSubsamplingChance;
    std::vector<SamplingHeapProfiler::Sample> samples;
  };

  SamplingHeapChurnProfiler();
  ~SamplingHeapChurnProfiler();

  // Called by SamplingHeapProfiler::Stop(). Stops collecting churn samples for
  // `session` if Start() was called for it.
  void OnSessionStopped(const SamplingHeapProfiler::Session& session);

  friend class SamplingHeapProfiler;
  friend struct std::default_delete<SamplingHeapChurnProfiler>;

  // Mutex to guard access to |sessions_| and |generator_|.
  Lock mutex_;
  absl::flat_hash_map<SamplingHeapProfiler::SessionId, SessionInfo> sessions_
      GUARDED_BY(mutex_);
  InsecureRandomGenerator generator_ GUARDED_BY(mutex_);
};

}  // namespace base

#endif  // BASE_SAMPLING_HEAP_PROFILER_SAMPLING_HEAP_CHURN_PROFILER_H_
