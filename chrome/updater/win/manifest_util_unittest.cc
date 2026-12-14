// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/win/manifest_util.h"

#include <string>
#include <string_view>
#include <vector>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/updater/win/protocol_parser_xml.h"
#include "components/update_client/utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace updater {
namespace {

// The app that the tests install, the offline directory they install it from,
// and the manifest file name.
constexpr char kAppId[] = "{CDABE316-39CD-43BA-8440-6D1E0547AEE6}";
constexpr wchar_t kOfflineDirGuid[] = L"{7B3A5597-DDEA-409B-B900-4C3D2A94A75C}";
constexpr wchar_t kManifestFilename[] = L"OfflineManifest.gup";

// Expects every field of `install_info` to be empty.
void ExpectEmptyInstallInfo(const OfflineInstallInfo& install_info) {
  EXPECT_TRUE(install_info.requirements.platform.empty());
  EXPECT_TRUE(install_info.requirements.arch.empty());
  EXPECT_TRUE(install_info.requirements.min_os_version.empty());
  EXPECT_TRUE(install_info.installer_version.empty());
  EXPECT_TRUE(install_info.installer_path.empty());
  EXPECT_TRUE(install_info.install_args.empty());
  EXPECT_TRUE(install_info.install_data.empty());
}

// Returns an offline manifest for `kAppId` whose install action runs `run`.
std::string ManifestWithRun(std::string_view run) {
  return base::StrCat(
      {"<response protocol=\"3.0\">"
       " <app appid=\"",
       kAppId,
       "\" status=\"ok\">"
       "  <updatecheck status=\"ok\">"
       "   <manifest version=\"1.0\">"
       "    <actions>"
       "     <action event=\"install\" run=\"",
       run,
       "\"/>"
       "    </actions>"
       "   </manifest>"
       "  </updatecheck>"
       " </app>"
       "</response>"});
}

// Creates the offline directory for `kOfflineDirGuid`, with an empty app
// directory for `kAppId` in it, and deletes `DIR_EXE\Offline` when the test
// ends.
class ManifestUtilOfflineDirTest : public ::testing::Test {
 protected:
  void SetUp() override {
    base::FilePath exe_dir;
    ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &exe_dir));
    ASSERT_TRUE(scoped_offline_base_dir_.Set(exe_dir.Append(L"Offline")));
    offline_dir_ = scoped_offline_base_dir_.GetPath().Append(kOfflineDirGuid);
    offline_app_dir_ = offline_dir_.AppendUTF8(kAppId);
    // Removes files that an earlier run left behind if it didn't finish.
    ASSERT_TRUE(base::DeletePathRecursively(offline_dir_));
    ASSERT_TRUE(base::CreateDirectory(offline_app_dir_));
  }

  // Writes `contents` to the offline manifest.
  void WriteManifest(std::string_view contents) {
    ASSERT_TRUE(
        base::WriteFile(offline_dir_.Append(kManifestFilename), contents));
  }

  base::ScopedTempDir scoped_offline_base_dir_;
  base::FilePath offline_dir_;
  base::FilePath offline_app_dir_;
};

}  // namespace

