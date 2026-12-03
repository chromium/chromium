// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/linux/host_types.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/gmock_expected_support.h"
#include "remoting/host/linux/host_type_environment.h"
#include "remoting/host/linux/host_types_test_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {
namespace {

using base::test::ErrorIs;
using base::test::HasValue;
using base::test::ValueIs;
using testing::AllOf;
using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::Not;

constexpr char kUserName[] = "testuser";
constexpr char kSingleProcessUnit[] = "chrome-remote-desktop@testuser.service";
constexpr char kMultiProcessUnit[] = "chrome-remote-desktop.service";

class HostTypeTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    routing_config_path_ = temp_dir_.GetPath().Append("session_routing.json");
    env_.emplace(routing_config_path_);
    record_path_ = env_->GetHostTypeRecordPath();
  }

  void WriteRoutingConfig(std::string_view content) {
    WriteFileWithMode(routing_config_path_, content);
  }

  void WriteRecord(std::string_view content) {
    WriteFileWithMode(record_path_, content);
  }

  void WriteFileWithMode(const base::FilePath& path,
                         std::string_view content,
                         int mode = 0644) {
    ASSERT_TRUE(base::WriteFile(path, content));
    ASSERT_TRUE(base::SetPosixFilePermissions(path, mode));
  }

  std::optional<std::string> ReadContent(const base::FilePath& path) {
    std::string content;
    if (!base::ReadFileToString(path, &content)) {
      return std::nullopt;
    }
    return content;
  }

  const HostType* single_process() { return HostType::Find("single-process"); }
  const HostType* gdm_managed() { return HostType::Find("gdm-managed"); }
  const HostType* custom() { return HostType::Find("custom"); }

  base::ScopedTempDir temp_dir_;
  base::FilePath routing_config_path_;
  base::FilePath record_path_;
  std::optional<FakeHostTypeEnvironment> env_;
};

TEST_F(HostTypeTest, Properties) {
  EXPECT_FALSE(single_process()->is_multi_process());
  EXPECT_TRUE(single_process()->requires_local_user());
  EXPECT_TRUE(gdm_managed()->is_multi_process());
  EXPECT_FALSE(gdm_managed()->requires_local_user());
  EXPECT_TRUE(custom()->is_multi_process());
  EXPECT_TRUE(custom()->requires_local_user());
}

TEST_F(HostTypeTest, IsUnitActive_TrueForRunningOrStartingUnit) {
  for (std::string_view state :
       {"active", "activating", "reloading", "refreshing"}) {
    SCOPED_TRACE(state);
    env_->SetUnitActiveState(kMultiProcessUnit, state);
    EXPECT_TRUE(env_->IsUnitActive(kMultiProcessUnit));
  }
}

TEST_F(HostTypeTest, IsUnitActive_FalseForStoppedOrStoppingUnit) {
  for (std::string_view state : {"inactive", "failed", "deactivating", ""}) {
    SCOPED_TRACE(state);
    env_->SetUnitActiveState(kMultiProcessUnit, state);
    EXPECT_FALSE(env_->IsUnitActive(kMultiProcessUnit));
  }
}

TEST_F(HostTypeTest, GetConfigured_ValidRecord) {
  WriteRecord(R"({"hostType": "gdm-managed"})");

  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(gdm_managed()));

  WriteRecord(R"({"hostType": "single-process"})");

  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(single_process()));
}

TEST_F(HostTypeTest, GetConfigured_RecordWinsOverHostConfigs) {
  WriteRecord(R"({"hostType": "single-process"})");
  WriteFileWithMode(env_->GetMultiProcessConfigPath(), "{}");

  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(single_process()));
}

TEST_F(HostTypeTest, GetConfigured_RecordIgnoresUnitState) {
  // E.g. the host was stopped with `systemctl stop`, or by
  // DaemonController::Stop().
  WriteRecord(R"({"hostType": "gdm-managed"})");
  env_->SetUnitActive(kSingleProcessUnit);

  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(gdm_managed()));
}

TEST_F(HostTypeTest, GetConfigured_NoRecord_UsesFallback) {
  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(nullptr));

  WriteFileWithMode(env_->GetMultiProcessConfigPath(), "{}");

  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(gdm_managed()));
}

TEST_F(HostTypeTest, GetConfigured_RecordDirectoryAbsent_UsesFallback) {
  FakeHostTypeEnvironment env(
      temp_dir_.GetPath().Append("missing").Append("session_routing.json"));

  EXPECT_THAT(HostType::GetConfigured(env), ValueIs(nullptr));
}

TEST_F(HostTypeTest, GetConfigured_MalformedRecord_Fails) {
  for (std::string_view content : {"", "gdm-managed", R"(["gdm-managed"])"}) {
    SCOPED_TRACE(content);
    WriteRecord(content);

    EXPECT_THAT(HostType::GetConfigured(*env_),
                ErrorIs(AllOf(HasSubstr("It is not a JSON dictionary."),
                              HasSubstr("Fix or delete the file"))));
  }
  for (std::string_view content :
       {R"({"hostType": 1})", R"({"type": "gdm-managed"})"}) {
    SCOPED_TRACE(content);
    WriteRecord(content);

    EXPECT_THAT(
        HostType::GetConfigured(*env_),
        ErrorIs(AllOf(HasSubstr(R"(It has no string "hostType" field.)"),
                      HasSubstr("Fix or delete the file"))));
  }
}

