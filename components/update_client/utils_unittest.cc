// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/utils.h"

#include <stdint.h>

#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/path_service.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/strings/strcat.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/update_client/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <shlobj.h>

#include "base/win/windows_types.h"
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
#include "base/test/scoped_locale.h"
#endif

namespace update_client {

namespace {
constexpr base::FilePath::CharType kTestDirPrefix[] =
    FILE_PATH_LITERAL("_utils_unittest_");
constexpr base::FilePath::CharType kTestDirMatcher[] =
    FILE_PATH_LITERAL("_utils_unittest_*");
constexpr base::FilePath::CharType kTestDownloadFilename[] =
    FILE_PATH_LITERAL("test_file.txt");
constexpr char kTestDownloadContent[] = "Hello, World!";
}  // namespace

TEST(UpdateClientUtils, ElapsedMillisecondsSince) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  const base::TimeTicks start = base::TimeTicks::Now();
  EXPECT_EQ(ElapsedMillisecondsSince(start), 0u);
  task_environment.AdvanceClock(base::Microseconds(1999));
  EXPECT_EQ(ElapsedMillisecondsSince(start), 1u);
  task_environment.AdvanceClock(base::Seconds(2));
  EXPECT_EQ(ElapsedMillisecondsSince(start), 2001u);
  EXPECT_EQ(ElapsedMillisecondsSince(base::TimeTicks::Now() + base::Hours(1)),
            0u);
  EXPECT_EQ(ElapsedMillisecondsSince(base::TimeTicks::Max()), 0u);
  EXPECT_EQ(ElapsedMillisecondsSince(base::TimeTicks::Min()),
            static_cast<uint64_t>(std::numeric_limits<int64_t>::max()));
}

