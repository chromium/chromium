// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_policy_checker.h"

#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/values.h"
#import "components/policy/core/common/management/management_service.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/primary_account_change_event.h"
#import "components/signin/public/identity_manager/tribool.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_feature_availability.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "url/gurl.h"

namespace {

// Policy integer value for `prefs::kGeminiActOnWebSettings`.
constexpr int kGeminiActOnWebSettingsEnabled = 0;

}  // namespace

GeminiActuationPolicyChecker::GeminiActuationPolicyChecker(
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
  // Observe the allowlist pref directly rather than via
  // `url_blocklist_manager_` so empty/non-empty eligibility changes fire
  // synchronously without waiting for the blocklist's background rebuild.
  pref_change_registrar_.AddMultiple(
      {prefs::kGeminiActOnWebSettings, prefs::kGeminiActOnWebAllowedForURLs,
       prefs::kIOSBWGPageContentSetting, prefs::kGeminiEnabledByPolicy},
      base::BindRepeating(
          &GeminiActuationPolicyChecker::OnEligibilityInputChanged,
          weak_ptr_factory_.GetWeakPtr()));
  identity_manager_observation_.Observe(identity_manager_);
  last_notified_can_act_on_web_ = CanActOnWeb();
  last_notified_is_browser_managed_ = IsBrowserManaged();
}

GeminiActuationPolicyChecker::~GeminiActuationPolicyChecker() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

#pragma mark - Public

void GeminiActuationPolicyChecker::SetWorkspacePolicyState(
    WorkspacePolicyState state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (workspace_policy_state_ == state) {
    return;
  }

  workspace_policy_state_ = state;
  OnEligibilityInputChanged();
}

#pragma mark - actor::EnterprisePolicyChecker

bool GeminiActuationPolicyChecker::CanActOnWeb() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!MeetsActuationPrerequisites()) {
    return false;
  }

  const bool is_unmanaged_enterprise =
      IsEnterpriseAccount() && !IsBrowserManaged();
  if (is_unmanaged_enterprise) {
    // Policy delivery is not guaranteed without browser management, so ignore
    // policy prefs and the URL allowlist, matching desktop.
    return IsActorEnabledByDefaultForEnterprise();
  }

  return IsActuationEnabledBySettings() ||
         !pref_service_->GetList(prefs::kGeminiActOnWebAllowedForURLs).empty();
}

actor::EnterprisePolicyUrlBlockReason GeminiActuationPolicyChecker::Evaluate(
    const GURL& url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!MeetsActuationPrerequisites()) {
    return actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked;
  }

  const bool is_unmanaged_enterprise =
      IsEnterpriseAccount() && !IsBrowserManaged();
  if (is_unmanaged_enterprise) {
    if (!IsActorEnabledByDefaultForEnterprise()) {
      return actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked;
    }

    // Reuse `url_blocklist_manager_` for `URL_IN_BLOCKLIST`; if both lists
    // overlap on `url`, `URLBlocklistManager`'s allowlist-over-blocklist
    // precedence still applies.
    const policy::URLBlocklist::URLBlocklistState state =
        url_blocklist_manager_.GetURLBlocklistState(url);
    if (state == policy::URLBlocklist::URL_IN_BLOCKLIST) {
      return actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked;
    }

    return actor::EnterprisePolicyUrlBlockReason::kNotBlocked;
  }

  const policy::URLBlocklist::URLBlocklistState state =
      url_blocklist_manager_.GetURLBlocklistState(url);
  if (state == policy::URLBlocklist::URL_IN_ALLOWLIST) {
    return actor::EnterprisePolicyUrlBlockReason::kExplicitlyAllowed;
  }

  if (state == policy::URLBlocklist::URL_IN_BLOCKLIST) {
    return actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked;
  }

  if (!IsActuationEnabledBySettings()) {
    return actor::EnterprisePolicyUrlBlockReason::kExplicitlyBlocked;
  }

  return actor::EnterprisePolicyUrlBlockReason::kNotBlocked;
}

base::CallbackListSubscription
GeminiActuationPolicyChecker::AddCanActOnWebChangedCallback(
    CanActOnWebChangedCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  return can_act_on_web_callbacks_.Add(std::move(callback));
}

