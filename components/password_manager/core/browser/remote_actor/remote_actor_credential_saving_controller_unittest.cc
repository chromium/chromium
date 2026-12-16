// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_service.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/protocol/password_specifics.pb.h"
#include "components/sync/test/test_sync_service.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/scheme_host_port.h"

namespace password_manager {

namespace {

using testing::_;
using testing::AllOf;
using testing::Eq;
using testing::Field;
using testing::IsEmpty;
using testing::Not;
using testing::Property;
using testing::SizeIs;

using NewCredentialParameters =
    RemoteActorCredentialSavingController::NewCredentialParameters;
using ShareParameters = RemoteActorCredentialSharingService::ShareParameters;

constexpr char kTaskId[] = "task_id_123";
constexpr char kResultHistogram[] =
    "PasswordManager.RemoteActorCredentialSaving.Result";
constexpr char kGeminiResultHistogram[] =
    "PasswordManager.RemoteActorCredentialSaving.Gemini.Result";
constexpr char kSearchResultHistogram[] =
    "PasswordManager.RemoteActorCredentialSaving.Search.Result";

StoredCredential MakeCredential(std::string_view url_spec,
                                std::u16string_view username = u"alice",
                                std::u16string_view password = u"secret") {
  StoredCredential credential;
  credential.url = GURL(url_spec);
  credential.signon_realm =
      password_manager_util::GetSignonRealm(credential.url);
  credential.username_value = std::u16string(username);
  credential.password_value = PasswordString(std::u16string(password));
  return credential;
}

class MockRemoteActorCredentialSharingService
    : public RemoteActorCredentialSharingService {
 public:
  MockRemoteActorCredentialSharingService() = default;
  ~MockRemoteActorCredentialSharingService() override = default;

  MOCK_METHOD(
      void,
      SharePassword,
      (const RemoteActorCredentialSharingService::ShareParameters& params,
       RemoteActorCredentialSharingService::SharePasswordCallback callback),
      (override));
};

class RemoteActorCredentialSavingControllerTest : public testing::Test {
 protected:
  void SetUp() override {
    pref_service_.registry()->RegisterBooleanPref(
        prefs::kCredentialsEnableService, true);
    profile_store_->Init();
    account_store_->Init();
    account_info_ = identity_test_env_.MakePrimaryAccountAvailable(
        "user@gmail.com", signin::ConsentLevel::kSignin);
  }

  void TearDown() override {
    account_store_->ShutdownOnUIThread();
    profile_store_->ShutdownOnUIThread();
  }

  std::string gaia_id() const { return account_info_.GetGaiaId().ToString(); }

  NewCredentialParameters MakeParams(bool save_to_gpm = true,
                                     bool save_to_passbox = false) const {
    NewCredentialParameters params;
    params.gaia_id = gaia_id();
    params.domain_or_origin = "example.com";
    params.task_id = kTaskId;
    params.username = u"alice";
    params.password = PasswordString(u"secret_pw");
    params.save_to_gpm = save_to_gpm;
    params.save_to_passbox = save_to_passbox;
    return params;
  }

  NewCredentialParameters MakeManualAuthParams(
      bool save_to_gpm = true,
      bool save_to_passbox = true,
      std::string_view domain_or_origin = "example.com") const {
    NewCredentialParameters params = MakeParams(save_to_gpm, save_to_passbox);
    params.source = NewCredentialParameters::Source::kManualAuthentication;
    params.domain_or_origin = std::string(domain_or_origin);
    return params;
  }

  std::unique_ptr<RemoteActorCredentialSavingController> CreateController(
      RemoteActorCredentialSharingService* sharing_service,
      const PrefService* pref_service,
      PasswordStoreInterface* profile_store,
      PasswordStoreInterface* account_store) {
    return std::make_unique<RemoteActorCredentialSavingController>(
        identity_test_env_.identity_manager(), &sync_service_, profile_store,
        account_store, sharing_service, pref_service);
  }

  std::unique_ptr<RemoteActorCredentialSavingController> CreateController() {
    return CreateController(&sharing_service_, &pref_service_,
                            profile_store_.get(), account_store_.get());
  }

  RemoteActorCredentialSavingResult RunSave(NewCredentialParameters params) {
    base::test::TestFuture<RemoteActorCredentialSavingResult> result;
    auto controller = CreateController();
    controller->Start(std::move(params), result.GetCallback());
    return result.Get();
  }

  void AddAccountLogin(StoredCredential credential) {
    credential.in_store = PasswordForm::Store::kAccountStore;
    account_store_->AddLogin(std::move(credential));
    task_environment_.RunUntilIdle();
  }

  base::test::ScopedFeatureList feature_list_{
      {features::kRemoteActorCredentialSharingSaveNewCredential,
       features::kRemoteActorCredentialSharingUploadNewCredential}};
  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple pref_service_;
  signin::IdentityTestEnvironment identity_test_env_;
  syncer::TestSyncService sync_service_;
  scoped_refptr<TestPasswordStore> profile_store_ =
      base::MakeRefCounted<TestPasswordStore>(IsAccountStore(false));
  scoped_refptr<TestPasswordStore> account_store_ =
      base::MakeRefCounted<TestPasswordStore>(IsAccountStore(true));
  testing::NiceMock<MockRemoteActorCredentialSharingService> sharing_service_;
  AccountInfo account_info_;
};

TEST_F(RemoteActorCredentialSavingControllerTest,
       SaveToGpmOnly_WritesToAccountStore) {
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kSuccess);

  TestPasswordStore::PasswordMap stored =
      GetAllLoginsSync(account_store_.get());
  ASSERT_EQ(stored.size(), 1u);
  ASSERT_THAT(stored["https://example.com/"], SizeIs(1));
  const PasswordForm& saved = stored["https://example.com/"][0];
  EXPECT_EQ(saved.url, GURL("https://example.com/"));
  EXPECT_EQ(saved.username_value, u"alice");
  EXPECT_EQ(saved.password_value, PasswordString(u"secret_pw"));
  EXPECT_EQ(saved.type, PasswordForm::Type::kManuallyAdded);
  EXPECT_EQ(saved.in_store, PasswordForm::Store::kAccountStore);
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       SaveToGpmOnly_SyncActiveWritesToProfileStore) {
  sync_service_.SetSignedIn(signin::ConsentLevel::kSync);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kSuccess);

