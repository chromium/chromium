// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/identity_manager/identity_utils.h"

#include <string>
#include <string_view>

#include "base/containers/flat_set.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/task_environment.h"
#include "base/test/with_feature_override.h"
#include "build/build_config.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/test/scoped_feature_list.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace signin {

// These constants are used only by the tests of
// `IsUsernameAllowedByPatternFromPrefs()`, which isn't built on Android.
#if !BUILDFLAG(IS_ANDROID)
namespace {
const char kUsername[] = "test@test.com";

const char kValidWildcardPattern[] = ".*@test.com";
const char kInvalidWildcardPattern[] = "*@test.com";

const char kMatchingPattern1[] = "test@test.com";
const char kMatchingPattern2[] = ".*@test.com";
const char kMatchingPattern3[] = "test@.*.com";
const char kMatchingPattern4[] = ".*@.*.com";
const char kMatchingPattern5[] = ".*@.*";
const char kMatchingPattern6[] = ".*";

const char kNonMatchingPattern[] = ".*foo.*";
const char kNonMatchingUsernamePattern[] = "foo@test.com";
const char kNonMatchingDomainPattern[] = "test@foo.com";
}  // namespace
#endif  // !BUILDFLAG(IS_ANDROID)

class IdentityUtilsIsUsernameAllowedTest : public testing::Test {
 public:
  IdentityUtilsIsUsernameAllowedTest() {
    prefs_.registry()->RegisterStringPref(prefs::kGoogleServicesUsernamePattern,
                                          std::string());
  }

  TestingPrefServiceSimple* prefs() { return &prefs_; }

 private:
  TestingPrefServiceSimple prefs_;
};

class IdentityUtilsTest : public testing::Test {
 public:
  IdentityUtilsTest()
      : identity_test_env_(/*test_url_loader_factory=*/nullptr,
                           &pref_service_) {}

  AccountInfo MakePrimaryAccountAvailable() {
    static const std::string kTestEmail = "test@gmail.com";
    return identity_test_env_.MakePrimaryAccountAvailable(
        kTestEmail, ConsentLevel::kSignin);
  }

  IdentityManager* identity_manager() {
    return identity_test_env_.identity_manager();
  }

  IdentityTestEnvironment* identity_test_env() { return &identity_test_env_; }

  sync_preferences::TestingPrefServiceSyncable* pref_service() {
    return &pref_service_;
  }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
  sync_preferences::TestingPrefServiceSyncable pref_service_;
  IdentityTestEnvironment identity_test_env_;
};

// `IsUsernameAllowedByPatternFromPrefs()` isn't built on Android.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(IdentityUtilsIsUsernameAllowedTest, EmptyPatterns) {
  prefs()->SetString(prefs::kGoogleServicesUsernamePattern, "");
  EXPECT_TRUE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));

  prefs()->SetString(prefs::kGoogleServicesUsernamePattern, "   ");
  EXPECT_FALSE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));
}

TEST_F(IdentityUtilsIsUsernameAllowedTest, InvalidWildcardPatterns) {
  // signin::IsUsernameAllowedByPatternFromPrefs should recognize invalid
  // wildcard patterns like "*@foo.com" and insert a "." before them
  // automatically.
  prefs()->SetString(prefs::kGoogleServicesUsernamePattern,
                     kValidWildcardPattern);
  EXPECT_TRUE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));

  prefs()->SetString(prefs::kGoogleServicesUsernamePattern,
                     kInvalidWildcardPattern);
  EXPECT_TRUE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));
}

