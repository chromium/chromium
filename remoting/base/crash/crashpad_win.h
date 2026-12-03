// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_CRASHPAD_WIN_H_
#define REMOTING_BASE_CRASH_CRASHPAD_WIN_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/no_destructor.h"
#include "remoting/base/crash/crashpad_database_manager.h"

namespace base::win {
class RegKey;
}  // namespace base::win

namespace crashpad {
class CrashpadClient;
}  // namespace crashpad

namespace remoting {

// Matches the OFFICIAL_BUILD registry/directory branding split in
// remoting/base/branding.cc, remoting/base/host_settings_win.cc, and
// remoting/host/daemon_process_win.cc.
inline constexpr wchar_t kCrashpadOfficialRegistryKeyPath[] =
    L"SOFTWARE\\Google\\Chrome Remote Desktop\\crashpad";
inline constexpr wchar_t kCrashpadChromiumRegistryKeyPath[] =
    L"SOFTWARE\\Chromoting\\crashpad";
#if defined(OFFICIAL_BUILD)
inline constexpr const wchar_t* kCrashpadRegistryKeyPath =
    kCrashpadOfficialRegistryKeyPath;
#else
inline constexpr const wchar_t* kCrashpadRegistryKeyPath =
    kCrashpadChromiumRegistryKeyPath;
#endif
inline constexpr wchar_t kCrashpadUploadUrlValue[] = L"UploadUrl";
inline constexpr wchar_t kCrashpadDisableRateLimitValue[] = L"DisableRateLimit";

// SDDL applied to LocalService's Crashpad database directory: protected DACL
// granting Full Control only to LocalService, LocalSystem, and Administrators,
// plus an inheritable Medium-IL NO_READ_UP | NO_WRITE_UP mandatory label so
// Low-IL LocalService workers (e.g. remoting_network.exe) cannot read or modify
// minidumps written by Medium-IL LocalService processes (remoting_curtain.exe).
inline constexpr wchar_t kLocalServiceCrashpadDirectorySddl[] =
    L"D:P(A;OICI;FA;;;LS)(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)"
    L"S:(ML;OICI;NWNR;;;ME)";

class CrashpadWin : CrashpadDatabaseManager::Logger {
 public:
  struct RegistryConfig {
    std::optional<std::string> upload_url;
    bool disable_rate_limit = false;
  };

  CrashpadWin(const CrashpadWin&) = delete;
  CrashpadWin& operator=(const CrashpadWin&) = delete;

  bool Initialize();
  bool InitializeClient(const std::wstring& handler_pipe);
  std::wstring GetHandlerIPCPipe() const;
  bool CanUnprivilegedClientsConnect() const;

  static CrashpadWin& GetInstance();

  // Reads and validates optional admin-controlled Crashpad overrides from
  // HKLM\...\crashpad using the default registry view of the process
  // (WOW6432Node for a 32-bit host on 64-bit Windows), matching how the
  // ...\logging and HostSettings keys are read. Unreadable keys or invalid
  // UploadUrl and DisableRateLimit values are logged and ignored.
  static RegistryConfig ReadRegistryConfig();

  // Reads and validates Crashpad overrides from an already-opened registry key.
  // When `key_path_for_logging` is non-empty, unreadable or invalid values are
  // logged with that path; pass an empty view to suppress error logging.
  static RegistryConfig ReadRegistryConfigFromKey(
      const base::win::RegKey& crashpad_reg_key,
      std::wstring_view key_path_for_logging = {});

  static bool GrantLocalServiceAccessToHandlerPipeForTesting(
      const std::wstring& handler_ipc_pipe);

 private:
  friend class base::NoDestructor<CrashpadWin>;

  CrashpadWin();
  ~CrashpadWin() override;

  void ConfigureProcessExceptionHandling();

  bool GetCrashpadHandlerPath(base::FilePath* handler_path);

  // CrashpadDatabaseManager::Logger overrides
  void Log(std::string_view message) const override;
  void LogError(std::string_view message) const override;

  bool initialization_attempted_ = false;
  bool local_service_pipe_access_granted_ = false;
  std::unique_ptr<crashpad::CrashpadClient> crashpad_client_;
};

}  // namespace remoting

#endif  // REMOTING_BASE_CRASH_CRASHPAD_WIN_H_
