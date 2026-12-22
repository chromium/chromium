// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/setup/daemon_controller_delegate_win.h"

#include <windows.h>

#include <aclapi.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base_paths_win.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/process/process_info.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/file_path_reparse_point_win.h"
#include "base/test/scoped_path_override.h"
#include "base/test/task_environment.h"
#include "base/test/test_reg_util_win.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "base/win/access_control_list.h"
#include "base/win/scoped_handle.h"
#include "base/win/scoped_localalloc.h"
#include "base/win/security_descriptor.h"
#include "base/win/sid.h"
#include "base/win/win_util.h"
#include "remoting/base/auto_thread.h"
#include "remoting/base/auto_thread_task_runner.h"
#include "remoting/host/config_file_watcher.h"
#include "remoting/host/host_config.h"
#include "remoting/host/win/file_security_test_helpers.h"
#include "remoting/host/win/file_security_util.h"
#include "remoting/host/win/security_descriptor.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {

namespace {

constexpr DWORD kShareAll =
    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

void ExpectAdminOwnedAndProtectedDacl(const base::FilePath& path,
                                      ACCESS_MASK allowed_non_admin_mask) {
  PSID owner_sid = nullptr;
  PACL dacl = nullptr;
  PSECURITY_DESCRIPTOR raw_sd = nullptr;
  ASSERT_EQ(
      ::GetNamedSecurityInfoW(
          path.value().c_str(), SE_FILE_OBJECT,
          OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner_sid,
          /*ppsidGroup=*/nullptr, &dacl, /*ppSacl=*/nullptr, &raw_sd),
      static_cast<DWORD>(ERROR_SUCCESS));
  base::win::ScopedLocalAlloc scoped_sd = base::win::TakeLocalAlloc(raw_sd);
  ASSERT_NE(owner_sid, nullptr);
  ASSERT_NE(dacl, nullptr);
  EXPECT_TRUE(::IsWellKnownSid(owner_sid, WinBuiltinAdministratorsSid));

  SECURITY_DESCRIPTOR_CONTROL control = 0;
  DWORD revision = 0;
  ASSERT_TRUE(
      ::GetSecurityDescriptorControl(scoped_sd.get(), &control, &revision));
  EXPECT_NE(control & SE_DACL_PROTECTED, 0);

  base::win::ScopedHandle handle(::CreateFileW(
      path.value().c_str(), READ_CONTROL, kShareAll, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  ASSERT_TRUE(handle.is_valid());
  const SecurityDescriptorPolicy policy = {
      .allow_trusted_installer = false,
      .allow_inherit_only_creator_owner = false,
      .allowed_non_admin_mask = allowed_non_admin_mask,
  };
  std::optional<SecurityDescriptorInspection> inspection =
      InspectFileSecurityDescriptor(handle.Get(), policy);
  ASSERT_TRUE(inspection.has_value());
  EXPECT_TRUE(inspection->trusted_owner);
  EXPECT_TRUE(inspection->safe_dacl);
}

void ExpectDaclGrantsAccess(const base::FilePath& path,
                            base::win::WellKnownSid well_known_sid,
                            ACCESS_MASK required_mask) {
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromFile(path, DACL_SECURITY_INFORMATION);
  ASSERT_TRUE(sd.has_value());
  ASSERT_TRUE(sd->dacl().has_value());
  ASSERT_FALSE(sd->dacl()->is_null());
  PACL dacl = sd->dacl()->get();

  ACL_SIZE_INFORMATION acl_info = {};
  ASSERT_TRUE(::GetAclInformation(dacl, &acl_info, sizeof(acl_info),
                                  AclSizeInformation));

  constexpr GENERIC_MAPPING kFileGenericMapping = {
      FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE,
      FILE_ALL_ACCESS};
  const base::win::Sid target_sid(well_known_sid);
  bool found_grant = false;
  for (DWORD i = 0; i < acl_info.AceCount; ++i) {
    void* raw_ace = nullptr;
    ASSERT_TRUE(::GetAce(dacl, i, &raw_ace));
    const auto* header = static_cast<const ACE_HEADER*>(raw_ace);
    if (header->AceType != ACCESS_ALLOWED_ACE_TYPE ||
        (header->AceFlags & INHERIT_ONLY_ACE) != 0) {
      continue;
    }
    auto* allow_ace = static_cast<ACCESS_ALLOWED_ACE*>(raw_ace);
    PSID sid = &allow_ace->SidStart;
    ACCESS_MASK mask = allow_ace->Mask;
    GENERIC_MAPPING mapping = kFileGenericMapping;
    ::MapGenericMask(&mask, &mapping);
    if (target_sid.Equal(sid) && (mask & required_mask) == required_mask) {
      found_grant = true;
      break;
    }
  }
  EXPECT_TRUE(found_grant) << "Expected DACL on " << path.value()
                           << " to grant required access mask "
                           << required_mask;
}

class TestDaemonControllerDelegateWin : public DaemonControllerDelegateWin {
 public:
  using DaemonControllerDelegateWin::DaemonControllerDelegateWin;

  bool is_privileged() const override {
    return privileged_override_.value_or(
        DaemonControllerDelegateWin::is_privileged());
  }

  void set_is_privileged_for_testing(bool privileged) {
    privileged_override_ = privileged;
  }

  bool start_daemon_called() const { return start_daemon_called_; }

  int transient_retry_count() const { return transient_retry_count_; }

  void set_on_transient_retry_for_testing(base::RepeatingClosure callback) {
    on_transient_retry_ = std::move(callback);
  }

 protected:
  bool StartDaemon() override {
    start_daemon_called_ = true;
    return true;
  }

  void SleepForTransientRetry(base::TimeDelta) override {
    ++transient_retry_count_;
    if (on_transient_retry_) {
      on_transient_retry_.Run();
    }
  }

 private:
  std::optional<bool> privileged_override_;
  bool start_daemon_called_ = false;
  int transient_retry_count_ = 0;
  base::RepeatingClosure on_transient_retry_;
};

class MockConfigFileWatcherDelegate : public ConfigFileWatcher::Delegate {
 public:
  MOCK_METHOD(void, OnConfigUpdated, (const std::string&), (override));
  MOCK_METHOD(void, OnConfigWatcherError, (), (override));
};

void GetDirectoryFileInfo(const base::FilePath& dir,
                          BY_HANDLE_FILE_INFORMATION* info_out) {
  base::win::ScopedHandle handle(::CreateFileW(
      dir.value().c_str(), FILE_READ_ATTRIBUTES | READ_CONTROL, kShareAll,
      nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  ASSERT_TRUE(handle.is_valid());
  ASSERT_TRUE(::GetFileInformationByHandle(handle.Get(), info_out));
}

std::unique_ptr<ConfigFileWatcher> CreateConfigWatcher(
    base::test::SingleThreadTaskEnvironment& task_environment,
    base::RunLoop& run_loop,
    const base::FilePath& config_path) {
  auto task_runner = base::MakeRefCounted<AutoThreadTaskRunner>(
      task_environment.GetMainThreadTaskRunner(), run_loop.QuitClosure());
  scoped_refptr<AutoThreadTaskRunner> io_task_runner =
      AutoThread::CreateWithType("IPC thread", task_runner,
                                 base::MessagePumpType::IO);
  return std::make_unique<ConfigFileWatcher>(task_runner, io_task_runner,
                                             config_path);
}

base::DictValue MakeValidConfig(std::string_view host_id = "test_host_id") {
  base::DictValue config;
  config.Set(kHostIdConfigPath, host_id);
  config.Set(kHostOwnerConfigPath, "owner@google.com");
  config.Set(kServiceAccountConfigPath, "service_account@google.com");
  return config;
}

}  // namespace

class DaemonControllerDelegateWinTest : public testing::Test {
 public:
  DaemonControllerDelegateWinTest() = default;

  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_LOCAL_MACHINE));
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    program_data_override_.emplace(base::DIR_COMMON_APP_DATA,
                                   temp_dir_.GetPath(), /*is_absolute=*/true,
                                   /*create=*/false);
    vendor_dir_ = temp_dir_.GetPath().Append(L"Google");
    config_dir_ = vendor_dir_.Append(L"Chrome Remote Desktop");
    delegate_ = std::make_unique<TestDaemonControllerDelegateWin>(config_dir_);
  }

 protected:
  void CreateTrustedConfigDirs() {
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(vendor_dir_, kHostConfigIntermediateDirSddl));
    ASSERT_NO_FATAL_FAILURE(
        CreateDirectoryWithSddl(config_dir_, kHostConfigDirSddl));
  }

