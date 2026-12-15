// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/actor_login/internal/actor_login_password_credentials_fetcher.h"

#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/optimization_guide/proto/features/actor_login.pb.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/actor_login/internal/actor_login_credentials_fetcher.h"
#include "components/password_manager/core/browser/actor_login/test/actor_login_test_util.h"
#include "components/password_manager/core/browser/actor_login/test/mock_actor_login_quality_logger.h"
#include "components/password_manager/core/browser/fake_form_fetcher.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/form_fetcher.h"
#include "components/password_manager/core/browser/form_fetcher_impl.h"
#include "components/password_manager/core/browser/mock_password_form_cache.h"
#include "components/password_manager/core/browser/mock_password_manager.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_save_manager_impl.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/webauthn/android/cred_man_support.h"
#include "components/webauthn/android/webauthn_cred_man_delegate.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace actor_login {

using ::base::test::RunUntil;
using ::password_manager::PasswordForm;
using ::password_manager::PasswordFormManager;
using ::testing::_;
using ::testing::Eq;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::UnorderedElementsAre;
using ::testing::WithArg;

using GetCredentialsDetails =
    optimization_guide::proto::ActorLoginQuality_GetCredentialsDetails;
using ParsedFormDetails =
    optimization_guide::proto::ActorLoginQuality_ParsedFormDetails;

namespace {

template <bool success>
void PostResponse(base::OnceCallback<void(bool)> callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), success));
}

// Expect two protos to be equal if they are serialized into the same strings.
MATCHER_P(ProtoEquals, expected_message, "") {
  std::string expected_serialized, actual_serialized;
  expected_message.SerializeToString(&expected_serialized);
  arg.SerializeToString(&actual_serialized);
  return expected_serialized == actual_serialized;
}

class FakePasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  MOCK_METHOD(password_manager::PasswordManagerInterface*,
              GetPasswordManager,
              (),
              (override, const));
  MOCK_METHOD(bool,
              IsFillingEnabled,
              (const url::Origin& origin, base::optional_ref<const GURL>),
              (override, const));
  FakePasswordManagerClient() {
    profile_store_ = base::MakeRefCounted<password_manager::TestPasswordStore>(
        password_manager::IsAccountStore(false));
    account_store_ = base::MakeRefCounted<password_manager::TestPasswordStore>(
        password_manager::IsAccountStore(true));
  }
  ~FakePasswordManagerClient() override = default;

  scoped_refptr<password_manager::TestPasswordStore> profile_store() {
    return profile_store_;
  }
  scoped_refptr<password_manager::TestPasswordStore> account_store() {
    return account_store_;
  }
  void set_use_null_profile_store(bool use_null_profile_store) {
    use_null_profile_store_ = use_null_profile_store;
  }

 private:
  // PasswordManagerClient:
  password_manager::PasswordStoreInterface* GetProfilePasswordStore()
      const override {
    return use_null_profile_store_ ? nullptr : profile_store_.get();
  }
  password_manager::PasswordStoreInterface* GetAccountPasswordStore()
      const override {
    return account_store_.get();
  }
  scoped_refptr<password_manager::TestPasswordStore> profile_store_;
  scoped_refptr<password_manager::TestPasswordStore> account_store_;
  bool use_null_profile_store_ = false;
};

class MockPasswordManagerDriver
    : public password_manager::StubPasswordManagerDriver {
 public:
  MOCK_METHOD(const url::Origin&,
              GetLastCommittedOrigin,
              (),
              (const, override));
  MOCK_METHOD(bool, IsInPrimaryMainFrame, (), (const, override));
  MOCK_METHOD(bool, IsDirectChildOfPrimaryMainFrame, (), (const, override));
  MOCK_METHOD(bool, IsNestedWithinFencedFrame, (), (const, override));
  MOCK_METHOD(bool, HasCrossOriginAncestor, (), (const, override));
  MOCK_METHOD(password_manager::PasswordManagerInterface*,
              GetPasswordManager,
              (),
              (override));
  MOCK_METHOD(void,
              CheckViewAreaVisible,
              (autofill::FieldRendererId, base::OnceCallback<void(bool)>),
              (override));
};

class ObservingFormFetcherImpl : public password_manager::FormFetcherImpl {
 public:
  using password_manager::FormFetcherImpl::FormFetcherImpl;

  // FormFetcher:
  void AddConsumer(FormFetcher::Consumer* consumer) override {
    FormFetcherImpl::AddConsumer(consumer);
    if (on_add_consumer_) {
      on_add_consumer_.Run();
    }
  }

  void set_on_add_consumer(base::RepeatingClosure callback) {
    on_add_consumer_ = std::move(callback);
  }

 private:
  base::RepeatingClosure on_add_consumer_;
};

}  // namespace

class ActorLoginPasswordCredentialsFetcherTest : public ::testing::Test {
 public:
  ActorLoginPasswordCredentialsFetcherTest() = default;

