// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/setup_runner.h"

#include <windows.h>

#include <deque>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/base_paths_win.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/process/process_info.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/file_path_reparse_point_win.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_reg_util_win.h"
#include "base/threading/simple_thread.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/win/access_control_list.h"
#include "base/win/registry.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_descriptor.h"
#include "base/win/sid.h"
#include "chrome/installer/util/work_item.h"
#include "remoting/host/installer/win/setup/file_util.h"
#include "remoting/host/installer/win/setup/firewall_work_items.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "remoting/host/installer/win/setup/legacy_msi_util.h"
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
  ServiceStateQueryResult GetServiceState() override {
    if (!state_sequence_.empty()) {
      ServiceStateQueryResult next = state_sequence_.front();
      state_sequence_.pop_front();
      return next;
    }
    return state_;
  }

  std::optional<std::wstring> GetServiceBinaryPathName() override {
    return binary_path_name_;
  }

  bool InstallOrUpdateService(const base::FilePath& host_binary_path,
                              const base::FilePath& host_config_path) override {
    if (on_install_callback_) {
      on_install_callback_.Run();
    }
    if (!install_succeeds_) {
      return false;
    }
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
    set_auto_start_called_ = true;
    if (!set_auto_start_succeeds_) {
      return false;
    }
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
  void QueueState(ServiceStateQueryResult state) {
    state_sequence_.push_back(state);
  }
  void set_install_succeeds(bool succeeds) { install_succeeds_ = succeeds; }
  void set_start_succeeds(bool succeeds) { start_succeeds_ = succeeds; }
  void set_auto_start(ServiceAutoStartQueryResult auto_start) {
    auto_start_ = auto_start;
  }
  void set_set_auto_start_succeeds(bool succeeds) {
    set_auto_start_succeeds_ = succeeds;
  }
  void reset_set_auto_start_called() { set_auto_start_called_ = false; }
  void set_on_install_callback(base::RepeatingClosure callback) {
    on_install_callback_ = std::move(callback);
  }

  bool install_called() const { return install_called_; }
  bool start_called() const { return start_called_; }
  bool stop_called() const { return stop_called_; }
  bool uninstall_called() const { return uninstall_called_; }
  bool set_auto_start_called() const { return set_auto_start_called_; }
  bool has_queued_states() const { return !state_sequence_.empty(); }

 private:
  ServiceStateQueryResult state_ = ServiceStateQueryResult::kNotInstalled;
  std::deque<ServiceStateQueryResult> state_sequence_;
  std::optional<std::wstring> binary_path_name_;
  ServiceAutoStartQueryResult auto_start_ =
      ServiceAutoStartQueryResult::kNotInstalled;
  bool install_succeeds_ = true;
  bool start_succeeds_ = true;
  bool set_auto_start_succeeds_ = true;
  bool install_called_ = false;
  bool start_called_ = false;
  bool stop_called_ = false;
  bool uninstall_called_ = false;
  bool set_auto_start_called_ = false;
  base::RepeatingClosure on_install_callback_;
};

struct FakeRegistryMigrationState {
  bool do_succeeds = true;
  bool do_called = false;
  bool rollback_called = false;
  bool pending_auto_start_present_on_rollback = false;
};

class FakeRegistryMigrationWorkItem : public WorkItem {
 public:
  // `state` must be non-null and outlive this work item.
  explicit FakeRegistryMigrationWorkItem(FakeRegistryMigrationState* state)
      : state_(CHECK_DEREF(state)) {}

 private:
  bool DoImpl() override {
    state_->do_called = true;
    return state_->do_succeeds;
  }

  void RollbackImpl() override {
    state_->rollback_called = true;
    const std::wstring key_path =
        base::StrCat({L"SOFTWARE\\", kChromotingKeyPath});
    base::win::RegKey key;
    if (key.Open(HKEY_LOCAL_MACHINE, key_path.c_str(),
                 KEY_QUERY_VALUE | KEY_WOW64_64KEY) == ERROR_SUCCESS) {
      state_->pending_auto_start_present_on_rollback =
          key.HasValue(L"PendingAutoStartRestore");
    }
  }

  const raw_ref<FakeRegistryMigrationState> state_;
};

class FakeLegacyMsiDelegate : public LegacyMsiDelegate {
 public:
  // `service_manager` and `registry_migration_state` must be non-null and
  // outlive this delegate.
  FakeLegacyMsiDelegate(
      FakeServiceManager* service_manager,
      const FakeRegistryMigrationState* registry_migration_state)
      : service_manager_(CHECK_DEREF(service_manager)),
        registry_migration_state_(CHECK_DEREF(registry_migration_state)) {}

  std::optional<std::vector<std::wstring>> FindRelatedProducts(
      const std::wstring& upgrade_code) override {
    return related_products_;
  }

  UINT UninstallProduct(const std::wstring& product_code) override {
    uninstalled_.push_back(product_code);
    registry_migrated_before_uninstall_ = registry_migration_state_->do_called;
    service_installed_before_uninstall_ = service_manager_->install_called();
    if (uninstall_result_ == ERROR_SUCCESS || apply_side_effects_on_failure_) {
      for (ServiceStateQueryResult poll_state : post_uninstall_poll_states_) {
        service_manager_->QueueState(poll_state);
      }
      // The MSI uninstall deletes the legacy `chromoting` service.
      service_manager_->set_state(post_uninstall_state_);
      service_manager_->set_auto_start(
          ServiceAutoStartQueryResult::kNotInstalled);
      if (post_uninstall_related_products_.has_value()) {
        related_products_ = *post_uninstall_related_products_;
      }
    }
    return uninstall_result_;
  }

