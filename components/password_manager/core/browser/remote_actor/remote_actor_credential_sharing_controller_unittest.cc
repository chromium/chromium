// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/password_manager/core/browser/affiliation/mock_affiliated_match_helper.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_service.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/protocol/password_specifics.pb.h"
#include "components/sync/test/test_sync_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace password_manager {

namespace {

using testing::_;
using testing::AllOf;
using testing::ByMove;
using testing::Eq;
using testing::Field;
using testing::IsEmpty;
using testing::Not;
using testing::Pointee;
using testing::Property;
using testing::Return;
using testing::UnorderedElementsAre;

constexpr char kTaskId[] = "actor_id";
constexpr std::string_view kResultHistogram =
    "PasswordManager.RemoteActorCredentialSharing.Result";

StoredCredential MakeCredential(std::string_view url_spec,
                                std::u16string_view username = u"user",
                                std::u16string_view password = u"pass") {
  StoredCredential credential;
  credential.url = GURL(url_spec);
  credential.signon_realm =
      password_manager_util::GetSignonRealm(credential.url);
  credential.username_value = std::u16string(username);
  credential.password_value = PasswordString(std::u16string(password));
  return credential;
}

std::u16string ExpectedReauthMessage(std::u16string_view domain) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_IOS)
  return l10n_util::GetStringFUTF16(IDS_PASSWORD_MANAGER_FILLING_REAUTH,
                                    std::u16string(domain));
#else
  return std::u16string();
#endif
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

class FakeDelegate : public RemoteActorCredentialSharingController::Delegate {
 public:
  void ShowCredentialSelection(
      std::vector<std::unique_ptr<PasswordForm>> credentials,
      const url::Origin& origin,
      base::OnceCallback<void(CredentialOrError)> callback) override {
    show_credential_selection_called_ = true;
    credential_domain_ = origin.Serialize();
    selection_callback_ = std::move(callback);
    shown_credentials_.SetValue(std::move(credentials));
  }

  void OnAutoSharingCredential(const PasswordForm& credential,
                               const url::Origin& origin) override {
    auto_shared_credential_ = credential;
    auto_shared_domain_ = origin.Serialize();
    if (on_auto_sharing_callback_) {
      std::move(on_auto_sharing_callback_).Run();
    }
  }

  MOCK_METHOD(void,
              CheckIfReauthBeforeFillingRequired,
              (base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthenticator>,
              GetDeviceAuthenticator,
              (),
              (override));

  std::vector<std::unique_ptr<PasswordForm>> TakeShownCredentials() {
    return shown_credentials_.Take();
  }

  bool was_called() const {
    return show_credential_selection_called_ ||
           auto_shared_credential_.has_value();
  }
  bool show_credential_selection_called() const {
    return show_credential_selection_called_;
  }
  const std::string& credential_domain() const { return credential_domain_; }
  const std::optional<PasswordForm>& auto_shared_credential() const {
    return auto_shared_credential_;
  }
  const std::string& auto_shared_domain() const { return auto_shared_domain_; }

  void set_on_auto_sharing_callback(base::OnceClosure callback) {
    on_auto_sharing_callback_ = std::move(callback);
  }

  void SelectCredential(CredentialOrError result) {
    ASSERT_TRUE(selection_callback_);
    std::move(selection_callback_).Run(std::move(result));
  }

 private:
  bool show_credential_selection_called_ = false;
  std::string credential_domain_;
  std::optional<PasswordForm> auto_shared_credential_;
  std::string auto_shared_domain_;
  base::OnceClosure on_auto_sharing_callback_;
  base::OnceCallback<void(CredentialOrError)> selection_callback_;
  base::test::TestFuture<std::vector<std::unique_ptr<PasswordForm>>>
      shown_credentials_;
};

class RemoteActorCredentialSharingControllerTest : public testing::Test {
 protected:
  void SetUp() override {
    profile_store_->Init();
    account_store_->Init();
    account_store_->SetAffiliatedMatchHelper(&mock_match_helper_);

    account_info_ = identity_test_env_.MakePrimaryAccountAvailable(
        "user@gmail.com", signin::ConsentLevel::kSignin);

    ON_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
        .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(false));
  }

  void TearDown() override {
    account_store_->ShutdownOnUIThread();
    profile_store_->ShutdownOnUIThread();
  }

  std::string gaia_id() const { return account_info_.GetGaiaId().ToString(); }

  void AddProfileLogin(std::string_view url_spec = "https://example.com",
                       std::u16string_view username = u"user",
                       std::u16string_view password = u"pass") {
    StoredCredential credential = MakeCredential(url_spec, username, password);
    credential.in_store = PasswordForm::Store::kProfileStore;
    profile_store_->AddLogin(std::move(credential));
  }

  void AddAccountLogin(StoredCredential credential) {
    credential.in_store = PasswordForm::Store::kAccountStore;
    account_store_->AddLogin(std::move(credential));
  }

  void AddAccountLogin(std::string_view url_spec = "https://example.com",
                       std::u16string_view username = u"user",
                       std::u16string_view password = u"pass") {
    AddAccountLogin(MakeCredential(url_spec, username, password));
  }

  std::unique_ptr<RemoteActorCredentialSharingController> CreateController(
      RemoteActorCredentialSharingService* sharing_service,
      PasswordStoreInterface* profile_store = nullptr,
      PasswordStoreInterface* account_store = nullptr,
      bool use_default_stores = true) {
    return std::make_unique<RemoteActorCredentialSharingController>(
        identity_test_env_.identity_manager(), &sync_service_,
        use_default_stores ? profile_store_.get() : profile_store,
        use_default_stores ? account_store_.get() : account_store,
        sharing_service, &delegate_);
  }

