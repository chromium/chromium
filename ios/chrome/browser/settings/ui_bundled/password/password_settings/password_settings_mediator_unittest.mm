// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/password/password_settings/password_settings_mediator.h"

#import "base/rand_util.h"
#import "base/test/run_until.h"
#import "base/test/task_environment.h"
#import "components/affiliations/core/browser/fake_affiliation_service.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/password_form_converters.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "components/password_manager/core/browser/ui/saved_passwords_presenter.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "components/sync/base/data_type.h"
#import "components/sync/base/passphrase_enums.h"
#import "components/sync/test/mock_sync_service.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "components/webauthn/core/browser/passkey_sync_bridge.h"
#import "components/webauthn/core/browser/test_passkey_model.h"
#import "ios/chrome/browser/credential_provider/model/features.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/trusted_vault/trusted_vault_client_backend.h"
#import "ios/chrome/browser/signin/model/trusted_vault/trusted_vault_client_backend_factory.h"
#import "ios/chrome/browser/sync/model/sync_observer_bridge.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/webauthn/model/ios_passkey_model_factory.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

using ::password_manager::PasswordForm;
using ::password_manager::SavedPasswordsPresenter;
using ::password_manager::TestPasswordStore;
using ::testing::_;
using ::testing::Return;
using ::testing::WithArg;

using SyncServiceForPasswordTests = testing::NiceMock<syncer::MockSyncService>;

const trusted_vault::SecurityDomainId kPasskeysDomain =
    trusted_vault::SecurityDomainId::kPasskeys;

class MockTrustedVaultClientBackend : public TrustedVaultClientBackend {
 public:
  MockTrustedVaultClientBackend() = default;
  ~MockTrustedVaultClientBackend() override = default;

  MOCK_METHOD(void,
              FetchKeys,
              (id<SystemIdentity> identity,
               trusted_vault::SecurityDomainId security_domain_id,
               KeysWithVersionsFetchedCallback completion),
              (override));
  MOCK_METHOD(void,
              MarkLocalKeysAsStale,
              (id<SystemIdentity> identity,
               trusted_vault::SecurityDomainId security_domain_id,
               base::OnceClosure completion),
              (override));
  MOCK_METHOD(void,
              GetDegradedRecoverabilityStatus,
              (id<SystemIdentity> identity,
               trusted_vault::SecurityDomainId security_domain_id,
               base::OnceCallback<void(bool)> completion),
              (override));
  MOCK_METHOD(void,
              GetIsEnrolled,
              (id<SystemIdentity> identity,
               trusted_vault::SecurityDomainId security_domain_id,
               GetIsEnrolledCallback completion),
              (override));
  MOCK_METHOD(CancelDialogCallback,
              Reauthentication,
              (id<SystemIdentity> identity,
               trusted_vault::SecurityDomainId security_domain_id,
               trusted_vault::TrustedVaultUserActionTriggerForUMA trigger,
               UIViewController* presenting_view_controller,
               CompletionBlock completion),
              (override));
  MOCK_METHOD(CancelDialogCallback,
              FixDegradedRecoverability,
              (id<SystemIdentity> identity,
               trusted_vault::SecurityDomainId security_domain_id,
               UIViewController* presenting_view_controller,
               CompletionBlock completion),
              (override));
  MOCK_METHOD(void,
              ClearLocalData,
              (id<SystemIdentity> identity,
               trusted_vault::SecurityDomainId security_domain_id,
               base::OnceCallback<void(bool)> completion),
              (override));
  MOCK_METHOD(void,
              GetPublicKeyForIdentity,
              (id<SystemIdentity> identity, GetPublicKeyCallback callback),
              (override));
  MOCK_METHOD(void,
              UpdateGPMPinForAccount,
              (id<SystemIdentity> identity,
               trusted_vault::SecurityDomainId security_domain_id,
               UINavigationController* navigationController,
               UIView* brandedNavigationItemTitleView,
               UpdateGPMPinCompletionCallback completion),
              (override));
};

// Sets up the provided mock sync service to respond with the given passphrase
// type and transport active/disabled state.
void SetSyncStatus(SyncServiceForPasswordTests* sync_service,
                   syncer::PassphraseType passphrase_type,
                   bool sync_transport_active = true) {
  ON_CALL(*sync_service, GetTransportState())
      .WillByDefault(
          Return(sync_transport_active
                     ? syncer::SyncService::TransportState::ACTIVE
                     : syncer::SyncService::TransportState::DISABLED));
  ON_CALL(*sync_service, GetActiveDataTypes())
      .WillByDefault(Return(syncer::DataTypeSet({syncer::PASSWORDS})));
  ON_CALL(*(sync_service->GetMockUserSettings()), GetSelectedTypes())
      .WillByDefault(Return(sync_transport_active
                                ? syncer::UserSelectableTypeSet(
                                      {syncer::UserSelectableType::kPasswords})
                                : syncer::UserSelectableTypeSet()));
  ON_CALL(*(sync_service->GetMockUserSettings()), GetAllEncryptedDataTypes())
      .WillByDefault(Return(syncer::DataTypeSet({syncer::PASSWORDS})));
  ON_CALL(*(sync_service->GetMockUserSettings()), GetPassphraseType())
      .WillByDefault(Return(passphrase_type));
}

}  // namespace

