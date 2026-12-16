// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_reuse_manager_impl.h"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/os_crypt/async/common/encryptor.h"
#include "components/password_manager/core/browser/hash_password_manager.h"
#include "components/password_manager/core/browser/password_manager_test_utils.h"
#include "components/password_manager/core/browser/password_reuse_detector.h"
#include "components/password_manager/core/browser/password_reuse_detector_impl.h"
#include "components/password_manager/core/browser/password_reuse_manager_signin_notifier.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_credentials_filter.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "components/password_manager/core/browser/password_hash_data.h"
#endif

namespace password_manager {
namespace {

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::Return;
using ::testing::UnorderedElementsAre;
using ::testing::UnorderedElementsAreArray;

MATCHER_P(EqStoredCredentialRef, expected_cred, "") {
  return arg == expected_cred.get();
}

PasswordForm CreateForm(
    std::string_view signon_realm,
    std::u16string_view username,
    std::u16string_view password,
    PasswordForm::Store store = PasswordForm::Store::kProfileStore) {
  PasswordForm form;
  form.scheme = PasswordForm::Scheme::kHtml;
  form.signon_realm = std::string(signon_realm);
  form.url = GURL(signon_realm);
  form.username_value = std::u16string(username);
  form.password_value = PasswordString(std::u16string(password));
  form.url = GURL(signon_realm);
  form.date_last_used = base::Time::FromSecondsSinceUnixEpoch(
      1546300800);  // 00:00 Jan 1 2019 UTC
  form.date_created = base::Time::FromSecondsSinceUnixEpoch(
      1546300800);  // 00:00 Jan 1 2019 UTC
  form.in_store = store;
  return form;
}

StoredCredential CreateStoredCredential(
    std::string_view signon_realm,
    std::u16string_view username,
    std::u16string_view password,
    PasswordForm::Store store = PasswordForm::Store::kProfileStore) {
  StoredCredential cred;
  cred.signon_realm = std::string(signon_realm);
  cred.url = GURL(signon_realm);
  cred.username_value = std::u16string(username);
  cred.password_value = PasswordString(std::u16string(password));
  cred.date_last_used = base::Time::FromSecondsSinceUnixEpoch(1546300800);
  cred.date_created = base::Time::FromSecondsSinceUnixEpoch(1546300800);
  cred.in_store = store;
  return cred;
}

std::optional<PasswordHashData> GetPasswordFromPref(
    scoped_refptr<os_crypt_async::Encryptor> encryptor,
    const std::string& username,
    bool is_gaia_password,
    TestingPrefServiceSimple& prefs) {
  HashPasswordManager hash_password_manager(std::move(encryptor));
  hash_password_manager.set_prefs(&prefs);
  hash_password_manager.set_local_prefs(&prefs);

  return hash_password_manager.RetrievePasswordHash(username, is_gaia_password);
}

class MockPasswordReuseManagerSigninNotifier
    : public PasswordReuseManagerSigninNotifier {
 public:
  MOCK_METHOD(void,
              SubscribeToSigninEvents,
              (PasswordReuseManager * manager),
              (override));
  MOCK_METHOD(void, UnsubscribeFromSigninEvents, (), (override));
};

class MockSharedPreferencesDelegateAndroid : public SharedPreferencesDelegate {
 public:
  MockSharedPreferencesDelegateAndroid() = default;
  MOCK_METHOD(std::string, GetCredentials, (const std::string&), (override));
  MOCK_METHOD(void, SetCredentials, (const std::string&), (override));
};

class MockStoreResultFilter : public StubCredentialsFilter {
 public:
  MOCK_METHOD(bool,
              ShouldSaveGaiaPasswordHash,
              (const PasswordForm&),
              (const, override));
  MOCK_METHOD(bool,
              ShouldSaveEnterprisePasswordHash,
              (const PasswordForm&),
              (const, override));
};

class MockPasswordManagerClient : public StubPasswordManagerClient {
 public:
  MockPasswordManagerClient() {
    ON_CALL(*this, GetStoreResultFilter()).WillByDefault(Return(&filter_));
  }
  MOCK_METHOD(const MockStoreResultFilter*,
              GetStoreResultFilter,
              (),
              (const, override));

 private:
  testing::NiceMock<MockStoreResultFilter> filter_;
};

class MockPasswordReuseDetector : public PasswordReuseDetector {
 public:
  MOCK_METHOD(void,
              OnGetPasswordStoreResults,
              (std::vector<StoredCredential>),
              (override));
  MOCK_METHOD(void,
              OnLoginsChanged,
              (const password_manager::PasswordStoreChangeList&),
              (override));
  MOCK_METHOD(void,
              OnLoginsRetained,
              (PasswordForm::Store, const std::vector<StoredCredential>&),
              (override));
  MOCK_METHOD(void, ClearCachedAccountStorePasswords, (), (override));
  MOCK_METHOD(void,
              CheckReuse,
              (const std::u16string&,
               const std::string&,
               PasswordReuseDetectorConsumer*),
              (override));
  MOCK_METHOD(void,
              UseGaiaPasswordHash,
              (std::optional<std::vector<PasswordHashData>>),
              (override));
  MOCK_METHOD(void,
              UseNonGaiaEnterprisePasswordHash,
              (std::optional<std::vector<PasswordHashData>>),
              (override));
  MOCK_METHOD(void,
              UseEnterprisePasswordURLs,
              (std::optional<std::vector<GURL>>, std::optional<GURL>),
              (override));
  MOCK_METHOD(void, ClearGaiaPasswordHash, (const std::string&), (override));
  MOCK_METHOD(void, ClearAllGaiaPasswordHash, (), (override));
  MOCK_METHOD(void, ClearAllEnterprisePasswordHash, (), (override));
  MOCK_METHOD(void, ClearAllNonGmailPasswordHash, (), (override));
};

class PasswordReuseManagerImplTest : public testing::Test {
 public:
  PasswordReuseManagerImplTest()
      : os_crypt_async_(os_crypt_async::GetTestOSCryptAsyncForTesting(
            /*is_sync_for_unittests=*/true)),
        reuse_manager_(os_crypt_async_.get()) {}

  ~PasswordReuseManagerImplTest() override = default;

  void SetUp() override {
    prefs_.registry()->RegisterBooleanPref(prefs::kWereOldGoogleLoginsRemoved,
                                           false);
    prefs_.registry()->RegisterListPref(prefs::kPasswordHashDataList,
                                        PrefRegistry::NO_REGISTRATION_FLAGS);
    local_prefs_.registry()->RegisterListPref(
        prefs::kLocalPasswordHashDataList, PrefRegistry::NO_REGISTRATION_FLAGS);
    profile_store_ =
        base::MakeRefCounted<TestPasswordStore>(IsAccountStore(false));
    profile_store_->Init();
    account_store_ =
        base::MakeRefCounted<TestPasswordStore>(IsAccountStore(true));
    account_store_->Init();
  }

