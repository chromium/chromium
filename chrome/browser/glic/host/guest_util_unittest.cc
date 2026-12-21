// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/guest_util.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_search.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_features.mojom-features.h"
#include "chrome/browser/glic/host/glic_webui.mojom.h"
#include "chrome/browser/glic/host/guest_util_internal.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_fre_store.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/scoped_browser_locale.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/actor/core/actor_features.h"
#include "components/browser_actuator/public/features.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/skills/features.h"
#include "components/skills/public/skills_prefs.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/url_util.h"
#include "pdf/buildflags.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "components/omnibox/common/omnibox_features.h"
#endif

namespace glic {

namespace {

using testing::Contains;
using testing::Not;

class GuestUtilTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
};

// Test fixture for multi-instance feature.
class GuestUtilMultiInstanceTest : public testing::Test {
 public:
  GuestUtilMultiInstanceTest()
      : profile_manager_(TestingBrowserProcess::GetGlobal()) {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    enabled_features.push_back(
        {features::kGlicURLConfig,
         {{features::kGlicGuestURL.name, "https://www.example.com/glic"}}});

    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                       disabled_features);
  }

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    // Override platform management to NONE so tests behave consistently on
    // managed developer machines.
    platform_management_override_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForPlatform(),
            policy::EnterpriseManagementAuthority::NONE);
  }

  void TearDown() override {
    profile_management_overrides_.clear();
    platform_management_override_.reset();
  }

  TestingProfile* CreateTestingProfile(
      const std::string& name = "test_profile") {
    return OverrideProfileManagementToNone(
        profile_manager_.CreateTestingProfile(name));
  }

  TestingProfile* CreateTestingProfileWithPrimaryAccount(
      const std::string& email,
      std::optional<size_t> session_index = std::nullopt,
      const std::string& name = "signed_in_profile") {
    test_url_loader_factory_.ClearResponses();
    TestingProfile::TestingFactories testing_factories =
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
                {TestingProfile::TestingFactory{
                    ChromeSigninClientFactory::GetInstance(),
                    base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                        &test_url_loader_factory_)}});
    TestingProfile* profile =
        OverrideProfileManagementToNone(profile_manager_.CreateTestingProfile(
            name, std::move(testing_factories)));
    IdentityTestEnvironmentProfileAdaptor adaptor(profile);
    adaptor.identity_test_env()->SetTestURLLoaderFactory(
        &test_url_loader_factory_);
    AccountInfo account_info =
        adaptor.identity_test_env()->MakePrimaryAccountAvailable(
            email, signin::ConsentLevel::kSignin);
    if (session_index.has_value()) {
      std::vector<signin::CookieParamsForTest> cookie_accounts;
      for (size_t i = 0; i < *session_index; ++i) {
        std::string other_email = base::StringPrintf("other%zu@gmail.com", i);
        cookie_accounts.push_back(
            {other_email, signin::GetTestGaiaIdForEmail(other_email)});
      }
      cookie_accounts.push_back({email, account_info.GetGaiaId()});
      adaptor.identity_test_env()->SetCookieAccounts(cookie_accounts);
    }
    return profile;
  }

  // Creates a profile whose GEiC policy URL is set before the profile's keyed
  // services, and so its latched Glic provider, are created.
  TestingProfile* CreateTestingProfileWithGeicPolicyUrl(
      const std::string& url,
      const std::string& name = "geic_policy_profile",
      prefs::GuestUrlPreset preset = prefs::GuestUrlPreset::kDefault) {
    auto pref_service =
        std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
    RegisterUserProfilePrefs(pref_service->registry());
    pref_service->SetManagedPref(prefs::kGlicGeminiEnterpriseUrl,
                                 base::Value(url));
    if (preset != prefs::GuestUrlPreset::kDefault) {
      pref_service->SetInteger(prefs::kGlicGuestUrlPresetType,
                               std::to_underlying(preset));
    }
    return OverrideProfileManagementToNone(
        profile_manager_.CreateTestingProfile(
            name, std::move(pref_service), base::UTF8ToUTF16(name),
            /*avatar_id=*/0, /*testing_factories=*/{}));
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;

 private:
  TestingProfile* OverrideProfileManagementToNone(TestingProfile* profile) {
    // Override profile management to NONE so tests behave consistently on
    // machines with machine-level policies or CBCM enrollment.
    profile_management_overrides_.push_back(
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForProfile(profile),
            policy::EnterpriseManagementAuthority::NONE));
    return profile;
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      platform_management_override_;
  std::vector<
      std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>>
      profile_management_overrides_;
};

TEST_F(GuestUtilTest, GetLocalizedGuestURLDoesNotChangeLanguageParameter) {
  EXPECT_EQ(GURL("https://www.google.com?hl=es"),
            GetLocalizedGuestURL(GURL("https://www.google.com?hl=es")));
}

TEST_F(GuestUtilTest, GetLocalizedGuestURLForDifferentLocales) {
  struct LocaleTestCase {
    std::string locale;
    std::string expected_hl;
  } test_cases[] = {
      {"en", "en"},       {"es", "es"},       {"es-419", "es-419"},
      {"es-MX", "es-MX"}, {"en-GB", "en-GB"}, {"nb", "no"},
  };
  for (const auto& test_case : test_cases) {
    ScopedBrowserLocale scoped_locale(test_case.locale);
    EXPECT_EQ(GURL("https://www.google.com?hl=" + test_case.expected_hl),
              GetLocalizedGuestURL(GURL("https://www.google.com")));
  }
}

TEST_F(GuestUtilTest, GetLocalizedGuestURLAppliesUiLocaleOverride) {
  ScopedBrowserLocale scoped_locale("en");
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  base::ScopedClosureRunner reset_locale_override(
      base::BindOnce(&PrefService::ClearPref, base::Unretained(local_state),
                     prefs::kGlicUiLocaleOverride));

  local_state->SetString(prefs::kGlicUiLocaleOverride, "hi");
  EXPECT_EQ(GURL("https://www.google.com?hl=hi"),
            GetLocalizedGuestURL(GURL("https://www.google.com")));
  // An explicit `hl` query parameter on the guest URL (e.g. from a guest URL
  // override) takes precedence over `prefs::kGlicUiLocaleOverride`.
  EXPECT_EQ(GURL("https://www.google.com?hl=es"),
            GetLocalizedGuestURL(GURL("https://www.google.com?hl=es")));

  // Maps Norwegian Bokmal ("nb") to Google's "no" code.
  local_state->SetString(prefs::kGlicUiLocaleOverride, "nb");
  EXPECT_EQ(GURL("https://www.google.com?hl=no"),
            GetLocalizedGuestURL(GURL("https://www.google.com")));

  // Clearing override restores CLI `hl` or browser locale fallback.
  local_state->ClearPref(prefs::kGlicUiLocaleOverride);
  EXPECT_EQ(GURL("https://www.google.com?hl=es"),
            GetLocalizedGuestURL(GURL("https://www.google.com?hl=es")));
  EXPECT_EQ(GURL("https://www.google.com?hl=en"),
            GetLocalizedGuestURL(GURL("https://www.google.com")));
}

TEST_F(GuestUtilMultiInstanceTest, GetGuestURLAppliesUiLocaleOverride) {
  ScopedBrowserLocale scoped_locale("en");
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  base::ScopedClosureRunner reset_locale_override(
      base::BindOnce(&PrefService::ClearPref, base::Unretained(local_state),
                     prefs::kGlicUiLocaleOverride));

  TestingProfile* profile = CreateTestingProfile("profile");
  local_state->SetString(prefs::kGlicUiLocaleOverride, "ja");
  EXPECT_EQ(GURL("https://www.example.com/glic?hl=ja"), GetGuestURL(profile));
}

TEST_F(GuestUtilMultiInstanceTest, GeicEnabledAppliesUiLocaleOverride) {
  ScopedBrowserLocale scoped_locale("en");
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  base::ScopedClosureRunner reset_locale_override(
      base::BindOnce(&PrefService::ClearPref, base::Unretained(local_state),
                     prefs::kGlicUiLocaleOverride));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{features::kGeicGuestURL.name,
          "https://business.gemini.google/side-panel"}}}},
      {});

  TestingProfile* profile = CreateTestingProfile("geic_locale_profile");
  local_state->SetString(prefs::kGlicUiLocaleOverride, "es-419");
  EXPECT_EQ(GURL("https://business.gemini.google/side-panel?hl=es-419"),
            GetGuestURL(profile));
}

