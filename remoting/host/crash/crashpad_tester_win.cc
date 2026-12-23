// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/crash/crashpad_tester.h"

#include <windows.h>

#include <stdint.h>

#include <initializer_list>
#include <ios>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/containers/heap_array.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/win/access_token.h"
#include "base/win/registry.h"
#include "base/win/scoped_handle.h"
#include "build/build_config.h"
#include "remoting/base/branding.h"
#include "remoting/base/crash/crashpad_database_manager.h"
#include "remoting/base/crash/crashpad_database_win.h"
#include "remoting/base/crash/crashpad_win.h"
#include "remoting/base/scoped_sc_handle_win.h"

namespace remoting {
namespace {

constexpr wchar_t kCrashpadSubdir[] = L"crashpad";
constexpr wchar_t kOfficialUserDataSubdir[] = L"Google\\Chrome Remote Desktop";
constexpr wchar_t kChromiumUserDataSubdir[] = L"Chromoting";

constexpr wchar_t kOfficialParentRegistryKeyPath[] =
    L"SOFTWARE\\Google\\Chrome Remote Desktop";
constexpr wchar_t kChromiumParentRegistryKeyPath[] = L"SOFTWARE\\Chromoting";

struct RegistryTarget {
  const wchar_t* key_path;
  const wchar_t* parent_key_path;
  REGSAM wow64_access;
  std::string_view display_path;
};

bool IsWindows64Bit() {
#if defined(ARCH_CPU_64_BITS)
  return true;
#else
  USHORT process_machine = IMAGE_FILE_MACHINE_UNKNOWN;
  USHORT native_machine = IMAGE_FILE_MACHINE_UNKNOWN;
  return ::IsWow64Process2(::GetCurrentProcess(), &process_machine,
                           &native_machine) &&
         process_machine != IMAGE_FILE_MACHINE_UNKNOWN;
#endif
}

std::vector<RegistryTarget> GetCrashpadRegistryTargets() {
  if (IsWindows64Bit()) {
    return {
        {kCrashpadOfficialRegistryKeyPath, kOfficialParentRegistryKeyPath,
         KEY_WOW64_64KEY,
         "HKLM\\SOFTWARE\\Google\\Chrome Remote Desktop\\crashpad"},
        {kCrashpadOfficialRegistryKeyPath, kOfficialParentRegistryKeyPath,
         KEY_WOW64_32KEY,
         "HKLM\\SOFTWARE\\WOW6432Node\\Google\\Chrome Remote Desktop\\"
         "crashpad"},
        {kCrashpadChromiumRegistryKeyPath, kChromiumParentRegistryKeyPath,
         KEY_WOW64_64KEY, "HKLM\\SOFTWARE\\Chromoting\\crashpad"},
        {kCrashpadChromiumRegistryKeyPath, kChromiumParentRegistryKeyPath,
         KEY_WOW64_32KEY, "HKLM\\SOFTWARE\\WOW6432Node\\Chromoting\\crashpad"},
    };
  }
  return {
      {kCrashpadOfficialRegistryKeyPath, kOfficialParentRegistryKeyPath, 0,
       "HKLM\\SOFTWARE\\Google\\Chrome Remote Desktop\\crashpad"},
      {kCrashpadChromiumRegistryKeyPath, kChromiumParentRegistryKeyPath, 0,
       "HKLM\\SOFTWARE\\Chromoting\\crashpad"},
  };
}

LONG DeleteRegistryKey(const wchar_t* key_path, REGSAM wow64_access) {
  return wow64_access != 0
             ? ::RegDeleteKeyExW(HKEY_LOCAL_MACHINE, key_path, wow64_access,
                                 /*Reserved=*/0)
             : ::RegDeleteKeyW(HKEY_LOCAL_MACHINE, key_path);
}

// Deletes `key_path` only if it contains no subkeys and no values, avoiding
// empty keys left behind after `--enable-rate-limit` or `--clear-overrides`.
// Returns true if the key was deleted (or already absent).
bool DeleteRegistryKeyIfEmpty(const wchar_t* key_path, REGSAM wow64_access) {
  base::win::RegKey key;
  const LONG open_res =
      key.Open(HKEY_LOCAL_MACHINE, key_path, KEY_QUERY_VALUE | wow64_access);
  if (open_res == ERROR_FILE_NOT_FOUND) {
    return true;
  }
  if (open_res != ERROR_SUCCESS) {
    return false;
  }
  DWORD subkeys = 0;
  DWORD values = 0;
  const LONG info_res = ::RegQueryInfoKeyW(
      key.Handle(), /*lpClass=*/nullptr, /*lpcchClass=*/nullptr,
      /*lpReserved=*/nullptr, &subkeys, /*lpcbMaxSubKeyLen=*/nullptr,
      /*lpcbMaxClassLen=*/nullptr, &values, /*lpcbMaxValueNameLen=*/nullptr,
      /*lpcbMaxValueLen=*/nullptr, /*lpcbSecurityDescriptor=*/nullptr,
      /*lpftLastWriteTime=*/nullptr);
  key.Close();
  if (info_res != ERROR_SUCCESS || subkeys != 0 || values != 0) {
    return false;
  }
  const LONG del_res = DeleteRegistryKey(key_path, wow64_access);
  return del_res == ERROR_SUCCESS || del_res == ERROR_FILE_NOT_FOUND;
}

// When the Crashpad handler does not respond to a crash, the Crashpad client in
// the target process waits 60 seconds (kMillisecondsUntilTerminate in
// crashpad_client_win.cc) and then terminates itself with
// kTerminationCodeCrashNoDump. Wait longer than that so the tester observes the
// exit code rather than timing out first.
constexpr DWORD kCrashProcessWaitTimeoutMs = 90'000;

// Exit codes that a Crashpad client terminates its process with when the crash
// could not be handled normally. These mirror crashpad::TerminationCodes in
// third_party/crashpad/crashpad/util/win/termination_codes.h.
constexpr DWORD kCrashpadTerminationCodeCrashNoDump = 0xFFFF7001;
constexpr DWORD kCrashpadTerminationCodeSnapshotFailed = 0xFFFF7002;
constexpr DWORD kCrashpadTerminationCodeNotConnectedToHandler = 0xFFFF7003;

constexpr base::TimeDelta kServiceTransitionTimeout = base::Seconds(30);
constexpr base::TimeDelta kServicePollInterval = base::Milliseconds(250);

std::optional<base::FilePath> QueryInstalledServiceDatabasePath() {
  ScopedScHandle scm(
      ::OpenSCManagerW(nullptr, SERVICES_ACTIVE_DATABASE, SC_MANAGER_CONNECT));
  if (!scm.is_valid()) {
    return std::nullopt;
  }
  ScopedScHandle service(
      ::OpenServiceW(scm.get(), kWindowsServiceName, SERVICE_QUERY_CONFIG));
  if (!service.is_valid()) {
    return std::nullopt;
  }

  DWORD bytes_needed = 0;
  if (!::QueryServiceConfigW(service.get(), nullptr, 0, &bytes_needed) &&
      ::GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
    return std::nullopt;
  }

  auto buffer = base::HeapArray<uint8_t>::Uninit(bytes_needed);
  auto* config = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buffer.data());
  if (!::QueryServiceConfigW(service.get(), config, bytes_needed,
                             &bytes_needed) ||
      !config->lpBinaryPathName) {
    return std::nullopt;
  }

