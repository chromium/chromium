// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tracing/ios_tracing_controller.h"

#import <UIKit/UIKit.h>

#import "base/command_line.h"
#import "base/feature_list.h"
#import "base/files/file_path.h"
#import "base/functional/callback_helpers.h"
#import "base/logging.h"
#import "base/metrics/histogram_functions.h"
#import "base/no_destructor.h"
#import "base/path_service.h"
#import "base/task/sequenced_task_runner.h"
#import "base/threading/thread.h"
#import "base/trace_event/named_trigger.h"
#import "base/trace_event/trace_config.h"
#import "base/trace_event/trace_event.h"
#import "base/tracing/perfetto_platform.h"
#import "components/tracing/common/background_tracing_metrics_provider.h"
#import "components/tracing/common/background_tracing_utils.h"
#import "ios/chrome/browser/metrics/model/ios_chrome_metrics_service_accessor.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/paths/paths.h"
#import "ios/chrome/browser/shared/model/profile/incognito_session_tracker.h"
#import "services/tracing/public/cpp/perfetto/common_data_sources.h"
#import "services/tracing/public/cpp/perfetto/custom_event_recorder.h"
#import "services/tracing/public/cpp/perfetto/perfetto_config.h"
#import "services/tracing/public/cpp/perfetto/track_name_recorder.h"
#import "services/tracing/public/cpp/stack_sampling/tracing_sampler_profiler.h"
#import "services/tracing/public/cpp/startup_tracing_controller.h"
#import "services/tracing/public/cpp/trace_startup_config.h"
#import "third_party/metrics_proto/system_profile.pb.h"
#import "third_party/perfetto/include/perfetto/tracing/core/trace_config.h"
#import "third_party/perfetto/include/perfetto/tracing/tracing.h"

namespace {

constexpr char kFinalizationDisallowedReasonHistogram[] =
    "Tracing.Background.FinalizationDisallowedReason";

IOSTracingController* g_instance = nullptr;

}  // namespace

// static
IOSTracingController& IOSTracingController::GetInstance() {
  CHECK(g_instance);
  return *g_instance;
}

// static
bool IOSTracingController::HasInstance() {
  return g_instance != nullptr;
}

// static
void IOSTracingController::CreateInstance() {
  tracing::TraceStartupConfig::InitializeFromCommandLine(
      *base::CommandLine::ForCurrentProcess());
  static base::NoDestructor<IOSTracingController> instance;
  instance->Initialize();
}

IOSTracingController::IOSTracingController(
    scoped_refptr<base::SequencedTaskRunner> task_runner) {
  CHECK_EQ(g_instance, nullptr);
  g_instance = this;

  if (!task_runner) {
    // Use a dedicated thread so Perfetto can run during PreCreateThreads()
    // before the ThreadPool is started (including synchronous startup session
    // starts), matching PerfettoTracedProcess on Desktop and Android.
    // MessagePumpType::DEFAULT suffices because iOS only uses the in-process
    // backend and never watches file descriptors.
    trace_thread_ = std::make_unique<base::Thread>("PerfettoTrace");
    CHECK(trace_thread_->StartWithOptions(
        base::Thread::Options(base::MessagePumpType::DEFAULT, 0)));
    task_runner = trace_thread_->task_runner();
  }

  base::tracing::PerfettoPlatform::MaybeCreateInstance(std::move(task_runner));

  // Pass nullptr for `io_task_runner` because iOS uses in-process tracing only
  // (no multi-process Mojo coordination required).
  startup_tracing_controller_ =
      std::make_unique<tracing::StartupTracingController>(
          /*io_task_runner=*/nullptr);
}

IOSTracingController::~IOSTracingController() {
  Shutdown();
  g_instance = nullptr;
}

void IOSTracingController::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  incognito_tracker_subscription_ = {};
  DisableScenarios();
  tracing_sampler_profiler_.reset();
}

void IOSTracingController::Initialize() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  CHECK(!perfetto::Tracing::IsInitialized());
  perfetto::TracingInitArgs init_args;
  init_args.backends = perfetto::BackendType::kInProcessBackend;
  // Use a reasonable buffer size for tracing (e.g. 10MB).
  init_args.shmem_size_hint_kb = 10 * 1024;
  init_args.shmem_batch_commits_duration_ms = 1000;
  init_args.shmem_direct_patching_enabled = true;
  init_args.disallow_merging_with_system_tracks = true;

  init_args.platform = &base::tracing::PerfettoPlatform::Get();

  perfetto::Tracing::Initialize(init_args);
  tracing::RegisterCommonPerfettoDataSources(/*enable_consumer=*/true);
  tracing::TrackNameRecorder::GetInstance()->StartRecording();
  AddMetadataGeneratorFunction();
  tracing_sampler_profiler_ =
      tracing::TracingSamplerProfiler::CreateOnMainThread();

  // Start the shared startup tracing controller. It will check if
  // TraceStartupConfig is enabled via command line internally.
  startup_tracing_controller_->StartIfNeeded();
}

