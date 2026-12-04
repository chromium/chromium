// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/legacy_msi_util.h"

#include <windows.h>

#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "remoting/host/installer/win/setup/installer_constants.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::installer {

namespace {

constexpr wchar_t kProductA[] = L"{11111111-1111-1111-1111-111111111111}";
constexpr wchar_t kProductB[] = L"{22222222-2222-2222-2222-222222222222}";

class FakeLegacyMsiDelegate : public LegacyMsiDelegate {
 public:
  std::optional<std::vector<std::wstring>> FindRelatedProducts(
      const std::wstring& upgrade_code) override {
    last_upgrade_code = upgrade_code;
    return related_products;
  }

  UINT UninstallProduct(const std::wstring& product_code) override {
    uninstalled.push_back(product_code);
    auto it = uninstall_results.find(product_code);
    if (it == uninstall_results.end() || it->second.empty()) {
      return ERROR_SUCCESS;
    }
    UINT result = it->second.front();
    if (it->second.size() > 1) {
      it->second.pop_front();
    }
    return result;
  }

  std::optional<std::vector<std::wstring>> related_products =
      std::vector<std::wstring>();
  std::map<std::wstring, std::deque<UINT>> uninstall_results;
  std::wstring last_upgrade_code;
  std::vector<std::wstring> uninstalled;
};

}  // namespace

TEST(LegacyMsiUtilTest, FindLegacyMsiProductsUsesLegacyUpgradeCode) {
  FakeLegacyMsiDelegate delegate;
  delegate.related_products = std::vector<std::wstring>{kProductA};

  std::optional<std::vector<std::wstring>> products =
      FindLegacyMsiProducts(delegate);
  ASSERT_TRUE(products.has_value());
  EXPECT_EQ(*products, std::vector<std::wstring>{kProductA});
  EXPECT_EQ(delegate.last_upgrade_code, kLegacyMsiUpgradeCode);
  EXPECT_EQ(delegate.last_upgrade_code,
            base::ToUpperASCII(kLegacyMsiUpgradeCode));
}

TEST(LegacyMsiUtilTest, FindLegacyMsiProductsPropagatesEnumerationFailure) {
  FakeLegacyMsiDelegate delegate;
  delegate.related_products = std::nullopt;
  EXPECT_FALSE(FindLegacyMsiProducts(delegate).has_value());
}

TEST(LegacyMsiUtilTest, UninstallTreatsRebootAndUnknownProductAsRemoved) {
  FakeLegacyMsiDelegate delegate;
  delegate.uninstall_results[kProductA] = {ERROR_SUCCESS_REBOOT_REQUIRED};
  delegate.uninstall_results[kProductB] = {ERROR_UNKNOWN_PRODUCT};

  EXPECT_TRUE(UninstallLegacyMsiProducts(delegate, {kProductA, kProductB}));
  EXPECT_EQ(delegate.uninstalled,
            (std::vector<std::wstring>{kProductA, kProductB}));
}

TEST(LegacyMsiUtilTest, UninstallAbortsEarlyWhenRebootInitiated) {
  FakeLegacyMsiDelegate delegate;
  delegate.uninstall_results[kProductA] = {ERROR_SUCCESS_REBOOT_INITIATED};

  EXPECT_FALSE(UninstallLegacyMsiProducts(delegate, {kProductA, kProductB}));
  EXPECT_EQ(delegate.uninstalled, std::vector<std::wstring>{kProductA});
}

TEST(LegacyMsiUtilTest,
     UninstallRetriesWhenInstallerAlreadyRunningAndSucceeds) {
  FakeLegacyMsiDelegate delegate;
  delegate.uninstall_results[kProductA] = {ERROR_INSTALL_ALREADY_RUNNING,
                                           ERROR_INSTALL_ALREADY_RUNNING,
                                           ERROR_SUCCESS};

  EXPECT_TRUE(
      UninstallLegacyMsiProducts(delegate, {kProductA}, base::TimeDelta()));
  EXPECT_EQ(delegate.uninstalled,
            (std::vector<std::wstring>{kProductA, kProductA, kProductA}));
}

TEST(LegacyMsiUtilTest, UninstallFailsAfterExhaustingBusyRetries) {
  FakeLegacyMsiDelegate delegate;
  delegate.uninstall_results[kProductA] = {ERROR_INSTALL_ALREADY_RUNNING};

  EXPECT_FALSE(UninstallLegacyMsiProducts(delegate, {kProductA, kProductB},
                                          base::TimeDelta()));
  EXPECT_EQ(delegate.uninstalled,
            (std::vector<std::wstring>{kProductA, kProductA, kProductA,
                                       kProductA, kProductA, kProductB}));
}

TEST(LegacyMsiUtilTest, UninstallReportsFailureButAttemptsAllProducts) {
  FakeLegacyMsiDelegate delegate;
  delegate.uninstall_results[kProductA] = {ERROR_INSTALL_FAILURE};

  EXPECT_FALSE(UninstallLegacyMsiProducts(delegate, {kProductA, kProductB}));
  EXPECT_EQ(delegate.uninstalled,
            (std::vector<std::wstring>{kProductA, kProductB}));
}

TEST(LegacyMsiUtilTest, UninstallWithNoProductsSucceeds) {
  FakeLegacyMsiDelegate delegate;
  EXPECT_TRUE(UninstallLegacyMsiProducts(delegate, {}));
  EXPECT_TRUE(delegate.uninstalled.empty());
}

TEST(LegacyMsiUtilTest, RealDelegateFindsNoProductsForUnusedUpgradeCode) {
  std::unique_ptr<LegacyMsiDelegate> delegate = CreateLegacyMsiDelegate();
  std::optional<std::vector<std::wstring>> products =
      delegate->FindRelatedProducts(L"{0b1d8f0e-6c43-4d8a-9a4f-3c6d2b1e7a55}");
  ASSERT_TRUE(products.has_value());
  EXPECT_TRUE(products->empty());
}

}  // namespace remoting::installer