  const base::FilePath service_exe =
      base::CommandLine::FromString(config->lpBinaryPathName).GetProgram();
  if (service_exe.empty() || !base::PathExists(service_exe)) {
    return std::nullopt;
  }
  return service_exe.DirName().Append(kCrashpadSubdir);
}

constexpr USHORT GetCurrentBuildMachine() {
#if defined(ARCH_CPU_X86_64)
  return IMAGE_FILE_MACHINE_AMD64;
#elif defined(ARCH_CPU_ARM64)
  return IMAGE_FILE_MACHINE_ARM64;
#elif defined(ARCH_CPU_X86)
  return IMAGE_FILE_MACHINE_I386;
#else
#error Unsupported Windows CPU architecture
#endif
}

std::optional<USHORT> GetTargetProcessMachine(HANDLE process) {
  // ProcessMachineTypeInfo (Windows 11 / Server 2022+) reports
  // IMAGE_FILE_MACHINE_AMD64 for x64-emulated processes on ARM64, whereas
  // IsWow64Process2 reports IMAGE_FILE_MACHINE_UNKNOWN because x64 emulation is
  // not WOW64.
  PROCESS_MACHINE_INFORMATION machine_info = {};
  if (::GetProcessInformation(process, ProcessMachineTypeInfo, &machine_info,
                              sizeof(machine_info))) {
    return machine_info.ProcessMachine;
  }

  // Fallback for Windows 10 (where ARM64 has no x64 emulation).
  USHORT process_machine = IMAGE_FILE_MACHINE_UNKNOWN;
  USHORT native_machine = IMAGE_FILE_MACHINE_UNKNOWN;
  if (::IsWow64Process2(process, &process_machine, &native_machine)) {
    return process_machine == IMAGE_FILE_MACHINE_UNKNOWN ? native_machine
                                                         : process_machine;
  }
  return std::nullopt;
}

// Returns a description of `exit_code` if it is a Crashpad termination code, or
// an empty string otherwise.
std::string_view DescribeCrashpadTerminationCode(DWORD exit_code) {
  switch (exit_code) {
    case kCrashpadTerminationCodeCrashNoDump:
      return " This is Crashpad's kTerminationCodeCrashNoDump: the crash "
             "handler did not respond, so the client terminated itself.";
    case kCrashpadTerminationCodeSnapshotFailed:
      return " This is Crashpad's kTerminationCodeSnapshotFailed: the crash "
             "handler could not take the initial process snapshot.";
    case kCrashpadTerminationCodeNotConnectedToHandler:
      return " This is Crashpad's kTerminationCodeNotConnectedToHandler: the "
             "process was never registered with the crash handler.";
    default:
      return std::string_view();
  }
}

// Mirrors the stop loop in remoting::installer::StopHostService()
// (remoting/host/installer/win/setup/service_util.cc), kept self-contained here
// to avoid pulling installer dependencies into this standalone tool.
bool StopServiceAndWait(SC_HANDLE service) {
  SERVICE_STATUS status = {};
  bool stop_sent = false;
  if (::ControlService(service, SERVICE_CONTROL_STOP, &status)) {
    stop_sent = true;
  } else {
    const DWORD error = ::GetLastError();
    if (error != ERROR_SERVICE_NOT_ACTIVE &&
        error != ERROR_SERVICE_CANNOT_ACCEPT_CTRL) {
      PLOG(ERROR) << "Failed to stop service '" << kWindowsServiceName << "'";
      return false;
    }
  }

  const base::TimeTicks stop_deadline =
      base::TimeTicks::Now() + kServiceTransitionTimeout;
  while (true) {
    if (!::QueryServiceStatus(service, &status)) {
      PLOG(ERROR) << "Failed to query status for service '"
                  << kWindowsServiceName << "'";
      return false;
    }
    if (status.dwCurrentState == SERVICE_STOPPED) {
      return true;
    }
    if (base::TimeTicks::Now() >= stop_deadline) {
      LOG(ERROR) << "Timed out waiting for service '" << kWindowsServiceName
                 << "' to stop.";
      return false;
    }
    // A service in SERVICE_START_PENDING rejects SERVICE_CONTROL_STOP with
    // ERROR_SERVICE_CANNOT_ACCEPT_CTRL; re-send the stop request once it
    // finishes starting and transitions out of SERVICE_START_PENDING.
    if (!stop_sent && status.dwCurrentState != SERVICE_START_PENDING &&
        status.dwCurrentState != SERVICE_STOP_PENDING) {
      if (::ControlService(service, SERVICE_CONTROL_STOP, &status)) {
        stop_sent = true;
      } else {
        const DWORD error = ::GetLastError();
        if (error == ERROR_SERVICE_NOT_ACTIVE) {
          return true;
        }
        if (error != ERROR_SERVICE_CANNOT_ACCEPT_CTRL) {
          PLOG(ERROR) << "Failed to stop service '" << kWindowsServiceName
                      << "'";
          return false;
        }
      }
    }
    base::PlatformThread::Sleep(kServicePollInterval);
  }
}

bool StartServiceAndWait(SC_HANDLE service) {
  if (!::StartServiceW(service, 0, nullptr) &&
      ::GetLastError() != ERROR_SERVICE_ALREADY_RUNNING) {
    PLOG(ERROR) << "Failed to start service '" << kWindowsServiceName << "'";
    return false;
  }

  SERVICE_STATUS status = {};
  const base::TimeTicks start_deadline =
      base::TimeTicks::Now() + kServiceTransitionTimeout;
  while (base::TimeTicks::Now() < start_deadline) {
    if (!::QueryServiceStatus(service, &status)) {
      PLOG(ERROR) << "Failed to query status for service '"
                  << kWindowsServiceName << "'";
      return false;
    }
    if (status.dwCurrentState == SERVICE_RUNNING) {
      return true;
    }
    if (status.dwCurrentState == SERVICE_STOPPED) {
      LOG(ERROR) << "Service '" << kWindowsServiceName
                 << "' stopped unexpectedly during startup (win32_exit_code="
                 << status.dwWin32ExitCode
                 << ", service_exit_code=" << status.dwServiceSpecificExitCode
                 << ").";
      return false;
    }
    base::PlatformThread::Sleep(kServicePollInterval);
  }

  LOG(ERROR) << "Timed out waiting for service '" << kWindowsServiceName
             << "' to reach SERVICE_RUNNING.";
  return false;
}

}  // namespace

