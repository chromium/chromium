// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_mac.h"

#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/base_paths.h"
#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/immediate_crash.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/posix/eintr_wrapper.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/multiprocess_test.h"
#include "base/test/run_until.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "remoting/base/crash/crashpad_config_posix.h"
#include "remoting/base/crash/crashpad_database_manager.h"
#include "remoting/base/crash/crashpad_database_posix.h"
#include "remoting/base/crash/test/crashpad_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/multiprocess_func_list.h"
#include "third_party/crashpad/crashpad/client/crash_report_database.h"
#include "third_party/crashpad/crashpad/client/settings.h"

namespace remoting {
namespace {

constexpr char kTestDatabaseDirSwitch[] = "test-crashpad-db-dir";
constexpr char kTestSecondaryDatabaseDirSwitch[] =
    "test-crashpad-secondary-db-dir";
constexpr char kTestConfigPathSwitch[] = "test-crashpad-config-path";
constexpr char kTestExpectedUploadUrlSwitch[] =
    "test-crashpad-expected-upload-url";
constexpr int kInheritedShutdownPipeFd = 43;

constexpr char kLoopbackUploadUrl[] = "http://127.0.0.1:1/cr/report";

void AssertCrashpadHandlerAvailable() {
  base::FilePath exe_dir;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &exe_dir));
  ASSERT_TRUE(
      CrashpadMac::ResolveCrashpadHandlerPathForTesting(exe_dir).has_value());
}

void WriteCrashpadOverrideConfig(const base::FilePath& parent_dir,
                                 std::string_view upload_url,
                                 bool disable_rate_limit,
                                 base::FilePath& out_config_path) {
  const base::FilePath config_dir = parent_dir.Append("config");
  ASSERT_TRUE(base::CreateDirectory(config_dir));
  ASSERT_TRUE(base::SetPosixFilePermissions(config_dir, 0755));
  const base::FilePath config_path =
      config_dir.Append("org.chromium.chromoting.crashpad.json");
  base::DictValue config_dict;
  config_dict.Set(kCrashpadUploadUrlKey, upload_url);
  config_dict.Set(kCrashpadDisableRateLimitKey, disable_rate_limit);
  std::string config_json;
  ASSERT_TRUE(base::JSONWriter::Write(config_dict, &config_json));
  ASSERT_TRUE(base::WriteFile(config_path, config_json));
  ASSERT_TRUE(base::SetPosixFilePermissions(config_path, 0644));
  out_config_path = config_path;
}

void DeleteTempDirWithRetry(base::ScopedTempDir& temp_dir,
                            base::TimeDelta timeout) {
  base::RepeatingTimer poll_timer;
  poll_timer.Start(FROM_HERE, base::Milliseconds(25), base::DoNothing());
  base::test::ScopedRunLoopTimeout temp_dir_timeout(FROM_HERE, timeout);
  EXPECT_TRUE(base::test::RunUntil([&]() { return temp_dir.Delete(); }));
}

}  // namespace

TEST(CrashpadMacTest, SetConfigPathForTestingOverridesPathAndOwner) {
  static constexpr char kStagingUploadUrl[] =
      "https://clients2.google.com/cr/staging_report";

  EXPECT_EQ(CrashpadMac::GetConfigFilePath(),
            base::FilePath(kCrashpadMacConfigFilePath));

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath config_path;
  ASSERT_NO_FATAL_FAILURE(
      WriteCrashpadOverrideConfig(temp_dir.GetPath(), kStagingUploadUrl,
                                  /*disable_rate_limit=*/true, config_path));

  base::ScopedClosureRunner clear_override(
      base::BindOnce(&CrashpadMac::SetConfigPathForTesting, base::FilePath()));
  CrashpadMac::SetConfigPathForTesting(config_path);
  EXPECT_EQ(CrashpadMac::GetConfigFilePath(), config_path);

  const CrashpadMac::Config config = CrashpadMac::ReadConfig();
  EXPECT_EQ(config.upload_url, kStagingUploadUrl);
  EXPECT_TRUE(config.disable_rate_limit);

  CrashpadMac::SetConfigPathForTesting(base::FilePath());
  EXPECT_EQ(CrashpadMac::GetConfigFilePath(),
            base::FilePath(kCrashpadMacConfigFilePath));
}

TEST(CrashpadMacTest, BuildHandlerOptionsUsesDefaults) {
  const CrashpadMac::HandlerOptions options =
      CrashpadMac::BuildHandlerOptionsForTesting(CrashpadMac::Config{});
  EXPECT_EQ(options.upload_url, kDefaultCrashpadUploadUrl);
  EXPECT_THAT(
      options.arguments,
      testing::ElementsAre("--monitor-self-annotation=ptype=crashpad-handler"));
}

TEST(CrashpadMacTest, BuildHandlerOptionsAppliesUrlOverrideOnly) {
  CrashpadMac::Config config;
  config.upload_url = kLoopbackUploadUrl;
  const CrashpadMac::HandlerOptions options =
      CrashpadMac::BuildHandlerOptionsForTesting(config);
  EXPECT_EQ(options.upload_url, kLoopbackUploadUrl);
  EXPECT_THAT(
      options.arguments,
      testing::ElementsAre("--monitor-self-annotation=ptype=crashpad-handler"));
}

