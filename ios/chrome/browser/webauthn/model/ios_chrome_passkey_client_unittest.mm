// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/webauthn/model/ios_chrome_passkey_client.h"

#import <cstdint>
#import <memory>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/functional/bind.h"
#import "base/test/gmock_callback_support.h"
#import "base/test/protobuf_matchers.h"
#import "base/test/test_future.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/password_manager/core/common/password_manager_pref_names.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/service/sync_user_settings.h"
#import "components/sync/test/mock_sync_service.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "components/webauthn/core/browser/device_authorization/device_authorization_types.h"
#import "components/webauthn/core/browser/device_authorization/mock_device_authorization_service.h"
#import "components/webauthn/ios/ios_passkey_client_commands.h"
#import "components/webauthn/ios/passkey_types.h"
#import "ios/chrome/browser/credential_provider/model/credential_provider_buildflags.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/testing_factories.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/mock_sync_service_utils.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/webauthn/model/ios_device_authorization_service_factory.h"
#import "ios/chrome/browser/webauthn/public/scoped_passkey_keychain_provider_override.h"
#import "ios/chrome/common/credential_provider/passkey_keychain_provider_bridge.h"
#import "ios/chrome/common/credential_provider/test/fake_passkey_keychain_provider.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/testing_application_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

#if BUILDFLAG(IOS_CREDENTIAL_PROVIDER_ENABLED)
#import <optional>

#import "base/test/run_until.h"
#import "components/infobars/core/confirm_infobar_delegate.h"
#import "components/infobars/core/infobar.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/sync/protocol/webauthn_credential_specifics.pb.h"
#import "ios/chrome/browser/credential_provider/model/fake_credential_provider_settings_handler.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ui/base/l10n/l10n_util.h"
#endif  // BUILDFLAG(IOS_CREDENTIAL_PROVIDER_ENABLED)

// Target registered with `CommandDispatcher` strictly for the Embedded ReAuth
// selector, which takes a move-only `base::OnceCallback` by value (unsupported
// by `NSInvocation` / `OCMProtocolMock`). All other `IOSPasskeyClientCommands`
// selectors remain backed by `OCMStrictProtocolMock`.
@interface EmbeddedReAuthCommandTarget : NSObject
@property(nonatomic, readonly) BOOL showPasskeyEmbeddedReAuthCalled;
@property(nonatomic, copy) NSString* lastPackagedLookupToken;
@property(nonatomic, assign) std::string reauthProofToken;
@end

@implementation EmbeddedReAuthCommandTarget

- (void)
    showPasskeyEmbeddedReAuthWithPackagedLookupToken:
        (NSString*)packagedLookupToken
                                            callback:
                                                (webauthn::IOSPasskeyClient::
                                                     EmbeddedReAuthCallback)
                                                    callback {
  _showPasskeyEmbeddedReAuthCalled = YES;
  self.lastPackagedLookupToken = packagedLookupToken;
  std::move(callback).Run(self.reauthProofToken);
}

@end

namespace {

using ::base::test::EqualsProto;
using ::base::test::RunOnceCallback;
using ::testing::_;
using ::testing::Return;

constexpr int32_t kDeviceAuthorizationKeyVersion = 1;
constexpr std::string_view kDeviceAuthorizationKey = "device_authorization_key";

class IOSChromePasskeyClientTest : public PlatformTest {
 public:
  IOSChromePasskeyClientTest() {
    mock_reauth_module_ =
        OCMStrictProtocolMock(@protocol(ReauthenticationProtocol));

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateMockSyncService));
    builder.AddTestingFactory(
        IOSDeviceAuthorizationServiceFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<webauthn::MockDeviceAuthorizationService>));
    builder.AddTestingFactory(
        ReauthenticationServiceFactory::GetInstance(),
        base::BindOnce(
            [](id<ReauthenticationProtocol> module)
                -> std::unique_ptr<KeyedService> {
              return std::make_unique<ReauthenticationService>(module);
            },
            mock_reauth_module_));
    profile_ = std::move(builder).Build();

    fake_web_state_.SetBrowserState(profile_.get());

    sync_service_mock_ = static_cast<syncer::MockSyncService*>(
        SyncServiceFactory::GetForProfile(profile_.get()));
    device_authorization_service_ =
        static_cast<webauthn::MockDeviceAuthorizationService*>(
            IOSDeviceAuthorizationServiceFactory::GetForProfile(
                profile_.get()));

    client_ = std::make_unique<IOSChromePasskeyClient>(&fake_web_state_);
  }

  ~IOSChromePasskeyClientTest() override = default;

#if BUILDFLAG(IOS_CREDENTIAL_PROVIDER_ENABLED)
  struct RegisteredBrowser {
    FakeCredentialProviderSettingsHandler* settings_handler = nil;
    std::unique_ptr<TestBrowser> browser;
  };

  RegisteredBrowser CreateRegisteredBrowser(bool incognito) {
    RegisteredBrowser registered;
    registered.settings_handler =
        [[FakeCredentialProviderSettingsHandler alloc] init];
    registered.browser = std::make_unique<TestBrowser>(
        incognito ? profile_->GetOffTheRecordProfile() : profile_.get());
    [registered.settings_handler
        registerWithCommandDispatcher:registered.browser
                                          ->GetCommandDispatcher()];
    BrowserListFactory::GetForProfile(profile_.get())
        ->AddBrowser(registered.browser.get());
    return registered;
  }

  web::FakeWebState* AppendWebState(Browser* browser, bool is_visible) {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(browser->GetProfile());
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());

    web::FakeWebState* raw_web_state = web_state.get();
    InfoBarManagerImpl::CreateForWebState(raw_web_state);
    browser->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    if (is_visible) {
      raw_web_state->WasShown();
    }
    return raw_web_state;
  }
