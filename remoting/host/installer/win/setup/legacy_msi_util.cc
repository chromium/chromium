// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/legacy_msi_util.h"

#include <windows.h>

#include <msi.h>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/location.h"
#include "base/logging.h"
#include "base/strings/string_util.h"
#include "base/threading/platform_thread.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/time/time.h"
#include "remoting/host/installer/win/setup/installer_constants.h"

namespace remoting::installer {

namespace {

// Default delegate backed by Windows Installer APIs. Not thread-safe because
// `UninstallProduct()` mutates process-global UI state via
// `::MsiSetInternalUI()`.
class LegacyMsiDelegateImpl : public LegacyMsiDelegate {
 public:
  LegacyMsiDelegateImpl() = default;
  LegacyMsiDelegateImpl(const LegacyMsiDelegateImpl&) = delete;
  LegacyMsiDelegateImpl& operator=(const LegacyMsiDelegateImpl&) = delete;
  ~LegacyMsiDelegateImpl() override = default;

  std::optional<std::vector<std::wstring>> FindRelatedProducts(
      const std::wstring& upgrade_code) override {
    base::ScopedBlockingCall scoped_blocking_call(
        FROM_HERE, base::BlockingType::MAY_BLOCK);
    // A product code GUID in `{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}` format
    // plus the terminating null character.
    static constexpr size_t kProductCodeBufferLength = 39;
    // Windows Installer's GUID specification requires uppercase hex digits.
    const std::wstring normalized_upgrade_code =
        base::ToUpperASCII(upgrade_code);
    std::vector<std::wstring> product_codes;
    for (DWORD index = 0;; ++index) {
      std::array<wchar_t, kProductCodeBufferLength> product_code = {};
      UINT result = ::MsiEnumRelatedProductsW(normalized_upgrade_code.c_str(),
                                              /*dwReserved=*/0, index,
                                              product_code.data());
      if (result == ERROR_NO_MORE_ITEMS) {
        break;
      }
      if (result != ERROR_SUCCESS) {
        LOG(ERROR) << "MsiEnumRelatedProductsW failed: " << result;
        return std::nullopt;
      }
      product_codes.emplace_back(product_code.data());
    }
    return product_codes;
  }

  UINT UninstallProduct(const std::wstring& product_code) override {
    base::ScopedBlockingCall scoped_blocking_call(
        FROM_HERE, base::BlockingType::WILL_BLOCK);
    INSTALLUILEVEL previous_ui_level =
        ::MsiSetInternalUI(INSTALLUILEVEL_NONE, /*phWnd=*/nullptr);
    // Disable Restart Manager so locked legacy files defer to pending-reboot
    // cleanup rather than silently shutting down user applications (e.g.
    // Explorer or Chrome) during background updates.
    UINT result = ::MsiConfigureProductExW(
        product_code.c_str(), INSTALLLEVEL_DEFAULT, INSTALLSTATE_ABSENT,
        L"REBOOT=ReallySuppress MSIRESTARTMANAGERCONTROL=Disable");
    ::MsiSetInternalUI(previous_ui_level, /*phWnd=*/nullptr);
    return result;
  }
};

}  // namespace

LegacyMsiDelegate::~LegacyMsiDelegate() = default;

std::unique_ptr<LegacyMsiDelegate> CreateLegacyMsiDelegate() {
  return std::make_unique<LegacyMsiDelegateImpl>();
}

std::optional<std::vector<std::wstring>> FindLegacyMsiProducts(
    LegacyMsiDelegate& delegate) {
  return delegate.FindRelatedProducts(kLegacyMsiUpgradeCode);
}

bool UninstallLegacyMsiProducts(LegacyMsiDelegate& delegate,
                                const std::vector<std::wstring>& product_codes,
                                base::TimeDelta initial_busy_retry_delay) {
  // Maximum attempts per product when `ERROR_INSTALL_ALREADY_RUNNING` indicates
  // another MSI transaction holds `_MSIExecute`. With the default 2s initial
  // delay and exponential backoff (2s, 4s, 8s, 16s), this waits up to 30s
  // before failing so callers such as Omaha can retry on the next update cycle.
  static constexpr int kUninstallBusyMaxAttempts = 5;

  bool all_removed = true;
  for (const std::wstring& product_code : product_codes) {
    LOG(WARNING) << "Uninstalling legacy MSI product " << product_code;
    UINT result = ERROR_SUCCESS;
    base::TimeDelta retry_delay = initial_busy_retry_delay;
    for (int attempt = 0; attempt < kUninstallBusyMaxAttempts; ++attempt) {
      result = delegate.UninstallProduct(product_code);
      if (result != ERROR_INSTALL_ALREADY_RUNNING ||
          attempt + 1 == kUninstallBusyMaxAttempts) {
        break;
      }
      LOG(WARNING) << "Windows Installer is busy while uninstalling "
                   << product_code << "; retrying in " << retry_delay;
      if (retry_delay.is_positive()) {
        base::PlatformThread::Sleep(retry_delay);
      }
      retry_delay *= 2;
    }

    switch (result) {
      case ERROR_SUCCESS:
        break;
      case ERROR_SUCCESS_REBOOT_REQUIRED:
        LOG(WARNING) << "Legacy MSI product " << product_code
                     << " requires a reboot to finish removal";
        break;
      case ERROR_SUCCESS_REBOOT_INITIATED:
        LOG(ERROR) << "Legacy MSI product " << product_code
                   << " uninstall initiated a system reboot; aborting "
                   << "remaining uninstalls";
        return false;
      case ERROR_UNKNOWN_PRODUCT:
        // Already removed (e.g. by a concurrent uninstall).
        break;
      default:
        LOG(ERROR) << "Failed to uninstall legacy MSI product " << product_code
                   << ": " << result;
        all_removed = false;
        break;
    }
  }
  return all_removed;
}

}  // namespace remoting::installer
