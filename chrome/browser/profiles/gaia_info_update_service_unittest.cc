// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/gaia_info_update_service.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_downloader.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/signin/test_signin_client_builder.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "components/profile_metrics/state.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "components/sync_preferences/pref_service_syncable.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_unittest_util.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/glic_pref_names.h"       // nogncheck
#include "chrome/browser/glic/public/glic_enabling.h"  // nogncheck
#include "chrome/browser/glic/test_support/glic_test_environment.h"  // nogncheck
#include "chrome/browser/glic/test_support/glic_test_util.h"  // nogncheck
#endif

using ::testing::Return;

namespace {

AccountInfo GetValidAccountInfo(std::string_view email,
                                const GaiaId& gaia_id,
                                std::string_view given_name,
                                std::string_view full_name,
                                std::string_view hosted_domain) {
  AccountInfo account_info =
      AccountInfo::Builder(gaia_id, email)
          .SetAccountId(CoreAccountId::FromGaiaId(gaia_id))
          .SetGivenName(given_name)
          .SetFullName(full_name)
          .SetHostedDomain(hosted_domain)
          .SetAvatarUrl("https://example.com")
          .Build();
  AccountCapabilitiesTestMutator(&account_info)
      .set_is_subject_to_enterprise_features(!hosted_domain.empty());
  return account_info;
}

}  // namespace

class GAIAInfoUpdateServiceTest : public testing::Test {
 protected:
  GAIAInfoUpdateServiceTest() {
    SigninPrefs::RegisterProfilePrefs(pref_service_.registry());
  }

  GAIAInfoUpdateServiceTest(const GAIAInfoUpdateServiceTest&) = delete;
  GAIAInfoUpdateServiceTest& operator=(const GAIAInfoUpdateServiceTest&) =
      delete;

  ~GAIAInfoUpdateServiceTest() override = default;

  void SetUp() override {
    testing::Test::SetUp();
    testing_profile_manager_ =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);
    RecreateGAIAInfoUpdateService();
  }

  void RecreateGAIAInfoUpdateService() {
    if (service_) {
      service_->Shutdown();
    }

    service_ = std::make_unique<GAIAInfoUpdateService>(
        profile(), identity_manager(),
        testing_profile_manager_->profile_attributes_storage(), pref_service_,
        profile()->GetPath());
  }

  void ClearGAIAInfoUpdateService() {
    CHECK(service_);
    service_->Shutdown();
    service_.reset();
  }

  void TearDown() override {
    if (service_) {
      ClearGAIAInfoUpdateService();
    }

    profile_ = nullptr;

    testing_profile_manager_ = nullptr;
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
  }

  TestingProfile* profile() {
    if (!profile_) {
      CreateProfile("Person 1");
    }
    return profile_.get();
  }

  signin::IdentityManager* identity_manager() {
    return IdentityManagerFactory::GetForProfile(profile());
  }

  ProfileAttributesStorage* storage() {
    return testing_profile_manager_->profile_attributes_storage();
  }

  network::TestURLLoaderFactory* test_url_loader_factory() {
    return &test_url_loader_factory_;
  }

  GAIAInfoUpdateService* service() { return service_.get(); }

  void CreateProfile(const std::string& name) {
    profile_ = testing_profile_manager_->CreateTestingProfile(
        name, std::unique_ptr<sync_preferences::PrefServiceSyncable>(),
        base::UTF8ToUTF16(name), 0,
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
                {TestingProfile::TestingFactory{
                    ChromeSigninClientFactory::GetInstance(),
                    base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                        test_url_loader_factory())}}));
  }

  bool HasAccountPrefs(const GaiaId& gaia_id) {
    return SigninPrefs(pref_service_).HasAccountPrefs(gaia_id);
  }

  void InitializeAccountPref(const GaiaId& gaia_id) {
    // Set any pref value to create the pref container.
    SigninPrefs(pref_service_)
        .SetChromeSigninInterceptionUserChoice(gaia_id,
                                               ChromeSigninUserChoice::kSignin);
  }