TEST_F(GuestUtilMultiInstanceTest, GetGlicGuestURLs) {
  EXPECT_EQ(GURL("https://www.example.com/glic?hl=en"),
            GetGuestURL(CreateTestingProfile()));
}

TEST_F(GuestUtilMultiInstanceTest,
       GetGlicGuestURLWithSignedInAccount_SessionIndex0) {
  ScopedBrowserLocale scoped_locale("en");

  // When the primary account is at session index 0 in the cookie jar, authuser
  // is omitted to avoid an unnecessary HTTP 302 redirect.
  TestingProfile* profile = CreateTestingProfileWithPrimaryAccount(
      "user@gmail.com", /*session_index=*/0);
  EXPECT_EQ(GURL("https://www.example.com/glic?hl=en"), GetGuestURL(profile));
}

TEST_F(GuestUtilMultiInstanceTest,
       GetGlicGuestURLWithSignedInAccount_NonZeroSessionIndex) {
  ScopedBrowserLocale scoped_locale("en");

  // When the primary account is at a non-zero session index, authuser is
  // appended for disambiguation.
  TestingProfile* profile = CreateTestingProfileWithPrimaryAccount(
      "user@gmail.com", /*session_index=*/1);
  EXPECT_EQ(
      GURL("https://www.example.com/glic?authuser=user%40gmail.com&hl=en"),
      GetGuestURL(profile));
}

TEST_F(GuestUtilMultiInstanceTest,
       GetGlicGuestURLWithSignedInAccount_NotInCookieJar) {
  ScopedBrowserLocale scoped_locale("en");

  // When the primary account is not found in the cookie jar, disambiguation
  // is required and authuser is appended.
  TestingProfile* profile = CreateTestingProfileWithPrimaryAccount(
      "user@gmail.com", /*session_index=*/std::nullopt);
  EXPECT_EQ(
      GURL("https://www.example.com/glic?authuser=user%40gmail.com&hl=en"),
      GetGuestURL(profile));
}

TEST_F(GuestUtilMultiInstanceTest,
       GetGlicGuestURLWithSignedInAccount_StaleCookies) {
  ScopedBrowserLocale scoped_locale("en");

  // Even if the primary account is at session index 0, if the cookie jar is not
  // fresh, do not trust the cookie list and append authuser.
  TestingProfile* profile = CreateTestingProfileWithPrimaryAccount(
      "user@gmail.com", /*session_index=*/0);
  IdentityTestEnvironmentProfileAdaptor adaptor(profile);
  adaptor.identity_test_env()->SetFreshnessOfAccountsInGaiaCookie(false);
  EXPECT_EQ(
      GURL("https://www.example.com/glic?authuser=user%40gmail.com&hl=en"),
      GetGuestURL(profile));
}

TEST_F(GuestUtilMultiInstanceTest, GetGlicGuestURLWithSignedOutAccount) {
  ScopedBrowserLocale scoped_locale("en");

  EXPECT_EQ(GURL("https://www.example.com/glic?hl=en"),
            GetGuestURL(CreateTestingProfile()));
}

TEST_F(GuestUtilMultiInstanceTest,
       GetGlicGuestURLWithSignedInAccount_SetAuthUserDisabled) {
  ScopedBrowserLocale scoped_locale("en");
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicSetAuthUser);

  TestingProfile* profile =
      CreateTestingProfileWithPrimaryAccount("user@gmail.com");
  EXPECT_EQ(GURL("https://www.example.com/glic?hl=en"), GetGuestURL(profile));
}

TEST_F(GuestUtilMultiInstanceTest,
       GetGlicGuestURLDoesNotOverwriteExistingAuthUser) {
  ScopedBrowserLocale scoped_locale("en");

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      ::switches::kGlicGuestURL,
      "https://www.example.com/glic?authuser=existing@gmail.com");
  TestingProfile* profile =
      CreateTestingProfileWithPrimaryAccount("user@gmail.com");
  EXPECT_EQ(GURL("https://www.example.com/"
                 "glic?authuser=existing@gmail.com&hl=en"),
            GetGuestURL(profile));
}

TEST_F(GuestUtilMultiInstanceTest, GetGuestURLAppliesStoredQueryParams) {
  ScopedBrowserLocale scoped_locale("en");
  TestingProfile* profile = CreateTestingProfile();

  SetGuestUrlQueryParam(profile, "forced_rollout_stage", "dogfood");
  SetGuestUrlQueryParam(profile, "custom_param", "test_val");
  EXPECT_EQ(
      "custom_param=test_val&forced_rollout_stage=dogfood",
      ApplyGuestUrlQueryParams(profile, GURL("https://example.com")).query());

  GURL url = GetGuestURL(profile);
  std::string stage;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "forced_rollout_stage", &stage));
  EXPECT_EQ("dogfood", stage);
  std::string custom;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "custom_param", &custom));
  EXPECT_EQ("test_val", custom);
  std::string hl;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "hl", &hl));
  EXPECT_EQ("en", hl);

  SetGuestUrlQueryParam(profile, "custom_param", std::nullopt);
  EXPECT_EQ(
      "forced_rollout_stage=dogfood",
      ApplyGuestUrlQueryParams(profile, GURL("https://example.com")).query());

  // Empty and reserved keys are ignored.
  SetGuestUrlQueryParam(profile, "", "ignored");
  SetGuestUrlQueryParam(profile, "hl", "fr");
  SetGuestUrlQueryParam(profile, "authuser", "evil@example.com");
  SetGuestUrlQueryParam(profile, "configId", "override");
  SetGuestUrlQueryParam(profile, "location", "override");
  SetGuestUrlQueryParam(profile, "idp", "override");
  SetGuestUrlQueryParam(profile, "csesidx", "override");
  EXPECT_EQ(
      "forced_rollout_stage=dogfood",
      ApplyGuestUrlQueryParams(profile, GURL("https://example.com")).query());

  SetGuestUrlQueryParamsFromString(profile, "?a=1&b=2&hl=fr");
  EXPECT_EQ(
      "a=1&b=2",
      ApplyGuestUrlQueryParams(profile, GURL("https://example.com")).query());

  // Special-character escaping round-trips.
  SetGuestUrlQueryParamsFromString(profile, "");
  SetGuestUrlQueryParam(profile, "sp", "a b");
  SetGuestUrlQueryParam(profile, "amp", "x&y=z");
  SetGuestUrlQueryParam(profile, "pct", "100%+");
  std::string serialized = std::string(
      ApplyGuestUrlQueryParams(profile, GURL("https://example.com")).query());
  SetGuestUrlQueryParamsFromString(profile, serialized);
  GURL roundtrip_url = GetGuestURL(profile);
  std::string val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(roundtrip_url, "sp", &val));
  EXPECT_EQ("a b", val);
  EXPECT_TRUE(net::GetValueForKeyInQuery(roundtrip_url, "amp", &val));
  EXPECT_EQ("x&y=z", val);
  EXPECT_TRUE(net::GetValueForKeyInQuery(roundtrip_url, "pct", &val));
  EXPECT_EQ("100%+", val);
}

TEST_F(GuestUtilMultiInstanceTest, GuestURLQueryParamsLimitsAndFeatureGate) {
  ScopedBrowserLocale scoped_locale("en");
  TestingProfile* profile = CreateTestingProfile();

  // Keys or values exceeding 256 bytes are ignored.
  const std::string long_str(257, 'a');
  SetGuestUrlQueryParam(profile, long_str, "val");
  SetGuestUrlQueryParam(profile, "key", long_str);
  EXPECT_TRUE(ApplyGuestUrlQueryParams(profile, GURL("https://example.com"))
                  .query()
                  .empty());

  // Up to 32 parameters are accepted; a 33rd new key is ignored, while
  // updating an existing key still succeeds.
  for (int i = 0; i < 32; ++i) {
    SetGuestUrlQueryParam(profile, base::StringPrintf("k%d", i), "v");
  }
  SetGuestUrlQueryParam(profile, "k32", "overflow");
  SetGuestUrlQueryParam(profile, "k0", "updated");
  GURL url = GetGuestURL(profile);
  std::string val;
  EXPECT_FALSE(net::GetValueForKeyInQuery(url, "k32", &val));
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "k0", &val));
  EXPECT_EQ("updated", val);

  // Disabling `features::kGlicGuestUrlQueryParams` suppresses applying and
  // writing parameters.
  {
    base::test::ScopedFeatureList disabled_feature;
    disabled_feature.InitAndDisableFeature(features::kGlicGuestUrlQueryParams);
    EXPECT_FALSE(net::GetValueForKeyInQuery(GetGuestURL(profile), "k0", &val));
    SetGuestUrlQueryParamsFromString(profile, "");
  }
  EXPECT_TRUE(net::GetValueForKeyInQuery(GetGuestURL(profile), "k0", &val));
  EXPECT_EQ("updated", val);
}

