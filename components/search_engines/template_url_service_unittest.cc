// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/template_url_service.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_ostream_operators.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/google/core/common/search_host_override.h"
#include "components/regional_capabilities/regional_capabilities_switches.h"
#include "components/search_engines/choice_made_location.h"
#include "components/search_engines/default_search_manager.h"
#include "components/search_engines/keyword_web_data_service.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_service.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_utils.h"
#include "components/search_engines/search_engine_type.h"
#include "components/search_engines/search_engines_pref_names.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/search_engines_test_util.h"
#include "components/search_engines/search_terms_data.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_data_util.h"
#include "components/search_engines/template_url_id.h"
#include "components/search_engines/template_url_prepopulate_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_service_client.h"
#include "components/search_engines/template_url_service_observer.h"
#include "components/search_engines/template_url_service_test_util.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"
#include "url/gurl.h"
#include "url/origin.h"

class TemplateURLServiceUnitTest : public TemplateURLServiceUnitTestBase {};

TEST_F(TemplateURLServiceUnitTest, SessionToken) {
  // Subsequent calls always get the same token.
  std::string token = template_url_service().GetSessionToken();
  std::string token2 = template_url_service().GetSessionToken();
  EXPECT_EQ(token, token2);
  EXPECT_FALSE(token.empty());

  // Calls do not regenerate a token.
  template_url_service().current_token_ = "PRE-EXISTING TOKEN";
  token = template_url_service().GetSessionToken();
  EXPECT_EQ(token, "PRE-EXISTING TOKEN");

  // ... unless the token has expired.
  template_url_service().current_token_.clear();
  const base::TimeDelta kSmallDelta = base::Milliseconds(1);
  template_url_service().token_expiration_time_ =
      base::TimeTicks::Now() - kSmallDelta;
  token = template_url_service().GetSessionToken();
  EXPECT_FALSE(token.empty());
  EXPECT_EQ(token, template_url_service().current_token_);

  // ... or cleared.
  template_url_service().current_token_.clear();
  template_url_service().ClearSessionToken();
  token = template_url_service().GetSessionToken();
  EXPECT_FALSE(token.empty());
  EXPECT_EQ(token, template_url_service().current_token_);

  // The expiration time is always updated.
  template_url_service().GetSessionToken();
  base::TimeTicks expiration_time_1 =
      template_url_service().token_expiration_time_;
  base::PlatformThread::Sleep(kSmallDelta);
  template_url_service().GetSessionToken();
  base::TimeTicks expiration_time_2 =
      template_url_service().token_expiration_time_;
  EXPECT_GT(expiration_time_2, expiration_time_1);
  EXPECT_GE(expiration_time_2, expiration_time_1 + kSmallDelta);
}

TEST_F(TemplateURLServiceUnitTest, UpdateUserSelectedDefaultSearchEnginePref) {
  template_url_service().Load();
  TemplateURLServiceLoadWaiter().WaitForLoadComplete(template_url_service());

  // Add a new search engine.
  TemplateURLData data;
  data.SetShortName(u"custom");
  data.SetKeyword(u"custom");
  data.SetURL("https://custom.com/search?q={searchTerms}");
  data.sync_guid = "custom-guid";

  TemplateURL* turl =
      template_url_service().Add(std::make_unique<TemplateURL>(data));

  // Make it the default search provider.
  template_url_service().SetUserSelectedDefaultSearchProvider(
      turl, search_engines::ChoiceMadeLocation::kOther);

  EXPECT_EQ("https://custom.com/search?q={searchTerms}",
            template_url_service().GetDefaultSearchProvider()->url());

  // Update the search engine URL.
  template_url_service().ResetTemplateURL(
      turl, u"custom2", u"custom2",
      "https://custom2.com/search2?q={searchTerms}");

  // Verify the updated URL in the TemplateURLService.
  EXPECT_EQ("https://custom2.com/search2?q={searchTerms}",
            template_url_service().GetDefaultSearchProvider()->url());

  // Verify the updated URL in the preferences.
  const auto& dict = pref_service().GetDict(
      DefaultSearchManager::kDefaultSearchProviderDataPrefName);
  const std::string* pref_url = dict.FindString(DefaultSearchManager::kURL);
  ASSERT_TRUE(pref_url);
  EXPECT_EQ("https://custom2.com/search2?q={searchTerms}", *pref_url);
}

// Regression test: the engine type cached by TemplateURL::GetEngineType() must
// be invalidated when the engine's URL is changed through Update().
TEST_F(TemplateURLServiceUnitTest, EngineTypeUpdatedAfterResetTemplateURL) {
  template_url_service().Load();
  TemplateURLServiceLoadWaiter().WaitForLoadComplete(template_url_service());

  TemplateURLData data;
  data.SetShortName(u"custom");
  data.SetKeyword(u"custom");
  data.SetURL("https://www.google.com/search?q={searchTerms}");
  TemplateURL* turl =
      template_url_service().Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(turl);
  EXPECT_EQ(SEARCH_ENGINE_GOOGLE,
            turl->GetEngineType(template_url_service().search_terms_data()));

  template_url_service().ResetTemplateURL(
      turl, u"custom", u"custom", "https://example.com/search?q={searchTerms}");

  EXPECT_EQ("https://example.com/search?q={searchTerms}", turl->url());
  EXPECT_EQ(SEARCH_ENGINE_OTHER,
            turl->GetEngineType(template_url_service().search_terms_data()));
}

TEST_F(TemplateURLServiceUnitTest, UpdateRecommendedDefaultSearchEnginePref) {
  template_url_service().Load();
  TemplateURLServiceLoadWaiter().WaitForLoadComplete(template_url_service());

  // Set recommended policy DSE with valid data.
  TemplateURLData data;
  data.SetShortName(u"recommended");
  data.SetKeyword(u"recommended");
  data.SetURL("https://recommended.com/search?q={searchTerms}");
  data.sync_guid = "recommended-guid";

  base::DictValue entry = TemplateURLDataToDictionary(data);
  static_cast<sync_preferences::TestingPrefServiceSyncable*>(&pref_service())
      ->SetRecommendedPref(
          DefaultSearchManager::kDefaultSearchProviderDataPrefName,
          std::move(entry));

  const TemplateURL* recommended_dse =
      template_url_service().GetDefaultSearchProvider();
  ASSERT_TRUE(recommended_dse);
  EXPECT_EQ("https://recommended.com/search?q={searchTerms}",
            recommended_dse->url());
  EXPECT_EQ(DefaultSearchManager::FROM_POLICY_RECOMMENDED,
            template_url_service().default_search_provider_source());

  TemplateURL* turl =
      template_url_service().GetTemplateURLForKeyword(u"recommended");
  ASSERT_TRUE(turl);
  EXPECT_EQ(turl, recommended_dse);

  // Update the search engine URL (simulating user modification).
  template_url_service().ResetTemplateURL(
      turl, u"custom", u"custom", "https://custom.com/search?q={searchTerms}");

  // Verify the updated URL in the TemplateURLService.
  EXPECT_EQ("https://custom.com/search?q={searchTerms}",
            template_url_service().GetDefaultSearchProvider()->url());
  EXPECT_EQ(DefaultSearchManager::FROM_USER,
            template_url_service().default_search_provider_source());

  // Verify the updated URL in the preferences (user preference should be set,
  // overriding the recommended policy).
  const auto& dict = pref_service().GetDict(
      DefaultSearchManager::kDefaultSearchProviderDataPrefName);
  const std::string* pref_url = dict.FindString(DefaultSearchManager::kURL);
  ASSERT_TRUE(pref_url);
  EXPECT_EQ("https://custom.com/search?q={searchTerms}", *pref_url);

  // Clear user selection. The recommended policy DSP should be restored.
  template_url_service().SetUserSelectedDefaultSearchProvider(
      nullptr, search_engines::ChoiceMadeLocation::kOther);

  const TemplateURL* restored_dse =
      template_url_service().GetDefaultSearchProvider();
  ASSERT_TRUE(restored_dse);
  EXPECT_EQ("https://recommended.com/search?q={searchTerms}",
            restored_dse->url());
  EXPECT_EQ(DefaultSearchManager::FROM_POLICY_RECOMMENDED,
            template_url_service().default_search_provider_source());
}

TEST_F(TemplateURLServiceUnitTest, SwitchDefaultFromRecommendedPolicyEngine) {
  template_url_service().Load();
  TemplateURLServiceLoadWaiter().WaitForLoadComplete(template_url_service());

  // Set recommended policy DSE.
  TemplateURLData rec_data;
  rec_data.SetShortName(u"recommended");
  rec_data.SetKeyword(u"recommended");
  rec_data.SetURL("https://recommended.com/search?q={searchTerms}");
  rec_data.sync_guid = "recommended-guid";

  base::DictValue entry = TemplateURLDataToDictionary(rec_data);
  static_cast<sync_preferences::TestingPrefServiceSyncable*>(&pref_service())
      ->SetRecommendedPref(
          DefaultSearchManager::kDefaultSearchProviderDataPrefName,
          std::move(entry));

  const TemplateURL* recommended_dse =
      template_url_service().GetDefaultSearchProvider();
  ASSERT_TRUE(recommended_dse);
  EXPECT_EQ(DefaultSearchManager::FROM_POLICY_RECOMMENDED,
            template_url_service().default_search_provider_source());

  // User adds a completely different search engine and sets it as default.
  TemplateURLData new_data;
  new_data.SetShortName(u"new_default");
  new_data.SetKeyword(u"new_default");
  new_data.SetURL("https://newdefault.com/search?q={searchTerms}");
  new_data.sync_guid = "new-default-guid";

  TemplateURL* new_turl =
      template_url_service().Add(std::make_unique<TemplateURL>(new_data));
  ASSERT_TRUE(new_turl);

  template_url_service().SetUserSelectedDefaultSearchProvider(
      new_turl, search_engines::ChoiceMadeLocation::kOther);

  // Check that new_turl is now the active default search engine.
  EXPECT_EQ(new_turl, template_url_service().GetDefaultSearchProvider());
  EXPECT_EQ(DefaultSearchManager::FROM_USER,
            template_url_service().default_search_provider_source());

  // Verify that the recommended policy search engine is still retained in the
  // search engines list.
  const TemplateURL* recommended_turl_in_list =
      template_url_service().GetTemplateURLForKeyword(u"recommended");
  EXPECT_TRUE(recommended_turl_in_list);
  EXPECT_NE(recommended_turl_in_list,
            template_url_service().GetDefaultSearchProvider());
}

