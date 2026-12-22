// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/network_service_instance_impl.h"

#include <stdint.h>

#include <optional>

#include "base/command_line.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/common/content_client.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_content_browser_client.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/http/http_cache.h"
#include "net/log/file_net_log_observer.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/cert_verifier/public/mojom/cert_verifier_service_factory.mojom.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/originating_process_id.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/cpp/transferable_directory.h"
#include "services/network/public/mojom/net_log.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include <memory>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/threading/platform_thread.h"
#include "components/performance_manager/scenario_api/performance_scenario_test_support.h"
#include "components/performance_manager/scenario_api/performance_scenarios.h"
#include "content/public/test/test_utils.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace content {

namespace {

// A leaky class that overrides Content Browser Client to say that shutdown has
// started.
class EarlyShutdownTestContentBrowserClient : public TestContentBrowserClient {
 public:
  static EarlyShutdownTestContentBrowserClient* GetInstance() {
    static base::NoDestructor<EarlyShutdownTestContentBrowserClient> instance;
    return instance.get();
  }

 private:
  bool IsShuttingDown() override { return true; }
};

}  // namespace

// This test exists as a regression test for https://crbug.com/1369808.
class NetworkServiceShutdownRaceTest : public testing::TestWithParam<bool> {
 public:
  NetworkServiceShutdownRaceTest() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeature(
          network::features::kCreateNetworkContextNonBlocking);
    } else {
      feature_list_.InitAndDisableFeature(
          network::features::kCreateNetworkContextNonBlocking);
    }
  }

  NetworkServiceShutdownRaceTest(const NetworkServiceShutdownRaceTest&) =
      delete;
  NetworkServiceShutdownRaceTest& operator=(
      const NetworkServiceShutdownRaceTest&) = delete;

 protected:
  // Trigger a NetworkContext creation using default parameters. This posts a
  // background thread with a reply to the UI thread. This reply will race
  // shutdown.
  void CreateNetworkContext() {
    mojo::Remote<network::mojom::NetworkContext> network_context;
    network::mojom::NetworkContextParamsPtr context_params =
        network::mojom::NetworkContextParams::New();
    context_params->cert_verifier_params = GetCertVerifierParams(
        cert_verifier::mojom::CertVerifierCreationParams::New());
    CreateNetworkContextInNetworkService(
        network_context.BindNewPipeAndPassReceiver(),
        std::move(context_params));
  }

 private:
  BrowserTaskEnvironment task_environment_{BrowserTaskEnvironment::IO_MAINLOOP};
  base::test::ScopedFeatureList feature_list_;
};

// This should not crash.
TEST_P(NetworkServiceShutdownRaceTest, CreateNetworkContextDuringShutdown) {
  // Set browser as shutting down. Note: this never gets reset back to the old
  // client and will intentionally leak, because the pending UI tasks that cause
  // issue 1369808 are run after the test fixture has been completely torn down,
  // and require IsShuttingDown() to still return true at that point to
  // reproduce the bug.
  std::ignore = SetBrowserClientForTesting(
      EarlyShutdownTestContentBrowserClient::GetInstance());
  // Trigger the network context creation.
  CreateNetworkContext();
}

INSTANTIATE_TEST_SUITE_P(All, NetworkServiceShutdownRaceTest, testing::Bool());

TEST(NetworkServiceInstanceImplParseCommandLineTest,
     ParseNetLogMaximumFileNoSwitch) {
  base::CommandLine command_line{base::CommandLine::NO_PROGRAM};
  EXPECT_EQ(GetNetLogMaximumFileSizeFromCommandLineForTesting(command_line),
            std::numeric_limits<uint64_t>::max());
}

TEST(NetworkServiceInstanceImplParseCommandLineTest,
     ParseNetLogMaximumFileSizeZero) {
  base::CommandLine command_line{base::CommandLine::NO_PROGRAM};
  command_line.AppendSwitchASCII("net-log-max-size-mb", "0");
  EXPECT_EQ(GetNetLogMaximumFileSizeFromCommandLineForTesting(command_line),
            0u);
}

TEST(NetworkServiceInstanceImplParseCommandLineTest,
     ParseNetLogMaximumFileSizeSmall) {
  base::CommandLine command_line{base::CommandLine::NO_PROGRAM};
  command_line.AppendSwitchASCII("net-log-max-size-mb", "42");
  EXPECT_EQ(GetNetLogMaximumFileSizeFromCommandLineForTesting(command_line),
            42u * 1024 * 1024);
}