TEST_F(GuestUtilMultiInstanceTest, GetGuestURLReplacesExistingQueryParam) {
  ScopedBrowserLocale scoped_locale("en");
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      ::switches::kGlicGuestURL,
      "https://www.example.com/glic?forced_rollout_stage=prod");

  TestingProfile* profile = CreateTestingProfile();
  SetGuestUrlQueryParam(profile, "forced_rollout_stage", "dogfood");

  GURL url = GetGuestURL(profile);
  std::string stage;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "forced_rollout_stage", &stage));
  EXPECT_EQ("dogfood", stage);
}

TEST_F(GuestUtilMultiInstanceTest, GeicEnabledAppliesStoredQueryParams) {
  ScopedBrowserLocale scoped_locale("en");
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{features::kGeicGuestURL.name,
          "https://business.gemini.google/side-panel"}}}},
      {});

  TestingProfile* profile = CreateTestingProfile();
  {
    ScopedDictPrefUpdate update(profile->GetPrefs(),
                                prefs::kGlicGuestUrlQueryParams);
    update->EnsureDict("www.example.com")->Set("consumer_only", "1");
  }
  SetGuestUrlQueryParam(profile, "forced_rollout_stage", "dogfood");

  GURL url = GetGuestURL(profile);
  std::string stage;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "forced_rollout_stage", &stage));
  EXPECT_EQ("dogfood", stage);
  std::string consumer_only;
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(url, "consumer_only", &consumer_only));
  std::string hl;
  EXPECT_TRUE(net::GetValueForKeyInQuery(url, "hl", &hl));
  EXPECT_EQ("en", hl);
}

// When features::kGeic is enabled with a GEiC guest URL, GetGuestURL loads the
// GEiC guest URL for the profile.
TEST_F(GuestUtilMultiInstanceTest, GeicEnabledLoadsGeicGuestURL) {
  ScopedBrowserLocale scoped_locale("en");
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{features::kGeicGuestURL.name,
          "https://business.gemini.google/side-panel"}}}},
      {});

  EXPECT_EQ(GURL("https://business.gemini.google/side-panel?hl=en"),
            GetGuestURL(CreateTestingProfile()));
}

TEST_F(GuestUtilMultiInstanceTest, GeicEnabledDoesNotAddAuthUser) {
  ScopedBrowserLocale scoped_locale("en");
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGeic,
        {{features::kGeicGuestURL.name,
          "https://business.gemini.google/side-panel"}}},
       {features::kGlicSetAuthUser, {}}},
      {});

  TestingProfile* profile =
      CreateTestingProfileWithPrimaryAccount("user@enterprise.com");
  EXPECT_EQ(GURL("https://business.gemini.google/side-panel?hl=en"),
            GetGuestURL(profile));
}

TEST_F(GuestUtilMultiInstanceTest,
       ResolveGuestUrlPresetUsesSelectedProfilePreset) {
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  base::ScopedClosureRunner reset_preset_prefs(base::BindOnce(
      [](PrefService* prefs) {
        prefs->ClearPref(prefs::kGlicGuestUrlPresetAutopush);
        prefs->ClearPref(prefs::kGlicGuestUrlPresetStaging);
        prefs->ClearPref(prefs::kGlicGuestUrlPresetPreprod);
        prefs->ClearPref(prefs::kGlicGuestUrlPresetProd);
      },
      base::Unretained(local_state)));

  TestingProfile* profile_a = CreateTestingProfile("profile_a");
  TestingProfile* profile_b = CreateTestingProfile("profile_b");

  local_state->SetString(prefs::kGlicGuestUrlPresetAutopush,
                         "https://autopush.example.com/glic");
  local_state->SetString(prefs::kGlicGuestUrlPresetStaging,
                         "https://staging.example.com/glic");
  local_state->SetString(prefs::kGlicGuestUrlPresetPreprod,
                         "https://preprod.example.com/glic");
  local_state->SetString(prefs::kGlicGuestUrlPresetProd,
                         "https://prod.example.com/glic");

  // Default (0) and null profile return `std::nullopt`.
  EXPECT_EQ(std::nullopt, ResolveGuestUrlPreset(profile_a));
  EXPECT_EQ(std::nullopt, ResolveGuestUrlPreset(nullptr));

  profile_a->GetPrefs()->SetInteger(
      prefs::kGlicGuestUrlPresetType,
      std::to_underlying(prefs::GuestUrlPreset::kAutopush));
  EXPECT_EQ(GURL("https://autopush.example.com/glic"),
            ResolveGuestUrlPreset(profile_a));
  // Active preset is isolated per profile: `profile_b` stays on `Default`.
  EXPECT_EQ(std::nullopt, ResolveGuestUrlPreset(profile_b));

  profile_a->GetPrefs()->SetInteger(
      prefs::kGlicGuestUrlPresetType,
      std::to_underlying(prefs::GuestUrlPreset::kStaging));
  EXPECT_EQ(GURL("https://staging.example.com/glic"),
            ResolveGuestUrlPreset(profile_a));

  profile_a->GetPrefs()->SetInteger(
      prefs::kGlicGuestUrlPresetType,
      std::to_underlying(prefs::GuestUrlPreset::kPreprod));
  EXPECT_EQ(GURL("https://preprod.example.com/glic"),
            ResolveGuestUrlPreset(profile_a));

  profile_a->GetPrefs()->SetInteger(
      prefs::kGlicGuestUrlPresetType,
      std::to_underlying(prefs::GuestUrlPreset::kProd));
  EXPECT_EQ(GURL("https://prod.example.com/glic"),
            ResolveGuestUrlPreset(profile_a));

  // Empty, invalid, or non-HTTP(S) preset URLs return `std::nullopt`.
  for (const char* rejected_url :
       {"", "not a valid url", "localhost:8080/glic", "javascript:alert(1)",
        "data:text/html,hi", "file:///tmp/a.html", "chrome://settings"}) {
    local_state->SetString(prefs::kGlicGuestUrlPresetProd, rejected_url);
    EXPECT_EQ(std::nullopt, ResolveGuestUrlPreset(profile_a))
        << "for preset URL: " << rejected_url;
  }

  // Out-of-range preset enum values return `std::nullopt`.
  profile_a->GetPrefs()->SetInteger(prefs::kGlicGuestUrlPresetType, 99);
  EXPECT_EQ(std::nullopt, ResolveGuestUrlPreset(profile_a));
  profile_a->GetPrefs()->SetInteger(prefs::kGlicGuestUrlPresetType, -1);
  EXPECT_EQ(std::nullopt, ResolveGuestUrlPreset(profile_a));
}

TEST_F(GuestUtilMultiInstanceTest,
       GeicEnabledLoadsPolicyGuestURLAndAllowsOrigin) {
  ScopedBrowserLocale scoped_locale("en");
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGeic);

  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  base::ScopedClosureRunner reset_preset_prefs(base::BindOnce(
      [](PrefService* prefs) {
        prefs->ClearPref(prefs::kGlicGuestUrlPresetAutopush);
      },
      base::Unretained(local_state)));

  // Even if a consumer Glic preset URL is configured on the profile before
  // startup and saved in local_state, GEiC must not allow it to override the
  // validated GEiC guest URL.
  local_state->SetString(prefs::kGlicGuestUrlPresetAutopush,
                         "https://evil.com/preset");

  TestingProfile* profile = CreateTestingProfileWithGeicPolicyUrl(
      "https://business.gemini.google/home/cid/abc123", "geic_policy_profile",
      prefs::GuestUrlPreset::kAutopush);

  const GURL expected_guest_url(
      "https://business.gemini.google/side-panel?configId=abc123&hl=en");
  EXPECT_EQ(expected_guest_url, GetGuestURL(profile));
  EXPECT_EQ(expected_guest_url,
            GetGlicProviderSpec(profile).GetGuestUrl(profile));
  const url::Origin geic_origin =
      url::Origin::Create(GURL("https://business.gemini.google"));
  EXPECT_TRUE(IsOriginAllowedGlicApi(geic_origin, profile));
  EXPECT_TRUE(IsGuestOriginAllowed(geic_origin, profile));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://evil.com/preset")), profile));
}