TEST_F(TemplateURLServiceUnitTest,
       UpdateLastVisitedOnDefaultSearchProviderChange) {
  template_url_service().Load();
  TemplateURLServiceLoadWaiter().WaitForLoadComplete(template_url_service());

  // Let's first ensure the default search provider is a prepopulated engine.
  const TemplateURL* initial_dse =
      template_url_service().GetDefaultSearchProvider();
  ASSERT_TRUE(initial_dse);
  ASSERT_TRUE(template_url_service().IsPrepopulatedOrDefaultProviderByPolicy(
      initial_dse));

  base::Time initial_dse_last_visited = initial_dse->last_visited();

  const base::Time kOldTime = base::Time::FromTimeT(100);

  // Add a custom search engine.
  TemplateURLData data1;
  data1.SetShortName(u"custom1");
  data1.SetKeyword(u"custom1");
  data1.SetURL("https://custom1.com/search?q={searchTerms}");
  data1.sync_guid = "custom-guid1";
  data1.last_visited = kOldTime;

  TemplateURL* custom_turl1 =
      template_url_service().Add(std::make_unique<TemplateURL>(data1));

  // Make custom_turl1 the default search provider.
  template_url_service().SetUserSelectedDefaultSearchProvider(
      custom_turl1, search_engines::ChoiceMadeLocation::kOther);

  // The initial DSE (prepopulated) should NOT have its last_visited updated.
  EXPECT_EQ(initial_dse->last_visited(), initial_dse_last_visited);

  // custom_turl1 should not have been updated yet.
  EXPECT_EQ(custom_turl1->last_visited(), kOldTime);

  // Add another custom search engine.
  TemplateURLData data2;
  data2.SetShortName(u"custom2");
  data2.SetKeyword(u"custom2");
  data2.SetURL("https://custom2.com/search?q={searchTerms}");
  data2.sync_guid = "custom-guid2";

  TemplateURL* custom_turl2 =
      template_url_service().Add(std::make_unique<TemplateURL>(data2));

  // Replace custom_turl1 with custom_turl2
  template_url_service().SetUserSelectedDefaultSearchProvider(
      custom_turl2, search_engines::ChoiceMadeLocation::kOther);

  // custom_turl1 was replaced. Since it's a custom engine, its last_visited
  // should have been updated.
  EXPECT_NE(custom_turl1->last_visited(), kOldTime);

  // Overriding custom_turl2 with an extension should NOT update custom_turl2's
  // last_visited time, nor should removing the extension update the extension
  // engine's last_visited time.
  custom_turl2 = template_url_service().GetTemplateURLForGUID("custom-guid2");
  ASSERT_TRUE(custom_turl2);
  TemplateURLData ext_data;
  ext_data.SetShortName(u"ext");
  ext_data.SetKeyword(u"ext");
  ext_data.SetURL("https://ext.com/search?q={searchTerms}");
  ext_data.sync_guid = "ext-guid";
  ext_data.last_visited = kOldTime;
  TemplateURL* ext_turl =
      template_url_service().Add(std::make_unique<TemplateURL>(
          ext_data, TemplateURL::NORMAL_CONTROLLED_BY_EXTENSION, "ext_id",
          base::Time::FromTimeT(200), /*wants_to_be_default_engine=*/true,
          /*is_agent_extension=*/false));
  ASSERT_TRUE(ext_turl);
  template_url_service().ApplyDefaultSearchChangeForTesting(
      &ext_turl->data(), DefaultSearchManager::FROM_EXTENSION);
  EXPECT_EQ(custom_turl2->last_visited(), base::Time());

  template_url_service().ApplyDefaultSearchChangeForTesting(
      &custom_turl2->data(), DefaultSearchManager::FROM_USER);
  EXPECT_EQ(ext_turl->last_visited(), kOldTime);
}

TEST_F(TemplateURLServiceUnitTest, GenerateSearchURL) {
  // Set the default search provider to a custom one.
  TemplateURLData template_url_data;
  template_url_data.SetURL("https://www.example.com/?q={searchTerms}");
  template_url_service().SetUserSelectedDefaultSearchProvider(
      template_url_service().Add(
          std::make_unique<TemplateURL>(template_url_data)));

  EXPECT_EQ(
      "https://www.example.com/?q=foo",
      template_url_service().GenerateSearchURLForDefaultSearchProvider(u"foo"));
  EXPECT_EQ(
      "https://www.example.com/?q=",
      template_url_service().GenerateSearchURLForDefaultSearchProvider(u""));
}

TEST_F(TemplateURLServiceUnitTest, ExpandUrlTemplate) {
  EXPECT_EQ(template_url_service().ExpandUrlTemplate(
                "https://example.com/?q={searchTerms}", u"cat pictures"),
            GURL("https://example.com/?q=cat+pictures"));
  EXPECT_EQ(template_url_service().ExpandUrlTemplate(
                "https://example.com/?q={searchTerms}", u""),
            GURL("https://example.com/?q="));
  EXPECT_EQ(template_url_service().ExpandUrlTemplate("https://example.com/ai",
                                                     u"query"),
            GURL("https://example.com/ai"));
  EXPECT_FALSE(template_url_service()
                   .ExpandUrlTemplate("invalid_url", u"query")
                   .is_valid());
}

TEST_F(TemplateURLServiceUnitTest, ExtractSearchMetadata) {
  TemplateURLData template_url_data;
  template_url_data.SetURL("https://www.example.com/?q={searchTerms}");
  template_url_data.search_intent_params = {"gs_ssp", "si"};
  template_url_service().SetUserSelectedDefaultSearchProvider(
      template_url_service().Add(
          std::make_unique<TemplateURL>(template_url_data)));

  GURL input("https://www.example.com/?q=MyQuery&si=my_si&other_param=foobar");
  auto result = template_url_service().ExtractSearchMetadata(input);
  ASSERT_TRUE(result.has_value());

  EXPECT_EQ(result->normalized_url,
            "https://www.example.com/?si=my_si&q=myquery")
      << "q parameter and si parameter should have been preserved. other_param "
         "should be discarded.";
  EXPECT_EQ(result->search_terms, u"myquery");
}

TEST_F(TemplateURLServiceUnitTest, ValidDefaultSearchProviderOrigin) {
  const std::string dse_str = "https://www.example.com";
  url::Origin dse_origin = url::Origin::Create(GURL(dse_str));
  TemplateURLData template_url_data;
  template_url_data.SetURL(dse_str + "/?q={searchTerms}");
  template_url_service().SetUserSelectedDefaultSearchProvider(
      template_url_service().Add(
          std::make_unique<TemplateURL>(template_url_data)));

  EXPECT_EQ(template_url_service().GetDefaultSearchProviderOrigin(),
            dse_origin);
}

TEST_F(TemplateURLServiceUnitTest, InvalidDefaultSearchProviderOrigin) {
  const std::string dse_str = "https://invalid:test:site";
  url::Origin dse_origin = url::Origin::Create(GURL(dse_str));
  TemplateURLData template_url_data;
  template_url_data.SetURL(dse_str + "/?q={searchTerms}");
  template_url_service().SetUserSelectedDefaultSearchProvider(
      template_url_service().Add(
          std::make_unique<TemplateURL>(template_url_data)));

  EXPECT_NE(template_url_service().GetDefaultSearchProviderOrigin(),
            dse_origin);
  EXPECT_TRUE(template_url_service().GetDefaultSearchProviderOrigin().opaque());
}

TEST_F(TemplateURLServiceUnitTest, GetFeaturedEnterpriseSiteSearchEngines) {
  TemplateURLData sitesearch_turl_data;
  sitesearch_turl_data.SetKeyword(u"sitesearch");
  sitesearch_turl_data.SetShortName(u"sitesearch");
  sitesearch_turl_data.SetURL("https://www.sitesearch.com?q={searchTerms}");
  sitesearch_turl_data.policy_origin =
      TemplateURLData::PolicyOrigin::kSiteSearch;
  sitesearch_turl_data.enforced_by_policy = true;
  sitesearch_turl_data.featured_by_policy = false;
  sitesearch_turl_data.safe_for_autoreplace = false;
  template_url_service().Add(
      std::make_unique<TemplateURL>(sitesearch_turl_data));
  sitesearch_turl_data.SetKeyword(u"@sitesearch");
  sitesearch_turl_data.featured_by_policy = true;
  template_url_service().Add(
      std::make_unique<TemplateURL>(sitesearch_turl_data));

  TemplateURLData searchaggregator_turl_data;
  searchaggregator_turl_data.SetKeyword(u"searchaggregator");
  searchaggregator_turl_data.SetShortName(u"searchaggregator");
  searchaggregator_turl_data.SetURL(
      "https://www.searchaggregator.com?q={searchTerms}");
  searchaggregator_turl_data.policy_origin =
      TemplateURLData::PolicyOrigin::kSearchAggregator;
  searchaggregator_turl_data.enforced_by_policy = true;
  searchaggregator_turl_data.featured_by_policy = false;
  searchaggregator_turl_data.safe_for_autoreplace = false;
  template_url_service().Add(
      std::make_unique<TemplateURL>(searchaggregator_turl_data));
  searchaggregator_turl_data.SetKeyword(u"@searchaggregator");
  searchaggregator_turl_data.featured_by_policy = true;
  template_url_service().Add(
      std::make_unique<TemplateURL>(searchaggregator_turl_data));

  EXPECT_EQ(static_cast<int>(template_url_service()
                                 .GetFeaturedEnterpriseSiteSearchEngines()
                                 .size()),
            1);
  EXPECT_EQ(template_url_service()
                .GetFeaturedEnterpriseSiteSearchEngines()[0]
                ->keyword(),
            u"@sitesearch");
  EXPECT_EQ(template_url_service()
                .GetFeaturedEnterpriseSiteSearchEngines()[0]
                ->short_name(),
            u"sitesearch");
  EXPECT_EQ(
      template_url_service().GetFeaturedEnterpriseSiteSearchEngines()[0]->url(),
      "https://www.sitesearch.com?q={searchTerms}");
}

TEST_F(TemplateURLServiceUnitTest, HiddenFromLists) {
  auto create_template_url_data =
      [](const std::u16string& keyword,
         TemplateURLData::PolicyOrigin policy_origin,
         bool featured_by_policy) -> TemplateURLData {
    TemplateURLData data;
    data.SetShortName(keyword);
    data.SetKeyword(keyword);
    data.SetURL("https://" + base::UTF16ToUTF8(keyword) + "/?q={searchTerms}");
    data.policy_origin = policy_origin;
    data.featured_by_policy = featured_by_policy;
    return data;
  };

  // Engines with no conflicts. Should NOT be hidden.
  {
    TemplateURL* turl = template_url_service().Add(
        std::make_unique<TemplateURL>(create_template_url_data(
            u"work", TemplateURLData::PolicyOrigin::kNoPolicy,
            /*featured_by_policy=*/false)));
    TemplateURL* turl_default_search_provider = template_url_service().Add(
        std::make_unique<TemplateURL>(create_template_url_data(
            u"default_search_provider",
            TemplateURLData::PolicyOrigin::kDefaultSearchProvider,
            /*featured_by_policy=*/false)));
    TemplateURL* turl_site_search = template_url_service().Add(
        std::make_unique<TemplateURL>(create_template_url_data(
            u"site_search", TemplateURLData::PolicyOrigin::kSiteSearch,
            /*featured_by_policy=*/false)));
    TemplateURL* turl_search_aggregator = template_url_service().Add(
        std::make_unique<TemplateURL>(create_template_url_data(
            u"search_aggregator",
            TemplateURLData::PolicyOrigin::kSearchAggregator,
            /*featured_by_policy=*/false)));
    ASSERT_FALSE(template_url_service().HiddenFromLists(turl));
    ASSERT_FALSE(
        template_url_service().HiddenFromLists(turl_default_search_provider));
    ASSERT_FALSE(template_url_service().HiddenFromLists(turl_site_search));
    ASSERT_FALSE(
        template_url_service().HiddenFromLists(turl_search_aggregator));
  }
  // User-defined engine and a non-featured policy engine exists with the same
  // keyword. User-defined engine should not be hidden. Policy engine should be
  // hidden.
  {
    TemplateURL* turl = template_url_service().Add(
        std::make_unique<TemplateURL>(create_template_url_data(
            u"conflict", TemplateURLData::PolicyOrigin::kNoPolicy,
            /*featured_by_policy=*/false)));
    TemplateURL* turl_policy = template_url_service().Add(
        std::make_unique<TemplateURL>(create_template_url_data(
            u"conflict", TemplateURLData::PolicyOrigin::kSiteSearch,
            /*featured_by_policy=*/false)));
    ASSERT_FALSE(template_url_service().HiddenFromLists(turl));
    ASSERT_TRUE(template_url_service().HiddenFromLists(turl_policy));
  }

  // User-defined engine and a featured policy engine exists with the same
  // keyword. User-defined engine should be hidden. Policy engine should not be
  // hidden.
  {
    TemplateURL* turl = template_url_service().Add(
        std::make_unique<TemplateURL>(create_template_url_data(
            u"@conflict", TemplateURLData::PolicyOrigin::kNoPolicy,
            /*featured_by_policy=*/false)));
    TemplateURL* turl_featured_policy = template_url_service().Add(
        std::make_unique<TemplateURL>(create_template_url_data(
            u"@conflict", TemplateURLData::PolicyOrigin::kSiteSearch,
            /*featured_by_policy=*/true)));
    ASSERT_TRUE(template_url_service().HiddenFromLists(turl));
    ASSERT_FALSE(template_url_service().HiddenFromLists(turl_featured_policy));
  }
}

