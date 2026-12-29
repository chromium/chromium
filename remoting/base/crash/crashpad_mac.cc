// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_mac.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/check_is_test.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/functional/function_ref.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/posix/eintr_wrapper.h"
#include "remoting/base/crash/crashpad_config_posix.h"
#include "remoting/base/crash/crashpad_database_manager.h"
#include "remoting/base/crash/crashpad_database_posix.h"
#include "remoting/base/logging.h"
#include "remoting/base/version.h"
#include "third_party/crashpad/crashpad/client/crashpad_client.h"

namespace remoting {

namespace {

constexpr char kCrashpadHandlerBinaryName[] = "remoting_crashpad_handler";

base::FilePath& GetTestConfigPathOverride() {
  static base::NoDestructor<base::FilePath> path;
  return *path;
}

bool IsRegularFile(const base::FilePath& path) {
  struct stat st = {};
  return stat(path.value().c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool IsAppBundleExeDir(const base::FilePath& exe_dir) {
  return exe_dir.BaseName().value() == "MacOS" &&
         exe_dir.DirName().BaseName().value() == "Contents" &&
         exe_dir.DirName().DirName().Extension() == ".app";
}

// Walks up from `normalized_path.DirName()` until finding an existing path
// entry (without following symlinks). Returns std::nullopt on non-ENOENT
// errors (such as ENOTDIR when an ancestor component is not a directory) or if
// the filesystem root cannot be statted.
std::optional<base::FilePath> FindDeepestExistingAncestor(
    const base::FilePath& normalized_path) {
  base::FilePath existing_ancestor = normalized_path.DirName();
  while (true) {
    struct stat ancestor_st = {};
    if (lstat(existing_ancestor.value().c_str(), &ancestor_st) == 0) {
      return existing_ancestor;
    }
    if (errno != ENOENT) {
      PLOG(ERROR) << "Failed to stat Crashpad ancestor directory: "
                  << existing_ancestor;
      return std::nullopt;
    }
    const base::FilePath parent = existing_ancestor.DirName();
    if (parent == existing_ancestor) {
      return std::nullopt;
    }
    existing_ancestor = parent;
  }
}

// Walks up to the deepest existing ancestor of `normalized_path` so first-run
// creation of missing intermediate directories (e.g. `Chrome Remote Desktop/`
// under `/var/root/Library/Application Support/`) only creates subdirectories
// beneath already-trusted ancestors.
bool ValidateDeepestExistingAncestor(
    const base::FilePath& normalized_path,
    uid_t target_uid,
    base::FunctionRef<bool(const base::FilePath&, uid_t)>
        has_trusted_ancestors) {
  const std::optional<base::FilePath> existing_ancestor =
      FindDeepestExistingAncestor(normalized_path);
  if (!existing_ancestor.has_value()) {
    return false;
  }
  if (!has_trusted_ancestors(existing_ancestor->Append("crashpad"),
                             target_uid)) {
    LOG(ERROR) << "Refusing Crashpad database directory with untrusted "
                  "ancestors: "
               << normalized_path;
    return false;
  }
  return true;
}

base::ScopedFD OpenOrCreateCrashpadDirectory(
    const base::FilePath& normalized_path) {
  auto open_dir_nofollow = [&]() {
    return base::ScopedFD(
        HANDLE_EINTR(open(normalized_path.value().c_str(),
                          O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)));
  };

  base::ScopedFD dir_fd = open_dir_nofollow();
  if (dir_fd.is_valid()) {
    return dir_fd;
  }
  if (errno != ENOENT) {
    PLOG(ERROR) << "Failed to open existing Crashpad database directory: "
                << normalized_path;
    return base::ScopedFD();
  }
  base::File::Error error;
  if (!base::CreateDirectoryAndGetError(normalized_path, &error)) {
    LOG(ERROR) << "Failed to create Crashpad database directory "
               << normalized_path << ": " << base::File::ErrorToString(error);
    return base::ScopedFD();
  }
  dir_fd = open_dir_nofollow();
  if (!dir_fd.is_valid()) {
    PLOG(ERROR) << "Failed to open Crashpad database directory: "
                << normalized_path;
  }
  return dir_fd;
}

bool VerifyAndTightenCrashpadDirectoryFd(const base::ScopedFD& dir_fd,
                                         const base::FilePath& normalized_path,
                                         uid_t expected_owner_uid) {
  struct stat st = {};
  if (fstat(dir_fd.get(), &st) != 0 || !S_ISDIR(st.st_mode)) {
    PLOG(ERROR) << "Failed to stat Crashpad database directory: "
                << normalized_path;
    return false;
  }
  if (st.st_uid != expected_owner_uid) {
    LOG(ERROR) << "Refusing Crashpad database directory not owned by expected "
                  "UID ("
               << expected_owner_uid << "): " << normalized_path;
    return false;
  }
  if ((st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
    LOG(ERROR) << "Refusing group- or world-writable Crashpad database "
                  "directory: "
               << normalized_path;
    return false;
  }

  // Restrict the final directory component to owner-only via the open FD so
  // symlink swaps on the leaf cannot redirect chmod and crash dumps cannot be
  // read by other local users on shared machines.
  if (HANDLE_EINTR(fchmod(dir_fd.get(), 0700)) != 0) {
    PLOG(ERROR) << "Failed to set permissions on Crashpad database directory: "
                << normalized_path;
    return false;
  }
  return true;
}

// Ensures `database_path` exists as a non-symlink directory owned by
// `expected_owner_uid` (with trusted ancestors when `check_ancestors` is true,
// including when intermediate parents must be created on first run), rejects
// group/world-writable directories, and tightens permissions to 0700.
bool SetupCrashpadDirectoryImpl(
    const base::FilePath& database_path,
    uid_t expected_owner_uid,
    bool check_ancestors,
    base::FunctionRef<bool(const base::FilePath&, uid_t)>
        has_trusted_ancestors) {
  const base::FilePath normalized_path =
      NormalizeCrashpadDatabasePath(database_path);
  if (normalized_path.empty() || normalized_path.ReferencesParent() ||
      normalized_path == normalized_path.DirName()) {
    LOG(ERROR) << "Invalid Crashpad database path: " << database_path;
    return false;
  }

  if (check_ancestors &&
      !ValidateDeepestExistingAncestor(normalized_path, expected_owner_uid,
                                       has_trusted_ancestors)) {
    return false;
  }

  base::ScopedFD dir_fd = OpenOrCreateCrashpadDirectory(normalized_path);
  if (!dir_fd.is_valid()) {
    return false;
  }

  if (check_ancestors &&
      !has_trusted_ancestors(normalized_path, expected_owner_uid)) {
    LOG(ERROR) << "Refusing Crashpad database directory with untrusted "
                  "ancestors: "
               << normalized_path;
    return false;
  }

  return VerifyAndTightenCrashpadDirectoryFd(dir_fd, normalized_path,
                                             expected_owner_uid);
}

bool SetupCrashpadDirectory(const base::FilePath& database_path) {
  const uid_t euid = geteuid();
  return SetupCrashpadDirectoryImpl(database_path, euid,
                                    /*check_ancestors=*/euid == 0,
                                    &HasTrustedCrashpadDatabaseAncestors);
}

CrashpadMac::HandlerOptions BuildHandlerOptions(
    const CrashpadMac::Config& config) {
  CrashpadMac::HandlerOptions options;
  options.upload_url = config.upload_url.value_or(kDefaultCrashpadUploadUrl);
  // Make sure Crashpad's generate_dump tool includes monitor-self annotations.
  options.arguments = {"--monitor-self-annotation=ptype=crashpad-handler"};
  if (config.disable_rate_limit) {
    options.arguments.push_back("--no-rate-limit");
  }
  return options;
}

std::optional<base::FilePath> ResolveCrashpadHandlerPath(
    const base::FilePath& exe_dir) {
  if (exe_dir.empty()) {
    return std::nullopt;
  }

  // Sibling binary in ChromeRemoteDesktopHost.app/Contents/MacOS/ or in a
  // local build output directory.
  base::FilePath sibling_path = exe_dir.Append(kCrashpadHandlerBinaryName);
  if (IsRegularFile(sibling_path)) {
    return sibling_path;
  }

  // Nested .app bundles (e.g. NativeMessagingHost.app/Contents/MacOS/<exe>)
  // sit three levels beneath ChromeRemoteDesktopHost.app/Contents/MacOS/,
  // matching `mac_host_rpath` in //remoting/build/config/BUILD.gn. Require both
  // the current and parent directories to be `.app/Contents/MacOS` so a
  // top-level bundle never probes arbitrary directories above itself (such as
  // `/Applications`).
  if (IsAppBundleExeDir(exe_dir)) {
    base::FilePath parent_bundle_exe_dir =
        exe_dir.DirName().DirName().DirName();
    if (!parent_bundle_exe_dir.empty() && parent_bundle_exe_dir != exe_dir &&
        IsAppBundleExeDir(parent_bundle_exe_dir)) {
      base::FilePath parent_bundle_path =
          parent_bundle_exe_dir.Append(kCrashpadHandlerBinaryName);
      if (IsRegularFile(parent_bundle_path)) {
        return parent_bundle_path;
      }
    }
  }

  return std::nullopt;
}

bool PrepareCrashpadDatabase(CrashpadDatabaseManager::Logger& logger,
                             const base::FilePath& database_path) {
  CrashpadDatabaseManager database(logger);
  if (!database.InitializeCrashpadDatabase(database_path)) {
    LOG(ERROR) << "Failed to initialize database for Crashpad";
    return false;
  }

  // Callers only initialize Crashpad when usage-stats consent is enabled.
  if (!database.EnableReportUploads()) {
    LOG(WARNING) << "Unable to enable Crashpad uploads.";
  }

  database.LogCompletedCrashpadReports();
  database.LogPendingCrashpadReports();
  database.CleanupCompletedCrashpadReports();
  return true;
}

std::map<std::string, std::string> BuildMacAnnotations() {
  // "Chromoting_Mac" is the product name registered on the crash server for
  // macOS Chrome Remote Desktop hosts; keep this exact value so reports are
  // routed to the registered product configuration.
  return {
      {"prod", "Chromoting_Mac"},
      {"ver", REMOTING_VERSION_STRING},
      {"plat", "OS X"},
  };
}

std::optional<base::FilePath> ResolveExecutableCrashpadHandlerPath() {
  base::FilePath exe_dir;
  if (!base::PathService::Get(base::DIR_EXE, &exe_dir)) {
    LOG(ERROR) << "Unable to get exe dir for Crashpad handler";
    return std::nullopt;
  }
  const std::optional<base::FilePath> handler_path =
      ResolveCrashpadHandlerPath(exe_dir);
  if (!handler_path.has_value()) {
    LOG(ERROR) << "Unable to locate " << kCrashpadHandlerBinaryName
               << " relative to " << exe_dir;
  }
  return handler_path;
}

}  // namespace

CrashpadMac::HandlerOptions::HandlerOptions() = default;
CrashpadMac::HandlerOptions::HandlerOptions(HandlerOptions&&) noexcept =
    default;
CrashpadMac::HandlerOptions& CrashpadMac::HandlerOptions::operator=(
    HandlerOptions&&) = default;
CrashpadMac::HandlerOptions::~HandlerOptions() = default;

CrashpadMac::CrashpadMac() = default;

CrashpadMac::~CrashpadMac() = default;

bool CrashpadMac::Initialize(const base::FilePath& database_path) {
  if (initialization_attempted_.exchange(true)) {
    LOG(ERROR) << "Crashpad initialization was already attempted.";
    return false;
  }

  const base::FilePath target_database_path = NormalizeCrashpadDatabasePath(
      database_path.empty() ? GetCrashpadDatabasePath() : database_path);
  if (target_database_path.empty()) {
    LOG(ERROR) << "Failed to get Crashpad database directory path.";
    return false;
  }

  if (!SetupCrashpadDirectory(target_database_path) ||
      !PrepareCrashpadDatabase(*this, target_database_path)) {
    return false;
  }

  const Config config = ReadConfig();
  const HandlerOptions options = BuildHandlerOptions(config);
  if (config.upload_url.has_value()) {
    LOG(WARNING) << "Overriding Crashpad upload URL via " << GetConfigFilePath()
                 << ": " << options.upload_url;
  }
  if (config.disable_rate_limit) {
    LOG(WARNING) << "Disabling Crashpad upload rate limit via "
                 << GetConfigFilePath();
  }

  const std::optional<base::FilePath> handler_path =
      ResolveExecutableCrashpadHandlerPath();
  if (!handler_path.has_value()) {
    return false;
  }

  // Leave metrics_path empty because this option is not used (or supported) on
  // non-Chromium builds.
  base::FilePath metrics_path;
  auto client = std::make_unique<crashpad::CrashpadClient>();
  if (!client->StartHandler(*handler_path, target_database_path, metrics_path,
                            options.upload_url, BuildMacAnnotations(),
                            options.arguments,
                            /*restartable=*/false,
                            /*asynchronous_start=*/false)) {
    LOG(ERROR) << "Failed to start Crashpad handler.";
    return false;
  }

  crashpad_client_ = std::move(client);
  HOST_LOG << "Crashpad handler started.";
  return true;
}

// static
CrashpadMac& CrashpadMac::GetInstance() {
  static base::NoDestructor<CrashpadMac> instance;
  return *instance;
}

// static
base::FilePath CrashpadMac::GetConfigFilePath() {
  const base::FilePath& test_override = GetTestConfigPathOverride();
  if (!test_override.empty()) {
    CHECK_IS_TEST();
    return test_override;
  }
  return base::FilePath(kCrashpadMacConfigFilePath);
}

// static
CrashpadMac::Config CrashpadMac::ReadConfig() {
  uid_t expected_owner_uid = 0;
  if (!GetTestConfigPathOverride().empty()) {
    CHECK_IS_TEST();
    expected_owner_uid = geteuid();
  }
  return ReadCrashpadConfigFile(GetConfigFilePath(), expected_owner_uid);
}

// static
void CrashpadMac::SetConfigPathForTesting(const base::FilePath& path) {
  CHECK_IS_TEST();
  GetTestConfigPathOverride() = path;
}

bool CrashpadMac::IsInitializedForTesting() const {
  CHECK_IS_TEST();
  return crashpad_client_ != nullptr;
}

// static
CrashpadMac::HandlerOptions CrashpadMac::BuildHandlerOptionsForTesting(
    const Config& config) {
  CHECK_IS_TEST();
  return BuildHandlerOptions(config);
}

// static
std::optional<base::FilePath> CrashpadMac::ResolveCrashpadHandlerPathForTesting(
    const base::FilePath& exe_dir) {
  CHECK_IS_TEST();
  return ResolveCrashpadHandlerPath(exe_dir);
}

// static
bool CrashpadMac::SetupCrashpadDirectoryForTesting(
    const base::FilePath& database_path) {
  CHECK_IS_TEST();
  return SetupCrashpadDirectory(database_path);
}

// static
std::optional<base::FilePath>
CrashpadMac::FindDeepestExistingAncestorForTesting(
    const base::FilePath& normalized_path) {
  CHECK_IS_TEST();
  return FindDeepestExistingAncestor(normalized_path);
}

// static
bool CrashpadMac::SetupCrashpadDirectoryWithOptionsForTesting(
    const base::FilePath& database_path,
    uid_t expected_owner_uid,
    bool check_ancestors,
    base::FunctionRef<bool(const base::FilePath&, uid_t)>
        has_trusted_ancestors) {
  CHECK_IS_TEST();
  return SetupCrashpadDirectoryImpl(database_path, expected_owner_uid,
                                    check_ancestors, has_trusted_ancestors);
}

// CrashpadDatabaseManager::Logger overrides.
void CrashpadMac::Log(std::string_view message) const {
  HOST_LOG << message;
}

void CrashpadMac::LogError(std::string_view message) const {
  LOG(ERROR) << message;
}

}  // namespace remoting
