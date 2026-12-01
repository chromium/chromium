// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_database_manager.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/crashpad/crashpad/client/crash_report_database.h"

#if BUILDFLAG(IS_LINUX)
#include <sys/stat.h>
#include <unistd.h>
#endif  // BUILDFLAG(IS_LINUX)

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
  EXPECT_TRUE(manager.EnableReportUploads());
  EXPECT_TRUE(logger_.logged_errors().empty());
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
  if (!path.empty()) {
    EXPECT_FALSE(path.BaseName().AsUTF8Unsafe().starts_with("crd_crashpad."));
  }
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
  EXPECT_FALSE(base::PathExists(db_path));
  EXPECT_FALSE(IsInitializedCrashpadDatabase(base::FilePath()));
  EXPECT_FALSE(IsInitializedCrashpadDatabase(db_path));

  // An existing but uninitialized empty directory must also remain untouched
  // (no Crashpad subdirectories or metadata files created inside it).
  base::FilePath empty_dir =
      temp_dir_.GetPath().Append(FILE_PATH_LITERAL("empty_dir"));
  ASSERT_TRUE(base::CreateDirectory(empty_dir));
  EXPECT_FALSE(IsInitializedCrashpadDatabase(empty_dir));
  EXPECT_FALSE(manager.InitializeCrashpadDatabaseWithoutCreating(empty_dir));
  EXPECT_TRUE(base::IsDirectoryEmpty(empty_dir));

  ASSERT_NE(crashpad::CrashReportDatabase::Initialize(db_path), nullptr);
  EXPECT_TRUE(IsInitializedCrashpadDatabase(db_path));
  EXPECT_TRUE(IsInitializedCrashpadDatabase(db_path.AsEndingWithSeparator()));

  bool can_open_in_temp_dir = true;
#if BUILDFLAG(IS_LINUX)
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
#if BUILDFLAG(IS_LINUX)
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

#if BUILDFLAG(IS_LINUX)
  std::optional<ScopedEffectiveCredentials> creds =
      ScopedEffectiveCredentials::SwitchTo(geteuid(), getegid());
  EXPECT_TRUE(creds.has_value());
#endif
}

#if BUILDFLAG(IS_LINUX)
TEST_F(CrashpadDatabaseManagerTest, HasTrustedCrashpadDatabaseAncestors) {
  // Top-level path has only `/` as an ancestor. Use `/`'s owner UID so the
  // positive check works both on standard Linux hosts (UID 0) and inside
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
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace remoting