  void set_related_products(
      std::optional<std::vector<std::wstring>> related_products) {
    related_products_ = std::move(related_products);
  }
  void set_uninstall_result(UINT result) { uninstall_result_ = result; }
  void set_apply_side_effects_on_failure(bool apply) {
    apply_side_effects_on_failure_ = apply;
  }
  void set_post_uninstall_state(ServiceStateQueryResult state) {
    post_uninstall_state_ = state;
  }
  void set_post_uninstall_poll_states(
      std::vector<ServiceStateQueryResult> poll_states) {
    post_uninstall_poll_states_ = std::move(poll_states);
  }
  void set_post_uninstall_related_products(
      std::vector<std::wstring> related_products) {
    post_uninstall_related_products_ = std::move(related_products);
  }

  const std::vector<std::wstring>& uninstalled() const { return uninstalled_; }
  bool registry_migrated_before_uninstall() const {
    return registry_migrated_before_uninstall_;
  }
  bool service_installed_before_uninstall() const {
    return service_installed_before_uninstall_;
  }

 private:
  const raw_ref<FakeServiceManager> service_manager_;
  const raw_ref<const FakeRegistryMigrationState> registry_migration_state_;
  std::optional<std::vector<std::wstring>> related_products_ =
      std::vector<std::wstring>();
  UINT uninstall_result_ = ERROR_SUCCESS;
  bool apply_side_effects_on_failure_ = false;
  ServiceStateQueryResult post_uninstall_state_ =
      ServiceStateQueryResult::kNotInstalled;
  std::vector<ServiceStateQueryResult> post_uninstall_poll_states_;
  std::optional<std::vector<std::wstring>> post_uninstall_related_products_;
  std::vector<std::wstring> uninstalled_;
  bool registry_migrated_before_uninstall_ = false;
  bool service_installed_before_uninstall_ = false;
};

constexpr wchar_t kLegacyProductCode[] =
    L"{11111111-1111-1111-1111-111111111111}";
constexpr wchar_t kLegacySawbuckProviderKeyPath[] =
    L"SOFTWARE\\Google\\Sawbuck\\Providers\\"
    L"{2db51ca1-4fd8-4b88-b5a2-fb8606b66b02}";

void SeedLegacySawbuckProviderKey() {
  base::win::RegKey key;
  ASSERT_EQ(key.Create(HKEY_LOCAL_MACHINE, kLegacySawbuckProviderKeyPath,
                       KEY_SET_VALUE | KEY_WOW64_32KEY),
            ERROR_SUCCESS);
  ASSERT_EQ(key.WriteValue(L"", L"Chrome Remote Desktop Host"), ERROR_SUCCESS);
}

bool LegacySawbuckProviderKeyExists() {
  base::win::RegKey key;
  return key.Open(HKEY_LOCAL_MACHINE, kLegacySawbuckProviderKeyPath,
                  KEY_QUERY_VALUE | KEY_WOW64_32KEY) == ERROR_SUCCESS;
}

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

 private:
  std::set<std::pair<std::wstring, std::wstring>> rules_;
};

class ClosureDelegate : public base::DelegateSimpleThread::Delegate {
 public:
  explicit ClosureDelegate(base::OnceClosure task) : task_(std::move(task)) {}
  void Run() override { std::move(task_).Run(); }

 private:
  base::OnceClosure task_;
};

struct ScopedTestPrivateMutex {
  HANDLE private_namespace = nullptr;
  base::win::ScopedHandle mutex;

  ScopedTestPrivateMutex() = default;
  ScopedTestPrivateMutex(const ScopedTestPrivateMutex&) = delete;
  ScopedTestPrivateMutex& operator=(const ScopedTestPrivateMutex&) = delete;
  ScopedTestPrivateMutex(ScopedTestPrivateMutex&& other) noexcept
      : private_namespace(std::exchange(other.private_namespace, nullptr)),
        mutex(std::move(other.mutex)) {}
  ~ScopedTestPrivateMutex() {
    mutex.Close();
    if (private_namespace) {
      ::ClosePrivateNamespace(private_namespace, /*Flags=*/0);
    }
  }

  bool is_valid() const { return mutex.is_valid(); }
};

ScopedTestPrivateMutex OpenOrCreateTestPrivateMutex(
    const std::wstring& boundary_name,
    bool create_if_missing) {
  ScopedTestPrivateMutex result;
  HANDLE boundary =
      ::CreateBoundaryDescriptorW(boundary_name.c_str(), /*Flags=*/0);
  if (!boundary) {
    return result;
  }
  const base::win::Sid admin_sid(
      base::win::WellKnownSid::kBuiltinAdministrators);
  if (!::AddSIDToBoundaryDescriptor(&boundary, admin_sid.GetPSID())) {
    ::DeleteBoundaryDescriptor(boundary);
    return result;
  }
  const std::wstring alias = base::StrCat(
      {L"TestCrdNs_",
       base::ASCIIToWide(base::UnguessableToken::Create().ToString())});
  if (create_if_missing) {
    result.private_namespace =
        ::CreatePrivateNamespaceW(nullptr, boundary, alias.c_str());
    if (!result.private_namespace && ::GetLastError() == ERROR_ALREADY_EXISTS) {
      result.private_namespace =
          ::OpenPrivateNamespaceW(boundary, alias.c_str());
    }
  } else {
    result.private_namespace = ::OpenPrivateNamespaceW(boundary, alias.c_str());
  }
  ::DeleteBoundaryDescriptor(boundary);
  if (!result.private_namespace) {
    return result;
  }
  const std::wstring mutex_path =
      base::StrCat({alias, L"\\", kSetupMutexObjectName});
  if (create_if_missing) {
    result.mutex.Set(
        ::CreateMutexW(nullptr, /*bInitialOwner=*/FALSE, mutex_path.c_str()));
  } else {
    result.mutex.Set(::OpenMutexW(SYNCHRONIZE | READ_CONTROL,
                                  /*bInheritHandle=*/FALSE,
                                  mutex_path.c_str()));
  }
  return result;
}

