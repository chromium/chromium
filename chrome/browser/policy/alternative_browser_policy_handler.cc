// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/policy/alternative_browser_policy_handler.h"

#include <cstddef>
#include <string_view>

#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "base/numerics/safe_conversions.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/policy/core/browser/policy_error_map.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/schema.h"
#include "components/strings/grit/components_strings.h"

#if BUILDFLAG(IS_WIN)
#include "base/strings/string_util.h"
#endif

namespace policy {

BASE_FEATURE(kRestrictLbsCloudPolicies, base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

bool ShouldRestrictCloudPolicy(const PolicyMap& policies,
                               const PolicyMap::Entry* entry) {
  return entry && entry->scope == POLICY_SCOPE_USER &&
         entry->source == POLICY_SOURCE_CLOUD && !policies.IsUserAffiliated() &&
         (!base::FeatureList::GetInstance() ||
          base::FeatureList::IsEnabled(kRestrictLbsCloudPolicies));
}

bool IsAllowedCloudBrowserPath(std::string_view path) {
  // Preset tokens are matched case-sensitively by `FindBrowserMapping()` on all
  // platforms and must be scoped to the current OS so unsupported tokens do not
  // fall through to `ExpandEnvironmentVariables()` on POSIX.
  static constexpr auto kAllowedPresets =
      base::MakeFixedFlatSet<std::string_view>({
          "",
          "${chrome}",
          "${firefox}",
          "${opera}",
#if BUILDFLAG(IS_WIN)
          "${ie}",
          "${edge}",
          "${safari}",
#elif BUILDFLAG(IS_MAC)
          "${edge}",
          "${safari}",
#endif
      });
  if (kAllowedPresets.contains(path)) {
    return true;
  }

#if BUILDFLAG(IS_WIN)
  static constexpr auto kAllowedWinPaths =
      base::MakeFixedFlatSet<std::string_view>({
          "c:\\program files\\internet explorer\\iexplore.exe",
          "c:\\program files (x86)\\internet explorer\\iexplore.exe",
          "c:\\program files (x86)\\microsoft\\edge\\application\\msedge.exe",
      });
  return kAllowedWinPaths.contains(base::ToLowerASCII(path));
#else
  return false;
#endif
}

}  // namespace

AlternativeBrowserPathPolicyHandler::AlternativeBrowserPathPolicyHandler(
    const char* policy_name,
    const char* pref_path)
    : SimplePolicyHandler(policy_name, pref_path, base::Value::Type::STRING) {}

AlternativeBrowserPathPolicyHandler::~AlternativeBrowserPathPolicyHandler() =
    default;

bool AlternativeBrowserPathPolicyHandler::CheckPolicySettings(
    const PolicyMap& policies,
    PolicyErrorMap* errors) {
  const base::Value* value = nullptr;
  if (!CheckAndGetValue(policies, errors, &value)) {
    return false;
  }
  if (!value ||
      !ShouldRestrictCloudPolicy(policies, policies.Get(policy_name()))) {
    return true;
  }

  if (!IsAllowedCloudBrowserPath(value->GetString())) {
    if (errors) {
      errors->AddError(policy_name(), IDS_POLICY_VALUE_FORMAT_ERROR);
    }
    return false;
  }
  return true;
}

AlternativeBrowserParametersPolicyHandler::
    AlternativeBrowserParametersPolicyHandler(const char* policy_name,
                                              const char* pref_path)
    : SimplePolicyHandler(policy_name, pref_path, base::Value::Type::LIST) {}

AlternativeBrowserParametersPolicyHandler::
    ~AlternativeBrowserParametersPolicyHandler() = default;

bool AlternativeBrowserParametersPolicyHandler::CheckPolicySettings(
    const PolicyMap& policies,
    PolicyErrorMap* errors) {
  const base::Value* value = nullptr;
  if (!CheckAndGetValue(policies, errors, &value)) {
    return false;
  }
  if (!value ||
      !ShouldRestrictCloudPolicy(policies, policies.Get(policy_name()))) {
    return true;
  }

  static constexpr auto kAllowedCloudParameters =
      base::MakeFixedFlatSet<std::string_view>({
          "${url}",
          "--no-first-run",
          "--no-default-browser-check",
          "-new-window",
          "--new-window",
          "-new-tab",
          "--new-tab",
          "-foreground",
          "--incognito",
          "--inprivate",
          "-private",
          "-private-window",
          "--private-window",
          "-nomerge",
          "-noframemerging",
          "-extoff",
          "-no-remote",
          "--no-remote",
          "--start-maximized",
          "--force-dark-mode",
      });

  bool valid = true;
  const base::ListValue& list = value->GetList();
  for (size_t i = 0; i < list.size(); ++i) {
    const base::Value& entry = list[i];
    if (!entry.is_string()) {
      if (errors) {
        errors->AddError(policy_name(), IDS_POLICY_TYPE_ERROR,
                         base::Value::GetTypeName(base::Value::Type::STRING),
                         PolicyErrorPath{base::saturated_cast<int>(i)});
      }
      valid = false;
      continue;
    }
    if (!kAllowedCloudParameters.contains(entry.GetString())) {
      if (errors) {
        errors->AddError(policy_name(), IDS_POLICY_VALUE_FORMAT_ERROR,
                         PolicyErrorPath{base::saturated_cast<int>(i)});
      }
      valid = false;
    }
  }
  return valid;
}

}  // namespace policy