#if !BUILDFLAG(IS_ANDROID)
  glic::GlicUnitTestEnvironment glic_test_env_;
#endif
  content::BrowserTaskEnvironment task_environment_;
  raw_ptr<TestingProfileManager> testing_profile_manager_ = nullptr;
  raw_ptr<TestingProfile> profile_ = nullptr;
  sync_preferences::TestingPrefServiceSyncable pref_service_;
  std::unique_ptr<GAIAInfoUpdateService> service_;
  network::TestURLLoaderFactory test_url_loader_factory_;
};

TEST_F(GAIAInfoUpdateServiceTest, LogInLogOut) {
  AccountInfo info =
      signin::MakeAccountAvailable(identity_manager(), "pat@example.com");
  base::RunLoop().RunUntilIdle();
  signin::SetPrimaryAccount(identity_manager(), info.GetEmail(),
                            signin::ConsentLevel::kSignin);
  info = GetValidAccountInfo(info.GetEmail(), info.GetGaiaId(), "Pat",
                             "Pat Foo", "");
  signin::UpdateAccountInfoForAccount(identity_manager(), info);
  base::RunLoop().RunUntilIdle();

  ASSERT_EQ(1u, storage()->GetNumberOfProfiles());
  ProfileAttributesEntry* entry = storage()->GetAllProfilesAttributes().front();
  EXPECT_EQ(entry->GetGAIAGivenName(), u"Pat");
  EXPECT_EQ(entry->GetGAIAName(), u"Pat Foo");
  EXPECT_EQ(entry->GetHostedDomain(), "");
  EXPECT_EQ(entry->GetIsManaged(), signin::Tribool::kFalse);

  gfx::Image gaia_picture = gfx::test::CreateImage(256, 256);
  signin::SimulateAccountImageFetch(identity_manager(), info.GetAccountId(),
                                    "GAIA_IMAGE_URL_WITH_SIZE", gaia_picture);
  // Set a fake picture URL.
  EXPECT_TRUE(gfx::test::AreImagesEqual(gaia_picture, entry->GetAvatarIcon()));
  // Log out.
  signin::ClearPrimaryAccount(identity_manager());
  // Verify that the GAIA name and picture, and picture URL are unset.
  EXPECT_TRUE(entry->GetGAIAGivenName().empty());
  EXPECT_TRUE(entry->GetGAIAName().empty());
  EXPECT_EQ(nullptr, entry->GetGAIAPicture());
  EXPECT_FALSE(entry->GetHostedDomain().has_value());
  EXPECT_EQ(entry->GetIsManaged(), signin::Tribool::kFalse);
}

