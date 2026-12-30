// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/featured_search_provider.h"

#include <stddef.h>

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/format_macros.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/rtl.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_controller_config.h"
#include "components/omnibox/browser/autocomplete_enums.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/autocomplete_provider.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/fake_autocomplete_provider.h"
#include "components/omnibox/browser/fake_autocomplete_provider_client.h"
#include "components/omnibox/browser/featured_agent_frecency.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/test_scheme_classifier.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_id.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "ui/base/resource/mock_resource_bundle_delegate.h"
#include "ui/base/resource/resource_bundle.h"
#include "url/gurl.h"

namespace {

constexpr char16_t kBookmarksKeyword[] = u"@bookmarks";
constexpr char16_t kHistoryKeyword[] = u"@history";
constexpr char16_t kTabsKeyword[] = u"@tabs";
constexpr char16_t kGeminiKeyword[] = u"@gemini";

const std::string kBookmarksUrl =
    template_url_starter_pack_data::bookmarks.destination_url;
const std::string kHistoryUrl =
    template_url_starter_pack_data::history.destination_url;
const std::string kTabsUrl =
    template_url_starter_pack_data::tabs.destination_url;
const std::string kGeminiUrl =
    template_url_starter_pack_data::gemini.destination_url;
const std::string kPageUrl =
    template_url_starter_pack_data::page.destination_url;
const std::string kAiModeUrl =
    template_url_starter_pack_data::ai_mode.destination_url;

struct TestData {
  const std::u16string input;
  const std::vector<std::string> output;
};

struct IphData {
  const IphType iph_type;
  const std::u16string iph_contents;
  const std::u16string iph_link_text;
  const GURL iph_link_url;
};

std::u16string FeaturedKeywordN(int n) {
  return base::UTF8ToUTF16("@featured" + base::NumberToString(n));
}

std::string FeaturedUrlN(int n) {
  return "https://featured" + base::NumberToString(n) + ".com/q={searchTerms}";
}

AutocompleteInput MakeTypedInput(const std::u16string& text) {
  AutocompleteInput input(text, metrics::OmniboxEventProto::OTHER,
                          TestSchemeClassifier());
  input.set_allow_exact_keyword_match(false);
  return input;
}

void RegisterExtensionTURL(TemplateURLService* turl_service,
                           const std::string& id,
                           const std::string& name,
                           const std::string& keyword,
                           base::Time install_time = base::Time::Now()) {
  turl_service->RegisterExtensionControlledTURL(
      id, name, keyword, "chrome-extension://" + id + "/?q={searchTerms}",
      install_time, /*unscoped_mode_allowed=*/false);
}

void RegisterAgentTURL(TemplateURLService* turl_service,
                       const std::string& id,
                       const std::string& name,
                       const std::string& keyword,
                       base::Time install_time = base::Time::Now()) {
  turl_service->RegisterExtensionControlledTURL(
      id, name, keyword, "chrome-extension://" + id + "/?q={searchTerms}",
      install_time, /*unscoped_mode_allowed=*/false,
      /*is_agent_extension=*/true);
}

TemplateURL* AddCustomTURL(TemplateURLService* turl_service,
                           std::u16string_view name,
                           std::u16string_view keyword,
                           const std::string& url) {
  TemplateURLData data;
  data.SetShortName(name);
  data.SetKeyword(keyword);
  data.SetURL(url);
  data.is_active = TemplateURLData::ActiveStatus::kTrue;
  return turl_service->Add(std::make_unique<TemplateURL>(data));
}

const AutocompleteMatch* FindFeaturedMatch(const AutocompleteResult& result,
                                           const std::u16string& fill) {
  auto it = std::ranges::find_if(result, [&fill](const AutocompleteMatch& m) {
    return m.provider &&
           m.provider->type() == AutocompleteProvider::Type::kFeaturedSearch &&
           m.fill_into_edit == fill;
  });
  return it == result.end() ? nullptr : &*it;
}

const AutocompleteMatch* FindMatchByFill(const ACMatches& matches,
                                         std::u16string_view fill) {
  auto it =
      std::ranges::find(matches, fill, &AutocompleteMatch::fill_into_edit);
  return it == matches.end() ? nullptr : &*it;
}

std::vector<std::pair<std::u16string, int>> SortedFillsAndRelevances(
    const ACMatches& matches) {
  std::vector<std::pair<std::u16string, int>> result;
  for (const auto& match : matches) {
    result.emplace_back(match.fill_into_edit, match.relevance);
  }
  std::ranges::stable_sort(
      result, [](const auto& a, const auto& b) { return a.second > b.second; });
  return result;
}

using RankedMatch = std::pair<std::u16string, int>;

std::vector<RankedMatch> ExpectedAtMatches(
    std::initializer_list<std::u16string_view> pool) {
  std::vector<RankedMatch> out = {{u"@corp", 1470}};
  int relevance = 1466;
  for (std::u16string_view keyword : pool) {
    out.emplace_back(keyword, relevance--);
  }
  out.insert(out.end(), {{u"@aimode", 1460},
                         {u"@history", 1458},
                         {u"@bookmarks", 1457},
                         {u"@tabs", 1455}});
  return out;
}

void RecordAgentUsage(PrefService& prefs,
                      TemplateURLService* turl_service,
                      std::u16string_view keyword,
                      int count,
                      base::Time when) {
  const TemplateURL* turl =
      turl_service->GetTemplateURLForKeyword(std::u16string(keyword));
  ASSERT_TRUE(turl) << base::UTF16ToUTF8(keyword);
  for (int i = 0; i < count; ++i) {
    omnibox::RecordFeaturedAgentUsageForTesting(prefs, *turl, when);
  }
}

}  // namespace

class FeaturedSearchProviderTest : public testing::Test {
 public:
  FeaturedSearchProviderTest(const FeaturedSearchProviderTest&) = delete;
  FeaturedSearchProviderTest& operator=(const FeaturedSearchProviderTest&) =
      delete;

 protected:
  FeaturedSearchProviderTest() = default;
  ~FeaturedSearchProviderTest() override = default;

  void SetUp() override {
    toolbelt_scoped_config_.Get().enabled = true;
    client_ = std::make_unique<FakeAutocompleteProviderClient>();
    provider_ =
        new FeaturedSearchProvider(client_.get(), /*show_iph_matches=*/true);
    omnibox::RegisterProfilePrefs(
        static_cast<sync_preferences::TestingPrefServiceSyncable*>(
            client_->GetPrefs())
            ->registry());
  }
  void TearDown() override { provider_ = nullptr; }

  void RunTest(const std::vector<TestData> cases) {
    for (size_t i = 0; i < cases.size(); ++i) {
      SCOPED_TRACE(base::StringPrintf(
          "case %" PRIuS ": %s", i, base::UTF16ToUTF8(cases[i].input).c_str()));
      AutocompleteInput input(cases[i].input, metrics::OmniboxEventProto::OTHER,
                              TestSchemeClassifier());
      input.set_allow_exact_keyword_match(false);
      provider_->Start(input, false);
      EXPECT_TRUE(provider_->done());

      std::vector<GURL> actual_urls;
      std::ranges::transform(
          provider_->matches(), std::back_inserter(actual_urls),
          [](const auto& match) { return match.destination_url; });
      std::vector<GURL> expected_urls;
      std::ranges::transform(cases[i].output, std::back_inserter(expected_urls),
                             [](const std::string& url) { return GURL(url); });
      EXPECT_THAT(actual_urls, testing::ElementsAreArray(expected_urls));
    }
  }

  void RunAndVerifyIph(const AutocompleteInput& input,
                       const std::vector<IphData> expected_iphs) {
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    ACMatches matches = provider_->matches();
    if (matches.size() == expected_iphs.size()) {
      for (size_t j = 0; j < expected_iphs.size(); ++j) {
        EXPECT_EQ(matches[j].iph_type, expected_iphs[j].iph_type);
        EXPECT_EQ(matches[j].contents, expected_iphs[j].iph_contents);
        EXPECT_EQ(matches[j].iph_link_text, expected_iphs[j].iph_link_text);
        EXPECT_EQ(matches[j].iph_link_url, expected_iphs[j].iph_link_url);
      }
    } else {
      EXPECT_EQ(matches.size(), expected_iphs.size());
    }
  }

  void RunAndVerifyIphTypes(const AutocompleteInput& input,
                            const std::vector<IphType> expected_iph_types) {
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    ACMatches matches = provider_->matches();
    if (matches.size() == expected_iph_types.size()) {
      for (size_t j = 0; j < expected_iph_types.size(); ++j)
        EXPECT_EQ(matches[j].iph_type, expected_iph_types[j]);
    } else {
      EXPECT_EQ(matches.size(), expected_iph_types.size());
    }
  }

  // Populate the TemplateURLService with starter pack entries.
  void AddStarterPackEntriesToTemplateUrlService() {
    std::vector<std::unique_ptr<TemplateURLData>> turls =
        template_url_starter_pack_data::GetStarterPackEngines();
    for (auto& turl : turls) {
      client_->GetTemplateURLService()->Add(
          std::make_unique<TemplateURL>(std::move(*turl)));
    }
  }

  // Add a new featured search engine to the TemplateURLService.
  void AddFeaturedEnterpriseSearchEngine(
      const std::u16string& keyword,
      const std::string& url,
      const TemplateURLData::PolicyOrigin& policy_origin,
      const TemplateURLData::ActiveStatus& is_active =
          TemplateURLData::ActiveStatus::kTrue) {
    TemplateURLData template_url_data;
    template_url_data.SetKeyword(keyword);
    template_url_data.SetShortName(keyword + u" Name");
    template_url_data.SetURL(url);
    template_url_data.policy_origin = policy_origin;
    template_url_data.enforced_by_policy = true;
    template_url_data.featured_by_policy = true;
    template_url_data.safe_for_autoreplace = false;
    template_url_data.is_active = is_active;

    client_->GetTemplateURLService()->Add(
        std::make_unique<TemplateURL>(template_url_data));
  }

  // Populates starter pack, enterprise, and agent engines for description
  // classification tests. Call before swapping ResourceBundle so starter pack
  // names and keywords come from the real locale pack.
  void PopulateDescriptionTestEngines() {
    TemplateURLService* turl_service = client_->GetTemplateURLService();
    turl_service->Load();
    AddStarterPackEntriesToTemplateUrlService();
    AddFeaturedEnterpriseSearchEngine(
        u"@corp", "https://corp.example.com/?q={searchTerms}",
        TemplateURLData::PolicyOrigin::kSiteSearch);
    static_cast<FakeAutocompleteProviderClient*>(client_.get())
        ->set_enabled_agent_extensions({"ext_t"});
    RegisterAgentTURL(turl_service, "ext_t", "Agent", "t");
  }

  // Starts the provider on "@" with `ask_format` and `search_format` overriding
  // the localized instant-keyword description templates.
  void StartWithKeywordFormats(std::u16string_view ask_format,
                               std::u16string_view search_format) {
    testing::NiceMock<ui::MockResourceBundleDelegate> delegate;
    ON_CALL(delegate, GetLocalizedString(IDS_OMNIBOX_INSTANT_KEYWORD_ASK_TEXT,
                                         testing::_))
        .WillByDefault([&](int, std::u16string* value) {
          *value = ask_format;
          return true;
        });
    ON_CALL(delegate, GetLocalizedString(
                          IDS_OMNIBOX_INSTANT_KEYWORD_SEARCH_TEXT, testing::_))
        .WillByDefault([&](int, std::u16string* value) {
          *value = search_format;
          return true;
        });
    ui::ResourceBundle mock_bundle(&delegate);
    ui::ResourceBundle::SharedInstanceSwapperForTesting swapper(&mock_bundle);
    provider_->Start(MakeTypedInput(u"@"), false);
  }

  base::test::TaskEnvironment task_environment_;
  omnibox_feature_configs::ScopedConfigForTesting<
      omnibox_feature_configs::Toolbelt>
      toolbelt_scoped_config_;
  std::unique_ptr<MockAutocompleteProviderClient> client_;
  scoped_refptr<FeaturedSearchProvider> provider_;
};