TEST(CrashpadMacTest, BuildHandlerOptionsAppliesDisableRateLimitOnly) {
  CrashpadMac::Config config;
  config.disable_rate_limit = true;
  const CrashpadMac::HandlerOptions options =
      CrashpadMac::BuildHandlerOptionsForTesting(config);
  EXPECT_EQ(options.upload_url, kDefaultCrashpadUploadUrl);
  EXPECT_THAT(
      options.arguments,
      testing::ElementsAre("--monitor-self-annotation=ptype=crashpad-handler",
                           "--no-rate-limit"));
}

class CrashpadMacSetupDirectoryTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    db_path_ = temp_dir_.GetPath().Append("crashpad");
  }

  base::ScopedTempDir temp_dir_;
  base::FilePath db_path_;
};

TEST_F(CrashpadMacSetupDirectoryTest,
       CreatesMissingDirectoryWithOwnerOnlyPermissions) {
  EXPECT_TRUE(CrashpadMac::SetupCrashpadDirectoryForTesting(db_path_));
  struct stat st = {};
  ASSERT_EQ(lstat(db_path_.value().c_str(), &st), 0);
  EXPECT_TRUE(S_ISDIR(st.st_mode));
  EXPECT_EQ(st.st_mode & 0777, 0700);
}

TEST_F(CrashpadMacSetupDirectoryTest,
       TightensReadOnlyGroupOtherExistingDirectoryToOwnerOnly) {
  ASSERT_TRUE(base::CreateDirectory(db_path_));
  ASSERT_TRUE(base::SetPosixFilePermissions(db_path_, 0755));

  EXPECT_TRUE(CrashpadMac::SetupCrashpadDirectoryForTesting(db_path_));
  struct stat st = {};
  ASSERT_EQ(lstat(db_path_.value().c_str(), &st), 0);
  EXPECT_TRUE(S_ISDIR(st.st_mode));
  EXPECT_EQ(st.st_mode & 0777, 0700);
}

TEST_F(CrashpadMacSetupDirectoryTest, RejectsGroupWritableExistingDirectory) {
  ASSERT_TRUE(base::CreateDirectory(db_path_));
  ASSERT_EQ(chmod(db_path_.value().c_str(), 0770), 0);

  EXPECT_FALSE(CrashpadMac::SetupCrashpadDirectoryForTesting(db_path_));
  struct stat st = {};
  ASSERT_EQ(lstat(db_path_.value().c_str(), &st), 0);
  EXPECT_EQ(st.st_mode & 0777, 0770);
}

TEST_F(CrashpadMacSetupDirectoryTest,
       CreatesMissingNestedDirectoryWithOwnerOnlyPermissions) {
  const base::FilePath nested_db_path =
      temp_dir_.GetPath().Append("Chrome Remote Desktop").Append("crashpad");
  EXPECT_TRUE(CrashpadMac::SetupCrashpadDirectoryForTesting(nested_db_path));
  struct stat st = {};
  ASSERT_EQ(lstat(nested_db_path.value().c_str(), &st), 0);
  EXPECT_TRUE(S_ISDIR(st.st_mode));
  EXPECT_EQ(st.st_mode & 0777, 0700);
}

TEST_F(CrashpadMacSetupDirectoryTest, RejectsWorldWritableExistingDirectory) {
  ASSERT_TRUE(base::CreateDirectory(db_path_));
  ASSERT_EQ(chmod(db_path_.value().c_str(), 0707), 0);

  EXPECT_FALSE(CrashpadMac::SetupCrashpadDirectoryForTesting(db_path_));
  struct stat st = {};
  ASSERT_EQ(lstat(db_path_.value().c_str(), &st), 0);
  EXPECT_EQ(st.st_mode & 0777, 0707);
}

struct SetupDirInvalidPathCase {
  const char* name;
  const char* path;
};

class CrashpadMacSetupDirectoryInvalidPathTest
    : public CrashpadMacSetupDirectoryTest,
      public testing::WithParamInterface<SetupDirInvalidPathCase> {};

TEST_P(CrashpadMacSetupDirectoryInvalidPathTest, RejectsInvalidPath) {
  EXPECT_FALSE(CrashpadMac::SetupCrashpadDirectoryForTesting(
      base::FilePath(GetParam().path)));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    CrashpadMacSetupDirectoryInvalidPathTest,
    testing::Values(SetupDirInvalidPathCase{.name = "Empty", .path = ""},
                    SetupDirInvalidPathCase{.name = "Root", .path = "/"},
                    SetupDirInvalidPathCase{.name = "RootTrailingSlashes",
                                            .path = "///"},
                    SetupDirInvalidPathCase{.name = "CurrentDir", .path = "."},
                    SetupDirInvalidPathCase{.name = "CurrentDirTrailingSlash",
                                            .path = "./"}),
    [](const testing::TestParamInfo<SetupDirInvalidPathCase>& info) {
      return info.param.name;
    });

