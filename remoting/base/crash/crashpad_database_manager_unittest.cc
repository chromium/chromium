// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_database_manager.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "build/build_config.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/crashpad/crashpad/client/crash_report_database.h"
#include "third_party/crashpad/crashpad/client/settings.h"

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "base/containers/span.h"
#include "remoting/base/crash/crashpad_database_platform.h"
#include "remoting/base/crash/crashpad_database_posix.h"
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_LINUX)
#include "remoting/base/crash/crashpad_database_linux.h"
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_MAC)
#include <limits.h>

#include "remoting/base/crash/crashpad_database_mac.h"
#endif  // BUILDFLAG(IS_MAC)

namespace remoting {

namespace {

class TestLogger : public CrashpadDatabaseManager::Logger {
 public:
  void Log(std::string_view message) const override {
    logged_messages_.emplace_back(message);
  }

  void LogError(std::string_view message) const override {
    logged_errors_.emplace_back(message);
  }

  const std::vector<std::string>& logged_messages() const {
    return logged_messages_;
  }

  const std::vector<std::string>& logged_errors() const {
    return logged_errors_;
  }

 private:
  mutable std::vector<std::string> logged_messages_;
  mutable std::vector<std::string> logged_errors_;
};

}  // namespace

class CrashpadDatabaseManagerTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  base::ScopedTempDir temp_dir_;
  TestLogger logger_;
};

TEST_F(CrashpadDatabaseManagerTest, InitializeWithCustomPath) {
  CrashpadDatabaseManager manager(logger_);
  base::FilePath db_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("crash_db"));

  EXPECT_TRUE(manager.InitializeCrashpadDatabase(db_path));
  EXPECT_TRUE(base::DirectoryExists(db_path));
  EXPECT_TRUE(logger_.logged_errors().empty());
}

TEST_F(CrashpadDatabaseManagerTest, EnableReportUploads) {
  CrashpadDatabaseManager manager(logger_);
  base::FilePath db_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("crash_db"));

  ASSERT_TRUE(manager.InitializeCrashpadDatabase(db_path));
  std::unique_ptr<crashpad::CrashReportDatabase> database =
      crashpad::CrashReportDatabase::InitializeWithoutCreating(db_path);
  ASSERT_TRUE(database);
  ASSERT_TRUE(database->GetSettings());

  bool uploads_enabled = true;
  ASSERT_TRUE(database->GetSettings()->GetUploadsEnabled(&uploads_enabled));
  EXPECT_FALSE(uploads_enabled);

  EXPECT_TRUE(manager.EnableReportUploads());
  ASSERT_TRUE(database->GetSettings()->GetUploadsEnabled(&uploads_enabled));
  EXPECT_TRUE(uploads_enabled);
  EXPECT_TRUE(logger_.logged_errors().empty());
}

TEST_F(CrashpadDatabaseManagerTest, EnableReportUploadsFailsWithoutDatabase) {
  CrashpadDatabaseManager manager(logger_);
  EXPECT_FALSE(manager.EnableReportUploads());
  ASSERT_EQ(logger_.logged_errors().size(), 1u);
  EXPECT_THAT(logger_.logged_errors()[0], testing::HasSubstr("enable"));
}

TEST_F(CrashpadDatabaseManagerTest, EmptyDatabasePathFailsInitialization) {
  CrashpadDatabaseManager manager(logger_);
  const base::FilePath db_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("crash_db"));
  ASSERT_TRUE(manager.InitializeCrashpadDatabase(db_path));

  EXPECT_FALSE(
      manager.InitializeCrashpadDatabaseAtResolvedPath(base::FilePath()));
  ASSERT_EQ(logger_.logged_errors().size(), 1u);
  EXPECT_THAT(logger_.logged_errors()[0], testing::HasSubstr("empty"));
  // Failed re-initialization must reset the previously opened database handle.
  EXPECT_FALSE(manager.EnableReportUploads());
#if BUILDFLAG(IS_MAC)
  EXPECT_TRUE(internal::ResolveCrashpadDatabasePathFromConfigDirForTesting(
                  base::FilePath())
                  .empty());
  const base::FilePath config_dir = temp_dir_.GetPath();
  EXPECT_EQ(
      internal::ResolveCrashpadDatabasePathFromConfigDirForTesting(config_dir),
      config_dir.Append(FILE_PATH_LITERAL("crashpad")));
#endif
}

TEST_F(CrashpadDatabaseManagerTest, LogAndCleanupReportsEmptyDatabase) {
  CrashpadDatabaseManager manager(logger_);
  base::FilePath db_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("crash_db"));

  ASSERT_TRUE(manager.InitializeCrashpadDatabase(db_path));
  manager.LogCompletedCrashpadReports();
  manager.LogPendingCrashpadReports();
  EXPECT_TRUE(manager.CleanupCompletedCrashpadReports());
  EXPECT_TRUE(logger_.logged_errors().empty());
}

