// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/signin/signals_disclaimer_metrics_provider.h"

#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/signin/signals_disclaimer_metrics.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/gaia_id.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "components/signin/public/base/signin_prefs.h"
#else
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/common/chrome_switches.h"
#include "components/device_signals/core/browser/pref_names.h"
#include "components/policy/core/common/features.h"
#include "components/signin/public/base/signin_switches.h"
#endif

namespace {

bool IsDisclaimerFeatureEnabled() {
#if BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(
      chrome::android::kAndroidDeviceSignalsDisclaimer);
#else
  // Check `kEnforceManagementDisclaimer` first to match
  // `ProfileManagementDisclaimerServiceFactory` and avoid activating
  // `kDeviceSignalsBackfillDisclaimer` when enforcement is disabled.
  return base::FeatureList::IsEnabled(switches::kEnforceManagementDisclaimer) &&
         base::FeatureList::IsEnabled(
             policy::features::kDeviceSignalsBackfillDisclaimer);
#endif
}

EnterpriseSignalsDisclaimerConsentStatus GetConsentStatusForProfile(
    Profile* profile,
    const CoreAccountInfo& primary_account,
    bool has_normal_browser) {
#if BUILDFLAG(IS_ANDROID)
  if (SigninPrefs(*profile->GetPrefs())
          .GetDeviceSignalsPermanentConsentReceived(primary_account.gaia)) {
    return EnterpriseSignalsDisclaimerConsentStatus::kConsented;
  }

  // Mirrors `ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE` in Java.
  static constexpr char kDisableFirstRunExperienceSwitch[] = "disable-fre";
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          kDisableFirstRunExperienceSwitch)) {
    return EnterpriseSignalsDisclaimerConsentStatus::
        kMissingConsentFirstRunDisabled;
  }
#else
  if (!enterprise_util::UserAcceptedAccountManagement(profile)) {
    return EnterpriseSignalsDisclaimerConsentStatus::
        kMissingConsentManagementNotAccepted;
  }

  if (profile->GetPrefs()->GetBoolean(
          device_signals::prefs::kDeviceSignalsPermanentConsentReceived)) {
    return EnterpriseSignalsDisclaimerConsentStatus::kConsented;
  }

  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kNoFirstRun)) {
    return EnterpriseSignalsDisclaimerConsentStatus::
        kMissingConsentFirstRunDisabled;
  }
#endif

  if (!has_normal_browser) {
    return EnterpriseSignalsDisclaimerConsentStatus::
        kMissingConsentNonNormalWindowOnly;
  }

  return EnterpriseSignalsDisclaimerConsentStatus::kMissingConsentUnexpected;
}

}  // namespace

SignalsDisclaimerMetricsProvider::SignalsDisclaimerMetricsProvider(
    ProfileListCallback profile_list_callback)
    : profile_list_callback_(std::move(profile_list_callback)) {}

SignalsDisclaimerMetricsProvider::~SignalsDisclaimerMetricsProvider() = default;

void SignalsDisclaimerMetricsProvider::ProvideCurrentSessionData(
    metrics::ChromeUserMetricsExtension* uma_proto) {
  for (Profile* profile : profile_list_callback_.Run()) {
    if (!profile || !profile->IsRegularProfile()) {
      continue;
    }

    ProfileBrowserCollection* browser_collection =
        ProfileBrowserCollection::GetForProfile(profile);
    if (!browser_collection) {
      continue;
    }

    bool has_normal_browser = false;
    bool has_other_browser = false;
    browser_collection->ForEach([&has_normal_browser, &has_other_browser](
                                    BrowserWindowInterface* browser) {
      if (browser->IsDeleteScheduled()) {
        return true;
      }
#if !BUILDFLAG(IS_ANDROID)
      if (browser->GetType() == BrowserWindowInterface::TYPE_DEVTOOLS) {
        return true;
      }
#endif
      if (browser->GetType() == BrowserWindowInterface::TYPE_NORMAL) {
        has_normal_browser = true;
        return false;
      }
      has_other_browser = true;
      return true;
    });

    if (!has_normal_browser && !has_other_browser) {
      continue;
    }

    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfileIfExists(profile);
    if (!identity_manager ||
        !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
      continue;
    }

    const CoreAccountInfo primary_account =
        identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
    if (primary_account.gaia.empty()) {
      continue;
    }

    policy::ManagementService* management_service =
        policy::ManagementServiceFactory::GetForProfile(profile);
    if (!management_service || !management_service->IsAccountManaged()) {
      continue;
    }

    // Check feature flags only after confirming an active managed signed-in
    // profile to avoid activating Finch field trials for consumer/unmanaged or
    // inactive sessions.
    if (!IsDisclaimerFeatureEnabled()) {
      return;
    }

    base::UmaHistogramEnumeration(
        kEnterpriseSignalsDisclaimerConsentStatus,
        GetConsentStatusForProfile(profile, primary_account,
                                   has_normal_browser));
  }
}
