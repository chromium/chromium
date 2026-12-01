// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/entry_point_eligibility_manager.h"

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_test_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/pref_names.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/signin/public/base/test_signin_client.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

namespace contextual_tasks {

using testing::_;
using testing::NiceMock;
using testing::Return;
using testing::ReturnRef;

namespace {

class FakeContextualTasksEligibilityManager
    : public ContextualTasksEligibilityManager {
 public:
  FakeContextualTasksEligibilityManager(
      PrefService* pref_service,
      signin::IdentityManager* identity_manager,
      AimEligibilityService* aim_eligibility_service)
      : ContextualTasksEligibilityManager(pref_service,
                                          identity_manager,
                                          aim_eligibility_service) {
    MaybeNotifyEligibilityChanged();
  }
  ~FakeContextualTasksEligibilityManager() override = default;

  void SetEligibilityOverride(std::optional<bool> eligible) {
    eligibility_override_ = eligible;
    MaybeNotifyEligibilityChanged();
  }

  bool IsEligibleWithoutIdentity() const override {
    if (eligibility_override_.has_value()) {
      return eligibility_override_.value();
    }
    return ContextualTasksEligibilityManager::IsEligibleWithoutIdentity();
  }

  bool IsSidePanelAvailable() const override {
    if (eligibility_override_.has_value()) {
      return eligibility_override_.value();
    }
    return ContextualTasksEligibilityManager::IsSidePanelAvailable();
  }

 protected:
  bool CalculateEligibility() const override {
    if (eligibility_override_.has_value()) {
      return eligibility_override_.value();
    }
    return ContextualTasksEligibilityManager::CalculateEligibility();
  }

 private:
  std::optional<bool> eligibility_override_;
};

class MockContextualTasksUiService : public ContextualTasksUiService {
 public:
  MockContextualTasksUiService(Profile* profile,
                               ContextualTasksService* contextual_tasks_service,
                               signin::IdentityManager* identity_manager,
                               AimEligibilityService* aim_eligibility_service)
      : ContextualTasksUiService(
            profile,
            std::make_unique<
                testing::NiceMock<MockContextualTasksUiServiceDelegate>>(),
            contextual_tasks_service,
            identity_manager,
            aim_eligibility_service,
            std::make_unique<FakeContextualTasksEligibilityManager>(
                profile->GetPrefs(),
                identity_manager,
                aim_eligibility_service),
            /*cookie_synchronizer=*/nullptr) {}
  ~MockContextualTasksUiService() override = default;

  MOCK_METHOD(bool, IsSignedInToBrowserWithValidCredentials, (), (override));

  FakeContextualTasksEligibilityManager* GetFakeEligibilityManager() {
    return static_cast<FakeContextualTasksEligibilityManager*>(
        GetEligibilityManager());
  }
};

std::unique_ptr<KeyedService> BuildTestSigninClient(
    content::BrowserContext* context) {
  Profile* profile = Profile::FromBrowserContext(context);
  return std::make_unique<TestSigninClient>(profile->GetPrefs());
}

}  // namespace

class EntryPointEligibilityManagerTest : public testing::Test {
 public:
  EntryPointEligibilityManagerTest() {
    scoped_feature_list_.InitAndEnableFeature(kContextualTasks);
  }
  void SetUp() override {
    SKIP_IF_CONTEXTUAL_TASKS_UNSUPPORTED();
    TestingProfile::Builder builder;
    builder.AddTestingFactories(IdentityTestEnvironmentProfileAdaptor::
                                    GetIdentityTestEnvironmentFactories());
    builder.AddTestingFactory(ChromeSigninClientFactory::GetInstance(),
                              base::BindRepeating(&BuildTestSigninClient));
    builder.AddTestingFactory(
        ContextualTasksServiceFactory::GetInstance(),
        base::BindRepeating(
            &EntryPointEligibilityManagerTest::CreateMockContextualTasksService,
            base::Unretained(this)));
    builder.AddTestingFactory(
        ContextualTasksUiServiceFactory::GetInstance(),
        base::BindRepeating(
            &EntryPointEligibilityManagerTest::CreateMockUiService,
            base::Unretained(this)));
    builder.AddTestingFactory(
        AimEligibilityServiceFactory::GetInstance(),
        base::BindRepeating(
            &EntryPointEligibilityManagerTest::CreateMockAimEligibilityService,
            base::Unretained(this)));

    profile_ = builder.Build();

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());