  void Initialize(
      bool should_mock_password_reuse_detector = false,
      [[maybe_unused]] std::unique_ptr<MockSharedPreferencesDelegateAndroid>
          custom_shared_pref_delegate = nullptr) {
    std::unique_ptr<MockSharedPreferencesDelegateAndroid>
        mock_shared_pref_delegate_android;
    std::unique_ptr<MockPasswordReuseDetector> mock_password_reuse_detector;
#if BUILDFLAG(IS_ANDROID)
    mock_shared_pref_delegate_android =
        custom_shared_pref_delegate
            ? std::move(custom_shared_pref_delegate)
            : std::make_unique<MockSharedPreferencesDelegateAndroid>();
    shared_pref_delegate_android_ = mock_shared_pref_delegate_android.get();
    mock_password_reuse_detector =
        std::make_unique<MockPasswordReuseDetector>();
    password_reuse_detector_ = mock_password_reuse_detector.get();
#endif
    if (should_mock_password_reuse_detector) {
      reuse_manager_.Init(&prefs(), &local_prefs(), profile_store(),
                          account_store(),
                          std::move(mock_password_reuse_detector),
                          identity_test_env_.identity_manager(),
                          std::move(mock_shared_pref_delegate_android));
    } else {
      reuse_manager_.Init(&prefs(), &local_prefs(), profile_store(),
                          account_store(),
                          std::make_unique<PasswordReuseDetectorImpl>(),
                          identity_test_env_.identity_manager(),
                          std::move(mock_shared_pref_delegate_android));
    }
    FastForwardUntilNoTasksRemain();
  }

  void TearDown() override {
    reuse_manager_.Shutdown();
    profile_store_->ShutdownOnUIThread();
    account_store_->ShutdownOnUIThread();
    RunUntilIdle();
  }

  void RunUntilIdle() { task_environment_.RunUntilIdle(); }
  void FastForwardUntilNoTasksRemain() {
    task_environment_.FastForwardUntilNoTasksRemain();
  }
  TestPasswordStore* profile_store() { return profile_store_.get(); }
  TestPasswordStore* account_store() { return account_store_.get(); }
  PasswordReuseManager* reuse_manager() { return &reuse_manager_; }
  TestingPrefServiceSimple& prefs() { return prefs_; }
  TestingPrefServiceSimple& local_prefs() { return local_prefs_; }
  signin::IdentityTestEnvironment& identity_test_env() {
    return identity_test_env_;
  }
  MockSharedPreferencesDelegateAndroid* shared_pref_delegate_android() {
    return shared_pref_delegate_android_;
  }
  MockPasswordReuseDetector* password_reuse_detector() {
    return password_reuse_detector_;
  }

  scoped_refptr<os_crypt_async::Encryptor> CreateTestEncryptor() const {
    scoped_refptr<os_crypt_async::Encryptor> encryptor;
    os_crypt_async_->GetInstance(base::BindLambdaForTesting(
        [&](scoped_refptr<os_crypt_async::Encryptor> new_encryptor) {
          encryptor = std::move(new_encryptor);
        }));
    return encryptor;
  }