class PasswordSettingsMediatorTest : public PlatformTest,
                                     public SavedPasswordsPresenter::Observer {
 protected:
  void SetUp() override {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(
            &password_manager::BuildPasswordStore<TestPasswordStore>));
    builder.AddTestingFactory(
        IOSPasskeyModelFactory::GetInstance(),
        base::BindOnce(&std::make_unique<webauthn::TestPasskeyModel>));
    profile_ = std::move(builder).Build();

    passkey_model_ = static_cast<webauthn::TestPasskeyModel*>(
        IOSPasskeyModelFactory::GetForProfile(profile_.get()));
    profile_store_ =
        base::WrapRefCounted(static_cast<password_manager::TestPasswordStore*>(
            IOSChromeProfilePasswordStoreFactory::GetForProfile(
                profile_.get(), ServiceAccessType::EXPLICIT_ACCESS)
                .get()));
    presenter_ = std::make_unique<SavedPasswordsPresenter>(
        &affiliation_service_, profile_store_, /*account_store=*/nullptr);
    presenter_->AddObserver(this);
    trusted_vault_backend_ =
        std::make_unique<testing::NiceMock<MockTrustedVaultClientBackend>>();
  }

  void TearDown() override {
    presenter_->RemoveObserver(this);
    EXPECT_OCMOCK_VERIFY(consumer_);
    EXPECT_OCMOCK_VERIFY(export_handler_);
    EXPECT_OCMOCK_VERIFY(bulk_move_passwords_to_account_handler_);
    EXPECT_OCMOCK_VERIFY(reauth_module_);
    [mediator_ disconnect];
  }

  void OnSavedPasswordsChanged(
      const password_manager::PasswordStoreChangeList& changes) override {
    saved_passwords_changed_count_++;
  }

  void CreateMediator() {
    mediator_ = [[PasswordSettingsMediator alloc]
           initWithReauthenticationModule:reauth_module_
                  savedPasswordsPresenter:presenter_.get()
                             passkeyModel:passkey_model_
        bulkMovePasswordsToAccountHandler:
            bulk_move_passwords_to_account_handler_
                            exportHandler:export_handler_
                              prefService:profile_->GetPrefs()
                          identityManager:IdentityManagerFactory::GetForProfile(
                                              profile_.get())
                              syncService:&sync_service_
                trustedVaultClientBackend:trusted_vault_backend_.get()
                                 identity:fake_identity_];
    mediator_.consumer = consumer_;
  }

  void AddPassword(std::string url,
                   std::u16string password,
                   PasswordForm::Store store) {
    password_manager::StoredCredential cred;
    cred.username_value = u"user@gmail.com";
    cred.password_value = password_manager::PasswordString(std::move(password));
    cred.url = GURL(url);
    cred.signon_realm = "https://www.example.com/";
    cred.in_store = store;

    size_t prev_count = saved_passwords_changed_count_;
    profile_store_->AddLogin(std::move(cred));
    // AddLogin's completion callback only waits for the password store write,
    // which is not sufficient because SavedPasswordsPresenter performs
    // asynchronous affiliation grouping via AffiliationService before updating
    // its cache and notifying observers. Wait until OnSavedPasswordsChanged
    // fires.
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return saved_passwords_changed_count_ > prev_count; }));
  }

  void AddPasskey() {
    sync_pb::WebauthnCredentialSpecifics passkey;
    passkey.set_sync_id(base::RandBytesAsString(16));
    passkey.set_credential_id(base::RandBytesAsString(16));
    passkey.set_rp_id("abc1.com");
    passkey.set_user_id({1, 2, 3, 4});
    passkey.set_user_name("passkey_username");
    passkey.set_user_display_name("passkey_display_name");

    passkey_model_->AddNewPasskeyForTesting(passkey);
  }

  web::WebTaskEnvironment task_env_;
  SyncServiceForPasswordTests sync_service_;
  affiliations::FakeAffiliationService affiliation_service_;
  size_t saved_passwords_changed_count_ = 0;
  scoped_refptr<TestPasswordStore> profile_store_;
  std::unique_ptr<SavedPasswordsPresenter> presenter_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<webauthn::TestPasskeyModel> passkey_model_;
  id consumer_ = OCMProtocolMock(@protocol(PasswordSettingsConsumer));
  id export_handler_ = OCMProtocolMock(@protocol(PasswordExportHandler));
  id bulk_move_passwords_to_account_handler_ =
      OCMProtocolMock(@protocol(BulkMoveLocalPasswordsToAccountHandler));
  id reauth_module_ = OCMProtocolMock(@protocol(ReauthenticationProtocol));
  PasswordSettingsMediator* mediator_;
  std::unique_ptr<testing::NiceMock<MockTrustedVaultClientBackend>>
      trusted_vault_backend_;
  FakeSystemIdentity* fake_identity_ = [FakeSystemIdentity fakeIdentity1];
};