    auto* signin_client = static_cast<TestSigninClient*>(
        identity_test_env_adaptor_->identity_test_env()->signin_client());
    identity_test_env_adaptor_->identity_test_env()->SetTestURLLoaderFactory(
        signin_client->GetTestURLLoaderFactory());

    // Ensure mocked services are created so that pointers are populated.
    ContextualTasksServiceFactory::GetForProfile(profile_.get());
    ContextualTasksUiServiceFactory::GetForBrowserContext(profile_.get());
    AimEligibilityServiceFactory::GetForProfile(profile_.get());

    ON_CALL(mock_browser_window_interface_, GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(mock_browser_window_interface_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));
  }

  std::unique_ptr<KeyedService> CreateMockContextualTasksService(
      content::BrowserContext* context) {
    auto mock = std::make_unique<NiceMock<MockContextualTasksService>>();
    mock_contextual_tasks_service_ = mock.get();
    return mock;
  }

  std::unique_ptr<KeyedService> CreateMockUiService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    AimEligibilityService* aim_eligibility_service =
        AimEligibilityServiceFactory::GetForProfile(profile);
    auto mock = std::make_unique<NiceMock<MockContextualTasksUiService>>(
        profile, mock_contextual_tasks_service_,
        IdentityManagerFactory::GetForProfile(profile),
        aim_eligibility_service);
    mock_ui_service_ = mock.get();
    return mock;
  }

  std::unique_ptr<KeyedService> CreateMockAimEligibilityService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    auto mock = std::make_unique<NiceMock<MockAimEligibilityService>>(
        *profile->GetPrefs(), nullptr, nullptr,
        IdentityManagerFactory::GetForProfile(profile));
    mock_aim_service_ = mock.get();

    ON_CALL(*mock, IsAimEligible()).WillByDefault(Return(true));
    ON_CALL(*mock, IsCobrowseEligible()).WillByDefault(Return(true));

    return mock;
  }

  void InitializeManager() {
    manager_ = std::make_unique<EntryPointEligibilityManager>(
        &mock_browser_window_interface_);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  NiceMock<MockBrowserWindowInterface> mock_browser_window_interface_;
  ui::UnownedUserDataHost unowned_user_data_host_;

  raw_ptr<MockContextualTasksService> mock_contextual_tasks_service_ = nullptr;
  raw_ptr<MockContextualTasksUiService> mock_ui_service_ = nullptr;
  raw_ptr<MockAimEligibilityService> mock_aim_service_ = nullptr;

  std::unique_ptr<EntryPointEligibilityManager> manager_;
};

TEST_F(EntryPointEligibilityManagerTest, AreEntryPointsEligible_True) {
  // Setup all conditions to true.
  auto account_info =
      identity_test_env_adaptor_->identity_test_env()->MakeAccountAvailable(
          "test@example.com");
  identity_test_env_adaptor_->identity_test_env()->SetCookieAccounts(
      {{.email = std::string(account_info.GetEmail()),
        .gaia_id = account_info.GetGaiaId()}});
  identity_test_env_adaptor_->identity_test_env()->SetPrimaryAccount(
      account_info.GetEmail(), signin::ConsentLevel::kSignin);

  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(true));

  profile_->GetPrefs()->SetInteger(omnibox::kAIModeSettings, 0);  // Allowed

  InitializeManager();

  EXPECT_TRUE(manager_->AreEntryPointsEligible());
}