  std::optional<PasswordHashData> ConvertToPasswordHashData(
      const base::Value& dict) const {
    HashPasswordManager hash_password_manager(CreateTestEncryptor());
    return hash_password_manager.ConvertToPasswordHashData(dict);
  }

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;
  TestingPrefServiceSimple prefs_;
  TestingPrefServiceSimple local_prefs_;
  scoped_refptr<TestPasswordStore> profile_store_;
  scoped_refptr<TestPasswordStore> account_store_;
  signin::IdentityTestEnvironment identity_test_env_;
  raw_ptr<MockSharedPreferencesDelegateAndroid> shared_pref_delegate_android_;
  raw_ptr<MockPasswordReuseDetector> password_reuse_detector_;
  PasswordReuseManagerImpl reuse_manager_;
};

TEST_F(PasswordReuseManagerImplTest, CheckPasswordReuse) {
  Initialize();
  std::vector<StoredCredential> forms;
  forms.push_back(CreateStoredCredential("https://www.google.com", u"username1",
                                         u"password"));
  forms.push_back(CreateStoredCredential("https://facebook.com", u"username2",
                                         u"topsecret"));

  for (const auto& form : forms) {
    profile_store()->AddLogin(CloneStoredCredential(form));
  }

  struct {
    const char16_t* input;
    const char* domain;
    const size_t reused_password_len;  // Set to 0 if no reuse is expected.
  } kReuseTestData[] = {
      {u"12345password", "https://evil.com", strlen("password")},
      {u"1234567890", "https://evil.com", 0},
      {u"topsecret", "https://m.facebook.com", 0},
  };
  RunUntilIdle();

  for (const auto& test_data : kReuseTestData) {
    MockPasswordReuseDetectorConsumer mock_consumer;
    if (test_data.reused_password_len != 0) {
      EXPECT_CALL(
          mock_consumer,
          OnReuseCheckDone(
              true, test_data.reused_password_len, Matches(std::nullopt),
              ElementsAre(MatchingReusedCredential(forms[0])), 2, _, _));
    } else {
      EXPECT_CALL(mock_consumer, OnReuseCheckDone(false, _, _, _, _, _, _));
    }

    reuse_manager()->CheckReuse(test_data.input, test_data.domain,
                                &mock_consumer);
    RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(&mock_consumer);
  }
}

TEST_F(PasswordReuseManagerImplTest, BasicSynced) {
  ASSERT_FALSE(prefs().HasPrefPath(prefs::kPasswordHashDataList));
  Initialize();

  const std::u16string sync_password = u"password";
  const std::u16string input = u"123password";
  reuse_manager()->SaveGaiaPasswordHash(
      "sync_username", sync_password,
      /*is_primary_account=*/true,
      metrics_util::GaiaPasswordHashChange::SAVED_ON_CHROME_SIGNIN);
  RunUntilIdle();

  EXPECT_TRUE(prefs().HasPrefPath(prefs::kPasswordHashDataList));
  std::optional<PasswordHashData> sync_password_hash =
      GetPasswordFromPref(CreateTestEncryptor(), "sync_username",
                          /*is_gaia_password=*/true, prefs());
  EXPECT_TRUE(sync_password_hash.has_value());

  // Check that sync password reuse is found.
  MockPasswordReuseDetectorConsumer mock_consumer;
  EXPECT_CALL(mock_consumer, OnReuseCheckDone(true, sync_password.size(),
                                              Matches(sync_password_hash),
                                              IsEmpty(), 0, _, _));
  reuse_manager()->CheckReuse(input, "https://facebook.com", &mock_consumer);
  RunUntilIdle();
}

TEST_F(PasswordReuseManagerImplTest, BasicUnsynced) {
  Initialize();

  const std::u16string gaia_password = u"3password";
  const std::u16string input = u"123password";
  // Save a non-sync Gaia password.
  reuse_manager()->SaveGaiaPasswordHash(
      "other_gaia_username", gaia_password,
      /*is_primary_account=*/false,
      GaiaPasswordHashChange::NOT_SYNC_PASSWORD_CHANGE);
  std::optional<PasswordHashData> gaia_password_hash =
      GetPasswordFromPref(CreateTestEncryptor(), "other_gaia_username",
                          /*is_gaia_password=*/true, prefs());
  ASSERT_TRUE(gaia_password_hash.has_value());

  // Check that Gaia password reuse is found.
  MockPasswordReuseDetectorConsumer mock_consumer;
  EXPECT_CALL(mock_consumer, OnReuseCheckDone(true, gaia_password.size(),
                                              Matches(gaia_password_hash),
                                              IsEmpty(), 0, _, _));
  reuse_manager()->CheckReuse(input, "https://example.com", &mock_consumer);
  RunUntilIdle();
}

TEST_F(PasswordReuseManagerImplTest, ClearGaiaPasswordHash) {
  Initialize();

  const std::u16string gaia_password = u"3password";
  const std::u16string input = u"123password";
  // Save a non-sync Gaia password.
  reuse_manager()->SaveGaiaPasswordHash(
      "sync_username", gaia_password,
      /*is_primary_account=*/true,
      metrics_util::GaiaPasswordHashChange::SAVED_ON_CHROME_SIGNIN);
  std::optional<PasswordHashData> gaia_password_hash =
      GetPasswordFromPref(CreateTestEncryptor(), "sync_username",
                          /*is_gaia_password=*/true, prefs());
  ASSERT_TRUE(gaia_password_hash.has_value());

  // Check that no sync password reuse is found after clearing the password
  // hash.
  reuse_manager()->ClearGaiaPasswordHash("sync_username");
  EXPECT_EQ(0u, prefs().GetList(prefs::kPasswordHashDataList).size());
  MockPasswordReuseDetectorConsumer mock_consumer;
  EXPECT_CALL(mock_consumer, OnReuseCheckDone(false, _, _, _, _, _, _));
  reuse_manager()->CheckReuse(input, "https://facebook.com", &mock_consumer);
  RunUntilIdle();
}

TEST_F(PasswordReuseManagerImplTest, ClearAllGaiaPasswordHash) {
  ASSERT_FALSE(prefs().HasPrefPath(prefs::kPasswordHashDataList));
  Initialize();

  const std::u16string gaia_password = u"3password";
  const std::u16string input = u"123password";
  // Save a non-sync Gaia password.
  reuse_manager()->SaveGaiaPasswordHash(
      "other_gaia_username", gaia_password,
      /*is_primary_account=*/false,
      GaiaPasswordHashChange::NOT_SYNC_PASSWORD_CHANGE);
  std::optional<PasswordHashData> gaia_password_hash =
      GetPasswordFromPref(CreateTestEncryptor(), "other_gaia_username",
                          /*is_gaia_password=*/true, prefs());
  ASSERT_TRUE(gaia_password_hash.has_value());

  reuse_manager()->ClearAllGaiaPasswordHash();

  // Check that no Gaia password reuse is found after clearing all Gaia
  // password hash.
  MockPasswordReuseDetectorConsumer mock_consumer;
  EXPECT_EQ(0u, prefs().GetList(prefs::kPasswordHashDataList).size());
  EXPECT_CALL(mock_consumer, OnReuseCheckDone(false, _, _, _, _, _, _));
  reuse_manager()->CheckReuse(input, "https://example.com", &mock_consumer);
  RunUntilIdle();
}

TEST_F(PasswordReuseManagerImplTest, SaveEnterprisePasswordHash) {
  Initialize();

  const std::u16string input = u"123password";
  const std::u16string enterprise_password = u"23password";
  reuse_manager()->SaveEnterprisePasswordHash("enterprise_username",
                                              enterprise_password);
  std::optional<PasswordHashData> enterprise_password_hash =
      GetPasswordFromPref(CreateTestEncryptor(), "enterprise_username",
                          /*is_gaia_password=*/false, local_prefs());
  ASSERT_TRUE(enterprise_password_hash.has_value());

  // Check that enterprise password reuse is found.
  MockPasswordReuseDetectorConsumer mock_consumer;
  EXPECT_CALL(mock_consumer, OnReuseCheckDone(true, enterprise_password.size(),
                                              Matches(enterprise_password_hash),
                                              IsEmpty(), 0, _, _));
  reuse_manager()->CheckReuse(input, "https://example.com", &mock_consumer);
  RunUntilIdle();
}

TEST_F(PasswordReuseManagerImplTest, ClearAllEnterprisePasswordHash) {
  ASSERT_FALSE(prefs().HasPrefPath(prefs::kPasswordHashDataList));
  Initialize();

  const std::u16string input = u"123password";
  const std::u16string enterprise_password = u"23password";
  reuse_manager()->SaveEnterprisePasswordHash("enterprise_username",
                                              enterprise_password);
  std::optional<PasswordHashData> enterprise_password_hash =
      GetPasswordFromPref(CreateTestEncryptor(), "enterprise_username",
                          /*is_gaia_password=*/false, local_prefs());
  ASSERT_TRUE(enterprise_password_hash.has_value());

  // Check that no enterprise password reuse is found after clearing the
  // password hash.
  reuse_manager()->ClearAllEnterprisePasswordHash();
  EXPECT_EQ(0u, prefs().GetList(prefs::kPasswordHashDataList).size());
  MockPasswordReuseDetectorConsumer mock_consumer;
  EXPECT_CALL(mock_consumer, OnReuseCheckDone(false, _, _, _, _, _, _));
  reuse_manager()->CheckReuse(input, "https://example.com", &mock_consumer);
  RunUntilIdle();
}

TEST_F(PasswordReuseManagerImplTest, ClearAllNonGmailPasswordHash) {
  ASSERT_FALSE(prefs().HasPrefPath(prefs::kPasswordHashDataList));
  Initialize();
  const std::u16string non_sync_gaia_password = u"3password";
  const std::u16string gmail_password = u"gmailpass";

  // Save a non Gmail password.
  reuse_manager()->SaveGaiaPasswordHash(
      "non_sync_gaia_password@gsuite.com", non_sync_gaia_password,
      /*is_primary_account=*/false,
      GaiaPasswordHashChange::NOT_SYNC_PASSWORD_CHANGE);
  std::optional<PasswordHashData> non_sync_gaia_password_hash =
      GetPasswordFromPref(CreateTestEncryptor(),
                          "non_sync_gaia_password@gsuite.com",
                          /*is_gaia_password=*/true, prefs());
  ASSERT_TRUE(non_sync_gaia_password_hash.has_value());

  // Save a Gmail password.
  reuse_manager()->SaveGaiaPasswordHash(
      "username@gmail.com", gmail_password,
      /*is_primary_account=*/false,
      GaiaPasswordHashChange::NOT_SYNC_PASSWORD_CHANGE);
  RunUntilIdle();
  EXPECT_TRUE(prefs().HasPrefPath(prefs::kPasswordHashDataList));
  std::optional<PasswordHashData> gmail_password_hash =
      GetPasswordFromPref(CreateTestEncryptor(), "username@gmail.com",
                          /*is_gaia_password=*/true, prefs());
  ASSERT_TRUE(gmail_password_hash.has_value());

  EXPECT_EQ(2u, prefs().GetList(prefs::kPasswordHashDataList).size());

  // Check that no non-gmail password reuse is found after clearing the
  // password hash.
  reuse_manager()->ClearAllNonGmailPasswordHash();
  MockPasswordReuseDetectorConsumer mock_consumer;
  EXPECT_EQ(1u, prefs().GetList(prefs::kPasswordHashDataList).size());
  EXPECT_CALL(mock_consumer, OnReuseCheckDone(false, _, _, _, _, _, _));
  reuse_manager()->CheckReuse(non_sync_gaia_password, "https://example.com",
                              &mock_consumer);
  RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&mock_consumer);
  EXPECT_CALL(mock_consumer, OnReuseCheckDone(true, gmail_password.size(),
                                              Matches(gmail_password_hash),
                                              IsEmpty(), 0, _, _));
  reuse_manager()->CheckReuse(gmail_password, "https://example.com",
                              &mock_consumer);
  RunUntilIdle();
}

TEST_F(PasswordReuseManagerImplTest, ReportMetrics) {
  Initialize();
  // Hash does not exist yet.
  base::HistogramTester histogram_tester;
  reuse_manager()->ReportMetrics("not_sync_username");
  std::string name = "PasswordManager.IsSyncPasswordHashSaved";
  histogram_tester.ExpectBucketCount(
      name, metrics_util::IsSyncPasswordHashSaved::NOT_SAVED, 1);

  // Save password.
  const std::u16string not_sync_password = u"password";
  reuse_manager()->SaveGaiaPasswordHash(
      "not_sync_username", not_sync_password,
      /*is_primary_account=*/false,
      GaiaPasswordHashChange::NOT_SYNC_PASSWORD_CHANGE);
  RunUntilIdle();

  reuse_manager()->ReportMetrics("not_sync_username");
  // Check that the non sync hash password was saved.
  histogram_tester.ExpectBucketCount(
      name, metrics_util::IsSyncPasswordHashSaved::SAVED_VIA_LIST_PREF, 1);
  histogram_tester.ExpectBucketCount(
      "PasswordManager.NonSyncPasswordHashChange",
      GaiaPasswordHashChange::NOT_SYNC_PASSWORD_CHANGE, 1);
}

TEST_F(PasswordReuseManagerImplTest,
       SubscriptionAndUnsubscriptionFromSignInEvents) {
  Initialize();
  std::unique_ptr<MockPasswordReuseManagerSigninNotifier> notifier =
      std::make_unique<MockPasswordReuseManagerSigninNotifier>();
  MockPasswordReuseManagerSigninNotifier* notifier_weak = notifier.get();

  // Check that |reuse_manager| is subscribed to sign-in events.
  EXPECT_CALL(*notifier_weak, SubscribeToSigninEvents(reuse_manager()));
  reuse_manager()->SetPasswordReuseManagerSigninNotifier(std::move(notifier));
  testing::Mock::VerifyAndClearExpectations(reuse_manager());

  // Check that |reuse_manager| is unsubscribed from sign-in events on shutdown.
  EXPECT_CALL(*notifier_weak, UnsubscribeFromSigninEvents());
}

TEST_F(PasswordReuseManagerImplTest,
       CheckReuseCalledOnPasteReuseExistsInBothStores) {
  Initialize();
  std::vector<StoredCredential> profile_forms;
  profile_forms.push_back(CreateStoredCredential("https://www.google.com",
                                                 u"username1", u"password"));
  profile_forms.push_back(CreateStoredCredential("https://www.google.com",
                                                 u"username2", u"secretword"));
  StoredCredential account_form =
      CreateStoredCredential("https://www.facebook.com", u"username3",
                             u"password", PasswordForm::Store::kAccountStore);

  for (const auto& form : profile_forms) {
    profile_store()->AddLogin(CloneStoredCredential(form));
  }
  account_store()->AddLogin(CloneStoredCredential(account_form));

  RunUntilIdle();

  MockPasswordReuseDetectorConsumer mock_consumer;
  EXPECT_CALL(mock_consumer, OnReuseCheckDone(
                                 /* is_reuse_found=*/true,
                                 /*password_length=*/8, Matches(std::nullopt),
                                 UnorderedElementsAre(
                                     MatchingReusedCredential(profile_forms[0]),
                                     MatchingReusedCredential(account_form)),
                                 /*saved_passwords=*/3, _, _));
  reuse_manager()->CheckReuse(u"12345password", "https://evil.com",
                              &mock_consumer);
  RunUntilIdle();
}

TEST_F(PasswordReuseManagerImplTest, NoReuseFoundAfterClearingAccountStorage) {
  Initialize();
  std::vector<StoredCredential> account_forms;
  account_forms.push_back(
      CreateStoredCredential("https://www.google.com", u"username1",
                             u"password", PasswordForm::Store::kAccountStore));
  account_forms.push_back(CreateStoredCredential(
      "https://www.google.com", u"username2", u"secretword",
      PasswordForm::Store::kAccountStore));

  for (const auto& form : account_forms) {
    account_store()->AddLogin(CloneStoredCredential(form));
  }

  RunUntilIdle();

  account_store()->RemoveLoginsCreatedBetween(FROM_HERE, base::Time(),
                                              base::Time::Max());
  RunUntilIdle();
  account_store()->CallSyncEnabledOrDisabledCallbacks();
  MockPasswordReuseDetectorConsumer mock_consumer;
  EXPECT_CALL(mock_consumer,
              OnReuseCheckDone(/* is_reuse_found=*/false, _, _, IsEmpty(),
                               /*saved_passwords=*/0, _, _));
  reuse_manager()->CheckReuse(u"password", "https://evil.com", &mock_consumer);
  RunUntilIdle();
}

TEST_F(PasswordReuseManagerImplTest, MaybeSavePasswordHashNoHashSaved) {
  Initialize();
  PasswordForm submitted_form =
      CreateForm("http://yahoo.com", u"user@yahoo.com", u"password",
                 PasswordForm::Store::kAccountStore);
  MockPasswordManagerClient client;
  reuse_manager()->MaybeSavePasswordHash(&submitted_form, &client,
                                         std::nullopt);

  RunUntilIdle();
  EXPECT_EQ(0u, prefs().GetList(prefs::kPasswordHashDataList).size());
}

TEST_F(PasswordReuseManagerImplTest, MaybeSavePasswordHashGaiaHashSaved) {
  Initialize();
  PasswordForm submitted_form =
      CreateForm("http://google.com", u"user@gmail.com", u"password",
                 PasswordForm::Store::kAccountStore);
  MockPasswordManagerClient client;
  ON_CALL(*client.GetStoreResultFilter(), ShouldSaveGaiaPasswordHash(_))
      .WillByDefault(Return(true));
  reuse_manager()->MaybeSavePasswordHash(&submitted_form, &client,
                                         std::nullopt);

  RunUntilIdle();
  // Check that right pref has been saved.
  PasswordHashData password_hash_data =
      ConvertToPasswordHashData(
          prefs().GetList(prefs::kPasswordHashDataList)[0])
          .value();
  EXPECT_TRUE(password_hash_data.is_gaia_password);
}

TEST_F(PasswordReuseManagerImplTest, MaybeSavePasswordHashEnterpriseHashSaved) {
  Initialize();
  PasswordForm submitted_form =
      CreateForm("http://somecorp.com", u"user@somecorp.com", u"password",
                 PasswordForm::Store::kAccountStore);
  MockPasswordManagerClient client;
  ON_CALL(*client.GetStoreResultFilter(), ShouldSaveEnterprisePasswordHash(_))
      .WillByDefault(Return(true));
  reuse_manager()->MaybeSavePasswordHash(&submitted_form, &client,
                                         std::nullopt);

  RunUntilIdle();
  // Check that right pref has been saved.
  PasswordHashData password_hash_data =
      ConvertToPasswordHashData(
          local_prefs().GetList(prefs::kLocalPasswordHashDataList)[0])
          .value();
  EXPECT_FALSE(password_hash_data.is_gaia_password);
}

TEST_F(PasswordReuseManagerImplTest,
       MaybeSavePasswordHashGaiaHashSavedWithExplicitEvent) {
  Initialize();
  PasswordForm submitted_form =
      CreateForm("http://google.com", u"user@gmail.com", u"password",
                 PasswordForm::Store::kAccountStore);
  MockPasswordManagerClient client;
  ON_CALL(*client.GetStoreResultFilter(), ShouldSaveGaiaPasswordHash(_))
      .WillByDefault(Return(true));

  base::HistogramTester histogram_tester;
  reuse_manager()->MaybeSavePasswordHash(
      &submitted_form, &client,
      metrics_util::GaiaPasswordHashChange::SAVED_ON_CHROME_SIGNIN);

  RunUntilIdle();

  // Since IsSyncAccountEmail is false by default in StubCredentialsFilter, it
  // logs to NonSyncPasswordHashChange.
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.NonSyncPasswordHashChange",
      metrics_util::GaiaPasswordHashChange::SAVED_ON_CHROME_SIGNIN, 1);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(PasswordReuseManagerImplTest, GaiaPasswordSavedFromSharedPref) {
  base::HistogramTester histogram_tester;
  Initialize(/*should_mock_password_reuse_detector=*/true);
  ON_CALL(*shared_pref_delegate_android(), GetCredentials(_))
      .WillByDefault(Return(
          "[{\"Login.accountIdentifier\": \"test_user@gmail.com\", "
          "\"Login.hashedPassword\": 23423423432, \"Login.salt\": \"salt\", "
          "\"Login.passwordLength\": 12}]"));
  EXPECT_CALL(*shared_pref_delegate_android(), SetCredentials("[]"));
  base::RunLoop run_loop;
  EXPECT_CALL(*password_reuse_detector(), UseGaiaPasswordHash(_))
      .WillOnce([&run_loop]() { run_loop.Quit(); });
  identity_test_env().SetPrimaryAccount("test_user@gmail.com",
                                        signin::ConsentLevel::kSignin);

  run_loop.Run();

  PasswordHashData password_hash_data =
      ConvertToPasswordHashData(
          prefs().GetList(prefs::kPasswordHashDataList)[0])
          .value();
  EXPECT_EQ("test_user@gmail.com", password_hash_data.username);
  EXPECT_EQ("salt", password_hash_data.salt);
  EXPECT_EQ(23423423432u, password_hash_data.hash);
  EXPECT_EQ(12u, password_hash_data.length);
  EXPECT_EQ(1u, prefs().GetList(prefs::kPasswordHashDataList).size());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SyncPasswordHashChange",
      metrics_util::GaiaPasswordHashChange::SAVED_ON_CHROME_SIGNIN, 1);
}

