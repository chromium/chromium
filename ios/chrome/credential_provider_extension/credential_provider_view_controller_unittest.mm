// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/credential_provider_view_controller.h"

#import <AuthenticationServices/AuthenticationServices.h>
#import <UIKit/UIKit.h>

#import <memory>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/check_op.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/ios/wait_util.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "components/password_manager/core/common/browser_assisted_login_type.h"
#import "components/sync/protocol/webauthn_credential_specifics.pb.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "components/webauthn/core/browser/passkey_model_utils.h"
#import "components/webauthn/ios/passkey_types.h"
#import "device/fido/public/fido_constants.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/app_group/app_group_metrics.h"
#import "ios/chrome/common/credential_provider/ASPasskeyCredentialIdentity+credential.h"
#import "ios/chrome/common/credential_provider/ASPasswordCredentialIdentity+credential.h"
#import "ios/chrome/common/credential_provider/archivable_credential+passkey.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"
#import "ios/chrome/common/credential_provider/archivable_credential_store.h"
#import "ios/chrome/common/credential_provider/archivable_credential_test_util.h"
#import "ios/chrome/common/credential_provider/constants.h"
#import "ios/chrome/common/credential_provider/multi_store_credential_store.h"
#import "ios/chrome/common/credential_provider/passkey_keychain_provider_bridge.h"
#import "ios/chrome/common/credential_provider/test/fake_passkey_keychain_provider.h"
#import "ios/chrome/common/credential_provider/ui/passkey_welcome_screen_view_controller.h"
#import "ios/chrome/common/credential_provider/user_defaults_credential_store.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"
#import "ios/chrome/common/ui/promo_style/promo_style_view_controller_delegate.h"
#import "ios/chrome/common/ui/reauthentication/fake_reauthentication_module.h"
#import "ios/chrome/credential_provider_extension/account_verification_provider.h"
#import "ios/chrome/credential_provider_extension/credential_provider_view_controller+Testing.h"
#import "ios/chrome/credential_provider_extension/generated_localized_strings.h"
#import "ios/chrome/credential_provider_extension/passkey_request_details.h"
#import "ios/chrome/credential_provider_extension/ui/consent_view_controller.h"
#import "ios/chrome/credential_provider_extension/ui/credential_details_view_controller.h"
#import "ios/chrome/credential_provider_extension/ui/credential_list_view_controller.h"
#import "ios/chrome/credential_provider_extension/ui/generic_error_view_controller.h"
#import "ios/chrome/credential_provider_extension/ui/multi_profile_passkey_creation_view_controller.h"
#import "ios/chrome/credential_provider_extension/ui/passkey_error_alert_view_controller.h"
#import "ios/chrome/credential_provider_extension/ui/stale_credentials_view_controller.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

// Fake implementation of `AccountVerificationProvider` for testing user
// validation.
@interface FakeAccountVerificationProvider
    : NSObject <AccountVerificationProvider>

// Whether the validated account should be considered valid.
@property(nonatomic, assign) BOOL isValid;

// When `YES`, `validateValidationID:completionHandler:` stores completion
// handlers instead of invoking them immediately.
@property(nonatomic, assign) BOOL deferValidation;

// Completes the oldest deferred validation handler with `isValid`.
- (void)completeOldestValidationWithResult:(BOOL)isValid;

@end

@implementation FakeAccountVerificationProvider {
  // FIFO queue of deferred validation completion handlers when
  // `deferValidation` is `YES`.
  NSMutableArray<void (^)(BOOL, NSError*)>* _pendingValidationHandlers;
}

- (instancetype)init {
  self = [super init];
  if (self) {
    _pendingValidationHandlers = [[NSMutableArray alloc] init];
  }
  return self;
}

- (void)validationIDForAccountID:(NSString*)accountID
               completionHandler:
                   (void (^)(NSString*, NSError*))completionHandler {
  if (completionHandler) {
    completionHandler(accountID, nil);
  }
}

- (void)validateValidationID:(NSString*)validationID
           completionHandler:(void (^)(BOOL, NSError*))handler {
  if (!handler) {
    return;
  }
  if (self.deferValidation) {
    [_pendingValidationHandlers addObject:[handler copy]];
    return;
  }
  handler(self.isValid, nil);
}

- (void)completeOldestValidationWithResult:(BOOL)isValid {
  CHECK_GT(_pendingValidationHandlers.count, 0u);
  void (^handler)(BOOL, NSError*) = _pendingValidationHandlers.firstObject;
  [_pendingValidationHandlers removeObjectAtIndex:0];
  handler(isValid, nil);
}

@end

// Subclass of `CredentialProviderViewController` that exposes a controllable
// `extensionContext` and executes view controller presentations synchronously
// without animation in unit tests.
@interface TestCredentialProviderViewController
    : CredentialProviderViewController

// Mock `ASCredentialProviderExtensionContext` returned by `extensionContext`.
@property(nonatomic, strong) id mockExtensionContext;

// Optional callback invoked when `presentViewController:animated:completion:`
// is called.
@property(nonatomic, copy) void (^onPresentViewController)(UIViewController*);

// Optional callback invoked when `presentViewController:animated:completion:`
// finishes its transition.
@property(nonatomic, copy) ProceduralBlock onPresentationDidComplete;

// Whether `dismissViewControllerAnimated:completion:` was called.
@property(nonatomic, assign) BOOL didDismissViewController;

@end

@implementation TestCredentialProviderViewController

- (ASCredentialProviderExtensionContext*)extensionContext {
  return self.mockExtensionContext;
}

- (void)presentViewController:(UIViewController*)viewControllerToPresent
                     animated:(BOOL)flag
                   completion:(void (^)(void))completion {
  ProceduralBlock onPresentationDidComplete = self.onPresentationDidComplete;
  [super presentViewController:viewControllerToPresent
                      animated:NO
                    completion:^{
                      if (completion) {
                        completion();
                      }
                      if (onPresentationDidComplete) {
                        onPresentationDidComplete();
                      }
                    }];
  if (self.onPresentViewController) {
    self.onPresentViewController(viewControllerToPresent);
  }
}

- (void)dismissViewControllerAnimated:(BOOL)flag
                           completion:(void (^)(void))completion {
  self.didDismissViewController = YES;
  [super dismissViewControllerAnimated:NO completion:completion];
}

@end

namespace {

using ::app_group::GetGroupUserDefaults;
using ::app_group::HistogramCountKey;
using ::base::SysNSStringToUTF8;
using ::base::Time;
using ::base::apple::ObjCCast;
using ::base::test::TestFuture;
using ::password_manager::metrics_util::BrowserAssistedLoginType;
using ::webauthn::PasskeyWelcomeScreenPurpose;

constexpr int kPasskeyBucket = static_cast<int>(
    BrowserAssistedLoginType::kPasskeyStoredInGPMFacilitatedThroughIOSUI);
constexpr NSInteger kSupportedAlgorithm = -7;
constexpr NSInteger kSupportedEs384Algorithm = -35;
constexpr NSInteger kUnsupportedAlgorithm = 0;
constexpr size_t kWindowSize = 500;

NSString* const kTestUserDefaultsKey = @"UserDefaultsCredentialStoreTestKey";
NSString* const kTestServiceIdentifier = @"https://example.com";
NSString* const kTestNewUsername = @"newUser";
NSString* const kTestPassword = @"password123";
NSString* const kTestPasswordRecordIdentifier = @"passwordRecordIdentifier";
NSString* const kTestFallbackGaia = @"fallbackGaia456";
NSString* const kTestEmail = @"user@example.com";
NSString* const kTestManagedUserId = @"managedUser123";
NSString* const kBrowserAssistedLoginHistogram =
    @"PasswordManager.BrowserAssistedLogin.Type";

constexpr std::string_view kTestSignature = "sig";
constexpr std::string_view kTestClientDataHash = "hash";
constexpr std::string_view kTestAuthenticatorData = "auth";

// Subclass of `FakePasskeyKeychainProvider` that can defer `FetchKeys()`
// callbacks so tests can exercise races while a trusted vault key fetch is in
// flight.
class DeferredPasskeyKeychainProvider : public FakePasskeyKeychainProvider {
 public:
  using FakePasskeyKeychainProvider::FakePasskeyKeychainProvider;

  // Controls whether `FetchKeys()` stores its callback instead of invoking it
  // synchronously.
  void SetDeferFetchKeys(bool defer) { defer_fetch_keys_ = defer; }

  // Invokes the deferred `FetchKeys()` callback with `keys` and `error`.
  void CompletePendingFetchKeys(
      std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys,
      NSError* error) {
    CHECK(pending_fetch_keys_callback_);
    std::move(pending_fetch_keys_callback_).Run(std::move(keys), error);
  }

  // PasskeyKeychainProvider:
  void FetchKeys(NSString* gaia,
                 webauthn::ReauthenticatePurpose purpose,
                 webauthn::KeysWithVersionsFetchedCallback callback) override {
    if (defer_fetch_keys_) {
      CHECK(!pending_fetch_keys_callback_);
      pending_fetch_keys_callback_ = std::move(callback);
      return;
    }
    FakePasskeyKeychainProvider::FetchKeys(gaia, purpose, std::move(callback));
  }

 private:
  // When true, `FetchKeys()` stores its callback instead of invoking it.
  bool defer_fetch_keys_ = false;
  // Deferred `FetchKeys()` completion callback waiting to be invoked.
  webauthn::KeysWithVersionsFetchedCallback pending_fetch_keys_callback_;
};

// Returns the first `UIActivityIndicatorView` direct subview of `root_view`, or
// `nil` if none is attached.
UIActivityIndicatorView* FindActivityIndicatorView(UIView* root_view) {
  for (UIView* subview in root_view.subviews) {
    if (UIActivityIndicatorView* indicator =
            ObjCCast<UIActivityIndicatorView>(subview)) {
      return indicator;
    }
  }
  return nil;
}

// Spins the run loop until `weak_object` is deallocated or a timeout is
// reached. UIKit may defer releasing dismissed or popped view controllers
// (e.g. via transition contexts or autorelease pools) until the next run loop
// turn, so deallocation can't be asserted synchronously. Returns whether
// `weak_object` was deallocated before the timeout.
bool WaitForDeallocation(__weak id weak_object) {
  return base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^BOOL {
        return weak_object == nil;
      });
}

NSURL* TestStorageFileURL() {
  return [[NSURL fileURLWithPath:NSTemporaryDirectory()]
      URLByAppendingPathComponent:@"credentials"];
}

// Returns a valid 32-byte trusted vault key and version for tests.
trusted_vault::TrustedVaultKeyAndVersion GetTestTrustedVaultKey() {
  return trusted_vault::TrustedVaultKeyAndVersion(
      std::vector<uint8_t>{1, 2, 3, 4, 1, 2, 3, 4, 1, 2, 3, 4, 1, 2, 3, 4,
                           1, 2, 3, 4, 1, 2, 3, 4, 1, 2, 3, 4, 1, 2, 3, 4},
      /*version=*/1);
}

// Creates a passkey `ArchivableCredential` with valid encrypted secrets using
// `GetTestTrustedVaultKey()` so assertion signing succeeds.
ArchivableCredential* TestEncryptedPasskeyCredential() {
  std::vector<uint8_t> user_id(kDefaultUserId.begin(), kDefaultUserId.end());
  webauthn::PasskeyModel::UserEntity user_entity(
      user_id, SysNSStringToUTF8(kDefaultUsername),
      SysNSStringToUTF8(kDefaultUserDisplayName));
  auto generated_passkey =
      webauthn::passkey_model_utils::GeneratePasskeyAndEncryptSecrets(
          SysNSStringToUTF8(kDefaultRpId), user_entity,
          GetTestTrustedVaultKey(),
          /*device_authorization_key=*/std::nullopt,
          /*extension_input_data=*/{}, /*extension_output_data=*/nullptr,
          device::CoseAlgorithmIdentifier::kEs256);
  return [[ArchivableCredential alloc] initWithFavicon:kDefaultFavicon
                                                  gaia:kDefaultGaia
                                               passkey:generated_passkey.first];
}

// Creates a password `ArchivableCredential` with static test fields and a
// recent `lastUsedTime`.
ArchivableCredential* TestPasswordCredential(NSString* gaia = kDefaultGaia) {
  int64_t recent_time = Time::Now().ToDeltaSinceWindowsEpoch().InMicroseconds();
  return [[ArchivableCredential alloc]
               initWithFavicon:kDefaultFavicon
                          gaia:gaia
                      password:kTestPassword
                          rank:1
              recordIdentifier:kTestPasswordRecordIdentifier
             serviceIdentifier:kTestServiceIdentifier
                   serviceName:kDefaultRpId
      registryControlledDomain:kDefaultRpId
                      username:kDefaultUsername
                          note:nil
                  lastUsedTime:recent_time];
}

// Creates an `ASPasswordCredentialRequest` for `credential`.
ASPasswordCredentialRequest* CreatePasswordRequest(id<Credential> credential) {
  ASPasswordCredentialIdentity* identity =
      [[ASPasswordCredentialIdentity alloc] cr_initWithCredential:credential];
  return [ASPasswordCredentialRequest requestWithCredentialIdentity:identity];
}

// Creates an `ASPasskeyCredentialRequest` for `credential`.
ASPasskeyCredentialRequest* CreatePasskeyRequest(
    id<Credential> credential,
    ASAuthorizationPublicKeyCredentialUserVerificationPreference uv_preference =
        ASAuthorizationPublicKeyCredentialUserVerificationPreferenceDiscouraged,
    NSArray<NSNumber*>* algorithms = @[ @(kSupportedAlgorithm) ]) {
  ASPasskeyCredentialIdentity* identity =
      [[ASPasskeyCredentialIdentity alloc] cr_initWithCredential:credential];
  return [ASPasskeyCredentialRequest
      requestWithCredentialIdentity:identity
                     clientDataHash:TestDataFromString(kTestClientDataHash)
         userVerificationPreference:uv_preference
                supportedAlgorithms:algorithms];
}

