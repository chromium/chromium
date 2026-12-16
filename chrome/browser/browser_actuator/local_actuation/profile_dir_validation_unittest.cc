// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/profile_dir_validation.h"

#include <optional>
#include <string_view>

#include "base/files/file_path.h"
#include "chrome/common/chrome_constants.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_actuator {
namespace {

TEST(ProfileDirValidationTest, AcceptsValidDirectoryNames) {
  EXPECT_EQ(ValidateProfileDirectoryName("Default"),
            base::FilePath::FromUTF8Unsafe("Default"));
  EXPECT_EQ(ValidateProfileDirectoryName("Profile 1"),
            base::FilePath::FromUTF8Unsafe("Profile 1"));
  EXPECT_EQ(ValidateProfileDirectoryName("Profile_Test"),
            base::FilePath::FromUTF8Unsafe("Profile_Test"));
  constexpr std::string_view kUtf8Name = "Syst\xc3\xa8me";
  EXPECT_EQ(ValidateProfileDirectoryName(kUtf8Name),
            base::FilePath::FromUTF8Unsafe(kUtf8Name));
}

TEST(ProfileDirValidationTest, AcceptsSpecialNonUserProfileDirectoryNames) {
  const base::FilePath system_dir(chrome::kSystemProfileDir);
  EXPECT_EQ(ValidateProfileDirectoryName(system_dir.AsUTF8Unsafe()),
            system_dir);
  const base::FilePath guest_dir(chrome::kGuestProfileDir);
  EXPECT_EQ(ValidateProfileDirectoryName(guest_dir.AsUTF8Unsafe()), guest_dir);
}

TEST(ProfileDirValidationTest, RejectsInvalidDirectoryNames) {
  EXPECT_FALSE(ValidateProfileDirectoryName("").has_value());
  EXPECT_FALSE(ValidateProfileDirectoryName(".").has_value());
  EXPECT_FALSE(ValidateProfileDirectoryName("..").has_value());
  EXPECT_FALSE(ValidateProfileDirectoryName("../Default").has_value());
  EXPECT_FALSE(ValidateProfileDirectoryName("./Default").has_value());
  EXPECT_FALSE(ValidateProfileDirectoryName("a/b").has_value());
  EXPECT_FALSE(ValidateProfileDirectoryName("/Default").has_value());
  EXPECT_FALSE(ValidateProfileDirectoryName("Default/").has_value());
  EXPECT_FALSE(
      ValidateProfileDirectoryName(std::string_view("Default\0foo", 11))
          .has_value());
  EXPECT_FALSE(ValidateProfileDirectoryName("\xff").has_value());
}

}  // namespace
}  // namespace browser_actuator
