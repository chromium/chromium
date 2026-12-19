// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/function_ref.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/process/process_handle.h"
#include "base/process/process_iterator.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/updater/activity.h"
#include "chrome/updater/activity_impl_util_posix.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/external_constants_builder.h"
#include "chrome/updater/linux/systemd_util.h"
#include "chrome/updater/persisted_data.h"
#include "chrome/updater/prefs.h"
#include "chrome/updater/registration_data.h"
#include "chrome/updater/service_proxy_factory.h"
#include "chrome/updater/test/integration_tests_impl.h"
#include "chrome/updater/test/unit_test_util.h"
#include "chrome/updater/update_service.h"
#include "chrome/updater/updater_branding.h"
#include "chrome/updater/updater_scope.h"
#include "chrome/updater/util/linux_util.h"
#include "chrome/updater/util/posix_util.h"
#include "chrome/updater/util/util.h"
#include "components/crx_file/crx_verifier.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace updater::test {
namespace {

base::FilePath GetExecutablePath() {
  base::FilePath out_dir;
  if (!base::PathService::Get(base::DIR_EXE, &out_dir)) {
    return base::FilePath();
  }
  return out_dir.Append(GetExecutableRelativePath());
}

// Canonicalizes `path` (or its deepest existing ancestor, re-appending missing
// trailing components verbatim), or returns `path.StripTrailingSeparators()` on
// failure.
base::FilePath CanonicalizePath(const base::FilePath& path) {
  if (path.empty()) {
    return {};
  }
  std::vector<base::FilePath::StringType> missing_components;
  base::FilePath current = path.StripTrailingSeparators();
  while (!current.empty() && !base::PathExists(current)) {
    const base::FilePath parent = current.DirName();
    if (parent == current) {
      return path.StripTrailingSeparators();
    }
    missing_components.push_back(current.BaseName().value());
    current = parent;
  }
  base::FilePath resolved = base::MakeAbsoluteFilePath(current);
  if (resolved.empty()) {
    return path.StripTrailingSeparators();
  }
  for (const auto& component : std::views::reverse(missing_components)) {
    resolved = resolved.Append(component);
  }
  return resolved;
}

void InsertPathAndCanonical(std::set<base::FilePath>& paths,
                            const base::FilePath& path) {
  if (path.empty()) {
    return;
  }
  paths.insert(path.StripTrailingSeparators());
  paths.insert(CanonicalizePath(path));
}

std::set<base::FilePath> GetLauncherPaths() {
  std::set<base::FilePath> paths;
  for (UpdaterScope scope : {UpdaterScope::kUser, UpdaterScope::kSystem}) {
    if (std::optional<base::FilePath> path =
            GetUpdateServiceLauncherPath(scope);
        path) {
      InsertPathAndCanonical(paths, *path);
    }
  }
  return paths;
}

std::set<base::FilePath> GetUpdaterDirs() {
  std::set<base::FilePath> dirs;
  for (UpdaterScope scope : {UpdaterScope::kUser, UpdaterScope::kSystem}) {
    if (std::optional<base::FilePath> dir = GetInstallDirectory(scope); dir) {
      InsertPathAndCanonical(dirs, *dir);
    }
  }
  base::FilePath exe_dir;
  if (base::PathService::Get(base::DIR_EXE, &exe_dir)) {
    InsertPathAndCanonical(dirs, exe_dir);
  }
  for (const auto& arch_suffix : {"", "_sans_iid"}) {
    for (const TestUpdaterVersion& version :
         GetRealUpdaterLowerVersions(arch_suffix)) {
      if (base::PathExists(version.updater_setup_path)) {
        const base::FilePath dir =
            CanonicalizePath(version.updater_setup_path).DirName();
        if (!dir.empty()) {
          dirs.insert(dir.StripTrailingSeparators());
        }
      }
    }
  }
  return dirs;
}

std::set<base::FilePath> GetTempDirs() {
  std::set<base::FilePath> dirs;
  // Self-update CRXs unpack `updater_test` under the temp directory. Include
  // both `base::GetTempDir()` and `/tmp` because systemd-launched services do
  // not inherit `TMPDIR`.
  base::FilePath temp_dir;
  if (base::GetTempDir(&temp_dir)) {
    InsertPathAndCanonical(dirs, temp_dir);
  }
  InsertPathAndCanonical(dirs, base::FilePath("/tmp"));
  return dirs;
}

bool HasMatchingProcess(
    base::FunctionRef<bool(const base::ProcessEntry&)> matches) {
  base::ProcessIterator iter(nullptr);
  while (const base::ProcessEntry* entry = iter.NextProcessEntry()) {
    if (matches(*entry)) {
      return true;
    }
  }
  return false;
}

base::ProcessIterator::ProcessEntries MatchingProcesses(
    base::FunctionRef<bool(const base::ProcessEntry&)> matches) {
  base::ProcessIterator::ProcessEntries entries;
  base::ProcessIterator iter(nullptr);
  while (const base::ProcessEntry* entry = iter.NextProcessEntry()) {
    if (matches(*entry)) {
      entries.push_back(*entry);
    }
  }
  return entries;
}

bool WaitForUpdaterExitWithTimeout(
    base::FunctionRef<bool(const base::ProcessEntry&)> matches,
    base::TimeDelta timeout) {
  const auto no_updater_process = [&] { return !HasMatchingProcess(matches); };
  return WaitFor(
      [&] {
        // Confirm an empty `/proc` scan with a second fresh pass to catch a
        // single fork-before-exit handoff during the first pass.
        return no_updater_process() && no_updater_process();
      },
      [&] {
        VLOG(0) << "Still waiting for updater to exit...";
        const base::ProcessIterator::ProcessEntries entries =
            MatchingProcesses(matches);
        if (entries.empty()) {
          return;
        }
        std::string message = "Found processes:";
        for (const base::ProcessEntry& entry : entries) {
          base::StrAppend(
              &message,
              {"\n  ", entry.exe_file(),
               ", pid=", base::NumberToString(entry.pid()),
               ", ppid=", base::NumberToString(entry.parent_pid()),
               ", exe=", base::GetProcessExecutablePath(entry.pid()).value()});
        }
        VLOG(0) << message;
      },
      timeout);
}

bool WaitForUpdaterExitWithTimeout(base::TimeDelta timeout) {
  const UpdaterProcessFilter filter;
  return WaitForUpdaterExitWithTimeout(
      [&](const base::ProcessEntry& entry) { return filter.Includes(entry); },
      timeout);
}

}  // namespace