  void SetUp() override {
    client_.profile_store()->Init();
    client_.account_store()->Init();
    ON_CALL(password_manager_, GetPasswordFormCache())
        .WillByDefault(Return(&form_cache_));
    ON_CALL(password_manager_, GetClient()).WillByDefault(Return(&client_));
    ON_CALL(client_, GetPasswordManager)
        .WillByDefault(Return(&password_manager_));
    ON_CALL(client_, IsFillingEnabled).WillByDefault(Return(true));
    ON_CALL(driver_, CheckViewAreaVisible)
        .WillByDefault(WithArg<1>(&PostResponse<true>));
#if BUILDFLAG(IS_ANDROID)
    webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
        webauthn::CredManSupport::DISABLED);
#endif  // BUILDFLAG(IS_ANDROID)
  }

  void TearDown() override {
    client_.profile_store()->ShutdownOnUIThread();
    client_.account_store()->ShutdownOnUIThread();
  }

 protected:
  FakePasswordManagerClient* client() { return &client_; }
  password_manager::FakeFormFetcher* form_fetcher() { return &form_fetcher_; }
  password_manager::MockPasswordManager* password_manager() {
    return &password_manager_;
  }
  NiceMock<MockPasswordManagerDriver>& driver() { return driver_; }
  NiceMock<password_manager::MockPasswordFormCache>& form_cache() {
    return form_cache_;
  }
  scoped_refptr<MockActorLoginQualityLogger> mqls_logger() {
    return mock_mqls_logger_;
  }

  std::unique_ptr<PasswordFormManager> CreateFormManager() {
    return CreateFormManager(kOrigin,
                             /*is_in_main_frame=*/true,
                             actor_login::CreateSigninFormData(kUrl), client(),
                             driver(), form_fetcher());
  }

  std::unique_ptr<PasswordFormManager> CreateFormManager(
      const url::Origin& origin,
      bool is_in_main_frame,
      const autofill::FormData& form_data,
      password_manager::PasswordManagerClient* client,
      MockPasswordManagerDriver& driver,
      password_manager::FakeFormFetcher* form_fetcher) {
    ON_CALL(driver, GetLastCommittedOrigin).WillByDefault(ReturnRef(origin));
    ON_CALL(driver, IsInPrimaryMainFrame)
        .WillByDefault(Return(is_in_main_frame));
    ON_CALL(driver, GetPasswordManager)
        .WillByDefault(Return(password_manager()));

    auto form_manager = std::make_unique<PasswordFormManager>(
        client, driver.AsWeakPtr(), form_data, form_fetcher,
        std::make_unique<password_manager::PasswordSaveManagerImpl>(client),
        /*metrics_recorder=*/nullptr);
    form_manager->DisableFillingServerPredictionsForTesting();
    form_fetcher->NotifyFetchCompleted();
    return form_manager;
  }

  password_manager::StoredCredential CreatePasswordForm(
      const std::string& url,
      const std::u16string& username,
      const std::u16string& password,
      affiliations::MatchType match_type = affiliations::MatchType::kExact) {
    password_manager::StoredCredential cred;
    cred.url = GURL(url);
    cred.signon_realm = cred.url.spec();
    cred.username_value = username;
    cred.password_value =
        password_manager::PasswordString(std::u16string(password));
    cred.match_type = match_type;
    return cred;
  }

  void AddFormManager(std::unique_ptr<PasswordFormManager> manager) {
    form_managers_.push_back(std::move(manager));

    ON_CALL(form_cache_, GetFormManagers)
        .WillByDefault(Return(base::span(form_managers_)));
  }

  void ClearFormManagers() {
    form_managers_.clear();
    ON_CALL(form_cache_, GetFormManagers)
        .WillByDefault(Return(base::span(form_managers_)));
  }

  // Returns a cleanup runner that clears `form_managers_` on scope exit.
  // `Unretained(this)` is safe because the runner lives on the test body stack
  // and is destroyed before the test fixture. Callers using a local
  // `FormFetcher` must declare this runner after that fetcher so
  // `PasswordFormManager` instances are destroyed before the `FormFetcher` they
  // observe.
  [[nodiscard]] base::ScopedClosureRunner ClearFormManagersOnScopeExit() {
    return base::ScopedClosureRunner(base::BindOnce(
        &ActorLoginPasswordCredentialsFetcherTest::ClearFormManagers,
        base::Unretained(this)));
  }

  struct WaitingNonOwnedFormFetcherSetup {
    PasswordForm parsed_form;
    // Declared before `clear_form_managers` so `PasswordFormManager` instances
    // are destroyed before `non_owned_form_fetcher` on scope exit.
    std::unique_ptr<password_manager::FakeFormFetcher> non_owned_form_fetcher;
    base::ScopedClosureRunner clear_form_managers;
    base::test::TestFuture<std::vector<Credential>,
                           ActorLoginCredentialsFetcher::Status>
        future;
    std::unique_ptr<ActorLoginPasswordCredentialsFetcher> fetcher;
  };

  void SetUpWaitingNonOwnedFormFetcher(WaitingNonOwnedFormFetcherSetup& setup) {
    autofill::FormData form_data = actor_login::CreateSigninFormData(kUrl);
    setup.parsed_form.form_data = form_data;
    setup.parsed_form.username_element_renderer_id =
        form_data.fields()[0].renderer_id();
    setup.parsed_form.password_element_renderer_id =
        form_data.fields()[1].renderer_id();

    setup.non_owned_form_fetcher =
        std::make_unique<password_manager::FakeFormFetcher>();
    setup.clear_form_managers = ClearFormManagersOnScopeExit();
    AddFormManager(CreateFormManager(kOrigin, /*is_in_main_frame=*/true,
                                     form_data, client(), driver(),
                                     setup.non_owned_form_fetcher.get()));
    setup.non_owned_form_fetcher->Fetch();
    ASSERT_EQ(setup.non_owned_form_fetcher->GetState(),
              password_manager::FormFetcher::State::WAITING);

    setup.fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
        kOrigin, client(), password_manager(), mqls_logger());
    setup.fetcher->Fetch(setup.future.GetCallback());

    ASSERT_TRUE(RunUntil([&]() {
      return setup.non_owned_form_fetcher->HasConsumer(setup.fetcher.get());
    }));
  }

  struct PendingAsyncNotificationSetup {
    // Declared before `clear_form_managers` so `PasswordFormManager` instances
    // are destroyed before `real_form_fetcher` on scope exit.
    std::unique_ptr<ObservingFormFetcherImpl> real_form_fetcher;
    base::ScopedClosureRunner clear_form_managers;
    base::test::TestFuture<std::vector<Credential>,
                           ActorLoginCredentialsFetcher::Status>
        future;
    std::unique_ptr<ActorLoginPasswordCredentialsFetcher> fetcher;
  };

  void SetUpPendingAsyncFormFetcherNotification(
      PendingAsyncNotificationSetup& setup) {
    password_manager::PasswordFormDigest form_digest(
        password_manager::PasswordForm::Scheme::kHtml, kUrl.spec(), kUrl);
    setup.real_form_fetcher = std::make_unique<ObservingFormFetcherImpl>(
        std::move(form_digest), client(),
        /*should_migrate_http_passwords=*/false);
    setup.clear_form_managers = ClearFormManagersOnScopeExit();
    setup.real_form_fetcher->Fetch();
    ASSERT_TRUE(RunUntil([&]() {
      return setup.real_form_fetcher->GetState() ==
             password_manager::FormFetcher::State::NOT_WAITING;
    }));

    ON_CALL(driver(), GetLastCommittedOrigin).WillByDefault(ReturnRef(kOrigin));
    ON_CALL(driver(), IsInPrimaryMainFrame).WillByDefault(Return(true));
    ON_CALL(driver(), GetPasswordManager)
        .WillByDefault(Return(password_manager()));
    auto form_manager = std::make_unique<PasswordFormManager>(
        client(), driver().AsWeakPtr(), actor_login::CreateSigninFormData(kUrl),
        setup.real_form_fetcher.get(),
        std::make_unique<password_manager::PasswordSaveManagerImpl>(client()),
        /*metrics_recorder=*/nullptr);
    form_manager->DisableFillingServerPredictionsForTesting();
    PasswordFormManager* form_manager_ptr = form_manager.get();
    AddFormManager(std::move(form_manager));
    ASSERT_TRUE(RunUntil([&]() {
      return form_manager_ptr->GetParsedObservedForm() != nullptr;
    }));

    base::RunLoop consumer_added_loop;
    setup.real_form_fetcher->set_on_add_consumer(
        consumer_added_loop.QuitClosure());

    setup.fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
        kOrigin, client(), password_manager(), mqls_logger());
    setup.fetcher->Fetch(setup.future.GetCallback());

    consumer_added_loop.Run();
    ASSERT_FALSE(setup.future.IsReady());
  }

  void RunUntilIdle() { task_environment_.RunUntilIdle(); }

  void AdvanceClock(base::TimeDelta time) {
    task_environment_.AdvanceClock(time);
  }

  const GURL kUrl = GURL("https://foo.com");
  const url::Origin kOrigin = url::Origin::Create(kUrl);

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  autofill::test::AutofillUnitTestEnvironment autofill_test_environment_{
      {.disable_server_communication = true}};
  FakePasswordManagerClient client_;
  NiceMock<password_manager::MockPasswordManager> password_manager_;
  password_manager::FakeFormFetcher form_fetcher_;
  NiceMock<MockPasswordManagerDriver> driver_;
  std::vector<std::unique_ptr<PasswordFormManager>> form_managers_;
  NiceMock<password_manager::MockPasswordFormCache> form_cache_;
  scoped_refptr<MockActorLoginQualityLogger> mock_mqls_logger_ =
      base::MakeRefCounted<MockActorLoginQualityLogger>();
};