// When features::kGeic is enabled without a GEiC guest URL configured, the
// profile does not enter GEiC mode and falls back to the consumer guest URL.
TEST_F(GuestUtilMultiInstanceTest,
       GeicFeatureWithoutGuestURLFallsBackToConsumerGuestURL) {
  ScopedBrowserLocale scoped_locale("en");
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGeic);

  EXPECT_EQ(GURL("https://www.example.com/glic?hl=en"),
            GetGuestURL(CreateTestingProfile()));
}

// Without GEiC enabled, a consumer guest URL override is respected.
TEST_F(GuestUtilTest, GeicDisabledKeepsConsumerGuestURL) {
  ScopedBrowserLocale scoped_locale("en");
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicURLConfig,
        {{features::kGlicGuestURL.name,
          "https://gemini.google.com/custom-panel"}}}},
      {});

  const GURL expected_guest_url("https://gemini.google.com/custom-panel?hl=en");
  EXPECT_EQ(expected_guest_url, GetGuestURL(&profile_));
  EXPECT_EQ(expected_guest_url,
            GetGlicProviderSpec(&profile_).GetGuestUrl(&profile_));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_SkillsDisabledWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kSkillsEnabled);

  TestingProfile* profile = CreateTestingProfile();
  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;
  profile->GetPrefs()->SetBoolean(skills::prefs::kChromeSkillsEnabled, true);

  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_FALSE(state->enable_skills);
}

TEST_F(
    GuestUtilMultiInstanceTest,
    PopulateGlobalClientInitialState_SkillsEnabledWhenFeatureAndPrefEnabled) {
  base::test::ScopedFeatureList feature_list;
  // Android additionally requires the WebView V2 UI.
  feature_list.InitWithFeatures(
      {features::kSkillsEnabled, features::kSkillsWebViewV2Enabled}, {});

  TestingProfile* profile = CreateTestingProfile();
  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;
  profile->GetPrefs()->SetBoolean(skills::prefs::kChromeSkillsEnabled, true);

  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_TRUE(state->enable_skills);
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_SkillsDisabledWhenPrefDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kSkillsEnabled);

  TestingProfile* profile = CreateTestingProfile();
  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;
  profile->GetPrefs()->SetBoolean(skills::prefs::kChromeSkillsEnabled, false);

  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_FALSE(state->enable_skills);
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_SkillsDisabledWhenGlicDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kSkillsEnabled);

  TestingProfile* profile = CreateTestingProfile();
  profile->GetPrefs()->SetBoolean(skills::prefs::kChromeSkillsEnabled, true);

  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_FALSE(state->enable_skills);
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_SkillsV2EnabledWhenFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kSkillsWebViewV2Enabled);

  TestingProfile* profile = CreateTestingProfile();

  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  bool found_capability = false;
  for (const mojom::HostCapability& capability : state->host_capabilities) {
    if (capability == mojom::HostCapability::kSkillsV2) {
      found_capability = true;
      break;
    }
  }
  EXPECT_TRUE(found_capability);
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_SkillsV2DisabledWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kSkillsWebViewV2Enabled);

  TestingProfile* profile = CreateTestingProfile();

  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  bool found_capability = false;
  for (const mojom::HostCapability& capability : state->host_capabilities) {
    if (capability == mojom::HostCapability::kSkillsV2) {
      found_capability = true;
      break;
    }
  }
  EXPECT_FALSE(found_capability);
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_EmbeddedPdfBytesExtractionDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      page_content_annotations::kGlicEmbeddedPdfBytesExtraction);

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(
      state->host_capabilities,
      Not(Contains(mojom::HostCapability::kEmbeddedPdfBytesExtraction)));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_EmbeddedPdfBytesExtractionEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      page_content_annotations::kGlicEmbeddedPdfBytesExtraction);

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

#if BUILDFLAG(ENABLE_PDF)
  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kEmbeddedPdfBytesExtraction));
#else
  EXPECT_THAT(
      state->host_capabilities,
      Not(Contains(mojom::HostCapability::kEmbeddedPdfBytesExtraction)));
#endif
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_NoWebviewCapability) {
  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kNoWebview));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_SendTabToSelfDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(mojom::features::kGlicSendTabToSelf);

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kSendTabToSelf)));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_SendTabToSelfEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(mojom::features::kGlicSendTabToSelf);

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kSendTabToSelf));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_ExecuteJsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(actor::kActorExecuteJsTool);

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kExecuteJs)));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_ExecuteJsEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(actor::kActorExecuteJsTool);

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kExecuteJs));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_ExecuteJsBlockedOnManagedProfile) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{actor::kActorExecuteJsTool, {}}},
      {actor::kActorExecuteJsForEnterprise});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(actor::kActorExecuteJsTool);
  ASSERT_TRUE(trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  TestingProfile* profile = CreateTestingProfile();
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::ManagementServiceFactory::GetForProfile(profile),
      policy::EnterpriseManagementAuthority::CLOUD);

  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kExecuteJs)));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  base::test::ScopedFeatureList enterprise_feature_list(
      actor::kActorExecuteJsForEnterprise);
  auto enabled_state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(enabled_state.get(), profile);
  EXPECT_THAT(enabled_state->host_capabilities,
              Contains(mojom::HostCapability::kExecuteJs));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_ExecuteJsBlockedOnManagedDevice) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({actor::kActorExecuteJsTool},
                                {actor::kActorExecuteJsForEnterprise});

  policy::ScopedManagementServiceOverrideForTesting platform_override(
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::DOMAIN_LOCAL);

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kExecuteJs)));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_PinCandidateSearchFilteringDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kGlicPinCandidateRankedSearch);

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(
      state->host_capabilities,
      Not(Contains(mojom::HostCapability::kPinCandidateSearchFiltering)));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_PinCandidateSearchFilteringEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kGlicPinCandidateRankedSearch);

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kPinCandidateSearchFiltering));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_DrivePickerEnabled) {
  base::test::ScopedFeatureList feature_list;
#if !BUILDFLAG(IS_ANDROID)
  feature_list.InitWithFeatures(
      {features::kGlicDrivePicker, omnibox::kDrivePickerV2Scope}, {});
#else
  feature_list.InitAndEnableFeature(features::kGlicDrivePicker);
#endif

  TestingProfile* profile = CreateTestingProfile("drive_picker_enabled");
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

#if !BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kDrivePicker));
#else
  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kDrivePicker)));
#endif
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_DrivePickerDisabledWhenFlagOff) {
  base::test::ScopedFeatureList feature_list;
#if !BUILDFLAG(IS_ANDROID)
  feature_list.InitWithFeatures({omnibox::kDrivePickerV2Scope},
                                {features::kGlicDrivePicker});
#else
  feature_list.InitAndDisableFeature(features::kGlicDrivePicker);
#endif

  TestingProfile* profile = CreateTestingProfile("drive_picker_flag_off");
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kDrivePicker)));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_DrivePickerDisabledWhenV2ScopeOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicDrivePicker},
                                {omnibox::kDrivePickerV2Scope});

  TestingProfile* profile = CreateTestingProfile("drive_picker_v2_off");
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kDrivePicker)));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_DrivePickerDisabledForGeic) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicDrivePicker, {}},
       {omnibox::kDrivePickerV2Scope, {}},
       {features::kGeic,
        {{features::kGeicGuestURL.name,
          "https://business.gemini.google/side-panel"}}}},
      {});

  TestingProfile* profile = CreateTestingProfile("drive_picker_geic");
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kDrivePicker)));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_ActionFirstSuggestionsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicActionFirstSuggestions);

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_FALSE(state->enable_action_first_suggestions);
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_ActionFirstSuggestionsEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicActionFirstSuggestions);

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_TRUE(state->enable_action_first_suggestions);
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_WakeTransportSessionDisabled) {
  TestingProfile* profile = CreateTestingProfile();
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({}, {features::kGlicWakeTransportSession,
                                       browser_actuator::kBrowserActuator});

    auto state = mojom::WebClientInitialState::New();
    PopulateGlobalClientInitialState(state.get(), profile);
    EXPECT_FALSE(state->enable_wake_transport_session);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicWakeTransportSession},
                                  {browser_actuator::kBrowserActuator});

    auto state = mojom::WebClientInitialState::New();
    PopulateGlobalClientInitialState(state.get(), profile);
    EXPECT_FALSE(state->enable_wake_transport_session);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({browser_actuator::kBrowserActuator},
                                  {features::kGlicWakeTransportSession});

    auto state = mojom::WebClientInitialState::New();
    PopulateGlobalClientInitialState(state.get(), profile);
    EXPECT_FALSE(state->enable_wake_transport_session);
  }
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_WakeTransportSessionEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGlicWakeTransportSession, browser_actuator::kBrowserActuator},
      {});

  TestingProfile* profile = CreateTestingProfile();
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_TRUE(state->enable_wake_transport_session);
}

