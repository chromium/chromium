// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"

#include <ostream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/to_string.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/browser_management_service.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_user_status_code.h"
#include "chrome/browser/glic/glic_user_status_fetcher.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/subscription_eligibility/subscription_eligibility_service_factory.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/core/task_id.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/policy/core/common/policy_service.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "google_apis/gaia/gaia_auth_util.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/metrics/variations_session.h"
#else
#include "components/variations/pref_names.h"
#endif

// Traits for base::ToString(). They need to be in the corresponding namespace
// of the enums.
namespace features {
std::ostream& operator<<(std::ostream& os,
                         GlicActorEnterprisePrefDefault value) {
  switch (value) {
    case GlicActorEnterprisePrefDefault::kEnabledByDefault:
      return os << "enabled_by_default";
    case GlicActorEnterprisePrefDefault::kDisabledByDefault:
      return os << "disabled_by_default";
    case GlicActorEnterprisePrefDefault::kForcedDisabled:
      return os << "forced_disabled";
  }
  return os << "unknown(" << static_cast<int>(value) << ")";
}
}  // namespace features

namespace glic {

namespace prefs {
std::ostream& operator<<(std::ostream& os,
                         GlicActuationOnWebPolicyState value) {
  switch (value) {
    case GlicActuationOnWebPolicyState::kEnabled:
      return os << "kEnabled";
    case GlicActuationOnWebPolicyState::kDisabled:
      return os << "kDisabled";
  }
  return os << "kUnknown(" << static_cast<int>(value) << ")";
}
}  // namespace prefs

std::ostream& operator<<(std::ostream& os,
                         GlicActorPolicyChecker::CanActOutcome value) {
  switch (value) {
    case GlicActorPolicyChecker::CanActOutcome::kYes:
      return os << "kYes";
    case GlicActorPolicyChecker::CanActOutcome::kNo:
      return os << "kNo";
    case GlicActorPolicyChecker::CanActOutcome::kByAllowlistOnly:
      return os << "kByAllowlistOnly";
  }
  return os << "kUnknown(" << static_cast<int>(value) << ")";
}

std::ostream& operator<<(std::ostream& os, CannotActReason value) {
  switch (value) {
    case CannotActReason::kNone:
      return os << "kNone";
    case CannotActReason::kAccountCapabilityIneligible:
      return os << "kAccountCapabilityIneligible";
    case CannotActReason::kAccountMissingChromeBenefits:
      return os << "kAccountMissingChromeBenefits";
    case CannotActReason::kDisabledByPolicy:
      return os << "kDisabledByPolicy";
    case CannotActReason::kEnterpriseWithoutManagement:
      return os << "kEnterpriseWithoutManagement";
    case CannotActReason::kProviderUnsupported:
      return os << "kProviderUnsupported";
  }
  return os << "kUnknown(" << static_cast<int>(value) << ")";
}

std::ostream& operator<<(
    std::ostream& os,
    std::variant<CannotActReason, std::string_view> value) {
  std::visit([&os](auto&& arg) { os << arg; }, value);
  return os;
}

namespace {

bool ActuationEnabledForManagedUser(Profile& profile,
                                    actor::AggregatedJournal& journal,
                                    bool emit_metric) {
  features::GlicActorEnterprisePrefDefault default_pref =
      features::kGlicActorEnterprisePrefDefault.Get();
  auto* pref_service = profile.GetPrefs();
  CHECK(pref_service);

  auto capability_pref =
      glic::prefs::GetActuationOnWebCapability(pref_service)
          .value_or(glic::prefs::GlicActuationOnWebPolicyState::kDisabled);

  bool is_enabled = false;
  if (default_pref ==
      features::GlicActorEnterprisePrefDefault::kForcedDisabled) {
    is_enabled = false;
  } else {
    is_enabled =
        capability_pref == glic::prefs::GlicActuationOnWebPolicyState::kEnabled;
  }

  // Log the behavior
  journal.Log(GURL(), actor::TaskId(), "ActuationEnabledForManagedUser",
              actor::JournalDetailsBuilder()
                  .Add("default_pref", base::ToString(default_pref))
                  .Add("capability_pref", base::ToString(capability_pref))
                  .Add("is_enabled", is_enabled)
                  .Build());

  // Emit the UMA histogram metric
  if (emit_metric) {
    base::UmaHistogramBoolean("Glic.Actor.ManagedUserActuationEnabled",
                              is_enabled);
  }

  return is_enabled;
}

bool HasUrlAllowlist(Profile& profile) {
  PrefService* pref_service = profile.GetPrefs();
  CHECK(pref_service);
  const std::string_view allowlist_pref_path =
      glic::prefs::kGlicActuationOnWebAllowedForURLs;
  if (!pref_service->HasPrefPath(allowlist_pref_path)) {
    return false;
  }
  const base::ListValue& allowlist = pref_service->GetList(allowlist_pref_path);
  return !allowlist.empty();
}

// TODO(crbug.com/471065012): This is a consumer check so it should be moved to
// the overall actuation account access check. Placed here for a quick fix.
bool AccountHasChromeBenefits(Profile& profile,
                              actor::AggregatedJournal& journal) {
  subscription_eligibility::SubscriptionEligibilityService*
      subscription_service = subscription_eligibility::
          SubscriptionEligibilityServiceFactory::GetForProfile(&profile);
  CHECK(subscription_service);

  const base::flat_set<std::string> subscription_benefits =
      subscription_service->GetSubscriptionBenefits();
  const std::string subscription_benefits_str = base::JoinString(
      base::span<const std::string>(subscription_benefits), ",");

  // When `kGlicSubscriptionBenefitsEligibility` is enabled, entitlement is
  // derived from the synced subscription benefits priority pref instead of the
  // AI subscription tier.
  if (base::FeatureList::IsEnabled(
          features::kGlicSubscriptionBenefitsEligibility)) {
    const bool has_eligible_benefit = features::HasAnyEligibleGlicBenefit(
        subscription_benefits, features::GetGlicActorEligibleBenefits());
    journal.Log(GURL(), actor::TaskId(), "AccountHasChromeBenefits",
                actor::JournalDetailsBuilder()
                    .Add("subscription_benefits", subscription_benefits_str)
                    .Add("eligible_benefits",
                         features::kGlicActorEligibleBenefits.Get())
                    .Build());
    return has_eligible_benefit;
  }

  const base::flat_set<int32_t>& eligible_tiers =
      GlicActorPolicyChecker::GetActorEligibleTiers();
  int32_t subscription_tier = subscription_service->GetAiSubscriptionTier();
  journal.Log(
      GURL(), actor::TaskId(), "AccountHasChromeBenefits",
      actor::JournalDetailsBuilder()
          .Add("subscription_tier", subscription_tier)
          .Add("eligible_tiers", features::kGlicActorEligibleTiers.Get())
          .Add("subscription_benefits", subscription_benefits_str)
          .Build());
  return eligible_tiers.contains(subscription_tier);
}

}  // namespace

GlicActorPolicyChecker::GlicActorPolicyChecker(Profile& profile)
    : actor::ActorEnterprisePolicyChecker(&profile),
      profile_(&profile),
      journal_(
          actor::ActorKeyedService::Get(profile_)->GetJournal().GetSafeRef()) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_);
  if (identity_manager) {
    identity_manager_observation_.Observe(identity_manager);
  }
  subscription_eligibility::SubscriptionEligibilityService*
      subscription_service = subscription_eligibility::
          SubscriptionEligibilityServiceFactory::GetForProfile(profile_);
  if (subscription_service) {
    subscription_eligibility_service_observation_.Observe(subscription_service);
  }

  std::tie(can_act_on_web_, cannot_act_on_web_reason_) =
      ComputeActOnWebCapability(/*disable_for_enterprise=*/false);

  std::tie(glic_api_can_act_on_web_, glic_api_cannot_act_on_web_reason_) =
      ComputeActOnWebCapability(/*disable_for_enterprise=*/true);

  pref_change_registrar_.Init(profile_->GetPrefs());
  // Listens to policy changes.
  pref_change_registrar_.Add(
      glic::prefs::kGlicActuationOnWeb,
      base::BindRepeating(&GlicActorPolicyChecker::OnPrefOrAccountChanged,
                          weak_ptr_factory_.GetWeakPtr()));
  url_blocklist_subscription_ = AddUrlListsUpdateObserver(
      base::BindRepeating(&GlicActorPolicyChecker::OnPrefOrAccountChanged,
                          weak_ptr_factory_.GetWeakPtr()));
  // Listens to user status changes.
  pref_change_registrar_.Add(
      glic::prefs::kGlicUserStatus,
      base::BindRepeating(&GlicActorPolicyChecker::OnPrefOrAccountChanged,
                          weak_ptr_factory_.GetWeakPtr()));

