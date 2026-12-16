// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TRACING_IOS_TRACING_CONTROLLER_H_
#define IOS_CHROME_BROWSER_TRACING_IOS_TRACING_CONTROLLER_H_

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>
#import <string>
#import <string_view>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "services/tracing/public/cpp/background_tracing/background_tracing_manager.h"
#include "third_party/perfetto/include/perfetto/tracing/core/trace_config.h"

namespace base {
class SequencedTaskRunner;
class Thread;
}  // namespace base

namespace tracing {
class StartupTracingController;
class TracingSamplerProfiler;
}

// A lightweight iOS-specific tracing manager for developer profiling.
//
// Initializes Perfetto with the kInProcessBackend and delegates to the
// shared tracing::StartupTracingController to handle --trace-startup flags.
class IOSTracingController : public tracing::BackgroundTracingManager {
 public:
  // Logged to UMA histogram Tracing.Background.FinalizationDisallowedReason.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(FinalizationDisallowedReason)
  enum class FinalizationDisallowedReason {
    kIncognitoLaunched = 0,
    // kProfileNotLoaded = 1, Obsolete
    // kCrashMetricsNotLoaded = 2, Obsolete
    // kLastSessionCrashed = 3, Obsolete
    kMetricsReportingDisabled = 4,
    kMaxValue = kMetricsReportingDisabled,
  };
  // LINT.ThenChange(//tools/metrics/histograms/enums.xml:TracingFinalizationDisallowedReason)

  static IOSTracingController& GetInstance();
  static bool HasInstance();

  static void CreateInstance();

  IOSTracingController(const IOSTracingController&) = delete;
  IOSTracingController& operator=(const IOSTracingController&) = delete;

  // Disables active tracing scenarios, stops observing incognito sessions, and
  // tears down resources that must be destroyed before ThreadPool shutdown
  // (such as the main-thread stack sampling profiler). Leaves the singleton
  // instance valid for the remainder of process teardown.
  void Shutdown();

  // Initializes Finch-configured field tracing scenarios and emits the startup
  // named trigger unless the app was launched in the background
  // (`UIApplicationStateBackground`). Must be called after `FeatureList`
  // initialization.
  void InitializeFieldTracingAndEmitStartupTrigger();

  // Subscribes to `IncognitoSessionTracker` for off-the-record state changes.
  // Requires `ProfileManager` to be safe to initialize. If incognito tabs are
  // already open when called, recording is immediately blocked for sessions
  // started earlier. Subsequent calls after subscribing are no-ops.
  void StartObservingIncognitoSession();

  // Creates a standard Perfetto TraceConfig tailored for local developer
  // debugging (e.g., Flamegraphs, System Metrics, standard Track Events)
  // using a large 50MB in-memory buffer.
  perfetto::TraceConfig CreateDeveloperTraceConfig(
      std::string_view category_filter_string =
          "*,disabled-by-default-cpu_profiler,"
          "disabled-by-default-system_metrics,"
          "disabled-by-default-histogram_samples");

  // Stops the active startup tracing session and flushes the trace file to
  // disk. Returns the path of the trace file. For testing only.
  base::FilePath StopStartupTracingForTesting();

  void SetLatestIncognitoLaunchedForTesting(base::TimeTicks timestamp);

  tracing::StartupTracingController* startup_tracing_controller() {
    return startup_tracing_controller_.get();
  }

 protected:
  friend class base::NoDestructor<IOSTracingController>;
  friend class IOSTracingControllerTest;
  friend class IOSTracingControllerForTesting;

  explicit IOSTracingController(
      scoped_refptr<base::SequencedTaskRunner> task_runner = nullptr);
  ~IOSTracingController() override;

  void Initialize();

  // tracing::BackgroundTracingManager overrides:
  bool GetBackgroundStartupTracingEnabled() const override;
  bool IsRecordingAllowed(bool is_local_scenario,
                          base::TimeTicks scenario_start_time) override;
  bool ShouldSaveUnuploadedTrace() override;
  std::string RecordSerializedSystemProfileMetrics() override;
  std::optional<base::FilePath> GetLocalTracesDirectory() override;
  void MaybeConstructPendingAgents() override;

 private:
  void OnIncognitoSessionStateChanged(bool has_incognito_tabs);

  std::unique_ptr<base::Thread> trace_thread_;
  std::unique_ptr<tracing::StartupTracingController>
      startup_tracing_controller_;
  // Main-thread stack sampling profiler; created in Initialize() and reset in
  // Shutdown() before ThreadPool teardown.
  std::unique_ptr<tracing::TracingSamplerProfiler> tracing_sampler_profiler_;

  base::TimeTicks latest_incognito_launched_;
  base::CallbackListSubscription incognito_tracker_subscription_;

  base::WeakPtrFactory<IOSTracingController> weak_ptr_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_TRACING_IOS_TRACING_CONTROLLER_H_
