// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_provider_latch_factory.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/no_destructor.h"
#include "base/types/optional_util.h"
#include "base/types/pass_key.h"
#include "chrome/browser/glic/gemini_enterprise/geic_enabling.h"
#include "chrome/browser/glic/gemini_enterprise/geic_fre.h"
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/browser/glic/gemini_enterprise/geic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_latch.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/glic_provider_switch_notice.h"
#include "chrome/browser/metrics/variations/google_groups_manager_factory.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_service.h"
#include "components/prefs/pref_service.h"

namespace glic {

namespace {

// With `kGeicResetAssistantSelectionOnPolicyRemoval`, resets the assistant
// selection when the machine-level `GeminiEnterpriseUrl` policy is unset and
// the profile cannot otherwise switch between Gemini providers. Checks once,
// after the first policy load, so a policy that hasn't loaded yet doesn't look
// removed.
class AssistantSelectionResetter : public KeyedService,
                                   public policy::PolicyService::Observer {
 public:
  explicit AssistantSelectionResetter(Profile* profile)
      : profile_(CHECK_DEREF(profile)) {
    const PrefService* prefs = profile_->GetPrefs();
    if (!geic::IsGeicEnabledByFeature() ||
        !base::FeatureList::IsEnabled(
            features::kGeicResetAssistantSelectionOnPolicyRemoval) ||
        !prefs || !prefs->HasPrefPath(prefs::kGlicAssistantSelection)) {
      return;
    }
    policy::ProfilePolicyConnector* connector =
        profile_->GetProfilePolicyConnector();
    policy::PolicyService* policy_service =
        connector ? connector->policy_service() : nullptr;
    if (!policy_service) {
      return;
    }
    if (policy_service->IsFirstPolicyLoadComplete(
            policy::POLICY_DOMAIN_CHROME)) {
      MaybeResetAssistantSelection();
      return;
    }
    policy_service_ = policy_service;
    policy_service_->AddObserver(policy::POLICY_DOMAIN_CHROME, this);
  }

  ~AssistantSelectionResetter() override { StopObserving(); }

  // KeyedService:
  void Shutdown() override { StopObserving(); }

  // policy::PolicyService::Observer:
  void OnFirstPoliciesLoaded(policy::PolicyDomain domain) override {
    CHECK_EQ(domain, policy::POLICY_DOMAIN_CHROME);
    StopObserving();
    MaybeResetAssistantSelection();
  }

 private:
  void StopObserving() {
    if (policy_service_) {
      policy_service_->RemoveObserver(policy::POLICY_DOMAIN_CHROME, this);
      policy_service_ = nullptr;
    }
  }

  void MaybeResetAssistantSelection() {
    if (geic::IsGeminiEnterpriseUrlSetByMachinePolicy(&*profile_) ||
        geic::CanSwitchBetweenGeminiProviders(&*profile_)) {
      return;
    }
    profile_->GetPrefs()->ClearPref(prefs::kGlicAssistantSelection);
    // A returning policy starts fresh, so don't migrate the reset `kAuto` to
    // `kEnterprise` later (see `MaybeMigrateAutoAssistantSelection()`). The
    // migration may not have marked itself done if the policy hadn't loaded
    // when it ran.
    // TODO(b/593092350): Remove with `MaybeMigrateAutoAssistantSelection()`.
    if (base::FeatureList::IsEnabled(features::kGeicSidePanelAssistantChoice) &&
        base::FeatureList::IsEnabled(features::kGeicProviderChangePrompt)) {
      profile_->GetPrefs()->SetBoolean(
          prefs::kGlicAssistantSelectionAutoMigrated, true);
    }
  }

  const raw_ref<Profile> profile_;
  raw_ptr<policy::PolicyService> policy_service_ = nullptr;
};

bool IsFirstPolicyLoadComplete(Profile& profile) {
  policy::ProfilePolicyConnector* connector =
      profile.GetProfilePolicyConnector();
  policy::PolicyService* policy_service =
      connector ? connector->policy_service() : nullptr;
  return policy_service && policy_service->IsFirstPolicyLoadComplete(
                               policy::POLICY_DOMAIN_CHROME);
}

// With `features::kGeicSidePanelAssistantChoice` and
// `features::kGeicProviderChangePrompt` (needed for the relaunch prompt after
// the user chooses), the side panel asks profiles that can switch providers in
// Settings and haven't chosen one (`kAuto`) which provider to use.
//
// Users who already completed the Gemini Enterprise FRE have effectively
// chosen it, so migrate their `kAuto` selection to `kEnterprise` and don't ask
// them. This is checked once per profile, on the first startup with the flags
// on.
//
// TODO(b/593092350): Remove 3 milestones after
// `features::kGeicSidePanelAssistantChoice` is enabled by default.
void MaybeMigrateAutoAssistantSelection(
    base::PassKey<GlicProviderLatchFactory> pass_key,
    Profile& profile,
    const geic::GeicGuestUrl* resolved_guest_url) {
  PrefService& prefs = *profile.GetPrefs();
  if (!geic::IsGeicEnabledByFeature() ||
      !base::FeatureList::IsEnabled(features::kGeicSidePanelAssistantChoice) ||
      !base::FeatureList::IsEnabled(features::kGeicProviderChangePrompt) ||
      prefs.GetBoolean(prefs::kGlicAssistantSelectionAutoMigrated)) {
    return;
  }
  const bool can_switch =
      resolved_guest_url && geic::CanSwitchBetweenGeminiProviders(&profile);
  // A policy that hasn't loaded yet makes the profile look ineligible, so check
  // again on a later startup.
  if (!can_switch && !IsFirstPolicyLoadComplete(profile)) {
    return;
  }
  // Marked done for every profile, but only profiles that can switch providers
  // when the flags take effect have their assistant selection changed below.
  // Profiles that get the machine policy later go through the choice prompt
  // instead.
  prefs.SetBoolean(prefs::kGlicAssistantSelectionAutoMigrated, true);
  if (!can_switch || prefs.GetInteger(prefs::kGlicAssistantSelection) !=
                         std::to_underlying(prefs::AssistantSelection::kAuto)) {
    return;
  }
  // Only the FRE of the Gemini Enterprise instance this profile would latch to
  // counts, since consent doesn't carry across instances.
  const std::string guest_url_key = resolved_guest_url->GetGuestUrlKey();
  // As in the provider switch notice, FRE-bypass users
  // (`--geic-always-skip-fre`) count as onboarded.
  const std::optional<geic::prefs::GeicFreStatus> fre_status =
      geic::GetFreStatusForGuestUrlKey(pass_key, &profile, guest_url_key);
  if (fre_status != geic::prefs::GeicFreStatus::kCompleted) {
    return;
  }
  prefs.SetInteger(prefs::kGlicAssistantSelection,
                   std::to_underlying(prefs::AssistantSelection::kEnterprise));
}

}  // namespace

// static
GlicProviderLatchFactory* GlicProviderLatchFactory::GetInstance() {
  static base::NoDestructor<GlicProviderLatchFactory> instance;
  return instance.get();
}

// static
void GlicProviderLatchFactory::SetProviderForTesting(
    content::BrowserContext* context,
    GlicProvider provider,
    GlicProviderInitOptions options) {
  // GE profiles are always latched with a valid guest URL.
  CHECK(provider != GlicProvider::kGeminiEnterprise ||
        options.geic_guest_url.has_value());
  GetInstance()->SetTestingFactory(
      context,
      base::BindRepeating(
          [](GlicProvider provider, const GlicProviderInitOptions& options,
             content::BrowserContext* ctx) -> std::unique_ptr<KeyedService> {
            GlicProviderLatch::Set(base::PassKey<GlicProviderLatchFactory>(),
                                   *ctx, provider, options);
            return std::make_unique<KeyedService>();
          },
          provider, std::move(options)));
}

// static
GlicProviderChange GlicProviderLatchFactory::GetPendingProviderChange(
    base::PassKey<GlicEnabling>,
    content::BrowserContext* context) {
  if (!context) {
    return GlicProviderChange::kNone;
  }
  const GlicProviderLatch* latch = GlicProviderLatch::GetIfLatched(*context);
  if (!latch) {
    return GlicProviderChange::kNone;
  }
  const GlicProviderKeyPassKey key_pass_key =
      GlicProviderKeyPasskeyProvider::GetPassKey();
  GlicProviderKey latched_key = latch->GetSpec().GetProviderKey(key_pass_key);
  GlicProviderKey resolved_key = GlicProviderKey::Gemini();
  std::optional<geic::GeicGuestUrl> resolved_url =
      geic::ResolveGeicGuestUrl(context);
  // Make the same decision as `BuildServiceInstanceForBrowserContext()`, so
  // e.g. a profile that selected consumer Gemini doesn't report a
  // `kGeminiToGeic` change that a relaunch wouldn't apply.
  if (geic::ShouldLatchToGeminiEnterprise(context,
                                          base::OptionalToPtr(resolved_url))) {
    // The key of a GEiC spec latched with `resolved_url`.
    resolved_key =
        GlicProviderKey::GeminiEnterprise(resolved_url->GetGuestUrlKey());
  }
  return ClassifyProviderChange(latched_key, resolved_key);
}

GlicProviderLatchFactory::GlicProviderLatchFactory()
    : ProfileKeyedServiceFactory("GlicProviderLatch",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(GoogleGroupsManagerFactory::GetInstance());
}

GlicProviderLatchFactory::~GlicProviderLatchFactory() = default;

std::unique_ptr<KeyedService>
GlicProviderLatchFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  std::optional<geic::GeicGuestUrl> geic_guest_url =
      geic::ResolveGeicGuestUrl(context);
  Profile* profile = Profile::FromBrowserContext(context);
  MaybeMigrateAutoAssistantSelection(base::PassKey<GlicProviderLatchFactory>(),
                                     *profile,
                                     base::OptionalToPtr(geic_guest_url));
  GlicProviderInitOptions options;
  options.can_switch_between_gemini_providers =
      geic::CanSwitchBetweenGeminiProviders(context);
  GlicProvider provider;
  if (geic::ShouldLatchToGeminiEnterprise(
          context, base::OptionalToPtr(geic_guest_url))) {
    provider = GlicProvider::kGeminiEnterprise;
    options.geic_guest_url = std::move(geic_guest_url);
  } else {
    provider = GlicProvider::kGemini;
    options.preset_guest_url =
        ResolveGuestUrlPreset(profile, /*log_warning=*/true);
  }
  GlicProviderLatch::Set(base::PassKey<GlicProviderLatchFactory>(), *context,
                         provider, std::move(options));
  UpdateKnownProviderAtStartup(base::PassKey<GlicProviderLatchFactory>(),
                               *profile);
  return std::make_unique<AssistantSelectionResetter>(profile);
}

bool GlicProviderLatchFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

bool GlicProviderLatchFactory::ServiceIsNULLWhileTesting() const {
  return false;
}

}  // namespace glic