  TestPasswordStore::PasswordMap stored =
      GetAllLoginsSync(profile_store_.get());
  ASSERT_THAT(stored["https://example.com/"], SizeIs(1));
  EXPECT_EQ(stored["https://example.com/"][0].in_store,
            PasswordForm::Store::kProfileStore);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       SaveToPassboxOnly_SharesWithoutWritingToGpm) {
  EXPECT_CALL(
      sharing_service_,
      SharePassword(
          AllOf(Field(&ShareParameters::obfuscated_gaia_id, gaia_id()),
                Field(&ShareParameters::web_origin, "https://example.com"),
                Field(&ShareParameters::task_id, kTaskId),
                Field(&ShareParameters::actor_oauth_client_id, "client_id"),
                Field(&ShareParameters::task_namespace_id, Eq(41)),
                Field(&ShareParameters::password_data,
                      Property(&sync_pb::PasswordSpecificsData::username_value,
                               "alice")),
                Field(&ShareParameters::password_data,
                      Property(&sync_pb::PasswordSpecificsData::password_value,
                               "secret_pw")),
                Property(&ShareParameters::password_client_tag_hash,
                         Not(IsEmpty()))),
          _))
      .WillOnce(base::test::RunOnceCallback<1>(true));

  base::test::TestFuture<RemoteActorCredentialSavingResult> result;
  auto controller = CreateController();
  controller->SetActorParameters(RemoteActorType::kSearch, "client_id", 41);
  controller->Start(MakeParams(/*save_to_gpm=*/false,
                               /*save_to_passbox=*/true),
                    result.GetCallback());

  EXPECT_EQ(result.Get(), RemoteActorCredentialSavingResult::kSuccess);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       SaveToBoth_UploadsToPassboxFirstThenWritesToGpm) {
  RemoteActorCredentialSharingService::SharePasswordCallback share_callback;
  EXPECT_CALL(sharing_service_, SharePassword(_, _))
      .WillOnce([&](const ShareParameters&,
                    RemoteActorCredentialSharingService::SharePasswordCallback
                        callback) { share_callback = std::move(callback); });

  base::test::TestFuture<RemoteActorCredentialSavingResult> result;
  auto controller = CreateController();
  controller->Start(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true),
                    result.GetCallback());
  task_environment_.RunUntilIdle();

  // While Passbox upload is in flight, GPM must not have been written yet.
  ASSERT_TRUE(share_callback);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());

  std::move(share_callback).Run(true);
  EXPECT_EQ(result.Get(), RemoteActorCredentialSavingResult::kSuccess);
  EXPECT_THAT(GetAllLoginsSync(account_store_.get())["https://example.com/"],
              SizeIs(1));
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       SaveToBoth_PassboxFailureAbortsGpmWrite) {
  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(false));

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kSharingFailed);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
}

TEST_F(
    RemoteActorCredentialSavingControllerTest,
    IdenticalCredentialAlreadyExists_WithPassbox_ReturnsAlreadyExistsWithoutSharingOrWriting) {
  StoredCredential existing =
      MakeCredential("https://example.com", u"alice", u"secret_pw");
  const base::Time original_date_created = base::Time::FromTimeT(100);
  existing.date_created = original_date_created;
  AddAccountLogin(std::move(existing));

  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kCredentialAlreadyExists);
  TestPasswordStore::PasswordMap stored =
      GetAllLoginsSync(account_store_.get());
  ASSERT_THAT(stored["https://example.com/"], SizeIs(1));
  EXPECT_EQ(stored["https://example.com/"][0].date_created,
            original_date_created);
}