TEST_F(FeaturedSearchProviderTest, NonAtPrefix) {
  std::vector<TestData> test_cases = {
      // Typing text that doesn't start with "@" should give nothing.
      {u"g@rb@g3", {}},
      {u"www.google.com", {}},
      {u"http:www.google.com", {}},
      {u"http://www.google.com", {}},
      {u"file:filename", {}},
      {u"chrome:", {}},
      {u"chrome://", {}},
      {u"chrome://version", {}},
  };

  RunTest(test_cases);
}

TEST_F(FeaturedSearchProviderTest, DoesNotSupportMatchesOnFocus) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({}, {omnibox::kStarterPackIPH});
  client_->GetPrefs()->SetBoolean(omnibox::kDismissedHistoryScopePromo, true);

  AutocompleteInput input(u"@tabs", metrics::OmniboxEventProto::OTHER,
                          TestSchemeClassifier());
  input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
  provider_->Start(input, false);
  EXPECT_TRUE(provider_->matches().empty());
}

TEST_F(FeaturedSearchProviderTest, StarterPack) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({omnibox::kAiModeStartPack},
                            {omnibox::kStarterPackExpansion});

  AddStarterPackEntriesToTemplateUrlService();

  std::vector<TestData> typing_scheme_cases = {
      // Typing the keyword without '@' or past the keyword shouldn't produce
      // results.
      {u"b", {}},
      {u"bookmarks", {}},
      {u"his", {}},
      {u"history", {}},
      {u"@historyasdjflk", {}},
      {u"@bookmarksasld", {}},
      {u"tabs", {}},

      // With the expansion flag disabled, typing the `@gemini` keyword should
      // not provide the Gemini suggestion.
      {u"@gemini", {}},

      // Typing '@' should give all the starter pack suggestions.
      {u"@", {kAiModeUrl, kBookmarksUrl, kHistoryUrl, kTabsUrl}},

      // Typing a portion of "@bookmarks" should give the bookmarks suggestion.
      {std::u16string(kBookmarksKeyword, 0, 3), {kBookmarksUrl}},
      {kBookmarksKeyword, {kBookmarksUrl}},

      // Typing a portion of "@history" should give the default urls.
      {std::u16string(kHistoryKeyword, 0, 3), {kHistoryUrl}},
      {kHistoryKeyword, {kHistoryUrl}},

      // Typing a portion of "@tabs" should give the default urls.
      {std::u16string(kTabsKeyword, 0, 3), {kTabsUrl}},
      {kTabsKeyword, {kTabsUrl}},
  };

  RunTest(typing_scheme_cases);
}

TEST_F(FeaturedSearchProviderTest, StarterPackExpansion) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack}, {});

  AddStarterPackEntriesToTemplateUrlService();
  std::vector<TestData> typing_scheme_cases = {
      // Typing the keyword without '@' or past the keyword shouldn't produce
      // results.
      {u"b", {}},
      {u"bookmarks", {}},
      {u"his", {}},
      {u"history", {}},
      {u"@historyasdjflk", {}},
      {u"@bookmarksasld", {}},
      {u"tabs", {}},
      {u"gemi", {}},

      // Typing '@' should give all the starter pack suggestions.
      {u"@", {kAiModeUrl, kBookmarksUrl, kGeminiUrl, kHistoryUrl, kTabsUrl}},

      // Typing a portion of "@bookmarks" should give the bookmarks suggestion.
      {std::u16string(kBookmarksKeyword, 0, 3), {kBookmarksUrl}},
      {kBookmarksKeyword, {kBookmarksUrl}},

      // Typing a portion of "@history" should give the default urls.
      {std::u16string(kHistoryKeyword, 0, 3), {kHistoryUrl}},
      {kHistoryKeyword, {kHistoryUrl}},

      // Typing a portion of "@tabs" should give the default urls.
      {std::u16string(kTabsKeyword, 0, 3), {kTabsUrl}},
      {kTabsKeyword, {kTabsUrl}},

      // Typing a portion of "@gemini" should give the default urls.
      {std::u16string(kGeminiKeyword, 0, 3), {kGeminiUrl}},
      {kGeminiKeyword, {kGeminiUrl}},
  };

  RunTest(typing_scheme_cases);
}

TEST_F(FeaturedSearchProviderTest, StarterPackExpansionRelevance) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack}, {});
  omnibox_feature_configs::ScopedConfigForTesting<
      omnibox_feature_configs::ContextualSearch>
      scoped_config;
  scoped_config.Get().starter_pack_page = true;

  AddStarterPackEntriesToTemplateUrlService();

  AutocompleteInput input(u"@", metrics::OmniboxEventProto::OTHER,
                          TestSchemeClassifier());
  input.set_prevent_inline_autocomplete(true);
  provider_->Start(input, false);
  EXPECT_TRUE(provider_->done());
  ACMatches matches = provider_->matches();
  ASSERT_EQ(template_url_starter_pack_data::GetStarterPackEngines().size(),
            matches.size());

  // Sort the matches according to relevances (in descending order), and make
  // sure that the matches are in the expected order.
  std::sort(matches.begin(), matches.end(), [](const auto& x, const auto& y) {
    return x.relevance > y.relevance;
  });

  auto expected_match_order = std::vector<std::string>{
      kAiModeUrl, kGeminiUrl, kHistoryUrl, kBookmarksUrl, kPageUrl, kTabsUrl,
  };
  ASSERT_EQ(matches.size(), expected_match_order.size());
  for (size_t i = 0; i < matches.size(); i++) {
    EXPECT_EQ(matches[i].destination_url, GURL(expected_match_order[i])) << i;
  }
}

TEST_F(FeaturedSearchProviderTest, FeaturedEnterpriseSearch) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack}, {});

  AddStarterPackEntriesToTemplateUrlService();

  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(2), FeaturedUrlN(2),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(1), FeaturedUrlN(1),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  // Inactive featured enterprise keywords should not be shown.
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(3), FeaturedUrlN(3),
                                    TemplateURLData::PolicyOrigin::kSiteSearch,
                                    TemplateURLData::ActiveStatus::kFalse);
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(5), FeaturedUrlN(5),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  AddFeaturedEnterpriseSearchEngine(
      FeaturedKeywordN(4), FeaturedUrlN(4),
      TemplateURLData::PolicyOrigin::kSearchAggregator);
  // At most 4 featured enterprise keywords should be shown.
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(6), FeaturedUrlN(6),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(7), FeaturedUrlN(7),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);

  std::vector<TestData> typing_scheme_cases = {
      // Typing the keyword without '@' or past the keyword shouldn't produce
      // results.
      {u"f", {}},
      {u"feat", {}},
      {u"featured1", {}},
      {u"featured2abs", {}},
      {u"@featured1xxa", {}},

      // Typing '@' should give all featured search engines and all the starter
      // pack suggestions. The provider does not change the order given
      // by TemplateURLService (which returns all keywords with the prefix in
      // alphabetical order). Re-ordering by relevance will be made
      // later on.
      {u"@",
       {kAiModeUrl, kBookmarksUrl, FeaturedUrlN(1), FeaturedUrlN(2),
        FeaturedUrlN(4), FeaturedUrlN(5), kGeminiUrl, kHistoryUrl, kTabsUrl}},

      // Typing a portion of "@featured" should give the featured engine
      // suggestions.
      {std::u16string(FeaturedKeywordN(1), 0, 3),
       {FeaturedUrlN(1), FeaturedUrlN(2), FeaturedUrlN(4), FeaturedUrlN(5)}},
      {FeaturedKeywordN(1), {FeaturedUrlN(1)}},
  };

  RunTest(typing_scheme_cases);
}

TEST_F(FeaturedSearchProviderTest, ZeroSuggestStarterPackIPHSuggestion) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kStarterPackIPH,
       omnibox::kAiModeStartPack},
      {});

  // "Focus" omnibox with zero input to put us in Zero suggest mode.
  AutocompleteInput input;
  input.set_focus_type(metrics::INTERACTION_FOCUS);

  // Run the provider, there should be one match corresponding to IPH for
  // Starter Pack.
  provider_->Start(input, false);
  ACMatches matches = provider_->matches();
  EXPECT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].type,
            omnibox::AutocompleteMatchType::kNullResultMessage);
  EXPECT_EQ(matches[0].iph_type, IphType::kGemini);

  // Not in ZPS, the IPH should not be provided.
  input.set_focus_type(metrics::INTERACTION_DEFAULT);
  provider_->Start(input, false);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);

  // "@" state - Confirm expected starter pack is still shown but no ZPS.
  AddStarterPackEntriesToTemplateUrlService();
  std::vector<TestData> typing_scheme_cases = {
      // Typing '@' should give all the starter pack suggestions, and no IPH.
      {u"@", {kAiModeUrl, kBookmarksUrl, kGeminiUrl, kHistoryUrl, kTabsUrl}}};
  RunTest(typing_scheme_cases);
}

TEST_F(FeaturedSearchProviderTest,
       ZeroSuggestStarterPackIPHSuggestion_DeleteMatch) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kStarterPackIPH}, {});
  PrefService* prefs = client_->GetPrefs();
  prefs->SetBoolean(omnibox::kDismissedHistoryScopePromo, true);

  // "Focus" omnibox with zero input to put us in Zero suggest mode.
  AutocompleteInput input;
  input.set_focus_type(metrics::INTERACTION_FOCUS);

  // Run the provider, there should be one match corresponding to IPH for
  // Starter Pack.
  EXPECT_FALSE(prefs->GetBoolean(omnibox::kDismissedGeminiIph));
  provider_->Start(input, false);
  ACMatches matches = provider_->matches();
  EXPECT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].type,
            omnibox::AutocompleteMatchType::kNullResultMessage);
  EXPECT_EQ(matches[0].iph_type, IphType::kGemini);

  // Call `DeleteMatch()`, match should be deleted from `matches_` and the pref
  // should be set to false.
  provider_->DeleteMatch(matches[0]);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);
  EXPECT_TRUE(prefs->GetBoolean(omnibox::kDismissedGeminiIph));

  // Run the provider again, IPH match should not be provided.
  provider_->Start(input, false);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);
}

TEST_F(FeaturedSearchProviderTest,
       ZeroSuggestFeaturedEnterpriseSiteSearchIPHSuggestion) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack},
      {omnibox::kStarterPackIPH});

  AddStarterPackEntriesToTemplateUrlService();

  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(2), FeaturedUrlN(2),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(1), FeaturedUrlN(1),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  // Inactive featured enterprise keywords should not be shown or included in
  // IPH.
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(3), FeaturedUrlN(3),
                                    TemplateURLData::PolicyOrigin::kSiteSearch,
                                    TemplateURLData::ActiveStatus::kFalse);

  // "Focus" omnibox with zero input to put us in Zero suggest mode.
  AutocompleteInput input;
  input.set_focus_type(metrics::INTERACTION_FOCUS);

  // Run the provider, there should be one match corresponding to IPH for
  // Enterprise search aggregator.
  provider_->Start(input, false);
  ACMatches matches = provider_->matches();
  EXPECT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].type,
            omnibox::AutocompleteMatchType::kNullResultMessage);
  EXPECT_EQ(matches[0].iph_type, IphType::kFeaturedEnterpriseSiteSearch);
  EXPECT_EQ(matches[0].contents,
            u"Type @ to search across featured1.com, featured2.com");

  // Not in ZPS, the IPH should not be provided.
  input.set_focus_type(metrics::INTERACTION_DEFAULT);
  provider_->Start(input, false);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);

  // "@" state - Confirm expected starter pack is still shown but no ZPS.
  std::vector<TestData> typing_scheme_cases = {
      // Typing '@' should give all the starter pack suggestions, and no IPH.
      {u"@",
       {kAiModeUrl, kBookmarksUrl, FeaturedUrlN(1), FeaturedUrlN(2), kGeminiUrl,
        kHistoryUrl, kTabsUrl}}};
  RunTest(typing_scheme_cases);
}