TEST(UpdateClientUtils, VerifyFileHash256) {
  EXPECT_TRUE(VerifyFileHash256(
      GetTestFilePath("jebgalgnebhfojomionfpkfelancnnkf.crx"),
      std::string(
          "7ab32f071cd9b5ef8e0d7913be161f532d98b3e9fa284a7cd8059c3409ce0498")));

  EXPECT_TRUE(VerifyFileHash256(
      GetTestFilePath("empty_file"),
      std::string(
          "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855")));

  EXPECT_FALSE(
      VerifyFileHash256(GetTestFilePath("jebgalgnebhfojomionfpkfelancnnkf.crx"),
                        std::string("")));

  EXPECT_FALSE(
      VerifyFileHash256(GetTestFilePath("jebgalgnebhfojomionfpkfelancnnkf.crx"),
                        std::string("abcd")));

  EXPECT_FALSE(VerifyFileHash256(
      GetTestFilePath("jebgalgnebhfojomionfpkfelancnnkf.crx"),
      std::string(
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")));
}

TEST(UpdateClientUtils, IsHttpServerError) {
  EXPECT_FALSE(IsHttpServerError(0));
  EXPECT_FALSE(IsHttpServerError(200));
  EXPECT_FALSE(IsHttpServerError(499));
  EXPECT_TRUE(IsHttpServerError(500));
  EXPECT_TRUE(IsHttpServerError(599));
  EXPECT_FALSE(IsHttpServerError(600));
}

TEST(UpdateClientUtils, IsHttpClientError) {
  EXPECT_FALSE(IsHttpClientError(0));
  EXPECT_FALSE(IsHttpClientError(200));
  EXPECT_FALSE(IsHttpClientError(399));
  EXPECT_TRUE(IsHttpClientError(400));
  EXPECT_TRUE(IsHttpClientError(403));
  EXPECT_TRUE(IsHttpClientError(416));
  EXPECT_TRUE(IsHttpClientError(499));
  EXPECT_FALSE(IsHttpClientError(500));
}

// Tests that the brand matches ^[a-zA-Z]{4}?$
TEST(UpdateClientUtils, IsValidBrand) {
  // The valid brand code must be empty or exactly 4 chars long.
  EXPECT_TRUE(IsValidBrand(std::string("")));
  EXPECT_TRUE(IsValidBrand(std::string("TEST")));
  EXPECT_TRUE(IsValidBrand(std::string("test")));
  EXPECT_TRUE(IsValidBrand(std::string("TEst")));

  EXPECT_FALSE(IsValidBrand(std::string("T")));      // Too short.
  EXPECT_FALSE(IsValidBrand(std::string("TE")));     //
  EXPECT_FALSE(IsValidBrand(std::string("TES")));    //
  EXPECT_FALSE(IsValidBrand(std::string("TESTS")));  // Too long.
  EXPECT_FALSE(IsValidBrand(std::string("TES1")));   // Has digit.
  EXPECT_FALSE(IsValidBrand(std::string(" TES")));   // Begins with white space.
  EXPECT_FALSE(IsValidBrand(std::string("TES ")));   // Ends with white space.
  EXPECT_FALSE(IsValidBrand(std::string("T ES")));   // Contains white space.
  EXPECT_FALSE(IsValidBrand(std::string("<TE")));    // Has <.
  EXPECT_FALSE(IsValidBrand(std::string("TE>")));    // Has >.
  EXPECT_FALSE(IsValidBrand(std::string("\"")));     // Has "
  EXPECT_FALSE(IsValidBrand(std::string("\\")));     // Has backslash.
  EXPECT_FALSE(IsValidBrand(std::string("\xaa")));   // Has non-ASCII char.
}

TEST(UpdateClientUtils, GetCrxComponentId) {
  static constexpr uint8_t kHash[16] = {
      0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
      0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
  };
  EXPECT_EQ(std::string("abcdefghijklmnopabcdefghijklmnop"),
            GetCrxComponentID({.pk_hash = base::ToVector(kHash)}));
}

TEST(UpdateClientUtils, GetCrxIdFromPublicKeyHash) {
  static constexpr uint8_t kHash[16] = {
      0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
      0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
  };

  EXPECT_EQ(std::string("abcdefghijklmnopabcdefghijklmnop"),
            GetCrxIdFromPublicKeyHash(kHash));
}

// Tests that the name of an InstallerAttribute matches ^[-_=a-zA-Z0-9]{1,256}$
TEST(UpdateClientUtils, IsValidInstallerAttributeName) {
  // Test the length boundaries.
  EXPECT_FALSE(IsValidInstallerAttribute(
      make_pair(std::string(0, 'a'), std::string("value"))));
  EXPECT_TRUE(IsValidInstallerAttribute(
      make_pair(std::string(1, 'a'), std::string("value"))));
  EXPECT_TRUE(IsValidInstallerAttribute(
      make_pair(std::string(256, 'a'), std::string("value"))));
  EXPECT_FALSE(IsValidInstallerAttribute(
      make_pair(std::string(257, 'a'), std::string("value"))));

  static constexpr const char* kValidNames[] = {"A", "Z", "a", "a-b", "A_B",
                                                "z", "0", "9", "-_"};
  for (const char* name : kValidNames) {
    EXPECT_TRUE(IsValidInstallerAttribute(
        make_pair(std::string(name), std::string("value"))));
  }

  static constexpr const char* kInvalidNames[] = {
      "",   "a=1", " name", "name ", "na me", "<name", "name>",
      "\"", "\\",  "\xaa",  ".",     ",",     ";",     "+"};
  for (const char* name : kInvalidNames) {
    EXPECT_FALSE(IsValidInstallerAttribute(
        make_pair(std::string(name), std::string("value"))));
  }
}

// Tests that the value of an InstallerAttribute matches
// ^[-.,;+_=$a-zA-Z0-9]{0,256}$
TEST(UpdateClientUtils, IsValidInstallerAttributeValue) {
  // Test the length boundaries.
  EXPECT_TRUE(IsValidInstallerAttribute(
      make_pair(std::string("name"), std::string(0, 'a'))));
  EXPECT_TRUE(IsValidInstallerAttribute(
      make_pair(std::string("name"), std::string(256, 'a'))));
  EXPECT_FALSE(IsValidInstallerAttribute(
      make_pair(std::string("name"), std::string(257, 'a'))));

  static constexpr const char* kValidValues[] = {
      "", "a=1", "A", "Z", "a", "z", "0", "9", "-.,;+_=$"};
  for (const char* value : kValidValues) {
    EXPECT_TRUE(IsValidInstallerAttribute(
        make_pair(std::string("name"), std::string(value))));
  }

  static constexpr const char* kInvalidValues[] = {" ap", "ap ", "a p", "<ap",
                                                   "ap>", "\"",  "\\",  "\xaa"};
  for (const char* value : kInvalidValues) {
    EXPECT_FALSE(IsValidInstallerAttribute(
        make_pair(std::string("name"), std::string(value))));
  }
}

TEST(UpdateClientUtils, RemoveUnsecureUrls) {
  std::vector<GURL> urls = {GURL("http://foo"), GURL("https://foo")};
  RemoveUnsecureUrls(&urls);
  EXPECT_EQ(1u, urls.size());
  EXPECT_EQ(urls[0], GURL("https://foo"));

  urls = {GURL("https://foo"), GURL("http://foo")};
  RemoveUnsecureUrls(&urls);
  EXPECT_EQ(1u, urls.size());
  EXPECT_EQ(urls[0], GURL("https://foo"));

  urls = {GURL("https://foo"), GURL("https://bar")};
  RemoveUnsecureUrls(&urls);
  EXPECT_EQ(2u, urls.size());
  EXPECT_EQ(urls[0], GURL("https://foo"));
  EXPECT_EQ(urls[1], GURL("https://bar"));

  urls = {GURL("http://foo")};
  RemoveUnsecureUrls(&urls);
  EXPECT_EQ(0u, urls.size());

  urls = {GURL("http://foo"), GURL("http://bar")};
  RemoveUnsecureUrls(&urls);
  EXPECT_EQ(0u, urls.size());
}

TEST(UpdateClientUtils, GetArchitecture) {
  [[maybe_unused]] const std::string arch = GetArchitecture();

#if BUILDFLAG(IS_WIN)
  EXPECT_TRUE(arch == kArchIntel || arch == kArchAmd64 || arch == kArchArm64)
      << arch;
#endif  // BUILDFLAG(IS_WIN)
}

namespace {
#if BUILDFLAG(IS_WIN)
base::FilePath CopyCmdExe(const base::FilePath& under_dir) {
  static constexpr wchar_t kCmdExe[] = L"cmd.exe";

  base::FilePath system_path;
  EXPECT_TRUE(base::PathService::Get(base::DIR_SYSTEM, &system_path));

  const base::FilePath cmd_exe_path = under_dir.Append(kCmdExe);
  EXPECT_TRUE(base::CopyFile(system_path.Append(kCmdExe), cmd_exe_path));
  return cmd_exe_path;
}
#endif  // BUILDFLAG(IS_WIN)
}  // namespace

TEST(UpdateClientUtils, RetryFileOperation) {
  base::FilePath tempdir;
  ASSERT_TRUE(base::CreateNewTempDirectory(
      FILE_PATH_LITERAL("Test_RetryFileOperation"), &tempdir));

#if BUILDFLAG(IS_WIN)
  // Launch a process that runs for 3 seconds.
  ASSERT_TRUE(
      base::LaunchProcess(
          base::StrCat({CopyCmdExe(tempdir).value(), L" /c \"timeout 3\""}), {})
          .IsValid());

  // Trying to delete once fails, because the process is running within
  // `tempdir`.
  ASSERT_FALSE(RetryFileOperation(&base::DeletePathRecursively, tempdir, 1,
                                  base::Seconds(1)));
#endif  // BUILDFLAG(IS_WIN)

  // Deleting with retries works.
  ASSERT_TRUE(RetryFileOperation(&base::DeletePathRecursively, tempdir));
}

#if BUILDFLAG(IS_WIN)
TEST(UpdateClientUtils, CleanupDirectoriesOlderThan) {
  base::FilePath download_dir_path;
  ASSERT_TRUE(base::CreateNewTempDirectory(kTestDirPrefix, &download_dir_path));
  ASSERT_TRUE(base::WriteFile(download_dir_path.Append(kTestDownloadFilename),
                              kTestDownloadContent));

  // Manipulate the creation time of the directory to be older than 3 days.
  FILETIME creation_filetime =
      (base::Time::NowFromSystemTime() - base::Days(5)).ToFileTime();
  base::File download_dir(download_dir_path,
                          base::File::FLAG_OPEN |
                              base::File::FLAG_WIN_BACKUP_SEMANTICS |
                              base::File::FLAG_WRITE_ATTRIBUTES);
  ASSERT_TRUE(download_dir.IsValid());
  ASSERT_TRUE(::SetFileTime(download_dir.GetPlatformFile(), &creation_filetime,
                            NULL, NULL));
  download_dir.Close();

  CleanupDirectoriesOlderThan(download_dir_path.DirName(), kTestDirMatcher,
                              base::Days(3));

  EXPECT_FALSE(base::DirectoryExists(download_dir_path))
      << "download_dir_path: " << download_dir_path;
}
#endif  // BUILDFLAG(IS_WIN)

TEST(UpdateClientUtils, RetainsRecentDownloads) {
  base::FilePath download_dir_path;
  ASSERT_TRUE(base::CreateNewTempDirectory(kTestDirPrefix, &download_dir_path));
  ASSERT_TRUE(base::WriteFile(download_dir_path.Append(kTestDownloadFilename),
                              kTestDownloadContent));

  base::FilePath temp_dir;
#if BUILDFLAG(IS_WIN)
  ASSERT_TRUE(base::GetSecureTempDirectory(&temp_dir));
#else   // BUILDFLAG(IS_WIN)
  ASSERT_TRUE(base::GetTempDir(&temp_dir));
#endif  // BUILDFLAG(IS_WIN)
  CleanupDirectoriesOlderThan(temp_dir, kTestDirMatcher, base::Days(3));

  EXPECT_TRUE(base::DirectoryExists(download_dir_path));
  ASSERT_TRUE(
      RetryFileOperation(&base::DeletePathRecursively, download_dir_path));
}

TEST(UpdateClientUtils, GetTempDirectory) {
  std::optional<base::FilePath> temp_dir = GetTempDirectory();
  ASSERT_TRUE(temp_dir.has_value());
  EXPECT_TRUE(base::DirectoryExists(*temp_dir));

  base::FilePath created_dir;
  ASSERT_TRUE(CreateTempDirectory(kTestDirPrefix, &created_dir));
  EXPECT_EQ(created_dir.DirName(), *temp_dir);
  ASSERT_TRUE(RetryFileOperation(&base::DeletePathRecursively, created_dir));
}

struct UpdateClientUtilsUTF8StringTypeTestCase {
  const base::FilePath::StringType stringtype;
  const std::string utf8;
};

class UpdateClientUtilsUTF8StringTypeTest
    : public ::testing::TestWithParam<UpdateClientUtilsUTF8StringTypeTestCase> {
#if !defined(SYSTEM_NATIVE_UTF8) && \
    (BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS))
 protected:
  base::ScopedLocale locale_{"en_US.UTF-8"};
#endif
};

INSTANTIATE_TEST_SUITE_P(
    UpdateClientUtilsUTF8StringTypeTestCases,
    UpdateClientUtilsUTF8StringTypeTest,
    ::testing::ValuesIn(std::vector<UpdateClientUtilsUTF8StringTypeTestCase>{
        {FILE_PATH_LITERAL("foo.txt"), "foo.txt"},

        // "aeo" with accents. Use http://0xcc.net/jsescape/ to decode them.
        {FILE_PATH_LITERAL("\u00E0\u00E8\u00F2.txt"),
         "\xC3\xA0\xC3\xA8\xC3\xB2.txt"},

        // Full-width "ABC".
        {FILE_PATH_LITERAL("\uFF21\uFF22\uFF23.txt"),
         "\xEF\xBC\xA1\xEF\xBC\xA2\xEF\xBC\xA3.txt"},
    }));

TEST_P(UpdateClientUtilsUTF8StringTypeTest, UTF8ToStringType) {
  EXPECT_EQ(UTF8ToStringType(GetParam().utf8), GetParam().stringtype);
}

TEST_P(UpdateClientUtilsUTF8StringTypeTest, StringTypeToUTF8) {
  EXPECT_EQ(StringTypeToUTF8(GetParam().stringtype), GetParam().utf8);
}

}  // namespace update_client
