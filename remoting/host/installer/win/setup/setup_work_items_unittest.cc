// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/setup_work_items.h"

#include <windows.h>

#include <accctrl.h>

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/base_paths_win.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/process/process_info.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_reg_util_win.h"
#include "base/unguessable_token.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_util.h"
#include "base/win/sid.h"
#include "chrome/installer/util/work_item_list.h"
#include "remoting/host/installer/win/setup/file_util.h"
#include "remoting/host/installer/win/setup/firewall_work_items.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "remoting/host/installer/win/setup/service_util.h"
#include "remoting/host/installer/win/setup/service_work_items.h"
#include "remoting/host/installer/win/setup/setup_test_util.h"
#include "remoting/host/win/config_dir_security.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::installer {

namespace {

std::wstring CreateUniqueEventName(const wchar_t* prefix) {
  return base::StrCat(
      {prefix, L"_",
       base::UTF8ToWide(base::UnguessableToken::Create().ToString())});
}

class FakeServiceManager : public ServiceManager {
 public:
  ServiceStateQueryResult GetServiceState() override { return state_; }

  std::optional<std::wstring> GetServiceBinaryPathName() override {
    return binary_path_name_;
  }

  bool InstallOrUpdateService(const base::FilePath& host_binary_path,
                              const base::FilePath& host_config_path) override {
    install_called_ = true;
    if (state_ == ServiceStateQueryResult::kNotInstalled) {
      state_ = ServiceStateQueryResult::kStopped;
      auto_start_ = ServiceAutoStartQueryResult::kNotAutoStart;
    }
    binary_path_name_ = host_binary_path.value();
    return true;
  }

  bool SetServiceBinaryPathName(const std::wstring& binary_path_name) override {
    binary_path_name_ = binary_path_name;
    return true;
  }

  ServiceAutoStartQueryResult IsServiceAutoStart() const override {
    return auto_start_;
  }

  bool SetServiceAutoStart() override {
    auto_start_ = ServiceAutoStartQueryResult::kAutoStart;
    return true;
  }

  bool StartService() override {
    if (!start_succeeds_) {
      return false;
    }
    start_called_ = true;
    state_ = ServiceStateQueryResult::kRunning;
    return true;
  }

  bool StopService() override {
    stop_called_ = true;
    state_ = ServiceStateQueryResult::kStopped;
    return true;
  }

  bool UninstallService() override {
    uninstall_called_ = true;
    state_ = ServiceStateQueryResult::kNotInstalled;
    auto_start_ = ServiceAutoStartQueryResult::kNotInstalled;
    binary_path_name_.reset();
    return true;
  }

  void set_state(ServiceStateQueryResult state) { state_ = state; }
  ServiceStateQueryResult state() const { return state_; }
  void set_auto_start(ServiceAutoStartQueryResult auto_start) {
    auto_start_ = auto_start;
  }
  void set_start_succeeds(bool succeeds) { start_succeeds_ = succeeds; }

  bool install_called() const { return install_called_; }
  bool start_called() const { return start_called_; }
  bool stop_called() const { return stop_called_; }
  bool uninstall_called() const { return uninstall_called_; }

 private:
  ServiceStateQueryResult state_ = ServiceStateQueryResult::kNotInstalled;
  ServiceAutoStartQueryResult auto_start_ =
      ServiceAutoStartQueryResult::kNotInstalled;
  std::optional<std::wstring> binary_path_name_;
  bool start_succeeds_ = true;
  bool install_called_ = false;
  bool start_called_ = false;
  bool stop_called_ = false;
  bool uninstall_called_ = false;
};

class FakeFirewallManager : public FirewallManager {
 public:
  // FirewallManager:
  AddFirewallRuleResult AddAllowRule(const std::wstring& rule_name,
                                     const base::FilePath& app_path) override {
    const bool existed = rules_.contains({rule_name, app_path.value()});
    rules_.emplace(rule_name, app_path.value());
    return existed ? AddFirewallRuleResult::kReplacedExisting
                   : AddFirewallRuleResult::kAddedNew;
  }

  bool RemoveRules(const std::wstring& rule_name,
                   const base::FilePath& app_path) override {
    rules_.erase({rule_name, app_path.value()});
    return true;
  }

  bool HasRule(const std::wstring& rule_name,
               const base::FilePath& app_path) const {
    return rules_.contains({rule_name, app_path.value()});
  }

 private:
  std::set<std::pair<std::wstring, std::wstring>> rules_;
};

}  // namespace