TEST_F(HostTypeTest, GetConfigured_UnknownHostType_Fails) {
  WriteRecord(R"({"hostType": "unknown"})");

  EXPECT_THAT(HostType::GetConfigured(*env_),
              ErrorIs(HasSubstr("Unknown host type 'unknown'")));
}

TEST_F(HostTypeTest, GetConfigured_InsecureRecord_Fails) {
  WriteFileWithMode(record_path_, R"({"hostType": "gdm-managed"})", 0666);

  EXPECT_THAT(HostType::GetConfigured(*env_),
              ErrorIs(AllOf(HasSubstr("Failed to read it securely"),
                            HasSubstr("is writable by group or others"))));
}

TEST_F(HostTypeTest, GetConfigured_InsecureRecordDirectory_Fails) {
  base::FilePath directory = temp_dir_.GetPath().Append("insecure");
  ASSERT_TRUE(base::CreateDirectory(directory));
  ASSERT_TRUE(base::SetPosixFilePermissions(directory, 0777));
  FakeHostTypeEnvironment env(directory.Append("session_routing.json"));

  // Even without a record, since an attacker could add one.
  EXPECT_THAT(HostType::GetConfigured(env),
              ErrorIs(AllOf(HasSubstr("Failed to read it securely"),
                            HasSubstr("is writable by group or others"))));
}

TEST_F(HostTypeTest, GetConfigured_SymlinkedRecord_Fails) {
  base::FilePath target = temp_dir_.GetPath().Append("target.json");
  WriteFileWithMode(target, R"({"hostType": "gdm-managed"})");
  ASSERT_TRUE(base::CreateSymbolicLink(target, record_path_));

  EXPECT_THAT(HostType::GetConfigured(*env_),
              ErrorIs(AllOf(HasSubstr("Failed to read it securely"),
                            HasSubstr("is a symbolic link"))));
}

TEST_F(HostTypeTest, GetConfigured_OversizedRecord_Fails) {
  WriteRecord(base::StrCat({R"({"hostType": "gdm-managed", "padding": ")",
                            std::string(4096, 'a'), R"("})"}));

  EXPECT_THAT(HostType::GetConfigured(*env_),
              ErrorIs(AllOf(HasSubstr("Failed to read it securely"),
                            HasSubstr("exceeds the size limit"))));
}

TEST_F(HostTypeTest, GetFallbackConfigured_NoHostConfig_ReturnsNull) {
  // Active units and a routing file without a host config are leftovers.
  env_->SetUnitActive(kMultiProcessUnit);
  WriteRoutingConfig("{}");

  EXPECT_EQ(HostType::GetFallbackConfigured(*env_), nullptr);
}

TEST_F(HostTypeTest, GetFallbackConfigured_MultiProcessConfig_GdmManaged) {
  WriteFileWithMode(env_->GetMultiProcessConfigPath(), "{}");

  EXPECT_EQ(HostType::GetFallbackConfigured(*env_), gdm_managed());
}

TEST_F(HostTypeTest, GetFallbackConfigured_RoutingFile_Custom) {
  WriteFileWithMode(env_->GetMultiProcessConfigPath(), "{}");
  WriteRoutingConfig("{}");

  EXPECT_EQ(HostType::GetFallbackConfigured(*env_), custom());
}

TEST_F(HostTypeTest, GetFallbackConfigured_AnyRoutingFile_Custom) {
  WriteFileWithMode(env_->GetMultiProcessConfigPath(), "{}");
  for (std::string_view content :
       {R"({"sessionUser": "testuser"})",
        R"({"createRemoteUserSessions": true})", "not json"}) {
    SCOPED_TRACE(content);
    WriteRoutingConfig(content);

    EXPECT_EQ(HostType::GetFallbackConfigured(*env_), custom());
  }
}

TEST_F(HostTypeTest, GetFallbackConfigured_AutoSessionRoutingFile_Custom) {
  // Without a record, any routing file means custom.
  WriteFileWithMode(env_->GetMultiProcessConfigPath(), "{}");
  WriteRoutingConfig(
      R"({"sessionUser": "testuser", "createRemoteUserSessions": true})");

  EXPECT_EQ(HostType::GetFallbackConfigured(*env_), custom());
}

TEST_F(HostTypeTest, GetFallbackConfigured_DanglingRoutingFileSymlink_Custom) {
  WriteFileWithMode(env_->GetMultiProcessConfigPath(), "{}");
  ASSERT_TRUE(base::CreateSymbolicLink(
      temp_dir_.GetPath().Append("missing.json"), routing_config_path_));

  EXPECT_EQ(HostType::GetFallbackConfigured(*env_), custom());
}

TEST_F(HostTypeTest,
       GetFallbackConfigured_BothHosts_MultiProcessUnitEnabled_Custom) {
  WriteFileWithMode(env_->GetMultiProcessConfigPath(), "{}");
  WriteRoutingConfig("{}");
  env_->SetUnitEnabled(kMultiProcessUnit);
  env_->SetUnitEnabled(kSingleProcessUnit);

  EXPECT_EQ(HostType::GetFallbackConfigured(*env_), custom());
}