TEST_F(ActorLoginPasswordCredentialsFetcherTest, Success) {
  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      url::Origin::Create(GURL("https://example.com")), client(),
      password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  EXPECT_TRUE(credentials.empty());
  EXPECT_EQ(status, ActorLoginCredentialsFetcher::Status::kSuccess);

  // Check the reported logs.
  GetCredentialsDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_GetCredentialsOutcome_NO_CREDENTIALS);
  expected_details.set_getting_credentials_time_ms(0);
  EXPECT_CALL(*mqls_logger(),
              SetGetCredentialsDetails(ProtoEquals(expected_details)));
  // Destroy the fetcher, because it sends logs in the destructor.
  fetcher.reset();
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest, FiltersByDomain) {
  client()->profile_store()->AddLogin(
      CreatePasswordForm("https://foo.com", u"foo_username", u"foo_password"));
  client()->account_store()->AddLogin(
      CreatePasswordForm("https://bar.com", u"bar_username", u"bar_password"));

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      url::Origin::Create(GURL("https://foo.com")), client(),
      password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  const int kRequestDurationMs = 3;
  AdvanceClock(base::Milliseconds(kRequestDurationMs));

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_EQ(credentials[0].username, u"foo_username");
  EXPECT_EQ(credentials[0].type, kPassword);
  EXPECT_EQ(credentials[0].source_site_or_app, u"https://foo.com/");
  EXPECT_EQ(credentials[0].request_origin,
            url::Origin::Create(GURL("https://foo.com")));
  EXPECT_EQ(credentials[0].display_origin, u"foo.com");
  EXPECT_FALSE(credentials[0].immediatelyAvailableToLogin);
  EXPECT_FALSE(credentials[0].has_persistent_permission);

  // Check the reported logs.
  GetCredentialsDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_GetCredentialsOutcome_NO_SIGN_IN_FORM);
  expected_details.set_permission_details(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_PermissionDetails_NO_PERMANENT_PERMISSION);
  expected_details.set_getting_credentials_time_ms(kRequestDurationMs);
  EXPECT_CALL(*mqls_logger(),
              SetGetCredentialsDetails(ProtoEquals(expected_details)));
  // Destroy the fetcher, because it sends logs in the destructor.
  fetcher.reset();
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest, FromAllStores) {
  client()->profile_store()->AddLogin(
      CreatePasswordForm("https://foo.com", u"foo_username", u"foo_password"));
  client()->account_store()->AddLogin(
      CreatePasswordForm("https://foo.com", u"bar_username", u"bar_password"));

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      url::Origin::Create(GURL("https://foo.com")), client(),
      password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 2u);

  std::vector<std::u16string> usernames;
  for (const auto& credential : credentials) {
    usernames.push_back(credential.username);
  }
  EXPECT_THAT(usernames,
              UnorderedElementsAre(u"foo_username", u"bar_username"));
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest,
       UsernameAndPasswordFieldsVisible) {
  PasswordForm saved_form = password_manager::ToPasswordForm(
      CreatePasswordForm(kUrl.spec(), u"foo_username", u"foo_password"));

  // Populate form_data and renderer IDs to be able to compare it with the
  // mqls logger.
  saved_form.form_data = actor_login::CreateSigninFormData(kUrl);
  saved_form.username_element_renderer_id =
      saved_form.form_data.fields()[0].renderer_id();
  saved_form.password_element_renderer_id =
      saved_form.form_data.fields()[1].renderer_id();

  // To make GetSigninFormManager return a non-nullptr value, we need to
  // populate the PasswordFormCache with a PasswordFormManager that represents
  // a sign-in form.
  AddFormManager(CreateFormManager(kOrigin, /*is_in_main_frame=*/true,
                                   saved_form.form_data, client(), driver(),
                                   form_fetcher()));
  form_fetcher()->SetBestMatches({saved_form});

  EXPECT_CALL(driver(), CheckViewAreaVisible)
      .Times(2)
      .WillRepeatedly(WithArg<1>(&PostResponse<true>));

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  // The fetcher only attaches itself as a consumer after all the
  // async checks for signin forms are done.
  ASSERT_TRUE(RunUntil([&]() { return form_fetcher()->HasConsumers(); }));

  // `FakeFormFetcher::AddConsumer` implementation differs from production,
  // therefore additional manual call to NotifyFetchCompleted is needed
  // after fetcher above gets registered as observer of `FakeFormFetcher`.
  // Otherwise fetcher will never know that `FakeFormFetcher` already fetched
  // credentials and this test will crash.
  form_fetcher()->NotifyFetchCompleted();

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_EQ(credentials[0].username, u"foo_username");
  EXPECT_TRUE(credentials[0].immediatelyAvailableToLogin);
  EXPECT_FALSE(credentials[0].has_persistent_permission);

  // Check the reported logs.
  GetCredentialsDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_GetCredentialsOutcome_SIGN_IN_FORM_EXISTS);
  expected_details.set_permission_details(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_PermissionDetails_NO_PERMANENT_PERMISSION);
  expected_details.set_getting_credentials_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      saved_form,
      /*is_username_visible=*/true, /*is_password_visible=*/true);

  EXPECT_CALL(*mqls_logger(),
              SetGetCredentialsDetails(ProtoEquals(expected_details)));
  // Destroy the fetcher, because it sends logs in the destructor.
  fetcher.reset();
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest, FieldsAreNotVisible) {
  PasswordForm saved_form = password_manager::ToPasswordForm(
      CreatePasswordForm(kUrl.spec(), u"foo_username", u"foo_password"));
  saved_form.actor_login_approved = true;

  saved_form.form_data = actor_login::CreateSigninFormData(kUrl);
  // Populate form_data and renderer IDs to be able to compare it with the
  // mqls logger.
  saved_form.username_element_renderer_id =
      saved_form.form_data.fields()[0].renderer_id();
  saved_form.password_element_renderer_id =
      saved_form.form_data.fields()[1].renderer_id();

  // There won't be a signin form, so the credential will be fetched from
  // the store rather than the fake form fetcher.
  client()->profile_store()->AddLogin(
      password_manager::FromPasswordForm(saved_form));

  // To make GetSigninFormManager return a non-nullptr value, we need to
  // populate the PasswordFormCache with a PasswordFormManager that
  // represents a sign-in form.
  AddFormManager(CreateFormManager(kOrigin, /*is_in_main_frame=*/true,
                                   saved_form.form_data, client(), driver(),
                                   form_fetcher()));
  form_fetcher()->SetBestMatches({saved_form});

  EXPECT_CALL(driver(), CheckViewAreaVisible)
      .WillRepeatedly(base::test::RunOnceCallbackRepeatedly<1>(false));

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  // The fetcher only attaches itself as a consumer after all the
  // async checks for signin forms are done.
  ASSERT_TRUE(RunUntil([&]() { return form_fetcher()->HasConsumers(); }));

  // `FakeFormFetcher::AddConsumer` implementation differs from production,
  // therefore additional manual call to NotifyFetchCompleted is needed
  // after fetcher above gets registered as observer of `FakeFormFetcher`.
  // Otherwise fetcher will never know that `FakeFormFetcher` already fetched
  // credentials and this test will crash.
  form_fetcher()->NotifyFetchCompleted();

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_EQ(credentials[0].username, u"foo_username");
  EXPECT_FALSE(credentials[0].immediatelyAvailableToLogin);
  EXPECT_TRUE(credentials[0].has_persistent_permission);

  // Check the reported logs.
  GetCredentialsDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_GetCredentialsOutcome_NO_SIGN_IN_FORM);
  expected_details.set_permission_details(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_PermissionDetails_HAS_PERMANENT_PERMISSION);
  expected_details.set_getting_credentials_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      saved_form, /*is_username_visible=*/false, /*is_password_visible=*/false);

  EXPECT_CALL(*mqls_logger(),
              SetGetCredentialsDetails(ProtoEquals(expected_details)));
  // Destroy the fetcher, because it sends logs in the destructor.
  fetcher.reset();
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest, IgnoresFormInFencedFrame) {
  PasswordForm saved_form = password_manager::ToPasswordForm(
      CreatePasswordForm(kUrl.spec(), u"foo_username", u"foo_password"));
  client()->profile_store()->AddLogin(
      password_manager::FromPasswordForm(saved_form));
  // To make GetSigninFormManager return a non-nullptr value, we need to
  // populate the PasswordFormCache with a PasswordFormManager that
  // represents a sign-in form.
  AddFormManager(CreateFormManager());
  form_fetcher()->SetBestMatches({saved_form});

  EXPECT_CALL(driver(), IsNestedWithinFencedFrame).WillOnce(Return(true));

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());
  // `FakeFormFetcher::AddConsumer` implementation differs from production,
  // therefore additional manual call to NotifyFetchCompleted is needed
  // after fetcher above gets registered as observer of `FakeFormFetcher`.
  // Otherwise fetcher will never know that `FakeFormFetcher` already fetched
  // credentials and this test will crash.
  form_fetcher()->NotifyFetchCompleted();

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_EQ(credentials[0].username, u"foo_username");
  EXPECT_FALSE(credentials[0].immediatelyAvailableToLogin);
  EXPECT_FALSE(credentials[0].has_persistent_permission);
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest,
       SameSiteDirectChildOfFrameFormAvailable) {
  const GURL same_site_url = GURL("https://login.foo.com");
  const url::Origin same_site_origin = url::Origin::Create(same_site_url);
  PasswordForm saved_form = password_manager::ToPasswordForm(
      CreatePasswordForm(same_site_url.spec(), u"user", u"pass"));
  client()->profile_store()->AddLogin(
      password_manager::FromPasswordForm(saved_form));
  AddFormManager(
      CreateFormManager(same_site_origin,
                        /*is_in_main_frame=*/false,
                        actor_login::CreateSigninFormData(same_site_url),
                        client(), driver(), form_fetcher()));
  form_fetcher()->SetBestMatches({saved_form});

  ON_CALL(driver(), IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(true));
  EXPECT_CALL(driver(), CheckViewAreaVisible)
      .WillRepeatedly(base::test::RunOnceCallbackRepeatedly<1>(true));

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  // The fetcher only attaches itself as a consumer after all the
  // async checks for signin forms are done.
  ASSERT_TRUE(RunUntil([&]() { return form_fetcher()->HasConsumers(); }));

  form_fetcher()->NotifyFetchCompleted();

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_TRUE(credentials[0].immediatelyAvailableToLogin);
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest, NestedFrameWithSameOrigin) {
  base::test::ScopedFeatureList feature_list;
  const GURL same_origin_url = GURL("https://foo.com/login");
  const url::Origin same_origin = url::Origin::Create(same_origin_url);
  PasswordForm saved_form = password_manager::ToPasswordForm(
      CreatePasswordForm(same_origin_url.spec(), u"user", u"pass"));
  AddFormManager(
      CreateFormManager(same_origin,
                        /*is_in_main_frame=*/false,
                        actor_login::CreateSigninFormData(same_origin_url),
                        client(), driver(), form_fetcher()));
  form_fetcher()->SetBestMatches({saved_form});

  ON_CALL(driver(), IsDirectChildOfPrimaryMainFrame)

      .WillByDefault(Return(false));

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;

  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());
  // The fetcher only attaches itself as a consumer after all the
  // async checks for signin forms are done.
  ASSERT_TRUE(RunUntil([&]() { return form_fetcher()->HasConsumers(); }));
  form_fetcher()->NotifyFetchCompleted();

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_TRUE(credentials[0].immediatelyAvailableToLogin);
}