// Regression test for <https://crbug.com/352496169>.
TEST(NetworkServiceInstanceImplParseCommandLineTest,
     ParseNetLogMaximumFileSizeLargeButInRange) {
  constexpr uint64_t kTestCases[] = {
      1 << 12,
      std::numeric_limits<uint32_t>::max(),
  };

  for (uint64_t test_case : kTestCases) {
    base::CommandLine command_line{base::CommandLine::NO_PROGRAM};
    command_line.AppendSwitchASCII("net-log-max-size-mb",
                                   base::NumberToString(test_case));
    EXPECT_EQ(GetNetLogMaximumFileSizeFromCommandLineForTesting(command_line),
              test_case * 1024 * 1024);
  }
}

TEST(NetworkServiceInstanceImplParseCommandLineTest,
     ParseNetLogMaximumFileSizeTooLarge) {
  constexpr uint64_t kTooLarge =
      uint64_t{std::numeric_limits<uint32_t>::max()} + 1;
  base::CommandLine command_line{base::CommandLine::NO_PROGRAM};
  command_line.AppendSwitchASCII("net-log-max-size-mb",
                                 base::NumberToString(kTooLarge));
  EXPECT_EQ(GetNetLogMaximumFileSizeFromCommandLineForTesting(command_line),
            std::numeric_limits<uint64_t>::max());
}

TEST(NetworkServiceInstanceImplParseCommandLineTest,
     ParseNetLogMaximumFileSizeNotNumeric) {
  constexpr std::string_view kTestCases[] = {"",    " ",     "-", "-0",
                                             "-42", "hello", "\a"};
  for (std::string_view test_case : kTestCases) {
    SCOPED_TRACE(testing::Message() << "Test case: " << test_case);
    base::CommandLine command_line{base::CommandLine::NO_PROGRAM};
    command_line.AppendSwitchASCII("net-log-max-size-mb", test_case);
    EXPECT_EQ(GetNetLogMaximumFileSizeFromCommandLineForTesting(command_line),
              std::numeric_limits<uint64_t>::max());
  }
}

TEST(NetworkServiceInstanceImplParseCommandLineTest,
     ParseNetLogFileFormatNoSwitch) {
  base::CommandLine command_line{base::CommandLine::NO_PROGRAM};
  EXPECT_EQ(GetNetLogFileFormatFromCommandLineForTesting(command_line),
            net::NetLogFileFormat::kJson);
}

TEST(NetworkServiceInstanceImplParseCommandLineTest,
     ParseNetLogFileFormatJson) {
  base::CommandLine command_line{base::CommandLine::NO_PROGRAM};
  command_line.AppendSwitchASCII("net-log-file-format", "json");
  EXPECT_EQ(GetNetLogFileFormatFromCommandLineForTesting(command_line),
            net::NetLogFileFormat::kJson);
}

TEST(NetworkServiceInstanceImplParseCommandLineTest,
     ParseNetLogFileFormatNdjson) {
  base::CommandLine command_line{base::CommandLine::NO_PROGRAM};
  command_line.AppendSwitchASCII("net-log-file-format", "ndjson");
  EXPECT_EQ(GetNetLogFileFormatFromCommandLineForTesting(command_line),
            net::NetLogFileFormat::kNdjson);
}

TEST(NetworkServiceInstanceImplParseCommandLineTest,
     ParseNetLogFileFormatInvalid) {
  base::CommandLine command_line{base::CommandLine::NO_PROGRAM};
  command_line.AppendSwitchASCII("net-log-file-format", "invalid");
  EXPECT_EQ(GetNetLogFileFormatFromCommandLineForTesting(command_line),
            net::NetLogFileFormat::kJson);
}

class NetworkServiceCacheDirectoriesTest : public testing::Test {
 protected:
  network::mojom::NetworkContextParamsPtr MakeCacheParams() {
    auto params = network::mojom::NetworkContextParams::New();
    params->http_cache_enabled = true;
    params->file_paths = network::mojom::NetworkContextFilePaths::New();
    params->file_paths->http_cache_directory =
        network::TransferableDirectory(cache_dir_);
    return params;
  }

  const base::FilePath cache_dir_{FILE_PATH_LITERAL("Cache")};
};

