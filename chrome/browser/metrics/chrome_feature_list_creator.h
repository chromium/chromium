// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_METRICS_CHROME_FEATURE_LIST_CREATOR_H_
#define CHROME_BROWSER_METRICS_CHROME_FEATURE_LIST_CREATOR_H_

#include <memory>
#include <string>
#include <vector>

#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "chrome/browser/chrome_browser_field_trials.h"
#include "components/metrics_services_manager/metrics_services_manager.h"
#include "components/prefs/pref_service.h"
#include "components/variations/feature_list_creator/feature_list_creator_client.h"

namespace ash {
class ChromeBrowserMainPartsAsh;
}  // namespace ash

namespace installer {
class InitialPreferences;
}  // namespace installer

namespace network_time {
class NetworkTimeTracker;
}  // namespace network_time

namespace policy {
class ChromeBrowserPolicyConnector;
}  // namespace policy

namespace variations {
class VariationsIdsProvider;
}  // namespace variations

// `ChromeFeatureListCreator` creates the `FeatureList` and the early browser
// services needed to set up field trials (`VariationsService`,
// `MetricsServicesManager`, `ChromeBrowserPolicyConnector`, Local State, and
// `NetworkTimeTracker`) before `BrowserProcessImpl` is created. It remains a
// process singleton because Android early JNI startup can initialize Local
// State and `VariationsIdsProvider` before `ContentMain()` creates
// `StartupData`. `BrowserProcessImpl` takes ownership of these early objects
// when the full browser starts. Note: On ChromeOS, `CreatePrefService()`
// expects `ash::DBusThreadManager` to be initialized.
class ChromeFeatureListCreator : public variations::FeatureListCreatorClient {
 public:
  // Returns the lazily constructed singleton. Creating the instance allocates
  // an uninitialized `NetworkTimeTracker`; `CreatePrefService()` or
  // `CreateFeatureList()` populates the remaining pre-`BrowserProcessImpl`
  // objects.
  static ChromeFeatureListCreator* GetInstance();

  ChromeFeatureListCreator(const ChromeFeatureListCreator&) = delete;
  ChromeFeatureListCreator& operator=(const ChromeFeatureListCreator&) = delete;

  ~ChromeFeatureListCreator() override;

  // Initializes all necessary parameters to create the feature list and calls
  // base::FeatureList::SetInstance() to set the global instance. Calls
  // CreatePrefService() if it has not already been called.
  void CreateFeatureList();

  // Creates Local State. On Android, this may be called before
  // CreateFeatureList() so that Local State is available while the FeatureList
  // waits for the first-run variations seed.
  void CreatePrefService();

  // Creates the global `variations::VariationsIdsProvider` in the
  // `kUseSignedInState` mode with a clock backed by `network_time_tracker_`.
  // Returns the created instance.
  variations::VariationsIdsProvider* CreateVariationsIdsProvider();

  // Verifies (via a CHECK) that `locale` matches the locale used when creating
  // field trials.
  void EnsureLocaleEquals(const std::string& locale);

  // Passes ownership of the |local_state_| to the caller.
  std::unique_ptr<PrefService> TakePrefService();

  // Passes ownership of the |metrics_services_manager_| to the caller.
  std::unique_ptr<metrics_services_manager::MetricsServicesManager>
  TakeMetricsServicesManager();

  // Passes ownership of the |browser_policy_connector_| to the caller.
  std::unique_ptr<policy::ChromeBrowserPolicyConnector>
  TakeChromeBrowserPolicyConnector();

  // Passes ownership of the |network_time_tracker_| to the caller.
  std::unique_ptr<network_time::NetworkTimeTracker> TakeNetworkTimeTracker();

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<installer::InitialPreferences> TakeInitialPrefs();
#endif

  PrefService* local_state() { return local_state_.get(); }

#if BUILDFLAG(IS_CHROMEOS)
  // Get the FeatureList::Accessor, clearing immediately -- this must only be
  // used by ChromeBrowserMainPartsAsh.
  std::unique_ptr<base::FeatureList::Accessor> GetAndClearFeatureListAccessor(
      base::PassKey<ash::ChromeBrowserMainPartsAsh> key) {
    return std::move(cros_feature_list_accessor_);
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

 private:
  friend class base::NoDestructor<ChromeFeatureListCreator>;

  ChromeFeatureListCreator();

  // variations::FeatureListCreatorClient:
  flags_ui::FlagsState& GetFlagsState() override;
  std::unique_ptr<flags_ui::FlagsStorage> CreateFlagsStorage() override;
  crash_keys::SwitchFilterFunction GetSwitchFilter() override;
  metrics_services_manager::MetricsServicesManager&
  GetOrCreateMetricsServicesManager() override;
#if BUILDFLAG(IS_CHROMEOS)
  void WillSetUpFieldTrials(base::FeatureList& feature_list) override;
#endif  // BUILDFLAG(IS_CHROMEOS)
  variations::PlatformFieldTrials& GetPlatformFieldTrials() override;
  std::vector<base::FeatureList::FeatureOverrideInfo> GetExtraFeatureOverrides(
      const base::CommandLine& command_line) override;

  // Must be destroyed after |local_state_|.
  std::unique_ptr<policy::ChromeBrowserPolicyConnector>
      browser_policy_connector_;

  // If TakePrefService() is called, the caller will take the ownership
  // of this variable. Stop using this variable afterwards.
  std::unique_ptr<PrefService> local_state_;

  std::unique_ptr<network_time::NetworkTimeTracker> network_time_tracker_;

  std::unique_ptr<metrics_services_manager::MetricsServicesManager>
      metrics_services_manager_;

  ChromeBrowserFieldTrials browser_field_trials_;

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<installer::InitialPreferences> installer_initial_prefs_;
#endif

#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, the platform needs to be able to access the
  // FeatureList::Accessor. On other platforms, this API should not be used.
  std::unique_ptr<base::FeatureList::Accessor> cros_feature_list_accessor_;
#endif  // BUILDFLAG(IS_CHROMEOS)
};

#endif  // CHROME_BROWSER_METRICS_CHROME_FEATURE_LIST_CREATOR_H_