TEST_F(PasswordReuseManagerImplTest,
       GaiaPasswordNotSavedFromSharedPrefWithoutPasswordLength) {
  base::HistogramTester histogram_tester;
  Initialize(/*should_mock_password_reuse_detector=*/true);
  ON_CALL(*shared_pref_delegate_android(), GetCredentials(_))
      .WillByDefault(Return(
          "[{\"Login.accountIdentifier\": \"test_user@gmail.com\", "
          "\"Login.hashedPassword\": 23423423432, \"Login.salt\": \"salt\"}]"));
  EXPECT_CALL(*shared_pref_delegate_android(), SetCredentials("[]"));
  EXPECT_CALL(*password_reuse_detector(), UseGaiaPasswordHash(_)).Times(0);
  identity_test_env().SetPrimaryAccount("test_user@gmail.com",
                                        signin::ConsentLevel::kSignin);
  FastForwardUntilNoTasksRemain();

  EXPECT_EQ(0u, prefs().GetList(prefs::kPasswordHashDataList).size());
  histogram_tester.ExpectTotalCount(
      "PasswordProtection.SharedPrefCredentialsAccessOutcome", 0);
}

TEST_F(PasswordReuseManagerImplTest,
       GaiaPasswordNotSavedFromSharedPrefWithInvalidPasswordLength) {
  base::HistogramTester histogram_tester;
  Initialize(/*should_mock_password_reuse_detector=*/true);
  ON_CALL(*shared_pref_delegate_android(), GetCredentials(_))
      .WillByDefault(Return(
          "[{\"Login.accountIdentifier\": \"test_user@gmail.com\", "
          "\"Login.hashedPassword\": 23423423432, \"Login.salt\": \"salt\", "
          "\"Login.passwordLength\": -1}]"));
  EXPECT_CALL(*shared_pref_delegate_android(), SetCredentials("[]"));
  EXPECT_CALL(*password_reuse_detector(), UseGaiaPasswordHash(_)).Times(0);
  identity_test_env().SetPrimaryAccount("test_user@gmail.com",
                                        signin::ConsentLevel::kSignin);
  FastForwardUntilNoTasksRemain();

  EXPECT_EQ(0u, prefs().GetList(prefs::kPasswordHashDataList).size());
  histogram_tester.ExpectTotalCount(
      "PasswordProtection.SharedPrefCredentialsAccessOutcome", 0);
}