class SetupWorkItemsTest : public testing::Test {
 protected:
  void SetUp() override {
    if (!base::IsCurrentProcessElevated()) {
      GTEST_SKIP() << "Requires an elevated token to set BA owner.";
    }
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_LOCAL_MACHINE));
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    // The configuration directory must be below `%ProgramData%`, so redirect
    // it to the temporary directory.
    program_data_override_.emplace(base::DIR_COMMON_APP_DATA,
                                   temp_dir_.GetPath(), /*is_absolute=*/true,
                                   /*create=*/false);
    source_dir_ = temp_dir_.GetPath().Append(L"source");
    install_dir_ = temp_dir_.GetPath().Append(L"install");
    config_dir_ = temp_dir_.GetPath().Append(L"config");

    ASSERT_TRUE(base::CreateDirectory(source_dir_));
    ASSERT_TRUE(base::CreateDirectory(config_dir_));

    for (const wchar_t* file_name : kPayloadFiles) {
      base::FilePath file_path = source_dir_.Append(file_name);
      if (!base::PathExists(file_path)) {
        ASSERT_TRUE(base::WriteFile(file_path, "data"));
      }
    }

    SetServiceManagerForTesting(&fake_service_manager_);
    SetFirewallManagerForTesting(&fake_firewall_manager_);
    auto move_cb = base::BindRepeating(
        [](const wchar_t* existing, const wchar_t* new_name, DWORD flags) {
          if (flags & MOVEFILE_DELAY_UNTIL_REBOOT) {
            return TRUE;
          }
          return ::MoveFileExW(existing, new_name, flags);
        });
    SetMoveFileExCallbackForTesting(move_cb);
    SetConfigDirMoveFileExCallbackForTesting(std::move(move_cb));
  }

  void TearDown() override {
    SetServiceManagerForTesting(nullptr);
    SetFirewallManagerForTesting(nullptr);
    SetMoveFileExCallbackForTesting(MoveFileExCallback());
    SetConfigDirMoveFileExCallbackForTesting({});
  }

  registry_util::RegistryOverrideManager registry_override_manager_;
  base::ScopedTempDir temp_dir_;
  std::optional<base::ScopedPathOverride> program_data_override_;
  base::FilePath source_dir_;
  base::FilePath install_dir_;
  base::FilePath config_dir_;
  FakeServiceManager fake_service_manager_;
  FakeFirewallManager fake_firewall_manager_;
};

TEST_F(SetupWorkItemsTest, CreateInstallWorkItemList_Success) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  base::FilePath host_config = config_dir_.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateTrustedHostConfigFile(host_config));

  std::unique_ptr<WorkItemList> list =
      CreateInstallWorkItemList(source_dir_, install_dir_, host_config);
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_TRUE(fake_service_manager_.stop_called());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_TRUE(fake_service_manager_.start_called());
  base::FilePath host_binary = install_dir_.Append(kHostBinaryName);
  EXPECT_TRUE(base::PathExists(host_binary));
  EXPECT_TRUE(base::PathExists(install_dir_.Append(kSetupBinaryName)));
  std::vector<base::win::Sid> ac_sids;
  ac_sids.emplace_back(base::win::WellKnownSid::kAllApplicationPackages);
  EXPECT_TRUE(base::win::HasAccessToPath(
      install_dir_, ac_sids, FILE_GENERIC_READ | FILE_GENERIC_EXECUTE,
      OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE));
  EXPECT_TRUE(base::win::HasAccessToPath(
      host_binary, ac_sids, FILE_GENERIC_READ | FILE_GENERIC_EXECUTE,
      NO_INHERITANCE));
  EXPECT_TRUE(fake_firewall_manager_.HasRule(
      kProductName, install_dir_.Append(kNetworkBinaryName)));
  EXPECT_TRUE(fake_firewall_manager_.HasRule(
      kProductName, install_dir_.Append(kPeerConnectionBinaryName)));
}

TEST_F(SetupWorkItemsTest,
       CreateInstallWorkItemList_SkipsStartWhenHostConfigMissing) {
  std::unique_ptr<WorkItemList> list = CreateInstallWorkItemList(
      source_dir_, install_dir_, config_dir_.Append(L"host.json"));
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_TRUE(base::PathExists(install_dir_.Append(kHostBinaryName)));
}

TEST_F(SetupWorkItemsTest,
       CreateInstallWorkItemList_SkipsStartAfterStoppingRunningWhenNoConfig) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);

  std::unique_ptr<WorkItemList> list = CreateInstallWorkItemList(
      source_dir_, install_dir_, config_dir_.Append(L"host.json"));
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_TRUE(fake_service_manager_.stop_called());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_EQ(fake_service_manager_.state(), ServiceStateQueryResult::kStopped);
}