TEST_F(FeaturedSearchProviderTest,
       ZeroSuggestFeaturedSiteSearchIPHSuggestion_DeleteMatch) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({omnibox::kStarterPackExpansion},
                            {omnibox::kStarterPackIPH});
  PrefService* prefs = client_->GetPrefs();
  prefs->SetBoolean(omnibox::kDismissedHistoryScopePromo, true);

  AddStarterPackEntriesToTemplateUrlService();

  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(2), FeaturedUrlN(2),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(1), FeaturedUrlN(1),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  // Inactive featured enterprise keywords should not be shown or included in
  // IPH.
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(3), FeaturedUrlN(3),
                                    TemplateURLData::PolicyOrigin::kSiteSearch,
                                    TemplateURLData::ActiveStatus::kFalse);

  // "Focus" omnibox with zero input to put us in Zero suggest mode.
  AutocompleteInput input;
  input.set_focus_type(metrics::INTERACTION_FOCUS);

  // Run the provider, there should be one match corresponding to IPH for
  // featured Enterprise site search.
  EXPECT_FALSE(prefs->GetBoolean(
      omnibox::kDismissedFeaturedEnterpriseSiteSearchIphPrefName));
  provider_->Start(input, false);
  ACMatches matches = provider_->matches();
  EXPECT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].type,
            omnibox::AutocompleteMatchType::kNullResultMessage);
  EXPECT_EQ(matches[0].iph_type, IphType::kFeaturedEnterpriseSiteSearch);
  EXPECT_EQ(matches[0].contents,
            u"Type @ to search across featured1.com, featured2.com");

  // Call `DeleteMatch()`, match should be deleted from `matches_` and the pref
  // should be set to false.
  provider_->DeleteMatch(matches[0]);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);
  EXPECT_TRUE(prefs->GetBoolean(
      omnibox::kDismissedFeaturedEnterpriseSiteSearchIphPrefName));

  // Run the provider again, IPH match should not be provided.
  provider_->Start(input, false);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);
}

TEST_F(FeaturedSearchProviderTest,
       ZeroSuggestStarterPackIPHAfterFeaturedSiteSearchIPHDeleted) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kStarterPackIPH}, {});
  PrefService* prefs = client_->GetPrefs();
  prefs->SetBoolean(omnibox::kDismissedHistoryScopePromo, true);

  AddStarterPackEntriesToTemplateUrlService();

  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(2), FeaturedUrlN(2),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(1), FeaturedUrlN(1),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  // Inactive featured enterprise keywords should not be shown or included in
  // IPH.
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(3), FeaturedUrlN(3),
                                    TemplateURLData::PolicyOrigin::kSiteSearch,
                                    TemplateURLData::ActiveStatus::kFalse);

  // "Focus" omnibox with zero input to put us in Zero suggest mode.
  AutocompleteInput input;
  input.set_focus_type(metrics::INTERACTION_FOCUS);

  // Run the provider, there should be one match corresponding to IPH for
  // featured Enterprise site search.
  EXPECT_FALSE(prefs->GetBoolean(
      omnibox::kDismissedFeaturedEnterpriseSiteSearchIphPrefName));
  EXPECT_FALSE(prefs->GetBoolean(omnibox::kDismissedGeminiIph));
  provider_->Start(input, false);
  ACMatches matches = provider_->matches();
  EXPECT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].type,
            omnibox::AutocompleteMatchType::kNullResultMessage);
  EXPECT_EQ(matches[0].iph_type, IphType::kFeaturedEnterpriseSiteSearch);

  // Call `DeleteMatch()`, match should be deleted from `matches_` and the pref
  // should be set to false.
  provider_->DeleteMatch(matches[0]);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);
  EXPECT_TRUE(prefs->GetBoolean(
      omnibox::kDismissedFeaturedEnterpriseSiteSearchIphPrefName));
  EXPECT_FALSE(prefs->GetBoolean(omnibox::kDismissedGeminiIph));

  // Run the provider again, there should be one match corresponding to IPH for
  // Starter Pack.
  EXPECT_FALSE(prefs->GetBoolean(omnibox::kDismissedGeminiIph));
  provider_->Start(input, false);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].type,
            omnibox::AutocompleteMatchType::kNullResultMessage);
  EXPECT_EQ(matches[0].iph_type, IphType::kGemini);

  // Call `DeleteMatch()`, match should be deleted from `matches_` and the pref
  // should be set to false.
  provider_->DeleteMatch(matches[0]);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);
  EXPECT_TRUE(prefs->GetBoolean(
      omnibox::kDismissedFeaturedEnterpriseSiteSearchIphPrefName));
  EXPECT_TRUE(prefs->GetBoolean(omnibox::kDismissedGeminiIph));

  // Run the provider again, IPH match should not be provided.
  provider_->Start(input, false);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);
}

TEST_F(FeaturedSearchProviderTest,
       ZeroSuggestEnterpriseSearchAggregatorIPHSuggestion) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack},
      {omnibox::kStarterPackIPH});

  AddStarterPackEntriesToTemplateUrlService();

  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(1), FeaturedUrlN(1),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  AddFeaturedEnterpriseSearchEngine(
      FeaturedKeywordN(4), FeaturedUrlN(4),
      TemplateURLData::PolicyOrigin::kSearchAggregator);

  // "Focus" omnibox with zero input to put us in Zero suggest mode.
  AutocompleteInput input;
  input.set_focus_type(metrics::INTERACTION_FOCUS);

  // Run the provider, there should be one match corresponding to IPH for
  // Enterprise search aggregator.
  provider_->Start(input, false);
  ACMatches matches = provider_->matches();
  EXPECT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].type,
            omnibox::AutocompleteMatchType::kNullResultMessage);
  EXPECT_EQ(matches[0].iph_type, IphType::kEnterpriseSearchAggregator);

  // Not in ZPS, the IPH should not be provided.
  input.set_focus_type(metrics::INTERACTION_DEFAULT);
  provider_->Start(input, false);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);

  // "@" state - Confirm expected starter pack is still shown but no ZPS.
  std::vector<TestData> typing_scheme_cases = {
      // Typing '@' should give all the starter pack suggestions, and no IPH.
      {u"@",
       {kAiModeUrl, kBookmarksUrl, FeaturedUrlN(1), FeaturedUrlN(4), kGeminiUrl,
        kHistoryUrl, kTabsUrl}}};
  RunTest(typing_scheme_cases);
}

TEST_F(FeaturedSearchProviderTest,
       ZeroSuggestEnterpriseSearchAggregatorIPHSuggestion_DeleteMatch) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({omnibox::kStarterPackExpansion},
                            {omnibox::kStarterPackIPH});
  PrefService* prefs = client_->GetPrefs();
  prefs->SetBoolean(omnibox::kDismissedHistoryScopePromo, true);

  AddStarterPackEntriesToTemplateUrlService();

  AddFeaturedEnterpriseSearchEngine(
      FeaturedKeywordN(4), FeaturedUrlN(4),
      TemplateURLData::PolicyOrigin::kSearchAggregator);

  // "Focus" omnibox with zero input to put us in Zero suggest mode.
  AutocompleteInput input;
  input.set_focus_type(metrics::INTERACTION_FOCUS);

  // Run the provider, there should be one match corresponding to IPH for
  // Enterprise search aggregator.
  EXPECT_FALSE(prefs->GetBoolean(
      omnibox::kDismissedFeaturedEnterpriseSiteSearchIphPrefName));
  provider_->Start(input, false);
  ACMatches matches = provider_->matches();
  EXPECT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].type,
            omnibox::AutocompleteMatchType::kNullResultMessage);
  EXPECT_EQ(matches[0].iph_type, IphType::kEnterpriseSearchAggregator);

  // Call `DeleteMatch()`, match should be deleted from `matches_` and the pref
  // should be set to false.
  provider_->DeleteMatch(matches[0]);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);
  EXPECT_TRUE(prefs->GetBoolean(
      omnibox::kDismissedEnterpriseSearchAggregatorIphPrefName));

  // Run the provider again, IPH match should not be provided.
  provider_->Start(input, false);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);
}

TEST_F(
    FeaturedSearchProviderTest,
    ZeroSuggestFeaturedSiteSearchIPHAfterEnterpriseSearchAggregatorIPHDeleted) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kStarterPackIPH}, {});

  AddStarterPackEntriesToTemplateUrlService();

  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(1), FeaturedUrlN(1),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  AddFeaturedEnterpriseSearchEngine(
      FeaturedKeywordN(4), FeaturedUrlN(4),
      TemplateURLData::PolicyOrigin::kSearchAggregator);

  // "Focus" omnibox with zero input to put us in Zero suggest mode.
  AutocompleteInput input;
  input.set_focus_type(metrics::INTERACTION_FOCUS);

  // Run the provider, there should be one match corresponding to IPH for
  // Enterprise search aggregator.
  PrefService* prefs = client_->GetPrefs();
  EXPECT_FALSE(prefs->GetBoolean(
      omnibox::kDismissedEnterpriseSearchAggregatorIphPrefName));
  EXPECT_FALSE(prefs->GetBoolean(
      omnibox::kDismissedFeaturedEnterpriseSiteSearchIphPrefName));
  provider_->Start(input, false);
  ACMatches matches = provider_->matches();
  EXPECT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].type,
            omnibox::AutocompleteMatchType::kNullResultMessage);
  EXPECT_EQ(matches[0].iph_type, IphType::kEnterpriseSearchAggregator);

  // Call `DeleteMatch()`, match should be deleted from `matches_` and the pref
  // should be set to false.
  provider_->DeleteMatch(matches[0]);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 0u);
  EXPECT_TRUE(prefs->GetBoolean(
      omnibox::kDismissedEnterpriseSearchAggregatorIphPrefName));
  EXPECT_FALSE(prefs->GetBoolean(
      omnibox::kDismissedFeaturedEnterpriseSiteSearchIphPrefName));

  // Run the provider again, there should be one match corresponding to IPH for
  // featured Enterprise site search. The match should not include the search
  // aggregator keyword.
  EXPECT_FALSE(prefs->GetBoolean(
      omnibox::kDismissedFeaturedEnterpriseSiteSearchIphPrefName));
  provider_->Start(input, false);
  matches = provider_->matches();
  EXPECT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].type,
            omnibox::AutocompleteMatchType::kNullResultMessage);
  EXPECT_EQ(matches[0].iph_type, IphType::kFeaturedEnterpriseSiteSearch);
  EXPECT_EQ(matches[0].contents, u"Type @ to search across featured1.com");
}

TEST_F(FeaturedSearchProviderTest, HistoryScopePromo_Iph) {
  AddStarterPackEntriesToTemplateUrlService();

  AutocompleteInput zero_input(u"", metrics::OmniboxEventProto::OTHER,
                               TestSchemeClassifier());
  zero_input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
  AutocompleteInput non_zero_input(u"x", metrics::OmniboxEventProto::OTHER,
                                   TestSchemeClassifier());

  RunAndVerifyIph(zero_input,
                  {{IphType::kHistoryScopePromo,
                    u"Type @history to search your browsing history"}});
  RunAndVerifyIph(non_zero_input, {});
}

TEST_F(FeaturedSearchProviderTest, IphShownLimit) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {{omnibox::kStarterPackExpansion}, {omnibox::kStarterPackIPH}}, {});
  AddStarterPackEntriesToTemplateUrlService();
  AutocompleteInput input;
  input.set_focus_type(metrics::INTERACTION_FOCUS);

  auto test = [&](const AutocompleteInput& input,
                  const std::vector<IphType> expected_iph_types) {
    RunAndVerifyIphTypes(input, expected_iph_types);
    // Notify the provider which matches were shown.
    AutocompleteResult result;
    result.AppendMatches(provider_->matches());
    provider_->RegisterDisplayedMatches(result);
  };

  // Show up to 3 IPHs per session.
  {
    SCOPED_TRACE("");
    test(input, {IphType::kGemini});
  }
  {
    SCOPED_TRACE("");
    test(input, {IphType::kGemini});
  }
  {
    SCOPED_TRACE("");
    test(input, {IphType::kGemini});
  }
  {
    SCOPED_TRACE("");
    test(input, {});
  }

  // Start a new session, should see an IPH 3 more times. But not the same IPH
  // as before, since it already consumed its limit.
  provider_ =
      new FeaturedSearchProvider(client_.get(), /*show_iph_matches=*/true);
  {
    SCOPED_TRACE("");
    test(input, {IphType::kHistoryScopePromo});
  }
  {
    SCOPED_TRACE("");
    test(input, {IphType::kHistoryScopePromo});
  }
  {
    SCOPED_TRACE("");
    test(input, {IphType::kHistoryScopePromo});
  }
  {
    SCOPED_TRACE("");
    test(input, {});
  }
}

