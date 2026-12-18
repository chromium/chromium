// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/config_file_watcher.h"

#include <memory>
#include <optional>
#include <string>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "remoting/base/auto_thread.h"
#include "remoting/base/auto_thread_task_runner.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <utility>

#include "base/base_paths_win.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/process/process_info.h"
#include "base/test/bind.h"
#include "base/test/file_path_reparse_point_win.h"
#include "base/test/scoped_path_override.h"
#include "base/time/time.h"
#include "base/win/scoped_handle.h"
#include "base/win/sid.h"
#include "remoting/host/win/file_security_test_helpers.h"
#include "remoting/host/win/security_descriptor.h"
#endif  // BUILDFLAG(IS_WIN)

using testing::_;
using testing::AnyNumber;
using testing::Return;

namespace remoting {

namespace {

class ConfigFileWatcherDelegate : public ConfigFileWatcher::Delegate {
 public:
  ConfigFileWatcherDelegate() = default;

  ConfigFileWatcherDelegate(const ConfigFileWatcherDelegate&) = delete;
  ConfigFileWatcherDelegate& operator=(const ConfigFileWatcherDelegate&) =
      delete;

  ~ConfigFileWatcherDelegate() override = default;

  MOCK_METHOD(void, OnConfigUpdated, (const std::string&), (override));
  MOCK_METHOD(void, OnConfigWatcherError, (), (override));
};

}  // namespace

class ConfigFileWatcherTest : public testing::Test {
 public:
  ConfigFileWatcherTest();
  ~ConfigFileWatcherTest() override;

  // testing::Test overrides
  void SetUp() override;
  void TearDown() override;

  // Stops the config file watcher.
  void StopWatcher();

 protected:
  void CreateWatcher(const base::FilePath& config_path);

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::SingleThreadTaskEnvironment::MainThreadType::UI};
  base::RunLoop run_loop_;

  ConfigFileWatcherDelegate delegate_;

  // Path to the configuration file used.
  base::FilePath config_file_;

  // The configuration file watcher that is being tested.
  std::unique_ptr<ConfigFileWatcher> watcher_;
};

ConfigFileWatcherTest::ConfigFileWatcherTest() = default;

ConfigFileWatcherTest::~ConfigFileWatcherTest() = default;

void ConfigFileWatcherTest::StopWatcher() {
  watcher_.reset();
}

void ConfigFileWatcherTest::CreateWatcher(const base::FilePath& config_path) {
  // Arrange to run |message_loop_| until no components depend on it.
  auto task_runner = base::MakeRefCounted<AutoThreadTaskRunner>(
      task_environment_.GetMainThreadTaskRunner(), run_loop_.QuitClosure());

  scoped_refptr<AutoThreadTaskRunner> io_task_runner =
      AutoThread::CreateWithType("IPC thread", task_runner,
                                 base::MessagePumpType::IO);

  // Create an instance of the config watcher.
  watcher_ = std::make_unique<ConfigFileWatcher>(task_runner, io_task_runner,
                                                 config_path);
}

void ConfigFileWatcherTest::SetUp() {
  EXPECT_TRUE(base::CreateTemporaryFile(&config_file_));
  CreateWatcher(config_file_);
}

void ConfigFileWatcherTest::TearDown() {
  // Delete the test file.
  if (!config_file_.empty()) {
    base::DeleteFile(config_file_);
  }
}

// Verifies that the initial notification is delivered.
TEST_F(ConfigFileWatcherTest, Basic) {
  std::string data("test");
  EXPECT_TRUE(base::WriteFile(config_file_, data));

  EXPECT_CALL(delegate_, OnConfigUpdated(_))
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));
  EXPECT_CALL(delegate_, OnConfigWatcherError()).Times(0);

  watcher_->Watch(&delegate_);
  run_loop_.Run();
}

MATCHER_P(EqualsString, s, "") {
  return arg == s;
}