TEST_F(
    RemoteActorCredentialSavingControllerTest,
    IdenticalCredentialAlreadyExists_GpmOnly_ReturnsAlreadyExistsWithoutWriting) {
  StoredCredential existing =
      MakeCredential("https://example.com", u"alice", u"secret_pw");
  const base::Time original_date_created = base::Time::FromTimeT(100);
  existing.date_created = original_date_created;
  AddAccountLogin(std::move(existing));

  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kCredentialAlreadyExists);
  TestPasswordStore::PasswordMap stored =
      GetAllLoginsSync(account_store_.get());
  ASSERT_THAT(stored["https://example.com/"], SizeIs(1));
  EXPECT_EQ(stored["https://example.com/"][0].date_created,
            original_date_created);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       DifferentUsernameOrSubdomain_SavesSuccessfully) {
  AddAccountLogin(MakeCredential("https://example.com", u"bob", u"bob_pw"));
  AddAccountLogin(
      MakeCredential("https://sub.example.com", u"alice", u"sub_pw"));

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kSuccess);
  EXPECT_THAT(GetAllLoginsSync(account_store_.get())["https://example.com/"],
              SizeIs(2));
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       DifferentPasswordForSameUsername_ReturnsAlreadyExists) {
  AddAccountLogin(MakeCredential("https://example.com", u"alice", u"old_pass"));
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kCredentialAlreadyExists);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       NonHtmlUniqueKeyCollision_ReturnsAlreadyExists) {
  StoredCredential basic =
      MakeCredential("https://example.com", u"alice", u"secret_pw");
  basic.scheme = PasswordForm::Scheme::kBasic;
  AddAccountLogin(std::move(basic));

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kCredentialAlreadyExists);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       BlockedByUser_ReturnsOtherError) {
  StoredCredential blocked = MakeCredential("https://example.com", u"", u"");
  blocked.blocked_by_user = true;
  AddAccountLogin(std::move(blocked));
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kOtherError);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       BlockedByEnterprisePolicy_ReturnsBlockedByPolicy) {
  pref_service_.SetManagedPref(prefs::kCredentialsEnableService,
                               base::Value(false));
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kBlockedByPolicy);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       PassboxOnlyAllowedWhenGpmPolicyDisabled) {
  pref_service_.SetManagedPref(prefs::kCredentialsEnableService,
                               base::Value(false));
  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/false,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kSuccess);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       NullPrefServiceBlocksGpmSave) {
  base::test::TestFuture<RemoteActorCredentialSavingResult> result;
  auto controller = CreateController(
      &sharing_service_,
      /*pref_service=*/nullptr, profile_store_.get(), account_store_.get());
  controller->Start(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false),
                    result.GetCallback());
  EXPECT_EQ(result.Get(), RemoteActorCredentialSavingResult::kBlockedByPolicy);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       InvalidInputsAreRejectedWithOtherError) {
  {
    NewCredentialParameters params = MakeParams();
    params.domain_or_origin = "google.com";
    EXPECT_EQ(RunSave(std::move(params)),
              RemoteActorCredentialSavingResult::kOtherError);
  }
  {
    NewCredentialParameters params = MakeParams();
    params.domain_or_origin = "http://example.com";
    EXPECT_EQ(RunSave(std::move(params)),
              RemoteActorCredentialSavingResult::kOtherError);
  }
  {
    NewCredentialParameters params = MakeParams();
    params.password = PasswordString(u"");
    EXPECT_EQ(RunSave(std::move(params)),
              RemoteActorCredentialSavingResult::kOtherError);
  }
  {
    NewCredentialParameters params =
        MakeParams(/*save_to_gpm=*/false, /*save_to_passbox=*/false);
    EXPECT_EQ(RunSave(std::move(params)),
              RemoteActorCredentialSavingResult::kOtherError);
  }
  {
    NewCredentialParameters params =
        MakeParams(/*save_to_gpm=*/false, /*save_to_passbox=*/true);
    params.task_id.clear();
    EXPECT_EQ(RunSave(std::move(params)),
              RemoteActorCredentialSavingResult::kOtherError);
  }
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       InvalidIdentityOrSyncStateReturnsError) {
  {
    NewCredentialParameters params = MakeParams();
    params.gaia_id = "wrong_gaia_id";
    EXPECT_EQ(
        RunSave(std::move(params)),
        RemoteActorCredentialSavingResult::kUserIdentityOrSyncStateInvalid);
  }
  {
    sync_service_.SetPassphraseRequired();
    EXPECT_EQ(
        RunSave(MakeParams()),
        RemoteActorCredentialSavingResult::kUserIdentityOrSyncStateInvalid);
  }
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       NoSyncOrAccountStorageReturnsError) {
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kNoSyncOrAccountStorage);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       NullSharingServiceWhenPassboxRequestedReturnsUnavailable) {
  base::test::TestFuture<RemoteActorCredentialSavingResult> result;
  auto controller =
      CreateController(/*sharing_service=*/nullptr, &pref_service_,
                       profile_store_.get(), account_store_.get());
  controller->Start(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true),
                    result.GetCallback());
  EXPECT_EQ(result.Get(),
            RemoteActorCredentialSavingResult::kSharingServiceUnavailable);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       StoreErrorBeforeAndDuringLookupReturnsOtherError) {
  account_store_->SetError(ActionableError::kKeychainError);
  EXPECT_EQ(RunSave(MakeParams()),
            RemoteActorCredentialSavingResult::kOtherError);

  // Set `ReturnErrorOnRequest` before clearing `actionable_error_` so
  // `Start()` passes its pre-check and `GetLogins()` exercises the backend
  // error path in `OnGetPasswordStoreResultsOrErrorFrom()`.
  account_store_->ReturnErrorOnRequest(
      PasswordStoreBackendError(PasswordStoreBackendErrorType::kUncategorized));
  account_store_->SetError(ActionableError::kNoError);
  EXPECT_EQ(RunSave(MakeParams()),
            RemoteActorCredentialSavingResult::kOtherError);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       ShutDownOrUninitializedStoreErrorFailsClosed) {
  account_store_->SetError(ActionableError::kInactionable);
  EXPECT_EQ(RunSave(MakeParams()),
            RemoteActorCredentialSavingResult::kOtherError);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       BookmarksLimitExceededInactionableErrorDoesNotBlockSave) {
  sync_service_.SetBookmarksLimitExceeded(true);
  account_store_->SetError(ActionableError::kInactionable);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kSuccess);
  EXPECT_THAT(GetAllLoginsSync(account_store_.get())["https://example.com/"],
              SizeIs(1));
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       AddLoginBackendFailureWithoutActionableErrorReturnsOtherError) {
  RemoteActorCredentialSharingService::SharePasswordCallback share_callback;
  EXPECT_CALL(sharing_service_, SharePassword(_, _))
      .WillOnce([&](const ShareParameters&,
                    RemoteActorCredentialSharingService::SharePasswordCallback
                        callback) { share_callback = std::move(callback); });

  base::test::TestFuture<RemoteActorCredentialSavingResult> result;
  auto controller = CreateController();
  controller->Start(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true),
                    result.GetCallback());
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(share_callback);

  // Simulate an `AddLogin()` write failure where `store->GetError()` remains
  // `kNoError` and `OnLoginsChanged()` is never fired.
  account_store_->ReturnErrorOnRequest(
      PasswordStoreBackendError(PasswordStoreBackendErrorType::kUncategorized));
  account_store_->SetError(ActionableError::kNoError);
  std::move(share_callback).Run(true);

  EXPECT_EQ(result.Get(), RemoteActorCredentialSavingResult::kOtherError);
  account_store_->ReturnErrorOnRequest(std::nullopt);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       NullAccountStoreReturnsOtherError) {
  base::test::TestFuture<RemoteActorCredentialSavingResult> result;
  auto controller =
      CreateController(&sharing_service_, &pref_service_, profile_store_.get(),
                       /*account_store=*/nullptr);
  controller->Start(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false),
                    result.GetCallback());
  EXPECT_EQ(result.Get(), RemoteActorCredentialSavingResult::kOtherError);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       DifferentUniqueKeySameRealmAndUsername_ReturnsAlreadyExists) {
  StoredCredential existing =
      MakeCredential("https://example.com/login", u"alice", u"secret_pw");
  existing.username_element = u"email_input";
  AddAccountLogin(std::move(existing));

  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kCredentialAlreadyExists);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       UnmanagedPrefDisabledStillAllowsGpmSave) {
  pref_service_.SetBoolean(prefs::kCredentialsEnableService, false);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kSuccess);
  EXPECT_THAT(GetAllLoginsSync(account_store_.get())["https://example.com/"],
              SizeIs(1));
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       PreconditionsDegradeDuringGetLogins_AbortsBeforePassboxShare) {
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  {
    base::test::TestFuture<RemoteActorCredentialSavingResult> result;
    auto controller = CreateController();
    controller->Start(MakeParams(/*save_to_gpm=*/true,
                                 /*save_to_passbox=*/true),
                      result.GetCallback());
    // Disable policy while `GetLogins()` is still queued.
    pref_service_.SetManagedPref(prefs::kCredentialsEnableService,
                                 base::Value(false));
    EXPECT_EQ(result.Get(),
              RemoteActorCredentialSavingResult::kBlockedByPolicy);
    pref_service_.RemoveManagedPref(prefs::kCredentialsEnableService);
  }

  {
    base::test::TestFuture<RemoteActorCredentialSavingResult> result;
    auto controller = CreateController();
    controller->Start(MakeParams(/*save_to_gpm=*/true,
                                 /*save_to_passbox=*/true),
                      result.GetCallback());
    // Disable password account storage while `GetLogins()` is still queued.
    sync_service_.GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/false, syncer::UserSelectableTypeSet());
    EXPECT_EQ(result.Get(),
              RemoteActorCredentialSavingResult::kNoSyncOrAccountStorage);
  }
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       MidFlightPolicyAccountOrStoreSwitchDuringPassbox_AbortsGpmWrite) {
  auto run_passbox_degradation = [&](base::OnceClosure mutate_state) {
    RemoteActorCredentialSharingService::SharePasswordCallback share_callback;
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce([&](const ShareParameters&,
                      RemoteActorCredentialSharingService::SharePasswordCallback
                          callback) { share_callback = std::move(callback); });

    base::test::TestFuture<RemoteActorCredentialSavingResult> result;
    auto controller = CreateController();
    controller->Start(MakeParams(/*save_to_gpm=*/true,
                                 /*save_to_passbox=*/true),
                      result.GetCallback());
    task_environment_.RunUntilIdle();
    EXPECT_TRUE(share_callback);
    std::move(mutate_state).Run();
    std::move(share_callback).Run(true);
    return result.Get();
  };

  // Enterprise policy flipped to disabled during Passbox upload.
  EXPECT_EQ(run_passbox_degradation(base::BindLambdaForTesting([&]() {
              pref_service_.SetManagedPref(prefs::kCredentialsEnableService,
                                           base::Value(false));
            })),
            RemoteActorCredentialSavingResult::kBlockedByPolicy);
  pref_service_.RemoveManagedPref(prefs::kCredentialsEnableService);

  // Sync consent switches (`kSignin` -> `kSync`), changing the target store.
  EXPECT_EQ(run_passbox_degradation(base::BindLambdaForTesting([&]() {
              sync_service_.SetSignedIn(signin::ConsentLevel::kSync);
            })),
            RemoteActorCredentialSavingResult::kOtherError);
  sync_service_.SetSignedIn(signin::ConsentLevel::kSignin);

  // Primary account enters persistent refresh-token error during Passbox
  // upload (all platforms including ChromeOS).
  EXPECT_EQ(run_passbox_degradation(base::BindLambdaForTesting([&]() {
              identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
                  account_info_.GetAccountId(),
                  GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
                      GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                          CREDENTIALS_REJECTED_BY_SERVER));
            })),
            RemoteActorCredentialSavingResult::kUserIdentityOrSyncStateInvalid);
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account_info_.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());

#if !BUILDFLAG(IS_CHROMEOS)
  // Primary account sign-out during Passbox upload (ChromeOS does not support
  // clearing the primary account).
  EXPECT_EQ(run_passbox_degradation(base::BindLambdaForTesting(
                [&]() { identity_test_env_.ClearPrimaryAccount(); })),
            RemoteActorCredentialSavingResult::kUserIdentityOrSyncStateInvalid);