TEST_F(IdentityUtilsIsUsernameAllowedTest, MatchingWildcardPatterns) {
  prefs()->SetString(prefs::kGoogleServicesUsernamePattern, kMatchingPattern1);
  EXPECT_TRUE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));

  prefs()->SetString(prefs::kGoogleServicesUsernamePattern, kMatchingPattern2);
  EXPECT_TRUE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));

  prefs()->SetString(prefs::kGoogleServicesUsernamePattern, kMatchingPattern3);
  EXPECT_TRUE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));

  prefs()->SetString(prefs::kGoogleServicesUsernamePattern, kMatchingPattern4);
  EXPECT_TRUE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));

  prefs()->SetString(prefs::kGoogleServicesUsernamePattern, kMatchingPattern5);
  EXPECT_TRUE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));

  prefs()->SetString(prefs::kGoogleServicesUsernamePattern, kMatchingPattern6);
  EXPECT_TRUE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));

  prefs()->SetString(prefs::kGoogleServicesUsernamePattern,
                     kNonMatchingPattern);
  EXPECT_FALSE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));

  prefs()->SetString(prefs::kGoogleServicesUsernamePattern,
                     kNonMatchingUsernamePattern);
  EXPECT_FALSE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));

  prefs()->SetString(prefs::kGoogleServicesUsernamePattern,
                     kNonMatchingDomainPattern);
  EXPECT_FALSE(IsUsernameAllowedByPatternFromPrefs(prefs(), kUsername));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(IdentityUtilsIsUsernameAllowedTest, ValidUsernamePatterns) {
  constexpr std::string_view kValidPatterns[] = {
      "",
      ".*",
      ".+",
      ".*@.*",
      "*@example.com",
      "*@corp.com",
      ".*@example\\.com",
      "^.*@(corp|sub)\\.example\\.com$",
      "alice@corp\\.com|bob@corp\\.com",
      ".*@google.com",
      ".*@acme\\.[a-z]{2,}",
      ".*@acme\\..*",
      ".*@acme\\.(?:com|org)",
  };
  for (std::string_view pattern : kValidPatterns) {
    SCOPED_TRACE(pattern);
    EXPECT_TRUE(IsUsernamePatternValid(pattern));
  }
}

TEST_F(IdentityUtilsIsUsernameAllowedTest, InvalidUsernamePatterns) {
  constexpr std::string_view kInvalidPatterns[] = {
      "0",
      "false",
      "   ",
      "[",
      "Login@NotAllowed",
      ".*@NotAllowed",
      "@domain.com",
      "^@domain.com",
      ".*@acme\\.",
  };
  for (std::string_view pattern : kInvalidPatterns) {
    SCOPED_TRACE(pattern);
    EXPECT_FALSE(IsUsernamePatternValid(pattern));
  }
}

TEST_F(IdentityUtilsTest, GetAllGaiaIdsForKeyedPreferences) {
  const int cookie_accounts_count = 3;
  std::vector<gaia::ListedAccount> cookie_accounts(cookie_accounts_count);
  for (int i = 0; i < cookie_accounts_count; ++i) {
    cookie_accounts[i].gaia_id = GaiaId(base::NumberToString(i));
  }
  // Mark one account as signed out and another one as invalid to make sure that
  // all accounts are handled correctly, regardless of their status.
  cookie_accounts[1].signed_out = true;
  cookie_accounts[2].valid = false;

  // No accounts in cookie, no identity manager.
  EXPECT_THAT(
      GetAllGaiaIdsForKeyedPreferences(/*identity_manager=*/nullptr,
                                       AccountsInCookieJarInfo(true, {})),
      testing::UnorderedElementsAre());

  // No accounts in cookie, empty identity manager.
  EXPECT_THAT(GetAllGaiaIdsForKeyedPreferences(
                  identity_manager(), AccountsInCookieJarInfo(true, {})),
              testing::UnorderedElementsAre());

  // Signed in cookie, empty identity manager.
  EXPECT_THAT(GetAllGaiaIdsForKeyedPreferences(
                  identity_manager(),
                  AccountsInCookieJarInfo(true, {cookie_accounts[0]})),
              testing::UnorderedElementsAre(GaiaId("0")));

  // Signed out cookie, empty identity manager.
  EXPECT_THAT(GetAllGaiaIdsForKeyedPreferences(
                  identity_manager(),
                  AccountsInCookieJarInfo(true, {cookie_accounts[1]})),
              testing::UnorderedElementsAre(GaiaId("1")));

  // Signed in, signed out and invalid accounts in cookies, empty identity
  // manager.
  EXPECT_THAT(
      GetAllGaiaIdsForKeyedPreferences(
          identity_manager(),
          AccountsInCookieJarInfo(true, {cookie_accounts[0], cookie_accounts[1],
                                         cookie_accounts[2]})),
      testing::UnorderedElementsAre(GaiaId("0"), GaiaId("1"), GaiaId("2")));

  AccountInfo account_info = MakePrimaryAccountAvailable();
  gaia::ListedAccount cookie_for_primary_account;
  cookie_for_primary_account.gaia_id = account_info.GetGaiaId();

  // No accounts in cookie, primary account in identity manager.
  EXPECT_THAT(GetAllGaiaIdsForKeyedPreferences(
                  identity_manager(), AccountsInCookieJarInfo(true, {})),
              testing::UnorderedElementsAre(account_info.GetGaiaId()));

  // Primary account is valid in cookies.
  EXPECT_THAT(GetAllGaiaIdsForKeyedPreferences(
                  identity_manager(),
                  AccountsInCookieJarInfo(
                      true, {cookie_for_primary_account, cookie_accounts[0],
                             cookie_accounts[1]})),
              testing::UnorderedElementsAre(account_info.GetGaiaId(),
                                            GaiaId("0"), GaiaId("1")));

  // Primary account is invalid in cookies.
  gaia::ListedAccount cookie_invalid_primary_account;
  cookie_invalid_primary_account.gaia_id = account_info.GetGaiaId();
  cookie_invalid_primary_account.valid = false;
  EXPECT_THAT(
      GetAllGaiaIdsForKeyedPreferences(
          identity_manager(),
          AccountsInCookieJarInfo(true, {cookie_accounts[0], cookie_accounts[1],
                                         cookie_invalid_primary_account})),
      testing::UnorderedElementsAre(account_info.GetGaiaId(), GaiaId("0"),
                                    GaiaId("1")));

  // Primary account is signed out in cookies.
  gaia::ListedAccount cookie_signed_out_primary_account;
  cookie_signed_out_primary_account.gaia_id = account_info.GetGaiaId();
  cookie_signed_out_primary_account.signed_out = true;
  EXPECT_THAT(
      GetAllGaiaIdsForKeyedPreferences(
          identity_manager(),
          AccountsInCookieJarInfo(true, {cookie_accounts[0], cookie_accounts[1],
                                         cookie_signed_out_primary_account})),
      testing::UnorderedElementsAre(account_info.GetGaiaId(), GaiaId("0"),
                                    GaiaId("1")));
}

