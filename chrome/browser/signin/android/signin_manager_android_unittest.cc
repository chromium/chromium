// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/android/signin_manager_android.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/android/device_info.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/download/chrome_download_manager_delegate.h"
#include "chrome/browser/download/download_core_service.h"
#include "chrome/browser/download/download_core_service_factory.h"
#include "chrome/browser/offline_pages/offline_page_model_factory.h"
#include "chrome/browser/password_manager/factories/account_password_store_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/profiles/profile_key.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/keyed_service/core/simple_factory_key.h"
#include "components/offline_pages/core/stub_offline_page_model.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_test_utils.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/split_stores_and_local_upm.h"
#include "components/policy/core/common/cloud/cloud_external_data_manager.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/mock_user_cloud_policy_store.h"
#include "components/policy/core/common/cloud/user_cloud_policy_manager.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/background_tracing.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "services/tracing/public/cpp/background_tracing/background_tracing_manager.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

using ::testing::IsEmpty;
using ::testing::Pair;
using ::testing::SizeIs;
using ::testing::UnorderedElementsAre;

namespace {

class MockOfflinePageModel : public offline_pages::StubOfflinePageModel {
 public:
  void DeleteCachedPagesByURLPredicate(
      const offline_pages::UrlPredicate& predicate,
      offline_pages::DeletePageCallback callback) override {
    std::move(callback).Run(DeletePageResult::SUCCESS);
  }
};

std::unique_ptr<KeyedService> BuildOfflinePageModel(SimpleFactoryKey* key) {
  return std::make_unique<MockOfflinePageModel>();
}

}  // namespace

class SigninManagerAndroidTest : public ::testing::Test {
 public:
  SigninManagerAndroidTest() {
    // Override the GMS version to be big enough for split stores UPM support,
    // so DoNotWipePasswordsIfLocalUpmOn still passes on bots with outdated GMS.
    base::android::device_info::set_gms_version_code_for_test(
        base::NumberToString(password_manager::GetSplitStoresUpmMinVersion()));
  }

  SigninManagerAndroidTest(const SigninManagerAndroidTest&) = delete;
  SigninManagerAndroidTest& operator=(const SigninManagerAndroidTest&) = delete;

  ~SigninManagerAndroidTest() override = default;

  void SetUp() override {
    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactories(
        {TestingProfile::TestingFactory{
             BookmarkModelFactory::GetInstance(),
             BookmarkModelFactory::GetDefaultFactory()},
         TestingProfile::TestingFactory{
             ProfilePasswordStoreFactory::GetInstance(),
             base::BindRepeating(&password_manager::BuildPasswordStore<
                                 content::BrowserContext,
                                 password_manager::TestPasswordStore>)},
         TestingProfile::TestingFactory{
             AccountPasswordStoreFactory::GetInstance(),
             base::BindRepeating(&password_manager::BuildPasswordStoreWithArgs<
                                     content::BrowserContext,
                                     password_manager::TestPasswordStore,
                                     password_manager::IsAccountStore>,
                                 password_manager::IsAccountStore(true))}});
    profile_ = profile_builder.Build();

    background_tracing_manager_ =
        content::CreateBackgroundTracingManagerForTesting();

    // Creating a BookmarkModel also a creates a StubOfflinePageModel.
    // We need to replace this with a mock that responds to deletions.
    offline_pages::OfflinePageModelFactory::GetInstance()->SetTestingFactory(
        profile_->GetProfileKey(), base::BindRepeating(&BuildOfflinePageModel));

    // TODO(crbug.com/41335519): Remove requirement for this delegate in
    // unit_tests.
    DownloadCoreServiceFactory::GetForBrowserContext(profile_.get())
        ->SetDownloadManagerDelegateForTesting(
            std::make_unique<ChromeDownloadManagerDelegate>(profile_.get()));
  }

  void TearDown() override { background_tracing_manager_.reset(); }

  TestingProfile* profile() { return profile_.get(); }

