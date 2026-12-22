// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/network_service_instance_impl.h"

#include <stdint.h>

#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/base_paths.h"
#include "base/callback_list.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/environment.h"
#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/message_loop/message_pump_wakeup_counter.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "base/sequence_checker.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock_metrics_recorder.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/threading/platform_thread_metrics.h"
#include "base/threading/scoped_thread_priority.h"
#include "base/threading/sequence_local_storage_slot.h"
#include "base/threading/thread.h"
#include "base/threading/thread_checker.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "components/performance_manager/scenario_api/performance_scenario_observer.h"
#include "components/performance_manager/scenario_api/performance_scenarios.h"
#include "content/browser/browser_main_loop.h"
#include "content/browser/network/http_cache_backend_file_operations_factory.h"
#include "content/browser/network_sandbox_grant_result.h"
#include "content/browser/network_sandbox_grant_result_helper.h"
#include "content/browser/network_service_client.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/network_service_util.h"
#include "content/public/browser/observed_service_remote.h"
#include "content/public/browser/service_process_host.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "mojo/public/cpp/bindings/interface_endpoint_client.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/base/features.h"
#include "net/base/network_change_notifier.h"
#include "net/base/scheduler/sequence_manager_configurator.h"
#include "net/base/switches.h"
#include "net/log/file_net_log_observer.h"
#include "net/log/net_log_util.h"
#include "sandbox/policy/features.h"
#include "services/cert_verifier/cert_verifier_service_factory.h"
#include "services/cert_verifier/public/mojom/cert_verifier_service_factory.mojom.h"
#include "services/network/network_service.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/network_switches.h"
#include "services/network/public/mojom/net_log.mojom.h"
#include "services/network/public/mojom/network_change_manager.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/network_interface_change_listener.mojom.h"
#include "services/network/public/mojom/network_service.mojom.h"
#include "services/network/public/mojom/network_service_test.mojom.h"
#include "services/network/public/mojom/socket_broker.mojom.h"

#if BUILDFLAG(IS_ANDROID)
#include <algorithm>
#include <vector>

#include "base/android/background_thread_pool_field_trial.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/system/sys_info.h"
#include "base/threading/platform_thread.h"
#else
#include "content/browser/network_sandbox.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "content/browser/network/network_service_process_tracker_win.h"
#endif

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#include "content/browser/system_dns_resolution/system_dns_resolver.h"
#include "services/network/public/mojom/system_dns_resolution.mojom-forward.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include "net/base/address_map_linux.h"
#include "net/base/address_tracker_linux.h"
#include "services/network/public/mojom/network_interface_change_listener.mojom.h"
#endif