TEST_F(EntryPointEligibilityManagerTest,
       AreEntryPointsEligible_FeatureDisabled) {
  auto account_info =
      identity_test_env_adaptor_->identity_test_env()
          ->MakePrimaryAccountAvailable("test@example.com",
                                        signin::ConsentLevel::kSignin);
  identity_test_env_adaptor_->identity_test_env()->SetCookieAccounts(
      {{.email = std::string(account_info.GetEmail()),
        .gaia_id = account_info.GetGaiaId()}});

  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(true));

  // Feature disabled.
  mock_ui_service_->GetFakeEligibilityManager()->SetEligibilityOverride(false);

  profile_->GetPrefs()->SetInteger(omnibox::kAIModeSettings, 0);

  InitializeManager();

  EXPECT_FALSE(manager_->AreEntryPointsEligible());
}

TEST_F(EntryPointEligibilityManagerTest, NotifyEntryPointEligibilityChanged) {
  // Start with account and cookies available, but primary account not yet set.
  auto account_info =
      identity_test_env_adaptor_->identity_test_env()->MakeAccountAvailable(
          "test@example.com");
  identity_test_env_adaptor_->identity_test_env()->SetCookieAccounts(
      {{.email = std::string(account_info.GetEmail()),
        .gaia_id = account_info.GetGaiaId()}});

  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(true));
  profile_->GetPrefs()->SetInteger(omnibox::kAIModeSettings, 0);

  InitializeManager();
  ASSERT_FALSE(manager_->AreEntryPointsEligible());

  // Register observer.
  std::optional<bool> notified_eligibility;
  auto subscription = manager_->RegisterOnEntryPointEligibilityChanged(
      base::BindLambdaForTesting(
          [&](bool eligible) { notified_eligibility = eligible; }));

  // Test OnPrimaryAccountChanged (sign-in): Set primary account.
  identity_test_env_adaptor_->identity_test_env()->SetPrimaryAccount(
      account_info.GetEmail(), signin::ConsentLevel::kSignin);
  EXPECT_EQ(notified_eligibility, true);
  ASSERT_TRUE(manager_->AreEntryPointsEligible());

  // 1. Test OnAccountsInCookieUpdated: Set cookies to empty.
  notified_eligibility.reset();
  identity_test_env_adaptor_->identity_test_env()->SetCookieAccounts({});
  EXPECT_EQ(notified_eligibility, false);

  // Restore eligible state.
  notified_eligibility.reset();
  identity_test_env_adaptor_->identity_test_env()->SetCookieAccounts(
      {{.email = std::string(account_info.GetEmail()),
        .gaia_id = account_info.GetGaiaId()}});
  EXPECT_EQ(notified_eligibility, true);

#if !BUILDFLAG(IS_CHROMEOS)
  // 2. Test OnPrimaryAccountChanged: Clear primary account.
  // Skipped on ChromeOS since signin::ClearPrimaryAccount() is not supported
  // without a restart.
  notified_eligibility.reset();
  identity_test_env_adaptor_->identity_test_env()->ClearPrimaryAccount();
  EXPECT_EQ(notified_eligibility, false);

  // Restore eligible state.
  notified_eligibility.reset();
  account_info = identity_test_env_adaptor_->identity_test_env()
                     ->MakePrimaryAccountAvailable(
                         "test@example.com", signin::ConsentLevel::kSignin);
  identity_test_env_adaptor_->identity_test_env()->SetCookieAccounts(
      {{.email = std::string(account_info.GetEmail()),
        .gaia_id = account_info.GetGaiaId()}});
  EXPECT_EQ(notified_eligibility, true);
