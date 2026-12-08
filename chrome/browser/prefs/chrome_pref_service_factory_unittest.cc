// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/prefs/chrome_pref_service_factory.h"

#include <optional>
#include <string>
#include <utility>

#include "base/base_switches.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/testing_profile.h"
#include "components/language/core/browser/pref_names.h"
#include "components/policy/core/browser/browser_policy_connector_base.h"
#include "components/policy/core/common/local_test_policy_provider.h"
#include "components/policy/core/common/management/platform_management_service.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/core/common/policy_service.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/sync/base/features.h"
#include "components/sync_preferences/pref_service_syncable.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/browser_task_environment.h"
#include "services/preferences/public/cpp/tracked/pref_names.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/components/dbus/dbus_thread_manager.h"
#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/first_run/first_run.h"
#endif  // BUILDFLAG(IS_WIN)

namespace {

class ChromePrefServiceFactoryTestBase : public testing::Test {
 public:
  ChromePrefServiceFactoryTestBase()
      : pref_registry_(
            base::MakeRefCounted<user_prefs::PrefRegistrySyncable>()) {
    EXPECT_TRUE(data_dir_.CreateUniqueTempDir());
    profile_ = std::make_unique<TestingProfile>(data_dir_.GetPath());
  }

  std::unique_ptr<sync_preferences::PrefServiceSyncable> BuildPrefService() {
    return chrome_prefs::CreateProfilePrefs(
        profile_->GetPath(), /*validation_delegate=*/mojo::NullRemote(),
        /*policy_service=*/
        g_browser_process->browser_policy_connector()->GetPolicyService(),
        /*supervised_user_settings=*/nullptr,
        g_browser_process->device_parental_controls(),
        /*extension_prefs=*/nullptr, pref_registry_,
        /*connector=*/g_browser_process->browser_policy_connector(),
        /*async=*/true, task_environment_.GetMainThreadTaskRunner().get(),
        /*os_crypt_async=*/nullptr);
  }

  base::FilePath AccountPreferencesFilePath() const {
    return data_dir_.GetPath().Append(chrome::kAccountPreferencesFilename);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  base::ScopedTempDir data_dir_;
  scoped_refptr<user_prefs::PrefRegistrySyncable> pref_registry_;
  std::unique_ptr<TestingProfile> profile_;
};

class ChromePrefServiceFactoryTamperedPrefTest
    : public ChromePrefServiceFactoryTestBase {
 public:
  ChromePrefServiceFactoryTamperedPrefTest() {
    pref_registry_->RegisterListPref(user_prefs::kTrackedPreferencesReset);
  }
};

TEST_F(ChromePrefServiceFactoryTamperedPrefTest,
       GetTamperedPrefListEmptyAndPopulated) {
  PrefService* pref_service = profile_->GetPrefs();

  EXPECT_TRUE(chrome_prefs::GetTamperedPrefList(profile_.get()).empty());

  base::ListValue tampered_list;
  tampered_list.Append("pref.path.one");
  tampered_list.Append("pref.path.two");
  pref_service->SetList(user_prefs::kTrackedPreferencesReset,
                        std::move(tampered_list));

  const base::ListValue& retrieved_list =
      chrome_prefs::GetTamperedPrefList(profile_.get());
  EXPECT_EQ(2U, retrieved_list.size());
  EXPECT_EQ("pref.path.one", retrieved_list[0].GetString());
  EXPECT_EQ("pref.path.two", retrieved_list[1].GetString());
}

TEST_F(ChromePrefServiceFactoryTamperedPrefTest,
       ClearTamperedPrefListClearsPref) {
  PrefService* pref_service = profile_->GetPrefs();

  base::ListValue tampered_list;
  tampered_list.Append("pref.path.to.clear");
  pref_service->SetList(user_prefs::kTrackedPreferencesReset,
                        std::move(tampered_list));
  EXPECT_FALSE(chrome_prefs::GetTamperedPrefList(profile_.get()).empty());

  chrome_prefs::ClearTamperedPrefList(profile_.get());

  EXPECT_TRUE(chrome_prefs::GetTamperedPrefList(profile_.get()).empty());
}

TEST_F(ChromePrefServiceFactoryTestBase, CreateLocalStateRecordsFileExistence) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kNoErrorDialogs);
  base::ScopedClosureRunner reset_management_cache(base::BindOnce([]() {
    policy::PlatformManagementService::GetInstance()->UsePrefServiceAsCache(
        nullptr);
  }));
  const base::FilePath local_state_path =
      data_dir_.GetPath().AppendASCII("Local State");
  policy::ChromeBrowserPolicyConnector* policy_connector =
      g_browser_process->browser_policy_connector();