UpdaterProcessFilter::UpdaterProcessFilter()
    : updater_name_(GetExecutableRelativePath().BaseName().value()),
      launcher_paths_(GetLauncherPaths()),
      updater_dirs_(GetUpdaterDirs()),
      temp_dirs_(GetTempDirs()) {}

UpdaterProcessFilter::~UpdaterProcessFilter() = default;

bool UpdaterProcessFilter::Includes(const base::ProcessEntry& entry) const {
  std::string_view exe_name = entry.exe_file();
  if (exe_name.ends_with(kDeletedExeSuffix)) {
    exe_name.remove_suffix(kDeletedExeSuffix.size());
  }
  if (exe_name != updater_name_ && exe_name != kLauncherName) {
    return false;
  }
  return IncludesExecutablePath(base::GetProcessExecutablePath(entry.pid()));
}

bool UpdaterProcessFilter::IncludesExecutablePath(
    const base::FilePath& exe_path) const {
  if (exe_path.empty()) {
    return false;
  }
  std::string_view raw_path = exe_path.value();
  if (raw_path.ends_with(kDeletedExeSuffix)) {
    raw_path.remove_suffix(kDeletedExeSuffix.size());
  }
  const base::FilePath clean_path(raw_path);
  const base::FilePath::StringType base_name = clean_path.BaseName().value();
  if (base_name == kLauncherName) {
    return launcher_paths_.contains(clean_path);
  }
  if (base_name == updater_name_) {
    if (std::ranges::any_of(updater_dirs_, [&](const base::FilePath& dir) {
          return dir.IsParent(clean_path);
        })) {
      return true;
    }
    static constexpr std::string_view kUnpackerDirMarker =
        "_chrome_Unpacker_BeginUnzipping";
    const base::FilePath parent_dir = clean_path.DirName();
    return temp_dirs_.contains(parent_dir.DirName()) &&
           parent_dir.BaseName().value().contains(kUnpackerDirMarker);
  }
  return false;
}

std::optional<base::FilePath> GetFakeUpdaterInstallFolderPath(
    UpdaterScope scope,
    const base::Version& version) {
  return GetVersionedInstallDirectory(scope, version);
}

base::FilePath GetSetupExecutablePath() {
  // There is no metainstaller on Linux, use the main executable for setup.
  return GetExecutablePath();
}