#if BUILDFLAG(IS_ANDROID)
  variations_session_started_subscription_ =
      chrome::android::RegisterVariationsSessionStartedCallback(
          base::BindRepeating(&GlicActorPolicyChecker::OnPrefOrAccountChanged,
                              weak_ptr_factory_.GetWeakPtr()));
#else
  if (PrefService* local_state =
          g_browser_process ? g_browser_process->local_state() : nullptr) {
    if (local_state->FindPreference(
            variations::prefs::kVariationsRestrictParameter)) {
      local_state_pref_registrar_.Init(local_state);
      local_state_pref_registrar_.Add(
          variations::prefs::kVariationsRestrictParameter,
          base::BindRepeating(&GlicActorPolicyChecker::OnPrefOrAccountChanged,
                              weak_ptr_factory_.GetWeakPtr()));
    }
  }
#endif
  if (policy::ProfilePolicyConnector* policy_connector =
          profile_->GetProfilePolicyConnector()) {
    if (policy::PolicyService* policy_service =
            policy_connector->policy_service()) {
      if (!policy_service->IsInitializationComplete(
              policy::POLICY_DOMAIN_CHROME)) {
        observed_policy_service_ = policy_service;
        observed_policy_service_->AddObserver(policy::POLICY_DOMAIN_CHROME,
                                              this);
      }
    }
  }
}