TEST_F(CrashpadDatabaseManagerTest, LogAndCleanupWithReports) {
  base::FilePath db_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("crash_db"));
  auto database = crashpad::CrashReportDatabase::Initialize(db_path);
  ASSERT_TRUE(database);

  std::unique_ptr<crashpad::CrashReportDatabase::NewReport> new_report;
  ASSERT_EQ(database->PrepareNewCrashReport(&new_report),
            crashpad::CrashReportDatabase::kNoError);
  const std::string dummy_dump = "minidump content";
  ASSERT_TRUE(
      new_report->Writer()->Write(dummy_dump.data(), dummy_dump.size()));
  crashpad::UUID uuid;
  ASSERT_EQ(database->FinishedWritingCrashReport(std::move(new_report), &uuid),
            crashpad::CrashReportDatabase::kNoError);

  std::unique_ptr<const crashpad::CrashReportDatabase::UploadReport>
      upload_report;
  ASSERT_EQ(database->GetReportForUploading(uuid, &upload_report),
            crashpad::CrashReportDatabase::kNoError);
  ASSERT_EQ(
      database->RecordUploadComplete(std::move(upload_report), "test_crash_id"),
      crashpad::CrashReportDatabase::kNoError);

  CrashpadDatabaseManager manager(logger_);
  ASSERT_TRUE(manager.InitializeCrashpadDatabase(db_path));
  manager.LogCompletedCrashpadReports();
  manager.LogPendingCrashpadReports();
  EXPECT_TRUE(manager.CleanupCompletedCrashpadReports());

  EXPECT_TRUE(logger_.logged_errors().empty());
  bool found_created_timestamp = false;
  for (const auto& msg : logger_.logged_messages()) {
    if (msg.find("created:") != std::string::npos &&
        msg.find("UTC") != std::string::npos) {
      found_created_timestamp = true;
    }
  }
  EXPECT_TRUE(found_created_timestamp);
}

TEST_F(CrashpadDatabaseManagerTest, GetCrashpadDatabasePathIsNonEmpty) {
  EXPECT_FALSE(GetCrashpadDatabasePath().empty());
}

TEST_F(CrashpadDatabaseManagerTest, GetCrashpadDatabasePathWithoutCreating) {
  const base::FilePath path = GetCrashpadDatabasePathWithoutCreating();
#if BUILDFLAG(IS_LINUX)
  if (!path.empty()) {
    EXPECT_FALSE(path.BaseName().AsUTF8Unsafe().starts_with("crd_crashpad."));
  }
#else
  EXPECT_FALSE(path.empty());
  EXPECT_EQ(path, GetCrashpadDatabasePath());
  EXPECT_EQ(path.BaseName().value(), FILE_PATH_LITERAL("crashpad"));
#endif
}

TEST_F(CrashpadDatabaseManagerTest, IsValidCrashpadUploadUrlOverride) {
  constexpr std::string_view kValidUrls[] = {
      "https://clients2.google.com/cr/staging_report",
      "https://example.com:8443/upload?foo=1",
      "https://my-host.corp.example.com/",
      "http://127.0.0.1/cr/report",
      "http://127.0.0.1:8080/cr/report",
      "http://localhost:9000/cr/report",
      "http://LocalHost/x",
      "https://127.0.0.1:65535/cr/report",
  };
  for (std::string_view url : kValidUrls) {
    EXPECT_TRUE(IsValidCrashpadUploadUrlOverride(url)) << url;
  }

  constexpr std::string_view kInvalidUrls[] = {
      "",
      "http://example.com/cr/report",
      "http://127.0.0.1.example.com/x",
      "http://localhost.example.com/x",
      "http://127.0.0.1@example.com/x",
      "http://127.0.0.2/x",
      "HTTP://127.0.0.1/x",
      "https://clients2.google.com",
      "https://host?q=/x",
      "https://host#/x",
      "https://example.com:8443/upload?foo=1#frag",
      "https://example.com/cr/report#frag",
      "https://user:pass@clients2.google.com/cr/report",
      "http://127.0.0.1:0/cr/report",
      "http://127.0.0.1:+80/x",
      "https://host:/x",
      "http://127.0.0.1:99999/cr/report",
      "https://[2001:db8::1]/cr/report",
      "http://[::1]/cr/report",
      "http://localhost./x",
      "https://example.com./x",
      "https://.example.com/cr/report",
      "https://-example.com/cr/report",
      "https://example-/x",
      "https://example.com-/x",
      "https://example-.com/x",
      "https://sub.-example.com/x",
      "https://exa..mple.com/cr/report",
      "HTTPS://clients2.google.com/cr/report",
      "ftp://127.0.0.1/cr/report",
      "https://clients2.google.com/cr/report ",
      "https://clients2.google.com/cr/\nreport",
      "https://ex\xC3\xA4mple.com/cr/report",
  };
  for (std::string_view url : kInvalidUrls) {
    EXPECT_FALSE(IsValidCrashpadUploadUrlOverride(url)) << url;
  }

  constexpr std::string_view kPrefix = "https://example.com/";
  const std::string max_len_url =
      std::string(kPrefix) +
      std::string(kMaxCrashpadUploadUrlChars - kPrefix.size(), 'a');
  EXPECT_EQ(max_len_url.size(), kMaxCrashpadUploadUrlChars);
  EXPECT_TRUE(IsValidCrashpadUploadUrlOverride(max_len_url));
  EXPECT_FALSE(IsValidCrashpadUploadUrlOverride(max_len_url + "a"));
}