TEST_F(GAIAInfoUpdateServiceTest, UpdatePrimaryAccountWithPartialMetadata) {
  AccountInfo info =
      signin::MakeAccountAvailable(identity_manager(), "pat@example.com");
  signin::SetPrimaryAccount(identity_manager(), info.GetEmail(),
                            signin::ConsentLevel::kSignin);

  ASSERT_EQ(1u, storage()->GetNumberOfProfiles());
  ProfileAttributesEntry* entry = storage()->GetAllProfilesAttributes().front();

  // Pre-populate persisted fields (including a GAIA picture) for the same
  // account to verify that partial updates with unknown fields do not
  // overwrite existing attributes.
  gfx::Image persisted_picture = gfx::test::CreateImage(100, 50);
  entry->SetGAIAName(u"Persisted Name");
  entry->SetGAIAGivenName(u"Persisted");
  entry->SetHostedDomain("persisted.example.com");
  entry->SetIsManaged(signin::Tribool::kTrue);
  entry->SetGAIAPicture("PERSISTED_URL", persisted_picture);

  // An update with all persisted GAIA attributes unknown (only `locale` set)
  // leaves every already-persisted field intact.
  AccountInfo unrelated_update =
      AccountInfo::Builder(info).SetLocale("en").Build();
  ASSERT_FALSE(unrelated_update.IsValid());
  signin::UpdateAccountInfoForAccount(identity_manager(), unrelated_update);

  EXPECT_EQ(entry->GetGAIAName(), u"Persisted Name");
  EXPECT_EQ(entry->GetGAIAGivenName(), u"Persisted");
  EXPECT_EQ(entry->GetHostedDomain(), "persisted.example.com");
  EXPECT_EQ(entry->GetIsManaged(), signin::Tribool::kTrue);
  ASSERT_NE(entry->GetGAIAPicture(), nullptr);
  EXPECT_TRUE(
      gfx::test::AreImagesEqual(persisted_picture, *entry->GetGAIAPicture()));

  // Updating a subset of metadata fields without an avatar image (and missing
  // `given_name` so `!IsValid()`) updates only the available fields and keeps
  // the persisted GAIA picture and given name intact.
  AccountInfo partial_update = AccountInfo::Builder(info)
                                   .SetFullName("Pat Foo")
                                   .SetHostedDomain(std::string())
                                   .Build();
  ASSERT_FALSE(partial_update.IsValid());
  signin::UpdateAccountInfoForAccount(identity_manager(), partial_update);

  EXPECT_EQ(entry->GetGAIAName(), u"Pat Foo");
  EXPECT_EQ(entry->GetGAIAGivenName(), u"Persisted");
  EXPECT_EQ(entry->GetHostedDomain(), "");
  EXPECT_EQ(entry->GetIsManaged(), signin::Tribool::kFalse);
  ASSERT_NE(entry->GetGAIAPicture(), nullptr);
  EXPECT_TRUE(
      gfx::test::AreImagesEqual(persisted_picture, *entry->GetGAIAPicture()));
}

TEST_F(GAIAInfoUpdateServiceTest,
       UpdatePrimaryAccountAvatarWithPartialAccountInfo) {
  AccountInfo info =
      signin::MakeAccountAvailable(identity_manager(), "pat@example.com");
  signin::SetPrimaryAccount(identity_manager(), info.GetEmail(),
                            signin::ConsentLevel::kSignin);

  ASSERT_EQ(1u, storage()->GetNumberOfProfiles());
  ProfileAttributesEntry* entry = storage()->GetAllProfilesAttributes().front();

  // Fetching an avatar image on an incomplete `AccountInfo` persists the GAIA
  // picture even when `!IsValid()`.
  gfx::Image gaia_picture = gfx::test::CreateImage(256, 256);
  signin::SimulateAccountImageFetch(identity_manager(), info.GetAccountId(),
                                    "GAIA_IMAGE_URL_WITH_SIZE", gaia_picture);
  ASSERT_FALSE(identity_manager()
                   ->FindExtendedAccountInfoByAccountId(info.GetAccountId())
                   .IsValid());
  ASSERT_NE(entry->GetGAIAPicture(), nullptr);
  EXPECT_TRUE(
      gfx::test::AreImagesEqual(gaia_picture, *entry->GetGAIAPicture()));

  // Explicitly setting an empty avatar URL clears the GAIA picture even when
  // `AccountInfo::IsValid()` is still false.
  AccountInfo no_picture_update =
      AccountInfo::Builder(info).SetAvatarUrl(std::string()).Build();
  ASSERT_FALSE(no_picture_update.IsValid());
  signin::UpdateAccountInfoForAccount(identity_manager(), no_picture_update);

  EXPECT_EQ(entry->GetGAIAPicture(), nullptr);
}

