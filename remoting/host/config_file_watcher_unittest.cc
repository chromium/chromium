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
#include "base/message_loop/message_pump_type.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "remoting/base/auto_thread.h"
#include "remoting/base/auto_thread_task_runner.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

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

void ConfigFileWatcherTest::SetUp() {
  EXPECT_TRUE(base::CreateTemporaryFile(&config_file_));

  // Arrange to run |message_loop_| until no components depend on it.
  scoped_refptr<AutoThreadTaskRunner> task_runner = new AutoThreadTaskRunner(
      task_environment_.GetMainThreadTaskRunner(), run_loop_.QuitClosure());

  scoped_refptr<AutoThreadTaskRunner> io_task_runner =
      AutoThread::CreateWithType("IPC thread", task_runner,
                                 base::MessagePumpType::IO);

  // Create an instance of the config watcher.
  watcher_ = std::make_unique<ConfigFileWatcher>(task_runner, io_task_runner,
                                                 config_file_);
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

}  // namespace remoting