GlicActorPolicyChecker::~GlicActorPolicyChecker() {
  if (observed_policy_service_) {
    observed_policy_service_->RemoveObserver(policy::POLICY_DOMAIN_CHROME,
                                             this);
    observed_policy_service_ = nullptr;
  }
}

// static
const base::flat_set<int32_t>& GlicActorPolicyChecker::GetActorEligibleTiers() {
  static const base::NoDestructor<base::flat_set<int32_t>> eligible_tiers([] {
    std::string tier_list = features::kGlicActorEligibleTiers.Get();
    std::vector<std::string_view> tier_pieces = base::SplitStringPiece(
        tier_list, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
    base::flat_set<int32_t> tiers;
    tiers.reserve(tier_pieces.size());
    for (const auto& piece : tier_pieces) {
      int32_t tier_id = 0;
      if (base::StringToInt(piece, &tier_id)) {
        tiers.insert(tier_id);
      }
    }
    return tiers;
  }());
  return *eligible_tiers;
}

base::CallbackListSubscription
GlicActorPolicyChecker::AddActOnWebCapabilityChangedCallback(
    CanActOnWebChangedCallback callback) {
  return changed_callback_list_.Add(callback);
}

void GlicActorPolicyChecker::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  switch (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin)) {
    case signin::PrimaryAccountChangeEvent::Type::kSet:
    case signin::PrimaryAccountChangeEvent::Type::kCleared: {
      OnPrefOrAccountChanged();
      break;
    }
    case signin::PrimaryAccountChangeEvent::Type::kNone:
      break;
  }
}

void GlicActorPolicyChecker::OnExtendedAccountInfoUpdated(
    const AccountInfo& info) {
  auto* identity_manager = IdentityManagerFactory::GetForProfile(profile_);
  if (identity_manager &&
      info.GetAccountId() == identity_manager->GetPrimaryAccountId(
                                 signin::ConsentLevel::kSignin)) {
    OnPrefOrAccountChanged();
  }
}

void GlicActorPolicyChecker::OnExtendedAccountInfoRemoved(
    const AccountInfo& info) {
  auto* identity_manager = IdentityManagerFactory::GetForProfile(profile_);
  if (identity_manager &&
      info.GetAccountId() == identity_manager->GetPrimaryAccountId(
                                 signin::ConsentLevel::kSignin)) {
    OnPrefOrAccountChanged();
  }
}

void GlicActorPolicyChecker::OnAiSubscriptionTierUpdated(
    int32_t new_subscription_tier) {
  OnPrefOrAccountChanged();
}

void GlicActorPolicyChecker::OnSubscriptionBenefitsUpdated(
    const base::flat_set<std::string>& subscription_benefits) {
  OnPrefOrAccountChanged();
}

void GlicActorPolicyChecker::OnPolicyServiceInitialized(
    policy::PolicyDomain domain) {
  if (domain == policy::POLICY_DOMAIN_CHROME) {
    if (observed_policy_service_) {
      observed_policy_service_->RemoveObserver(policy::POLICY_DOMAIN_CHROME,
                                               this);
      observed_policy_service_ = nullptr;
    }
    OnPrefOrAccountChanged();
  }
}

