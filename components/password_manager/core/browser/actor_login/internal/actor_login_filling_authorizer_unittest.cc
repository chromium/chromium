// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/actor_login/internal/actor_login_filling_authorizer.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_consumer.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor_login {
namespace {

using ::base::test::RunOnceCallback;
using ::device_reauth::DeviceAuthAvailabilityChecker;
using ::device_reauth::MockDeviceAuthAvailabilityChecker;
using ::device_reauth::MockDeviceAuthenticator;
using ::password_manager::MockPasswordStoreInterface;
using ::password_manager::PasswordFormDigest;
using ::password_manager::PasswordStoreConsumer;
using ::password_manager::StoredCredential;
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

constexpr char kHttpsUrl[] = "https://example.com/";
constexpr char16_t kUsername[] = u"alice@example.com";
constexpr char16_t kPassword[] = u"s3cr3t";

class MockPasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  MockPasswordManagerClient()
      : profile_store_(
            base::MakeRefCounted<NiceMock<MockPasswordStoreInterface>>()) {}
  ~MockPasswordManagerClient() override = default;

  MOCK_METHOD(bool, IsFillingEnabled, (const url::Origin&), (const, override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequired,
              (DeviceAuthAvailabilityChecker*),
              (override));
  MOCK_METHOD(std::unique_ptr<DeviceAuthAvailabilityChecker>,
              GetDeviceAuthAvailabilityChecker,
              (),
              (override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthenticator>,
              GetDeviceAuthenticator,
              (),
              (override));

  affiliations::AffiliationService* GetAffiliationService() override {
    return &affiliation_service_;
  }

  affiliations::FakeAffiliationService& affiliation_service() {
    return affiliation_service_;
  }

  password_manager::PasswordStoreInterface* GetProfilePasswordStore()
      const override {
    return profile_store_.get();
  }

  MockPasswordStoreInterface& mock_profile_store() { return *profile_store_; }

 private:
  scoped_refptr<NiceMock<MockPasswordStoreInterface>> profile_store_;
  affiliations::FakeAffiliationService affiliation_service_;
};

Credential MakePasswordCredential(const std::string& request_url,
                                  const std::string& signon_realm = kHttpsUrl,
                                  bool has_persistent_permission = false) {
  Credential cred;
  cred.username = kUsername;
  cred.request_origin = url::Origin::Create(GURL(request_url));
  cred.signon_realm = signon_realm;
  cred.type = CredentialType::kPassword;
  cred.has_persistent_permission = has_persistent_permission;
  return cred;
}

StoredCredential MakeStoredCredential(
    const std::string& url,
    affiliations::MatchType match_type = affiliations::MatchType::kExact) {
  StoredCredential cred;
  cred.url = GURL(url);
  cred.signon_realm = url;
  cred.username_value = kUsername;
  cred.password_value =
      password_manager::PasswordString(std::u16string(kPassword));
  cred.match_type = match_type;
  cred.in_store = password_manager::PasswordForm::Store::kProfileStore;
  return cred;
}

class MockPasswordManagerDriver
    : public password_manager::StubPasswordManagerDriver {
 public:
  MOCK_METHOD(bool, IsInPrimaryMainFrame, (), (const, override));
  MOCK_METHOD(bool, IsDirectChildOfPrimaryMainFrame, (), (const, override));
  MOCK_METHOD(bool, IsNestedWithinFencedFrame, (), (const, override));
  MOCK_METHOD(bool, HasCrossOriginAncestor, (), (const, override));
};

class ActorLoginFillingAuthorizerTest : public testing::Test {
 public:
  void SetUp() override {
    ON_CALL(client_, IsFillingEnabled).WillByDefault(Return(true));
    ON_CALL(client_, IsReauthBeforeFillingRequired)
        .WillByDefault(Return(false));
    ON_CALL(*target_frame_, IsDirectChildOfPrimaryMainFrame)
        .WillByDefault(Return(true));
    ON_CALL(client_, GetDeviceAuthAvailabilityChecker).WillByDefault([]() {
      return std::make_unique<NiceMock<MockDeviceAuthAvailabilityChecker>>();
    });
  }

 protected:
  void AddStoredCredential(StoredCredential credential) {
    stored_credentials_.push_back(std::move(credential));
    ON_CALL(client_.mock_profile_store(), GetLogins)
        .WillByDefault([this](const PasswordFormDigest&,
                              base::WeakPtr<PasswordStoreConsumer> consumer) {
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE,
              base::BindOnce(
                  &PasswordStoreConsumer::OnGetPasswordStoreResultsOrErrorFrom,
                  consumer, base::Unretained(&client_.mock_profile_store()),
                  base::ToVector(stored_credentials_,
                                 &password_manager::CloneStoredCredential)));
        });
  }

  void AddAffiliation(const std::string& url_1, const std::string& url_2) {
    client_.affiliation_service().AddAffiliationGroup(
        {affiliations::Facet(
             affiliations::FacetURI::FromPotentiallyInvalidSpec(url_1)),
         affiliations::Facet(
             affiliations::FacetURI::FromPotentiallyInvalidSpec(url_2))});
  }

  // Authorizes filling a credential requested for `credential_url`.
  PasswordOrError Authorize(const std::string& main_frame_url,
                            const std::string& target_frame_url,
                            const std::string& credential_url) {
    return Authorize(main_frame_url, target_frame_url,
                     MakePasswordCredential(credential_url));
  }

  PasswordOrError Authorize(const std::string& main_frame_url,
                            const std::string& target_frame_url,
                            const Credential& credential,
                            bool is_task_in_focus = true) {
    target_frame_->set_last_committed_url(GURL(target_frame_url));
    base::test::TestFuture<PasswordOrError> future;
    ActorLoginFillingAuthorizer authorizer(
        /*main_frame_origin=*/url::Origin::Create(GURL(main_frame_url)),
        target_frame_->AsWeakPtr(), credential, &client_,
        /*is_task_in_focus=*/
        base::BindLambdaForTesting([&]() { return is_task_in_focus; }),
        future.GetCallback());
    authorizer.Authorize();
    return future.Take();
  }

  base::test::TaskEnvironment task_environment_;
  NiceMock<MockPasswordManagerClient> client_;
  std::unique_ptr<NiceMock<MockPasswordManagerDriver>> target_frame_ =
      std::make_unique<NiceMock<MockPasswordManagerDriver>>();
  std::vector<StoredCredential> stored_credentials_;
};

TEST_F(ActorLoginFillingAuthorizerTest, ReturnsPassword) {
  AddStoredCredential(MakeStoredCredential(kHttpsUrl));

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/kHttpsUrl),
            kPassword);
}