#endif  // BUILDFLAG(IOS_CREDENTIAL_PROVIDER_ENABLED)

 protected:
  // Wires `client_` to a `CommandDispatcher` backed by `OCMStrictProtocolMock`
  // for all `IOSPasskeyClientCommands` selectors except Embedded ReAuth, which
  // dispatches to `reauth_command_target_` and completes with
  // `reauth_proof_token`.
  EmbeddedReAuthCommandTarget* SetUpEmbeddedReAuthCommandTarget(
      std::string reauth_proof_token) {
    command_dispatcher_ = [[CommandDispatcher alloc] init];
    strict_commands_mock_ =
        OCMStrictProtocolMock(@protocol(IOSPasskeyClientCommands));
    reauth_command_target_ = [[EmbeddedReAuthCommandTarget alloc] init];
    reauth_command_target_.reauthProofToken = std::move(reauth_proof_token);

    SEL selector =
        @selector(showPasskeyEmbeddedReAuthWithPackagedLookupToken:callback:);
    [command_dispatcher_
        startDispatchingToTarget:strict_commands_mock_
                     forProtocol:@protocol(IOSPasskeyClientCommands)];
    [command_dispatcher_ stopDispatchingForSelector:selector];
    [command_dispatcher_ startDispatchingToTarget:reauth_command_target_
                                      forSelector:selector];
    client_->SetIOSPasskeyClientCommandsHandler(
        HandlerForProtocol(command_dispatcher_, IOSPasskeyClientCommands));
    return reauth_command_target_;
  }

  // Signs in a primary account, overrides `PasskeyKeychainProviderBridge` with
  // a `FakePasskeyKeychainProvider`, configures an `OCMStrictProtocolMock`
  // commands handler, and invokes `FetchTrustedVaultKeys()`.
  std::pair<std::vector<trusted_vault::TrustedVaultKeyAndVersion>, bool>
  FetchTrustedVaultKeysWithTestProvider(
      bool is_enrolled,
      std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys,
      bool in_degraded_recoverability,
      bool allow_ui,
      bool expect_dismiss_welcome_screen,
      webauthn::PasskeyUserVerificationStatus user_verification_status =
          webauthn::PasskeyUserVerificationStatus::kNotRequired,
      bool* out_check_degraded_recoverability_called = nullptr) {
    signin::MakePrimaryAccountAvailable(
        IdentityManagerFactory::GetForProfile(profile_.get()),
        "user@example.com", signin::ConsentLevel::kSignin);

    auto provider =
        std::make_unique<FakePasskeyKeychainProvider>(std::move(keys));
    provider->SetIsEnrolled(is_enrolled);
    provider->SetInDegradedRecoverability(in_degraded_recoverability);
    FakePasskeyKeychainProvider* provider_ptr = provider.get();
    PasskeyKeychainProviderBridge* bridge =
        [[PasskeyKeychainProviderBridge alloc]
            initWithPasskeyKeychainProvider:std::move(provider)];
    std::unique_ptr<ScopedPasskeyKeychainProviderBridgeOverride>
        bridge_override =
            ScopedPasskeyKeychainProviderBridgeOverride::MakeAndArmForTesting(
                bridge);

    id<IOSPasskeyClientCommands> strict_commands_handler =
        OCMStrictProtocolMock(@protocol(IOSPasskeyClientCommands));
    if (expect_dismiss_welcome_screen) {
      OCMExpect([strict_commands_handler dismissPasskeyWelcomeScreen]);
    }
    client_->SetIOSPasskeyClientCommandsHandler(strict_commands_handler);

    base::test::TestFuture<
        std::vector<trusted_vault::TrustedVaultKeyAndVersion>, bool>
        future;
    client_->FetchTrustedVaultKeys(webauthn::ReauthenticatePurpose::kEncrypt,
                                   user_verification_status, allow_ui,
                                   future.GetCallback());

    std::pair<std::vector<trusted_vault::TrustedVaultKeyAndVersion>, bool>
        result(future.Get<0>(), future.Get<1>());
    if (out_check_degraded_recoverability_called) {
      *out_check_degraded_recoverability_called =
          provider_ptr->check_degraded_recoverability_call_count() > 0;
    }
    EXPECT_OCMOCK_VERIFY((OCMockObject*)strict_commands_handler);
    return result;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  web::FakeWebState fake_web_state_;
  raw_ptr<syncer::MockSyncService> sync_service_mock_ = nullptr;
  raw_ptr<webauthn::MockDeviceAuthorizationService>
      device_authorization_service_ = nullptr;
  id<ReauthenticationProtocol> mock_reauth_module_ = nil;
  std::unique_ptr<IOSChromePasskeyClient> client_;
  CommandDispatcher* command_dispatcher_ = nil;
  id strict_commands_mock_ = nil;
  EmbeddedReAuthCommandTarget* reauth_command_target_ = nil;
};

// Tests that passkey saving is enabled when all conditions are met.
TEST_F(IOSChromePasskeyClientTest, EnabledWhenAllConditionsMet) {
  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnableService, true);
  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnablePasskeys, true);

  EXPECT_CALL(*(sync_service_mock_->GetMockUserSettings()), GetSelectedTypes())
      .WillRepeatedly(Return(syncer::UserSelectableTypeSet(
          {syncer::UserSelectableType::kPasswords})));

  EXPECT_TRUE(client_->IsGpmPasskeySavingEnabled());
}

// Tests that passkey saving is disabled when password manager is disabled.
TEST_F(IOSChromePasskeyClientTest, PasswordManagerDisabled) {
  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnableService, false);
  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnablePasskeys, true);

  EXPECT_CALL(*(sync_service_mock_->GetMockUserSettings()), GetSelectedTypes())
      .WillRepeatedly(Return(syncer::UserSelectableTypeSet(
          {syncer::UserSelectableType::kPasswords})));

  EXPECT_FALSE(client_->IsGpmPasskeySavingEnabled());
}

// Tests that passkey saving is disabled when passkeys are disabled.
TEST_F(IOSChromePasskeyClientTest, PasskeysDisabled) {
  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnableService, true);
  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnablePasskeys, false);

  EXPECT_CALL(*(sync_service_mock_->GetMockUserSettings()), GetSelectedTypes())
      .WillRepeatedly(Return(syncer::UserSelectableTypeSet(
          {syncer::UserSelectableType::kPasswords})));

  EXPECT_FALSE(client_->IsGpmPasskeySavingEnabled());
}