TEST_F(HostTypeTest, GetFallbackConfigured_SingleProcessUnitEnabledOrActive) {
  env_->SetUnitEnabled(kSingleProcessUnit);
  EXPECT_EQ(HostType::GetFallbackConfigured(*env_), single_process());

  FakeHostTypeEnvironment active_env(
      temp_dir_.GetPath().Append("active").Append("session_routing.json"));
  active_env.SetUnitActive("chrome-remote-desktop@otheruser.service");
  EXPECT_EQ(HostType::GetFallbackConfigured(active_env), single_process());

  active_env.SetListUnitsFails();
  EXPECT_EQ(HostType::GetFallbackConfigured(active_env), nullptr);
}

TEST_F(HostTypeTest,
       GetFallbackConfigured_BothHosts_MultiProcessUnitEnabled_GdmManaged) {
  WriteFileWithMode(env_->GetMultiProcessConfigPath(), "{}");
  env_->SetUnitEnabled(kMultiProcessUnit);
  env_->SetUnitEnabled(kSingleProcessUnit);

  EXPECT_EQ(HostType::GetFallbackConfigured(*env_), gdm_managed());
}

// E.g. after `migrate-host single-process --keep-config`.
TEST_F(HostTypeTest,
       GetFallbackConfigured_BothHosts_MultiProcessUnitDisabled_SingleProcess) {
  WriteFileWithMode(env_->GetMultiProcessConfigPath(), "{}");
  env_->SetUnitEnabled(kSingleProcessUnit);

  EXPECT_EQ(HostType::GetFallbackConfigured(*env_), single_process());
}

TEST_F(HostTypeTest, GetFallbackConfigured_DoesNotWriteRecord) {
  WriteFileWithMode(env_->GetMultiProcessConfigPath(), "{}");

  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(gdm_managed()));

  EXPECT_FALSE(base::PathExists(record_path_));
}

TEST_F(HostTypeTest, WriteHostTypeRecord_RoundTrips) {
  EXPECT_TRUE(gdm_managed()->WriteHostTypeRecord(*env_));

  EXPECT_EQ(ReadContent(record_path_), R"({"hostType":"gdm-managed"})");
  int mode = 0;
  ASSERT_TRUE(base::GetPosixFilePermissions(record_path_, &mode));
  EXPECT_EQ(mode, 0644);
  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(gdm_managed()));

  // Overwrites the existing record.
  EXPECT_TRUE(single_process()->WriteHostTypeRecord(*env_));

  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(single_process()));
}

TEST_F(HostTypeTest, WriteHostTypeRecord_CreatesDirectory) {
  base::FilePath directory = temp_dir_.GetPath().Append("missing");
  FakeHostTypeEnvironment env(directory.Append("session_routing.json"));

  EXPECT_TRUE(gdm_managed()->WriteHostTypeRecord(env));

  int mode = 0;
  ASSERT_TRUE(base::GetPosixFilePermissions(directory, &mode));
  EXPECT_EQ(mode, 0755);
  EXPECT_THAT(HostType::GetConfigured(env), ValueIs(gdm_managed()));
}

TEST_F(HostTypeTest, WriteHostTypeRecord_FailsIfDirectoryInsecure) {
  base::FilePath directory = temp_dir_.GetPath().Append("insecure");
  ASSERT_TRUE(base::CreateDirectory(directory));
  ASSERT_TRUE(base::SetPosixFilePermissions(directory, 0777));
  FakeHostTypeEnvironment env(directory.Append("session_routing.json"));

  EXPECT_FALSE(gdm_managed()->WriteHostTypeRecord(env));

  EXPECT_FALSE(base::PathExists(env.GetHostTypeRecordPath()));
}

TEST_F(HostTypeTest, WriteHostTypeRecord_ReplacesSymlink) {
  base::FilePath target = temp_dir_.GetPath().Append("target.json");
  WriteFileWithMode(target, "target");
  ASSERT_TRUE(base::CreateSymbolicLink(target, record_path_));

  EXPECT_TRUE(gdm_managed()->WriteHostTypeRecord(*env_));

  EXPECT_FALSE(base::IsLink(record_path_));
  EXPECT_EQ(ReadContent(target), "target");
  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(gdm_managed()));
}

TEST_F(HostTypeTest, StartHook_WritesRecord) {
  EXPECT_TRUE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(gdm_managed()));

  EXPECT_TRUE(single_process()->RunStartHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(single_process()));
}

TEST_F(HostTypeTest, StartHook_InvalidContext_DoesNotWriteRecord) {
  WriteRecord(R"({"hostType": "gdm-managed"})");
  std::vector<std::string> log;
  FakeHostType type("fake", log);
  type.set_fail_method("ValidateStartHostHookContext");

  EXPECT_FALSE(type.RunStartHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_THAT(log, ElementsAre("fake.ValidateStartHostHookContext"));
  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(gdm_managed()));
}