TEST_F(CrashpadMacSetupDirectoryTest,
       RejectsParentTraversalWithoutCreatingDirectory) {
  const base::FilePath missing_dir = temp_dir_.GetPath().Append("missing");
  const base::FilePath traversal_path =
      missing_dir.Append("..").Append("crashpad");
  EXPECT_FALSE(CrashpadMac::SetupCrashpadDirectoryForTesting(traversal_path));
  EXPECT_FALSE(base::PathExists(missing_dir));
  EXPECT_FALSE(base::PathExists(db_path_));
}

TEST_F(CrashpadMacSetupDirectoryTest,
       RejectsRegularFileWithoutModifyingContents) {
  constexpr char kContents[] = "not a directory";
  ASSERT_TRUE(base::WriteFile(db_path_, kContents));

  EXPECT_FALSE(CrashpadMac::SetupCrashpadDirectoryForTesting(db_path_));
  std::string actual;
  ASSERT_TRUE(base::ReadFileToString(db_path_, &actual));
  EXPECT_EQ(actual, kContents);
}

TEST_F(CrashpadMacSetupDirectoryTest,
       FindDeepestExistingAncestorSkipsMissingIntermediates) {
  const base::FilePath nested = temp_dir_.GetPath()
                                    .Append("missing_a")
                                    .Append("missing_b")
                                    .Append("crashpad");
  EXPECT_EQ(CrashpadMac::FindDeepestExistingAncestorForTesting(nested),
            temp_dir_.GetPath());
}

TEST_F(CrashpadMacSetupDirectoryTest,
       FindDeepestExistingAncestorStopsAtDanglingSymlink) {
  const base::FilePath dangling = temp_dir_.GetPath().Append("dangling_link");
  ASSERT_TRUE(base::CreateSymbolicLink(
      temp_dir_.GetPath().Append("nonexistent_target"), dangling));
  EXPECT_EQ(CrashpadMac::FindDeepestExistingAncestorForTesting(
                dangling.Append("missing_sub").Append("crashpad")),
            dangling);
}

TEST_F(CrashpadMacSetupDirectoryTest,
       FindDeepestExistingAncestorHandlesNonDirectoryComponents) {
  const base::FilePath file_path = temp_dir_.GetPath().Append("regular_file");
  ASSERT_TRUE(base::WriteFile(file_path, "data"));

  // Traversing beneath a regular file fails lstat() with ENOTDIR.
  EXPECT_EQ(CrashpadMac::FindDeepestExistingAncestorForTesting(
                file_path.Append("missing_sub").Append("crashpad")),
            std::nullopt);
  // Direct child of a regular file returns the file itself so ancestor
  // validation rejects !S_ISDIR.
  EXPECT_EQ(CrashpadMac::FindDeepestExistingAncestorForTesting(
                file_path.Append("crashpad")),
            file_path);
}

TEST_F(CrashpadMacSetupDirectoryTest,
       AncestorCheckCreatesNestedDirUnderTrustedPrefix) {
  const base::FilePath prefix = temp_dir_.GetPath();
  ASSERT_EQ(chmod(prefix.value().c_str(), 0700), 0);
  const base::FilePath nested_db =
      prefix.Append("Chrome Remote Desktop").Append("crashpad");

  EXPECT_TRUE(CrashpadMac::SetupCrashpadDirectoryWithOptionsForTesting(
      nested_db, geteuid(), /*check_ancestors=*/true,
      [&prefix](const base::FilePath& path, uid_t target_uid) {
        return HasTrustedCrashpadDatabaseAncestorsForTesting(path, target_uid,
                                                             prefix);
      }));
  struct stat st = {};
  ASSERT_EQ(lstat(nested_db.value().c_str(), &st), 0);
  EXPECT_TRUE(S_ISDIR(st.st_mode));
  EXPECT_EQ(st.st_mode & 0777, 0700);
}

TEST_F(CrashpadMacSetupDirectoryTest,
       AncestorCheckRejectsDanglingSymlinkWithoutCreatingDir) {
  const base::FilePath prefix = temp_dir_.GetPath();
  ASSERT_EQ(chmod(prefix.value().c_str(), 0700), 0);
  const base::FilePath dangling_target = prefix.Append("nonexistent_target");
  const base::FilePath dangling = prefix.Append("dangling_link");
  ASSERT_TRUE(base::CreateSymbolicLink(dangling_target, dangling));

  EXPECT_FALSE(CrashpadMac::SetupCrashpadDirectoryWithOptionsForTesting(
      dangling.Append("missing_sub").Append("crashpad"), geteuid(),
      /*check_ancestors=*/true,
      [&prefix](const base::FilePath& path, uid_t target_uid) {
        return HasTrustedCrashpadDatabaseAncestorsForTesting(path, target_uid,
                                                             prefix);
      }));
  EXPECT_FALSE(base::PathExists(dangling_target));
}

