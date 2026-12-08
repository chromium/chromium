// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_enterprise_policy_checker_ios.h"

#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/values.h"
#import "components/policy/core/common/management/management_service.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/tribool.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "url/gurl.h"

namespace actor {

namespace {

// Policy integer value for `prefs::kGeminiActOnWebSettings`.
constexpr int kGeminiActOnWebSettingsEnabled = 0;

}  // namespace

ActorEnterprisePolicyCheckerIOS::ActorEnterprisePolicyCheckerIOS(
    PrefService* pref_service,
    policy::ManagementService* management_service,
    signin::IdentityManager* identity_manager)
    : pref_service_(pref_service),
      management_service_(management_service),
      identity_manager_(identity_manager),
      url_blocklist_manager_(pref_service_,
                             prefs::kGeminiActOnWebBlockedForURLs,
                             prefs::kGeminiActOnWebAllowedForURLs) {
  CHECK(pref_service_);
  CHECK(management_service_);
  CHECK(identity_manager_);

  pref_change_registrar_.Init(pref_service_);
  pref_change_registrar_.Add(
      prefs::kGeminiActOnWebSettings,
      base::BindRepeating(&ActorEnterprisePolicyCheckerIOS::OnPolicyUpdated,
                          weak_ptr_factory_.GetWeakPtr()));

  url_blocklist_subscription_ = url_blocklist_manager_.AddObserver(
      base::BindRepeating(&ActorEnterprisePolicyCheckerIOS::OnPolicyUpdated,
                          weak_ptr_factory_.GetWeakPtr()));
}

ActorEnterprisePolicyCheckerIOS::~ActorEnterprisePolicyCheckerIOS() = default;

#pragma mark - EnterprisePolicyChecker

bool ActorEnterprisePolicyCheckerIOS::CanActOnWeb() const {
  return IsActuationEnabledBySettings() ||
         !pref_service_->GetList(prefs::kGeminiActOnWebAllowedForURLs).empty();
}

EnterprisePolicyUrlBlockReason ActorEnterprisePolicyCheckerIOS::Evaluate(
    const GURL& url) const {
  const policy::URLBlocklist::URLBlocklistState state =
      url_blocklist_manager_.GetURLBlocklistState(url);
  if (state == policy::URLBlocklist::URL_IN_ALLOWLIST) {
    return EnterprisePolicyUrlBlockReason::kExplicitlyAllowed;
  }
  if (state == policy::URLBlocklist::URL_IN_BLOCKLIST) {
    return EnterprisePolicyUrlBlockReason::kExplicitlyBlocked;
  }

  // If the URL is neither explicitly allowed nor explicitly blocked, fall back
  // to the default `GeminiActOnWebSettings` policy.
  if (!IsActuationEnabledBySettings()) {
    return EnterprisePolicyUrlBlockReason::kExplicitlyBlocked;
  }

  return EnterprisePolicyUrlBlockReason::kNotBlocked;
}

base::CallbackListSubscription
ActorEnterprisePolicyCheckerIOS::AddCanActOnWebChangedCallback(
    CanActOnWebChangedCallback callback) {
  return can_act_on_web_callbacks_.Add(std::move(callback));
}

base::WeakPtr<EnterprisePolicyChecker>
ActorEnterprisePolicyCheckerIOS::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

#pragma mark - Private

void ActorEnterprisePolicyCheckerIOS::OnPolicyUpdated() {
  can_act_on_web_callbacks_.Notify(CanActOnWeb());
}

bool ActorEnterprisePolicyCheckerIOS::IsActuationEnabledBySettings() const {
  if (pref_service_->GetInteger(prefs::kGeminiActOnWebSettings) !=
      kGeminiActOnWebSettingsEnabled) {
    return false;
  }

  // Non-enterprise users (and enterprise users when enabled by default) do not
  // require an explicit admin policy.
  if (!IsEnterpriseManaged() || IsActorEnabledByDefaultForEnterprise()) {
    return true;
  }

  // `kGeminiActOnWebSettings` is registered as enabled, so for enterprise users
  // an unset policy must be told apart from one enabled by an admin.
  return pref_service_->IsManagedPreference(prefs::kGeminiActOnWebSettings);
}

bool ActorEnterprisePolicyCheckerIOS::IsEnterpriseManaged() const {
  if (management_service_->IsManaged()) {
    return true;
  }

  const AccountInfo account_info = identity_manager_->FindExtendedAccountInfo(
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin));

  return account_info.IsManaged() == signin::Tribool::kTrue;
}

}  // namespace actor