// Configures `NSUserDefaults` with all settings required for eligible passkey
// creation.
void ConfigureEligiblePasskeyCreationDefaults(
    BOOL automatic_passkey_upgrade_enabled = YES,
    BOOL multi_profile_enabled = NO) {
  NSUserDefaults* user_defaults = GetGroupUserDefaults();
  [user_defaults setObject:kDefaultGaia
                    forKey:AppGroupUserDefaultsCredentialProviderUserID()];
  [user_defaults setObject:kTestEmail
                    forKey:AppGroupUserDefaultsCredentialProviderUserEmail()];
  [user_defaults
      setObject:@YES
         forKey:AppGroupUserDefaultsCredentialProviderSavingPasskeysEnabled()];
  [user_defaults
      setObject:@YES
         forKey:AppGroupUserDefaultsCredentialProviderSavingPasswordsEnabled()];
  [user_defaults
      setBool:NO
       forKey:AppGroupUserDefaultsCredentialProviderSavingPasswordsManaged()];
  [user_defaults
      setBool:YES
       forKey:AppGroupUserDefaultsCredentialProviderPasswordSyncSetting()];
  [user_defaults
      setBool:automatic_passkey_upgrade_enabled
       forKey:
           AppGroupUserDefaulsCredentialProviderAutomaticPasskeyUpgradeEnabled()];
  [user_defaults
      setBool:multi_profile_enabled
       forKey:AppGroupUserDefaultsCredentialProviderMultiProfileSetting()];
}

// Cleans up temporary files and shared `NSUserDefaults` keys modified by
// tests.
void CleanStorage() {
  [[NSFileManager defaultManager] removeItemAtURL:TestStorageFileURL()
                                            error:nil];
  NSUserDefaults* user_defaults = GetGroupUserDefaults();
  [user_defaults removeObjectForKey:kTestUserDefaultsKey];
  [user_defaults
      removeObjectForKey:AppGroupUserDefaultsCredentialProviderUserID()];
  [user_defaults
      removeObjectForKey:AppGroupUserDefaultsCredentialProviderUserEmail()];
  [user_defaults
      removeObjectForKey:AppGroupUserDefaultsCredentialProviderManagedUserID()];
  [user_defaults removeObjectForKey:
                     AppGroupUserDefaultsCredentialProviderNewCredentials()];
  [user_defaults
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderMultiProfileSetting()];
  [user_defaults
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderSavingPasswordsEnabled()];
  [user_defaults
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderSavingPasswordsManaged()];
  [user_defaults
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderSavingPasskeysEnabled()];
  [user_defaults
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderPasswordSyncSetting()];
  [user_defaults
      removeObjectForKey:
          AppGroupUserDefaulsCredentialProviderAutomaticPasskeyUpgradeEnabled()];
  [user_defaults
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderPasskeyP384CreateEnabled()];
  [user_defaults
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderPasskeyP384AssertEnabled()];
  [user_defaults
      removeObjectForKey:HistogramCountKey(kBrowserAssistedLoginHistogram,
                                           kPasskeyBucket)];
  [user_defaults
      removeObjectForKey:app_group::kCredentialExtensionQuickPasswordUseCount];
  [user_defaults
      removeObjectForKey:app_group::kCredentialExtensionQuickPasskeyUseCount];
}

class CredentialProviderViewControllerTest : public PlatformTest {
 protected:
  CredentialProviderViewControllerTest() {
    CleanStorage();

    controller_ = [[TestCredentialProviderViewController alloc] init];
    mock_extension_context_ =
        OCMClassMock([ASCredentialProviderExtensionContext class]);
    controller_.mockExtensionContext = mock_extension_context_;

    OCMStub([mock_extension_context_ cancelRequestWithError:[OCMArg any]])
        .andDo(^(NSInvocation* invocation) {
          void* ptr = nullptr;
          [invocation getArgument:&ptr atIndex:2];
          cancel_error_future_.SetValue((__bridge NSError*)ptr);
        });
    OCMStub([mock_extension_context_
                completeRequestWithSelectedCredential:[OCMArg any]
                                    completionHandler:[OCMArg any]])
        .andDo(^(NSInvocation* invocation) {
          void* ptr = nullptr;
          [invocation getArgument:&ptr atIndex:2];
          completed_password_future_.SetValue(
              (__bridge ASPasswordCredential*)ptr);
        });
    OCMStub(
        [mock_extension_context_
            completeAssertionRequestWithSelectedPasskeyCredential:[OCMArg any]
                                                completionHandler:[OCMArg any]])
        .andDo(^(NSInvocation* invocation) {
          void* ptr = nullptr;
          [invocation getArgument:&ptr atIndex:2];
          completed_assertion_future_.SetValue(
              (__bridge ASPasskeyAssertionCredential*)ptr);
        });
    OCMStub(
        [mock_extension_context_
            completeRegistrationRequestWithSelectedPasskeyCredential:[OCMArg
                                                                         any]
                                                   completionHandler:[OCMArg
                                                                         any]])
        .andDo(^(NSInvocation* invocation) {
          void* ptr = nullptr;
          [invocation getArgument:&ptr atIndex:2];
          completed_registration_future_.SetValue(
              (__bridge ASPasskeyRegistrationCredential*)ptr);
        });
    OCMStub([mock_extension_context_ completeExtensionConfigurationRequest])
        .andDo(^(NSInvocation* invocation) {
          completed_configuration_future_.SetValue(true);
        });
    OCMStub([mock_extension_context_
                completeRequestWithTextToInsert:[OCMArg any]
                              completionHandler:[OCMArg any]])
        .andDo(base::CallbackToBlock(
            base::BindRepeating(&CredentialProviderViewControllerTest::
                                    OnCompleteRequestWithTextToInsert,
                                weak_ptr_factory_.GetWeakPtr())));
    controller_.onPresentViewController = ^(UIViewController* presented) {
      if (!presented_vc_future_.IsReady()) {
        presented_vc_future_.SetValue(presented);
      }
    };

    fake_reauth_module_ = [[FakeReauthenticationModule alloc] init];
    fake_reauth_module_.shouldSkipReAuth = YES;
    fake_reauth_module_.expectedResult = ReauthenticationResult::kSuccess;
    controller_.reauthenticationModule = fake_reauth_module_;

    fake_account_verificator_ = [[FakeAccountVerificationProvider alloc] init];
    fake_account_verificator_.isValid = YES;
    controller_.accountVerificator = fake_account_verificator_;

    auto fake_provider = std::make_unique<DeferredPasskeyKeychainProvider>(
        std::vector<trusted_vault::TrustedVaultKeyAndVersion>{
            GetTestTrustedVaultKey()});
    fake_keychain_provider_ = fake_provider.get();
    PasskeyKeychainProviderBridge* bridge =
        [[PasskeyKeychainProviderBridge alloc]
            initWithPasskeyKeychainProvider:std::move(fake_provider)];
    bridge.delegate = controller_;
    controller_.passkeyKeychainProviderBridge = bridge;
    CreateStoreWithCredentials(@[]);
  }

  ~CredentialProviderViewControllerTest() override {
    // `controller_` may outlive this fixture (UIKit can defer releasing view
    // controllers involved in presentation transitions), so detach it from
    // everything that references this fixture. Otherwise, a stale controller
    // could still observe `NSExtensionHostDidEnterBackgroundNotification`
    // posted by a later test and invoke `mock_extension_context_` stubs that
    // capture the destroyed fixture's `TestFuture`s.
    [[NSNotificationCenter defaultCenter] removeObserver:controller_];
    controller_.onPresentViewController = nil;
    controller_.onPresentationDidComplete = nil;
    controller_.mockExtensionContext = nil;
    [mock_extension_context_ stopMocking];
    window_.rootViewController = nil;
    window_.hidden = YES;
    CleanStorage();
  }

  // Attaches `controller_` as the root view controller of a visible `UIWindow`.
  void AttachControllerToWindow() {
    window_ = [[UIWindow alloc]
        initWithFrame:CGRectMake(0, 0, kWindowSize, kWindowSize)];
    window_.rootViewController = controller_;
    [window_ makeKeyAndVisible];
    [controller_ loadViewIfNeeded];
  }

  // Starts a passkey assertion requiring user verification with `CheckEnrolled`
  // held, leaving `controller_` with `userVerificationStatus` set to
  // `kRequired`.
  void SetUserVerificationRequired() {
    fake_keychain_provider_->SetHoldCheckEnrolled(true);
    ArchivableCredential* passkey = TestEncryptedPasskeyCredential();
    ASPasskeyCredentialRequest* request = CreatePasskeyRequest(
        passkey,
        ASAuthorizationPublicKeyCredentialUserVerificationPreferenceRequired);
    PasskeyRequestDetails* details =
        [[PasskeyRequestDetails alloc] initWithRequest:request
                      isBiometricAuthenticationEnabled:YES
                                   isConditionalCreate:NO];
    [controller_ userSelectedPasskey:passkey passkeyRequestDetails:details];
  }

  // Creates a `MultiStoreCredentialStore` populated with `credentials` and
  // assigns it to `controller_.credentialStore`.
  void CreateStoreWithCredentials(NSArray<id<Credential>>* credentials) {
    UserDefaultsCredentialStore* user_defaults_store =
        [[UserDefaultsCredentialStore alloc]
            initWithUserDefaults:GetGroupUserDefaults()
                             key:kTestUserDefaultsKey];
    ArchivableCredentialStore* archivable_store =
        [[ArchivableCredentialStore alloc]
            initWithFileURL:TestStorageFileURL()];

    for (id<Credential> credential : credentials) {
      [archivable_store addOrUpdateCredential:credential];
    }
    TestFuture<NSError*> save_future;
    [archivable_store saveDataWithCompletion:base::CallbackToBlock(
                                                 save_future.GetCallback())];
    EXPECT_TRUE(save_future.Wait());

    credential_store_ = [[MultiStoreCredentialStore alloc]
        initWithStores:@[ user_defaults_store, archivable_store ]];
    controller_.credentialStore = credential_store_;
  }

  // Presents `MultiProfilePasskeyCreationViewController` for a passkey
  // registration request, waits for its presentation transition to complete,
  // and returns its navigation controller.
  UINavigationController* PresentMultiProfilePasskeyPrompt(
      bool require_user_verification = false) {
    AttachControllerToWindow();
    base::RunLoop().RunUntilIdle();

    __block BOOL presentation_completed = NO;
    controller_.onPresentationDidComplete = ^{
      presentation_completed = YES;
    };
    ASAuthorizationPublicKeyCredentialUserVerificationPreference uv_preference =
        require_user_verification
            ? ASAuthorizationPublicKeyCredentialUserVerificationPreferenceRequired
            : ASAuthorizationPublicKeyCredentialUserVerificationPreferenceDiscouraged;
    [controller_
        prepareInterfaceForPasskeyRegistration:CreatePasskeyRequest(
                                                   TestPasskeyCredential(),
                                                   uv_preference)];
    bool presented = base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout,
        /*run_message_loop=*/true, ^BOOL {
          UINavigationController* presented_navigation_controller =
              ObjCCast<UINavigationController>(
                  controller_.presentedViewController);
          return presentation_completed &&
                 presented_navigation_controller.view.window != nil &&
                 !presented_navigation_controller.beingPresented &&
                 !presented_navigation_controller.transitionCoordinator;
        });
    controller_.onPresentationDidComplete = nil;
    if (!presented) {
      return nil;
    }

    UINavigationController* navigation_controller =
        ObjCCast<UINavigationController>(controller_.presentedViewController);
    MultiProfilePasskeyCreationViewController* prompt_view_controller =
        ObjCCast<MultiProfilePasskeyCreationViewController>(
            navigation_controller.topViewController);
    if (!prompt_view_controller ||
        navigation_controller.viewControllers.count != 1u) {
      return nil;
    }
    [prompt_view_controller loadViewIfNeeded];
    return navigation_controller;
  }

  // Waits for `PasskeyWelcomeScreenViewController` to become the sole settled
  // view controller on `navigation_controller` and returns it.
  PasskeyWelcomeScreenViewController* WaitForPasskeyWelcomeScreen(
      UINavigationController* navigation_controller) {
    if (!base::test::ios::WaitUntilConditionOrTimeout(
            base::test::ios::kWaitForUIElementTimeout,
            /*run_message_loop=*/true, ^BOOL {
              UIViewController* top_view_controller =
                  navigation_controller.topViewController;
              return [top_view_controller
                         isKindOfClass:[PasskeyWelcomeScreenViewController
                                           class]] &&
                     navigation_controller.visibleViewController ==
                         top_view_controller &&
                     navigation_controller.viewControllers.count == 1u &&
                     !navigation_controller.beingPresented &&
                     !navigation_controller.transitionCoordinator;
            })) {
      return nil;
    }
    PasskeyWelcomeScreenViewController* welcome_screen_view_controller =
        ObjCCast<PasskeyWelcomeScreenViewController>(
            navigation_controller.topViewController);
    [welcome_screen_view_controller loadViewIfNeeded];
    return welcome_screen_view_controller;
  }

  // Handles `-completeRequestWithTextToInsert:completionHandler:` invocations
  // on `mock_extension_context_`.
  void OnCompleteRequestWithTextToInsert(NSInvocation* invocation) {
    void* ptr = nullptr;
    [invocation getArgument:&ptr atIndex:2];
    completed_text_to_insert_future_.SetValue((__bridge NSString*)ptr);
  }

  // Drains pending callbacks enqueued on GCD's main queue and the Chromium task
  // runner. Extension code (`validateUserWithCompletion:`) dispatches callbacks
  // asynchronously via `dispatch_get_main_queue()` because app extensions do
  // not run a Chromium `SequencedTaskRunner`, so a GCD main-queue barrier is
  // required for FIFO ordering before draining the current task sequence.
  void DrainMainQueue() {
    TestFuture<void> main_queue_drained;
    dispatch_async(dispatch_get_main_queue(),
                   base::CallbackToBlock(main_queue_drained.GetCallback()));
    ASSERT_TRUE(main_queue_drained.Wait());
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI,
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  UIWindow* window_;
  TestCredentialProviderViewController* controller_;
  id mock_extension_context_;
  FakeReauthenticationModule* fake_reauth_module_;
  FakeAccountVerificationProvider* fake_account_verificator_;
  raw_ptr<DeferredPasskeyKeychainProvider> fake_keychain_provider_ = nullptr;
  id<CredentialStore> credential_store_;

  TestFuture<NSError*> cancel_error_future_;
  TestFuture<ASPasswordCredential*> completed_password_future_;
  TestFuture<ASPasskeyAssertionCredential*> completed_assertion_future_;
  TestFuture<ASPasskeyRegistrationCredential*> completed_registration_future_;
  TestFuture<bool> completed_configuration_future_;
  TestFuture<NSString*> completed_text_to_insert_future_;
  TestFuture<UIViewController*> presented_vc_future_;
  TestFuture<BOOL> uv_future_;
  base::WeakPtrFactory<CredentialProviderViewControllerTest> weak_ptr_factory_{
      this};
};