#endif

  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       CancelOrDestroyDuringGetLoginsAndCallbackDestruction_AreSafe) {
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  // Cancel while `GetLogins()` is pending.
  {
    auto controller = CreateController();
    controller->Start(
        MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/true),
        base::BindOnce([](RemoteActorCredentialSavingResult) { FAIL(); }));
    EXPECT_TRUE(controller->IsActive());
    controller->Cancel();
    EXPECT_FALSE(controller->IsActive());
    task_environment_.RunUntilIdle();
  }

  // Destroy controller while `GetLogins()` is pending.
  {
    auto controller = CreateController();
    controller->Start(
        MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/true),
        base::BindOnce([](RemoteActorCredentialSavingResult) { FAIL(); }));
    controller.reset();
    task_environment_.RunUntilIdle();
  }

  // Destroy controller inside its own completion callback.
  {
    base::test::TestFuture<RemoteActorCredentialSavingResult> result;
    auto controller = CreateController();
    controller->Start(
        MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/false),
        base::BindOnce(
            [](std::unique_ptr<RemoteActorCredentialSavingController>* holder,
               base::OnceCallback<void(RemoteActorCredentialSavingResult)> done,
               RemoteActorCredentialSavingResult outcome) {
              holder->reset();
              std::move(done).Run(outcome);
            },
            &controller, result.GetCallback()));
    EXPECT_EQ(result.Get(), RemoteActorCredentialSavingResult::kSuccess);
    EXPECT_EQ(controller, nullptr);
  }
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       SaveToPassboxOnly_SucceedsWhenPasswordSyncDisabled) {
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());
  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/false,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kSuccess);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       SyncStateDegradesDuringPassboxUpload_AbortsGpmWrite) {
  RemoteActorCredentialSharingService::SharePasswordCallback share_callback;
  EXPECT_CALL(sharing_service_, SharePassword(_, _))
      .WillOnce([&](const ShareParameters&,
                    RemoteActorCredentialSharingService::SharePasswordCallback
                        callback) { share_callback = std::move(callback); });

  base::test::TestFuture<RemoteActorCredentialSavingResult> result;
  auto controller = CreateController();
  controller->Start(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true),
                    result.GetCallback());
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(share_callback);

  // Sync loses account storage before Passbox finishes.
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());
  std::move(share_callback).Run(true);

  EXPECT_EQ(result.Get(),
            RemoteActorCredentialSavingResult::kNoSyncOrAccountStorage);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       CancelDropsCallbackAndAbortsGpmWrite) {
  RemoteActorCredentialSharingService::SharePasswordCallback share_callback;
  EXPECT_CALL(sharing_service_, SharePassword(_, _))
      .WillOnce([&](const ShareParameters&,
                    RemoteActorCredentialSharingService::SharePasswordCallback
                        callback) { share_callback = std::move(callback); });

  auto controller = CreateController();
  controller->Start(
      MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/true),
      base::BindOnce([](RemoteActorCredentialSavingResult) { FAIL(); }));
  EXPECT_TRUE(controller->IsActive());
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(share_callback);

  controller->Cancel();
  EXPECT_FALSE(controller->IsActive());

  // Late Passbox completion must be ignored and must not write to GPM.
  std::move(share_callback).Run(true);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       SaveFeatureDisabled_FailsWithoutWritingOrSharing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingSaveNewCredential);
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kOtherError);
  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kOtherError);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       UploadFeatureDisabled_PassboxRequestedFailsWithBlockedByPolicy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingUploadNewCredential);
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  // Fails up front before any store lookup, even if the store has an error.
  account_store_->SetError(ActionableError::kKeychainError);
  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kBlockedByPolicy);
  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/false,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kBlockedByPolicy);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       UploadFeatureDisabled_GpmOnlyUnaffected) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingUploadNewCredential);
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kSuccess);
  EXPECT_THAT(GetAllLoginsSync(account_store_.get())["https://example.com/"],
              SizeIs(1));
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       RecordsAggregatePerActorAndSaveModeHistograms) {
  // GpmOnly + Gemini -> kSuccess.
  {
    base::HistogramTester histograms;
    base::test::TestFuture<RemoteActorCredentialSavingResult> result;
    auto controller = CreateController();
    controller->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
    controller->Start(MakeParams(/*save_to_gpm=*/true,
                                 /*save_to_passbox=*/false),
                      result.GetCallback());
    EXPECT_EQ(result.Get(), RemoteActorCredentialSavingResult::kSuccess);

    histograms.ExpectUniqueSample(
        kResultHistogram, RemoteActorCredentialSavingResult::kSuccess, 1);
    histograms.ExpectUniqueSample(
        "PasswordManager.RemoteActorCredentialSaving.GpmOnly.Result",
        RemoteActorCredentialSavingResult::kSuccess, 1);
    histograms.ExpectUniqueSample(
        kGeminiResultHistogram, RemoteActorCredentialSavingResult::kSuccess, 1);
    histograms.ExpectUniqueSample(
        "PasswordManager.RemoteActorCredentialSaving.Gemini.GpmOnly.Result",
        RemoteActorCredentialSavingResult::kSuccess, 1);
    histograms.ExpectTotalCount(
        "PasswordManager.RemoteActorCredentialSaving.PassboxOnly.Result", 0);
    histograms.ExpectTotalCount(
        "PasswordManager.RemoteActorCredentialSaving.GpmAndPassbox.Result", 0);
    histograms.ExpectTotalCount(kSearchResultHistogram, 0);
  }

  // PassboxOnly + Search -> kSuccess.
  {
    base::HistogramTester histograms;
    EXPECT_CALL(sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(true));
    base::test::TestFuture<RemoteActorCredentialSavingResult> result;
    auto controller = CreateController();
    controller->SetActorParameters(RemoteActorType::kSearch, "client_id", 41);
    controller->Start(MakeParams(/*save_to_gpm=*/false,
                                 /*save_to_passbox=*/true),
                      result.GetCallback());
    EXPECT_EQ(result.Get(), RemoteActorCredentialSavingResult::kSuccess);

    histograms.ExpectUniqueSample(
        kResultHistogram, RemoteActorCredentialSavingResult::kSuccess, 1);
    histograms.ExpectUniqueSample(
        "PasswordManager.RemoteActorCredentialSaving.PassboxOnly.Result",
        RemoteActorCredentialSavingResult::kSuccess, 1);
    histograms.ExpectUniqueSample(
        kSearchResultHistogram, RemoteActorCredentialSavingResult::kSuccess, 1);
    histograms.ExpectUniqueSample(
        "PasswordManager.RemoteActorCredentialSaving.Search.PassboxOnly.Result",
        RemoteActorCredentialSavingResult::kSuccess, 1);
    histograms.ExpectTotalCount(kGeminiResultHistogram, 0);
  }

  // GpmAndPassbox + Search -> kCredentialAlreadyExists (explicitly seeded).
  {
    AddAccountLogin(
        MakeCredential("https://conflict.example.com", u"bob", u"existing_pw"));
    base::HistogramTester histograms;
    base::test::TestFuture<RemoteActorCredentialSavingResult> result;
    auto controller = CreateController();
    controller->SetActorParameters(RemoteActorType::kSearch, "client_id", 41);
    NewCredentialParameters params =
        MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/true);
    params.domain_or_origin = "conflict.example.com";
    params.username = u"bob";
    controller->Start(std::move(params), result.GetCallback());
    EXPECT_EQ(result.Get(),
              RemoteActorCredentialSavingResult::kCredentialAlreadyExists);

    histograms.ExpectUniqueSample(
        kResultHistogram,
        RemoteActorCredentialSavingResult::kCredentialAlreadyExists, 1);
    histograms.ExpectUniqueSample(
        "PasswordManager.RemoteActorCredentialSaving.GpmAndPassbox.Result",
        RemoteActorCredentialSavingResult::kCredentialAlreadyExists, 1);
    histograms.ExpectUniqueSample(
        kSearchResultHistogram,
        RemoteActorCredentialSavingResult::kCredentialAlreadyExists, 1);
    histograms.ExpectUniqueSample(
        "PasswordManager.RemoteActorCredentialSaving.Search.GpmAndPassbox."
        "Result",
        RemoteActorCredentialSavingResult::kCredentialAlreadyExists, 1);
    histograms.ExpectTotalCount(kGeminiResultHistogram, 0);
  }
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       BothTargetsFalseRecordsAggregateOnlyWithoutSaveModeHistogram) {
  base::HistogramTester histograms;
  base::test::TestFuture<RemoteActorCredentialSavingResult> result;
  auto controller = CreateController();
  controller->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
  controller->Start(MakeParams(/*save_to_gpm=*/false,
                               /*save_to_passbox=*/false),
                    result.GetCallback());
  EXPECT_EQ(result.Get(), RemoteActorCredentialSavingResult::kOtherError);

  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSavingResult::kOtherError, 1);
  histograms.ExpectUniqueSample(kGeminiResultHistogram,
                                RemoteActorCredentialSavingResult::kOtherError,
                                1);
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSaving.GpmOnly.Result", 0);
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSaving.PassboxOnly.Result", 0);
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSaving.GpmAndPassbox.Result", 0);
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSaving.Gemini.GpmOnly.Result", 0);
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSaving.Gemini.PassboxOnly.Result",
      0);
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSaving.Gemini.GpmAndPassbox.Result",
      0);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       SaveFeatureDisabledStillRecordsSaveModeHistogram) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingSaveNewCredential);
  base::HistogramTester histograms;

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kOtherError);

  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSavingResult::kOtherError, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSaving.GpmAndPassbox.Result",
      RemoteActorCredentialSavingResult::kOtherError, 1);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       RecordsAggregateAndModeOnlyWhenActorParametersUnset) {
  base::HistogramTester histograms;
  pref_service_.SetManagedPref(prefs::kCredentialsEnableService,
                               base::Value(false));

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true,
                               /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kBlockedByPolicy);

  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSavingResult::kBlockedByPolicy, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSaving.GpmOnly.Result",
      RemoteActorCredentialSavingResult::kBlockedByPolicy, 1);
  histograms.ExpectTotalCount(kGeminiResultHistogram, 0);
  histograms.ExpectTotalCount(kSearchResultHistogram, 0);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       CancelRecordsCancelledOnceAcrossRepeatedCancelAndLateCallback) {
  base::HistogramTester histograms;
  RemoteActorCredentialSharingService::SharePasswordCallback share_callback;
  EXPECT_CALL(sharing_service_, SharePassword(_, _))
      .WillOnce([&](const ShareParameters&,
                    RemoteActorCredentialSharingService::SharePasswordCallback
                        callback) { share_callback = std::move(callback); });

  auto controller = CreateController();
  controller->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
  controller->Start(
      MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/true),
      base::BindOnce([](RemoteActorCredentialSavingResult) { FAIL(); }));
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(share_callback);

  controller->Cancel();
  controller->Cancel();
  std::move(share_callback).Run(true);
  controller.reset();
  task_environment_.RunUntilIdle();

  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSavingResult::kCancelled, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSaving.GpmAndPassbox.Result",
      RemoteActorCredentialSavingResult::kCancelled, 1);
  histograms.ExpectUniqueSample(
      kGeminiResultHistogram, RemoteActorCredentialSavingResult::kCancelled, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSaving.Gemini.GpmAndPassbox.Result",
      RemoteActorCredentialSavingResult::kCancelled, 1);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       CancelAfterPostedErrorDoesNotOverwriteLoggedResult) {
  base::HistogramTester histograms;
  pref_service_.SetManagedPref(prefs::kCredentialsEnableService,
                               base::Value(false));

  auto controller = CreateController();
  controller->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
  controller->Start(
      MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/false),
      base::BindOnce([](RemoteActorCredentialSavingResult) { FAIL(); }));
  EXPECT_TRUE(controller->IsActive());
  controller->Cancel();
  EXPECT_FALSE(controller->IsActive());
  task_environment_.RunUntilIdle();

  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSavingResult::kBlockedByPolicy, 1);
  histograms.ExpectUniqueSample(
      kGeminiResultHistogram,
      RemoteActorCredentialSavingResult::kBlockedByPolicy, 1);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       DestroyWhileActiveRecordsCancelledOnce_UnstartedRecordsNothing) {
  base::HistogramTester histograms;
  {
    auto unstarted = CreateController();
    unstarted->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
  }
  histograms.ExpectTotalCount(kResultHistogram, 0);

  {
    auto active = CreateController();
    active->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
    active->Start(
        MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/false),
        base::BindOnce([](RemoteActorCredentialSavingResult) { FAIL(); }));
  }
  task_environment_.RunUntilIdle();

  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSavingResult::kCancelled, 1);
  histograms.ExpectUniqueSample(
      kGeminiResultHistogram, RemoteActorCredentialSavingResult::kCancelled, 1);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       CancelWhenCallbackOwnsController_LogsCancelledWithoutUseAfterFree) {
  base::HistogramTester histograms;
  auto controller = CreateController();
  controller->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
  RemoteActorCredentialSavingController* raw_controller = controller.get();
  raw_controller->Start(
      MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/false),
      base::BindOnce([](std::unique_ptr<RemoteActorCredentialSavingController>,
                        RemoteActorCredentialSavingResult) { FAIL(); },
                     std::move(controller)));

  // `Cancel()` resets `callback_`, destroying `raw_controller` synchronously.
  raw_controller->Cancel();
  task_environment_.RunUntilIdle();

  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSavingResult::kCancelled, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSaving.GpmOnly.Result",
      RemoteActorCredentialSavingResult::kCancelled, 1);
  histograms.ExpectUniqueSample(
      kGeminiResultHistogram, RemoteActorCredentialSavingResult::kCancelled, 1);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       DestroyAfterPostedErrorDoesNotOverwriteLoggedResult) {
  base::HistogramTester histograms;
  pref_service_.SetManagedPref(prefs::kCredentialsEnableService,
                               base::Value(false));
  {
    auto controller = CreateController();
    controller->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
    controller->Start(
        MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/false),
        base::BindOnce([](RemoteActorCredentialSavingResult) { FAIL(); }));
  }
  task_environment_.RunUntilIdle();

  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSavingResult::kBlockedByPolicy, 1);
  histograms.ExpectUniqueSample(
      kGeminiResultHistogram,
      RemoteActorCredentialSavingResult::kBlockedByPolicy, 1);
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       CancelAndDestroyWhileAddLoginInFlight_RecordCancelledOnce) {
  // Cancel while `AddLogin()` is pending.
  {
    base::HistogramTester histograms;
    RemoteActorCredentialSharingService::SharePasswordCallback share_callback;
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce([&](const ShareParameters&,
                      RemoteActorCredentialSharingService::SharePasswordCallback
                          callback) { share_callback = std::move(callback); });

    auto controller = CreateController();
    controller->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
    controller->Start(
        MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/true),
        base::BindOnce([](RemoteActorCredentialSavingResult) { FAIL(); }));
    task_environment_.RunUntilIdle();
    ASSERT_TRUE(share_callback);

    // Trigger `SaveToPasswordStore()` (`AddLogin()` queued, observer active).
    std::move(share_callback).Run(true);
    controller->Cancel();
    task_environment_.RunUntilIdle();

    histograms.ExpectUniqueSample(
        kResultHistogram, RemoteActorCredentialSavingResult::kCancelled, 1);
    histograms.ExpectUniqueSample(kGeminiResultHistogram,
                                  RemoteActorCredentialSavingResult::kCancelled,
                                  1);
  }

  // Destroy while `AddLogin()` is pending (use a fresh origin).
  {
    base::HistogramTester histograms;
    RemoteActorCredentialSharingService::SharePasswordCallback share_callback;
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce([&](const ShareParameters&,
                      RemoteActorCredentialSharingService::SharePasswordCallback
                          callback) { share_callback = std::move(callback); });

    auto controller = CreateController();
    controller->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
    NewCredentialParameters params =
        MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/true);
    params.domain_or_origin = "other.example.com";
    controller->Start(
        std::move(params),
        base::BindOnce([](RemoteActorCredentialSavingResult) { FAIL(); }));
    task_environment_.RunUntilIdle();
    ASSERT_TRUE(share_callback);

    std::move(share_callback).Run(true);
    controller.reset();
    task_environment_.RunUntilIdle();

    histograms.ExpectUniqueSample(
        kResultHistogram, RemoteActorCredentialSavingResult::kCancelled, 1);
    histograms.ExpectUniqueSample(kGeminiResultHistogram,
                                  RemoteActorCredentialSavingResult::kCancelled,
                                  1);
  }
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST_F(RemoteActorCredentialSavingControllerTest,
       ManualAuthenticationSourceUsesIndependentFeatureFlagGating) {
  // With the default `saveAgentPassword` flags enabled and
  // `kRemoteActorManualAuthentication` disabled, manual authentication is
  // rejected without uploading to Passbox or writing to GPM.
  {
    EXPECT_CALL(sharing_service_, SharePassword).Times(0);
    EXPECT_EQ(RunSave(MakeManualAuthParams()),
              RemoteActorCredentialSavingResult::kOtherError);
    EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
  }

  // With only `kRemoteActorManualAuthentication` enabled, manual authentication
  // can upload to Passbox and save to GPM while `kAgentSave` remains rejected.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kRemoteActorManualAuthentication},
      /*disabled_features=*/{
          features::kRemoteActorCredentialSharingSaveNewCredential,
          features::kRemoteActorCredentialSharingUploadNewCredential});

  EXPECT_EQ(RunSave(MakeParams(/*save_to_gpm=*/true, /*save_to_passbox=*/true)),
            RemoteActorCredentialSavingResult::kOtherError);

  // Manual authentication requires `save_to_passbox = true`.
  EXPECT_EQ(RunSave(MakeManualAuthParams(/*save_to_gpm=*/true,
                                         /*save_to_passbox=*/false)),
            RemoteActorCredentialSavingResult::kOtherError);

  {
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    EXPECT_EQ(RunSave(MakeManualAuthParams()),
              RemoteActorCredentialSavingResult::kSuccess);
    TestPasswordStore::PasswordMap stored =
        GetAllLoginsSync(account_store_.get());
    ASSERT_THAT(stored["https://example.com/"], SizeIs(1));
    EXPECT_EQ(stored["https://example.com/"][0].username_value, u"alice");
    EXPECT_EQ(stored["https://example.com/"][0].password_value,
              PasswordString(u"secret_pw"));
  }

  // Search manual auth is gated separately by
  // `kRemoteActorManualAuthenticationSearch`.
  {
    EXPECT_CALL(sharing_service_, SharePassword).Times(0);
    auto controller = CreateController();
    controller->SetActorParameters(RemoteActorType::kSearch, "client_id", 41);
    base::test::TestFuture<RemoteActorCredentialSavingResult> future;
    controller->Start(MakeManualAuthParams(/*save_to_gpm=*/false,
                                           /*save_to_passbox=*/true),
                      future.GetCallback());
    EXPECT_EQ(future.Get(), RemoteActorCredentialSavingResult::kOtherError);
  }

  {
    base::test::ScopedFeatureList search_only;
    search_only.InitWithFeatures(
        /*enabled_features=*/{features::kRemoteActorManualAuthenticationSearch},
        /*disabled_features=*/{features::kRemoteActorManualAuthentication});
    EXPECT_CALL(sharing_service_, SharePassword).Times(0);
    EXPECT_EQ(RunSave(MakeManualAuthParams(/*save_to_gpm=*/false,
                                           /*save_to_passbox=*/true)),
              RemoteActorCredentialSavingResult::kOtherError);
    testing::Mock::VerifyAndClearExpectations(&sharing_service_);

    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    auto controller = CreateController();
    controller->SetActorParameters(RemoteActorType::kSearch, "client_id", 41);
    base::test::TestFuture<RemoteActorCredentialSavingResult> future;
    controller->Start(MakeManualAuthParams(/*save_to_gpm=*/false,
                                           /*save_to_passbox=*/true),
                      future.GetCallback());
    EXPECT_EQ(future.Get(), RemoteActorCredentialSavingResult::kSuccess);
  }
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       ManualAuthenticationDirectOverwriteAndEdgeCases) {
  base::test::ScopedFeatureList feature_list(
      features::kRemoteActorManualAuthentication);

  // Seed two stale sibling HTML logins AND one already-matching sibling row on
  // `https://example.com/` with distinct paths/element names and stale password
  // issues, a "Never saved" entry on `https://neversaved.example/`, and a
  // federated credential on `https://federated.example/`.
  {
    StoredCredential first =
        MakeCredential("https://example.com/login", u"alice", u"old_pw");
    first.username_element = u"email_input";
    first.password_element = u"pass_input";
    first.password_issues.insert(
        {InsecureType::kLeaked,
         InsecurityMetadata(base::Time::Now(), IsMuted(false),
                            TriggerBackendNotification(false))});
    first.notes.emplace_back(PasswordNote::kPasswordChangeBackupNoteName,
                             u"backup_pw", base::Time::Now(),
                             /*hide_by_default=*/true);
    AddAccountLogin(std::move(first));

    StoredCredential second =
        MakeCredential("https://example.com/signin", u"alice", u"older_pw");
    second.username_element = u"user";
    second.password_element = u"pwd";
    second.password_issues.insert(
        {InsecureType::kWeak,
         InsecurityMetadata(base::Time::Now(), IsMuted(false),
                            TriggerBackendNotification(false))});
    AddAccountLogin(std::move(second));

    StoredCredential already_updated =
        MakeCredential("https://example.com/auth", u"alice", u"updated_pw");
    already_updated.username_element = u"auth_user";
    already_updated.password_element = u"auth_pass";
    AddAccountLogin(std::move(already_updated));

    // Seed a different username on the same origin to verify updates are
    // scoped strictly to the submitted `(site, username)`.
    AddAccountLogin(
        MakeCredential("https://example.com/login", u"bob", u"bob_pw"));
  }
  StoredCredential never_saved;
  never_saved.url = GURL("https://neversaved.example/");
  never_saved.signon_realm = "https://neversaved.example/";
  never_saved.blocked_by_user = true;
  AddAccountLogin(std::move(never_saved));

  StoredCredential basic_auth =
      MakeCredential("https://basic.example/", u"alice", u"basic_pw");
  basic_auth.scheme = PasswordForm::Scheme::kBasic;
  AddAccountLogin(std::move(basic_auth));

  // 1. `save_to_gpm = false`: uploads to Passbox only without writing to GPM.
  {
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    EXPECT_EQ(RunSave(MakeManualAuthParams(/*save_to_gpm=*/false,
                                           /*save_to_passbox=*/true,
                                           "donotsave.example")),
              RemoteActorCredentialSavingResult::kSuccess);
    EXPECT_FALSE(GetAllLoginsSync(account_store_.get())
                     .contains("https://donotsave.example/"));
  }

  // 2. Passbox upload failure during overwrite leaves existing GPM entries
  //    untouched.
  {
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(false));
    NewCredentialParameters params = MakeManualAuthParams();
    params.password = PasswordString(u"never_written_pw");
    EXPECT_EQ(RunSave(std::move(params)),
              RemoteActorCredentialSavingResult::kSharingFailed);
    TestPasswordStore::PasswordMap stored =
        GetAllLoginsSync(account_store_.get());
    ASSERT_THAT(stored["https://example.com/"], SizeIs(4));
    for (const PasswordForm& form : stored["https://example.com/"]) {
      EXPECT_NE(form.password_value, PasswordString(u"never_written_pw"));
    }
  }

  // 3. `save_to_gpm = true` on existing `(site, username)` with both an exact
  //    match and stale siblings: uploads to Passbox AND overwrites ALL stale
  //    matching HTML rows while preserving primary keys, clearing stale
  //    `password_issues`/backup notes, and leaving sibling usernames untouched.
  {
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    NewCredentialParameters params = MakeManualAuthParams();
    params.password = PasswordString(u"updated_pw");
    EXPECT_EQ(RunSave(std::move(params)),
              RemoteActorCredentialSavingResult::kSuccess);
    TestPasswordStore::PasswordMap stored =
        GetAllLoginsSync(account_store_.get());
    ASSERT_THAT(stored["https://example.com/"], SizeIs(4));
    bool saw_login = false;
    bool saw_signin = false;
    bool saw_auth = false;
    bool saw_bob = false;
    for (const PasswordForm& form : stored["https://example.com/"]) {
      if (form.username_value == u"bob") {
        saw_bob = true;
        EXPECT_EQ(form.password_value, PasswordString(u"bob_pw"));
        continue;
      }
      EXPECT_EQ(form.password_value, PasswordString(u"updated_pw"));
      EXPECT_TRUE(form.password_issues.empty());
      EXPECT_EQ(form.GetPasswordBackup(), std::nullopt);
      if (form.url == GURL("https://example.com/login")) {
        saw_login = true;
        EXPECT_EQ(form.username_element, u"email_input");
        EXPECT_EQ(form.password_element, u"pass_input");
      } else if (form.url == GURL("https://example.com/signin")) {
        saw_signin = true;
        EXPECT_EQ(form.username_element, u"user");
        EXPECT_EQ(form.password_element, u"pwd");
      } else if (form.url == GURL("https://example.com/auth")) {
        saw_auth = true;
      }
    }
    EXPECT_TRUE(saw_login);
    EXPECT_TRUE(saw_signin);
    EXPECT_TRUE(saw_auth);
    EXPECT_TRUE(saw_bob);
  }

  // 4. Exact `(site, username, password)` match with no stale siblings:
  //    GPM no-op (leaves timestamps untouched), still uploads to Passbox.
  {
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    NewCredentialParameters params = MakeManualAuthParams();
    params.password = PasswordString(u"updated_pw");
    EXPECT_EQ(RunSave(std::move(params)),
              RemoteActorCredentialSavingResult::kSuccess);
    TestPasswordStore::PasswordMap stored =
        GetAllLoginsSync(account_store_.get());
    ASSERT_THAT(stored["https://example.com/"], SizeIs(4));
    for (const PasswordForm& form : stored["https://example.com/"]) {
      if (form.url == GURL("https://example.com/auth")) {
        EXPECT_TRUE(form.date_password_modified.is_null());
      }
    }
  }

  // 5. "Never saved" (`blocked_by_user`) site: skips saving to GPM, still
  //    uploads to Passbox.
  {
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    NewCredentialParameters params = MakeManualAuthParams(
        /*save_to_gpm=*/true, /*save_to_passbox=*/true, "neversaved.example");
    params.username = u"bob";
    params.password = PasswordString(u"pw_never");
    EXPECT_EQ(RunSave(std::move(params)),
              RemoteActorCredentialSavingResult::kSuccess);
    TestPasswordStore::PasswordMap stored =
        GetAllLoginsSync(account_store_.get());
    ASSERT_THAT(stored["https://neversaved.example/"], SizeIs(1));
    EXPECT_TRUE(stored["https://neversaved.example/"][0].blocked_by_user);
  }

  // 6. Non-updatable unique-key collision with a non-HTML (`kBasic`) entry:
  //    skips overwriting the basic-auth row while still uploading to Passbox.
  {
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    NewCredentialParameters params = MakeManualAuthParams(
        /*save_to_gpm=*/true, /*save_to_passbox=*/true, "basic.example");
    params.password = PasswordString(u"pw_html");
    EXPECT_EQ(RunSave(std::move(params)),
              RemoteActorCredentialSavingResult::kSuccess);
    TestPasswordStore::PasswordMap stored =
        GetAllLoginsSync(account_store_.get());
    ASSERT_THAT(stored["https://basic.example/"], SizeIs(1));
    EXPECT_EQ(stored["https://basic.example/"][0].scheme,
              PasswordForm::Scheme::kBasic);
    EXPECT_EQ(stored["https://basic.example/"][0].password_value,
              PasswordString(u"basic_pw"));
  }

  // 7. Real GPM federated entry (`federation://` signon_realm) is preserved
  //    while inserting a new HTML password entry for the HTTPS signon_realm.
  {
    StoredCredential real_federated =
        MakeCredential("https://federated.example/", u"alice", u"");
    real_federated.signon_realm = "federation://federated.example/idp.example";
    real_federated.federation_origin =
        url::SchemeHostPort(GURL("https://idp.example"));
    AddAccountLogin(std::move(real_federated));

    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    NewCredentialParameters params = MakeManualAuthParams(
        /*save_to_gpm=*/true, /*save_to_passbox=*/true, "federated.example");
    params.password = PasswordString(u"pw_html");
    EXPECT_EQ(RunSave(std::move(params)),
              RemoteActorCredentialSavingResult::kSuccess);
    TestPasswordStore::PasswordMap stored =
        GetAllLoginsSync(account_store_.get());
    ASSERT_THAT(stored["https://federated.example/"], SizeIs(1));
    EXPECT_EQ(stored["https://federated.example/"][0].password_value,
              PasswordString(u"pw_html"));
    ASSERT_THAT(stored["federation://federated.example/idp.example"],
                SizeIs(1));
    EXPECT_TRUE(stored["federation://federated.example/idp.example"][0]
                    .federation_origin.IsValid());
  }
}

