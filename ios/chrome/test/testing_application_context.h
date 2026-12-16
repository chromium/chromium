// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_TEST_TESTING_APPLICATION_CONTEXT_H_
#define IOS_CHROME_TEST_TESTING_APPLICATION_CONTEXT_H_

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "base/types/pass_key.h"
#include "ios/chrome/browser/shared/model/application_context/application_context.h"

namespace activity_reporter {
class ActivityReporter;
}

namespace metrics_services_manager {
class MetricsServicesManager;
}  // namespace metrics_services_manager

namespace network {
class TestNetworkConnectionTracker;
class TestURLLoaderFactory;
}  // namespace network

namespace supervised_user {
class DeviceParentalControls;
}  // namespace supervised_user

class DeviceIntegrityService;
class IOSChromeScopedTestingLocalState;
class MockPromosManager;

class TestingApplicationContext : public ApplicationContext {
 public:
  TestingApplicationContext();

  TestingApplicationContext(const TestingApplicationContext&) = delete;
  TestingApplicationContext& operator=(const TestingApplicationContext&) =
      delete;

  ~TestingApplicationContext() override;

  // Convenience method to get the current application context as a
  // TestingApplicationContext.
  static TestingApplicationContext* GetGlobal();

  // Sets the local state. Should not be used directly, instead use a member
  // variable of type IOSChromeScopedTestingLocalState in your test.
  void SetLocalState(base::PassKey<IOSChromeScopedTestingLocalState> pass_key,
                     PrefService* local_state);

  // Sets the last shutdown "clean" state.
  void SetLastShutdownClean(bool clean);

  // Sets the ProfileManager and the AccountProfileMapper. If this isn't called,
  // GetProfileManager() will return null, and GetAccountProfileMapper() will
  // return a default instance.
  // Since the real AccountProfileMapper depends on the ProfileManagerIOS, a
  // ProfileManagerIOS should always be set together with a corresponding
  // AccountProfileMapper.
  // This must be called before GetAccountProfileMapper(), i.e. before creating
  // a TestProfileIOS.
  void SetProfileManagerAndAccountProfileMapper(ProfileManagerIOS* manager,
                                                AccountProfileMapper* mapper);

  // Sets the VariationsService.
  void SetVariationsService(variations::VariationsService* variations_service);

  // Sets the MetricsServicesManager.
  void SetMetricsServicesManager(
      metrics_services_manager::MetricsServicesManager* manager);

  // Sets the SystemIdentityManager.
  // Must be set before `GetSystemIdentityManager` is called (i.e. before
  // creating a TestProfileIOS).
  void SetSystemIdentityManager(
      std::unique_ptr<SystemIdentityManager> system_identity_manager);

  // Sets the IOSChromeIOThread.
  void SetIOSChromeIOThread(IOSChromeIOThread* ios_chrome_io_thread);

  void SetSharedURLLoaderFactory(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory);

  // Sets the SafeBrowsingService.
  void SetSafeBrowsingService(SafeBrowsingService* safe_browsing_service);

  // Sets the IncognitoSessionTracker.
  void SetIncognitoSessionTracker(IncognitoSessionTracker* tracker);

  // ApplicationContext implementation.
  void OnAppEnterForeground() override;
  void OnAppEnterBackground() override;
  void OnAppStartedBackgroundProcessing() override;
  void OnAppFinishedBackgroundProcessing() override;

  bool WasLastShutdownClean() override;

