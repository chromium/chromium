// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tracing/ios_tracing_controller.h"

#import "base/apple/foundation_util.h"
#import "base/byte_size.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/functional/callback_helpers.h"
#import "base/metrics/metrics_hashes.h"
#import "base/process/current_process.h"
#import "base/run_loop.h"
#import "base/strings/string_number_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/bind.h"
#import "base/test/run_until.h"
#import "base/test/scoped_command_line.h"
#import "base/test/task_environment.h"
#import "base/test/tracing/test_trace_processor.h"
#import "base/trace_event/named_trigger.h"
#import "base/trace_event/trace_config.h"
#import "base/trace_event/trace_event.h"
#import "base/trace_event/trace_log.h"
#import "base/tracing/perfetto_platform.h"
#import "components/tracing/common/tracing_switches.h"
#import "ios/chrome/browser/tracing/test_utils.h"
#import "services/tracing/public/cpp/background_tracing/trace_report_database.h"
#import "services/tracing/public/cpp/background_tracing/tracing_scenario.h"
#import "services/tracing/public/cpp/perfetto/perfetto_config.h"
#import "services/tracing/public/cpp/perfetto/perfetto_data_source_names.h"
#import "services/tracing/public/cpp/stack_sampling/tracing_sampler_profiler.h"
#import "services/tracing/public/cpp/startup_tracing_controller.h"
#import "services/tracing/public/cpp/trace_startup_config.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/perfetto/protos/perfetto/config/chrome/scenario_config.gen.h"
#import "third_party/perfetto/protos/perfetto/config/data_source_config.gen.h"
#import "third_party/perfetto/protos/perfetto/trace/trace.pbzero.h"
#import "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"
#import "third_party/perfetto/protos/perfetto/trace/track_event/chrome_process_descriptor.pbzero.h"
#import "third_party/perfetto/protos/perfetto/trace/track_event/track_descriptor.pbzero.h"

namespace {

size_t GetDatabaseReportCount(IOSTracingController& instance) {
  size_t result_count = 0;
  base::RunLoop run_loop;
  instance.GetAllTraceReports(base::BindOnce(
      [](base::RunLoop* run_loop, size_t* out_count,
         std::vector<tracing::ClientTraceReport> reports) {
        *out_count = reports.size();
        run_loop->Quit();
      },
      base::Unretained(&run_loop), base::Unretained(&result_count)));
  run_loop.Run();
  return result_count;
}

}  // namespace

class IOSTracingControllerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    tracing_controller_ = std::make_unique<IOSTracingControllerForTesting>();
  }

  void TearDown() override {
    tracing_controller_.reset();
    PlatformTest::TearDown();
  }

  bool IsRecordingAllowed(IOSTracingController& instance,
                          base::TimeTicks scenario_start_time) {
    return instance.IsRecordingAllowed(/*is_local_scenario=*/false,
                                       scenario_start_time);
  }

  tracing::TracingSamplerProfiler* GetTracingSamplerProfiler(
      IOSTracingController& instance) {
    return instance.tracing_sampler_profiler_.get();
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<IOSTracingControllerForTesting> tracing_controller_;
};

// Tests that the manager successfully creates the standard developer
// TraceConfig and does not crash or leave invalid defaults.
TEST_F(IOSTracingControllerTest, CreatesValidDeveloperConfig) {
  perfetto::TraceConfig config =
      IOSTracingController::GetInstance().CreateDeveloperTraceConfig();

  // Validate the buffer size is set to the 50MB default and RING_BUFFER is
  // used.
  ASSERT_GT(config.buffers_size(), 0);
  EXPECT_EQ(config.buffers()[0].size_kb(), 1024u * 50u);
  EXPECT_EQ(config.flush_period_ms(), 30000u);
  for (const auto& buffer : config.buffers()) {
    EXPECT_EQ(buffer.fill_policy(),
              perfetto::TraceConfig::BufferConfig::RING_BUFFER);
  }

  // Validate that the data sources are enabled.
  bool found_track_event = false;
  bool found_sampler_profiler = false;
  bool found_system_metrics = false;
  bool found_metadata = false;
  bool found_histogram = false;

  for (const auto& ds : config.data_sources()) {
    const std::string& name = ds.config().name();
    if (name == "track_event") {
      found_track_event = true;
    } else if (name == tracing::kSamplerProfilerSourceName) {
      found_sampler_profiler = true;
      EXPECT_FALSE(ds.config().chrome_config().privacy_filtering_enabled());
    } else if (name == tracing::kSystemMetricsSourceName) {
      found_system_metrics = true;
    } else if (name == tracing::kMetaData2SourceName) {
      found_metadata = true;
    } else if (name == tracing::kHistogramSampleSourceName) {
      found_histogram = true;
    }
  }

  EXPECT_TRUE(found_track_event);
  EXPECT_TRUE(found_sampler_profiler);
  EXPECT_TRUE(found_system_metrics);
  EXPECT_TRUE(found_metadata);
  EXPECT_TRUE(found_histogram);
}

