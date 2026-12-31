// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
#import "ios/chrome/app/tests_hook.h"
// clang-format on

#import <Intents/Intents.h>
#import <UIKit/UIKit.h>

#import <algorithm>
#import <optional>
#import <string>
#import <string_view>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/command_line.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/logging.h"
#import "base/memory/scoped_refptr.h"
#import "base/no_destructor.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/string_split.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/allow_check_is_test_for_testing.h"
#import "base/time/time.h"
#import "components/commerce/core/mock_shopping_service.h"
#import "components/commerce/core/shopping_service.h"
#import "components/data_sharing/public/data_sharing_service.h"
#import "components/data_sharing/test_support/mock_preview_server_proxy.h"
#import "components/feature_engagement/public/feature_activation.h"
#import "components/password_manager/core/browser/sharing/fake_recipients_fetcher.h"
#import "components/password_manager/ios/fake_bulk_leak_check_service.h"
#import "components/saved_tab_groups/delegate/tab_group_sync_delegate.h"
#import "components/saved_tab_groups/internal/saved_tab_group_model.h"
#import "components/saved_tab_groups/internal/tab_group_sync_coordinator.h"
#import "components/saved_tab_groups/internal/tab_group_sync_coordinator_impl.h"
#import "components/saved_tab_groups/internal/tab_group_sync_service_test_utils.h"
#import "components/saved_tab_groups/public/features.h"
#import "components/saved_tab_groups/public/tab_group_sync_service.h"
#import "components/signin/internal/identity_manager/fake_profile_oauth2_token_service.h"
#import "components/signin/internal/identity_manager/profile_oauth2_token_service.h"
#import "components/signin/internal/identity_manager/profile_oauth2_token_service_delegate.h"
#import "components/signin/public/browser/account_preview/account_preview_service.h"
#import "components/signin/public/browser/account_preview/test_account_preview_service.h"
#import "components/sync_device_info/device_info_sync_service.h"
#import "crypto/scoped_fake_unexportable_key_provider.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/aim/model/mock_ios_chrome_aim_eligibility_service.h"
#import "ios/chrome/browser/composebox/model/mock_ios_contextual_search_service.h"
#import "ios/chrome/browser/drive/model/test_drive_service.h"
#import "ios/chrome/browser/enterprise/client_certificates/cert_utils.h"
#import "ios/chrome/browser/flags/chrome_switches.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/policy/model/test_platform_policy_provider.h"
#import "ios/chrome/browser/saved_tab_groups/model/ios_tab_group_sync_delegate.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_local_update_observer.h"
#import "ios/chrome/browser/sessions/model/session_restoration_service_factory.h"
#import "ios/chrome/browser/share_kit/model/test_share_kit_service.h"
#import "ios/chrome/browser/shared/coordinator/scene/chrome_connection_options.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_constants.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/signin_util.h"
#import "ios/chrome/browser/sync/model/data_type_store_service_factory.h"
#import "ios/chrome/browser/sync/model/device_info_sync_service_factory.h"
#import "ios/chrome/browser/web_extension/model/extension_service.h"
#import "ios/chrome/browser/web_extension/model/fake_extension_service.h"
#import "ios/chrome/common/intents/OpenInChromeIntent.h"
#import "ios/chrome/common/ui/reauthentication/fake_reauthentication_module.h"
#import "ios/chrome/test/app/chrome_test_util.h"
#import "ios/chrome/test/app/signin_test_util.h"
#import "ios/chrome/test/app/sync_test_util.h"
#import "ios/chrome/test/earl_grey/duo_simulator_util.h"
#import "ios/chrome/test/earl_grey/test_switches.h"
#import "ios/chrome/test/providers/signin/fake_trusted_vault_client_backend.h"
#import "ios/public/provider/chrome/browser/lens/lens_api.h"
#import "ios/testing/open_url_context.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "ui/base/test/ios/ui_image_test_utils.h"

// Fake ChromeLensViewFinderController used when `kEnableFakeLensViewFinder` is
// passed.
@interface FakeChromeLensViewFinderController
    : UIViewController <ChromeLensViewFinderController>
@end