TEST_F(TemplateURLServiceUnitTest, ShowInDsePickerList) {
  template_url_service().Load();
  TemplateURLServiceLoadWaiter().WaitForLoadComplete(template_url_service());

  // Policy-created engine
  TemplateURLData policy_data;
  policy_data.SetShortName(u"policy");
  policy_data.SetKeyword(u"policy");
  policy_data.SetURL("https://policy.com/?q={searchTerms}");
  policy_data.policy_origin =
      TemplateURLData::PolicyOrigin::kDefaultSearchProvider;
  TemplateURL* policy_turl =
      template_url_service().Add(std::make_unique<TemplateURL>(policy_data));

  // Regional prepopulated engine (using a known prepopulate_id)
  TemplateURLData regional_data;
  regional_data.SetShortName(u"regional");
  regional_data.SetKeyword(u"regional");
  regional_data.SetURL("https://regional.com/?q={searchTerms}");
  regional_data.prepopulate_id = TemplateURLPrepopulateData::google.id;
  TemplateURL* regional_turl =
      template_url_service().Add(std::make_unique<TemplateURL>(regional_data));

  // Non-regional prepopulated engine (using an unknown prepopulate_id)
  TemplateURLData non_regional_data;
  non_regional_data.SetShortName(u"non_regional");
  non_regional_data.SetKeyword(u"non_regional");
  non_regional_data.SetURL("https://nonregional.com/?q={searchTerms}");
  non_regional_data.prepopulate_id = 999999;
  TemplateURL* non_regional_turl = template_url_service().Add(
      std::make_unique<TemplateURL>(non_regional_data));

  // Custom user engine
  TemplateURLData custom_data;
  custom_data.SetShortName(u"custom");
  custom_data.SetKeyword(u"custom");
  custom_data.SetURL("https://custom.com/?q={searchTerms}");
  custom_data.prepopulate_id = 0;
  TemplateURL* custom_turl =
      template_url_service().Add(std::make_unique<TemplateURL>(custom_data));

  // Starter pack engine
  TemplateURLData starter_pack_data;
  starter_pack_data.SetShortName(u"starter");
  starter_pack_data.SetKeyword(u"starter");
  starter_pack_data.SetURL("https://starter.com/?q={searchTerms}");
  starter_pack_data.starter_pack_id = 1;
  TemplateURL* starter_pack_turl = template_url_service().Add(
      std::make_unique<TemplateURL>(starter_pack_data));

  EXPECT_TRUE(template_url_service().ShowInDsePickerList(policy_turl));
  EXPECT_TRUE(template_url_service().ShowInDsePickerList(regional_turl));
  EXPECT_FALSE(template_url_service().ShowInDsePickerList(non_regional_turl));
  EXPECT_FALSE(template_url_service().ShowInDsePickerList(custom_turl));
  EXPECT_FALSE(template_url_service().ShowInDsePickerList(starter_pack_turl));
}

TEST_F(TemplateURLServiceUnitTest,
       GetDefaultSearchProviderIgnoringExtensionsFallbackMatch) {
  // Verify that if the default search provider doesn't strictly match any
  // fields in the search provider database, that we still locate the right
  // entry.  See http://crbug.com/494210871.  This can happen because
  // not all properties are stored in the database, so when a search provider
  // is reloaded, it may fail to match.

  // Add a standard search engine to the service.
  TemplateURLData data;
  data.SetShortName(u"Google");
  data.SetKeyword(u"google.com");
  data.SetURL("https://www.google.com/search?q={searchTerms}");
  data.image_translate_url = "https://www.google.com/image_translate";
  data.sync_guid = "deterministic-guid-123";

  TemplateURL* turl =
      template_url_service().Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(turl);

  // Set it as the user-selected default.
  template_url_service().SetUserSelectedDefaultSearchProvider(turl);

  // Confirm strict match works initially.
  EXPECT_EQ(
      turl,
      template_url_service().GetDefaultSearchProviderIgnoringExtensions());

  // Simulate metadata drift in the "fresh" data from DefaultSearchManager.
  // We'll create data that has the SAME GUID but DIFFERENT image_translate_url.
  TemplateURLData drifted_data = data;
  drifted_data.image_translate_url =
      "https://www.google.com/new_image_translate";

  // Bypass TemplateURLService and inject this into DefaultSearchManager
  // so that GetDefaultSearchProviderIgnoringExtensions() sees the "drifted"
  // version.
  template_url_service().ApplyDefaultSearchChangeForTesting(
      &drifted_data, DefaultSearchManager::FROM_USER);

  // Verify that matching still finds the original TemplateURL via
  // GUID even though TemplateURL::MatchesData would now fail due to
  // image_translate_url mismatch.
  const TemplateURL* matched_turl =
      template_url_service().GetDefaultSearchProviderIgnoringExtensions();
  EXPECT_EQ(turl, matched_turl);
}

TEST_F(LoadedTemplateURLServiceUnitTestBase,
       DefaultSearchSetByRecommendedPolicyAndUserOverride) {
  // 1. Set a recommended default search provider policy.
  TemplateURLData rec_policy_data;
  rec_policy_data.SetShortName(u"Recommended Engine");
  rec_policy_data.SetKeyword(u"rec");
  rec_policy_data.SetURL("https://www.recommended.com/search?q={searchTerms}");
  rec_policy_data.safe_for_autoreplace = false;

  // Populate the recommended pref store.
  base::DictValue entry = TemplateURLDataToDictionary(rec_policy_data);
  entry.Set(DefaultSearchManager::kDisabledByPolicy, false);
  static_cast<sync_preferences::TestingPrefServiceSyncable&>(pref_service())
      .SetRecommendedPref(
          DefaultSearchManager::kDefaultSearchProviderDataPrefName,
          std::move(entry));

  // Trigger default search update from policy.
  template_url_service().ApplyDefaultSearchChangeForTesting(
      &rec_policy_data, DefaultSearchManager::FROM_POLICY_RECOMMENDED);

  EXPECT_EQ(DefaultSearchManager::FROM_POLICY_RECOMMENDED,
            template_url_service()
                .GetDefaultSearchManager()
                ->GetDefaultSearchEngineSource());
  const TemplateURL* default_provider =
      template_url_service().GetDefaultSearchProvider();
  ASSERT_TRUE(default_provider);
  EXPECT_EQ(u"Recommended Engine", default_provider->short_name());

  // 2. User selects a different search engine as default.
  TemplateURLData user_data;
  user_data.SetShortName(u"User Engine");
  user_data.SetKeyword(u"user");
  user_data.SetURL("https://www.user.com/search?q={searchTerms}");
  TemplateURL* user_turl =
      template_url_service().Add(std::make_unique<TemplateURL>(user_data));
  ASSERT_TRUE(user_turl);

  template_url_service().SetUserSelectedDefaultSearchProvider(user_turl);

  auto rec_engine_from_mgr = template_url_service()
                                 .GetDefaultSearchManager()
                                 ->GetRecommendedDefaultSearchEngine();
  ASSERT_TRUE(rec_engine_from_mgr);
  EXPECT_EQ(u"Recommended Engine", rec_engine_from_mgr->short_name());

  // Active default search provider is now the user engine.
  EXPECT_EQ(DefaultSearchManager::FROM_USER,
            template_url_service()
                .GetDefaultSearchManager()
                ->GetDefaultSearchEngineSource());
  EXPECT_EQ(user_turl->short_name(),
            template_url_service().GetDefaultSearchProvider()->short_name());

  // 3. Verify that the recommended policy engine is STILL in template_urls_ and
  // returns true for ShowInDefaultList.
  TemplateURLService::TemplateURLVector turls =
      template_url_service().GetTemplateURLs();
  const TemplateURL* rec_turl_in_list = nullptr;
  for (const TemplateURL* turl : turls) {
    if (turl->short_name() == u"Recommended Engine") {
      rec_turl_in_list = turl;
      break;
    }
  }
  ASSERT_TRUE(rec_turl_in_list);
  EXPECT_TRUE(template_url_service().ShowInDefaultList(rec_turl_in_list));

  // 4. Simulate browser restart by re-creating TemplateURLService while
  // keeping prefs and database persisted.
  ResetAndLoadTemplateURLService();

  // Active default search provider is still the user engine post-restart.
  EXPECT_EQ(DefaultSearchManager::FROM_USER,
            template_url_service()
                .GetDefaultSearchManager()
                ->GetDefaultSearchEngineSource());
  const TemplateURL* post_restart_dse =
      template_url_service().GetDefaultSearchProvider();
  ASSERT_TRUE(post_restart_dse);
  EXPECT_EQ(u"User Engine", post_restart_dse->short_name());

  // Recommended policy engine is STILL preserved in template_urls_
  // post-restart.
  TemplateURLService::TemplateURLVector post_restart_turls =
      template_url_service().GetTemplateURLs();
  const TemplateURL* post_restart_rec_turl = nullptr;
  for (const TemplateURL* turl : post_restart_turls) {
    if (turl->short_name() == u"Recommended Engine") {
      post_restart_rec_turl = turl;
      break;
    }
  }
  ASSERT_TRUE(post_restart_rec_turl);
  EXPECT_TRUE(template_url_service().ShowInDefaultList(post_restart_rec_turl));

  // 5. Admin updates the recommended policy to a new engine (Engine B)
  // while user override is still active.
  TemplateURLData rec_policy_b;
  rec_policy_b.SetShortName(u"Recommended Engine B");
  rec_policy_b.SetKeyword(u"rec_b");
  rec_policy_b.SetURL("https://www.recommended-b.com/search?q={searchTerms}");
  rec_policy_b.safe_for_autoreplace = false;

  base::DictValue entry_b = TemplateURLDataToDictionary(rec_policy_b);
  entry_b.Set(DefaultSearchManager::kDisabledByPolicy, false);
  static_cast<sync_preferences::TestingPrefServiceSyncable&>(pref_service())
      .SetRecommendedPref(
          DefaultSearchManager::kDefaultSearchProviderDataPrefName,
          std::move(entry_b));

  template_url_service().ApplyDefaultSearchChangeForTesting(
      post_restart_dse ? &post_restart_dse->data() : nullptr,
      DefaultSearchManager::FROM_USER);

  // Verify Engine A was removed and Engine B was added.
  EXPECT_FALSE(template_url_service().GetTemplateURLForKeyword(u"rec"));
  const TemplateURL* rec_b_turl =
      template_url_service().GetTemplateURLForKeyword(u"rec_b");
  ASSERT_TRUE(rec_b_turl);
  EXPECT_TRUE(template_url_service().ShowInDefaultList(rec_b_turl));

  // 6. Admin clears recommended policy.
  static_cast<sync_preferences::TestingPrefServiceSyncable&>(pref_service())
      .RemoveRecommendedPref(
          DefaultSearchManager::kDefaultSearchProviderDataPrefName);

  template_url_service().ApplyDefaultSearchChangeForTesting(
      post_restart_dse ? &post_restart_dse->data() : nullptr,
      DefaultSearchManager::FROM_USER);

  // Engine B should be removed from template_urls_.
  EXPECT_FALSE(template_url_service().GetTemplateURLForKeyword(u"rec_b"));
}