  void WriteUnprivilegedConfig(const base::DictValue& config) {
    if (base::IsCurrentProcessElevated()) {
      ASSERT_NO_FATAL_FAILURE(CreateTrustedConfigDirs());
      ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
          config_dir_.Append(kDefaultUnprivilegedConfigFileName),
          kUnprivilegedHostConfigFileSddl, HostConfigToJson(config)));
      return;
    }
    ASSERT_TRUE(base::CreateDirectory(config_dir_));
    ASSERT_TRUE(HostConfigToJsonFile(
        config, config_dir_.Append(kDefaultUnprivilegedConfigFileName)));
  }

  DaemonController::AsyncResult RunUpdateConfig(
      base::DictValue updated_config) {
    bool callback_called = false;
    DaemonController::AsyncResult result = DaemonController::RESULT_FAILED;
    delegate_->UpdateConfig(
        std::move(updated_config),
        base::BindLambdaForTesting([&](DaemonController::AsyncResult r) {
          result = r;
          callback_called = true;
        }));
    EXPECT_TRUE(callback_called);
    return result;
  }

  DaemonController::AsyncResult RunSetConfigAndStart(base::DictValue config,
                                                     bool consent = false) {
    bool callback_called = false;
    DaemonController::AsyncResult result = DaemonController::RESULT_FAILED;
    delegate_->SetConfigAndStart(
        std::move(config), consent,
        base::BindLambdaForTesting([&](DaemonController::AsyncResult r) {
          result = r;
          callback_called = true;
        }));
    EXPECT_TRUE(callback_called);
    return result;
  }

  registry_util::RegistryOverrideManager registry_override_manager_;
  base::ScopedTempDir temp_dir_;
  std::optional<base::ScopedPathOverride> program_data_override_;
  base::FilePath vendor_dir_;
  base::FilePath config_dir_;
  std::unique_ptr<TestDaemonControllerDelegateWin> delegate_;
};