// TODO(crbug.com/539923959): Re-enable on iOS.
#if !BUILDFLAG(IS_IOS)
TEST_F(ActorLoginPasswordCredentialsFetcherTest,
       NestedFrameWithCrossOriginAncestor) {
  const GURL same_origin_url = GURL("https://foo.com/login");
  const url::Origin same_origin = url::Origin::Create(same_origin_url);
  client()->profile_store()->AddLogin(
      CreatePasswordForm(same_origin_url.spec(), u"user", u"pass"));
  AddFormManager(
      CreateFormManager(same_origin,
                        /*is_in_main_frame=*/false,
                        actor_login::CreateSigninFormData(same_origin_url),
                        client(), driver(), form_fetcher()));

  ON_CALL(driver(), IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(false));
  ON_CALL(driver(), HasCrossOriginAncestor).WillByDefault(Return(true));

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;

  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_FALSE(credentials[0].immediatelyAvailableToLogin);
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest, IgnoresSameSiteNestedFrame) {
  const GURL same_site_url = GURL("https://login.foo.com");
  const url::Origin same_site_origin = url::Origin::Create(same_site_url);

  PasswordForm saved_form = password_manager::ToPasswordForm(
      CreatePasswordForm(same_site_url.spec(), u"user", u"pass"));

  // Populate form_data and renderer IDs so the expected proto matches the
  // actual proto (which derives data from the PasswordFormManager).
  saved_form.form_data = actor_login::CreateSigninFormData(same_site_url);
  saved_form.username_element_renderer_id =
      saved_form.form_data.fields()[0].renderer_id();
  saved_form.password_element_renderer_id =
      saved_form.form_data.fields()[1].renderer_id();

  client()->profile_store()->AddLogin(
      password_manager::FromPasswordForm(saved_form));
  AddFormManager(CreateFormManager(same_site_origin,
                                   /*is_in_main_frame=*/false,
                                   saved_form.form_data, client(), driver(),
                                   form_fetcher()));
  form_fetcher()->SetBestMatches({saved_form});

  ON_CALL(driver(), IsDirectChildOfPrimaryMainFrame)
      .WillByDefault(Return(false));
  ON_CALL(driver(), HasCrossOriginAncestor).WillByDefault(Return(true));

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  // The fetcher only attaches itself as a consumer after all the
  // async checks for signin forms are done.
  ASSERT_TRUE(RunUntil([&]() { return form_fetcher()->HasConsumers(); }));
  form_fetcher()->NotifyFetchCompleted();

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_FALSE(credentials[0].immediatelyAvailableToLogin);

  GetCredentialsDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_GetCredentialsOutcome_NO_SIGN_IN_FORM);
  expected_details.set_permission_details(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_PermissionDetails_NO_PERMANENT_PERMISSION);
  expected_details.set_getting_credentials_time_ms(0);

  optimization_guide::proto::ActorLoginQuality_ParsedFormDetails
      saved_form_details;
  *saved_form_details.mutable_form_data() = CreateExpectedFormData(saved_form);
  saved_form_details.set_is_valid_frame_and_origin(false);
  *expected_details.add_parsed_form_details() = saved_form_details;

  EXPECT_CALL(*mqls_logger(),
              SetGetCredentialsDetails(ProtoEquals(expected_details)));
  // Destroy the fetcher, because it sends logs in the destructor.
  fetcher.reset();
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(ActorLoginPasswordCredentialsFetcherTest,
       ReturnsAllMatchesWithPermission) {
  PasswordForm psl_match = password_manager::ToPasswordForm(
      CreatePasswordForm("https://sub.foo.com", u"psl_username",
                         u"psl_password", affiliations::MatchType::kPSL));
  psl_match.actor_login_approved = true;
  PasswordForm affiliated_match =
      password_manager::ToPasswordForm(CreatePasswordForm(
          "https://m.foo.com", u"affiliated_username", u"affiliated_password",
          affiliations::MatchType::kAffiliated));
  affiliated_match.actor_login_approved = true;
  PasswordForm exact_match = password_manager::ToPasswordForm(
      CreatePasswordForm(kUrl.spec(), u"exact_username", u"exact_password"));
  exact_match.actor_login_approved = true;
  AddFormManager(CreateFormManager());
  form_fetcher()->SetBestMatches({exact_match, affiliated_match, psl_match});
  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;

  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  // The fetcher only attaches itself as a consumer after all the
  // async checks for signin forms are done.
  ASSERT_TRUE(RunUntil([&]() { return form_fetcher()->HasConsumers(); }));
  form_fetcher()->NotifyFetchCompleted();

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 3u);
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest, NoApprovedCredentials) {
  PasswordForm psl_match = password_manager::ToPasswordForm(
      CreatePasswordForm("https://sub.foo.com", u"psl_username",
                         u"psl_password", affiliations::MatchType::kPSL));
  PasswordForm affiliated_match =
      password_manager::ToPasswordForm(CreatePasswordForm(
          "https://m.foo.com", u"affiliated_username", u"affiliated_password",
          affiliations::MatchType::kAffiliated));
  AddFormManager(CreateFormManager());
  form_fetcher()->SetBestMatches({affiliated_match, psl_match});

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  // The fetcher only attaches itself as a consumer after all the
  // async checks for signin forms are done.
  ASSERT_TRUE(RunUntil([&]() { return form_fetcher()->HasConsumers(); }));

  form_fetcher()->NotifyFetchCompleted();

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 2u);
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest,
       IgnoresWeakApprovedCredentials) {
  PasswordForm psl_match = password_manager::ToPasswordForm(
      CreatePasswordForm("https://sub.foo.com", u"psl_username",
                         u"psl_password", affiliations::MatchType::kPSL));
  psl_match.actor_login_approved = true;
  PasswordForm affiliated_match =
      password_manager::ToPasswordForm(CreatePasswordForm(
          "https://m.foo.com", u"affiliated_username", u"affiliated_password",
          affiliations::MatchType::kAffiliated));
  AddFormManager(CreateFormManager());
  form_fetcher()->SetBestMatches({affiliated_match, psl_match});

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  // The fetcher only attaches itself as a consumer after all the
  // async checks for signin forms are done.
  ASSERT_TRUE(RunUntil([&]() { return form_fetcher()->HasConsumers(); }));

  form_fetcher()->NotifyFetchCompleted();

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 2u);
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest, IgnoresGroupedMatches) {
  PasswordForm grouped_match =
      password_manager::ToPasswordForm(CreatePasswordForm(
          "https://sub.foo.com", u"grouped_username", u"grouped_password",
          affiliations::MatchType::kGrouped));
  grouped_match.actor_login_approved = true;
  AddFormManager(CreateFormManager());
  form_fetcher()->SetBestMatches({grouped_match});

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  // The fetcher only attaches itself as a consumer after all the
  // async checks for signin forms are done.
  ASSERT_TRUE(RunUntil([&]() { return form_fetcher()->HasConsumers(); }));

  form_fetcher()->NotifyFetchCompleted();

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_TRUE(credentials.empty());
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest,
       ReturnsCredentialsWithCorrectPermissionStatus) {
  PasswordForm psl_match = password_manager::ToPasswordForm(
      CreatePasswordForm("https://sub.foo.com", u"psl_username",
                         u"psl_password", affiliations::MatchType::kPSL));
  PasswordForm affiliated_match =
      password_manager::ToPasswordForm(CreatePasswordForm(
          "https://m.foo.com", u"affiliated_username", u"affiliated_password",
          affiliations::MatchType::kAffiliated));
  affiliated_match.actor_login_approved = true;
  PasswordForm exact_match = password_manager::ToPasswordForm(
      CreatePasswordForm(kUrl.spec(), u"exact_username", u"exact_password"));

  // Populate form_data and renderer IDs to be able to compare it with the
  // mqls logger.
  exact_match.form_data = actor_login::CreateSigninFormData(kUrl);
  exact_match.username_element_renderer_id =
      exact_match.form_data.fields()[0].renderer_id();
  exact_match.password_element_renderer_id =
      exact_match.form_data.fields()[1].renderer_id();

  AddFormManager(CreateFormManager(kOrigin, /*is_in_main_frame=*/true,
                                   exact_match.form_data, client(), driver(),
                                   form_fetcher()));
  // The order is important, as PWM would rank them in this order and we
  // still want to return the affiliated match.
  form_fetcher()->SetBestMatches({exact_match, affiliated_match, psl_match});

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  // The fetcher only attaches itself as a consumer after all the
  // async checks for signin forms are done.
  ASSERT_TRUE(RunUntil([&]() { return form_fetcher()->HasConsumers(); }));

  form_fetcher()->NotifyFetchCompleted();

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  ASSERT_EQ(credentials.size(), 3u);
  EXPECT_EQ(credentials[0].username, u"exact_username");
  EXPECT_FALSE(credentials[0].has_persistent_permission);
  EXPECT_EQ(credentials[1].username, u"affiliated_username");
  EXPECT_TRUE(credentials[1].has_persistent_permission);
  EXPECT_EQ(credentials[2].username, u"psl_username");
  EXPECT_FALSE(credentials[2].has_persistent_permission);

  // Check the reported logs.
  GetCredentialsDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_GetCredentialsOutcome_SIGN_IN_FORM_EXISTS);
  expected_details.set_permission_details(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_PermissionDetails_HAS_PERMANENT_PERMISSION);
  expected_details.set_getting_credentials_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      exact_match, /*is_username_visible=*/true, /*is_password_visible=*/true);

  EXPECT_CALL(*mqls_logger(),
              SetGetCredentialsDetails(ProtoEquals(expected_details)));
  // Destroy the fetcher, because it sends logs in the destructor.
  fetcher.reset();
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest, FillingNotAllowed) {
  EXPECT_CALL(*client(), IsFillingEnabled(kOrigin, _)).WillOnce(Return(false));
  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  GetCredentialsDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_GetCredentialsOutcome_FILLING_NOT_ALLOWED);

  expected_details.set_getting_credentials_time_ms(0);
  EXPECT_CALL(*mqls_logger(),
              SetGetCredentialsDetails(ProtoEquals(expected_details)));
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  ASSERT_TRUE(future.Wait());
  const auto& [credentials, status] = future.Get();
  EXPECT_TRUE(credentials.empty());
  EXPECT_EQ(status, ActorLoginCredentialsFetcher::Status::kFillingNotAllowed);
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest,
       DestroyedBeforeFetchCompletesUnregistersConsumer) {
  class CountingFakeFormFetcher : public password_manager::FakeFormFetcher {
   public:
    // FormFetcher:
    void RemoveConsumer(Consumer* consumer) override {
      FakeFormFetcher::RemoveConsumer(consumer);
      ++remove_consumer_count_;
    }

    int remove_consumer_count() const { return remove_consumer_count_; }

   private:
    int remove_consumer_count_ = 0;
  };

  CountingFakeFormFetcher counting_form_fetcher;
  base::ScopedClosureRunner clear_form_managers =
      ClearFormManagersOnScopeExit();
  AddFormManager(CreateFormManager(kOrigin, /*is_in_main_frame=*/true,
                                   actor_login::CreateSigninFormData(kUrl),
                                   client(), driver(), &counting_form_fetcher));
  counting_form_fetcher.Fetch();
  ASSERT_EQ(counting_form_fetcher.GetState(),
            password_manager::FormFetcher::State::WAITING);

  base::test::TestFuture<std::vector<Credential>,
                         ActorLoginCredentialsFetcher::Status>
      future;
  auto fetcher = std::make_unique<ActorLoginPasswordCredentialsFetcher>(
      kOrigin, client(), password_manager(), mqls_logger());
  fetcher->Fetch(future.GetCallback());

  ASSERT_TRUE(RunUntil(
      [&]() { return counting_form_fetcher.HasConsumer(fetcher.get()); }));

  // Destroying the fetcher before the fetch completes should unregister it as
  // a consumer of the non-owned `FormFetcher`.
  const int removes_before = counting_form_fetcher.remove_consumer_count();
  fetcher.reset();
  ASSERT_EQ(counting_form_fetcher.remove_consumer_count(), removes_before + 1);

  counting_form_fetcher.NotifyFetchCompleted();
  EXPECT_FALSE(future.IsReady());
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest,
       DestroyedBeforeAsyncFormFetcherNotification) {
  PendingAsyncNotificationSetup setup;
  ASSERT_NO_FATAL_FAILURE(SetUpPendingAsyncFormFetcherNotification(setup));

  // Destroy the fetcher before the queued async notification task runs.
  setup.fetcher.reset();
  RunUntilIdle();
  EXPECT_FALSE(setup.future.IsReady());
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest,
       DestroyedDuringFallbackFetchDoesNotRunCallback) {
  WaitingNonOwnedFormFetcherSetup setup;
  ASSERT_NO_FATAL_FAILURE(SetUpWaitingNonOwnedFormFetcher(setup));

  // Destroy the `PasswordFormManager` and the `FormFetcher` it uses, then
  // destroy `fetcher` to cancel the in-flight fallback fetch.
  setup.clear_form_managers.RunAndReset();
  setup.non_owned_form_fetcher.reset();

  setup.fetcher.reset();
  RunUntilIdle();
  EXPECT_FALSE(setup.future.IsReady());
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest,
       NonOwnedFormFetcherDestroyedMidFetchFallsBackToOwnedFetcher) {
  client()->profile_store()->AddLogin(
      CreatePasswordForm(kUrl.spec(), u"foo_username", u"foo_password"));

  WaitingNonOwnedFormFetcherSetup setup;
  ASSERT_NO_FATAL_FAILURE(SetUpWaitingNonOwnedFormFetcher(setup));

  // Destroy the `PasswordFormManager` and its `FormFetcher` mid-fetch while the
  // credentials fetcher remains alive.
  setup.clear_form_managers.RunAndReset();
  setup.non_owned_form_fetcher.reset();

  ASSERT_TRUE(setup.future.Wait());
  const auto& [credentials, status] = setup.future.Get();
  EXPECT_EQ(status, ActorLoginCredentialsFetcher::Status::kSuccess);
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_EQ(credentials[0].username, u"foo_username");
  EXPECT_FALSE(credentials[0].immediatelyAvailableToLogin);

  GetCredentialsDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_GetCredentialsOutcome_NO_SIGN_IN_FORM);
  expected_details.set_permission_details(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_PermissionDetails_NO_PERMANENT_PERMISSION);
  expected_details.set_getting_credentials_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      setup.parsed_form, /*is_username_visible=*/true,
      /*is_password_visible=*/true);

  EXPECT_CALL(*mqls_logger(),
              SetGetCredentialsDetails(ProtoEquals(expected_details)));
  // Destroy the fetcher, because it sends logs in the destructor.
  setup.fetcher.reset();
}