TEST_F(PasswordSettingsMediatorTest,
       SyncChangeTriggersChangeOnDeviceEncryption) {
  CreateMediator();

  // This was populated when the consumer was initially set.
  [[consumer_ verify] setOnDeviceEncryptionState:
                          PasswordSettingsOnDeviceEncryptionStateNotShown];

  ASSERT_TRUE(
      [mediator_ conformsToProtocol:@protocol(SyncObserverModelBridge)]);
  PasswordSettingsMediator<SyncObserverModelBridge>* syncObserver =
      static_cast<PasswordSettingsMediator<SyncObserverModelBridge>*>(
          mediator_);

  // Set the passphrase type to "Keystore" indicating that we are not yet
  // using on-device encryption.
  SetSyncStatus(&sync_service_, syncer::PassphraseType::kKeystorePassphrase);
  [syncObserver onSyncStateChanged];
  [[consumer_ verify] setOnDeviceEncryptionState:
                          PasswordSettingsOnDeviceEncryptionStateOfferOptIn];

  // Set the passphrase type to "Trusted Vault" meaning on-device encryption is
  // already enabled.
  SetSyncStatus(&sync_service_,
                syncer::PassphraseType::kTrustedVaultPassphrase);
  [syncObserver onSyncStateChanged];
  [[consumer_ verify] setOnDeviceEncryptionState:
                          PasswordSettingsOnDeviceEncryptionStateOptedIn];

  // Turn sync transport off.
  SetSyncStatus(&sync_service_, syncer::PassphraseType::kKeystorePassphrase,
                /*sync_transport_active=*/false);
  [syncObserver onSyncStateChanged];
  [[consumer_ verify] setOnDeviceEncryptionState:
                          PasswordSettingsOnDeviceEncryptionStateNotShown];
}

TEST_F(PasswordSettingsMediatorTest,
       IdentityChangeTriggersChangeOnDeviceEncryption) {
  CreateMediator();
  ASSERT_TRUE(
      [mediator_ conformsToProtocol:@protocol(SyncObserverModelBridge)]);
  PasswordSettingsMediator<IdentityManagerObserving>* syncObserver =
      static_cast<PasswordSettingsMediator<IdentityManagerObserving>*>(
          mediator_);
  const signin::PrimaryAccountChangeEvent event;
  [syncObserver primaryAccountDidChange:event];
  [[consumer_ verify] setOnDeviceEncryptionState:
                          PasswordSettingsOnDeviceEncryptionStateNotShown];
}

// Tests that sync state changes trigger updates to showing the move local
// passwords to account module.
TEST_F(PasswordSettingsMediatorTest,
       SyncChangeTriggersBulkMovePasswordsToAccountChange) {
  CreateMediator();
  ASSERT_TRUE(
      [mediator_ conformsToProtocol:@protocol(SyncObserverModelBridge)]);

  PasswordSettingsMediator<SyncObserverModelBridge>* syncObserver =
      static_cast<PasswordSettingsMediator<SyncObserverModelBridge>*>(
          mediator_);

  [syncObserver onSyncStateChanged];
  [[consumer_ verify] setCanBulkMove:NO localPasswordsCount:0];
}

// Tests that update GPM Pin button is shown for a user that has GPM Pin
// created (has non-degraded recoverability status) and with a bootstrapped
// device (keys being returned from the passkey trusted vault).
TEST_F(PasswordSettingsMediatorTest, ShowsUpdateGPMPinButtonForEligibleUser) {
  SetSyncStatus(&sync_service_, syncer::PassphraseType::kKeystorePassphrase);
  EXPECT_CALL(*trusted_vault_backend_, GetDegradedRecoverabilityStatus(
                                           fake_identity_, kPasskeysDomain, _))
      .WillOnce(WithArg<2>(
          [](auto callback) { std::move(callback).Run(/*status=*/false); }));
  EXPECT_CALL(*trusted_vault_backend_,
              FetchKeys(fake_identity_, kPasskeysDomain, _))
      .WillOnce(WithArg<2>([](auto callback) {
        std::move(callback).Run(
            {trusted_vault::TrustedVaultKeyAndVersion({1, 2, 3}, 1)});
      }));

  CreateMediator();
  [[consumer_ verify] setCanChangeGPMPin:YES];
}