TEST_F(DaemonControllerDelegateWinTest, GetConfigReturnsNulloptWhenNoConfig) {
  EXPECT_FALSE(delegate_->GetConfig().has_value());
  EXPECT_EQ(delegate_->transient_retry_count(), 0);
}

TEST_F(DaemonControllerDelegateWinTest, GetConfigReturnsUnprivilegedConfig) {
  base::DictValue config;
  config.Set(kHostIdConfigPath, "test_host_id");
  WriteUnprivilegedConfig(config);

  std::optional<base::DictValue> result = delegate_->GetConfig();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->FindStr(kHostIdConfigPath), "test_host_id");
}

TEST_F(DaemonControllerDelegateWinTest,
       GetConfigReturnsUnprivilegedConfigWhenUnprivileged) {
  base::DictValue config;
  config.Set(kHostIdConfigPath, "unpriv_host_id");
  ASSERT_TRUE(base::CreateDirectory(config_dir_));
  ASSERT_TRUE(HostConfigToJsonFile(
      config, config_dir_.Append(kDefaultUnprivilegedConfigFileName)));

  delegate_->set_is_privileged_for_testing(false);
  std::optional<base::DictValue> result = delegate_->GetConfig();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->FindStr(kHostIdConfigPath), "unpriv_host_id");
}

TEST_F(DaemonControllerDelegateWinTest,
       GetConfigSucceedsWhenProgramDataIsJunction) {
  base::DictValue config;
  config.Set(kHostIdConfigPath, "junction_host_id");
  WriteUnprivilegedConfig(config);

  base::ScopedTempDir junction_parent;
  ASSERT_TRUE(junction_parent.CreateUniqueTempDir());
  const base::FilePath junction_program_data =
      junction_parent.GetPath().Append(L"ProgramDataJunction");
  ASSERT_TRUE(base::CreateDirectory(junction_program_data));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(junction_program_data,
                                               temp_dir_.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  program_data_override_.reset();
  program_data_override_.emplace(base::DIR_COMMON_APP_DATA,
                                 junction_program_data, /*is_absolute=*/true,
                                 /*create=*/false);
  delegate_ = std::make_unique<TestDaemonControllerDelegateWin>(
      junction_program_data.Append(L"Google").Append(L"Chrome Remote Desktop"));

  std::optional<base::DictValue> result = delegate_->GetConfig();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->FindStr(kHostIdConfigPath), "junction_host_id");
}

TEST_F(DaemonControllerDelegateWinTest,
       GetConfigSucceedsWhenProgramDataIsJunctionAndUnprivileged) {
  base::DictValue config;
  config.Set(kHostIdConfigPath, "junction_unpriv_host_id");
  ASSERT_TRUE(base::CreateDirectory(config_dir_));
  ASSERT_TRUE(HostConfigToJsonFile(
      config, config_dir_.Append(kDefaultUnprivilegedConfigFileName)));

  base::ScopedTempDir junction_parent;
  ASSERT_TRUE(junction_parent.CreateUniqueTempDir());
  const base::FilePath junction_program_data =
      junction_parent.GetPath().Append(L"ProgramDataJunction");
  ASSERT_TRUE(base::CreateDirectory(junction_program_data));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(junction_program_data,
                                               temp_dir_.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  program_data_override_.reset();
  program_data_override_.emplace(base::DIR_COMMON_APP_DATA,
                                 junction_program_data, /*is_absolute=*/true,
                                 /*create=*/false);
  delegate_ = std::make_unique<TestDaemonControllerDelegateWin>(
      junction_program_data.Append(L"Google").Append(L"Chrome Remote Desktop"));
  delegate_->set_is_privileged_for_testing(false);

  std::optional<base::DictValue> result = delegate_->GetConfig();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->FindStr(kHostIdConfigPath), "junction_unpriv_host_id");
}