  std::unique_ptr<RemoteActorCredentialSharingController> CreateController() {
    return CreateController(&sharing_service_);
  }

  std::unique_ptr<RemoteActorCredentialSharingController> StartController(
      std::string_view domain = "example.com",
      RemoteActorCredentialSharingController::ResultCallback callback =
          base::DoNothing()) {
    auto controller = CreateController();
    controller->Start(gaia_id(), domain, kTaskId, std::move(callback));
    return controller;
  }

  RemoteActorCredentialSharingResult RunSharingFlowAndSelect() {
    AddAccountLogin();
    base::test::TestFuture<RemoteActorCredentialSharingResult> result;
    auto controller = StartController("example.com", result.GetCallback());
    std::vector<std::unique_ptr<PasswordForm>> credentials =
        delegate_.TakeShownCredentials();
    EXPECT_EQ(credentials.size(), 1u);
    if (credentials.size() != 1u) {
      return RemoteActorCredentialSharingResult::kOtherError;
    }
    delegate_.SelectCredential(*credentials[0]);
    return result.Get();
  }

  // Starts a sharing flow, selects the single saved credential, and captures
  // the pending `CheckIfReauthBeforeFillingRequired()` callback while verifying
  // that authentication and sharing have not started yet.
  void StartAndCaptureReauthCheck(
      std::unique_ptr<RemoteActorCredentialSharingController>& controller,
      base::OnceCallback<void(bool)>& reauth_check_callback,
      RemoteActorCredentialSharingController::ResultCallback result_callback =
          base::DoNothing(),
      std::optional<RemoteActorType> actor_type = std::nullopt) {
    AddAccountLogin();

    EXPECT_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
        .WillOnce([&reauth_check_callback](base::OnceCallback<void(bool)> cb) {
          reauth_check_callback = std::move(cb);
        });
    EXPECT_CALL(delegate_, GetDeviceAuthenticator).Times(0);
    EXPECT_CALL(sharing_service_, SharePassword).Times(0);

    controller = CreateController();
    if (actor_type) {
      controller->SetActorParameters(*actor_type, "", std::nullopt);
    }
    controller->Start(gaia_id(), "example.com", kTaskId,
                      std::move(result_callback));

    std::vector<std::unique_ptr<PasswordForm>> credentials =
        delegate_.TakeShownCredentials();
    ASSERT_EQ(credentials.size(), 1u);
    delegate_.SelectCredential(*credentials[0]);
    ASSERT_TRUE(reauth_check_callback);
  }

  base::test::TaskEnvironment task_environment_;
  signin::IdentityTestEnvironment identity_test_env_;
  syncer::TestSyncService sync_service_;
  scoped_refptr<TestPasswordStore> profile_store_ =
      base::MakeRefCounted<TestPasswordStore>(IsAccountStore(false));
  scoped_refptr<TestPasswordStore> account_store_ =
      base::MakeRefCounted<TestPasswordStore>(IsAccountStore(true));
  affiliations::FakeAffiliationService fake_affiliation_service_;
  testing::NiceMock<MockAffiliatedMatchHelper> mock_match_helper_{
      &fake_affiliation_service_};
  testing::NiceMock<MockRemoteActorCredentialSharingService> sharing_service_;
  testing::NiceMock<FakeDelegate> delegate_;
  AccountInfo account_info_;
};

