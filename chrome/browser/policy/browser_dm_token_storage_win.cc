// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/policy/browser_dm_token_storage_win.h"

#include <objbase.h>

#include <unknwn.h>
#include <windows.h>

#include <comutil.h>
#include <oleauto.h>
#include <winerror.h>
#include <wrl/client.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/enterprise_util.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/path_service.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/win/registry.h"
#include "base/win/win_util.h"
#include "build/branding_buildflags.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/installer/util/install_util.h"
#include "chrome/installer/util/util_constants.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/policy/core/common/policy_switches.h"
#include "content/public/browser/browser_thread.h"

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/google/google_update_app_command.h"
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

namespace policy {
namespace {

DeviceManagementAndCBCMState GetDeviceManagementAndCBCMState(
    bool is_device_managed,
    bool is_cbcm_available) {
  if (is_device_managed && is_cbcm_available) {
    return DeviceManagementAndCBCMState::kBoth;
  }
  if (is_device_managed) {
    return DeviceManagementAndCBCMState::kDeviceManagementOnly;
  }
  if (is_cbcm_available) {
    return DeviceManagementAndCBCMState::kCBCMOnly;
  }
  return DeviceManagementAndCBCMState::kNeither;
}

bool StoreDMTokenInRegistry(const std::string& token) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  if (token.empty()) {
    return false;
  }

  auto app_command = GetUpdaterAppCommand(installer::kCmdStoreDMToken);
  if (!app_command.has_value()) {
    return false;
  }

  std::string token_base64 = base::Base64Encode(token);
  VARIANT var;
  VariantInit(&var);
  _variant_t token_var = token_base64.c_str();
  if (FAILED(app_command.value()->execute(token_var, var, var, var, var, var,
                                          var, var, var))) {
    return false;
  }

  // TODO(crbug.com/41377531): Get the status of the app command execution and
  // return a corresponding value for |success|. For now, assume that the call
  // to setup.exe succeeds.
  return true;
#else
  return false;
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
}

bool DeleteDMTokenFromRegistry() {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  auto app_command = GetUpdaterAppCommand(installer::kCmdDeleteDMToken);
  if (!app_command.has_value()) {
    return false;
  }

  VARIANT var;
  VariantInit(&var);
  if (FAILED(app_command.value()->execute(var, var, var, var, var, var, var,
                                          var, var))) {
    return false;
  }

  // TODO(crbug.com/41377531): Get the status of the app command execution and
  // return a corresponding value for |success|. For now, assume that the call
  // to setup.exe succeeds.
  return true;
#else
  return false;
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
}

std::optional<base::FilePath> GetFakeDmserverDmTokenFilePath(bool create_dir) {
  base::FilePath token_dir;
  if (!base::PathService::Get(chrome::DIR_USER_DATA, &token_dir)) {
    LOG_POLICY(WARNING, CBCM_ENROLLMENT)
        << "Failed to get user data directory path.";
    return std::nullopt;
  }

  token_dir = token_dir.AppendASCII("Policy").AppendASCII("Enrollment");
  if (create_dir && !base::CreateDirectory(token_dir)) {
    LOG_POLICY(WARNING, CBCM_ENROLLMENT)
        << "Failed to create DMToken storage directory: " << token_dir;
    return std::nullopt;
  }

  return token_dir.AppendASCII("dmtoken");
}

std::string ReadDMTokenFromUserDataDir() {
  std::optional<base::FilePath> token_file_path =
      GetFakeDmserverDmTokenFilePath(/*create_dir=*/false);
  if (!token_file_path) {
    return std::string();
  }

  std::string token;
  if (!base::ReadFileToStringWithMaxSize(*token_file_path, &token,
                                         installer::kMaxDMTokenLength)) {
    return std::string();
  }
  return std::string(base::TrimWhitespaceASCII(token, base::TRIM_ALL));
}

bool StoreDMTokenInUserDataDir(const std::string& token) {
  std::optional<base::FilePath> token_file_path =
      GetFakeDmserverDmTokenFilePath(/*create_dir=*/true);
  if (!token_file_path) {
    return false;
  }
  return base::ImportantFileWriter::WriteFileAtomically(*token_file_path,
                                                        token);
}

bool DeleteDMTokenFromUserDataDir() {
  std::optional<base::FilePath> token_file_path =
      GetFakeDmserverDmTokenFilePath(/*create_dir=*/false);
  if (!token_file_path) {
    return false;
  }
  return base::DeleteFile(*token_file_path);
}
}  // namespace

std::string BrowserDMTokenStorageWin::InitClientId() {
  // For the client id, use the Windows machine GUID.
  base::win::RegKey key;
  LSTATUS status =
      key.Open(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography",
               KEY_QUERY_VALUE | KEY_WOW64_64KEY);
  if (status != ERROR_SUCCESS) {
    return std::string();
  }

  std::wstring value;
  status = key.ReadValue(L"MachineGuid", &value);
  if (status != ERROR_SUCCESS) {
    return std::string();
  }

  std::string client_id;
  if (!base::WideToUTF8(value, &client_id)) {
    return std::string();
  }
  return client_id;
}