TEST_F(GAIAInfoUpdateServiceTest,
       PartialUpdateClearsStaleAttributesOnGaiaIdMismatch) {
  AccountInfo info =
      signin::MakeAccountAvailable(identity_manager(), "pat@example.com");
  signin::SetPrimaryAccount(identity_manager(), info.GetEmail(),
                            signin::ConsentLevel::kSignin);

  ASSERT_EQ(1u, storage()->GetNumberOfProfiles());
  ProfileAttributesEntry* entry = storage()->GetAllProfilesAttributes().front();

  // Simulate Local State still holding attributes for a different Gaia ID when
  // GAIAInfoUpdateService initializes.
  entry->SetAuthInfo(GaiaId("stale_gaia_id"), u"stale@example.com",
                     /*is_consented_primary_account=*/false);
  entry->SetGAIAName(u"Stale Name");
  entry->SetGAIAGivenName(u"Stale");
  entry->SetHostedDomain("stale.example.com");
  entry->SetIsManaged(signin::Tribool::kTrue);
  RecreateGAIAInfoUpdateService();

  // A partial update (image only, `!IsValid()`) for the primary account must
  // clear the stale account's attributes before persisting the new image.
  gfx::Image gaia_picture = gfx::test::CreateImage(256, 256);
  signin::SimulateAccountImageFetch(identity_manager(), info.GetAccountId(),
                                    "GAIA_IMAGE_URL_WITH_SIZE", gaia_picture);

  ASSERT_NE(entry->GetGAIAPicture(), nullptr);
  EXPECT_TRUE(
      gfx::test::AreImagesEqual(gaia_picture, *entry->GetGAIAPicture()));
  EXPECT_TRUE(entry->GetGAIAName().empty());
  EXPECT_TRUE(entry->GetGAIAGivenName().empty());
  EXPECT_FALSE(entry->GetHostedDomain().has_value());
  EXPECT_EQ(entry->GetIsManaged(), signin::Tribool::kFalse);
}

TEST_F(GAIAInfoUpdateServiceTest, ClearGaiaInfoOnStartup) {
  // Simulate a state where the profile entry has GAIA related information
  // when there is not primary account set.
  ASSERT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(1u, storage()->GetNumberOfProfiles());
  ProfileAttributesEntry* entry = storage()->GetAllProfilesAttributes().front();
  entry->SetGAIAName(u"foo");
  entry->SetGAIAGivenName(u"Pat Foo");
  gfx::Image gaia_picture = gfx::test::CreateImage(256, 256);
  entry->SetGAIAPicture("GAIA_IMAGE_URL_WITH_SIZE", gaia_picture);
  entry->SetHostedDomain(std::string());
  entry->SetIsManaged(signin::Tribool::kFalse);

  // Verify that creating the GAIAInfoUpdateService resets the GAIA related
  // profile attributes if the profile no longer has a primary account and that
  // the profile info cache observer wass notified about profile name and
  // avatar changes.
  RecreateGAIAInfoUpdateService();

  EXPECT_TRUE(entry->GetGAIAName().empty());
  EXPECT_TRUE(entry->GetGAIAGivenName().empty());
  EXPECT_FALSE(entry->GetGAIAPicture());
  EXPECT_FALSE(entry->GetHostedDomain().has_value());
  EXPECT_EQ(entry->GetIsManaged(), signin::Tribool::kFalse);
}