TEST_F(IdentityUtilsTest,
       GetAllGaiaIdsForKeyedPreferencesWithSecondaryAccountWithRefreshToken) {
  AccountInfo primary_account = MakePrimaryAccountAvailable();
  AccountInfo secondary_account =
      identity_test_env()->MakeAccountAvailable("secondary@gmail.com");

  gaia::ListedAccount cookie_account;
  cookie_account.gaia_id = GaiaId("cookie_gaia_id");

  base::flat_set<GaiaId> gaia_ids = GetAllGaiaIdsForKeyedPreferences(
      identity_manager(), AccountsInCookieJarInfo(true, {cookie_account}));

  // Accounts with refresh tokens are kept even if they are not in the cookie
  // jar.
  EXPECT_THAT(gaia_ids,
              testing::UnorderedElementsAre(primary_account.GetGaiaId(),
                                            secondary_account.GetGaiaId(),
                                            GaiaId("cookie_gaia_id")));
}

TEST_F(IdentityUtilsTest,
       GetAllGaiaIdsForKeyedPreferencesWhenSignedOutWithRefreshToken) {
  AccountInfo account =
      identity_test_env()->MakeAccountAvailable("account@gmail.com");
  ASSERT_FALSE(identity_manager()->HasPrimaryAccount(ConsentLevel::kSignin));

  EXPECT_THAT(GetAllGaiaIdsForKeyedPreferences(
                  identity_manager(), AccountsInCookieJarInfo(true, {})),
              testing::UnorderedElementsAre(account.GetGaiaId()));

  identity_test_env()->RemoveRefreshTokenForAccount(account.GetAccountId());
  EXPECT_THAT(GetAllGaiaIdsForKeyedPreferences(
                  identity_manager(), AccountsInCookieJarInfo(true, {})),
              testing::IsEmpty());
}