namespace content {

#if BUILDFLAG(IS_ANDROID)
// Excludes the in-process NetworkService thread from the big core cluster on
// Android devices with three or more CPU clusters so it does not displace the
// foreground renderer main thread.
BASE_FEATURE(kNetworkServiceExcludeBigCoreAffinity,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

namespace {

#if BUILDFLAG(IS_POSIX)
// Environment variable pointing to Kerberos credential cache file.
constexpr char kKrb5CCEnvName[] = "KRB5CCNAME";
// Environment variable pointing to Kerberos config file.
constexpr char kKrb5ConfEnvName[] = "KRB5_CONFIG";
#endif

#if BUILDFLAG(IS_CHROMEOS)
// File paths to the Kerberos credentials cache and configuration. The `FILE:`
// prefix describes the type of credentials cache used. The `/home/chronos/user`
// subpath corresponds to a bind mount of the active user.
constexpr char kKrb5CCFilePath[] = "FILE:/home/chronos/user/kerberos/krb5cc";
constexpr char kKrb5ConfFilePath[] = "/home/chronos/user/kerberos/krb5.conf";
#endif  // BUILDFLAG(IS_CHROMEOS)

bool g_force_create_network_service_directly = false;
bool g_network_service_crashes_on_next_startup = false;
ObservedServiceRemote<network::mojom::NetworkService>*
    g_observed_network_service = nullptr;
network::NetworkConnectionTracker* g_network_connection_tracker;
bool g_network_service_is_responding = false;

// When enabled, sets the in-process network service thread to
// base::ThreadType::kPresentation during startup.
BASE_FEATURE(kNetworkServiceIncreasedPriorityDuringStartup,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else   // BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(IS_ANDROID)
);

// When enabled, sets the in-process network service thread to
// base::ThreadType::kPresentation when the scenario indicates that the user is
// actively loading the visible page and not scrolling.
BASE_FEATURE(kNetworkServiceIncreasedPriorityWhileLoading,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Boosts the priority of the network service thread depending on the feature
// that is enabled. If `kNetworkServiceIncreasedPriorityDuringStartup` is
// enabled, the network service thread will be boosted until the startup is
// completed. If `kNetworkServiceIncreasedPriorityWhileLoading` is enabled, the
// network service thread will be boosted when the scenario indicates that the
// user is actively loading a page.
class BoostNetworkThreadPriority
    : public performance_scenarios::MatchingScenarioObserver {
 public:
  static BoostNetworkThreadPriority& GetInstance() {
    static base::NoDestructor<BoostNetworkThreadPriority> instance{
        base::ThreadType::kPresentation, kBoostScenarioPattern};
    return *instance;
  }

  void Initialize() {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);

    // If there is no observer list, return before checking the feature list to
    // prevent the client from entering any arm of the experiment.
    auto observer_list =
        performance_scenarios::PerformanceScenarioObserverList::GetForScope(
            performance_scenarios::ScenarioScope::kGlobal);
    if (!observer_list) {
      return;
    }

    if (base::FeatureList::IsEnabled(
            kNetworkServiceIncreasedPriorityDuringStartup)) {
      startup_boost_.emplace(boosted_thread_type_);

      // `WeakPtr` cancels any pending callback if `Shutdown()` runs before
      // startup completes (e.g. during `RestartNetworkService()` or thread
      // shutdown).
      GetContentClient()->browser()->PostAfterStartupTask(
          FROM_HERE, base::SequencedTaskRunner::GetCurrentDefault(),
          base::BindOnce(&BoostNetworkThreadPriority::OnStartupComplete,
                         weak_ptr_factory_.GetWeakPtr()));
    }

    if (base::FeatureList::IsEnabled(
            kNetworkServiceIncreasedPriorityWhileLoading)) {
      // Add to the global scope since the goal is to boost the network thread
      // while any page is loading. Retain a reference to `observer_list` so
      // `Shutdown()` can still remove `this` even after `DestroyForScope()`
      // clears the global pointer during `PostMainMessageLoopRun()`.
      observer_list->AddMatchingObserver(this);
      observer_list_ = std::move(observer_list);
    }
  }

  void Shutdown() {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    weak_ptr_factory_.InvalidateWeakPtrs();
    startup_boost_.reset();
    performance_scenario_boost_.reset();
    if (observer_list_) {
      observer_list_->RemoveMatchingObserver(this);
      observer_list_.reset();
    }
  }

  void OnStartupComplete() {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    startup_boost_.reset();
  }

  // performance_scenarios::MatchingScenarioObserver::OnScenarioMatchChanged
  void OnScenarioMatchChanged(performance_scenarios::ScenarioScope scope,
                              bool matches_pattern) override {
    // Callbacks must be received on the thread the object was created on.
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);

    if (matches_pattern) {
      performance_scenario_boost_.emplace(boosted_thread_type_);
    } else {
      performance_scenario_boost_.reset();
    }
  }

 private:
  friend class base::NoDestructor<BoostNetworkThreadPriority>;

  // Boost the network service thread when loading the visible page and not
  // scrolling, since the higher thread priority of the network service thread
  // can take cycles away from threads that are critical to smooth scrolling.
  static constexpr performance_scenarios::ScenarioPattern
      kBoostScenarioPattern = {
          .loading =
              {performance_scenarios::LoadingScenario::kVisiblePageLoading},
          .input = {performance_scenarios::InputScenario::kNoInput,
                    performance_scenarios::InputScenario::kTyping,
                    performance_scenarios::InputScenario::kTap}};

  BoostNetworkThreadPriority(base::ThreadType boosted_thread_type,
                             performance_scenarios::ScenarioPattern pattern)
      : performance_scenarios::MatchingScenarioObserver(pattern),
        boosted_thread_type_(boosted_thread_type) {}

  ~BoostNetworkThreadPriority() override = default;

  THREAD_CHECKER(thread_checker_);

  const base::ThreadType boosted_thread_type_;
  std::optional<base::PlatformThreadBase::RaiseThreadTypeLease> startup_boost_;
  std::optional<base::PlatformThreadBase::RaiseThreadTypeLease>
      performance_scenario_boost_;
  scoped_refptr<performance_scenarios::PerformanceScenarioObserverList>
      observer_list_;

  base::WeakPtrFactory<BoostNetworkThreadPriority> weak_ptr_factory_{this};
};

#if BUILDFLAG(IS_ANDROID)
bool HasSingleBigCore(base::span<const uint64_t> max_frequencies) {
  if (max_frequencies.empty()) {
    return false;
  }
  uint64_t max_frequency = *std::ranges::max_element(max_frequencies);
  return std::ranges::count(max_frequencies, max_frequency) == 1;
}

// Keeps the dedicated in-process NetworkService thread off the big core cluster
// during visible or focused page loads after browser startup completes on
// Android devices with three or more CPU clusters and a single big core,
// restoring all cores when loading finishes.
class NetworkServiceBigCoreAffinityController
    : public performance_scenarios::MatchingScenarioObserver {
 public:
  using SetCanRunOnBigCoreCallback = base::RepeatingCallback<void(bool)>;
  using GetMaxFrequenciesCallback =
      base::RepeatingCallback<std::vector<uint64_t>()>;

  static NetworkServiceBigCoreAffinityController& GetInstance() {
    static base::NoDestructor<NetworkServiceBigCoreAffinityController> instance(
        base::BindRepeating([](bool can_run) {
          base::SetCanRunOnBigCore(base::PlatformThread::CurrentId(), can_run);
        }),
        base::BindRepeating([]() -> std::vector<uint64_t> {
          return base::SysInfo::MaxFrequencyPerProcessor();
        }));
    return *instance;
  }

  explicit NetworkServiceBigCoreAffinityController(
      SetCanRunOnBigCoreCallback set_can_run_on_big_core,
      GetMaxFrequenciesCallback get_max_frequencies)
      : performance_scenarios::MatchingScenarioObserver(
            kVisibleOrFocusedPageLoadingPattern),
        set_can_run_on_big_core_(std::move(set_can_run_on_big_core)),
        get_max_frequencies_(std::move(get_max_frequencies)) {}

  ~NetworkServiceBigCoreAffinityController() override = default;

  void Initialize() {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    if (initialized_) {
      return;
    }
    initialized_ = true;

    // Gate topology, observer availability, and conflicting affinity features
    // before querying `kNetworkServiceExcludeBigCoreAffinity` so ineligible
    // clients do not enroll in the experiment.
    if (!base::IsEligibleForBigCoreAffinityChange() ||
        !HasSingleBigCore(get_max_frequencies_.Run())) {
      return;
    }
    scoped_refptr<performance_scenarios::PerformanceScenarioObserverList>
        observer_list =
            performance_scenarios::PerformanceScenarioObserverList::GetForScope(
                performance_scenarios::ScenarioScope::kGlobal);
    if (!observer_list) {
      return;
    }
    if (base::FeatureList::IsEnabled(base::kRestrictBigCoreThreadAffinity)) {
      return;
    }
    if (!base::FeatureList::IsEnabled(kNetworkServiceExcludeBigCoreAffinity)) {
      return;
    }

    observer_list_ = std::move(observer_list);

    // Defer affinity exclusion until after startup completes so we do not
    // conflict with `kNetworkServiceIncreasedPriorityDuringStartup` on the
    // cold-startup critical path. `WeakPtr` cancels any pending callback if
    // `Shutdown()` runs before startup finishes.
    GetContentClient()->browser()->PostAfterStartupTask(
        FROM_HERE, base::SequencedTaskRunner::GetCurrentDefault(),
        base::BindOnce(
            &NetworkServiceBigCoreAffinityController::OnStartupComplete,
            weak_ptr_factory_.GetWeakPtr()));
  }

  void Shutdown() {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    weak_ptr_factory_.InvalidateWeakPtrs();
    initialized_ = false;
    if (big_core_excluded_) {
      ApplyCanRunOnBigCore(/*can_run=*/true);
    }
    observation_.Reset();
    observer_list_.reset();
  }

  // performance_scenarios::MatchingScenarioObserver:
  void OnScenarioMatchChanged(performance_scenarios::ScenarioScope scope,
                              bool matches_pattern) override {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    if (matches_pattern == big_core_excluded_) {
      return;
    }
    ApplyCanRunOnBigCore(/*can_run=*/!matches_pattern);
  }

 private:
  // Include both kVisiblePageLoading and kFocusedPageLoading (they are mutually
  // exclusive) across all input states so foreground loads match even during
  // scrolling or taps.
  static constexpr performance_scenarios::ScenarioPattern
      kVisibleOrFocusedPageLoadingPattern = {
          .loading =
              {
                  performance_scenarios::LoadingScenario::kVisiblePageLoading,
                  performance_scenarios::LoadingScenario::kFocusedPageLoading,
              },
      };

  void OnStartupComplete() {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    observation_.Observe(observer_list_.get());

    if (performance_scenarios::CurrentScenariosMatch(
            performance_scenarios::ScenarioScope::kGlobal,
            scenario_pattern())) {
      ApplyCanRunOnBigCore(/*can_run=*/false);
    }
  }

  void ApplyCanRunOnBigCore(bool can_run) {
    big_core_excluded_ = !can_run;
    TRACE_EVENT_INSTANT("loading", "NetworkServiceBigCoreAffinity",
                        "can_run_on_big_core", can_run);
    set_can_run_on_big_core_.Run(can_run);
  }

  THREAD_CHECKER(thread_checker_);
  const SetCanRunOnBigCoreCallback set_can_run_on_big_core_;
  const GetMaxFrequenciesCallback get_max_frequencies_;
  scoped_refptr<performance_scenarios::PerformanceScenarioObserverList>
      observer_list_;
  base::ScopedObservation<
      performance_scenarios::PerformanceScenarioObserverList,
      performance_scenarios::MatchingScenarioObserver>
      observation_{this};
  bool initialized_ = false;
  bool big_core_excluded_ = false;
  base::WeakPtrFactory<NetworkServiceBigCoreAffinityController>
      weak_ptr_factory_{this};
};
#endif  // BUILDFLAG(IS_ANDROID)

std::unique_ptr<network::NetworkService>& GetLocalNetworkService() {
  static base::SequenceLocalStorageSlot<
      std::unique_ptr<network::NetworkService>>
      service;
  return service.GetOrCreateValue();
}

// Lifecycle state for the dedicated in-process network service thread.
// Created on demand when `kNetworkServiceDedicatedThread` is enabled and
// stopped/joined once during shutdown. Restarting after stop is not supported
// because `net::NetTaskScheduler` caches per-thread globals for the lifetime of
// the process.
enum class DedicatedThreadState { kNotStarted, kRunning, kStopped };
constinit DedicatedThreadState g_dedicated_thread_state =
    DedicatedThreadState::kNotStarted;

std::unique_ptr<base::Thread>& GetNetworkServiceDedicatedThreadStorage() {
  static base::NoDestructor<std::unique_ptr<base::Thread>> thread;
  return *thread;
}

// The `NetworkService` instance used when hosting the service in-process. Only
// accessed on the network service thread; created by
// `CreateInProcessNetworkServiceOnThread()` and destroyed by
// `DestroyInProcessNetworkServiceOnThread()`.
network::NetworkService* g_in_process_instance = nullptr;

static NetworkServiceClient* g_client = nullptr;

void CreateInProcessNetworkServiceOnThread(
    mojo::PendingReceiver<network::mojom::NetworkService> receiver) {
  TRACE_EVENT0("loading", "CreateInProcessNetworkServiceOnThread");
  CHECK(!g_in_process_instance);
  g_in_process_instance = new network::NetworkService(
      nullptr /* registry */, std::move(receiver),
      true /* delay_initialization_until_set_client */);
}

void DestroyInProcessNetworkServiceOnThread() {
  BoostNetworkThreadPriority::GetInstance().Shutdown();
#if BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(kNetworkServiceDedicatedThread)) {
    NetworkServiceBigCoreAffinityController::GetInstance().Shutdown();
  }
#endif  // BUILDFLAG(IS_ANDROID)
  delete g_in_process_instance;
  g_in_process_instance = nullptr;
}

void MaybeInitializeSocketBrokers(
    network::mojom::NetworkContextParams* params) {
#if BUILDFLAG(IS_WIN)
  // If the browser has started shutting down, it is possible that either a)
  // `g_client` was never created if shutdown started before the network service
  // was created, or b) the network service might have crashed meaning
  // `g_client` is the client for the already-crashed Network Service, and a new
  // network service never started. It's not safe to bind the socket broker in
  // either of these cases so skip the binding since the browser is shutting
  // down anyway.
  if (!GetContentClient()->browser()->IsShuttingDown() &&
      GetContentClient()->browser()->ShouldSandboxNetworkService() &&
      !params->socket_brokers) {
    params->socket_brokers = network::mojom::SocketBrokerRemotes::New();
    params->socket_brokers->client = g_client->BindSocketBroker();
    params->socket_brokers->server = g_client->BindSocketBroker();
  }
#endif  // BUILDFLAG(IS_WIN)
}

void CreateNetworkContextInternal(
    mojo::PendingReceiver<network::mojom::NetworkContext> context,
    network::mojom::NetworkContextParamsPtr params,
    SandboxGrantResult grant_access_result) {
  TRACE_EVENT("loading", "CreateNetworkContextInternal");
  ProcessSandboxGrantResult(*params.get(), grant_access_result);

  // This might recreate g_client if the network service needed to be restarted.
  auto* network_service = GetNetworkService();
  MaybeInitializeSocketBrokers(params.get());

  network_service->CreateNetworkContext(std::move(context), std::move(params));
}

scoped_refptr<base::SequencedTaskRunner>& GetNetworkTaskRunnerStorage() {
  static base::NoDestructor<scoped_refptr<base::SequencedTaskRunner>> storage;
  return *storage;
}

const char kNetworkServiceSuffix[] = "NetworkService";

void CreateInProcessNetworkService(
    mojo::PendingReceiver<network::mojom::NetworkService> receiver) {
  TRACE_EVENT0("loading", "CreateInProcessNetworkService");
  scoped_refptr<base::SingleThreadTaskRunner> task_runner;
  if (base::FeatureList::IsEnabled(kNetworkServiceDedicatedThread)) {
    CHECK_NE(g_dedicated_thread_state, DedicatedThreadState::kStopped);
    std::unique_ptr<base::Thread>& dedicated_thread =
        GetNetworkServiceDedicatedThreadStorage();
    if (g_dedicated_thread_state == DedicatedThreadState::kNotStarted) {
      dedicated_thread = std::make_unique<base::Thread>("NetworkService");
      base::Thread::Options options(base::MessagePumpType::IO, 0);
      if (base::FeatureList::IsEnabled(net::features::kNetTaskScheduler)) {
        net::ConfigureSequenceManager(options);
      }
#if BUILDFLAG(IS_ANDROID)
      // Local testing shows that when priority inheritance (PI) locks are
      // enabled on Android, the network service thread is frequently queued
      // behind thread pool worker threads when contending for a PI lock,
      // regressing startup time. This is because of the Linux kernel enforcing
      // FIFO ordering on threads of same priority contending on a PI lock.
      // Increase the network thread's priority when PI locks are enabled to
      // compensate for the shift from an unfair to a fair lock.
      if (base::android::BackgroundThreadPoolFieldTrial::
              ShouldUsePriorityInheritanceLocks()) {
        options.thread_type = base::ThreadType::kPresentation;
      }
#endif  // BUILDFLAG(IS_ANDROID)
      dedicated_thread->StartWithOptions(std::move(options));
      g_dedicated_thread_state = DedicatedThreadState::kRunning;
      dedicated_thread->task_runner()->PostTask(
          FROM_HERE, base::BindOnce([]() {
            mojo::InterfaceEndpointClient::SetThreadNameSuffixForMetrics(
                kNetworkServiceSuffix);
            base::MessagePumpWakeupCounter::InitializeForCurrentThread(
                kNetworkServiceSuffix);
            base::LockMetricsRecorder::EnableRecordingOnCurrentThread(
                kNetworkServiceSuffix);
#if BUILDFLAG(IS_ANDROID)
            base::PlatformThreadPriorityMonitor::Get().RegisterCurrentThread(
                kNetworkServiceSuffix);
#endif  // BUILDFLAG(IS_ANDROID)
          }));
    }
    task_runner = dedicated_thread->task_runner();
#if BUILDFLAG(IS_ANDROID)
    task_runner->PostTask(
        FROM_HERE, base::BindOnce([]() {
          NetworkServiceBigCoreAffinityController::GetInstance().Initialize();
        }));
#endif  // BUILDFLAG(IS_ANDROID)
  } else {
    task_runner = GetIOThreadTaskRunner({});
  }

  GetNetworkTaskRunnerStorage() = std::move(task_runner);

  GetNetworkTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce(&CreateInProcessNetworkServiceOnThread,
                                std::move(receiver)));
  GetNetworkTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce([]() {
        BoostNetworkThreadPriority::GetInstance().Initialize();
      }));
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
// Runs a self-owned SystemDnsResolverMojoImpl. This is meant to run on a
// high-priority thread pool.
void RunSystemDnsResolverOnThreadPool(
    mojo::PendingReceiver<network::mojom::SystemDnsResolver> dns_receiver) {
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<content::SystemDnsResolverMojoImpl>(),
      std::move(dns_receiver));
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)