TEST_F(HostTypeTest, StartHook_RecordWrittenBeforeStateIsChanged) {
  std::vector<std::string> log;
  FakeHostType type("fake", log);
  type.set_fail_method("SetUpState");

  EXPECT_FALSE(type.RunStartHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  // The fake host type isn't registered, so the record can't be read back.
  EXPECT_EQ(ReadContent(record_path_), R"({"hostType":"fake"})");
}

TEST_F(HostTypeTest, StartHook_FailedSetUp_RecordNamesTargetHostType) {
  WriteRecord(R"({"hostType": "single-process"})");
  env_->SetUnitActive(kSingleProcessUnit);
  env_->SetDisableAndStopUnitFails(kSingleProcessUnit);

  EXPECT_FALSE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  // The record names gdm-managed, so running its start hook again (e.g. with
  // start-host) repairs the setup.
  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(gdm_managed()));
}

TEST_F(HostTypeTest, StartHook_InsecureRecordDirectory_ChangesNothing) {
  base::FilePath directory = temp_dir_.GetPath().Append("insecure");
  ASSERT_TRUE(base::CreateDirectory(directory));
  ASSERT_TRUE(base::SetPosixFilePermissions(directory, 0777));
  FakeHostTypeEnvironment env(directory.Append("session_routing.json"));
  env.SetUnitActive(kSingleProcessUnit);

  EXPECT_FALSE(gdm_managed()->RunStartHostHook(
      HostTypeContext(env, kUserName, /*is_corp_host=*/false)));

  EXPECT_THAT(env.unit_operations(), IsEmpty());
  EXPECT_FALSE(base::PathExists(env.GetHostTypeRecordPath()));
}

TEST_F(HostTypeTest, StopHook_KeepsRecord) {
  EXPECT_TRUE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));
  EXPECT_TRUE(gdm_managed()->RunStopHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_THAT(HostType::GetConfigured(*env_), ValueIs(gdm_managed()));
}

TEST_F(HostTypeTest, SingleProcessStartHook_StartsUnit) {
  WriteRoutingConfig("{}");

  EXPECT_TRUE(single_process()->RunStartHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(),
              ElementsAre(base::StrCat({"enable ", kSingleProcessUnit})));
  EXPECT_TRUE(env_->IsUnitActive(kSingleProcessUnit));
  EXPECT_EQ(ReadContent(routing_config_path_), "{}");
}

TEST_F(HostTypeTest, SingleProcessStartHook_StopsMultiProcessUnit) {
  // E.g. left enabled after the multi-process host was stopped with
  // `systemctl stop`.
  env_->SetUnitEnabled(kMultiProcessUnit);

  EXPECT_TRUE(single_process()->RunStartHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(),
              ElementsAre(base::StrCat({"disable ", kMultiProcessUnit}),
                          base::StrCat({"enable ", kSingleProcessUnit})));
}

TEST_F(HostTypeTest, SingleProcessStartHook_FailsWithoutUser) {
  EXPECT_FALSE(single_process()->ValidateStartHostHookContext(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));
  EXPECT_FALSE(single_process()->RunStartHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(), IsEmpty());
  EXPECT_FALSE(base::PathExists(record_path_));
}