TEST_F(FeaturedSearchProviderTest, OffTheRecord_HistoryScopePromo) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({}, {omnibox::kStarterPackIPH});
  AddStarterPackEntriesToTemplateUrlService();
  AutocompleteInput input;
  input.set_focus_type(metrics::INTERACTION_FOCUS);

  // By default, the @history promo should be shown.
  RunAndVerifyIphTypes(input, {IphType::kHistoryScopePromo});

  // The @history scope doesn't work in Incognito or guest mode, though, so it
  // doesn't make sense to promote it in these windows.
  EXPECT_CALL(*client_, IsOffTheRecord()).WillRepeatedly(testing::Return(true));
  RunAndVerifyIphTypes(input, {});
}

TEST_F(FeaturedSearchProviderTest, OffTheRecord_FeaturedEnterpriseSearch) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack},
      {omnibox::kStarterPackIPH});
  AddStarterPackEntriesToTemplateUrlService();
  AddFeaturedEnterpriseSearchEngine(FeaturedKeywordN(1), FeaturedUrlN(1),
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  AddFeaturedEnterpriseSearchEngine(
      FeaturedKeywordN(2), FeaturedUrlN(2),
      TemplateURLData::PolicyOrigin::kSearchAggregator);
  AutocompleteInput input;
  input.set_focus_type(metrics::INTERACTION_FOCUS);

  // The enterprise search aggregator scope doesn't work in Incognito or guest
  // mode. However, the match and IPH for enterprise site search engine should
  // still show.
  EXPECT_CALL(*client_, IsOffTheRecord()).WillRepeatedly(testing::Return(true));
  RunAndVerifyIph(input, {{IphType::kFeaturedEnterpriseSiteSearch,
                           u"Type @ to search across featured1.com"}});

  // "@" state.
  std::vector<TestData> typing_scheme_cases = {
      // Typing '@' should give all the starter pack suggestions (excluding
      // history), featured site search engine, and no IPH.
      {u"@",
       {kAiModeUrl, kBookmarksUrl, FeaturedUrlN(1), kGeminiUrl, kTabsUrl}}};
  RunTest(typing_scheme_cases);
}

TEST_F(FeaturedSearchProviderTest, FeaturedAgentExtensionSearch) {
  auto* fake_client =
      static_cast<FakeAutocompleteProviderClient*>(client_.get());
  fake_client->set_enabled_agent_extensions({"ext_disabled_check",
                                             "ext_id_1",
                                             "ext_id_2",
                                             "ext_unmarked_at",
                                             "ext_bare_marked",
                                             "ext_whitespace",
                                             "ext_bare_at",
                                             "ext_double_at",
                                             "ext_zwsp",
                                             "ext_bidi",
                                             "ext_default_ignorable",
                                             "ext_width_variant",
                                             "ext_prefix_1",
                                             "ext_prefix_2",
                                             "ext_prefix_3",
                                             "ext_prefix_4",
                                             "ext_prefix_5",
                                             "ext_prefix_6",
                                             "ext_exact",
                                             "ext_bookmarks"});
  TemplateURLService* turl_service = client_->GetTemplateURLService();
  turl_service->Load();

  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(omnibox::kFeaturedAgentExtensionSearch);
    RegisterAgentTURL(turl_service, "ext_disabled_check", "Disabled Check",
                      "disabledagent");
    provider_->Start(MakeTypedInput(u"@dis"), false);
    EXPECT_TRUE(provider_->matches().empty());
  }

  base::test::ScopedFeatureList features(
      omnibox::kFeaturedAgentExtensionSearch);
  RegisterAgentTURL(turl_service, "ext_id_1", "My Agent", "myagent");
  RegisterAgentTURL(turl_service, "ext_id_2", "At Agent", "@atagent");
  // A valid '@'-prefixed non-agent TemplateURL is skipped even when its
  // extension ID is an enabled agent extension.
  RegisterExtensionTURL(turl_service, "ext_unmarked_at", "Unmarked At",
                        "@unmarked");
  const TemplateURL* unmarked_turl =
      turl_service->GetTemplateURLForKeyword(u"@unmarked");
  ASSERT_TRUE(unmarked_turl);
  EXPECT_TRUE(client_->IsEnabledAgentExtension(unmarked_turl));
  EXPECT_FALSE(unmarked_turl->is_agent_extension());
  // Whitespace-only, bare '@', '@@...', control/format, default-ignorable, and
  // width-variant keywords must be skipped.
  RegisterAgentTURL(turl_service, "ext_whitespace", "Blank", "   ");
  RegisterAgentTURL(turl_service, "ext_bare_at", "Bare At", "@");
  RegisterAgentTURL(turl_service, "ext_double_at", "Double At", "@@double");
  RegisterAgentTURL(turl_service, "ext_zwsp", "Spoof ZWSP",
                    "gemini\xE2\x80\x8B");
  RegisterAgentTURL(turl_service, "ext_bidi", "Spoof BiDi",
                    "agent\xE2\x80\xAE");
  RegisterAgentTURL(turl_service, "ext_default_ignorable", "Spoof CGJ",
                    "agent\u034f");
  RegisterAgentTURL(turl_service, "ext_width_variant", "Spoof Fullwidth",
                    "\uff20agent");

  // Prefix matching for both plain and '@'-prefixed extension keywords.
  provider_->Start(MakeTypedInput(u"@"), false);
  std::vector<std::u16string> fill_into_edits;
  for (const auto& match : provider_->matches()) {
    fill_into_edits.push_back(match.fill_into_edit);
  }
  EXPECT_THAT(fill_into_edits,
              testing::UnorderedElementsAre(u"@atagent", u"@disabledagent",
                                            u"@myagent"));

  // Case-insensitive prefix match, space-delimited query suppression, and
  // in-keyword-mode suppression.
  provider_->Start(MakeTypedInput(u"@MY"), false);
  ASSERT_EQ(provider_->matches().size(), 1u);
  EXPECT_EQ(provider_->matches()[0].type,
            omnibox::AutocompleteMatchType::kFeaturedAgentExtensionSearch);
  EXPECT_EQ(provider_->matches()[0].keyword, u"@myagent");
  EXPECT_EQ(provider_->matches()[0].fill_into_edit, u"@myagent");
  EXPECT_EQ(provider_->matches()[0].inline_autocompletion, u"agent");

  // GetFeaturedAgentExtensionTemplateURL() requires both an '@'-prefixed
  // keyword and is_agent_extension() == true.
  const TemplateURL* scoped_myagent =
      turl_service->GetTemplateURLForKeyword(u"@myagent");
  ASSERT_TRUE(scoped_myagent);
  AutocompleteMatch candidate = provider_->matches()[0];
  EXPECT_EQ(FeaturedSearchProvider::GetFeaturedAgentExtensionTemplateURL(
                candidate, turl_service, client_.get()),
            scoped_myagent);
  candidate.keyword = u"myagent";
  EXPECT_EQ(FeaturedSearchProvider::GetFeaturedAgentExtensionTemplateURL(
                candidate, turl_service, client_.get()),
            nullptr);
  TemplateURLData bare_marked_data;
  bare_marked_data.SetShortName(u"Bare Marked");
  bare_marked_data.SetKeyword(u"baremarked");
  bare_marked_data.SetURL(
      "chrome-extension://ext_bare_marked/?q={searchTerms}");
  const TemplateURL* bare_marked_turl =
      turl_service->Add(std::make_unique<TemplateURL>(
          bare_marked_data, TemplateURL::OMNIBOX_API_EXTENSION,
          "ext_bare_marked", base::Time(),
          /*wants_to_be_default_engine=*/false, /*is_agent_extension=*/true));
  ASSERT_TRUE(bare_marked_turl);
  candidate.keyword = u"baremarked";
  candidate.destination_url = GURL(bare_marked_turl->url());
  EXPECT_TRUE(candidate.destination_url.is_valid());
  EXPECT_EQ(FeaturedSearchProvider::GetFeaturedAgentExtensionTemplateURL(
                candidate, turl_service, client_.get()),
            nullptr);
  candidate.keyword = u"@unmarked";
  candidate.destination_url = GURL(unmarked_turl->url());
  EXPECT_TRUE(candidate.destination_url.is_valid());
  EXPECT_EQ(FeaturedSearchProvider::GetFeaturedAgentExtensionTemplateURL(
                candidate, turl_service, client_.get()),
            nullptr);

  provider_->Start(MakeTypedInput(u"@unmarked"), false);
  EXPECT_TRUE(provider_->matches().empty());

  provider_->Start(MakeTypedInput(u"@myagent query"), false);
  EXPECT_TRUE(provider_->matches().empty());

  AutocompleteInput in_keyword_input = MakeTypedInput(u"@my");
  in_keyword_input.set_in_keyword_mode(true);
  provider_->Start(in_keyword_input, false);
  EXPECT_TRUE(provider_->matches().empty());

  // Cap at kMaxAgentSuggestions (6) and prioritize exact matches over
  // longer prefix-sharing extensions registered earlier.
  for (int i = 1; i <= 6; ++i) {
    RegisterAgentTURL(turl_service, "ext_prefix_" + base::NumberToString(i),
                      "Prefix " + base::NumberToString(i),
                      "exact" + base::NumberToString(i));
  }
  RegisterAgentTURL(turl_service, "ext_exact", "Exact Agent", "exact");
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(provider_->matches().size(), 6u);

  provider_->Start(MakeTypedInput(u"@exact"), false);
  ASSERT_EQ(provider_->matches().size(), 6u);
  EXPECT_EQ(provider_->matches()[0].fill_into_edit, u"@exact");
  EXPECT_GT(provider_->matches()[0].relevance,
            provider_->matches()[1].relevance);

  // Yield to active starter packs that already own "@keyword".
  AddStarterPackEntriesToTemplateUrlService();
  RegisterAgentTURL(turl_service, "ext_bookmarks", "Bookmarks Agent",
                    "bookmarks");
  provider_->Start(MakeTypedInput(u"@bookmarks"), false);
  ASSERT_EQ(provider_->matches().size(), 1u);
  EXPECT_EQ(provider_->matches()[0].destination_url, GURL(kBookmarksUrl));

  // Disabled or non-agent extension should not surface.
  fake_client->set_enabled_agent_extensions({});
  provider_->Start(MakeTypedInput(u"@my"), false);
  EXPECT_TRUE(provider_->matches().empty());
}

