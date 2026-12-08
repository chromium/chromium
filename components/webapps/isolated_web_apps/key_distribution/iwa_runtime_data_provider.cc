// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webapps/isolated_web_apps/key_distribution/iwa_runtime_data_provider.h"

#include "base/auto_reset.h"
#include "base/base64.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/containers/to_value_list.h"

namespace web_app {

namespace {

IwaRuntimeDataProvider* g_default_instance = nullptr;
IwaRuntimeDataProvider* g_test_instance = nullptr;

}  // namespace

IwaRuntimeDataProvider::KeyRotationInfo::KeyRotationInfo(
    PublicKeyData public_key,
    std::optional<PublicKeyData> previous_key)
    : public_key(std::move(public_key)),
      previous_key(std::move(previous_key)) {}

IwaRuntimeDataProvider::KeyRotationInfo::~KeyRotationInfo() = default;

IwaRuntimeDataProvider::KeyRotationInfo::KeyRotationInfo(
    const KeyRotationInfo&) = default;

base::Value IwaRuntimeDataProvider::KeyRotationInfo::AsDebugValue() const {
  auto dict =
      base::DictValue().Set("public_key", base::Base64Encode(public_key));
  if (previous_key) {
    dict.Set("previous_key", base::Base64Encode(*previous_key));
  }
  return base::Value(std::move(dict));
}

base::Value IwaRuntimeDataProvider::SpecialAppPermissionsInfo::AsDebugValue()
    const {
  return base::Value(base::DictValue()
                         .Set("skip_capture_started_notification",
                              skip_capture_started_notification)
                         .Set("allow_set_shape", allow_set_shape));
}

IwaRuntimeDataProvider::UserInstallAllowlistItemData::
    UserInstallAllowlistItemData(const std::string& enterprise_name,
                                 std::vector<IwaEntitlementsSet> entitlements)
    : enterprise_name(enterprise_name), entitlements(std::move(entitlements)) {}

IwaRuntimeDataProvider::UserInstallAllowlistItemData::
    ~UserInstallAllowlistItemData() = default;

IwaRuntimeDataProvider::UserInstallAllowlistItemData::
    UserInstallAllowlistItemData(const UserInstallAllowlistItemData&) = default;

base::Value IwaRuntimeDataProvider::UserInstallAllowlistItemData::AsDebugValue()
    const {
  return base::Value(
      base::DictValue()
          .Set("enterprise_name", enterprise_name)
          .Set("entitlements",
               base::ToValueList(entitlements,
                                 &IwaEntitlementsSet::AsDebugValue)));
}

// static
IwaRuntimeDataProvider& IwaRuntimeDataProvider::GetInstance() {
  if (g_test_instance) {
    CHECK_IS_TEST();
    return *g_test_instance;
  }
  CHECK(g_default_instance)
      << "IwaRuntimeDataProvider must be initialized by the time "
         "of the call to GetInstance().";
  return *g_default_instance;
}

// static
void IwaRuntimeDataProvider::SetDefaultInstance(
    IwaRuntimeDataProvider* instance) {
  CHECK(instance);
  CHECK(!g_default_instance);
  g_default_instance = instance;
}

// static
void IwaRuntimeDataProvider::ClearDefaultInstance(
    IwaRuntimeDataProvider* instance) {
  CHECK(instance);
  CHECK_EQ(g_default_instance, instance);
  g_default_instance = nullptr;
}

// static
base::AutoReset<IwaRuntimeDataProvider*>
IwaRuntimeDataProvider::SetInstanceForTesting(
    IwaRuntimeDataProvider* instance) {
  CHECK_IS_TEST();
  CHECK(instance);
  return base::AutoReset<IwaRuntimeDataProvider*>(&g_test_instance, instance);
}

}  // namespace web_app
