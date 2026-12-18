// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
#import "ios/chrome/app/tests_hook.h"
// clang-format on

#import <optional>

#import "base/memory/scoped_refptr.h"
#import "base/time/time.h"
#import "components/commerce/core/shopping_service.h"
#import "components/feature_engagement/public/feature_activation.h"
#import "components/signin/internal/identity_manager/profile_oauth2_token_service_delegate.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_constants.h"
#import "ios/chrome/test/wpt/cwt_constants.h"
#import "ios/chrome/test/wpt/cwt_webdriver_app_interface.h"
#import "ios/third_party/edo/src/Service/Sources/EDOHostService.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

namespace tests_hook {

bool DisableGeminiEligibilityCheck() {
  return false;
}

bool EnablePassageEmbedderGpuExecution() {
  return false;
}

bool DisableAppGroupAccess() {
  return true;
}
bool DisableClientSideFieldTrials() {
  return true;
}
bool DisableContentSuggestions() {
  return true;
}
bool DisableDiscoverFeed() {
  return true;
}
bool DisableDefaultFirstRun() {
  return true;
}
bool DisableDefaultSearchEngineChoice() {
  return true;
}
bool DisableGeolocation() {
  return true;
}
bool DisablePromoManagerDisplayingPromo() {
  return true;
}
bool DisableFullscreenSigninPromo() {
  return true;
}
bool DisableSpotlight() {
  return true;
}
bool DisableUpdateService() {
  return true;
}

bool DelayAppLaunchPromos() {
  return true;
}
bool NeverPurgeDiscardedSessionsData() {
  return false;
}

bool ShouldLoadMinimalAppUI() {
  return false;
}

void LoadMinimalAppUI(UIWindow* window) {}

bool IsWindowSceneOnDuoCoverDisplay(UIWindowScene* scene) {
  return false;
}

std::unique_ptr<ProfileOAuth2TokenService> GetOverriddenTokenService(
    PrefService* user_prefs,
    std::unique_ptr<ProfileOAuth2TokenServiceDelegate> delegate) {
  return nullptr;
}
std::unique_ptr<GaiaAuthFetcher> CreateGaiaAuthFetcher(
    GaiaAuthConsumer* consumer,
    const gaia::GaiaSource& source,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    ProfileIOS& profile) {
  return nullptr;
}
policy::ConfigurationPolicyProvider* GetOverriddenPlatformPolicyProvider() {
  return nullptr;
}
bool SimulatePostDeviceRestore() {
  return false;
}
std::unique_ptr<SystemIdentityManager> CreateSystemIdentityManager() {
  return nullptr;
}
std::unique_ptr<TrustedVaultClientBackend> CreateTrustedVaultClientBackend() {
  return nullptr;
}
std::unique_ptr<tab_groups::TabGroupSyncService> CreateTabGroupSyncService(
    ProfileIOS& profile) {
  return nullptr;
}
std::unique_ptr<commerce::ShoppingService> CreateShoppingService(
    ProfileIOS& profile) {
  return nullptr;
}
std::unique_ptr<ExtensionService> CreateExtensionService(ProfileIOS& profile) {
  return nullptr;
}
void DataSharingServiceHooks(
    data_sharing::DataSharingService* data_sharing_service) {}
std::unique_ptr<ShareKitService> CreateShareKitService(
    data_sharing::DataSharingService* data_sharing_service,
    collaboration::CollaborationService* collaboration_service,
    tab_groups::TabGroupSyncService* sync_service,
    TabGroupService* tab_group_service) {
  return nullptr;
}
std::unique_ptr<password_manager::BulkLeakCheckServiceInterface>
GetOverriddenBulkLeakCheckService() {
  return nullptr;
}
std::unique_ptr<password_manager::RecipientsFetcher>
GetOverriddenRecipientsFetcher() {
  return nullptr;
}
void AppendCommandLineSwitches(base::CommandLine* command_line) {}
void SetUpTestsIfPresent() {
  CWTWebDriverAppInterface* appInterface =
      [[CWTWebDriverAppInterface alloc] init];
  [EDOHostService serviceWithPort:kCwtEdoPortNumber
                       rootObject:appInterface
                            queue:[appInterface executingQueue]];
}

void RunTestsIfPresent() {}

void SignalAppLaunched() {}

base::TimeDelta PasswordCheckMinimumDuration() {
  // No artificial delays for tests.
  return base::Seconds(0);
}

std::unique_ptr<drive::DriveService> GetOverriddenDriveService() {
  return nullptr;
}

std::unique_ptr<signin::AccountPreviewDataService>
GetOverriddenAccountPreviewDataService() {
  return nullptr;
}

feature_engagement::FeatureActivation FETDemoModeOverride() {
  return feature_engagement::FeatureActivation::AllEnabled();
}

void WipeProfileIfRequested(base::span<const char* const> args) {
  // Do nothing.
}

base::TimeDelta
GetOverriddenDelayForRequestingTurningOnCredentialProviderExtension() {
  return base::Seconds(0);
}

base::TimeDelta GetSnackbarMessageDuration() {
  return kSnackbarMessageDuration;
}

std::optional<base::TimeDelta> GetOverrideInfobarDuration() {
  return std::nullopt;
}

std::optional<base::TimeDelta>
GetOverrideIgnoreEarlyTapsOnSuggestionsDuration() {
  // No artificial delays for tests.
  return base::TimeDelta();
}

UIImage* GetPHPickerViewControllerImage() {
  return nil;
}

std::unique_ptr<AimEligibilityService> CreateAimEligibilityService(
    ProfileIOS& profile) {
  return nullptr;
}

std::unique_ptr<contextual_search::ContextualSearchService>
CreateContextualSearchService(ProfileIOS& profile) {
  return nullptr;
}

void InjectFakeTabsInBrowser(Browser* browser) {
  // No-op for CWT tests.
}

id<ReauthenticationProtocol> GetFakeReauthenticationModule() {
  return nil;
}

UIViewController<ChromeLensViewFinderController>*
GetOverriddenLensViewFinderController() {
  return nil;
}

bool ShouldPauseStartupAtBackgroundStage() {
  return false;
}

void UnpauseStartupAtBackgroundStage() {}

ChromeConnectionOptions* GetOverriddenConnectionOptions() {
  return nil;
}

}  // namespace tests_hook