TEST_F(SetupWorkItemsTest,
       CreateInstallWorkItemList_SkipsStartWhenStoppedAndNotAutoStart) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kStopped);
  fake_service_manager_.set_auto_start(
      ServiceAutoStartQueryResult::kNotAutoStart);
  base::FilePath host_config = config_dir_.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateTrustedHostConfigFile(host_config));

  std::unique_ptr<WorkItemList> list =
      CreateInstallWorkItemList(source_dir_, install_dir_, host_config);
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_FALSE(fake_service_manager_.stop_called());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_EQ(fake_service_manager_.state(), ServiceStateQueryResult::kStopped);
}

TEST_F(SetupWorkItemsTest,
       CreateInstallWorkItemList_StartsWhenStoppedAndAutoStart) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kStopped);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  base::FilePath host_config = config_dir_.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateTrustedHostConfigFile(host_config));

  std::unique_ptr<WorkItemList> list =
      CreateInstallWorkItemList(source_dir_, install_dir_, host_config);
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_TRUE(fake_service_manager_.start_called());
  EXPECT_EQ(fake_service_manager_.state(), ServiceStateQueryResult::kRunning);
}

TEST_F(SetupWorkItemsTest,
       CreateInstallWorkItemList_SkipsStartOnReinstallWithExistingConfig) {
  base::FilePath host_config = config_dir_.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateTrustedHostConfigFile(host_config));

  std::unique_ptr<WorkItemList> list =
      CreateInstallWorkItemList(source_dir_, install_dir_, host_config);
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_EQ(fake_service_manager_.state(), ServiceStateQueryResult::kStopped);
}

TEST_F(SetupWorkItemsTest,
       CreateInstallWorkItemList_StartsWhenRestoreAutoStartAndConfigExists) {
  base::FilePath host_config = config_dir_.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateTrustedHostConfigFile(host_config));

  std::unique_ptr<WorkItemList> list = CreateInstallWorkItemList(
      source_dir_, install_dir_, host_config, /*restore_auto_start=*/true);
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_TRUE(fake_service_manager_.start_called());
  EXPECT_EQ(fake_service_manager_.state(), ServiceStateQueryResult::kRunning);
}

TEST_F(SetupWorkItemsTest, CreateInstallWorkItemList_FailureRollback) {
  fake_service_manager_.set_start_succeeds(false);
  base::FilePath host_config = config_dir_.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateTrustedHostConfigFile(host_config));

  std::unique_ptr<WorkItemList> list = CreateInstallWorkItemList(
      source_dir_, install_dir_, host_config, /*restore_auto_start=*/true);
  ASSERT_TRUE(list);

  EXPECT_FALSE(list->Do());
  list->Rollback();

  EXPECT_TRUE(fake_service_manager_.uninstall_called());
  EXPECT_FALSE(fake_firewall_manager_.HasRule(
      kProductName, install_dir_.Append(kNetworkBinaryName)));
  EXPECT_FALSE(fake_firewall_manager_.HasRule(
      kProductName, install_dir_.Append(kPeerConnectionBinaryName)));
  EXPECT_FALSE(base::PathExists(install_dir_.Append(kHostBinaryName)));
  EXPECT_FALSE(base::DirectoryExists(install_dir_));
}

TEST_F(SetupWorkItemsTest, CreateUpdatePendingWorkItemList_Success) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  std::wstring event_name =
      CreateUniqueEventName(L"Local\\TestUpdatePendingPipeline");
  base::win::ScopedHandle event(::CreateEventW(nullptr, /*bManualReset=*/TRUE,
                                               /*bInitialState=*/FALSE,
                                               event_name.c_str()));
  ASSERT_TRUE(event.is_valid());

  std::unique_ptr<WorkItemList> list = CreateUpdatePendingWorkItemList(
      source_dir_, install_dir_, config_dir_.Append(L"host.json"), event_name);
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_FALSE(fake_service_manager_.stop_called());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_EQ(::WaitForSingleObject(event.Get(), 0),
            static_cast<DWORD>(WAIT_OBJECT_0));
  base::FilePath host_binary = install_dir_.Append(kHostBinaryName);
  EXPECT_TRUE(base::PathExists(host_binary));
  EXPECT_TRUE(base::PathExists(install_dir_.Append(kSetupBinaryName)));
  std::vector<base::win::Sid> ac_sids;
  ac_sids.emplace_back(base::win::WellKnownSid::kAllApplicationPackages);
  EXPECT_TRUE(base::win::HasAccessToPath(
      install_dir_, ac_sids, FILE_GENERIC_READ | FILE_GENERIC_EXECUTE,
      OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE));
  EXPECT_TRUE(base::win::HasAccessToPath(
      host_binary, ac_sids, FILE_GENERIC_READ | FILE_GENERIC_EXECUTE,
      NO_INHERITANCE));
  EXPECT_TRUE(fake_firewall_manager_.HasRule(
      kProductName, install_dir_.Append(kNetworkBinaryName)));
  EXPECT_TRUE(fake_firewall_manager_.HasRule(
      kProductName, install_dir_.Append(kPeerConnectionBinaryName)));
}