@implementation FakeChromeLensViewFinderController

- (void)setLensViewFinderDelegate:(id<ChromeLensViewFinderDelegate>)delegate {
}

- (void)buildCaptureInfrastructureForSelection {
}

- (void)buildCaptureInfrastructureForTranslate {
}

- (void)tearDownCaptureInfrastructure {
}

- (void)tearDownCaptureInfrastructureWithPlaceholder:(BOOL)showPlaceholder {
}

@end

// Subclass of `NSUserActivity` that allows mocking the `interaction` property
// for cold-start Siri shortcut intents in EarlGrey tests.
@interface TestSceneConnectionUserActivity : NSUserActivity
@property(nonatomic, strong) INInteraction* mockInteraction;
@end

@implementation TestSceneConnectionUserActivity
- (INInteraction*)interaction {
  return self.mockInteraction;
}
@end

namespace tests_hook {

bool DisableGeminiEligibilityCheck() {
  return true;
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
  // Performance tests may disable the discover feed by setting the
  // DISABLE_DISCOVER_FEED environment variable. Possible values
  // the variable may be set to are described in the apple documentation for
  // boolValue:
  // https://developer.apple.com/documentation/foundation/nsstring/1409420-boolvalue
  if ([[NSProcessInfo.processInfo.environment
          objectForKey:@"DISABLE_DISCOVER_FEED"] boolValue]) {
    return true;
  }
  return !base::CommandLine::ForCurrentProcess()->HasSwitch(
      switches::kEnableDiscoverFeed);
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
  // In EG tests, all promos are disabled unless explicitly activated by
  // `kEnableIPH`.
  return false;
}

std::unique_ptr<ProfileOAuth2TokenService> GetOverriddenTokenService(
    PrefService* user_prefs,
    std::unique_ptr<ProfileOAuth2TokenServiceDelegate> delegate) {
  // Do not fake account tracking and authentication services if the user has
  // requested a real identity manager.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          test_switches::kForceRealSystemIdentityManager)) {
    return nullptr;
  }
  std::unique_ptr<FakeProfileOAuth2TokenService> token_service =
      std::make_unique<FakeProfileOAuth2TokenService>(user_prefs,
                                                      std::move(delegate));
  // Posts auth token requests immediately on request instead of waiting for an
  // explicit `IssueTokenForScope` call.
  token_service->set_auto_post_fetch_response_on_message_loop(true);
  return token_service;
}

std::unique_ptr<GaiaAuthFetcher> CreateGaiaAuthFetcher(
    GaiaAuthConsumer* consumer,
    const gaia::GaiaSource& source,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    ProfileIOS& profile) {
  // TODO(crbug.com/589899904): Return a `FakeGaiaAuthFetcher` via
  // `FakeCookieMintingController`.
  return nullptr;
}

bool DisableFullscreenSigninPromo() {
  return !base::CommandLine::ForCurrentProcess()->HasSwitch(
      switches::kEnableFullscreenSigninPromo);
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
  return true;
}

bool ShouldLoadMinimalAppUI() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      test_switches::kLoadMinimalAppUI);
}

void LoadMinimalAppUI(UIWindow* window) {
  UIViewController* viewController = [[UIViewController alloc] init];
  viewController.view.backgroundColor = [UIColor darkGrayColor];
  UILabel* label = [[UILabel alloc] init];
  label.text = @"🫖";
  label.textAlignment = NSTextAlignmentCenter;
  label.textColor = [UIColor whiteColor];
  label.font = [UIFont boldSystemFontOfSize:80];
  label.translatesAutoresizingMaskIntoConstraints = NO;
  [viewController.view addSubview:label];
  [NSLayoutConstraint activateConstraints:@[
    [label.centerXAnchor
        constraintEqualToAnchor:viewController.view.centerXAnchor],
    [label.centerYAnchor
        constraintEqualToAnchor:viewController.view.centerYAnchor],
  ]];
  window.rootViewController = viewController;
  [window makeKeyAndVisible];
}