TEST_F(ManifestUtilOfflineDirTest, ReadOfflineInstallInfo) {
  base::FilePath test_manifest;
  ASSERT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &test_manifest));
  test_manifest = test_manifest.Append(L"updater").Append(kManifestFilename);
  ASSERT_TRUE(base::PathExists(test_manifest));
  ASSERT_TRUE(
      base::CopyFile(test_manifest, offline_dir_.Append(kManifestFilename)));

  const base::FilePath expected_installer_path =
      offline_app_dir_.Append(L"my_installer.exe");
  ASSERT_TRUE(
      base::WriteFile(expected_installer_path, "Test Executable Contents"));

  const OfflineInstallInfo install_info =
      ReadOfflineInstallInfo(kOfflineDirGuid, kAppId, "verboselogging");
  EXPECT_EQ(install_info.installer_version, "1.2.3.4");
  EXPECT_EQ(install_info.installer_path, expected_installer_path);
  EXPECT_EQ(install_info.install_args, "-baz");
  EXPECT_EQ(install_info.install_data,
            "{\n"
            "        \"distribution\": {\n"
            "          \"verbose_logging\": true\n"
            "        }\n"
            "      }");

  const base::FilePath expected_installer_path_v2 =
      offline_app_dir_.Append(L"random_named_my_installer.exe");
  ASSERT_TRUE(base::Move(expected_installer_path, expected_installer_path_v2));

  const OfflineInstallInfo install_info_v2 =
      ReadOfflineInstallInfo(kOfflineDirGuid, kAppId, "verboselogging");
  EXPECT_EQ(install_info_v2.installer_version, "1.2.3.4");
  EXPECT_EQ(install_info_v2.installer_path, expected_installer_path_v2);
  EXPECT_EQ(install_info_v2.install_args, "-baz");
  EXPECT_EQ(install_info_v2.install_data,
            "{\n"
            "        \"distribution\": {\n"
            "          \"verbose_logging\": true\n"
            "        }\n"
            "      }");
}

TEST_F(ManifestUtilOfflineDirTest, ReadOfflineInstallInfoUnsafePath) {
  ASSERT_NO_FATAL_FAILURE(WriteManifest(
      "<response protocol=\"3.0\">"
      " <app appid=\"{CDABE316-39CD-43BA-8440-6D1E0547AEE6}\" status=\"ok\">"
      "  <updatecheck status=\"ok\">"
      "   <manifest version=\"1.0\">"
      "    <actions>"
      "     <action event=\"install\" run=\"..\\..\\payload.exe\"/>"
      "    </actions>"
      "   </manifest>"
      "  </updatecheck>"
      " </app>"
      "</response>"));

  const OfflineInstallInfo install_info =
      ReadOfflineInstallInfo(kOfflineDirGuid, kAppId, "verboselogging");

  // Rejects the traversal path, so `installer_path` is empty.
  EXPECT_TRUE(install_info.installer_path.empty());
}

TEST_F(ManifestUtilOfflineDirTest, ReadOfflineInstallInfoRunNotAFile) {
  ASSERT_TRUE(base::CreateDirectory(offline_app_dir_.Append(L"subdir")));
  const base::FilePath installer_path =
      offline_app_dir_.Append(L"installer.exe");
  ASSERT_TRUE(base::WriteFile(installer_path, "Test Executable Contents"));

  {
    SCOPED_TRACE("No install action, so `run` is empty.");
    ASSERT_NO_FATAL_FAILURE(WriteManifest(
        "<response protocol=\"3.0\">"
        " <app appid=\"{CDABE316-39CD-43BA-8440-6D1E0547AEE6}\" status=\"ok\">"
        "  <updatecheck status=\"ok\"/>"
        " </app>"
        "</response>"));
    EXPECT_EQ(ReadOfflineInstallInfo(kOfflineDirGuid, kAppId,
                                     /*install_data_index=*/{})
                  .installer_path,
              installer_path);
  }
  {
    SCOPED_TRACE("`run` names a directory.");
    ASSERT_NO_FATAL_FAILURE(WriteManifest(ManifestWithRun("subdir")));
    EXPECT_EQ(ReadOfflineInstallInfo(kOfflineDirGuid, kAppId,
                                     /*install_data_index=*/{})
                  .installer_path,
              installer_path);
  }
}