TEST_F(CrashpadMacSetupDirectoryTest,
       AncestorCheckRejectsNonDirectoryComponents) {
  const base::FilePath prefix = temp_dir_.GetPath();
  ASSERT_EQ(chmod(prefix.value().c_str(), 0700), 0);
  const base::FilePath file_path = prefix.Append("regular_file");
  ASSERT_TRUE(base::WriteFile(file_path, "data"));
  auto check_under_prefix = [&prefix](const base::FilePath& path,
                                      uid_t target_uid) {
    return HasTrustedCrashpadDatabaseAncestorsForTesting(path, target_uid,
                                                         prefix);
  };

  EXPECT_FALSE(CrashpadMac::SetupCrashpadDirectoryWithOptionsForTesting(
      file_path.Append("missing_sub").Append("crashpad"), geteuid(),
      /*check_ancestors=*/true, check_under_prefix));
  EXPECT_FALSE(CrashpadMac::SetupCrashpadDirectoryWithOptionsForTesting(
      file_path.Append("crashpad"), geteuid(), /*check_ancestors=*/true,
      check_under_prefix));
}

TEST_F(CrashpadMacSetupDirectoryTest,
       AncestorCheckRejectsWorldWritableAncestorWithoutCreatingDir) {
  const base::FilePath prefix = temp_dir_.GetPath();
  ASSERT_EQ(chmod(prefix.value().c_str(), 0700), 0);
  const base::FilePath untrusted = prefix.Append("untrusted");
  ASSERT_TRUE(base::CreateDirectory(untrusted));
  ASSERT_EQ(chmod(untrusted.value().c_str(), 0777), 0);
  const base::FilePath missing_child = untrusted.Append("missing");

  EXPECT_FALSE(CrashpadMac::SetupCrashpadDirectoryWithOptionsForTesting(
      missing_child.Append("crashpad"), geteuid(), /*check_ancestors=*/true,
      [&prefix](const base::FilePath& path, uid_t target_uid) {
        return HasTrustedCrashpadDatabaseAncestorsForTesting(path, target_uid,
                                                             prefix);
      }));
  EXPECT_FALSE(base::PathExists(missing_child));
}

TEST_F(CrashpadMacSetupDirectoryTest,
       RejectsWrongOwnerWithoutModifyingPermissions) {
  ASSERT_TRUE(base::CreateDirectory(db_path_));
  ASSERT_TRUE(base::SetPosixFilePermissions(db_path_, 0755));

  EXPECT_FALSE(CrashpadMac::SetupCrashpadDirectoryWithOptionsForTesting(
      db_path_, geteuid() + 1, /*check_ancestors=*/false,
      [](const base::FilePath&, uid_t) { return true; }));
  struct stat st = {};
  ASSERT_EQ(lstat(db_path_.value().c_str(), &st), 0);
  EXPECT_EQ(st.st_mode & 0777, 0755);
}

struct SetupDirSymlinkCase {
  const char* name;
  base::FilePath (*transform)(const base::FilePath&);
};

class CrashpadMacSetupDirectorySymlinkTest
    : public CrashpadMacSetupDirectoryTest,
      public testing::WithParamInterface<SetupDirSymlinkCase> {};

TEST_P(CrashpadMacSetupDirectorySymlinkTest, RejectsSymlinkWithoutChmod) {
  const base::FilePath target_dir = temp_dir_.GetPath().Append("target_dir");
  ASSERT_TRUE(base::CreateDirectory(target_dir));
  ASSERT_TRUE(base::SetPosixFilePermissions(target_dir, 0755));
  ASSERT_TRUE(base::CreateSymbolicLink(target_dir, db_path_));

  EXPECT_FALSE(CrashpadMac::SetupCrashpadDirectoryForTesting(
      GetParam().transform(db_path_)));

  // Rejecting a symlink must leave the symlink target's mode untouched.
  struct stat target_st = {};
  ASSERT_EQ(lstat(target_dir.value().c_str(), &target_st), 0);
  EXPECT_EQ(target_st.st_mode & 0777, 0755);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    CrashpadMacSetupDirectorySymlinkTest,
    testing::Values(
        SetupDirSymlinkCase{
            .name = "Direct",
            .transform = [](const base::FilePath& p) { return p; },
        },
        SetupDirSymlinkCase{
            .name = "TrailingSeparator",
            .transform =
                [](const base::FilePath& p) {
                  return p.AsEndingWithSeparator();
                },
        },
        SetupDirSymlinkCase{
            .name = "TrailingDot",
            .transform = [](const base::FilePath& p) { return p.Append("."); },
        }),
    [](const testing::TestParamInfo<SetupDirSymlinkCase>& info) {
      return info.param.name;
    });

class CrashpadMacHandlerPathTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    host_exe_dir_ = temp_dir_.GetPath()
                        .Append("ChromeRemoteDesktopHost.app")
                        .Append("Contents")
                        .Append("MacOS");
    nested_exe_dir_ = host_exe_dir_.Append("NativeMessagingHost.app")
                          .Append("Contents")
                          .Append("MacOS");
    ASSERT_TRUE(base::CreateDirectory(nested_exe_dir_));
    host_handler_path_ = host_exe_dir_.Append("remoting_crashpad_handler");
    nested_handler_path_ = nested_exe_dir_.Append("remoting_crashpad_handler");
  }

  base::ScopedTempDir temp_dir_;
  base::FilePath host_exe_dir_;
  base::FilePath nested_exe_dir_;
  base::FilePath host_handler_path_;
  base::FilePath nested_handler_path_;
};