bool IsWindowSceneOnDuoCoverDisplay(UIWindowScene* scene) {
  // Unlike the internal provider, the Chromium provider always allows window
  // scene activation. Report when `scene` is on the cover display of a closed
  // iPhone Duo so that tests disallow activation like on the device.
  return IsDuoDevice() && IsDuoCoverDisplaySize(scene.screen.bounds.size);
}

policy::ConfigurationPolicyProvider* GetOverriddenPlatformPolicyProvider() {
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          "com.apple.configuration.managed")) {
    DVLOG(1) << "Policy data present in NSUserDefaults, not installing test "
                "platform provider";
    return nullptr;
  }
  return GetTestPlatformPolicyProvider();
}

bool SimulatePostDeviceRestore() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      test_switches::kSimulatePostDeviceRestore);
}

std::unique_ptr<SystemIdentityManager> CreateSystemIdentityManager() {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();

  if (command_line->HasSwitch(test_switches::kForceRealSystemIdentityManager)) {
    // By returning nullptr, we force ApplicationContext to use the provider to
    // create the SystemIdentityManager.
    return nullptr;
  }

  NSArray<id<SystemIdentity>>* identities = @[];
  if (command_line->HasSwitch(test_switches::kAddFakeIdentitiesAtStartup)) {
    const std::string command_line_value = command_line->GetSwitchValueASCII(
        test_switches::kAddFakeIdentitiesAtStartup);

    if (command_line_value.empty()) {
      // If no identities were passed via parameter, add a single fake identity.
      identities = [NSArray arrayWithObject:[FakeSystemIdentity fakeIdentity1]];
    } else {
      identities =
          [FakeSystemIdentity identitiesFromBase64String:command_line_value];
    }
  }

  return std::make_unique<FakeSystemIdentityManager>(identities);
}

std::unique_ptr<TrustedVaultClientBackend> CreateTrustedVaultClientBackend() {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(test_switches::kForceRealSystemIdentityManager)) {
    // By returning nullptr, we force ApplicationContext to use the provider to
    // create the FakeTrustedVaultClientBackend.
    return nullptr;
  }
  return std::make_unique<FakeTrustedVaultClientBackend>();
}

std::unique_ptr<tab_groups::TabGroupSyncService> CreateTabGroupSyncService(
    ProfileIOS& profile) {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();

  if (!command_line->HasSwitch(test_switches::kEnableFakeTabGroupSyncService)) {
    return nullptr;
  }

  syncer::DeviceInfoTracker* device_info_tracker =
      DeviceInfoSyncServiceFactory::GetForProfile(profile)
          ->GetDeviceInfoTracker();
  auto model = std::make_unique<tab_groups::SavedTabGroupModel>();
  auto* opt_guide = OptimizationGuideServiceFactory::GetForProfile(profile);
  auto* identity_manager = IdentityManagerFactory::GetForProfile(profile);
  std::unique_ptr<tab_groups::TabGroupSyncService> sync_service =
      tab_groups::test::CreateTabGroupSyncService(
          std::move(model), DataTypeStoreServiceFactory::GetForProfile(profile),
          profile.GetPrefs(), device_info_tracker, opt_guide, identity_manager);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile);

  std::unique_ptr<tab_groups::TabGroupLocalUpdateObserver>
      local_update_observer =
          std::make_unique<tab_groups::TabGroupLocalUpdateObserver>(
              browser_list, sync_service.get(),
              SessionRestorationServiceFactory::GetForProfile(profile));

  std::unique_ptr<tab_groups::IOSTabGroupSyncDelegate> delegate =
      std::make_unique<tab_groups::IOSTabGroupSyncDelegate>(
          browser_list, sync_service.get(), std::move(local_update_observer));
  sync_service->SetTabGroupSyncDelegate(std::move(delegate));

  return sync_service;
}

