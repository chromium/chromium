// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tracing/test_utils.h"

#import <utility>

#import "base/memory/ptr_util.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/threading/thread.h"
#import "base/tracing/perfetto_platform.h"
#import "services/tracing/public/cpp/perfetto/custom_event_recorder.h"
#import "services/tracing/public/cpp/perfetto/track_name_recorder.h"
#import "services/tracing/public/cpp/startup_tracing_controller.h"
#import "third_party/perfetto/include/perfetto/tracing/tracing.h"

namespace {

scoped_refptr<base::SequencedTaskRunner> ResolveTestTaskRunner(
    scoped_refptr<base::SequencedTaskRunner> task_runner) {
  return task_runner
             ? std::move(task_runner)
             : base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()});
}

}  // namespace

// static
std::unique_ptr<IOSTracingControllerForTesting>
IOSTracingControllerForTesting::CreateWithDedicatedTraceThread() {
  return base::WrapUnique(
      new IOSTracingControllerForTesting(DedicatedTraceThreadTag{}));
}

IOSTracingControllerForTesting::IOSTracingControllerForTesting(
    DedicatedTraceThreadTag)
    : IOSTracingController(/*task_runner=*/nullptr), startup_config_() {
  Init(trace_thread_->task_runner());
}

IOSTracingControllerForTesting::IOSTracingControllerForTesting(
    scoped_refptr<base::SequencedTaskRunner> task_runner)
    : IOSTracingControllerForTesting(
          ResolveTestTaskRunner(std::move(task_runner)),
          ResolvedTaskRunnerTag{}) {}

IOSTracingControllerForTesting::IOSTracingControllerForTesting(
    const base::CommandLine& command_line,
    scoped_refptr<base::SequencedTaskRunner> task_runner)
    : IOSTracingControllerForTesting(
          command_line,
          ResolveTestTaskRunner(std::move(task_runner)),
          ResolvedTaskRunnerTag{}) {}

IOSTracingControllerForTesting::IOSTracingControllerForTesting(
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    ResolvedTaskRunnerTag)
    : IOSTracingController(task_runner), startup_config_() {
  Init(std::move(task_runner));
}

IOSTracingControllerForTesting::IOSTracingControllerForTesting(
    const base::CommandLine& command_line,
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    ResolvedTaskRunnerTag)
    : IOSTracingController(task_runner), startup_config_(command_line) {
  Init(std::move(task_runner));
}

void IOSTracingControllerForTesting::Init(
    scoped_refptr<base::SequencedTaskRunner> task_runner) {
  base::tracing::PerfettoPlatform::Get().SetupForTesting(
      std::move(task_runner));
  Initialize();
  InitializeTraceReportDatabase(/*open_in_memory=*/true);
}

IOSTracingControllerForTesting::~IOSTracingControllerForTesting() {
  startup_tracing_controller()->ShutdownAndWaitForStopIfNeeded();
  // Shut down before flushing threads and resetting Perfetto below (rather
  // than waiting for ~IOSTracingController()) so active scenarios are disabled,
  // TracingProfileBuilder's DeleteSoon task is flushed, and the profiler stops
  // before ResetForTesting().
  Shutdown();
  // Clear the non-owning raw_ptr before destroying the scenario containers so
  // teardown does not leave `active_scenario_` dangling.
  active_scenario_ = nullptr;
  field_scenarios_.clear();
  preset_scenarios_.clear();
  trace_database_.reset();
  trace_report_to_upload_.reset();
  tracing::TrackNameRecorder::GetInstance()->StopRecording();
  if (trace_thread_) {
    trace_thread_->FlushForTesting();  // IN-TEST
  }
  if (base::ThreadPoolInstance::Get()) {
    base::ThreadPoolInstance::Get()->FlushForTesting();  // IN-TEST
  }
  perfetto::Tracing::ResetForTesting();  // IN-TEST
  tracing::CustomEventRecorder::GetInstance()->DetachFromSequence();
}