TEST_F(CrashpadDatabaseManagerTest,
       InitializeWithoutCreatingDoesNotCreateDirectory) {
  CrashpadDatabaseManager manager(logger_);
  base::FilePath db_path =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("nonexistent_crash_db"));

  EXPECT_FALSE(manager.InitializeCrashpadDatabaseWithoutCreating(db_path));
  ASSERT_EQ(logger_.logged_errors().size(), 1u);
  EXPECT_THAT(logger_.logged_errors()[0], testing::HasSubstr("does not exist"));
  EXPECT_FALSE(base::PathExists(db_path));
  EXPECT_FALSE(IsInitializedCrashpadDatabase(base::FilePath()));
  EXPECT_FALSE(IsInitializedCrashpadDatabase(db_path));

  // An existing but uninitialized empty directory must also remain untouched
  // (no Crashpad subdirectories or metadata files created inside it).
  base::FilePath empty_dir =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("empty_dir"));
  ASSERT_TRUE(base::CreateDirectory(empty_dir));
  EXPECT_FALSE(IsInitializedCrashpadDatabase(empty_dir));
  const size_t errors_before_empty_dir = logger_.logged_errors().size();
  EXPECT_FALSE(manager.InitializeCrashpadDatabaseWithoutCreating(empty_dir));
  ASSERT_EQ(logger_.logged_errors().size(), errors_before_empty_dir + 1u);
  bool empty_dir_trusted = true;
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
  if (geteuid() == 0 &&
      !HasTrustedCrashpadDatabaseAncestors(empty_dir, geteuid())) {
    empty_dir_trusted = false;
  }
#endif
  if (empty_dir_trusted) {
    EXPECT_THAT(logger_.logged_errors().back(),
                testing::HasSubstr("not initialized"));
  } else {
    EXPECT_THAT(logger_.logged_errors().back(),
                testing::HasSubstr("untrusted"));
  }
  EXPECT_TRUE(base::IsDirectoryEmpty(empty_dir));

  ASSERT_NE(crashpad::CrashReportDatabase::Initialize(db_path), nullptr);
  EXPECT_TRUE(IsInitializedCrashpadDatabase(db_path));
  EXPECT_TRUE(IsInitializedCrashpadDatabase(db_path.AsEndingWithSeparator()));

  bool can_open_in_temp_dir = true;
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
  // When running as root with temp_dir_ under world-writable /tmp, root
  // ancestor validation intentionally refuses to open the database.
  if (geteuid() == 0 &&
      !HasTrustedCrashpadDatabaseAncestors(db_path, geteuid())) {
    EXPECT_FALSE(manager.InitializeCrashpadDatabaseWithoutCreating(db_path));
    can_open_in_temp_dir = false;
  }