std::unique_ptr<commerce::ShoppingService> CreateShoppingService(
    ProfileIOS& profile) {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (!command_line->HasSwitch(test_switches::kMockShoppingService)) {
    return nullptr;
  }

  auto service =
      std::make_unique<testing::NiceMock<commerce::MockShoppingService>>();

  const std::vector<std::string> args = base::SplitString(
      command_line->GetSwitchValueASCII(test_switches::kMockShoppingService),
      ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  for (const std::string& value : args) {
    if (value == "is-eligible") {
      service->SetIsShoppingListEligible(true);
      continue;
    }

    if (value == "has-empty-price-tracked-bookmarks-results") {
      service->SetGetAllPriceTrackedBookmarksCallbackValue({});
      continue;
    }
    if (value == "has-empty-subscriptions-results") {
      service->SetGetAllSubscriptionsCallbackValue({});
      continue;
    }
  }

  return service;
}

std::unique_ptr<ExtensionService> CreateExtensionService(ProfileIOS& profile) {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (!command_line->HasSwitch(test_switches::kEnableFakeExtensionService)) {
    return nullptr;
  }
  return std::make_unique<FakeExtensionService>();
}

void DataSharingServiceHooks(
    data_sharing::DataSharingService* data_sharing_service) {
  auto preview_server_proxy =
      std::make_unique<data_sharing::MockPreviewServerProxy>();
  data_sharing_service->SetPreviewServerProxyForTesting(
      std::move(preview_server_proxy));
}

std::unique_ptr<ShareKitService> CreateShareKitService(
    data_sharing::DataSharingService* data_sharing_service,
    collaboration::CollaborationService* collaboration_service,
    tab_groups::TabGroupSyncService* sync_service,
    TabGroupService* tab_group_service) {
  return std::make_unique<TestShareKitService>(data_sharing_service,
                                               collaboration_service,
                                               sync_service, tab_group_service);
}

std::unique_ptr<password_manager::BulkLeakCheckServiceInterface>
GetOverriddenBulkLeakCheckService() {
  return std::make_unique<password_manager::FakeBulkLeakCheckService>();
}

std::unique_ptr<password_manager::RecipientsFetcher>
GetOverriddenRecipientsFetcher() {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();

  password_manager::FetchFamilyMembersRequestStatus status =
      password_manager::FetchFamilyMembersRequestStatus::kUnknown;
  if (command_line->HasSwitch(test_switches::kFamilyStatus)) {
    std::string command_line_value =
        command_line->GetSwitchValueASCII(test_switches::kFamilyStatus);
    int status_value = 0;
    if (base::StringToInt(command_line_value, &status_value)) {
      status = static_cast<password_manager::FetchFamilyMembersRequestStatus>(
          status_value);
    }
  }

  return std::make_unique<password_manager::FakeRecipientsFetcher>(status);
}

void AppendCommandLineSwitches(base::CommandLine* command_line) {
  chrome_test_util::InitializeFakeGCMServer(command_line);
}

void SetUpTestsIfPresent() {
  base::test::AllowCheckIsTestForTesting();
  chrome_test_util::StartFakeGCMServer();
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          test_switches::kEnableFakeUnexportableKeyProvider)) {
    client_certificates::SetAccessGroupHookForTesting(
        []() -> std::optional<std::string> {
          return "test.client_certificates.access_group";
        });
    static base::NoDestructor<crypto::ScopedFakeUnexportableKeyProvider>
        key_provider;
  }
}

void RunTestsIfPresent() {
  // No-op for Earl Grey.
}

void SignalAppLaunched() {
  // No-op for Earl Grey.
}

base::TimeDelta PasswordCheckMinimumDuration() {
  // No delays for eg tests.
  return base::Seconds(0);
}

std::unique_ptr<drive::DriveService> GetOverriddenDriveService() {
  return std::make_unique<drive::TestDriveService>();
}

std::unique_ptr<signin::AccountPreviewService>
GetOverriddenAccountPreviewService() {
  auto service = std::make_unique<signin::TestAccountPreviewService>();
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(
          test_switches::kPreferredAccountForSwitchingGaiaId)) {
    service->SetPreferredAccountForSwitching(
        signin::AccountPreviewService::AccountPreviewPreference{
            .gaia_id = GaiaId(command_line->GetSwitchValueASCII(
                test_switches::kPreferredAccountForSwitchingGaiaId)),
        });
  }
  return service;
}