TEST_F(NetworkServiceCacheDirectoriesTest, PopulatesUnsetDirectories) {
  network::mojom::NetworkContextParamsPtr params = MakeCacheParams();

  PopulateHttpCacheDirectories(params.get());

  EXPECT_EQ(cache_dir_.Append(kCacheDataDirectoryName),
            params->file_paths->http_cache_directory->path());
  ASSERT_TRUE(params->file_paths->no_vary_search_directory.has_value());
  EXPECT_EQ(cache_dir_.Append(kNoVarySearchDirectoryName),
            params->file_paths->no_vary_search_directory->path());
  ASSERT_TRUE(params->file_paths->logical_invalidation_directory.has_value());
  EXPECT_EQ(cache_dir_.Append(kLogicalInvalidationDirectoryName),
            params->file_paths->logical_invalidation_directory->path());
}

TEST_F(NetworkServiceCacheDirectoriesTest, PopulatedDirectoriesAreSiblings) {
  network::mojom::NetworkContextParamsPtr params = MakeCacheParams();

  PopulateHttpCacheDirectories(params.get());

  const base::FilePath parent =
      params->file_paths->http_cache_directory->path().DirName();
  EXPECT_EQ(parent,
            params->file_paths->no_vary_search_directory->path().DirName());
  EXPECT_EQ(
      parent,
      params->file_paths->logical_invalidation_directory->path().DirName());
}

TEST_F(NetworkServiceCacheDirectoriesTest, KeepsDirectoriesSetByEmbedder) {
  // Siblings of the cache directory: network_sandbox.cc CHECK_EQs that
  // relationship, so an embedder cannot legally supply anything else.
  const base::FilePath custom_no_vary_search =
      cache_dir_.Append(FILE_PATH_LITERAL("custom_no_vary_search"));
  const base::FilePath custom_logical_invalidation =
      cache_dir_.Append(FILE_PATH_LITERAL("custom_logical_invalidation"));

  network::mojom::NetworkContextParamsPtr params = MakeCacheParams();
  params->file_paths->no_vary_search_directory =
      network::TransferableDirectory(custom_no_vary_search);
  params->file_paths->logical_invalidation_directory =
      network::TransferableDirectory(custom_logical_invalidation);

  PopulateHttpCacheDirectories(params.get());

  EXPECT_EQ(custom_no_vary_search,
            params->file_paths->no_vary_search_directory->path());
  EXPECT_EQ(custom_logical_invalidation,
            params->file_paths->logical_invalidation_directory->path());
}

TEST_F(NetworkServiceCacheDirectoriesTest, NoDirectoriesWhenCacheDisabled) {
  network::mojom::NetworkContextParamsPtr params = MakeCacheParams();
  params->http_cache_enabled = false;

  PopulateHttpCacheDirectories(params.get());

  EXPECT_EQ(cache_dir_, params->file_paths->http_cache_directory->path());
  EXPECT_EQ(params->file_paths->no_vary_search_directory, std::nullopt);
  EXPECT_EQ(params->file_paths->logical_invalidation_directory, std::nullopt);
}

TEST_F(NetworkServiceCacheDirectoriesTest, NoDirectoriesWhenCacheInMemory) {
  network::mojom::NetworkContextParamsPtr params = MakeCacheParams();
  params->file_paths->http_cache_directory.reset();

  PopulateHttpCacheDirectories(params.get());

  EXPECT_EQ(params->file_paths->no_vary_search_directory, std::nullopt);
  EXPECT_EQ(params->file_paths->logical_invalidation_directory, std::nullopt);
}

// An empty path must stay empty. Appending to it would hand the network
// service CWD-relative directories, and would flip the caller's own
// `!http_cache_directory->path().empty()` validity check from false to true.
TEST_F(NetworkServiceCacheDirectoriesTest, NoDirectoriesWhenCachePathEmpty) {
  network::mojom::NetworkContextParamsPtr params = MakeCacheParams();
  params->file_paths->http_cache_directory =
      network::TransferableDirectory(base::FilePath());

  PopulateHttpCacheDirectories(params.get());

  EXPECT_TRUE(params->file_paths->http_cache_directory->path().empty());
  EXPECT_EQ(params->file_paths->no_vary_search_directory, std::nullopt);
  EXPECT_EQ(params->file_paths->logical_invalidation_directory, std::nullopt);
}

