// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/setup_runner.h"

#include <windows.h>

#include <deque>
#include <memory>
#include <optional>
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
#include "base/memory/raw_ref.h"
#include "base/process/process_info.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/file_path_reparse_point_win.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_reg_util_win.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/win/scoped_handle.h"
#include "chrome/installer/util/work_item.h"
#include "remoting/host/installer/win/setup/file_util.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "remoting/host/installer/win/setup/legacy_msi_util.h"
#include "remoting/host/installer/win/setup/service_util.h"
#include "remoting/host/installer/win/setup/service_work_items.h"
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
    install_called_ = true;
    if (state_ == ServiceStateQueryResult::kNotInstalled) {
      state_ = ServiceStateQueryResult::kStopped;
    }
    binary_path_name_ = host_binary_path.value();
    return true;
  }

  bool SetServiceBinaryPathName(const std::wstring& binary_path_name) override {
    binary_path_name_ = binary_path_name;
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
    binary_path_name_.reset();
    return true;
  }

  void set_state(ServiceStateQueryResult state) { state_ = state; }
  void QueueState(ServiceStateQueryResult state) {
    state_sequence_.push_back(state);
  }
  void set_start_succeeds(bool succeeds) { start_succeeds_ = succeeds; }

  bool install_called() const { return install_called_; }
  bool start_called() const { return start_called_; }
  bool stop_called() const { return stop_called_; }
  bool uninstall_called() const { return uninstall_called_; }
  bool has_queued_states() const { return !state_sequence_.empty(); }

 private:
  ServiceStateQueryResult state_ = ServiceStateQueryResult::kNotInstalled;
  std::deque<ServiceStateQueryResult> state_sequence_;
  std::optional<std::wstring> binary_path_name_;
  bool start_succeeds_ = true;
  bool install_called_ = false;
  bool start_called_ = false;
  bool stop_called_ = false;
  bool uninstall_called_ = false;
};

struct FakeRegistryMigrationState {
  bool do_succeeds = true;
  bool do_called = false;
  bool rollback_called = false;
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

  void RollbackImpl() override { state_->rollback_called = true; }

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
    config_.session_active_event_name =
        CreateUniqueEventName(L"Local\\TestSetupRunnerSessionActive");
    config_.update_pending_event_name =
        CreateUniqueEventName(L"Local\\TestSetupRunnerUpdatePending");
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
  FakeRegistryMigrationState registry_migration_state_;
  FakeLegacyMsiDelegate fake_legacy_msi_delegate_{&fake_service_manager_,
                                                  &registry_migration_state_};
  // Declared after the fakes so `config_.legacy_msi_delegate` never dangles.
  SetupConfig config_;
};

TEST_F(SetupRunnerTest, LegacyMsiIsMigratedBeforeInstall) {
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});

  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_FALSE(registry_migration_state_.rollback_called);
  EXPECT_EQ(fake_legacy_msi_delegate_.uninstalled(),
            std::vector<std::wstring>{kLegacyProductCode});
  EXPECT_TRUE(fake_legacy_msi_delegate_.registry_migrated_before_uninstall());
  EXPECT_FALSE(fake_legacy_msi_delegate_.service_installed_before_uninstall());
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_TRUE(fake_service_manager_.start_called());
  EXPECT_TRUE(base::PathExists(config_.install_dir.Append(kHostBinaryName)));
}

TEST_F(SetupRunnerTest, LegacyMsiMigrationRunsFullInstallEvenIfSessionActive) {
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

  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_FALSE(registry_migration_state_.do_called);
  EXPECT_FALSE(fake_service_manager_.install_called());
  EXPECT_FALSE(base::DirectoryExists(config_.install_dir));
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

TEST_F(SetupRunnerTest, LegacyMsiUninstallFailureAbortsInstall) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_uninstall_result(ERROR_INSTALL_FAILURE);

  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_TRUE(registry_migration_state_.rollback_called);
  EXPECT_FALSE(fake_service_manager_.install_called());
  EXPECT_FALSE(base::DirectoryExists(config_.install_dir));
}