feature_engagement::FeatureActivation FETDemoModeOverride() {
  if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
          test_switches::kEnableIPH)) {
    return feature_engagement::FeatureActivation::AllDisabled();
  }
  return feature_engagement::FeatureActivation(
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
          test_switches::kEnableIPH));
}

void DeleteFilesRecursively(NSString* directoryPath) {
  NSFileManager* fileManager = [NSFileManager defaultManager];
  NSError* error = nil;
  NSArray* contents = [fileManager contentsOfDirectoryAtPath:directoryPath
                                                       error:&error];
  for (NSString* itemName in contents) {
    NSString* itemPath =
        [directoryPath stringByAppendingPathComponent:itemName];
    BOOL isDirectory;
    if ([fileManager fileExistsAtPath:itemPath isDirectory:&isDirectory]) {
      if (isDirectory) {
        DeleteFilesRecursively(itemPath);
      } else {
        // Deleting files in /Library/Preferences seems to break
        // NSUserDefaults syncing. Just ignore the directory completely.
        if ([itemPath containsString:@"/Library/Preferences/"]) {
          continue;
        }
        if ([itemPath containsString:@"Saved Application State"]) {
          continue;
        }
        if (![fileManager removeItemAtPath:itemPath error:&error]) {
          NSLog(@"Error deleting file: %@", error.localizedDescription);
        }
      }
    }
  }
}

void WipeProfileIfRequested(base::span<const char* const> args) {
  static constexpr std::string_view kWipeArg = "-EGTestWipeProfile";
  if (!std::ranges::contains(args, kWipeArg)) {
    return;
  }

  DeleteFilesRecursively(
      [NSHomeDirectory() stringByAppendingPathComponent:@"Library"]);

  // Reset NSUserDefaults.
  [[NSUserDefaults standardUserDefaults]
      setPersistentDomain:[NSDictionary dictionary]
                  forName:[[NSBundle mainBundle] bundleIdentifier]];
  [[NSUserDefaults standardUserDefaults] synchronize];
}

base::TimeDelta
GetOverriddenDelayForRequestingTurningOnCredentialProviderExtension() {
  return base::Seconds(2);
}

base::TimeDelta GetSnackbarMessageDuration() {
  // Makes the snackbar duration longer for EGTests to make sure there is time
  // detect it, and avoid flakiness.
  return base::Seconds(30);
}

std::optional<base::TimeDelta> GetOverrideInfobarDuration() {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(test_switches::kUseDefaultInfobarDuration)) {
    return std::nullopt;
  }
  // Makes the infobar duration longer for EGTests to make sure there is time
  // detect it, and avoid flakiness.
  return base::Seconds(30);
}

std::optional<base::TimeDelta>
GetOverrideIgnoreEarlyTapsOnSuggestionsDuration() {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(
          test_switches::kOverrideIgnoreEarlyTapsOnSuggestionsDurationMs)) {
    const std::string value = command_line->GetSwitchValueASCII(
        test_switches::kOverrideIgnoreEarlyTapsOnSuggestionsDurationMs);
    if (value.empty()) {
      return std::nullopt;
    }
    int duration_ms = 0;
    CHECK(base::StringToInt(value, &duration_ms) && duration_ms >= 0)
        << "Invalid duration for "
        << test_switches::kOverrideIgnoreEarlyTapsOnSuggestionsDurationMs
        << ": " << value;
    return base::Milliseconds(duration_ms);
  }
  // No delays for EG tests by default.
  return base::TimeDelta();
}

UIImage* GetPHPickerViewControllerImage() {
  return ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(1000, 1000), UIColor.greenColor);
}

std::unique_ptr<AimEligibilityService> CreateAimEligibilityService(
    ProfileIOS& profile) {
  return MockIOSChromeAimEligibilityService::CreateTestingProfileService(
      profile);
}

std::unique_ptr<contextual_search::ContextualSearchService>
CreateContextualSearchService(ProfileIOS& profile) {
  return MockIOSContextualSearchService::CreateTestingProfileService(profile);
}

void InjectFakeTabsInBrowser(Browser* browser) {
  // No-op for internal EG2 tests.
}

id<ReauthenticationProtocol> GetFakeReauthenticationModule() {
  return [[FakeReauthenticationModule alloc] init];
}