TEST_F(GAIAInfoUpdateServiceTest,
       SigninPrefsWithSignedInAccountAndSecondaryAccount) {
  base::HistogramTester histogram_tester;
  const GaiaId primary_gaia_id("primary_gaia_id");
  ASSERT_FALSE(HasAccountPrefs(primary_gaia_id));

  AccountInfo primary_info = signin::MakeAccountAvailable(
      identity_manager(),
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .AsPrimary(signin::ConsentLevel::kSignin)
          .WithGaiaId(primary_gaia_id)
          .WithCookie()
          .Build("primary@example.com"));
  ASSERT_EQ(primary_gaia_id, primary_info.GetGaiaId());
  InitializeAccountPref(primary_gaia_id);
  EXPECT_TRUE(HasAccountPrefs(primary_gaia_id));

  // Add a secondary account.
  const GaiaId secondary_gaia_id("secondary_gaia_id");
  ASSERT_FALSE(HasAccountPrefs(secondary_gaia_id));
  AccountInfo secondary_info = signin::MakeAccountAvailable(
      identity_manager(),
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .WithGaiaId(secondary_gaia_id)
          .WithCookie()
          .Build("secondary@gmail.com"));
  ASSERT_EQ(secondary_gaia_id, secondary_info.GetGaiaId());
  InitializeAccountPref(secondary_gaia_id);
  EXPECT_TRUE(HasAccountPrefs(secondary_gaia_id));

  // Set the accounts as signed out.
  signin::SetCookieAccounts(
      identity_manager(), test_url_loader_factory(),
      {{std::string(primary_info.GetEmail()), primary_info.GetGaiaId(),
        /*signed_out=*/true},
       {std::string(secondary_info.GetEmail()), secondary_info.GetGaiaId(),
        /*signed_out=*/true}});
  // Prefs should remain as the cookies are not cleared yet.
  EXPECT_TRUE(HasAccountPrefs(primary_gaia_id));
  EXPECT_TRUE(HasAccountPrefs(secondary_gaia_id));

  // Clear all cookies.
  signin::SetCookieAccounts(identity_manager(), test_url_loader_factory(), {});
  ASSERT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  // Primary account prefs should remain since the account is still signed in.
  EXPECT_TRUE(HasAccountPrefs(primary_gaia_id));
  // The secondary account still has a refresh token, so its prefs are kept
  // until its refresh token is removed.
  EXPECT_TRUE(HasAccountPrefs(secondary_gaia_id));
  signin::RemoveRefreshTokenForAccount(identity_manager(),
                                       secondary_info.GetAccountId());
  // Secondary account prefs should be cleared.
  EXPECT_FALSE(HasAccountPrefs(secondary_gaia_id));

  histogram_tester.ExpectUniqueSample("Signin.AccountPref.RemovedCount",
                                      /*sample=*/1,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountPref.RemovedCount.SignedIn",
      /*sample=*/1,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount("Signin.AccountPref.RemovedCount.SignedOut",
                                    /*expected_count=*/0);

  // Clearing primary account should now clear the account prefs as well
  // since the cookie is already cleared.
  signin::ClearPrimaryAccount(identity_manager());
  EXPECT_FALSE(HasAccountPrefs(primary_gaia_id));

  histogram_tester.ExpectUniqueSample("Signin.AccountPref.RemovedCount",
                                      /*sample=*/1,
                                      /*expected_bucket_count=*/2);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountPref.RemovedCount.SignedIn",
      /*sample=*/1,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountPref.RemovedCount.SignedOut",
      /*sample=*/1,
      /*expected_bucket_count=*/1);
}

TEST_F(GAIAInfoUpdateServiceTest, SigninPrefsWithSignedInWebOnly) {
  const GaiaId gaia_id("gaia_id");
  ASSERT_FALSE(HasAccountPrefs(gaia_id));
  AccountInfo info = signin::MakeAccountAvailable(
      identity_manager(),
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .WithGaiaId(gaia_id)
          .WithCookie()
          .Build("test@gmail.com"));
  ASSERT_EQ(gaia_id, info.GetGaiaId());
  ASSERT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  InitializeAccountPref(gaia_id);
  EXPECT_TRUE(HasAccountPrefs(gaia_id));

  // Web sign out keeps the prefs.
  signin::SetCookieAccounts(
      identity_manager(), test_url_loader_factory(),
      {{std::string(info.GetEmail()), info.GetGaiaId(), /*signed_out=*/true}});
  EXPECT_TRUE(HasAccountPrefs(gaia_id));

  // Clearing the cookie keeps the prefs, since the account still has a refresh
  // token.
  signin::SetCookieAccounts(identity_manager(), test_url_loader_factory(), {});
  EXPECT_TRUE(HasAccountPrefs(gaia_id));

  // Removing the refresh token removes the prefs.
  signin::RemoveRefreshTokenForAccount(identity_manager(), info.GetAccountId());
  EXPECT_FALSE(HasAccountPrefs(gaia_id));
}