#if BUILDFLAG(IS_ANDROID)

class TemplateURLServiceWithDatabaseUnitTest
    : public LoadedTemplateURLServiceUnitTestBase {
 protected:
  const std::u16string kOldPlayEngineKeyword = u"old_keyword";
  const std::u16string kNewPlayEngineKeyword = u"new_keyword";

  TemplateURLData CreatePlayAPITemplateURLData(const std::u16string& keyword) {
    return TemplateURLService::CreatePlayAPITemplateURLData(
        keyword, keyword,
        base::StringPrintf("https://%s.com/q={searchTerms}",
                           base::UTF16ToUTF8(keyword).c_str()));
  }

  // Uses the "legacy" API way of registering a search engine coming from Play.
  TemplateURL* AddPlayApiEngineLegacy(const std::u16string& keyword,
                                      bool set_as_default) {
    // Create a custom search engine declared as coming from Play.
    TemplateURL* template_url = template_url_service().Add(
        std::make_unique<TemplateURL>(CreatePlayAPITemplateURLData(keyword)));

    CHECK(template_url);
    CHECK(template_url->GetRegulatoryExtensionType() ==
          RegulatoryExtensionType::kAndroidEEA);
    CHECK_EQ(template_url,
             template_url_service().GetTemplateURLForKeyword(keyword));

    if (set_as_default) {
      template_url_service().SetUserSelectedDefaultSearchProvider(template_url);
      CHECK_EQ(template_url_service().GetDefaultSearchProvider()->keyword(),
               keyword);
    } else {
      CHECK_EQ(template_url_service().GetDefaultSearchProvider()->keyword(),
               TemplateURLPrepopulateData::google.keyword);
    }

    return template_url;
  }
};

TEST_F(TemplateURLServiceWithDatabaseUnitTest, ResetPlayAPISearchEngine) {
  const size_t initial_turl_count =
      template_url_service().GetTemplateURLs().size();

  // Create a custom search engine declared as coming from Play.
  AddPlayApiEngineLegacy(kOldPlayEngineKeyword,
                         /*set_as_default=*/false);

  // The (old) play engine is added.
  EXPECT_EQ(template_url_service().GetTemplateURLs().size(),
            initial_turl_count + 1);

  const auto new_play_engine_data =
      CreatePlayAPITemplateURLData(kNewPlayEngineKeyword);
  EXPECT_TRUE(
      template_url_service().ResetPlayAPISearchEngine(new_play_engine_data));

  // The old DSE is not known anymore.
  EXPECT_FALSE(
      template_url_service().GetTemplateURLForKeyword(kOldPlayEngineKeyword));

  // The new engine is added, flagged as coming from Play, and set as default.
  EXPECT_EQ(template_url_service().GetDefaultSearchProvider()->keyword(),
            kNewPlayEngineKeyword);
}

TEST_F(TemplateURLServiceWithDatabaseUnitTest,
       ResetPlayAPISearchEngine_RemoveMultipleOldEngines) {
  const size_t initial_turl_count =
      template_url_service().GetTemplateURLs().size();

  // Create multiple search engines declared as coming from Play.
  const std::u16string kOldPlayKeyword1 = u"old_play_1";
  const std::u16string kOldPlayKeyword2 = u"old_play_2";

  AddPlayApiEngineLegacy(kOldPlayKeyword1, /*set_as_default=*/false);
  AddPlayApiEngineLegacy(kOldPlayKeyword2, /*set_as_default=*/false);

  // Both legacy play engines are added.
  EXPECT_EQ(template_url_service().GetTemplateURLs().size(),
            initial_turl_count + 2);

  base::HistogramTester histogram_tester;

  const auto new_play_engine_data =
      CreatePlayAPITemplateURLData(kNewPlayEngineKeyword);
  EXPECT_TRUE(
      template_url_service().ResetPlayAPISearchEngine(new_play_engine_data));

  // Both old regulatory engines are removed from the service and database.
  EXPECT_FALSE(
      template_url_service().GetTemplateURLForKeyword(kOldPlayKeyword1));
  EXPECT_FALSE(
      template_url_service().GetTemplateURLForKeyword(kOldPlayKeyword2));

  // Verify that the Removal Count histogram recorded exactly 2 removals.
  histogram_tester.ExpectUniqueSample(
      "Search.ChoiceDebug.PreexistingProgramTaggedEntries", 2, 1);

  // The new engine is added and set as default.
  EXPECT_EQ(template_url_service().GetDefaultSearchProvider()->keyword(),
            kNewPlayEngineKeyword);
  auto* new_play_engine =
      template_url_service().GetTemplateURLForKeyword(kNewPlayEngineKeyword);
  EXPECT_TRUE(new_play_engine);
  ASSERT_EQ(new_play_engine->GetRegulatoryExtensionType(),
            RegulatoryExtensionType::kAndroidEEA);
  EXPECT_EQ(new_play_engine, template_url_service().GetDefaultSearchProvider());

  // We still have the same number of engines.
  EXPECT_EQ(template_url_service().GetTemplateURLs().size(),
            initial_turl_count + 1);
}

TEST_F(TemplateURLServiceWithDatabaseUnitTest,
       ResetPlayAPISearchEngine_OldIsDefault) {
  AddPlayApiEngineLegacy(kOldPlayEngineKeyword, /*set_as_default=*/true);

  const auto new_play_engine_data =
      CreatePlayAPITemplateURLData(kNewPlayEngineKeyword);
  EXPECT_TRUE(
      template_url_service().ResetPlayAPISearchEngine(new_play_engine_data));

  // The old DSE is not known anymore.
  EXPECT_FALSE(
      template_url_service().GetTemplateURLForKeyword(kOldPlayEngineKeyword));

  // The new engine is added, flagged as coming from Play, and set as default.
  auto* new_play_engine =
      template_url_service().GetTemplateURLForKeyword(kNewPlayEngineKeyword);
  EXPECT_TRUE(new_play_engine);
  ASSERT_EQ(new_play_engine->GetRegulatoryExtensionType(),
            RegulatoryExtensionType::kAndroidEEA);
  EXPECT_EQ(new_play_engine, template_url_service().GetDefaultSearchProvider());
}

TEST_F(TemplateURLServiceWithDatabaseUnitTest,
       ResetPlayAPISearchEngine_NewIsPrepopulated) {
  const std::u16string overriden_keyword =
      TemplateURLPrepopulateData::bing.keyword;
  TemplateURL* old_prepopulated_engine =
      template_url_service().GetTemplateURLForKeyword(overriden_keyword);
  ASSERT_TRUE(old_prepopulated_engine);

  const std::string new_engine_url_from_play =
      "https://new.chromium?q={searchTerms}";
  const std::u16string new_engine_name_from_play = u"New Engine From Play";
  const auto new_engine_data = TemplateURLService::CreatePlayAPITemplateURLData(
      overriden_keyword, new_engine_name_from_play, new_engine_url_from_play);
  EXPECT_TRUE(template_url_service().ResetPlayAPISearchEngine(new_engine_data));

  // The new engine is added, flagged as coming from Play, and set as default.
  auto* new_play_engine =
      template_url_service().GetTemplateURLForKeyword(overriden_keyword);
  EXPECT_TRUE(new_play_engine);
  ASSERT_EQ(new_play_engine->GetRegulatoryExtensionType(),
            RegulatoryExtensionType::kAndroidEEA);
  EXPECT_EQ(new_play_engine->prepopulate_id(), /* bing_id */ 3);
  EXPECT_EQ(new_play_engine, template_url_service().GetDefaultSearchProvider());

  // The properties are the ones coming from Chromium database: reconciliation
  // detects matching defiition and re-uses it.
  EXPECT_EQ(new_play_engine->url(), old_prepopulated_engine->url());
  EXPECT_EQ(new_play_engine->short_name(), new_engine_name_from_play);

  // Both the old prepopulated engine and the new one from play are registered.
  ASSERT_THAT(
      GetTemplateURLsMatchingKeyword(overriden_keyword),
      testing::UnorderedElementsAre(old_prepopulated_engine, new_play_engine));
}

TEST_F(TemplateURLServiceWithDatabaseUnitTest,
       ResetPlayAPISearchEngine_OldIsPrepopulated) {
  const std::u16string overriden_keyword =
      TemplateURLPrepopulateData::bing.keyword;

  // Asserting the legacy, baseline behaviour.

  // `overriden_keyword` is expected to be a preloaded engine.
  TemplateURL* old_prepopulated_engine =
      template_url_service().GetTemplateURLForKeyword(overriden_keyword);
  ASSERT_TRUE(old_prepopulated_engine);

  // When adding the old Play engine, both engines are still registered, but the
  // one from Play is now returned when looking up by keyword.
  TemplateURL* old_play_engine =
      AddPlayApiEngineLegacy(overriden_keyword,
                             /*set_as_default=*/true);
  ASSERT_THAT(
      GetTemplateURLsMatchingKeyword(overriden_keyword),
      testing::UnorderedElementsAre(old_prepopulated_engine, old_play_engine));
  ASSERT_EQ(old_play_engine,
            template_url_service().GetTemplateURLForKeyword(overriden_keyword));

  // Checking the behaviour of the new function

  const auto new_play_engine_data =
      CreatePlayAPITemplateURLData(kNewPlayEngineKeyword);
  EXPECT_TRUE(
      template_url_service().ResetPlayAPISearchEngine(new_play_engine_data));

  // The new engine is added, flagged as coming from Play, and set as default.
  auto* new_play_engine =
      template_url_service().GetTemplateURLForKeyword(kNewPlayEngineKeyword);
  EXPECT_TRUE(new_play_engine);
  ASSERT_EQ(new_play_engine->GetRegulatoryExtensionType(),
            RegulatoryExtensionType::kAndroidEEA);
  EXPECT_EQ(new_play_engine, template_url_service().GetDefaultSearchProvider());

  // The old prepopulated engine is still there and is exposed when looking up
  // the keyword.
  EXPECT_THAT(GetTemplateURLsMatchingKeyword(overriden_keyword),
              testing::UnorderedElementsAre(old_prepopulated_engine));
  EXPECT_EQ(old_prepopulated_engine,
            template_url_service().GetTemplateURLForKeyword(overriden_keyword));
}