// Test that reporting an unknown public key credential marks the matching
// credential as hidden and records `hiddenTime`.
TEST_F(CredentialProviderViewControllerTest, MarksUnknownCredentialHidden) {
  CreateStoreWithCredentials(@[ TestPasskeyCredential() ]);

  ASSERT_EQ(credential_store_.credentials.count, 1u);
  EXPECT_FALSE(credential_store_.credentials[0].hidden);
  EXPECT_EQ(credential_store_.credentials[0].hiddenTime, 0);

  [controller_
      reportUnknownPublicKeyCredentialForRelyingParty:kDefaultRpId
                                         credentialID:
                                             TestDataFromString(
                                                 kDefaultCredentialId)];
  ASSERT_EQ(credential_store_.credentials.count, 1u);
  EXPECT_TRUE(credential_store_.credentials[0].hidden);
  EXPECT_EQ(credential_store_.credentials[0].hiddenTime,
            Time::Now().InMillisecondsSinceUnixEpoch());
}

// Test that reporting a username update is ignored when the credential was
// previously edited by the user.
TEST_F(CredentialProviderViewControllerTest,
       IgnoresUsernameUpdateForCredentialEditedByUser) {
  CreateStoreWithCredentials(@[ TestPasskeyCredential(
      TestPasskeyCredentialOverrides{.edited_by_user = YES}) ]);

  ASSERT_EQ(credential_store_.credentials.count, 1u);
  EXPECT_NSEQ(credential_store_.credentials[0].username, kDefaultUsername);

  [controller_
      reportPublicKeyCredentialUpdateForRelyingParty:kDefaultRpId
                                          userHandle:TestDataFromString(
                                                         kDefaultUserId)
                                             newName:kTestNewUsername];
  ASSERT_EQ(credential_store_.credentials.count, 1u);
  EXPECT_NSEQ(credential_store_.credentials[0].username, kDefaultUsername);
}

// Test that reporting a username update modifies the credential's `username`
// when it was not edited by the user.
TEST_F(CredentialProviderViewControllerTest, UpdatesCredentialUsername) {
  CreateStoreWithCredentials(@[ TestPasskeyCredential() ]);

  ASSERT_EQ(credential_store_.credentials.count, 1u);
  EXPECT_NSEQ(credential_store_.credentials[0].username, kDefaultUsername);

  [controller_
      reportPublicKeyCredentialUpdateForRelyingParty:kDefaultRpId
                                          userHandle:TestDataFromString(
                                                         kDefaultUserId)
                                             newName:kTestNewUsername];
  ASSERT_EQ(credential_store_.credentials.count, 1u);
  EXPECT_NSEQ(credential_store_.credentials[0].username, kTestNewUsername);
}

// Test that reporting an accepted credentials list that excludes a credential
// marks that credential as hidden.
TEST_F(CredentialProviderViewControllerTest,
       MarksCredentialNotPresentOnAcceptedListAsHidden) {
  CreateStoreWithCredentials(@[ TestPasskeyCredential() ]);

  ASSERT_EQ(credential_store_.credentials.count, 1u);
  EXPECT_FALSE(credential_store_.credentials[0].hidden);

  [controller_
      reportAllAcceptedPublicKeyCredentialsForRelyingParty:kDefaultRpId
                                                userHandle:TestDataFromString(
                                                               kDefaultUserId)
                                     acceptedCredentialIDs:@[]];
  ASSERT_EQ(credential_store_.credentials.count, 1u);
  EXPECT_TRUE(credential_store_.credentials[0].hidden);
  EXPECT_EQ(credential_store_.credentials[0].hiddenTime,
            Time::Now().InMillisecondsSinceUnixEpoch());
}

// Test that a hidden credential is restored when its ID is included in the
// accepted credentials list.
TEST_F(CredentialProviderViewControllerTest, HiddenCredentialRestored) {
  CreateStoreWithCredentials(@[ TestPasskeyCredential() ]);

  ASSERT_EQ(credential_store_.credentials.count, 1u);
  EXPECT_FALSE(credential_store_.credentials[0].hidden);

  // Mark the credential as unknown, it should be hidden.
  [controller_
      reportUnknownPublicKeyCredentialForRelyingParty:kDefaultRpId
                                         credentialID:
                                             TestDataFromString(
                                                 kDefaultCredentialId)];
  ASSERT_EQ(credential_store_.credentials.count, 1u);
  EXPECT_TRUE(credential_store_.credentials[0].hidden);

  // After restoring, it shouldn't be hidden anymore.
  [controller_
      reportAllAcceptedPublicKeyCredentialsForRelyingParty:kDefaultRpId
                                                userHandle:TestDataFromString(
                                                               kDefaultUserId)
                                     acceptedCredentialIDs:@[
                                       TestDataFromString(kDefaultCredentialId)
                                     ]];
  ASSERT_EQ(credential_store_.credentials.count, 1u);
  EXPECT_FALSE(credential_store_.credentials[0].hidden);
  EXPECT_EQ(credential_store_.credentials[0].hiddenTime, 0);
}

// Test that completing a passkey assertion records the browser-assisted login
// metric.
TEST_F(CredentialProviderViewControllerTest,
       PasskeyAssertionRecordsBrowserAssistedLoginMetric) {
  NSUserDefaults* user_defaults = GetGroupUserDefaults();
  NSString* key =
      HistogramCountKey(kBrowserAssistedLoginHistogram, kPasskeyBucket);
  EXPECT_EQ([user_defaults integerForKey:key], 0);

  ASPasskeyAssertionCredential* credential = [ASPasskeyAssertionCredential
      credentialWithUserHandle:TestDataFromString(kDefaultUserId)
                  relyingParty:kDefaultRpId
                     signature:TestDataFromString(kTestSignature)
                clientDataHash:TestDataFromString(kTestClientDataHash)
             authenticatorData:TestDataFromString(kTestAuthenticatorData)
                  credentialID:TestDataFromString(kDefaultCredentialId)];
  [controller_ userSelectedPasskey:credential];

  EXPECT_EQ([user_defaults integerForKey:key], 1);
  ASSERT_TRUE(completed_assertion_future_.Wait());
  EXPECT_EQ(completed_assertion_future_.Get(), credential);
}

// Test that a nil passkey assertion fails with
// `ASExtensionErrorCodeCredentialIdentityNotFound` and does not record the
// browser-assisted login metric.
TEST_F(CredentialProviderViewControllerTest,
       PasskeyAssertionFailureDoesNotRecordBrowserAssistedLoginMetric) {
  NSUserDefaults* user_defaults = GetGroupUserDefaults();
  NSString* key =
      HistogramCountKey(kBrowserAssistedLoginHistogram, kPasskeyBucket);
  EXPECT_EQ([user_defaults integerForKey:key], 0);

  [controller_ userSelectedPasskey:nil];
  EXPECT_EQ([user_defaults integerForKey:key], 0);
  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code,
            ASExtensionErrorCodeCredentialIdentityNotFound);
}

// Test that `userSelectedPassword:` completes the extension request with the
// selected password credential.
TEST_F(CredentialProviderViewControllerTest,
       UserSelectedPasswordCompletesRequest) {
  ASPasswordCredential* credential =
      [ASPasswordCredential credentialWithUser:kDefaultUsername
                                      password:kTestPassword];
  [controller_ userSelectedPassword:credential];

  ASSERT_TRUE(completed_password_future_.Wait());
  EXPECT_EQ(completed_password_future_.Get(), credential);
}

// Test that `userSelectedPasskey:passkeyRequestDetails:` fetches trusted vault
// keys, signs the passkey assertion, and completes the request.
TEST_F(CredentialProviderViewControllerTest,
       UserSelectedPasskeyWithRequestDetailsCompletesAssertion) {
  ArchivableCredential* passkey = TestEncryptedPasskeyCredential();
  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(passkey);
  PasskeyRequestDetails* details =
      [[PasskeyRequestDetails alloc] initWithRequest:request
                    isBiometricAuthenticationEnabled:YES
                                 isConditionalCreate:NO];

  [controller_ userSelectedPasskey:passkey passkeyRequestDetails:details];

  ASSERT_TRUE(completed_assertion_future_.Wait());
  ASPasskeyAssertionCredential* assertion = completed_assertion_future_.Get();
  ASSERT_TRUE(assertion);
  EXPECT_NSEQ(assertion.relyingParty, kDefaultRpId);
  EXPECT_NSEQ(assertion.credentialID, passkey.credentialId);
}

// Test that `userSelectedPasskey:passkeyRequestDetails:` exits with
// `ASExtensionErrorCodeUserInteractionRequired` when the fetched trusted vault
// keys are empty and the view has no window to present the welcome screen.
TEST_F(CredentialProviderViewControllerTest,
       UserSelectedPasskeyWithEmptyKeysExitsWithUserInteractionRequiredError) {
  fake_keychain_provider_->SetKeys({});
  ArchivableCredential* passkey = TestEncryptedPasskeyCredential();
  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(passkey);
  PasskeyRequestDetails* details =
      [[PasskeyRequestDetails alloc] initWithRequest:request
                    isBiometricAuthenticationEnabled:YES
                                 isConditionalCreate:NO];

  [controller_ userSelectedPasskey:passkey passkeyRequestDetails:details];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code,
            ASExtensionErrorCodeUserInteractionRequired);
}

// Test that `userCancelledRequestWithErrorCode:` cancels the extension request
// with the provided error code.
TEST_F(CredentialProviderViewControllerTest,
       UserCancelledRequestExitsWithErrorCode) {
  [controller_
      userCancelledRequestWithErrorCode:ASExtensionErrorCodeUserCanceled];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
}

// Test that `completeExtensionConfigurationRequest` dismisses the presented
// `ConsentViewController` and notifies `extensionContext`.
TEST_F(CredentialProviderViewControllerTest,
       CompleteExtensionConfigurationRequestStopsCoordinatorAndCompletes) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[]);
  [controller_ prepareInterfaceForExtensionConfiguration];
  EXPECT_TRUE([controller_.presentedViewController
      isKindOfClass:[ConsentViewController class]]);
  EXPECT_FALSE(controller_.didDismissViewController);

  [controller_ completeExtensionConfigurationRequest];

  EXPECT_TRUE(controller_.didDismissViewController);
  ASSERT_TRUE(completed_configuration_future_.Wait());
  EXPECT_TRUE(completed_configuration_future_.Get());
}

// Test that `viewDidLoad` configures the view's background color and adds a
// `UINavigationBar` subview with a branded title view.
TEST_F(CredentialProviderViewControllerTest,
       ViewDidLoadConfiguresBackgroundAndNavigationBar) {
  [controller_ loadViewIfNeeded];

  UITraitCollection* traits = controller_.traitCollection;
  EXPECT_NSEQ([controller_.view.backgroundColor
                  resolvedColorWithTraitCollection:traits],
              [[UIColor colorNamed:kGroupedPrimaryBackgroundColor]
                  resolvedColorWithTraitCollection:traits]);

  UINavigationBar* nav_bar =
      ObjCCast<UINavigationBar>(controller_.view.subviews.firstObject);
  ASSERT_TRUE(nav_bar);
  ASSERT_EQ(nav_bar.items.count, 1u);
  EXPECT_TRUE(nav_bar.items.firstObject.titleView);
}

// Test that `viewWillAppear:` does not present a credential list when no
// `serviceIdentifiers` were prepared.
TEST_F(CredentialProviderViewControllerTest,
       ViewWillAppearWithoutServiceIdentifiersDoesNothing) {
  AttachControllerToWindow();
  [controller_ viewWillAppear:NO];

  EXPECT_FALSE(controller_.presentedViewController);
}

// Test that `prepareCredentialListForServiceIdentifiers:` followed by
// `viewWillAppear:` validates the user, reauthenticates, and presents the
// credential list.
TEST_F(CredentialProviderViewControllerTest,
       ViewWillAppearWithServiceIdentifiersStartsCredentialListCoordinator) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);

  ASCredentialServiceIdentifier* identifier =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:kTestServiceIdentifier
                        type:ASCredentialServiceIdentifierTypeURL];
  [controller_ prepareCredentialListForServiceIdentifiers:@[ identifier ]];
  [controller_ viewWillAppear:NO];

  ASSERT_TRUE(presented_vc_future_.Wait());
  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(presented_vc_future_.Get());
  ASSERT_TRUE(nav_controller);
  EXPECT_TRUE([nav_controller.topViewController
      isKindOfClass:[CredentialListViewController class]]);
  for (UIView* subview in controller_.view.subviews) {
    EXPECT_FALSE([subview isKindOfClass:[UIActivityIndicatorView class]]);
  }
}

