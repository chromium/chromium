// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/device_trust/test/device_trust_management_mixin.h"

#include <utility>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/connectors/device_trust/test/test_constants.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/functional/bind.h"
#include "chrome/browser/enterprise/test/test_constants.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"  // nogncheck
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"  // nogncheck
#else
#include "components/device_signals/core/browser/pref_names.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/test/scoped_policy_update.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace enterprise_connectors::test {

using ManagementContext = enterprise::test::ManagementContext;

namespace {

base::Value GetAllowedHostValue(const std::string& url) {
  base::ListValue list;
  list.Append(url);
  return base::Value(std::move(list));
}

base::Value GetEmptyListValue() {
  return base::Value(base::ListValue());
}

#if BUILDFLAG(IS_CHROMEOS)
std::vector<std::string> ParseUrlsValue(const base::Value& urls_value) {
  std::vector<std::string> url_strings;
  for (const base::Value& value : urls_value.GetList()) {
    url_strings.push_back(value.GetString());
  }
  return url_strings;
}
#endif  // BUILDFLAG(IS_CHROMEOS)

ManagementContext ToManagementContext(
    const DeviceTrustConnectorState& device_trust_state) {
  ManagementContext management_context;
  management_context.affiliated = device_trust_state.affiliated;
  management_context.is_cloud_user_managed =
      device_trust_state.cloud_user_management_level.is_managed;
  management_context.is_cloud_machine_managed =
      device_trust_state.cloud_machine_management_level.is_managed;
  return management_context;
}

}  // namespace

DeviceTrustManagementMixin::DeviceTrustManagementMixin(
    InProcessBrowserTestMixinHost* host,
    PlatformBrowserTest* test_base,
    DeviceTrustConnectorState device_trust_state)
    : InProcessBrowserTestMixin(host),
      test_base_(test_base),
      device_trust_state_(std::move(device_trust_state)),
      management_context_mixin_(
          enterprise::test::ManagementContextMixin::Create(
              host,
              test_base,
              ToManagementContext(device_trust_state_))) {}

DeviceTrustManagementMixin::~DeviceTrustManagementMixin() = default;

void DeviceTrustManagementMixin::ManageCloudUser() {
  CHECK(!device_trust_state_.cloud_user_management_level.is_managed);
  device_trust_state_.cloud_user_management_level.is_managed = true;
  management_context_mixin_->ManageCloudUser();
}

void DeviceTrustManagementMixin::EnableMachineInlinePolicy(
    const std::string& url) {
  SetMachineInlinePolicy(GetAllowedHostValue(url));
}

void DeviceTrustManagementMixin::DisableMachineInlinePolicy() {
  SetMachineInlinePolicy(GetEmptyListValue());
}

void DeviceTrustManagementMixin::EnableUserInlinePolicy(
    const std::string& url) {
  SetUserInlinePolicy(GetAllowedHostValue(url));
}

void DeviceTrustManagementMixin::DisableUserInlinePolicy() {
  SetUserInlinePolicy(GetEmptyListValue());
}

void DeviceTrustManagementMixin::DisableAllInlinePolicies() {
  if (device_trust_state_.cloud_user_management_level.is_managed) {
    DisableUserInlinePolicy();
  }

  if (device_trust_state_.cloud_machine_management_level.is_managed) {
    DisableMachineInlinePolicy();
  }
}

void DeviceTrustManagementMixin::SetConsentGiven(bool consent_given) {
  device_trust_state_.consent_given = consent_given;
  UpdateConsentPrefs();
}

void DeviceTrustManagementMixin::SetPermanentConsentGiven(
    bool permanent_consent_given) {
  device_trust_state_.permanent_consent_given = permanent_consent_given;
  UpdateConsentPrefs();
}

