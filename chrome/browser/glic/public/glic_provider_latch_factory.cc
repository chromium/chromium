// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_provider_latch_factory.h"

#include <memory>
#include <optional>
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
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/browser/glic/glic_pref_names.h"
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
// selection when the machine-level `GeminiEnterpriseUrl` policy is unset.
// Checks once, after the first policy load, so a policy that hasn't loaded
// yet doesn't look removed.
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
    if (geic::IsGeminiEnterpriseUrlSetByMachinePolicy(&*profile_)) {
      return;
    }
    profile_->GetPrefs()->ClearPref(prefs::kGlicAssistantSelection);
  }

  const raw_ref<Profile> profile_;
  raw_ptr<policy::PolicyService> policy_service_ = nullptr;
};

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
    GeicProviderInitOptions geic_options) {
  // GE profiles are always latched with a valid guest URL.
  CHECK(provider != GlicProvider::kGeminiEnterprise ||
        geic_options.guest_url.has_value());
  GetInstance()->SetTestingFactory(
      context,
      base::BindRepeating(
          [](GlicProvider provider, const GeicProviderInitOptions& geic_options,
             content::BrowserContext* ctx) -> std::unique_ptr<KeyedService> {
            GlicProviderLatch::Set(base::PassKey<GlicProviderLatchFactory>(),
                                   *ctx, provider, geic_options);
            return std::make_unique<KeyedService>();
          },
          provider, std::move(geic_options)));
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
        CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise,
                               {.guest_url = std::move(resolved_url)})
            ->GetProviderKey(key_pass_key);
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
  GeicProviderInitOptions geic_options;
  geic_options.can_switch_between_gemini_providers =
      geic::CanSwitchBetweenGeminiProvidersInSettings(context);
  GlicProvider provider;
  if (geic::ShouldLatchToGeminiEnterprise(
          context, base::OptionalToPtr(geic_guest_url))) {
    provider = GlicProvider::kGeminiEnterprise;
    geic_options.guest_url = std::move(geic_guest_url);
  } else {
    provider = GlicProvider::kGemini;
  }
  GlicProviderLatch::Set(base::PassKey<GlicProviderLatchFactory>(), *context,
                         provider, std::move(geic_options));
  UpdateKnownProviderAtStartup(base::PassKey<GlicProviderLatchFactory>(),
                               *Profile::FromBrowserContext(context));
  return std::make_unique<AssistantSelectionResetter>(
      Profile::FromBrowserContext(context));
}

bool GlicProviderLatchFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

bool GlicProviderLatchFactory::ServiceIsNULLWhileTesting() const {
  return false;
}

}  // namespace glic