// Test that `prepareCredentialListForServiceIdentifiers:requestParameters:`
// followed by `viewWillAppear:` presents the credential list for a passkey
// request and completes user verification after reauthentication.
TEST_F(CredentialProviderViewControllerTest,
       ViewWillAppearWithPasskeyRequestParametersStartsListCoordinator) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[ TestPasskeyCredential() ]);

  ASCredentialServiceIdentifier* identifier =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:kDefaultRpId
                        type:ASCredentialServiceIdentifierTypeDomain];
  id mock_params = OCMClassMock([ASPasskeyCredentialRequestParameters class]);
  OCMStub([mock_params clientDataHash])
      .andReturn(TestDataFromString(kTestClientDataHash));
  OCMStub([mock_params userVerificationPreference])
      .andReturn(
          ASAuthorizationPublicKeyCredentialUserVerificationPreferenceDiscouraged);
  OCMStub([mock_params relyingPartyIdentifier]).andReturn(kDefaultRpId);
  OCMStub([mock_params allowedCredentials]).andReturn(@[]);

  [controller_ prepareCredentialListForServiceIdentifiers:@[ identifier ]
                                        requestParameters:mock_params];

  [controller_ viewWillAppear:NO];

  ASSERT_TRUE(presented_vc_future_.Wait());
  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(presented_vc_future_.Get());
  ASSERT_TRUE(nav_controller);
  EXPECT_TRUE([nav_controller.topViewController
      isKindOfClass:[CredentialListViewController class]]);

  // Verify user verification was marked as completed during `viewWillAppear:`
  // by checking that `performUserVerificationIfNeeded:` immediately succeeds
  // without invoking `fake_reauth_module_`.
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;
  TestFuture<BOOL> uv_future;
  [controller_ performUserVerificationIfNeeded:base::CallbackToBlock(
                                                   uv_future.GetCallback())];
  ASSERT_TRUE(uv_future.Wait());
  EXPECT_TRUE(uv_future.Get());
}

// Test that `viewWillAppear:` presents `StaleCredentialsViewController` when
// managed user validation fails, and exits when adaptive dismissal is
// triggered.
TEST_F(CredentialProviderViewControllerTest,
       ViewWillAppearWithInvalidUserShowsStaleCredentials) {
  AttachControllerToWindow();
  [GetGroupUserDefaults()
      setObject:kTestManagedUserId
         forKey:AppGroupUserDefaultsCredentialProviderManagedUserID()];
  fake_account_verificator_.isValid = NO;

  ASCredentialServiceIdentifier* identifier =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:kTestServiceIdentifier
                        type:ASCredentialServiceIdentifierTypeURL];
  [controller_ prepareCredentialListForServiceIdentifiers:@[ identifier ]];

  [controller_ viewWillAppear:NO];

  ASSERT_TRUE(presented_vc_future_.Wait());
  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(presented_vc_future_.Get());
  ASSERT_TRUE(nav_controller);
  EXPECT_TRUE([nav_controller.topViewController
      isKindOfClass:[StaleCredentialsViewController class]]);

  // Trigger adaptive presentation controller dismissal and verify it exits with
  // `ASExtensionErrorCodeUserCanceled`.
  [controller_
      presentationControllerDidDismiss:nav_controller.presentationController];
  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
}

// Test that `viewWillAppear:` exits with `ASExtensionErrorCodeFailed` when
// reauthentication fails.
TEST_F(CredentialProviderViewControllerTest,
       ViewWillAppearWithReauthFailureExitsWithFailedError) {
  AttachControllerToWindow();
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;

  ASCredentialServiceIdentifier* identifier =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:kTestServiceIdentifier
                        type:ASCredentialServiceIdentifierTypeURL];
  [controller_ prepareCredentialListForServiceIdentifiers:@[ identifier ]];
  [controller_ viewWillAppear:NO];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
  EXPECT_FALSE(controller_.presentedViewController);
}

// Test that `provideCredentialWithoutUserInteractionForRequest:` exits
// immediately with `ASExtensionErrorCodeUserInteractionRequired` when a passkey
// assertion request requires user verification.
TEST_F(
    CredentialProviderViewControllerTest,
    ProvideCredentialWithoutUserInteractionForPasskeyRequiringUVExitsWithUserInteractionRequired) {
  ArchivableCredential* passkey = TestEncryptedPasskeyCredential();
  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(
      passkey,
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceRequired);

  [controller_ provideCredentialWithoutUserInteractionForRequest:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code,
            ASExtensionErrorCodeUserInteractionRequired);
}

// Test that `provideCredentialWithoutUserInteractionForRequest:` exits with
// `ASExtensionErrorCodeUserInteractionRequired` when `reauthenticationModule`
// cannot attempt reauthentication.
TEST_F(
    CredentialProviderViewControllerTest,
    ProvideCredentialWithoutUserInteractionWhenCannotAttemptReauthExitsWithUserInteractionRequired) {
  fake_reauth_module_.canAttempt = NO;
  ArchivableCredential* password = TestPasswordCredential();
  CreateStoreWithCredentials(@[ password ]);
  ASPasswordCredentialRequest* request = CreatePasswordRequest(password);

  [controller_ provideCredentialWithoutUserInteractionForRequest:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code,
            ASExtensionErrorCodeUserInteractionRequired);
}

// Test that `provideCredentialWithoutUserInteractionForRequest:` exits with
// `ASExtensionErrorCodeUserInteractionRequired` when managed user validation
// fails.
TEST_F(
    CredentialProviderViewControllerTest,
    ProvideCredentialWithoutUserInteractionForInvalidUserExitsWithUserInteractionRequired) {
  [GetGroupUserDefaults()
      setObject:kTestManagedUserId
         forKey:AppGroupUserDefaultsCredentialProviderManagedUserID()];
  fake_account_verificator_.isValid = NO;

  ArchivableCredential* password = TestPasswordCredential();
  CreateStoreWithCredentials(@[ password ]);
  ASPasswordCredentialRequest* request = CreatePasswordRequest(password);

  [controller_ provideCredentialWithoutUserInteractionForRequest:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code,
            ASExtensionErrorCodeUserInteractionRequired);
}

// Test that `provideCredentialWithoutUserInteractionForRequest:` completes with
// the matching `ASPasswordCredential` and increments the quick password use
// count metric.
TEST_F(CredentialProviderViewControllerTest,
       ProvideCredentialWithoutUserInteractionForPasswordCompletesRequest) {
  ArchivableCredential* password = TestPasswordCredential();
  CreateStoreWithCredentials(@[ password ]);
  ASPasswordCredentialRequest* request = CreatePasswordRequest(password);

  [controller_ provideCredentialWithoutUserInteractionForRequest:request];

  ASSERT_TRUE(completed_password_future_.Wait());
  ASPasswordCredential* completed = completed_password_future_.Get();
  ASSERT_TRUE(completed);
  EXPECT_NSEQ(completed.user, kDefaultUsername);
  EXPECT_NSEQ(completed.password, kTestPassword);
  EXPECT_EQ(
      [GetGroupUserDefaults()
          integerForKey:app_group::kCredentialExtensionQuickPasswordUseCount],
      1);
}

// Test that `provideCredentialWithoutUserInteractionForRequest:` exits with
// `ASExtensionErrorCodeCredentialIdentityNotFound` when the requested password
// credential is not in the store.
TEST_F(
    CredentialProviderViewControllerTest,
    ProvideCredentialWithoutUserInteractionForMissingPasswordExitsWithNotFound) {
  CreateStoreWithCredentials(@[]);
  ASPasswordCredentialRequest* request =
      CreatePasswordRequest(TestPasswordCredential());

  [controller_ provideCredentialWithoutUserInteractionForRequest:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code,
            ASExtensionErrorCodeCredentialIdentityNotFound);
}

// Test that `provideCredentialWithoutUserInteractionForRequest:` completes a
// passkey assertion when user verification is discouraged and increments the
// quick passkey use count metric.
TEST_F(CredentialProviderViewControllerTest,
       ProvideCredentialWithoutUserInteractionForPasskeyCompletesAssertion) {
  fake_reauth_module_.canAttemptWithBiometrics = NO;
  ArchivableCredential* passkey = TestEncryptedPasskeyCredential();
  CreateStoreWithCredentials(@[ passkey ]);
  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(passkey);

  [controller_ provideCredentialWithoutUserInteractionForRequest:request];

  ASSERT_TRUE(completed_assertion_future_.Wait());
  ASPasskeyAssertionCredential* assertion = completed_assertion_future_.Get();
  ASSERT_TRUE(assertion);
  EXPECT_NSEQ(assertion.credentialID, passkey.credentialId);
  EXPECT_EQ(
      [GetGroupUserDefaults()
          integerForKey:app_group::kCredentialExtensionQuickPasskeyUseCount],
      1);
}

// Test that `provideCredentialWithoutUserInteractionForRequest:` exits with
// `ASExtensionErrorCodeCredentialIdentityNotFound` when the requested passkey
// credential is not in the store.
TEST_F(
    CredentialProviderViewControllerTest,
    ProvideCredentialWithoutUserInteractionForMissingPasskeyExitsWithNotFound) {
  fake_reauth_module_.canAttemptWithBiometrics = NO;
  CreateStoreWithCredentials(@[]);
  ArchivableCredential* passkey = TestEncryptedPasskeyCredential();
  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(passkey);

  [controller_ provideCredentialWithoutUserInteractionForRequest:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code,
            ASExtensionErrorCodeCredentialIdentityNotFound);
}

// Test that `prepareInterfaceToProvideCredentialForRequest:` for a passkey
// assertion exits with `ASExtensionErrorCodeFailed` when the user is invalid.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceToProvidePasskeyForInvalidUserExitsWithFailedError) {
  [GetGroupUserDefaults()
      setObject:kTestManagedUserId
         forKey:AppGroupUserDefaultsCredentialProviderManagedUserID()];
  fake_account_verificator_.isValid = NO;

  ArchivableCredential* passkey = TestEncryptedPasskeyCredential();
  CreateStoreWithCredentials(@[ passkey ]);
  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(
      passkey,
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceRequired);

  [controller_ prepareInterfaceToProvideCredentialForRequest:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Test that `prepareInterfaceToProvideCredentialForRequest:` for a passkey
// assertion with required user verification performs user verification during
// key fetching and completes the assertion.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceToProvidePasskeyWithUVCompletesAssertion) {
  ArchivableCredential* passkey = TestEncryptedPasskeyCredential();
  CreateStoreWithCredentials(@[ passkey ]);
  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(
      passkey,
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceRequired);

  [controller_ prepareInterfaceToProvideCredentialForRequest:request];

  ASSERT_TRUE(completed_assertion_future_.Wait());
  ASPasskeyAssertionCredential* assertion = completed_assertion_future_.Get();
  ASSERT_TRUE(assertion);
  EXPECT_NSEQ(assertion.credentialID, passkey.credentialId);

  // Verify user verification was marked as completed by checking that
  // `performUserVerificationIfNeeded:` immediately succeeds without invoking
  // `fake_reauth_module_`.
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;
  TestFuture<BOOL> uv_future;
  [controller_ performUserVerificationIfNeeded:base::CallbackToBlock(
                                                   uv_future.GetCallback())];
  ASSERT_TRUE(uv_future.Wait());
  EXPECT_TRUE(uv_future.Get());
}

// Test that `prepareInterfaceToProvideCredentialForRequest:` for a password
// request presents `StaleCredentialsViewController` when the user is invalid,
// and tapping its close button exits with `ASExtensionErrorCodeFailed`.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceToProvidePasswordForInvalidUserShowsStaleCredentialsAndCloseButtonExits) {
  AttachControllerToWindow();
  [GetGroupUserDefaults()
      setObject:kTestManagedUserId
         forKey:AppGroupUserDefaultsCredentialProviderManagedUserID()];
  fake_account_verificator_.isValid = NO;

  ArchivableCredential* password = TestPasswordCredential();
  CreateStoreWithCredentials(@[ password ]);
  ASPasswordCredentialRequest* request = CreatePasswordRequest(password);

  [controller_ prepareInterfaceToProvideCredentialForRequest:request];

  ASSERT_TRUE(presented_vc_future_.Wait());
  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(presented_vc_future_.Get());
  ASSERT_TRUE(nav_controller);
  StaleCredentialsViewController* top_vc =
      ObjCCast<StaleCredentialsViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(top_vc);
  UIBarButtonItem* close_button = top_vc.navigationItem.rightBarButtonItem;
  ASSERT_TRUE(close_button);

  // Perform the close button's action (`dismissExtension`).
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Warc-performSelector-leaks"
  [close_button.target performSelector:close_button.action];
#pragma clang diagnostic pop

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Test that `prepareInterfaceToProvideCredentialForRequest:` for a password
// request exits with `ASExtensionErrorCodeUserCanceled` when reauthentication
// fails.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceToProvidePasswordWithReauthFailureExitsWithUserCanceled) {
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;
  ArchivableCredential* password = TestPasswordCredential();
  CreateStoreWithCredentials(@[ password ]);
  ASPasswordCredentialRequest* request = CreatePasswordRequest(password);

  [controller_ prepareInterfaceToProvideCredentialForRequest:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
}

// Test that `prepareInterfaceToProvideCredentialForRequest:` for a password
// request completes with `ASPasswordCredential` when user validation and
// reauthentication succeed.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceToProvidePasswordCompletesRequest) {
  ArchivableCredential* password = TestPasswordCredential();
  CreateStoreWithCredentials(@[ password ]);
  ASPasswordCredentialRequest* request = CreatePasswordRequest(password);

  [controller_ prepareInterfaceToProvideCredentialForRequest:request];

  ASSERT_TRUE(completed_password_future_.Wait());
  ASPasswordCredential* completed = completed_password_future_.Get();
  ASSERT_TRUE(completed);
  EXPECT_NSEQ(completed.user, kDefaultUsername);
  EXPECT_NSEQ(completed.password, kTestPassword);
}