TEST_F(PasswordReuseManagerImplTest,
       NoPasswordSavedFromEmptyJsonArraySharedPref) {
  Initialize();
  ON_CALL(*shared_pref_delegate_android(), GetCredentials(_))
      .WillByDefault(Return("[]"));
  identity_test_env().SetPrimaryAccount("test_user@gmail.com",
                                        signin::ConsentLevel::kSignin);

  RunUntilIdle();

  EXPECT_EQ(0u, prefs().GetList(prefs::kPasswordHashDataList).size());
}

TEST_F(PasswordReuseManagerImplTest, NoPasswordSavedFromEmptySharedPref) {
  Initialize();
  ON_CALL(*shared_pref_delegate_android(), GetCredentials(_))
      .WillByDefault(Return(""));
  identity_test_env().SetPrimaryAccount("test_user@gmail.com",
                                        signin::ConsentLevel::kSignin);

  RunUntilIdle();

  EXPECT_EQ(0u, prefs().GetList(prefs::kPasswordHashDataList).size());
}

TEST_F(PasswordReuseManagerImplTest, NoPasswordSavedFromDifferentUsernames) {
  Initialize();
  ON_CALL(*shared_pref_delegate_android(), GetCredentials(_))
      .WillByDefault(Return(
          "[{\"Login.accountIdentifier\": \"test_user@gmail.com\", "
          "\"Login.hashedPassword\": 23423423432, \"Login.salt\": \"salt\", "
          "\"Login.passwordLength\": 12}]"));
  identity_test_env().SetPrimaryAccount("different_test_user@gmail.com",
                                        signin::ConsentLevel::kSignin);

  RunUntilIdle();

  EXPECT_EQ(0u, prefs().GetList(prefs::kPasswordHashDataList).size());
}

