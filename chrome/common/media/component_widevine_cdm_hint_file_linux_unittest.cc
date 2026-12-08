// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/common/media/component_widevine_cdm_hint_file_linux.h"

#include <stdint.h>
#include <stdlib.h>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/test/scoped_path_override.h"
#include "base/values.h"
#include "base/version.h"
#include "build/branding_buildflags.h"
#include "chrome/common/chrome_paths.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

// Name of a Widevine version directory.
const char kWidevineDirectory[] = "WidevineCdmInstalledHere";

base::FilePath CreateWidevineComponentUpdatedDirectory() {
  base::FilePath widevine_dir;
  CHECK(base::PathService::Get(chrome::DIR_COMPONENT_UPDATED_WIDEVINE_CDM,
                               &widevine_dir));

  base::File::Error error;
  EXPECT_TRUE(base::CreateDirectoryAndGetError(widevine_dir, &error));
  return widevine_dir;
}

}  // namespace

TEST(ComponentWidevineHintFileTest, RecordUpdate) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);
  CreateWidevineComponentUpdatedDirectory();
  EXPECT_TRUE(UpdateWidevineCdmHintFile(base::FilePath(kWidevineDirectory),
                                        std::nullopt));
}

TEST(ComponentWidevineHintFileTest, RecordUpdateNoDir) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);
  EXPECT_FALSE(UpdateWidevineCdmHintFile(base::FilePath(kWidevineDirectory),
                                         std::nullopt));
}

TEST(ComponentWidevineHintFileTest, Read) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);

  const base::FilePath cdm_dir =
      CreateWidevineComponentUpdatedDirectory().AppendASCII(kWidevineDirectory);
  ASSERT_TRUE(base::CreateDirectory(cdm_dir));
  EXPECT_TRUE(UpdateWidevineCdmHintFile(cdm_dir, base::Version("1.0")));

  EXPECT_EQ(GetHintedWidevineCdmDirectory(), cdm_dir);
  EXPECT_EQ(GetBundledVersionDuringLastComponentUpdate(), base::Version("1.0"));
}

TEST(ComponentWidevineHintFileTest, ReadNoDir) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);

  EXPECT_TRUE(GetHintedWidevineCdmDirectory().empty());
  EXPECT_FALSE(GetBundledVersionDuringLastComponentUpdate().has_value());
}

TEST(ComponentWidevineHintFileTest, ReadNoFile) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);

  CreateWidevineComponentUpdatedDirectory();
  EXPECT_TRUE(GetHintedWidevineCdmDirectory().empty());
  EXPECT_FALSE(GetBundledVersionDuringLastComponentUpdate().has_value());
}

TEST(ComponentWidevineHintFileTest, ReplaceFile) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);
  const char kAltWidevineDirectory[] = "WidevineCdmInstalledOverThere";

  const base::FilePath widevine_dir = CreateWidevineComponentUpdatedDirectory();
  const base::FilePath cdm_dir = widevine_dir.AppendASCII(kWidevineDirectory);
  ASSERT_TRUE(base::CreateDirectory(cdm_dir));
  EXPECT_TRUE(UpdateWidevineCdmHintFile(cdm_dir, base::Version("1.0")));
  EXPECT_EQ(GetHintedWidevineCdmDirectory(), cdm_dir);
  EXPECT_EQ(GetBundledVersionDuringLastComponentUpdate(), base::Version("1.0"));

  // Now write the hint file a second time.
  const base::FilePath alt_cdm_dir =
      widevine_dir.AppendASCII(kAltWidevineDirectory);
  ASSERT_TRUE(base::CreateDirectory(alt_cdm_dir));
  EXPECT_TRUE(UpdateWidevineCdmHintFile(alt_cdm_dir, base::Version("0.1")));
  EXPECT_EQ(GetHintedWidevineCdmDirectory(), alt_cdm_dir);
  EXPECT_EQ(GetBundledVersionDuringLastComponentUpdate(), base::Version("0.1"));
}

TEST(ComponentWidevineHintFileTest, CorruptHintFile) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);

  CreateWidevineComponentUpdatedDirectory();
  base::FilePath hint_file_path;
  EXPECT_TRUE(base::PathService::Get(chrome::FILE_COMPONENT_WIDEVINE_CDM_HINT,
                                     &hint_file_path));
  EXPECT_TRUE(base::ImportantFileWriter::WriteFileAtomically(
      hint_file_path, "{not_what_is_expected}"));
  EXPECT_TRUE(GetHintedWidevineCdmDirectory().empty());
  EXPECT_FALSE(GetBundledVersionDuringLastComponentUpdate().has_value());
}

TEST(ComponentWidevineHintFileTest, MissingPath) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);

  CreateWidevineComponentUpdatedDirectory();
  base::FilePath hint_file_path;
  EXPECT_TRUE(base::PathService::Get(chrome::FILE_COMPONENT_WIDEVINE_CDM_HINT,
                                     &hint_file_path));
  EXPECT_TRUE(base::ImportantFileWriter::WriteFileAtomically(
      hint_file_path, "{\"One\": true}"));
  EXPECT_TRUE(GetHintedWidevineCdmDirectory().empty());
  EXPECT_FALSE(GetBundledVersionDuringLastComponentUpdate().has_value());
}

