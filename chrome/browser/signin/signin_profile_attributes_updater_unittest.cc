// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/signin_profile_attributes_updater.h"

#include <utility>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/signin/signin_profile_attributes_updater_factory.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync_preferences/pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include <optional>

#include "chrome/browser/signin/account_switching_metrics.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

namespace {
#if !BUILDFLAG(IS_CHROMEOS)
const char kEmail[] = "example@email.com";

void CheckProfilePrefsReset(PrefService* pref_service,
                            bool expected_using_default_name) {
  EXPECT_TRUE(pref_service->GetBoolean(prefs::kProfileUsingDefaultAvatar));
  EXPECT_FALSE(pref_service->GetBoolean(prefs::kProfileUsingGAIAAvatar));
  EXPECT_EQ(expected_using_default_name,
            pref_service->GetBoolean(prefs::kProfileUsingDefaultName));
}

void CheckProfilePrefsSet(PrefService* pref_service,
                          bool expected_is_using_default_name) {
  EXPECT_FALSE(pref_service->GetBoolean(prefs::kProfileUsingDefaultAvatar));
  EXPECT_TRUE(pref_service->GetBoolean(prefs::kProfileUsingGAIAAvatar));
  EXPECT_EQ(expected_is_using_default_name,
            pref_service->GetBoolean(prefs::kProfileUsingDefaultName));
}

// Set the prefs to nondefault values.
void SetProfilePrefs(PrefService* pref_service) {
  pref_service->SetBoolean(prefs::kProfileUsingDefaultAvatar, false);
  pref_service->SetBoolean(prefs::kProfileUsingGAIAAvatar, true);
  pref_service->SetBoolean(prefs::kProfileUsingDefaultName, false);

  CheckProfilePrefsSet(pref_service, false);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)
}  // namespace

class SigninProfileAttributesUpdaterTest : public testing::Test {
 public:
  SigninProfileAttributesUpdaterTest()
      : profile_manager_(TestingBrowserProcess::GetGlobal()) {}

  // Recreates |signin_profile_attributes_updater_|. Useful for tests that want
  // to set up the updater with specific preconditions.
  void RecreateSigninProfileAttributesUpdater() {
    signin_profile_attributes_updater_ =
        std::make_unique<SigninProfileAttributesUpdater>(
            identity_test_env_.identity_manager(),
            profile_manager_.profile_attributes_storage(), profile_->GetPath(),
            profile_->GetPrefs());
  }

  void SetUp() override {
    testing::Test::SetUp();

    ASSERT_TRUE(profile_manager_.SetUp());
    std::string name = "profile_name";
    // Disable the factory-created updater so
    // `signin_profile_attributes_updater_` (wired to `identity_test_env_`) is
    // the sole updater for `profile_`.
    TestingProfile::TestingFactories factories;
    factories.emplace_back(SigninProfileAttributesUpdaterFactory::GetInstance(),
                           BrowserContextKeyedServiceFactory::TestingFactory());
    profile_ = profile_manager_.CreateTestingProfile(name, /*prefs=*/nullptr,
                                                     base::UTF8ToUTF16(name), 0,
                                                     std::move(factories));

    RecreateSigninProfileAttributesUpdater();
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_;
  raw_ptr<TestingProfile> profile_;
  signin::IdentityTestEnvironment identity_test_env_;
  std::unique_ptr<SigninProfileAttributesUpdater>
      signin_profile_attributes_updater_;
};

#if !BUILDFLAG(IS_CHROMEOS)
// Tests that the browser state info is updated on signin and signout.
// ChromeOS does not support signout.
TEST_F(SigninProfileAttributesUpdaterTest, SigninSignout) {
  ProfileAttributesEntry* entry =
      profile_manager_.profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile_->GetPath());
  ASSERT_NE(entry, nullptr);
  ASSERT_EQ(entry->GetSigninState(), SigninState::kNotSignedIn);
  EXPECT_FALSE(entry->IsSigninRequired());

  // Signin.
  identity_test_env_.MakePrimaryAccountAvailable(kEmail,
                                                 signin::ConsentLevel::kSync);
  EXPECT_TRUE(entry->IsAuthenticated());
  EXPECT_EQ(signin::GetTestGaiaIdForEmail(kEmail), entry->GetGAIAId());
  EXPECT_EQ(kEmail, base::UTF16ToUTF8(entry->GetUserName()));

  // Signout.
  identity_test_env_.ClearPrimaryAccount();
  EXPECT_EQ(entry->GetSigninState(), SigninState::kNotSignedIn);
  EXPECT_FALSE(entry->IsSigninRequired());
}

TEST_F(SigninProfileAttributesUpdaterTest, SigninSignoutResetsProfilePrefs) {
  PrefService* pref_service = profile_->GetPrefs();
  ProfileAttributesEntry* entry =
      profile_manager_.profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile_->GetPath());
  ASSERT_NE(entry, nullptr);

  // Set profile prefs.
  CheckProfilePrefsReset(pref_service, true);