class NetworkServiceHttpCacheEarlyInitTest : public testing::Test {
 public:
  NetworkServiceHttpCacheEarlyInitTest() = default;

 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    cache_path_ = temp_dir_.GetPath().AppendASCII("cache");
  }

  void CreateNetworkContext(bool enable_early_init,
                            std::optional<bool> check_disk) {
    if (enable_early_init) {
      feature_list_.InitAndEnableFeatureWithParameters(
          net::kHttpCacheInitializeDiskCacheBackendEarly,
          {{"check_disk", *check_disk ? "true" : "false"}});
    } else {
      feature_list_.InitAndDisableFeature(
          net::kHttpCacheInitializeDiskCacheBackendEarly);
    }

    network::mojom::NetworkContextParamsPtr context_params =
        network::mojom::NetworkContextParams::New();
    context_params->file_paths = network::mojom::NetworkContextFilePaths::New();
    context_params->file_paths->http_cache_directory =
        network::TransferableDirectory(cache_path_);
    context_params->cert_verifier_params = GetCertVerifierParams(
        cert_verifier::mojom::CertVerifierCreationParams::New());

    CreateNetworkContextInNetworkService(
        network_context_.BindNewPipeAndPassReceiver(),
        std::move(context_params));

    // Await cache initialization.
    task_environment_.RunUntilIdle();
    disk_cache::FlushCacheThreadForTesting();
  }

  void MakeRequest() {
    net::test_server::EmbeddedTestServer test_server;
    test_server.AddDefaultHandlers(
        base::FilePath(FILE_PATH_LITERAL("content/test/data")));
    ASSERT_TRUE(test_server.Start());

    mojo::Remote<network::mojom::URLLoaderFactory> loader_factory;
    network::mojom::URLLoaderFactoryParamsPtr params =
        network::mojom::URLLoaderFactoryParams::New();
    params->process_id = network::OriginatingProcessId::browser();
    network_context_->CreateURLLoaderFactory(
        loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

    auto request = std::make_unique<network::ResourceRequest>();
    request->url = test_server.GetURL("/echo");

    auto loader = network::SimpleURLLoader::Create(
        std::move(request),
        net::DefineNetworkTrafficAnnotation("test", "test"));
    loader->DownloadToString(
        loader_factory.get(),
        base::BindOnce([](std::optional<std::string> body) {}), 1024);
    task_environment_.RunUntilIdle();
    disk_cache::FlushCacheThreadForTesting();
  }

  bool CacheExists() {
    // See HttpCache::DefaultBackend::HasExistingFileToLoad() for detail.
#if !BUILDFLAG(IS_ANDROID)
    if (!base::DirectoryExists(cache_path_)) {
      return false;
    }
    base::FileEnumerator enumerator(cache_path_, true,
                                    base::FileEnumerator::FILES);
    return !enumerator.Next().empty();
#else
    return base::DirectoryExists(cache_path_);
#endif
  }

  BrowserTaskEnvironment task_environment_{BrowserTaskEnvironment::IO_MAINLOOP};
  base::ScopedTempDir temp_dir_;
  base::FilePath cache_path_;
  base::test::ScopedFeatureList feature_list_;
  mojo::Remote<network::mojom::NetworkContext> network_context_;
};

TEST_F(NetworkServiceHttpCacheEarlyInitTest, EarlyInitDisabled) {
  ASSERT_FALSE(CacheExists());
  CreateNetworkContext(/*enable_early_init=*/false,
                       /*check_disk=*/std::nullopt);
  EXPECT_FALSE(CacheExists());
  MakeRequest();
  EXPECT_TRUE(CacheExists());
}

TEST_F(NetworkServiceHttpCacheEarlyInitTest, EarlyInitEnabledCheckDiskTrue) {
  ASSERT_FALSE(CacheExists());
  CreateNetworkContext(/*enable_early_init=*/true, /*check_disk=*/true);
  EXPECT_FALSE(CacheExists());
  MakeRequest();
  EXPECT_TRUE(CacheExists());
}

TEST_F(NetworkServiceHttpCacheEarlyInitTest, EarlyInitEnabledCheckDiskFalse) {
  ASSERT_FALSE(CacheExists());
  CreateNetworkContext(/*enable_early_init=*/true, /*check_disk=*/false);
  EXPECT_TRUE(CacheExists());
}

#if BUILDFLAG(IS_ANDROID)
namespace {

class DeferredStartupContentBrowserClient : public TestContentBrowserClient {
 public:
  void PostAfterStartupTask(
      const base::Location& from_here,
      const scoped_refptr<base::SequencedTaskRunner>& task_runner,
      base::OnceClosure task) override {
    pending_from_here_ = from_here;
    pending_task_runner_ = task_runner;
    pending_task_ = std::move(task);
  }