  password_manager::TestPasswordStore* profile_password_store() {
    return static_cast<password_manager::TestPasswordStore*>(
        ProfilePasswordStoreFactory::GetForProfile(
            profile_.get(), ServiceAccessType::EXPLICIT_ACCESS)
            .get());
  }

  password_manager::TestPasswordStore* account_password_store() {
    return static_cast<password_manager::TestPasswordStore*>(
        AccountPasswordStoreFactory::GetForProfile(
            profile_.get(), ServiceAccessType::EXPLICIT_ACCESS)
            .get());
  }

  // Adds two testing bookmarks to |profile_|.
  bookmarks::BookmarkModel* AddTestBookmarks() {
    bookmarks::BookmarkModel* bookmark_model =
        BookmarkModelFactory::GetForBrowserContext(profile());
    bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);

    bookmark_model->AddURL(bookmark_model->bookmark_bar_node(), 0, u"Example 1",
                           GURL("https://example.org/1"));
    bookmark_model->AddURL(bookmark_model->bookmark_bar_node(), 1, u"Example 2",
                           GURL("https://example.com/2"));

    return bookmark_model;
  }

  // Calls SigninManager::WipeData(|all_data|) and waits for its completion.
  void WipeData(ClearedTypes data_to_be_cleared) {
    std::unique_ptr<base::RunLoop> run_loop = std::make_unique<base::RunLoop>();
    SigninManagerAndroid::WipeData(profile(), data_to_be_cleared,
                                   run_loop->QuitClosure());
    run_loop->Run();
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<tracing::BackgroundTracingManager>
      background_tracing_manager_;
};

// Tests that wiping all data also deletes bookmarks.
TEST_F(SigninManagerAndroidTest, DeleteBookmarksWhenWipingAllData) {
  bookmarks::BookmarkModel* bookmark_model = AddTestBookmarks();
  ASSERT_GE(bookmark_model->bookmark_bar_node()->children().size(), 0u);
  WipeData(ClearedTypes::kAllData);
  EXPECT_EQ(0u, bookmark_model->bookmark_bar_node()->children().size());
}

// Tests that wiping Google service worker caches does not delete bookmarks.
TEST_F(SigninManagerAndroidTest, DontDeleteBookmarksWhenDeletingSWCaches) {
  bookmarks::BookmarkModel* bookmark_model = AddTestBookmarks();
  size_t num_bookmarks = bookmark_model->bookmark_bar_node()->children().size();
  ASSERT_GE(num_bookmarks, 0u);
  WipeData(ClearedTypes::kGoogleServiceWorkerCaches);
  EXPECT_EQ(num_bookmarks,
            bookmark_model->bookmark_bar_node()->children().size());
}

TEST_F(SigninManagerAndroidTest, WipeLocalPasswords) {
  password_manager::PasswordForm profile_store_form;
  profile_store_form.username_value = u"username";
  profile_store_form.password_value =
      password_manager::PasswordString(u"password");
  profile_store_form.signon_realm = "https://local.com";
  password_manager::PasswordForm account_store_form = profile_store_form;
  account_store_form.signon_realm = "htts://account.com";
  profile_password_store()->AddLogin(
      password_manager::FromPasswordForm(profile_store_form));
  ASSERT_TRUE(account_password_store());
  account_password_store()->AddLogin(
      password_manager::FromPasswordForm(account_store_form));

  WipeData(ClearedTypes::kAllData);

  EXPECT_THAT(GetAllLoginsSync(profile_password_store()), IsEmpty());
  // TODO(crbug.com/506130502): This is weird, this API should be removed.
  EXPECT_THAT(
      GetAllLoginsSync(account_password_store()),
      UnorderedElementsAre(Pair(account_store_form.signon_realm, SizeIs(1))));
}