// static
bool GlicActorPolicyChecker::IsEnterpriseAccountForActor(
    Profile& profile,
    actor::AggregatedJournal& journal) {
  // Note: Delegated to GlicEnabling to evaluate both Workspace data protection
  // (`IsAccountDataProtected()`) and identity domain management
  // (`IsAccountManaged()`), which are backed by two different Google API
  // endpoints.
  //
  // GlicEnabling internally enforces the GlicCachedUserStatusScope LINT
  // invariants when checking user status. Both signals are extracted and
  // logged to the Actuation journal for completeness.
  bool is_enterprise_account_data_protected =
      GlicEnabling::IsAccountDataProtected(&profile);
  signin::Tribool is_managed = GlicEnabling::IsAccountManaged(&profile);

  journal.Log(GURL(), actor::TaskId(), "IsEnterpriseAccount",
              actor::JournalDetailsBuilder()
                  .Add("is_enterprise_account_data_protected",
                       base::ToString(is_enterprise_account_data_protected))
                  .Add("is_managed", signin::TriboolToString(is_managed))
                  .Build());

  return GlicEnabling::IsEnterpriseAccount(&profile);
}

// static
bool GlicActorPolicyChecker::IsBrowserManagedForActor(Profile& profile) {
  return GlicEnabling::IsBrowserManaged(&profile);
}

bool GlicActorPolicyChecker::CanActOnWeb() const {
  if (!GetGlicProviderSpec(profile_).IsActuationSupported()) {
    return false;
  }
  return can_act_on_web_ != CanActOutcome::kNo;
}

CannotActReason GlicActorPolicyChecker::CannotActOnWebReason() const {
  if (!GetGlicProviderSpec(profile_).IsActuationSupported()) {
    return CannotActReason::kProviderUnsupported;
  }
  return cannot_act_on_web_reason_;
}

bool GlicActorPolicyChecker::GlicApiCanActOnWeb() const {
  if (!GetGlicProviderSpec(profile_).IsActuationSupported()) {
    return false;
  }
  return glic_api_can_act_on_web_ != CanActOutcome::kNo;
}

CannotActReason GlicActorPolicyChecker::GlicApiCannotActOnWebReason() const {
  if (!GetGlicProviderSpec(profile_).IsActuationSupported()) {
    return CannotActReason::kProviderUnsupported;
  }
  return glic_api_cannot_act_on_web_reason_;
}

void GlicActorPolicyChecker::OnPrefOrAccountChanged() {
  const CanActOutcome old_value = can_act_on_web_;
  const CannotActReason old_reason = cannot_act_on_web_reason_;
  std::tie(can_act_on_web_, cannot_act_on_web_reason_) =
      ComputeActOnWebCapability(/*disable_for_enterprise=*/false);
  std::tie(glic_api_can_act_on_web_, glic_api_cannot_act_on_web_reason_) =
      ComputeActOnWebCapability(/*disable_for_enterprise=*/true);
  if ((old_value != can_act_on_web_ ||
       old_reason != cannot_act_on_web_reason_) &&
      !changed_callback_list_.empty()) {
    changed_callback_list_.Notify(CanActOnWeb());
  }
}