TEST_F(HostTypeTest, SingleProcessStartHook_FailsWithUnsafeUser) {
  EXPECT_FALSE(single_process()->ValidateStartHostHookContext(
      HostTypeContext(*env_, "user name", /*is_corp_host=*/false)));
  EXPECT_FALSE(single_process()->RunStartHostHook(
      HostTypeContext(*env_, "*", /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(), IsEmpty());
  EXPECT_FALSE(base::PathExists(record_path_));
}

TEST_F(HostTypeTest, ValidateStartHostHookContext) {
  EXPECT_TRUE(single_process()->ValidateStartHostHookContext(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));
  EXPECT_TRUE(gdm_managed()->ValidateStartHostHookContext(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));
  EXPECT_TRUE(gdm_managed()->ValidateStartHostHookContext(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/true)));
}

TEST_F(HostTypeTest, StopUnitsMatching_ExceptUnit_LeavesExceptUnitUntouched) {
  class TestHostType : public HostType {
   public:
    using HostType::StopUnitsMatching;
  };

  env_->SetUnitActive("test@user1.service");
  env_->SetUnitEnabled("test@user1.service");
  env_->SetUnitActive("test@user2.service");
  env_->SetUnitEnabled("test@user2.service");

  EXPECT_TRUE(TestHostType::StopUnitsMatching(
      *env_, "test@*.service", /*active_unit_warning=*/{},
      /*except_unit=*/"test@user2.service"));

  EXPECT_FALSE(env_->IsUnitEnabled("test@user1.service"));
  EXPECT_FALSE(env_->IsUnitActive("test@user1.service"));
  EXPECT_TRUE(env_->IsUnitEnabled("test@user2.service"));
  EXPECT_TRUE(env_->IsUnitActive("test@user2.service"));
  EXPECT_THAT(env_->unit_operations(),
              ElementsAre("disable test@user1.service"));
}

TEST_F(HostTypeTest,
       SingleProcessStartHook_FailsIfMultiProcessUnitFailsToStop) {
  env_->SetUnitActive(kMultiProcessUnit);
  env_->SetDisableAndStopUnitFails(kMultiProcessUnit);

  EXPECT_FALSE(single_process()->RunStartHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  EXPECT_FALSE(env_->IsUnitActive(kSingleProcessUnit));
}

TEST_F(HostTypeTest, SingleProcessStartHook_FailsIfUnitFailsToStart) {
  env_->SetEnableAndStartUnitFails(kSingleProcessUnit);

  EXPECT_FALSE(single_process()->RunStartHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));
}

TEST_F(HostTypeTest, SingleProcessStopHook_StopsUnit) {
  env_->SetUnitActive(kSingleProcessUnit);
  env_->SetUnitEnabled(kSingleProcessUnit);
  WriteRoutingConfig("{}");

  EXPECT_TRUE(single_process()->RunStopHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(),
              ElementsAre(base::StrCat({"disable ", kSingleProcessUnit})));
  EXPECT_FALSE(env_->IsUnitActive(kSingleProcessUnit));
  EXPECT_FALSE(env_->IsUnitEnabled(kSingleProcessUnit));
  EXPECT_EQ(ReadContent(routing_config_path_), "{}");
}

TEST_F(HostTypeTest, SingleProcessStopHook_DisablesEnabledInactiveUnit) {
  env_->SetUnitEnabled(kSingleProcessUnit);

  EXPECT_TRUE(single_process()->RunStopHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  EXPECT_FALSE(env_->IsUnitEnabled(kSingleProcessUnit));
}

TEST_F(HostTypeTest, SingleProcessStopHook_NothingToDoIfUnitInactive) {
  EXPECT_TRUE(single_process()->RunStopHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(), IsEmpty());
}

TEST_F(HostTypeTest, SingleProcessStopHook_NoOpWithoutUser) {
  // The template unit, which would be used if the empty user wasn't skipped.
  env_->SetUnitActive("chrome-remote-desktop@.service");
  env_->SetUnitEnabled("chrome-remote-desktop@.service");

  EXPECT_TRUE(single_process()->RunStopHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(), IsEmpty());
}

TEST_F(HostTypeTest, SingleProcessStopHook_FailsIfUnitFailsToStop) {
  env_->SetUnitActive(kSingleProcessUnit);
  env_->SetDisableAndStopUnitFails(kSingleProcessUnit);

  EXPECT_FALSE(single_process()->RunStopHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));
}

TEST_F(HostTypeTest, GdmManagedStartHook_StartsUnitIfRoutingFileAbsent) {
  EXPECT_TRUE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(),
              ElementsAre(base::StrCat({"enable ", kMultiProcessUnit})));
  EXPECT_FALSE(base::PathExists(routing_config_path_));
}

TEST_F(HostTypeTest, GdmManagedStartHook_SucceedsIfRoutingDirectoryAbsent) {
  FakeHostTypeEnvironment env(
      temp_dir_.GetPath().Append("missing").Append("session_routing.json"));

  EXPECT_TRUE(gdm_managed()->RunStartHostHook(
      HostTypeContext(env, "", /*is_corp_host=*/false)));

  EXPECT_TRUE(env.IsUnitActive(kMultiProcessUnit));
}

TEST_F(HostTypeTest, GdmManagedStartHook_StopsSingleProcessUnit) {
  // E.g. left enabled after the single-process host was stopped with
  // `systemctl stop`.
  env_->SetUnitEnabled(kSingleProcessUnit);

  EXPECT_TRUE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(),
              ElementsAre(base::StrCat({"disable ", kSingleProcessUnit}),
                          base::StrCat({"enable ", kMultiProcessUnit})));
}

TEST_F(HostTypeTest, GdmManagedStartHook_FailsIfSingleProcessUnitFailsToStop) {
  env_->SetUnitActive(kSingleProcessUnit);
  env_->SetDisableAndStopUnitFails(kSingleProcessUnit);
  WriteRoutingConfig("{}");

  EXPECT_FALSE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  EXPECT_EQ(ReadContent(routing_config_path_), "{}");
  EXPECT_FALSE(env_->IsUnitActive(kMultiProcessUnit));
}

TEST_F(HostTypeTest, GdmManagedStartHook_StopsSingleProcessUnitsOfAllUsers) {
  env_->SetUnitActive("chrome-remote-desktop@alice.service");
  env_->SetUnitEnabled("chrome-remote-desktop@bob.service");
  // Neither enabled nor active, so it's left alone.
  env_->SetUnitActiveState("chrome-remote-desktop@carol.service", "failed");

  // Also without a local user.
  EXPECT_TRUE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(),
              ElementsAre("disable chrome-remote-desktop@alice.service",
                          "disable chrome-remote-desktop@bob.service",
                          base::StrCat({"enable ", kMultiProcessUnit})));
}

TEST_F(HostTypeTest, GdmManagedStartHook_FailsIfUnitsCannotBeListed) {
  env_->SetListUnitsFails();
  WriteRoutingConfig("{}");

  EXPECT_FALSE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(), IsEmpty());
  EXPECT_EQ(ReadContent(routing_config_path_), "{}");
}

TEST_F(HostTypeTest, GdmManagedStartHook_DeletesRoutingFile) {
  WriteRoutingConfig(R"({"sessionUser": "testuser"})");

  EXPECT_TRUE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_FALSE(base::PathExists(routing_config_path_));
  EXPECT_TRUE(env_->IsUnitActive(kMultiProcessUnit));
}