// Test that `performPasskeyRegistrationWithoutUserInteractionIfPossible:` exits
// with `ASExtensionErrorCodeFailed` when there is no matching password in the
// store.
TEST_F(
    CredentialProviderViewControllerTest,
    ConditionalPasskeyRegistrationWithoutMatchingPasswordExitsWithFailedError) {
  ConfigureEligiblePasskeyCreationDefaults();
  CreateStoreWithCredentials(@[]);
  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());

  [controller_
      performPasskeyRegistrationWithoutUserInteractionIfPossible:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Test that `performPasskeyRegistrationWithoutUserInteractionIfPossible:` exits
// with `ASExtensionErrorCodeFailed` when passkey creation requires user
// interaction (e.g., automatic passkey upgrade is disabled).
TEST_F(CredentialProviderViewControllerTest,
       ConditionalPasskeyRegistrationWhenIneligibleExitsWithFailedError) {
  ConfigureEligiblePasskeyCreationDefaults(
      /*automatic_passkey_upgrade_enabled=*/NO);
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);
  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());

  [controller_
      performPasskeyRegistrationWithoutUserInteractionIfPossible:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Test that `performPasskeyRegistrationWithoutUserInteractionIfPossible:`
// creates a passkey and completes registration when a matching password exists
// and creation is eligible without user interaction.
TEST_F(CredentialProviderViewControllerTest,
       ConditionalPasskeyRegistrationSucceedsWhenEligible) {
  ConfigureEligiblePasskeyCreationDefaults();
  fake_reauth_module_.canAttemptWithBiometrics = NO;
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);
  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());

  [controller_
      performPasskeyRegistrationWithoutUserInteractionIfPossible:request];

  ASSERT_TRUE(completed_registration_future_.Wait());
  EXPECT_TRUE(completed_registration_future_.Get());
}

// Test that `performPasskeyRegistrationWithoutUserInteractionIfPossible:` exits
// with `ASExtensionErrorCodeUserInteractionRequired` when trusted vault keys
// cannot be fetched without user interaction.
TEST_F(
    CredentialProviderViewControllerTest,
    ConditionalPasskeyRegistrationWithEmptyKeysExitsWithUserInteractionRequiredError) {
  ConfigureEligiblePasskeyCreationDefaults();
  fake_reauth_module_.canAttemptWithBiometrics = NO;
  fake_keychain_provider_->SetKeys({});
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);
  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());

  [controller_
      performPasskeyRegistrationWithoutUserInteractionIfPossible:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code,
            ASExtensionErrorCodeUserInteractionRequired);
}

// Test that `prepareInterfaceForPasskeyRegistration:` exits with
// `ASExtensionErrorCodeFailed` when the request is not an
// `ASPasskeyCredentialRequest`.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceForPasskeyRegistrationWithNonPasskeyRequestExits) {
  ASPasswordCredentialRequest* password_request =
      CreatePasswordRequest(TestPasswordCredential());

  [controller_ prepareInterfaceForPasskeyRegistration:password_request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Test that `prepareInterfaceForPasskeyRegistration:` presents the signed-out
// error alert when the passkey creation policy is not set in `NSUserDefaults`.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForPasskeyRegistrationWhenPolicyUnsetShowsSignedOutAlert) {
  AttachControllerToWindow();
  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());

  [controller_ prepareInterfaceForPasskeyRegistration:request];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  PasskeyErrorAlertViewController* alert_vc =
      ObjCCast<PasskeyErrorAlertViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(alert_vc);
  [alert_vc loadViewIfNeeded];
  EXPECT_NSEQ(alert_vc.titleString,
              CredentialProviderSignedOutUserTitleString());
}

// Test that `prepareInterfaceForPasskeyRegistration:` presents the enterprise
// disabled alert when the passkey creation policy is set to `NO`.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForPasskeyRegistrationWhenPasskeyPolicyDisabledShowsEnterpriseAlert) {
  AttachControllerToWindow();
  ConfigureEligiblePasskeyCreationDefaults();
  [GetGroupUserDefaults()
      setObject:@NO
         forKey:AppGroupUserDefaultsCredentialProviderSavingPasskeysEnabled()];

  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());
  [controller_ prepareInterfaceForPasskeyRegistration:request];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  PasskeyErrorAlertViewController* alert_vc =
      ObjCCast<PasskeyErrorAlertViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(alert_vc);
  [alert_vc loadViewIfNeeded];
  EXPECT_NSEQ(alert_vc.titleString,
              CredentialProviderPasskeyCreationEnterpriseDisabledTitleString());
}

// Test that `prepareInterfaceForPasskeyRegistration:` presents the enterprise
// disabled alert when password creation is disabled and managed by enterprise
// policy.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForPasskeyRegistrationWhenPasswordSavingManagedDisabledShowsEnterpriseAlert) {
  AttachControllerToWindow();
  ConfigureEligiblePasskeyCreationDefaults();
  [GetGroupUserDefaults()
      setObject:@NO
         forKey:AppGroupUserDefaultsCredentialProviderSavingPasswordsEnabled()];
  [GetGroupUserDefaults()
      setBool:YES
       forKey:AppGroupUserDefaultsCredentialProviderSavingPasswordsManaged()];

  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());
  [controller_ prepareInterfaceForPasskeyRegistration:request];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  PasskeyErrorAlertViewController* alert_vc =
      ObjCCast<PasskeyErrorAlertViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(alert_vc);
  [alert_vc loadViewIfNeeded];
  EXPECT_NSEQ(alert_vc.titleString,
              CredentialProviderPasskeyCreationEnterpriseDisabledTitleString());
}

// Test that `prepareInterfaceForPasskeyRegistration:` presents the manually
// disabled alert when password creation is disabled by the user, and tapping
// the alert's primary action dismisses it and exits with
// `ASExtensionErrorCodeFailed`.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForPasskeyRegistrationWhenSavingDisabledByUserShowsAlertAndPrimaryActionExits) {
  AttachControllerToWindow();
  ConfigureEligiblePasskeyCreationDefaults();
  [GetGroupUserDefaults()
      setObject:@NO
         forKey:AppGroupUserDefaultsCredentialProviderSavingPasswordsEnabled()];
  [GetGroupUserDefaults()
      setBool:NO
       forKey:AppGroupUserDefaultsCredentialProviderSavingPasswordsManaged()];

  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());
  [controller_ prepareInterfaceForPasskeyRegistration:request];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  PasskeyErrorAlertViewController* alert_vc =
      ObjCCast<PasskeyErrorAlertViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(alert_vc);
  [alert_vc loadViewIfNeeded];
  EXPECT_NSEQ(
      alert_vc.subtitleString,
      CredentialProviderPasskeyCreationUserDisabledInPasswordSettingsSubtitleString());

  // Trigger `ConfirmationAlertActionHandler`'s primary action.
  [alert_vc.actionHandler confirmationAlertPrimaryAction];
  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Test that `prepareInterfaceForPasskeyRegistration:` presents the signed-out
// error alert when no gaia ID is available in `NSUserDefaults` or the
// credential store.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceForPasskeyRegistrationWithoutGaiaShowsSignedOutAlert) {
  AttachControllerToWindow();
  ConfigureEligiblePasskeyCreationDefaults();
  [GetGroupUserDefaults()
      removeObjectForKey:AppGroupUserDefaultsCredentialProviderUserID()];
  CreateStoreWithCredentials(@[]);

  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());
  [controller_ prepareInterfaceForPasskeyRegistration:request];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  PasskeyErrorAlertViewController* alert_vc =
      ObjCCast<PasskeyErrorAlertViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(alert_vc);
  [alert_vc loadViewIfNeeded];
  EXPECT_NSEQ(alert_vc.titleString,
              CredentialProviderSignedOutUserTitleString());
}

// Test that `prepareInterfaceForPasskeyRegistration:` presents the account sync
// disabled alert when password sync is disabled.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForPasskeyRegistrationWhenPasswordSyncDisabledShowsAccountAlert) {
  AttachControllerToWindow();
  ConfigureEligiblePasskeyCreationDefaults();
  [GetGroupUserDefaults()
      setBool:NO
       forKey:AppGroupUserDefaultsCredentialProviderPasswordSyncSetting()];

  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());
  [controller_ prepareInterfaceForPasskeyRegistration:request];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  PasskeyErrorAlertViewController* alert_vc =
      ObjCCast<PasskeyErrorAlertViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(alert_vc);
  [alert_vc loadViewIfNeeded];
  EXPECT_NSEQ(
      alert_vc.subtitleString,
      CredentialProviderPasskeyCreationUserDisabledForAccountSubtitleString());
}

// Test that `prepareInterfaceForPasskeyRegistration:` exits with
// `ASExtensionErrorCodeFailed` when the request specifies no supported
// algorithms.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForPasskeyRegistrationWithUnsupportedAlgorithmExitsWithFailedError) {
  ConfigureEligiblePasskeyCreationDefaults();
  CreateStoreWithCredentials(@[]);
  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(
      TestPasskeyCredential(),
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceDiscouraged,
      @[ @(kUnsupportedAlgorithm) ]);

  [controller_ prepareInterfaceForPasskeyRegistration:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Tests that `prepareInterfaceForPasskeyRegistration:` succeeds when the
// request specifies ES384 (-35) and P-384 creation is enabled.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceForPasskeyRegistrationWithEs384Succeeds) {
  ConfigureEligiblePasskeyCreationDefaults();
  [GetGroupUserDefaults()
      setBool:YES
       forKey:AppGroupUserDefaultsCredentialProviderPasskeyP384CreateEnabled()];
  fake_reauth_module_.canAttemptWithBiometrics = NO;
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);
  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(
      TestPasskeyCredential(),
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceDiscouraged,
      @[ @(kSupportedEs384Algorithm) ]);

  [controller_ prepareInterfaceForPasskeyRegistration:request];

  ASSERT_TRUE(completed_registration_future_.Wait());
  EXPECT_TRUE(completed_registration_future_.Get());
}

// Tests that `prepareInterfaceForPasskeyRegistration:` exits with
// `ASExtensionErrorCodeFailed` when the request specifies only ES384 (-35) and
// P-384 creation is disabled.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceForPasskeyRegistrationWithEs384FailsWhenDisabled) {
  ConfigureEligiblePasskeyCreationDefaults();
  fake_reauth_module_.canAttemptWithBiometrics = NO;
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);
  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(
      TestPasskeyCredential(),
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceDiscouraged,
      @[ @(kSupportedEs384Algorithm) ]);

  [controller_ prepareInterfaceForPasskeyRegistration:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Test that `prepareInterfaceForPasskeyRegistration:` exits with
// `ASExtensionErrorCodeMatchedExcludedCredential` when the request's excluded
// credentials match an existing passkey in the store.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForPasskeyRegistrationWithExcludedPasskeyExitsWithMatchedExcludedCredential) {
  ConfigureEligiblePasskeyCreationDefaults();
  ArchivableCredential* existing_passkey = TestPasskeyCredential();
  CreateStoreWithCredentials(@[ existing_passkey ]);

  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(existing_passkey);
  ASAuthorizationPlatformPublicKeyCredentialDescriptor* descriptor =
      [[ASAuthorizationPlatformPublicKeyCredentialDescriptor alloc]
          initWithCredentialID:existing_passkey.credentialId];
  id mock_request = OCMPartialMock(request);
  OCMStub([mock_request excludedCredentials]).andReturn(@[ descriptor ]);

  [controller_ prepareInterfaceForPasskeyRegistration:mock_request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code,
            ASExtensionErrorCodeMatchedExcludedCredential);
}

// Test that `prepareInterfaceForPasskeyRegistration:` presents
// `MultiProfilePasskeyCreationViewController` when multi-profile is enabled,
// and tapping the primary button creates the passkey.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForPasskeyRegistrationWithMultiProfilePresentsDialogAndCreatesPasskey) {
  AttachControllerToWindow();
  ConfigureEligiblePasskeyCreationDefaults(
      /*automatic_passkey_upgrade_enabled=*/YES,
      /*multi_profile_enabled=*/YES);
  fake_reauth_module_.canAttemptWithBiometrics = NO;
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);

  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());
  [controller_ prepareInterfaceForPasskeyRegistration:request];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  MultiProfilePasskeyCreationViewController* top_vc =
      ObjCCast<MultiProfilePasskeyCreationViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(top_vc);
  [top_vc loadViewIfNeeded];

  // Simulate tapping the primary ("Create") button on the multi-profile dialog.
  [(id<PromoStyleViewControllerDelegate>)top_vc didTapPrimaryActionButton];

  ASSERT_TRUE(completed_registration_future_.Wait());
  EXPECT_TRUE(completed_registration_future_.Get());
}

// Test that tapping the secondary ("Cancel") button on
// `MultiProfilePasskeyCreationViewController` exits with
// `ASExtensionErrorCodeUserCanceled`.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForPasskeyRegistrationWithMultiProfileCancelExitsWithUserCanceled) {
  AttachControllerToWindow();
  ConfigureEligiblePasskeyCreationDefaults(
      /*automatic_passkey_upgrade_enabled=*/YES,
      /*multi_profile_enabled=*/YES);
  CreateStoreWithCredentials(@[]);

  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());
  [controller_ prepareInterfaceForPasskeyRegistration:request];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  MultiProfilePasskeyCreationViewController* top_vc =
      ObjCCast<MultiProfilePasskeyCreationViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(top_vc);
  [top_vc loadViewIfNeeded];

  [(id<PromoStyleViewControllerDelegate>)top_vc didTapSecondaryActionButton];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
}