base::WeakPtr<actor::EnterprisePolicyChecker>
GeminiActuationPolicyChecker::GetWeakPtr() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  return weak_ptr_factory_.GetWeakPtr();
}

#pragma mark - signin::IdentityManager::Observer

void GeminiActuationPolicyChecker::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool signin_account_changed =
      event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) !=
      signin::PrimaryAccountChangeEvent::Type::kNone;
  if (!signin_account_changed) {
    return;
  }

  OnEligibilityInputChanged();
}

void GeminiActuationPolicyChecker::OnExtendedAccountInfoUpdated(
    const AccountInfo& info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool is_primary_account =
      info.GetAccountId() ==
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  if (!is_primary_account) {
    return;
  }

  OnEligibilityInputChanged();
}

void GeminiActuationPolicyChecker::OnExtendedAccountInfoRemoved(
    const AccountInfo& info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool is_primary_account =
      info.GetAccountId() ==
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  if (!is_primary_account) {
    return;
  }

  OnEligibilityInputChanged();
}

void GeminiActuationPolicyChecker::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  identity_manager_observation_.Reset();
  identity_manager_ = nullptr;
  OnEligibilityInputChanged();
}

#pragma mark - Private

void GeminiActuationPolicyChecker::OnEligibilityInputChanged() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool can_act = CanActOnWeb();
  const bool is_browser_managed = IsBrowserManaged();
  const bool unchanged =
      can_act == last_notified_can_act_on_web_ &&
      is_browser_managed == last_notified_is_browser_managed_;
  if (unchanged) {
    return;
  }

  last_notified_can_act_on_web_ = can_act;
  last_notified_is_browser_managed_ = is_browser_managed;
  can_act_on_web_callbacks_.Notify(can_act);
}

// Returns the primary signed-in account's extended info, or `std::nullopt`
// when signed out or after `IdentityManager` shutdown.
std::optional<AccountInfo>
GeminiActuationPolicyChecker::GetPrimaryExtendedAccountInfo() const {
  if (!identity_manager_) {
    return std::nullopt;
  }

  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (primary_account.IsEmpty()) {
    return std::nullopt;
  }

  return identity_manager_->FindExtendedAccountInfo(primary_account);
}

bool GeminiActuationPolicyChecker::MeetsActuationPrerequisites() const {
  return pref_service_->GetBoolean(prefs::kIOSBWGPageContentSetting) &&
         IsGeminiAllowedByPolicy() &&
         workspace_policy_state_ == WorkspacePolicyState::kAllowed &&
         HasAdultCapability();
}

bool GeminiActuationPolicyChecker::IsGeminiAllowedByPolicy() const {
  return gemini::GeminiAllowedByPolicy(pref_service_);
}

bool GeminiActuationPolicyChecker::HasAdultCapability() const {
  const std::optional<AccountInfo> account_info =
      GetPrimaryExtendedAccountInfo();
  if (!account_info.has_value()) {
    return false;
  }

  return gemini::HasModelExecutionCapability(*account_info);
}

bool GeminiActuationPolicyChecker::IsBrowserManaged() const {
  return management_service_->IsManaged();
}

bool GeminiActuationPolicyChecker::IsEnterpriseAccount() const {
  const std::optional<AccountInfo> account_info =
      GetPrimaryExtendedAccountInfo();
  if (!account_info.has_value()) {
    return false;
  }

  return account_info->IsManaged() == signin::Tribool::kTrue ||
         account_info->IsMemberOfFlexOrg();
}

bool GeminiActuationPolicyChecker::IsActuationEnabledBySettings() const {
  if (!IsBrowserManaged()) {
    return true;
  }

  if (IsActorForceDisabledForEnterprise()) {
    return false;
  }

  if (pref_service_->GetInteger(prefs::kGeminiActOnWebSettings) !=
      kGeminiActOnWebSettingsEnabled) {
    return false;
  }

  if (IsActorEnabledByDefaultForEnterprise()) {
    return true;
  }

  // `kGeminiActOnWebSettings` is registered as enabled, so for managed browsers
  // an unset policy must be told apart from one enabled by an admin.
  return pref_service_->IsManagedPreference(prefs::kGeminiActOnWebSettings);
}