// Tests that passkey saving is disabled when password sync is disabled.
TEST_F(IOSChromePasskeyClientTest, PasswordSyncDisabled) {
  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnableService, true);
  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnablePasskeys, true);

  EXPECT_CALL(*(sync_service_mock_->GetMockUserSettings()), GetSelectedTypes())
      .WillRepeatedly(Return(syncer::UserSelectableTypeSet()));

  EXPECT_FALSE(client_->IsGpmPasskeySavingEnabled());
}

// Tests that passkey saving is disabled when sync service is null.
TEST_F(IOSChromePasskeyClientTest, SyncServiceNull) {
  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                            KeyedServiceTestingFactoryIOS{});
  auto profile = std::move(builder).Build();
  web::FakeWebState fake_web_state;
  fake_web_state.SetBrowserState(profile.get());
  IOSChromePasskeyClient client(&fake_web_state);

  EXPECT_FALSE(client.IsGpmPasskeySavingEnabled());
}

// Tests that passkey saving is enabled in Incognito if the original profile has
// sync enabled.
TEST_F(IOSChromePasskeyClientTest, IncognitoOriginalSyncEnabled) {
  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnableService, true);
  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnablePasskeys, true);

  EXPECT_CALL(*(sync_service_mock_->GetMockUserSettings()), GetSelectedTypes())
      .WillRepeatedly(Return(syncer::UserSelectableTypeSet(
          {syncer::UserSelectableType::kPasswords})));

  ProfileIOS* incognito_profile = profile_->GetOffTheRecordProfile();

  web::FakeWebState incognito_web_state;
  incognito_web_state.SetBrowserState(incognito_profile);
  IOSChromePasskeyClient incognito_client(&incognito_web_state);

  EXPECT_TRUE(incognito_client.IsGpmPasskeySavingEnabled());
}

// Tests that the credential provider promo is shown on passkey creation if the
// credential provider is not enabled on startup.
TEST_F(IOSChromePasskeyClientTest, ShowPromoOnPasskeyCreated) {
  TestingApplicationContext::GetGlobal()->GetLocalState()->SetBoolean(
      password_manager::prefs::kCredentialProviderEnabledOnStartup, false);

  id mock_commands_handler =
      OCMProtocolMock(@protocol(IOSPasskeyClientCommands));
  OCMExpect(
      [mock_commands_handler showCredentialProviderPromoOnPasskeyCreated]);

  client_->SetIOSPasskeyClientCommandsHandler(mock_commands_handler);
  client_->OnPasskeyCreated();

  EXPECT_OCMOCK_VERIFY(mock_commands_handler);
}

// Tests that the credential provider promo is not shown on passkey creation if
// the credential provider is already enabled on startup.
TEST_F(IOSChromePasskeyClientTest, DoNotShowPromoOnPasskeyCreated) {
  TestingApplicationContext::GetGlobal()->GetLocalState()->SetBoolean(
      password_manager::prefs::kCredentialProviderEnabledOnStartup, true);

  id mock_commands_handler =
      OCMProtocolMock(@protocol(IOSPasskeyClientCommands));
  [[mock_commands_handler reject] showCredentialProviderPromoOnPasskeyCreated];

  client_->SetIOSPasskeyClientCommandsHandler(mock_commands_handler);
  client_->OnPasskeyCreated();

  EXPECT_OCMOCK_VERIFY(mock_commands_handler);
}

// Tests that automatic passkey upgrade is enabled by default and follows the
// pref value.
TEST_F(IOSChromePasskeyClientTest, AutomaticPasskeyUpgradePref) {
  EXPECT_TRUE(client_->IsAutomaticPasskeyUpgradeEnabled());

  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kAutomaticPasskeyUpgrades, false);
  EXPECT_FALSE(client_->IsAutomaticPasskeyUpgradeEnabled());

  profile_->GetPrefs()->SetBoolean(
      password_manager::prefs::kAutomaticPasskeyUpgrades, true);
  EXPECT_TRUE(client_->IsAutomaticPasskeyUpgradeEnabled());
}

// Tests that the fetched device authorization keys are passed directly to the
// caller without triggering Embedded ReAuth.
TEST_F(IOSChromePasskeyClientTest, FetchDeviceAuthorizationKeys) {
  webauthn::DeviceAuthorizationKeys keys;
  webauthn::DeviceAuthorizationKey* key = keys.add_keys();
  key->set_version(kDeviceAuthorizationKeyVersion);
  key->set_key(kDeviceAuthorizationKey);
  EXPECT_CALL(*device_authorization_service_, GetOrFetchKeys)
      .WillOnce(RunOnceCallback<0>(webauthn::DeviceAuthFetchResult(keys)));
  EXPECT_CALL(*device_authorization_service_, FetchKeysWithReAuthToken)
      .Times(0);

  id strict_commands_handler =
      OCMStrictProtocolMock(@protocol(IOSPasskeyClientCommands));
  client_->SetIOSPasskeyClientCommandsHandler(strict_commands_handler);

  base::test::TestFuture<webauthn::DeviceAuthFetchResult> future;
  client_->FetchDeviceAuthorizationKeys(/*allow_reauth=*/true,
                                        future.GetCallback());

  const webauthn::DeviceAuthorizationKeys* fetched_keys = future.Get().keys();
  ASSERT_TRUE(fetched_keys);
  EXPECT_THAT(*fetched_keys, EqualsProto(keys));
  EXPECT_OCMOCK_VERIFY(strict_commands_handler);
}

// Tests that a `kError` result from `GetOrFetchKeys` is forwarded directly
// without triggering Embedded ReAuth.
TEST_F(IOSChromePasskeyClientTest, FetchDeviceAuthorizationKeysError) {
  EXPECT_CALL(*device_authorization_service_, GetOrFetchKeys)
      .WillOnce(RunOnceCallback<0>(webauthn::DeviceAuthFetchResult()));
  EXPECT_CALL(*device_authorization_service_, FetchKeysWithReAuthToken)
      .Times(0);

  id strict_commands_handler =
      OCMStrictProtocolMock(@protocol(IOSPasskeyClientCommands));
  client_->SetIOSPasskeyClientCommandsHandler(strict_commands_handler);

  base::test::TestFuture<webauthn::DeviceAuthFetchResult> future;
  client_->FetchDeviceAuthorizationKeys(/*allow_reauth=*/true,
                                        future.GetCallback());

  EXPECT_EQ(future.Get().status(),
            webauthn::DeviceAuthFetchResult::Status::kError);
  EXPECT_OCMOCK_VERIFY(strict_commands_handler);
}