TEST_F(ManifestUtilOfflineDirTest, ReadOfflineInstallInfoNoFilesInAppDir) {
  const base::FilePath subdir = offline_app_dir_.Append(L"subdir");
  ASSERT_TRUE(base::CreateDirectory(subdir));
  const base::FilePath installer_path = subdir.Append(L"setup.exe");
  ASSERT_TRUE(base::WriteFile(installer_path, "Test Executable Contents"));

  {
    SCOPED_TRACE("`run` names a file in a subdirectory.");
    ASSERT_NO_FATAL_FAILURE(
        WriteManifest(ManifestWithRun("subdir\\setup.exe")));
    EXPECT_EQ(ReadOfflineInstallInfo(kOfflineDirGuid, kAppId,
                                     /*install_data_index=*/{})
                  .installer_path,
              installer_path);
  }
  {
    SCOPED_TRACE("`run` names a subdirectory, and no file is the fallback.");
    ASSERT_NO_FATAL_FAILURE(WriteManifest(ManifestWithRun("subdir")));
    EXPECT_TRUE(ReadOfflineInstallInfo(kOfflineDirGuid, kAppId,
                                       /*install_data_index=*/{})
                    .installer_path.empty());
  }
}

TEST(ManifestUtil, ReadOfflineInstallInfoInvalidOfflineDir) {
  {
    SCOPED_TRACE("Empty offline directory.");
    ExpectEmptyInstallInfo(
        ReadOfflineInstallInfo(L"", kAppId, "verboselogging"));
  }
  {
    SCOPED_TRACE("Offline directory is not a GUID.");
    ExpectEmptyInstallInfo(
        ReadOfflineInstallInfo(L"Offline", kAppId, "verboselogging"));
  }
}

TEST_F(ManifestUtilOfflineDirTest, ReadOfflineInstallInfoNoManifest) {
  ExpectEmptyInstallInfo(
      ReadOfflineInstallInfo(kOfflineDirGuid, kAppId, "verboselogging"));
}

TEST_F(ManifestUtilOfflineDirTest, ReadOfflineInstallInfoValues) {
  const base::FilePath installer_path =
      offline_app_dir_.Append(L"installer.exe");
  ASSERT_TRUE(base::WriteFile(installer_path, "Test Executable Contents"));
  ASSERT_NO_FATAL_FAILURE(WriteManifest(
      "<response protocol=\"3.0\">"
      " <systemrequirements platform=\"win\" arch=\"x64\""
      "  min_os_version=\"6.1\"/>"
      " <app appid=\"{CDABE316-39CD-43BA-8440-6D1E0547AEE6}\" status=\"ok\">"
      "  <updatecheck status=\"ok\">"
      "   <manifest version=\"1.0\">"
      "    <actions>"
      "     <action event=\"install\" run=\"installer.exe\" "
      "arguments=\"-foo\"/>"
      "    </actions>"
      "   </manifest>"
      "  </updatecheck>"
      "  <data index=\"verboselogging\" name=\"install\" "
      "status=\"ok\">data</data>"
      " </app>"
      "</response>"));

  {
    SCOPED_TRACE("All values present.");
    const OfflineInstallInfo install_info =
        ReadOfflineInstallInfo(kOfflineDirGuid, kAppId, "verboselogging");
    EXPECT_EQ(install_info.requirements.platform, "win");
    EXPECT_EQ(install_info.requirements.arch, "x64");
    EXPECT_EQ(install_info.requirements.min_os_version, "6.1");
    EXPECT_EQ(install_info.installer_version, "1.0");
    EXPECT_EQ(install_info.installer_path, installer_path);
    EXPECT_EQ(install_info.install_args, "-foo");
    EXPECT_EQ(install_info.install_data, "data");
  }
  {
    SCOPED_TRACE("App not in the manifest.");
    const OfflineInstallInfo install_info = ReadOfflineInstallInfo(
        kOfflineDirGuid, "{00000000-0000-0000-0000-000000000000}",
        "verboselogging");
    EXPECT_EQ(install_info.requirements.platform, "win");
    EXPECT_EQ(install_info.requirements.arch, "x64");
    EXPECT_EQ(install_info.requirements.min_os_version, "6.1");
    EXPECT_TRUE(install_info.installer_version.empty());
    EXPECT_TRUE(install_info.installer_path.empty());
    EXPECT_TRUE(install_info.install_args.empty());
    EXPECT_TRUE(install_info.install_data.empty());
  }
  {
    SCOPED_TRACE("Install data index not in the manifest.");
    const OfflineInstallInfo install_info =
        ReadOfflineInstallInfo(kOfflineDirGuid, kAppId, "unknown");
    EXPECT_EQ(install_info.installer_version, "1.0");
    EXPECT_EQ(install_info.installer_path, installer_path);
    EXPECT_EQ(install_info.install_args, "-foo");
    EXPECT_TRUE(install_info.install_data.empty());
  }
  {
    SCOPED_TRACE("Empty install data index.");
    const OfflineInstallInfo install_info =
        ReadOfflineInstallInfo(kOfflineDirGuid, kAppId, {});
    EXPECT_EQ(install_info.installer_path, installer_path);
    EXPECT_TRUE(install_info.install_data.empty());
  }
}