// Verifies that an update notification is sent when the file is changed.
TEST_F(ConfigFileWatcherTest, Update) {
  // Write an initial configuration before starting the watcher so the test can
  // wait for the watcher to finish registering FilePathWatcher and completing
  // its initial read on the IO thread before modifying the file. Writing
  // immediately after Watch() races with that initial read, which causes a
  // sharing violation in base::WriteFile() on Windows.
  ASSERT_TRUE(base::WriteFile(config_file_, "initial"));

  EXPECT_CALL(delegate_, OnConfigWatcherError()).Times(0);
  {
    testing::InSequence s;
    EXPECT_CALL(delegate_, OnConfigUpdated(EqualsString("initial")))
        .WillOnce([this]() {
          // Modify the watched file now that the watcher is active and idle.
          EXPECT_TRUE(base::WriteFile(config_file_, "test"));
        });
    EXPECT_CALL(delegate_, OnConfigUpdated(EqualsString("test")))
        .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));
  }

  watcher_->Watch(&delegate_);
  run_loop_.Run();
}

TEST(ResolveRestrictedHostConfigPathTest, OmittedSwitchReturnsRequiredPath) {
  const base::FilePath required_path(FILE_PATH_LITERAL(
      "/Library/PrivilegedHelperTools/org.chromium.chromoting.json"));
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);

  EXPECT_EQ(ResolveRestrictedHostConfigPath(cmd_line, required_path),
            required_path);
}

TEST(ResolveRestrictedHostConfigPathTest, ExactMatchReturnsRequiredPath) {
  const base::FilePath required_path(FILE_PATH_LITERAL(
      "/Library/PrivilegedHelperTools/org.chromium.chromoting.json"));
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line.AppendSwitchPath(kHostConfigSwitchName, required_path);

  EXPECT_EQ(ResolveRestrictedHostConfigPath(cmd_line, required_path),
            required_path);
}

TEST(ResolveRestrictedHostConfigPathTest, RejectsAlternatePath) {
  const base::FilePath required_path(FILE_PATH_LITERAL(
      "/Library/PrivilegedHelperTools/org.chromium.chromoting.json"));
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line.AppendSwitchPath(
      kHostConfigSwitchName,
      base::FilePath(FILE_PATH_LITERAL("/tmp/host.json")));

  EXPECT_EQ(ResolveRestrictedHostConfigPath(cmd_line, required_path),
            std::nullopt);
}

TEST(ResolveRestrictedHostConfigPathTest, RejectsParentTraversal) {
  const base::FilePath required_path(FILE_PATH_LITERAL(
      "/Library/PrivilegedHelperTools/org.chromium.chromoting.json"));
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line.AppendSwitchPath(
      kHostConfigSwitchName,
      base::FilePath(FILE_PATH_LITERAL(
          "/Library/PrivilegedHelperTools/../tmp/host.json")));

  EXPECT_EQ(ResolveRestrictedHostConfigPath(cmd_line, required_path),
            std::nullopt);
}

TEST(ResolveRestrictedHostConfigPathTest,
     RejectsSelfNormalizingParentTraversal) {
  const base::FilePath required_path(FILE_PATH_LITERAL(
      "/Library/PrivilegedHelperTools/org.chromium.chromoting.json"));
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line.AppendSwitchPath(
      kHostConfigSwitchName,
      base::FilePath(FILE_PATH_LITERAL(
          "/Library/PrivilegedHelperTools/../PrivilegedHelperTools/"
          "org.chromium.chromoting.json")));

  EXPECT_EQ(ResolveRestrictedHostConfigPath(cmd_line, required_path),
            std::nullopt);
}

TEST(ResolveRestrictedHostConfigPathTest, RejectsStdinConfigPath) {
  const base::FilePath required_path(FILE_PATH_LITERAL(
      "/Library/PrivilegedHelperTools/org.chromium.chromoting.json"));
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line.AppendSwitchPath(kHostConfigSwitchName,
                            base::FilePath(FILE_PATH_LITERAL("-")));

  EXPECT_EQ(ResolveRestrictedHostConfigPath(cmd_line, required_path),
            std::nullopt);
}

TEST(ResolveRestrictedHostConfigPathTest, RejectsEmptySwitchValue) {
  const base::FilePath required_path(FILE_PATH_LITERAL(
      "/Library/PrivilegedHelperTools/org.chromium.chromoting.json"));
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line.AppendSwitch(kHostConfigSwitchName);

  EXPECT_EQ(ResolveRestrictedHostConfigPath(cmd_line, required_path),
            std::nullopt);
}