  {
    base::HistogramTester histogram_tester;
    auto registry = base::MakeRefCounted<PrefRegistrySimple>();
    std::unique_ptr<PrefService> local_state = chrome_prefs::CreateLocalState(
        local_state_path, std::move(registry), policy_connector);
    ASSERT_NE(local_state, nullptr);
    histogram_tester.ExpectUniqueSample("UMA.Startup.LocalStateFileExistence",
                                        false, 1);
  }

  ASSERT_TRUE(base::WriteFile(local_state_path, "{}"));

  {
    base::HistogramTester histogram_tester;
    auto registry = base::MakeRefCounted<PrefRegistrySimple>();
    std::unique_ptr<PrefService> local_state = chrome_prefs::CreateLocalState(
        local_state_path, std::move(registry), policy_connector);
    ASSERT_NE(local_state, nullptr);
    histogram_tester.ExpectUniqueSample("UMA.Startup.LocalStateFileExistence",
                                        true, 1);
  }

  ASSERT_TRUE(base::WriteFile(local_state_path, "not-json"));

  {
    base::HistogramTester histogram_tester;
    auto registry = base::MakeRefCounted<PrefRegistrySimple>();
    std::unique_ptr<PrefService> local_state = chrome_prefs::CreateLocalState(
        local_state_path, std::move(registry), policy_connector);
    ASSERT_NE(local_state, nullptr);
    histogram_tester.ExpectUniqueSample("UMA.Startup.LocalStateFileExistence",
                                        true, 1);
  }

  task_environment_.RunUntilIdle();
}

#if BUILDFLAG(IS_ANDROID)

TEST_F(ChromePrefServiceFactoryTestBase, ShouldRemoveAccountPrefsFile) {
  // Simulate a pre-existing account preferences file.
  ASSERT_TRUE(base::WriteFile(AccountPreferencesFilePath(), "{}"));

  BuildPrefService();
  // Wait for the posted task on the IO thread to delete the file finish.
  base::RunLoop run_loop;
  content::GetIOThreadTaskRunner()->PostTask(FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  // Account prefs file should have been removed.
  EXPECT_FALSE(base::PathExists(AccountPreferencesFilePath()));
}

#endif  // BUILDFLAG(IS_ANDROID)

class ChromePrefServiceFactoryLocalStateTest : public testing::Test {
 protected:
  void SetUp() override {
    scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
        switches::kNoErrorDialogs);
#if BUILDFLAG(IS_WIN)
    // Suppress Windows first-run sentinel/Google Update registry checks and
    // reset cached `g_first_run` state before and after each test.
    scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
        switches::kNoFirstRun);
    first_run::ResetCachedSentinelDataForTesting();
#endif  // BUILDFLAG(IS_WIN)

    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    local_state_path_ = temp_dir_.GetPath().AppendASCII("Local State");
    local_state_override_.emplace(chrome::FILE_LOCAL_STATE, local_state_path_,
                                  /*is_absolute=*/true, /*create=*/false);
    user_data_dir_override_.emplace(
        chrome::DIR_USER_DATA, temp_dir_.GetPath().AppendASCII("user_data"),
        /*is_absolute=*/true, /*create=*/false);
#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_ANDROID) && \
    !BUILDFLAG(IS_CHROMEOS)
    policy_dir_override_.emplace(chrome::DIR_POLICY_FILES,
                                 temp_dir_.GetPath().AppendASCII("policies"),
                                 /*is_absolute=*/true, /*create=*/false);
#endif

#if BUILDFLAG(IS_CHROMEOS)
    if (!ash::InstallAttributes::IsInitialized()) {
      stub_install_attributes_.emplace();
    }
    initialized_dbus_ = !ash::DBusThreadManager::IsInitialized();
    if (initialized_dbus_) {
      ash::DBusThreadManager::Initialize();
    }
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  void TearDown() override {
    policy::BrowserPolicyConnectorBase::SetPolicyProviderForTesting(nullptr);
    policy::PlatformManagementService::GetInstance()->UsePrefServiceAsCache(
        nullptr);
#if BUILDFLAG(IS_WIN)
    first_run::ResetCachedSentinelDataForTesting();
#endif  // BUILDFLAG(IS_WIN)
#if BUILDFLAG(IS_CHROMEOS)
    stub_install_attributes_.reset();
    if (initialized_dbus_) {
      ash::DBusThreadManager::Shutdown();
    }
#endif  // BUILDFLAG(IS_CHROMEOS)
    task_environment_.RunUntilIdle();
  }

  static void ShutdownConnector(
      policy::ChromeBrowserPolicyConnector* connector) {
#if BUILDFLAG(IS_CHROMEOS)
    // `ChromeBrowserPolicyConnector::Shutdown()` clears the local test provider
    // only under `#if !BUILDFLAG(IS_CHROMEOS)`, so clear it explicitly before
    // shutting down `BrowserPolicyConnectorAsh`.
    connector->GetPolicyService()->UseLocalTestPolicyProvider(nullptr);
#endif  // BUILDFLAG(IS_CHROMEOS)
    connector->Shutdown();
  }

  const base::FilePath& local_state_path() const { return local_state_path_; }

 private:
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedCommandLine scoped_command_line_;
  base::ScopedTempDir temp_dir_;
  base::FilePath local_state_path_;
  std::optional<base::ScopedPathOverride> local_state_override_;
  std::optional<base::ScopedPathOverride> user_data_dir_override_;
#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_ANDROID) && \
    !BUILDFLAG(IS_CHROMEOS)
  std::optional<base::ScopedPathOverride> policy_dir_override_;
#endif
#if BUILDFLAG(IS_CHROMEOS)
  std::optional<ash::ScopedStubInstallAttributes> stub_install_attributes_;
  bool initialized_dbus_ = false;
#endif  // BUILDFLAG(IS_CHROMEOS)
};