std::string_view GetCrashpadTesterElevationHint() {
  return "Administrator";
}

std::string_view GetCrashpadTesterServiceName() {
  return "the 'chromoting' Windows service";
}

std::string_view GetCrashpadTesterUsageNotes() {
  return "\n"
         "Note: Crashing or inspecting LocalSystem host processes requires an\n"
         "elevated Administrator (or SYSTEM) command prompt.\n\n"
         "Note: Override flags (--set-*, --*-rate-limit, --clear-overrides)\n"
         "and --status apply across both official and Chromium registry keys\n"
         "(and both 64-bit and 32-bit/WOW6432Node views on 64-bit Windows).\n"
         "Only --crash-pid requires matching the target process bitness\n"
         "(32-bit vs. 64-bit).\n";
}

bool PrintCrashpadOverrideStatus() {
  bool ok = true;
  bool any_present = false;
  for (const RegistryTarget& target : GetCrashpadRegistryTargets()) {
    base::win::RegKey key;
    const LONG open_res = key.Open(HKEY_LOCAL_MACHINE, target.key_path,
                                   KEY_READ | target.wow64_access);
    if (open_res == ERROR_FILE_NOT_FOUND) {
      continue;
    }
    if (!any_present) {
      std::cout << "Registry overrides:\n"
                << "  (Read by the host at startup; restart the host to apply "
                   "changes.)\n";
      any_present = true;
    }
    std::cout << "  " << target.display_path << ":\n";
    if (open_res != ERROR_SUCCESS) {
      std::cerr << "    ERROR: Unable to open registry key (error=" << open_res
                << ")\n";
      ok = false;
      continue;
    }

    const CrashpadWin::RegistryConfig config =
        CrashpadWin::ReadRegistryConfigFromKey(key);
    if (config.upload_url.has_value()) {
      std::cout << "    UploadUrl: " << *config.upload_url << '\n';
    } else {
      DWORD url_bytes = 0;
      DWORD url_type = 0;
      const LONG url_res = key.ReadValue(kCrashpadUploadUrlValue, nullptr,
                                         &url_bytes, &url_type);
      if (url_res == ERROR_FILE_NOT_FOUND) {
        std::cout << "    UploadUrl: <default production URL>\n";
      } else if (url_res != ERROR_SUCCESS || url_type != REG_SZ) {
        std::cout << "    UploadUrl: <unreadable or non-REG_SZ (error="
                  << url_res << ", type=" << url_type
                  << ")> (ignored; using production URL)\n";
      } else {
        std::cout << "    UploadUrl: <invalid REG_SZ value> (ignored; using "
                     "production URL)\n";
      }
    }

    DWORD rate_val = 0;
    DWORD rate_bytes = sizeof(rate_val);
    DWORD rate_type = 0;
    const LONG rate_res = key.ReadValue(kCrashpadDisableRateLimitValue,
                                        &rate_val, &rate_bytes, &rate_type);
    if (rate_res != ERROR_FILE_NOT_FOUND &&
        (rate_res != ERROR_SUCCESS || rate_type != REG_DWORD ||
         rate_bytes != sizeof(rate_val))) {
      std::cout << "    DisableRateLimit: <unreadable or non-REG_DWORD (error="
                << rate_res << ", type=" << rate_type
                << ")> (ignored; using false)\n";
    } else {
      std::cout << "    DisableRateLimit: "
                << (config.disable_rate_limit ? "true (--no-rate-limit)"
                                              : "false")
                << '\n';
    }
  }

  if (!any_present) {
    std::cout
        << "Registry overrides:\n"
        << "  <not configured> (using production upload URL and default rate "
           "limit)\n";
  }
  return ok;
}