#if BUILDFLAG(IS_ANDROID)
void DeviceTrustManagementMixin::SetUpInProcessBrowserTestFixture() {
  // Replace the `IdentityManager` with a test one before the profile is
  // created, so that `SignInPrimaryAccount()` can sign in without real
  // accounts.
  create_services_subscription_ =
      BrowserContextDependencyManager::GetInstance()
          ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
              &DeviceTrustManagementMixin::OnWillCreateBrowserContextServices,
              base::Unretained(this)));
}

void DeviceTrustManagementMixin::OnWillCreateBrowserContextServices(
    content::BrowserContext* context) {
  IdentityTestEnvironmentProfileAdaptor::
      SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
}

void DeviceTrustManagementMixin::SignInPrimaryAccount() {
  IdentityTestEnvironmentProfileAdaptor adaptor(
      chrome_test_utils::GetProfile(test_base_));
  primary_account_gaia_id_ =
      adaptor.identity_test_env()
          ->MakePrimaryAccountAvailable(enterprise::test::kTestUserEmail,
                                        signin::ConsentLevel::kSignin)
          .GetGaiaId();
}
#endif  // BUILDFLAG(IS_ANDROID)

void DeviceTrustManagementMixin::SetUpOnMainThread() {
#if BUILDFLAG(IS_ANDROID)
  SignInPrimaryAccount();
#endif  // BUILDFLAG(IS_ANDROID)

  if (device_trust_state_.cloud_machine_management_level
          .is_inline_policy_enabled) {
    EnableMachineInlinePolicy();
  }

  if (device_trust_state_.cloud_user_management_level
          .is_inline_policy_enabled) {
    EnableUserInlinePolicy();
  }

  UpdateConsentPrefs();
}

void DeviceTrustManagementMixin::UpdateConsentPrefs() {
  PrefService* prefs = chrome_test_utils::GetProfile(test_base_)->GetPrefs();
#if BUILDFLAG(IS_ANDROID)
  SigninPrefs(*prefs).SetDeviceSignalsPermanentConsentReceived(
      primary_account_gaia_id_,
      device_trust_state_.consent_given ||
          device_trust_state_.permanent_consent_given);
#else
  prefs->SetBoolean(device_signals::prefs::kDeviceSignalsConsentReceived,
                    device_trust_state_.consent_given);
  prefs->SetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived,
      device_trust_state_.permanent_consent_given);
#endif  // BUILDFLAG(IS_ANDROID)
}

void DeviceTrustManagementMixin::SetMachineInlinePolicy(
    base::Value policy_value) {
  CHECK(device_trust_state_.cloud_machine_management_level.is_managed);

#if BUILDFLAG(IS_CHROMEOS)
  auto device_policy_update =
      management_context_mixin_->RequestDevicePolicyUpdate();
  auto* allowed_urls_proto =
      device_policy_update->policy_payload()
          ->mutable_device_login_screen_context_aware_access_signals_allowlist();
  allowed_urls_proto->mutable_policy_options()->set_mode(
      enterprise_management::PolicyOptions::MANDATORY);
  auto* policy_string_list = allowed_urls_proto->mutable_value();
  const auto urls = ParseUrlsValue(policy_value);

  if (urls.empty()) {
    policy_string_list->Clear();
  } else {
    for (const auto& url : urls) {
      policy_string_list->add_entries(url.c_str());
    }
  }
#else
  base::flat_map<std::string, std::optional<base::Value>> policy_values;
  policy_values.insert({policy::key::kBrowserContextAwareAccessSignalsAllowlist,
                        std::move(policy_value)});
  management_context_mixin_->SetCloudMachinePolicies(std::move(policy_values));
#endif
}

void DeviceTrustManagementMixin::SetUserInlinePolicy(base::Value policy_value) {
  CHECK(device_trust_state_.cloud_user_management_level.is_managed);

  base::flat_map<std::string, std::optional<base::Value>> policy_values;
  policy_values.insert({policy::key::kUserContextAwareAccessSignalsAllowlist,
                        std::move(policy_value)});
  management_context_mixin_->SetCloudUserPolicies(std::move(policy_values));
}

}  // namespace enterprise_connectors::test