TEST_F(PasswordReuseManagerImplTest,
       GaiaPasswordSavedFromSharedPrefWhenAlreadySignedInOnInit) {
  base::HistogramTester histogram_tester;
  auto delegate = std::make_unique<MockSharedPreferencesDelegateAndroid>();
  ON_CALL(*delegate, GetCredentials(_))
      .WillByDefault(Return(
          "[{\"Login.accountIdentifier\": \"test_user@gmail.com\", "
          "\"Login.hashedPassword\": 23423423432, \"Login.salt\": \"salt\", "
          "\"Login.passwordLength\": 12}]"));
  EXPECT_CALL(*delegate, SetCredentials("[]"));

  identity_test_env().SetPrimaryAccount("test_user@gmail.com",
                                        signin::ConsentLevel::kSignin);
  Initialize(/*should_mock_password_reuse_detector=*/true, std::move(delegate));

  ASSERT_EQ(1u, prefs().GetList(prefs::kPasswordHashDataList).size());
  std::optional<PasswordHashData> password_hash_data =
      ConvertToPasswordHashData(
          prefs().GetList(prefs::kPasswordHashDataList)[0]);
  ASSERT_TRUE(password_hash_data.has_value());
  EXPECT_EQ("test_user@gmail.com", password_hash_data->username);
  EXPECT_EQ("salt", password_hash_data->salt);
  EXPECT_EQ(23423423432u, password_hash_data->hash);
  EXPECT_EQ(12u, password_hash_data->length);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SyncPasswordHashChange",
      metrics_util::GaiaPasswordHashChange::SAVED_FROM_SHARED_PREFS_ON_INIT, 1);
  histogram_tester.ExpectTotalCount(
      "PasswordProtection.SharedPrefCredentialsAccessOutcome", 0);
}

TEST_F(PasswordReuseManagerImplTest,
       GaiaPasswordUpdatedFromSharedPrefWhenHashExistsOnInit) {
  base::HistogramTester histogram_tester;
  HashPasswordManager hash_password_manager(CreateTestEncryptor());
  hash_password_manager.set_prefs(&prefs());
  ASSERT_TRUE(hash_password_manager.SavePasswordHash(
      "test_user@gmail.com", u"longpassword2", /*is_gaia_password=*/true));

  auto delegate = std::make_unique<MockSharedPreferencesDelegateAndroid>();
  ON_CALL(*delegate, GetCredentials(_))
      .WillByDefault(Return(
          "[{\"Login.accountIdentifier\": \"test_user@gmail.com\", "
          "\"Login.hashedPassword\": 23423423432, \"Login.salt\": \"salt\", "
          "\"Login.passwordLength\": 12}]"));
  EXPECT_CALL(*delegate, SetCredentials("[]"));

  identity_test_env().SetPrimaryAccount("test_user@gmail.com",
                                        signin::ConsentLevel::kSignin);
  Initialize(/*should_mock_password_reuse_detector=*/true, std::move(delegate));

  ASSERT_EQ(1u, prefs().GetList(prefs::kPasswordHashDataList).size());
  std::optional<PasswordHashData> password_hash_data =
      ConvertToPasswordHashData(
          prefs().GetList(prefs::kPasswordHashDataList)[0]);
  ASSERT_TRUE(password_hash_data.has_value());
  EXPECT_EQ("test_user@gmail.com", password_hash_data->username);
  EXPECT_EQ(12u, password_hash_data->length);
  EXPECT_EQ("salt", password_hash_data->salt);
  EXPECT_EQ(23423423432u, password_hash_data->hash);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SyncPasswordHashChange",
      metrics_util::GaiaPasswordHashChange::SAVED_FROM_SHARED_PREFS_ON_INIT, 1);
  histogram_tester.ExpectTotalCount(
      "PasswordProtection.SharedPrefCredentialsAccessOutcome", 0);
}