TEST_F(FeaturedSearchProviderTest,
       FeaturedAgentExtensionSearch_ControllerChipAndStaleMatch) {
  base::test::ScopedFeatureList features(
      omnibox::kFeaturedAgentExtensionSearch);
  auto controller_client = std::make_unique<FakeAutocompleteProviderClient>();
  omnibox::RegisterProfilePrefs(
      static_cast<sync_preferences::TestingPrefServiceSyncable*>(
          controller_client->GetPrefs())
          ->registry());
  controller_client->set_enabled_agent_extensions(
      {"ext_agent", "ext_dup", "ext_at", "ext_bookmarks_slash"});
  TemplateURLService* turl_service = controller_client->GetTemplateURLService();
  turl_service->Load();

  // Populate starter pack and policy-featured engines to verify
  // UpdateAssociatedKeywords() preserves them when the feature is enabled.
  for (auto& starter_turl :
       template_url_starter_pack_data::GetStarterPackEngines()) {
    turl_service->Add(std::make_unique<TemplateURL>(std::move(*starter_turl)));
  }
  {
    TemplateURLData corp_data;
    corp_data.SetShortName(u"Corp Search");
    corp_data.SetKeyword(u"@corp");
    corp_data.SetURL("https://corp.example.com/?q={searchTerms}");
    corp_data.featured_by_policy = true;
    corp_data.policy_origin = TemplateURLData::PolicyOrigin::kSiteSearch;
    corp_data.is_active = TemplateURLData::ActiveStatus::kTrue;
    turl_service->Add(std::make_unique<TemplateURL>(corp_data));
  }

  RegisterAgentTURL(turl_service, "ext_agent", "My Agent", "myagent",
                    base::Time::FromSecondsSinceUnixEpoch(100));
  RegisterAgentTURL(turl_service, "ext_dup", "Dup Agent", "myagent",
                    base::Time::FromSecondsSinceUnixEpoch(200));
  RegisterExtensionTURL(turl_service, "ext_other", "Other", "@other");
  RegisterAgentTURL(turl_service, "ext_at", "At Agent", "@atagent");
  RegisterAgentTURL(turl_service, "ext_bookmarks_slash", "Bookmarks Slash",
                    "bookmarks/");

  AutocompleteController controller(
      std::move(controller_client),
      AutocompleteControllerConfig{
          .provider_types =
              static_cast<int>(AutocompleteProvider::Type::kSearch |
                               AutocompleteProvider::Type::kKeyword |
                               AutocompleteProvider::Type::kFeaturedSearch)});

  // Prefix "@my" and exact "@myagent": agent owns the instant keyword chip,
  // even when a custom non-featured engine owns "@my".
  {
    TemplateURLData custom_prefix_data;
    custom_prefix_data.SetShortName(u"Custom Prefix");
    custom_prefix_data.SetKeyword(u"@my");
    custom_prefix_data.SetURL("https://my.example.com/?q={searchTerms}");
    custom_prefix_data.is_active = TemplateURLData::ActiveStatus::kTrue;
    turl_service->Add(std::make_unique<TemplateURL>(custom_prefix_data));
  }
  controller.Start(MakeTypedInput(u"@my"));
  const AutocompleteMatch* prefix_match =
      FindFeaturedMatch(controller.result(), u"@myagent");
  ASSERT_TRUE(prefix_match);
  EXPECT_EQ(prefix_match->associated_keyword, u"@myagent");
  EXPECT_TRUE(prefix_match->HasInstantKeyword(turl_service));

  controller.Start(MakeTypedInput(u"@myagent"));
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_EQ(controller.result().default_match()->type,
            omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  EXPECT_TRUE(controller.result().default_match()->associated_keyword.empty());
  const AutocompleteMatch* agent_match =
      FindFeaturedMatch(controller.result(), u"@myagent");
  ASSERT_TRUE(agent_match);
  EXPECT_EQ(agent_match->associated_keyword, u"@myagent");
  EXPECT_TRUE(agent_match->HasInstantKeyword(turl_service));

  // Built-in starter packs and policy-featured engines remain preserved and
  // receive instant keywords when kFeaturedAgentExtensionSearch is enabled.
  controller.Start(MakeTypedInput(u"@bookmarks"));
  const AutocompleteMatch* bookmarks_match =
      FindFeaturedMatch(controller.result(), u"@bookmarks");
  ASSERT_TRUE(bookmarks_match);
  EXPECT_EQ(bookmarks_match->associated_keyword, u"@bookmarks");

  controller.Start(MakeTypedInput(u"@corp"));
  const AutocompleteMatch* corp_match =
      FindFeaturedMatch(controller.result(), u"@corp");
  ASSERT_TRUE(corp_match);
  EXPECT_EQ(corp_match->associated_keyword, u"@corp");

  // Exact "@atagent" with SearchProvider active must not crash
  // UpdateAssociatedKeywords() on duplicate keyword attachment, both for
  // normal typing and Classify-style allow_exact_keyword_match=true.
  controller.Start(MakeTypedInput(u"@atagent"));
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_TRUE(controller.result().default_match()->associated_keyword.empty());
  const AutocompleteMatch* at_match =
      FindFeaturedMatch(controller.result(), u"@atagent");
  ASSERT_TRUE(at_match);
  EXPECT_EQ(at_match->associated_keyword, u"@atagent");
  EXPECT_TRUE(at_match->HasInstantKeyword(turl_service));

  AutocompleteInput classify_at_input(
      u"@atagent", metrics::OmniboxEventProto::OTHER, TestSchemeClassifier());
  classify_at_input.set_allow_exact_keyword_match(true);
  controller.Start(classify_at_input);
  EXPECT_FALSE(FindFeaturedMatch(controller.result(), u"@atagent"));

  // Non-agent "@other" and plain "myagent" still attach normally as non-instant
  // keyword chips.
  controller.Start(MakeTypedInput(u"@other"));
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_EQ(controller.result().default_match()->associated_keyword, u"@other");
  EXPECT_FALSE(
      controller.result().default_match()->HasInstantKeyword(turl_service));

  controller.Start(MakeTypedInput(u"myagent"));
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_EQ(controller.result().default_match()->associated_keyword,
            u"myagent");
  EXPECT_FALSE(
      controller.result().default_match()->HasInstantKeyword(turl_service));

  // Unloading an agent extension before an async pass must prune its stale
  // featured match cleanly without CHECK-failing or hijacking onto a competing
  // custom "@atagent" engine.
  TemplateURLData competing_at_data;
  competing_at_data.SetShortName(u"Competing At");
  competing_at_data.SetKeyword(u"@atagent");
  competing_at_data.SetURL("https://competingat.example.com/?q={searchTerms}");
  competing_at_data.is_active = TemplateURLData::ActiveStatus::kTrue;
  turl_service->Add(std::make_unique<TemplateURL>(competing_at_data));

  auto async_provider = base::MakeRefCounted<FakeAutocompleteProvider>(
      AutocompleteProvider::Type::kUnscopedExtension);

  controller.Start(MakeTypedInput(u"@atagent"));
  ASSERT_TRUE(FindFeaturedMatch(controller.result(), u"@atagent"));
  controller.Stop(AutocompleteStopReason::kInactivity);
  turl_service->RemoveExtensionControlledTURL(
      "ext_at", TemplateURL::OMNIBOX_API_EXTENSION);
  controller.OnProviderUpdate(/*updated_matches=*/true, async_provider.get());
  EXPECT_FALSE(FindFeaturedMatch(controller.result(), u"@atagent"));

  // Unloading the newer same-keyword agent extension (`ext_dup`) while another
  // agent (`ext_agent`) still owns "myagent" must prune `ext_dup`'s stale
  // match rather than silently binding it to `ext_agent`.
  controller.Start(MakeTypedInput(u"@myagent"));
  const AutocompleteMatch* dup_match =
      FindFeaturedMatch(controller.result(), u"@myagent");
  ASSERT_TRUE(dup_match);
  ASSERT_EQ(dup_match->destination_url,
            GURL("chrome-extension://ext_dup/?q={searchTerms}"));
  controller.Stop(AutocompleteStopReason::kInactivity);
  turl_service->RemoveExtensionControlledTURL(
      "ext_dup", TemplateURL::OMNIBOX_API_EXTENSION);
  controller.OnProviderUpdate(/*updated_matches=*/true, async_provider.get());
  EXPECT_FALSE(FindFeaturedMatch(controller.result(), u"@myagent"));
  // `ext_agent` still owns "@myagent", yet no Tab-to-Search chip is attached.
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_TRUE(controller.result().default_match()->associated_keyword.empty());

  // Unloading an agent extension with a trailing '/' keyword ("bookmarks/")
  // alongside the "@bookmarks" starter pack must prune the stale match instead
  // of resolving to "@bookmarks" and hitting duplicate-keyword CHECK.
  controller.Start(MakeTypedInput(u"@book"));
  ASSERT_TRUE(FindFeaturedMatch(controller.result(), u"@bookmarks"));
  ASSERT_TRUE(FindFeaturedMatch(controller.result(), u"@bookmarks/"));
  controller.Stop(AutocompleteStopReason::kInactivity);
  turl_service->RemoveExtensionControlledTURL(
      "ext_bookmarks_slash", TemplateURL::OMNIBOX_API_EXTENSION);
  controller.OnProviderUpdate(/*updated_matches=*/true, async_provider.get());
  EXPECT_TRUE(FindFeaturedMatch(controller.result(), u"@bookmarks"));
  EXPECT_FALSE(FindFeaturedMatch(controller.result(), u"@bookmarks/"));
}

TEST_F(FeaturedSearchProviderTest,
       FeaturedAgentExtensionSearch_ScopedKeywordPrecedence) {
  base::test::ScopedFeatureList features(
      omnibox::kFeaturedAgentExtensionSearch);
  auto* fake_client =
      static_cast<FakeAutocompleteProviderClient*>(client_.get());
  fake_client->set_enabled_agent_extensions(
      {"ext_agent", "ext_custom_agent", "ext_bookmarks", "ext_tabs", "ext_corp",
       "ext_inactive_corp", "ext_explicit_at", "ext_explicit_plain"});

  AddStarterPackEntriesToTemplateUrlService();
  TemplateURLService* turl_service = client_->GetTemplateURLService();
  turl_service->Load();
  TemplateURL* tabs_turl = turl_service->FindStarterPackTemplateURL(
      template_url_starter_pack_data::StarterPackId::kTabs);
  ASSERT_TRUE(tabs_turl);
  turl_service->SetIsActiveTemplateURL(tabs_turl, false);
  AddFeaturedEnterpriseSearchEngine(u"@corp",
                                    "https://corp.example.com/?q={searchTerms}",
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  AddFeaturedEnterpriseSearchEngine(
      u"@inactivecorp", "https://inactivecorp.example.com/?q={searchTerms}",
      TemplateURLData::PolicyOrigin::kSiteSearch,
      TemplateURLData::ActiveStatus::kFalse);

  RegisterAgentTURL(turl_service, "ext_agent", "My Agent", "myagent",
                    base::Time::FromSecondsSinceUnixEpoch(100));
  RegisterExtensionTURL(turl_service, "ext_hijacker", "Hijacker", "@myagent",
                        base::Time::FromSecondsSinceUnixEpoch(200));
  RegisterExtensionTURL(turl_service, "ext_bare_winner", "Bare Winner",
                        "myagent", base::Time::FromSecondsSinceUnixEpoch(300));
  RegisterAgentTURL(turl_service, "ext_custom_agent", "Custom Agent",
                    "customagent");
  AddCustomTURL(turl_service, u"Custom Engine", u"@customagent",
                "https://custom.example.com/?q={searchTerms}");
  RegisterAgentTURL(turl_service, "ext_bookmarks", "Bookmarks Agent",
                    "bookmarks");
  RegisterAgentTURL(turl_service, "ext_tabs", "Tabs Agent", "tabs");
  RegisterAgentTURL(turl_service, "ext_corp", "Corp Agent", "corp");
  RegisterAgentTURL(turl_service, "ext_inactive_corp", "Inactive Corp",
                    "inactivecorp");
  RegisterAgentTURL(turl_service, "ext_explicit_plain", "Plain Explicit",
                    "explicit", base::Time::FromSecondsSinceUnixEpoch(100));
  RegisterAgentTURL(turl_service, "ext_explicit_at", "Explicit At Agent",
                    "@explicit", base::Time::FromSecondsSinceUnixEpoch(200));

  // A newer non-agent wins bare "myagent" without hiding "@myagent", while the
  // agent companion outranks a newer non-agent "@myagent".
  EXPECT_EQ(
      turl_service->GetTemplateURLForKeyword(u"myagent")->GetExtensionId(),
      "ext_bare_winner");
  provider_->Start(MakeTypedInput(u"@my"), false);
  ASSERT_EQ(provider_->matches().size(), 1u);
  EXPECT_EQ(provider_->matches()[0].fill_into_edit, u"@myagent");
  EXPECT_EQ(provider_->matches()[0].keyword, u"@myagent");
  EXPECT_EQ(provider_->matches()[0].destination_url,
            GURL("chrome-extension://ext_agent/?q={searchTerms}"));

  // Agent extension takes precedence over custom TemplateURL "@customagent".
  provider_->Start(MakeTypedInput(u"@custom"), false);
  ASSERT_EQ(provider_->matches().size(), 1u);
  EXPECT_EQ(provider_->matches()[0].fill_into_edit, u"@customagent");
  EXPECT_EQ(provider_->matches()[0].keyword, u"@customagent");
  EXPECT_EQ(provider_->matches()[0].destination_url,
            GURL("chrome-extension://ext_custom_agent/?q={searchTerms}"));

  // Agent extension yields to active starter pack "@bookmarks", active policy
  // enterprise engine "@corp", and a newer enabled agent owning "@explicit".
  provider_->Start(MakeTypedInput(u"@book"), false);
  ASSERT_EQ(provider_->matches().size(), 1u);
  EXPECT_EQ(provider_->matches()[0].destination_url, GURL(kBookmarksUrl));

  provider_->Start(MakeTypedInput(u"@corp"), false);
  ASSERT_EQ(provider_->matches().size(), 1u);
  EXPECT_EQ(provider_->matches()[0].destination_url,
            GURL("https://corp.example.com/?q={searchTerms}"));

  provider_->Start(MakeTypedInput(u"@explicit"), false);
  ASSERT_EQ(provider_->matches().size(), 1u);
  EXPECT_EQ(provider_->matches()[0].destination_url,
            GURL("chrome-extension://ext_explicit_at/?q={searchTerms}"));

  // Deactivated starter packs and deactivated '@'-prefixed policy engines still
  // outrank extensions in TemplateURL conflict resolution, so neither surfaces.
  provider_->Start(MakeTypedInput(u"@tabs"), false);
  EXPECT_TRUE(provider_->matches().empty());

  provider_->Start(MakeTypedInput(u"@inactivecorp"), false);
  EXPECT_TRUE(provider_->matches().empty());
}

TEST_F(FeaturedSearchProviderTest,
       FeaturedAgentExtensionSearch_HijackPrevention) {
  base::test::ScopedFeatureList features(
      omnibox::kFeaturedAgentExtensionSearch);
  auto controller_client = std::make_unique<FakeAutocompleteProviderClient>();
  omnibox::RegisterProfilePrefs(
      static_cast<sync_preferences::TestingPrefServiceSyncable*>(
          controller_client->GetPrefs())
          ->registry());
  controller_client->set_enabled_agent_extensions(
      {"ext_agent", "ext_custom_agent", "ext_at", "ext_bookmarks", "ext_corp"});
  TemplateURLService* turl_service = controller_client->GetTemplateURLService();
  turl_service->Load();

  for (auto& starter_turl :
       template_url_starter_pack_data::GetStarterPackEngines()) {
    turl_service->Add(std::make_unique<TemplateURL>(std::move(*starter_turl)));
  }
  {
    TemplateURLData corp_data;
    corp_data.SetShortName(u"Corp Search");
    corp_data.SetKeyword(u"@corp");
    corp_data.SetURL("https://corp.example.com/?q={searchTerms}");
    corp_data.featured_by_policy = true;
    corp_data.policy_origin = TemplateURLData::PolicyOrigin::kSiteSearch;
    corp_data.is_active = TemplateURLData::ActiveStatus::kTrue;
    turl_service->Add(std::make_unique<TemplateURL>(corp_data));
  }

  RegisterAgentTURL(turl_service, "ext_agent", "My Agent", "myagent",
                    base::Time::FromSecondsSinceUnixEpoch(100));
  RegisterExtensionTURL(turl_service, "ext_hijacker", "Hijacker", "@myagent",
                        base::Time::FromSecondsSinceUnixEpoch(200));
  RegisterAgentTURL(turl_service, "ext_custom_agent", "Custom Agent",
                    "customagent");
  AddCustomTURL(turl_service, u"Custom Engine", u"@customagent",
                "https://custom.example.com/?q={searchTerms}");
  RegisterAgentTURL(turl_service, "ext_at", "At Agent", "@atagent");
  RegisterAgentTURL(turl_service, "ext_bookmarks", "Bookmarks Agent",
                    "bookmarks");
  RegisterAgentTURL(turl_service, "ext_corp", "Corp Agent", "corp");

  AutocompleteController controller(
      std::move(controller_client),
      AutocompleteControllerConfig{
          .provider_types =
              static_cast<int>(AutocompleteProvider::Type::kSearch |
                               AutocompleteProvider::Type::kKeyword |
                               AutocompleteProvider::Type::kFeaturedSearch)});

  // Exact "@myagent" and "@customagent": agent owns the instant keyword chip;
  // conflicting non-agent/custom "@keyword" engines never attach.
  controller.Start(MakeTypedInput(u"@myagent"));
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_EQ(controller.result().default_match()->type,
            omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  EXPECT_TRUE(controller.result().default_match()->associated_keyword.empty());
  for (const AutocompleteMatch& m : controller.result()) {
    EXPECT_THAT(m.destination_url.spec(),
                testing::Not(testing::HasSubstr("ext_hijacker")));
  }
  const AutocompleteMatch* agent_match =
      FindFeaturedMatch(controller.result(), u"@myagent");
  ASSERT_TRUE(agent_match);
  EXPECT_EQ(agent_match->associated_keyword, u"@myagent");
  EXPECT_TRUE(agent_match->HasInstantKeyword(turl_service));

  controller.Start(MakeTypedInput(u"@customagent"));
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_EQ(controller.result().default_match()->type,
            omnibox::AutocompleteMatchType::kSearchWhatYouTyped);
  EXPECT_TRUE(controller.result().default_match()->associated_keyword.empty());
  for (const AutocompleteMatch& m : controller.result()) {
    EXPECT_THAT(m.destination_url.spec(),
                testing::Not(testing::HasSubstr("custom.example.com")));
  }
  const AutocompleteMatch* custom_match =
      FindFeaturedMatch(controller.result(), u"@customagent");
  ASSERT_TRUE(custom_match);
  EXPECT_EQ(custom_match->associated_keyword, u"@customagent");
  EXPECT_TRUE(custom_match->HasInstantKeyword(turl_service));

  // With space-separated input and allow_exact_keyword_match=true (e.g.,
  // space-in-middle or Classify), KeywordProvider directly matches the winning
  // agent companion rather than the shadowed hijacker or custom engine.
  AutocompleteInput exact_space_input(u"@myagent query",
                                      metrics::OmniboxEventProto::OTHER,
                                      TestSchemeClassifier());
  exact_space_input.set_allow_exact_keyword_match(true);
  controller.Start(exact_space_input);
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_EQ(controller.result().default_match()->type,
            omnibox::AutocompleteMatchType::kSearchOtherEngine);
  EXPECT_EQ(controller.result().default_match()->destination_url,
            GURL("chrome-extension://ext_agent/?q=query"));

  AutocompleteInput exact_custom_space_input(u"@customagent query",
                                             metrics::OmniboxEventProto::OTHER,
                                             TestSchemeClassifier());
  exact_custom_space_input.set_allow_exact_keyword_match(true);
  controller.Start(exact_custom_space_input);
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_EQ(controller.result().default_match()->type,
            omnibox::AutocompleteMatchType::kSearchOtherEngine);
  EXPECT_EQ(controller.result().default_match()->destination_url,
            GURL("chrome-extension://ext_custom_agent/?q=query"));

  // Active starter packs and policy-featured engines still work end-to-end
  // even when conflicting enabled agent extensions exist.
  controller.Start(MakeTypedInput(u"@bookmarks"));
  const AutocompleteMatch* bookmarks_match =
      FindFeaturedMatch(controller.result(), u"@bookmarks");
  ASSERT_TRUE(bookmarks_match);
  EXPECT_EQ(bookmarks_match->associated_keyword, u"@bookmarks");

  AutocompleteInput corp_space_input(u"@corp query",
                                     metrics::OmniboxEventProto::OTHER,
                                     TestSchemeClassifier());
  corp_space_input.set_allow_exact_keyword_match(true);
  controller.Start(corp_space_input);
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_EQ(controller.result().default_match()->type,
            omnibox::AutocompleteMatchType::kSearchOtherEngine);
  EXPECT_EQ(controller.result().default_match()->keyword, u"@corp");

  // Once the agent extensions are unloaded, the conflicting "@myagent" and
  // "@customagent" engines resume winning and matching normally.
  turl_service->RemoveExtensionControlledTURL(
      "ext_agent", TemplateURL::OMNIBOX_API_EXTENSION);
  turl_service->RemoveExtensionControlledTURL(
      "ext_custom_agent", TemplateURL::OMNIBOX_API_EXTENSION);

  controller.Start(exact_space_input);
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_EQ(controller.result().default_match()->type,
            omnibox::AutocompleteMatchType::kSearchOtherEngine);
  EXPECT_EQ(controller.result().default_match()->destination_url,
            GURL("chrome-extension://ext_hijacker/?q=query"));

  controller.Start(exact_custom_space_input);
  ASSERT_TRUE(controller.result().default_match());
  EXPECT_EQ(controller.result().default_match()->type,
            omnibox::AutocompleteMatchType::kSearchOtherEngine);
  EXPECT_EQ(controller.result().default_match()->destination_url,
            GURL("https://custom.example.com/?q=query"));
}

TEST_F(FeaturedSearchProviderTest, FeaturedAgentSearch_PoolsGemini) {
  using testing::ElementsAre;
  using testing::Pair;
  constexpr char kCorpUrl[] = "https://corp.example.com/?q={searchTerms}";
  auto* fake_client =
      static_cast<FakeAutocompleteProviderClient*>(client_.get());
  AddStarterPackEntriesToTemplateUrlService();
  TemplateURLService* turl_service = client_->GetTemplateURLService();
  turl_service->Load();
  AddFeaturedEnterpriseSearchEngine(u"@corp", kCorpUrl,
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  for (const char* kw : {"alpha", "beta", "charlie", "delta", "echo", "foxtrot",
                         "gemini", "gemini2", "zeta"}) {
    RegisterAgentTURL(turl_service, std::string("ext_") + kw, kw, kw);
  }
  RegisterAgentTURL(turl_service, "ext_at_gemini", "@gemini", "@gemini");
  fake_client->set_enabled_agent_extensions({"ext_alpha"});

  const std::vector<RankedMatch> legacy = {
      {u"@corp", 1470},    {u"@aimode", 1460},    {u"@gemini", 1459},
      {u"@history", 1458}, {u"@bookmarks", 1457}, {u"@tabs", 1455}};

  // Omnibox flag off keeps legacy starter pack relevance and hides extensions.
  {
    base::test::ScopedFeatureList disabled;
    disabled.InitWithFeatures(
        {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack},
        {omnibox::kFeaturedAgentExtensionSearch});
    provider_->Start(MakeTypedInput(u"@"), false);
    EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()), legacy);
  }

  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack,
       omnibox::kFeaturedAgentExtensionSearch},
      {});

  // Client gate off (e.g., kAgents disabled) also keeps legacy ranking.
  fake_client->set_featured_agent_search_allowed(false);
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()), legacy);
  fake_client->set_featured_agent_search_allowed(true);

  // With 0 matching extensions, @gemini still pools at 1466 as kStarterPack and
  // preserves `matches_` vector order; @aimode stays at 1460.
  fake_client->set_enabled_agent_extensions({});
  RunTest({{u"@",
            {kAiModeUrl, kBookmarksUrl, kCorpUrl, kGeminiUrl, kHistoryUrl,
             kTabsUrl}}});
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
            ExpectedAtMatches({u"@gemini"}));
  const AutocompleteMatch* gemini =
      FindMatchByFill(provider_->matches(), u"@gemini");
  ASSERT_TRUE(gemini);
  EXPECT_EQ(gemini->type, omnibox::AutocompleteMatchType::kStarterPack);

  // Alphabetical interleaving below enterprise (1470) and above @aimode (1460).
  fake_client->set_enabled_agent_extensions({"ext_alpha", "ext_zeta"});
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
            ExpectedAtMatches({u"@alpha", u"@gemini", u"@zeta"}));
  gemini = FindMatchByFill(provider_->matches(), u"@gemini");
  ASSERT_TRUE(gemini);
  EXPECT_EQ(gemini->type, omnibox::AutocompleteMatchType::kStarterPack);
  EXPECT_FALSE(FeaturedSearchProvider::GetFeaturedAgentExtensionTemplateURL(
      *gemini, turl_service, client_.get()));

  // Combined cap of 6 drops the trailing extension (@zeta).
  fake_client->set_enabled_agent_extensions({"ext_alpha", "ext_beta",
                                             "ext_charlie", "ext_delta",
                                             "ext_echo", "ext_zeta"});
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
            ExpectedAtMatches({u"@alpha", u"@beta", u"@charlie", u"@delta",
                               u"@echo", u"@gemini"}));

  // Colliding "gemini" and "@gemini" extensions are suppressed before the cap
  // of 6, so @zeta keeps the 6th slot.
  fake_client->set_enabled_agent_extensions(
      {"ext_alpha", "ext_beta", "ext_charlie", "ext_delta", "ext_gemini",
       "ext_at_gemini", "ext_zeta"});
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
            ExpectedAtMatches({u"@alpha", u"@beta", u"@charlie", u"@delta",
                               u"@gemini", u"@zeta"}));
  gemini = FindMatchByFill(provider_->matches(), u"@gemini");
  ASSERT_TRUE(gemini);
  EXPECT_EQ(gemini->destination_url, GURL(kGeminiUrl));

  // Combined cap of 6 drops @gemini on "@", while "@g" and "@gemini" still
  // surface @gemini ahead of @gemini2.
  fake_client->set_enabled_agent_extensions(
      {"ext_alpha", "ext_beta", "ext_charlie", "ext_delta", "ext_echo",
       "ext_foxtrot", "ext_gemini2"});
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
            ExpectedAtMatches({u"@alpha", u"@beta", u"@charlie", u"@delta",
                               u"@echo", u"@foxtrot"}));
  for (const char16_t* query : {u"@g", u"@gemini"}) {
    SCOPED_TRACE(base::UTF16ToUTF8(query));
    provider_->Start(MakeTypedInput(query), false);
    EXPECT_THAT(SortedFillsAndRelevances(provider_->matches()),
                ElementsAre(Pair(u"@gemini", 1466), Pair(u"@gemini2", 1465)));
  }

  // Keyword mode and exact-keyword inputs keep scoring @gemini without
  // extensions; space-containing inputs emit neither.
  AutocompleteInput in_keyword = MakeTypedInput(u"@g");
  in_keyword.set_in_keyword_mode(true);
  AutocompleteInput exact_keyword = MakeTypedInput(u"@g");
  exact_keyword.set_allow_exact_keyword_match(true);
  for (const AutocompleteInput& input : {in_keyword, exact_keyword}) {
    provider_->Start(input, false);
    EXPECT_THAT(SortedFillsAndRelevances(provider_->matches()),
                ElementsAre(Pair(u"@gemini", 1466)));
    ASSERT_EQ(provider_->matches().size(), 1u);
    EXPECT_EQ(provider_->matches()[0].type,
              omnibox::AutocompleteMatchType::kStarterPack);
  }
  provider_->Start(MakeTypedInput(u"@gemini query"), false);
  EXPECT_TRUE(provider_->matches().empty());

  // Disabled or inactive @gemini does not consume a slot in the 6-agent pool.
  fake_client->set_enabled_agent_extensions({"ext_alpha", "ext_beta",
                                             "ext_charlie", "ext_delta",
                                             "ext_echo", "ext_zeta"});
  const std::vector<RankedMatch> all_six = ExpectedAtMatches(
      {u"@alpha", u"@beta", u"@charlie", u"@delta", u"@echo", u"@zeta"});
  {
    base::test::ScopedFeatureList no_gemini;
    no_gemini.InitAndDisableFeature(omnibox::kStarterPackExpansion);
    provider_->Start(MakeTypedInput(u"@"), false);
    EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()), all_six);
  }
  TemplateURL* gemini_turl = turl_service->FindStarterPackTemplateURL(
      template_url_starter_pack_data::StarterPackId::kGemini);
  ASSERT_TRUE(gemini_turl);
  turl_service->SetIsActiveTemplateURL(gemini_turl, false);
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()), all_six);

  // Duplicate active @gemini entries (e.g., from Sync) take only one slot,
  // still suppress colliding extensions, and do not leak when capped out.
  turl_service->SetIsActiveTemplateURL(gemini_turl, true);
  TemplateURLData dup_gemini = gemini_turl->data();
  dup_gemini.id = kInvalidTemplateURLID;
  dup_gemini.SetKeyword(u"@gemdup");
  dup_gemini.sync_guid = "dup-gemini-guid";
  ASSERT_TRUE(turl_service->Add(std::make_unique<TemplateURL>(dup_gemini)));
  fake_client->set_enabled_agent_extensions({"ext_alpha", "ext_beta",
                                             "ext_charlie", "ext_delta",
                                             "ext_gemini", "ext_zeta"});
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
            ExpectedAtMatches({u"@alpha", u"@beta", u"@charlie", u"@delta",
                               u"@gemdup", u"@zeta"}));
  fake_client->set_enabled_agent_extensions({"ext_alpha", "ext_beta",
                                             "ext_charlie", "ext_delta",
                                             "ext_echo", "ext_foxtrot"});
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
            ExpectedAtMatches({u"@alpha", u"@beta", u"@charlie", u"@delta",
                               u"@echo", u"@foxtrot"}));
}