TEST_F(TemplateURLServiceWithDatabaseUnitTest,
       ResetPlayAPISearchEngine_NewHasSameKeywordAsOld) {
  const std::u16string play_engine_keyword = u"play_keyword";
  AddPlayApiEngineLegacy(play_engine_keyword, /*set_as_default=*/false);

  const std::string new_engine_url_from_play =
      "https://play.chromium?q={searchTerms}&is_new=true";
  const std::u16string new_engine_name_from_play = u"Play Engine New";
  const auto new_play_engine_data =
      TemplateURLService::CreatePlayAPITemplateURLData(
          play_engine_keyword, new_engine_name_from_play,
          new_engine_url_from_play);

  EXPECT_TRUE(
      template_url_service().ResetPlayAPISearchEngine(new_play_engine_data));

  // The new engine is added, flagged as coming from Play, and set as default.
  auto* new_play_engine =
      template_url_service().GetTemplateURLForKeyword(play_engine_keyword);
  EXPECT_TRUE(new_play_engine);
  ASSERT_EQ(new_play_engine->GetRegulatoryExtensionType(),
            RegulatoryExtensionType::kAndroidEEA);
  EXPECT_EQ(new_play_engine, template_url_service().GetDefaultSearchProvider());

  // This is the only known engine matching this keyword.
  EXPECT_THAT(GetTemplateURLsMatchingKeyword(play_engine_keyword),
              testing::Contains(new_play_engine));

  // The properties are the ones coming from play, not the old ones.
  EXPECT_EQ(new_play_engine->url(), new_engine_url_from_play);
  EXPECT_EQ(new_play_engine->short_name(), new_engine_name_from_play);
}

TEST_F(TemplateURLServiceWithDatabaseUnitTest,
       ResetPlayAPISearchEngine_DseSetByPolicy) {
  TemplateURLData policy_engine_data;
  policy_engine_data.SetShortName(u"Chromium.org Search");
  policy_engine_data.SetKeyword(u"cr_search");
  policy_engine_data.SetURL("https://search.chromium.org?q={searchTerms}");

  template_url_service().ApplyDefaultSearchChangeForTesting(
      &policy_engine_data, DefaultSearchManager::FROM_POLICY);

  const TemplateURL* policy_engine =
      template_url_service().GetDefaultSearchProvider();
  ASSERT_EQ(policy_engine->keyword(), policy_engine_data.keyword());
  ASSERT_TRUE(policy_engine->CreatedByDefaultSearchProviderPolicy());

  const auto new_play_engine_data =
      CreatePlayAPITemplateURLData(kNewPlayEngineKeyword);

  EXPECT_TRUE(
      template_url_service().ResetPlayAPISearchEngine(new_play_engine_data));
  // The new engine is added, flagged as coming from Play, but not set as
  // default.
  auto* new_play_engine =
      template_url_service().GetTemplateURLForKeyword(kNewPlayEngineKeyword);
  EXPECT_TRUE(new_play_engine);
  ASSERT_EQ(new_play_engine->GetRegulatoryExtensionType(),
            RegulatoryExtensionType::kAndroidEEA);

  EXPECT_NE(new_play_engine, template_url_service().GetDefaultSearchProvider());

  // The policy engine is still the default one.
  EXPECT_EQ(policy_engine, template_url_service().GetDefaultSearchProvider());
}

TEST_F(TemplateURLServiceWithDatabaseUnitTest,
       ResetPlayAPISearchEngine_NewHasSameKeywordAsPolicyEngine) {
  TemplateURLData policy_engine_data;
  policy_engine_data.SetShortName(u"Chromium.org Search");
  policy_engine_data.SetKeyword(u"cr_search");
  policy_engine_data.SetURL("https://search.chromium.org?q={searchTerms}");

  template_url_service().ApplyDefaultSearchChangeForTesting(
      &policy_engine_data, DefaultSearchManager::FROM_POLICY);

  const TemplateURL* policy_engine =
      template_url_service().GetDefaultSearchProvider();
  ASSERT_EQ(policy_engine->keyword(), policy_engine_data.keyword());
  ASSERT_TRUE(policy_engine->CreatedByDefaultSearchProviderPolicy());

  // Add the Play API engine using the same keyword as the policy engine.
  const auto new_play_engine_data =
      TemplateURLService::CreatePlayAPITemplateURLData(
          policy_engine_data.keyword(), u"title2",
          "https://example2.com/q={searchTerms}");

  // The operation should fail.
  EXPECT_FALSE(
      template_url_service().ResetPlayAPISearchEngine(new_play_engine_data));

  // Only the policy engine is registered with the keyword, and it's still the
  // DSE.
  EXPECT_THAT(GetTemplateURLsMatchingKeyword(policy_engine_data.keyword()),
              testing::UnorderedElementsAre(policy_engine));
  EXPECT_EQ(policy_engine, template_url_service().GetDefaultSearchProvider());
}

#endif

TEST_F(LoadedTemplateURLServiceUnitTestBase, RemoveUserAddedTemplateURLs) {
  // Add a custom search engine.
  TemplateURLData custom_engine_data;
  custom_engine_data.SetShortName(u"Custom Engine");
  custom_engine_data.SetKeyword(u"custom");
  custom_engine_data.SetURL("https://custom.search.com?q={searchTerms}");
  TemplateURL* custom_engine = template_url_service().Add(
      std::make_unique<TemplateURL>(custom_engine_data));
  ASSERT_TRUE(custom_engine);
  EXPECT_EQ(custom_engine,
            template_url_service().GetTemplateURLForKeyword(u"custom"));

  // Call RemoveUserAddedTemplateURLs.
  template_url_service().RemoveUserAddedTemplateURLs();

  // Custom engine should be removed.
  EXPECT_FALSE(template_url_service().GetTemplateURLForKeyword(u"custom"));
}

