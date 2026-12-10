// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/benchmark_profiler.h"

#include <array>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/task_environment.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "remoting/base/perfetto_tracing.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/perfetto/protos/perfetto/trace/interned_data/interned_data.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/track_event.pbzero.h"

#if BUILDFLAG(IS_POSIX)
#include <signal.h>
#include <unistd.h>

#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/posix/eintr_wrapper.h"
#endif

namespace remoting::test {

namespace {

using ::testing::Contains;
using ::testing::Not;

std::set<std::string> ParseTraceEventNames(
    const std::vector<uint8_t>& trace_bytes) {
  std::set<std::string> event_names;
  perfetto::protos::pbzero::Trace::Decoder trace(trace_bytes.data(),
                                                 trace_bytes.size());
  for (auto packet_it = trace.packet(); packet_it; ++packet_it) {
    perfetto::protos::pbzero::TracePacket::Decoder packet(*packet_it);

    if (packet.has_interned_data()) {
      perfetto::protos::pbzero::InternedData::Decoder interned(
          packet.interned_data());
      for (auto name_it = interned.event_names(); name_it; ++name_it) {
        perfetto::protos::pbzero::EventName::Decoder event_name(*name_it);
        if (event_name.has_name()) {
          event_names.insert(event_name.name().ToStdString());
        }
      }
    }

    if (packet.has_track_event()) {
      perfetto::protos::pbzero::TrackEvent::Decoder event(packet.track_event());
      if (event.has_name()) {
        event_names.insert(event.name().ToStdString());
      }
    }
  }
  return event_names;
}

class BenchmarkProfilerTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  void TearDown() override { ResetPerfettoTracingForTesting(); }

  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir temp_dir_;
};

#if BUILDFLAG(IS_POSIX)
void NoopSigpipeHandler(int) {}

std::string ReadAvailableFromPipe(int fd) {
  std::array<char, 64> buf{};
  ssize_t bytes_read = HANDLE_EINTR(read(fd, buf.data(), buf.size()));
  if (bytes_read <= 0) {
    return {};
  }
  return std::string(buf.data(), static_cast<size_t>(bytes_read));
}
#endif

TEST(BuildBenchmarkTraceFilePathTest, EmptyDirReturnsEmptyPath) {
  EXPECT_TRUE(
      BuildBenchmarkTraceFilePath(base::FilePath(), "scroll", 1920, 1080, "vp9")
          .empty());
}

TEST(BuildBenchmarkTraceFilePathTest, SanitizesUnsafeCharactersAndEmptyTokens) {
  const base::FilePath trace_dir = base::FilePath::FromUTF8Unsafe("traces");

  const base::FilePath normal = BuildBenchmarkTraceFilePath(
      trace_dir, "scroll_vertical", 1920, 1080, "av1-s11.i420");
  EXPECT_EQ(normal.DirName(), trace_dir);
  EXPECT_EQ(normal.BaseName().AsUTF8Unsafe(),
            "scroll_vertical_1920x1080_av1-s11.i420.pftrace");

  const base::FilePath sanitized = BuildBenchmarkTraceFilePath(
      trace_dir, "a/b\\c: d*e", 2560, 1440, "vp9? s9");
  EXPECT_EQ(sanitized.DirName(), trace_dir);
  EXPECT_EQ(sanitized.BaseName().AsUTF8Unsafe(),
            "a_b_c__d_e_2560x1440_vp9__s9.pftrace");

  const base::FilePath fallback =
      BuildBenchmarkTraceFilePath(trace_dir, "", 1280, 720, "");
  EXPECT_EQ(fallback.BaseName().AsUTF8Unsafe(), "run_1280x720_run.pftrace");
}

TEST_F(BenchmarkProfilerTest,
       ScopedSessionWritesTraceIsIdempotentAndAllowsSequentialRuns) {
  BenchmarkProfilerEnvironment env;

  const base::FilePath first_trace =
      temp_dir_.GetPath().AppendASCII("nested").AppendASCII("first.pftrace");
  {
    ScopedBenchmarkTraceSession session(&env, first_trace,
                                        kRemotingTraceCategory);
    EXPECT_TRUE(env.trace_producer().IsTracing());
    {
      TRACE_EVENT(kRemotingTraceCategory, "FirstBenchmarkEvent");
    }

    const size_t bytes_written = session.StopAndSave();
    EXPECT_GT(bytes_written, 0u);
    EXPECT_FALSE(env.trace_producer().IsTracing());
    // Calling StopAndSave() again must be a no-op.
    EXPECT_EQ(session.StopAndSave(), 0u);

    std::optional<std::vector<uint8_t>> file_bytes =
        base::ReadFileToBytes(first_trace);
    ASSERT_TRUE(file_bytes.has_value());
    EXPECT_EQ(file_bytes->size(), bytes_written);
    EXPECT_THAT(ParseTraceEventNames(*file_bytes),
                Contains("FirstBenchmarkEvent"));
  }

  // A second sequential session should isolate its events cleanly and save via
  // the destructor without an explicit StopAndSave() call.
  const base::FilePath second_trace =
      temp_dir_.GetPath().AppendASCII("second.pftrace");
  {
    ScopedBenchmarkTraceSession session(&env, second_trace,
                                        kRemotingTraceCategory);
    EXPECT_TRUE(env.trace_producer().IsTracing());
    TRACE_EVENT(kRemotingTraceCategory, "SecondBenchmarkEvent");
  }
  EXPECT_FALSE(env.trace_producer().IsTracing());

  std::optional<std::vector<uint8_t>> second_bytes =
      base::ReadFileToBytes(second_trace);
  ASSERT_TRUE(second_bytes.has_value());
  EXPECT_FALSE(second_bytes->empty());
  const std::set<std::string> second_events =
      ParseTraceEventNames(*second_bytes);
  EXPECT_THAT(second_events, Contains("SecondBenchmarkEvent"));
  EXPECT_THAT(second_events, Not(Contains("FirstBenchmarkEvent")));
}

TEST_F(BenchmarkProfilerTest,
       ScopedSessionHandlesNullEnvEmptyPathAndInvalidCategories) {
  const base::FilePath trace_path =
      temp_dir_.GetPath().AppendASCII("unused.pftrace");

  {
    ScopedBenchmarkTraceSession null_env_session(nullptr, trace_path);
    EXPECT_EQ(null_env_session.StopAndSave(), 0u);
  }
  EXPECT_FALSE(base::PathExists(trace_path));

  BenchmarkProfilerEnvironment env;
  {
    ScopedBenchmarkTraceSession empty_path_session(&env, base::FilePath());
    EXPECT_FALSE(env.trace_producer().IsTracing());
    EXPECT_EQ(empty_path_session.StopAndSave(), 0u);
  }

  {
    ScopedBenchmarkTraceSession invalid_cats_session(&env, trace_path,
                                                     "-remoting");
    EXPECT_FALSE(env.trace_producer().IsTracing());
    EXPECT_EQ(invalid_cats_session.StopAndSave(), 0u);
  }
  EXPECT_FALSE(base::PathExists(trace_path));
}

TEST_F(BenchmarkProfilerTest,
       ScopedSessionReturnsZeroWhenDirectoryCreationOrWriteFails) {
  BenchmarkProfilerEnvironment env;

  const base::FilePath existing_dir =
      temp_dir_.GetPath().AppendASCII("existing_dir");
  ASSERT_TRUE(base::CreateDirectory(existing_dir));

  const base::FilePath blocking_file =
      temp_dir_.GetPath().AppendASCII("blocking_file");
  ASSERT_TRUE(base::WriteFile(blocking_file, "not a directory"));
  const base::FilePath unwritable_child =
      blocking_file.AppendASCII("trace.pftrace");

  struct FailureCase {
    const char* name;
    base::FilePath output_path;
    bool expect_tracing_started;
  };
  const std::array<FailureCase, 2> cases = {{
      {"write_to_directory", existing_dir, /*expect_tracing_started=*/true},
      {"parent_is_regular_file", unwritable_child,
       /*expect_tracing_started=*/false},
  }};

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    ScopedBenchmarkTraceSession session(&env, test_case.output_path,
                                        kRemotingTraceCategory);
    EXPECT_EQ(env.trace_producer().IsTracing(),
              test_case.expect_tracing_started);
    if (test_case.expect_tracing_started) {
      TRACE_EVENT(kRemotingTraceCategory, "UnwritableTraceEvent");
    }
    EXPECT_EQ(session.StopAndSave(), 0u);
    EXPECT_FALSE(env.trace_producer().IsTracing());
  }
}