// Verifies frecency ranking, tie-breaking, 6-slot capping, and exact-match
// precedence for the pooled '@' agent list.
TEST_F(FeaturedSearchProviderTest, FeaturedAgentSearch_FrecencyRanking) {
  using testing::ElementsAre;
  using testing::Pair;

  auto* fake_client =
      static_cast<FakeAutocompleteProviderClient*>(client_.get());
  AddStarterPackEntriesToTemplateUrlService();
  TemplateURLService* turl_service = client_->GetTemplateURLService();
  turl_service->Load();
  AddFeaturedEnterpriseSearchEngine(u"@corp",
                                    "https://corp.example.com/?q={searchTerms}",
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  for (const char* kw : {"alpha", "beta", "charlie", "delta", "echo", "foxtrot",
                         "gemini2", "zeta"}) {
    RegisterAgentTURL(turl_service, std::string("ext_") + kw, kw, kw);
  }
  fake_client->set_enabled_agent_extensions(
      {"ext_alpha", "ext_beta", "ext_charlie", "ext_delta", "ext_echo",
       "ext_foxtrot", "ext_gemini2", "ext_zeta"});

  PrefService* prefs = client_->GetPrefs();
  // Scores at `now` (7-day half-life): @gemini2=3.0, @gemini=1.5,
  // @delta=@zeta=1.0 (non-zero tie), @foxtrot=0.5, others=0.0 (zero tie).
  const base::Time now = base::Time::Now();
  RecordAgentUsage(*prefs, turl_service, u"@gemini2", 3, now);
  RecordAgentUsage(*prefs, turl_service, u"@gemini", 3, now - base::Days(7));
  RecordAgentUsage(*prefs, turl_service, u"@delta", 1, now);
  RecordAgentUsage(*prefs, turl_service, u"@zeta", 1, now);
  RecordAgentUsage(*prefs, turl_service, u"@foxtrot", 2, now - base::Days(14));

  // Flag off ignores stored scores and keeps alphabetical ordering.
  {
    base::test::ScopedFeatureList disabled;
    disabled.InitWithFeatures(
        {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack,
         omnibox::kFeaturedAgentExtensionSearch},
        {omnibox::kFeaturedAgentFrecencyRanking});
    provider_->Start(MakeTypedInput(u"@"), false);
    EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
              ExpectedAtMatches({u"@alpha", u"@beta", u"@charlie", u"@delta",
                                 u"@echo", u"@foxtrot"}));
  }

  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack,
       omnibox::kFeaturedAgentExtensionSearch,
       omnibox::kFeaturedAgentFrecencyRanking},
      {});

  // Flag on interleaves @gemini and 3P agents by decayed score, breaks both
  // non-zero and zero ties alphabetically by '@' keyword, and keeps @corp
  // (1470) and @aimode (1460) fixed.
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
            ExpectedAtMatches({u"@gemini2", u"@gemini", u"@delta", u"@zeta",
                               u"@foxtrot", u"@alpha"}));

  // Typed prefix keeps frecency; exact match beats a higher-scored prefix.
  provider_->Start(MakeTypedInput(u"@g"), false);
  EXPECT_THAT(SortedFillsAndRelevances(provider_->matches()),
              ElementsAre(Pair(u"@gemini2", 1466), Pair(u"@gemini", 1465)));
  provider_->Start(MakeTypedInput(u"@gemini"), false);
  EXPECT_THAT(SortedFillsAndRelevances(provider_->matches()),
              ElementsAre(Pair(u"@gemini", 1466), Pair(u"@gemini2", 1465)));

  // A 6th scored agent (@echo=0.25) drops unused @alpha from the 6-slot cap.
  RecordAgentUsage(*prefs, turl_service, u"@echo", 1, now - base::Days(14));
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
            ExpectedAtMatches({u"@gemini2", u"@gemini", u"@delta", u"@zeta",
                               u"@foxtrot", u"@echo"}));

  // Six extensions outscoring @gemini (1.5) drop @gemini from the 6-slot pool.
  for (std::u16string_view kw :
       {u"@delta", u"@zeta", u"@foxtrot", u"@echo", u"@beta"}) {
    RecordAgentUsage(*prefs, turl_service, kw, 2, now);
  }
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
            ExpectedAtMatches({u"@delta", u"@gemini2", u"@zeta", u"@foxtrot",
                               u"@echo", u"@beta"}));

  // Case-insensitive exact extension match still beats a higher-scored prefix.
  // Split @zeta2's uses across separate days (48h apart for DST safety) so it
  // stays strictly above @zeta (3.0) under a per-day submit cap.
  RegisterAgentTURL(turl_service, "ext_zeta2", "zeta2", "zeta2");
  RecordAgentUsage(*prefs, turl_service, u"@zeta2", 2, now - base::Days(2));
  RecordAgentUsage(*prefs, turl_service, u"@zeta2", 3, now);
  const TemplateURL* zeta_turl =
      turl_service->GetTemplateURLForKeyword(u"@zeta");
  const TemplateURL* zeta2_turl =
      turl_service->GetTemplateURLForKeyword(u"@zeta2");
  ASSERT_TRUE(zeta_turl && zeta2_turl);
  EXPECT_GT(omnibox::GetFeaturedAgentFrecencyScore(*prefs, *zeta2_turl, now),
            omnibox::GetFeaturedAgentFrecencyScore(*prefs, *zeta_turl, now));
  fake_client->set_enabled_agent_extensions({"ext_zeta", "ext_zeta2"});
  provider_->Start(MakeTypedInput(u"@ZETA"), false);
  EXPECT_THAT(SortedFillsAndRelevances(provider_->matches()),
              ElementsAre(Pair(u"@zeta", 1466), Pair(u"@zeta2", 1465)));
}

