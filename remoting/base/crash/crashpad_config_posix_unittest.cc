// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_config_posix.h"

#include <stddef.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <optional>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {
namespace {

constexpr char kTestConfigFileName[] = "crashpad.json";
constexpr char kValidOverrideConfigJson[] =
    R"({"upload_url": "https://clients2.google.com/cr/staging_report", )"
    R"("disable_rate_limit": true})";

struct NamedStringParam {
  const char* name;
  std::string_view value;
};

struct NamedModeParam {
  const char* name;
  int mode;
};

struct PartialConfigParam {
  const char* name;
  std::string_view json;
  std::optional<std::string_view> expected_upload_url;
  bool expected_disable_rate_limit;
};

}  // namespace

class CrashpadConfigPosixTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    ASSERT_TRUE(base::SetPosixFilePermissions(temp_dir_.GetPath(), 0755));
    config_path_ = temp_dir_.GetPath().Append(kTestConfigFileName);
    uid_ = geteuid();
  }

  void WriteConfigFile(std::string_view content, int mode = 0644) {
    ASSERT_TRUE(base::WriteFile(config_path_, content));
    ASSERT_TRUE(base::SetPosixFilePermissions(config_path_, mode));
  }

  CrashpadConfig ReadConfig() {
    return ReadCrashpadConfigFile(config_path_, uid_);
  }

  base::ScopedTempDir temp_dir_;
  base::FilePath config_path_;
  uid_t uid_ = 0;
};

TEST_F(CrashpadConfigPosixTest, AbsentFileReturnsDefaults) {
  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, AbsentParentDirectoryReturnsDefaults) {
  CrashpadConfig config = ReadCrashpadConfigFile(
      temp_dir_.GetPath().Append("missing").Append(kTestConfigFileName), uid_);
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, ValidStagingUrlAndRateLimitOverrides) {
  ASSERT_NO_FATAL_FAILURE(WriteConfigFile(kValidOverrideConfigJson));
  CrashpadConfig config = ReadConfig();
  EXPECT_EQ(config.upload_url, "https://clients2.google.com/cr/staging_report");
  EXPECT_TRUE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, ExplicitDisableRateLimitFalse) {
  ASSERT_NO_FATAL_FAILURE(WriteConfigFile(
      R"({"upload_url": "https://clients2.google.com/cr/staging_report", )"
      R"("disable_rate_limit": false})"));
  CrashpadConfig config = ReadConfig();
  EXPECT_EQ(config.upload_url, "https://clients2.google.com/cr/staging_report");
  EXPECT_FALSE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, WrongValueTypesIgnored) {
  ASSERT_NO_FATAL_FAILURE(
      WriteConfigFile(R"({"upload_url": 123, "disable_rate_limit": "true"})"));
  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, SymlinkParentDirectoryRejected) {
  base::FilePath real_dir = temp_dir_.GetPath().Append("real");
  ASSERT_TRUE(base::CreateDirectory(real_dir));
  ASSERT_TRUE(base::SetPosixFilePermissions(real_dir, 0755));
  base::FilePath real_file = real_dir.Append(kTestConfigFileName);
  ASSERT_TRUE(base::WriteFile(real_file, kValidOverrideConfigJson));
  ASSERT_TRUE(base::SetPosixFilePermissions(real_file, 0644));

  base::FilePath link_dir = temp_dir_.GetPath().Append("link_dir");
  ASSERT_TRUE(base::CreateSymbolicLink(real_dir, link_dir));

  CrashpadConfig config =
      ReadCrashpadConfigFile(link_dir.Append(kTestConfigFileName), uid_);
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, UnexpectedOwnerUidRejected) {
  // Note: this fails the parent-directory owner check in `ReadSecureFile()`,
  // since unprivileged tests cannot chown the file separately from its
  // directory.
  ASSERT_NO_FATAL_FAILURE(WriteConfigFile(kValidOverrideConfigJson));
  CrashpadConfig config = ReadCrashpadConfigFile(config_path_, uid_ + 1);
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, SymlinkFileRejected) {
  base::FilePath target_path = temp_dir_.GetPath().Append("target.json");
  ASSERT_TRUE(base::WriteFile(target_path, kValidOverrideConfigJson));
  ASSERT_TRUE(base::SetPosixFilePermissions(target_path, 0644));
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, config_path_));

  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, UnreadableFileRejected) {
  if (uid_ == 0) {
    GTEST_SKIP() << "Root bypasses mode 0000 read permission checks.";
  }
  ASSERT_NO_FATAL_FAILURE(WriteConfigFile(kValidOverrideConfigJson, 0000));
  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, MalformedJsonRejected) {
  ASSERT_NO_FATAL_FAILURE(WriteConfigFile("{not-valid-json"));
  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, AcceptsConfigAtExactMaxSize) {
  constexpr std::string_view kPrefix =
      R"({"upload_url": "https://clients2.google.com/cr/staging_report", )"
      R"("pad": ")";
  constexpr std::string_view kSuffix = R"("})";
  const size_t pad_bytes =
      kMaxCrashpadConfigBytes - kPrefix.size() - kSuffix.size();
  const std::string exact_max_json =
      std::string(kPrefix) + std::string(pad_bytes, 'a') + std::string(kSuffix);
  ASSERT_EQ(exact_max_json.size(), kMaxCrashpadConfigBytes);

  ASSERT_NO_FATAL_FAILURE(WriteConfigFile(exact_max_json));
  CrashpadConfig config = ReadConfig();
  EXPECT_EQ(config.upload_url, "https://clients2.google.com/cr/staging_report");
}