TEST_F(HostTypeTest, GdmManagedStartHook_DeletesDanglingSymlink) {
  base::FilePath target = temp_dir_.GetPath().Append("missing.json");
  ASSERT_TRUE(base::CreateSymbolicLink(target, routing_config_path_));

  EXPECT_TRUE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_FALSE(base::IsLink(routing_config_path_));
  EXPECT_FALSE(base::PathExists(target));
}

TEST_F(HostTypeTest, GdmManagedStartHook_FailsIfDeleteFails) {
  // base::DeleteFile() fails on a non-empty directory.
  ASSERT_TRUE(base::CreateDirectory(routing_config_path_));
  ASSERT_TRUE(base::WriteFile(routing_config_path_.Append("file"), "x"));

  EXPECT_FALSE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_TRUE(base::DirectoryExists(routing_config_path_));
  EXPECT_THAT(env_->unit_operations(), IsEmpty());
}

TEST_F(HostTypeTest, GdmManagedStopHook_StopsUnitAndDeletesRoutingFile) {
  env_->SetUnitActive(kMultiProcessUnit);
  env_->SetUnitEnabled(kMultiProcessUnit);
  WriteRoutingConfig("{}");

  EXPECT_TRUE(gdm_managed()->RunStopHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(),
              ElementsAre(base::StrCat({"disable ", kMultiProcessUnit})));
  EXPECT_FALSE(env_->IsUnitActive(kMultiProcessUnit));
  EXPECT_FALSE(env_->IsUnitEnabled(kMultiProcessUnit));
  EXPECT_FALSE(base::PathExists(routing_config_path_));
}

