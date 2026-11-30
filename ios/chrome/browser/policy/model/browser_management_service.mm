// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/policy/model/browser_management_service.h"

#import "ios/chrome/browser/policy/model/management_status_providers_ios.h"

namespace policy {

namespace {

std::vector<std::unique_ptr<ManagementStatusProvider>>
GetManagementStatusProviders(ProfilePolicyConnector* policy_connector) {
  std::vector<std::unique_ptr<ManagementStatusProvider>> providers;
  providers.emplace_back(
      std::make_unique<BrowserCloudManagementStatusProvider>());
  providers.emplace_back(
      std::make_unique<LocalBrowserManagementStatusProvider>());
  providers.emplace_back(
      std::make_unique<LocalDomainBrowserManagementStatusProvider>());
  providers.emplace_back(
      std::make_unique<ProfileCloudManagementStatusProvider>(policy_connector));
  providers.emplace_back(
      std::make_unique<LocalTestPolicyUserManagementProvider>(
          policy_connector));
  providers.emplace_back(
      std::make_unique<LocalTestPolicyBrowserManagementProvider>(
          policy_connector));
  return providers;
}

}  // namespace

BrowserManagementService::BrowserManagementService(
    ProfilePolicyConnector* policy_connector)
    : ManagementService(GetManagementStatusProviders(policy_connector)) {}

BrowserManagementService::~BrowserManagementService() = default;

}  // namespace policy
