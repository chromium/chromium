// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/root_home_env_linux.h"

#include <sys/types.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/location.h"
#include "base/strings/cstring_view.h"
#include "base/types/expected.h"
#include "remoting/base/loggable.h"
#include "remoting/base/passwd_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {
namespace {

class FakeEnvironment : public base::Environment {
 public:
  std::optional<std::string> GetVar(base::cstring_view variable_name) override {
    auto it = vars_.find(std::string_view(variable_name));
    if (it == vars_.end()) {
      return std::nullopt;
    }
    return it->second;
  }

  bool SetVar(base::cstring_view variable_name,
              const std::string& new_value) override {
    if (fail_set_var_) {
      return false;
    }
    vars_.insert_or_assign(std::string(variable_name), new_value);
    return true;
  }

  bool UnSetVar(base::cstring_view variable_name) override {
    if (fail_unset_var_key_.has_value() &&
        *fail_unset_var_key_ == std::string_view(variable_name)) {
      return false;
    }
    vars_.erase(std::string(variable_name));
    return true;
  }

  std::vector<std::string> GetAllVars() override {
    std::vector<std::string> result;
    result.reserve(vars_.size());
    for (const auto& [key, value] : vars_) {
      result.push_back(key + "=" + value);
    }
    return result;
  }

  void SetFailSetVar(bool fail) { fail_set_var_ = fail; }
  void SetFailUnSetVarKey(std::string key) {
    fail_unset_var_key_ = std::move(key);
  }