void IOSTracingController::InitializeFieldTracingAndEmitStartupTrigger() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(base::FeatureList::GetInstance());
  tracing::SetupFieldTracingFromFieldTrial();
  // Skip emitting the startup trigger on background cold starts (e.g.,
  // Background App Refresh or silent push) so background execution does not
  // block in StartBlocking(), upload UI-less wakes under the startup scenario,
  // or leave a foreground-only scenario wedged active.
  if (UIApplication.sharedApplication.applicationState ==
      UIApplicationStateBackground) {
    return;
  }
  base::trace_event::EmitNamedTrigger(
      base::trace_event::kStartupTracingTriggerName);
}

void IOSTracingController::StartObservingIncognitoSession() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (incognito_tracker_subscription_) {
    return;
  }
  if (GetApplicationContext() &&
      GetApplicationContext()->GetIncognitoSessionTracker()) {
    IncognitoSessionTracker* tracker =
        GetApplicationContext()->GetIncognitoSessionTracker();
    if (tracker->HasIncognitoSessionTabs()) {
      OnIncognitoSessionStateChanged(/*has_incognito_tabs=*/true);
    }
    incognito_tracker_subscription_ =
        tracker->RegisterCallback(base::BindRepeating(
            &IOSTracingController::OnIncognitoSessionStateChanged,
            weak_ptr_factory_.GetWeakPtr()));
  }
}

perfetto::TraceConfig IOSTracingController::CreateDeveloperTraceConfig(
    std::string_view category_filter_string) {
  base::trace_event::TraceConfig trace_config(
      category_filter_string, base::trace_event::RECORD_CONTINUOUSLY);
  trace_config.SetTraceBufferSizeInBytes(base::ByteSize(50 * 1024 * 1024));

  perfetto::TraceConfig perfetto_config = tracing::GetDefaultPerfettoConfig(
      trace_config, /*privacy_filtering_enabled=*/false,
      /*convert_to_legacy_json=*/false, /*json_agent_label_filter=*/"");
  perfetto_config.set_flush_period_ms(30000);
  for (auto& buffer : *perfetto_config.mutable_buffers()) {
    buffer.set_fill_policy(perfetto::TraceConfig::BufferConfig::RING_BUFFER);
  }
  return perfetto_config;
}

base::FilePath IOSTracingController::StopStartupTracingForTesting() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  tracing::StartupTracingController::EmergencyStop();
  CHECK(startup_tracing_controller_);
  return startup_tracing_controller_->GetOutputPath();
}

void IOSTracingController::SetLatestIncognitoLaunchedForTesting(  // IN-TEST
    base::TimeTicks timestamp) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  latest_incognito_launched_ = timestamp;
}

bool IOSTracingController::GetBackgroundStartupTracingEnabled() const {
  return false;
}

bool IOSTracingController::ShouldSaveUnuploadedTrace() {
  return true;
}

std::string IOSTracingController::RecordSerializedSystemProfileMetrics() {
  std::string serialized_system_profile;
  auto recorder = tracing::BackgroundTracingMetricsProvider::
      GetSystemProfileMetricsRecorder();
  if (recorder) {
    metrics::SystemProfileProto system_profile_proto;
    recorder.Run(system_profile_proto);
    system_profile_proto.SerializeToString(&serialized_system_profile);
  }
  return serialized_system_profile;
}

std::optional<base::FilePath> IOSTracingController::GetLocalTracesDirectory() {
  base::FilePath user_data_dir;
  if (base::PathService::Get(ios::DIR_USER_DATA, &user_data_dir)) {
    return user_data_dir.Append(FILE_PATH_LITERAL("Local Traces"));
  }
  return std::nullopt;
}

void IOSTracingController::OnIncognitoSessionStateChanged(
    bool has_incognito_tabs) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (has_incognito_tabs) {
    latest_incognito_launched_ = base::TimeTicks::Now();
  }
}

bool IOSTracingController::IsRecordingAllowed(
    bool is_local_scenario,
    base::TimeTicks scenario_start_time) {
  bool incognito_active = false;
  // Wait until StartObservingIncognitoSession() runs in PreMainMessageLoopRun()
  // before querying IncognitoSessionTracker; calling it earlier would lazily
  // construct ProfileManagerIOSImpl, and no profiles or incognito tabs exist
  // before that point.
  if (incognito_tracker_subscription_ && GetApplicationContext() &&
      GetApplicationContext()->GetIncognitoSessionTracker()) {
    incognito_active = GetApplicationContext()
                           ->GetIncognitoSessionTracker()
                           ->HasIncognitoSessionTabs();
  }

  if (incognito_active || scenario_start_time <= latest_incognito_launched_) {
    base::UmaHistogramEnumeration(
        kFinalizationDisallowedReasonHistogram,
        FinalizationDisallowedReason::kIncognitoLaunched);
    return false;
  }

  if (!is_local_scenario) {
    if (!GetApplicationContext() || !GetApplicationContext()->GetLocalState() ||
        !IOSChromeMetricsServiceAccessor::IsMetricsAndCrashReportingEnabled()) {
      base::UmaHistogramEnumeration(
          kFinalizationDisallowedReasonHistogram,
          FinalizationDisallowedReason::kMetricsReportingDisabled);
      return false;
    }
  }

  return true;
}

void IOSTracingController::MaybeConstructPendingAgents() {}