network::mojom::NetworkServiceParamsPtr CreateNetworkServiceParams() {
  network::mojom::NetworkServiceParamsPtr network_service_params =
      network::mojom::NetworkServiceParams::New();
  network_service_params->initial_connection_type =
      net::NetworkChangeNotifier::GetConnectionType();
  network_service_params->initial_connection_subtype =
      network::mojom::ConnectionSubtype(
          net::NetworkChangeNotifier::GetConnectionSubtype());
  network_service_params->default_observer =
      g_client->BindURLLoaderNetworkServiceObserver();
  network_service_params->initial_insecure_dns_mode =
      GetContentClient()->browser()->GetInitialInsecureDnsMode();
#if BUILDFLAG(IS_LINUX)
  if (IsOutOfProcessNetworkService()) {
    auto [address_map, online_links] =
        net::NetworkChangeNotifier::GetAddressMapOwner()
            ->GetAddressTrackerLinux()
            ->GetInitialDataAndStartRecordingDiffs();
    network_service_params->initial_address_map =
        network::mojom::InitialAddressMap::New(std::move(address_map),
                                               std::move(online_links));
  }
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, the network service is always out of process (unless
  // --single-process is set on the command-line). In any case, we set Kerberos
  // environment variables during the service initialization.
  network_service_params->environment.push_back(
      network::mojom::EnvironmentVariable::New(kKrb5CCEnvName,
                                               kKrb5CCFilePath));
  network_service_params->environment.push_back(
      network::mojom::EnvironmentVariable::New(kKrb5ConfEnvName,
                                               kKrb5ConfFilePath));
#elif BUILDFLAG(IS_POSIX)
  // Send Kerberos environment variables to the network service, if it's running
  // in another process.
  if (IsOutOfProcessNetworkService()) {
    std::unique_ptr<base::Environment> env(base::Environment::Create());
    std::optional<std::string> value = env->GetVar(kKrb5CCEnvName);
    if (value.has_value()) {
      network_service_params->environment.push_back(
          network::mojom::EnvironmentVariable::New(kKrb5CCEnvName, *value));
    }
    value = env->GetVar(kKrb5ConfEnvName);
    if (value.has_value()) {
      network_service_params->environment.push_back(
          network::mojom::EnvironmentVariable::New(kKrb5ConfEnvName, *value));
    }
  }
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
  if (GetContentClient()
          ->browser()
          ->ShouldRunOutOfProcessSystemDnsResolution() &&
      IsOutOfProcessNetworkService()) {
    mojo::PendingRemote<network::mojom::SystemDnsResolver> dns_remote;
    scoped_refptr<base::SequencedTaskRunner> thread_pool_task_runner =
        base::ThreadPool::CreateSequencedTaskRunner(
            {base::TaskPriority::USER_BLOCKING});
    thread_pool_task_runner->PostTask(
        FROM_HERE, base::BindOnce(RunSystemDnsResolverOnThreadPool,
                                  dns_remote.InitWithNewPipeAndPassReceiver()));
    network_service_params->system_dns_resolver = std::move(dns_remote);
  }
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)

  return network_service_params;
}