void RunOnBackgroundThread(base::OnceClosure task) {
  ClosureDelegate delegate(std::move(task));
  base::DelegateSimpleThread thread(&delegate, "SetupMutexTestWorker");
  thread.Start();
  thread.Join();
}

DWORD TryAcquireOnBackgroundThread(HANDLE mutex_handle) {
  DWORD wait_result = WAIT_FAILED;
  RunOnBackgroundThread(base::BindOnce(
      [](HANDLE handle, DWORD* wait_out) {
        *wait_out = ::WaitForSingleObject(handle, 0);
        if (*wait_out == WAIT_OBJECT_0 || *wait_out == WAIT_ABANDONED) {
          ::ReleaseMutex(handle);
        }
      },
      mutex_handle, &wait_result));
  return wait_result;
}

void ExpectAdminOnlyProtectedKernelDacl(HANDLE handle,
                                        DWORD required_access = 0) {
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromHandle(
          handle, base::win::SecurityObjectType::kKernel,
          DACL_SECURITY_INFORMATION);
  ASSERT_TRUE(sd.has_value());
  EXPECT_TRUE(sd->dacl_protected());
  ASSERT_TRUE(sd->dacl().has_value());
  ASSERT_FALSE(sd->dacl()->is_null());

  PACL dacl = sd->dacl()->get();
  ACL_SIZE_INFORMATION acl_info = {};
  ASSERT_TRUE(::GetAclInformation(dacl, &acl_info, sizeof(acl_info),
                                  AclSizeInformation));
  ASSERT_EQ(acl_info.AceCount, 2u);

  const base::win::Sid system_sid(base::win::WellKnownSid::kLocalSystem);
  const base::win::Sid admins_sid(
      base::win::WellKnownSid::kBuiltinAdministrators);
  bool found_system = false;
  bool found_admins = false;
  for (DWORD i = 0; i < acl_info.AceCount; ++i) {
    void* raw_ace = nullptr;
    ASSERT_TRUE(::GetAce(dacl, i, &raw_ace));
    const auto* header = static_cast<const ACE_HEADER*>(raw_ace);
    ASSERT_EQ(header->AceType, ACCESS_ALLOWED_ACE_TYPE);
    auto* allow = static_cast<ACCESS_ALLOWED_ACE*>(raw_ace);
    PSID sid = reinterpret_cast<SID*>(&allow->SidStart);
    if (system_sid.Equal(sid)) {
      EXPECT_EQ(allow->Mask & required_access, required_access);
      found_system = true;
    } else if (admins_sid.Equal(sid)) {
      EXPECT_EQ(allow->Mask & required_access, required_access);
      found_admins = true;
    } else {
      ADD_FAILURE() << "Unexpected non-admin ACE on setup mutex object.";
    }
  }
  EXPECT_TRUE(found_system);
  EXPECT_TRUE(found_admins);
}

}  // namespace

class SetupRunnerTest : public testing::Test {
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
    config_.source_dir = temp_dir_.GetPath().Append(L"source");
    config_.install_dir = temp_dir_.GetPath().Append(L"install");
    config_.host_config_path =
        temp_dir_.GetPath().Append(L"config").Append(kHostConfigFileName);
    config_.legacy_install_dir = temp_dir_.GetPath().Append(L"legacy");
    config_.session_active_event_name =
        CreateUniqueEventName(L"Local\\TestSetupRunnerSessionActive");
    config_.update_pending_event_name =
        CreateUniqueEventName(L"Local\\TestSetupRunnerUpdatePending");
    config_.setup_mutex_name = CreateUniqueEventName(L"TestSetupRunnerMutex");
    config_.legacy_msi_delegate = &fake_legacy_msi_delegate_;
    config_.create_legacy_registry_migration_work_item = base::BindRepeating(
        [](FakeRegistryMigrationState* state) -> std::unique_ptr<WorkItem> {
          return std::make_unique<FakeRegistryMigrationWorkItem>(state);
        },
        base::Unretained(&registry_migration_state_));

    ASSERT_TRUE(base::CreateDirectory(config_.source_dir));
    for (const wchar_t* file_name : kPayloadFiles) {
      base::FilePath file_path = config_.source_dir.Append(file_name);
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

  SetupExitCode RunInstall() {
    base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
    cmd_line.AppendSwitch(kInstallSwitch);
    return RunSetupWithConfig(cmd_line, config_);
  }

  registry_util::RegistryOverrideManager registry_override_manager_;
  base::ScopedTempDir temp_dir_;
  std::optional<base::ScopedPathOverride> program_data_override_;
  FakeServiceManager fake_service_manager_;
  FakeFirewallManager fake_firewall_manager_;
  FakeRegistryMigrationState registry_migration_state_;
  FakeLegacyMsiDelegate fake_legacy_msi_delegate_{&fake_service_manager_,
                                                  &registry_migration_state_};
  // Declared after the fakes so `config_.legacy_msi_delegate` never dangles.
  SetupConfig config_;
};

TEST_F(SetupRunnerTest, LegacyMsiIsMigratedBeforeInstall) {
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  // Note: RegistryOverrideManager maps both registry views to the same key, so
  // the 32-bit cleanup also removes the values migrated to the native view.
  // Migrated values are covered by legacy_registry_migration_unittest.cc.
  // Simulate files and legacy-only registry keys the MSI uninstall failed to
  // remove.
  ASSERT_TRUE(base::CreateDirectory(config_.legacy_install_dir));
  ASSERT_TRUE(base::WriteFile(
      config_.legacy_install_dir.Append(kHostBinaryName), "legacy"));
  ASSERT_NO_FATAL_FAILURE(SeedLegacySawbuckProviderKey());
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_FALSE(registry_migration_state_.rollback_called);
  EXPECT_EQ(fake_legacy_msi_delegate_.uninstalled(),
            std::vector<std::wstring>{kLegacyProductCode});
  EXPECT_TRUE(fake_legacy_msi_delegate_.registry_migrated_before_uninstall());
  EXPECT_FALSE(fake_legacy_msi_delegate_.service_installed_before_uninstall());
  EXPECT_FALSE(base::PathExists(config_.legacy_install_dir));
  EXPECT_FALSE(LegacySawbuckProviderKeyExists());
  EXPECT_TRUE(fake_service_manager_.install_called());
  // Legacy service was not configured for auto-start, so setup keeps it
  // stopped and demand-start.
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_FALSE(fake_service_manager_.set_auto_start_called());
  EXPECT_TRUE(base::PathExists(config_.install_dir.Append(kHostBinaryName)));
}

TEST_F(SetupRunnerTest, LegacyMsiServiceAutoStartIsPreserved) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_TRUE(fake_service_manager_.start_called());
  EXPECT_TRUE(fake_service_manager_.set_auto_start_called());
  EXPECT_EQ(fake_service_manager_.IsServiceAutoStart(),
            ServiceAutoStartQueryResult::kAutoStart);