TEST_F(ActorLoginFillingAuthorizerTest, DifferentUsernameRejected) {
  StoredCredential other_credential = MakeStoredCredential(kHttpsUrl);
  other_credential.username_value = u"bob@example.com";
  AddStoredCredential(std::move(other_credential));

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/kHttpsUrl),
            base::unexpected(AuthorizeFillingError::kInvalidCredential));
}

TEST_F(ActorLoginFillingAuthorizerTest, FillingNotAllowed) {
  ON_CALL(client_, IsFillingEnabled).WillByDefault(Return(false));

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/kHttpsUrl),
            base::unexpected(AuthorizeFillingError::kFillingNotAllowed));
}

TEST_F(ActorLoginFillingAuthorizerTest, HttpOriginRejected) {
  constexpr char kHttpUrl[] = "http://example.com/";

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpUrl,
                      /*target_frame_url=*/kHttpUrl,
                      /*credential_url=*/kHttpUrl),
            base::unexpected(AuthorizeFillingError::kFillingNotAllowed));
}

TEST_F(ActorLoginFillingAuthorizerTest, OpaqueOriginRejected) {
  constexpr char kDataUrl[] = "data:text/html,";

  EXPECT_EQ(Authorize(/*main_frame_url=*/kDataUrl,
                      /*target_frame_url=*/kDataUrl,
                      /*credential_url=*/kDataUrl),
            base::unexpected(AuthorizeFillingError::kFillingNotAllowed));
}

TEST_F(ActorLoginFillingAuthorizerTest, MismatchedOriginRejected) {
  AddStoredCredential(MakeStoredCredential(kHttpsUrl));

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/"https://other.com/"),
            base::unexpected(AuthorizeFillingError::kInvalidCredential));
}

TEST_F(ActorLoginFillingAuthorizerTest, AffiliatedMainFrameAccepted) {
  AddAffiliation("https://requested.com", "https://example.com");
  AddStoredCredential(MakeStoredCredential(kHttpsUrl));

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/"https://requested.com/"),
            kPassword);
}

