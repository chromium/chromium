// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service_name.h"

#include <servers/bootstrap.h>

#include <cstddef>
#include <string>

#include "base/apple/foundation_util.h"
#include "base/files/file_path.h"
#include "base/strings/strcat.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_actuator {
namespace {

constexpr char kBundleId[] = "com.google.Chrome";
constexpr char kUserDataDir[] =
    "/Users/test/Library/Application Support/Google/Chrome";
// Lowercase hex SHA-256 of `kUserDataDir`.
constexpr char kUserDataDirHash[] =
    "96df6ec27aa0224a20dccf4f893c59bbb729e9697cfed914b90f30573cbccb06";

TEST(LocalActuationServiceNameTest, FormatsBundleIdAndPathHash) {
  EXPECT_EQ(GetLocalActuationInstallId(kBundleId, base::FilePath(kUserDataDir)),
            base::StrCat({kBundleId, ".local-actuation.", kUserDataDirHash}));
}

TEST(LocalActuationServiceNameTest, IgnoresTrailingSeparators) {
  EXPECT_EQ(
      GetLocalActuationInstallId(
          kBundleId, base::FilePath(base::StrCat({kUserDataDir, "/"}))),
      GetLocalActuationInstallId(kBundleId, base::FilePath(kUserDataDir)));
}

// launchd limits a bootstrap name to `BOOTSTRAP_MAX_NAME_LEN` bytes, including
// the terminating NUL.
TEST(LocalActuationServiceNameTest, InstallIdFitsInBootstrapName) {
  const std::string canary_id = GetLocalActuationInstallId(
      "com.google.Chrome.canary", base::FilePath(kUserDataDir));
  EXPECT_LT(canary_id.size(), static_cast<size_t>(BOOTSTRAP_MAX_NAME_LEN));
}

TEST(LocalActuationServiceNameTest, DiffersByUserDataDirAndBundleId) {
  const std::string name =
      GetLocalActuationInstallId(kBundleId, base::FilePath(kUserDataDir));

  EXPECT_NE(name, GetLocalActuationInstallId(kBundleId,
                                             base::FilePath("/tmp/other")));
  EXPECT_NE(name, GetLocalActuationInstallId("com.google.Chrome.canary",
                                             base::FilePath(kUserDataDir)));
}

TEST(LocalActuationServiceNameTest, DefaultsToBaseBundleId) {
  const base::FilePath user_data_dir(kUserDataDir);

  EXPECT_EQ(
      GetLocalActuationInstallId(user_data_dir),
      GetLocalActuationInstallId(base::apple::BaseBundleID(), user_data_dir));
}

TEST(LocalActuationServiceNameTest, ProfileKeyJoinsInstallIdAndProfileDir) {
  const base::FilePath profile_path =
      base::FilePath(kUserDataDir).Append("Profile 1");

  EXPECT_EQ(GetLocalActuationProfileKey(kBundleId, profile_path),
            base::StrCat({kBundleId, ".local-actuation.", kUserDataDirHash,
                          "/Profile 1"}));
}

TEST(LocalActuationServiceNameTest, ProfileKeyDiffersByProfileAndUserDataDir) {
  const std::string key = GetLocalActuationProfileKey(
      kBundleId, base::FilePath(kUserDataDir).Append("Default"));

  EXPECT_NE(key,
            GetLocalActuationProfileKey(
                kBundleId, base::FilePath(kUserDataDir).Append("Profile 1")));
  EXPECT_NE(key,
            GetLocalActuationProfileKey(
                kBundleId, base::FilePath("/tmp/other").Append("Default")));
}

TEST(LocalActuationServiceNameTest, ProfileKeyDefaultsToBaseBundleId) {
  const base::FilePath profile_path =
      base::FilePath(kUserDataDir).Append("Default");

  EXPECT_EQ(
      GetLocalActuationProfileKey(profile_path),
      GetLocalActuationProfileKey(base::apple::BaseBundleID(), profile_path));
}

}  // namespace
}  // namespace browser_actuator
