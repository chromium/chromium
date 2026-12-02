// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/platform_auth/platform_auth_provider_manager.h"

#include <stdint.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/numerics/clamped_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/stl_util.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/timer/elapsed_timer.h"
#include "chrome/browser/enterprise/platform_auth/platform_auth_provider.h"
#include "chrome/common/pref_names.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/prefs/pref_service.h"
#include "net/http/http_request_headers.h"
#include "url/gurl.h"
#include "url/url_canon.h"

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/enterprise/platform_auth/cloud_ap_provider_win.h"
#elif BUILDFLAG(IS_MAC)
#include "base/features.h"
#include "base/values.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_metadata.h"
#include "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_prefs_handler.h"
#include "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_provider_mac.h"
#include "chrome/browser/enterprise/platform_auth/platform_auth_features.h"
#elif BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/platform_auth/entra_provider_android.h"
#endif

namespace enterprise_auth {

namespace {

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
constexpr int kPolicyDisabled = 0;
#endif

std::unique_ptr<PlatformAuthProvider> MakeProvider() {
#if BUILDFLAG(IS_WIN)
  return std::make_unique<CloudApProviderWin>();
#elif BUILDFLAG(IS_MAC)
  return std::make_unique<ExtensibleEnterpriseSSOProvider>();
#elif BUILDFLAG(IS_ANDROID)
  return std::make_unique<EntraProviderAndroid>();
#else
#error Unsupported platform
#endif
}

#if BUILDFLAG(IS_WIN)

bool ShouldBeEnabled(PrefService* local_state) {
  // Enable the manager on windows if the CloudApAuthEnabled policy is enabled.
  return local_state->GetInteger(prefs::kCloudApAuthEnabled) != kPolicyDisabled;
}

#elif BUILDFLAG(IS_MAC)

using MdmConfig = ExtensibleEnterpriseSSOPrefsHandler::Config;

bool ShouldBeEnabled(PrefService* local_state) {
  // If the device is not managed we shouldn't enable the Manager.
  if (!policy::ManagementServiceFactory::GetForPlatform()->IsManaged()) {
    return false;
  }

  // This list is empty if the ExtensibleEnterpriseSSOBlocklist policy blocks
  // all IdPs.
  const base::ListValue& enabled_idps =
      local_state->GetList(prefs::kExtensibleEnterpriseSSOEnabledIdps);
  if (enabled_idps.empty()) {
    return false;
  }

  if (base::FeatureList::IsEnabled(kPingSso)) {
    // If there is no valid config there is no need to enable the manager.
    const MdmConfig* current_mdm_config =
        ExtensibleEnterpriseSSOPrefsHandler::GetCurrentConfig();
    if (!current_mdm_config) {
      return false;
    }

    const SsoExtensionMetadata* idp_metadata = FindSsoExtensionMetadata(
        current_mdm_config->team_id, current_mdm_config->extension_id);
    if (!idp_metadata) {
      // Only support known IdPs.
      return false;
    }

    // Don't enable if the configured IdP is blocked by the policy.
    if (!enabled_idps.contains(idp_metadata->idp_name)) {
      return false;
    }
  }

  return true;
}

#elif BUILDFLAG(IS_ANDROID)

bool ShouldBeEnabled(PrefService* local_state) {
  // Enable the manager on Android if the policy is enabled.
  return local_state->GetInteger(prefs::kAndroidEntraSSOEnabled) !=
         kPolicyDisabled;
}

#else
#error Unsupported platform
#endif

}  // namespace

// static
PlatformAuthProviderManager& PlatformAuthProviderManager::GetInstance() {
  static base::NoDestructor<PlatformAuthProviderManager> instance;
  return *instance;
}

// static
void PlatformAuthProviderManager::EnableOrDisableIfNecessary(
    PrefService* local_state) {
  CHECK(local_state);
  PlatformAuthProviderManager::GetInstance().SetEnabled(
      ShouldBeEnabled(local_state), base::OnceClosure());
}

void PlatformAuthProviderManager::SetEnabled(bool enabled,
                                             base::OnceClosure on_complete) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG_POLICY(1, POLICY_AUTH)
      << "PlatformAuthProviderManager " << (enabled ? "enabled" : "disabled");

  // Drop any pending fetch; its callback will never be run.
  weak_factory_.InvalidateWeakPtrs();
  on_enable_complete_.Reset();

  // Drop origins if previously enabled.
  if (!enabled && !origins_.empty()) {
    origins_.clear();
  }

  enabled_ = enabled;

  if (supports_origin_filtering_) {
    on_enable_complete_ = std::move(on_complete);
    StartFetchOrigins();
  } else if (on_complete) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(on_complete));
  }

  // TODO(crbug.com/40196687): Users may add/remove WebAccounts, which could
  // change the set of origins. Consider polling on a low-frequency timer and/or
  // using a `WebAccountMonitor` (obtained from `WebAuthenticationCoreManager`)
  // to watch for account removals. I don't see a way to watch for additions.
}

bool PlatformAuthProviderManager::IsEnabled() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return enabled_;
}

bool PlatformAuthProviderManager::IsEnabledFor(const GURL& url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  return !supports_origin_filtering_ ||
         origins_.contains(url::Origin::Create(url));
}

void PlatformAuthProviderManager::GetData(const GURL& url,
                                          GetDataCallback callback) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(url.is_valid(), base::NotFatalUntil::M161);

  // Note: given the async nature of changes to the set of origins, it's
  // possible that a request could come in after the manager had been disabled
  // or after a change to the set of origins.
  if (!IsEnabledFor(url)) {
    std::move(callback).Run(net::HttpRequestHeaders());
  } else {
    CHECK(provider_, base::NotFatalUntil::M161);
    provider_->GetData(url, std::move(callback));
  }
}

PlatformAuthProviderManager::PlatformAuthProviderManager()
    : PlatformAuthProviderManager(MakeProvider()) {}

PlatformAuthProviderManager::PlatformAuthProviderManager(
    std::unique_ptr<PlatformAuthProvider> provider)
    : provider_(std::move(provider)),
      supports_origin_filtering_(provider_->SupportsOriginFiltering()) {}

PlatformAuthProviderManager::~PlatformAuthProviderManager() = default;

void PlatformAuthProviderManager::StartFetchOrigins() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(supports_origin_filtering_);

  if (enabled_ && provider_) {
    provider_->FetchOrigins(base::BindOnce(
        &PlatformAuthProviderManager::OnOrigins, weak_factory_.GetWeakPtr()));
  } else if (on_enable_complete_) {
    std::move(on_enable_complete_).Run();
  }
}

void PlatformAuthProviderManager::OnOrigins(
    std::unique_ptr<std::vector<url::Origin>> origins) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(supports_origin_filtering_);

  base::flat_set<url::Origin> new_origins;

  if (!origins) {
    // The provider is indicating that it can never return origins, so never ask
    // for them again.
    origins_.clear();
    provider_.reset();
  } else {
    new_origins = base::flat_set<url::Origin>(std::move(*origins));
  }

  if (origins_ != new_origins) {
    origins_ = std::move(new_origins);
  }

  if (on_enable_complete_) {
    std::move(on_enable_complete_).Run();
  }
}

std::unique_ptr<PlatformAuthProvider>
PlatformAuthProviderManager::SetProviderForTesting(
    std::unique_ptr<PlatformAuthProvider> provider) {
  supports_origin_filtering_ = provider->SupportsOriginFiltering();
  return std::exchange(provider_, std::move(provider));
}

}  // namespace enterprise_auth