#if BUILDFLAG(IS_POSIX)
TEST_F(BenchmarkProfilerTest, PerfControlPipeHandshakeEnablesAndDisables) {
  std::array<int, 2> ctl_fds{};
  std::array<int, 2> ack_fds{};
  ASSERT_EQ(pipe(ctl_fds.data()), 0);
  ASSERT_EQ(pipe(ack_fds.data()), 0);

  base::ScopedFD ctl_read(ctl_fds[0]);
  base::ScopedFD ctl_write(ctl_fds[1]);
  base::ScopedFD ack_read(ack_fds[0]);
  base::ScopedFD ack_write(ack_fds[1]);
  ASSERT_TRUE(base::SetNonBlocking(ctl_read.get()));
  ASSERT_TRUE(base::SetNonBlocking(ack_read.get()));

  {
    BenchmarkProfilerEnvironment env(ctl_write.get(), ack_read.get());

    {
      // Pre-seed one ack before enabling perf sampling via
      // ScopedBenchmarkTraceSession.
      ASSERT_TRUE(base::WriteFileDescriptor(ack_write.get(), "ack\n"));
      ScopedBenchmarkTraceSession session(&env, base::FilePath());
      EXPECT_EQ(ReadAvailableFromPipe(ctl_read.get()), "enable\n");
      EXPECT_EQ(ReadAvailableFromPipe(ack_read.get()), "");

      // Redundant EnablePerfSampling() must be a no-op (no additional write).
      env.EnablePerfSampling();
      EXPECT_EQ(ReadAvailableFromPipe(ctl_read.get()), "");

      // Pre-seed ack for disable during StopAndSave().
      ASSERT_TRUE(base::WriteFileDescriptor(ack_write.get(), "ack\n"));
      EXPECT_EQ(session.StopAndSave(), 0u);
      EXPECT_EQ(ReadAvailableFromPipe(ctl_read.get()), "disable\n");
      EXPECT_EQ(ReadAvailableFromPipe(ack_read.get()), "");

      // Redundant DisablePerfSampling() must be a no-op.
      env.DisablePerfSampling();
      EXPECT_EQ(ReadAvailableFromPipe(ctl_read.get()), "");

      // Re-enable perf sampling while `session` is still alive and verify both
      // a redundant `StopAndSave()` and `~ScopedBenchmarkTraceSession()` leave
      // the new sampling window undisturbed.
      ASSERT_TRUE(base::WriteFileDescriptor(ack_write.get(), "ack\n"));
      env.EnablePerfSampling();
      EXPECT_EQ(ReadAvailableFromPipe(ctl_read.get()), "enable\n");
      EXPECT_EQ(ReadAvailableFromPipe(ack_read.get()), "");

      EXPECT_EQ(session.StopAndSave(), 0u);
      EXPECT_EQ(ReadAvailableFromPipe(ctl_read.get()), "");
    }
    EXPECT_EQ(ReadAvailableFromPipe(ctl_read.get()), "");

    // Pre-seed ack so `~BenchmarkProfilerEnvironment()` disables perf sampling
    // cleanly on teardown.
    ASSERT_TRUE(base::WriteFileDescriptor(ack_write.get(), "ack\n"));
  }
  EXPECT_EQ(ReadAvailableFromPipe(ctl_read.get()), "disable\n");
  EXPECT_EQ(ReadAvailableFromPipe(ack_read.get()), "");
}