TEST_F(CrashpadMacHandlerPathTest, EmptyExeDirReturnsNullopt) {
  EXPECT_FALSE(
      CrashpadMac::ResolveCrashpadHandlerPathForTesting(base::FilePath())
          .has_value());
}

TEST_F(CrashpadMacHandlerPathTest, MissingHandlerInHostDirReturnsNullopt) {
  EXPECT_FALSE(CrashpadMac::ResolveCrashpadHandlerPathForTesting(host_exe_dir_)
                   .has_value());
}

TEST_F(CrashpadMacHandlerPathTest, MissingHandlerInNestedBundleReturnsNullopt) {
  EXPECT_FALSE(
      CrashpadMac::ResolveCrashpadHandlerPathForTesting(nested_exe_dir_)
          .has_value());
}

TEST_F(CrashpadMacHandlerPathTest, ResolvesSiblingHandlerInHostDir) {
  ASSERT_TRUE(base::WriteFile(host_handler_path_, ""));
  EXPECT_EQ(CrashpadMac::ResolveCrashpadHandlerPathForTesting(host_exe_dir_),
            host_handler_path_);
}

TEST_F(CrashpadMacHandlerPathTest, ResolvesHandlerFromNestedBundle) {
  ASSERT_TRUE(base::WriteFile(host_handler_path_, ""));
  EXPECT_EQ(CrashpadMac::ResolveCrashpadHandlerPathForTesting(nested_exe_dir_),
            host_handler_path_);
}

TEST_F(CrashpadMacHandlerPathTest, PrefersSiblingHandlerOverParentBundle) {
  ASSERT_TRUE(base::WriteFile(host_handler_path_, ""));
  ASSERT_TRUE(base::WriteFile(nested_handler_path_, ""));
  EXPECT_EQ(CrashpadMac::ResolveCrashpadHandlerPathForTesting(nested_exe_dir_),
            nested_handler_path_);
}

TEST_F(CrashpadMacHandlerPathTest, DoesNotProbeAboveTopLevelAppBundle) {
  ASSERT_TRUE(base::WriteFile(
      temp_dir_.GetPath().Append("remoting_crashpad_handler"), ""));
  EXPECT_FALSE(CrashpadMac::ResolveCrashpadHandlerPathForTesting(host_exe_dir_)
                   .has_value());
}

TEST_F(CrashpadMacHandlerPathTest, DoesNotProbeNonAppParentBundle) {
  const base::FilePath non_app_parent_exe_dir = temp_dir_.GetPath()
                                                    .Append("NotABundle")
                                                    .Append("Contents")
                                                    .Append("MacOS");
  const base::FilePath child_bundle_exe_dir =
      non_app_parent_exe_dir.Append("NativeMessagingHost.app")
          .Append("Contents")
          .Append("MacOS");
  ASSERT_TRUE(base::CreateDirectory(child_bundle_exe_dir));
  ASSERT_TRUE(base::WriteFile(
      non_app_parent_exe_dir.Append("remoting_crashpad_handler"), ""));

  EXPECT_FALSE(
      CrashpadMac::ResolveCrashpadHandlerPathForTesting(child_bundle_exe_dir)
          .has_value());
}

TEST_F(CrashpadMacHandlerPathTest, RejectsDirectoryNamedLikeHandler) {
  ASSERT_TRUE(base::CreateDirectory(host_handler_path_));
  EXPECT_FALSE(CrashpadMac::ResolveCrashpadHandlerPathForTesting(host_exe_dir_)
                   .has_value());
  EXPECT_FALSE(
      CrashpadMac::ResolveCrashpadHandlerPathForTesting(nested_exe_dir_)
          .has_value());
}

struct NonBundleSubdirCase {
  const char* name;
  std::array<const char*, 3> components;
};

class CrashpadMacNonBundleSubdirTest
    : public CrashpadMacHandlerPathTest,
      public testing::WithParamInterface<NonBundleSubdirCase> {};

TEST_P(CrashpadMacNonBundleSubdirTest, DoesNotProbeParentOutsideNestedBundle) {
  ASSERT_TRUE(base::WriteFile(host_handler_path_, ""));
  base::FilePath query_dir = host_exe_dir_;
  for (const char* component : GetParam().components) {
    query_dir = query_dir.Append(component);
  }
  ASSERT_TRUE(base::CreateDirectory(query_dir));

  EXPECT_FALSE(
      CrashpadMac::ResolveCrashpadHandlerPathForTesting(query_dir).has_value());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    CrashpadMacNonBundleSubdirTest,
    testing::Values(
        NonBundleSubdirCase{
            .name = "GenericSubdir",
            .components = {"sub1", "sub2", "sub3"},
        },
        NonBundleSubdirCase{
            .name = "MissingAppExtension",
            .components = {"NotABundle", "Contents", "MacOS"},
        },
        NonBundleSubdirCase{
            .name = "WrongContentsDir",
            .components = {"NativeMessagingHost.app", "Resources", "MacOS"},
        },
        NonBundleSubdirCase{
            .name = "WrongExeDir",
            .components = {"NativeMessagingHost.app", "Contents", "Helpers"},
        }),
    [](const testing::TestParamInfo<NonBundleSubdirCase>& info) {
      return info.param.name;
    });