// The frame that receives the password matches the credential, but the page
// that embeds it isn't the one the credential was requested for.
TEST_F(ActorLoginFillingAuthorizerTest, UnaffiliatedSameSiteMainFrameRejected) {
  AddStoredCredential(MakeStoredCredential(kHttpsUrl));

  EXPECT_EQ(Authorize(/*main_frame_url=*/"https://blog.example.com/",
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/kHttpsUrl),
            base::unexpected(AuthorizeFillingError::kInvalidCredential));
}

// Only the main frame has to match the origin the credential was requested for.
TEST_F(ActorLoginFillingAuthorizerTest, SameSiteFrameWithPslMatchAccepted) {
  AddStoredCredential(
      MakeStoredCredential(kHttpsUrl, affiliations::MatchType::kPSL));

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/"https://login.example.com/",
                      /*credential_url=*/kHttpsUrl),
            kPassword);
}

TEST_F(ActorLoginFillingAuthorizerTest,
       PslMatchAcceptedIfUsernameIsAlsoSavedForTargetFrame) {
  constexpr char kLoginUrl[] = "https://login.example.com/";
  StoredCredential exact_match = MakeStoredCredential(kLoginUrl);
  exact_match.password_value =
      password_manager::PasswordString(std::u16string(u"other_password"));
  AddStoredCredential(std::move(exact_match));
  AddStoredCredential(
      MakeStoredCredential(kHttpsUrl, affiliations::MatchType::kPSL));

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kLoginUrl,
                      /*credential_url=*/kHttpsUrl),
            kPassword);
}

TEST_F(ActorLoginFillingAuthorizerTest,
       SameSiteFrameWithExactMatchAndPersistentPermissionAccepted) {
  constexpr char kLoginUrl[] = "https://login.example.com/";
  AddStoredCredential(MakeStoredCredential(kLoginUrl));

  EXPECT_EQ(
      Authorize(/*main_frame_url=*/kHttpsUrl, /*target_frame_url=*/kLoginUrl,
                MakePasswordCredential(/*request_url=*/kHttpsUrl,
                                       /*signon_realm=*/kLoginUrl,
                                       /*has_persistent_permission=*/true)),
      kPassword);
}

TEST_F(ActorLoginFillingAuthorizerTest, FetchesCredentialsOfTargetFrame) {
  constexpr char kLoginUrl[] = "https://login.example.com/";
  AddStoredCredential(
      MakeStoredCredential(kHttpsUrl, affiliations::MatchType::kPSL));

  EXPECT_CALL(
      client_.mock_profile_store(),
      GetLogins(testing::Field(&PasswordFormDigest::signon_realm, kLoginUrl),
                _));
  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kLoginUrl,
                      /*credential_url=*/kHttpsUrl),
            kPassword);
}

// The credential was requested for the main frame, but the frame that receives
// the password is on another site.
TEST_F(ActorLoginFillingAuthorizerTest, CrossSiteFrameRejected) {
  AddStoredCredential(MakeStoredCredential(kHttpsUrl));

  EXPECT_EQ(Authorize(/*main_frame_url=*/"https://other.com/",
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/"https://other.com/"),
            base::unexpected(AuthorizeFillingError::kFillingNotAllowed));
}

TEST_F(ActorLoginFillingAuthorizerTest, FencedFrameRejected) {
  AddStoredCredential(MakeStoredCredential(kHttpsUrl));
  ON_CALL(*target_frame_, IsNestedWithinFencedFrame)
      .WillByDefault(Return(true));

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/kHttpsUrl),
            base::unexpected(AuthorizeFillingError::kFillingNotAllowed));
}

TEST_F(ActorLoginFillingAuthorizerTest, FrameWithCrossOriginAncestorRejected) {
  AddStoredCredential(
      MakeStoredCredential(kHttpsUrl, affiliations::MatchType::kPSL));
  ON_CALL(*target_frame_, IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(false));
  ON_CALL(*target_frame_, HasCrossOriginAncestor).WillByDefault(Return(true));

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/"https://login.example.com/",
                      /*credential_url=*/kHttpsUrl),
            base::unexpected(AuthorizeFillingError::kFillingNotAllowed));
}

TEST_F(ActorLoginFillingAuthorizerTest, GroupedMatchFilteredOut) {
  AddStoredCredential(
      MakeStoredCredential(kHttpsUrl, affiliations::MatchType::kGrouped));

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/kHttpsUrl),
            base::unexpected(AuthorizeFillingError::kInvalidCredential));
}