std::string BrowserDMTokenStorageWin::InitEnrollmentToken() {
  return base::WideToUTF8(InstallUtil::GetCloudManagementEnrollmentToken());
}

namespace {

// Free functions so the background histogram task never touches `this`.
std::string GetDMToken() {
  if (IsFakeDmserverEnabled()) {
    return ReadDMTokenFromUserDataDir();
  }

  // At the time of writing (January 2018), the DM token is about 200 bytes
  // long. The initial size of the buffer should be enough to cover most
  // realistic future size-increase scenarios, although we still make an effort
  // to support somewhat larger token sizes just to be safe.
  constexpr size_t kInitialDMTokenSize = 512;

  base::win::RegKey key;
  std::wstring dm_token_value_name;
  std::vector<char> raw_value(kInitialDMTokenSize);

  // Prefer the app-neutral location over the browser's to match Google Update's
  // behavior.
  for (const auto& location : {InstallUtil::BrowserLocation(false),
                               InstallUtil::BrowserLocation(true)}) {
    std::tie(key, dm_token_value_name) =
        InstallUtil::GetCloudManagementDmTokenLocation(
            InstallUtil::ReadOnly(true), location);
    if (!key.Valid()) {
      continue;
    }

    DWORD dtype = REG_NONE;
    DWORD size = static_cast<DWORD>(raw_value.size());
    auto result = key.ReadValue(dm_token_value_name.c_str(), raw_value.data(),
                                &size, &dtype);
    if (result == ERROR_MORE_DATA && size <= installer::kMaxDMTokenLength) {
      raw_value.resize(size);
      result = key.ReadValue(dm_token_value_name.c_str(), raw_value.data(),
                             &size, &dtype);
    }
    if (result != ERROR_SUCCESS || dtype != REG_BINARY || size == 0) {
      continue;
    }

    CHECK_LE(size, installer::kMaxDMTokenLength, base::NotFatalUntil::M162);
    return std::string(base::TrimWhitespaceASCII(
        std::string_view(raw_value.data(), size), base::TRIM_ALL));
  }

  DVLOG(1) << "Failed to get DMToken from Registry.";
  return std::string();
}

void RecordEnterpriseHistograms() {
  const bool is_cbcm_available =
      !InstallUtil::GetCloudManagementEnrollmentToken().empty() ||
      !GetDMToken().empty();

  base::UmaHistogramEnumeration(
      "EnterpriseCheck.IsManagedOrEnterpriseDeviceAndCBCM",
      GetDeviceManagementAndCBCMState(base::IsManagedOrEnterpriseDevice(),
                                      is_cbcm_available));

  base::UmaHistogramEnumeration(
      "EnterpriseCheck.IsManagedOrEnterpriseDeviceAndCBCM2",
      GetDeviceManagementAndCBCMState(
          base::IsManagedDevice() || base::win::IsDeviceJoinedToAzureAD(),
          is_cbcm_available));
}

}  // namespace

std::string BrowserDMTokenStorageWin::InitDMToken() {
  return GetDMToken();
}

void BrowserDMTokenStorageWin::OnTokenInitialized() {
  if (umas_collected_) {
    return;
  }
  umas_collected_ = true;

  // Enterprise checks may load system DLLs, so keep them off the UI thread.
  base::ThreadPool::PostTask(FROM_HERE,
                             {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
                              base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
                             base::BindOnce(&RecordEnterpriseHistograms));
}

bool BrowserDMTokenStorageWin::InitEnrollmentErrorOption() {
  return InstallUtil::ShouldCloudManagementBlockOnFailure();
}

bool BrowserDMTokenStorageWin::CanInitEnrollmentToken() const {
  return true;
}

BrowserDMTokenStorage::StoreTask BrowserDMTokenStorageWin::SaveDMTokenTask(
    const std::string& token,
    const std::string& client_id) {
  if (IsFakeDmserverEnabled()) {
    return base::BindOnce(&StoreDMTokenInUserDataDir, token);
  }
  return base::BindOnce(&StoreDMTokenInRegistry, token);
}

BrowserDMTokenStorage::StoreTask BrowserDMTokenStorageWin::DeleteDMTokenTask(
    const std::string& client_id) {
  if (IsFakeDmserverEnabled()) {
    return base::BindOnce(&DeleteDMTokenFromUserDataDir);
  }
  return base::BindOnce(&DeleteDMTokenFromRegistry);
}

scoped_refptr<base::TaskRunner>
BrowserDMTokenStorageWin::SaveDMTokenTaskRunner() {
  return com_sta_task_runner_;
}

BrowserDMTokenStorageWin::BrowserDMTokenStorageWin()
    : com_sta_task_runner_(
          base::ThreadPool::CreateCOMSTATaskRunner({base::MayBlock()})) {}

BrowserDMTokenStorageWin::~BrowserDMTokenStorageWin() = default;

}  // namespace policy