class TemplateURLServiceGoogleSearchHostOverrideTest
    : public LoadedTemplateURLServiceUnitTestBase {
 public:
  void SetUp() override {
    // Enable the override before the service loads its engines.
    feature_list_.InitAndEnableFeatureWithParameters(
        google_util::kGoogleSearchHostOverride,
        {{google_util::kGoogleSearchHostOverrideHostname.name,
          "alt.google.com"}});
    LoadedTemplateURLServiceUnitTestBase::SetUp();
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(TemplateURLServiceGoogleSearchHostOverrideTest,
       KeepsGoogleKeywordAndRevertsWhenDisabled) {
  // Make another engine the default, so that loading doesn't refresh the
  // Google engine from the default search provider data.
  TemplateURLData data;
  data.SetShortName(u"custom");
  data.SetKeyword(u"custom");
  data.SetURL("https://custom.com/search?q={searchTerms}");
  TemplateURL* custom =
      template_url_service().Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(custom);
  template_url_service().SetUserSelectedDefaultSearchProvider(custom);

  // Loading the engines from the database with the override enabled keeps the
  // Google keyword.
  ResetAndLoadTemplateURLService();
  const TemplateURL* google =
      template_url_service().GetTemplateURLForKeyword(u"google.com");
  ASSERT_TRUE(google);
  EXPECT_EQ(TemplateURLPrepopulateData::google.id, google->prepopulate_id());
  EXPECT_EQ(
      "alt.google.com",
      google->GenerateSearchURL(template_url_service().search_terms_data())
          .host());

  // Disabling the feature fully reverts.
  feature_list_.Reset();
  ResetAndLoadTemplateURLService();
  google = template_url_service().GetTemplateURLForKeyword(u"google.com");
  ASSERT_TRUE(google);
  EXPECT_EQ(TemplateURLPrepopulateData::google.id, google->prepopulate_id());
  EXPECT_EQ(
      "www.google.com",
      google->GenerateSearchURL(template_url_service().search_terms_data())
          .host());
}

namespace {

// Makes a user-added engine the default search provider.
void SetCustomDefaultSearchProvider(TemplateURLService& template_url_service) {
  TemplateURLData data;
  data.SetShortName(u"custom");
  data.SetKeyword(u"custom");
  data.SetURL("https://custom.com/search?q={searchTerms}");
  TemplateURL* custom =
      template_url_service.Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(custom);
  template_url_service.SetUserSelectedDefaultSearchProvider(custom);
}

// Sets Google as the default search provider by policy, the way
// DefaultSearchPolicyHandler does: without a prepopulate ID.
void SetPolicyGoogleDefaultSearchProvider(
    sync_preferences::TestingPrefServiceSyncable& prefs) {
  std::unique_ptr<TemplateURLData> google_data =
      TemplateURLDataFromPrepopulatedEngine(TemplateURLPrepopulateData::google);
  google_data->prepopulate_id = 0;
  google_data->policy_origin =
      TemplateURLData::PolicyOrigin::kDefaultSearchProvider;
  base::DictValue google = TemplateURLDataToDictionary(*google_data);
  google.Set(DefaultSearchManager::kDisabledByPolicy, false);
  prefs.SetManagedPref(DefaultSearchManager::kDefaultSearchProviderDataPrefName,
                       std::move(google));
}

}  // namespace

// Checks that only the built-in Google engine, when not set by policy, uses the
// override, and only while it's enabled.
TEST_F(TemplateURLServiceGoogleSearchHostOverrideTest,
       DefaultSearchProviderUsesGoogleSearchHostOverride) {
  auto& prefs = static_cast<sync_preferences::TestingPrefServiceSyncable&>(
      pref_service());
  ASSERT_EQ(
      TemplateURLPrepopulateData::google.id,
      template_url_service().GetDefaultSearchProvider()->prepopulate_id());
  EXPECT_TRUE(template_url_service()
                  .DefaultSearchProviderUsesGoogleSearchHostOverride());

  SetCustomDefaultSearchProvider(template_url_service());
  EXPECT_FALSE(template_url_service()
                   .DefaultSearchProviderUsesGoogleSearchHostOverride());

  SetPolicyGoogleDefaultSearchProvider(prefs);
  ASSERT_TRUE(
      template_url_service().GetDefaultSearchProvider()->CreatedByPolicy());
  EXPECT_FALSE(template_url_service()
                   .DefaultSearchProviderUsesGoogleSearchHostOverride());

  // Policy disables search, so there's no default search provider.
  prefs.SetManagedPref(
      DefaultSearchManager::kDefaultSearchProviderDataPrefName,
      base::DictValue().Set(DefaultSearchManager::kDisabledByPolicy, true));
  ASSERT_FALSE(template_url_service().GetDefaultSearchProvider());
  EXPECT_FALSE(template_url_service()
                   .DefaultSearchProviderUsesGoogleSearchHostOverride());

  // Back to the built-in Google engine, then with the override disabled.
  prefs.RemoveManagedPref(
      DefaultSearchManager::kDefaultSearchProviderDataPrefName);
  template_url_service().SetUserSelectedDefaultSearchProvider(
      template_url_service().GetTemplateURLForKeyword(u"google.com"));
  ASSERT_EQ(
      TemplateURLPrepopulateData::google.id,
      template_url_service().GetDefaultSearchProvider()->prepopulate_id());
  EXPECT_TRUE(template_url_service()
                  .DefaultSearchProviderUsesGoogleSearchHostOverride());
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(
      google_util::kGoogleSearchHostOverride);
  EXPECT_FALSE(template_url_service()
                   .DefaultSearchProviderUsesGoogleSearchHostOverride());
}

// Checks that the check doesn't activate the trial for other engines.
TEST_F(LoadedTemplateURLServiceUnitTestBase,
       DefaultSearchProviderUsesGoogleSearchHostOverrideKeepsTrialInactive) {
  SetCustomDefaultSearchProvider(template_url_service());
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      google_util::kGoogleSearchHostOverride,
      {{google_util::kGoogleSearchHostOverrideHostname.name,
        "alt.google.com"}});
  EXPECT_FALSE(template_url_service()
                   .DefaultSearchProviderUsesGoogleSearchHostOverride());

  SetPolicyGoogleDefaultSearchProvider(
      static_cast<sync_preferences::TestingPrefServiceSyncable&>(
          pref_service()));
  EXPECT_FALSE(template_url_service()
                   .DefaultSearchProviderUsesGoogleSearchHostOverride());

  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(google_util::kGoogleSearchHostOverride);
  ASSERT_TRUE(trial);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

// Tests that while the override is active, search URLs on the Google base URL
// host, e.g. from history or from searches on the web, still belong to the
// Google engine.
TEST_F(TemplateURLServiceGoogleSearchHostOverrideTest,
       RecognizesGoogleBaseURLHost) {
  auto remove_starter_pack_engines = [&]() {
    // Starter pack engines (e.g. AI Mode on www.google.com) outrank the DSE in
    // GetTemplateURLForHost(); remove them so www.google.com resolves to DSE.
    for (TemplateURL* turl : template_url_service().GetTemplateURLs()) {
      if (turl->starter_pack_id() !=
          template_url_starter_pack_data::StarterPackId::kNone) {
        template_url_service().Remove(turl);
      }
    }
  };
  remove_starter_pack_engines();

  const GURL alt_search_url("https://alt.google.com/search?q=a");
  const GURL www_search_url("https://www.google.com/search?q=a");
  const TemplateURL* dse = template_url_service().GetDefaultSearchProvider();
  ASSERT_TRUE(dse);
  ASSERT_EQ(TemplateURLPrepopulateData::google.id, dse->prepopulate_id());
  EXPECT_EQ(dse,
            template_url_service().GetTemplateURLForHost("alt.google.com"));
  EXPECT_EQ(dse,
            template_url_service().GetTemplateURLForHost("www.google.com"));
  EXPECT_TRUE(
      template_url_service().IsSearchResultsPageFromDefaultSearchProvider(
          alt_search_url));
  EXPECT_TRUE(
      template_url_service().IsSearchResultsPageFromDefaultSearchProvider(
          www_search_url));

  // With the override disabled, the override host doesn't map to it.
  feature_list_.Reset();
  ResetAndLoadTemplateURLService();
  remove_starter_pack_engines();
  dse = template_url_service().GetDefaultSearchProvider();
  ASSERT_TRUE(dse);
  ASSERT_EQ(TemplateURLPrepopulateData::google.id, dse->prepopulate_id());
  EXPECT_EQ(nullptr,
            template_url_service().GetTemplateURLForHost("alt.google.com"));
  EXPECT_EQ(dse,
            template_url_service().GetTemplateURLForHost("www.google.com"));
  EXPECT_FALSE(
      template_url_service().IsSearchResultsPageFromDefaultSearchProvider(
          alt_search_url));
  EXPECT_TRUE(
      template_url_service().IsSearchResultsPageFromDefaultSearchProvider(
          www_search_url));
}

// Tests that while the override is active, pre-load host lookups also recognize
// the Google base URL host before the database finishes loading.
TEST_F(TemplateURLServiceGoogleSearchHostOverrideTest,
       RecognizesGoogleBaseURLHostBeforeLoad) {
  template_url_service().Shutdown();
  ResetTemplateURLService();
  ASSERT_FALSE(template_url_service().loaded());

  const TemplateURL* dse = template_url_service().GetDefaultSearchProvider();
  ASSERT_TRUE(dse);
  ASSERT_EQ(TemplateURLPrepopulateData::google.id, dse->prepopulate_id());
  EXPECT_EQ(dse,
            template_url_service().GetTemplateURLForHost("alt.google.com"));
  EXPECT_EQ(dse,
            template_url_service().GetTemplateURLForHost("www.google.com"));
  EXPECT_EQ(nullptr, template_url_service().GetTemplateURLForHost(""));
  EXPECT_EQ(nullptr,
            template_url_service().GetTemplateURLForHost("other.google.com"));

  // With the override disabled, pre-load lookups only match the Google base
  // URL host.
  feature_list_.Reset();
  template_url_service().Shutdown();
  ResetTemplateURLService();
  ASSERT_FALSE(template_url_service().loaded());

  dse = template_url_service().GetDefaultSearchProvider();
  ASSERT_TRUE(dse);
  ASSERT_EQ(TemplateURLPrepopulateData::google.id, dse->prepopulate_id());
  EXPECT_EQ(nullptr,
            template_url_service().GetTemplateURLForHost("alt.google.com"));
  EXPECT_EQ(dse,
            template_url_service().GetTemplateURLForHost("www.google.com"));
  EXPECT_EQ(nullptr, template_url_service().GetTemplateURLForHost(""));
  EXPECT_EQ(nullptr,
            template_url_service().GetTemplateURLForHost("other.google.com"));
}

class SearchEngineSplitTemplateURLServiceTest
    : public LoadedTemplateURLServiceUnitTestBase {
 public:
  explicit SearchEngineSplitTemplateURLServiceTest(const std::string& country)
      : country_(country) {}

  void SetUp() override {
    base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
        switches::kSearchEngineChoiceCountry, country_);
    LoadedTemplateURLServiceUnitTestBase::SetUp();
  }

 protected:
  std::string country_;
  base::HistogramTester histogram_tester_;
};

class SearchEngineSplitTemplateURLServiceNonSplitRegionTest
    : public SearchEngineSplitTemplateURLServiceTest {
 public:
  SearchEngineSplitTemplateURLServiceNonSplitRegionTest()
      : SearchEngineSplitTemplateURLServiceTest("US") {}
};

TEST_F(SearchEngineSplitTemplateURLServiceNonSplitRegionTest,
       SearchEngineSplitProfileLoadMetrics_NonSplitRegion) {
  // In SetUp(), the service was loaded for US (non-split region).
  histogram_tester_.ExpectTotalCount(
      "Search.OseSplitYahooJapan.DseTypeOnProfileLoad", 0);
  histogram_tester_.ExpectTotalCount(
      "Search.OseSplitYahooJapan.CountOnProfileLoad", 0);
  histogram_tester_.ExpectTotalCount(
      "Search.OseSplitYahooJapan.EngineStateOnProfileLoad", 0);
}

class SearchEngineSplitTemplateURLServiceSplitRegionTest
    : public SearchEngineSplitTemplateURLServiceTest {
 public:
  SearchEngineSplitTemplateURLServiceSplitRegionTest()
      : SearchEngineSplitTemplateURLServiceTest("JP") {}

 private:
  base::test::ScopedFeatureList feature_list_{
      switches::kApplySearchEngineTypeMigration};
};

TEST_F(SearchEngineSplitTemplateURLServiceSplitRegionTest,
       SearchEngineSplitProfileLoadMetrics_SplitRegion) {
  // When SetUp() ran with country JP, profile load metrics should be recorded.
  // The default test DSE is Google, so DseType is not recorded.
  histogram_tester_.ExpectTotalCount(
      "Search.OseSplitYahooJapan.DseTypeOnProfileLoad", 0);
  histogram_tester_.ExpectTotalCount(
      "Search.OseSplitYahooJapan.CountOnProfileLoad", 1);
  histogram_tester_.ExpectTotalCount(
      "Search.OseSplitYahooJapan.EngineStateOnProfileLoad", 1);
}

// -- SetUserSelectedDefaultSearchProviderByPrepopulateId ---------------------

// Uses a `TemplateURLService` without a keywords database: once loaded, the
// model only contains the fallback default search engine, so each test adds
// the engines it needs.
// Defaults to an EEA country so that choices made from settings are recorded.
class TemplateURLServiceSetDseByPrepopulateIdTest : public testing::Test {
 public:
  explicit TemplateURLServiceSetDseByPrepopulateIdTest(
      std::string_view country = "BE",
      const std::vector<base::test::FeatureRef>& enabled_features = {}) {
    scoped_command_line_.GetProcessCommandLine()->AppendSwitchASCII(
        switches::kSearchEngineChoiceCountry, country);
    feature_list_.InitWithFeatures(enabled_features, {});
    test_environment_ =
        std::make_unique<search_engines::SearchEnginesTestEnvironment>();
  }

  TemplateURLService& service() {
    return *test_environment_->template_url_service();
  }

  const TemplateURLPrepopulateData::Resolver& resolver() {
    return test_environment_->prepopulate_data_resolver();
  }

  sync_preferences::TestingPrefServiceSyncable& pref_service() {
    return test_environment_->pref_service();
  }

  void Load() {
    service().Load();
    ASSERT_TRUE(service().loaded());
  }

  // Adds the prepopulated engine with `prepopulate_id` from the regional list.
  TemplateURL* AddRegionalEngine(int prepopulate_id) {
    std::unique_ptr<TemplateURLData> data =
        resolver().GetPrepopulatedEngine(prepopulate_id);
    CHECK(data);
    return service().Add(std::make_unique<TemplateURL>(*data));
  }

  // Returns the ID of a regional engine that is not the current DSE.
  int GetNonDefaultRegionalEngineId() {
    const TemplateURL* dse = service().GetDefaultSearchProvider();
    for (const TemplateURLPrepopulateData::PrepopulatedEngine* engine :
         resolver().GetPrepopulatedEngines()) {
      if (!dse || engine->id != dse->prepopulate_id()) {
        return engine->id;
      }
    }
    NOTREACHED();
  }

  std::vector<const TemplateURL*> GetEnginesWithPrepopulateId(
      int prepopulate_id) {
    std::vector<const TemplateURL*> result;
    for (const TemplateURL* turl : service().GetTemplateURLs()) {
      if (turl->prepopulate_id() == prepopulate_id) {
        result.push_back(turl);
      }
    }
    return result;
  }

  void SetDse(int prepopulate_id) {
    service().SetUserSelectedDefaultSearchProviderByPrepopulateId(
        prepopulate_id, search_engines::ChoiceMadeLocation::kSearchSettings);
  }

 private:
  base::test::ScopedCommandLine scoped_command_line_;
  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<search_engines::SearchEnginesTestEnvironment>
      test_environment_;
};

TEST_F(TemplateURLServiceSetDseByPrepopulateIdTest, AddsAndSetsNewEngine) {
  Load();
  const int id = TemplateURLPrepopulateData::naver.id;
  ASSERT_FALSE(resolver().GetPrepopulatedEngine(id));  // Not regional.
  ASSERT_THAT(GetEnginesWithPrepopulateId(id), testing::IsEmpty());

  SetDse(id);

  const TemplateURL* dse = service().GetDefaultSearchProvider();
  ASSERT_TRUE(dse);
  EXPECT_EQ(dse->prepopulate_id(), id);
  EXPECT_EQ(dse->keyword(), TemplateURLPrepopulateData::naver.keyword);
  EXPECT_THAT(GetEnginesWithPrepopulateId(id), testing::ElementsAre(dse));
  EXPECT_EQ(service().default_search_provider_source(),
            DefaultSearchManager::FROM_USER);
  EXPECT_TRUE(pref_service().HasPrefPath(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp));
}

TEST_F(TemplateURLServiceSetDseByPrepopulateIdTest, ReusesExistingEngine) {
  Load();
  TemplateURL* existing = AddRegionalEngine(GetNonDefaultRegionalEngineId());
  ASSERT_TRUE(existing);
  const std::string guid = existing->sync_guid();

  SetDse(existing->prepopulate_id());

  EXPECT_EQ(service().GetDefaultSearchProvider(), existing);
  EXPECT_EQ(existing->sync_guid(), guid);
  EXPECT_THAT(GetEnginesWithPrepopulateId(existing->prepopulate_id()),
              testing::ElementsAre(existing));
}

TEST_F(TemplateURLServiceSetDseByPrepopulateIdTest, PreservesUserEdits) {
  Load();
  TemplateURL* existing = AddRegionalEngine(GetNonDefaultRegionalEngineId());
  ASSERT_TRUE(existing);
  service().ResetTemplateURL(existing, u"Edited name", u"edited_keyword",
                             existing->url());
  ASSERT_FALSE(existing->safe_for_autoreplace());

  SetDse(existing->prepopulate_id());

  const TemplateURL* dse = service().GetDefaultSearchProvider();
  EXPECT_EQ(dse, existing);
  EXPECT_EQ(dse->short_name(), u"Edited name");
  EXPECT_EQ(dse->keyword(), u"edited_keyword");
}

TEST_F(TemplateURLServiceSetDseByPrepopulateIdTest, CrashesOnInvalidIds) {
  Load();

  int unknown_id = 0;
  for (int id = 1; id <= TemplateURLPrepopulateData::kMaxPrepopulatedEngineID;
       ++id) {
    if (!resolver().GetEngineFromFullList(id)) {
      unknown_id = id;
      break;
    }
  }
  ASSERT_NE(unknown_id, 0);

  for (int id : {-1, TemplateURLPrepopulateData::kMaxPrepopulatedEngineID + 1,
                 unknown_id}) {
    // Include the ID being tested in failure messages from this iteration.
    SCOPED_TRACE(id);
    // SetUserSelectedDefaultSearchProviderByPrepopulateId uses
    // NOTREACHED(base::NotFatalUntil::M165), which is not fatal in official
    // non-DCHECK builds. Switch this back to EXPECT_CHECK_DEATH once M165 is
    // reached and the check becomes fatal.
    EXPECT_DCHECK_DEATH_WITH(SetDse(id), "Check failed");
  }
}

TEST_F(TemplateURLServiceSetDseByPrepopulateIdTest, CrashesOnIdZero) {
  Load();
  EXPECT_CHECK_DEATH(SetDse(0));
}

TEST_F(TemplateURLServiceSetDseByPrepopulateIdTest, NoEffectIfManagedByPolicy) {
  TemplateURLData policy_data;
  policy_data.SetShortName(u"Managed");
  policy_data.SetKeyword(u"managed");
  policy_data.SetURL("https://managed.com/search?q={searchTerms}");
  pref_service().SetManagedPref(
      DefaultSearchManager::kDefaultSearchProviderDataPrefName,
      TemplateURLDataToDictionary(policy_data));
  Load();
  ASSERT_TRUE(service().is_default_search_managed());
  const TemplateURL* initial_dse = service().GetDefaultSearchProvider();
  const size_t initial_count = service().GetTemplateURLs().size();

  SetDse(TemplateURLPrepopulateData::naver.id);

  EXPECT_EQ(service().GetDefaultSearchProvider(), initial_dse);
  EXPECT_EQ(service().GetTemplateURLs().size(), initial_count);
  EXPECT_THAT(GetEnginesWithPrepopulateId(TemplateURLPrepopulateData::naver.id),
              testing::IsEmpty());
}

TEST_F(TemplateURLServiceSetDseByPrepopulateIdTest, AppliedOnceLoaded) {
  ASSERT_FALSE(service().loaded());

  SetDse(TemplateURLPrepopulateData::naver.id);

  Load();
  EXPECT_EQ(service().GetDefaultSearchProvider()->prepopulate_id(),
            TemplateURLPrepopulateData::naver.id);
  EXPECT_THAT(GetEnginesWithPrepopulateId(TemplateURLPrepopulateData::naver.id),
              testing::SizeIs(1));
}

// Documents current behavior: keyword conflicts are not resolved in favor of
// the new default search engine. Replacing or upgrading conflicting engines is
// a planned follow-up.
TEST_F(TemplateURLServiceSetDseByPrepopulateIdTest,
       KeywordConflictWithUserEditedEngine) {
  Load();
  TemplateURLData custom_data;
  custom_data.SetShortName(u"Custom");
  custom_data.SetKeyword(TemplateURLPrepopulateData::naver.keyword);
  custom_data.SetURL("https://custom.com/search?q={searchTerms}");
  custom_data.safe_for_autoreplace = false;
  TemplateURL* custom =
      service().Add(std::make_unique<TemplateURL>(custom_data));
  ASSERT_TRUE(custom);

  SetDse(TemplateURLPrepopulateData::naver.id);

  const TemplateURL* dse = service().GetDefaultSearchProvider();
  ASSERT_TRUE(dse);
  EXPECT_EQ(dse->prepopulate_id(), TemplateURLPrepopulateData::naver.id);
  EXPECT_EQ(service().GetTemplateURLForKeyword(
                TemplateURLPrepopulateData::naver.keyword),
            custom);
}

// Auto-discovered engines that the user never activated or edited are
// replaced by the new default search engine when their keyword conflicts.
TEST_F(TemplateURLServiceSetDseByPrepopulateIdTest,
       KeywordConflictWithReplaceableEngine) {
  Load();
  TemplateURLData osdd_data;
  osdd_data.SetShortName(u"Auto-discovered");
  osdd_data.SetKeyword(TemplateURLPrepopulateData::naver.keyword);
  osdd_data.SetURL("https://osdd.com/search?q={searchTerms}");
  osdd_data.safe_for_autoreplace = true;
  TemplateURL* osdd = service().Add(std::make_unique<TemplateURL>(osdd_data));
  ASSERT_TRUE(osdd);
  const std::string osdd_guid = osdd->sync_guid();

  SetDse(TemplateURLPrepopulateData::naver.id);

  const TemplateURL* dse = service().GetDefaultSearchProvider();
  ASSERT_TRUE(dse);
  EXPECT_EQ(dse->prepopulate_id(), TemplateURLPrepopulateData::naver.id);
  EXPECT_FALSE(service().GetTemplateURLForGUID(osdd_guid));
  EXPECT_EQ(service().GetTemplateURLForKeyword(
                TemplateURLPrepopulateData::naver.keyword),
            dse);
  EXPECT_FALSE(service().HiddenFromLists(dse));
}

// In JP with shadow variants, the regional list has `yahoo_jp_next` (ID 116),
// and `yahoo_jp` (ID 2) is a regional variant, only kept for users who already
// have it.
class TemplateURLServiceSetDseByPrepopulateIdShadowVariantsTest
    : public TemplateURLServiceSetDseByPrepopulateIdTest {
 public:
  TemplateURLServiceSetDseByPrepopulateIdShadowVariantsTest()
      : TemplateURLServiceSetDseByPrepopulateIdTest(
            "JP",
            {switches::kPrepopulatedEnginesShadowVariants,
             switches::kApplySearchEngineTypeMigration}) {}
};

TEST_F(TemplateURLServiceSetDseByPrepopulateIdShadowVariantsTest,
       SwitchFromShadowVariant) {
  Load();
  const int shadow_id = TemplateURLPrepopulateData::yahoo_jp.id;
  const int next_id = TemplateURLPrepopulateData::yahoo_jp_next.id;
  TemplateURL* shadow = service().Add(
      std::make_unique<TemplateURL>(*TemplateURLDataFromPrepopulatedEngine(
          TemplateURLPrepopulateData::yahoo_jp)));
  ASSERT_TRUE(shadow);
  service().SetUserSelectedDefaultSearchProvider(shadow);
  ASSERT_EQ(service().GetDefaultSearchProvider(), shadow);

  // Selecting the shadow variant while it's the DSE is a no-op.
  SetDse(shadow_id);
  EXPECT_EQ(service().GetDefaultSearchProvider(), shadow);

  SetDse(next_id);

  const TemplateURL* dse = service().GetDefaultSearchProvider();
  ASSERT_TRUE(dse);
  EXPECT_EQ(dse->prepopulate_id(), next_id);
  EXPECT_THAT(GetEnginesWithPrepopulateId(next_id), testing::ElementsAre(dse));
  EXPECT_THAT(GetEnginesWithPrepopulateId(shadow_id),
              testing::ElementsAre(shadow));
}

// Not expected from the picker, which only offers the shadow variant when it's
// the DSE, but could happen with stale picker data.
TEST_F(TemplateURLServiceSetDseByPrepopulateIdShadowVariantsTest,
       ResolvesShadowVariantDefinition) {
  Load();
  const int shadow_id = TemplateURLPrepopulateData::yahoo_jp.id;
  const int next_id = TemplateURLPrepopulateData::yahoo_jp_next.id;
  ASSERT_EQ(shadow_id, TemplateURLPrepopulateData::yahoo.id);
  TemplateURL* next = AddRegionalEngine(next_id);
  ASSERT_TRUE(next);
  ASSERT_THAT(GetEnginesWithPrepopulateId(shadow_id), testing::IsEmpty());

  SetDse(shadow_id);

  // The JP regional variant is used, not the first `yahoo` entry with the same
  // ID in the full list.
  const TemplateURL* dse = service().GetDefaultSearchProvider();
  ASSERT_TRUE(dse);
  EXPECT_EQ(dse->prepopulate_id(), shadow_id);
  EXPECT_EQ(dse->url(), TemplateURLPrepopulateData::yahoo_jp.search_url);
  EXPECT_NE(dse->url(), TemplateURLPrepopulateData::yahoo.search_url);

  // Both engines share the `yahoo.co.jp` keyword. The previously listed one is
  // kept, and still resolves the keyword.
  EXPECT_THAT(GetEnginesWithPrepopulateId(next_id), testing::ElementsAre(next));
  EXPECT_EQ(service().GetTemplateURLForKeyword(
                TemplateURLPrepopulateData::yahoo_jp.keyword),
            next);
}

// -- RemoveUserAddedTemplateURLs ----------------------------------------------

// Reuses the regional setup and helpers from the fixture above. Prepopulated
// engines from other regions are added to the model when the user selects them
// as default, e.g. from the "More search engines" dialog in settings.
using TemplateURLServiceRemoveUserAddedTest =
    TemplateURLServiceSetDseByPrepopulateIdTest;

TEST_F(TemplateURLServiceRemoveUserAddedTest,
       RemovesEditedEnginesFromOtherRegions) {
  Load();
  ASSERT_TRUE(service().GetDefaultSearchProvider());
  const int regional_dse_id =
      service().GetDefaultSearchProvider()->prepopulate_id();
  ASSERT_NE(regional_dse_id, 0);

  // Edited regional engines are kept.
  TemplateURL* regional = AddRegionalEngine(GetNonDefaultRegionalEngineId());
  ASSERT_TRUE(regional);
  const int regional_id = regional->prepopulate_id();
  service().ResetTemplateURL(regional, u"Edited regional", u"edited_regional",
                             regional->url());

  // Edited engines from other regions are removed, even though
  // `RepairPrepopulatedSearchEngines()` keeps them.
  const int other_region_id = TemplateURLPrepopulateData::naver.id;
  ASSERT_FALSE(resolver().GetPrepopulatedEngine(other_region_id));
  SetDse(other_region_id);
  TemplateURL* other_region = service().GetTemplateURLForKeyword(
      TemplateURLPrepopulateData::naver.keyword);
  ASSERT_TRUE(other_region);
  service().ResetTemplateURL(other_region, u"Edited", u"edited",
                             other_region->url());
  ASSERT_FALSE(other_region->safe_for_autoreplace());
  SetDse(regional_dse_id);

  service().RemoveUserAddedTemplateURLs();

  EXPECT_THAT(GetEnginesWithPrepopulateId(other_region_id), testing::IsEmpty());
  EXPECT_THAT(GetEnginesWithPrepopulateId(regional_id),
              testing::ElementsAre(regional));
  EXPECT_EQ(service().GetDefaultSearchProvider()->prepopulate_id(),
            regional_dse_id);
}

// Covers engines whose `prepopulate_id` matches no known prepopulated engine,
// e.g. because it was tampered with in the database.
TEST_F(TemplateURLServiceRemoveUserAddedTest,
       RemovesEnginesWithUnknownPrepopulateId) {
  Load();
  TemplateURLData data;
  data.SetShortName(u"Unknown");
  data.SetKeyword(u"unknown");
  data.SetURL("https://unknown.com/search?q={searchTerms}");
  data.prepopulate_id = 999999;
  data.safe_for_autoreplace = false;
  ASSERT_FALSE(resolver().GetEngineFromFullList(data.prepopulate_id));
  ASSERT_TRUE(service().Add(std::make_unique<TemplateURL>(data)));

  service().RemoveUserAddedTemplateURLs();

  EXPECT_FALSE(service().GetTemplateURLForKeyword(u"unknown"));
}

// The default search engine is never removed, even if it is from another
// region. During a profile reset, `RepairPrepopulatedSearchEngines()` makes a
// regional engine the default beforehand.
TEST_F(TemplateURLServiceRemoveUserAddedTest, KeepsDefaultFromOtherRegion) {
  Load();
  const int other_region_id = TemplateURLPrepopulateData::naver.id;
  SetDse(other_region_id);
  const TemplateURL* dse = service().GetDefaultSearchProvider();
  ASSERT_TRUE(dse);
  ASSERT_EQ(dse->prepopulate_id(), other_region_id);

  service().RemoveUserAddedTemplateURLs();

  EXPECT_EQ(service().GetDefaultSearchProvider(), dse);
  EXPECT_THAT(GetEnginesWithPrepopulateId(other_region_id),
              testing::ElementsAre(dse));
}

namespace {

class MockTemplateURLServiceObserver : public TemplateURLServiceObserver {
 public:
  MOCK_METHOD(void, OnTemplateURLServiceChanged, (), (override));
};

class MockTemplateURLServiceClient : public TemplateURLServiceClient {
 public:
  void Shutdown() override {}
  void SetOwner(TemplateURLService* owner) override {}
  void DeleteAllSearchTermsForKeyword(TemplateURLID id) override {}
  MOCK_METHOD(void,
              SetKeywordSearchTermsForURL,
              (const GURL&, TemplateURLID, const std::u16string&),
              (override));
  void AddKeywordGeneratedVisit(const GURL& url) override {}
};

class TemplateURLServiceWithMockClientTest
    : public TemplateURLServiceUnitTestBase {
 public:
  void SetUp() override {
    TemplateURLServiceUnitTestBase::SetUp();
    template_url_service().Load();
    TemplateURLServiceLoadWaiter().WaitForLoadComplete(template_url_service());
  }

  void TearDown() override {
    client_ = nullptr;
    TemplateURLServiceUnitTestBase::TearDown();
  }

 protected:
  std::unique_ptr<TemplateURLService> CreateService() override {
    auto client = std::make_unique<MockTemplateURLServiceClient>();
    client_ = client.get();
    return std::make_unique<TemplateURLService>(
        pref_service(), search_engine_choice_service(),
        prepopulate_data_resolver(), regional_capabilities_service(),
        profile_metrics_service(), std::make_unique<SearchTermsData>(),
        /*web_data_service=*/nullptr, std::move(client),
        base::RepeatingClosure());
  }

  MockTemplateURLServiceClient& client() { return *client_; }

 private:
  raw_ptr<MockTemplateURLServiceClient> client_ = nullptr;
};

using TemplateURLServiceSkipVisitTimeTest =
    TemplateURLServiceWithMockClientTest;

class TemplateURLServiceSkipVisitTimeParamTest
    : public TemplateURLServiceSkipVisitTimeTest,
      public testing::WithParamInterface<bool> {};

constexpr base::Time kOldTime = base::Time::FromTimeT(100);

}  // namespace

TEST_P(TemplateURLServiceSkipVisitTimeParamTest,
       UpdatesVisitTimeOnlyWhenNotSkipped) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureState(
      switches::kSkipPrepopulatedTemplateURLVisitTimeUpdate, GetParam());

  const TemplateURL* dse = template_url_service().GetDefaultSearchProvider();
  const base::Time initial_dse_last_visited = dse->last_visited();
  const GURL dse_search_url(
      template_url_service().GenerateSearchURLForDefaultSearchProvider(
          u"cats"));

  testing::StrictMock<MockTemplateURLServiceObserver> observer;
  base::ScopedObservation<TemplateURLService, TemplateURLServiceObserver>
      observation(&observer);
  observation.Observe(&template_url_service());

  EXPECT_CALL(client(), SetKeywordSearchTermsForURL(dse_search_url, dse->id(),
                                                    std::u16string(u"cats")));
  EXPECT_CALL(observer, OnTemplateURLServiceChanged())
      .Times(GetParam() ? 0 : 1);
  template_url_service().OnHistoryURLVisited(
      {dse_search_url, /*is_keyword_transition=*/false});
  testing::Mock::VerifyAndClearExpectations(&client());
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_EQ(dse->last_visited() == initial_dse_last_visited, GetParam());

  observation.Reset();
  std::unique_ptr<TemplateURLData> custom_data =
      GenerateDummyTemplateURLData("custom");
  custom_data->last_visited = kOldTime;
  const TemplateURL* custom =
      template_url_service().Add(std::make_unique<TemplateURL>(*custom_data));
  observation.Observe(&template_url_service());

  const GURL custom_search_url("http://customfoo/dogs");
  EXPECT_CALL(client(),
              SetKeywordSearchTermsForURL(custom_search_url, custom->id(),
                                          std::u16string(u"dogs")));
  EXPECT_CALL(observer, OnTemplateURLServiceChanged());
  template_url_service().OnHistoryURLVisited(
      {custom_search_url, /*is_keyword_transition=*/false});
  testing::Mock::VerifyAndClearExpectations(&client());
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_NE(custom->last_visited(), kOldTime);

  observation.Reset();
  std::unique_ptr<TemplateURLData> custom_dse_data =
      GenerateDummyTemplateURLData("customdse");
  custom_dse_data->last_visited = kOldTime;
  TemplateURL* custom_dse = template_url_service().Add(
      std::make_unique<TemplateURL>(*custom_dse_data));
  template_url_service().SetUserSelectedDefaultSearchProvider(
      custom_dse, search_engines::ChoiceMadeLocation::kOther);
  observation.Observe(&template_url_service());

  const GURL custom_dse_search_url("http://customdsefoo/birds");
  EXPECT_CALL(client(), SetKeywordSearchTermsForURL(custom_dse_search_url,
                                                    custom_dse->id(),
                                                    std::u16string(u"birds")));
  EXPECT_CALL(observer, OnTemplateURLServiceChanged());
  template_url_service().OnHistoryURLVisited(
      {custom_dse_search_url, /*is_keyword_transition=*/false});
  EXPECT_NE(custom_dse->last_visited(), kOldTime);
}