TEST_F(HostTypeTest, GdmManagedStopHook_KeepsRoutingFileIfUnitFailsToStop) {
  env_->SetUnitActive(kMultiProcessUnit);
  env_->SetDisableAndStopUnitFails(kMultiProcessUnit);
  WriteRoutingConfig("{}");

  EXPECT_FALSE(gdm_managed()->RunStopHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_EQ(ReadContent(routing_config_path_), "{}");
}

TEST_F(HostTypeTest, SingleProcessStartHook_AlreadySetUp_OnlyStartsHostUnit) {
  env_->SetUnitActive(kSingleProcessUnit);
  env_->SetUnitEnabled(kSingleProcessUnit);

  EXPECT_TRUE(single_process()->RunStartHostHook(
      HostTypeContext(*env_, kUserName, /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(),
              ElementsAre(base::StrCat({"enable ", kSingleProcessUnit})));
  EXPECT_TRUE(env_->IsUnitActive(kSingleProcessUnit));
}

TEST_F(HostTypeTest, Hooks_OrderOfUnitAndStateMethods) {
  std::vector<std::string> log;
  FakeHostType type("fake", log);
  HostTypeContext context(*env_, "", /*is_corp_host=*/false);

  EXPECT_TRUE(type.RunStartHostHook(context));
  EXPECT_TRUE(type.RunStopHostHook(context));

  EXPECT_THAT(log, ElementsAre("fake.ValidateStartHostHookContext",
                               "fake.SetUpState", "fake.StartHostUnit",
                               "fake.StopHostUnit", "fake.CleanUpState"));
}

TEST_F(HostTypeTest, Hooks_StopAtFirstFailure) {
  std::vector<std::string> log;
  FakeHostType type("fake", log);
  HostTypeContext context(*env_, "", /*is_corp_host=*/false);

  type.set_fail_method("SetUpState");
  EXPECT_FALSE(type.RunStartHostHook(context));
  type.set_fail_method("StopHostUnit");
  EXPECT_FALSE(type.RunStopHostHook(context));

  EXPECT_THAT(log, ElementsAre("fake.ValidateStartHostHookContext",
                               "fake.SetUpState", "fake.StopHostUnit"));
}

TEST_F(HostTypeTest, GdmManagedStartHook_AlreadySetUp_OnlyStartsHostUnit) {
  env_->SetUnitActive(kMultiProcessUnit);
  env_->SetUnitEnabled(kMultiProcessUnit);

  EXPECT_TRUE(gdm_managed()->RunStartHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_THAT(env_->unit_operations(),
              ElementsAre(base::StrCat({"enable ", kMultiProcessUnit})));
  EXPECT_FALSE(base::PathExists(routing_config_path_));
}

TEST_F(HostTypeTest, IsUserNameSafeForUnitName) {
  EXPECT_TRUE(IsUserNameSafeForUnitName("alice"));
  EXPECT_TRUE(IsUserNameSafeForUnitName("Alice_B.c-1"));
  EXPECT_TRUE(IsUserNameSafeForUnitName("alice@example.com"));
  EXPECT_TRUE(IsUserNameSafeForUnitName("DOMAIN:alice"));
  EXPECT_TRUE(IsUserNameSafeForUnitName(std::string(200, 'a')));

  EXPECT_FALSE(IsUserNameSafeForUnitName(""));
  EXPECT_FALSE(IsUserNameSafeForUnitName("-alice"));
  EXPECT_FALSE(IsUserNameSafeForUnitName("user/name"));
  EXPECT_FALSE(IsUserNameSafeForUnitName("alice bob"));
  EXPECT_FALSE(IsUserNameSafeForUnitName("alice\n"));
  EXPECT_FALSE(IsUserNameSafeForUnitName("DOMAIN\\alice"));
  // systemctl treats these as glob patterns in unit names.
  EXPECT_FALSE(IsUserNameSafeForUnitName("*"));
  EXPECT_FALSE(IsUserNameSafeForUnitName("alice?"));
  EXPECT_FALSE(IsUserNameSafeForUnitName("[ab]"));
  // Not allowed in systemd unit names.
  EXPECT_FALSE(IsUserNameSafeForUnitName("alice$"));
  EXPECT_FALSE(IsUserNameSafeForUnitName("alice;bob"));
  EXPECT_FALSE(IsUserNameSafeForUnitName("alice'"));
  EXPECT_FALSE(IsUserNameSafeForUnitName("alice%"));
  EXPECT_FALSE(IsUserNameSafeForUnitName("al\u00efce"));
  // Too long for a unit name with the prefix and suffix.
  EXPECT_FALSE(IsUserNameSafeForUnitName(std::string(201, 'a')));
}

TEST_F(HostTypeTest, CheckLocalUserForHostTypeSetup_UserGiven_Succeeds) {
  EXPECT_THAT(
      CheckLocalUserForHostTypeSetup(*single_process(), nullptr, kUserName),
      HasValue());
  EXPECT_THAT(CheckLocalUserForHostTypeSetup(*gdm_managed(), single_process(),
                                             kUserName),
              HasValue());
  EXPECT_THAT(CheckLocalUserForHostTypeSetup(*gdm_managed(), gdm_managed(),
                                             "alice@example.com"),
              HasValue());
}

TEST_F(HostTypeTest,
       CheckLocalUserForHostTypeSetup_RequiredByTargetButMissing_Fails) {
  EXPECT_THAT(
      CheckLocalUserForHostTypeSetup(*single_process(), gdm_managed(), ""),
      ErrorIs("A local user is required, since the single-process host type "
              "needs one."));
}

TEST_F(HostTypeTest, CheckLocalUserForHostTypeSetup_NotRequired_Succeeds) {
  EXPECT_THAT(CheckLocalUserForHostTypeSetup(*gdm_managed(), nullptr, ""),
              HasValue());
  EXPECT_THAT(CheckLocalUserForHostTypeSetup(*gdm_managed(), gdm_managed(), ""),
              HasValue());
}

TEST_F(HostTypeTest,
       CheckLocalUserForHostTypeSetup_MissingWithSingleProcessCurrent_Fails) {
  EXPECT_THAT(
      CheckLocalUserForHostTypeSetup(*gdm_managed(), single_process(), ""),
      ErrorIs("A local user is required, since the configured single-process "
              "host belongs to a local user."));
}

TEST_F(HostTypeTest, CheckLocalUserForHostTypeSetup_UnsafeName_Fails) {
  // Also if the host type doesn't require a local user.
  EXPECT_THAT(
      CheckLocalUserForHostTypeSetup(*single_process(), nullptr, "user name"),
      ErrorIs("The username 'user name' is not supported."));
  EXPECT_THAT(
      CheckLocalUserForHostTypeSetup(*gdm_managed(), nullptr, "DOMAIN\\u"),
      ErrorIs(HasSubstr("is not supported")));
}

TEST_F(HostTypeTest, GdmManagedStopHook_SucceedsWithoutRoutingFile) {
  env_->SetUnitActive(kMultiProcessUnit);
  env_->SetUnitEnabled(kMultiProcessUnit);

  EXPECT_TRUE(gdm_managed()->RunStopHostHook(
      HostTypeContext(*env_, "", /*is_corp_host=*/false)));

  EXPECT_FALSE(env_->IsUnitActive(kMultiProcessUnit));
  EXPECT_FALSE(base::PathExists(routing_config_path_));
}

std::string SanitizeTestName(std::string_view name) {
  std::string result(name);
  std::ranges::replace(result, '-', '_');
  return result.empty() ? "empty" : result;
}

std::vector<std::string> GetAllHostTypeNames() {
  std::vector<std::string> names;
  for (const auto& [name, type] : HostType::GetHostTypes()) {
    names.emplace_back(name);
  }
  return names;
}

TEST_F(HostTypeTest, GetRunning_SingleProcess_NoRecord_ReturnsSingleProcess) {
  env_->SetListUnitsFails();
  env_->SetUnitActive(kMultiProcessUnit);

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/false, *env_),
              ValueIs(single_process()));
}

TEST_F(HostTypeTest, GetRunning_SingleProcess_ValidMultiProcessRecord_Ignored) {
  env_->SetListUnitsFails();
  WriteRecord(R"({"hostType": "auto-session"})");

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/false, *env_),
              ValueIs(single_process()));
}

TEST_F(HostTypeTest, GetRunning_SingleProcess_MalformedRecord_Ignored) {
  env_->SetListUnitsFails();
  WriteRecord("not json");

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/false, *env_),
              ValueIs(single_process()));
}