// Tests that multi-profile passkey enrollment replaces the prompt on the
// already-presented navigation controller without re-presenting, ignores
// duplicate welcome-screen requests, and completes registration.
TEST_F(CredentialProviderViewControllerTest,
       MultiProfilePasskeyRegistrationEnrollReplacesPromptAndCreatesPasskey) {
  ConfigureEligiblePasskeyCreationDefaults(
      /*automatic_passkey_upgrade_enabled=*/YES,
      /*multi_profile_enabled=*/YES);
  fake_keychain_provider_->SetIsEnrolled(false);

  UINavigationController* navigation_controller = nil;
  __weak UIViewController* weak_multi_profile_view_controller = nil;

  @autoreleasepool {
    navigation_controller = PresentMultiProfilePasskeyPrompt();
    ASSERT_TRUE(navigation_controller);
    UIViewController* top_view_controller =
        navigation_controller.topViewController;
    weak_multi_profile_view_controller = top_view_controller;
    [(id<PromoStyleViewControllerDelegate>)
            top_view_controller didTapPrimaryActionButton];
  }

  PasskeyWelcomeScreenViewController* welcome_screen_view_controller =
      WaitForPasskeyWelcomeScreen(navigation_controller);
  ASSERT_TRUE(welcome_screen_view_controller);

  EXPECT_EQ(controller_.presentedViewController, navigation_controller);
  EXPECT_FALSE(navigation_controller.presentedViewController);
  EXPECT_TRUE(WaitForDeallocation(weak_multi_profile_view_controller));

  UINavigationBar* navigation_bar = navigation_controller.navigationBar;
  UIView* welcome_view = welcome_screen_view_controller.view;
  UINavigationItem* navigation_item =
      welcome_screen_view_controller.navigationItem;
  [navigation_controller.view layoutIfNeeded];
  [navigation_bar layoutIfNeeded];
  EXPECT_EQ(welcome_view.window, window_);
  EXPECT_GT(CGRectGetWidth(welcome_view.bounds), 0.0);
  EXPECT_GT(CGRectGetHeight(welcome_view.bounds), 0.0);
  EXPECT_FALSE(navigation_bar.backItem);
  EXPECT_EQ(navigation_bar.topItem, navigation_item);
  EXPECT_TRUE(navigation_item.titleView);

  // Duplicate welcome-screen requests remain ignored while visible.
  [controller_ showWelcomeScreenWithPurpose:PasskeyWelcomeScreenPurpose::kEnroll
                                 completion:^(UINavigationController*){
                                 }];
  EXPECT_EQ(navigation_controller.viewControllers.count, 1u);
  EXPECT_EQ(navigation_controller.topViewController,
            welcome_screen_view_controller);

  [(id<PromoStyleViewControllerDelegate>)
          welcome_screen_view_controller didTapPrimaryActionButton];
  ASSERT_TRUE(completed_registration_future_.Wait());
  EXPECT_TRUE(completed_registration_future_.Get());
  EXPECT_EQ(fake_keychain_provider_->enroll_call_count(), 1);
  EXPECT_TRUE(controller_.didDismissViewController);
}

// Tests that multi-profile passkey reauthentication replaces the prompt and
// tapping Cancel dismisses the navigation controller cleanly.
TEST_F(CredentialProviderViewControllerTest,
       MultiProfilePasskeyRegistrationReauthWelcomeScreenCancelExits) {
  ConfigureEligiblePasskeyCreationDefaults(
      /*automatic_passkey_upgrade_enabled=*/YES,
      /*multi_profile_enabled=*/YES);
  fake_keychain_provider_->SetKeys({});

  UINavigationController* navigation_controller =
      PresentMultiProfilePasskeyPrompt();
  ASSERT_TRUE(navigation_controller);
  [(id<PromoStyleViewControllerDelegate>)
          navigation_controller.topViewController didTapPrimaryActionButton];

  PasskeyWelcomeScreenViewController* welcome_screen_view_controller =
      WaitForPasskeyWelcomeScreen(navigation_controller);
  ASSERT_TRUE(welcome_screen_view_controller);
  [(id<PromoStyleViewControllerDelegate>)
          welcome_screen_view_controller didTapSecondaryActionButton];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
  EXPECT_TRUE(controller_.didDismissViewController);
  EXPECT_EQ(navigation_controller.viewControllers.count, 0u);
}

// Tests that multi-profile passkey enrollment with no user email presents
// `GenericErrorViewController` on the already-presented navigation controller.
TEST_F(CredentialProviderViewControllerTest,
       MultiProfilePasskeyRegistrationEnrollWithoutEmailShowsGenericError) {
  ConfigureEligiblePasskeyCreationDefaults(
      /*automatic_passkey_upgrade_enabled=*/YES,
      /*multi_profile_enabled=*/YES);
  [GetGroupUserDefaults()
      removeObjectForKey:AppGroupUserDefaultsCredentialProviderUserEmail()];
  fake_keychain_provider_->SetIsEnrolled(false);

  UINavigationController* navigation_controller =
      PresentMultiProfilePasskeyPrompt();
  ASSERT_TRUE(navigation_controller);
  [(id<PromoStyleViewControllerDelegate>)
          navigation_controller.topViewController didTapPrimaryActionButton];

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^BOOL {
        UIViewController* presented_view_controller =
            navigation_controller.presentedViewController;
        return presented_view_controller != nil &&
               !presented_view_controller.beingPresented;
      }));
  UINavigationController* error_navigation_controller =
      ObjCCast<UINavigationController>(
          navigation_controller.presentedViewController);
  ASSERT_TRUE(error_navigation_controller);
  EXPECT_TRUE([error_navigation_controller.topViewController
      isKindOfClass:[GenericErrorViewController class]]);
}

// Tests that multi-profile passkey registration with required user
// verification and no device passcode presents the passcode reminder alert on
// the already-presented navigation controller instead of dropping it on `self`.
TEST_F(CredentialProviderViewControllerTest,
       MultiProfilePasskeyRegistrationWithoutPasscodeShowsPasscodeReminder) {
  ConfigureEligiblePasskeyCreationDefaults(
      /*automatic_passkey_upgrade_enabled=*/YES,
      /*multi_profile_enabled=*/YES);
  fake_reauth_module_.canAttempt = NO;
  fake_reauth_module_.canAttemptWithBiometrics = NO;

  UINavigationController* navigation_controller =
      PresentMultiProfilePasskeyPrompt(/*require_user_verification=*/true);
  ASSERT_TRUE(navigation_controller);
  [(id<PromoStyleViewControllerDelegate>)
          navigation_controller.topViewController didTapPrimaryActionButton];

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^BOOL {
        UIViewController* presented_view_controller =
            navigation_controller.presentedViewController;
        return presented_view_controller != nil &&
               !presented_view_controller.beingPresented;
      }));
  UIAlertController* alert_controller = ObjCCast<UIAlertController>(
      navigation_controller.presentedViewController);
  ASSERT_TRUE(alert_controller);
  EXPECT_EQ(alert_controller.actions.count, 2u);
}

// Tests that when `controller_` has nested presented view controllers (such as
// a modal presented on top of the credential list),
// `-topPresentingViewController` walks the full presentation chain so the
// passcode reminder alert presents on the topmost modal instead of being
// dropped.
TEST_F(CredentialProviderViewControllerTest,
       NestedModalPresentationShowsPasscodeReminderOnTopmostViewController) {
  AttachControllerToWindow();
  UIViewController* first_modal = [[UIViewController alloc] init];
  [controller_ presentViewController:first_modal animated:NO completion:nil];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^BOOL {
        return controller_.presentedViewController == first_modal &&
               !first_modal.beingPresented;
      }));

  UIViewController* second_modal = [[UIViewController alloc] init];
  [first_modal presentViewController:second_modal animated:NO completion:nil];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^BOOL {
        return first_modal.presentedViewController == second_modal &&
               !second_modal.beingPresented;
      }));

  SetUserVerificationRequired();
  fake_reauth_module_.canAttempt = NO;
  fake_reauth_module_.canAttemptWithBiometrics = NO;

  [controller_ performUserVerificationIfNeeded:base::CallbackToBlock(
                                                   uv_future_.GetCallback())];

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^BOOL {
        UIViewController* presented_view_controller =
            second_modal.presentedViewController;
        return presented_view_controller != nil &&
               !presented_view_controller.beingPresented;
      }));
  UIAlertController* alert_controller =
      ObjCCast<UIAlertController>(second_modal.presentedViewController);
  ASSERT_TRUE(alert_controller);
  EXPECT_EQ(alert_controller.actions.count, 2u);
}

// Test that `prepareInterfaceForPasskeyRegistration:` exits with
// `ASExtensionErrorCodeFailed` when user validation fails during passkey
// creation.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForPasskeyRegistrationForInvalidUserExitsWithFailedError) {
  ConfigureEligiblePasskeyCreationDefaults();
  [GetGroupUserDefaults()
      setObject:kTestManagedUserId
         forKey:AppGroupUserDefaultsCredentialProviderManagedUserID()];
  fake_account_verificator_.isValid = NO;
  CreateStoreWithCredentials(@[]);

  ASPasskeyCredentialRequest* request =
      CreatePasskeyRequest(TestPasskeyCredential());
  [controller_ prepareInterfaceForPasskeyRegistration:request];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Test that `prepareInterfaceForPasskeyRegistration:` falls back to a gaia ID
// from `credentialStore` when no gaia ID is stored in `NSUserDefaults`, and
// completes passkey registration with user verification.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForPasskeyRegistrationUsesFallbackGaiaAndCompletesRegistration) {
  ConfigureEligiblePasskeyCreationDefaults();
  [GetGroupUserDefaults()
      removeObjectForKey:AppGroupUserDefaultsCredentialProviderUserID()];
  CreateStoreWithCredentials(@[ TestPasswordCredential(kTestFallbackGaia) ]);

  ASPasskeyCredentialRequest* request = CreatePasskeyRequest(
      TestPasskeyCredential(),
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceRequired);
  [controller_ prepareInterfaceForPasskeyRegistration:request];

  ASSERT_TRUE(completed_registration_future_.Wait());
  EXPECT_TRUE(completed_registration_future_.Get());

  // Verify user verification was marked as completed by checking that
  // `performUserVerificationIfNeeded:` immediately succeeds without invoking
  // `fake_reauth_module_`.
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;
  TestFuture<BOOL> uv_future;
  [controller_ performUserVerificationIfNeeded:base::CallbackToBlock(
                                                   uv_future.GetCallback())];
  ASSERT_TRUE(uv_future.Wait());
  EXPECT_TRUE(uv_future.Get());
}

// Test that `prepareInterfaceForExtensionConfiguration` immediately presents
// `ConsentViewController` when there are no saved passkey credentials.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceForExtensionConfigurationWithoutPasskeysStartsConsent) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);

  [controller_ prepareInterfaceForExtensionConfiguration];

  EXPECT_TRUE([controller_.presentedViewController
      isKindOfClass:[ConsentViewController class]]);
}

// Test that `prepareInterfaceForExtensionConfiguration` fetches trusted vault
// keys and presents `ConsentViewController` when there are saved passkeys and
// no bootstrapping UI was presented.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForExtensionConfigurationWithBootstrappedPasskeysStartsConsent) {
  AttachControllerToWindow();
  [GetGroupUserDefaults()
      setObject:kDefaultGaia
         forKey:AppGroupUserDefaultsCredentialProviderUserID()];
  CreateStoreWithCredentials(@[ TestPasskeyCredential() ]);

  [controller_ prepareInterfaceForExtensionConfiguration];

  EXPECT_TRUE([controller_.presentedViewController
      isKindOfClass:[ConsentViewController class]]);
}

// Test that `prepareInterfaceForExtensionConfiguration` dismisses the
// bootstrapping UI and completes the configuration request when
// `passkeyNavigationController` presented a view controller during key
// fetching.
TEST_F(
    CredentialProviderViewControllerTest,
    PrepareInterfaceForExtensionConfigurationDismissesBootstrappingUIAndCompletes) {
  AttachControllerToWindow();
  [GetGroupUserDefaults()
      setObject:kDefaultGaia
         forKey:AppGroupUserDefaultsCredentialProviderUserID()];
  [GetGroupUserDefaults()
      setObject:kTestEmail
         forKey:AppGroupUserDefaultsCredentialProviderUserEmail()];
  CreateStoreWithCredentials(@[ TestPasskeyCredential() ]);
  fake_keychain_provider_->SetIsEnrolled(false);

  [controller_ prepareInterfaceForExtensionConfiguration];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  PasskeyWelcomeScreenViewController* welcome_vc =
      ObjCCast<PasskeyWelcomeScreenViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(welcome_vc);
  [welcome_vc loadViewIfNeeded];

  [(id<PromoStyleViewControllerDelegate>)welcome_vc didTapPrimaryActionButton];

  ASSERT_TRUE(completed_configuration_future_.Wait());
  EXPECT_TRUE(completed_configuration_future_.Get());
  EXPECT_FALSE([controller_.presentedViewController
      isKindOfClass:[ConsentViewController class]]);
}

// Test that `performUserVerificationIfNeeded:` immediately succeeds without
// invoking reauthentication when `userVerificationStatus` is not `kRequired`.
TEST_F(CredentialProviderViewControllerTest,
       PerformUserVerificationWhenNotRequiredCallsCompletionWithYes) {
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;

  [controller_ performUserVerificationIfNeeded:base::CallbackToBlock(
                                                   uv_future_.GetCallback())];

  ASSERT_TRUE(uv_future_.Wait());
  EXPECT_TRUE(uv_future_.Get());
}

// Test that `performUserVerificationIfNeeded:` reauthenticates and exits with
// `ASExtensionErrorCodeFailed` when `userVerificationStatus` is `kRequired` and
// reauthentication fails.
TEST_F(CredentialProviderViewControllerTest,
       PerformUserVerificationWhenRequiredAndReauthFailsExitsWithFailedError) {
  SetUserVerificationRequired();
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;

  [controller_ performUserVerificationIfNeeded:base::CallbackToBlock(
                                                   uv_future_.GetCallback())];

  ASSERT_TRUE(uv_future_.Wait());
  EXPECT_FALSE(uv_future_.Get());
  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Test that `providerDidCompleteReauthentication` updates
// `userVerificationStatus` to `kCompleted` so subsequent user verification
// checks succeed without reauthenticating.
TEST_F(CredentialProviderViewControllerTest,
       ProviderDidCompleteReauthenticationUpdatesUserVerificationStatus) {
  SetUserVerificationRequired();
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;

  [controller_ providerDidCompleteReauthentication];

  [controller_ performUserVerificationIfNeeded:base::CallbackToBlock(
                                                   uv_future_.GetCallback())];
  ASSERT_TRUE(uv_future_.Wait());
  EXPECT_TRUE(uv_future_.Get());
}

// Test that `showWelcomeScreenWithPurpose:completion:` exits with
// `ASExtensionErrorCodeUserInteractionRequired` when the view has no window.
TEST_F(CredentialProviderViewControllerTest,
       ShowWelcomeScreenWithoutWindowExitsWithUserInteractionRequired) {
  [controller_ showWelcomeScreenWithPurpose:PasskeyWelcomeScreenPurpose::kEnroll
                                 completion:^(UINavigationController*){
                                 }];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code,
            ASExtensionErrorCodeUserInteractionRequired);
}

