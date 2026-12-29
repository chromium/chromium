// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/utils.h"

#include <stdint.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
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

#include "base/test/file_path_reparse_point_win.h"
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

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
// Creates a directory symlink (POSIX) or junction (Windows) at `link_path`
// pointing to `target`, releasing any Windows reparse-point handle on
// destruction.
class ScopedDirLink {
 public:
  static std::optional<ScopedDirLink> Create(const base::FilePath& link_path,
                                             const base::FilePath& target) {
#if BUILDFLAG(IS_POSIX)
    if (!base::CreateSymbolicLink(target, link_path)) {
      return std::nullopt;
    }
    return ScopedDirLink();
#elif BUILDFLAG(IS_WIN)
    if (!base::CreateDirectory(link_path)) {
      return std::nullopt;
    }
    auto reparse_point =
        base::test::FilePathReparsePoint::Create(link_path, target);
    if (!reparse_point.has_value()) {
      return std::nullopt;
    }
    return ScopedDirLink(std::move(*reparse_point));
#endif
  }

  ScopedDirLink(ScopedDirLink&&) = default;
  ScopedDirLink& operator=(ScopedDirLink&&) = default;

 private:
#if BUILDFLAG(IS_POSIX)
  ScopedDirLink() = default;
#elif BUILDFLAG(IS_WIN)
  explicit ScopedDirLink(base::test::FilePathReparsePoint reparse_point)
      : reparse_point_(std::move(reparse_point)) {}
  base::test::FilePathReparsePoint reparse_point_;
#endif
};
#endif  // BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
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
        {.stringtype = FILE_PATH_LITERAL("foo.txt"), .utf8 = "foo.txt"},

        // "aeo" with accents. Use http://0xcc.net/jsescape/ to decode them.
        {.stringtype = FILE_PATH_LITERAL("\u00E0\u00E8\u00F2.txt"),
         .utf8 = "\xC3\xA0\xC3\xA8\xC3\xB2.txt"},

        // Full-width "ABC".
        {.stringtype = FILE_PATH_LITERAL("\uFF21\uFF22\uFF23.txt"),
         .utf8 = "\xEF\xBC\xA1\xEF\xBC\xA2\xEF\xBC\xA3.txt"},
    }));

TEST_P(UpdateClientUtilsUTF8StringTypeTest, UTF8ToStringType) {
  EXPECT_EQ(UTF8ToStringType(GetParam().utf8), GetParam().stringtype);
}

TEST_P(UpdateClientUtilsUTF8StringTypeTest, StringTypeToUTF8) {
  EXPECT_EQ(StringTypeToUTF8(GetParam().stringtype), GetParam().utf8);
}

TEST(UpdateClientUtils, GetPartialDownloadAppDir) {
  const base::FilePath cache_root(FILE_PATH_LITERAL("/cache"));
  EXPECT_TRUE(GetPartialDownloadAppDir(base::FilePath(), "app_id").empty());
  EXPECT_TRUE(GetPartialDownloadAppDir(cache_root, "").empty());

  const base::FilePath expected_root =
      cache_root.AppendASCII(kUrlFetcherPartialDir);
  for (const char* app_id : {"app_id", "0123abcd", "CON", "NUL", "../app1",
                             "a/b", "a\\b", "C:foo", "foo. ", "a<b>c"}) {
    const base::FilePath dir = GetPartialDownloadAppDir(cache_root, app_id);
    EXPECT_EQ(dir.DirName(), expected_root) << app_id;
    const std::string base_name = dir.BaseName().MaybeAsASCII();
    EXPECT_EQ(base_name.size(), 32u) << app_id;
    EXPECT_TRUE(std::ranges::all_of(base_name, [](char c) {
      return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    })) << app_id;
  }

  EXPECT_EQ(GetPartialDownloadAppDir(cache_root, "app_id"),
            GetPartialDownloadAppDir(cache_root, "app_id"));
  EXPECT_NE(GetPartialDownloadAppDir(cache_root, "AppId"),
            GetPartialDownloadAppDir(cache_root, "appid"));
}

TEST(UpdateClientUtils, GetPartialDownloadDir) {
  const base::FilePath cache_root(FILE_PATH_LITERAL("/cache"));
  const std::string upper_hash(64, 'A');
  const std::string lower_hash(64, 'a');

  EXPECT_TRUE(
      GetPartialDownloadDir(base::FilePath(), "app_id", lower_hash).empty());
  EXPECT_TRUE(GetPartialDownloadDir(cache_root, "", lower_hash).empty());
  EXPECT_TRUE(GetPartialDownloadDir(cache_root, "app_id", "").empty());
  EXPECT_TRUE(GetPartialDownloadDir(cache_root, "app_id", std::string(63, 'a'))
                  .empty());
  EXPECT_TRUE(GetPartialDownloadDir(cache_root, "app_id", std::string(65, 'a'))
                  .empty());
  EXPECT_TRUE(GetPartialDownloadDir(cache_root, "app_id", std::string(64, 'g'))
                  .empty());

  const base::FilePath dir =
      GetPartialDownloadDir(cache_root, "app_id", upper_hash);
  EXPECT_EQ(
      dir,
      GetPartialDownloadAppDir(cache_root, "app_id").AppendUTF8(lower_hash));
  EXPECT_EQ(dir.DirName(), GetPartialDownloadAppDir(cache_root, "app_id"));
}