void CreateNetworkServiceOnIOForTesting(
    mojo::PendingReceiver<network::mojom::NetworkService> receiver,
    base::WaitableEvent* completion_event) {
  if (GetLocalNetworkService()) {
    GetLocalNetworkService()->Bind(std::move(receiver));
    return;
  }

  GetLocalNetworkService() = std::make_unique<network::NetworkService>(
      nullptr /* registry */, std::move(receiver),
      true /* delay_initialization_until_set_client */);
  GetLocalNetworkService()->Initialize(
      network::mojom::NetworkServiceParams::New(),
      true /* mock_network_change_notifier */);
  if (completion_event) {
    completion_event->Signal();
  }
}

void BindNetworkChangeManagerReceiver(
    mojo::PendingReceiver<network::mojom::NetworkChangeManager> receiver) {
  GetNetworkService()->GetNetworkChangeManager(std::move(receiver));
}

base::RepeatingCallbackList<void(bool)>& GetProcessGoneHandlersList() {
  static base::NoDestructor<base::RepeatingCallbackList<void(bool)>> s_list;
  return *s_list;
}

void OnNetworkServiceProcessGone(bool crashed) {
  // TODO(crbug.com/578652641): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(BrowserThread::CurrentlyOn(BrowserThread::UI));
  CHECK(g_observed_network_service, base::NotFatalUntil::M160);
  CHECK(g_observed_network_service->remote().is_bound(),
        base::NotFatalUntil::M160);
  CHECK(!crashed || !g_observed_network_service->remote().is_connected(),
        base::NotFatalUntil::M160);
  GetProcessGoneHandlersList().Notify(crashed);
}