TEST_F(
    ActorLoginPasswordCredentialsFetcherTest,
    NonOwnedFormFetcherDestroyedMidFetchWithNullProfileStoreCompletesAsynchronously) {
  WaitingNonOwnedFormFetcherSetup setup;
  ASSERT_NO_FATAL_FAILURE(SetUpWaitingNonOwnedFormFetcher(setup));

  client()->set_use_null_profile_store(true);
  // Destroy the `PasswordFormManager` and its `FormFetcher` mid-fetch. With a
  // null profile store, `FormFetcherImpl::Fetch()` finishes synchronously, so
  // `StartOwnedFormFetch()` must call `Fetch()` before `AddConsumer()` to keep
  // completion asynchronous.
  setup.clear_form_managers.RunAndReset();
  setup.non_owned_form_fetcher.reset();
  EXPECT_FALSE(setup.future.IsReady());

  ASSERT_TRUE(setup.future.Wait());
  const auto& [credentials, status] = setup.future.Get();
  EXPECT_EQ(status, ActorLoginCredentialsFetcher::Status::kSuccess);
  EXPECT_TRUE(credentials.empty());
}

TEST_F(
    ActorLoginPasswordCredentialsFetcherTest,
    NonOwnedFormFetcherDestroyedBeforeAsyncNotificationFallsBackToOwnedFetcher) {
  client()->profile_store()->AddLogin(
      CreatePasswordForm(kUrl.spec(), u"foo_username", u"foo_password"));

  PendingAsyncNotificationSetup setup;
  ASSERT_NO_FATAL_FAILURE(SetUpPendingAsyncFormFetcherNotification(setup));

  // Destroy the `PasswordFormManager` and its `FormFetcher` before the queued
  // async notification task runs.
  setup.clear_form_managers.RunAndReset();
  setup.real_form_fetcher.reset();

  ASSERT_TRUE(setup.future.Wait());
  const auto& [credentials, status] = setup.future.Get();
  EXPECT_EQ(status, ActorLoginCredentialsFetcher::Status::kSuccess);
  ASSERT_EQ(credentials.size(), 1u);
  EXPECT_EQ(credentials[0].username, u"foo_username");
  EXPECT_FALSE(credentials[0].immediatelyAvailableToLogin);
}