bool PrintDefaultCrashpadDatabasesStatus() {
  const std::optional<base::FilePath> installed_service_db_path =
      QueryInstalledServiceDatabasePath();
  base::FilePath system_db_path =
      installed_service_db_path.value_or(base::FilePath());
  if (system_db_path.empty()) {
    base::FilePath assets_dir;
    if (base::PathService::Get(base::DIR_ASSETS, &assets_dir)) {
      system_db_path = assets_dir.Append(kCrashpadSubdir);
    }
  }

  bool ok = true;
  if (!system_db_path.empty()) {
    ok = PrintCrashpadDatabaseStatus("System Crashpad database", system_db_path,
                                     /*is_explicit_path=*/false) &&
         ok;
  }

  if (!IsCurrentProcessLocalSystem()) {
    base::FilePath local_app_data;
    if (base::PathService::Get(base::DIR_LOCAL_APP_DATA, &local_app_data) &&
        !local_app_data.empty()) {
      const base::FilePath official_user_db =
          local_app_data.Append(kOfficialUserDataSubdir)
              .Append(kCrashpadSubdir);
      const base::FilePath chromium_user_db =
          local_app_data.Append(kChromiumUserDataSubdir)
              .Append(kCrashpadSubdir);

      bool printed_any_user_db = false;
      for (const auto& [label, candidate_path] :
           std::initializer_list<std::pair<std::string_view, base::FilePath>>{
               {"Per-user Crashpad database (Official)", official_user_db},
               {"Per-user Crashpad database (Chromium)", chromium_user_db},
           }) {
        if (candidate_path == system_db_path ||
            !base::PathExists(candidate_path)) {
          continue;
        }
        printed_any_user_db = true;
        ok = PrintCrashpadDatabaseStatus(label, candidate_path,
                                         /*is_explicit_path=*/false) &&
             ok;
      }

      if (!printed_any_user_db) {
        // Infer the active installation's branding only from an installed
        // service path (not from a local DIR_ASSETS build directory), falling
        // back to this binary's compiled default.
        base::FilePath fallback_user_db;
        if (installed_service_db_path.has_value()) {
          const std::string lower_service_path =
              base::ToLowerASCII(installed_service_db_path->AsUTF8Unsafe());
          if (lower_service_path.find("\\google\\chrome remote desktop\\") !=
              std::string::npos) {
            fallback_user_db = official_user_db;
          } else if (lower_service_path.find("\\chromoting\\") !=
                     std::string::npos) {
            fallback_user_db = chromium_user_db;
          }
        }
        if (fallback_user_db.empty()) {
          const base::FilePath user_data_dir = GetPerUserDataDir();
          if (!user_data_dir.empty()) {
            fallback_user_db = user_data_dir.Append(kCrashpadSubdir);
          }
        }
        if (!fallback_user_db.empty() && fallback_user_db != system_db_path) {
          ok = PrintCrashpadDatabaseStatus("Per-user Crashpad database",
                                           fallback_user_db,
                                           /*is_explicit_path=*/false) &&
               ok;
        }
      }
    }
  }

  return ok;
}

