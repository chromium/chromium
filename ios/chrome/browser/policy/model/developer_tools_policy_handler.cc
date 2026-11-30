// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/policy/model/developer_tools_policy_handler.h"

#include <utility>

#include "base/values.h"
#include "components/policy/core/browser/developer_tools_availability.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_value_map.h"
#include "ios/chrome/browser/shared/model/prefs/pref_names.h"

DeveloperToolsPolicyHandler::DeveloperToolsPolicyHandler()
    : policy::IntRangePolicyHandlerBase(
          policy::key::kDeveloperToolsAvailability,
          0,
          static_cast<int>(policy::DeveloperToolsAvailability::kMaxValue),
          /*clamp=*/false) {}

DeveloperToolsPolicyHandler::~DeveloperToolsPolicyHandler() = default;

void DeveloperToolsPolicyHandler::ApplyPolicySettings(
    const policy::PolicyMap& policies,
    PrefValueMap* prefs) {
  const base::Value* value =
      policies.GetValue(policy_name(), base::Value::Type::INTEGER);
  int int_value = 0;
  if (!value || !EnsureInRange(value, &int_value, nullptr)) {
    return;
  }

  if (int_value ==
      std::to_underlying(policy::DeveloperToolsAvailability::kDisallowed)) {
    prefs->SetBoolean(prefs::kWebInspectorEnabled, false);
  }
}