TEST(ResolveRestrictedHostConfigPathTest, RejectsNonCanonicalSlashes) {
  const base::FilePath required_path(FILE_PATH_LITERAL(
      "/Library/PrivilegedHelperTools/org.chromium.chromoting.json"));
  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line.AppendSwitchPath(
      kHostConfigSwitchName,
      base::FilePath(FILE_PATH_LITERAL(
          "//Library/PrivilegedHelperTools/org.chromium.chromoting.json")));

  EXPECT_EQ(ResolveRestrictedHostConfigPath(cmd_line, required_path),
            std::nullopt);
}

#if BUILDFLAG(IS_WIN)
class ConfigFileWatcherWinSecurityTest : public ConfigFileWatcherTest {
 public:
  void SetUp() override {
    ASSERT_TRUE(program_data_dir_.CreateUniqueTempDir());
    program_data_override_.emplace(base::DIR_COMMON_APP_DATA,
                                   program_data_dir_.GetPath(),
                                   /*is_absolute=*/true, /*create=*/false);
  }

 protected:
  void StartWatching(const base::FilePath& config_path,
                     std::optional<base::TimeDelta> retry_delay = std::nullopt,
                     base::RepeatingClosure on_retry_scheduled = {}) {
    CreateWatcher(config_path);
    if (retry_delay.has_value()) {
      watcher_->SetRetryOptionsForTesting(*retry_delay,
                                          std::move(on_retry_scheduled));
    }
    watcher_->Watch(&delegate_);
  }

  base::ScopedTempDir program_data_dir_;
  std::optional<base::ScopedPathOverride> program_data_override_;
};

TEST_F(ConfigFileWatcherWinSecurityTest, AcceptsAdminOwnedConfigInProgramData) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  const base::FilePath vendor = program_data_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor, kHostConfigIntermediateDirSddl));
  const base::FilePath config_dir = vendor.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kHostConfigDirSddl));
  const base::FilePath config_file = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      config_file, kAdminOnlyProtectedSddl, "{\"host_owner\":\"admin\"}"));

  EXPECT_CALL(delegate_,
              OnConfigUpdated(EqualsString("{\"host_owner\":\"admin\"}")))
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));
  EXPECT_CALL(delegate_, OnConfigWatcherError()).Times(0);

  StartWatching(config_file);
  run_loop_.Run();
}

TEST_F(ConfigFileWatcherWinSecurityTest, RejectsUserOwnedConfigInProgramData) {
  std::optional<base::win::Sid> user = GetUntrustedOwnerForTesting();
  if (!user.has_value()) {
    GTEST_SKIP() << "Requires an elevated, non-BA/SY TokenUser.";
  }

  const base::FilePath vendor = program_data_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor, kHostConfigIntermediateDirSddl));
  const base::FilePath config_dir = vendor.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kHostConfigDirSddl));
  const base::FilePath config_file = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(config_file,
                                             BuildUserOwnedSddl(*user, L""),
                                             "{\"host_owner\":\"attacker\"}"));

  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  // A huge retry delay verifies that `kSecurityViolation` fails closed
  // immediately without scheduling retries.
  StartWatching(config_file, base::Hours(1));
  run_loop_.Run();
}

TEST_F(ConfigFileWatcherWinSecurityTest,
       RejectsConfigUnderUserOwnedParentInProgramData) {
  std::optional<base::win::Sid> user = GetUntrustedOwnerForTesting();
  if (!user.has_value()) {
    GTEST_SKIP() << "Requires an elevated, non-BA/SY TokenUser.";
  }

  const base::FilePath vendor = program_data_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor, BuildUserOwnedSddl(*user, L"OICI")));
  const base::FilePath config_dir = vendor.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kHostConfigDirSddl));
  const base::FilePath config_file = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      config_file, kAdminOnlyProtectedSddl, "{\"host_owner\":\"admin\"}"));

  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  StartWatching(config_file, base::Hours(1));
  run_loop_.Run();
}

