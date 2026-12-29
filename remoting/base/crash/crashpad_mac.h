// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_CRASHPAD_MAC_H_
#define REMOTING_BASE_CRASH_CRASHPAD_MAC_H_

#include <sys/types.h>

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/function_ref.h"
#include "remoting/base/crash/crashpad_database_manager.h"

namespace base {
template <typename T>
class NoDestructor;
}  // namespace base

namespace crashpad {
class CrashpadClient;
}  // namespace crashpad

namespace remoting {

struct CrashpadConfig;

inline constexpr char kCrashpadMacConfigFilePath[] =
    "/Library/PrivilegedHelperTools/org.chromium.chromoting.crashpad.json";

// Process-lifetime singleton managing the macOS Crashpad client and handler
// startup. `GetInstance()` is thread-safe (`base::NoDestructor`).
// `Initialize()` is synchronous and one-shot per process: an atomic latch
// (`initialization_attempted_`) ensures concurrent callers fail fast and only
// the single winning thread constructs `crashpad_client_`, which is never
// mutated or destroyed afterward. `IsInitializedForTesting()` reads
// `crashpad_client_` without synchronization against a concurrent
// `Initialize()` call and must only be called after `Initialize()` returns.
// `SetConfigPathForTesting()` mutates process-wide test state without locking
// and must be serialized by callers in tests.
class CrashpadMac : CrashpadDatabaseManager::Logger {
 public:
  // Admin-controlled Crashpad override configuration; aliases the shared POSIX
  // `CrashpadConfig` struct and is guaranteed to remain substitutable with it.
  using Config = CrashpadConfig;

  struct HandlerOptions {
    HandlerOptions();
    HandlerOptions(HandlerOptions&&) noexcept;
    HandlerOptions& operator=(HandlerOptions&&);
    ~HandlerOptions();

    std::string upload_url;
    std::vector<std::string> arguments;
  };

  CrashpadMac(const CrashpadMac&) = delete;
  CrashpadMac& operator=(const CrashpadMac&) = delete;

  // Initializes Crashpad in the current process by enabling report uploads,
  // starting `remoting_crashpad_handler`, and requesting installation of its
  // Mach exception port (note: upstream `CrashpadClient::StartHandler()` on
  // macOS returns true once the handler starts even if `SetHandlerMachPort()`
  // fails). Callers must verify `IsUsageStatsAllowed()` beforehand.
  // Child processes spawned afterward inherit the exception port automatically
  // (non-CRD child processes should reset exception ports via
  // `posix_spawnattr_setexceptionports_np` or
  // `crashpad::CrashpadClient::UseSystemDefaultHandler()`).
  // If `database_path` is empty, defaults to `GetCrashpadDatabasePath()`.
  // May only be attempted once per process; subsequent calls return false even
  // if the initial attempt failed.
  bool Initialize(const base::FilePath& database_path = base::FilePath());

  static CrashpadMac& GetInstance();

  // Returns the path to the optional admin-controlled Crashpad override JSON
  // file (kCrashpadMacConfigFilePath in production).
  static base::FilePath GetConfigFilePath();

  // Reads and validates optional admin-controlled Crashpad overrides via
  // `ReadCrashpadConfigFile()`. Both the parent directory (typically 0755) and
  // config file (typically 0644) must be owned by root (UID 0), not symlinks,
  // and not group- or world-writable. Invalid values or insecure files are
  // logged and ignored.
  static Config ReadConfig();

  // Overrides the config path returned by `GetConfigFilePath()` and relaxes
  // the trusted config owner in `ReadConfig()` from UID 0 to `geteuid()`. Pass
  // an empty path to clear the override.
  static void SetConfigPathForTesting(const base::FilePath& path);

  bool IsInitializedForTesting() const;

  static HandlerOptions BuildHandlerOptionsForTesting(const Config& config);

  static std::optional<base::FilePath> ResolveCrashpadHandlerPathForTesting(
      const base::FilePath& exe_dir);

  static bool SetupCrashpadDirectoryForTesting(
      const base::FilePath& database_path);

  // Finds the deepest existing ancestor of `normalized_path` for testing.
  static std::optional<base::FilePath> FindDeepestExistingAncestorForTesting(
      const base::FilePath& normalized_path);

  // Sets up `database_path` for testing using `expected_owner_uid` and, when
  // `check_ancestors` is true, validates ancestors with `has_trusted_ancestors`
  // as in root mode.
  static bool SetupCrashpadDirectoryWithOptionsForTesting(
      const base::FilePath& database_path,
      uid_t expected_owner_uid,
      bool check_ancestors,
      base::FunctionRef<bool(const base::FilePath&, uid_t)>
          has_trusted_ancestors);

 private:
  friend class base::NoDestructor<CrashpadMac>;

  CrashpadMac();
  ~CrashpadMac() override;

  // CrashpadDatabaseManager::Logger overrides.
  void Log(std::string_view message) const override;
  void LogError(std::string_view message) const override;

  std::atomic<bool> initialization_attempted_{false};
  std::unique_ptr<crashpad::CrashpadClient> crashpad_client_;
};

}  // namespace remoting

#endif  // REMOTING_BASE_CRASH_CRASHPAD_MAC_H_