  // Verify the pending auto-start marker was cleared so a subsequent update
  // does not override a later manual start-type change.
  fake_legacy_msi_delegate_.set_related_products(std::vector<std::wstring>());
  fake_service_manager_.set_auto_start(
      ServiceAutoStartQueryResult::kNotAutoStart);
  fake_service_manager_.reset_set_auto_start_called();
  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_FALSE(fake_service_manager_.set_auto_start_called());
}

TEST_F(SetupRunnerTest, LegacyMsiAutoStartNotRestoredWhenHostConfigMissing) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_FALSE(fake_service_manager_.set_auto_start_called());
  EXPECT_EQ(fake_service_manager_.IsServiceAutoStart(),
            ServiceAutoStartQueryResult::kNotAutoStart);

  // Verify the pending auto-start marker was cleared even though auto-start
  // restore was skipped, so creating `host.json` before a later background
  // update does not unexpectedly enable auto-start.
  fake_legacy_msi_delegate_.set_related_products(std::vector<std::wstring>());
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_FALSE(fake_service_manager_.set_auto_start_called());
  EXPECT_EQ(fake_service_manager_.IsServiceAutoStart(),
            ServiceAutoStartQueryResult::kNotAutoStart);
}

TEST_F(SetupRunnerTest, LegacyMsiServiceDemandStartIsNotChanged) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  fake_service_manager_.set_state(ServiceStateQueryResult::kStopped);
  fake_service_manager_.set_auto_start(
      ServiceAutoStartQueryResult::kNotAutoStart);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_FALSE(fake_service_manager_.set_auto_start_called());
}

TEST_F(SetupRunnerTest, LegacyMsiAutoStartRestoredOnRetryAfterInstallFailure) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  fake_service_manager_.set_start_succeeds(false);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});

  // First attempt uninstalls the legacy MSI and then fails during install.
  EXPECT_EQ(RunInstall(), SetupExitCode::kInstallFailed);
  EXPECT_FALSE(fake_service_manager_.set_auto_start_called());

  // Retry runs with no legacy MSI left, and restores auto-start from the
  // persisted migration marker.
  fake_legacy_msi_delegate_.set_related_products(std::vector<std::wstring>());
  fake_service_manager_.set_start_succeeds(true);
  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.set_auto_start_called());
  EXPECT_EQ(fake_service_manager_.IsServiceAutoStart(),
            ServiceAutoStartQueryResult::kAutoStart);
}

TEST_F(SetupRunnerTest, LegacyMsiSetAutoStartFailureDoesNotFailInstall) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  fake_service_manager_.set_set_auto_start_succeeds(false);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_TRUE(fake_service_manager_.start_called());
  EXPECT_TRUE(fake_service_manager_.set_auto_start_called());

  // The pending auto-start marker is cleared once installation succeeds so a
  // later background update will not silently re-enable auto-start if the user
  // disables the host.
  fake_legacy_msi_delegate_.set_related_products(std::vector<std::wstring>());
  fake_service_manager_.set_set_auto_start_succeeds(true);
  fake_service_manager_.set_auto_start(
      ServiceAutoStartQueryResult::kNotAutoStart);
  fake_service_manager_.reset_set_auto_start_called();
  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_FALSE(fake_service_manager_.set_auto_start_called());
}

TEST_F(SetupRunnerTest, LegacyMsiMigrationRunsFullInstallEvenIfSessionActive) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  base::win::ScopedHandle session_event(
      ::CreateEventW(nullptr, /*bManualReset=*/TRUE, /*bInitialState=*/TRUE,
                     config_.session_active_event_name.c_str()));
  ASSERT_TRUE(session_event.is_valid());
  base::win::ScopedHandle update_pending_event(
      ::CreateEventW(nullptr, /*bManualReset=*/TRUE, /*bInitialState=*/FALSE,
                     config_.update_pending_event_name.c_str()));
  ASSERT_TRUE(update_pending_event.is_valid());

  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.start_called());
  EXPECT_EQ(::WaitForSingleObject(update_pending_event.Get(), 0),
            static_cast<DWORD>(WAIT_TIMEOUT));
}

TEST_F(SetupRunnerTest, LegacyMsiEnumerationFailureAbortsInstall) {
  fake_legacy_msi_delegate_.set_related_products(std::nullopt);
  const base::FilePath legacy_file =
      config_.legacy_install_dir.Append(kHostBinaryName);
  ASSERT_TRUE(base::CreateDirectory(config_.legacy_install_dir));
  ASSERT_TRUE(base::WriteFile(legacy_file, "legacy"));

  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_FALSE(registry_migration_state_.do_called);
  EXPECT_FALSE(fake_service_manager_.install_called());
  EXPECT_FALSE(base::DirectoryExists(config_.install_dir));
  EXPECT_TRUE(base::PathExists(legacy_file));
}