// Tests that when `GetOrFetchKeys` requires ReAuth, the client shows the
// embedded ReAuth UI and retries fetching keys with the returned ReAuth proof
// token.
TEST_F(IOSChromePasskeyClientTest, FetchDeviceAuthorizationKeysReAuthSucceeds) {
  webauthn::DeviceAuthorizationReAuthParams reauth_params;
  reauth_params.set_plt("test_packaged_lookup_token");

  webauthn::DeviceAuthorizationKeys keys;
  webauthn::DeviceAuthorizationKey* key = keys.add_keys();
  key->set_version(kDeviceAuthorizationKeyVersion);
  key->set_key(kDeviceAuthorizationKey);

  EXPECT_CALL(*device_authorization_service_, GetOrFetchKeys)
      .WillOnce(
          RunOnceCallback<0>(webauthn::DeviceAuthFetchResult(reauth_params)));
  EXPECT_CALL(*device_authorization_service_,
              FetchKeysWithReAuthToken("test_reauth_proof_token", _))
      .WillOnce(RunOnceCallback<1>(webauthn::DeviceAuthFetchResult(keys)));

  EmbeddedReAuthCommandTarget* reauth_target =
      SetUpEmbeddedReAuthCommandTarget("test_reauth_proof_token");

  base::test::TestFuture<webauthn::DeviceAuthFetchResult> future;
  client_->FetchDeviceAuthorizationKeys(/*allow_reauth=*/true,
                                        future.GetCallback());

  const webauthn::DeviceAuthorizationKeys* fetched_keys = future.Get().keys();
  ASSERT_TRUE(fetched_keys);
  EXPECT_THAT(*fetched_keys, EqualsProto(keys));
  EXPECT_TRUE(reauth_target.showPasskeyEmbeddedReAuthCalled);
  EXPECT_NSEQ(reauth_target.lastPackagedLookupToken,
              @"test_packaged_lookup_token");
  EXPECT_OCMOCK_VERIFY(strict_commands_mock_);
}

// Tests that when the embedded ReAuth flow fails (returns an empty ReAuth proof
// token), `FetchDeviceAuthorizationKeys` returns an error without retrying.
TEST_F(IOSChromePasskeyClientTest, FetchDeviceAuthorizationKeysReAuthFails) {
  webauthn::DeviceAuthorizationReAuthParams reauth_params;
  reauth_params.set_plt("test_packaged_lookup_token");

  EXPECT_CALL(*device_authorization_service_, GetOrFetchKeys)
      .WillOnce(
          RunOnceCallback<0>(webauthn::DeviceAuthFetchResult(reauth_params)));
  EXPECT_CALL(*device_authorization_service_, FetchKeysWithReAuthToken)
      .Times(0);

  EmbeddedReAuthCommandTarget* reauth_target =
      SetUpEmbeddedReAuthCommandTarget("");

  base::test::TestFuture<webauthn::DeviceAuthFetchResult> future;
  client_->FetchDeviceAuthorizationKeys(/*allow_reauth=*/true,
                                        future.GetCallback());

  EXPECT_EQ(future.Get().status(),
            webauthn::DeviceAuthFetchResult::Status::kError);
  EXPECT_TRUE(reauth_target.showPasskeyEmbeddedReAuthCalled);
  EXPECT_NSEQ(reauth_target.lastPackagedLookupToken,
              @"test_packaged_lookup_token");
  EXPECT_OCMOCK_VERIFY(strict_commands_mock_);
}

// Tests that when ReAuth is required but `allow_reauth` is `false`,
// `FetchDeviceAuthorizationKeys` returns an error without presenting ReAuth UI
// or retrying.
TEST_F(IOSChromePasskeyClientTest,
       FetchDeviceAuthorizationKeysReAuthNotAllowed) {
  webauthn::DeviceAuthorizationReAuthParams reauth_params;
  reauth_params.set_plt("test_packaged_lookup_token");

  EXPECT_CALL(*device_authorization_service_, GetOrFetchKeys)
      .WillOnce(
          RunOnceCallback<0>(webauthn::DeviceAuthFetchResult(reauth_params)));
  EXPECT_CALL(*device_authorization_service_, FetchKeysWithReAuthToken)
      .Times(0);

  id<IOSPasskeyClientCommands> strict_commands_handler =
      OCMStrictProtocolMock(@protocol(IOSPasskeyClientCommands));
  client_->SetIOSPasskeyClientCommandsHandler(strict_commands_handler);

  base::test::TestFuture<webauthn::DeviceAuthFetchResult> future;
  client_->FetchDeviceAuthorizationKeys(/*allow_reauth=*/false,
                                        future.GetCallback());

  EXPECT_EQ(future.Get().status(),
            webauthn::DeviceAuthFetchResult::Status::kError);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)strict_commands_handler);
}

// Tests that when ReAuth is required with an empty Packaged Lookup Token,
// `FetchDeviceAuthorizationKeys` returns an error without presenting ReAuth UI
// or retrying.
TEST_F(IOSChromePasskeyClientTest,
       FetchDeviceAuthorizationKeysReAuthMissingPackagedLookupToken) {
  webauthn::DeviceAuthorizationReAuthParams reauth_params;

  EXPECT_CALL(*device_authorization_service_, GetOrFetchKeys)
      .WillOnce(
          RunOnceCallback<0>(webauthn::DeviceAuthFetchResult(reauth_params)));
  EXPECT_CALL(*device_authorization_service_, FetchKeysWithReAuthToken)
      .Times(0);

  id strict_commands_handler =
      OCMStrictProtocolMock(@protocol(IOSPasskeyClientCommands));
  client_->SetIOSPasskeyClientCommandsHandler(strict_commands_handler);

  base::test::TestFuture<webauthn::DeviceAuthFetchResult> future;
  client_->FetchDeviceAuthorizationKeys(/*allow_reauth=*/true,
                                        future.GetCallback());

  EXPECT_EQ(future.Get().status(),
            webauthn::DeviceAuthFetchResult::Status::kError);
  EXPECT_OCMOCK_VERIFY(strict_commands_handler);
}