TEST_F(RemoteActorCredentialSharingControllerTest,
       RequestWithEmptyGaiaIdReturnsFalse) {
  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->Start(/*gaia_id=*/"", "example.com", kTaskId,
                    result.GetCallback());
  EXPECT_EQ(
      result.Get(),
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       SyncInactive_OnlyAccountStoreQueried) {
  AddProfileLogin("https://example.com", u"profile_user");
  AddAccountLogin("https://example.com", u"account_user");

  auto controller = StartController("example.com");
  EXPECT_THAT(delegate_.TakeShownCredentials(),
              UnorderedElementsAre(Pointee(
                  Field(&PasswordForm::username_value, u"account_user"))));
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       SyncInactive_LocalOnlyCredentialNotOffered) {
  AddProfileLogin("https://example.com", u"local_only_user");

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = StartController("example.com", result.GetCallback());
  EXPECT_EQ(result.Get(),
            RemoteActorCredentialSharingResult::kNoPasswordsFound);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       DuplicateCredentials_CollapsedToBestMatch) {
  StoredCredential older_exact = MakeCredential("https://example.com/login",
                                                u"alice", u"older_exact_pass");
  older_exact.username_element = u"old_user_field";
  older_exact.date_last_used = base::Time::FromTimeT(100);
  AddAccountLogin(std::move(older_exact));

  StoredCredential newer_exact = MakeCredential("https://example.com/signin",
                                                u"alice", u"newer_exact_pass");
  newer_exact.username_element = u"new_user_field";
  newer_exact.date_last_used = base::Time::FromTimeT(200);
  AddAccountLogin(std::move(newer_exact));

  // Even newer PSL match for "alice"; exact match still takes priority.
  StoredCredential psl =
      MakeCredential("https://sub.example.com/login", u"alice", u"psl_pass");
  psl.date_last_used = base::Time::FromTimeT(300);
  AddAccountLogin(std::move(psl));

  AddAccountLogin("https://example.com/login", u"bob", u"bob_pass");

  auto controller = StartController("example.com");
  EXPECT_THAT(delegate_.TakeShownCredentials(),
              UnorderedElementsAre(
                  Pointee(AllOf(Field(&PasswordForm::username_value, u"alice"),
                                Field(&PasswordForm::password_value,
                                      PasswordString(u"newer_exact_pass")))),
                  Pointee(AllOf(Field(&PasswordForm::username_value, u"bob"),
                                Field(&PasswordForm::password_value,
                                      PasswordString(u"bob_pass"))))));
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       BlockedByUserAndNonPasswordEntries_AreNotOffered) {
  StoredCredential blocked = MakeCredential("https://example.com", u"", u"");
  blocked.blocked_by_user = true;
  AddAccountLogin(std::move(blocked));

  StoredCredential basic_auth =
      MakeCredential("https://example.com", u"basic_user", u"basic_pass");
  basic_auth.scheme = PasswordForm::Scheme::kBasic;
  AddAccountLogin(std::move(basic_auth));

  StoredCredential federated = MakeCredential(
      "https://example.com", u"federated_user", u"federated_pass");
  federated.signon_realm = "federation://example.com/idp.example.com";
  federated.federation_origin =
      url::SchemeHostPort(GURL("https://idp.example.com"));
  AddAccountLogin(std::move(federated));

  AddAccountLogin("https://example.com", u"empty_pass_user", /*password=*/u"");

  {
    base::test::TestFuture<RemoteActorCredentialSharingResult> result;
    auto controller = StartController("example.com", result.GetCallback());
    EXPECT_EQ(result.Get(),
              RemoteActorCredentialSharingResult::kNoPasswordsFound);
  }

  AddAccountLogin("https://example.com", u"valid_user", u"valid_pass");
  auto controller = StartController("example.com");
  EXPECT_THAT(delegate_.TakeShownCredentials(),
              UnorderedElementsAre(Pointee(
                  Field(&PasswordForm::username_value, u"valid_user"))));
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       SyncActive_OnlyProfileStoreQueried) {
  // Explicitly exercise the legacy sync-the-feature state where synced
  // passwords reside in the profile store.
  sync_service_.SetSignedIn(signin::ConsentLevel::kSync);
  AddProfileLogin("https://example.com", u"profile_user");
  AddAccountLogin("https://example.com", u"account_user");

  auto controller = StartController("example.com");
  EXPECT_THAT(delegate_.TakeShownCredentials(),
              UnorderedElementsAre(Pointee(
                  Field(&PasswordForm::username_value, u"profile_user"))));
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       RequestFailsWhenTrustedVaultKeyRequired) {
  sync_service_.SetTrustedVaultKeyRequired(true);

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = StartController("example.com", result.GetCallback());
  EXPECT_EQ(
      result.Get(),
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       ExactAffiliatedAndPSLAllowed_GroupedIgnored) {
  AddAccountLogin("https://example.com", u"exact_user");
  AddAccountLogin("https://affiliated.com", u"affiliated_user");
  AddAccountLogin("https://www.example.com", u"psl_user");
  AddAccountLogin("https://grouped.com", u"grouped_user");

  mock_match_helper_.ExpectCallToGetAffiliatedAndGrouped(
      PasswordFormDigest(PasswordForm::Scheme::kHtml, "https://example.com/",
                         GURL("https://example.com/")),
      /*affiliated_realms=*/{"https://affiliated.com/"},
      /*grouped_realms=*/{"https://grouped.com/"});

  auto controller = StartController("example.com");
  EXPECT_THAT(
      delegate_.TakeShownCredentials(),
      UnorderedElementsAre(
          Pointee(Field(&PasswordForm::username_value, u"exact_user")),
          Pointee(Field(&PasswordForm::username_value, u"affiliated_user")),
          Pointee(Field(&PasswordForm::username_value, u"psl_user"))));
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       DomainWithHttpsScheme_IsAccepted) {
  AddAccountLogin("https://example.com", u"exact_user");
  mock_match_helper_.ExpectCallToGetAffiliatedAndGrouped(
      PasswordFormDigest(PasswordForm::Scheme::kHtml, "https://example.com/",
                         GURL("https://example.com/")),
      /*affiliated_realms=*/{}, /*grouped_realms=*/{});

  auto controller = StartController("https://example.com");
  EXPECT_THAT(delegate_.TakeShownCredentials(),
              UnorderedElementsAre(Pointee(
                  Field(&PasswordForm::username_value, u"exact_user"))));
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       DomainWithFullHttpsUrl_IsCanonicalizedToOrigin) {
  AddAccountLogin("https://example.com:8443", u"https_user");
  mock_match_helper_.ExpectCallToGetAffiliatedAndGrouped(
      PasswordFormDigest(PasswordForm::Scheme::kHtml,
                         "https://example.com:8443/",
                         GURL("https://example.com:8443/")),
      /*affiliated_realms=*/{}, /*grouped_realms=*/{});

  auto controller = StartController("https://Example.COM:8443/login?x=1");
  EXPECT_THAT(delegate_.TakeShownCredentials(),
              UnorderedElementsAre(Pointee(
                  Field(&PasswordForm::username_value, u"https_user"))));
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       DomainWithInvalidOrigin_IsRejected) {
  constexpr std::string_view kInvalidDomains[] = {
      "",
      "https://",
      "://",
      "http://[invalid]",
      "example.com:invalid_port",
      "http://example.com",
      "https://user:pass@example.com",
      "google.com",
      "accounts.google.com",
      "gmail.com",
      "127.0.0.1",
      "localhost",
      "example.com."};
  base::HistogramTester histograms;
  for (std::string_view domain : kInvalidDomains) {
    SCOPED_TRACE(domain);
    base::test::TestFuture<RemoteActorCredentialSharingResult> result;
    auto controller = StartController(domain, result.GetCallback());
    EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kOtherError);
  }
  histograms.ExpectUniqueSample(kResultHistogram,
                                RemoteActorCredentialSharingResult::kOtherError,
                                std::size(kInvalidDomains));
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       SuccessFlow_SelectCredential) {
  using ShareParams = RemoteActorCredentialSharingService::ShareParameters;
  base::HistogramTester histograms;
  AddAccountLogin();

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = StartController("example.com", result.GetCallback());
  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_EQ(credentials[0]->username_value, u"user");
  EXPECT_EQ(delegate_.credential_domain(), "https://example.com");

  EXPECT_CALL(
      sharing_service_,
      SharePassword(
          AllOf(
              Field(&ShareParams::password_data,
                    Property(&sync_pb::PasswordSpecificsData::username_value,
                             "user")),
              Field(&ShareParams::password_data,
                    Property(&sync_pb::PasswordSpecificsData::password_value,
                             "pass")),
              Field(&ShareParams::web_origin, "https://example.com"),
              Field(&ShareParams::task_id, "actor_id"),
              Field(&ShareParams::actor_oauth_client_id, IsEmpty()),
              Field(&ShareParams::task_namespace_id, Eq(std::nullopt)),
              Property(&ShareParams::password_client_tag_hash, Not(IsEmpty()))),
          _))
      .WillOnce(base::test::RunOnceCallback<1>(true));

  delegate_.SelectCredential(*credentials[0]);
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       SuccessFlow_ForwardsConfiguredAgentParameters) {
  using ShareParams = RemoteActorCredentialSharingService::ShareParameters;
  base::HistogramTester histograms;
  AddAccountLogin();

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetActorParameters(RemoteActorType::kSearch,
                                 "test_agent_client_id", 41);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 1u);

  EXPECT_CALL(
      sharing_service_,
      SharePassword(AllOf(Field(&ShareParams::task_id, "actor_id"),
                          Field(&ShareParams::actor_oauth_client_id,
                                "test_agent_client_id"),
                          Field(&ShareParams::task_namespace_id, Eq(41))),
                    _))
      .WillOnce(base::test::RunOnceCallback<1>(true));

  delegate_.SelectCredential(*credentials[0]);
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Search.Result",
      RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result", 0);
}