 private:
  base::EnvironmentMap vars_;
  bool fail_set_var_ = false;
  std::optional<std::string> fail_unset_var_key_;
};

PasswdUserInfo MakeRootPasswdInfo(base::FilePath home_dir, uid_t uid = 0) {
  PasswdUserInfo info;
  info.username = "root";
  info.uid = uid;
  info.gid = uid;
  info.home_dir = std::move(home_dir);
  return info;
}

TEST(EnsureSafeRootHomeEnvironmentTest,
     UnsetHome_UsesPasswdHomeAndUnsetsXdgDataHome) {
  FakeEnvironment env;
  ASSERT_TRUE(env.SetVar("XDG_DATA_HOME", "/tmp/xdg"));
  ASSERT_TRUE(env.SetVar("xdg_data_home", "/tmp/xdg2"));
  EXPECT_TRUE(EnsureSafeRootHomeEnvironmentForTesting(
      &env, []() -> base::expected<PasswdUserInfo, Loggable> {
        return MakeRootPasswdInfo(base::FilePath("/var/root"));
      }));
  EXPECT_EQ(env.GetVar(base::env_vars::kHome), "/var/root");
  EXPECT_EQ(env.GetVar("XDG_DATA_HOME"), std::nullopt);
  EXPECT_EQ(env.GetVar("xdg_data_home"), std::nullopt);
}

TEST(EnsureSafeRootHomeEnvironmentTest,
     RootUser_PasswdLookupErrorFallsBackToDevNull) {
  FakeEnvironment env;
  ASSERT_TRUE(env.SetVar(base::env_vars::kHome, "/tmp"));
  ASSERT_TRUE(env.SetVar("XDG_DATA_HOME", "/tmp/xdg"));
  ASSERT_TRUE(env.SetVar("xdg_data_home", "/tmp/xdg2"));
  EXPECT_TRUE(EnsureSafeRootHomeEnvironmentForTesting(
      &env, []() -> base::expected<PasswdUserInfo, Loggable> {
        return base::unexpected(Loggable(FROM_HERE, "lookup failed"));
      }));
  EXPECT_EQ(env.GetVar(base::env_vars::kHome), "/dev/null");
  EXPECT_EQ(env.GetVar("XDG_DATA_HOME"), std::nullopt);
  EXPECT_EQ(env.GetVar("xdg_data_home"), std::nullopt);
}

TEST(EnsureSafeRootHomeEnvironmentTest,
     RootUser_NonZeroPasswdUidFallsBackToDevNull) {
  FakeEnvironment env;
  ASSERT_TRUE(env.SetVar(base::env_vars::kHome, "/tmp"));
  EXPECT_TRUE(EnsureSafeRootHomeEnvironmentForTesting(
      &env, []() -> base::expected<PasswdUserInfo, Loggable> {
        return MakeRootPasswdInfo(base::FilePath("/root"), /*uid=*/1000);
      }));
  EXPECT_EQ(env.GetVar(base::env_vars::kHome), "/dev/null");
}

TEST(EnsureSafeRootHomeEnvironmentTest, RootUser_SetVarFailureReturnsFalse) {
  FakeEnvironment env;
  env.SetFailSetVar(true);
  EXPECT_FALSE(EnsureSafeRootHomeEnvironmentForTesting(
      &env, []() -> base::expected<PasswdUserInfo, Loggable> {
        return MakeRootPasswdInfo(base::FilePath("/root"));
      }));
}

TEST(EnsureSafeRootHomeEnvironmentTest,
     RootUser_UnSetUpperXdgDataHomeFailureReturnsFalse) {
  FakeEnvironment env;
  env.SetFailUnSetVarKey("XDG_DATA_HOME");
  EXPECT_FALSE(EnsureSafeRootHomeEnvironmentForTesting(
      &env, []() -> base::expected<PasswdUserInfo, Loggable> {
        return MakeRootPasswdInfo(base::FilePath("/root"));
      }));
}

TEST(EnsureSafeRootHomeEnvironmentTest,
     RootUser_UnSetLowerXdgDataHomeFailureReturnsFalse) {
  FakeEnvironment env;
  env.SetFailUnSetVarKey("xdg_data_home");
  EXPECT_FALSE(EnsureSafeRootHomeEnvironmentForTesting(
      &env, []() -> base::expected<PasswdUserInfo, Loggable> {
        return MakeRootPasswdInfo(base::FilePath("/root"));
      }));
}

struct InheritedHomeCase {
  const char* name;
  const char* initial_home;
};

class EnsureSafeRootHomeEnvironmentInheritedHomeTest
    : public testing::TestWithParam<InheritedHomeCase> {};

TEST_P(EnsureSafeRootHomeEnvironmentInheritedHomeTest,
       OverridesWithPasswdHomeAndUnsetsXdgDataHome) {
  const InheritedHomeCase& param = GetParam();
  FakeEnvironment env;
  ASSERT_TRUE(env.SetVar(base::env_vars::kHome, param.initial_home));
  ASSERT_TRUE(env.SetVar("XDG_DATA_HOME", "/tmp/xdg"));
  ASSERT_TRUE(env.SetVar("xdg_data_home", "/tmp/xdg2"));
  EXPECT_TRUE(EnsureSafeRootHomeEnvironmentForTesting(
      &env, []() -> base::expected<PasswdUserInfo, Loggable> {
        return MakeRootPasswdInfo(base::FilePath("/var/root"));
      }));
  EXPECT_EQ(env.GetVar(base::env_vars::kHome), "/var/root");
  EXPECT_EQ(env.GetVar("XDG_DATA_HOME"), std::nullopt);
  EXPECT_EQ(env.GetVar("xdg_data_home"), std::nullopt);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    EnsureSafeRootHomeEnvironmentInheritedHomeTest,
    testing::Values(InheritedHomeCase{"Empty", ""},
                    InheritedHomeCase{"Relative", "relative/home"},
                    InheritedHomeCase{"ParentReferencing", "/root/../tmp"},
                    InheritedHomeCase{"TmpDir", "/tmp"},
                    InheritedHomeCase{"NonRootUserHome", "/home/alice"}),
    [](const testing::TestParamInfo<InheritedHomeCase>& info) {
      return info.param.name;
    });

struct InvalidPasswdHomeCase {
  const char* name;
  const char* passwd_home;
};

class EnsureSafeRootHomeEnvironmentInvalidPasswdHomeTest
    : public testing::TestWithParam<InvalidPasswdHomeCase> {};

TEST_P(EnsureSafeRootHomeEnvironmentInvalidPasswdHomeTest, FallsBackToDevNull) {
  const InvalidPasswdHomeCase& param = GetParam();
  FakeEnvironment env;
  EXPECT_TRUE(EnsureSafeRootHomeEnvironmentForTesting(
      &env, [&]() -> base::expected<PasswdUserInfo, Loggable> {
        return MakeRootPasswdInfo(base::FilePath(param.passwd_home));
      }));
  EXPECT_EQ(env.GetVar(base::env_vars::kHome), "/dev/null");
}

INSTANTIATE_TEST_SUITE_P(
    All,
    EnsureSafeRootHomeEnvironmentInvalidPasswdHomeTest,
    testing::Values(InvalidPasswdHomeCase{"Empty", ""},
                    InvalidPasswdHomeCase{"Relative", "root"},
                    InvalidPasswdHomeCase{"ParentReferencing", "/root/../tmp"}),
    [](const testing::TestParamInfo<InvalidPasswdHomeCase>& info) {
      return info.param.name;
    });

}  // namespace
}  // namespace remoting