// Tests that CreateDeveloperTraceConfig respects a custom category filter.
TEST_F(IOSTracingControllerTest, CreatesFilteredDeveloperConfig) {
  perfetto::TraceConfig config =
      IOSTracingController::GetInstance().CreateDeveloperTraceConfig("ui");

  bool found_track_event = false;
  bool found_sampler_profiler = false;
  bool found_system_metrics = false;
  bool found_metadata = false;
  bool found_histogram = false;

  for (const auto& ds : config.data_sources()) {
    const std::string& name = ds.config().name();
    if (name == "track_event") {
      found_track_event = true;
    } else if (name == tracing::kSamplerProfilerSourceName) {
      found_sampler_profiler = true;
    } else if (name == tracing::kSystemMetricsSourceName) {
      found_system_metrics = true;
    } else if (name == tracing::kMetaData2SourceName) {
      found_metadata = true;
    } else if (name == tracing::kHistogramSampleSourceName) {
      found_histogram = true;
    }
  }

  EXPECT_TRUE(found_track_event);
  EXPECT_FALSE(found_sampler_profiler);
  EXPECT_FALSE(found_system_metrics);
  EXPECT_TRUE(found_metadata);
  EXPECT_FALSE(found_histogram);
}

// Tests that a startup trace session can be started and recorded.
TEST_F(IOSTracingControllerTest, StartupTraceRecording) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath trace_file =
      temp_dir.GetPath().AppendASCII("startup_trace.proto");

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kTraceStartup);
  scoped_command_line.GetProcessCommandLine()->AppendSwitchPath(
      switches::kTraceStartupFile, trace_file);
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kTraceStartupFormat, "proto");

  // Reset and recreate the controller with the new command line switches.
  tracing_controller_.reset();
  tracing_controller_ = std::make_unique<IOSTracingControllerForTesting>(
      *scoped_command_line.GetProcessCommandLine());

  // Wait for the background tracer to start blocking and actually begin
  // tracing.
  base::ThreadPoolInstance::Get()->FlushForTesting();

  {
    TRACE_EVENT("startup", "StartupTestEvent");
  }

  // Wait for the trace to be flushed and stopped.
  IOSTracingController::GetInstance()
      .startup_tracing_controller()
      ->ShutdownAndWaitForStopIfNeeded();

  // Verify
  std::string trace_data;
  ASSERT_TRUE(base::PathExists(trace_file));
  ASSERT_TRUE(base::ReadFileToString(trace_file, &trace_data));
  ASSERT_FALSE(trace_data.empty());

  base::test::TestTraceProcessorImpl ttp;
  ASSERT_TRUE(
      ttp.ParseTrace(std::vector<char>(trace_data.begin(), trace_data.end()))
          .ok());

  auto result = ttp.ExecuteQuery(
      "SELECT count(*) FROM slice WHERE name = 'StartupTestEvent'");
  ASSERT_TRUE(result.ok()) << result.error();
  int count = 0;
  base::StringToInt(result.result()[1][0], &count);
  EXPECT_GE(count, 1);
}

