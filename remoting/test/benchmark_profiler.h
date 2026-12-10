// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Profiling utilities for standalone Chrome Remote Desktop benchmark binaries.
// Provides process-wide Perfetto SDK / Linux `perf record --control` lifecycle
// management, per-run RAII trace capture windows, and trace filename
// construction. Unrelated benchmark runners or codec helpers belong elsewhere.

#ifndef REMOTING_TEST_BENCHMARK_PROFILER_H_
#define REMOTING_TEST_BENCHMARK_PROFILER_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "remoting/base/perfetto_trace_producer.h"

#if BUILDFLAG(IS_POSIX)
#include <signal.h>

#include <optional>
#endif

namespace remoting::test {

inline constexpr char kDefaultBenchmarkTraceCategories[] =
    "remoting,remoting.*,remoting.debug,webrtc,webrtc_stats,base,toplevel,"
    "scheduler.flow,wakeup.flow";

// Process-wide environment that initializes in-process Perfetto TrackEvent
// recording via `remoting::InitPerfettoTracing()` and manages an optional Linux
// `perf record --control fd:<ctl_fd>[,<ack_fd>]` channel.
//
// On POSIX, when `perf_ctl_fd >= 0`, construction temporarily installs
// `SIG_IGN` for `SIGPIPE` so writes to a closed control pipe fail with `EPIPE`
// instead of terminating the process, and the destructor restores the previous
// disposition.
class BenchmarkProfilerEnvironment {
 public:
  explicit BenchmarkProfilerEnvironment(
      int perf_ctl_fd = -1,
      int perf_ctl_ack_fd = -1,
      std::string_view process_name = "CRD Benchmark");
  BenchmarkProfilerEnvironment(const BenchmarkProfilerEnvironment&) = delete;
  BenchmarkProfilerEnvironment& operator=(const BenchmarkProfilerEnvironment&) =
      delete;
  ~BenchmarkProfilerEnvironment();

  // Enables Linux `perf` sampling via the control fd, waiting for an ack if
  // `perf_ctl_ack_fd_` is configured. No-op if already enabled or if
  // `perf_ctl_fd_ < 0`.
  void EnablePerfSampling();

  // Disables Linux `perf` sampling via the control fd, waiting for an ack if
  // `perf_ctl_ack_fd_` is configured. No-op if not currently enabled or if
  // `perf_ctl_fd_ < 0`.
  void DisablePerfSampling();

  PerfettoTraceProducer& trace_producer() { return trace_producer_; }

 private:
  PerfettoTraceProducer trace_producer_;
  // Non-owning file descriptors for `perf record --control`; `-1` indicates
  // unset/disabled. Both must remain valid for the lifetime of this
  // environment, and `perf_ctl_ack_fd_` is only read when `perf_ctl_fd_ >= 0`.
  int perf_ctl_fd_ = -1;
  int perf_ctl_ack_fd_ = -1;
  bool perf_enabled_ = false;
#if BUILDFLAG(IS_POSIX)
  std::optional<struct sigaction> previous_sigpipe_action_;
#endif
};

// Records an isolated Perfetto `.pftrace` file via `PerfettoTraceProducer` and
// toggles Linux `perf` sampling strictly across a single timed benchmark
// window.
class ScopedBenchmarkTraceSession {
 public:
  // Starts a Perfetto trace (when `trace_output_path` is non-empty) and
  // enables Linux `perf` sampling on `profiler_env`. `profiler_env` may be
  // nullptr, in which case this session is a no-op; if non-null, it is
  // retained and must outlive this `ScopedBenchmarkTraceSession`.
  ScopedBenchmarkTraceSession(
      BenchmarkProfilerEnvironment* profiler_env,
      const base::FilePath& trace_output_path,
      std::string_view categories = kDefaultBenchmarkTraceCategories);
  ScopedBenchmarkTraceSession(const ScopedBenchmarkTraceSession&) = delete;
  ScopedBenchmarkTraceSession& operator=(const ScopedBenchmarkTraceSession&) =
      delete;
  ~ScopedBenchmarkTraceSession();

  // Stops sampling/tracing, flushes all worker threads, and writes the
  // `.pftrace` file to `trace_output_path()`. Returns the number of bytes
  // written (or 0 if tracing was not requested or writing failed). Safe to call
  // explicitly before the destructor.
  size_t StopAndSave();

  const base::FilePath& trace_output_path() const { return trace_output_path_; }

 private:
  void OnTraceDataCollected(std::vector<uint8_t> trace_bytes);

  raw_ptr<BenchmarkProfilerEnvironment> profiler_env_ = nullptr;
  base::FilePath trace_output_path_;
  std::unique_ptr<PerfettoTraceProducer::Session> session_;
  std::vector<uint8_t> collected_bytes_;
  base::OnceClosure flush_quit_closure_;
  bool flush_completed_ = false;
  bool stopped_ = false;
};

// Builds `<trace_dir>/<scenario>_<width>x<height>_<run_name>.pftrace` with
// filesystem-unsafe characters sanitized to '_'. Returns an empty path if
// `trace_dir` is empty.
base::FilePath BuildBenchmarkTraceFilePath(const base::FilePath& trace_dir,
                                           std::string_view scenario,
                                           int width,
                                           int height,
                                           std::string_view run_name);

}  // namespace remoting::test

#endif  // REMOTING_TEST_BENCHMARK_PROFILER_H_