TEST(UpdateClientUtils, PurgePartialDownloads) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath cache_root = cache_dir.GetPath();

  const base::FilePath app1_part = GetPartialDownloadAppDir(cache_root, "app1")
                                       .AppendASCII("h1")
                                       .Append(kPartialPayloadFileName);
  const base::FilePath app2_part = GetPartialDownloadAppDir(cache_root, "app2")
                                       .AppendASCII("h2")
                                       .Append(kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(app1_part.DirName()));
  ASSERT_TRUE(base::CreateDirectory(app2_part.DirName()));
  ASSERT_TRUE(base::WriteFile(app1_part, "partial1"));
  ASSERT_TRUE(base::WriteFile(app2_part, "partial2"));

  // Empty or unrelated app IDs leave existing cache entries untouched.
  PurgePartialDownloads(cache_root, "");
  PurgePartialDownloads(cache_root, "../app1");
  EXPECT_TRUE(base::PathExists(app1_part));

  // Purging `app1` removes only its subtree and preserves `app2`.
  PurgePartialDownloads(cache_root, "app1");
  EXPECT_FALSE(base::PathExists(GetPartialDownloadAppDir(cache_root, "app1")));
  EXPECT_TRUE(base::PathExists(app2_part));

  // Purging the last app also prunes the `url_fetcher_partial` root directory.
  PurgePartialDownloads(cache_root, "app2");
  EXPECT_FALSE(base::PathExists(cache_root.AppendASCII(kUrlFetcherPartialDir)));
}

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
TEST(UpdateClientUtils, PurgePartialDownloadsLinks) {
  // Purging does nothing when `url_fetcher_partial` itself is a link.
  {
    base::ScopedTempDir cache_dir;
    ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
    base::ScopedTempDir external_dir;
    ASSERT_TRUE(external_dir.CreateUniqueTempDir());
    const base::FilePath cache_root = cache_dir.GetPath();
    const base::FilePath partial_root =
        cache_root.AppendASCII(kUrlFetcherPartialDir);
    const base::FilePath external_app_part =
        external_dir.GetPath()
            .Append(GetPartialDownloadAppDir(cache_root, "app1").BaseName())
            .AppendASCII("h1")
            .Append(kPartialPayloadFileName);
    ASSERT_TRUE(base::CreateDirectory(external_app_part.DirName()));
    ASSERT_TRUE(base::WriteFile(external_app_part, "external"));

    std::optional<ScopedDirLink> root_link =
        ScopedDirLink::Create(partial_root, external_dir.GetPath());
    ASSERT_TRUE(root_link.has_value());

    PurgePartialDownloads(cache_root, "app1");
    EXPECT_TRUE(base::IsLink(partial_root));
    EXPECT_TRUE(base::PathExists(external_app_part));
  }

  // Purging a linked app directory removes only the link without following it.
  {
    base::ScopedTempDir cache_dir2;
    ASSERT_TRUE(cache_dir2.CreateUniqueTempDir());
    base::ScopedTempDir external_dir2;
    ASSERT_TRUE(external_dir2.CreateUniqueTempDir());
    const base::FilePath cache_root2 = cache_dir2.GetPath();
    const base::FilePath external_sub2 =
        external_dir2.GetPath().AppendASCII("sub");
    const base::FilePath external_keep2 = external_sub2.AppendASCII("keep.txt");
    ASSERT_TRUE(base::CreateDirectory(external_sub2));
    ASSERT_TRUE(base::WriteFile(external_keep2, "keep"));

    const base::FilePath app_dir =
        GetPartialDownloadAppDir(cache_root2, "app1");
    ASSERT_TRUE(base::CreateDirectory(app_dir.DirName()));
    std::optional<ScopedDirLink> app_link =
        ScopedDirLink::Create(app_dir, external_dir2.GetPath());
    ASSERT_TRUE(app_link.has_value());

    PurgePartialDownloads(cache_root2, "app1");
    EXPECT_FALSE(base::IsLink(app_dir));
    EXPECT_FALSE(base::PathExists(app_dir));
    EXPECT_FALSE(
        base::PathExists(cache_root2.AppendASCII(kUrlFetcherPartialDir)));
    EXPECT_TRUE(base::PathExists(external_keep2));
  }
}
#endif  // BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)

