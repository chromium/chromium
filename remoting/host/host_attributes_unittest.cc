// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/host_attributes.h"

#include <algorithm>
#include <string>
#include <vector>

#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_LINUX)
#include <cstddef>
#include <optional>
#include <string_view>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "remoting/host/linux/host_types_test_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#endif  // BUILDFLAG(IS_LINUX)

namespace remoting {

// Ensures there is no DCHECK failure or crash in Register() and Callbacks.
TEST(HostAttributesTest, Sanity) {
  std::vector<std::string> result = GetHostAttributes();
  bool is_debug_build = std::ranges::contains(result, "Debug-Build");

#if defined(NDEBUG)
  ASSERT_FALSE(is_debug_build);
#else
  ASSERT_TRUE(is_debug_build);
#endif
}

TEST(HostAttributesTest, NoDuplicateOrInvalidKeys) {
  std::vector<std::string> results = GetHostAttributes();
  ASSERT_FALSE(results.empty());
  for (auto it = results.begin(); it != results.end(); ++it) {
    EXPECT_FALSE(it->empty());
    EXPECT_FALSE(it->contains(','));
    ASSERT_EQ(std::find(it + 1, results.end(), *it), results.end());
  }
}

#if BUILDFLAG(IS_LINUX)
class LinuxHostAttributesTest : public testing::Test {
 protected:
  void SetUp() override {
    ResetHostAttributesForTesting();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    routing_config_path_ = temp_dir_.GetPath().Append("session_routing.json");
    env_.emplace(routing_config_path_);
  }

  void TearDown() override { ResetHostAttributesForTesting(); }

  void WriteRecord(std::string_view content) {
    ASSERT_TRUE(base::WriteFile(env_->GetHostTypeRecordPath(), content));
    ASSERT_TRUE(
        base::SetPosixFilePermissions(env_->GetHostTypeRecordPath(), 0644));
  }

  void WriteRoutingConfig(std::string_view content) {
    ASSERT_TRUE(base::WriteFile(routing_config_path_, content));
    ASSERT_TRUE(base::SetPosixFilePermissions(routing_config_path_, 0644));
  }

  std::ptrdiff_t CountHostTypeAttributes(
      const std::vector<std::string>& attributes) {
    return std::ranges::count_if(attributes, [](const std::string& token) {
      return token.starts_with("HostType=");
    });
  }

  base::ScopedTempDir temp_dir_;
  base::FilePath routing_config_path_;
  std::optional<FakeHostTypeEnvironment> env_;
};

TEST_F(LinuxHostAttributesTest, UninitializedOmitsHostType) {
  // No HostType= token is emitted by default (e.g. It2Me or unset state).
  EXPECT_THAT(
      GetHostAttributes(),
      testing::Not(testing::Contains(testing::StartsWith("HostType="))));
}

TEST_F(LinuxHostAttributesTest, SingleProcessMode) {
  // Single-process mode reports single-process without reading host_type.json.
  InitializeMe2MeHostAttributesForTesting(/*multi_process=*/false, *env_);
  std::vector<std::string> results = GetHostAttributes();
  EXPECT_THAT(results, testing::Contains("HostType=single-process"));
  EXPECT_EQ(CountHostTypeAttributes(results), 1);
}

TEST_F(LinuxHostAttributesTest, MultiProcessValidRecord) {
  WriteRecord(R"({"hostType": "auto-session"})");
  InitializeMe2MeHostAttributesForTesting(/*multi_process=*/true, *env_);
  std::vector<std::string> results = GetHostAttributes();
  EXPECT_THAT(results, testing::Contains("HostType=auto-session"));
  EXPECT_EQ(CountHostTypeAttributes(results), 1);
  for (auto it = results.begin(); it != results.end(); ++it) {
    EXPECT_FALSE(it->empty());
    EXPECT_FALSE(it->contains(','));
    ASSERT_EQ(std::find(it + 1, results.end(), *it), results.end());
  }
}

TEST_F(LinuxHostAttributesTest, MultiProcessFallbackToCustom) {
  WriteRoutingConfig("{}");
  InitializeMe2MeHostAttributesForTesting(/*multi_process=*/true, *env_);
  std::vector<std::string> results = GetHostAttributes();
  EXPECT_THAT(results, testing::Contains("HostType=custom"));
  EXPECT_EQ(CountHostTypeAttributes(results), 1);
}

TEST_F(LinuxHostAttributesTest, MultiProcessReplacesCachedValue) {
  InitializeMe2MeHostAttributesForTesting(/*multi_process=*/false, *env_);
  ASSERT_THAT(GetHostAttributes(),
              testing::Contains("HostType=single-process"));

  WriteRecord(R"({"hostType": "auto-session"})");
  InitializeMe2MeHostAttributesForTesting(/*multi_process=*/true, *env_);
  std::vector<std::string> results = GetHostAttributes();
  EXPECT_THAT(results, testing::Contains("HostType=auto-session"));
  EXPECT_THAT(results,
              testing::Not(testing::Contains("HostType=single-process")));
  EXPECT_EQ(CountHostTypeAttributes(results), 1);
}

TEST_F(LinuxHostAttributesTest, MultiProcessInvalidRecordClearsPreviousValue) {
  WriteRecord(R"({"hostType": "auto-session"})");
  InitializeMe2MeHostAttributesForTesting(/*multi_process=*/true, *env_);
  ASSERT_THAT(GetHostAttributes(), testing::Contains("HostType=auto-session"));

  WriteRecord("not json");
  InitializeMe2MeHostAttributesForTesting(/*multi_process=*/true, *env_);
  EXPECT_THAT(
      GetHostAttributes(),
      testing::Not(testing::Contains(testing::StartsWith("HostType="))));
}

TEST_F(LinuxHostAttributesTest, ResetClearsHostType) {
  InitializeMe2MeHostAttributesForTesting(/*multi_process=*/false, *env_);
  ASSERT_THAT(GetHostAttributes(),
              testing::Contains("HostType=single-process"));

  ResetHostAttributesForTesting();
  EXPECT_THAT(
      GetHostAttributes(),
      testing::Not(testing::Contains(testing::StartsWith("HostType="))));
}
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace remoting