TEST_F(DaemonControllerDelegateWinTest,
       GetConfigRejectsUserOwnedPlantedUnprivilegedConfigWhenPrivileged) {
  std::optional<base::win::Sid> user = GetUntrustedOwnerForTesting();
  if (!user.has_value()) {
    GTEST_SKIP() << "Requires an elevated, non-BA/SY TokenUser.";
  }

  ASSERT_NO_FATAL_FAILURE(CreateTrustedConfigDirs());
  base::DictValue spoofed;
  spoofed.Set(kHostIdConfigPath, "attacker_host_id");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      config_dir_.Append(kDefaultUnprivilegedConfigFileName),
      BuildUserOwnedSddl(*user, L""), HostConfigToJson(spoofed)));

  EXPECT_FALSE(delegate_->GetConfig().has_value());
  EXPECT_EQ(delegate_->transient_retry_count(), 0);
}

TEST_F(DaemonControllerDelegateWinTest,
       GetConfigRetriesAndSucceedsAfterTransientSharingViolation) {
  base::DictValue config;
  config.Set(kHostIdConfigPath, "transient_host_id");
  WriteUnprivilegedConfig(config);

  const base::FilePath unpriv_path =
      config_dir_.Append(kDefaultUnprivilegedConfigFileName);
  base::win::ScopedHandle writer_handle(
      ::CreateFileW(unpriv_path.value().c_str(), FILE_WRITE_DATA, kShareAll,
                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  ASSERT_TRUE(writer_handle.is_valid());

  delegate_->set_on_transient_retry_for_testing(
      base::BindLambdaForTesting([&]() { writer_handle.Close(); }));

  std::optional<base::DictValue> result = delegate_->GetConfig();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->FindStr(kHostIdConfigPath), "transient_host_id");
  EXPECT_EQ(delegate_->transient_retry_count(), 1);
}

TEST_F(DaemonControllerDelegateWinTest,
       GetConfigFailsAfterExhaustingTransientRetries) {
  base::DictValue config;
  config.Set(kHostIdConfigPath, "locked_host_id");
  WriteUnprivilegedConfig(config);

  const base::FilePath unpriv_path =
      config_dir_.Append(kDefaultUnprivilegedConfigFileName);
  base::win::ScopedHandle writer_handle(
      ::CreateFileW(unpriv_path.value().c_str(), FILE_WRITE_DATA, kShareAll,
                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  ASSERT_TRUE(writer_handle.is_valid());

  EXPECT_FALSE(delegate_->GetConfig().has_value());
  EXPECT_EQ(delegate_->transient_retry_count(), 4);
}

TEST_F(DaemonControllerDelegateWinTest,
       GetConfigRetriesAndSucceedsAfterTransientDirPinSharingViolation) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  base::DictValue config;
  config.Set(kHostIdConfigPath, "dir_pin_retry_host_id");
  WriteUnprivilegedConfig(config);

  // Hold a `DELETE` handle on `%ProgramData%\Google` so `VerifyAndPinConfigDir`
  // hits `ERROR_SHARING_VIOLATION` (`kTransientError`) on the first attempt.
  base::win::ScopedHandle delete_handle(::CreateFileW(
      vendor_dir_.value().c_str(), DELETE, kShareAll, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  ASSERT_TRUE(delete_handle.is_valid());

  delegate_->set_on_transient_retry_for_testing(
      base::BindLambdaForTesting([&]() { delete_handle.Close(); }));

  std::optional<base::DictValue> result = delegate_->GetConfig();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->FindStr(kHostIdConfigPath), "dir_pin_retry_host_id");
  EXPECT_EQ(delegate_->transient_retry_count(), 1);
}

TEST_F(DaemonControllerDelegateWinTest, CheckPermissionReturnsTrue) {
  bool callback_called = false;
  delegate_->CheckPermission(true, base::BindLambdaForTesting([&](bool result) {
                               EXPECT_TRUE(result);
                               callback_called = true;
                             }));
  EXPECT_TRUE(callback_called);
}

TEST_F(DaemonControllerDelegateWinTest, IsPrivilegedReturnsElevatedState) {
  EXPECT_EQ(delegate_->is_privileged(), base::IsCurrentProcessElevated());
}

TEST_F(DaemonControllerDelegateWinTest, UpdateConfigFailsWhenConfigDirMissing) {
  base::DictValue new_config;
  new_config.Set(kHostIdConfigPath, "new_host_id");

  EXPECT_EQ(RunUpdateConfig(std::move(new_config)),
            DaemonController::RESULT_FAILED);
  EXPECT_FALSE(base::DirectoryExists(config_dir_));
}

TEST_F(DaemonControllerDelegateWinTest,
       UpdateConfigFailsWhenHostJsonMissingInExistingConfigDir) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  ASSERT_NO_FATAL_FAILURE(CreateTrustedConfigDirs());

  base::DictValue new_config;
  new_config.Set(kHostIdConfigPath, "new_host_id");

  EXPECT_EQ(RunUpdateConfig(std::move(new_config)),
            DaemonController::RESULT_FAILED);
  EXPECT_TRUE(base::DirectoryExists(config_dir_));
  EXPECT_FALSE(base::PathExists(config_dir_.Append(kDefaultHostConfigFile)));
  EXPECT_FALSE(
      base::PathExists(config_dir_.Append(kDefaultUnprivilegedConfigFileName)));
}

TEST_F(DaemonControllerDelegateWinTest,
       UpdateConfigFailsIfConfigDirIsReparsePoint) {
  base::ScopedTempDir target_dir;
  ASSERT_TRUE(target_dir.CreateUniqueTempDir());
  const base::FilePath target_host_json =
      target_dir.GetPath().Append(kDefaultHostConfigFile);
  const std::string original_json =
      HostConfigToJson(MakeValidConfig("original_host"));
  ASSERT_TRUE(base::WriteFile(target_host_json, original_json));

  ASSERT_TRUE(base::CreateDirectory(vendor_dir_));
  ASSERT_TRUE(base::CreateDirectory(config_dir_));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(config_dir_,
                                               target_dir.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  base::DictValue new_config;
  new_config.Set(kHostIdConfigPath, "hijacked_host");

  EXPECT_EQ(RunUpdateConfig(std::move(new_config)),
            DaemonController::RESULT_FAILED);

  std::string current_json;
  ASSERT_TRUE(base::ReadFileToString(target_host_json, &current_json));
  EXPECT_EQ(current_json, original_json);
}

TEST_F(DaemonControllerDelegateWinTest, UpdateConfigSucceedsAndUpdatesFiles) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  ASSERT_NO_FATAL_FAILURE(CreateTrustedConfigDirs());
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      config_dir_.Append(kDefaultHostConfigFile), kAdminOnlyProtectedSddl,
      HostConfigToJson(MakeValidConfig("old_host_id"))));

  base::DictValue new_config;
  new_config.Set(kHostIdConfigPath, "new_host_id");

  EXPECT_EQ(RunUpdateConfig(std::move(new_config)),
            DaemonController::RESULT_OK);

  // Verify the written files have BA owner, protected DACLs, and expected
  // non-admin access bounds (`host.json` admin-only; `host_unprivileged.json`
  // read-only for Authenticated Users).
  const base::FilePath host_json = config_dir_.Append(kDefaultHostConfigFile);
  const base::FilePath unpriv_json =
      config_dir_.Append(kDefaultUnprivilegedConfigFileName);
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(
      host_json, /*allowed_non_admin_mask=*/0));
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(
      unpriv_json, FILE_GENERIC_READ | SYNCHRONIZE));
  ASSERT_NO_FATAL_FAILURE(ExpectDaclGrantsAccess(
      unpriv_json, base::win::WellKnownSid::kAuthenticatedUser,
      FILE_GENERIC_READ));

  // Verify the unprivileged config is updated.
  std::optional<base::DictValue> unprivileged_result = delegate_->GetConfig();
  ASSERT_TRUE(unprivileged_result.has_value());
  EXPECT_EQ(unprivileged_result->FindStr(kHostIdConfigPath), "new_host_id");
}