TEST_F(SetupRunnerTest, LegacyMsiRegistryMigrationFailureAbortsInstall) {
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  registry_migration_state_.do_succeeds = false;

  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_TRUE(registry_migration_state_.rollback_called);
  EXPECT_TRUE(fake_legacy_msi_delegate_.uninstalled().empty());
  EXPECT_FALSE(fake_service_manager_.install_called());
  EXPECT_FALSE(base::DirectoryExists(config_.install_dir));
}

TEST_F(SetupRunnerTest, LegacyMsiAutoStartQueryErrorAbortsInstall) {
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kError);

  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_TRUE(registry_migration_state_.rollback_called);
  EXPECT_TRUE(fake_legacy_msi_delegate_.uninstalled().empty());
  EXPECT_FALSE(fake_service_manager_.install_called());
  EXPECT_FALSE(base::DirectoryExists(config_.install_dir));
}

TEST_F(SetupRunnerTest, LegacyMsiUninstallFailureAbortsInstall) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_uninstall_result(ERROR_INSTALL_FAILURE);
  const base::FilePath legacy_file =
      config_.legacy_install_dir.Append(kHostBinaryName);
  ASSERT_TRUE(base::CreateDirectory(config_.legacy_install_dir));
  ASSERT_TRUE(base::WriteFile(legacy_file, "legacy"));
  ASSERT_NO_FATAL_FAILURE(SeedLegacySawbuckProviderKey());

  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_TRUE(registry_migration_state_.rollback_called);
  EXPECT_FALSE(
      registry_migration_state_.pending_auto_start_present_on_rollback);
  EXPECT_FALSE(fake_service_manager_.install_called());
  EXPECT_FALSE(base::DirectoryExists(config_.install_dir));
  EXPECT_TRUE(base::PathExists(legacy_file));
  EXPECT_TRUE(LegacySawbuckProviderKeyExists());

  // Because the legacy service still exists, the pending auto-start marker
  // was cleared and will not affect an unrelated subsequent install.
  fake_legacy_msi_delegate_.set_related_products(std::vector<std::wstring>());
  fake_service_manager_.set_auto_start(
      ServiceAutoStartQueryResult::kNotAutoStart);
  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_FALSE(fake_service_manager_.set_auto_start_called());
  EXPECT_TRUE(base::PathExists(legacy_file));
}

TEST_F(SetupRunnerTest,
       LegacyMsiUninstallFailureAfterServiceRemovalPreservesMigration) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_uninstall_result(ERROR_INSTALL_FAILURE);
  fake_legacy_msi_delegate_.set_apply_side_effects_on_failure(true);

  // Uninstall removes the service before failing: migrated registry values and
  // the pending auto-start marker must be preserved for the retry.
  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_FALSE(registry_migration_state_.rollback_called);
  EXPECT_FALSE(fake_service_manager_.install_called());

  // Keep `kLegacyProductCode` registered on the retry so `MigrateFromLegacyMsi`
  // runs while the service is already `kNotInstalled`, verifying that the
  // persisted pending auto-start marker is preserved rather than cleared.
  fake_legacy_msi_delegate_.set_uninstall_result(ERROR_SUCCESS);
  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_EQ(fake_legacy_msi_delegate_.uninstalled().size(), 2u);
  EXPECT_TRUE(fake_service_manager_.set_auto_start_called());
  EXPECT_EQ(fake_service_manager_.IsServiceAutoStart(),
            ServiceAutoStartQueryResult::kAutoStart);
}

TEST_F(SetupRunnerTest,
       LegacyMsiUninstallFailureWithServiceQueryErrorPreservesMigration) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_uninstall_result(ERROR_INSTALL_FAILURE);
  fake_legacy_msi_delegate_.set_apply_side_effects_on_failure(true);
  fake_legacy_msi_delegate_.set_post_uninstall_state(
      ServiceStateQueryResult::kError);

  // A transient SCM query error after uninstall failure must not discard
  // migrated registry values or clear the pending auto-start marker.
  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_FALSE(registry_migration_state_.rollback_called);
  EXPECT_FALSE(fake_service_manager_.install_called());

  fake_legacy_msi_delegate_.set_related_products(std::vector<std::wstring>());
  fake_service_manager_.set_state(ServiceStateQueryResult::kNotInstalled);
  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.set_auto_start_called());
  EXPECT_EQ(fake_service_manager_.IsServiceAutoStart(),
            ServiceAutoStartQueryResult::kAutoStart);
}

TEST_F(SetupRunnerTest,
       LegacyMsiRetryWithDemandStartClearsStalePendingAutoStartMarker) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_uninstall_result(ERROR_INSTALL_FAILURE);
  fake_legacy_msi_delegate_.set_apply_side_effects_on_failure(true);
  fake_legacy_msi_delegate_.set_post_uninstall_state(
      ServiceStateQueryResult::kError);

  // First attempt fails uninstall and hits a transient SCM query error,
  // preserving `PendingAutoStartRestore` even though the legacy install is
  // still present.
  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);

  // Before retry, the user switches the intact legacy service to demand-start.
  // The retry must clear the stale marker and keep demand-start.
  fake_service_manager_.set_state(ServiceStateQueryResult::kStopped);
  fake_service_manager_.set_auto_start(
      ServiceAutoStartQueryResult::kNotAutoStart);
  fake_legacy_msi_delegate_.set_uninstall_result(ERROR_SUCCESS);
  fake_legacy_msi_delegate_.set_post_uninstall_state(
      ServiceStateQueryResult::kNotInstalled);
  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_FALSE(fake_service_manager_.set_auto_start_called());
  EXPECT_EQ(fake_service_manager_.IsServiceAutoStart(),
            ServiceAutoStartQueryResult::kNotAutoStart);
}