#endif

  // 3. Test OnRefreshTokenUpdatedForAccount:
  // Change IsSignedIn expectation to false to simulate invalid credentials.
  notified_eligibility.reset();
  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(false));
  identity_test_env_adaptor_->identity_test_env()
      ->SetInvalidRefreshTokenForPrimaryAccount();
  EXPECT_EQ(notified_eligibility, false);

  // Restore.
  notified_eligibility.reset();
  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(true));
  identity_test_env_adaptor_->identity_test_env()
      ->SetRefreshTokenForPrimaryAccount();
  EXPECT_EQ(notified_eligibility, true);

  // 4. Test OnRefreshTokenRemovedForAccount:
  notified_eligibility.reset();
  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(false));
  identity_test_env_adaptor_->identity_test_env()
      ->RemoveRefreshTokenForPrimaryAccount();
  EXPECT_EQ(notified_eligibility, false);

  // Restore.
  notified_eligibility.reset();
  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(true));
  identity_test_env_adaptor_->identity_test_env()
      ->SetRefreshTokenForPrimaryAccount();
  EXPECT_EQ(notified_eligibility, true);

  // 5. Test OnErrorStateOfRefreshTokenUpdatedForAccount:
  notified_eligibility.reset();
  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(false));
  identity_test_env_adaptor_->identity_test_env()
      ->UpdatePersistentErrorOfRefreshTokenForAccount(
          account_info.GetAccountId(),
          GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
              GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));
  EXPECT_EQ(notified_eligibility, false);
}

TEST_F(EntryPointEligibilityManagerTest, IsPinningEligible_True) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::kEnableContextualTasksPinButtonInToolbar);

  auto account_info =
      identity_test_env_adaptor_->identity_test_env()->MakeAccountAvailable(
          "test@example.com");
  identity_test_env_adaptor_->identity_test_env()->SetCookieAccounts(
      {{.email = std::string(account_info.GetEmail()),
        .gaia_id = account_info.GetGaiaId()}});
  identity_test_env_adaptor_->identity_test_env()->SetPrimaryAccount(
      account_info.GetEmail(), signin::ConsentLevel::kSignin);

  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(true));

  profile_->GetPrefs()->SetInteger(omnibox::kAIModeSettings, 0);  // Allowed

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  InitializeManager();

  EXPECT_TRUE(EntryPointEligibilityManager::IsPinningEligible(profile_.get()));
}

TEST_F(EntryPointEligibilityManagerTest, IsPinningEligible_True_SignedOut) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {
          contextual_tasks::kEnableContextualTasksPinButtonInToolbar,
#if BUILDFLAG(IS_ANDROID)
          contextual_tasks::kAllowSignedOutUserInDesktopAndroid,
#endif
      },
      /*disabled_features=*/{});

  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(false));

  profile_->GetPrefs()->SetInteger(omnibox::kAIModeSettings, 0);  // Allowed

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  InitializeManager();

  EXPECT_FALSE(EntryPointEligibilityManager::IsEligible(profile_.get()));
  EXPECT_TRUE(EntryPointEligibilityManager::IsPinningEligible(profile_.get()));
}

TEST_F(EntryPointEligibilityManagerTest,
       IsPinningEligible_True_ForceEntryPointEligibility) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{contextual_tasks::
                                kEnableContextualTasksPinButtonInToolbar,
                            contextual_tasks::
                                kContextualTasksForceEntryPointEligibility},
      /*disabled_features=*/{});

  InitializeManager();

  EXPECT_TRUE(EntryPointEligibilityManager::IsPinningEligible(profile_.get()));
}

TEST_F(EntryPointEligibilityManagerTest,
       IsPinningEligible_False_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      contextual_tasks::kEnableContextualTasksPinButtonInToolbar);

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  InitializeManager();

  EXPECT_FALSE(EntryPointEligibilityManager::IsPinningEligible(profile_.get()));
}

TEST_F(EntryPointEligibilityManagerTest,
       IsPinningEligible_False_NullProfile) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::kEnableContextualTasksPinButtonInToolbar);

  EXPECT_FALSE(EntryPointEligibilityManager::IsPinningEligible(nullptr));
}

TEST_F(EntryPointEligibilityManagerTest,
       IsPinningEligible_False_NotAimEligible) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::kEnableContextualTasksPinButtonInToolbar);

  EXPECT_CALL(*mock_aim_service_, IsAimEligible())
      .WillRepeatedly(testing::Return(false));
  ON_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillByDefault(testing::Return(true));

  InitializeManager();

  EXPECT_FALSE(EntryPointEligibilityManager::IsPinningEligible(profile_.get()));
}

