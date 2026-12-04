// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INSTALLER_WIN_SETUP_LEGACY_MSI_UTIL_H_
#define REMOTING_HOST_INSTALLER_WIN_SETUP_LEGACY_MSI_UTIL_H_

// Helpers for detecting and silently removing the legacy 32-bit WiX MSI
// (`chromoting.msi`) installation of the Windows host.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/time/time.h"
#include "base/win/windows_types.h"

namespace remoting::installer {

// Thin wrapper around the Windows Installer APIs used to find and remove the
// legacy MSI, so tests can substitute a fake.
class LegacyMsiDelegate {
 public:
  LegacyMsiDelegate(const LegacyMsiDelegate&) = delete;
  LegacyMsiDelegate& operator=(const LegacyMsiDelegate&) = delete;
  virtual ~LegacyMsiDelegate();

  // Returns the product codes of installed products registered with
  // `upgrade_code`, or `std::nullopt` if the products cannot be enumerated.
  virtual std::optional<std::vector<std::wstring>> FindRelatedProducts(
      const std::wstring& upgrade_code) = 0;

  // Silently uninstalls `product_code` without UI or a forced reboot, and
  // returns the Windows Installer result code.
  virtual UINT UninstallProduct(const std::wstring& product_code) = 0;

 protected:
  LegacyMsiDelegate() = default;
};

// Returns a `LegacyMsiDelegate` backed by the Windows Installer APIs.
// The returned delegate is not thread-safe because `UninstallProduct()` mutates
// process-global Windows Installer UI state via `::MsiSetInternalUI()`.
std::unique_ptr<LegacyMsiDelegate> CreateLegacyMsiDelegate();

// Returns the product codes of installed legacy MSI products (matching
// `kLegacyMsiUpgradeCode`), or `std::nullopt` if they cannot be enumerated.
std::optional<std::vector<std::wstring>> FindLegacyMsiProducts(
    LegacyMsiDelegate& delegate);

// Silently uninstalls every product in `product_codes`, retrying briefly with
// exponential backoff (starting at `initial_busy_retry_delay`) if another
// Windows Installer transaction is already running
// (`ERROR_INSTALL_ALREADY_RUNNING`); if the lock persists longer, callers such
// as Omaha retry on the next update cycle. A product that is already gone, or
// whose removal requires a reboot to finish, is treated as removed. Returns
// false immediately if an uninstall initiates a system reboot
// (`ERROR_SUCCESS_REBOOT_INITIATED`), or returns false after attempting all
// products if any product could not be removed.
bool UninstallLegacyMsiProducts(
    LegacyMsiDelegate& delegate,
    const std::vector<std::wstring>& product_codes,
    base::TimeDelta initial_busy_retry_delay = base::Seconds(2));

}  // namespace remoting::installer

#endif  // REMOTING_HOST_INSTALLER_WIN_SETUP_LEGACY_MSI_UTIL_H_