TEST_F(GuestUtilTest, IsOriginAllowedGlicApiWildcardMatching) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicURLConfig,
        {{features::kGlicGuestURL.name, "https://cat.fun/party"}}},
       {features::kGlicCSPConfig,
        {{features::kGlicApiAllowedOrigins.name,
          "https://*.mouse.org https://dog.com"}}}},
      {});

  EXPECT_TRUE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://cat.fun/party")), &profile_));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://cat.fun:42/party")), &profile_));
  EXPECT_TRUE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://sub.mouse.org/party")), &profile_));
  EXPECT_TRUE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://inner.sub.mouse.org/party")),
      &profile_));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://sub.mouse.org:99/party")), &profile_));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://mouse.org")), &profile_));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://amouse.org")), &profile_));
  EXPECT_TRUE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://dog.com/party")), &profile_));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://dog.com:99/party")), &profile_));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("http://dog.com/party")), &profile_));
}

TEST_F(GuestUtilTest, GetGuestOriginBlockedReason) {
  ScopedBrowserLocale scoped_locale("en");
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicURLConfig,
        {{features::kGlicGuestURL.name, "http://localhost:8000/glic"}}}},
      {});

  // Unknown blocked URL.
  EXPECT_EQ(GetGuestOriginBlockedReason(GURL(), &profile_),
            ClientLoadErrorReason::kGuestOriginBlocked);
  EXPECT_EQ(GetGuestOriginBlockedReason(GURL("not a url"), &profile_),
            ClientLoadErrorReason::kGuestOriginBlocked);

  // Empty-document and other non-HTTP(S) schemes.
  EXPECT_EQ(GetGuestOriginBlockedReason(GURL("about:blank"), &profile_),
            ClientLoadErrorReason::kGuestOriginBlockedNonHttp);
  EXPECT_EQ(GetGuestOriginBlockedReason(GURL("chrome://newtab/"), &profile_),
            ClientLoadErrorReason::kGuestOriginBlockedNonHttp);
  EXPECT_EQ(GetGuestOriginBlockedReason(GURL("data:text/html,hi"), &profile_),
            ClientLoadErrorReason::kGuestOriginBlockedNonHttp);

  // The configured guest origin itself (here an HTTP dev URL that the
  // PrivilegedWebContents HTTPS guardrail rejects without --glic-dev).
  EXPECT_EQ(GetGuestOriginBlockedReason(
                GURL("http://localhost:8000/glic?hl=en"), &profile_),
            ClientLoadErrorReason::kGuestOriginBlockedGuestOrigin);
  EXPECT_EQ(GetGuestOriginBlockedReason(GURL("http://localhost:8000/other"),
                                        &profile_),
            ClientLoadErrorReason::kGuestOriginBlockedGuestOrigin);
  // A different port is a different origin.
  EXPECT_EQ(GetGuestOriginBlockedReason(GURL("http://localhost:8001/glic"),
                                        &profile_),
            ClientLoadErrorReason::kGuestOriginBlocked);

  // Google-associated domains outside the guest allowlist.
  EXPECT_EQ(
      GetGuestOriginBlockedReason(
          GURL("https://accounts.youtube.com/accounts/SetSID"), &profile_),
      ClientLoadErrorReason::kGuestOriginBlockedGoogleDomain);
  EXPECT_EQ(GetGuestOriginBlockedReason(
                GURL("https://support.google.com/gemini"), &profile_),
            ClientLoadErrorReason::kGuestOriginBlockedGoogleDomain);
  EXPECT_EQ(GetGuestOriginBlockedReason(GURL("https://accounts.google.de/"),
                                        &profile_),
            ClientLoadErrorReason::kGuestOriginBlockedGoogleDomain);
  // The `.google` TLD.
  EXPECT_EQ(GetGuestOriginBlockedReason(
                GURL("https://discoveryengine.cloud.google/"), &profile_),
            ClientLoadErrorReason::kGuestOriginBlockedGoogleDomain);
  EXPECT_EQ(
      GetGuestOriginBlockedReason(GURL("https://gemini.google/"), &profile_),
      ClientLoadErrorReason::kGuestOriginBlockedGoogleDomain);
  EXPECT_EQ(GetGuestOriginBlockedReason(GURL("https://notgoogle.example/"),
                                        &profile_),
            ClientLoadErrorReason::kGuestOriginBlocked);

  // Everything else is a third-party origin.
  EXPECT_EQ(
      GetGuestOriginBlockedReason(GURL("https://evil.example.com/"), &profile_),
      ClientLoadErrorReason::kGuestOriginBlocked);
  EXPECT_EQ(GetGuestOriginBlockedReason(
                GURL("https://login.microsoftonline.com/"), &profile_),
            ClientLoadErrorReason::kGuestOriginBlocked);
}