TEST_F(DaemonControllerDelegateWinTest,
       UpdateConfigRejectsUserOwnedPlantedHostJson) {
  std::optional<base::win::Sid> user = GetUntrustedOwnerForTesting();
  if (!user.has_value()) {
    GTEST_SKIP() << "Requires an elevated, non-BA/SY TokenUser.";
  }

  ASSERT_NO_FATAL_FAILURE(CreateTrustedConfigDirs());
  const base::FilePath host_json = config_dir_.Append(kDefaultHostConfigFile);
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, BuildUserOwnedSddl(*user, L""),
                         HostConfigToJson(MakeValidConfig("attacker_host"))));

  base::DictValue new_config;
  new_config.Set(kHostIdConfigPath, "updated_host");

  EXPECT_EQ(RunUpdateConfig(std::move(new_config)),
            DaemonController::RESULT_FAILED);
  EXPECT_FALSE(base::PathExists(host_json));
}

TEST_F(DaemonControllerDelegateWinTest,
       UpdateConfigRetriesAndSucceedsAfterTransientHostJsonSharingViolation) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  EXPECT_EQ(RunSetConfigAndStart(MakeValidConfig("old_host_id")),
            DaemonController::RESULT_OK);

  const base::FilePath host_json = config_dir_.Append(kDefaultHostConfigFile);
  base::win::ScopedHandle writer_handle(
      ::CreateFileW(host_json.value().c_str(), FILE_WRITE_DATA, kShareAll,
                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  ASSERT_TRUE(writer_handle.is_valid());

  delegate_->set_on_transient_retry_for_testing(
      base::BindLambdaForTesting([&]() { writer_handle.Close(); }));

  base::DictValue new_config;
  new_config.Set(kHostIdConfigPath, "retried_host_id");
  EXPECT_EQ(RunUpdateConfig(std::move(new_config)),
            DaemonController::RESULT_OK);
  EXPECT_EQ(delegate_->transient_retry_count(), 1);

  std::optional<base::DictValue> unprivileged_result = delegate_->GetConfig();
  ASSERT_TRUE(unprivileged_result.has_value());
  EXPECT_EQ(unprivileged_result->FindStr(kHostIdConfigPath), "retried_host_id");
}

TEST_F(DaemonControllerDelegateWinTest,
       UpdateConfigReloadsLiveConfigFileWatcherAcrossUnrecordedDirSwap) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  ASSERT_NO_FATAL_FAILURE(CreateTrustedConfigDirs());
  const base::FilePath host_json = config_dir_.Append(kDefaultHostConfigFile);
  ASSERT_NO_FATAL_FAILURE(
      CreateFileWithSddl(host_json, kAdminOnlyProtectedSddl,
                         HostConfigToJson(MakeValidConfig("initial_host_id"))));

  BY_HANDLE_FILE_INFORMATION old_dir_info = {};
  ASSERT_NO_FATAL_FAILURE(GetDirectoryFileInfo(config_dir_, &old_dir_info));

  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::SingleThreadTaskEnvironment::MainThreadType::UI);
  base::RunLoop run_loop;
  MockConfigFileWatcherDelegate watcher_delegate;
  std::unique_ptr<ConfigFileWatcher> watcher =
      CreateConfigWatcher(task_environment, run_loop, host_json);

  base::OneShotTimer timeout_timer;
  timeout_timer.Start(
      FROM_HERE, base::Seconds(10), base::BindLambdaForTesting([&]() {
        ADD_FAILURE() << "Timed out waiting for ConfigFileWatcher reload "
                         "after unrecorded directory swap.";
        watcher.reset();
      }));
  ON_CALL(watcher_delegate, OnConfigWatcherError()).WillByDefault([&]() {
    timeout_timer.Stop();
    watcher.reset();
  });
  EXPECT_CALL(watcher_delegate, OnConfigWatcherError()).Times(0);
  EXPECT_CALL(watcher_delegate,
              OnConfigUpdated(testing::HasSubstr("initial_host_id")))
      .Times(testing::AtLeast(1))
      .WillOnce([&]() {
        base::DictValue updated_config;
        updated_config.Set(kHostIdConfigPath, "updated_host_id");
        EXPECT_EQ(RunUpdateConfig(std::move(updated_config)),
                  DaemonController::RESULT_OK);

        BY_HANDLE_FILE_INFORMATION live_dir_info = {};
        ASSERT_NO_FATAL_FAILURE(
            GetDirectoryFileInfo(config_dir_, &live_dir_info));
        EXPECT_FALSE(SameFileObject(old_dir_info, live_dir_info));
      })
      .WillRepeatedly(testing::Return());
  EXPECT_CALL(watcher_delegate,
              OnConfigUpdated(testing::HasSubstr("updated_host_id")))
      .Times(1)
      .WillOnce([&]() {
        timeout_timer.Stop();
        watcher.reset();
      });

  watcher->Watch(&watcher_delegate);
  run_loop.Run();
}