namespace {

// Builds a `UserCloudPolicyManager` backed by a mock store so that a
// `UserPolicySigninService` (and thus `SigninManagerAndroid`) can be created
// for a `TestingProfile`.
std::unique_ptr<policy::UserCloudPolicyManager> BuildCloudPolicyManager() {
  auto store = std::make_unique<policy::MockUserCloudPolicyStore>(
      policy::dm_protocol::GetChromeUserPolicyType());
  EXPECT_CALL(*store, Load()).Times(::testing::AnyNumber());
  return std::make_unique<policy::UserCloudPolicyManager>(
      std::move(store), /*extension_install_store=*/nullptr, base::FilePath(),
      /*cloud_external_data_manager=*/nullptr,
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      network::TestNetworkConnectionTracker::CreateGetter());
}

base::test::ScopedFeatureList CreateRestrictSigninFeatureList(bool enabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureState(
      switches::kSupportRestrictSigninToPatternPolicy, enabled);
  return feature_list;
}

}  // namespace

class SigninManagerAndroidEligibilityTest : public ::testing::Test {
 public:
  explicit SigninManagerAndroidEligibilityTest(
      bool enable_restrict_signin_to_pattern = true)
      : scoped_feature_list_(CreateRestrictSigninFeatureList(
            enable_restrict_signin_to_pattern)) {
    local_state_.registry()->RegisterStringPref(
        prefs::kGoogleServicesUsernamePattern, std::string());
  }

  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactories(IdentityTestEnvironmentProfileAdaptor::
                                    GetIdentityTestEnvironmentFactories());
    builder.SetUserCloudPolicyManager(BuildCloudPolicyManager());
    profile_ = builder.Build();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    signin_manager_ = std::make_unique<SigninManagerAndroid>(
        profile_.get(), identity_test_env()->identity_manager(), &local_state_);
  }

  void TearDown() override {
    if (signin_manager_) {
      if (!signin_manager_shutdown_) {
        signin_manager_->Shutdown();
      }
      signin_manager_.reset();
    }
    identity_test_env_adaptor_.reset();
    profile_.reset();
  }

 protected:
  SigninManagerAndroid* signin_manager() { return signin_manager_.get(); }

  void ShutdownSigninManager() {
    signin_manager_->Shutdown();
    signin_manager_shutdown_ = true;
  }

  bool IsObservingUsernamePattern() const {
    return signin_manager_->local_state_pref_change_registrar_.IsObserved(
        prefs::kGoogleServicesUsernamePattern);
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  void SetPattern(std::string_view pattern) {
    local_state_.SetString(prefs::kGoogleServicesUsernamePattern, pattern);
  }

  void ClearPattern() {
    local_state_.ClearPref(prefs::kGoogleServicesUsernamePattern);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  std::unique_ptr<SigninManagerAndroid> signin_manager_;
  bool signin_manager_shutdown_ = false;
};

TEST_F(SigninManagerAndroidEligibilityTest, NoPattern) {
  const AccountInfo account =
      identity_test_env()->MakeAccountAvailable("user@gmail.com");
  const CoreAccountId unknown_id =
      CoreAccountId::FromGaiaId(GaiaId("unknown-gaia-id"));

  EXPECT_FALSE(
      signin_manager()->IsPrimaryAccountEligibilityRestrictedByPolicy());
  EXPECT_EQ(
      signin_manager()->GetPrimaryAccountEligibility(account.GetAccountId()),
      signin::PrimaryAccountEligibility::kEligible);
  EXPECT_EQ(signin_manager()->GetPrimaryAccountEligibility(unknown_id),
            signin::PrimaryAccountEligibility::kEligible);
}

TEST_F(SigninManagerAndroidEligibilityTest, MatchingAndNonMatchingAccounts) {
  const AccountInfo allowed_account =
      identity_test_env()->MakeAccountAvailable("user@example.com");
  const AccountInfo blocked_account =
      identity_test_env()->MakeAccountAvailable("user@gmail.com");

  SetPattern(".*@example\\.com");
  EXPECT_TRUE(
      signin_manager()->IsPrimaryAccountEligibilityRestrictedByPolicy());
  EXPECT_EQ(signin_manager()->GetPrimaryAccountEligibility(
                allowed_account.GetAccountId()),
            signin::PrimaryAccountEligibility::kEligible);
  EXPECT_EQ(signin_manager()->GetPrimaryAccountEligibility(
                blocked_account.GetAccountId()),
            signin::PrimaryAccountEligibility::kNotAllowedByPolicy);
}

TEST_F(SigninManagerAndroidEligibilityTest, UnknownAndRemovedAccounts) {
  const AccountInfo account =
      identity_test_env()->MakeAccountAvailable("user@example.com");
  const CoreAccountId unknown_id =
      CoreAccountId::FromGaiaId(GaiaId("unknown-gaia-id"));

  SetPattern(".*@example\\.com");
  EXPECT_EQ(
      signin_manager()->GetPrimaryAccountEligibility(account.GetAccountId()),
      signin::PrimaryAccountEligibility::kEligible);
  EXPECT_EQ(signin_manager()->GetPrimaryAccountEligibility(unknown_id),
            signin::PrimaryAccountEligibility::kNotAllowedByPolicy);

  // Unknown accounts stay ineligible even under a catch-all pattern.
  SetPattern(".*");
  EXPECT_EQ(signin_manager()->GetPrimaryAccountEligibility(unknown_id),
            signin::PrimaryAccountEligibility::kNotAllowedByPolicy);

  // An invalid pattern blocks even known accounts.
  SetPattern("[");
  EXPECT_EQ(
      signin_manager()->GetPrimaryAccountEligibility(account.GetAccountId()),
      signin::PrimaryAccountEligibility::kNotAllowedByPolicy);

  // Removing a previously eligible account makes it ineligible while a pattern
  // is set.
  SetPattern(".*@example\\.com");
  identity_test_env()->EnableRemovalOfExtendedAccountInfo();
  identity_test_env()->RemoveRefreshTokenForAccount(account.GetAccountId());
  ASSERT_TRUE(identity_test_env()
                  ->identity_manager()
                  ->FindExtendedAccountInfoByAccountId(account.GetAccountId())
                  .IsEmpty());
  EXPECT_EQ(
      signin_manager()->GetPrimaryAccountEligibility(account.GetAccountId()),
      signin::PrimaryAccountEligibility::kNotAllowedByPolicy);

  ClearPattern();
  EXPECT_FALSE(
      signin_manager()->IsPrimaryAccountEligibilityRestrictedByPolicy());
  EXPECT_EQ(
      signin_manager()->GetPrimaryAccountEligibility(account.GetAccountId()),
      signin::PrimaryAccountEligibility::kEligible);
}

class SigninManagerAndroidEligibilityFeatureDisabledTest
    : public SigninManagerAndroidEligibilityTest {
 public:
  SigninManagerAndroidEligibilityFeatureDisabledTest()
      : SigninManagerAndroidEligibilityTest(
            /*enable_restrict_signin_to_pattern=*/false) {}
};

TEST_F(SigninManagerAndroidEligibilityFeatureDisabledTest, FeatureDisabled) {
  const AccountInfo account =
      identity_test_env()->MakeAccountAvailable("user@gmail.com");
  const CoreAccountId unknown_id =
      CoreAccountId::FromGaiaId(GaiaId("unknown-gaia-id"));

  EXPECT_FALSE(IsObservingUsernamePattern());
  SetPattern(".*@example\\.com");
  EXPECT_FALSE(
      signin_manager()->IsPrimaryAccountEligibilityRestrictedByPolicy());
  EXPECT_EQ(
      signin_manager()->GetPrimaryAccountEligibility(account.GetAccountId()),
      signin::PrimaryAccountEligibility::kEligible);
  EXPECT_EQ(signin_manager()->GetPrimaryAccountEligibility(unknown_id),
            signin::PrimaryAccountEligibility::kEligible);
}

TEST_F(SigninManagerAndroidEligibilityTest,
       StopsObservingUsernamePatternAfterShutdown) {
  EXPECT_TRUE(IsObservingUsernamePattern());
  SetPattern(".*@example\\.com");

  ShutdownSigninManager();
  EXPECT_FALSE(IsObservingUsernamePattern());

  // Updating local state after Shutdown() must not invoke the destroyed Java
  // SigninManagerImpl.
  ClearPattern();
}