// Parses the desired granularity of NetLog capturing specified by the command
// line.
net::NetLogCaptureMode GetNetCaptureModeFromCommandLine(
    const base::CommandLine& command_line) {
  std::string_view switch_name = network::switches::kNetLogCaptureMode;

  if (command_line.HasSwitch(switch_name)) {
    std::string value = command_line.GetSwitchValueASCII(switch_name);

    if (value == "HeavilyRedacted") {
      return net::NetLogCaptureMode::kHeavilyRedacted;
    }
    if (value == "Default")
      return net::NetLogCaptureMode::kDefault;
    if (value == "IncludeSensitive")
      return net::NetLogCaptureMode::kIncludeSensitive;
    if (value == "Everything")
      return net::NetLogCaptureMode::kEverything;

    // Warn when using the old command line switches.
    if (value == "IncludeCookiesAndCredentials") {
      LOG(ERROR) << "Deprecated value for --" << switch_name
                 << ". Use IncludeSensitive instead";
      return net::NetLogCaptureMode::kIncludeSensitive;
    }
    if (value == "IncludeSocketBytes") {
      LOG(ERROR) << "Deprecated value for --" << switch_name
                 << ". Use Everything instead";
      return net::NetLogCaptureMode::kEverything;
    }

    LOG(ERROR) << "Unrecognized value for --" << switch_name;
  }

  return net::NetLogCaptureMode::kDefault;
}

net::NetLogFileFormat GetNetLogFileFormatFromCommandLine(
    const base::CommandLine& command_line) {
  std::string_view switch_name = network::switches::kNetLogFileFormat;

  if (!command_line.HasSwitch(switch_name)) {
    return net::NetLogFileFormat::kJson;
  }

  std::string value = command_line.GetSwitchValueASCII(switch_name);
  if (value == "ndjson") {
    return net::NetLogFileFormat::kNdjson;
  }
  if (value != "json") {
    LOG(ERROR) << "Unrecognized value for --" << switch_name;
  }

  return net::NetLogFileFormat::kJson;
}

std::optional<base::TimeDelta> GetNetLogDurationFromCommandLine(
    const base::CommandLine& command_line) {
  std::string_view switch_name = network::switches::kLogNetLogDuration;

  if (!command_line.HasSwitch(switch_name)) {
    return std::nullopt;
  }

  std::string duration_str = command_line.GetSwitchValueASCII(switch_name);
  int duration_sec = 0;
  if (base::StringToInt(duration_str, &duration_sec) && duration_sec > 0) {
    return base::Seconds(duration_sec);
  }

  return std::nullopt;
}
// Parse the maximum file size for the NetLog, if one was specified.
// kNoLimit indicates no, valid, maximum size was specified.
base::StrictNumeric<uint64_t> GetNetLogMaximumFileSizeFromCommandLine(
    const base::CommandLine& command_line) {
  std::string_view switch_name = network::switches::kNetLogMaxSizeMb;

  if (!command_line.HasSwitch(switch_name)) {
    return net::FileNetLogObserver::kNoLimit;
  }

  std::string value = command_line.GetSwitchValueASCII(switch_name);

  if (value.empty()) {
    return net::FileNetLogObserver::kNoLimit;
  }

  // 32 bits for the input is fine, a max size of ~2 PB ought to be enough for
  // anybody.
  uint32_t max_size_megabytes;
  bool valid = base::StringToUint(value, &max_size_megabytes);

  if (!valid) {
    return net::FileNetLogObserver::kNoLimit;
  }

  // Value is currently in megabytes, convert to bytes. 1024*1024 == 2^20 ==
  // left shift by 20 bits
  uint64_t max_size_bytes = uint64_t{max_size_megabytes} << 20;
  return max_size_bytes;
}

}  // namespace

// If this feature is enabled, the Network Service will run on its own thread
// when running in-process; otherwise it will run on the IO thread.
BASE_FEATURE(kNetworkServiceDedicatedThread, base::FEATURE_ENABLED_BY_DEFAULT);

uint64_t GetNetLogMaximumFileSizeFromCommandLineForTesting(  // IN-TEST
    const base::CommandLine& command_line) {
  return GetNetLogMaximumFileSizeFromCommandLine(command_line);
}

net::NetLogFileFormat GetNetLogFileFormatFromCommandLineForTesting(  // IN-TEST
    const base::CommandLine& command_line) {
  return GetNetLogFileFormatFromCommandLine(command_line);
}

class NetworkServiceInstancePrivate {
 public:
  // Opens the specified file, blocking until the file is open. Used to open
  // files specified by net::switches::kLogNetLog or
  // network::switches::kSSLKeyLogFile. Since these arguments can be used to
  // debug startup behavior, asynchronously opening the file on another thread
  // would result in losing data, hence the need for blocking open operations.
  // |file_flags| specifies the flags passed to the base::File constructor call.
  //
  // ThreadRestrictions needs to be able to friend the class/method to allow
  // blocking, but can't friend CONTENT_EXPORT methods, so have it friend
  // NetworkServiceInstancePrivate instead of GetNetworkService().
  static base::File BlockingOpenFile(const base::FilePath& path,
                                     int file_flags) {
    base::ScopedAllowBlocking allow_blocking;
    return base::File(path, file_flags);
  }
};