struct ManifestUtilIsArchitectureSupportedTestCase {
  const std::string current_architecture;
  const std::string arch;
  const bool expected_result;
};

class ManifestUtilIsArchitectureSupportedTest
    : public ::testing::TestWithParam<
          ManifestUtilIsArchitectureSupportedTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    ManifestUtilIsArchitectureSupportedTestCases,
    ManifestUtilIsArchitectureSupportedTest,
    ::testing::ValuesIn([] {
      std::vector<ManifestUtilIsArchitectureSupportedTestCase> test_cases;
      for (const std::string current_architecture :
           {update_client::kArchIntel, update_client::kArchAmd64,
            update_client::kArchArm64}) {
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch = "",
                              .expected_result = true});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch = "unknown",
                              .expected_result = false});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch = "x86",
                              .expected_result = true});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch = "x64",
                              .expected_result = current_architecture ==
                                                 update_client::kArchAmd64});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch = "x86_64",
                              .expected_result = current_architecture ==
                                                 update_client::kArchAmd64});
      }
      return test_cases;
    }()));

TEST_P(ManifestUtilIsArchitectureSupportedTest, TestCases) {
  EXPECT_EQ(
      IsArchitectureSupported(GetParam().arch, GetParam().current_architecture),
      GetParam().expected_result)
      << GetParam().arch << ": " << GetParam().current_architecture << ": "
      << GetParam().expected_result;
}

TEST(ManifestUtil, IsPlatformCompatible) {
  EXPECT_TRUE(IsPlatformCompatible({}));
  EXPECT_TRUE(IsPlatformCompatible("win"));
  EXPECT_TRUE(IsPlatformCompatible("WIN"));
  EXPECT_FALSE(IsPlatformCompatible("mac"));
}

struct ManifestUtilIsArchitectureCompatibleTestCase {
  const std::string current_architecture;
  const std::string arch_list;
  const bool expected_result;
};

class ManifestUtilIsArchitectureCompatibleTest
    : public ::testing::TestWithParam<
          ManifestUtilIsArchitectureCompatibleTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    ManifestUtilIsArchitectureCompatibleTestCases,
    ManifestUtilIsArchitectureCompatibleTest,
    ::testing::ValuesIn([] {
      std::vector<ManifestUtilIsArchitectureCompatibleTestCase> test_cases;
      for (const std::string current_architecture :
           {update_client::kArchIntel, update_client::kArchAmd64,
            update_client::kArchArm64}) {
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "",
                              .expected_result = true});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "unknown",
                              .expected_result = false});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "x86",
                              .expected_result = true});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "x64",
                              .expected_result = current_architecture ==
                                                 update_client::kArchAmd64});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "-x64",
                              .expected_result = current_architecture !=
                                                 update_client::kArchAmd64});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "-x86_64",
                              .expected_result = current_architecture !=
                                                 update_client::kArchAmd64});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "-x86",
                              .expected_result = current_architecture !=
                                                 update_client::kArchIntel});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "x86,-x64",
                              .expected_result = current_architecture !=
                                                 update_client::kArchAmd64});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "x86,x64,-arm64",
                              .expected_result = current_architecture !=
                                                 update_client::kArchArm64});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = " x86 , -arm64 ",
                              .expected_result = current_architecture !=
                                                 update_client::kArchArm64});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = " x86 , -x64 ",
                              .expected_result = current_architecture !=
                                                 update_client::kArchAmd64});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = ",,unknown,",
                              .expected_result = false});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = " , ",
                              .expected_result = true});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "-",
                              .expected_result = true});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "-,unknown",
                              .expected_result = false});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "unknown,x86",
                              .expected_result = true});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "-x64,x86",
                              .expected_result = current_architecture !=
                                                 update_client::kArchAmd64});
        test_cases.push_back({.current_architecture = current_architecture,
                              .arch_list = "--x64",
                              .expected_result = true});
      }
      return test_cases;
    }()));