// Tests that a manual trace session can be started and recorded.
TEST_F(IOSTracingControllerTest, ManualTraceRecording) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath trace_file =
      temp_dir.GetPath().AppendASCII("manual_trace.proto");

  {
    perfetto::TraceConfig config =
        IOSTracingController::GetInstance().CreateDeveloperTraceConfig();

    // Ensure track_event is enabled.
    bool found_track_event = false;
    for (const auto& ds : config.data_sources()) {
      if (ds.config().name() == "track_event") {
        found_track_event = true;
        break;
      }
    }
    if (!found_track_event) {
      config.add_data_sources()->mutable_config()->set_name("track_event");
    }

    auto tracing_session =
        perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);

    base::File file(trace_file,
                    base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
    ASSERT_TRUE(file.IsValid());

    tracing_session->Setup(config, file.TakePlatformFile());

    base::RunLoop start_run_loop;
    tracing_session->SetOnStartCallback(
        [&start_run_loop]() { start_run_loop.Quit(); });
    tracing_session->Start();
    start_run_loop.Run();

    TRACE_EVENT("base", "ManualTestEvent");

    base::RunLoop flush_run_loop;
    tracing_session->Flush([&flush_run_loop](bool) { flush_run_loop.Quit(); });
    flush_run_loop.Run();

    base::RunLoop stop_run_loop;
    tracing_session->SetOnStopCallback(
        [&stop_run_loop]() { stop_run_loop.Quit(); });
    tracing_session->Stop();
    stop_run_loop.Run();
  }

  // Verify
  std::string trace_data;
  ASSERT_TRUE(base::PathExists(trace_file));
  ASSERT_TRUE(base::ReadFileToString(trace_file, &trace_data));
  ASSERT_FALSE(trace_data.empty());

  base::test::TestTraceProcessorImpl ttp;
  ASSERT_TRUE(
      ttp.ParseTrace(std::vector<char>(trace_data.begin(), trace_data.end()))
          .ok());

  auto result = ttp.ExecuteQuery(
      "SELECT count(*) FROM slice WHERE name = 'ManualTestEvent'");
  ASSERT_TRUE(result.ok()) << result.error();
  int count = 0;
  base::StringToInt(result.result()[1][0], &count);
  EXPECT_GE(count, 1);
}

TEST_F(IOSTracingControllerTest, UploadFlow) {
  base::ThreadPoolInstance::Get()->FlushForTesting();

  perfetto::protos::gen::TriggerRule config;
  config.set_manual_trigger_name("test_trigger");
  auto rule = tracing::BackgroundTracingRule::Create(config);

  perfetto::protos::gen::ScenarioConfig scenario_config;
  scenario_config.set_scenario_name("test_scenario");
  auto scenario = tracing::TracingScenario::Create(
      scenario_config, /*enable_privacy_filter=*/false,
      /*is_local_scenario=*/false, /*enable_package_name_filter=*/false,
      /*request_startup_tracing=*/false,
      static_cast<tracing::TracingScenario::Delegate*>(
          &IOSTracingController::GetInstance()));

  base::Token uuid = base::Token::CreateRandom();

  std::string fake_trace = "fake trace data";
  IOSTracingController::GetInstance().SaveTraceForTesting(
      std::move(fake_trace), scenario->scenario_name(), rule->rule_name(),
      uuid);

  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_TRUE(base::test::RunUntil([]() -> bool {
    return IOSTracingController::GetInstance().HasTraceToUpload();
  }));

  bool called = false;
  IOSTracingController::GetInstance().GetTraceToUpload(
      base::BindLambdaForTesting([&](std::optional<std::string> content,
                                     std::optional<std::string> system_profile,
                                     base::OnceClosure upload_complete) {
        called = true;
        EXPECT_TRUE(content.has_value());
        if (content.has_value()) {
          EXPECT_FALSE(content->empty());
        }
        std::move(upload_complete).Run();
      }));

  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_TRUE(base::test::RunUntil([&] { return called; }));

  EXPECT_TRUE(called);
}

TEST_F(IOSTracingControllerTest, InitializeFieldScenarios) {
  perfetto::protos::gen::ChromeFieldTracingConfig config;
  auto* scenario = config.add_scenarios();
  scenario->set_scenario_name("test_scenario");

  bool result = IOSTracingController::GetInstance().InitializeFieldScenarios(
      config, tracing::BackgroundTracingManager::ANONYMIZE_DATA,
      /*force_uploads=*/false,
      /*upload_limit_kb=*/0);

  EXPECT_TRUE(result);
  EXPECT_FALSE(IOSTracingController::GetInstance().HasTraceToUpload());
}