network::mojom::NetworkService* GetNetworkService() {
  if (!g_observed_network_service) {
    g_observed_network_service =
        new ObservedServiceRemote<network::mojom::NetworkService>;
  }
  if (!g_observed_network_service->remote().is_bound() ||
      !g_observed_network_service->remote().is_connected()) {
    bool service_was_bound = g_observed_network_service->remote().is_bound();
    g_observed_network_service->remote().reset();
    if (GetContentClient()->browser()->IsShuttingDown()) {
      // This happens at system shutdown, since in other scenarios the network
      // process would only be torn down once the message loop stopped running.
      // We don't want to start the network service again so just create message
      // pipe that's not bound to stop consumers from requesting creation of the
      // service.
      auto receiver =
          g_observed_network_service->remote().BindNewPipeAndPassReceiver();
      // Intentionally leak the pipe handle so the remote stays connected.
      std::ignore = receiver.PassPipe().release();
    } else {
      if (!g_force_create_network_service_directly) {
        mojo::PendingReceiver<network::mojom::NetworkService> receiver =
            g_observed_network_service->remote().BindNewPipeAndPassReceiver();
        g_observed_network_service->remote().set_disconnect_handler(
            base::BindOnce(&OnNetworkServiceProcessGone, /*crashed=*/true));
        if (IsInProcessNetworkService()) {
          CreateInProcessNetworkService(std::move(receiver));
        } else {
          if (service_was_bound)
            LOG(ERROR) << "Network service crashed or was terminated, "
                          "restarting service.";
          ServiceProcessHost::Options options;
          options.WithDisplayName(u"Network Service");
          if (g_network_service_crashes_on_next_startup) {
            g_network_service_crashes_on_next_startup = false;
            options.WithExtraCommandLineSwitches(
                {switches::kUtilityImmediateCrashForTesting});
          }
          options.WithObserver(g_observed_network_service->AsWeakObserver());
          ServiceProcessHost::Launch(std::move(receiver), std::move(options));
        }
      } else {
        DCHECK(IsInProcessNetworkService())
            << "If the network service is created directly, the test must not "
               "request an out of process network service.";
        // This should only be reached in unit tests.
        if (BrowserThread::CurrentlyOn(BrowserThread::IO)) {
          CreateNetworkServiceOnIOForTesting(
              g_observed_network_service->remote().BindNewPipeAndPassReceiver(),
              /*completion_event=*/nullptr);
        } else {
          base::WaitableEvent event;
          GetIOThreadTaskRunner({})->PostTask(
              FROM_HERE, base::BindOnce(CreateNetworkServiceOnIOForTesting,
                                        g_observed_network_service->remote()
                                            .BindNewPipeAndPassReceiver(),
                                        base::Unretained(&event)));
          event.Wait();
        }
      }

      delete g_client;  // In case we're recreating the network service.
      g_client = new NetworkServiceClient();

      g_observed_network_service->remote()->SetParams(
          CreateNetworkServiceParams());
      g_client->OnNetworkServiceInitialized(
          g_observed_network_service->remote().get());

      g_network_service_is_responding = false;
      g_observed_network_service->remote().QueryVersion(base::BindOnce(
          [](uint32_t) { g_network_service_is_responding = true; }));

      const base::CommandLine* command_line =
          base::CommandLine::ForCurrentProcess();
      if (command_line->HasSwitch(net::switches::kLogNetLog)) {
        base::FilePath log_path =
            command_line->GetSwitchValuePath(net::switches::kLogNetLog);
        net::NetLogFileFormat file_format =
            GetNetLogFileFormatFromCommandLine(*command_line);
        if (log_path.empty()) {
          log_path = GetContentClient()->browser()->GetNetLogDefaultDirectory();
          if (!log_path.empty()) {
            log_path =
                log_path.Append(file_format == net::NetLogFileFormat::kNdjson
                                    ? FILE_PATH_LITERAL("netlog.jsonl")
                                    : FILE_PATH_LITERAL("netlog.json"));
          }
        }

        base::File file = NetworkServiceInstancePrivate::BlockingOpenFile(
            log_path, base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
        if (!file.IsValid()) {
          LOG(ERROR) << "Failed opening NetLog: " << log_path.value();
        } else {
          g_observed_network_service->remote()->StartNetLog(
              std::move(file),
              GetNetLogMaximumFileSizeFromCommandLine(*command_line),
              GetNetCaptureModeFromCommandLine(*command_line), file_format,
              GetContentClient()->browser()->GetNetLogConstants(),
              GetNetLogDurationFromCommandLine(*command_line));
        }
      }

      base::FilePath ssl_key_log_path;
      if (command_line->HasSwitch(network::switches::kSSLKeyLogFile)) {
        UMA_HISTOGRAM_ENUMERATION(kSSLKeyLogFileHistogram,
                                  SSLKeyLogFileAction::kSwitchFound);
        ssl_key_log_path =
            command_line->GetSwitchValuePath(network::switches::kSSLKeyLogFile);
        LOG_IF(WARNING, ssl_key_log_path.empty())
            << "ssl-key-log-file argument missing";
      } else {
        std::unique_ptr<base::Environment> env(base::Environment::Create());
        std::optional<std::string> env_str = env->GetVar("SSLKEYLOGFILE");
        if (env_str.has_value()) {
          UMA_HISTOGRAM_ENUMERATION(kSSLKeyLogFileHistogram,
                                    SSLKeyLogFileAction::kEnvVarFound);
#if BUILDFLAG(IS_WIN)
          // base::Environment returns environment variables in UTF-8 on
          // Windows.
          ssl_key_log_path = base::FilePath(base::UTF8ToWide(*env_str));
#else
          ssl_key_log_path = base::FilePath(*env_str);
#endif
        }
      }

      if (!ssl_key_log_path.empty()) {
        base::File file = NetworkServiceInstancePrivate::BlockingOpenFile(
            ssl_key_log_path,
            base::File::FLAG_OPEN_ALWAYS | base::File::FLAG_APPEND);
        if (!file.IsValid()) {
          LOG(ERROR) << "Failed opening SSL key log file: "
                     << ssl_key_log_path.value();
        } else {
          UMA_HISTOGRAM_ENUMERATION(kSSLKeyLogFileHistogram,
                                    SSLKeyLogFileAction::kLogFileEnabled);
          g_observed_network_service->remote()->SetSSLKeyLogFile(
              std::move(file));
        }
      }

      GetContentClient()->browser()->OnNetworkServiceCreated(
          g_observed_network_service->remote().get());
    }
  }
  return g_observed_network_service->remote().get();
}

base::CallbackListSubscription RegisterNetworkServiceProcessGoneHandler(
    NetworkServiceProcessGoneHandler handler) {
  CHECK(BrowserThread::CurrentlyOn(BrowserThread::UI),
        base::NotFatalUntil::M160);
  CHECK(!handler.is_null(), base::NotFatalUntil::M160);

  return GetProcessGoneHandlersList().Add(std::move(handler));
}

void AddNetworkServiceProcessObserver(NetworkServiceProcessObserver* observer) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  if (!g_observed_network_service) {
    g_observed_network_service =
        new ObservedServiceRemote<network::mojom::NetworkService>;
  }
  g_observed_network_service->AddObserver(observer);
}

void RemoveNetworkServiceProcessObserver(
    NetworkServiceProcessObserver* observer) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  if (!g_observed_network_service) {
    return;
  }
  g_observed_network_service->RemoveObserver(observer);
}

#if BUILDFLAG(IS_CHROMEOS)
net::NetworkChangeNotifier* GetNetworkChangeNotifier() {
  return BrowserMainLoop::GetInstance()->network_change_notifier();
}
#endif

void FlushNetworkServiceInstanceForTesting() {
  CHECK(BrowserThread::CurrentlyOn(BrowserThread::UI),
        base::NotFatalUntil::M160);

  if (g_observed_network_service) {
    g_observed_network_service->remote().FlushForTesting();  // IN-TEST
  }
}

network::NetworkConnectionTracker* GetNetworkConnectionTracker() {
  CHECK(!BrowserThread::IsThreadInitialized(BrowserThread::UI) ||
            BrowserThread::CurrentlyOn(BrowserThread::UI),
        base::NotFatalUntil::M160);
  if (!g_network_connection_tracker) {
    g_network_connection_tracker = new network::NetworkConnectionTracker(
        base::BindRepeating(&BindNetworkChangeManagerReceiver));
  }
  return g_network_connection_tracker;
}

void GetNetworkConnectionTrackerFromUIThread(
    base::OnceCallback<void(network::NetworkConnectionTracker*)> callback) {
  GetUIThreadTaskRunner({base::TaskPriority::BEST_EFFORT})
      ->PostTaskAndReplyWithResult(FROM_HERE,
                                   base::BindOnce(&GetNetworkConnectionTracker),
                                   std::move(callback));
}