#if !BUILDFLAG(IS_ANDROID)
  SetProfilePrefs(pref_service);

  // Set UPA should reset profile prefs.
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "email1@example.com", signin::ConsentLevel::kSignin);
  EXPECT_FALSE(entry->IsAuthenticated());
  CheckProfilePrefsReset(pref_service, false);
  SetProfilePrefs(pref_service);
  // Signout should reset profile prefs.
  identity_test_env_.ClearPrimaryAccount();
  CheckProfilePrefsReset(pref_service, false);
#endif  // !BUILDFLAG(IS_ANDROID)

  SetProfilePrefs(pref_service);
  // Set primary account should reset profile prefs.
  AccountInfo primary_account = identity_test_env_.MakePrimaryAccountAvailable(
      "primary@example.com", signin::ConsentLevel::kSync);
  CheckProfilePrefsReset(pref_service, false);
  SetProfilePrefs(pref_service);
  // Disabling sync should reset profile prefs.
  identity_test_env_.ClearPrimaryAccount();
  CheckProfilePrefsReset(pref_service, false);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(SigninProfileAttributesUpdaterTest,
       EnablingSyncWithUPAAccountShouldNotResetProfilePrefs) {
  PrefService* pref_service = profile_->GetPrefs();
  ProfileAttributesEntry* entry =
      profile_manager_.profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile_->GetPath());
  ASSERT_NE(entry, nullptr);
  // Set UPA.
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "email1@example.com", signin::ConsentLevel::kSignin);
  EXPECT_FALSE(entry->IsAuthenticated());
  SetProfilePrefs(pref_service);
  // Set primary account to be the same as the UPA.
  // Given it is the same account, profile prefs should keep the same state.
  identity_test_env_.SetPrimaryAccount(account_info.GetEmail(),
                                       signin::ConsentLevel::kSync);
  EXPECT_TRUE(entry->IsAuthenticated());
  CheckProfilePrefsSet(pref_service, false);
  identity_test_env_.ClearPrimaryAccount();
  CheckProfilePrefsReset(pref_service, false);
}
#endif  // !BUILDFLAG(IS_ANDROID)

class SigninProfileAttributesUpdaterWithForceSigninTest
    : public SigninProfileAttributesUpdaterTest {
 public:
  SigninProfileAttributesUpdaterWithForceSigninTest()
      : forced_signin_setter_(true) {}

 private:
  signin_util::ScopedForceSigninSetterForTesting forced_signin_setter_;
};

TEST_F(SigninProfileAttributesUpdaterWithForceSigninTest, IsSigninRequired) {
  ProfileAttributesEntry* entry =
      profile_manager_.profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile_->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_FALSE(entry->IsAuthenticated());
  EXPECT_TRUE(entry->IsSigninRequired());

  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      kEmail, signin::ConsentLevel::kSync);

  EXPECT_TRUE(entry->IsAuthenticated());
  EXPECT_EQ(signin::GetTestGaiaIdForEmail(kEmail), entry->GetGAIAId());
  EXPECT_EQ(kEmail, base::UTF16ToUTF8(entry->GetUserName()));

  identity_test_env_.ClearPrimaryAccount();
  EXPECT_EQ(entry->GetSigninState(), SigninState::kNotSignedIn);
  EXPECT_TRUE(entry->IsSigninRequired());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_F(SigninProfileAttributesUpdaterTest, AccountSwitchingTagStartupRefresh) {
  ProfileAttributesEntry* entry =
      profile_manager_.profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile_->GetPath());
  ASSERT_NE(entry, nullptr);

  // Set up a signed-in account with a tag in `SigninPrefs` before creating the
  // updater (simulating startup on an existing tagged profile).
  signin_profile_attributes_updater_.reset();
  const AccountInfo account_info =
      identity_test_env_.MakePrimaryAccountAvailable(
          kEmail, signin::ConsentLevel::kSignin);
  SigninPrefs(*profile_->GetPrefs())
      .SetAccountSwitchingTag(account_info.GetGaiaId(),
                              SigninPrefs::AccountSwitchingTag::kSwitchedTo,
                              base::Time::Now());
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kNone);

  RecreateSigninProfileAttributesUpdater();
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);

  // Startup on a signed-out profile clears any stale Local State tag.
  signin_profile_attributes_updater_.reset();
  identity_test_env_.ClearPrimaryAccount();
  entry->SetAccountSwitchingTag(
      SigninPrefs::AccountSwitchingTag::kSwitchedFrom);
  RecreateSigninProfileAttributesUpdater();
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kNone);
}