TEST_F(SetupRunnerTest,
       LegacyMsiUninstallFailureAfterProductUnregistrationPreservesMigration) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_uninstall_result(ERROR_INSTALL_FAILURE);
  fake_legacy_msi_delegate_.set_apply_side_effects_on_failure(true);
  fake_legacy_msi_delegate_.set_post_uninstall_state(
      ServiceStateQueryResult::kStopPending);
  fake_legacy_msi_delegate_.set_post_uninstall_related_products(
      std::vector<std::wstring>());

  // Uninstall unregisters the MSI product before failing while another process
  // still holds a handle to the service (kStopPending): both migrated registry
  // values and the pending auto-start marker must be preserved for the retry.
  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_FALSE(registry_migration_state_.rollback_called);
  EXPECT_FALSE(fake_service_manager_.install_called());

  // Once the handle closes and SCM finishes deleting the service, retry runs
  // with no remaining MSI products and must still restore SERVICE_AUTO_START.
  fake_service_manager_.set_state(ServiceStateQueryResult::kNotInstalled);
  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.set_auto_start_called());
  EXPECT_EQ(fake_service_manager_.IsServiceAutoStart(),
            ServiceAutoStartQueryResult::kAutoStart);
}

TEST_F(SetupRunnerTest, LegacyMsiWaitsForServiceDeletionAcrossMultiplePolls) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_post_uninstall_poll_states({
      ServiceStateQueryResult::kStopPending,
      ServiceStateQueryResult::kStopPending,
  });
  config_.legacy_service_deletion_poll_interval = base::TimeDelta();
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_FALSE(fake_service_manager_.has_queued_states());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_TRUE(fake_service_manager_.start_called());
}

TEST_F(SetupRunnerTest, LegacyMsiServiceDeletionTimeoutAbortsInstall) {
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_post_uninstall_state(
      ServiceStateQueryResult::kStopPending);
  config_.legacy_service_deletion_timeout = base::TimeDelta();
  config_.legacy_service_deletion_poll_interval = base::TimeDelta();

  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_FALSE(registry_migration_state_.rollback_called);
  EXPECT_FALSE(fake_service_manager_.install_called());
}

TEST_F(SetupRunnerTest, LegacyMsiServiceDeletionQueryErrorAbortsInstall) {
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_post_uninstall_state(
      ServiceStateQueryResult::kError);

  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_FALSE(registry_migration_state_.rollback_called);
  EXPECT_FALSE(fake_service_manager_.install_called());
}

TEST_F(SetupRunnerTest, ConflictingSwitchesReturnsInvalidArguments) {
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line.AppendSwitch(kInstallSwitch);
  cmd_line.AppendSwitch(kUninstallSwitch);

  EXPECT_EQ(RunSetupWithConfig(cmd_line, config_),
            SetupExitCode::kInvalidArguments);
}

TEST_F(SetupRunnerTest, InstallFromInstallDirReturnsInvalidArguments) {
  config_.source_dir = config_.install_dir;

  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  EXPECT_EQ(RunSetupWithConfig(cmd_line, config_),
            SetupExitCode::kInvalidArguments);
  EXPECT_FALSE(fake_service_manager_.stop_called());
  EXPECT_FALSE(fake_service_manager_.install_called());
}

TEST_F(SetupRunnerTest, InstallFromInstallDirAliasReturnsInvalidArguments) {
  ASSERT_TRUE(base::CreateDirectory(config_.install_dir));
  // Reference the same existing directory through a `..` segment and trailing
  // separator to verify canonical file-object comparison catches path aliases.
  config_.source_dir = config_.install_dir.Append(L"..")
                           .Append(config_.install_dir.BaseName())
                           .AsEndingWithSeparator();

  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  EXPECT_EQ(RunSetupWithConfig(cmd_line, config_),
            SetupExitCode::kInvalidArguments);
  EXPECT_FALSE(fake_service_manager_.stop_called());
  EXPECT_FALSE(fake_service_manager_.install_called());
}

TEST_F(SetupRunnerTest, InstallWhenHostIdleRunsFullInstallPipeline) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_service_manager_.set_auto_start(ServiceAutoStartQueryResult::kAutoStart);
  const base::FilePath legacy_file =
      config_.legacy_install_dir.Append(kHostBinaryName);
  ASSERT_TRUE(base::CreateDirectory(config_.legacy_install_dir));
  ASSERT_TRUE(base::WriteFile(legacy_file, "legacy"));
  ASSERT_NO_FATAL_FAILURE(SeedLegacySawbuckProviderKey());

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_legacy_msi_delegate_.uninstalled().empty());
  EXPECT_FALSE(registry_migration_state_.do_called);
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_TRUE(fake_service_manager_.start_called());
  EXPECT_TRUE(base::PathExists(config_.install_dir.Append(kHostBinaryName)));
  EXPECT_TRUE(base::DirectoryExists(config_.host_config_path.DirName()));
  EXPECT_TRUE(base::PathExists(legacy_file));
  EXPECT_TRUE(LegacySawbuckProviderKeyExists());
}

TEST_F(SetupRunnerTest, DefaultNoSwitchRunsInstallPipeline) {
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);

  EXPECT_EQ(RunSetupWithConfig(cmd_line, config_), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.install_called());
  // Fresh install without host.json must not start the unconfigured service.
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_TRUE(base::PathExists(config_.install_dir.Append(kHostBinaryName)));
  EXPECT_TRUE(base::DirectoryExists(config_.host_config_path.DirName()));
}

TEST_F(SetupRunnerTest, UpdateDoesNotRestartDisabledHostWithExistingConfig) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));
  fake_service_manager_.set_state(ServiceStateQueryResult::kStopped);
  fake_service_manager_.set_auto_start(
      ServiceAutoStartQueryResult::kNotAutoStart);

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
}

TEST_F(SetupRunnerTest, ReinstallDoesNotStartHostWithLeftoverConfig) {
  ASSERT_NO_FATAL_FAILURE(
      CreateTrustedHostConfigFile(config_.host_config_path));

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
}