TEST_F(ConfigFileWatcherWinSecurityTest,
       RetriesOnTransientErrorAndRecoversWhenLockReleased) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  const base::FilePath vendor = program_data_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor, kHostConfigIntermediateDirSddl));
  const base::FilePath config_dir = vendor.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kHostConfigDirSddl));
  const base::FilePath config_file = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      config_file, kAdminOnlyProtectedSddl, "{\"host_owner\":\"recovered\"}"));

  // Hold an exclusive handle so the initial read fails with `kTransientError`,
  // then release the handle directly on the IO thread when the first retry is
  // scheduled so there is no cross-thread race with the retry timer.
  base::win::ScopedHandle exclusive(
      ::CreateFileW(config_file.value().c_str(), GENERIC_READ, 0, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  ASSERT_TRUE(exclusive.is_valid());

  EXPECT_CALL(delegate_,
              OnConfigUpdated(EqualsString("{\"host_owner\":\"recovered\"}")))
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));
  EXPECT_CALL(delegate_, OnConfigWatcherError()).Times(0);

  StartWatching(
      config_file, base::Milliseconds(50),
      base::BindLambdaForTesting([&exclusive] { exclusive.Close(); }));
  run_loop_.Run();
}

TEST_F(ConfigFileWatcherWinSecurityTest,
       ReportsErrorAfterExhaustingTransientRetries) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  const base::FilePath vendor = program_data_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor, kHostConfigIntermediateDirSddl));
  const base::FilePath config_dir = vendor.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kHostConfigDirSddl));
  const base::FilePath config_file = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      config_file, kAdminOnlyProtectedSddl, "{\"host_owner\":\"locked\"}"));

  base::win::ScopedHandle exclusive(
      ::CreateFileW(config_file.value().c_str(), GENERIC_READ, 0, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  ASSERT_TRUE(exclusive.is_valid());

  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  int retry_count = 0;
  StartWatching(config_file, base::Milliseconds(10),
                base::BindLambdaForTesting([&retry_count] { ++retry_count; }));
  run_loop_.Run();
  EXPECT_EQ(retry_count, 3);
  exclusive.Close();
}

TEST_F(ConfigFileWatcherWinSecurityTest,
       RetriesWatchSetupOnTransientDirPinErrorAndRecovers) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  const base::FilePath vendor = program_data_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor, kHostConfigIntermediateDirSddl));
  const base::FilePath config_dir = vendor.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kHostConfigDirSddl));
  const base::FilePath config_file = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      config_file, kAdminOnlyProtectedSddl, "{\"host_owner\":\"recovered\"}"));

  // Hold a `DELETE` handle on `config_dir` so `VerifyAndPinConfigDir()` fails
  // with `kTransientError` during watch setup, then release it when the retry
  // is scheduled.
  base::win::ScopedHandle dir_delete_handle(::CreateFileW(
      config_dir.value().c_str(), DELETE,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
      nullptr));
  ASSERT_TRUE(dir_delete_handle.is_valid());

  EXPECT_CALL(delegate_,
              OnConfigUpdated(EqualsString("{\"host_owner\":\"recovered\"}")))
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));
  EXPECT_CALL(delegate_, OnConfigWatcherError()).Times(0);

  int retry_count = 0;
  StartWatching(config_file, base::Milliseconds(10),
                base::BindLambdaForTesting([&dir_delete_handle, &retry_count] {
                  ++retry_count;
                  dir_delete_handle.Close();
                }));
  run_loop_.Run();
  EXPECT_EQ(retry_count, 1);
}

TEST_F(ConfigFileWatcherWinSecurityTest,
       ReportsErrorAfterExhaustingWatchSetupRetries) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  const base::FilePath vendor = program_data_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor, kHostConfigIntermediateDirSddl));
  const base::FilePath config_dir = vendor.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kHostConfigDirSddl));
  const base::FilePath config_file = config_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      config_file, kAdminOnlyProtectedSddl, "{\"host_owner\":\"locked\"}"));

  base::win::ScopedHandle dir_delete_handle(::CreateFileW(
      config_dir.value().c_str(), DELETE,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
      nullptr));
  ASSERT_TRUE(dir_delete_handle.is_valid());

  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  int retry_count = 0;
  StartWatching(config_file, base::Milliseconds(10),
                base::BindLambdaForTesting([&retry_count] { ++retry_count; }));
  run_loop_.Run();
  EXPECT_EQ(retry_count, 3);
  dir_delete_handle.Close();
}