std::optional<base::FilePath> GetInstalledExecutablePath(UpdaterScope scope) {
  std::optional<base::FilePath> path = GetVersionedInstallDirectory(scope);
  if (!path) {
    return std::nullopt;
  }
  return path->Append(GetExecutableRelativePath());
}

bool WaitForUpdaterExit() {
  return WaitForUpdaterExitWithTimeout(TestTimeouts::action_timeout());
}

bool WaitForUpdaterExitWithMatcher(
    base::FunctionRef<bool(const base::ProcessEntry&)> matches) {
  return WaitForUpdaterExitWithTimeout(matches, TestTimeouts::action_timeout());
}

void Uninstall(UpdaterScope scope) {
  std::optional<base::FilePath> path = GetExecutablePath();
  ASSERT_TRUE(path);
  base::CommandLine command_line(*path);
  command_line.AppendSwitch(kUninstallSwitch);
  int exit_code = -1;
  Run(scope, command_line, &exit_code);
  EXPECT_EQ(exit_code, 0);
}

void ExpectCandidateUninstalled(UpdaterScope scope) {
  std::optional<base::FilePath> path = GetVersionedInstallDirectory(scope);
  ASSERT_TRUE(path);
  ASSERT_TRUE(WaitFor(
      [&] { return !base::PathExists(*path); },
      [] { VLOG(0) << "Waiting for the candidate to be uninstalled."; }));
}

void ExpectInstalled(UpdaterScope scope) {
  std::optional<base::FilePath> path = GetInstalledExecutablePath(scope);
  EXPECT_TRUE(path);
  if (path) {
    EXPECT_TRUE(base::PathExists(*path));
  }
}

void Clean(UpdaterScope scope) {
  // Stop and remove systemd units before deleting the install directory so
  // socket activation cannot restart the updater while retrying deletion.
  EXPECT_TRUE(UninstallSystemdUnits(scope));

  // `ChromiumUpdater.service` uses `KillMode=process`, so give detached
  // children (such as `--crash-handler`) a short grace period to exit after
  // stopping systemd units before forcibly terminating lingering processes.
  // Keep this wait bounded so a hung process that already timed out
  // `WaitForUpdaterExit()` in `TearDown()` still reaches `CleanProcesses()`
  // before the outer test-launcher timeout.
  if (!WaitForUpdaterExitWithTimeout(base::Seconds(5))) {
    CleanProcesses();
  }

  std::optional<base::FilePath> path = GetInstallDirectory(scope);
  EXPECT_TRUE(path);
  if (path) {
    logging::SystemErrorCode last_error = 0;
    EXPECT_TRUE(WaitFor(
        [&] {
          if (base::DeletePathRecursively(*path)) {
            return true;
          }
          last_error = logging::GetLastSystemErrorCode();
          return false;
        },
        [&] {
          VLOG(0) << "Still waiting to delete " << *path << ": "
                  << logging::SystemErrorCodeToString(last_error);
        }))
        << *path << ": " << logging::SystemErrorCodeToString(last_error);
  }

  if (IsSystemInstall(scope)) {
    ASSERT_NO_FATAL_FAILURE(UninstallEnterpriseCompanionApp());
    DMCleanup(scope);
  }
}

// The uninstaller cannot reliably completely remove the installer directory
// itself, because it uses the prefs file and writes the log file while it
// is operating. If the provided path exists, it must be a directory with
// only these residual files present to be considered "clean".
void ExpectMostlyClean(std::optional<base::FilePath> path) {
  EXPECT_TRUE(path);
  if (!path || !base::PathExists(*path)) {
    return;
  }

  // If the path exists, expect only the log and prefs files to be present.
  int count = CountDirectoryFiles(*path);
  EXPECT_LE(count, 2);
  if (count >= 1) {
    EXPECT_TRUE(base::PathExists(path->Append("updater.log")));
  }
  if (count == 2) {
    EXPECT_TRUE(base::PathExists(path->Append("prefs.json")));
  }
}

void ExpectClean(UpdaterScope scope) {
  ExpectCleanProcesses();
  ExpectMostlyClean(GetInstallDirectory(scope));
  EXPECT_FALSE(SystemdUnitsInstalled(scope));
  if (IsSystemInstall(scope)) {
    ASSERT_NO_FATAL_FAILURE(ExpectEnterpriseCompanionAppNotInstalled());
    ExpectDMClean(scope);
  }
}

