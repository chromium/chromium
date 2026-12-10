// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/benchmark_profiler.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/run_loop.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "build/build_config.h"
#include "remoting/base/perfetto_trace_config.h"
#include "remoting/base/perfetto_trace_producer.h"
#include "remoting/base/perfetto_tracing.h"

#if BUILDFLAG(IS_POSIX)
#include <signal.h>
#include <unistd.h>

#include <array>

#include "base/posix/eintr_wrapper.h"
#endif

namespace remoting::test {

namespace {

std::string SanitizePathToken(std::string_view token) {
  std::string out;
  out.reserve(token.size());
  for (char c : token) {
    if (base::IsAsciiAlphaNumeric(c) || c == '-' || c == '_' || c == '.') {
      out.push_back(c);
    } else {
      out.push_back('_');
    }
  }
  return out.empty() ? "run" : out;
}

void SendPerfControlCommand(int ctl_fd, int ack_fd, std::string_view cmd) {
#if BUILDFLAG(IS_POSIX)
  if (ctl_fd < 0) {
    return;
  }
  if (!base::WriteFileDescriptor(ctl_fd, cmd)) {
    PLOG(WARNING) << "Failed writing '" << cmd << "' to perf control fd "
                  << ctl_fd;
    return;
  }
  if (ack_fd >= 0) {
    std::array<char, 16> ack_buf{};
    ssize_t bytes_read =
        HANDLE_EINTR(read(ack_fd, ack_buf.data(), ack_buf.size()));
    if (bytes_read < 0) {
      PLOG(WARNING) << "Failed reading ack from perf ack fd " << ack_fd;
    } else if (bytes_read == 0) {
      LOG(WARNING) << "Unexpected EOF reading ack from perf ack fd " << ack_fd;
    }
  }
#endif
}

}  // namespace

BenchmarkProfilerEnvironment::BenchmarkProfilerEnvironment(
    int perf_ctl_fd,
    int perf_ctl_ack_fd,
    std::string_view process_name)
    : perf_ctl_fd_(perf_ctl_fd), perf_ctl_ack_fd_(perf_ctl_ack_fd) {
#if BUILDFLAG(IS_POSIX)
  if (perf_ctl_fd_ >= 0) {
    // Ignore SIGPIPE so a closed perf control FIFO/pipe fails the write with
    // EPIPE instead of terminating the benchmark process. Save the previous
    // disposition so the destructor restores process-wide state.
    struct sigaction ignore_action = {};
    ignore_action.sa_handler = SIG_IGN;
    sigemptyset(&ignore_action.sa_mask);
    struct sigaction old_action = {};
    if (sigaction(SIGPIPE, &ignore_action, &old_action) == 0) {
      previous_sigpipe_action_ = old_action;
    } else {
      PLOG(WARNING) << "Failed to install SIGPIPE ignore handler";
    }
  }
#endif
  InitPerfettoTracing(process_name);
}

BenchmarkProfilerEnvironment::~BenchmarkProfilerEnvironment() {
  DisablePerfSampling();
#if BUILDFLAG(IS_POSIX)
  if (previous_sigpipe_action_.has_value()) {
    if (sigaction(SIGPIPE, &*previous_sigpipe_action_, nullptr) != 0) {
      PLOG(WARNING) << "Failed to restore previous SIGPIPE handler";
    }
  }
#endif
}

void BenchmarkProfilerEnvironment::EnablePerfSampling() {
  if (perf_ctl_fd_ < 0 || perf_enabled_) {
    return;
  }
  SendPerfControlCommand(perf_ctl_fd_, perf_ctl_ack_fd_, "enable\n");
  perf_enabled_ = true;
}

void BenchmarkProfilerEnvironment::DisablePerfSampling() {
  if (perf_ctl_fd_ < 0 || !perf_enabled_) {
    return;
  }
  SendPerfControlCommand(perf_ctl_fd_, perf_ctl_ack_fd_, "disable\n");
  perf_enabled_ = false;
}

ScopedBenchmarkTraceSession::ScopedBenchmarkTraceSession(
    BenchmarkProfilerEnvironment* profiler_env,
    const base::FilePath& trace_output_path,
    std::string_view categories)
    : profiler_env_(profiler_env), trace_output_path_(trace_output_path) {
  if (!profiler_env_) {
    stopped_ = true;
    return;
  }

  if (!trace_output_path_.empty()) {
    const base::FilePath parent_dir = trace_output_path_.DirName();
    if (!parent_dir.empty() && !base::CreateDirectory(parent_dir)) {
      LOG(ERROR) << "Failed to create trace directory: " << parent_dir;
    } else {
      PerfettoTraceConfig config;
      config.enabled_categories = base::SplitString(
          categories, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
      config.max_buffer_size_kb = kMaxPerfettoBufferSizeKb;
      config.ring_buffer = false;

      // Safe to use `base::Unretained(this)` because
      // `~ScopedBenchmarkTraceSession` synchronously flushes or cancels
      // `session_` via `StopAndSave()` before returning.
      session_ = profiler_env_->trace_producer().StartTracing(
          config,
          base::BindOnce(&ScopedBenchmarkTraceSession::OnTraceDataCollected,
                         base::Unretained(this)));
      if (!session_) {
        LOG(ERROR) << "Failed to start Perfetto trace session for "
                   << trace_output_path_ << " (categories='" << categories
                   << "').";
      }
    }
  }

  profiler_env_->EnablePerfSampling();
}

ScopedBenchmarkTraceSession::~ScopedBenchmarkTraceSession() {
  StopAndSave();
}

size_t ScopedBenchmarkTraceSession::StopAndSave() {
  if (stopped_) {
    return 0;
  }
  stopped_ = true;

  if (profiler_env_) {
    profiler_env_->DisablePerfSampling();
  }

  if (!session_) {
    return 0;
  }

  base::RunLoop flush_loop(base::RunLoop::Type::kNestableTasksAllowed);
  flush_quit_closure_ = flush_loop.QuitClosure();
  session_->StopAndFlush();
  if (!flush_completed_) {
    flush_loop.Run();
  }
  flush_quit_closure_.Reset();
  if (!flush_completed_) {
    // A `ScopedRunLoopTimeout` (for example under
    // `base::test::TaskEnvironment`) can quit `flush_loop` early while the
    // session is still flushing. Cancel explicitly so the producer drops the
    // `base::Unretained(this)` callback before `this` can be destroyed.
    LOG(WARNING) << "Perfetto trace flush did not complete for "
                 << trace_output_path_ << "; cancelling session.";
    session_->Cancel();
    session_.reset();
    return 0;
  }
  session_.reset();

  if (collected_bytes_.empty()) {
    LOG(WARNING) << "Perfetto session returned 0 bytes for "
                 << trace_output_path_;
    return 0;
  }

  if (!base::WriteFile(trace_output_path_, collected_bytes_)) {
    LOG(ERROR) << "Failed to write Perfetto trace to " << trace_output_path_;
    return 0;
  }
  return collected_bytes_.size();
}

void ScopedBenchmarkTraceSession::OnTraceDataCollected(
    std::vector<uint8_t> trace_bytes) {
  collected_bytes_ = std::move(trace_bytes);
  flush_completed_ = true;
  if (flush_quit_closure_) {
    std::move(flush_quit_closure_).Run();
  }
}

base::FilePath BuildBenchmarkTraceFilePath(const base::FilePath& trace_dir,
                                           std::string_view scenario,
                                           int width,
                                           int height,
                                           std::string_view run_name) {
  if (trace_dir.empty()) {
    return base::FilePath();
  }
  std::string filename = base::StringPrintf(
      "%s_%dx%d_%s.pftrace", SanitizePathToken(scenario).c_str(), width, height,
      SanitizePathToken(run_name).c_str());
  return trace_dir.AppendASCII(filename);
}

}  // namespace remoting::test