TEST_F(GuestUtilTest, ClassifyBlockedGoogleDomain) {
  // Invalid and non-HTTP(S) URLs fall back to kOther.
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL()), BlockedGoogleDomain::kOther);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("about:blank")),
            BlockedGoogleDomain::kOther);

  // Workforce Auth Portal hosts (checked before general .google / GEiC hosts).
  EXPECT_EQ(
      ClassifyBlockedGoogleDomain(GURL("https://auth.cloud.google/signin")),
      BlockedGoogleDomain::kWorkforceAuthPortal);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(
                GURL("https://auth.business.gemini.google/account-chooser")),
            BlockedGoogleDomain::kWorkforceAuthPortal);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(
                GURL("https://auth-staging.corp.cloud.google/signin")),
            BlockedGoogleDomain::kWorkforceAuthPortal);

  // Allowed Gemini Enterprise prod and pre-production hosts (checked before
  // general Cloud/Workspace hosts).
  EXPECT_EQ(ClassifyBlockedGoogleDomain(
                GURL("https://enterprise.gemini.google.com/side-panel")),
            BlockedGoogleDomain::kGeminiEnterpriseHost);
  EXPECT_EQ(
      ClassifyBlockedGoogleDomain(GURL("https://business.gemini.google/home")),
      BlockedGoogleDomain::kGeminiEnterpriseHost);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(
                GURL("https://gemini.cloud.google/side-panel")),
            BlockedGoogleDomain::kGeminiEnterpriseHost);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(
                GURL("https://business-staging.gemini.google/side-panel")),
            BlockedGoogleDomain::kGeminiEnterpriseHost);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(
                GURL("https://gemini-autopush.corp.cloud.google/work/")),
            BlockedGoogleDomain::kGeminiEnterpriseHost);

  // Gaia regional and cross-domain account hops.
  EXPECT_EQ(ClassifyBlockedGoogleDomain(
                GURL("https://accounts.youtube.com/accounts/SetSID")),
            BlockedGoogleDomain::kAccounts);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(
                GURL("https://accounts.google.de/ServiceLogin")),
            BlockedGoogleDomain::kAccounts);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(
                GURL("https://accounts.google.co.uk/CheckCookie")),
            BlockedGoogleDomain::kAccounts);

  // Consent and data-sharing gates.
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://consent.google.com/m")),
            BlockedGoogleDomain::kConsentOrDataSharing);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://consent.google.de/m")),
            BlockedGoogleDomain::kConsentOrDataSharing);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://consent.youtube.com/m")),
            BlockedGoogleDomain::kConsentOrDataSharing);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://gds.google.com/web")),
            BlockedGoogleDomain::kConsentOrDataSharing);

  // Account management, activity, family, and billing/subscription pages.
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://myaccount.google.com/")),
            BlockedGoogleDomain::kAccountOrBilling);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(
                GURL("https://myactivity.google.com/product/gemini")),
            BlockedGoogleDomain::kAccountOrBilling);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://families.google.com/")),
            BlockedGoogleDomain::kAccountOrBilling);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://one.google.com/ai")),
            BlockedGoogleDomain::kAccountOrBilling);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://payments.google.com/")),
            BlockedGoogleDomain::kAccountOrBilling);

  // Support and policy pages.
  EXPECT_EQ(
      ClassifyBlockedGoogleDomain(GURL("https://support.google.com/gemini")),
      BlockedGoogleDomain::kSupportOrPolicies);
  EXPECT_EQ(
      ClassifyBlockedGoogleDomain(GURL("https://policies.google.com/privacy")),
      BlockedGoogleDomain::kSupportOrPolicies);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://safety.google/")),
            BlockedGoogleDomain::kSupportOrPolicies);

  // Regional Google Search and /sorry/ hosts.
  EXPECT_EQ(
      ClassifyBlockedGoogleDomain(GURL("https://www.google.co.uk/sorry/index")),
      BlockedGoogleDomain::kGoogleSearchOrSorry);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://google.com/")),
            BlockedGoogleDomain::kGoogleSearchOrSorry);
  EXPECT_EQ(
      ClassifyBlockedGoogleDomain(GURL("https://ipv4.google.com/sorry/index")),
      BlockedGoogleDomain::kGoogleSearchOrSorry);

  // Other Cloud, Workspace, and Gemini .google hosts.
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://console.cloud.google/")),
            BlockedGoogleDomain::kCloudOrWorkspace);
  EXPECT_EQ(
      ClassifyBlockedGoogleDomain(GURL("https://console.cloud.google.com/")),
      BlockedGoogleDomain::kCloudOrWorkspace);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://workspace.google.com/")),
            BlockedGoogleDomain::kCloudOrWorkspace);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://gemini.google/")),
            BlockedGoogleDomain::kCloudOrWorkspace);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://docs.google.com/")),
            BlockedGoogleDomain::kCloudOrWorkspace);

  // Uncategorized Google-associated domains fall back to kOther.
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://www.youtube.com/")),
            BlockedGoogleDomain::kOther);
  EXPECT_EQ(ClassifyBlockedGoogleDomain(GURL("https://oauth2.googleapis.com/")),
            BlockedGoogleDomain::kOther);
}

TEST_F(GuestUtilTest, IsOriginAllowedGlicApiPortMatching) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicURLConfig,
        {{features::kGlicGuestURL.name, "https://cat.fun/party"}}},
       {features::kGlicCSPConfig,
        {{features::kGlicApiAllowedOrigins.name,
          "https://dog.com:8080 http://cat.fun"}}}},
      {});

  EXPECT_TRUE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://dog.com:8080/party")), &profile_));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://dog.com:99/party")), &profile_));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("http://cat.fun:42")), &profile_));
  EXPECT_TRUE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("http://cat.fun:80")), &profile_));
}

TEST_F(GuestUtilTest, IsOriginAllowedGlicApiDevMode) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicURLConfig,
        {{features::kGlicGuestURL.name, "https://cat.fun/party"}}},
       {features::kGlicCSPConfig,
        {{features::kGlicApiAllowedOrigins.name, ""}}}},
      {});
  base::CommandLine::ForCurrentProcess()->AppendSwitch(::switches::kGlicDev);

  EXPECT_TRUE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://cat.fun/party")), &profile_));
  EXPECT_TRUE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://dog.fun/")), &profile_));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("data:text/html,hello")), &profile_));
}

TEST_F(GuestUtilTest, IsOriginAllowedGlicApiHttp) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicURLConfig,
        {{features::kGlicGuestURL.name, "http://test.com"}}}},
      {});

  EXPECT_TRUE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("http://test.com")), &profile_));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("https://test.com")), &profile_));
  EXPECT_FALSE(IsOriginAllowedGlicApi(
      url::Origin::Create(GURL("http://other.com")), &profile_));
}

TEST_F(GuestUtilTest, IsGuestOriginAllowedWildcardMatching) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicURLConfig,
        {{features::kGlicGuestURL.name, "https://cat.fun/party"}}},
       {features::kGlicCSPConfig,
        {{features::kGlicAllowedOriginsOverride.name,
          "https://*.mouse.org https://dog.com"}}}},
      {});

  // Primary guest URL is allowed via IsOriginAllowedGlicApi.
  EXPECT_TRUE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://cat.fun/party")), &profile_));
  EXPECT_TRUE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://cat.fun/other")), &profile_));
  // Allowed origins wildcard matching.
  EXPECT_TRUE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://sub.mouse.org/party")), &profile_));
  EXPECT_TRUE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://inner.sub.mouse.org/party")),
      &profile_));
  EXPECT_FALSE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://mouse.org")), &profile_));
  EXPECT_FALSE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://amouse.org")), &profile_));
  EXPECT_TRUE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://dog.com/party")), &profile_));
  EXPECT_FALSE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://dog.com:99/party")), &profile_));
  EXPECT_FALSE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("http://dog.com/party")), &profile_));
  EXPECT_FALSE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://evil.com")), &profile_));
}

TEST_F(GuestUtilTest, IsGuestOriginAllowedAuthOrigins) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicURLConfig,
        {{features::kGlicGuestURL.name, "https://cat.fun/party"}}},
       {features::kGlicCSPConfig,
        {{features::kGlicAllowedOriginsOverride.name, ""},
         {features::kGlicApiAllowedOrigins.name, ""}}}},
      {});

  EXPECT_TRUE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://login.corp.google.com")), &profile_));
  EXPECT_TRUE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://accounts.google.com")), &profile_));
  EXPECT_TRUE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://accounts.googlers.com")), &profile_));
  EXPECT_TRUE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://gaiastaging.corp.google.com")),
      &profile_));

  // Disallow HTTP auth origins.
  EXPECT_FALSE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("http://accounts.google.com")), &profile_));

  // Disallow attacker spoofing domain.
  EXPECT_FALSE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://accounts.google.com.attacker.com")),
      &profile_));
}

TEST_F(GuestUtilTest, IsGuestOriginAllowedOpaqueOrigin) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicURLConfig,
        {{features::kGlicGuestURL.name, "https://cat.fun/party"}}},
       {features::kGlicCSPConfig,
        {{features::kGlicAllowedOriginsOverride.name, "https://dog.com"}}}},
      {});
  base::CommandLine::ForCurrentProcess()->AppendSwitch(::switches::kGlicDev);

  EXPECT_FALSE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("data:text/html,hello")), &profile_));
}

TEST_F(GuestUtilTest, IsGuestOriginAllowedCorpOrigins) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kGlicURLConfig,
        {{features::kGlicGuestURL.name, "https://cat.fun/party"}}},
       {features::kGlicCSPConfig,
        {{features::kGlicAllowedOriginsOverride.name, ""},
         {features::kGlicApiAllowedOrigins.name, ""}}}},
      {});

  EXPECT_TRUE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://gemini.corp.google.com")), &profile_));
  EXPECT_TRUE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://subdomain.corp.google.com")),
      &profile_));
  EXPECT_FALSE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("http://gemini.corp.google.com")), &profile_));
  EXPECT_FALSE(IsGuestOriginAllowed(
      url::Origin::Create(GURL("https://corp.google.com.attacker.com")),
      &profile_));
}

TEST_F(GuestUtilTest, GetOnboardingArm) {
  EXPECT_EQ(GetOnboardingArm(nullptr), std::nullopt);

  // By default, FRE has not been completed.
  EXPECT_EQ(GetOnboardingArm(&profile_), "2");

  // When FRE is completed, onboarding arm is nullopt.
  profile_.GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  EXPECT_EQ(GetOnboardingArm(&profile_), std::nullopt);
}