TEST_F(GAIAInfoUpdateServiceTest, SigninPrefsWithGaiaIdNotInChrome) {
  // Use an account in Chrome.
  const GaiaId gaia_id("gaia_id");
  ASSERT_FALSE(HasAccountPrefs(gaia_id));
  AccountInfo info = signin::MakeAccountAvailable(
      identity_manager(),
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .WithGaiaId(gaia_id)
          .WithCookie()
          .Build("test@gmail.com"));
  ASSERT_EQ(gaia_id, info.GetGaiaId());
  ASSERT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  InitializeAccountPref(gaia_id);
  ASSERT_TRUE(HasAccountPrefs(gaia_id));

  // Use an account that is not in Chrome.
  const GaiaId gaia_id_not_in_chrome("gaia_id_not_in_chrome");
  ASSERT_FALSE(HasAccountPrefs(gaia_id_not_in_chrome));

  // This is possible even if the account is not in Chrome.
  InitializeAccountPref(gaia_id_not_in_chrome);
  EXPECT_TRUE(HasAccountPrefs(gaia_id_not_in_chrome));

  // Refreshing the cookie jar should remove the account not in Chrome.
  signin::TriggerListAccount(identity_manager(), test_url_loader_factory());

  // Prefs for the Account in Chrome remains, not for the account not in Chrome.
  EXPECT_TRUE(HasAccountPrefs(gaia_id));
  EXPECT_FALSE(HasAccountPrefs(gaia_id_not_in_chrome));
}

// Signing out while keeping the tokens (e.g. on Android, the accounts on the
// device are kept) keeps the prefs of accounts with refresh tokens until their
// refresh tokens are removed.
TEST_F(GAIAInfoUpdateServiceTest, SigninPrefsKeptOnSignoutForAccountWithToken) {
  base::HistogramTester histogram_tester;
  const GaiaId gaia_id("gaia_id");
  AccountInfo info = signin::MakeAccountAvailable(
      identity_manager(),
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .AsPrimary(signin::ConsentLevel::kSignin)
          .WithGaiaId(gaia_id)
          .WithCookie()
          .Build("test@gmail.com"));
  ASSERT_EQ(gaia_id, info.GetGaiaId());
  InitializeAccountPref(gaia_id);
  ASSERT_TRUE(HasAccountPrefs(gaia_id));

  // Sign out but keep the tokens (like on Android), and clear the cookies.
  ASSERT_TRUE(identity_manager()
                  ->GetPrimaryAccountMutator()
                  ->RemovePrimaryAccountButKeepTokens(
                      signin_metrics::ProfileSignout::kTest));
  signin::SetCookieAccounts(identity_manager(), test_url_loader_factory(), {});
  ASSERT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_TRUE(
      identity_manager()->HasAccountWithRefreshToken(info.GetAccountId()));

  // The prefs are kept since the account still has a refresh token.
  EXPECT_TRUE(HasAccountPrefs(gaia_id));
  histogram_tester.ExpectTotalCount("Signin.AccountPref.RemovedCount",
                                    /*expected_count=*/0);

  // Removing the refresh token removes the prefs.
  signin::RemoveRefreshTokenForAccount(identity_manager(), info.GetAccountId());
  EXPECT_FALSE(HasAccountPrefs(gaia_id));
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountPref.RemovedCount.SignedOut",
      /*sample=*/1,
      /*expected_bucket_count=*/1);
}

// Prefs should not be removed until the refresh tokens are loaded.
TEST_F(GAIAInfoUpdateServiceTest,
       SigninPrefsNotRemovedBeforeRefreshTokensLoaded) {
  IdentityTestEnvironmentProfileAdaptor adaptor(profile());
  adaptor.identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();
  ASSERT_FALSE(identity_manager()->AreRefreshTokensLoaded());

  const GaiaId gaia_id("gaia_id");
  InitializeAccountPref(gaia_id);
  ASSERT_TRUE(HasAccountPrefs(gaia_id));

  // A fresh cookie jar without the account does not remove the prefs, since the
  // account may still have a refresh token.
  signin::SetCookieAccounts(identity_manager(), test_url_loader_factory(), {});
  EXPECT_TRUE(HasAccountPrefs(gaia_id));

  // Once the refresh tokens are loaded, the prefs are removed since the account
  // has no refresh token.
  adaptor.identity_test_env()->ReloadAccountsFromDisk();
  ASSERT_TRUE(identity_manager()->AreRefreshTokensLoaded());
  EXPECT_FALSE(HasAccountPrefs(gaia_id));
}