int TriggerCrashInProcess(unsigned int pid) {
  // Enable SeDebugPrivilege when present (e.g. elevated Administrator prompt)
  // so OpenProcess can obtain PROCESS_CREATE_THREAD / VM rights on LocalSystem
  // and LocalService host processes whose default DACLs only grant read access
  // to Administrators.
  if (auto token = base::win::AccessToken::FromCurrentProcess(
          /*impersonation=*/false, TOKEN_ADJUST_PRIVILEGES);
      !token.has_value() ||
      !token->SetPrivilege(SE_DEBUG_NAME, /*enable=*/true).has_value()) {
    VLOG(1) << "SeDebugPrivilege was not enabled; continuing with default "
               "token access.";
  }

  constexpr DWORD kDesiredAccess =
      PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
      PROCESS_VM_WRITE | PROCESS_VM_READ | SYNCHRONIZE;
  base::win::ScopedHandle process(
      ::OpenProcess(kDesiredAccess, /*bInheritHandle=*/FALSE, pid));
  if (!process.is_valid()) {
    const DWORD error = ::GetLastError();
    PLOG(ERROR) << "Failed to open process " << pid;
    if (error == ERROR_ACCESS_DENIED) {
      std::cerr << "Hint: Run from an elevated Administrator prompt, or as "
                   "SYSTEM (e.g. 'psexec -s') when targeting LocalSystem host "
                   "processes.\n";
    }
    return kCrashpadTesterErrorExitCode;
  }

  BOOL is_critical = FALSE;
  if (::IsProcessCritical(process.get(), &is_critical) && is_critical) {
    LOG(ERROR) << "Refusing to crash critical system process (PID " << pid
               << ").";
    return kCrashpadTesterUsageExitCode;
  }

  const std::optional<USHORT> target_machine =
      GetTargetProcessMachine(process.get());
  if (!target_machine.has_value()) {
    PLOG(ERROR) << "Failed to determine architecture of target PID " << pid;
    return kCrashpadTesterErrorExitCode;
  }
  constexpr USHORT kSelfMachine = GetCurrentBuildMachine();
  if (*target_machine != kSelfMachine) {
    LOG(ERROR) << "Architecture mismatch between tester (0x" << std::hex
               << kSelfMachine << ") and target PID " << std::dec << pid
               << " (0x" << std::hex << *target_machine << std::dec << ").";
    return kCrashpadTesterErrorExitCode;
  }

  // Resolve kernel32!EnterCriticalSection, which forwards to
  // ntdll!RtlEnterCriticalSection — a CFG-valid export mapped at the same base
  // address in every same-architecture process in the boot session. Calling it
  // with lpParameter == nullptr raises a user-mode EXCEPTION_ACCESS_VIOLATION
  // that reaches RtlUserThreadStart's unhandled exception filter (Crashpad).
  HMODULE kernel32 = ::GetModuleHandleW(L"kernel32.dll");
  auto crash_start_routine = reinterpret_cast<LPTHREAD_START_ROUTINE>(
      kernel32 ? ::GetProcAddress(kernel32, "EnterCriticalSection") : nullptr);
  if (!crash_start_routine) {
    PLOG(ERROR) << "Failed to resolve kernel32!EnterCriticalSection";
    return kCrashpadTesterErrorExitCode;
  }

  DWORD thread_id = 0;
  base::win::ScopedHandle thread(
      ::CreateRemoteThread(process.get(), nullptr, 0, crash_start_routine,
                           /*lpParameter=*/nullptr, 0, &thread_id));
  if (!thread.is_valid()) {
    const DWORD error = ::GetLastError();
    PLOG(ERROR) << "Failed to create remote thread in process " << pid;
    // The error code that a cross-session target produces has not been
    // confirmed, so the hint is worded as one possible cause. It is skipped for
    // access denied, which the log line above already explains.
    if (error != ERROR_ACCESS_DENIED) {
      std::cerr << "Hint: One possible cause is a target that runs in a "
                   "different session (e.g. the session 0 host service). If "
                   "that applies, retry from that session, for example as "
                   "SYSTEM via 'psexec -s'.\n";
    }
    return kCrashpadTesterErrorExitCode;
  }

  const DWORD wait_res =
      ::WaitForSingleObject(process.get(), kCrashProcessWaitTimeoutMs);
  if (wait_res != WAIT_OBJECT_0) {
    LOG(ERROR) << "Timed out or failed waiting for target PID " << pid
               << " to terminate after crash injection (wait_res=" << wait_res
               << ").";
    return kCrashpadTesterErrorExitCode;
  }

  DWORD exit_code = 0;
  if (!::GetExitCodeProcess(process.get(), &exit_code)) {
    PLOG(ERROR) << "Failed to query exit code of crashed PID " << pid;
    return kCrashpadTesterErrorExitCode;
  }

  std::cout << "Triggered access violation in PID " << pid << " (remote thread "
            << thread_id << ", exit code 0x" << std::hex << std::uppercase
            << exit_code << std::dec << std::nouppercase << ").\n";
  // An EXCEPTION_ACCESS_VIOLATION exit code shows that the injected crash
  // terminated the process. It does not show that Crashpad captured it: a
  // process without a Crashpad client exits with the same code.
  if (exit_code != EXCEPTION_ACCESS_VIOLATION) {
    LOG(WARNING) << "Target process exited with unexpected code 0x" << std::hex
                 << std::uppercase << exit_code << std::dec << std::nouppercase
                 << " (expected 0xC0000005 EXCEPTION_ACCESS_VIOLATION)."
                 << DescribeCrashpadTerminationCode(exit_code);
  }
  return kCrashpadTesterSuccessExitCode;
}