// Test that `showWelcomeScreenWithPurpose:completion:` presents
// `GenericErrorViewController` when the purpose is `kEnroll` and no user email
// is available.
TEST_F(CredentialProviderViewControllerTest,
       ShowWelcomeScreenForEnrollWithoutEmailShowsGenericErrorAlert) {
  AttachControllerToWindow();

  [controller_ showWelcomeScreenWithPurpose:PasskeyWelcomeScreenPurpose::kEnroll
                                 completion:^(UINavigationController*){
                                 }];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  EXPECT_TRUE([nav_controller.topViewController
      isKindOfClass:[GenericErrorViewController class]]);
}

// Test that `showWelcomeScreenWithPurpose:completion:` presents
// `PasskeyWelcomeScreenViewController`, ignores duplicate presentation requests
// while already visible, performs reauthentication on primary button tap when
// user verification is required, and pops/cancels on dismissal.
TEST_F(
    CredentialProviderViewControllerTest,
    ShowWelcomeScreenForEnrollPresentsWelcomeScreenAndHandlesActionsAndDismissal) {
  AttachControllerToWindow();
  [GetGroupUserDefaults()
      setObject:kTestEmail
         forKey:AppGroupUserDefaultsCredentialProviderUserEmail()];
  SetUserVerificationRequired();

  TestFuture<UINavigationController*> primary_action_future;
  [controller_
      showWelcomeScreenWithPurpose:PasskeyWelcomeScreenPurpose::kEnroll
                        completion:base::CallbackToBlock(
                                       primary_action_future.GetCallback())];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  ASSERT_EQ(nav_controller.viewControllers.count, 1u);
  PasskeyWelcomeScreenViewController* welcome_vc =
      ObjCCast<PasskeyWelcomeScreenViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(welcome_vc);
  [welcome_vc loadViewIfNeeded];

  // Calling `showWelcomeScreenWithPurpose:completion:` again while
  // `passkeyNavigationController` has a `visibleViewController` should be a
  // no-op.
  [controller_ showWelcomeScreenWithPurpose:PasskeyWelcomeScreenPurpose::kEnroll
                                 completion:^(UINavigationController*){
                                 }];
  EXPECT_EQ(nav_controller.viewControllers.count, 1u);

  // Tapping the primary action button when UV is required should reauthenticate
  // and then invoke the completion block.
  [(id<PromoStyleViewControllerDelegate>)welcome_vc didTapPrimaryActionButton];
  ASSERT_TRUE(primary_action_future.Wait());
  EXPECT_EQ(primary_action_future.Get(), nav_controller);

  // Verify user verification was marked as completed by checking that
  // `performUserVerificationIfNeeded:` immediately succeeds without invoking
  // `fake_reauth_module_`.
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;
  [controller_ performUserVerificationIfNeeded:base::CallbackToBlock(
                                                   uv_future_.GetCallback())];
  ASSERT_TRUE(uv_future_.Wait());
  EXPECT_TRUE(uv_future_.Get());

  // Dismissing the welcome screen should dismiss the navigation controller and
  // exit with `ASExtensionErrorCodeUserCanceled`.
  [controller_ passkeyWelcomeScreenViewControllerShouldBeDismissed:welcome_vc];
  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
}

// Test that tapping the primary action button on
// `PasskeyWelcomeScreenViewController` when user verification is required and
// reauthentication fails exits with `ASExtensionErrorCodeFailed`.
TEST_F(CredentialProviderViewControllerTest,
       ShowWelcomeScreenPrimaryActionWithReauthFailureExitsWithFailedError) {
  AttachControllerToWindow();
  [GetGroupUserDefaults()
      setObject:kTestEmail
         forKey:AppGroupUserDefaultsCredentialProviderUserEmail()];
  SetUserVerificationRequired();
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;

  [controller_ showWelcomeScreenWithPurpose:PasskeyWelcomeScreenPurpose::
                                                kFixDegradedRecoverability
                                 completion:^(UINavigationController*){
                                 }];

  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(controller_.presentedViewController);
  ASSERT_TRUE(nav_controller);
  PasskeyWelcomeScreenViewController* welcome_vc =
      ObjCCast<PasskeyWelcomeScreenViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(welcome_vc);
  [welcome_vc loadViewIfNeeded];

  [(id<PromoStyleViewControllerDelegate>)welcome_vc didTapPrimaryActionButton];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Test that exiting the extension dismisses `passkeyNavigationController` and
// deallocates any view controllers pushed onto its navigation stack.
TEST_F(CredentialProviderViewControllerTest,
       DismissesAndDeallocatesPasskeyNavigationControllerOnExit) {
  AttachControllerToWindow();
  UINavigationController* nav_controller = nil;
  __weak UIViewController* weak_pushed_vc = nil;

  @autoreleasepool {
    [controller_ showWelcomeScreenWithPurpose:PasskeyWelcomeScreenPurpose::
                                                  kReauthenticate
                                   completion:^(UINavigationController*){
                                   }];

    nav_controller =
        ObjCCast<UINavigationController>(controller_.presentedViewController);
    ASSERT_TRUE(nav_controller);
    EXPECT_EQ(nav_controller.presentationController.delegate, controller_);

    UIViewController* pushed_vc = [[UIViewController alloc] init];
    [nav_controller pushViewController:pushed_vc animated:NO];
    ASSERT_EQ(nav_controller.viewControllers.count, 2u);

    weak_pushed_vc = pushed_vc;

    [controller_
        userCancelledRequestWithErrorCode:ASExtensionErrorCodeUserCanceled];
  }

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
  EXPECT_TRUE(controller_.didDismissViewController);
  EXPECT_EQ(nav_controller.viewControllers.count, 0u);
  EXPECT_TRUE(WaitForDeallocation(weak_pushed_vc));

  // Subsequent background notifications after exit should be ignored rather
  // than invoking `cancelRequestWithError:` again on `extensionContext`.
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSExtensionHostDidEnterBackgroundNotification
                    object:nil];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidEnterBackgroundNotification
                    object:nil];
}

// Test that posting `NSExtensionHostDidEnterBackgroundNotification` dismisses
// `passkeyNavigationController` and cancels the extension request with
// `ASExtensionErrorCodeUserCanceled`.
TEST_F(
    CredentialProviderViewControllerTest,
    EnteringBackgroundDismissesPasskeyNavigationControllerAndCancelsRequest) {
  AttachControllerToWindow();
  UINavigationController* nav_controller = nil;
  __weak UIViewController* weak_pushed_vc = nil;

  @autoreleasepool {
    [controller_ showWelcomeScreenWithPurpose:PasskeyWelcomeScreenPurpose::
                                                  kReauthenticate
                                   completion:^(UINavigationController*){
                                   }];

    nav_controller =
        ObjCCast<UINavigationController>(controller_.presentedViewController);
    ASSERT_TRUE(nav_controller);

    UIViewController* pushed_vc = [[UIViewController alloc] init];
    [nav_controller pushViewController:pushed_vc animated:NO];
    ASSERT_EQ(nav_controller.viewControllers.count, 2u);

    weak_pushed_vc = pushed_vc;

    [[NSNotificationCenter defaultCenter]
        postNotificationName:NSExtensionHostDidEnterBackgroundNotification
                      object:nil];
  }

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
  EXPECT_TRUE(controller_.didDismissViewController);
  EXPECT_EQ(nav_controller.viewControllers.count, 0u);
  EXPECT_TRUE(WaitForDeallocation(weak_pushed_vc));
}

// Test that posting `NSExtensionHostDidEnterBackgroundNotification` while
// `ConsentViewController` is presented stops `consentCoordinator`, dismisses
// `ConsentViewController`, and cancels the extension request with
// `ASExtensionErrorCodeUserCanceled`.
TEST_F(
    CredentialProviderViewControllerTest,
    EnteringBackgroundDuringExtensionConfigurationStopsConsentCoordinatorAndCancelsRequest) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[]);
  [controller_ prepareInterfaceForExtensionConfiguration];
  EXPECT_TRUE([controller_.presentedViewController
      isKindOfClass:[ConsentViewController class]]);
  EXPECT_FALSE(controller_.didDismissViewController);

  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSExtensionHostDidEnterBackgroundNotification
                    object:nil];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
  EXPECT_TRUE(controller_.didDismissViewController);
}

// Tests that `prepareInterfaceForUserChoosingTextToInsert` followed by
// `viewWillAppear:` validates the user, reauthenticates, and presents the
// credential list in text-to-insert mode where selecting a credential opens its
// details and selecting a field completes with
// `completeRequestWithTextToInsert:`.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceForUserChoosingTextToInsertCompletesWithSelectedText) {
  AttachControllerToWindow();
  ArchivableCredential* password = TestPasswordCredential();
  CreateStoreWithCredentials(@[ password ]);

  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ viewWillAppear:NO];

  ASSERT_TRUE(presented_vc_future_.Wait());
  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(presented_vc_future_.Get());
  ASSERT_TRUE(nav_controller);
  CredentialListViewController* list_vc =
      ObjCCast<CredentialListViewController>(nav_controller.topViewController);
  ASSERT_TRUE(list_vc);

  // Wait for `CredentialListMediator` to load credentials onto the list.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^BOOL {
        return [list_vc.tableView numberOfSections] == 1 &&
               [list_vc.tableView numberOfRowsInSection:0] == 1;
      }));

  // Select the credential row; in text-to-insert mode this pushes details.
  [list_vc tableView:list_vc.tableView
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:0 inSection:0]];
  CredentialDetailsViewController* details_vc =
      ObjCCast<CredentialDetailsViewController>(
          nav_controller.topViewController);
  ASSERT_TRUE(details_vc);
  EXPECT_TRUE(details_vc.forTextToInsert);
  [details_vc loadViewIfNeeded];

  // Select the password row (row 2) to insert the password text.
  [details_vc tableView:details_vc.tableView
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:2 inSection:0]];

  ASSERT_TRUE(completed_text_to_insert_future_.Wait());
  EXPECT_NSEQ(completed_text_to_insert_future_.Get(), kTestPassword);
  EXPECT_EQ(fake_reauth_module_.clearAuthValidityCallCount, 2u);

  // Dismissing the modal during cleanup triggers `-viewWillAppear:`, which
  // must not re-register background observers and cancel the already-completed
  // request when the extension host backgrounds.
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSExtensionHostDidEnterBackgroundNotification
                    object:nil];
  EXPECT_FALSE(cancel_error_future_.IsReady());
}

// Tests that `prepareInterfaceForUserChoosingTextToInsert` shows
// `StaleCredentialsViewController` when managed user validation fails.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceForTextToInsertWithInvalidUserShowsStaleCredentials) {
  AttachControllerToWindow();
  [GetGroupUserDefaults()
      setObject:kTestManagedUserId
         forKey:AppGroupUserDefaultsCredentialProviderManagedUserID()];
  fake_account_verificator_.isValid = NO;

  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ viewWillAppear:NO];

  ASSERT_TRUE(presented_vc_future_.Wait());
  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(presented_vc_future_.Get());
  ASSERT_TRUE(nav_controller);
  EXPECT_TRUE([nav_controller.topViewController
      isKindOfClass:[StaleCredentialsViewController class]]);
}

// Tests that `prepareInterfaceForUserChoosingTextToInsert` exits with
// `ASExtensionErrorCodeFailed` when reauthentication fails.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceForTextToInsertWithReauthFailureExitsWithFailedError) {
  AttachControllerToWindow();
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;

  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ viewWillAppear:NO];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
  EXPECT_FALSE(controller_.presentedViewController);
}

// Tests that `userSelectedTextToInsert:` fails with
// `ASExtensionErrorCodeFailed` for empty text during an active session.
TEST_F(CredentialProviderViewControllerTest,
       UserSelectedTextToInsertHandlesEmptyText) {
  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ userSelectedTextToInsert:@""];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Tests that `userSelectedTextToInsert:` fails with
// `ASExtensionErrorCodeFailed` for `nil` text during an active session.
TEST_F(CredentialProviderViewControllerTest,
       UserSelectedTextToInsertHandlesNilText) {
  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ userSelectedTextToInsert:nil];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

// Tests that `userSelectedTextToInsert:` is ignored when no text-to-insert
// session is active.
TEST_F(CredentialProviderViewControllerTest,
       UserSelectedTextToInsertIgnoredWithoutActiveSession) {
  [controller_ userSelectedTextToInsert:@"secret"];

  EXPECT_FALSE(completed_text_to_insert_future_.IsReady());
  EXPECT_FALSE(cancel_error_future_.IsReady());
}

// Tests that entering the background while text-to-insert validation is in
// flight cancels with `ASExtensionErrorCodeUserCanceled` and suppresses late
// credential list presentation.
TEST_F(CredentialProviderViewControllerTest,
       EnteringBackgroundDuringTextToInsertCancelsAndSuppressesPresentation) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);

  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ viewWillAppear:NO];

  // Enter background before the async managed-user validation / reauth
  // callbacks run on the main queue.
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSExtensionHostDidEnterBackgroundNotification
                    object:nil];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);

  // Drain pending main-queue callbacks (e.g. `validateUserWithCompletion:`) and
  // verify nothing is presented.
  DrainMainQueue();
  EXPECT_FALSE(presented_vc_future_.IsReady());
  EXPECT_FALSE(controller_.presentedViewController);
}

// Tests that tapping Cancel on the credential list in text-to-insert mode
// exits with `ASExtensionErrorCodeUserCanceled`.
TEST_F(CredentialProviderViewControllerTest,
       PrepareInterfaceForTextToInsertCancelExitsWithUserCanceled) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);

  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ viewWillAppear:NO];

  ASSERT_TRUE(presented_vc_future_.Wait());
  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(presented_vc_future_.Get());
  ASSERT_TRUE(nav_controller);
  CredentialListViewController* list_vc =
      ObjCCast<CredentialListViewController>(nav_controller.topViewController);
  ASSERT_TRUE(list_vc);
  EXPECT_TRUE(list_vc.forTextToInsert);
  [list_vc loadViewIfNeeded];

  UIBarButtonItem* cancel_button = list_vc.navigationItem.leftBarButtonItem;
  ASSERT_TRUE(cancel_button);
  ASSERT_TRUE([[UIApplication sharedApplication] sendAction:cancel_button.action
                                                         to:cancel_button.target
                                                       from:cancel_button
                                                   forEvent:nil]);

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
}