TEST_F(SigninProfileAttributesUpdaterTest,
       AccountSwitchingTagLiveSyncAndSignout) {
  ProfileAttributesEntry* entry =
      profile_manager_.profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile_->GetPath());
  ASSERT_NE(entry, nullptr);
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kNone);

  const GaiaId original_gaia_id =
      identity_test_env_
          .MakePrimaryAccountAvailable("original@example.com",
                                       signin::ConsentLevel::kSignin)
          .GetGaiaId();
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kNone);

  // Live `SigninPrefs` writes immediately refresh `ProfileAttributesEntry`.
  SigninPrefs signin_prefs(*profile_->GetPrefs());
  signin_prefs.SetAccountSwitchingTag(
      original_gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedFrom,
      base::Time::Now());
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kSwitchedFrom);

  signin_prefs.SetAccountSwitchingTag(
      original_gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedBack,
      base::Time::Now());
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kSwitchedBack);

  // Sign-out resets the cached tag to `kNone`; signing back in restores it.
  identity_test_env_.ClearPrimaryAccount();
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kNone);

  identity_test_env_.MakePrimaryAccountAvailable("original@example.com",
                                                 signin::ConsentLevel::kSignin);
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kSwitchedBack);

  // Switching to an untagged third account resets the cached tag to `kNone`.
  identity_test_env_.ClearPrimaryAccount();
  identity_test_env_.MakePrimaryAccountAvailable("other@example.com",
                                                 signin::ConsentLevel::kSignin);
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kNone);

  // Live clearing of tags in `SigninPrefs` immediately resets the cached tag.
  identity_test_env_.ClearPrimaryAccount();
  identity_test_env_.MakePrimaryAccountAvailable("original@example.com",
                                                 signin::ConsentLevel::kSignin);
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kSwitchedBack);
  signin_prefs.ClearAllAccountSwitchingTags();
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kNone);

  // After `Shutdown()`, further `SigninPrefs` writes are no longer observed.
  static_cast<KeyedService*>(signin_profile_attributes_updater_.get())
      ->Shutdown();
  signin_prefs.SetAccountSwitchingTag(
      original_gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedTo,
      base::Time::Now());
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kNone);
}

TEST_F(SigninProfileAttributesUpdaterTest,
       AccountSwitchingTagFollowsMetricsWriters) {
  ProfileAttributesEntry* entry =
      profile_manager_.profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile_->GetPath());
  ASSERT_NE(entry, nullptr);

  const GaiaId original_gaia_id =
      identity_test_env_
          .MakePrimaryAccountAvailable("original@example.com",
                                       signin::ConsentLevel::kSignin)
          .GetGaiaId();
  identity_test_env_.ClearPrimaryAccount();
  const GaiaId target_gaia_id =
      identity_test_env_
          .MakePrimaryAccountAvailable("target@example.com",
                                       signin::ConsentLevel::kSignin)
          .GetGaiaId();

  signin::MarkInProfileAccountSwitch(*profile_->GetPrefs(), original_gaia_id,
                                     target_gaia_id, base::Time::Now());
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);

  // Switching back to the original account updates the tag to `kSwitchedBack`.
  identity_test_env_.ClearPrimaryAccount();
  identity_test_env_.MakePrimaryAccountAvailable("original@example.com",
                                                 signin::ConsentLevel::kSignin);
  signin::OnAccountSwitchingPrimaryAccountSet(*profile_->GetPrefs(),
                                              original_gaia_id, std::nullopt);
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kSwitchedBack);

  // Switching to an unrelated third account clears all tags.
  identity_test_env_.ClearPrimaryAccount();
  const GaiaId other_gaia_id =
      identity_test_env_
          .MakePrimaryAccountAvailable("other@example.com",
                                       signin::ConsentLevel::kSignin)
          .GetGaiaId();
  signin::OnAccountSwitchingPrimaryAccountSet(*profile_->GetPrefs(),
                                              other_gaia_id, std::nullopt);
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kNone);
}
#else
TEST_F(SigninProfileAttributesUpdaterTest,
       AccountSwitchingTagIgnoredWithoutDiceSupport) {
  ProfileAttributesEntry* entry =
      profile_manager_.profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile_->GetPath());
  ASSERT_NE(entry, nullptr);

  // Neither startup refresh nor live `SigninPrefs` writes copy the tag on
  // platforms without DICE support.
  signin_profile_attributes_updater_.reset();
  const GaiaId gaia_id =
      identity_test_env_
          .MakePrimaryAccountAvailable(kEmail, signin::ConsentLevel::kSignin)
          .GetGaiaId();
  SigninPrefs signin_prefs(*profile_->GetPrefs());
  signin_prefs.SetAccountSwitchingTag(
      gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedTo,
      base::Time::Now());
  RecreateSigninProfileAttributesUpdater();
  EXPECT_EQ(entry->GetGAIAId(), gaia_id);
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kNone);

  signin_prefs.SetAccountSwitchingTag(
      gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedBack,
      base::Time::Now());
  EXPECT_EQ(entry->GetAccountSwitchingTag(),
            SigninPrefs::AccountSwitchingTag::kNone);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
#endif  // !BUILDFLAG(IS_CHROMEOS)