TEST_F(GAIAInfoUpdateServiceTest,
       AccountSwitchingPromoPairPrefsRemovedOnAccountRemoval) {
  const GaiaId primary_gaia_id("primary_gaia_id");
  const GaiaId secondary_gaia_id("secondary_gaia_id");
  const GaiaId other_gaia_id("other_gaia_id");

  AccountInfo primary_info = signin::MakeAccountAvailable(
      identity_manager(),
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .AsPrimary(signin::ConsentLevel::kSignin)
          .WithGaiaId(primary_gaia_id)
          .WithCookie()
          .Build("primary@example.com"));
  AccountInfo secondary_info = signin::MakeAccountAvailable(
      identity_manager(),
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .WithGaiaId(secondary_gaia_id)
          .WithCookie()
          .Build("secondary@example.com"));
  AccountInfo other_info = signin::MakeAccountAvailable(
      identity_manager(),
      signin::AccountAvailabilityOptionsBuilder(test_url_loader_factory())
          .WithGaiaId(other_gaia_id)
          .WithCookie()
          .Build("other@example.com"));

  SigninPrefs(pref_service_)
      .SetAccountSwitchingPromoSuppressedBySwitch(secondary_gaia_id,
                                                  primary_gaia_id);
  SigninPrefs(pref_service_)
      .SetAccountSwitchingPromoSuppressedBySwitch(other_gaia_id,
                                                  primary_gaia_id);
  ASSERT_TRUE(SigninPrefs(pref_service_)
                  .IsAccountSwitchingPromoSuppressedBySwitch(
                      primary_gaia_id, secondary_gaia_id));
  ASSERT_TRUE(SigninPrefs(pref_service_)
                  .IsAccountSwitchingPromoSuppressedBySwitch(secondary_gaia_id,
                                                             primary_gaia_id));
  ASSERT_TRUE(SigninPrefs(pref_service_)
                  .IsAccountSwitchingPromoSuppressedBySwitch(primary_gaia_id,
                                                             other_gaia_id));

  // Remove `secondary_gaia_id` from cookies and refresh tokens while keeping
  // `primary_gaia_id` and `other_gaia_id`.
  signin::SetCookieAccounts(
      identity_manager(), test_url_loader_factory(),
      {{std::string(primary_info.GetEmail()), primary_info.GetGaiaId(),
        /*signed_out=*/false},
       {std::string(other_info.GetEmail()), other_info.GetGaiaId(),
        /*signed_out=*/false}});
  signin::RemoveRefreshTokenForAccount(identity_manager(),
                                       secondary_info.GetAccountId());

  // Pair state referencing `secondary_gaia_id` is pruned automatically via
  // `SigninPrefs`, while `{primary, other}` remains suppressed.
  EXPECT_FALSE(SigninPrefs(pref_service_)
                   .IsAccountSwitchingPromoSuppressedBySwitch(
                       primary_gaia_id, secondary_gaia_id));
  EXPECT_FALSE(SigninPrefs(pref_service_)
                   .IsAccountSwitchingPromoSuppressedBySwitch(secondary_gaia_id,
                                                              primary_gaia_id));
  EXPECT_TRUE(SigninPrefs(pref_service_)
                  .IsAccountSwitchingPromoSuppressedBySwitch(primary_gaia_id,
                                                             other_gaia_id));

  // Remove `primary_gaia_id` as well: `{primary, other}` is wiped too.
  signin::SetCookieAccounts(
      identity_manager(), test_url_loader_factory(),
      {{std::string(other_info.GetEmail()), other_info.GetGaiaId(),
        /*signed_out=*/false}});
  signin::ClearPrimaryAccount(identity_manager());
  signin::RemoveRefreshTokenForAccount(identity_manager(),
                                       primary_info.GetAccountId());
  EXPECT_FALSE(SigninPrefs(pref_service_)
                   .IsAccountSwitchingPromoSuppressedBySwitch(primary_gaia_id,
                                                              other_gaia_id));
}