TEST_F(GuestUtilTest, PopulateGlobalClientInitialState_OnboardingArm2) {
  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), &profile_);
  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kTrustFirstOnboardingArm2));

  profile_.GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  auto state_completed = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state_completed.get(), &profile_);
  EXPECT_THAT(state_completed->host_capabilities,
              Not(Contains(mojom::HostCapability::kTrustFirstOnboardingArm2)));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_ConsumerOnlyCapabilitiesForGemini) {
  TestingProfile* profile = CreateTestingProfile();
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kGlicCaptureRegion, features::kGlicDynamicChromeTools,
         features::kGlicLiveMode},
        {});

    auto state = mojom::WebClientInitialState::New();
    PopulateGlobalClientInitialState(state.get(), profile);

    EXPECT_TRUE(state->enable_capture_region);
    EXPECT_THAT(state->host_capabilities,
                Not(Contains(mojom::HostCapability::kNoLiveMode)));
#if !BUILDFLAG(IS_ANDROID)
    EXPECT_THAT(state->host_capabilities,
                Contains(mojom::HostCapability::kChromeTools));
#else
    EXPECT_THAT(state->host_capabilities,
                Not(Contains(mojom::HostCapability::kChromeTools)));
#endif
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({}, {features::kGlicLiveMode});

    auto state = mojom::WebClientInitialState::New();
    PopulateGlobalClientInitialState(state.get(), profile);

    EXPECT_THAT(state->host_capabilities,
                Contains(mojom::HostCapability::kNoLiveMode));
  }
}

// The capture region (selection overlay), Chrome tools, live mode, and waking
// transport sessions are consumer-only.
TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_NoConsumerOnlyCapabilitiesForGeic) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGeic, features::kGlicCaptureRegion,
       features::kGlicDynamicChromeTools, features::kGlicLiveMode,
       features::kGlicWakeTransportSession, browser_actuator::kBrowserActuator},
      {});
  TestingProfile* profile = CreateTestingProfileWithGeicPolicyUrl(
      "https://business.gemini.google/home/cid/abc123");
  ASSERT_EQ(GetGlicProviderSpec(profile).GetSettingsSectionId(),
            kGeminiEnterpriseSettingsSectionId);

  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_FALSE(state->enable_capture_region);
  EXPECT_FALSE(state->enable_wake_transport_session);
  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kChromeTools)));
  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kNoLiveMode));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_ActorEnabledForGemini) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGlicActor, features::kGlicWebActuationSetting,
       glic::mojom::features::kGlicActorTabContext,
       features::kGlicActorAutofillOneTimePassword,
       features::kFedCmEmbedderInitiatedLogin, actor::kActorExecuteJsTool},
      {});

  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), CreateTestingProfile());

  EXPECT_TRUE(state->enable_act_in_focused_tab);
  EXPECT_TRUE(state->enable_get_context_actor);
  EXPECT_TRUE(state->enable_web_actuation_setting_feature);
  EXPECT_TRUE(state->enable_gmail_otp_opt_in);
  EXPECT_TRUE(state->enable_gmail_otp_confirmation);
  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kAutoLoginSignInWithGoogle));
  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kAttemptOtpFilling));
  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kExecuteJs));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_ActorDisabledForGeic) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGeic, features::kGlicActor,
       features::kGlicWebActuationSetting,
       glic::mojom::features::kGlicActorTabContext,
       features::kGlicActorAutofillOneTimePassword,
       features::kFedCmEmbedderInitiatedLogin, actor::kActorExecuteJsTool},
      {features::kGeicActuation});
  TestingProfile* profile = CreateTestingProfileWithGeicPolicyUrl(
      "https://business.gemini.google/home/cid/abc123");
  ASSERT_EQ(GetGlicProviderSpec(profile).GetSettingsSectionId(),
            kGeminiEnterpriseSettingsSectionId);

  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_FALSE(state->enable_act_in_focused_tab);
  EXPECT_FALSE(state->enable_get_context_actor);
  EXPECT_FALSE(state->enable_web_actuation_setting_feature);
  EXPECT_FALSE(state->actuation_on_web_setting_enabled);
  EXPECT_FALSE(state->can_act_on_web);
  EXPECT_FALSE(state->enable_gmail_otp_opt_in);
  EXPECT_FALSE(state->enable_gmail_otp_confirmation);
  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kAutoLoginSignInWithGoogle)));
  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kAttemptOtpFilling)));
  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kExecuteJs)));
}

TEST_F(GuestUtilMultiInstanceTest,
       PopulateGlobalClientInitialState_ActorEnabledForGeicWithFlag) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGeic, features::kGeicActuation, features::kGlicActor,
       features::kGlicWebActuationSetting,
       glic::mojom::features::kGlicActorTabContext,
       features::kGlicActorAutofillOneTimePassword,
       features::kFedCmEmbedderInitiatedLogin, actor::kActorExecuteJsTool},
      {actor::kActorExecuteJsForEnterprise});
  TestingProfile* profile = CreateTestingProfileWithGeicPolicyUrl(
      "https://business.gemini.google/home/cid/abc123",
      "geic_actuation_profile");
  ASSERT_EQ(GetGlicProviderSpec(profile).GetSettingsSectionId(),
            kGeminiEnterpriseSettingsSectionId);

  auto state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(state.get(), profile);

  EXPECT_TRUE(state->enable_act_in_focused_tab);
  EXPECT_TRUE(state->enable_get_context_actor);
  EXPECT_TRUE(state->enable_web_actuation_setting_feature);
  EXPECT_TRUE(state->enable_gmail_otp_opt_in);
  EXPECT_TRUE(state->enable_gmail_otp_confirmation);
  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kAutoLoginSignInWithGoogle));
  EXPECT_THAT(state->host_capabilities,
              Contains(mojom::HostCapability::kAttemptOtpFilling));
  // GEiC-latched profiles are treated as enterprise, so `kExecuteJs` requires
  // `kActorExecuteJsForEnterprise` even when the browser/device is unmanaged.
  EXPECT_THAT(state->host_capabilities,
              Not(Contains(mojom::HostCapability::kExecuteJs)));

  base::test::ScopedFeatureList enterprise_feature_list(
      actor::kActorExecuteJsForEnterprise);
  auto enabled_state = mojom::WebClientInitialState::New();
  PopulateGlobalClientInitialState(enabled_state.get(), profile);
  EXPECT_THAT(enabled_state->host_capabilities,
              Contains(mojom::HostCapability::kExecuteJs));
}

TEST_F(GuestUtilMultiInstanceTest,
       IsGuestOriginAllowedPermitsPairedWorkforceAuthOriginOnly) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGeic);
  TestingProfile* profile = CreateTestingProfileWithGeicPolicyUrl(
      "https://vertexaisearch.cloud.google/home/cid/abc123");

  const url::Origin paired_auth_origin =
      url::Origin::Create(GURL("https://auth.cloud.google"));
  const url::Origin unpaired_auth_origin =
      url::Origin::Create(GURL("https://auth.business.gemini.google"));

  EXPECT_TRUE(IsPairedWorkforceAuthOrigin(paired_auth_origin, profile));
  EXPECT_FALSE(IsPairedWorkforceAuthOrigin(unpaired_auth_origin, profile));
  EXPECT_TRUE(IsGuestOriginAllowed(paired_auth_origin, profile));
  EXPECT_FALSE(IsGuestOriginAllowed(unpaired_auth_origin, profile));
}

TEST_F(GuestUtilMultiInstanceTest,
       IsOriginAllowedGlicApiDeniesPairedWorkforceAuthOrigin) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGeic);
  TestingProfile* profile = CreateTestingProfileWithGeicPolicyUrl(
      "https://vertexaisearch.cloud.google/home/cid/abc123");

  const url::Origin paired_auth_origin =
      url::Origin::Create(GURL("https://auth.cloud.google"));
  EXPECT_TRUE(IsGuestOriginAllowed(paired_auth_origin, profile));
  EXPECT_FALSE(IsOriginAllowedGlicApi(paired_auth_origin, profile));
}