TEST_F(DaemonControllerDelegateWinTest,
       UpdateConfigPreservesRecordedConfigDirAndReloadsLiveConfigFileWatcher) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  EXPECT_EQ(RunSetConfigAndStart(MakeValidConfig("initial_host_id")),
            DaemonController::RESULT_OK);
  const base::FilePath host_json = config_dir_.Append(kDefaultHostConfigFile);

  BY_HANDLE_FILE_INFORMATION old_dir_info = {};
  ASSERT_NO_FATAL_FAILURE(GetDirectoryFileInfo(config_dir_, &old_dir_info));

  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::SingleThreadTaskEnvironment::MainThreadType::UI);
  base::RunLoop run_loop;
  MockConfigFileWatcherDelegate watcher_delegate;
  std::unique_ptr<ConfigFileWatcher> watcher =
      CreateConfigWatcher(task_environment, run_loop, host_json);

  base::OneShotTimer timeout_timer;
  timeout_timer.Start(
      FROM_HERE, base::Seconds(10), base::BindLambdaForTesting([&]() {
        ADD_FAILURE() << "Timed out waiting for ConfigFileWatcher reload "
                         "after recorded directory update.";
        watcher.reset();
      }));
  ON_CALL(watcher_delegate, OnConfigWatcherError()).WillByDefault([&]() {
    timeout_timer.Stop();
    watcher.reset();
  });
  EXPECT_CALL(watcher_delegate, OnConfigWatcherError()).Times(0);
  EXPECT_CALL(watcher_delegate,
              OnConfigUpdated(testing::HasSubstr("initial_host_id")))
      .Times(testing::AtLeast(1))
      .WillOnce([&]() {
        base::DictValue updated_config;
        updated_config.Set(kHostIdConfigPath, "updated_host_id");
        EXPECT_EQ(RunUpdateConfig(std::move(updated_config)),
                  DaemonController::RESULT_OK);

        BY_HANDLE_FILE_INFORMATION live_dir_info = {};
        ASSERT_NO_FATAL_FAILURE(
            GetDirectoryFileInfo(config_dir_, &live_dir_info));
        EXPECT_TRUE(SameFileObject(old_dir_info, live_dir_info));
      })
      .WillRepeatedly(testing::Return());
  EXPECT_CALL(watcher_delegate,
              OnConfigUpdated(testing::HasSubstr("updated_host_id")))
      .Times(1)
      .WillOnce([&]() {
        timeout_timer.Stop();
        watcher.reset();
      });

  watcher->Watch(&watcher_delegate);
  run_loop.Run();
}

