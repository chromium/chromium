// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/search_engines/model/search_engines_util.h"

#include <memory>
#include <string>

#include "base/test/task_environment.h"
#include "base/values.h"
#include "components/search_engines/default_search_manager.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

class SearchEnginesUtilTest : public testing::Test {
 protected:
  void SetUp() override { template_url_service()->Load(); }

  TemplateURLService* template_url_service() {
    return search_engines_test_environment_.template_url_service();
  }

  sync_preferences::TestingPrefServiceSyncable& pref_service() {
    return search_engines_test_environment_.pref_service();
  }

  void SetDefaultSearchProvider(const std::u16string& short_name,
                                const std::u16string& keyword,
                                const std::string& url) {
    TemplateURLData data;
    data.SetShortName(short_name);
    data.SetKeyword(keyword);
    data.SetURL(url);
    TemplateURL* provider =
        template_url_service()->Add(std::make_unique<TemplateURL>(data));
    ASSERT_TRUE(provider);
    template_url_service()->SetUserSelectedDefaultSearchProvider(provider);
  }

 private:
  base::test::TaskEnvironment task_environment_;
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
};

// Tests that `IsDefaultSearchEngineSearchOrRootURL()` returns false for null
// services, invalid URLs, or missing default search providers.
TEST_F(SearchEnginesUtilTest, NullServiceOrInvalidURL) {
  EXPECT_FALSE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      nullptr, GURL("https://www.google.com/search?q=cats")));
  EXPECT_FALSE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL()));

  base::DictValue disabled_dict;
  disabled_dict.Set(DefaultSearchManager::kDisabledByPolicy, true);
  pref_service().SetManagedPref(
      DefaultSearchManager::kDefaultSearchProviderDataPrefName,
      std::move(disabled_dict));
  ASSERT_FALSE(template_url_service()->GetDefaultSearchProvider());
  EXPECT_FALSE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL("https://www.google.com/search?q=cats")));
}

// Tests that `IsDefaultSearchEngineSearchOrRootURL()` matches the default
// search engine's search and root URLs while excluding non-search paths on the
// same origin, other subdomains, and unrelated domains.
TEST_F(SearchEnginesUtilTest, MatchesDefaultSearchProviderOnly) {
  SetDefaultSearchProvider(u"Google", u"google.com",
                           "https://www.google.com/search?q={searchTerms}");

  EXPECT_TRUE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL("https://www.google.com/search?q=cats")));
  EXPECT_TRUE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL("https://www.google.com/")));
  EXPECT_FALSE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL("https://www.google.com/maps/place/Paris")));
  EXPECT_FALSE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL("https://maps.google.com/?q=Paris")));
  EXPECT_FALSE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL("https://drive.google.com/drive/my-drive")));
  EXPECT_FALSE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL("https://www.example.com/")));

  SetDefaultSearchProvider(u"ExampleSearch", u"examplese.com",
                           "https://www.examplese.com/search?q={searchTerms}");

  EXPECT_TRUE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL("https://www.examplese.com/search?q=cats")));
  EXPECT_TRUE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL("https://www.examplese.com/")));
  EXPECT_FALSE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL("https://www.google.com/search?q=cats")));
  EXPECT_FALSE(search_engines::IsDefaultSearchEngineSearchOrRootURL(
      template_url_service(), GURL("https://www.google.com/")));
}

}  // namespace