TEST_F(HostTypeTest, GetRunning_SingleProcess_InsecureRecord_Ignored) {
  env_->SetListUnitsFails();
  WriteFileWithMode(record_path_, R"({"hostType": "auto-session"})", 0666);

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/false, *env_),
              ValueIs(single_process()));
}

class GetRunningMultiProcessValidRecordTest
    : public HostTypeTest,
      public testing::WithParamInterface<const char*> {};

TEST_P(GetRunningMultiProcessValidRecordTest, ReturnsMatchingHostType) {
  const char* name = GetParam();
  env_->SetListUnitsFails();
  WriteRecord(base::StringPrintf(R"({"hostType": "%s"})", name));

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/true, *env_),
              ValueIs(HostType::Find(name)));
}

INSTANTIATE_TEST_SUITE_P(
    MultiProcessHostTypes,
    GetRunningMultiProcessValidRecordTest,
    testing::Values("auto-session", "x11", "custom", "gdm-managed"),
    [](const testing::TestParamInfo<const char*>& info) {
      return SanitizeTestName(info.param);
    });

TEST_F(HostTypeTest,
       GetRunning_MultiProcess_NoRecord_NoRoutingConfig_ReturnsGdmManaged) {
  env_->SetListUnitsFails();

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/true, *env_),
              ValueIs(gdm_managed()));
}

TEST_F(HostTypeTest,
       GetRunning_MultiProcess_NoRecord_WithRoutingConfig_ReturnsCustom) {
  env_->SetListUnitsFails();
  WriteRoutingConfig("{}");

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/true, *env_),
              ValueIs(custom()));
}

TEST_F(HostTypeTest,
       GetRunning_MultiProcess_MissingRecordDirectory_ReturnsGdmManaged) {
  FakeHostTypeEnvironment missing_dir_env(
      temp_dir_.GetPath().Append("missing").Append("session_routing.json"));
  missing_dir_env.SetListUnitsFails();

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/true, missing_dir_env),
              ValueIs(gdm_managed()));
}

TEST_F(HostTypeTest, GetRunning_MultiProcess_SingleProcessRecord_Fails) {
  WriteRecord(R"({"hostType": "single-process"})");

  EXPECT_THAT(
      HostType::GetRunning(/*multi_process=*/true, *env_),
      ErrorIs(AllOf(HasSubstr("Expected a multi-process host type"),
                    HasSubstr("single-process"), Not(HasSubstr("\n")))));
}

TEST_F(HostTypeTest, GetRunning_MultiProcess_MalformedRecord_Fails) {
  WriteRecord("not json");

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/true, *env_),
              ErrorIs(AllOf(HasSubstr("It is not a JSON dictionary."),
                            Not(HasSubstr("\n")))));
}

TEST_F(HostTypeTest, GetRunning_MultiProcess_UnknownHostTypeRecord_Fails) {
  WriteRecord(R"({"hostType": "unknown"})");

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/true, *env_),
              ErrorIs(AllOf(HasSubstr("Unknown host type 'unknown'"),
                            Not(HasSubstr("\n")))));
}

TEST_F(HostTypeTest, GetRunning_MultiProcess_InsecureRecord_Fails) {
  WriteFileWithMode(record_path_, R"({"hostType": "auto-session"})", 0666);

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/true, *env_),
              ErrorIs(AllOf(HasSubstr("Failed to read it securely"),
                            HasSubstr("is writable by group or others"),
                            Not(HasSubstr("\n")))));
}

TEST_F(HostTypeTest, GetRunning_MultiProcess_InsecureRecordDirectory_Fails) {
  // An insecure parent directory must fail even when host_type.json is absent,
  // rather than silently falling back to session_routing.json.
  base::FilePath insecure_dir = temp_dir_.GetPath().Append("insecure");
  ASSERT_TRUE(base::CreateDirectory(insecure_dir));
  ASSERT_TRUE(base::SetPosixFilePermissions(insecure_dir, 0777));
  FakeHostTypeEnvironment insecure_env(
      insecure_dir.Append("session_routing.json"));

  EXPECT_THAT(HostType::GetRunning(/*multi_process=*/true, insecure_env),
              ErrorIs(AllOf(HasSubstr("Failed to read it securely"),
                            HasSubstr("is writable by group or others"),
                            Not(HasSubstr("\n")))));
}

TEST_F(HostTypeTest, GetHostTypes_NonEmpty) {
  EXPECT_FALSE(HostType::GetHostTypes().empty());
}

class HostTypeAttributeTokenTest : public testing::TestWithParam<std::string> {
};

TEST_P(HostTypeAttributeTokenTest, NameIsValidAttributeToken) {
  const std::string& name = GetParam();
  EXPECT_FALSE(name.empty());
  EXPECT_FALSE(name.contains(','));
  EXPECT_FALSE(name.contains('='));
  const HostType* type = HostType::Find(name);
  ASSERT_NE(type, nullptr);
  EXPECT_EQ(type->name(), name);
}

INSTANTIATE_TEST_SUITE_P(AllHostTypes,
                         HostTypeAttributeTokenTest,
                         testing::ValuesIn(GetAllHostTypeNames()),
                         [](const testing::TestParamInfo<std::string>& info) {
                           return SanitizeTestName(info.param);
                         });

}  // namespace
}  // namespace remoting