TEST_F(IOSTracingControllerTest, OversizedLogSuppression) {
  base::ThreadPoolInstance::Get()->FlushForTesting();

  auto& instance = IOSTracingController::GetInstance();

  perfetto::protos::gen::ChromeFieldTracingConfig config;
  auto* scenario_cfg = config.add_scenarios();
  scenario_cfg->set_scenario_name("test_scenario");

  instance.InitializeFieldScenarios(
      config, tracing::BackgroundTracingManager::ANONYMIZE_DATA,
      /*force_uploads=*/false,
      /*upload_limit_kb_=*/1);

  std::string big_trace(2048, 'a');

  perfetto::protos::gen::TriggerRule rule_cfg;
  rule_cfg.set_manual_trigger_name("test_trigger");
  auto rule = tracing::BackgroundTracingRule::Create(rule_cfg);

  perfetto::protos::gen::ScenarioConfig proto_scenario_cfg;
  proto_scenario_cfg.set_scenario_name("test_scenario");
  auto scenario = tracing::TracingScenario::Create(
      proto_scenario_cfg, /*enable_privacy_filter=*/false,
      /*is_local_scenario=*/false, /*enable_package_name_filter=*/false,
      /*request_startup_tracing=*/false,
      static_cast<tracing::TracingScenario::Delegate*>(&instance));

  base::Token uuid = base::Token::CreateRandom();
  instance.SaveTraceForTesting(std::move(big_trace), scenario->scenario_name(),
                               rule->rule_name(), uuid);

  base::ThreadPoolInstance::Get()->FlushForTesting();

  EXPECT_EQ(GetDatabaseReportCount(instance), 1u);
}

TEST_F(IOSTracingControllerTest, IsRecordingAllowedOTRProtection) {
  auto& instance = IOSTracingController::GetInstance();

  base::TimeTicks now = base::TimeTicks::Now();

  // 1. If no incognito session was ever launched, recording is allowed.
  EXPECT_TRUE(IsRecordingAllowed(instance, now));

  // 2. If an incognito session was launched AFTER the tracing session started
  // (session <= incognito), recording is blocked.
  instance.SetLatestIncognitoLaunchedForTesting(now + base::Seconds(5));
  EXPECT_FALSE(IsRecordingAllowed(instance, now));

  // 3. If an incognito session was launched BEFORE the tracing session started
  // (session > incognito), recording is allowed again.
  instance.SetLatestIncognitoLaunchedForTesting(now - base::Seconds(5));
  EXPECT_TRUE(IsRecordingAllowed(instance, now));
}

// Tests that StopStartupTracingForTesting returns the path specified by the
// kTraceStartupFile switch when an absolute path is present.
TEST_F(IOSTracingControllerTest, StopStartupTracingWithCustomFileSwitch) {
  base::test::ScopedCommandLine scoped_command_line;
  base::FilePath custom_path =
      base::FilePath(FILE_PATH_LITERAL("/tmp/custom_startup_trace.pftrace"));
  scoped_command_line.GetProcessCommandLine()->AppendSwitchPath(
      switches::kTraceStartupFile, custom_path);

  // Reset and recreate the controller with the new command line switches.
  tracing_controller_.reset();
  tracing_controller_ = std::make_unique<IOSTracingControllerForTesting>(
      *scoped_command_line.GetProcessCommandLine());

  base::FilePath returned_path =
      IOSTracingController::GetInstance().StopStartupTracingForTesting();
  EXPECT_EQ(returned_path, custom_path);
}

// Tests that StopStartupTracingForTesting rebases a relative path specified by
// the kTraceStartupFile switch to the user documents directory.
TEST_F(IOSTracingControllerTest, StopStartupTracingWithRelativeFileSwitch) {
  base::test::ScopedCommandLine scoped_command_line;
  base::FilePath relative_path =
      base::FilePath(FILE_PATH_LITERAL("relative_startup_trace.pftrace"));
  scoped_command_line.GetProcessCommandLine()->AppendSwitchPath(
      switches::kTraceStartupFile, relative_path);

  // Reset and recreate the controller with the new command line switches.
  tracing_controller_.reset();
  tracing_controller_ = std::make_unique<IOSTracingControllerForTesting>(
      *scoped_command_line.GetProcessCommandLine());

  base::FilePath expected_path = base::apple::GetUserDocumentPath().AppendASCII(
      relative_path.AsUTF8Unsafe());
  base::FilePath returned_path =
      IOSTracingController::GetInstance().StopStartupTracingForTesting();
  EXPECT_EQ(returned_path, expected_path);
}