TEST_P(ManifestUtilIsArchitectureCompatibleTest, TestCases) {
  EXPECT_EQ(IsArchitectureCompatible(GetParam().arch_list,
                                     GetParam().current_architecture),
            GetParam().expected_result)
      << GetParam().arch_list << ": " << GetParam().current_architecture << ": "
      << GetParam().expected_result;
}

TEST(ManifestUtil, IsOSVersionCompatible) {
  EXPECT_TRUE(IsOSVersionCompatible({}));
  EXPECT_TRUE(IsOSVersionCompatible("6.0"));
  EXPECT_FALSE(IsOSVersionCompatible("60.0"));
  EXPECT_TRUE(IsOSVersionCompatible("0.1"));
  EXPECT_FALSE(IsOSVersionCompatible("foobar"));
}

struct ManifestUtilIsOsSupportedTestCase {
  const std::string platform;
  const std::string arch_list;
  const std::string min_os_version;
  const bool expected_result;
};

class ManifestUtilIsOsSupportedTest
    : public ::testing::TestWithParam<ManifestUtilIsOsSupportedTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    ManifestUtilIsOsSupportedTestCases,
    ManifestUtilIsOsSupportedTest,
    ::testing::ValuesIn(std::vector<ManifestUtilIsOsSupportedTestCase>{
        {.platform = "win",
         .arch_list = "x86",
         .min_os_version = "6.0",
         .expected_result = true},
        {.platform = "mac",
         .arch_list = "x86",
         .min_os_version = "6.0",
         .expected_result = false},
        {.platform = "win",
         .arch_list = "unknown",
         .min_os_version = "6.0",
         .expected_result = false},
        {.platform = "win",
         .arch_list = "x64",
         .min_os_version = "6.0",
         .expected_result = update_client::GetArchitecture() ==
                            update_client::kArchAmd64},
        {.platform = "win",
         .arch_list = "-x64",
         .min_os_version = "6.0",
         .expected_result = update_client::GetArchitecture() !=
                            update_client::kArchAmd64},
        {.platform = "win",
         .arch_list = "x86,-x64",
         .min_os_version = "6.0",
         .expected_result = update_client::GetArchitecture() !=
                            update_client::kArchAmd64},
        {.platform = "win",
         .arch_list = "x86,x64,-arm64",
         .min_os_version = "6.0",
         .expected_result = update_client::GetArchitecture() !=
                            update_client::kArchArm64},
        {.platform = "win",
         .arch_list = "x86",
         .min_os_version = "60.0",
         .expected_result = false},
        {.platform = "win",
         .arch_list = "x86",
         .min_os_version = "0.01",
         .expected_result = true},
    }));

TEST_P(ManifestUtilIsOsSupportedTest, TestCases) {
  EXPECT_EQ(IsOsSupported({.platform = GetParam().platform,
                           .arch = GetParam().arch_list,
                           .min_os_version = GetParam().min_os_version}),
            GetParam().expected_result)
      << GetParam().platform << ": " << GetParam().arch_list << ": "
      << GetParam().min_os_version << ": " << update_client::GetArchitecture()
      << ": " << GetParam().expected_result;
}

}  // namespace updater