TEST(ComponentWidevineHintFileTest, ExtraFields) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);

  const base::FilePath cdm_dir =
      CreateWidevineComponentUpdatedDirectory().AppendASCII(kWidevineDirectory);
  ASSERT_TRUE(base::CreateDirectory(cdm_dir));
  base::FilePath hint_file_path;
  EXPECT_TRUE(base::PathService::Get(chrome::FILE_COMPONENT_WIDEVINE_CDM_HINT,
                                     &hint_file_path));
  EXPECT_TRUE(base::ImportantFileWriter::WriteFileAtomically(
      hint_file_path, *base::WriteJson(base::DictValue()
                                           .Set("One", true)
                                           .Set("Path", cdm_dir.value())
                                           .Set("Two", base::DictValue())
                                           .Set("LastBundledVersion", "2.0"))));
  EXPECT_EQ(GetHintedWidevineCdmDirectory(), cdm_dir);
  EXPECT_EQ(GetBundledVersionDuringLastComponentUpdate(), base::Version("2.0"));
}

// Chrome for Testing can install components anywhere.
#if !BUILDFLAG(CHROME_FOR_TESTING)
TEST(ComponentWidevineHintFileTest, RejectsUnexpectedPaths) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);
  const base::FilePath widevine_dir = CreateWidevineComponentUpdatedDirectory();
  const base::FilePath version_dir = widevine_dir.AppendASCII("1.0.0.0");
  const base::FilePath nested_dir = version_dir.AppendASCII("nested");
  const base::FilePath outside_dir =
      widevine_dir.DirName().AppendASCII("outside");
  const base::FilePath escape_link = widevine_dir.AppendASCII("2.0.0.0");
  const base::FilePath regular_file = widevine_dir.AppendASCII("not_a_dir");
  ASSERT_TRUE(base::CreateDirectory(nested_dir));
  ASSERT_TRUE(base::CreateDirectory(outside_dir));
  ASSERT_TRUE(base::CreateSymbolicLink(outside_dir, escape_link));
  ASSERT_TRUE(base::WriteFile(regular_file, ""));

  const struct {
    const char* description;
    base::FilePath path;
  } cases[] = {
      {"Widevine directory itself", widevine_dir},
      {"outside the Widevine directory", outside_dir},
      {"symlink out of the Widevine directory", escape_link},
      {"'..' out of the Widevine directory", widevine_dir.AppendASCII("..")},
      {"nested in a version directory", nested_dir},
      {"regular file in the Widevine directory", regular_file},
      {"missing", widevine_dir.AppendASCII("missing")},
  };
  for (const auto& [description, path] : cases) {
    SCOPED_TRACE(description);
    ASSERT_TRUE(UpdateWidevineCdmHintFile(path, std::nullopt));
    EXPECT_EQ(GetHintedWidevineCdmDirectory(), base::FilePath());
  }
}
#endif  // !BUILDFLAG(CHROME_FOR_TESTING)

TEST(ComponentWidevineHintFileTest, ReturnsResolvedPath) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);
  const base::FilePath widevine_dir = CreateWidevineComponentUpdatedDirectory();
  const base::FilePath version_dir = widevine_dir.AppendASCII("1.0.0.0");
  const base::FilePath link = widevine_dir.DirName().AppendASCII("link");
  ASSERT_TRUE(base::CreateDirectory(version_dir));
  ASSERT_TRUE(base::CreateSymbolicLink(version_dir, link));

  // A resolved path can't be redirected by swapping the link after the check.
  ASSERT_TRUE(UpdateWidevineCdmHintFile(link, std::nullopt));
  EXPECT_EQ(GetHintedWidevineCdmDirectory(), version_dir);
}

TEST(ComponentWidevineHintFileTest, AcceptsSymlinkedUserDataDirectory) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);
  const base::FilePath user_data_dir =
      base::PathService::CheckedGet(chrome::DIR_USER_DATA);
  const base::FilePath real_user_data = user_data_dir.AppendASCII("real");
  const base::FilePath link = user_data_dir.AppendASCII("link");
  ASSERT_TRUE(base::CreateDirectory(real_user_data));
  ASSERT_TRUE(base::CreateSymbolicLink(real_user_data, link));

  // `is_absolute` stops PathService from resolving the symlink.
  const base::ScopedPathOverride symlink_override(
      chrome::DIR_USER_DATA, link, /*is_absolute=*/true, /*create=*/false);
  const base::FilePath cdm_dir =
      CreateWidevineComponentUpdatedDirectory().AppendASCII("1.0.0.0");
  ASSERT_TRUE(base::CreateDirectory(cdm_dir));

  ASSERT_TRUE(UpdateWidevineCdmHintFile(cdm_dir, std::nullopt));
  EXPECT_EQ(GetHintedWidevineCdmDirectory(),
            base::MakeAbsoluteFilePath(cdm_dir));
}

TEST(ComponentWidevineHintFileTest, AcceptsBundledDirectory) {
  const base::ScopedPathOverride path_override(chrome::DIR_USER_DATA);
  const base::FilePath widevine_dir = CreateWidevineComponentUpdatedDirectory();
  const base::FilePath bundled_dir =
      widevine_dir.DirName().AppendASCII("bundled");
  const base::FilePath link = widevine_dir.DirName().AppendASCII("link");
  ASSERT_TRUE(base::CreateDirectory(bundled_dir));
  ASSERT_TRUE(base::CreateSymbolicLink(bundled_dir, link));

  // `is_absolute` stops PathService from resolving the symlink.
  const base::ScopedPathOverride bundled_override(
      chrome::DIR_BUNDLED_WIDEVINE_CDM, link, /*is_absolute=*/true,
      /*create=*/false);
  ASSERT_TRUE(UpdateWidevineCdmHintFile(bundled_dir, std::nullopt));
  EXPECT_EQ(GetHintedWidevineCdmDirectory(), bundled_dir);
}