  PrefService* GetLocalState() override;
  net::URLRequestContextGetter* GetSystemURLRequestContext() override;
  scoped_refptr<network::SharedURLLoaderFactory> GetSharedURLLoaderFactory()
      override;
  network::mojom::NetworkContext* GetSystemNetworkContext() override;
  ApplicationLocaleStorage* GetApplicationLocaleStorage() override;
  const std::string& GetApplicationCountry() override;
  ProfileManagerIOS* GetProfileManager() override;
  metrics_services_manager::MetricsServicesManager* GetMetricsServicesManager()
      override;
  metrics::MetricsService* GetMetricsService() override;
  signin::ActivePrimaryAccountsMetricsRecorder*
  GetActivePrimaryAccountsMetricsRecorder() override;
  ukm::UkmRecorder* GetUkmRecorder() override;
  variations::VariationsService* GetVariationsService() override;
  net::NetLog* GetNetLog() override;
  net_log::NetExportFileWriter* GetNetExportFileWriter() override;
  network_time::NetworkTimeTracker* GetNetworkTimeTrackerMaybeUninitialized()
      override;
  network_time::NetworkTimeTracker* GetNetworkTimeTracker() override;
  IOSChromeIOThread* GetIOSChromeIOThread() override;
  gcm::GCMDriver* GetGCMDriver() override;
  activity_reporter::ActivityReporter* GetActivityReporter() override;
  component_updater::ComponentUpdateService* GetComponentUpdateService()
      override;
  SafeBrowsingService* GetSafeBrowsingService() override;
  network::NetworkConnectionTracker* GetNetworkConnectionTracker() override;
  BrowserPolicyConnectorIOS* GetBrowserPolicyConnector() override;
  id<SingleSignOnService> GetSingleSignOnService() override;
  signin::AvatarProvider* GetIdentityAvatarProvider() override;
  SystemIdentityManager* GetSystemIdentityManager() override;
  AccountProfileMapper* GetAccountProfileMapper() override;
  IncognitoSessionTracker* GetIncognitoSessionTracker() override;
  PushNotificationService* GetPushNotificationService() override;
  os_crypt_async::OSCryptAsync* GetOSCryptAsync() override;
  AdditionalFeaturesController* GetAdditionalFeaturesController() override;
  DeviceIntegrityService* GetDeviceIntegrityService() override;
  auto_deletion::AutoDeletionService* GetAutoDeletionService() override;
  optimization_guide::OptimizationGuideGlobalState*
  GetOptimizationGuideGlobalState() override;
  supervised_user::DeviceParentalControls& GetDeviceParentalControls() override;
  OmahaService& GetOmahaService() override;

 private:
  SEQUENCE_CHECKER(sequence_checker_);
  std::string application_country_;
  raw_ptr<PrefService> local_state_;

  // Must be destroyed after `local_state_`. profilePolicyConnector isn't a
  // keyed service because the pref service, which isn't a keyed service, has a
  // hard dependency on the policy infrastructure. In order to outlive the pref
  // service, the policy connector must live outside the keyed services.
  std::unique_ptr<BrowserPolicyConnectorIOS> browser_policy_connector_;
  std::unique_ptr<MockPromosManager> promos_manager_;

  raw_ptr<ProfileManagerIOS> profile_manager_;
  raw_ptr<AccountProfileMapper> custom_account_profile_mapper_;
  std::unique_ptr<network_time::NetworkTimeTracker> network_time_tracker_;
  bool was_last_shutdown_clean_;
  scoped_refptr<network::SharedURLLoaderFactory> test_url_loader_factory_;
  scoped_refptr<SafeBrowsingService> fake_safe_browsing_service_;
  std::unique_ptr<network::TestNetworkConnectionTracker>
      test_network_connection_tracker_;
  __strong id<SingleSignOnService> single_sign_on_service_ = nil;
  std::unique_ptr<SystemIdentityManager> system_identity_manager_;
  std::unique_ptr<signin::AvatarProvider> resized_avatar_caches_;
  std::unique_ptr<AccountProfileMapper> default_account_profile_mapper_;
  std::unique_ptr<PushNotificationService> push_notification_service_;
  raw_ptr<variations::VariationsService> variations_service_;
  raw_ptr<metrics_services_manager::MetricsServicesManager>
      metrics_services_manager_;
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;
  std::unique_ptr<AdditionalFeaturesController> additional_features_controller_;
  std::unique_ptr<DeviceIntegrityService> device_integrity_service_;
  raw_ptr<IOSChromeIOThread> ios_chrome_io_thread_;
  raw_ptr<IncognitoSessionTracker> incognito_session_tracker_ = nullptr;
  std::unique_ptr<auto_deletion::AutoDeletionService> auto_deletion_service_;
  std::unique_ptr<optimization_guide::OptimizationGuideGlobalState>
      optimization_guide_global_state_;
  std::unique_ptr<supervised_user::DeviceParentalControls>
      device_parental_controls_;
  std::unique_ptr<ApplicationLocaleStorage> application_locale_storage_;
  std::unique_ptr<activity_reporter::ActivityReporter> activity_reporter_;
  std::unique_ptr<OmahaService> omaha_service_;
};

#endif  // IOS_CHROME_TEST_TESTING_APPLICATION_CONTEXT_H_