TEST_F(SetupRunnerTest, UpdateWhenSessionActiveRunsUpdatePendingPipeline) {
  base::win::ScopedHandle session_event(
      ::CreateEventW(nullptr, /*bManualReset=*/TRUE, /*bInitialState=*/TRUE,
                     config_.session_active_event_name.c_str()));
  ASSERT_TRUE(session_event.is_valid());

  base::win::ScopedHandle update_pending_event(
      ::CreateEventW(nullptr, /*bManualReset=*/TRUE, /*bInitialState=*/FALSE,
                     config_.update_pending_event_name.c_str()));
  ASSERT_TRUE(update_pending_event.is_valid());

  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  // Active session must not be stopped; update-pending event must be signaled.
  EXPECT_TRUE(fake_legacy_msi_delegate_.uninstalled().empty());
  EXPECT_FALSE(registry_migration_state_.do_called);
  EXPECT_FALSE(fake_service_manager_.stop_called());
  EXPECT_EQ(::WaitForSingleObject(update_pending_event.Get(), 0),
            static_cast<DWORD>(WAIT_OBJECT_0));
  EXPECT_TRUE(base::PathExists(config_.install_dir.Append(kHostBinaryName)));
  EXPECT_TRUE(base::DirectoryExists(config_.host_config_path.DirName()));
}

TEST_F(SetupRunnerTest, InstallFailureRollsBackAndReturnsInstallFailed) {
  fake_service_manager_.set_install_succeeds(false);

  EXPECT_EQ(RunInstall(), SetupExitCode::kInstallFailed);
  EXPECT_TRUE(fake_service_manager_.uninstall_called());
  EXPECT_FALSE(base::PathExists(config_.install_dir.Append(kHostBinaryName)));
  EXPECT_FALSE(base::DirectoryExists(config_.host_config_path.DirName()));
}

TEST_F(SetupRunnerTest, InstallFailsWhenConfigDirectoryIsReparsePoint) {
  base::ScopedTempDir target_dir;
  ASSERT_TRUE(target_dir.CreateUniqueTempDir());

  base::FilePath config_dir = config_.host_config_path.DirName();
  ASSERT_TRUE(base::CreateDirectory(config_dir));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(config_dir,
                                               target_dir.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  EXPECT_EQ(RunInstall(), SetupExitCode::kInstallFailed);
  EXPECT_FALSE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.start_called());
  EXPECT_FALSE(base::DirectoryExists(config_.install_dir));
}

TEST_F(SetupRunnerTest,
       UpdateWhenSessionActiveFailsWhenConfigDirectoryIsReparsePoint) {
  base::win::ScopedHandle session_event(
      ::CreateEventW(nullptr, /*bManualReset=*/TRUE, /*bInitialState=*/TRUE,
                     config_.session_active_event_name.c_str()));
  ASSERT_TRUE(session_event.is_valid());

  base::win::ScopedHandle update_pending_event(
      ::CreateEventW(nullptr, /*bManualReset=*/TRUE, /*bInitialState=*/FALSE,
                     config_.update_pending_event_name.c_str()));
  ASSERT_TRUE(update_pending_event.is_valid());

  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);

  base::ScopedTempDir target_dir;
  ASSERT_TRUE(target_dir.CreateUniqueTempDir());
  base::FilePath config_dir = config_.host_config_path.DirName();
  ASSERT_TRUE(base::CreateDirectory(config_dir));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(config_dir,
                                               target_dir.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  EXPECT_EQ(RunInstall(), SetupExitCode::kInstallFailed);
  EXPECT_FALSE(fake_service_manager_.stop_called());
  EXPECT_EQ(::WaitForSingleObject(update_pending_event.Get(), 0),
            static_cast<DWORD>(WAIT_TIMEOUT));
  EXPECT_FALSE(base::DirectoryExists(config_.install_dir));
}

TEST_F(SetupRunnerTest, UninstallRemovesFilesAndService) {
  ASSERT_EQ(RunInstall(), SetupExitCode::kSuccess);

  base::CommandLine uninstall_cmd(base::CommandLine::NO_PROGRAM);
  uninstall_cmd.AppendSwitch(kUninstallSwitch);
  EXPECT_EQ(RunSetupWithConfig(uninstall_cmd, config_),
            SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.uninstall_called());
  EXPECT_FALSE(base::PathExists(config_.install_dir.Append(kHostBinaryName)));
}

TEST_F(SetupRunnerTest, ConcurrentInstanceReturnsAlreadyRunning) {
  // Windows mutexes are re-entrant on the owning thread, so hold the private
  // namespace mutex on a background thread while invoking RunSetupWithConfig
  // on the test thread.
  base::WaitableEvent mutex_acquired(
      base::WaitableEvent::ResetPolicy::MANUAL,
      base::WaitableEvent::InitialState::NOT_SIGNALED);
  base::WaitableEvent release_mutex(
      base::WaitableEvent::ResetPolicy::MANUAL,
      base::WaitableEvent::InitialState::NOT_SIGNALED);
  bool acquired_ok = false;

  ClosureDelegate delegate(base::BindOnce(
      [](std::wstring boundary_name, base::WaitableEvent* acquired,
         base::WaitableEvent* release, bool* acquired_ok_out) {
        base::ScopedClosureRunner signal_done(base::BindOnce(
            &base::WaitableEvent::Signal, base::Unretained(acquired)));
        ScopedTestPrivateMutex holder = OpenOrCreateTestPrivateMutex(
            boundary_name, /*create_if_missing=*/true);
        if (!holder.is_valid()) {
          return;
        }
        DWORD wait = ::WaitForSingleObject(holder.mutex.get(), INFINITE);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
          return;
        }
        *acquired_ok_out = true;
        signal_done.RunAndReset();
        release->Wait();
        ::ReleaseMutex(holder.mutex.get());
      },
      config_.setup_mutex_name, &mutex_acquired, &release_mutex, &acquired_ok));

  base::DelegateSimpleThread thread(&delegate, "SetupMutexHolder");
  thread.Start();
  mutex_acquired.Wait();
  base::ScopedClosureRunner join_holder(base::BindOnce(
      [](base::WaitableEvent* release, base::DelegateSimpleThread* worker) {
        release->Signal();
        worker->Join();
      },
      &release_mutex, &thread));
  ASSERT_TRUE(acquired_ok);

  // Seed legacy MSI state to verify contended invocations fail before any
  // migration, service, or filesystem side effects occur.
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});

  EXPECT_EQ(RunInstall(), SetupExitCode::kAlreadyRunning);

  base::CommandLine uninstall_cmd(base::CommandLine::NO_PROGRAM);
  uninstall_cmd.AppendSwitch(kUninstallSwitch);
  EXPECT_EQ(RunSetupWithConfig(uninstall_cmd, config_),
            SetupExitCode::kAlreadyRunning);

  EXPECT_TRUE(fake_legacy_msi_delegate_.uninstalled().empty());
  EXPECT_FALSE(registry_migration_state_.do_called);
  EXPECT_FALSE(fake_service_manager_.install_called());
  EXPECT_FALSE(fake_service_manager_.uninstall_called());
  EXPECT_FALSE(base::PathExists(config_.install_dir));

  join_holder.RunAndReset();

  // Once the other instance releases the mutex, setup proceeds normally.
  fake_legacy_msi_delegate_.set_related_products(std::vector<std::wstring>{});
  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
}