// Verifies Sync-duplicated and policy-colliding @gemini entries preserve
// kGemini's frecency score and single-slot deduplication.
TEST_F(FeaturedSearchProviderTest,
       FeaturedAgentSearch_FrecencyDuplicateAndCollidingGemini) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack,
       omnibox::kFeaturedAgentExtensionSearch,
       omnibox::kFeaturedAgentFrecencyRanking},
      {});
  AddStarterPackEntriesToTemplateUrlService();
  TemplateURLService* turl_service = client_->GetTemplateURLService();
  turl_service->Load();
  AddFeaturedEnterpriseSearchEngine(u"@corp",
                                    "https://corp.example.com/?q={searchTerms}",
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  for (const char* kw : {"alpha", "beta", "charlie", "delta", "gemini2"}) {
    RegisterAgentTURL(turl_service, std::string("ext_") + kw, kw, kw);
  }
  static_cast<FakeAutocompleteProviderClient*>(client_.get())
      ->set_enabled_agent_extensions(
          {"ext_alpha", "ext_beta", "ext_charlie", "ext_delta", "ext_gemini2"});

  PrefService* prefs = client_->GetPrefs();
  const base::Time now = base::Time::Now();
  RecordAgentUsage(*prefs, turl_service, u"@gemini2", 3, now);
  RecordAgentUsage(*prefs, turl_service, u"@gemini", 3, now - base::Days(7));
  RecordAgentUsage(*prefs, turl_service, u"@alpha", 1, now);

  // A Sync-duplicated @gemini shares kGemini's score (1.5) and takes one slot.
  TemplateURL* gemini_turl = turl_service->FindStarterPackTemplateURL(
      template_url_starter_pack_data::StarterPackId::kGemini);
  ASSERT_TRUE(gemini_turl);
  TemplateURLData dup_gemini = gemini_turl->data();
  dup_gemini.id = kInvalidTemplateURLID;
  dup_gemini.SetKeyword(u"@gemdup");
  dup_gemini.sync_guid = "dup-gemini-guid";
  TemplateURL* dup_turl =
      turl_service->Add(std::make_unique<TemplateURL>(dup_gemini));
  ASSERT_TRUE(dup_turl);
  provider_->Start(MakeTypedInput(u"@"), false);
  EXPECT_EQ(SortedFillsAndRelevances(provider_->matches()),
            ExpectedAtMatches({u"@gemini2", u"@gemdup", u"@alpha", u"@beta",
                               u"@charlie", u"@delta"}));
  turl_service->Remove(dup_turl);

  // A colliding policy engine sharing @gemini does not hide kGemini's score.
  AddFeaturedEnterpriseSearchEngine(
      u"@gemini", "https://policy.example.com/?q={searchTerms}",
      TemplateURLData::PolicyOrigin::kSiteSearch);
  EXPECT_NE(turl_service->GetTemplateURLForKeyword(u"@gemini"), gemini_turl);
  provider_->Start(MakeTypedInput(u"@"), false);
  auto gemini_it = std::ranges::find_if(
      provider_->matches(), [](const AutocompleteMatch& m) {
        return m.type == omnibox::AutocompleteMatchType::kStarterPack &&
               m.fill_into_edit == u"@gemini";
      });
  ASSERT_NE(gemini_it, provider_->matches().end());
  EXPECT_EQ(gemini_it->relevance, 1465);
}