TEST_F(RemoteActorCredentialSharingControllerTest, FailureFlow_SharingFailed) {
  base::HistogramTester histograms;
  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(false));

  EXPECT_EQ(RunSharingFlowAndSelect(),
            RemoteActorCredentialSharingResult::kSharingFailed);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSharingFailed, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest, SuccessFlow_CancelDialog) {
  base::HistogramTester histograms;
  AddAccountLogin();

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = StartController("example.com", result.GetCallback());
  ASSERT_EQ(delegate_.TakeShownCredentials().size(), 1u);

  delegate_.SelectCredential(base::unexpected(
      RemoteActorCredentialSharingResult::kUserCancelledDialog));
  EXPECT_EQ(result.Get(),
            RemoteActorCredentialSharingResult::kUserCancelledDialog);
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest, ReauthEnabled_Success) {
  base::HistogramTester histograms;
  EXPECT_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillOnce(base::test::RunOnceCallback<0>(true));
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator,
              AuthenticateWithMessage(ExpectedReauthMessage(u"example.com"), _))
      .WillOnce(base::test::RunOnceCallback<1>(true));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));
  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  EXPECT_EQ(RunSharingFlowAndSelect(),
            RemoteActorCredentialSharingResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest, ReauthEnabled_Failure) {
  base::HistogramTester histograms;
  EXPECT_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillOnce(base::test::RunOnceCallback<0>(true));
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator,
              AuthenticateWithMessage(ExpectedReauthMessage(u"example.com"), _))
      .WillOnce(base::test::RunOnceCallback<1>(false));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  EXPECT_EQ(RunSharingFlowAndSelect(),
            RemoteActorCredentialSharingResult::kAuthenticatorFailed);
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kAuthenticatorFailed, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest, ReauthDisabled_NoPrompt) {
  EXPECT_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillOnce(base::test::RunOnceCallback<0>(false));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator).Times(0);
  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  EXPECT_EQ(RunSharingFlowAndSelect(),
            RemoteActorCredentialSharingResult::kSuccess);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       AsyncReauthCheck_Required_AuthenticatesAndShares) {
  base::HistogramTester histograms;
  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  base::OnceCallback<void(bool)> reauth_check_callback;
  std::unique_ptr<RemoteActorCredentialSharingController> controller;
  ASSERT_NO_FATAL_FAILURE(StartAndCaptureReauthCheck(
      controller, reauth_check_callback, result.GetCallback()));

  EXPECT_TRUE(controller->IsActive());
  EXPECT_FALSE(result.IsReady());
  testing::Mock::VerifyAndClearExpectations(&delegate_);
  testing::Mock::VerifyAndClearExpectations(&sharing_service_);

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator,
              AuthenticateWithMessage(ExpectedReauthMessage(u"example.com"), _))
      .WillOnce(base::test::RunOnceCallback<1>(true));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));
  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  std::move(reauth_check_callback).Run(true);
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       AsyncReauthCheck_NotRequired_SharesWithoutAuthenticator) {
  base::HistogramTester histograms;
  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  base::OnceCallback<void(bool)> reauth_check_callback;
  std::unique_ptr<RemoteActorCredentialSharingController> controller;
  ASSERT_NO_FATAL_FAILURE(StartAndCaptureReauthCheck(
      controller, reauth_check_callback, result.GetCallback()));

  EXPECT_FALSE(result.IsReady());
  testing::Mock::VerifyAndClearExpectations(&sharing_service_);

  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  std::move(reauth_check_callback).Run(false);
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       CancelDuringReauthCheck_LogsCancelledAndDropsLateResult) {
  base::HistogramTester histograms;
  base::OnceCallback<void(bool)> reauth_check_callback;
  std::unique_ptr<RemoteActorCredentialSharingController> controller;
  ASSERT_NO_FATAL_FAILURE(StartAndCaptureReauthCheck(
      controller, reauth_check_callback,
      base::BindOnce([](RemoteActorCredentialSharingResult) { FAIL(); }),
      RemoteActorType::kGemini));

  controller->Cancel();
  EXPECT_FALSE(controller->IsActive());
  EXPECT_TRUE(reauth_check_callback.IsCancelled());

  std::move(reauth_check_callback).Run(true);
  task_environment_.RunUntilIdle();

  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result",
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       DestructorDuringReauthCheck_DropsLateResult) {
  base::OnceCallback<void(bool)> reauth_check_callback;
  std::unique_ptr<RemoteActorCredentialSharingController> controller;
  ASSERT_NO_FATAL_FAILURE(
      StartAndCaptureReauthCheck(controller, reauth_check_callback));

  controller.reset();
  EXPECT_TRUE(reauth_check_callback.IsCancelled());
  std::move(reauth_check_callback).Run(true);
  task_environment_.RunUntilIdle();
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       ReauthRequired_NullAuthenticatorFailsClosed) {
  base::HistogramTester histograms;

  EXPECT_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillOnce(base::test::RunOnceCallback<0>(true));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(nullptr)));
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  EXPECT_EQ(RunSharingFlowAndSelect(),
            RemoteActorCredentialSharingResult::kAuthenticatorFailed);
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kAuthenticatorFailed, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       DestructorCancelsOngoingAuthentication) {
  AddAccountLogin();

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  ON_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(true));
  EXPECT_CALL(*authenticator, AuthenticateWithMessage);
  EXPECT_CALL(*authenticator, Cancel);
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));

  auto controller = StartController("example.com");
  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 1u);

  delegate_.SelectCredential(*credentials[0]);
  controller.reset();
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       FailureFlow_NoPasswordsFound) {
  base::HistogramTester histograms;
  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = StartController("example.com", result.GetCallback());

  EXPECT_EQ(result.Get(),
            RemoteActorCredentialSharingResult::kNoPasswordsFound);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kNoPasswordsFound,
      1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       FailureFlow_SharingServiceUnavailable) {
  base::HistogramTester histograms;
  AddAccountLogin();

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController(/*sharing_service=*/nullptr);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 1u);
  delegate_.SelectCredential(*credentials[0]);

  EXPECT_EQ(result.Get(),
            RemoteActorCredentialSharingResult::kSharingServiceUnavailable);
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kSharingServiceUnavailable, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       RequestWithEmptyTaskIdRejected) {
  base::HistogramTester histograms;
  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->Start(gaia_id(), "example.com", /*task_id=*/"",
                    result.GetCallback());

  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kOtherError);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kOtherError, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       CancelDuringAuthentication_CancelsAuthAndLogsCancelledOnce) {
  base::HistogramTester histograms;
  AddAccountLogin();

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  ON_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(true));
  EXPECT_CALL(*authenticator, AuthenticateWithMessage);
  EXPECT_CALL(*authenticator, Cancel);
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));

  auto controller = CreateController();
  controller->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
  controller->Start(
      gaia_id(), "example.com", kTaskId,
      base::BindOnce([](RemoteActorCredentialSharingResult) { FAIL(); }));

  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 1u);
  delegate_.SelectCredential(*credentials[0]);

  controller->Cancel();
  controller->Cancel();
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(controller->IsActive());
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result",
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       CancelDuringSharePassword_LogsCancelledAndDropsLateCompletion) {
  base::HistogramTester histograms;
  AddAccountLogin();

  RemoteActorCredentialSharingService::SharePasswordCallback share_callback;
  EXPECT_CALL(sharing_service_, SharePassword(_, _))
      .WillOnce([&](const RemoteActorCredentialSharingService::ShareParameters&,
                    RemoteActorCredentialSharingService::SharePasswordCallback
                        callback) { share_callback = std::move(callback); });

  auto controller = CreateController();
  controller->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
  controller->Start(
      gaia_id(), "example.com", kTaskId,
      base::BindOnce([](RemoteActorCredentialSharingResult) { FAIL(); }));

  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 1u);
  delegate_.SelectCredential(*credentials[0]);
  ASSERT_TRUE(share_callback);

  controller->Cancel();
  EXPECT_FALSE(controller->IsActive());

  std::move(share_callback).Run(true);
  task_environment_.RunUntilIdle();

  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result",
      RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       CancelAfterPostedError_DoesNotOverwriteLoggedResult) {
  base::HistogramTester histograms;
  auto controller = CreateController();
  controller->SetActorParameters(RemoteActorType::kGemini, "", std::nullopt);
  controller->Start(
      gaia_id(), "example.com", /*task_id=*/"",
      base::BindOnce([](RemoteActorCredentialSharingResult) { FAIL(); }));

  EXPECT_TRUE(controller->IsActive());
  controller->Cancel();
  EXPECT_FALSE(controller->IsActive());
  task_environment_.RunUntilIdle();

  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kOtherError, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result",
      RemoteActorCredentialSharingResult::kOtherError, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       RequestFailsWhenPassphraseRequired) {
  sync_service_.SetPassphraseRequired();

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = StartController("example.com", result.GetCallback());
  EXPECT_EQ(
      result.Get(),
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       StoreBackendErrorReturnsOtherError) {
  AddAccountLogin("https://example.com", u"user");
  account_store_->ReturnErrorOnRequest(
      PasswordStoreBackendError(PasswordStoreBackendErrorType::kUncategorized));

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = StartController("example.com", result.GetCallback());
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kOtherError);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       UnrelatedInactionableStoreErrorDoesNotBlockSharing) {
  AddAccountLogin("https://example.com", u"user");
  account_store_->SetError(ActionableError::kInactionable);

  auto controller = StartController("example.com");
  EXPECT_THAT(delegate_.TakeShownCredentials(),
              UnorderedElementsAre(
                  Pointee(Field(&PasswordForm::username_value, u"user"))));
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       NullSyncedStoreReturnsOtherError) {
  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller =
      CreateController(&sharing_service_, /*profile_store=*/nullptr,
                       /*account_store=*/nullptr, /*use_default_stores=*/false);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kOtherError);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       GoogleAndGaiaLoginsFilteredOut) {
  AddAccountLogin("https://example.com", u"valid_user");
  AddAccountLogin("https://accounts.google.com", u"gaia_user");

  StoredCredential google_url =
      MakeCredential("https://example.com", u"google_url_user");
  google_url.url = GURL("https://google.com/login");
  AddAccountLogin(std::move(google_url));

  StoredCredential google_affiliated =
      MakeCredential("https://example.com", u"google_affiliated_user");
  google_affiliated.affiliated_web_realm = "https://accounts.google.com/";
  AddAccountLogin(std::move(google_affiliated));

  mock_match_helper_.ExpectCallToGetAffiliatedAndGrouped(
      PasswordFormDigest(PasswordForm::Scheme::kHtml, "https://example.com/",
                         GURL("https://example.com/")),
      /*affiliated_realms=*/{"https://accounts.google.com/"},
      /*grouped_realms=*/{});

  auto controller = StartController("example.com");
  EXPECT_THAT(delegate_.TakeShownCredentials(),
              UnorderedElementsAre(Pointee(
                  Field(&PasswordForm::username_value, u"valid_user"))));
}