UIViewController<ChromeLensViewFinderController>*
GetOverriddenLensViewFinderController() {
  if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
          test_switches::kEnableFakeLensViewFinder)) {
    return nil;
  }
  return [[FakeChromeLensViewFinderController alloc] init];
}

namespace {

std::optional<bool> g_pause_startup_at_background_stage;

// Returns the value of `--<switch_name>=<value>` from `NSProcessInfo`
// arguments, or `nil` if the switch is not present. Used during early startup
// before `base::CommandLine` is initialized.
NSString* GetSwitchValueFromProcessArguments(const char* switch_name) {
  NSString* prefix = [NSString stringWithFormat:@"--%s=", switch_name];
  for (NSString* arg in NSProcessInfo.processInfo.arguments) {
    if ([arg hasPrefix:prefix]) {
      return [arg substringFromIndex:prefix.length];
    }
  }
  return nil;
}

}  // namespace

bool ShouldPauseStartupAtBackgroundStage() {
  if (!g_pause_startup_at_background_stage.has_value()) {
    NSString* switch_string = [NSString
        stringWithFormat:@"--%s",
                         test_switches::kPauseStartupAtBackgroundStage];
    g_pause_startup_at_background_stage =
        [NSProcessInfo.processInfo.arguments containsObject:switch_string];
  }
  return *g_pause_startup_at_background_stage;
}

void UnpauseStartupAtBackgroundStage() {
  g_pause_startup_at_background_stage = false;
}

ChromeConnectionOptions* GetOverriddenConnectionOptions() {
  static bool g_connection_options_consumed = false;
  if (g_connection_options_consumed) {
    return nil;
  }
  g_connection_options_consumed = true;

  NSSet<UIOpenURLContext*>* url_contexts = nil;
  NSSet<NSUserActivity*>* user_activities = nil;
  UIApplicationShortcutItem* shortcut_item = nil;

  NSString* open_url_string =
      GetSwitchValueFromProcessArguments(test_switches::kTestOpenURLAtStartup);
  if (open_url_string.length > 0) {
    TestOpenURLContext* context = [[TestOpenURLContext alloc] init];
    context.URL = [NSURL URLWithString:open_url_string];
    url_contexts = [NSSet setWithObject:(UIOpenURLContext*)context];
  }

  NSString* activity_type = GetSwitchValueFromProcessArguments(
      test_switches::kTestUserActivityTypeAtStartup);
  if (activity_type.length > 0) {
    TestSceneConnectionUserActivity* activity =
        [[TestSceneConnectionUserActivity alloc]
            initWithActivityType:activity_type];
    NSString* activity_url_string = GetSwitchValueFromProcessArguments(
        test_switches::kTestUserActivityURLAtStartup);
    if (activity_url_string.length > 0) {
      activity.webpageURL = [NSURL URLWithString:activity_url_string];
    }
    Class intent_class = NSClassFromString(activity_type);
    if (intent_class) {
      INIntent* intent = [[intent_class alloc] init];
      if (activity_url_string.length > 0 &&
          [intent respondsToSelector:@selector(setUrl:)]) {
        NSArray<NSURL*>* urls = @[ [NSURL URLWithString:activity_url_string] ];
        [intent performSelector:@selector(setUrl:) withObject:urls];
      }
      activity.mockInteraction = [[INInteraction alloc] initWithIntent:intent
                                                              response:nil];
    }
    user_activities = [NSSet setWithObject:activity];
  }

  NSString* shortcut_type = GetSwitchValueFromProcessArguments(
      test_switches::kTestShortcutItemAtStartup);
  if (shortcut_type.length > 0) {
    shortcut_item =
        [[UIApplicationShortcutItem alloc] initWithType:shortcut_type
                                         localizedTitle:shortcut_type];
  }

  if (!user_activities && !url_contexts && !shortcut_item) {
    return nil;
  }

  return [[ChromeConnectionOptions alloc] initWithUserActivities:user_activities
                                                     URLContexts:url_contexts
                                                    shortcutItem:shortcut_item];
}

}  // namespace tests_hook