#endif
  if (can_open_in_temp_dir) {
    EXPECT_TRUE(manager.InitializeCrashpadDatabaseWithoutCreating(db_path));

    // Read-only initialization allows logging cached reports but drops the
    // underlying Crashpad handle so mutating methods fail safely.
    const size_t errors_before_log = logger_.logged_errors().size();
    manager.LogCompletedCrashpadReports();
    manager.LogPendingCrashpadReports();
    EXPECT_EQ(logger_.logged_errors().size(), errors_before_log);
    EXPECT_FALSE(manager.EnableReportUploads());
    EXPECT_FALSE(manager.CleanupCompletedCrashpadReports());

    // Reusing the manager with a failing read-only initialization resets prior
    // loaded state so subsequent logging reports uninitialized.
    EXPECT_FALSE(manager.InitializeCrashpadDatabaseWithoutCreating(empty_dir));
    const size_t errors_after_failed_reinit = logger_.logged_errors().size();
    manager.LogCompletedCrashpadReports();
    EXPECT_GT(logger_.logged_errors().size(), errors_after_failed_reinit);
  }

  // Partially initialized database: removing a required subdirectory or
  // replacing it with a regular file must be rejected.
  const base::FilePath partial_db =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("partial_crash_db"));
  ASSERT_NE(crashpad::CrashReportDatabase::Initialize(partial_db), nullptr);
  const base::FilePath attachments_path =
      partial_db.Append(FILE_PATH_LITERAL("attachments"));
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
  // World-writable database root or subdirectories must be rejected.
  ASSERT_EQ(chmod(attachments_path.value().c_str(), 0777), 0);
  EXPECT_FALSE(IsInitializedCrashpadDatabase(partial_db));
  ASSERT_EQ(chmod(attachments_path.value().c_str(), 0700), 0);
  ASSERT_EQ(chmod(partial_db.value().c_str(), 0777), 0);
  EXPECT_FALSE(IsInitializedCrashpadDatabase(partial_db));
  ASSERT_EQ(chmod(partial_db.value().c_str(), 0700), 0);
#endif
  ASSERT_TRUE(base::DeletePathRecursively(attachments_path));
  EXPECT_FALSE(IsInitializedCrashpadDatabase(partial_db));
  EXPECT_FALSE(manager.InitializeCrashpadDatabaseWithoutCreating(partial_db));
  ASSERT_TRUE(base::WriteFile(attachments_path, "not a directory"));
  EXPECT_FALSE(IsInitializedCrashpadDatabase(partial_db));
  EXPECT_FALSE(manager.InitializeCrashpadDatabaseWithoutCreating(partial_db));

#if !BUILDFLAG(IS_WIN)
  // Replacing a required subdirectory with a symlink must be rejected.
  ASSERT_TRUE(base::DeleteFile(attachments_path));
  const base::FilePath external_dir =
      temp_dir_.GetPath().Append("external_attachments");
  ASSERT_TRUE(base::CreateDirectory(external_dir));
  ASSERT_TRUE(base::CreateSymbolicLink(external_dir, attachments_path));
  EXPECT_FALSE(IsInitializedCrashpadDatabase(partial_db));
  EXPECT_FALSE(manager.InitializeCrashpadDatabaseWithoutCreating(partial_db));

  // Symlink database paths (with or without trailing separators or `/.`) must
  // be rejected.
  base::FilePath symlink_path = temp_dir_.GetPath().Append("db_symlink");
  ASSERT_TRUE(base::CreateSymbolicLink(db_path, symlink_path));
  EXPECT_FALSE(IsInitializedCrashpadDatabase(symlink_path));
  EXPECT_FALSE(manager.InitializeCrashpadDatabaseWithoutCreating(symlink_path));
  const base::FilePath symlink_with_slash =
      symlink_path.AsEndingWithSeparator();
  EXPECT_FALSE(IsInitializedCrashpadDatabase(symlink_with_slash));
  EXPECT_FALSE(
      manager.InitializeCrashpadDatabaseWithoutCreating(symlink_with_slash));
  const base::FilePath symlink_with_dot = symlink_path.Append(".");
  EXPECT_FALSE(IsInitializedCrashpadDatabase(symlink_with_dot));
  EXPECT_FALSE(
      manager.InitializeCrashpadDatabaseWithoutCreating(symlink_with_dot));
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
  std::optional<ScopedEffectiveCredentials> creds =
      ScopedEffectiveCredentials::SwitchTo(geteuid(), getegid());
  EXPECT_TRUE(creds.has_value());