TEST_F(ConfigFileWatcherWinSecurityTest,
       RejectsJunctionConfigDirInProgramData) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  const base::FilePath target_dir =
      program_data_dir_.GetPath().Append(L"Target");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(target_dir, kHostConfigDirSddl));
  const base::FilePath target_file = target_dir.Append(L"host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      target_file, kAdminOnlyProtectedSddl, "{\"host_owner\":\"admin\"}"));

  const base::FilePath junction_dir =
      program_data_dir_.GetPath().Append(L"Chrome Remote Desktop");
  ASSERT_TRUE(base::CreateDirectory(junction_dir));
  std::optional<base::test::FilePathReparsePoint> rp =
      base::test::FilePathReparsePoint::Create(junction_dir, target_dir);
  ASSERT_TRUE(rp.has_value());

  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  StartWatching(junction_dir.Append(L"host.json"), base::Hours(1));
  run_loop_.Run();
}

TEST_F(ConfigFileWatcherWinSecurityTest, RejectsFileSymlinkInProgramData) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  const base::FilePath vendor = program_data_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor, kHostConfigIntermediateDirSddl));
  const base::FilePath config_dir = vendor.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kHostConfigDirSddl));
  const base::FilePath target_file = config_dir.Append(L"real_host.json");
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(
      target_file, kAdminOnlyProtectedSddl, "{\"host_owner\":\"admin\"}"));

  const base::FilePath file_symlink = config_dir.Append(L"host.json");
  ASSERT_TRUE(::CreateSymbolicLinkW(file_symlink.value().c_str(),
                                    target_file.value().c_str(), 0));

  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  StartWatching(file_symlink, base::Hours(1));
  run_loop_.Run();
}

TEST_F(ConfigFileWatcherWinSecurityTest, RejectsDevicePathBeforeWatch) {
  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  StartWatching(base::FilePath(L"\\\\.\\pipe\\remoting_invalid_config_pipe"),
                base::Hours(1));
  run_loop_.Run();
}

TEST_F(ConfigFileWatcherWinSecurityTest,
       RejectsAlternateDataStreamBeforeWatch) {
  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  StartWatching(program_data_dir_.GetPath().Append(L"host.json:stream"),
                base::Hours(1));
  run_loop_.Run();
}

TEST_F(ConfigFileWatcherWinSecurityTest, RejectsEmptyPathComponentBeforeWatch) {
  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  StartWatching(
      base::FilePath(program_data_dir_.GetPath().value() + L"\\\\host.json"),
      base::Hours(1));
  run_loop_.Run();
}

TEST_F(ConfigFileWatcherWinSecurityTest,
       RejectsTrailingDotFileNameBeforeWatch) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  const base::FilePath vendor = program_data_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor, kHostConfigIntermediateDirSddl));
  const base::FilePath config_dir = vendor.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kHostConfigDirSddl));
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(config_dir.Append(L"host.json"),
                                             kAdminOnlyProtectedSddl,
                                             "{\"host_owner\":\"admin\"}"));

  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  StartWatching(config_dir.Append(L"host.json."), base::Hours(1));
  run_loop_.Run();
}

TEST_F(ConfigFileWatcherWinSecurityTest,
       RejectsTrailingSpaceFileNameBeforeWatch) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  const base::FilePath vendor = program_data_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor, kHostConfigIntermediateDirSddl));
  const base::FilePath config_dir = vendor.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kHostConfigDirSddl));
  ASSERT_NO_FATAL_FAILURE(CreateFileWithSddl(config_dir.Append(L"host.json"),
                                             kAdminOnlyProtectedSddl,
                                             "{\"host_owner\":\"admin\"}"));

  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  StartWatching(config_dir.Append(L"host.json "), base::Hours(1));
  run_loop_.Run();
}

TEST_F(ConfigFileWatcherWinSecurityTest, RejectsDosDeviceNameBeforeWatch) {
  if (!base::IsCurrentProcessElevated()) {
    GTEST_SKIP() << "Requires an elevated token to set BA owner.";
  }

  const base::FilePath vendor = program_data_dir_.GetPath().Append(L"Google");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(vendor, kHostConfigIntermediateDirSddl));
  const base::FilePath config_dir = vendor.Append(L"Chrome Remote Desktop");
  ASSERT_NO_FATAL_FAILURE(
      CreateDirectoryWithSddl(config_dir, kHostConfigDirSddl));

  EXPECT_CALL(delegate_, OnConfigUpdated(_)).Times(0);
  EXPECT_CALL(delegate_, OnConfigWatcherError())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(this, &ConfigFileWatcherTest::StopWatcher));

  StartWatching(config_dir.Append(L"CON"), base::Hours(1));
  run_loop_.Run();
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace remoting