TEST_F(ActorLoginFillingAuthorizerTest,
       PslMatchFilteredOutWhenPersistentPermissionSet) {
  constexpr char kPslUrl[] = "https://sub.example.com/";
  AddStoredCredential(
      MakeStoredCredential(kPslUrl, affiliations::MatchType::kPSL));

  EXPECT_EQ(
      Authorize(/*main_frame_url=*/kHttpsUrl, /*target_frame_url=*/kHttpsUrl,
                MakePasswordCredential(/*request_url=*/kHttpsUrl,
                                       /*signon_realm=*/kPslUrl,
                                       /*has_persistent_permission=*/true)),
      base::unexpected(AuthorizeFillingError::kInvalidCredential));
}

TEST_F(ActorLoginFillingAuthorizerTest,
       DeviceReauthRequiredWhenTaskNotInFocus) {
  AddStoredCredential(MakeStoredCredential(kHttpsUrl));
  ON_CALL(client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));

  EXPECT_EQ(
      Authorize(/*main_frame_url=*/kHttpsUrl, /*target_frame_url=*/kHttpsUrl,
                MakePasswordCredential(kHttpsUrl), /*is_task_in_focus=*/false),
      base::unexpected(AuthorizeFillingError::kDeviceReauthRequired));
}

TEST_F(ActorLoginFillingAuthorizerTest, DeviceReauthSucceeded) {
  AddStoredCredential(MakeStoredCredential(kHttpsUrl));
  ON_CALL(client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  EXPECT_CALL(client_, GetDeviceAuthenticator).WillOnce([]() {
    auto authenticator = std::make_unique<NiceMock<MockDeviceAuthenticator>>();
    EXPECT_CALL(*authenticator, AuthenticateWithMessage)
        .WillOnce(RunOnceCallback<1>(true));
    return authenticator;
  });

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/kHttpsUrl),
            kPassword);
}

TEST_F(ActorLoginFillingAuthorizerTest, DeviceReauthFailed) {
  AddStoredCredential(MakeStoredCredential(kHttpsUrl));
  ON_CALL(client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client_, GetDeviceAuthenticator).WillByDefault([]() {
    auto authenticator = std::make_unique<NiceMock<MockDeviceAuthenticator>>();
    ON_CALL(*authenticator, AuthenticateWithMessage)
        .WillByDefault(RunOnceCallback<1>(false));
    return authenticator;
  });

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/kHttpsUrl),
            base::unexpected(AuthorizeFillingError::kDeviceReauthFailed));
}

TEST_F(ActorLoginFillingAuthorizerTest, FrameRemovedDuringReauth) {
  AddStoredCredential(MakeStoredCredential(kHttpsUrl));
  ON_CALL(client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client_, GetDeviceAuthenticator).WillByDefault([this]() {
    auto authenticator = std::make_unique<NiceMock<MockDeviceAuthenticator>>();
    ON_CALL(*authenticator, AuthenticateWithMessage)
        .WillByDefault(
            [this](const std::u16string&,
                   device_reauth::DeviceAuthenticator::AuthenticateCallback
                       callback) {
              target_frame_.reset();
              std::move(callback).Run(true);
            });
    return authenticator;
  });

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/kHttpsUrl),
            base::unexpected(AuthorizeFillingError::kPageChanged));
}

TEST_F(ActorLoginFillingAuthorizerTest, FrameNavigatedDuringReauth) {
  AddStoredCredential(MakeStoredCredential(kHttpsUrl));
  ON_CALL(client_, IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client_, GetDeviceAuthenticator).WillByDefault([this]() {
    auto authenticator = std::make_unique<NiceMock<MockDeviceAuthenticator>>();
    ON_CALL(*authenticator, AuthenticateWithMessage)
        .WillByDefault(
            [this](const std::u16string&,
                   device_reauth::DeviceAuthenticator::AuthenticateCallback
                       callback) {
              target_frame_->set_last_committed_url(
                  GURL("https://blog.example.com/"));
              std::move(callback).Run(true);
            });
    return authenticator;
  });

  EXPECT_EQ(Authorize(/*main_frame_url=*/kHttpsUrl,
                      /*target_frame_url=*/kHttpsUrl,
                      /*credential_url=*/kHttpsUrl),
            base::unexpected(AuthorizeFillingError::kPageChanged));
}

}  // namespace
}  // namespace actor_login