MULTIPROCESS_TEST_MAIN(MacInitializeLatchAfterFailureChild) {
  const base::CommandLine* cmd = base::CommandLine::ForCurrentProcess();
  const base::FilePath symlink_db_dir =
      cmd->GetSwitchValuePath(kTestDatabaseDirSwitch);
  const base::FilePath valid_db_dir =
      cmd->GetSwitchValuePath(kTestSecondaryDatabaseDirSwitch);
  const base::FilePath config_path =
      cmd->GetSwitchValuePath(kTestConfigPathSwitch);
  if (symlink_db_dir.empty() || valid_db_dir.empty() || config_path.empty()) {
    return 1;
  }
  CrashpadMac::SetConfigPathForTesting(config_path);
  if (CrashpadMac::ReadConfig().upload_url != kLoopbackUploadUrl) {
    return 6;
  }
  if (CrashpadMac::GetInstance().Initialize(symlink_db_dir)) {
    return 2;
  }
  if (CrashpadMac::GetInstance().IsInitializedForTesting()) {
    return 3;
  }
  // A subsequent call with a valid path must still fail closed because
  // `initialization_attempted_` latched on the failed attempt.
  if (CrashpadMac::GetInstance().Initialize(valid_db_dir)) {
    return 4;
  }
  if (CrashpadMac::GetInstance().IsInitializedForTesting()) {
    return 5;
  }
  return 0;
}

TEST(CrashpadMacTest, InitializeFailsOnSymlinkAndLatchesFailure) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath target_dir = temp_dir.GetPath().Append("target_dir");
  ASSERT_TRUE(base::CreateDirectory(target_dir));
  ASSERT_TRUE(base::SetPosixFilePermissions(target_dir, 0755));
  const base::FilePath symlink_db_dir = temp_dir.GetPath().Append("symlink_db");
  ASSERT_TRUE(base::CreateSymbolicLink(target_dir, symlink_db_dir));
  const base::FilePath valid_db_dir = temp_dir.GetPath().Append("valid_db");
  base::FilePath config_path;
  ASSERT_NO_FATAL_FAILURE(
      WriteCrashpadOverrideConfig(temp_dir.GetPath(), kLoopbackUploadUrl,
                                  /*disable_rate_limit=*/false, config_path));

  base::CommandLine child_cmd(base::GetMultiProcessTestChildBaseCommandLine());
  child_cmd.AppendSwitchPath(kTestDatabaseDirSwitch, symlink_db_dir);
  child_cmd.AppendSwitchPath(kTestSecondaryDatabaseDirSwitch, valid_db_dir);
  child_cmd.AppendSwitchPath(kTestConfigPathSwitch, config_path);
  base::Process child = base::SpawnMultiProcessTestChild(
      "MacInitializeLatchAfterFailureChild", child_cmd, base::LaunchOptions());
  ASSERT_TRUE(child.IsValid());

  int exit_code = -1;
  ASSERT_TRUE(base::WaitForMultiprocessTestChildExit(
      child, TestTimeouts::action_timeout(), &exit_code));
  EXPECT_EQ(exit_code, 0);

  struct stat target_st = {};
  ASSERT_EQ(lstat(target_dir.value().c_str(), &target_st), 0);
  EXPECT_EQ(target_st.st_mode & 0777, 0755);
  EXPECT_FALSE(base::PathExists(valid_db_dir));
}

MULTIPROCESS_TEST_MAIN(MacInitializeEnablesUploadsChild) {
  const base::CommandLine* cmd = base::CommandLine::ForCurrentProcess();
  const base::FilePath db_dir = cmd->GetSwitchValuePath(kTestDatabaseDirSwitch);
  const base::FilePath config_path =
      cmd->GetSwitchValuePath(kTestConfigPathSwitch);
  if (db_dir.empty() || config_path.empty()) {
    return 1;
  }
  CrashpadMac::SetConfigPathForTesting(config_path);
  if (CrashpadMac::ReadConfig().upload_url != kLoopbackUploadUrl) {
    return 5;
  }
  if (!CrashpadMac::GetInstance().Initialize(db_dir)) {
    return 2;
  }
  if (!CrashpadMac::GetInstance().IsInitializedForTesting()) {
    return 3;
  }
  if (CrashpadMac::GetInstance().Initialize(db_dir)) {
    return 4;
  }
  return 0;
}