network::NetworkConnectionTrackerAsyncGetter
CreateNetworkConnectionTrackerAsyncGetter() {
  return base::BindRepeating(&content::GetNetworkConnectionTrackerFromUIThread);
}

void SetNetworkConnectionTrackerForTesting(
    network::NetworkConnectionTracker* network_connection_tracker) {
  CHECK(!BrowserThread::IsThreadInitialized(BrowserThread::UI) ||
            BrowserThread::CurrentlyOn(BrowserThread::UI),
        base::NotFatalUntil::M160);
  if (g_network_connection_tracker != network_connection_tracker) {
    CHECK(!g_network_connection_tracker || !network_connection_tracker,
          base::NotFatalUntil::M160);
    g_network_connection_tracker = network_connection_tracker;
  }
}

const scoped_refptr<base::SequencedTaskRunner>& GetNetworkTaskRunner() {
  CHECK(IsInProcessNetworkService(), base::NotFatalUntil::M160);
  return GetNetworkTaskRunnerStorage();
}

void ForceCreateNetworkServiceDirectlyForTesting() {
  ForceInProcessNetworkService();
  g_force_create_network_service_directly = true;
}

void SetNetworkServiceCrashOnNextStartupImplForTesting() {
  g_network_service_crashes_on_next_startup = true;
}

void ResetNetworkServiceForTesting() {
  ShutDownNetworkService();
  delete g_observed_network_service;
  g_observed_network_service = nullptr;
}

void ShutDownNetworkService() {
  // Reset the remote but preserve the ObservedServiceRemote (and its observer
  // hub) so that observers registered via AddNetworkServiceProcessObserver()
  // survive across RestartNetworkService() calls.
  if (g_observed_network_service) {
    g_observed_network_service->remote().reset();
  }
  delete g_client;
  g_client = nullptr;
  if (auto& task_runner = GetNetworkTaskRunnerStorage()) {
    task_runner->PostTask(
        FROM_HERE, base::BindOnce(&DestroyInProcessNetworkServiceOnThread));
    task_runner.reset();
  }
}

void StopNetworkServiceDedicatedThread() {
  CHECK(!BrowserThread::IsThreadInitialized(BrowserThread::UI) ||
        BrowserThread::CurrentlyOn(BrowserThread::UI));
  if (g_dedicated_thread_state == DedicatedThreadState::kRunning) {
    CHECK(!GetNetworkTaskRunnerStorage());
    // Destroying the `base::Thread` stops and joins it.
    GetNetworkServiceDedicatedThreadStorage().reset();
    g_dedicated_thread_state = DedicatedThreadState::kStopped;
  }
}

void RestartNetworkService() {
  ShutDownNetworkService();
  GetNetworkService();
  OnNetworkServiceProcessGone(/*crashed=*/false);
}

namespace {

cert_verifier::mojom::CertVerifierServiceFactory*
    g_cert_verifier_service_factory_for_testing = nullptr;

std::unique_ptr<cert_verifier::CertVerifierServiceFactoryImpl>&
GetCertVerifierServiceFactoryImplStorage() {
  CHECK(!BrowserThread::IsThreadInitialized(BrowserThread::UI) ||
            BrowserThread::CurrentlyOn(BrowserThread::UI),
        base::NotFatalUntil::M160);
  static base::SequenceLocalStorageSlot<
      std::unique_ptr<cert_verifier::CertVerifierServiceFactoryImpl>>
      service_factory_slot;
  return service_factory_slot.GetOrCreateValue();
}

void RunInProcessCertVerifierServiceFactory(
    mojo::PendingReceiver<cert_verifier::mojom::CertVerifierServiceFactory>
        receiver) {
  GetCertVerifierServiceFactoryImplStorage() =
      std::make_unique<cert_verifier::CertVerifierServiceFactoryImpl>(
          std::move(receiver));
}

// Owns the CertVerifierServiceFactory used by the browser.
// Lives on the UI thread.
mojo::Remote<cert_verifier::mojom::CertVerifierServiceFactory>&
GetCertVerifierServiceFactoryRemoteStorage() {
  static base::SequenceLocalStorageSlot<
      mojo::Remote<cert_verifier::mojom::CertVerifierServiceFactory>>
      cert_verifier_service_factory_remote;
  return cert_verifier_service_factory_remote.GetOrCreateValue();
}

}  // namespace

// Returns a pointer to a CertVerifierServiceFactory usable on the UI thread.
cert_verifier::mojom::CertVerifierServiceFactory*
GetCertVerifierServiceFactory() {
  CHECK(!BrowserThread::IsThreadInitialized(BrowserThread::UI) ||
            BrowserThread::CurrentlyOn(BrowserThread::UI),
        base::NotFatalUntil::M160);
  if (g_cert_verifier_service_factory_for_testing)
    return g_cert_verifier_service_factory_for_testing;

  mojo::Remote<cert_verifier::mojom::CertVerifierServiceFactory>&
      factory_remote_storage = GetCertVerifierServiceFactoryRemoteStorage();
  if (!factory_remote_storage.is_bound() ||
      !factory_remote_storage.is_connected()) {
    factory_remote_storage.reset();
    RunInProcessCertVerifierServiceFactory(
        factory_remote_storage.BindNewPipeAndPassReceiver());
  }
  return factory_remote_storage.get();
}

mojo::Remote<cert_verifier::mojom::CertVerifierServiceFactory>&
GetCertVerifierServiceFactoryRemoteForTesting() {
  CHECK(BrowserThread::CurrentlyOn(BrowserThread::UI));

  // The Remote isn't used if g_cert_verifier_service_factory_for_testing is
  // registered, so any test trying to do both is doing something wrong.
  CHECK(!g_cert_verifier_service_factory_for_testing);

  return GetCertVerifierServiceFactoryRemoteStorage();
}

cert_verifier::CertVerifierServiceFactoryImpl*
GetCertVerifierServiceFactoryForTesting() {
  // The same comment about CHECK(!g_cert_verifier_service_factory_for_testing)
  // from GetCertVerifierServiceFactoryRemoteForTesting() applies here, but
  // since this method could be called on the IO thread, it is not CHECKed here.

  // TODO(crbug.com/40693524): This depends on the cert verifier service
  // and the network service both being in the same process as the unit test.
  // The network service is taken care of by `UnitTestTestSuite` calling
  // `ForceCreateNetworkServiceDirectlyForTesting()`, but if the cert verifier
  // service is moved to a separate process as well, something similar will
  // need to be done for that to be testable.
  return GetCertVerifierServiceFactoryImplStorage().get();
}

network::mojom::CertVerifierServiceRemoteParamsPtr GetCertVerifierParams(
    cert_verifier::mojom::CertVerifierCreationParamsPtr
        cert_verifier_creation_params) {
  return GetCertVerifierParamsWithUpdater(
      std::move(cert_verifier_creation_params), mojo::NullReceiver());
}

