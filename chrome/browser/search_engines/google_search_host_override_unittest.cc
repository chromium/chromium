// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/search_engines/google_search_host_override.h"

#include <memory>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/metrics/field_trial.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_test_util.h"
#include "chrome/test/base/testing_profile.h"
#include "components/google/core/common/search_host_override.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_data_util.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"
#include "url/gurl.h"

namespace {

constexpr char kSearchUrl[] = "https://www.google.com/search?q=test";
constexpr char kOverriddenSearchUrl[] = "https://alt.google.com/search?q=test";

class ApplyGoogleSearchHostOverrideForProfileTest : public testing::Test {
 protected:
  ApplyGoogleSearchHostOverrideForProfileTest() {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        TemplateURLServiceFactory::GetInstance(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    profile_ = builder.Build();
    // The initial default search engine depends on the country.
    template_url_service().SetUserSelectedDefaultSearchProvider(
        template_url_service().Add(std::make_unique<TemplateURL>(
            *TemplateURLDataFromPrepopulatedEngine(
                TemplateURLPrepopulateData::google))));
  }

  void EnableGoogleSearchHostOverride() {
    feature_list_.InitAndEnableFeatureWithParameters(
        google_util::kGoogleSearchHostOverride,
        {{google_util::kGoogleSearchHostOverrideHostname.name,
          "alt.google.com"}});
  }

  static bool IsTrialActive() {
    base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
        google_util::kGoogleSearchHostOverride);
    CHECK(trial);
    return base::FieldTrialList::IsTrialActive(trial->trial_name());
  }

  TemplateURLService& template_url_service() {
    return *TemplateURLServiceFactory::GetForProfile(profile_.get());
  }

  TestingProfile& profile() { return *profile_; }

 private:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  base::test::ScopedFeatureList feature_list_;
};

// Checks that the URL is unchanged while the override is disabled.
TEST_F(ApplyGoogleSearchHostOverrideForProfileTest, Disabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(google_util::kGoogleSearchHostOverride);
  EXPECT_EQ(GURL(kSearchUrl), ApplyGoogleSearchHostOverrideForProfile(
                                  profile(), GURL(kSearchUrl)));
}

// Checks that the built-in Google engine moves Google base URL host URLs to the
// override host and leaves other hosts.
TEST_F(ApplyGoogleSearchHostOverrideForProfileTest, BuiltInGoogle) {
  EnableGoogleSearchHostOverride();
  EXPECT_EQ(GURL(kOverriddenSearchUrl), ApplyGoogleSearchHostOverrideForProfile(
                                            profile(), GURL(kSearchUrl)));
  const GURL other_url("https://other.google.com/search?q=test");
  EXPECT_EQ(other_url,
            ApplyGoogleSearchHostOverrideForProfile(profile(), other_url));
}

// Checks that non-matching scheme, port, or host URLs stay unchanged without
// activating the trial.
TEST_F(ApplyGoogleSearchHostOverrideForProfileTest,
       NonMatchingUrlDoesNotActivateTrial) {
  EnableGoogleSearchHostOverride();
  for (const char* url_str : {
           "http://www.google.com/search?q=test",
           "https://www.google.com:8443/search?q=test",
           "https://other.google.com/search?q=test",
           "blob:https://www.google.com/00000000-0000-0000-0000-000000000000",
       }) {
    const GURL url(url_str);
    EXPECT_EQ(url, ApplyGoogleSearchHostOverrideForProfile(profile(), url))
        << url_str;
    EXPECT_FALSE(IsTrialActive()) << url_str;
  }
}

// Checks that other engines keep the URL without activating the trial.
TEST_F(ApplyGoogleSearchHostOverrideForProfileTest, CustomEngine) {
  TemplateURLData data;
  data.SetShortName(u"custom");
  data.SetKeyword(u"custom");
  data.SetURL("https://custom.com/search?q={searchTerms}");
  template_url_service().SetUserSelectedDefaultSearchProvider(
      template_url_service().Add(std::make_unique<TemplateURL>(data)));
  EnableGoogleSearchHostOverride();
  EXPECT_EQ(GURL(kSearchUrl), ApplyGoogleSearchHostOverrideForProfile(
                                  profile(), GURL(kSearchUrl)));
  EXPECT_FALSE(IsTrialActive());
}

// Checks that Google set by policy keeps the URL, like its search URL, without
// activating the trial.
TEST_F(ApplyGoogleSearchHostOverrideForProfileTest, PolicyGoogle) {
  // DefaultSearchPolicyHandler sets Google without a prepopulate ID.
  std::unique_ptr<TemplateURLData> google =
      TemplateURLDataFromPrepopulatedEngine(TemplateURLPrepopulateData::google);
  google->prepopulate_id = 0;
  google->policy_origin = TemplateURLData::PolicyOrigin::kDefaultSearchProvider;
  SetManagedDefaultSearchPreferences(*google, /*enabled=*/true, &profile());
  EnableGoogleSearchHostOverride();
  EXPECT_EQ(GURL(kSearchUrl), ApplyGoogleSearchHostOverrideForProfile(
                                  profile(), GURL(kSearchUrl)));
  EXPECT_FALSE(IsTrialActive());
}

// Checks that an off-the-record profile follows its original profile, which
// shares its TemplateURLService.
TEST_F(ApplyGoogleSearchHostOverrideForProfileTest, OffTheRecord) {
  EnableGoogleSearchHostOverride();
  Profile& otr_profile =
      *profile().GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(GURL(kOverriddenSearchUrl), ApplyGoogleSearchHostOverrideForProfile(
                                            otr_profile, GURL(kSearchUrl)));
}

// Checks that profiles without TemplateURLService in tests keep the URL.
TEST(ApplyGoogleSearchHostOverrideForProfileWithoutServiceTest, KeepsUrl) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      google_util::kGoogleSearchHostOverride,
      {{google_util::kGoogleSearchHostOverrideHostname.name,
        "alt.google.com"}});
  EXPECT_EQ(GURL(kSearchUrl),
            ApplyGoogleSearchHostOverrideForProfile(profile, GURL(kSearchUrl)));
}

}  // namespace