TEST(CrashpadMacTest, InitializeEnablesUploadsAndRejectsSecondCall) {
  base::test::SingleThreadTaskEnvironment task_environment;
  ASSERT_NO_FATAL_FAILURE(AssertCrashpadHandlerAvailable());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath db_dir = temp_dir.GetPath().Append("crashpad");
  base::FilePath config_path;
  ASSERT_NO_FATAL_FAILURE(
      WriteCrashpadOverrideConfig(temp_dir.GetPath(), kLoopbackUploadUrl,
                                  /*disable_rate_limit=*/false, config_path));

  base::CommandLine child_cmd(base::GetMultiProcessTestChildBaseCommandLine());
  child_cmd.AppendSwitchPath(kTestDatabaseDirSwitch, db_dir);
  child_cmd.AppendSwitchPath(kTestConfigPathSwitch, config_path);
  base::Process child = base::SpawnMultiProcessTestChild(
      "MacInitializeEnablesUploadsChild", child_cmd, base::LaunchOptions());
  ASSERT_TRUE(child.IsValid());

  int exit_code = -1;
  ASSERT_TRUE(base::WaitForMultiprocessTestChildExit(
      child, TestTimeouts::action_timeout(), &exit_code));
  EXPECT_EQ(exit_code, 0);

  std::unique_ptr<crashpad::CrashReportDatabase> database =
      crashpad::CrashReportDatabase::InitializeWithoutCreating(db_dir);
  ASSERT_TRUE(database);
  bool uploads_enabled = false;
  ASSERT_TRUE(database->GetSettings()->GetUploadsEnabled(&uploads_enabled));
  EXPECT_TRUE(uploads_enabled);
  database.reset();

  DeleteTempDirWithRetry(temp_dir, TestTimeouts::action_timeout() / 2);
}

MULTIPROCESS_TEST_MAIN(MacEndToEndCrashingClientChild) {
  // Prevent macOS from writing a large core file for this intentional crash.
  struct rlimit core_limit = {0, 0};
  setrlimit(RLIMIT_CORE, &core_limit);
  base::ImmediateCrash();
}

MULTIPROCESS_TEST_MAIN(MacEndToEndSupervisorChild) {
  base::ScopedFD shutdown_pipe_read_fd(kInheritedShutdownPipeFd);
  const base::CommandLine* cmd = base::CommandLine::ForCurrentProcess();
  const base::FilePath db_dir = cmd->GetSwitchValuePath(kTestDatabaseDirSwitch);
  const base::FilePath config_path =
      cmd->GetSwitchValuePath(kTestConfigPathSwitch);
  const std::string expected_upload_url =
      cmd->GetSwitchValueASCII(kTestExpectedUploadUrlSwitch);
  if (db_dir.empty() || config_path.empty() || expected_upload_url.empty()) {
    return 1;
  }

  CrashpadMac::SetConfigPathForTesting(config_path);
  const CrashpadMac::Config config = CrashpadMac::ReadConfig();
  if (config.upload_url != expected_upload_url) {
    LOG(ERROR) << "ReadConfig() returned unexpected upload_url: "
               << config.upload_url.value_or("<none>");
    return 7;
  }

  if (!CrashpadMac::GetInstance().Initialize(db_dir)) {
    return 2;
  }
  // A second Initialize() attempt must fail closed without restarting the
  // handler.
  if (CrashpadMac::GetInstance().Initialize(db_dir)) {
    return 8;
  }

  // Spawn a child without passing any extra Crashpad flags to verify that
  // Crashpad's Mach task exception port is inherited automatically on macOS.
  base::CommandLine client_cmd(base::GetMultiProcessTestChildBaseCommandLine());
  client_cmd.RemoveSwitch(switches::kTestChildProcess);
  client_cmd.RemoveSwitch(kTestDatabaseDirSwitch);
  client_cmd.RemoveSwitch(kTestConfigPathSwitch);
  client_cmd.RemoveSwitch(kTestExpectedUploadUrlSwitch);
  base::Process crashing_child = base::SpawnMultiProcessTestChild(
      "MacEndToEndCrashingClientChild", client_cmd, base::LaunchOptions());
  if (!crashing_child.IsValid()) {
    return 6;
  }

  int client_exit_code = 0;
  if (!base::WaitForMultiprocessTestChildExit(
          crashing_child, TestTimeouts::action_timeout(), &client_exit_code)) {
    base::TerminateMultiProcessTestChild(crashing_child, 0, /*wait=*/true);
    return 3;
  }
  // Process::WaitForExitWithTimeout reports -1 when terminated by a signal.
  if (client_exit_code != -1) {
    return 4;
  }

  // Block until the parent closes the write end of the shutdown pipe.
  char byte = 0;
  HANDLE_EINTR(read(shutdown_pipe_read_fd.get(), &byte, 1));
  return 0;
}