#endif
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
namespace {

struct OwnerAndModeCase {
  const char* name;
  uid_t uid;
  gid_t gid;
  mode_t mode;
  bool expected;
};

class TrustedCrashpadDatabaseOwnerAndModeTest
    : public testing::TestWithParam<OwnerAndModeCase> {};

TEST_P(TrustedCrashpadDatabaseOwnerAndModeTest, MatchesExpected) {
  const OwnerAndModeCase& test_case = GetParam();
  EXPECT_EQ(IsTrustedCrashpadDatabaseOwnerAndMode(test_case.uid, test_case.gid,
                                                  test_case.mode),
            test_case.expected);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    TrustedCrashpadDatabaseOwnerAndModeTest,
    testing::Values(
        OwnerAndModeCase{"RootOwnerOnly0700", 0, 0, 0700, true},
        OwnerAndModeCase{"RootWorldReadable0755", 0, 0, 0755, true},
        OwnerAndModeCase{"RootGroupWritable0770", 0, 0, 0770, false},
        OwnerAndModeCase{"RootWorldWritable0702", 0, 0, 0702, false},
        OwnerAndModeCase{"NonRootGidZero0700", 501, 0, 0700, false},
        OwnerAndModeCase{"NonRootOwnerOnly0700", 501, 20, 0700, true},
        OwnerAndModeCase{"NonRootGroupWritable0770", 501, 20, 0770, true},
        OwnerAndModeCase{"NonRootWorldWritable0702", 501, 20, 0702, false},
        OwnerAndModeCase{"NonRootAllWritable0777", 501, 20, 0777, false}),
    [](const testing::TestParamInfo<OwnerAndModeCase>& info) {
      return info.param.name;
    });

#if BUILDFLAG(IS_MAC)
struct MacVarAncestorCase {
  const char* name;
  const char* path;
  bool expected;
};

class MacVarCrashpadDatabaseAncestorsTest
    : public testing::TestWithParam<MacVarAncestorCase> {};

TEST_P(MacVarCrashpadDatabaseAncestorsTest, MatchesExpected) {
  // On macOS, `/var` is a root-owned symlink to `private/var`; verify accepted
  // `/var/...` paths and rejected paths exercising the suffix loop,
  // `components[1] == "var"`, and `components.size() >= 3` boundary.
  const MacVarAncestorCase& test_case = GetParam();
  EXPECT_EQ(HasTrustedCrashpadDatabaseAncestors(base::FilePath(test_case.path),
                                                /*target_uid=*/0),
            test_case.expected);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    MacVarCrashpadDatabaseAncestorsTest,
    testing::Values(MacVarAncestorCase{"VarRootChild",
                                       "/var/root/nonexistent_crashpad_db",
                                       true},
                    MacVarAncestorCase{"VarDirectChild",
                                       "/var/nonexistent_crashpad_db", true},
                    MacVarAncestorCase{"VarTmpWorldWritable",
                                       "/var/tmp/nonexistent_crashpad_db",
                                       false},
                    MacVarAncestorCase{"VarMissingIntermediate",
                                       "/var/nonexistent_dir/crashpad", false},
                    MacVarAncestorCase{"EtcSymlinkNotRewritten",
                                       "/etc/nonexistent_crashpad_db", false}),
    [](const testing::TestParamInfo<MacVarAncestorCase>& info) {
      return info.param.name;
    });
#endif  // BUILDFLAG(IS_MAC)

}  // namespace

TEST_F(CrashpadDatabaseManagerTest, HasTrustedCrashpadDatabaseAncestors) {
  // Top-level path has only `/` as an ancestor. Use `/`'s owner UID so the
  // positive check works both on standard POSIX hosts (UID 0) and inside
  // user-namespace sandboxes where `/` is mapped to the sandbox UID.
  struct stat root_st = {};
  ASSERT_EQ(lstat("/", &root_st), 0);
  EXPECT_TRUE(HasTrustedCrashpadDatabaseAncestors(
      base::FilePath("/nonexistent_crashpad_db"), root_st.st_uid));

  // Parent traversal (`..`) and empty paths are always rejected.
  EXPECT_FALSE(HasTrustedCrashpadDatabaseAncestors(base::FilePath(), 0));
  EXPECT_FALSE(HasTrustedCrashpadDatabaseAncestors(
      base::FilePath("/var/lib/../tmp/crashpad"), 0));

  // Use temp_dir_ as the root prefix so subdirectory checks are exercised
  // deterministically without `/tmp` (mode 1777) rejecting earlier.
  const base::FilePath prefix = temp_dir_.GetPath();
  ASSERT_EQ(chmod(prefix.value().c_str(), 0700), 0);
  const base::FilePath real_parent = prefix.Append("real_parent");
  ASSERT_TRUE(base::CreateDirectory(real_parent));
  ASSERT_EQ(chmod(real_parent.value().c_str(), 0700), 0);

  // Positive baseline: trusted non-symlink ancestors owned by target_uid pass.
  EXPECT_TRUE(HasTrustedCrashpadDatabaseAncestorsForTesting(
      real_parent.Append("crashpad"), geteuid(), prefix));

  // Symlink ancestor is rejected regardless of target UID.
  const base::FilePath symlink_parent = prefix.Append("symlink_parent");
  ASSERT_TRUE(base::CreateSymbolicLink(real_parent, symlink_parent));
  EXPECT_FALSE(HasTrustedCrashpadDatabaseAncestorsForTesting(
      symlink_parent.Append("crashpad"), geteuid(), prefix));

  // Non-root ancestor is rejected when targeting UID 0.
  if (geteuid() != 0) {
    EXPECT_FALSE(HasTrustedCrashpadDatabaseAncestorsForTesting(
        real_parent.Append("crashpad"), /*target_uid=*/0, prefix));
  }

  // A world-writable ancestor directory is always rejected.
  const base::FilePath world_writable = prefix.Append("world_writable");
  ASSERT_TRUE(base::CreateDirectory(world_writable));
  ASSERT_EQ(chmod(world_writable.value().c_str(), 0777), 0);
  EXPECT_FALSE(HasTrustedCrashpadDatabaseAncestorsForTesting(
      world_writable.Append("crashpad"), geteuid(), prefix));
}