TEST_F(SetupRunnerTest,
       LegacyMsiUninstallFailureAfterServiceRemovalPreservesMigration) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_uninstall_result(ERROR_INSTALL_FAILURE);
  fake_legacy_msi_delegate_.set_apply_side_effects_on_failure(true);

  // Uninstall removes the service before failing: migrated registry values must
  // be preserved for the retry.
  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_FALSE(registry_migration_state_.rollback_called);
  EXPECT_FALSE(fake_service_manager_.install_called());
}

TEST_F(SetupRunnerTest,
       LegacyMsiUninstallFailureWithServiceQueryErrorPreservesMigration) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_uninstall_result(ERROR_INSTALL_FAILURE);
  fake_legacy_msi_delegate_.set_apply_side_effects_on_failure(true);
  fake_legacy_msi_delegate_.set_post_uninstall_state(
      ServiceStateQueryResult::kError);

  // A transient SCM query error after uninstall failure must not discard
  // migrated registry values.
  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_FALSE(registry_migration_state_.rollback_called);
  EXPECT_FALSE(fake_service_manager_.install_called());
}

TEST_F(SetupRunnerTest,
       LegacyMsiUninstallFailureAfterProductUnregistrationPreservesMigration) {
  fake_service_manager_.set_state(ServiceStateQueryResult::kRunning);
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_uninstall_result(ERROR_INSTALL_FAILURE);
  fake_legacy_msi_delegate_.set_apply_side_effects_on_failure(true);
  fake_legacy_msi_delegate_.set_post_uninstall_state(
      ServiceStateQueryResult::kStopPending);
  fake_legacy_msi_delegate_.set_post_uninstall_related_products(
      std::vector<std::wstring>());

  // Uninstall unregisters the MSI product before failing while another process
  // still holds a handle to the service (kStopPending): migrated registry
  // values must be preserved for the retry.
  EXPECT_EQ(RunInstall(), SetupExitCode::kLegacyMigrationFailed);
  EXPECT_TRUE(registry_migration_state_.do_called);
  EXPECT_FALSE(registry_migration_state_.rollback_called);
  EXPECT_FALSE(fake_service_manager_.install_called());
}

TEST_F(SetupRunnerTest, LegacyMsiWaitsForServiceDeletionAcrossMultiplePolls) {
  fake_legacy_msi_delegate_.set_related_products(
      std::vector<std::wstring>{kLegacyProductCode});
  fake_legacy_msi_delegate_.set_post_uninstall_poll_states({
      ServiceStateQueryResult::kStopPending,
      ServiceStateQueryResult::kStopPending,
  });
  config_.legacy_service_deletion_poll_interval = base::TimeDelta();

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

TEST_F(SetupRunnerTest, InstallWhenHostIdleRunsFullInstallPipeline) {
  EXPECT_EQ(RunInstall(), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_legacy_msi_delegate_.uninstalled().empty());
  EXPECT_FALSE(registry_migration_state_.do_called);
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_TRUE(fake_service_manager_.start_called());
  EXPECT_TRUE(base::PathExists(config_.install_dir.Append(kHostBinaryName)));
  EXPECT_TRUE(base::DirectoryExists(config_.host_config_path.DirName()));
}

TEST_F(SetupRunnerTest, DefaultNoSwitchRunsInstallPipeline) {
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);

  EXPECT_EQ(RunSetupWithConfig(cmd_line, config_), SetupExitCode::kSuccess);
  EXPECT_TRUE(fake_service_manager_.install_called());
  EXPECT_TRUE(fake_service_manager_.start_called());
  EXPECT_TRUE(base::PathExists(config_.install_dir.Append(kHostBinaryName)));
  EXPECT_TRUE(base::DirectoryExists(config_.host_config_path.DirName()));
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
  fake_service_manager_.set_start_succeeds(false);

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

}  // namespace remoting::installer
