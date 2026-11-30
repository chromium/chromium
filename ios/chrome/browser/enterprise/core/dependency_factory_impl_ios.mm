// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/core/dependency_factory_impl_ios.h"

namespace enterprise_core {

DependencyFactoryImplIOS::DependencyFactoryImplIOS(
    policy::CloudPolicyManager* user_cloud_policy_manager)
    : user_cloud_policy_manager_(user_cloud_policy_manager) {}

DependencyFactoryImplIOS::~DependencyFactoryImplIOS() = default;

policy::CloudPolicyManager*
DependencyFactoryImplIOS::GetUserCloudPolicyManager() const {
  return user_cloud_policy_manager_.get();
}

}  // namespace enterprise_core