#if BUILDFLAG(IS_IOS)
TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_SingleCredential_SucceedsWithoutReauth) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  using ShareParams = RemoteActorCredentialSharingService::ShareParameters;
  base::HistogramTester histograms;
  AddAccountLogin("https://example.com", u"user", u"pass");

  EXPECT_CALL(delegate_, CheckIfReauthBeforeFillingRequired).Times(0);
  EXPECT_CALL(delegate_, GetDeviceAuthenticator).Times(0);

  EXPECT_CALL(
      sharing_service_,
      SharePassword(
          AllOf(Field(&ShareParams::password_data,
                      Property(&sync_pb::PasswordSpecificsData::username_value,
                               "user")),
                Field(&ShareParams::password_data,
                      Property(&sync_pb::PasswordSpecificsData::password_value,
                               "pass")),
                Field(&ShareParams::web_origin, "https://example.com"),
                Field(&ShareParams::task_id, "actor_id")),
          _))
      .WillOnce(base::test::RunOnceCallback<1>(true));

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  EXPECT_FALSE(delegate_.show_credential_selection_called());
  ASSERT_TRUE(delegate_.auto_shared_credential().has_value());
  EXPECT_EQ(delegate_.auto_shared_credential()->username_value, u"user");
  EXPECT_EQ(delegate_.auto_shared_domain(), "https://example.com");
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}
#else
TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_SingleCredential_RequiresReauthWhenEnabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  using ShareParams = RemoteActorCredentialSharingService::ShareParameters;
  base::HistogramTester histograms;
  AddAccountLogin("https://example.com", u"user", u"pass");

  ON_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(true));
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator,
              AuthenticateWithMessage(ExpectedReauthMessage(u"example.com"), _))
      .WillOnce(base::test::RunOnceCallback<1>(true));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));

  EXPECT_CALL(
      sharing_service_,
      SharePassword(
          AllOf(Field(&ShareParams::password_data,
                      Property(&sync_pb::PasswordSpecificsData::username_value,
                               "user")),
                Field(&ShareParams::password_data,
                      Property(&sync_pb::PasswordSpecificsData::password_value,
                               "pass")),
                Field(&ShareParams::web_origin, "https://example.com"),
                Field(&ShareParams::task_id, "actor_id")),
          _))
      .WillOnce(base::test::RunOnceCallback<1>(true));

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  EXPECT_FALSE(delegate_.show_credential_selection_called());
  ASSERT_TRUE(delegate_.auto_shared_credential().has_value());
  EXPECT_EQ(delegate_.auto_shared_credential()->username_value, u"user");
  EXPECT_EQ(delegate_.auto_shared_domain(), "https://example.com");
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_SingleCredential_ReauthFailed) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  base::HistogramTester histograms;
  AddAccountLogin("https://example.com", u"user", u"pass");

  ON_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(true));
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator,
              AuthenticateWithMessage(ExpectedReauthMessage(u"example.com"), _))
      .WillOnce(base::test::RunOnceCallback<1>(false));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  EXPECT_EQ(result.Get(),
            RemoteActorCredentialSharingResult::kAuthenticatorFailed);
  EXPECT_FALSE(delegate_.show_credential_selection_called());
  EXPECT_TRUE(delegate_.auto_shared_credential().has_value());
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kAuthenticatorFailed, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_SingleCredential_SkipsReauthWhenSkipFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kRemoteActorCredentialSharingAlreadyConsented,
       features::kRemoteActorCredentialSharingSkipReauthAlreadyConsented},
      {});
  using ShareParams = RemoteActorCredentialSharingService::ShareParameters;
  base::HistogramTester histograms;
  AddAccountLogin("https://example.com", u"user", u"pass");

  EXPECT_CALL(delegate_, CheckIfReauthBeforeFillingRequired).Times(0);
  EXPECT_CALL(delegate_, GetDeviceAuthenticator).Times(0);

  EXPECT_CALL(
      sharing_service_,
      SharePassword(
          AllOf(Field(&ShareParams::password_data,
                      Property(&sync_pb::PasswordSpecificsData::username_value,
                               "user")),
                Field(&ShareParams::password_data,
                      Property(&sync_pb::PasswordSpecificsData::password_value,
                               "pass")),
                Field(&ShareParams::web_origin, "https://example.com"),
                Field(&ShareParams::task_id, "actor_id")),
          _))
      .WillOnce(base::test::RunOnceCallback<1>(true));

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  EXPECT_FALSE(delegate_.show_credential_selection_called());
  ASSERT_TRUE(delegate_.auto_shared_credential().has_value());
  EXPECT_EQ(delegate_.auto_shared_credential()->username_value, u"user");
  EXPECT_EQ(delegate_.auto_shared_domain(), "https://example.com");
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(
    RemoteActorCredentialSharingControllerTest,
    AutoShareWithConsent_MultipleCredentials_StillRequiresReauthWhenSkipFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kRemoteActorCredentialSharingAlreadyConsented,
       features::kRemoteActorCredentialSharingSkipReauthAlreadyConsented},
      {});
  base::HistogramTester histograms;
  AddAccountLogin("https://example.com", u"user1", u"pass1");
  AddAccountLogin("https://example.com", u"user2", u"pass2");

  ON_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(true));
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator,
              AuthenticateWithMessage(ExpectedReauthMessage(u"example.com"), _))
      .WillOnce(base::test::RunOnceCallback<1>(true));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));
  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 2u);
  EXPECT_FALSE(delegate_.auto_shared_credential().has_value());

  delegate_.SelectCredential(*credentials[0]);
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_PSLMatch_StillRequiresReauthWhenSkipFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kRemoteActorCredentialSharingAlreadyConsented,
       features::kRemoteActorCredentialSharingSkipReauthAlreadyConsented},
      {});
  base::HistogramTester histograms;
  AddAccountLogin("https://admin.example.com", u"psl_user", u"psl_pass");
  mock_match_helper_.ExpectCallToGetAffiliatedAndGrouped(
      PasswordFormDigest(PasswordForm::Scheme::kHtml,
                         "https://blog.example.com/",
                         GURL("https://blog.example.com/")),
      /*affiliated_realms=*/{}, /*grouped_realms=*/{});

  ON_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(true));
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(
      *authenticator,
      AuthenticateWithMessage(ExpectedReauthMessage(u"blog.example.com"), _))
      .WillOnce(base::test::RunOnceCallback<1>(true));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));
  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "blog.example.com", kTaskId,
                    result.GetCallback());

  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_TRUE(delegate_.show_credential_selection_called());
  EXPECT_FALSE(delegate_.auto_shared_credential().has_value());

  delegate_.SelectCredential(*credentials[0]);
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       WithoutConsent_SingleCredential_StillRequiresReauthWhenSkipFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kRemoteActorCredentialSharingAlreadyConsented,
       features::kRemoteActorCredentialSharingSkipReauthAlreadyConsented},
      {});
  base::HistogramTester histograms;
  AddAccountLogin("https://example.com", u"user", u"pass");

  ON_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(true));
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator,
              AuthenticateWithMessage(ExpectedReauthMessage(u"example.com"), _))
      .WillOnce(base::test::RunOnceCallback<1>(true));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));
  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(false);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_TRUE(delegate_.show_credential_selection_called());
  EXPECT_FALSE(delegate_.auto_shared_credential().has_value());

  delegate_.SelectCredential(*credentials[0]);
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}
#endif  // BUILDFLAG(IS_IOS)

TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_SingleCredential_SharingFailed) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  base::HistogramTester histograms;
  AddAccountLogin();

  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(false));

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSharingFailed);
  EXPECT_FALSE(delegate_.show_credential_selection_called());
  EXPECT_TRUE(delegate_.auto_shared_credential().has_value());
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSharingFailed, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_SingleCredential_SharingServiceUnavailable) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  base::HistogramTester histograms;
  AddAccountLogin();

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController(/*sharing_service=*/nullptr);
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  EXPECT_EQ(result.Get(),
            RemoteActorCredentialSharingResult::kSharingServiceUnavailable);
  EXPECT_FALSE(delegate_.show_credential_selection_called());
  EXPECT_TRUE(delegate_.auto_shared_credential().has_value());
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kSharingServiceUnavailable, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_SingleCredential_DelegateDestroysController) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  AddAccountLogin();

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);

  base::RunLoop run_loop;
  delegate_.set_on_auto_sharing_callback(base::BindOnce(
      [](std::unique_ptr<RemoteActorCredentialSharingController>*
             controller_ptr,
         base::OnceClosure quit_closure) {
        controller_ptr->reset();
        std::move(quit_closure).Run();
      },
      &controller, run_loop.QuitClosure()));

  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());
  run_loop.Run();

  EXPECT_FALSE(result.IsReady());
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_MultipleCredentials_FallsBackToSelectionAndReauth) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  base::HistogramTester histograms;
  AddAccountLogin("https://example.com", u"user1", u"pass1");
  AddAccountLogin("https://example.com", u"user2", u"pass2");

  ON_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(true));
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator,
              AuthenticateWithMessage(ExpectedReauthMessage(u"example.com"), _))
      .WillOnce(base::test::RunOnceCallback<1>(true));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));
  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 2u);
  EXPECT_FALSE(delegate_.auto_shared_credential().has_value());

  delegate_.SelectCredential(*credentials[0]);
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_NoCredentials_ReportsNoPasswordsFound) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  base::HistogramTester histograms;
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  EXPECT_EQ(result.Get(),
            RemoteActorCredentialSharingResult::kNoPasswordsFound);
  EXPECT_FALSE(delegate_.show_credential_selection_called());
  EXPECT_FALSE(delegate_.auto_shared_credential().has_value());
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kNoPasswordsFound,
      1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       UserHasAlreadyConsentedIgnoredWhenKillSwitchDisabled) {
  base::HistogramTester histograms;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  AddAccountLogin("https://example.com", u"user", u"pass");

  ON_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(true));
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator,
              AuthenticateWithMessage(ExpectedReauthMessage(u"example.com"), _))
      .WillOnce(base::test::RunOnceCallback<1>(true));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_TRUE(delegate_.show_credential_selection_called());
  EXPECT_FALSE(delegate_.auto_shared_credential().has_value());
  EXPECT_FALSE(result.IsReady());
  testing::Mock::VerifyAndClearExpectations(&sharing_service_);

  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  delegate_.SelectCredential(*credentials[0]);
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_PSLMatch_ShowsSelectionAndReauthenticates) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  base::HistogramTester histograms;
  AddAccountLogin("https://admin.example.com", u"psl_user", u"psl_pass");
  mock_match_helper_.ExpectCallToGetAffiliatedAndGrouped(
      PasswordFormDigest(PasswordForm::Scheme::kHtml,
                         "https://blog.example.com/",
                         GURL("https://blog.example.com/")),
      /*affiliated_realms=*/{}, /*grouped_realms=*/{});

  ON_CALL(delegate_, CheckIfReauthBeforeFillingRequired)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<0>(true));
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(
      *authenticator,
      AuthenticateWithMessage(ExpectedReauthMessage(u"blog.example.com"), _))
      .WillOnce(base::test::RunOnceCallback<1>(true));
  EXPECT_CALL(delegate_, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));
  EXPECT_CALL(sharing_service_, SharePassword).Times(0);

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "blog.example.com", kTaskId,
                    result.GetCallback());

  std::vector<std::unique_ptr<PasswordForm>> credentials =
      delegate_.TakeShownCredentials();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_EQ(credentials[0]->username_value, u"psl_user");
  EXPECT_TRUE(delegate_.show_credential_selection_called());
  EXPECT_FALSE(delegate_.auto_shared_credential().has_value());
  EXPECT_FALSE(result.IsReady());
  testing::Mock::VerifyAndClearExpectations(&sharing_service_);

  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  delegate_.SelectCredential(*credentials[0]);
  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingControllerTest,
       AutoShareWithConsent_AffiliatedMatch_AutoShares) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  base::HistogramTester histograms;
  AddAccountLogin("https://affiliated.com", u"affiliated_user", u"pass");
  mock_match_helper_.ExpectCallToGetAffiliatedAndGrouped(
      PasswordFormDigest(PasswordForm::Scheme::kHtml, "https://example.com/",
                         GURL("https://example.com/")),
      /*affiliated_realms=*/{"https://affiliated.com/"}, /*grouped_realms=*/{});

  EXPECT_CALL(sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  base::test::TestFuture<RemoteActorCredentialSharingResult> result;
  auto controller = CreateController();
  controller->SetUserHasAlreadyConsented(true);
  controller->Start(gaia_id(), "example.com", kTaskId, result.GetCallback());

  EXPECT_EQ(result.Get(), RemoteActorCredentialSharingResult::kSuccess);
  EXPECT_FALSE(delegate_.show_credential_selection_called());
  ASSERT_TRUE(delegate_.auto_shared_credential().has_value());
  EXPECT_EQ(delegate_.auto_shared_credential()->username_value,
            u"affiliated_user");
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

}  // namespace

}  // namespace password_manager