// Tests that `prepareCredentialListForServiceIdentifiers:` clears pending
// text-to-insert state from a prior
// `prepareInterfaceForUserChoosingTextToInsert` call.
TEST_F(CredentialProviderViewControllerTest,
       PrepareCredentialListClearsPendingTextToInsertState) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);

  ASCredentialServiceIdentifier* identifier =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:kTestServiceIdentifier
                        type:ASCredentialServiceIdentifierTypeURL];
  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ prepareCredentialListForServiceIdentifiers:@[ identifier ]];
  [controller_ viewWillAppear:NO];

  ASSERT_TRUE(presented_vc_future_.Wait());
  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(presented_vc_future_.Get());
  ASSERT_TRUE(nav_controller);
  CredentialListViewController* list_vc =
      ObjCCast<CredentialListViewController>(nav_controller.topViewController);
  ASSERT_TRUE(list_vc);
  EXPECT_FALSE(list_vc.forTextToInsert);
}

// Tests that a competing `prepare*` call while text-to-insert validation is in
// flight cancels the stale text-to-insert presentation.
TEST_F(CredentialProviderViewControllerTest,
       CompetingPrepareInvalidatesInFlightTextToInsertValidation) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);

  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ viewWillAppear:NO];

  // A competing `prepare*` arrives before the async validation completes.
  ASCredentialServiceIdentifier* identifier =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:kTestServiceIdentifier
                        type:ASCredentialServiceIdentifierTypeURL];
  [controller_ prepareCredentialListForServiceIdentifiers:@[ identifier ]];

  DrainMainQueue();
  EXPECT_FALSE(presented_vc_future_.IsReady());
}

// Tests that background observers are re-registered when the view controller is
// reused for a subsequent text-to-insert request after cleanup.
TEST_F(CredentialProviderViewControllerTest,
       BackgroundObserverReRegisteredOnViewControllerReuse) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);

  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ viewWillAppear:NO];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSExtensionHostDidEnterBackgroundNotification
                    object:nil];
  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);

  // Reuse the same view controller for a second text-to-insert request and
  // verify backgrounding still cancels it.
  cancel_error_future_.Clear();
  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ viewWillAppear:NO];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSExtensionHostDidEnterBackgroundNotification
                    object:nil];
  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
}

// Tests that a competing `prepare*` entry point clears pending
// `serviceIdentifiers` and cached authentication validity so `viewWillAppear:`
// does not launch a stale credential list.
TEST_F(CredentialProviderViewControllerTest,
       CompetingPrepareClearsPendingServiceIdentifiersAndAuthValidity) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);

  ASCredentialServiceIdentifier* identifier =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:kTestServiceIdentifier
                        type:ASCredentialServiceIdentifierTypeURL];
  [controller_ prepareCredentialListForServiceIdentifiers:@[ identifier ]];
  EXPECT_EQ(fake_reauth_module_.clearAuthValidityCallCount, 1u);

  // A competing extension-configuration request arrives before
  // `viewWillAppear:` and presents `ConsentViewController`.
  [controller_ prepareInterfaceForExtensionConfiguration];
  EXPECT_EQ(fake_reauth_module_.clearAuthValidityCallCount, 2u);
  ASSERT_TRUE(presented_vc_future_.Wait());
  EXPECT_TRUE(
      [presented_vc_future_.Get() isKindOfClass:[ConsentViewController class]]);

  // `viewWillAppear:` must not launch the stale credential list.
  presented_vc_future_.Clear();
  [controller_ viewWillAppear:NO];
  DrainMainQueue();
  EXPECT_FALSE(presented_vc_future_.IsReady());
}

// Tests that entering the background while managed-user validation is pending
// hides the loading indicator immediately and clears auth validity.
TEST_F(CredentialProviderViewControllerTest,
       EnteringBackgroundDuringPendingValidationHidesLoadingIndicator) {
  AttachControllerToWindow();
  [GetGroupUserDefaults()
      setObject:kTestManagedUserId
         forKey:AppGroupUserDefaultsCredentialProviderManagedUserID()];
  fake_account_verificator_.deferValidation = YES;

  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  const NSUInteger clear_count_before_background =
      fake_reauth_module_.clearAuthValidityCallCount;
  [controller_ viewWillAppear:NO];
  ASSERT_TRUE(FindActivityIndicatorView(controller_.view));

  [[NSNotificationCenter defaultCenter]
      postNotificationName:NSExtensionHostDidEnterBackgroundNotification
                    object:nil];

  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeUserCanceled);
  EXPECT_FALSE(FindActivityIndicatorView(controller_.view));
  EXPECT_EQ(fake_reauth_module_.clearAuthValidityCallCount,
            clear_count_before_background + 1u);
}

// Tests that a stale user-validation callback from a superseded request does
// not hide the loading indicator for the active request.
TEST_F(CredentialProviderViewControllerTest,
       StaleValidationCallbackDoesNotHideActiveLoadingIndicator) {
  AttachControllerToWindow();
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);
  [GetGroupUserDefaults()
      setObject:kTestManagedUserId
         forKey:AppGroupUserDefaultsCredentialProviderManagedUserID()];
  fake_account_verificator_.deferValidation = YES;

  // Start Request 1 (text-to-insert) and leave its validation pending.
  [controller_ prepareInterfaceForUserChoosingTextToInsert];
  [controller_ viewWillAppear:NO];
  ASSERT_TRUE(FindActivityIndicatorView(controller_.view));

  // Supersede Request 1 with Request 2 (credential list) while Request 1's
  // validation is still pending.
  ASCredentialServiceIdentifier* identifier =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:kTestServiceIdentifier
                        type:ASCredentialServiceIdentifierTypeURL];
  [controller_ prepareCredentialListForServiceIdentifiers:@[ identifier ]];
  [controller_ viewWillAppear:NO];
  ASSERT_TRUE(FindActivityIndicatorView(controller_.view));

  // Complete Request 1's stale validation; Request 2's spinner must remain
  // attached and nothing should be presented yet.
  [fake_account_verificator_ completeOldestValidationWithResult:YES];
  DrainMainQueue();
  EXPECT_TRUE(FindActivityIndicatorView(controller_.view));
  EXPECT_FALSE(presented_vc_future_.IsReady());

  // Complete Request 2's validation; the spinner is removed and the credential
  // list is presented in non-text-to-insert mode.
  [fake_account_verificator_ completeOldestValidationWithResult:YES];
  ASSERT_TRUE(presented_vc_future_.Wait());
  EXPECT_FALSE(FindActivityIndicatorView(controller_.view));
  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(presented_vc_future_.Get());
  ASSERT_TRUE(nav_controller);
  CredentialListViewController* list_vc =
      ObjCCast<CredentialListViewController>(nav_controller.topViewController);
  ASSERT_TRUE(list_vc);
  EXPECT_FALSE(list_vc.forTextToInsert);
}

// Tests that a competing `prepare*` call while password reauthentication is in
// flight for `prepareInterfaceToProvideCredentialForRequest:` ignores the stale
// reauthentication completion.
TEST_F(CredentialProviderViewControllerTest,
       CompetingPrepareSupersedesInFlightPasswordReauth) {
  AttachControllerToWindow();
  ArchivableCredential* password = TestPasswordCredential();
  CreateStoreWithCredentials(@[ password ]);
  ASPasswordCredentialRequest* request = CreatePasswordRequest(password);

  fake_reauth_module_.shouldSkipReAuth = NO;
  fake_reauth_module_.expectedResult = ReauthenticationResult::kSuccess;

  [controller_ prepareInterfaceToProvideCredentialForRequest:request];
  // Drain main queue so `validateUserWithCompletion:` completes and starts
  // pending reauthentication.
  DrainMainQueue();
  EXPECT_FALSE(completed_password_future_.IsReady());

  // Supersede with a text-to-insert request before reauthentication completes.
  [controller_ prepareInterfaceForUserChoosingTextToInsert];

  // Deliver the stale password reauthentication result; it must be ignored.
  [fake_reauth_module_ returnMockedReauthenticationResult];
  DrainMainQueue();
  EXPECT_FALSE(completed_password_future_.IsReady());
  EXPECT_FALSE(cancel_error_future_.IsReady());
}

// Tests that a competing `prepare*` call stops an active `ConsentCoordinator`
// started by `prepareInterfaceForExtensionConfiguration`.
TEST_F(CredentialProviderViewControllerTest,
       CompetingPrepareStopsConsentCoordinator) {
  AttachControllerToWindow();
  DrainMainQueue();
  CreateStoreWithCredentials(@[ TestPasswordCredential() ]);

  __block BOOL presentation_completed = NO;
  controller_.onPresentationDidComplete = ^{
    presentation_completed = YES;
  };
  [controller_ prepareInterfaceForExtensionConfiguration];
  UIViewController* consent_vc = controller_.presentedViewController;
  ASSERT_TRUE([consent_vc isKindOfClass:[ConsentViewController class]]);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^BOOL {
        return presentation_completed && !consent_vc.beingPresented &&
               !consent_vc.transitionCoordinator;
      }));
  controller_.onPresentationDidComplete = nil;
  EXPECT_FALSE(controller_.didDismissViewController);

  // Supersede extension configuration with a text-to-insert request.
  presented_vc_future_.Clear();
  [controller_ prepareInterfaceForUserChoosingTextToInsert];

  EXPECT_TRUE(controller_.didDismissViewController);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
      ^BOOL {
        return consent_vc.presentingViewController == nil;
      }));
  EXPECT_FALSE([controller_.presentedViewController
      isKindOfClass:[ConsentViewController class]]);

  // Presenting the superseding flow should now succeed cleanly.
  [controller_ viewWillAppear:NO];
  ASSERT_TRUE(presented_vc_future_.Wait());
  UINavigationController* nav_controller =
      ObjCCast<UINavigationController>(presented_vc_future_.Get());
  ASSERT_TRUE(nav_controller);
  EXPECT_EQ(controller_.presentedViewController, nav_controller);
  CredentialListViewController* list_vc =
      ObjCCast<CredentialListViewController>(nav_controller.topViewController);
  ASSERT_TRUE(list_vc);
  EXPECT_TRUE(list_vc.forTextToInsert);
}

// Tests that a competing `prepare*` call while
// `prepareInterfaceForExtensionConfiguration` has an in-flight trusted vault
// key fetch ignores the stale completion callback.
TEST_F(CredentialProviderViewControllerTest,
       CompetingPrepareInvalidatesInFlightExtensionConfigurationKeyFetch) {
  AttachControllerToWindow();
  [GetGroupUserDefaults()
      setObject:kDefaultGaia
         forKey:AppGroupUserDefaultsCredentialProviderUserID()];
  CreateStoreWithCredentials(@[ TestPasskeyCredential() ]);
  fake_keychain_provider_->SetDeferFetchKeys(true);

  [controller_ prepareInterfaceForExtensionConfiguration];
  EXPECT_FALSE(presented_vc_future_.IsReady());
  EXPECT_FALSE(completed_configuration_future_.IsReady());

  // Supersede extension configuration while the trusted vault key fetch is in
  // flight.
  [controller_ prepareInterfaceForUserChoosingTextToInsert];

  // Deliver the stale key-fetch completion; it must neither present consent
  // nor complete extension configuration.
  fake_keychain_provider_->CompletePendingFetchKeys({GetTestTrustedVaultKey()},
                                                    nil);
  DrainMainQueue();
  EXPECT_FALSE(presented_vc_future_.IsReady());
  EXPECT_FALSE(completed_configuration_future_.IsReady());
  EXPECT_FALSE(controller_.presentedViewController);
}

// Tests that a stale password reauthentication completion does not overwrite
// `userVerificationStatus` for a superseding passkey flow that requires user
// verification.
TEST_F(CredentialProviderViewControllerTest,
       StaleReauthDoesNotMarkSupersedingPasskeyUserVerificationCompleted) {
  AttachControllerToWindow();
  ConfigureEligiblePasskeyCreationDefaults();
  ArchivableCredential* password = TestPasswordCredential();
  CreateStoreWithCredentials(@[ password ]);
  ASPasswordCredentialRequest* password_request =
      CreatePasswordRequest(password);

  fake_reauth_module_.shouldSkipReAuth = NO;
  fake_reauth_module_.expectedResult = ReauthenticationResult::kSuccess;

  [controller_ prepareInterfaceToProvideCredentialForRequest:password_request];
  DrainMainQueue();
  EXPECT_FALSE(completed_password_future_.IsReady());

  // Supersede with a passkey registration request that requires user
  // verification and hold its trusted vault key fetch in flight.
  fake_keychain_provider_->SetDeferFetchKeys(true);
  ASPasskeyCredentialRequest* passkey_request = CreatePasskeyRequest(
      TestPasskeyCredential(),
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceRequired);
  [controller_ prepareInterfaceForPasskeyRegistration:passkey_request];
  DrainMainQueue();

  // Deliver the stale password reauth success; it must be ignored and must not
  // mark user verification as completed for the active passkey request.
  [fake_reauth_module_ returnMockedReauthenticationResult];
  DrainMainQueue();
  EXPECT_FALSE(completed_password_future_.IsReady());

  // Verify user verification is still required (failing reauth fails UV).
  fake_reauth_module_.shouldSkipReAuth = YES;
  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;
  [controller_ performUserVerificationIfNeeded:base::CallbackToBlock(
                                                   uv_future_.GetCallback())];
  ASSERT_TRUE(uv_future_.Wait());
  EXPECT_FALSE(uv_future_.Get());
  ASSERT_TRUE(cancel_error_future_.Wait());
  EXPECT_EQ(cancel_error_future_.Get().code, ASExtensionErrorCodeFailed);
}

}  // namespace