bool SetCrashpadUploadUrlOverride(std::string_view url) {
  if (!IsValidCrashpadUploadUrlOverride(url)) {
    return false;
  }

  const std::wstring wide_url = base::UTF8ToWide(url);
  for (const RegistryTarget& target : GetCrashpadRegistryTargets()) {
    base::win::RegKey key;
    const LONG create_res = key.Create(HKEY_LOCAL_MACHINE, target.key_path,
                                       KEY_SET_VALUE | target.wow64_access);
    if (create_res != ERROR_SUCCESS) {
      ::SetLastError(create_res);
      PLOG(ERROR) << "Failed to open " << target.display_path
                  << " for writing (run as Administrator)";
      return false;
    }

    const LONG write_res =
        key.WriteValue(kCrashpadUploadUrlValue, wide_url.c_str());
    if (write_res != ERROR_SUCCESS) {
      ::SetLastError(write_res);
      PLOG(ERROR) << "Failed to write " << kCrashpadUploadUrlValue << " in "
                  << target.display_path;
      return false;
    }

    std::cout << "Set " << target.display_path << "\\"
              << base::WideToUTF8(kCrashpadUploadUrlValue) << " = " << url
              << '\n';
  }
  return true;
}

bool SetCrashpadDisableRateLimitOverride(bool disable) {
  const std::vector<RegistryTarget> targets = GetCrashpadRegistryTargets();
  if (disable) {
    bool all_have_upload_url = true;
    for (const RegistryTarget& target : targets) {
      base::win::RegKey key;
      const LONG create_res =
          key.Create(HKEY_LOCAL_MACHINE, target.key_path,
                     KEY_READ | KEY_SET_VALUE | target.wow64_access);
      if (create_res != ERROR_SUCCESS) {
        ::SetLastError(create_res);
        PLOG(ERROR) << "Failed to open " << target.display_path
                    << " for writing (run as Administrator)";
        return false;
      }
      const LONG write_res =
          key.WriteValue(kCrashpadDisableRateLimitValue, DWORD{1});
      if (write_res != ERROR_SUCCESS) {
        ::SetLastError(write_res);
        PLOG(ERROR) << "Failed to write " << kCrashpadDisableRateLimitValue
                    << " in " << target.display_path;
        return false;
      }
      std::cout << "Set " << target.display_path << "\\"
                << base::WideToUTF8(kCrashpadDisableRateLimitValue) << " = 1\n";
      if (!CrashpadWin::ReadRegistryConfigFromKey(key).upload_url.has_value()) {
        all_have_upload_url = false;
      }
    }
    if (!all_have_upload_url) {
      std::cout << "Warning: No valid UploadUrl override is set; crashes will "
                   "upload unthrottled to the production endpoint. Run "
                   "--clear-overrides after testing.\n";
    } else {
      std::cout << "Note: Override persists across host restarts; run "
                   "--clear-overrides after testing.\n";
    }
    return true;
  }

  bool ok = true;
  bool removed_any = false;
  for (const RegistryTarget& target : targets) {
    base::win::RegKey key;
    const LONG open_res = key.Open(HKEY_LOCAL_MACHINE, target.key_path,
                                   KEY_SET_VALUE | target.wow64_access);
    if (open_res == ERROR_FILE_NOT_FOUND) {
      continue;
    }
    if (open_res != ERROR_SUCCESS) {
      ::SetLastError(open_res);
      PLOG(ERROR) << "Failed to open " << target.display_path
                  << " for writing (run as Administrator)";
      ok = false;
      continue;
    }
    const LONG del_res = key.DeleteValue(kCrashpadDisableRateLimitValue);
    if (del_res == ERROR_FILE_NOT_FOUND) {
      continue;
    }
    if (del_res != ERROR_SUCCESS) {
      ::SetLastError(del_res);
      PLOG(ERROR) << "Failed to delete " << kCrashpadDisableRateLimitValue
                  << " in " << target.display_path;
      ok = false;
      continue;
    }
    key.Close();
    if (DeleteRegistryKeyIfEmpty(target.key_path, target.wow64_access)) {
      DeleteRegistryKeyIfEmpty(target.parent_key_path, target.wow64_access);
    }
    removed_any = true;
    std::cout << "Removed " << target.display_path << "\\"
              << base::WideToUTF8(kCrashpadDisableRateLimitValue) << '\n';
  }
  if (!removed_any && ok) {
    std::cout << base::WideToUTF8(kCrashpadDisableRateLimitValue)
              << " is not set in any Crashpad registry key.\n";
  }
  return ok;
}