TEST_F(PasswordReuseManagerImplTest,
       GaiaPasswordSavedFromSharedPrefDetectedByCheckReuse) {
  const std::u16string password = u"longpassword";
  const std::string salt = "salt";
  const uint64_t expected_hash = CalculatePasswordHash(password, salt);

  auto delegate = std::make_unique<MockSharedPreferencesDelegateAndroid>();
  ON_CALL(*delegate, GetCredentials(_))
      .WillByDefault(Return(base::StrCat(
          {"[{\"Login.accountIdentifier\": \"test_user@gmail.com\", "
           "\"Login.hashedPassword\": ",
           base::NumberToString(expected_hash), ", \"Login.salt\": \"", salt,
           "\", \"Login.passwordLength\": ",
           base::NumberToString(password.size()), "}]"})));
  EXPECT_CALL(*delegate, SetCredentials("[]"));

  identity_test_env().SetPrimaryAccount("test_user@gmail.com",
                                        signin::ConsentLevel::kSignin);
  Initialize(/*should_mock_password_reuse_detector=*/false,
             std::move(delegate));

  std::optional<PasswordHashData> stored_hash =
      GetPasswordFromPref(CreateTestEncryptor(), "test_user@gmail.com",
                          /*is_gaia_password=*/true, prefs());
  ASSERT_TRUE(stored_hash.has_value());

  MockPasswordReuseDetectorConsumer mock_consumer;
  base::RunLoop run_loop;
  EXPECT_CALL(mock_consumer,
              OnReuseCheckDone(true, password.size(), Matches(stored_hash),
                               IsEmpty(), 0, _, _))
      .WillOnce([&run_loop]() { run_loop.Quit(); });
  reuse_manager()->CheckReuse(u"prefix" + password, "https://evil.com",
                              &mock_consumer);
  run_loop.Run();
}

TEST_F(PasswordReuseManagerImplTest,
       GaiaPasswordSavedFromSharedPrefWhenAlreadySignedInAsyncOsCrypt) {
  base::HistogramTester histogram_tester;
  auto async_os_crypt = os_crypt_async::GetTestOSCryptAsyncForTesting(
      /*is_sync_for_unittests=*/false);
  PasswordReuseManagerImpl async_reuse_manager(async_os_crypt.get());

  auto delegate = std::make_unique<MockSharedPreferencesDelegateAndroid>();
  ON_CALL(*delegate, GetCredentials(_))
      .WillByDefault(Return(
          "[{\"Login.accountIdentifier\": \"test_user@gmail.com\", "
          "\"Login.hashedPassword\": 23423423432, \"Login.salt\": \"salt\", "
          "\"Login.passwordLength\": 12}]"));
  EXPECT_CALL(*delegate, SetCredentials("[]"));

  auto detector = std::make_unique<MockPasswordReuseDetector>();
  EXPECT_CALL(*detector, UseGaiaPasswordHash(_));

  identity_test_env().SetPrimaryAccount("test_user@gmail.com",
                                        signin::ConsentLevel::kSignin);
  async_reuse_manager.Init(&prefs(), &local_prefs(), profile_store(),
                           account_store(), std::move(detector),
                           identity_test_env().identity_manager(),
                           std::move(delegate));
  FastForwardUntilNoTasksRemain();

  ASSERT_EQ(1u, prefs().GetList(prefs::kPasswordHashDataList).size());
  ASSERT_NE(nullptr, async_reuse_manager.GetHashPasswordManager());
  std::optional<PasswordHashData> password_hash_data =
      async_reuse_manager.GetHashPasswordManager()->RetrievePasswordHash(
          "test_user@gmail.com", /*is_gaia_password=*/true);
  ASSERT_TRUE(password_hash_data.has_value());
  EXPECT_EQ("test_user@gmail.com", password_hash_data->username);
  EXPECT_EQ("salt", password_hash_data->salt);
  EXPECT_EQ(23423423432u, password_hash_data->hash);
  EXPECT_EQ(12u, password_hash_data->length);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SyncPasswordHashChange",
      metrics_util::GaiaPasswordHashChange::SAVED_FROM_SHARED_PREFS_ON_INIT, 1);
  histogram_tester.ExpectTotalCount(
      "PasswordProtection.SharedPrefCredentialsAccessOutcome", 0);

  async_reuse_manager.Shutdown();
  FastForwardUntilNoTasksRemain();
}

TEST_F(PasswordReuseManagerImplTest,
       NoPasswordSavedFromDifferentUsernamesWhenAlreadySignedInOnInit) {
  base::HistogramTester histogram_tester;
  auto delegate = std::make_unique<MockSharedPreferencesDelegateAndroid>();
  ON_CALL(*delegate, GetCredentials(_))
      .WillByDefault(Return(
          "[{\"Login.accountIdentifier\": \"test_user@gmail.com\", "
          "\"Login.hashedPassword\": 23423423432, \"Login.salt\": \"salt\", "
          "\"Login.passwordLength\": 12}]"));
  EXPECT_CALL(*delegate, SetCredentials(_)).Times(0);

  identity_test_env().SetPrimaryAccount("different_test_user@gmail.com",
                                        signin::ConsentLevel::kSignin);
  Initialize(/*should_mock_password_reuse_detector=*/true, std::move(delegate));

  EXPECT_EQ(0u, prefs().GetList(prefs::kPasswordHashDataList).size());
  histogram_tester.ExpectTotalCount("PasswordManager.SyncPasswordHashChange",
                                    0);
  histogram_tester.ExpectTotalCount(
      "PasswordProtection.SharedPrefCredentialsAccessOutcome", 0);
}

TEST_F(PasswordReuseManagerImplTest, OnLoginsRetainedCalledWithCorrectParams) {
  Initialize(/*should_mock_password_reuse_detector=*/true);

  const StoredCredential submitted_form_profile =
      CreateStoredCredential("http://yahoo.com", u"user@yahoo.com", u"password",
                             PasswordForm::Store::kProfileStore);
  EXPECT_CALL(
      *password_reuse_detector(),
      OnLoginsRetained(PasswordForm::Store::kProfileStore,
                       testing::UnorderedElementsAre(EqStoredCredentialRef(
                           std::cref(submitted_form_profile)))));
  std::vector<StoredCredential> profile_creds;
  profile_creds.push_back(CloneStoredCredential(submitted_form_profile));
  profile_store()->TriggerOnLoginsRetainedForAndroid(std::move(profile_creds));
  RunUntilIdle();

  const StoredCredential submitted_form_account =
      CreateStoredCredential("http://google.com", u"user@google.com",
                             u"password", PasswordForm::Store::kAccountStore);
  EXPECT_CALL(
      *password_reuse_detector(),
      OnLoginsRetained(PasswordForm::Store::kAccountStore,
                       testing::UnorderedElementsAre(EqStoredCredentialRef(
                           std::cref(submitted_form_account)))));
  std::vector<StoredCredential> account_creds;
  account_creds.push_back(CloneStoredCredential(submitted_form_account));
  account_store()->TriggerOnLoginsRetainedForAndroid(std::move(account_creds));
  RunUntilIdle();
}
#endif