TEST_F(EntryPointEligibilityManagerTest,
       IsPinningEligible_False_NotFuseboxEligible) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::kEnableContextualTasksPinButtonInToolbar);

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(false));

  InitializeManager();

  EXPECT_FALSE(EntryPointEligibilityManager::IsPinningEligible(profile_.get()));
}

TEST_F(EntryPointEligibilityManagerTest,
       IsPinningEligible_False_NotEligible) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::kEnableContextualTasksPinButtonInToolbar);

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  mock_ui_service_->GetFakeEligibilityManager()->SetEligibilityOverride(false);

  InitializeManager();

  EXPECT_FALSE(EntryPointEligibilityManager::IsEligible(profile_.get()));
  EXPECT_FALSE(EntryPointEligibilityManager::IsPinningEligible(profile_.get()));
}

TEST_F(EntryPointEligibilityManagerTest,
       IsPinningEligible_False_Incognito) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {
          contextual_tasks::kEnableContextualTasksPinButtonInToolbar,
#if BUILDFLAG(IS_ANDROID)
          contextual_tasks::kAllowSignedOutUserInDesktopAndroid,
#endif
      },
      /*disabled_features=*/{});

  TestingProfile::Builder otr_builder;
  otr_builder.AddTestingFactory(
      ContextualTasksServiceFactory::GetInstance(),
      base::BindRepeating(
          &EntryPointEligibilityManagerTest::CreateMockContextualTasksService,
          base::Unretained(this)));
  otr_builder.AddTestingFactory(
      ContextualTasksUiServiceFactory::GetInstance(),
      base::BindRepeating(
          &EntryPointEligibilityManagerTest::CreateMockUiService,
          base::Unretained(this)));
  otr_builder.AddTestingFactory(
      AimEligibilityServiceFactory::GetInstance(),
      base::BindRepeating(
          &EntryPointEligibilityManagerTest::CreateMockAimEligibilityService,
          base::Unretained(this)));
  TestingProfile* otr_profile = otr_builder.BuildIncognito(profile_.get());

  ContextualTasksServiceFactory::GetForProfile(otr_profile);
  ContextualTasksUiServiceFactory::GetForBrowserContext(otr_profile);
  AimEligibilityServiceFactory::GetForProfile(otr_profile);
  ON_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillByDefault(testing::Return(true));

  ASSERT_TRUE(ContextualTasksEligibilityManager::GetForProfile(otr_profile)
                  ->IsSidePanelAvailable());
  EXPECT_FALSE(EntryPointEligibilityManager::IsPinningEligible(otr_profile));
}

TEST_F(EntryPointEligibilityManagerTest, CanPinOrUnpin_True) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {
          contextual_tasks::kEnableContextualTasksPinButtonInToolbar,
#if BUILDFLAG(IS_ANDROID)
          contextual_tasks::kAllowSignedOutUserInDesktopAndroid,
#endif
      },
      /*disabled_features=*/{});

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  InitializeManager();

  EXPECT_TRUE(EntryPointEligibilityManager::CanPinOrUnpin(profile_.get()));
}

TEST_F(EntryPointEligibilityManagerTest, CanPinOrUnpin_False_NullProfile) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::kEnableContextualTasksPinButtonInToolbar);

  EXPECT_FALSE(EntryPointEligibilityManager::CanPinOrUnpin(nullptr));
}

TEST_F(EntryPointEligibilityManagerTest,
       CanPinOrUnpin_False_NotPinningEligible) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      contextual_tasks::kEnableContextualTasksPinButtonInToolbar);

  InitializeManager();

  EXPECT_FALSE(EntryPointEligibilityManager::CanPinOrUnpin(profile_.get()));
}

// `kContextualTasksForceEntryPointEligibility` makes `IsPinningEligible()`
// return true so that these tests isolate the regular-profile requirement in
// `CanPinOrUnpin()`.
TEST_F(EntryPointEligibilityManagerTest, CanPinOrUnpin_False_Incognito) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {contextual_tasks::kEnableContextualTasksPinButtonInToolbar,
       contextual_tasks::kContextualTasksForceEntryPointEligibility},
      /*disabled_features=*/{});

  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(EntryPointEligibilityManager::IsPinningEligible(otr_profile));

  EXPECT_FALSE(EntryPointEligibilityManager::CanPinOrUnpin(otr_profile));
}