// Tests that when ReAuth is required with a null command handler,
// `FetchDeviceAuthorizationKeys` returns an error without retrying.
TEST_F(IOSChromePasskeyClientTest,
       FetchDeviceAuthorizationKeysReAuthNullCommandHandler) {
  webauthn::DeviceAuthorizationReAuthParams reauth_params;
  reauth_params.set_plt("test_packaged_lookup_token");

  EXPECT_CALL(*device_authorization_service_, GetOrFetchKeys)
      .WillOnce(
          RunOnceCallback<0>(webauthn::DeviceAuthFetchResult(reauth_params)));
  EXPECT_CALL(*device_authorization_service_, FetchKeysWithReAuthToken)
      .Times(0);

  client_->SetIOSPasskeyClientCommandsHandler(nil);

  base::test::TestFuture<webauthn::DeviceAuthFetchResult> future;
  client_->FetchDeviceAuthorizationKeys(/*allow_reauth=*/true,
                                        future.GetCallback());

  EXPECT_EQ(future.Get().status(),
            webauthn::DeviceAuthFetchResult::Status::kError);
}

// Tests that fetching device authorization keys fails when the device
// authorization service is null.
TEST_F(IOSChromePasskeyClientTest, DeviceAuthorizationServiceNull) {
  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(IOSDeviceAuthorizationServiceFactory::GetInstance(),
                            KeyedServiceTestingFactoryIOS{});
  auto profile = std::move(builder).Build();
  web::FakeWebState fake_web_state;
  fake_web_state.SetBrowserState(profile.get());
  IOSChromePasskeyClient client(&fake_web_state);

  base::test::TestFuture<webauthn::DeviceAuthFetchResult> future;
  client.FetchDeviceAuthorizationKeys(/*allow_reauth=*/true,
                                      future.GetCallback());

  EXPECT_EQ(future.Get().status(),
            webauthn::DeviceAuthFetchResult::Status::kError);
}

// Tests that when `allow_ui` is `false` and the account is not enrolled,
// `FetchTrustedVaultKeys` returns empty keys without presenting UI.
TEST_F(IOSChromePasskeyClientTest, FetchTrustedVaultKeysNotEnrolledSilent) {
  auto [keys, did_complete_uv] = FetchTrustedVaultKeysWithTestProvider(
      /*is_enrolled=*/false, /*keys=*/{},
      /*in_degraded_recoverability=*/false, /*allow_ui=*/false,
      /*expect_dismiss_welcome_screen=*/false);

  EXPECT_TRUE(keys.empty());
  EXPECT_FALSE(did_complete_uv);
}

// Tests that when `allow_ui` is `false` and fetched keys are empty,
// `FetchTrustedVaultKeys` returns empty keys without presenting UI.
TEST_F(IOSChromePasskeyClientTest, FetchTrustedVaultKeysEmptyKeysSilent) {
  auto [keys, did_complete_uv] = FetchTrustedVaultKeysWithTestProvider(
      /*is_enrolled=*/true, /*keys=*/{},
      /*in_degraded_recoverability=*/false, /*allow_ui=*/false,
      /*expect_dismiss_welcome_screen=*/false);

  EXPECT_TRUE(keys.empty());
  EXPECT_FALSE(did_complete_uv);
}

// Tests that when `allow_ui` is `false` and the account is in degraded
// recoverability, `FetchTrustedVaultKeys` skips the degraded recoverability
// check and returns the fetched keys without presenting UI.
TEST_F(IOSChromePasskeyClientTest,
       FetchTrustedVaultKeysDegradedRecoverabilitySilent) {
  const trusted_vault::TrustedVaultKeyAndVersion test_key(
      std::vector<uint8_t>(32u, 1), /*version=*/42);
  bool check_degraded_recoverability_called = true;
  auto [keys, did_complete_uv] = FetchTrustedVaultKeysWithTestProvider(
      /*is_enrolled=*/true, {test_key},
      /*in_degraded_recoverability=*/true, /*allow_ui=*/false,
      /*expect_dismiss_welcome_screen=*/false,
      webauthn::PasskeyUserVerificationStatus::kNotRequired,
      &check_degraded_recoverability_called);

  EXPECT_FALSE(check_degraded_recoverability_called);
  EXPECT_EQ(keys,
            std::vector<trusted_vault::TrustedVaultKeyAndVersion>{test_key});
  EXPECT_FALSE(did_complete_uv);
}

// Tests that when `allow_ui` is `true` and valid keys are fetched cleanly,
// `FetchTrustedVaultKeys` checks degraded recoverability and dismisses any
// welcome screen on completion.
TEST_F(IOSChromePasskeyClientTest, FetchTrustedVaultKeysInteractiveSuccess) {
  const trusted_vault::TrustedVaultKeyAndVersion test_key(
      std::vector<uint8_t>(32u, 1), /*version=*/42);
  bool check_degraded_recoverability_called = false;
  auto [keys, did_complete_uv] = FetchTrustedVaultKeysWithTestProvider(
      /*is_enrolled=*/true, {test_key},
      /*in_degraded_recoverability=*/false, /*allow_ui=*/true,
      /*expect_dismiss_welcome_screen=*/true,
      webauthn::PasskeyUserVerificationStatus::kNotRequired,
      &check_degraded_recoverability_called);

  EXPECT_TRUE(check_degraded_recoverability_called);
  EXPECT_EQ(keys,
            std::vector<trusted_vault::TrustedVaultKeyAndVersion>{test_key});
  EXPECT_FALSE(did_complete_uv);
}