// Tests that `CreateLocalStateAndPolicyConnector()` registers prefs, loads
// Local State, applies local test policies, and clears the one-shot pref.
TEST_F(ChromePrefServiceFactoryLocalStateTest,
       CreateLocalStateAndPolicyConnectorRegistersPrefsAndClearsLocalTestPref) {
  base::DictValue initial_local_state;
  initial_local_state.Set(
      policy::policy_prefs::kLocalTestPoliciesForNextStartup,
      R"([{"level":1,"scope":1,"source":5,"name":"AuthServerAllowlist",)"
      R"("value":"https://test.example/"}])");
  initial_local_state.SetByDottedPath(language::prefs::kApplicationLocale,
                                      "en-GB");
  std::optional<std::string> serialized_local_state =
      base::WriteJson(initial_local_state);
  ASSERT_TRUE(serialized_local_state.has_value());
  ASSERT_TRUE(base::WriteFile(local_state_path(), *serialized_local_state));

  // Isolate from host machine policy providers (e.g. Windows GPO / Mac MDM).
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider;
  policy_provider.SetDefaultReturns(
      /*is_initialization_complete_return=*/true,
      /*is_first_policy_load_complete_return=*/true);
  policy::BrowserPolicyConnectorBase::SetPolicyProviderForTesting(
      &policy_provider);

  {
    chrome_prefs::LocalStateAndPolicyConnector created =
        chrome_prefs::CreateLocalStateAndPolicyConnector();
    ASSERT_NE(created.browser_policy_connector, nullptr);
    ASSERT_NE(created.local_state, nullptr);
    EXPECT_EQ("en-GB", created.local_state->GetString(
                           language::prefs::kApplicationLocale));
    EXPECT_TRUE(
        created.local_state
            ->GetString(policy::policy_prefs::kLocalTestPoliciesForNextStartup)
            .empty());

    if (policy::LocalTestPolicyProvider::CreateIfAllowed(
            chrome::GetChannel())) {
      ASSERT_NE(created.browser_policy_connector->local_test_policy_provider(),
                nullptr);
      EXPECT_TRUE(created.browser_policy_connector->local_test_policy_provider()
                      ->is_active());
      policy_provider.SetAutoRefresh();
      base::RunLoop refresh_loop;
      created.browser_policy_connector->GetPolicyService()->RefreshPolicies(
          refresh_loop.QuitClosure(), policy::PolicyFetchReason::kTest);
      refresh_loop.Run();
      const base::Value* allowlist =
          created.browser_policy_connector->GetPolicyService()
              ->GetPolicies(policy::PolicyNamespace(
                  policy::POLICY_DOMAIN_CHROME, std::string()))
              .GetValue(policy::key::kAuthServerAllowlist,
                        base::Value::Type::STRING);
      ASSERT_NE(allowlist, nullptr);
      EXPECT_EQ("https://test.example/", allowlist->GetString());
    }

    ShutdownConnector(created.browser_policy_connector.get());
    // Let `~LocalStateAndPolicyConnector()` destroy `local_state` before
    // `browser_policy_connector`.
  }
}

}  // namespace