network::mojom::CertVerifierServiceRemoteParamsPtr
GetCertVerifierParamsWithUpdater(
    cert_verifier::mojom::CertVerifierCreationParamsPtr
        cert_verifier_creation_params,
    mojo::PendingReceiver<cert_verifier::mojom::CertVerifierServiceUpdater>
        cert_verifier_updater_remote) {
  mojo::PendingRemote<cert_verifier::mojom::CertVerifierService>
      cert_verifier_remote;
  mojo::PendingReceiver<cert_verifier::mojom::CertVerifierServiceClient>
      cert_verifier_client;

  GetCertVerifierServiceFactory()->GetNewCertVerifier(
      cert_verifier_remote.InitWithNewPipeAndPassReceiver(),
      std::move(cert_verifier_updater_remote),
      cert_verifier_client.InitWithNewPipeAndPassRemote(),
      std::move(cert_verifier_creation_params));

  return network::mojom::CertVerifierServiceRemoteParams::New(
      std::move(cert_verifier_remote), std::move(cert_verifier_client));
}

void SetCertVerifierServiceFactoryForTesting(
    cert_verifier::mojom::CertVerifierServiceFactory* service_factory) {
  g_cert_verifier_service_factory_for_testing = service_factory;
}

void PopulateHttpCacheDirectories(
    network::mojom::NetworkContextParams* params) {
  CHECK(params);
  // An empty path would turn the appends below into CWD-relative paths, and
  // the caller treats a non-empty `http_cache_directory` as a valid one.
  if (!params->http_cache_enabled || !params->file_paths ||
      !params->file_paths->http_cache_directory ||
      params->file_paths->http_cache_directory->path().empty()) {
    return;
  }

  const base::FilePath cache_parent =
      params->file_paths->http_cache_directory->path();

  if (!params->file_paths->no_vary_search_directory.has_value()) {
    params->file_paths->no_vary_search_directory =
        cache_parent.Append(kNoVarySearchDirectoryName);
  }

  if (!params->file_paths->logical_invalidation_directory.has_value()) {
    params->file_paths->logical_invalidation_directory =
        cache_parent.Append(kLogicalInvalidationDirectoryName);
  }

  params->file_paths->http_cache_directory =
      cache_parent.Append(kCacheDataDirectoryName);
}

void CreateNetworkContextInNetworkService(
    mojo::PendingReceiver<network::mojom::NetworkContext> context,
    network::mojom::NetworkContextParamsPtr params) {
  TRACE_EVENT0("loading", "CreateNetworkContextInNetworkService");
  CHECK(!BrowserThread::IsThreadInitialized(BrowserThread::UI) ||
            BrowserThread::CurrentlyOn(BrowserThread::UI),
        base::NotFatalUntil::M160);

  PopulateHttpCacheDirectories(params.get());

  const bool has_valid_http_cache_path =
      params->http_cache_enabled && params->file_paths &&
      params->file_paths->http_cache_directory &&
      !params->file_paths->http_cache_directory->path().empty();
  const bool brokering_is_enabled =
      IsOutOfProcessNetworkService() &&
      base::FeatureList::IsEnabled(
          features::kBrokerFileOperationsOnDiskCacheInNetworkService);
  if (has_valid_http_cache_path && brokering_is_enabled) {
    mojo::MakeSelfOwnedReceiver(
        std::make_unique<HttpCacheBackendFileOperationsFactory>(
            params->file_paths->http_cache_directory->path()),
        params->http_cache_file_operations_factory
            .InitWithNewPipeAndPassReceiver());
  }

#if BUILDFLAG(IS_ANDROID)
  // On Android, if a cookie_manager pending receiver was passed then migration
  // should not be attempted as the cookie file is already being accessed by the
  // browser instance.
  if (params->cookie_manager) {
    if (params->file_paths) {
      // No migration should ever be attempted under this configuration.
      CHECK(!params->file_paths->unsandboxed_data_path,
            base::NotFatalUntil::M160);
    }
    CreateNetworkContextInternal(
        std::move(context), std::move(params),
        SandboxGrantResult::kDidNotAttemptToGrantSandboxAccess);
    return;
  }

  // Note: This logic is duplicated from MaybeGrantAccessToDataPath to this fast
  // path. This should be kept in sync if there are any changes to the logic.
  SandboxGrantResult grant_result = SandboxGrantResult::kNoMigrationRequested;
  if (!params->file_paths) {
    // No file paths (e.g. in-memory context) so nothing to do.
    grant_result = SandboxGrantResult::kDidNotAttemptToGrantSandboxAccess;
  } else {
    // If no `unsandboxed_data_path` is supplied, it means this is network
    // context has been created by Android Webview, which does not understand
    // the concept of `unsandboxed_data_path`. In this case, `data_directory`
    // should always be used, if present.
    if (!params->file_paths->unsandboxed_data_path)
      grant_result = SandboxGrantResult::kDidNotAttemptToGrantSandboxAccess;
  }
  // Create network context immediately without thread hops.
  CreateNetworkContextInternal(std::move(context), std::move(params),
                               grant_result);
#else
  if (base::FeatureList::IsEnabled(
          network::features::kCreateNetworkContextNonBlocking)) {
    // This might recreate g_client if the network service needed to be
    // restarted.
    GetNetworkService();
    MaybeInitializeSocketBrokers(params.get());
    mojo::PendingRemote<network::mojom::NetworkContextCreator> context_creator;
    GetNetworkService()->BindNetworkContextCreator(
        context_creator.InitWithNewPipeAndPassReceiver());
    GrantSandboxAccessAndCreateNetworkContextOnThreadPool(
        std::move(context_creator), std::move(context), std::move(params));
    return;
  }
  // Restrict disk access to a certain path (on another thread) and continue
  // with network context creation.
  GrantSandboxAccessOnThreadPool(
      std::move(params),
      base::BindOnce(&CreateNetworkContextInternal, std::move(context)));
#endif  // BUILDFLAG(IS_ANDROID)
}

#if BUILDFLAG(IS_ANDROID)
base::ScopedClosureRunner
CreateNetworkServiceBigCoreAffinityControllerForTesting(
    base::RepeatingCallback<void(bool can_run)> set_can_run_on_big_core,
    std::vector<uint64_t> max_frequencies) {
  auto controller = std::make_unique<NetworkServiceBigCoreAffinityController>(
      std::move(set_can_run_on_big_core),
      base::BindRepeating(
          [](const std::vector<uint64_t>& freqs) { return freqs; },
          std::move(max_frequencies)));
  controller->Initialize();
  return base::ScopedClosureRunner(
      base::BindOnce(&NetworkServiceBigCoreAffinityController::Shutdown,
                     std::move(controller)));
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace content