// A blocked guest navigation is classified as `kSignInRequired` (with the
// paired Workforce Auth Portal URL) when its redirect chain visited the
// portal, and otherwise as `kOriginBlocked` with the blocked navigation's own
// URL (which `GetGuestOriginBlockedReason()` then classifies further).
TEST_F(GuestUtilMultiInstanceTest, ClassifyBlockedGuestNavigation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGeic);
  TestingProfile* profile = CreateTestingProfileWithGeicPolicyUrl(
      "https://vertexaisearch.cloud.google/home/cid/abc123");
  content::RenderViewHostTestEnabler rvh_enabler;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile, nullptr);

  const GURL side_panel_url("https://vertexaisearch.cloud.google/side-panel");
  const GURL third_party_url("https://login.microsoftonline.com/common");
  const GURL google_domain_url("https://accounts.youtube.com/accounts/SetSID");
  const GURL workforce_auth_url("https://auth.cloud.google/signin?x=1");

  // Direct redirect to an off-allowlist third-party origin.
  {
    content::MockNavigationHandle handle(web_contents.get());
    handle.set_url(third_party_url);
    handle.set_redirect_chain({side_panel_url, third_party_url});
    BlockedGuestNavigation blocked = ClassifyBlockedGuestNavigation(handle);
    EXPECT_EQ(blocked.page_type, mojom::GuestPageType::kOriginBlocked);
    EXPECT_EQ(blocked.blocked_url, third_party_url);
  }

  // Direct redirect to a Google-associated domain outside the allowlist.
  {
    content::MockNavigationHandle handle(web_contents.get());
    handle.set_url(google_domain_url);
    handle.set_redirect_chain({side_panel_url, google_domain_url});
    BlockedGuestNavigation blocked = ClassifyBlockedGuestNavigation(handle);
    EXPECT_EQ(blocked.page_type, mojom::GuestPageType::kOriginBlocked);
    EXPECT_EQ(blocked.blocked_url, google_domain_url);
  }

  // Non-HTTP(S) navigation (e.g. "Go back" from an interstitial).
  {
    content::MockNavigationHandle handle(web_contents.get());
    handle.set_url(GURL("about:blank"));
    handle.set_redirect_chain({GURL("about:blank")});
    BlockedGuestNavigation blocked = ClassifyBlockedGuestNavigation(handle);
    EXPECT_EQ(blocked.page_type, mojom::GuestPageType::kOriginBlocked);
    EXPECT_EQ(blocked.blocked_url, GURL("about:blank"));
  }

  // Redirect to a third-party IdP via the paired Workforce Auth Portal.
  {
    content::MockNavigationHandle handle(web_contents.get());
    handle.set_url(third_party_url);
    handle.set_redirect_chain(
        {side_panel_url, workforce_auth_url, third_party_url});
    BlockedGuestNavigation blocked = ClassifyBlockedGuestNavigation(handle);
    EXPECT_EQ(blocked.page_type, mojom::GuestPageType::kSignInRequired);
    EXPECT_EQ(blocked.blocked_url, workforce_auth_url);
  }
}

TEST_F(GuestUtilTest, GetSsrMode_NullProfileIsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicSsr, features::kGlicFreSsr},
                                {});

  EXPECT_EQ(GetSsrMode(/*profile=*/nullptr), SsrMode::kDisabled);
  EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(
      /*profile=*/nullptr, /*guest_main_page_loaded=*/false));
  EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(
      /*profile=*/nullptr, /*guest_main_page_loaded=*/true));
}

TEST_F(GuestUtilTest, GetSsrMode_IndependentConsentedAndFreSsrFlags) {
  auto set_consented = [&](bool consented) {
    profile_.GetPrefs()->SetInteger(
        prefs::kGlicCompletedFre,
        static_cast<int>(consented ? prefs::FreStatus::kCompleted
                                   : prefs::FreStatus::kNotStarted));
    ASSERT_EQ(GlicEnabling::HasConsentedForProfile(&profile_), consented);
  };

  // Both flags disabled.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({},
                                  {features::kGlicSsr, features::kGlicFreSsr});
    set_consented(true);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kDisabled);
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, true));

    set_consented(false);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kDisabled);
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, true));
  }

  // kGlicSsr alone (default show_loader_until_main_page_onload=false).
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicSsr},
                                  {features::kGlicFreSsr});
    set_consented(true);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kDisableLoaderImmediately);
    EXPECT_TRUE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_TRUE(ShouldDisableLoadingOverlayForSsr(&profile_, true));

    set_consented(false);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kDisabled);
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, true));
  }

  // kGlicSsr alone with show_loader_until_main_page_onload=true.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kGlicSsr,
          {{features::kGlicShowLoaderUntilMainPageOnload.name, "true"}}}},
        {features::kGlicFreSsr});
    set_consented(true);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kShowLoaderUntilMainPageOnload);
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_TRUE(ShouldDisableLoadingOverlayForSsr(&profile_, true));

    set_consented(false);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kDisabled);
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, true));
  }

  // kGlicFreSsr alone (default show_loader_until_main_page_onload=true).
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicFreSsr},
                                  {features::kGlicSsr});
    set_consented(true);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kDisabled);
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, true));

    set_consented(false);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kShowLoaderUntilMainPageOnload);
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_TRUE(ShouldDisableLoadingOverlayForSsr(&profile_, true));
  }

  // kGlicFreSsr alone with show_loader_until_main_page_onload=false.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kGlicFreSsr,
          {{features::kGlicFreSsrShowLoaderUntilMainPageOnload.name,
            "false"}}}},
        {features::kGlicSsr});
    set_consented(true);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kDisabled);
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, true));

    set_consented(false);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kDisableLoaderImmediately);
    EXPECT_TRUE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_TRUE(ShouldDisableLoadingOverlayForSsr(&profile_, true));
  }

  // Both flags enabled with independent loader params: consented uses
  // kGlicShowLoaderUntilMainPageOnload and unconsented uses
  // kGlicFreSsrShowLoaderUntilMainPageOnload.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kGlicSsr,
          {{features::kGlicShowLoaderUntilMainPageOnload.name, "true"}}},
         {features::kGlicFreSsr,
          {{features::kGlicFreSsrShowLoaderUntilMainPageOnload.name,
            "false"}}}},
        {});
    set_consented(true);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kShowLoaderUntilMainPageOnload);
    EXPECT_FALSE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_TRUE(ShouldDisableLoadingOverlayForSsr(&profile_, true));

    set_consented(false);
    EXPECT_EQ(GetSsrMode(&profile_), SsrMode::kDisableLoaderImmediately);
    EXPECT_TRUE(ShouldDisableLoadingOverlayForSsr(&profile_, false));
    EXPECT_TRUE(ShouldDisableLoadingOverlayForSsr(&profile_, true));
  }
}

TEST_F(GuestUtilMultiInstanceTest, GetSsrMode_GeicProviderRespectsGeicSsrOnly) {
  base::test::ScopedFeatureList geic_feature_list(features::kGeic);
  TestingProfile* profile = CreateTestingProfileWithGeicPolicyUrl(
      "https://business.gemini.google/home/cid/abc123", "geic_ssr_profile");
  ASSERT_EQ(GetGlicProviderSpec(profile).GetSettingsSectionId(),
            kGeminiEnterpriseSettingsSectionId);

  // Consumer flags do not enable SSR for GEiC.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicSsr, features::kGlicFreSsr},
                                  {features::kGeicSsr});
    EXPECT_EQ(GetSsrMode(profile), SsrMode::kDisabled);
  }

  // Unconsented GEiC stays disabled even with kGeicSsr and kGlicFreSsr enabled
  // because GEiC does not support FRE SSR.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGeicSsr, features::kGlicFreSsr},
                                  {});
    ASSERT_FALSE(GlicEnabling::HasConsentedForProfile(profile));
    EXPECT_EQ(GetSsrMode(profile), SsrMode::kDisabled);
  }

  // Consented GEiC follows kGeicSsr.
  GetGlicProviderSpec(profile).GetFreStore().SetStatus(
      profile, prefs::FreStatus::kCompleted);
  ASSERT_TRUE(GlicEnabling::HasConsentedForProfile(profile));
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kGeicSsr, {}},
         {features::kGlicSsr,
          {{features::kGlicShowLoaderUntilMainPageOnload.name, "true"}}}},
        {});
    EXPECT_EQ(GetSsrMode(profile), SsrMode::kShowLoaderUntilMainPageOnload);
  }
}
}  // namespace

}  // namespace glic