TEST_F(CrashpadDatabaseManagerTest, IsSingleThreadedChecksProcessThreads) {
  // `remoting_unittests` runs an IPC thread in `run_all_unittests.cc`, so the
  // live OS thread-count query must succeed with at least 2 threads and report
  // multi-threaded.
  EXPECT_THAT(internal::GetCurrentProcessThreadCount(),
              testing::Optional(testing::Ge(2u)));
  EXPECT_FALSE(IsSingleThreadedForTesting());
}

namespace {

struct SingleThreadCountCase {
  const char* name;
  std::optional<size_t> thread_count;
  bool expected;
};

class IsSingleThreadCountTest
    : public testing::TestWithParam<SingleThreadCountCase> {};

TEST_P(IsSingleThreadCountTest, MatchesExpected) {
  const SingleThreadCountCase& test_case = GetParam();
  EXPECT_EQ(IsSingleThreadCountForTesting(test_case.thread_count),
            test_case.expected);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    IsSingleThreadCountTest,
    testing::Values(SingleThreadCountCase{"Unavailable", std::nullopt, false},
                    SingleThreadCountCase{"ZeroThreads", 0u, false},
                    SingleThreadCountCase{"SingleThread", 1u, true},
                    SingleThreadCountCase{"MultiThread", 2u, false}),
    [](const testing::TestParamInfo<SingleThreadCountCase>& info) {
      return info.param.name;
    });

#if BUILDFLAG(IS_LINUX)
struct ProcTaskLinkCountCase {
  const char* name;
  nlink_t link_count;
  std::optional<size_t> expected;
};

class ProcTaskLinkCountTest
    : public testing::TestWithParam<ProcTaskLinkCountCase> {};

TEST_P(ProcTaskLinkCountTest, ConvertsLinkCount) {
  const ProcTaskLinkCountCase& test_case = GetParam();
  EXPECT_EQ(internal::ThreadCountFromProcTaskLinkCountForTesting(
                test_case.link_count),
            test_case.expected);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ProcTaskLinkCountTest,
    testing::Values(ProcTaskLinkCountCase{"ZeroLinks", 0, std::nullopt},
                    ProcTaskLinkCountCase{"OneLink", 1, std::nullopt},
                    ProcTaskLinkCountCase{"TwoLinksZeroThreads", 2, 0u},
                    ProcTaskLinkCountCase{"ThreeLinksOneThread", 3, 1u},
                    ProcTaskLinkCountCase{"FiveLinksThreeThreads", 5, 3u}),
    [](const testing::TestParamInfo<ProcTaskLinkCountCase>& info) {
      return info.param.name;
    });
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace

TEST_F(CrashpadDatabaseManagerTest,
       PrepareDatabaseForInspectionBindsGuardOnPosix) {
  const base::FilePath existing_dir =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("existing_dir"));
  ASSERT_TRUE(base::CreateDirectory(existing_dir));
  std::optional<base::ScopedClosureRunner> guard =
      internal::PrepareDatabaseForInspection(existing_dir, logger_);
  if (geteuid() == 0 &&
      !HasTrustedCrashpadDatabaseAncestors(existing_dir, geteuid())) {
    EXPECT_FALSE(guard.has_value());
    return;
  }
  ASSERT_TRUE(guard.has_value());
  // On POSIX, the inspection guard must bind the `ScopedEffectiveCredentials`
  // cleanup closure rather than returning an empty `ScopedClosureRunner`.
  EXPECT_TRUE(static_cast<bool>(*guard));
}

namespace {

// Stateful fake modeling macOS/XNU credential semantics: `setgroups()`
// normalizes an empty list to `{0}` and overwrites `egid` (`cr_groups[0]`),
// while `setegid()` updates both `egid` and `cr_groups[0]`.
class FakeXnuCredentialSyscalls : public ScopedEffectiveCredentials::Syscalls {
 public:
  uid_t euid_ = 0;
  gid_t egid_ = 0;
  std::optional<size_t> thread_count_ = 1u;
  std::vector<gid_t> groups_;
  bool fail_next_set_egid_ = false;
  bool fail_next_set_euid_ = false;