// Verifies end-to-end macOS crash capture and upload through CrashpadMac:
// a supervisor child initializes CrashpadMac using an override config pointing
// at a local mock server and spawns a crashing grandchild that inherits the
// Mach exception port automatically. Confirms the handler uploads a valid
// Chromoting_Mac/OS X crash report, tightens the database directory to 0700,
// records the completed upload in the database, and exits cleanly when
// signaled.
TEST(CrashpadMacTest, EndToEndClientCrashAndUploadViaConfigOverride) {
#if defined(ADDRESS_SANITIZER) || defined(THREAD_SANITIZER) || \
    defined(MEMORY_SANITIZER)
  GTEST_SKIP() << "Intentional crash tests are not supported under sanitizers.";
#else
  static constexpr char kMockCrashReportId[] = "mock_mac_crash_report_id_42";

  base::test::SingleThreadTaskEnvironment task_environment;
  ASSERT_NO_FATAL_FAILURE(AssertCrashpadHandlerAvailable());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath db_dir = temp_dir.GetPath().Append("crashpad");
  // Pre-create the database directory with permissive permissions so the 0700
  // assertion below verifies CrashpadMac actively tightens existing dirs.
  ASSERT_TRUE(base::CreateDirectory(db_dir));
  ASSERT_TRUE(base::SetPosixFilePermissions(db_dir, 0755));

  // Start a loopback crash upload server and point the override config at it.
  MockCrashpadUploadServer upload_server(kMockCrashReportId);
  ASSERT_TRUE(upload_server.Start());

  const std::string upload_url = upload_server.GetUploadUrl();
  base::FilePath config_path;
  ASSERT_NO_FATAL_FAILURE(
      WriteCrashpadOverrideConfig(temp_dir.GetPath(), upload_url,
                                  /*disable_rate_limit=*/true, config_path));

  // Spawn the supervisor child with a shutdown pipe so it stays alive while
  // the handler uploads the grandchild's crash report and exits on pipe close.
  int shutdown_pipe[2];
  ASSERT_EQ(pipe(shutdown_pipe), 0);
  base::ScopedFD shutdown_read_fd(shutdown_pipe[0]);
  base::ScopedFD shutdown_write_fd(shutdown_pipe[1]);

  base::CommandLine supervisor_cmd(
      base::GetMultiProcessTestChildBaseCommandLine());
  supervisor_cmd.AppendSwitchPath(kTestDatabaseDirSwitch, db_dir);
  supervisor_cmd.AppendSwitchPath(kTestConfigPathSwitch, config_path);
  supervisor_cmd.AppendSwitchASCII(kTestExpectedUploadUrlSwitch, upload_url);

  base::LaunchOptions supervisor_options;
  supervisor_options.fds_to_remap.emplace_back(shutdown_read_fd.get(),
                                               kInheritedShutdownPipeFd);
  base::Process supervisor_process = base::SpawnMultiProcessTestChild(
      "MacEndToEndSupervisorChild", supervisor_cmd, supervisor_options);
  shutdown_read_fd.reset();
  ASSERT_TRUE(supervisor_process.IsValid());

  const base::TimeDelta cleanup_stage_timeout =
      TestTimeouts::action_timeout() / 2;
  base::ScopedClosureRunner supervisor_cleanup(base::BindOnce(
      [](base::ScopedFD* write_fd, base::Process* proc,
         base::TimeDelta timeout) {
        write_fd->reset();
        int cleanup_exit_code = 0;
        if (!base::WaitForMultiprocessTestChildExit(*proc, timeout,
                                                    &cleanup_exit_code)) {
          LOG(ERROR) << "Timed out waiting for supervisor child; terminating.";
          base::TerminateMultiProcessTestChild(*proc, 0, /*wait=*/true);
        } else if (cleanup_exit_code != 0) {
          LOG(ERROR) << "Supervisor child exited with code "
                     << cleanup_exit_code;
        }
      },
      &shutdown_write_fd, &supervisor_process, cleanup_stage_timeout));

  std::optional<int> early_supervisor_exit_code;
  auto get_early_supervisor_exit_reason = [&]() -> std::optional<std::string> {
    if (!early_supervisor_exit_code.has_value()) {
      int code = 0;
      if (base::WaitForMultiprocessTestChildExit(supervisor_process,
                                                 base::TimeDelta(), &code)) {
        early_supervisor_exit_code = code;
        shutdown_write_fd.reset();
        supervisor_cleanup.ReplaceClosure(base::DoNothing());
      }
    }
    if (early_supervisor_exit_code.has_value()) {
      return base::StrCat({"Supervisor child exited early with code ",
                           base::NumberToString(*early_supervisor_exit_code)});
    }
    return std::nullopt;
  };

  // Wait for the Crashpad handler to upload the grandchild's crash dump and
  // verify the macOS product/platform annotations.
  ASSERT_NO_FATAL_FAILURE(upload_server.WaitForUpload(
      get_early_supervisor_exit_reason, 2 * TestTimeouts::action_timeout()));

  ASSERT_NO_FATAL_FAILURE(ExpectValidCrashpadUploadRequest(
      upload_server.GetCapturedRequest(), "Chromoting_Mac", "OS X",
      /*expect_crashpad_user_agent_prefix=*/false));

  // Verify database permissions are restricted to owner-only (0700) and the
  // completed upload is recorded in the Crashpad database.
  struct stat db_st = {};
  ASSERT_EQ(lstat(db_dir.value().c_str(), &db_st), 0);
  EXPECT_EQ(db_st.st_mode & 0777, 0700);

  ASSERT_NO_FATAL_FAILURE(ExpectUploadedCrashpadReport(
      db_dir, kMockCrashReportId, get_early_supervisor_exit_reason,
      cleanup_stage_timeout));

  // Close the shutdown pipe to let the supervisor exit cleanly, then clean up.
  shutdown_write_fd.reset();
  int supervisor_exit_code = -1;
  ASSERT_TRUE(base::WaitForMultiprocessTestChildExit(
      supervisor_process, cleanup_stage_timeout, &supervisor_exit_code));
  supervisor_cleanup.ReplaceClosure(base::DoNothing());
  EXPECT_EQ(supervisor_exit_code, 0);

  DeleteTempDirWithRetry(temp_dir, cleanup_stage_timeout);
#endif
}

}  // namespace remoting