TEST_F(DaemonControllerDelegateWinTest,
       SetConfigFailsIfConfigDirIsReparsePoint) {
  base::ScopedTempDir target_dir;
  ASSERT_TRUE(target_dir.CreateUniqueTempDir());

  base::FilePath junction_path =
      temp_dir_.GetPath().AppendASCII("ConfigDirJunction");
  ASSERT_TRUE(base::CreateDirectory(junction_path));

  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(junction_path,
                                               target_dir.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  delegate_->set_config_dir_for_testing(junction_path);

  EXPECT_EQ(RunSetConfigAndStart(MakeValidConfig()),
            DaemonController::RESULT_FAILED);
  EXPECT_FALSE(delegate_->start_daemon_called());
  EXPECT_FALSE(
      base::PathExists(target_dir.GetPath().Append(kDefaultHostConfigFile)));
}

TEST_F(DaemonControllerDelegateWinTest,
       SetConfigFailsIfIntermediateParentIsReparsePoint) {
  base::ScopedTempDir target_dir;
  ASSERT_TRUE(target_dir.CreateUniqueTempDir());

  ASSERT_TRUE(base::CreateDirectory(vendor_dir_));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(vendor_dir_,
                                               target_dir.GetPath());
  ASSERT_TRUE(reparse_point.has_value());

  EXPECT_EQ(RunSetConfigAndStart(MakeValidConfig()),
            DaemonController::RESULT_FAILED);
  EXPECT_FALSE(delegate_->start_daemon_called());
  EXPECT_FALSE(
      base::PathExists(target_dir.GetPath().Append(L"Chrome Remote Desktop")));
}

TEST_F(DaemonControllerDelegateWinTest,
       SetConfigReplacesPreCreatedConfigDirInvalidatingRetainedWriteDacHandle) {
  std::optional<base::win::Sid> user = GetUntrustedOwnerForTesting();
  if (!user.has_value()) {
    GTEST_SKIP() << "Requires an elevated, non-BA/SY TokenUser.";
  }

  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor_dir_, kHostConfigIntermediateDirSddl));
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir_, BuildUserOwnedSddl(*user, L"OICI")));

  // Hold a pre-provisioning `READ_CONTROL | WRITE_DAC` handle on the
  // pre-created config directory (Variant 1 of crbug.com/585327198).
  base::win::ScopedHandle retained_handle(::CreateFileW(
      config_dir_.value().c_str(), READ_CONTROL | WRITE_DAC, kShareAll, nullptr,
      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  ASSERT_TRUE(retained_handle.is_valid());
  BY_HANDLE_FILE_INFORMATION old_info = {};
  ASSERT_TRUE(::GetFileInformationByHandle(retained_handle.Get(), &old_info));

  EXPECT_EQ(RunSetConfigAndStart(MakeValidConfig("fresh_host")),
            DaemonController::RESULT_OK);
  EXPECT_TRUE(delegate_->start_daemon_called());

  // `SetConfigAndStart()` must have replaced `config_dir_` with a new
  // BA-owned, protected directory and written both config files with protected
  // DACLs.
  const base::FilePath host_json = config_dir_.Append(kDefaultHostConfigFile);
  const base::FilePath unpriv_json =
      config_dir_.Append(kDefaultUnprivilegedConfigFileName);
  ASSERT_TRUE(base::PathExists(host_json));
  ASSERT_TRUE(base::PathExists(unpriv_json));
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(
      config_dir_, FILE_TRAVERSE | SYNCHRONIZE));
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(
      host_json, /*allowed_non_admin_mask=*/0));
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(
      unpriv_json, FILE_GENERIC_READ | SYNCHRONIZE));
  ASSERT_NO_FATAL_FAILURE(ExpectDaclGrantsAccess(
      unpriv_json, base::win::WellKnownSid::kAuthenticatedUser,
      FILE_GENERIC_READ));

  // Verify the directory object was replaced so `retained_handle` points to the
  // unlinked old object rather than the live `config_dir_`.
  base::win::ScopedHandle live_handle(::CreateFileW(
      config_dir_.value().c_str(), FILE_READ_ATTRIBUTES | READ_CONTROL,
      kShareAll, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  ASSERT_TRUE(live_handle.is_valid());
  BY_HANDLE_FILE_INFORMATION live_info = {};
  ASSERT_TRUE(::GetFileInformationByHandle(live_handle.Get(), &live_info));
  EXPECT_FALSE(SameFileObject(old_info, live_info));

  // Rewriting the DACL through `retained_handle` must affect at most the
  // orphaned old directory (or fail as delete-pending/access-denied) and must
  // not weaken `config_dir_`.
  base::win::SecurityDescriptor attacker_sd =
      SdFromSddl(BuildUserOwnedSddl(*user, L"OICI"));
  SECURITY_DESCRIPTOR attacker_abs = attacker_sd.ToAbsolute();
  if (!::SetKernelObjectSecurity(retained_handle.Get(),
                                 DACL_SECURITY_INFORMATION, &attacker_abs)) {
    const DWORD err = ::GetLastError();
    EXPECT_TRUE(err == ERROR_DELETE_PENDING || err == ERROR_ACCESS_DENIED)
        << "Unexpected SetKernelObjectSecurity error: " << err;
  }

  base::expected<std::string, ReadConfigFileError> read_back =
      ReadVerifiedConfigFile(host_json, 1024 * 1024,
                             /*require_trusted_security=*/true,
                             temp_dir_.GetPath());
  ASSERT_TRUE(read_back.has_value());
  EXPECT_NE(read_back->find("fresh_host"), std::string::npos);
}

TEST_F(DaemonControllerDelegateWinTest,
       SetConfigHardensAndReplacesUserOwnedEmptyParentDir) {
  std::optional<base::win::Sid> user = GetUntrustedOwnerForTesting();
  if (!user.has_value()) {
    GTEST_SKIP() << "Requires an elevated, non-BA/SY TokenUser.";
  }

  // Pre-create an empty user-owned `%ProgramData%\Google` parent directory and
  // retain a `WRITE_DAC` handle (Variant 2 of crbug.com/585327198).
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor_dir_, BuildUserOwnedSddl(*user, L"OICI")));
  base::win::ScopedHandle retained_parent(::CreateFileW(
      vendor_dir_.value().c_str(), READ_CONTROL | WRITE_DAC, kShareAll, nullptr,
      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  ASSERT_TRUE(retained_parent.is_valid());
  BY_HANDLE_FILE_INFORMATION old_parent_info = {};
  ASSERT_TRUE(
      ::GetFileInformationByHandle(retained_parent.Get(), &old_parent_info));

  EXPECT_EQ(RunSetConfigAndStart(MakeValidConfig("parent_hardened_host")),
            DaemonController::RESULT_OK);
  EXPECT_TRUE(delegate_->start_daemon_called());

  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(
      vendor_dir_, FILE_GENERIC_READ | FILE_GENERIC_EXECUTE | SYNCHRONIZE));
  ASSERT_NO_FATAL_FAILURE(ExpectAdminOwnedAndProtectedDacl(
      config_dir_, FILE_TRAVERSE | SYNCHRONIZE));
  ASSERT_TRUE(base::PathExists(config_dir_.Append(kDefaultHostConfigFile)));

  base::win::ScopedHandle live_parent(::CreateFileW(
      vendor_dir_.value().c_str(), FILE_READ_ATTRIBUTES | READ_CONTROL,
      kShareAll, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
  ASSERT_TRUE(live_parent.is_valid());
  BY_HANDLE_FILE_INFORMATION live_parent_info = {};
  ASSERT_TRUE(
      ::GetFileInformationByHandle(live_parent.Get(), &live_parent_info));
  EXPECT_FALSE(SameFileObject(old_parent_info, live_parent_info));
}

}  // namespace remoting