// Tests that when `user_verification_status` is `kRequired` and local
// reauthentication succeeds, `FetchTrustedVaultKeys` returns the keys and sets
// `did_complete_uv` to `true`.
TEST_F(IOSChromePasskeyClientTest,
       FetchTrustedVaultKeysLocalReauthSuccessSetsUvCompleted) {
  const trusted_vault::TrustedVaultKeyAndVersion test_key(
      std::vector<uint8_t>(32u, 1), /*version=*/42);

  OCMExpect([mock_reauth_module_ canAttemptReauth]).andReturn(YES);
  OCMExpect([mock_reauth_module_
      attemptReauthWithLocalizedReason:[OCMArg any]
                  canReusePreviousAuth:NO
                               handler:[OCMArg checkWithBlock:^BOOL(
                                                   ReauthenticationResultBlock
                                                       completion) {
                                 completion(ReauthenticationResult::kSuccess);
                                 return YES;
                               }]]);

  auto [keys, did_complete_uv] = FetchTrustedVaultKeysWithTestProvider(
      /*is_enrolled=*/true, {test_key},
      /*in_degraded_recoverability=*/false, /*allow_ui=*/true,
      /*expect_dismiss_welcome_screen=*/true,
      webauthn::PasskeyUserVerificationStatus::kRequired);

  EXPECT_EQ(keys,
            std::vector<trusted_vault::TrustedVaultKeyAndVersion>{test_key});
  EXPECT_TRUE(did_complete_uv);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)mock_reauth_module_);
}

// Tests that when `user_verification_status` is `kRequired` and local
// reauthentication fails, `FetchTrustedVaultKeys` returns empty keys and sets
// `did_complete_uv` to `false`.
TEST_F(IOSChromePasskeyClientTest,
       FetchTrustedVaultKeysLocalReauthFailureReturnsEmptyKeysAndUvFalse) {
  const trusted_vault::TrustedVaultKeyAndVersion test_key(
      std::vector<uint8_t>(32u, 1), /*version=*/42);

  OCMExpect([mock_reauth_module_ canAttemptReauth]).andReturn(YES);
  OCMExpect([mock_reauth_module_
      attemptReauthWithLocalizedReason:[OCMArg any]
                  canReusePreviousAuth:NO
                               handler:[OCMArg checkWithBlock:^BOOL(
                                                   ReauthenticationResultBlock
                                                       completion) {
                                 completion(ReauthenticationResult::kFailure);
                                 return YES;
                               }]]);

  auto [keys, did_complete_uv] = FetchTrustedVaultKeysWithTestProvider(
      /*is_enrolled=*/true, {test_key},
      /*in_degraded_recoverability=*/false, /*allow_ui=*/true,
      /*expect_dismiss_welcome_screen=*/true,
      webauthn::PasskeyUserVerificationStatus::kRequired);

  EXPECT_TRUE(keys.empty());
  EXPECT_FALSE(did_complete_uv);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)mock_reauth_module_);
}

// Tests that when `user_verification_status` is `kRequired` and local
// reauthentication returns `kSkipped`, `FetchTrustedVaultKeys` treats it as a
// failure and sets `did_complete_uv` to `false`.
TEST_F(IOSChromePasskeyClientTest,
       FetchTrustedVaultKeysLocalReauthSkippedTreatedAsFailure) {
  const trusted_vault::TrustedVaultKeyAndVersion test_key(
      std::vector<uint8_t>(32u, 1), /*version=*/42);

  OCMExpect([mock_reauth_module_ canAttemptReauth]).andReturn(YES);
  OCMExpect([mock_reauth_module_
      attemptReauthWithLocalizedReason:[OCMArg any]
                  canReusePreviousAuth:NO
                               handler:[OCMArg checkWithBlock:^BOOL(
                                                   ReauthenticationResultBlock
                                                       completion) {
                                 completion(ReauthenticationResult::kSkipped);
                                 return YES;
                               }]]);

  auto [keys, did_complete_uv] = FetchTrustedVaultKeysWithTestProvider(
      /*is_enrolled=*/true, {test_key},
      /*in_degraded_recoverability=*/false, /*allow_ui=*/true,
      /*expect_dismiss_welcome_screen=*/true,
      webauthn::PasskeyUserVerificationStatus::kRequired);

  EXPECT_TRUE(keys.empty());
  EXPECT_FALSE(did_complete_uv);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)mock_reauth_module_);
}

// Tests that when `user_verification_status` is `kRequired` and
// `canAttemptReauth` returns `NO`, `FetchTrustedVaultKeys` returns empty keys
// with `did_complete_uv` set to `false` without attempting reauthentication.
TEST_F(IOSChromePasskeyClientTest,
       FetchTrustedVaultKeysLocalReauthUnavailableReturnsEmptyKeysAndUvFalse) {
  const trusted_vault::TrustedVaultKeyAndVersion test_key(
      std::vector<uint8_t>(32u, 1), /*version=*/42);

  OCMExpect([mock_reauth_module_ canAttemptReauth]).andReturn(NO);

  auto [keys, did_complete_uv] = FetchTrustedVaultKeysWithTestProvider(
      /*is_enrolled=*/true, {test_key},
      /*in_degraded_recoverability=*/false, /*allow_ui=*/true,
      /*expect_dismiss_welcome_screen=*/true,
      webauthn::PasskeyUserVerificationStatus::kRequired);

  EXPECT_TRUE(keys.empty());
  EXPECT_FALSE(did_complete_uv);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)mock_reauth_module_);
}