TEST(UpdateClientUtils, CleanupStalePartialDownloads) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const base::FilePath cache_root = cache_dir.GetPath();
  const base::FilePath partial_root =
      cache_root.AppendASCII(kUrlFetcherPartialDir);
  const base::Time cutoff = base::Time::Now() - kPartialDownloadTtl;
  const base::Time expired_time = cutoff - base::Hours(1);

  const base::FilePath mixed_app_dir =
      GetPartialDownloadAppDir(cache_root, "app_mixed");
  const base::FilePath fresh_part =
      mixed_app_dir.AppendASCII("h_fresh").Append(kPartialPayloadFileName);
  const base::FilePath expired_in_mixed =
      mixed_app_dir.AppendASCII("h_expired").Append(kPartialPayloadFileName);
  const base::FilePath expired_empty_part =
      GetPartialDownloadAppDir(cache_root, "app_empty_expired")
          .AppendASCII("h3")
          .Append(kPartialPayloadFileName);
  const base::FilePath fresh_empty_part =
      GetPartialDownloadAppDir(cache_root, "app_empty_fresh")
          .AppendASCII("h4")
          .Append(kPartialPayloadFileName);
  const base::FilePath expired_missing_part_dir =
      GetPartialDownloadAppDir(cache_root, "app_missing_expired")
          .AppendASCII("h5");
  const base::FilePath fresh_missing_part_dir =
      GetPartialDownloadAppDir(cache_root, "app_missing_fresh")
          .AppendASCII("h6");
  const base::FilePath dir_named_part =
      GetPartialDownloadAppDir(cache_root, "app_dir_named")
          .AppendASCII("h7")
          .Append(kPartialPayloadFileName);
  const base::FilePath stray_root_file = partial_root.AppendASCII("stray_root");
  const base::FilePath stray_app_file = mixed_app_dir.AppendASCII("stray_app");
  const base::FilePath stray_only_app_dir =
      GetPartialDownloadAppDir(cache_root, "app_stray_only");
  const base::FilePath stray_only_file = stray_only_app_dir.AppendASCII("file");

  ASSERT_TRUE(base::CreateDirectory(fresh_part.DirName()));
  ASSERT_TRUE(base::CreateDirectory(expired_in_mixed.DirName()));
  ASSERT_TRUE(base::CreateDirectory(expired_empty_part.DirName()));
  ASSERT_TRUE(base::CreateDirectory(fresh_empty_part.DirName()));
  ASSERT_TRUE(base::CreateDirectory(expired_missing_part_dir));
  ASSERT_TRUE(base::CreateDirectory(fresh_missing_part_dir));
  ASSERT_TRUE(base::CreateDirectory(dir_named_part));
  ASSERT_TRUE(base::CreateDirectory(stray_only_app_dir));

  ASSERT_TRUE(base::WriteFile(fresh_part, "fresh"));
  ASSERT_TRUE(base::WriteFile(expired_in_mixed, "expired"));
  ASSERT_TRUE(base::WriteFile(expired_empty_part, ""));
  ASSERT_TRUE(base::WriteFile(fresh_empty_part, ""));
  ASSERT_TRUE(base::WriteFile(stray_root_file, "stray"));
  ASSERT_TRUE(base::WriteFile(stray_app_file, "stray"));
  ASSERT_TRUE(base::WriteFile(stray_only_file, "stray"));

  ASSERT_TRUE(base::TouchFile(expired_in_mixed, expired_time, expired_time));
  ASSERT_TRUE(base::TouchFile(expired_empty_part, expired_time, expired_time));
  ASSERT_TRUE(
      base::TouchFile(expired_missing_part_dir, expired_time, expired_time));

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());
  const base::FilePath external_sub = external_dir.GetPath().AppendASCII("sub");
  const base::FilePath external_keep = external_sub.AppendASCII("keep.txt");
  ASSERT_TRUE(base::CreateDirectory(external_sub));
  ASSERT_TRUE(base::WriteFile(external_keep, "keep"));
  const base::FilePath root_symlink = partial_root.AppendASCII("symlink_app");
  const base::FilePath hash_symlink =
      GetPartialDownloadAppDir(cache_root, "app_symlink_hash")
          .AppendASCII("h_sym");
  const base::FilePath part_symlink =
      GetPartialDownloadAppDir(cache_root, "app_symlink_part")
          .AppendASCII("h_part")
          .Append(kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(hash_symlink.DirName()));
  ASSERT_TRUE(base::CreateDirectory(part_symlink.DirName()));
  std::optional<ScopedDirLink> root_link =
      ScopedDirLink::Create(root_symlink, external_dir.GetPath());
  std::optional<ScopedDirLink> hash_link =
      ScopedDirLink::Create(hash_symlink, external_dir.GetPath());
  std::optional<ScopedDirLink> part_link =
      ScopedDirLink::Create(part_symlink, external_dir.GetPath());
  ASSERT_TRUE(root_link.has_value());
  ASSERT_TRUE(hash_link.has_value());
  ASSERT_TRUE(part_link.has_value());