base::TimeDelta GetOverinstallTimeoutForEnterTestMode() {
  return TestTimeouts::action_timeout();
}

void SetActive(UpdaterScope scope, const std::string& app_id) {
  const std::optional<base::FilePath> path =
      GetActiveFile(base::GetHomeDir(), app_id);
  ASSERT_TRUE(path);
  base::File::Error err = base::File::FILE_OK;
  EXPECT_TRUE(base::CreateDirectoryAndGetError(path->DirName(), &err))
      << "Error: " << err;
  EXPECT_TRUE(base::WriteFile(*path, ""));
}

void ExpectActive(UpdaterScope scope, const std::string& app_id) {
  const std::optional<base::FilePath> path =
      GetActiveFile(base::GetHomeDir(), app_id);
  ASSERT_TRUE(path);
  EXPECT_TRUE(base::PathExists(*path));
  EXPECT_TRUE(base::PathIsWritable(*path));
}

void ExpectNotActive(UpdaterScope scope, const std::string& app_id) {
  const std::optional<base::FilePath> path =
      GetActiveFile(base::GetHomeDir(), app_id);
  ASSERT_TRUE(path);
  EXPECT_FALSE(base::PathExists(*path));
  EXPECT_FALSE(base::PathIsWritable(*path));
}

std::vector<TestUpdaterVersion> GetRealUpdaterLowerVersions(
    const std::string& arch_suffix) {
  base::FilePath exe_path;
  EXPECT_TRUE(base::PathService::Get(base::DIR_EXE, &exe_path));
  base::FilePath old_updater_path =
      exe_path.Append(FILE_PATH_LITERAL("old_updater"))
          .Append(base::StrCat({base::ToLowerASCII(BROWSER_NAME_STRING),
                                "_linux64", arch_suffix}));

#if BUILDFLAG(CHROMIUM_BRANDING) || BUILDFLAG(GOOGLE_CHROME_BRANDING)
  old_updater_path = old_updater_path.Append("cipd");
#endif

  // Linux currently does not have a way to get version information for the
  // executable via `FileVersionInfo`.
  return {{.updater_setup_path = old_updater_path.Append(
               base::StrCat({kExecutableName, kExecutableSuffix}))}};
}

void SetupFakeLegacyUpdater(UpdaterScope scope) {
  // No legacy migration for Linux.
}

void ExpectLegacyUpdaterMigrated(UpdaterScope scope) {
  // No legacy migration for Linux.
}

void InstallApp(UpdaterScope scope,
                const std::string& app_id,
                const base::Version& version) {
  RegistrationRequest registration;
  registration.app_id = app_id;
  registration.version = version.GetString();
  RegisterApp(scope, registration);
}

void UninstallApp(UpdaterScope scope, const std::string& app_id) {
  // This can probably be combined with mac into integration_tests_posix.cc.
  const base::FilePath& install_path =
      base::MakeRefCounted<PersistedData>(
          scope, CreateGlobalPrefs(scope)->GetPrefService(), nullptr)
          ->GetExistenceCheckerPath(app_id);
  VLOG(1) << "Deleting app install path: " << install_path;
  base::DeletePathRecursively(install_path);
  SetExistenceCheckerPath(scope, app_id,
                          base::FilePath(FILE_PATH_LITERAL("NONE")));
}

base::CommandLine MakeElevated(base::CommandLine command_line) {
  command_line.PrependWrapper("/usr/bin/sudo");
  return command_line;
}

void SetPlatformPolicies(const base::DictValue& values) {}

void ExpectAppVersion(UpdaterScope scope,
                      const std::string& app_id,
                      const base::Version& version) {
  const base::Version app_version =
      base::MakeRefCounted<PersistedData>(
          scope, CreateGlobalPrefs(scope)->GetPrefService(), nullptr)
          ->GetProductVersion(app_id);
  EXPECT_TRUE(app_version.IsValid());
  EXPECT_EQ(version, app_version);
}

void SetAppAllowsUsageStats(UpdaterScope scope,
                            const std::string& identifier,
                            bool allowed) {
  ADD_FAILURE() << "Usage statistics are not supported on Linux.";
}

void ClearAppAllowsUsageStats(UpdaterScope scope,
                              const std::string& identifier) {
  ADD_FAILURE() << "Usage statistics are not supported on Linux.";
}

}  // namespace updater::test