// Tests that when provider reauthentication succeeds (marking
// `userVerificationStatus` as `kCompleted`) but a subsequent degraded
// recoverability check fails, `FetchTrustedVaultKeys` returns empty keys and
// sets `did_complete_uv` to `false`.
TEST_F(
    IOSChromePasskeyClientTest,
    FetchTrustedVaultKeysReauthSuccessThenDegradedRecoverabilityErrorReturnsUvFalse) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), "user@example.com",
      signin::ConsentLevel::kSignin);

  const trusted_vault::TrustedVaultKeyAndVersion test_key(
      std::vector<uint8_t>(32u, 1), /*version=*/42);
  auto provider = std::make_unique<FakePasskeyKeychainProvider>();
  provider->SetIsEnrolled(true);
  provider->SetReauthenticateResult({test_key});
  provider->SetInDegradedRecoverability(
      false, [NSError errorWithDomain:@"TestErrorDomain" code:1 userInfo:nil]);
  FakePasskeyKeychainProvider* provider_ptr = provider.get();
  PasskeyKeychainProviderBridge* bridge = [[PasskeyKeychainProviderBridge alloc]
      initWithPasskeyKeychainProvider:std::move(provider)];
  std::unique_ptr<ScopedPasskeyKeychainProviderBridgeOverride> bridge_override =
      ScopedPasskeyKeychainProviderBridgeOverride::MakeAndArmForTesting(bridge);

  id<IOSPasskeyClientCommands> mock_passkey_client_handler =
      OCMStrictProtocolMock(@protocol(IOSPasskeyClientCommands));
  OCMExpect([mock_passkey_client_handler
      showPasskeyWelcomeScreenForPurpose:webauthn::PasskeyWelcomeScreenPurpose::
                                             kReauthenticate
                              completion:
                                  [OCMArg
                                      checkWithBlock:^BOOL(
                                          webauthn::PasskeyWelcomeScreenAction
                                              completion) {
                                        completion(nil);
                                        return YES;
                                      }]]);
  OCMExpect([mock_passkey_client_handler dismissPasskeyWelcomeScreen]);
  client_->SetIOSPasskeyClientCommandsHandler(mock_passkey_client_handler);

  base::test::TestFuture<std::vector<trusted_vault::TrustedVaultKeyAndVersion>,
                         bool>
      future;
  client_->FetchTrustedVaultKeys(
      webauthn::ReauthenticatePurpose::kEncrypt,
      webauthn::PasskeyUserVerificationStatus::kRequired, /*allow_ui=*/true,
      future.GetCallback());

  EXPECT_EQ(provider_ptr->reauthenticate_call_count(), 1);
  EXPECT_EQ(provider_ptr->check_degraded_recoverability_call_count(), 1);
  EXPECT_TRUE(future.Get<0>().empty());
  EXPECT_FALSE(future.Get<1>());
  EXPECT_OCMOCK_VERIFY((OCMockObject*)mock_passkey_client_handler);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)mock_reauth_module_);
}

// Tests that destroying `IOSChromePasskeyClient` and its owning `WebState`
// while a local reauthentication prompt is active causes a late reauth callback
// to complete cleanly with empty keys and `did_complete_uv` set to `false`.
TEST_F(IOSChromePasskeyClientTest,
       FetchTrustedVaultKeysClientAndWebStateDestroyedDuringLocalReauth) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), "user@example.com",
      signin::ConsentLevel::kSignin);

  const trusted_vault::TrustedVaultKeyAndVersion test_key(
      std::vector<uint8_t>(32u, 1), /*version=*/42);

  __block ReauthenticationResultBlock captured_completion = nil;
  OCMExpect([mock_reauth_module_ canAttemptReauth]).andReturn(YES);
  OCMExpect([mock_reauth_module_
      attemptReauthWithLocalizedReason:[OCMArg any]
                  canReusePreviousAuth:NO
                               handler:[OCMArg checkWithBlock:^BOOL(
                                                   ReauthenticationResultBlock
                                                       completion) {
                                 captured_completion = [completion copy];
                                 return YES;
                               }]]);

  id<IOSPasskeyClientCommands> mock_passkey_client_handler =
      OCMStrictProtocolMock(@protocol(IOSPasskeyClientCommands));
  OCMExpect([mock_passkey_client_handler dismissPasskeyWelcomeScreen]);

  base::test::TestFuture<std::vector<trusted_vault::TrustedVaultKeyAndVersion>,
                         bool>
      future;

  @autoreleasepool {
    auto provider = std::make_unique<FakePasskeyKeychainProvider>(
        std::vector<trusted_vault::TrustedVaultKeyAndVersion>{test_key});
    provider->SetIsEnrolled(true);
    provider->SetInDegradedRecoverability(false);
    PasskeyKeychainProviderBridge* bridge =
        [[PasskeyKeychainProviderBridge alloc]
            initWithPasskeyKeychainProvider:std::move(provider)];
    std::unique_ptr<ScopedPasskeyKeychainProviderBridgeOverride>
        bridge_override =
            ScopedPasskeyKeychainProviderBridgeOverride::MakeAndArmForTesting(
                bridge);

    auto local_web_state = std::make_unique<web::FakeWebState>();
    local_web_state->SetBrowserState(profile_.get());
    auto local_client =
        std::make_unique<IOSChromePasskeyClient>(local_web_state.get());
    local_client->SetIOSPasskeyClientCommandsHandler(
        mock_passkey_client_handler);
    local_client->FetchTrustedVaultKeys(
        webauthn::ReauthenticatePurpose::kEncrypt,
        webauthn::PasskeyUserVerificationStatus::kRequired, /*allow_ui=*/true,
        future.GetCallback());

    ASSERT_TRUE(captured_completion);
    EXPECT_FALSE(future.IsReady());
  }

  captured_completion(ReauthenticationResult::kSuccess);

  EXPECT_TRUE(future.Get<0>().empty());
  EXPECT_FALSE(future.Get<1>());
  EXPECT_OCMOCK_VERIFY((OCMockObject*)mock_passkey_client_handler);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)mock_reauth_module_);
}