#endif  // BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)

  CleanupStalePartialDownloads(cache_root, cutoff);

  // Mixed app keeps its fresh hash dir and app dir, but removes the expired
  // hash dir and stray file.
  EXPECT_TRUE(base::PathExists(fresh_part));
  EXPECT_TRUE(base::DirectoryExists(mixed_app_dir));
  EXPECT_FALSE(base::PathExists(expired_in_mixed.DirName()));
  EXPECT_FALSE(base::PathExists(stray_app_file));

  // Fresh empty/missing dirs are preserved; expired/invalid ones are deleted.
  EXPECT_TRUE(base::PathExists(fresh_empty_part));
  EXPECT_TRUE(base::DirectoryExists(fresh_missing_part_dir));
  EXPECT_FALSE(base::PathExists(expired_empty_part.DirName().DirName()));
  EXPECT_FALSE(base::PathExists(expired_missing_part_dir.DirName()));
  EXPECT_FALSE(base::PathExists(dir_named_part.DirName().DirName()));

  // Stray files are removed and no-longer-needed parent dirs are pruned.
  EXPECT_FALSE(base::PathExists(stray_root_file));
  EXPECT_FALSE(base::PathExists(stray_only_app_dir));

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
  EXPECT_FALSE(base::IsLink(root_symlink));
  EXPECT_FALSE(base::PathExists(root_symlink));
  EXPECT_FALSE(base::PathExists(hash_symlink.DirName()));
  EXPECT_FALSE(base::PathExists(part_symlink.DirName().DirName()));
  EXPECT_TRUE(base::PathExists(external_keep));
#endif  // BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)

  // Once all remaining entries expire, `url_fetcher_partial` itself is pruned.
  EXPECT_TRUE(base::DirectoryExists(partial_root));
  CleanupStalePartialDownloads(cache_root, base::Time::Now() + base::Hours(1));
  EXPECT_FALSE(base::PathExists(partial_root));
}

TEST(UpdateClientUtils, CleanupStalePartialDownloadsEmptyCacheRootDoesNothing) {
  base::FilePath original_dir;
  ASSERT_TRUE(base::GetCurrentDirectory(&original_dir));
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  ASSERT_TRUE(base::SetCurrentDirectory(temp_dir.GetPath()));
  // Declared after `temp_dir` so CWD is restored before `temp_dir` deletes the
  // directory (required on Windows).
  base::ScopedClosureRunner restore_dir(base::BindOnce(
      [](const base::FilePath& dir) {
        EXPECT_TRUE(base::SetCurrentDirectory(dir));
      },
      original_dir));

  const base::FilePath stray_file = temp_dir.GetPath()
                                        .AppendASCII(kUrlFetcherPartialDir)
                                        .AppendASCII("stray.txt");
  ASSERT_TRUE(base::CreateDirectory(stray_file.DirName()));
  ASSERT_TRUE(base::WriteFile(stray_file, "stray"));

  CleanupStalePartialDownloads(base::FilePath(), base::Time::Max());
  EXPECT_TRUE(base::PathExists(stray_file));
}

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
TEST(UpdateClientUtils, CleanupStalePartialDownloadsSkipsLinkedRoot) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());
  const base::FilePath cache_root = cache_dir.GetPath();
  const base::FilePath partial_root =
      cache_root.AppendASCII(kUrlFetcherPartialDir);
  const base::Time cutoff = base::Time::Now() - kPartialDownloadTtl;
  const base::Time expired_time = cutoff - base::Hours(1);

  const base::FilePath external_part =
      external_dir.GetPath().AppendASCII("app").AppendASCII("h1").Append(
          kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(external_part.DirName()));
  ASSERT_TRUE(base::WriteFile(external_part, "expired"));
  ASSERT_TRUE(base::TouchFile(external_part, expired_time, expired_time));

  std::optional<ScopedDirLink> root_link =
      ScopedDirLink::Create(partial_root, external_dir.GetPath());
  ASSERT_TRUE(root_link.has_value());

  CleanupStalePartialDownloads(cache_root, cutoff);
  EXPECT_TRUE(base::IsLink(partial_root));
  EXPECT_TRUE(base::PathExists(external_part));
}
#endif  // BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)

}  // namespace update_client