// Tests that StopStartupTracingForTesting returns the default document path
// when the kTraceStartupFile switch is not provided.
TEST_F(IOSTracingControllerTest, StopStartupTracingWithDefaultFile) {
  base::FilePath expected_path =
      base::apple::GetUserDocumentPath().AppendASCII("chrome.pftrace");

  base::FilePath returned_path =
      IOSTracingController::GetInstance().StopStartupTracingForTesting();
  EXPECT_EQ(returned_path, expected_path);
}

// Tests that StopStartupTracingForTesting falls back to the default document
// path when the kTraceStartupFile switch is present but set to an empty path.
TEST_F(IOSTracingControllerTest, StopStartupTracingWithEmptyFileSwitch) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kTraceStartupFile, "");

  // Reset and recreate the controller with the new command line switches.
  tracing_controller_.reset();
  tracing_controller_ = std::make_unique<IOSTracingControllerForTesting>(
      *scoped_command_line.GetProcessCommandLine());

  base::FilePath expected_path =
      base::apple::GetUserDocumentPath().AppendASCII("chrome.pftrace");

  base::FilePath returned_path =
      IOSTracingController::GetInstance().StopStartupTracingForTesting();
  EXPECT_EQ(returned_path, expected_path);
}

// Tests that field scenarios emit background scenario metadata into traces.
TEST_F(IOSTracingControllerTest, FieldScenarioEmitsMetadata) {
  class TestObserver
      : public tracing::BackgroundTracingManager::EnabledStateTestObserver {
   public:
    void OnTraceStarted() override { start_run_loop_.Quit(); }
    void OnTraceReceived(const std::string& proto_content) override {
      received_trace_ = proto_content;
      receive_run_loop_.Quit();
    }

    void WaitForTraceStarted() { start_run_loop_.Run(); }
    void WaitForTraceReceived() { receive_run_loop_.Run(); }
    const std::string& received_trace() const { return received_trace_; }

   private:
    base::RunLoop start_run_loop_;
    base::RunLoop receive_run_loop_;
    std::string received_trace_;
  };

  auto& instance = IOSTracingController::GetInstance();
  TestObserver observer;
  instance.AddEnabledStateObserverForTesting(&observer);
  base::ScopedClosureRunner remove_observer(base::BindOnce(
      &tracing::BackgroundTracingManager::RemoveEnabledStateObserverForTesting,
      base::Unretained(&instance), base::Unretained(&observer)));

  perfetto::protos::gen::ChromeFieldTracingConfig config;
  auto* scenario = config.add_scenarios();
  scenario->set_scenario_name("IOSJank");
  scenario->add_start_rules()->set_manual_trigger_name("start_test");
  scenario->add_upload_rules()->set_manual_trigger_name("upload_test");

  auto* trace_config = scenario->mutable_trace_config();
  trace_config->add_buffers()->set_size_kb(1024);
  trace_config->add_data_sources()->mutable_config()->set_name("track_event");
  trace_config->add_data_sources()->mutable_config()->set_name(
      "org.chromium.background_scenario_metadata");
  trace_config->add_data_sources()->mutable_config()->set_name(
      "org.chromium.triggers");

  ASSERT_TRUE(instance.InitializeFieldScenarios(
      config, tracing::BackgroundTracingManager::ANONYMIZE_DATA,
      /*force_uploads=*/true,
      /*upload_limit_kb=*/0));

  ASSERT_TRUE(base::trace_event::EmitNamedTrigger("start_test"));
  observer.WaitForTraceStarted();

  ASSERT_TRUE(base::trace_event::EmitNamedTrigger("upload_test"));
  observer.WaitForTraceReceived();

  ASSERT_FALSE(observer.received_trace().empty());

  base::test::TestTraceProcessorImpl ttp;
  ASSERT_TRUE(
      ttp.ParseTrace(std::vector<char>(observer.received_trace().begin(),
                                       observer.received_trace().end()))
          .ok());

  auto result = ttp.ExecuteQuery(
      "SELECT int_value FROM metadata WHERE name = 'cr-scenario_name_hash'");
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.result().size(), 2u);
  EXPECT_EQ(result.result()[1][0],
            base::NumberToString(base::HashFieldTrialName("IOSJank")));

  const std::string expected_trigger_hash = base::NumberToString(
      base::HashFieldTrialName("org.chromium.background_tracing.upload_test"));
  auto trigger_result = ttp.ExecuteQuery(
      "SELECT int_value FROM metadata "
      "WHERE name = 'cr-triggered_rule_name_hash' AND int_value = " +
      expected_trigger_hash);
  ASSERT_TRUE(trigger_result.ok()) << trigger_result.error();
  EXPECT_GE(trigger_result.result().size(), 2u);
}