#if BUILDFLAG(IOS_CREDENTIAL_PROVIDER_ENABLED)
// Tests that `ShowPasskeyCreationInfobar` displays an infobar only on the
// `Browser` whose `WebStateList` owns `web_state_`, leaving other windows
// untouched, and routes `Accept()` to the owning `Browser`'s
// `SettingsCommands` handler.
TEST_F(IOSChromePasskeyClientTest,
       ShowPasskeyCreationInfobarScopesToOwningBrowser) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), "user@example.com",
      signin::ConsentLevel::kSignin);

  RegisteredBrowser browser_1 = CreateRegisteredBrowser(/*incognito=*/false);
  RegisteredBrowser browser_2 = CreateRegisteredBrowser(/*incognito=*/false);
  web::FakeWebState* web_state_1 =
      AppendWebState(browser_1.browser.get(), /*is_visible=*/true);
  web::FakeWebState* web_state_2 =
      AppendWebState(browser_2.browser.get(), /*is_visible=*/true);

  IOSChromePasskeyClient client_1(web_state_1);
  sync_pb::WebauthnCredentialSpecifics passkey;
  passkey.set_rp_id("example.com");
  passkey.set_credential_id("credential_id");
  client_1.ShowPasskeyCreationInfobar(passkey);

  InfoBarManagerImpl* infobar_manager_1 =
      InfoBarManagerImpl::FromWebState(web_state_1);
  ASSERT_EQ(1u, infobar_manager_1->infobars().size());
  ConfirmInfoBarDelegate* confirm_delegate =
      infobar_manager_1->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(confirm_delegate);
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_IOS_PASSWORD_MANAGER_ON_ACCOUNT_SAVE_SUBTITLE,
                u"user@example.com"),
            confirm_delegate->GetMessageText());
  EXPECT_EQ(0u,
            InfoBarManagerImpl::FromWebState(web_state_2)->infobars().size());

  EXPECT_TRUE(confirm_delegate->Accept());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return browser_1.settings_handler.showPasswordDetailsCallCount == 1u;
  }));

  EXPECT_FALSE(browser_1.settings_handler.calledInEditMode);
  ASSERT_TRUE(browser_1.settings_handler.lastCredential.has_value());
  ASSERT_TRUE(browser_1.settings_handler.lastCredential->IsPasskey());
  EXPECT_EQ("example.com",
            browser_1.settings_handler.lastCredential->passkey_info->rp_id);
  EXPECT_EQ(0u, browser_2.settings_handler.showPasswordDetailsCallCount);
}

// Tests that `ShowPasskeyCreationInfobar` resolves an Incognito `Browser` from
// the original profile's `BrowserList` and formats the original profile's
// primary account email.
TEST_F(IOSChromePasskeyClientTest,
       ShowPasskeyCreationInfobarIncognitoBrowserUsesOriginalProfileEmail) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), "user@example.com",
      signin::ConsentLevel::kSignin);

  RegisteredBrowser regular_browser =
      CreateRegisteredBrowser(/*incognito=*/false);
  RegisteredBrowser incognito_browser =
      CreateRegisteredBrowser(/*incognito=*/true);
  web::FakeWebState* regular_web_state =
      AppendWebState(regular_browser.browser.get(), /*is_visible=*/true);
  web::FakeWebState* incognito_web_state =
      AppendWebState(incognito_browser.browser.get(), /*is_visible=*/true);

  IOSChromePasskeyClient incognito_client(incognito_web_state);
  sync_pb::WebauthnCredentialSpecifics passkey;
  incognito_client.ShowPasskeyCreationInfobar(passkey);

  EXPECT_EQ(
      0u,
      InfoBarManagerImpl::FromWebState(regular_web_state)->infobars().size());
  InfoBarManagerImpl* incognito_infobar_manager =
      InfoBarManagerImpl::FromWebState(incognito_web_state);
  ASSERT_EQ(1u, incognito_infobar_manager->infobars().size());
  ConfirmInfoBarDelegate* confirm_delegate =
      incognito_infobar_manager->infobars()[0]
          ->delegate()
          ->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(confirm_delegate);
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_IOS_PASSWORD_MANAGER_ON_ACCOUNT_SAVE_SUBTITLE,
                u"user@example.com"),
            confirm_delegate->GetMessageText());
}

// Tests that `ShowPasskeyCreationInfobar` does not add an infobar when no
// primary account is signed in (e.g., if sign-out occurred while async key
// fetching was in flight).
TEST_F(IOSChromePasskeyClientTest, ShowPasskeyCreationInfobarSignedOutNoOp) {
  RegisteredBrowser browser = CreateRegisteredBrowser(/*incognito=*/false);
  web::FakeWebState* web_state =
      AppendWebState(browser.browser.get(), /*is_visible=*/true);

  IOSChromePasskeyClient client(web_state);
  sync_pb::WebauthnCredentialSpecifics passkey;
  client.ShowPasskeyCreationInfobar(passkey);

  EXPECT_EQ(0u, InfoBarManagerImpl::FromWebState(web_state)->infobars().size());
}

// Tests that `ShowPasskeyCreationInfobar` does not add an infobar when
// `web_state_` is not visible.
TEST_F(IOSChromePasskeyClientTest,
       ShowPasskeyCreationInfobarHiddenWebStateNoOp) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), "user@example.com",
      signin::ConsentLevel::kSignin);

  RegisteredBrowser browser = CreateRegisteredBrowser(/*incognito=*/false);
  web::FakeWebState* hidden_web_state =
      AppendWebState(browser.browser.get(), /*is_visible=*/false);

  IOSChromePasskeyClient client(hidden_web_state);
  sync_pb::WebauthnCredentialSpecifics passkey;
  client.ShowPasskeyCreationInfobar(passkey);

  EXPECT_EQ(
      0u,
      InfoBarManagerImpl::FromWebState(hidden_web_state)->infobars().size());
}

// Tests that `ShowPasskeyCreationInfobar` safely no-ops if `web_state_` is
// destroyed while async passkey creation is in flight.
TEST_F(IOSChromePasskeyClientTest,
       ShowPasskeyCreationInfobarDestroyedWebStateNoOp) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), "user@example.com",
      signin::ConsentLevel::kSignin);

  RegisteredBrowser browser = CreateRegisteredBrowser(/*incognito=*/false);
  web::FakeWebState* web_state =
      AppendWebState(browser.browser.get(), /*is_visible=*/true);
  IOSChromePasskeyClient client(web_state);

  browser.browser->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kDefault);

  sync_pb::WebauthnCredentialSpecifics passkey;
  client.ShowPasskeyCreationInfobar(passkey);
}
#endif  // BUILDFLAG(IOS_CREDENTIAL_PROVIDER_ENABLED)

}  // namespace