INSTANTIATE_TEST_SUITE_P(,
                         TemplateURLServiceSkipVisitTimeParamTest,
                         testing::Bool());

TEST_F(TemplateURLServiceSkipVisitTimeTest,
       CoMatchingCustomEngineStillUpdated) {
  base::test::ScopedFeatureList feature_list(
      switches::kSkipPrepopulatedTemplateURLVisitTimeUpdate);
  std::unique_ptr<TemplateURLData> prepopulated_data =
      GenerateDummyTemplateURLData("shared");
  prepopulated_data->prepopulate_id = 999999;
  prepopulated_data->last_visited = kOldTime;
  const TemplateURL* prepopulated = template_url_service().Add(
      std::make_unique<TemplateURL>(*prepopulated_data));

  std::unique_ptr<TemplateURLData> custom_data =
      GenerateDummyTemplateURLData("shared");
  custom_data->SetShortName(u"shared_custom");
  custom_data->SetKeyword(u"shared_custom");
  custom_data->last_visited = kOldTime;
  const TemplateURL* custom =
      template_url_service().Add(std::make_unique<TemplateURL>(*custom_data));

  testing::StrictMock<MockTemplateURLServiceObserver> observer;
  base::ScopedObservation<TemplateURLService, TemplateURLServiceObserver>
      observation(&observer);
  observation.Observe(&template_url_service());

  const GURL search_url("http://sharedfoo/cats");
  EXPECT_CALL(client(), SetKeywordSearchTermsForURL(
                            search_url, prepopulated->id(), testing::_));
  EXPECT_CALL(client(), SetKeywordSearchTermsForURL(search_url, custom->id(),
                                                    testing::_));
  EXPECT_CALL(observer, OnTemplateURLServiceChanged());
  template_url_service().OnHistoryURLVisited(
      {search_url, /*is_keyword_transition=*/false});

  EXPECT_EQ(prepopulated->last_visited(), kOldTime);
  EXPECT_NE(custom->last_visited(), kOldTime);
}

namespace {

// Runs with the search host override enabled.
class TemplateURLServiceGoogleSearchHostOverrideVisitTest
    : public TemplateURLServiceWithMockClientTest {
 public:
  TemplateURLServiceGoogleSearchHostOverrideVisitTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        google_util::kGoogleSearchHostOverride,
        {{google_util::kGoogleSearchHostOverrideHostname.name,
          "alt.google.com"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

// Tests that visits to search URLs on the Google base URL host still record
// keyword search terms for the Google engine while the override is active.
TEST_F(TemplateURLServiceGoogleSearchHostOverrideVisitTest,
       RecordsSearchTermsForGoogleBaseURLHost) {
  const TemplateURL* dse = template_url_service().GetDefaultSearchProvider();
  ASSERT_TRUE(dse);
  ASSERT_EQ(TemplateURLPrepopulateData::google.id, dse->prepopulate_id());

  const GURL www_search_url("https://www.google.com/search?q=cats");
  EXPECT_CALL(client(), SetKeywordSearchTermsForURL(www_search_url, dse->id(),
                                                    std::u16string(u"cats")));
  template_url_service().OnHistoryURLVisited(
      {www_search_url, /*is_keyword_transition=*/false});
}