TEST_F(ActorLoginPasswordCredentialsFetcherTest,
       NonOwnedFormFetcherDestroyedAfterFetchCompletesDoesNotRefetch) {
  WaitingNonOwnedFormFetcherSetup setup;
  ASSERT_NO_FATAL_FAILURE(SetUpWaitingNonOwnedFormFetcher(setup));

  setup.non_owned_form_fetcher->NotifyFetchCompleted();
  ASSERT_TRUE(setup.future.Wait());
  const auto& [credentials, status] = setup.future.Get();
  EXPECT_EQ(status, ActorLoginCredentialsFetcher::Status::kSuccess);
  EXPECT_TRUE(credentials.empty());

  // Destroying the non-owned `FormFetcher` after fetch completion must not
  // trigger a fallback fetch while `fetcher` stays alive; a spurious fallback
  // would crash when running the already-consumed callback.
  setup.clear_form_managers.RunAndReset();
  setup.non_owned_form_fetcher.reset();
  RunUntilIdle();

  GetCredentialsDetails expected_details;
  expected_details.set_outcome(
      optimization_guide::proto::
          ActorLoginQuality_GetCredentialsDetails_GetCredentialsOutcome_NO_CREDENTIALS);
  expected_details.set_getting_credentials_time_ms(0);
  *expected_details.add_parsed_form_details() = CreateExpectedLoginFormDetails(
      setup.parsed_form, /*is_username_visible=*/true,
      /*is_password_visible=*/true);

  EXPECT_CALL(*mqls_logger(),
              SetGetCredentialsDetails(ProtoEquals(expected_details)));
  // Destroy the fetcher, because it sends logs in the destructor.
  setup.fetcher.reset();
}

}  // namespace actor_login