TEST_F(PasswordReuseManagerImplTest,
       ShutdownBeforeOsCryptReadyDoesNotDangleStoreInPendingTask) {
  class DeferredOSCryptAsync : public os_crypt_async::OSCryptAsync {
   public:
    DeferredOSCryptAsync() : os_crypt_async::OSCryptAsync({}) {}
    void GetInstance(InitCallback callback) override {
      pending_callback_ = std::move(callback);
    }
    void Resolve() {
      ASSERT_TRUE(pending_callback_);
      std::move(pending_callback_)
          .Run(os_crypt_async::GetTestEncryptorForTesting());
    }

   private:
    InitCallback pending_callback_;
  };

  DeferredOSCryptAsync deferred_os_crypt;
  auto store = base::MakeRefCounted<TestPasswordStore>(IsAccountStore(false));
  store->Init();
  RunUntilIdle();

  auto reuse_manager =
      std::make_unique<PasswordReuseManagerImpl>(&deferred_os_crypt);
  reuse_manager->Init(&prefs(), &local_prefs(), store.get(),
                      /*account_store=*/nullptr,
                      std::make_unique<PasswordReuseDetectorImpl>());

  reuse_manager->Shutdown();
  store->ShutdownOnUIThread();
  store.reset();

  // On desktop, flush the in-flight `GetAutofillableLogins()` reply and drop
  // the final `scoped_refptr` to `store`. On Android, advance mock time to
  // verify `Shutdown()` cancelled the delayed `RequestLoginsFromStores()` task.
  FastForwardUntilNoTasksRemain();

  // Resolving `OSCryptAsync` must not replay any task with a dangling `store`
  // or initialize `HashPasswordManager` after `Shutdown()`.
  deferred_os_crypt.Resolve();
  EXPECT_EQ(reuse_manager->GetHashPasswordManager(), nullptr);

  reuse_manager.reset();
}

TEST_F(PasswordReuseManagerImplTest,
       DestroyedWithoutShutdownDeletesReuseDetectorOnBackgroundThread) {
  class BlockingPasswordReuseDetector : public PasswordReuseDetector {
   public:
    BlockingPasswordReuseDetector(base::WaitableEvent& entered_event,
                                  base::WaitableEvent& release_event,
                                  std::atomic<bool>& second_task_ran,
                                  std::atomic<bool>& destroyed)
        : entered_event_(entered_event),
          release_event_(release_event),
          second_task_ran_(second_task_ran),
          destroyed_(destroyed) {}

    ~BlockingPasswordReuseDetector() override {
      EXPECT_TRUE(background_task_runner_ &&
                  background_task_runner_->RunsTasksInCurrentSequence());
      EXPECT_TRUE(second_task_ran_->load());
      destroyed_->store(true);
    }

    void OnGetPasswordStoreResults(
        std::vector<StoredCredential> results) override {}
    void OnLoginsChanged(const PasswordStoreChangeList& changes) override {}
    void OnLoginsRetained(
        PasswordForm::Store password_store_type,
        const std::vector<StoredCredential>& retained_credentials) override {}
    void ClearCachedAccountStorePasswords() override {}
    void CheckReuse(const std::u16string& input,
                    const std::string& domain,
                    PasswordReuseDetectorConsumer* consumer) override {}
    void UseGaiaPasswordHash(std::optional<std::vector<PasswordHashData>>
                                 password_hash_data_list) override {}
    void UseNonGaiaEnterprisePasswordHash(
        std::optional<std::vector<PasswordHashData>> password_hash_data_list)
        override {}
    void UseEnterprisePasswordURLs(
        std::optional<std::vector<GURL>> enterprise_login_urls,
        std::optional<GURL> enterprise_change_password_url) override {}
    void ClearGaiaPasswordHash(const std::string& username) override {}
    void ClearAllGaiaPasswordHash() override {
      background_task_runner_ = base::SequencedTaskRunner::GetCurrentDefault();
      base::WaitableEvent& entered = *entered_event_;
      base::WaitableEvent& release = *release_event_;
      entered.Signal();
      base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
      release.Wait();
    }
    void ClearAllEnterprisePasswordHash() override {
      second_task_ran_->store(true);
    }
    void ClearAllNonGmailPasswordHash() override {}

   private:
    const raw_ref<base::WaitableEvent> entered_event_;
    const raw_ref<base::WaitableEvent> release_event_;
    const raw_ref<std::atomic<bool>> second_task_ran_;
    const raw_ref<std::atomic<bool>> destroyed_;
    scoped_refptr<base::SequencedTaskRunner> background_task_runner_;
  };

  RunUntilIdle();

  base::WaitableEvent entered;
  base::WaitableEvent release;
  std::atomic<bool> second_task_ran{false};
  std::atomic<bool> destroyed{false};
  auto os_crypt_async = os_crypt_async::GetTestOSCryptAsyncForTesting(
      /*is_sync_for_unittests=*/true);
  auto reuse_manager =
      std::make_unique<PasswordReuseManagerImpl>(os_crypt_async.get());
  reuse_manager->Init(&prefs(), &local_prefs(), profile_store(),
                      /*account_store=*/nullptr,
                      std::make_unique<BlockingPasswordReuseDetector>(
                          entered, release, second_task_ran, destroyed));
  RunUntilIdle();

  // Task 1 blocks `background_task_runner_`.
  reuse_manager->ClearAllGaiaPasswordHash();
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    entered.Wait();
  }

  // Task 2 queues behind Task 1 on `background_task_runner_`.
  reuse_manager->ClearAllEnterprisePasswordHash();

  // Destroying without `Shutdown()` must still defer deletion of
  // `reuse_detector_` onto `background_task_runner_` after Task 2.
  reuse_manager.reset();
  EXPECT_FALSE(destroyed.load());

  release.Signal();
  RunUntilIdle();

  EXPECT_TRUE(second_task_ran.load());
  EXPECT_TRUE(destroyed.load());
}

TEST_F(PasswordReuseManagerImplTest,
       ShutdownUnsubscribesFromAccountStoreSyncCallbacks) {
  Initialize();
  reuse_manager()->Shutdown();

  // Must not crash or invoke `AccountStoreStateChanged()` after `Shutdown()`.
  account_store()->CallSyncEnabledOrDisabledCallbacks();
  RunUntilIdle();
}

}  // namespace

}  // namespace password_manager
