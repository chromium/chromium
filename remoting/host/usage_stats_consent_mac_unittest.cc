// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/usage_stats_consent.h"

#include <unistd.h>

#include <string_view>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/test/mock_log.h"
#include "base/test/scoped_command_line.h"
#include "remoting/host/config_file_watcher.h"
#include "remoting/host/setup/daemon_controller.h"
#include "remoting/host/setup/daemon_controller_delegate_mac.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {
namespace {

using testing::_;

struct UsageStatsConsentTestCase {
  const char* name;
  std::string_view file_contents;
  bool expected_ok;
  bool expected_allowed;
  bool expected_delegate_allowed;
};

class UsageStatsConsentMacTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    config_path_ = temp_dir_.GetPath().Append("org.chromium.chromoting.json");
  }

  void TearDown() override {
    SetUsageStatsConsentConfigPathForTesting(base::FilePath());
  }

  void ExpectConsent(bool expected_ok,
                     bool expected_allowed,
                     bool expected_delegate_allowed) {
    // Pre-seed out-params to true so tests verify GetUsageStatsConsent() resets
    // both outputs on every code path.
    bool allowed = true;
    bool set_by_policy = true;
    EXPECT_EQ(GetUsageStatsConsent(&allowed, &set_by_policy), expected_ok);
    EXPECT_EQ(allowed, expected_allowed);
    EXPECT_FALSE(set_by_policy);
    EXPECT_EQ(IsUsageStatsAllowed(), expected_ok && expected_allowed);

    const DaemonController::UsageStatsConsent delegate_consent =
        DaemonControllerDelegateMac::GetUsageStatsConsentForTesting();
    EXPECT_TRUE(delegate_consent.supported);
    EXPECT_EQ(delegate_consent.allowed, expected_delegate_allowed);
    EXPECT_FALSE(delegate_consent.set_by_policy);
  }

  base::ScopedTempDir temp_dir_;
  base::FilePath config_path_;
};

class UsageStatsConsentMacFileTest
    : public UsageStatsConsentMacTest,
      public testing::WithParamInterface<UsageStatsConsentTestCase> {};

TEST_P(UsageStatsConsentMacFileTest, ReadsConsentFromConfigFile) {
  const auto& param = GetParam();
  ASSERT_TRUE(base::WriteFile(config_path_, param.file_contents));
  SetUsageStatsConsentConfigPathForTesting(config_path_);

  ExpectConsent(param.expected_ok, param.expected_allowed,
                param.expected_delegate_allowed);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    UsageStatsConsentMacFileTest,
    testing::Values(
        UsageStatsConsentTestCase{
            .name = "ConsentTrue",
            .file_contents = R"({"usage_stats_consent": true})",
            .expected_ok = true,
            .expected_allowed = true,
            .expected_delegate_allowed = true,
        },
        UsageStatsConsentTestCase{
            .name = "ConsentFalse",
            .file_contents = R"({"usage_stats_consent": false})",
            .expected_ok = true,
            .expected_allowed = false,
            .expected_delegate_allowed = false,
        },
        UsageStatsConsentTestCase{
            .name = "MissingKey",
            .file_contents = R"({"host_id": "abc"})",
            .expected_ok = false,
            .expected_allowed = false,
            .expected_delegate_allowed = true,
        },
        UsageStatsConsentTestCase{
            .name = "NonBoolValue",
            .file_contents = R"({"usage_stats_consent": "true"})",
            .expected_ok = false,
            .expected_allowed = false,
            .expected_delegate_allowed = true,
        },
        UsageStatsConsentTestCase{
            .name = "MalformedJson",
            .file_contents = "{not valid json",
            .expected_ok = false,
            .expected_allowed = false,
            .expected_delegate_allowed = true,
        },
        UsageStatsConsentTestCase{
            .name = "NonDictJson",
            .file_contents = "[]",
            .expected_ok = false,
            .expected_allowed = false,
            .expected_delegate_allowed = true,
        },
        UsageStatsConsentTestCase{
            .name = "TrailingComma",
            .file_contents = R"({"usage_stats_consent": true,})",
            .expected_ok = true,
            .expected_allowed = true,
            .expected_delegate_allowed = true,
        },
        UsageStatsConsentTestCase{
            .name = "NonStringLegacyFieldsDoNotCrash",
            .file_contents = R"({"xmpp_login": 123, "host_owner_email": 456, )"
                             R"("usage_stats_consent": true})",
            .expected_ok = true,
            .expected_allowed = true,
            .expected_delegate_allowed = true,
        }),
    [](const testing::TestParamInfo<UsageStatsConsentTestCase>& info) {
      return info.param.name;
    });

TEST_F(UsageStatsConsentMacTest, MissingFileFailsClosedQuietly) {
  SetUsageStatsConsentConfigPathForTesting(config_path_);

  base::test::MockLog mock_log;
  EXPECT_CALL(mock_log, Log(_, _, _, _, _)).Times(testing::AnyNumber());
  EXPECT_CALL(mock_log, Log(testing::Ge(logging::LOGGING_WARNING), _, _, _, _))
      .Times(0);
  mock_log.StartCapturingLogs();

  ExpectConsent(/*expected_ok=*/false, /*expected_allowed=*/false,
                /*expected_delegate_allowed=*/true);

  mock_log.StopCapturingLogs();
}

TEST_F(UsageStatsConsentMacTest, UnreadableFileFailsClosedQuietly) {
  if (geteuid() == 0) {
    GTEST_SKIP() << "Root ignores POSIX 0000 file permissions.";
  }

  ASSERT_TRUE(
      base::WriteFile(config_path_, R"({"usage_stats_consent": true})"));
  ASSERT_TRUE(base::SetPosixFilePermissions(config_path_, 0000));
  base::ScopedClosureRunner restore_perms(base::BindOnce(
      [](const base::FilePath& path) {
        base::SetPosixFilePermissions(path, 0600);
      },
      config_path_));

  SetUsageStatsConsentConfigPathForTesting(config_path_);

  base::test::MockLog mock_log;
  EXPECT_CALL(mock_log, Log(_, _, _, _, _)).Times(testing::AnyNumber());
  EXPECT_CALL(mock_log, Log(testing::Ge(logging::LOGGING_WARNING), _, _, _, _))
      .Times(0);
  mock_log.StartCapturingLogs();

  ExpectConsent(/*expected_ok=*/false, /*expected_allowed=*/false,
                /*expected_delegate_allowed=*/true);

  mock_log.StopCapturingLogs();
}

TEST_F(UsageStatsConsentMacTest, IgnoresHostConfigCommandLineSwitch) {
  const base::FilePath alternate_config_path =
      temp_dir_.GetPath().Append("alternate.json");
  ASSERT_TRUE(
      base::WriteFile(config_path_, R"({"usage_stats_consent": true})"));
  ASSERT_TRUE(base::WriteFile(alternate_config_path,
                              R"({"usage_stats_consent": false})"));

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchPath(
      kHostConfigSwitchName, alternate_config_path);
  SetUsageStatsConsentConfigPathForTesting(config_path_);

  ExpectConsent(/*expected_ok=*/true, /*expected_allowed=*/true,
                /*expected_delegate_allowed=*/true);
}

}  // namespace
}  // namespace remoting