// Tests that update GPM Pin button is not shown for a user that does not have
// GPM Pin created (is in degraded recoverability).
TEST_F(PasswordSettingsMediatorTest,
       DoesNotShowChangeGPMPinButtonWithNoGPMPinCreated) {
  SetSyncStatus(&sync_service_, syncer::PassphraseType::kKeystorePassphrase);
  EXPECT_CALL(*trusted_vault_backend_, GetDegradedRecoverabilityStatus(
                                           fake_identity_, kPasskeysDomain, _))
      .WillOnce(WithArg<2>(
          [](auto callback) { std::move(callback).Run(/*status=*/true); }));

  CreateMediator();
  [[consumer_ verify] setCanChangeGPMPin:NO];
}

// Tests that update GPM Pin button is not shown for a user that has not
// bootstrapped their device (no keys returned from the passkey trusted vault).
TEST_F(PasswordSettingsMediatorTest,
       DoesNotShowChangeGPMPinButtonWhenNotBootstrapped) {
  SetSyncStatus(&sync_service_, syncer::PassphraseType::kKeystorePassphrase);
  EXPECT_CALL(*trusted_vault_backend_, GetDegradedRecoverabilityStatus(
                                           fake_identity_, kPasskeysDomain, _))
      .WillOnce(WithArg<2>(
          [](auto callback) { std::move(callback).Run(/*status=*/false); }));
  EXPECT_CALL(*trusted_vault_backend_,
              FetchKeys(fake_identity_, kPasskeysDomain, _))
      .WillOnce(WithArg<2>([](auto callback) { std::move(callback).Run({}); }));

  CreateMediator();
  [[consumer_ verify] setCanChangeGPMPin:NO];
}

// Test that sync state changes update the visibility of the change GPM Pin
// button.
TEST_F(PasswordSettingsMediatorTest, SyncChangeUpdatesChangeGPMPinButton) {
  SetSyncStatus(&sync_service_, syncer::PassphraseType::kKeystorePassphrase);
  EXPECT_CALL(*trusted_vault_backend_, GetDegradedRecoverabilityStatus(
                                           fake_identity_, kPasskeysDomain, _))
      .WillOnce(WithArg<2>(
          [](auto callback) { std::move(callback).Run(/*status=*/false); }));
  EXPECT_CALL(*trusted_vault_backend_,
              FetchKeys(fake_identity_, kPasskeysDomain, _))
      .WillOnce(WithArg<2>([](auto callback) {
        std::move(callback).Run(
            {trusted_vault::TrustedVaultKeyAndVersion({1, 2, 3}, 1)});
      }));

  CreateMediator();
  [[consumer_ verify] setCanChangeGPMPin:YES];

  ASSERT_TRUE(
      [mediator_ conformsToProtocol:@protocol(SyncObserverModelBridge)]);
  PasswordSettingsMediator<SyncObserverModelBridge>* syncObserver =
      static_cast<PasswordSettingsMediator<SyncObserverModelBridge>*>(
          mediator_);

  // Turn sync transport off and verify the GPM Pin button is hidden without
  // querying the trusted vault backend.
  EXPECT_CALL(*trusted_vault_backend_, GetDegradedRecoverabilityStatus)
      .Times(0);
  SetSyncStatus(&sync_service_, syncer::PassphraseType::kKeystorePassphrase,
                /*sync_transport_active=*/false);
  [syncObserver onSyncStateChanged];
  [[consumer_ verify] setCanChangeGPMPin:NO];
}

// Tests that passwords already in account store and passkeys are not counted
// towards the local passwords count.
TEST_F(PasswordSettingsMediatorTest, CountsProfileStorePasswordsAsLocal) {
  CreateMediator();

  AddPassword("https://www.example.com/1", u"password1",
              PasswordForm::Store::kNotSet);
  [[consumer_ verify] setCanBulkMove:NO localPasswordsCount:1];
  AddPassword("https://www.example.com/2", u"password2",
              PasswordForm::Store::kProfileStore);
  [[consumer_ verify] setCanBulkMove:NO localPasswordsCount:2];

  // Count should not be increased for an account store password.
  AddPassword("https://www.example.com/3", u"password3",
              PasswordForm::Store::kAccountStore);
  [[consumer_ verify] setCanBulkMove:NO localPasswordsCount:2];

  // Count should not be increased for a passkey.
  AddPasskey();
  [[consumer_ verify] setCanBulkMove:NO localPasswordsCount:2];
}

// Tests that the export button is enabled/disabled based on passkey presence
// when the Credential Exchange feature is enabled.
TEST_F(PasswordSettingsMediatorTest, UpdatesExportStateWhenPasskeysChange) {
  CreateMediator();

  [[consumer_ verify] setCanExportCredentials:NO];

  AddPasskey();
  [[consumer_ verify] setCanExportCredentials:YES];
}