// Verifies `GetSignedInState()` across null `IdentityManager`, signed-out,
// web-only signed-in, signed-in, and sign-in-pending states.
TEST_F(IdentityUtilsTest, GetSignedInStateSigninAndWebStates) {
  EXPECT_EQ(GetSignedInState(/*identity_manager=*/nullptr),
            SignedInState::kSignedOut);
  EXPECT_EQ(GetSignedInState(identity_manager()), SignedInState::kSignedOut);

  // Secondary account with refresh token (no primary account) maps to
  // `kWebOnlySignedIn`.
  AccountInfo account =
      identity_test_env()->MakeAccountAvailable("test@example.com");
  EXPECT_EQ(GetSignedInState(identity_manager()),
            SignedInState::kWebOnlySignedIn);

  // Promoting to `ConsentLevel::kSignin` maps to `kSignedIn`, and a persistent
  // refresh-token error maps to `kSignInPending`.
  identity_test_env()->SetPrimaryAccount(account.GetEmail(),
                                         ConsentLevel::kSignin);
  EXPECT_EQ(GetSignedInState(identity_manager()), SignedInState::kSignedIn);

  identity_test_env()->SetInvalidRefreshTokenForPrimaryAccount();
  EXPECT_EQ(GetSignedInState(identity_manager()),
            SignedInState::kSignInPending);

  identity_test_env()->SetRefreshTokenForPrimaryAccount();
  EXPECT_EQ(GetSignedInState(identity_manager()), SignedInState::kSignedIn);

#if !BUILDFLAG(IS_CHROMEOS)
  identity_test_env()->ClearPrimaryAccount();
  EXPECT_EQ(GetSignedInState(identity_manager()), SignedInState::kSignedOut);
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

// Verifies `GetSignedInState()` for `ConsentLevel::kSync` primary accounts
// with valid and persistent-error refresh tokens.
TEST_F(IdentityUtilsTest, GetSignedInStateSyncingAndPausedStates) {
  identity_test_env()->MakePrimaryAccountAvailable("sync@example.com",
                                                   ConsentLevel::kSync);
  EXPECT_EQ(GetSignedInState(identity_manager()), SignedInState::kSyncing);

  identity_test_env()->SetInvalidRefreshTokenForPrimaryAccount();
  EXPECT_EQ(GetSignedInState(identity_manager()), SignedInState::kSyncPaused);
}

// Verifies `SignedInStateToString()` for every `SignedInState` enumerator.
TEST_F(IdentityUtilsTest, SignedInStateToString) {
  EXPECT_EQ(SignedInStateToString(SignedInState::kSignedOut), "Signed Out");
  EXPECT_EQ(SignedInStateToString(SignedInState::kSignedIn), "Signed In");
  EXPECT_EQ(SignedInStateToString(SignedInState::kSyncing), "Syncing");
  EXPECT_EQ(SignedInStateToString(SignedInState::kSignInPending),
            "Sign-in Pending");
  EXPECT_EQ(SignedInStateToString(SignedInState::kWebOnlySignedIn),
            "Web Only Signed In");
  EXPECT_EQ(SignedInStateToString(SignedInState::kSyncPaused), "Sync Paused");
}

class IdentityUtilsPrimaryAccountEligibilityTest : public testing::Test {
 public:
#if BUILDFLAG(IS_ANDROID)
  explicit IdentityUtilsPrimaryAccountEligibilityTest(
      bool enable_restrict_signin_to_pattern = true) {
    scoped_feature_list_.InitWithFeatureState(
        switches::kSupportRestrictSigninToPatternPolicy,
        enable_restrict_signin_to_pattern);
  }
#endif  // BUILDFLAG(IS_ANDROID)

  void SetUp() override {
    local_state_.registry()->RegisterStringPref(
        prefs::kGoogleServicesUsernamePattern, std::string());
  }

  TestingPrefServiceSimple* local_state() { return &local_state_; }

  void SetPattern(std::string_view pattern) {
    local_state_.SetString(prefs::kGoogleServicesUsernamePattern, pattern);
  }

 private:
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list_;
#endif  // BUILDFLAG(IS_ANDROID)
  TestingPrefServiceSimple local_state_;
};

TEST_F(IdentityUtilsPrimaryAccountEligibilityTest, NullLocalState) {
  EXPECT_FALSE(
      IsPrimaryAccountEligibilityRestrictedByPolicy(/*local_state=*/nullptr));
  EXPECT_EQ(
      GetPrimaryAccountEligibility(/*local_state=*/nullptr, "user@example.com"),
      PrimaryAccountEligibility::kEligible);
}

TEST_F(IdentityUtilsPrimaryAccountEligibilityTest, EmptyPattern) {
  EXPECT_FALSE(IsPrimaryAccountEligibilityRestrictedByPolicy(local_state()));
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "user@example.com"),
            PrimaryAccountEligibility::kEligible);

  SetPattern("");
  EXPECT_FALSE(IsPrimaryAccountEligibilityRestrictedByPolicy(local_state()));
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "user@example.com"),
            PrimaryAccountEligibility::kEligible);
}