TEST_F(RemoteActorCredentialSavingControllerTest,
       ManualAuthenticationDegradesToPassboxOnlyWhenGpmUnavailable) {
  base::test::ScopedFeatureList feature_list(
      features::kRemoteActorManualAuthentication);
  base::HistogramTester histograms;

  auto run_during_passbox_share = [&](std::string_view domain_or_origin,
                                      base::OnceClosure mutate_state) {
    base::RunLoop run_loop;
    RemoteActorCredentialSharingService::SharePasswordCallback share_callback;
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce([&](const ShareParameters&,
                      RemoteActorCredentialSharingService::SharePasswordCallback
                          callback) {
          share_callback = std::move(callback);
          run_loop.Quit();
        });
    base::test::TestFuture<RemoteActorCredentialSavingResult> result;
    auto controller = CreateController();
    controller->Start(
        MakeManualAuthParams(/*save_to_gpm=*/true, /*save_to_passbox=*/true,
                             domain_or_origin),
        result.GetCallback());
    run_loop.Run();
    EXPECT_TRUE(share_callback);
    std::move(mutate_state).Run();
    std::move(share_callback).Run(true);
    return result.Get();
  };

  // 1a. Managed `kCredentialsEnableService = false` degrades to Passbox-only.
  {
    pref_service_.SetManagedPref(prefs::kCredentialsEnableService,
                                 base::Value(false));
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    EXPECT_EQ(RunSave(MakeManualAuthParams(/*save_to_gpm=*/true,
                                           /*save_to_passbox=*/true,
                                           "managedoff.example")),
              RemoteActorCredentialSavingResult::kSuccess);
    EXPECT_FALSE(GetAllLoginsSync(account_store_.get())
                     .contains("https://managedoff.example/"));
    pref_service_.RemoveManagedPref(prefs::kCredentialsEnableService);
  }

  // 1b. Unmanaged user `kCredentialsEnableService = false` before `Start()`
  //     also degrades to Passbox-only (contrasting with `kAgentSave`).
  {
    pref_service_.SetBoolean(prefs::kCredentialsEnableService, false);
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    EXPECT_EQ(RunSave(MakeManualAuthParams(/*save_to_gpm=*/true,
                                           /*save_to_passbox=*/true,
                                           "userprefoff.example")),
              RemoteActorCredentialSavingResult::kSuccess);
    EXPECT_FALSE(GetAllLoginsSync(account_store_.get())
                     .contains("https://userprefoff.example/"));
    pref_service_.SetBoolean(prefs::kCredentialsEnableService, true);
  }

  // 1c. Locked vault (trusted vault key required) degrades to Passbox-only.
  {
    sync_service_.SetTrustedVaultKeyRequired(true);
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    EXPECT_EQ(RunSave(MakeManualAuthParams(/*save_to_gpm=*/true,
                                           /*save_to_passbox=*/true,
                                           "trustedvault.example")),
              RemoteActorCredentialSavingResult::kSuccess);
    EXPECT_FALSE(GetAllLoginsSync(account_store_.get())
                     .contains("https://trustedvault.example/"));
    sync_service_.SetTrustedVaultKeyRequired(false);
  }

  // 2. Password sync/account storage disabled degrades to Passbox-only.
  {
    sync_service_.GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/false, syncer::UserSelectableTypeSet());
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    EXPECT_EQ(RunSave(MakeManualAuthParams(/*save_to_gpm=*/true,
                                           /*save_to_passbox=*/true,
                                           "nosync.example")),
              RemoteActorCredentialSavingResult::kSuccess);
    EXPECT_FALSE(GetAllLoginsSync(account_store_.get())
                     .contains("https://nosync.example/"));
    sync_service_.GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/true, syncer::UserSelectableTypeSet::All());
  }

  // 3. `GetLogins()` backend error degrades to Passbox-only.
  {
    account_store_->ReturnErrorOnRequest(PasswordStoreBackendError(
        PasswordStoreBackendErrorType::kUncategorized));
    account_store_->SetError(ActionableError::kNoError);
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    EXPECT_EQ(RunSave(MakeManualAuthParams(/*save_to_gpm=*/true,
                                           /*save_to_passbox=*/true,
                                           "storeerr.example")),
              RemoteActorCredentialSavingResult::kSuccess);
    account_store_->ReturnErrorOnRequest(std::nullopt);
    EXPECT_FALSE(GetAllLoginsSync(account_store_.get())
                     .contains("https://storeerr.example/"));
  }

  // 4. `kCredentialsEnableService` flipped to false while `GetLogins()` is
  //    still queued clears pending updates and degrades to Passbox-only.
  {
    AddAccountLogin(
        MakeCredential("https://queuedpref.example/", u"alice", u"old_pw"));
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    base::test::TestFuture<RemoteActorCredentialSavingResult> result;
    auto controller = CreateController();
    NewCredentialParameters params = MakeManualAuthParams(
        /*save_to_gpm=*/true, /*save_to_passbox=*/true, "queuedpref.example");
    params.password = PasswordString(u"new_pw");
    controller->Start(std::move(params), result.GetCallback());
    pref_service_.SetBoolean(prefs::kCredentialsEnableService, false);
    EXPECT_EQ(result.Get(), RemoteActorCredentialSavingResult::kSuccess);
    pref_service_.SetBoolean(prefs::kCredentialsEnableService, true);
    TestPasswordStore::PasswordMap stored =
        GetAllLoginsSync(account_store_.get());
    ASSERT_THAT(stored["https://queuedpref.example/"], SizeIs(1));
    EXPECT_EQ(stored["https://queuedpref.example/"][0].password_value,
              PasswordString(u"old_pw"));
  }

  // 5. Identity degrades while `GetLogins()` is still queued: aborts before
  //    uploading to Passbox or writing to GPM.
  {
    EXPECT_CALL(sharing_service_, SharePassword).Times(0);
    base::test::TestFuture<RemoteActorCredentialSavingResult> result;
    auto controller = CreateController();
    controller->Start(
        MakeManualAuthParams(/*save_to_gpm=*/true, /*save_to_passbox=*/true,
                             "queuedidentity.example"),
        result.GetCallback());
    sync_service_.SetPersistentAuthError();
    EXPECT_EQ(
        result.Get(),
        RemoteActorCredentialSavingResult::kUserIdentityOrSyncStateInvalid);
    sync_service_.ClearAuthError();
    EXPECT_FALSE(GetAllLoginsSync(account_store_.get())
                     .contains("https://queuedidentity.example/"));
  }

  // 6. Policy flipped to disabled while `SharePassword` is in flight degrades
  //    the post-Passbox GPM write to `kSuccess`.
  EXPECT_EQ(run_during_passbox_share(
                "postpassboxpolicy.example", base::BindLambdaForTesting([&]() {
                  pref_service_.SetManagedPref(prefs::kCredentialsEnableService,
                                               base::Value(false));
                })),
            RemoteActorCredentialSavingResult::kSuccess);
  EXPECT_FALSE(GetAllLoginsSync(account_store_.get())
                   .contains("https://postpassboxpolicy.example/"));
  pref_service_.RemoveManagedPref(prefs::kCredentialsEnableService);

  // 7. `AddLogin()` backend failure after `SharePassword` succeeds degrades
  //    to `kSuccess`.
  EXPECT_EQ(
      run_during_passbox_share(
          "postpassboxwriteerr.example", base::BindLambdaForTesting([&]() {
            account_store_->ReturnErrorOnRequest(PasswordStoreBackendError(
                PasswordStoreBackendErrorType::kUncategorized));
            account_store_->SetError(ActionableError::kNoError);
          })),
      RemoteActorCredentialSavingResult::kSuccess);
  account_store_->ReturnErrorOnRequest(std::nullopt);
  EXPECT_FALSE(GetAllLoginsSync(account_store_.get())
                   .contains("https://postpassboxwriteerr.example/"));

  // 8. User `kCredentialsEnableService = false` flipped while `SharePassword`
  //    is in flight degrades the post-Passbox GPM write to `kSuccess`.
  EXPECT_EQ(
      run_during_passbox_share(
          "postpassboxuserpref.example", base::BindLambdaForTesting([&]() {
            pref_service_.SetBoolean(prefs::kCredentialsEnableService, false);
          })),
      RemoteActorCredentialSavingResult::kSuccess);
  EXPECT_FALSE(GetAllLoginsSync(account_store_.get())
                   .contains("https://postpassboxuserpref.example/"));
  pref_service_.SetBoolean(prefs::kCredentialsEnableService, true);

  // 9. Locked vault (custom passphrase required) degrades to Passbox-only.
  {
    sync_service_.SetPassphraseRequired();
    EXPECT_CALL(sharing_service_, SharePassword(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    EXPECT_EQ(RunSave(MakeManualAuthParams(/*save_to_gpm=*/true,
                                           /*save_to_passbox=*/true,
                                           "passphrase.example")),
              RemoteActorCredentialSavingResult::kSuccess);
    EXPECT_FALSE(GetAllLoginsSync(account_store_.get())
                     .contains("https://passphrase.example/"));
  }

  // Manual authentication does not emit into `saveAgentPassword` histograms.
  histograms.ExpectTotalCount(kResultHistogram, 0);
}
#else
TEST_F(RemoteActorCredentialSavingControllerTest,
       ManualAuthenticationDisabledOnUnsupportedPlatform) {
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);
  EXPECT_EQ(RunSave(MakeManualAuthParams()),
            RemoteActorCredentialSavingResult::kOtherError);
  EXPECT_TRUE(GetAllLoginsSync(account_store_.get()).empty());
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

}  // namespace

}  // namespace password_manager