TEST_F(SetupRunnerTest, MutexHeldDuringPipelineWithAdminOnlyDaclAndReleased) {
  bool probed_mid_pipeline = false;
  DWORD mid_pipeline_wait_result = WAIT_FAILED;
  // Keep a non-owning reference alive after mid-pipeline so we can probe
  // post-return mutex release from a separate thread.
  std::optional<ScopedTestPrivateMutex> post_run_probe;

  fake_service_manager_.set_on_install_callback(base::BindRepeating(
      [](std::wstring boundary_name, bool* probed_out, DWORD* wait_out,
         std::optional<ScopedTestPrivateMutex>* keep_alive_out) {
        *probed_out = true;
        RunOnBackgroundThread(base::BindOnce(
            [](std::wstring name, DWORD* wait_result_out) {
              ScopedTestPrivateMutex probe = OpenOrCreateTestPrivateMutex(
                  name, /*create_if_missing=*/false);
              ASSERT_TRUE(probe.is_valid());
              ASSERT_NO_FATAL_FAILURE(
                  ExpectAdminOnlyProtectedKernelDacl(probe.private_namespace));
              ASSERT_NO_FATAL_FAILURE(ExpectAdminOnlyProtectedKernelDacl(
                  probe.mutex.get(), MUTEX_ALL_ACCESS));
              *wait_result_out = ::WaitForSingleObject(probe.mutex.get(), 0);
              if (*wait_result_out == WAIT_OBJECT_0 ||
                  *wait_result_out == WAIT_ABANDONED) {
                ::ReleaseMutex(probe.mutex.get());
              }
            },
            boundary_name, wait_out));
        if (!keep_alive_out->has_value()) {
          keep_alive_out->emplace(OpenOrCreateTestPrivateMutex(
              boundary_name, /*create_if_missing=*/false));
        }
      },
      config_.setup_mutex_name, &probed_mid_pipeline, &mid_pipeline_wait_result,
      &post_run_probe));

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(probed_mid_pipeline);
  EXPECT_EQ(mid_pipeline_wait_result, static_cast<DWORD>(WAIT_TIMEOUT));
  ASSERT_TRUE(post_run_probe.has_value());
  ASSERT_TRUE(post_run_probe->is_valid());

  // After `RunInstall()` returns, another thread must be able to acquire the
  // mutex immediately (verifying `ReleaseMutex` ran).
  EXPECT_EQ(TryAcquireOnBackgroundThread(post_run_probe->mutex.get()),
            static_cast<DWORD>(WAIT_OBJECT_0));

  // Verify mutex is also released on early-return failure paths.
  fake_service_manager_.set_on_install_callback({});
  fake_service_manager_.set_install_succeeds(false);
  EXPECT_EQ(RunInstall(), SetupExitCode::kInstallFailed);

  EXPECT_EQ(TryAcquireOnBackgroundThread(post_run_probe->mutex.get()),
            static_cast<DWORD>(WAIT_OBJECT_0));
}

TEST_F(SetupRunnerTest, RecoversFromAbandonedSetupMutex) {
  // Keep the private namespace and mutex handle alive in the test process while
  // the owning thread exits without calling ReleaseMutex, putting the mutex
  // into WAIT_ABANDONED.
  ScopedTestPrivateMutex kept_alive = OpenOrCreateTestPrivateMutex(
      config_.setup_mutex_name, /*create_if_missing=*/true);
  ASSERT_TRUE(kept_alive.is_valid());

  RunOnBackgroundThread(base::BindOnce(
      [](std::wstring boundary_name) {
        ScopedTestPrivateMutex abandoner = OpenOrCreateTestPrivateMutex(
            boundary_name, /*create_if_missing=*/false);
        ASSERT_TRUE(abandoner.is_valid());
        ASSERT_EQ(::WaitForSingleObject(abandoner.mutex.get(), INFINITE),
                  static_cast<DWORD>(WAIT_OBJECT_0));
        // Intentionally exit without calling ReleaseMutex.
      },
      config_.setup_mutex_name));

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_EQ(TryAcquireOnBackgroundThread(kept_alive.mutex.get()),
            static_cast<DWORD>(WAIT_OBJECT_0));
}

TEST_F(SetupRunnerTest, EmptyMutexNameReturnsMutexAcquisitionFailed) {
  config_.setup_mutex_name.clear();
  EXPECT_EQ(RunInstall(), SetupExitCode::kMutexAcquisitionFailed);
}

}  // namespace remoting::installer