  void CompleteStartup() {
    ASSERT_TRUE(pending_task_);
    pending_task_runner_->PostTask(pending_from_here_,
                                   std::move(pending_task_));
    pending_task_runner_.reset();
  }

 private:
  base::Location pending_from_here_;
  scoped_refptr<base::SequencedTaskRunner> pending_task_runner_;
  base::OnceClosure pending_task_;
};

}  // namespace

class NetworkServiceBigCoreAffinityTest : public testing::Test {
 protected:
  void SetUp() override {
    scenario_helper_ =
        performance_scenarios::PerformanceScenarioTestHelper::Create();
    ASSERT_TRUE(scenario_helper_);
    fake_frequencies_ = {1950, 1950, 1950, 2600, 2600, 2600, 2600, 2910};
    base::SetMaxFrequencyPerProcessorOverrideForTesting(&fake_frequencies_);
  }

  void TearDown() override {
    base::SetMaxFrequencyPerProcessorOverrideForTesting(nullptr);
  }

  base::ScopedClosureRunner CreateController() {
    return CreateNetworkServiceBigCoreAffinityControllerForTesting(
        base::BindRepeating([](std::vector<bool>* calls,
                               bool can_run) { calls->push_back(can_run); },
                            base::Unretained(&affinity_calls_)),
        fake_frequencies_);
  }

  void FlushNotifications() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  bool IsExcludeBigCoreAffinityTrialActive() const {
    base::FieldTrial* trial =
        base::FeatureList::GetFieldTrial(kNetworkServiceExcludeBigCoreAffinity);
    EXPECT_NE(trial, nullptr);
    return trial && base::FieldTrialList::IsTrialActive(trial->trial_name());
  }

  BrowserTaskEnvironment task_environment_;
  std::unique_ptr<performance_scenarios::PerformanceScenarioTestHelper>
      scenario_helper_;
  std::vector<uint64_t> fake_frequencies_;
  std::vector<bool> affinity_calls_;
};

TEST_F(NetworkServiceBigCoreAffinityTest, DisabledByDefaultIsNoop) {
  base::ScopedClosureRunner controller = CreateController();

  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  FlushNotifications();

  EXPECT_TRUE(affinity_calls_.empty());
}

TEST_F(NetworkServiceBigCoreAffinityTest, NoScenarioObserverListIsNoop) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kNetworkServiceExcludeBigCoreAffinity, {});
  ASSERT_FALSE(IsExcludeBigCoreAffinityTrialActive());
  scenario_helper_.reset();

  base::ScopedClosureRunner controller = CreateController();

  EXPECT_TRUE(affinity_calls_.empty());
  EXPECT_FALSE(IsExcludeBigCoreAffinityTrialActive());
}

TEST_F(NetworkServiceBigCoreAffinityTest, IneligibleTopologyIsNoop) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kNetworkServiceExcludeBigCoreAffinity, {});
  ASSERT_FALSE(IsExcludeBigCoreAffinityTrialActive());
  fake_frequencies_ = {1000, 1000, 1000, 1000, 2000, 2000, 2000, 2000};
  base::ScopedClosureRunner controller = CreateController();

  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  FlushNotifications();

  EXPECT_TRUE(affinity_calls_.empty());
  EXPECT_FALSE(IsExcludeBigCoreAffinityTrialActive());
}

TEST_F(NetworkServiceBigCoreAffinityTest, MultipleBigCoresIsNoop) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kNetworkServiceExcludeBigCoreAffinity, {});
  ASSERT_FALSE(IsExcludeBigCoreAffinityTrialActive());
  fake_frequencies_ = {1800, 1800, 1800, 1800, 2250, 2250, 2800, 2800};
  base::ScopedClosureRunner controller = CreateController();

  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  FlushNotifications();

  EXPECT_TRUE(affinity_calls_.empty());
  EXPECT_FALSE(IsExcludeBigCoreAffinityTrialActive());
}

TEST_F(NetworkServiceBigCoreAffinityTest,
       SkippedWhenRestrictBigCoreThreadAffinityEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kNetworkServiceExcludeBigCoreAffinity, {}},
       {base::kRestrictBigCoreThreadAffinity, {}}},
      {});
  ASSERT_FALSE(IsExcludeBigCoreAffinityTrialActive());
  base::ScopedClosureRunner controller = CreateController();

  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  FlushNotifications();

  EXPECT_TRUE(affinity_calls_.empty());
  EXPECT_FALSE(IsExcludeBigCoreAffinityTrialActive());
}