TEST_F(EntryPointEligibilityManagerTest, CanPinOrUnpin_False_Guest) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {contextual_tasks::kEnableContextualTasksPinButtonInToolbar,
       contextual_tasks::kContextualTasksForceEntryPointEligibility},
      /*disabled_features=*/{});

  TestingProfile::Builder guest_builder;
  guest_builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest_profile = guest_builder.Build();
  Profile* guest_otr_profile =
      guest_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(guest_otr_profile->IsGuestSession());
  ASSERT_TRUE(
      EntryPointEligibilityManager::IsPinningEligible(guest_otr_profile));

  EXPECT_FALSE(EntryPointEligibilityManager::CanPinOrUnpin(guest_otr_profile));
}

TEST_F(EntryPointEligibilityManagerTest,
       NotifyEntryPointEligibilityChanged_AimEligibilityChange) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::kEnableContextualTasksPinButtonInToolbar);

  auto account_info =
      identity_test_env_adaptor_->identity_test_env()->MakeAccountAvailable(
          "test@example.com");
  identity_test_env_adaptor_->identity_test_env()->SetCookieAccounts(
      {{.email = std::string(account_info.GetEmail()),
        .gaia_id = account_info.GetGaiaId()}});
  identity_test_env_adaptor_->identity_test_env()->SetPrimaryAccount(
      account_info.GetEmail(), signin::ConsentLevel::kSignin);

  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(true));

  profile_->GetPrefs()->SetInteger(omnibox::kAIModeSettings, 0);  // Allowed

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  base::RepeatingClosure aim_callback;
  EXPECT_CALL(*mock_aim_service_, RegisterEligibilityChangedCallback(_))
      .WillRepeatedly([&](base::RepeatingClosure cb) {
        aim_callback = std::move(cb);
        return base::CallbackListSubscription();
      });

  InitializeManager();
  ASSERT_TRUE(EntryPointEligibilityManager::IsPinningEligible(profile_.get()));

  std::optional<bool> notified_eligibility;
  auto subscription = manager_->RegisterOnEntryPointEligibilityChanged(
      base::BindLambdaForTesting(
          [&](bool eligible) { notified_eligibility = eligible; }));

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(false));
  ASSERT_TRUE(aim_callback);
  aim_callback.Run();

  EXPECT_TRUE(notified_eligibility.has_value());
}

TEST_F(EntryPointEligibilityManagerTest,
       IsPinningEligible_False_ContextSharingDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::kEnableContextualTasksPinButtonInToolbar);

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  InitializeManager();

  EXPECT_FALSE(EntryPointEligibilityManager::IsPinningEligible(profile_.get()));
}

TEST_F(EntryPointEligibilityManagerTest,
       NotifyEntryPointEligibilityChanged_ContextSharingSettingsChange) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {
          contextual_tasks::kEnableContextualTasksPinButtonInToolbar,
#if BUILDFLAG(IS_ANDROID)
          contextual_tasks::kAllowSignedOutUserInDesktopAndroid,
#endif
      },
      /*disabled_features=*/{});

  EXPECT_CALL(*mock_ui_service_, IsSignedInToBrowserWithValidCredentials())
      .WillRepeatedly(Return(false));
  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  InitializeManager();
  ASSERT_FALSE(EntryPointEligibilityManager::IsEligible(profile_.get()));
  ASSERT_TRUE(EntryPointEligibilityManager::IsPinningEligible(profile_.get()));

  std::optional<bool> notified_eligibility;
  auto subscription = manager_->RegisterOnEntryPointEligibilityChanged(
      base::BindLambdaForTesting(
          [&](bool eligible) { notified_eligibility = eligible; }));

  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  EXPECT_TRUE(notified_eligibility.has_value());
  EXPECT_FALSE(EntryPointEligibilityManager::IsPinningEligible(profile_.get()));
}

}  // namespace contextual_tasks