// Tests that privacy-filtered traces preserve the browser process type when
// set prior to IOSTracingController initialization.
TEST_F(IOSTracingControllerTest, PrivacyFilteredTracePreservesProcessType) {
  tracing_controller_.reset();
  base::CurrentProcess::GetInstance().SetProcessType(
      base::CurrentProcessType::PROCESS_BROWSER);
  base::ScopedClosureRunner reset_process_type(base::BindOnce([]() {
    base::CurrentProcess::GetInstance().SetProcessType(
        base::CurrentProcessType::PROCESS_UNSPECIFIED);
  }));
  tracing_controller_ = std::make_unique<IOSTracingControllerForTesting>();

  base::trace_event::TraceConfig base_config(
      "base", base::trace_event::RECORD_CONTINUOUSLY);
  base_config.SetTraceBufferSizeInBytes(base::MiB(1));
  perfetto::TraceConfig config = tracing::GetDefaultPerfettoConfig(
      base_config, /*privacy_filtering_enabled=*/true,
      /*convert_to_legacy_json=*/false, /*json_agent_label_filter=*/"");

  auto tracing_session =
      perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  tracing_session->Setup(config);

  tracing_session->StartBlocking();
  {
    TRACE_EVENT("base", "BrowserProcessTestEvent");
  }
  ASSERT_TRUE(tracing_session->FlushBlocking());
  tracing_session->StopBlocking();

  std::vector<char> trace_data = tracing_session->ReadTraceBlocking();
  ASSERT_FALSE(trace_data.empty());

  bool found_browser_process_type = false;
  perfetto::protos::pbzero::Trace::Decoder trace(
      reinterpret_cast<const uint8_t*>(trace_data.data()), trace_data.size());
  for (auto it = trace.packet(); !!it; ++it) {
    perfetto::protos::pbzero::TracePacket::Decoder packet(*it);
    if (!packet.has_track_descriptor()) {
      continue;
    }
    perfetto::protos::pbzero::TrackDescriptor::Decoder track_desc(
        packet.track_descriptor());
    if (track_desc.has_chrome_process()) {
      perfetto::protos::pbzero::ChromeProcessDescriptor::Decoder chrome_proc(
          track_desc.chrome_process());
      if (chrome_proc.process_type() ==
          static_cast<int32_t>(base::CurrentProcessType::PROCESS_BROWSER)) {
        found_browser_process_type = true;
      }
    }
  }
  EXPECT_TRUE(found_browser_process_type);
}

// Tests that developer traces capture main-thread CPU stack samples.
TEST_F(IOSTracingControllerTest, DeveloperTraceRecordsCpuSamples) {
  auto& instance = IOSTracingController::GetInstance();
  auto* sampler_profiler = GetTracingSamplerProfiler(instance);
  ASSERT_NE(sampler_profiler, nullptr);

  // Wait for the background sampling thread to record at least one sample
  // before flushing and stopping the session.
  base::RunLoop sample_run_loop;
  sampler_profiler->SetSampleCallbackForTesting(sample_run_loop.QuitClosure());

  perfetto::TraceConfig config = instance.CreateDeveloperTraceConfig();
  auto tracing_session =
      perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
  tracing_session->Setup(config);
  tracing_session->StartBlocking();
  sample_run_loop.Run();
  ASSERT_TRUE(tracing_session->FlushBlocking());
  tracing_session->StopBlocking();

  std::vector<char> trace_data = tracing_session->ReadTraceBlocking();
  ASSERT_FALSE(trace_data.empty());

  base::test::TestTraceProcessorImpl ttp;
  ASSERT_TRUE(ttp.ParseTrace(trace_data).ok());

  auto sample_result =
      ttp.ExecuteQuery("SELECT count(*) FROM cpu_profile_stack_sample");
  ASSERT_TRUE(sample_result.ok()) << sample_result.error();
  ASSERT_EQ(sample_result.result().size(), 2u);
  int sample_count = 0;
  ASSERT_TRUE(base::StringToInt(sample_result.result()[1][0], &sample_count));
  EXPECT_GE(sample_count, 1);
}