TEST_F(
    SetupWorkItemsTest,
    CreateUpdatePendingWorkItemList_StartsServiceWhenEventMissingAndStopsOnRollback) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kStopped);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  base::FilePath host_config = config_dir_.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateTrustedHostConfigFile(host_config));
  std::wstring event_name =
      CreateUniqueEventName(L"Local\\TestUpdatePendingEventMissing");

  std::unique_ptr<WorkItemList> list = CreateUpdatePendingWorkItemList(
      source_dir_, install_dir_, host_config, event_name);
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_FALSE(fake_service_manager_.stop_called());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_TRUE(fake_service_manager_.start_called());
  EXPECT_EQ(fake_service_manager_.state(), ServiceStateQueryResult::kRunning);

  list->Rollback();
  EXPECT_TRUE(fake_service_manager_.stop_called());
  EXPECT_EQ(fake_service_manager_.state(), ServiceStateQueryResult::kStopped);
}

TEST_F(
    SetupWorkItemsTest,
    CreateUpdatePendingWorkItemList_SkipsStartWhenEventMissingAndNotAutoStart) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kStopped);
  fake_service_manager_.set_auto_start(
      ServiceAutoStartQueryResult::kNotAutoStart);
  base::FilePath host_config = config_dir_.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateTrustedHostConfigFile(host_config));
  std::wstring event_name =
      CreateUniqueEventName(L"Local\\TestUpdatePendingDisabledHost");

  std::unique_ptr<WorkItemList> list = CreateUpdatePendingWorkItemList(
      source_dir_, install_dir_, host_config, event_name);
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_EQ(fake_service_manager_.state(), ServiceStateQueryResult::kStopped);
}

TEST_F(
    SetupWorkItemsTest,
    CreateUpdatePendingWorkItemList_SkipsStartWhenEventAndHostConfigMissing) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kStopped);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  std::wstring event_name =
      CreateUniqueEventName(L"Local\\TestUpdatePendingNoConfig");

  std::unique_ptr<WorkItemList> list = CreateUpdatePendingWorkItemList(
      source_dir_, install_dir_, config_dir_.Append(L"host.json"), event_name);
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_EQ(fake_service_manager_.state(), ServiceStateQueryResult::kStopped);
}

TEST_F(SetupWorkItemsTest, CreateUninstallWorkItemList_Success) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  ASSERT_EQ(fake_firewall_manager_.AddAllowRule(
                kProductName, install_dir_.Append(kNetworkBinaryName)),
            AddFirewallRuleResult::kAddedNew);
  ASSERT_EQ(fake_firewall_manager_.AddAllowRule(
                kProductName, install_dir_.Append(kPeerConnectionBinaryName)),
            AddFirewallRuleResult::kAddedNew);

  ASSERT_TRUE(base::CreateDirectory(install_dir_));
  ASSERT_TRUE(
      base::WriteFile(install_dir_.Append(kHostBinaryName), "binary_data"));

  std::unique_ptr<WorkItemList> list =
      CreateUninstallWorkItemList(install_dir_);
  ASSERT_TRUE(list);

  EXPECT_TRUE(list->Do());
  EXPECT_TRUE(fake_service_manager_.stop_called());
  EXPECT_TRUE(fake_service_manager_.uninstall_called());
  EXPECT_FALSE(fake_firewall_manager_.HasRule(
      kProductName, install_dir_.Append(kNetworkBinaryName)));
  EXPECT_FALSE(fake_firewall_manager_.HasRule(
      kProductName, install_dir_.Append(kPeerConnectionBinaryName)));
  EXPECT_FALSE(base::PathExists(install_dir_.Append(kHostBinaryName)));
}

}  // namespace remoting::installer