  uid_t GetEuid() const override { return euid_; }
  gid_t GetEgid() const override { return egid_; }
  std::optional<size_t> GetThreadCount() const override {
    return thread_count_;
  }
  std::optional<std::vector<gid_t>> GetGroups() const override {
    return groups_;
  }

  int SetGroups(base::span<const gid_t> new_groups) override {
    if (euid_ != 0) {
      errno = EPERM;
      return -1;
    }
    if (new_groups.empty()) {
      groups_ = {0};
    } else {
      groups_.assign(new_groups.begin(), new_groups.end());
    }
    egid_ = groups_[0];
    return 0;
  }

  int SetEgid(gid_t gid) override {
    if (fail_next_set_egid_) {
      fail_next_set_egid_ = false;
      errno = EPERM;
      return -1;
    }
    egid_ = gid;
    if (!groups_.empty()) {
      groups_[0] = gid;
    }
    return 0;
  }

  int SetEuid(uid_t uid) override {
    if (fail_next_set_euid_) {
      fail_next_set_euid_ = false;
      errno = EPERM;
      return -1;
    }
    euid_ = uid;
    return 0;
  }
};

}  // namespace

TEST(ScopedEffectiveCredentialsTest, RejectsNonRootUidWithGidZero) {
  FakeXnuCredentialSyscalls fake;
  fake.euid_ = 0;
  fake.egid_ = 0;
  fake.groups_ = {0, 20};

  EXPECT_FALSE(ScopedEffectiveCredentials::SwitchToForTesting(
                   /*uid=*/501, /*gid=*/0, fake)
                   .has_value());
  EXPECT_EQ(fake.euid_, 0u);
  EXPECT_EQ(fake.egid_, 0u);
  EXPECT_EQ(fake.groups_, (std::vector<gid_t>{0, 20}));
}

TEST(ScopedEffectiveCredentialsTest, RestoresXnuEgidOnDestruction) {
  FakeXnuCredentialSyscalls fake;
  fake.euid_ = 0;
  fake.egid_ = 0;
  fake.groups_ = {20, 80};  // First group differs from saved egid (0).

  {
    std::optional<ScopedEffectiveCredentials> creds =
        ScopedEffectiveCredentials::SwitchToForTesting(/*uid=*/501, /*gid=*/20,
                                                       fake);
    ASSERT_TRUE(creds.has_value());
    EXPECT_EQ(fake.euid_, 501u);
    EXPECT_EQ(fake.egid_, 20u);
    EXPECT_EQ(fake.groups_, (std::vector<gid_t>{20}));
  }

  EXPECT_EQ(fake.euid_, 0u);
  EXPECT_EQ(fake.egid_, 0u);
  EXPECT_EQ(fake.groups_, (std::vector<gid_t>{0, 80}));
}

TEST(ScopedEffectiveCredentialsTest,
     RestoresNonZeroXnuEgidWhenOrigGroupsEmpty) {
  FakeXnuCredentialSyscalls fake;
  fake.euid_ = 0;
  fake.egid_ = 20;
  fake.groups_.clear();

  {
    std::optional<ScopedEffectiveCredentials> creds =
        ScopedEffectiveCredentials::SwitchToForTesting(/*uid=*/501, /*gid=*/50,
                                                       fake);
    ASSERT_TRUE(creds.has_value());
    EXPECT_EQ(fake.euid_, 501u);
    EXPECT_EQ(fake.egid_, 50u);
    EXPECT_EQ(fake.groups_, (std::vector<gid_t>{50}));
  }

  EXPECT_EQ(fake.euid_, 0u);
  EXPECT_EQ(fake.egid_, 20u);
  EXPECT_EQ(fake.groups_, (std::vector<gid_t>{20}));
}

TEST(ScopedEffectiveCredentialsTest, RestoresXnuEgidOnSetEgidFailure) {
  FakeXnuCredentialSyscalls fake;
  fake.euid_ = 0;
  fake.egid_ = 0;
  fake.groups_ = {20, 80};
  fake.fail_next_set_egid_ = true;

  EXPECT_FALSE(ScopedEffectiveCredentials::SwitchToForTesting(
                   /*uid=*/501, /*gid=*/20, fake)
                   .has_value());
  EXPECT_EQ(fake.euid_, 0u);
  EXPECT_EQ(fake.egid_, 0u);
  EXPECT_EQ(fake.groups_, (std::vector<gid_t>{0, 80}));
}