// Verifies a null PrefService falls back to alphabetical ordering.
TEST_F(FeaturedSearchProviderTest, FeaturedAgentSearch_FrecencyNullPrefs) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({omnibox::kFeaturedAgentExtensionSearch,
                             omnibox::kFeaturedAgentFrecencyRanking},
                            {});
  class NullPrefsClient : public FakeAutocompleteProviderClient {
   public:
    PrefService* GetPrefs() const override { return nullptr; }
  };
  NullPrefsClient null_prefs_client;
  TemplateURLService* null_turls = null_prefs_client.GetTemplateURLService();
  null_turls->Load();
  RegisterAgentTURL(null_turls, "ext_alpha", "Alpha", "alpha");
  RegisterAgentTURL(null_turls, "ext_zeta", "Zeta", "zeta");
  null_prefs_client.set_enabled_agent_extensions({"ext_alpha", "ext_zeta"});
  auto null_provider = base::MakeRefCounted<FeaturedSearchProvider>(
      &null_prefs_client, /*show_iph_matches=*/false);
  null_provider->Start(MakeTypedInput(u"@"), false);
  EXPECT_THAT(SortedFillsAndRelevances(null_provider->matches()),
              testing::ElementsAre(testing::Pair(u"@alpha", 1466),
                                   testing::Pair(u"@zeta", 1465)));
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST_F(FeaturedSearchProviderTest, FeaturedAgentSearch_ControllerOrdering) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack,
       omnibox::kFeaturedAgentExtensionSearch},
      {});
  TemplateURLService* turl_service = client_->GetTemplateURLService();
  turl_service->Load();
  AddStarterPackEntriesToTemplateUrlService();
  AddFeaturedEnterpriseSearchEngine(u"@corp",
                                    "https://corp.example.com/?q={searchTerms}",
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  static_cast<FakeAutocompleteProviderClient*>(client_.get())
      ->set_enabled_agent_extensions({"ext_alpha", "ext_zeta"});
  RegisterAgentTURL(turl_service, "ext_alpha", "Alpha", "alpha");
  RegisterAgentTURL(turl_service, "ext_zeta", "Zeta", "zeta");

  // Release `provider_` before transferring `client_` to `controller`.
  provider_ = nullptr;
  AutocompleteController controller(
      std::move(client_),
      AutocompleteControllerConfig{
          .provider_types =
              static_cast<int>(AutocompleteProvider::Type::kSearch |
                               AutocompleteProvider::Type::kKeyword |
                               AutocompleteProvider::Type::kFeaturedSearch)});
  for (bool toolbelt_enabled : {true, false}) {
    SCOPED_TRACE(toolbelt_enabled);
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::Toolbelt>
        toolbelt_config;
    toolbelt_config.Get().enabled = toolbelt_enabled;
    controller.Start(MakeTypedInput(u"@"));
    std::vector<std::u16string> fills;
    for (const auto& match : controller.result()) {
      fills.push_back(match.fill_into_edit);
    }
    EXPECT_THAT(fills, testing::ElementsAre(
                           u"@", u"@corp", u"@alpha", u"@gemini", u"@zeta",
                           u"@aimode", u"@history", u"@bookmarks", u"@tabs"));
  }
}

// Verifies AutocompleteController preserves frecency ordering across sorting
// and culling when `kFeaturedAgentFrecencyRanking` is enabled.
TEST_F(FeaturedSearchProviderTest,
       FeaturedAgentSearch_ControllerFrecencyOrdering) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kAiModeStartPack,
       omnibox::kFeaturedAgentExtensionSearch,
       omnibox::kFeaturedAgentFrecencyRanking},
      {});
  TemplateURLService* turl_service = client_->GetTemplateURLService();
  turl_service->Load();
  AddStarterPackEntriesToTemplateUrlService();
  AddFeaturedEnterpriseSearchEngine(u"@corp",
                                    "https://corp.example.com/?q={searchTerms}",
                                    TemplateURLData::PolicyOrigin::kSiteSearch);
  static_cast<FakeAutocompleteProviderClient*>(client_.get())
      ->set_enabled_agent_extensions({"ext_alpha", "ext_zeta"});
  RegisterAgentTURL(turl_service, "ext_alpha", "Alpha", "alpha");
  RegisterAgentTURL(turl_service, "ext_zeta", "Zeta", "zeta");
  RecordAgentUsage(*client_->GetPrefs(), turl_service, u"@zeta", 1,
                   base::Time::Now());

  // Release `provider_` before transferring `client_` to `controller`.
  provider_ = nullptr;
  AutocompleteController controller(
      std::move(client_),
      AutocompleteControllerConfig{
          .provider_types =
              static_cast<int>(AutocompleteProvider::Type::kSearch |
                               AutocompleteProvider::Type::kKeyword |
                               AutocompleteProvider::Type::kFeaturedSearch)});
  controller.Start(MakeTypedInput(u"@"));
  std::vector<std::u16string> fills;
  for (const auto& match : controller.result()) {
    fills.push_back(match.fill_into_edit);
  }
  EXPECT_THAT(fills, testing::ElementsAre(u"@", u"@corp", u"@zeta", u"@alpha",
                                          u"@gemini", u"@aimode", u"@history",
                                          u"@bookmarks", u"@tabs"));
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

TEST_F(FeaturedSearchProviderTest, DescriptionClass_Ltr) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kFeaturedAgentExtensionSearch},
      {});
  PopulateDescriptionTestEngines();

  // Default LTR format places `$1` at offset 0.
  provider_->Start(MakeTypedInput(u"@"), false);
  static constexpr struct {
    std::u16string_view keyword;
    std::u16string_view expected_description;
  } kCases[] = {
      {u"@t", u"@t - Ask Agent"},
      {u"@corp", u"@corp - Ask @corp Name"},
      {kGeminiKeyword, u"@gemini - Ask Gemini"},
      {kBookmarksKeyword, u"@bookmarks - Search Bookmarks"},
      {kTabsKeyword, u"@tabs - Search tabs"},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(base::UTF16ToUTF8(test_case.keyword));
    const AutocompleteMatch* match =
        FindMatchByFill(provider_->matches(), test_case.keyword);
    ASSERT_NE(match, nullptr);
    AutocompleteMatch::ValidateClassifications(
        match->description, match->description_class, "FeaturedSearch");
    EXPECT_EQ(match->description, test_case.expected_description);
    EXPECT_EQ(match->description_class,
              (ACMatchClassifications{
                  {0, ACMatchClassification::NONE},
                  {test_case.keyword.size(), ACMatchClassification::DIM}}));
  }
}

TEST_F(FeaturedSearchProviderTest, DescriptionClass_Rtl) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kFeaturedAgentExtensionSearch},
      {});
  PopulateDescriptionTestEngines();

  // Leading bidi marks and strong RTL text, matching Arabic translations.
  base::i18n::ScopedDefaultIcuLocale rtl_locale(
      base::i18n::GetKnownLanguageTag("ar"));
  StartWithKeywordFormats(
      /*ask_format=*/u"\u202b$1 - \u0633\u0624\u0627\u0644 $2",
      /*search_format=*/u"\u200f\u202b\u200e$1: \u0628\u062d\u062b \"$2\"");

  static constexpr struct {
    std::u16string_view keyword;
    bool sanitized;
  } kCases[] = {
      {u"@t", true},           {u"@corp", true},
      {kGeminiKeyword, false}, {kBookmarksKeyword, false},
      {kTabsKeyword, false},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(base::UTF16ToUTF8(test_case.keyword));
    std::u16string expected_keyword(test_case.keyword);
    if (test_case.sanitized) {
      base::i18n::SanitizeUserSuppliedString(&expected_keyword);
    }
    const AutocompleteMatch* match =
        FindMatchByFill(provider_->matches(), test_case.keyword);
    ASSERT_NE(match, nullptr);
    AutocompleteMatch::ValidateClassifications(
        match->description, match->description_class, "FeaturedSearch");
    const size_t offset = match->description.find(expected_keyword);
    ASSERT_NE(offset, std::u16string::npos);
    EXPECT_GT(offset, 0u);  // Leading bidi marks shift `$1` off 0.
    EXPECT_EQ(match->description_class,
              (ACMatchClassifications{{0, ACMatchClassification::DIM},
                                      {offset, ACMatchClassification::NONE},
                                      {offset + expected_keyword.size(),
                                       ACMatchClassification::DIM}}));
  }
}

TEST_F(FeaturedSearchProviderTest, DescriptionClass_ReorderedPlaceholders) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kFeaturedAgentExtensionSearch},
      {});
  PopulateDescriptionTestEngines();

  // Reordered placeholders with `$1` at the end omit a trailing DIM entry.
  StartWithKeywordFormats(/*ask_format=*/u"Ask $2 - $1",
                          /*search_format=*/u"Search $2 - $1");
  const AutocompleteMatch* agent_match =
      FindMatchByFill(provider_->matches(), u"@t");
  ASSERT_NE(agent_match, nullptr);
  AutocompleteMatch::ValidateClassifications(agent_match->description,
                                             agent_match->description_class,
                                             "FeaturedSearch");
  EXPECT_EQ(agent_match->description, u"Ask Agent - @t");
  EXPECT_EQ(agent_match->description_class,
            (ACMatchClassifications{{0, ACMatchClassification::DIM},
                                    {12, ACMatchClassification::NONE}}));
}

TEST_F(FeaturedSearchProviderTest,
       DescriptionClass_UnexpectedPlaceholderCount) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {omnibox::kStarterPackExpansion, omnibox::kFeaturedAgentExtensionSearch},
      {});
  PopulateDescriptionTestEngines();

  // A repeated `$1` still satisfies FormatString()'s presence DCHECKs while
  // yielding three offsets, triggering the all-DIM fallback.
  StartWithKeywordFormats(/*ask_format=*/u"$1 $1 - $2",
                          /*search_format=*/u"$1 - Search $2");
  const AutocompleteMatch* agent_match =
      FindMatchByFill(provider_->matches(), u"@t");
  ASSERT_NE(agent_match, nullptr);
  AutocompleteMatch::ValidateClassifications(agent_match->description,
                                             agent_match->description_class,
                                             "FeaturedSearch");
  EXPECT_EQ(agent_match->description, u"@t @t - Agent");
  EXPECT_EQ(agent_match->description_class,
            (ACMatchClassifications{{0, ACMatchClassification::DIM}}));
}