TEST_F(BenchmarkProfilerTest,
       PerfControlClosedPipeDoesNotCrashAndRestoresSigpipe) {
  struct sigaction original_action = {};
  ASSERT_EQ(sigaction(SIGPIPE, nullptr, &original_action), 0);
  base::ScopedClosureRunner restore_original(base::BindOnce(
      [](struct sigaction action) { sigaction(SIGPIPE, &action, nullptr); },
      original_action));

  // Install a sentinel handler + flag so restoration is distinguishable from a
  // hardcoded SIG_DFL reset regardless of the test runner's initial state.
  struct sigaction sentinel_action = {};
  sentinel_action.sa_handler = &NoopSigpipeHandler;
  sentinel_action.sa_flags = SA_RESTART;
  sigemptyset(&sentinel_action.sa_mask);
  ASSERT_EQ(sigaction(SIGPIPE, &sentinel_action, nullptr), 0);

  // Without a perf control fd, SIGPIPE disposition must remain untouched.
  {
    BenchmarkProfilerEnvironment no_perf_env;
    struct sigaction unchanged_action = {};
    ASSERT_EQ(sigaction(SIGPIPE, nullptr, &unchanged_action), 0);
    EXPECT_EQ(unchanged_action.sa_handler, &NoopSigpipeHandler);
    EXPECT_NE(unchanged_action.sa_flags & SA_RESTART, 0);
  }

  std::array<int, 2> ctl_fds{};
  ASSERT_EQ(pipe(ctl_fds.data()), 0);
  base::ScopedFD ctl_read(ctl_fds[0]);
  base::ScopedFD ctl_write(ctl_fds[1]);

  // Close the read end so writes fail with EPIPE / SIGPIPE.
  ctl_read.reset();

  {
    BenchmarkProfilerEnvironment env(ctl_write.get(), /*perf_ctl_ack_fd=*/-1);
    struct sigaction during_action = {};
    ASSERT_EQ(sigaction(SIGPIPE, nullptr, &during_action), 0);
    EXPECT_EQ(during_action.sa_handler, SIG_IGN);

    env.EnablePerfSampling();
    env.DisablePerfSampling();
  }

  struct sigaction after_action = {};
  ASSERT_EQ(sigaction(SIGPIPE, nullptr, &after_action), 0);
  EXPECT_EQ(after_action.sa_handler, &NoopSigpipeHandler);
  EXPECT_NE(after_action.sa_flags & SA_RESTART, 0);
}
#endif  // BUILDFLAG(IS_POSIX)

}  // namespace

}  // namespace remoting::test