TEST(ScopedEffectiveCredentialsTest, RestoresXnuEgidOnSetEuidFailure) {
  FakeXnuCredentialSyscalls fake;
  fake.euid_ = 0;
  fake.egid_ = 0;
  fake.groups_ = {20, 80};
  fake.fail_next_set_euid_ = true;

  EXPECT_FALSE(ScopedEffectiveCredentials::SwitchToForTesting(
                   /*uid=*/501, /*gid=*/20, fake)
                   .has_value());
  EXPECT_EQ(fake.euid_, 0u);
  EXPECT_EQ(fake.egid_, 0u);
  EXPECT_EQ(fake.groups_, (std::vector<gid_t>{0, 80}));
}

#if BUILDFLAG(IS_MAC)
TEST(ScopedEffectiveCredentialsTest, ClampsOversizedGroupsToNgroupsMaxOnMac) {
  EXPECT_TRUE(internal::ClampSupplementaryGroupsForTesting({}).empty());

  std::vector<gid_t> exact_limit(NGROUPS_MAX);
  for (size_t i = 0; i < exact_limit.size(); ++i) {
    exact_limit[i] = static_cast<gid_t>(100 + i);
  }
  EXPECT_EQ(internal::ClampSupplementaryGroupsForTesting(exact_limit).size(),
            static_cast<size_t>(NGROUPS_MAX));

  std::vector<gid_t> oversized(NGROUPS_MAX + 5);
  for (size_t i = 0; i < oversized.size(); ++i) {
    oversized[i] = static_cast<gid_t>(200 + i);
  }
  base::span<const gid_t> clamped =
      internal::ClampSupplementaryGroupsForTesting(oversized);
  ASSERT_EQ(clamped.size(), static_cast<size_t>(NGROUPS_MAX));
  EXPECT_EQ(clamped.front(), 200u);
  EXPECT_EQ(clamped.back(), static_cast<gid_t>(200 + NGROUPS_MAX - 1));
}
#endif  // BUILDFLAG(IS_MAC)
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)

TEST_F(CrashpadDatabaseManagerTest,
       InspectionGuardRemainsLiveUntilInspectionCompletes) {
  const base::FilePath empty_dir =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("empty_dir"));
  ASSERT_TRUE(base::CreateDirectory(empty_dir));

  // Failed preparation must short-circuit before layout validation.
  {
    CrashpadDatabaseManager manager(logger_);
    EXPECT_FALSE(
        manager.InspectPreparedCrashpadDatabase(empty_dir, std::nullopt));
    EXPECT_TRUE(logger_.logged_errors().empty());
  }

  // On an uninitialized directory, the guard must still be live when the layout
  // error is logged, and must be released when inspection returns.
  {
    bool guard_released = false;
    bool guard_released_during_error = true;
    class ObservingLogger : public CrashpadDatabaseManager::Logger {
     public:
      ObservingLogger(raw_ref<const bool> guard_released,
                      raw_ref<bool> guard_released_during_error)
          : guard_released_(guard_released),
            guard_released_during_error_(guard_released_during_error) {}
      void Log(std::string_view) const override {}
      void LogError(std::string_view) const override {
        *guard_released_during_error_ = *guard_released_;
      }

     private:
      const raw_ref<const bool> guard_released_;
      const raw_ref<bool> guard_released_during_error_;
    };
    ObservingLogger observing_logger{
        raw_ref<const bool>(guard_released),
        raw_ref<bool>(guard_released_during_error)};
    CrashpadDatabaseManager manager(observing_logger);
    base::ScopedClosureRunner sentinel(
        base::BindOnce([](bool* released) { *released = true; },
                       base::Unretained(&guard_released)));
    EXPECT_FALSE(manager.InspectPreparedCrashpadDatabase(empty_dir,
                                                         std::move(sentinel)));
    EXPECT_FALSE(guard_released_during_error);
    EXPECT_TRUE(guard_released);
  }

  // On an initialized database, verify `manager` does not retain the guard
  // past return and drops the database handle after report loading completes.
  {
    const base::FilePath db_path =
        temp_dir_.GetPath().Append(FILE_PATH_LITERAL("valid_db"));
    ASSERT_NE(crashpad::CrashReportDatabase::Initialize(db_path), nullptr);
    bool guard_released = false;
    CrashpadDatabaseManager manager(logger_);
    base::ScopedClosureRunner sentinel(
        base::BindOnce([](bool* released) { *released = true; },
                       base::Unretained(&guard_released)));
    EXPECT_TRUE(
        manager.InspectPreparedCrashpadDatabase(db_path, std::move(sentinel)));
    EXPECT_TRUE(guard_released);
    EXPECT_FALSE(manager.EnableReportUploads());
  }
}

}  // namespace remoting