TEST_F(IdentityUtilsPrimaryAccountEligibilityTest,
       MatchingAndNonMatchingEmails) {
  SetPattern(".*@example\\.com");

  EXPECT_TRUE(IsPrimaryAccountEligibilityRestrictedByPolicy(local_state()));
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "user@example.com"),
            PrimaryAccountEligibility::kEligible);
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "user@other.com"),
            PrimaryAccountEligibility::kNotAllowedByPolicy);
  EXPECT_EQ(
      GetPrimaryAccountEligibility(local_state(), "user@example.com.other.com"),
      PrimaryAccountEligibility::kNotAllowedByPolicy);
}

TEST_F(IdentityUtilsPrimaryAccountEligibilityTest, CaseInsensitiveMatching) {
  SetPattern(".*@Example\\.com");

  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "user@example.com"),
            PrimaryAccountEligibility::kEligible);
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "USER@EXAMPLE.COM"),
            PrimaryAccountEligibility::kEligible);
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "User@Example.Com"),
            PrimaryAccountEligibility::kEligible);
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "USER@OTHER.COM"),
            PrimaryAccountEligibility::kNotAllowedByPolicy);
}

TEST_F(IdentityUtilsPrimaryAccountEligibilityTest,
       PatternStartingWithAsterisk) {
  SetPattern("*@example.com");

  EXPECT_TRUE(IsPrimaryAccountEligibilityRestrictedByPolicy(local_state()));
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "user@example.com"),
            PrimaryAccountEligibility::kEligible);
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "user@other.com"),
            PrimaryAccountEligibility::kNotAllowedByPolicy);
}

TEST_F(IdentityUtilsPrimaryAccountEligibilityTest, InvalidPattern) {
  SetPattern("[");

  EXPECT_TRUE(IsPrimaryAccountEligibilityRestrictedByPolicy(local_state()));
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "user@example.com"),
            PrimaryAccountEligibility::kNotAllowedByPolicy);

  SetPattern("   ");

  EXPECT_TRUE(IsPrimaryAccountEligibilityRestrictedByPolicy(local_state()));
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "user@example.com"),
            PrimaryAccountEligibility::kNotAllowedByPolicy);
}

TEST_F(IdentityUtilsPrimaryAccountEligibilityTest, EmptyEmail) {
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), ""),
            PrimaryAccountEligibility::kEligible);

  SetPattern(".*");
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), ""),
            PrimaryAccountEligibility::kNotAllowedByPolicy);
}

#if BUILDFLAG(IS_ANDROID)
class IdentityUtilsPrimaryAccountEligibilityFeatureDisabledTest
    : public IdentityUtilsPrimaryAccountEligibilityTest {
 public:
  IdentityUtilsPrimaryAccountEligibilityFeatureDisabledTest()
      : IdentityUtilsPrimaryAccountEligibilityTest(
            /*enable_restrict_signin_to_pattern=*/false) {}
};

TEST_F(IdentityUtilsPrimaryAccountEligibilityFeatureDisabledTest,
       FeatureDisabled) {
  SetPattern(".*@example\\.com");
  EXPECT_FALSE(IsPrimaryAccountEligibilityRestrictedByPolicy(local_state()));
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "user@other.com"),
            PrimaryAccountEligibility::kEligible);
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), ""),
            PrimaryAccountEligibility::kEligible);

  SetPattern("[");
  EXPECT_FALSE(IsPrimaryAccountEligibilityRestrictedByPolicy(local_state()));
  EXPECT_EQ(GetPrimaryAccountEligibility(local_state(), "user@example.com"),
            PrimaryAccountEligibility::kEligible);
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace signin