bool ClearCrashpadOverrides() {
  bool ok = true;
  bool cleared_any = false;
  for (const RegistryTarget& target : GetCrashpadRegistryTargets()) {
    base::win::RegKey key;
    const LONG open_res = key.Open(HKEY_LOCAL_MACHINE, target.key_path,
                                   KEY_SET_VALUE | target.wow64_access);
    if (open_res == ERROR_FILE_NOT_FOUND) {
      continue;
    }
    if (open_res != ERROR_SUCCESS) {
      ::SetLastError(open_res);
      PLOG(ERROR) << "Failed to open " << target.display_path
                  << " (run as Administrator)";
      ok = false;
      continue;
    }

    // Delete override values explicitly first as a fallback in case the
    // crashpad subkey contains unexpected child subkeys that prevent deleting
    // the key itself.
    bool values_cleared = true;
    for (const wchar_t* value_name :
         {kCrashpadUploadUrlValue, kCrashpadDisableRateLimitValue}) {
      const LONG del_res = key.DeleteValue(value_name);
      if (del_res != ERROR_SUCCESS && del_res != ERROR_FILE_NOT_FOUND) {
        ::SetLastError(del_res);
        PLOG(ERROR) << "Failed to delete registry value " << value_name
                    << " in " << target.display_path;
        values_cleared = false;
        ok = false;
      }
    }
    key.Close();
    if (!values_cleared) {
      continue;
    }

    const LONG del_key_res =
        DeleteRegistryKey(target.key_path, target.wow64_access);
    if (del_key_res != ERROR_SUCCESS && del_key_res != ERROR_FILE_NOT_FOUND) {
      LOG(WARNING) << "Cleared Crashpad override values, but could not delete "
                      "subkey "
                   << target.display_path << " (error " << del_key_res << ").";
    } else {
      DeleteRegistryKeyIfEmpty(target.parent_key_path, target.wow64_access);
      std::cout << "Cleared Crashpad registry overrides under "
                << target.display_path << ".\n";
    }
    cleared_any = true;
  }

  if (!cleared_any && ok) {
    std::cout << "No Crashpad registry overrides present.\n";
  }
  return ok;
}