std::pair<GlicActorPolicyChecker::CanActOutcome, CannotActReason>
GlicActorPolicyChecker::ComputeActOnWebCapability(bool disable_for_enterprise) {
  auto log_and_return =
      [&](CanActOutcome outcome,
          std::variant<CannotActReason, std::string_view> reason) {
        CHECK(outcome == CanActOutcome::kYes ||
              std::holds_alternative<CannotActReason>(reason));
        journal_->Log(GURL(), actor::TaskId(),
                      "GlicActorPolicyChecker::ComputeActOnWebCapability",
                      actor::JournalDetailsBuilder()
                          .Add("outcome", base::ToString(outcome))
                          .Add("reasons", base::ToString(reason))
                          .Build());
        return std::pair{outcome,
                         std::holds_alternative<CannotActReason>(reason)
                             ? std::get<CannotActReason>(reason)
                             : CannotActReason::kNone};
      };

  if (base::FeatureList::IsEnabled(
          features::kGlicActorPolicyControlExemption)) {
    return log_and_return(
        CanActOutcome::kYes,
        "exempted via cmdline `glic_actor_policy_control_exemption`");
  }

  // Actuation is currently restricted to users who can use adult features.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_);
  CHECK(identity_manager);
  bool can_use_adult_features = GlicEnabling::CanUseAdultFeatures(
      identity_manager
          ->FindExtendedAccountInfoByAccountId(
              identity_manager
                  ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
                  .account_id)
          .GetAccountCapabilities());
  if (!can_use_adult_features) {
    return log_and_return(CanActOutcome::kNo,
                          CannotActReason::kAccountCapabilityIneligible);
  }

  bool is_likely_dogfood_client = GlicEnabling::IsLikelyDogfoodClient();
  bool is_google_internal_account =
      gaia::IsGoogleInternalAccountEmail(profile_->GetProfileUserName());
  if (is_likely_dogfood_client && is_google_internal_account) {
    return log_and_return(CanActOutcome::kYes,
                          "is likely dogfood client with google account");
  }

  // Consumer checks.

  if (IsEnterpriseAccountForActor(*profile_, *journal_)) {
    if (disable_for_enterprise) {
      // If disable_for_enterprise=true,
      // Enterprise (workspace) account is disabled for now since tier
      // information is not available in Chrome
      // TODO(b/525028864): Retrieve enterprise account tier information for
      // more accurate check.
      return log_and_return(CanActOutcome::kNo,
                            CannotActReason::kEnterpriseWithoutManagement);
    }

    if (!IsBrowserManagedForActor(*profile_)) {
      // Edge (error) case: an enterprise account without management. This means
      // that policy delivery is not trustworthy (because the policy delivery
      // over a domain requires management). Fallback to the default policy pref
      // value. This should be extremely rare.
      bool default_pref_enabled =
          features::kGlicActorEnterprisePrefDefault.Get() ==
          features::GlicActorEnterprisePrefDefault::kEnabledByDefault;
      if (default_pref_enabled) {
        return log_and_return(
            CanActOutcome::kYes,
            "Enterprise account without management: default pref enabled");
      } else {
        return log_and_return(CanActOutcome::kNo,
                              CannotActReason::kEnterpriseWithoutManagement);
      }
    }
  }

  if (IsBrowserManagedForActor(*profile_)) {
    bool policy_enabled = ActuationEnabledForManagedUser(
        *profile_, *journal_, /*emit_metrics=*/!disable_for_enterprise);
    bool has_allowlist = HasUrlAllowlist(*profile_);

    if (!policy_enabled) {
      if (has_allowlist) {
        // If actuation in general is blocked by policy, but there is a
        // non-empty allow list, then we need `CanActOnWeb()` to be true so we
        // can attempt actuation up until the point where we evaluate a URL for
        // its inclusion in the allow list. If it's not explicitly allowed by
        // the list, then we perform the blocking there.
        return log_and_return(CanActOutcome::kByAllowlistOnly,
                              CannotActReason::kDisabledByPolicy);
      }
      return log_and_return(CanActOutcome::kNo,
                            CannotActReason::kDisabledByPolicy);
    }

    // policy_enabled is true here.
    if (!disable_for_enterprise &&
        base::FeatureList::IsEnabled(
            features::
                kGlicActorWorkspaceExemptFromTierCheckRegressionFixKillswitch) &&
        IsEnterpriseAccountForActor(*profile_, *journal_)) {
      return log_and_return(
          CanActOutcome::kYes,
          "Managed: actuation enabled via policy for enterprise account");
    }

    // If they have Chrome benefits, they can act everywhere.
    if (AccountHasChromeBenefits(*profile_, *journal_)) {
      return log_and_return(
          CanActOutcome::kYes,
          "Managed: actuation enabled via policy and account has benefits");
    }

    // policy_enabled is true, but they don't have Chrome benefits.
    if (has_allowlist) {
      // Allowed on allowlisted URLs even without benefits.
      return log_and_return(CanActOutcome::kByAllowlistOnly,
                            CannotActReason::kDisabledByPolicy);
    }

    // policy_enabled is true, no benefits, no allowlist -> blocked.
    return log_and_return(CanActOutcome::kNo,
                          CannotActReason::kAccountMissingChromeBenefits);
  }

  // At this point, the account is neither enterprise nor override by policy.
  // Check Chrome benefits.
  if (AccountHasChromeBenefits(*profile_, *journal_)) {
    return log_and_return(CanActOutcome::kYes,
                          "Not managed: account has chrome benefits");
  }

  return log_and_return(CanActOutcome::kNo,
                        CannotActReason::kAccountMissingChromeBenefits);
}

GlicActorPolicyChecker::UrlBlockReason GlicActorPolicyChecker::Evaluate(
    const GURL& url) const {
  const UrlBlockReason reason = ActorEnterprisePolicyChecker::Evaluate(url);
  if (reason != UrlBlockReason::kNotBlocked) {
    return reason;
  }

  // If the general policy is set to disable acting, then if the url is not in
  // the allow list, we block.
  if (can_act_on_web_ == CanActOutcome::kByAllowlistOnly) {
    return UrlBlockReason::kExplicitlyBlocked;
  }

  return UrlBlockReason::kNotBlocked;
}

base::CallbackListSubscription
GlicActorPolicyChecker::AddUrlListsUpdateObserverForTesting(
    base::RepeatingClosure callback) {
  return AddUrlListsUpdateObserver(std::move(callback));
}

}  // namespace glic