TEST_F(CrashpadConfigPosixTest, RejectsOversizedConfig) {
  constexpr std::string_view kPrefix =
      R"({"upload_url": "https://clients2.google.com/cr/staging_report", )"
      R"("pad": ")";
  constexpr std::string_view kSuffix = R"("})";
  const size_t pad_bytes =
      kMaxCrashpadConfigBytes - kPrefix.size() - kSuffix.size() + 1;
  const std::string oversized_json =
      std::string(kPrefix) + std::string(pad_bytes, 'a') + std::string(kSuffix);
  ASSERT_EQ(oversized_json.size(), kMaxCrashpadConfigBytes + 1);

  ASSERT_NO_FATAL_FAILURE(WriteConfigFile(oversized_json));
  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, DirectoryConfigPathRejected) {
  ASSERT_TRUE(base::CreateDirectory(config_path_));
  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

TEST_F(CrashpadConfigPosixTest, FifoConfigPathRejectedWithoutBlocking) {
  ASSERT_EQ(mkfifo(config_path_.value().c_str(), 0644), 0);
  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

class CrashpadConfigPosixValidLoopbackUrlTest
    : public CrashpadConfigPosixTest,
      public testing::WithParamInterface<NamedStringParam> {};

TEST_P(CrashpadConfigPosixValidLoopbackUrlTest, AcceptsLoopbackHttpUrl) {
  base::DictValue dict;
  dict.Set(kCrashpadUploadUrlKey, GetParam().value);
  std::string json;
  ASSERT_TRUE(base::JSONWriter::Write(dict, &json));
  ASSERT_NO_FATAL_FAILURE(WriteConfigFile(json));

  CrashpadConfig config = ReadConfig();
  EXPECT_EQ(config.upload_url, GetParam().value);
  EXPECT_FALSE(config.disable_rate_limit);
}

INSTANTIATE_TEST_SUITE_P(
    LoopbackUrls,
    CrashpadConfigPosixValidLoopbackUrlTest,
    testing::Values(
        NamedStringParam{"Ipv4Loopback", "http://127.0.0.1:8080/cr/report"},
        NamedStringParam{"Localhost", "http://localhost:9000/cr/report"}),
    [](const testing::TestParamInfo<NamedStringParam>& info) {
      return info.param.name;
    });

class CrashpadConfigPosixInvalidUrlTest
    : public CrashpadConfigPosixTest,
      public testing::WithParamInterface<NamedStringParam> {};

TEST_P(CrashpadConfigPosixInvalidUrlTest, IgnoresInvalidUploadUrl) {
  // Full URL validation matrix is covered by
  // CrashpadDatabaseManagerTest.IsValidCrashpadUploadUrlOverride.
  base::DictValue dict;
  dict.Set(kCrashpadUploadUrlKey, GetParam().value);
  std::string json;
  ASSERT_TRUE(base::JSONWriter::Write(dict, &json));
  ASSERT_NO_FATAL_FAILURE(WriteConfigFile(json));

  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
}

INSTANTIATE_TEST_SUITE_P(
    InvalidUrls,
    CrashpadConfigPosixInvalidUrlTest,
    testing::Values(
        NamedStringParam{"Empty", ""},
        NamedStringParam{"NonLoopbackHttp", "http://example.com/cr/report"},
        NamedStringParam{"WithFragment",
                         "https://clients2.google.com/cr/report#frag"}),
    [](const testing::TestParamInfo<NamedStringParam>& info) {
      return info.param.name;
    });

class CrashpadConfigPosixPartialConfigTest
    : public CrashpadConfigPosixTest,
      public testing::WithParamInterface<PartialConfigParam> {};

TEST_P(CrashpadConfigPosixPartialConfigTest, PreservesValidFields) {
  const auto& param = GetParam();
  ASSERT_NO_FATAL_FAILURE(WriteConfigFile(param.json));

  CrashpadConfig config = ReadConfig();
  EXPECT_EQ(config.upload_url, param.expected_upload_url);
  EXPECT_EQ(config.disable_rate_limit, param.expected_disable_rate_limit);
}

INSTANTIATE_TEST_SUITE_P(
    PartialConfigs,
    CrashpadConfigPosixPartialConfigTest,
    testing::Values(
        PartialConfigParam{
            "InvalidUploadUrlKeepsRateLimit",
            R"({"upload_url": "http://example.com/cr/report", )"
            R"("disable_rate_limit": true})",
            std::nullopt,
            true,
        },
        PartialConfigParam{
            "WrongTypedUploadUrlKeepsRateLimit",
            R"({"upload_url": 123, "disable_rate_limit": true})",
            std::nullopt,
            true,
        },
        PartialConfigParam{
            "WrongTypedRateLimitKeepsUploadUrl",
            R"({"upload_url": "https://clients2.google.com/cr/staging_report", )"
            R"("disable_rate_limit": "true"})",
            "https://clients2.google.com/cr/staging_report",
            false,
        },
        PartialConfigParam{
            "UnknownKeyIgnoredWithValidOverrides",
            R"({"upload_url": "https://clients2.google.com/cr/staging_report", )"
            R"("disable_rate_limit": true, "UploadUrl": "ignored"})",
            "https://clients2.google.com/cr/staging_report",
            true,
        }),
    [](const testing::TestParamInfo<PartialConfigParam>& info) {
      return info.param.name;
    });

class CrashpadConfigPosixInsecureFileModeTest
    : public CrashpadConfigPosixTest,
      public testing::WithParamInterface<NamedModeParam> {};

TEST_P(CrashpadConfigPosixInsecureFileModeTest, RejectsInsecureFileMode) {
  ASSERT_NO_FATAL_FAILURE(
      WriteConfigFile(kValidOverrideConfigJson, GetParam().mode));
  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

INSTANTIATE_TEST_SUITE_P(
    InsecureFileModes,
    CrashpadConfigPosixInsecureFileModeTest,
    testing::Values(NamedModeParam{"GroupWritable0664", 0664},
                    NamedModeParam{"WorldWritable0646", 0646},
                    NamedModeParam{"GroupAndWorldWritable0666", 0666}),
    [](const testing::TestParamInfo<NamedModeParam>& info) {
      return info.param.name;
    });

class CrashpadConfigPosixInsecureParentDirModeTest
    : public CrashpadConfigPosixTest,
      public testing::WithParamInterface<NamedModeParam> {};

TEST_P(CrashpadConfigPosixInsecureParentDirModeTest,
       RejectsInsecureParentDirMode) {
  ASSERT_NO_FATAL_FAILURE(WriteConfigFile(kValidOverrideConfigJson, 0644));
  ASSERT_TRUE(
      base::SetPosixFilePermissions(temp_dir_.GetPath(), GetParam().mode));

  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);

  ASSERT_TRUE(base::SetPosixFilePermissions(temp_dir_.GetPath(), 0755));
}

INSTANTIATE_TEST_SUITE_P(
    InsecureParentDirModes,
    CrashpadConfigPosixInsecureParentDirModeTest,
    testing::Values(NamedModeParam{"GroupWritable0775", 0775},
                    NamedModeParam{"WorldWritable0757", 0757}),
    [](const testing::TestParamInfo<NamedModeParam>& info) {
      return info.param.name;
    });

class CrashpadConfigPosixNonDictJsonTest
    : public CrashpadConfigPosixTest,
      public testing::WithParamInterface<NamedStringParam> {};

TEST_P(CrashpadConfigPosixNonDictJsonTest, RejectsNonDictJsonRoot) {
  ASSERT_NO_FATAL_FAILURE(WriteConfigFile(GetParam().value));
  CrashpadConfig config = ReadConfig();
  EXPECT_FALSE(config.upload_url.has_value());
  EXPECT_FALSE(config.disable_rate_limit);
}

INSTANTIATE_TEST_SUITE_P(
    NonDictJsonRoots,
    CrashpadConfigPosixNonDictJsonTest,
    testing::Values(NamedStringParam{"JsonArray", "[]"},
                    NamedStringParam{"JsonString", R"("string")"},
                    NamedStringParam{"JsonNumber", "123"}),
    [](const testing::TestParamInfo<NamedStringParam>& info) {
      return info.param.name;
    });

}  // namespace remoting