TEST_F(NetworkServiceBigCoreAffinityTest,
       LoadScopedTogglesOnFocusedAndVisibleLoads) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kNetworkServiceExcludeBigCoreAffinity, {});
  ASSERT_FALSE(IsExcludeBigCoreAffinityTrialActive());
  base::ScopedClosureRunner controller = CreateController();
  FlushNotifications();

  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kBackgroundPageLoading);
  FlushNotifications();
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  FlushNotifications();
  scenario_helper_->SetInputScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::InputScenario::kScroll);
  FlushNotifications();
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kNoPageLoading);
  FlushNotifications();
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kVisiblePageLoading);
  FlushNotifications();
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kNoPageLoading);
  FlushNotifications();

  EXPECT_TRUE(IsExcludeBigCoreAffinityTrialActive());
  EXPECT_EQ((std::vector<bool>{false, true, false, true}), affinity_calls_);
}

TEST_F(NetworkServiceBigCoreAffinityTest,
       LoadScopedAppliesWhenAlreadyLoadingAfterStartup) {
  base::test::ScopedFeatureList feature_list(
      kNetworkServiceExcludeBigCoreAffinity);
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);

  base::ScopedClosureRunner controller = CreateController();
  FlushNotifications();
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kNoPageLoading);
  FlushNotifications();

  EXPECT_EQ((std::vector<bool>{false, true}), affinity_calls_);
}

// Verifies that initialization still activates the field trial, pre-startup
// loading transitions leave affinity untouched, and startup completion applies
// exclusion to an ongoing load and restores it once loading ends.
TEST_F(NetworkServiceBigCoreAffinityTest, DefersObservationUntilAfterStartup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kNetworkServiceExcludeBigCoreAffinity, {});
  ASSERT_FALSE(IsExcludeBigCoreAffinityTrialActive());
  DeferredStartupContentBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  base::ScopedClosureRunner controller = CreateController();
  FlushNotifications();
  // Cycle loading states before startup completes; leave a load active so
  // startup completion exercises the initial-state exclusion check.
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kNoPageLoading);
  FlushNotifications();
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  FlushNotifications();
  // Trial enrollment still happens at init, while affinity changes stay
  // deferred until after startup.
  ASSERT_TRUE(IsExcludeBigCoreAffinityTrialActive());
  ASSERT_TRUE(affinity_calls_.empty());

  // Completing startup begins observing, excludes the active load, and
  // restores big-core affinity when loading finishes.
  browser_client.CompleteStartup();
  FlushNotifications();
  ASSERT_EQ((std::vector<bool>{false}), affinity_calls_);
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kNoPageLoading);
  FlushNotifications();

  EXPECT_EQ((std::vector<bool>{false, true}), affinity_calls_);
}

// Verifies that shutting down before startup finishes cancels the pending
// after-startup callback so later loads never modify affinity.
TEST_F(NetworkServiceBigCoreAffinityTest,
       ShutdownBeforeStartupCompleteCancelsObservation) {
  base::test::ScopedFeatureList feature_list(
      kNetworkServiceExcludeBigCoreAffinity);
  DeferredStartupContentBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  base::ScopedClosureRunner controller = CreateController();
  FlushNotifications();

  // Shut down before startup finishes, then fire the deferred callback and
  // subsequent loading transitions to confirm observation was never attached.
  controller.RunAndReset();
  browser_client.CompleteStartup();
  FlushNotifications();
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kNoPageLoading);
  FlushNotifications();
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  FlushNotifications();

  EXPECT_TRUE(affinity_calls_.empty());
}

TEST_F(NetworkServiceBigCoreAffinityTest,
       ShutdownMidLoadRestoresBigCoreAffinityAndStopsObserving) {
  base::test::ScopedFeatureList feature_list(
      kNetworkServiceExcludeBigCoreAffinity);
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  base::ScopedClosureRunner controller = CreateController();
  FlushNotifications();
  ASSERT_EQ((std::vector<bool>{false}), affinity_calls_);

  controller.RunAndReset();
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kNoPageLoading);
  FlushNotifications();
  scenario_helper_->SetLoadingScenario(
      performance_scenarios::ScenarioScope::kGlobal,
      performance_scenarios::LoadingScenario::kFocusedPageLoading);
  FlushNotifications();

  EXPECT_EQ((std::vector<bool>{false, true}), affinity_calls_);
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace content