bool RestartChromotingHostService() {
  ScopedScHandle scm(
      ::OpenSCManagerW(nullptr, SERVICES_ACTIVE_DATABASE, SC_MANAGER_CONNECT));
  if (!scm.is_valid()) {
    PLOG(ERROR) << "Failed to open Service Control Manager";
    return false;
  }

  ScopedScHandle service(
      ::OpenServiceW(scm.get(), kWindowsServiceName,
                     SERVICE_STOP | SERVICE_START | SERVICE_QUERY_STATUS));
  if (!service.is_valid()) {
    const DWORD error = ::GetLastError();
    PLOG(ERROR) << "Failed to open service '" << kWindowsServiceName << "'";
    if (error == ERROR_ACCESS_DENIED) {
      std::cerr << "Hint: Run from an elevated Administrator prompt.\n";
    }
    return false;
  }

  SERVICE_STATUS status = {};
  if (!::QueryServiceStatus(service.get(), &status)) {
    PLOG(ERROR) << "Failed to query status for service '" << kWindowsServiceName
                << "'";
    return false;
  }
  const std::string service_name = base::WideToUTF8(kWindowsServiceName);
  if (status.dwCurrentState == SERVICE_STOPPED) {
    // Do not start a deliberately stopped/disabled host; overrides will take
    // effect automatically the next time the service is started.
    std::cout << "Service '" << service_name
              << "' is not running; overrides will apply on next start.\n";
    return true;
  }

  if (!StopServiceAndWait(service.get())) {
    return false;
  }

  if (!StartServiceAndWait(service.get())) {
    std::cerr << "WARNING: Service '" << service_name
              << "' was stopped and is NOT running. Start it manually from an "
                 "elevated prompt with: sc start "
              << service_name << '\n';
    return false;
  }

  std::cout << "Restarted service '" << service_name << "'.\n";
  return true;
}

}  // namespace remoting