#if !BUILDFLAG(IS_ANDROID)
class GAIAInfoUpdateServiceWithGlicEnablingTest
    : public GAIAInfoUpdateServiceTest {
 public:
  GAIAInfoUpdateServiceWithGlicEnablingTest() {
    // Enable kGlic by default for testing.
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {features::kGlic, features::kGlicRollout},
        /*disabled_features=*/{features::kGlicCountryFiltering,
                               features::kGlicLocaleFiltering});

    RegisterGeminiSettingsPrefs(pref_service_.registry());
  }

  // Expects that the primary account is set.
  void MakeProfileGlicEligible() {
    // Make the signed in account eligible.
    AccountInfo primary_account_info =
        identity_manager()->FindExtendedAccountInfo(
            identity_manager()->GetPrimaryAccountInfo(
                signin::ConsentLevel::kSignin));
    CHECK(!primary_account_info.IsEmpty());

    AccountCapabilitiesTestMutator mutator(&primary_account_info);
    glic::SetGlicCapability(mutator, true);

    signin::UpdateAccountInfoForAccount(identity_manager(),
                                        primary_account_info);

    // Enable enterprise policy for glic control
    pref_service_.SetInteger(
        optimization_guide::prefs::kGeminiSettings,
        std::to_underlying(
            optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(GAIAInfoUpdateServiceWithGlicEnablingTest, LogInLogOut) {
  signin::WaitForRefreshTokensLoaded(identity_manager());

  std::string email = "pat@example.com";
  AccountInfo info = signin::MakePrimaryAccountAvailable(
      identity_manager(), email, signin::ConsentLevel::kSignin);
  EXPECT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  info = GetValidAccountInfo(info.GetEmail(), info.GetGaiaId(), "Pat",
                             "Pat Foo", "");
  MakeProfileGlicEligible();
  signin::UpdateAccountInfoForAccount(identity_manager(), info);
  base::RunLoop().RunUntilIdle();

  ASSERT_EQ(1u, storage()->GetNumberOfProfiles());
  ProfileAttributesEntry* entry = storage()->GetAllProfilesAttributes().front();
  EXPECT_EQ(entry->GetGAIAGivenName(), u"Pat");
  EXPECT_EQ(entry->GetGAIAName(), u"Pat Foo");
  EXPECT_EQ(entry->GetHostedDomain(), "");
  EXPECT_EQ(entry->GetIsManaged(), signin::Tribool::kFalse);
  EXPECT_TRUE(entry->IsGlicEligible());

  gfx::Image gaia_picture = gfx::test::CreateImage(256, 256);
  signin::SimulateAccountImageFetch(identity_manager(), info.GetAccountId(),
                                    "GAIA_IMAGE_URL_WITH_SIZE", gaia_picture);
  // Set a fake picture URL.
  EXPECT_TRUE(gfx::test::AreImagesEqual(gaia_picture, entry->GetAvatarIcon()));
  // Log out.
  signin::ClearPrimaryAccount(identity_manager());
  base::RunLoop().RunUntilIdle();

  // Verify that the GAIA name and picture, and picture URL are unset.
  EXPECT_TRUE(entry->GetGAIAGivenName().empty());
  EXPECT_TRUE(entry->GetGAIAName().empty());
  EXPECT_EQ(nullptr, entry->GetGAIAPicture());
  EXPECT_FALSE(entry->GetHostedDomain().has_value());
  EXPECT_EQ(entry->GetIsManaged(), signin::Tribool::kFalse);
  EXPECT_FALSE(entry->IsGlicEligible());
}
#endif
