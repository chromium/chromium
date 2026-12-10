// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/search_engine_choice/search_engine_choice_utils.h"

#include <memory>
#include <vector>

#include "base/containers/to_vector.h"
#include "components/country_codes/country_codes.h"
#include "components/regional_capabilities/regional_capabilities_utils.h"
#include "components/search_engines/search_engine_type.h"
#include "components/search_engines/search_terms_data.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_data_util.h"
#include "components/search_engines/template_url_prepopulate_data.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"

using ::country_codes::CountryId;

namespace search_engines {

namespace {
std::vector<std::unique_ptr<TemplateURL>> ToOwnedTemplateURLs(
    const std::vector<
        raw_ptr<const TemplateURLPrepopulateData::PrepopulatedEngine>>&
        engines) {
  return base::ToVector(
      engines,
      [](const TemplateURLPrepopulateData::PrepopulatedEngine* engine) {
        auto data = TemplateURLDataFromPrepopulatedEngine(*engine);
        return std::make_unique<TemplateURL>(*data);
      });
}
}  // namespace

const CountryId kFranceCountryId = CountryId("FR");

class SearchEngineChoiceUtilsTest : public ::testing::Test {};

TEST_F(SearchEngineChoiceUtilsTest, ChoiceScreenDisplayState_ToDict) {
  ChoiceScreenDisplayState display_state(
      /*search_engines=*/{SEARCH_ENGINE_QWANT, SEARCH_ENGINE_DUCKDUCKGO,
                          SEARCH_ENGINE_GOOGLE},
      /*country_id=*/kFranceCountryId,
      /*is_current_default_search_presented=*/false,
      /*includes_non_regional_set_engine=*/false,
      /*selected_engine_index=*/1);

  base::DictValue dict = display_state.ToDict();
  EXPECT_THAT(
      *dict.FindList("search_engines"),
      testing::ElementsAre(SEARCH_ENGINE_QWANT, SEARCH_ENGINE_DUCKDUCKGO,
                           SEARCH_ENGINE_GOOGLE));
  EXPECT_EQ(dict.FindInt("country_id"), kFranceCountryId.Serialize());
  EXPECT_EQ(dict.FindInt("selected_engine_index"), 1);
}

TEST_F(SearchEngineChoiceUtilsTest,
       ChoiceScreenDisplayState_ToDict_WithoutSelection) {
  ChoiceScreenDisplayState display_state(
      /*search_engines=*/{SEARCH_ENGINE_QWANT, SEARCH_ENGINE_DUCKDUCKGO,
                          SEARCH_ENGINE_GOOGLE},
      /*country_id=*/kFranceCountryId,
      /*is_current_default_search_presented=*/false,
      /*includes_non_regional_set_engine=*/false);

  base::DictValue dict = display_state.ToDict();
  EXPECT_THAT(
      *dict.FindList("search_engines"),
      testing::ElementsAre(SEARCH_ENGINE_QWANT, SEARCH_ENGINE_DUCKDUCKGO,
                           SEARCH_ENGINE_GOOGLE));
  EXPECT_EQ(dict.FindInt("country_id"), kFranceCountryId.Serialize());
  EXPECT_FALSE(dict.contains("selected_engine_index"));
}

TEST_F(SearchEngineChoiceUtilsTest, ChoiceScreenDisplayState_FromDict) {
  base::DictValue dict;
  dict.Set("country_id", kFranceCountryId.Serialize());
  dict.Set("selected_engine_index", 0);
  auto* search_engines = dict.EnsureList("search_engines");
  search_engines->Append(SEARCH_ENGINE_DUCKDUCKGO);
  search_engines->Append(SEARCH_ENGINE_GOOGLE);
  search_engines->Append(SEARCH_ENGINE_BING);

  std::optional<ChoiceScreenDisplayState> display_state =
      ChoiceScreenDisplayState::FromDict(dict);
  EXPECT_TRUE(display_state.has_value());
  EXPECT_THAT(display_state->search_engines,
              testing::ElementsAre(SEARCH_ENGINE_DUCKDUCKGO,
                                   SEARCH_ENGINE_GOOGLE, SEARCH_ENGINE_BING));
  EXPECT_EQ(display_state->country_id, kFranceCountryId);
  EXPECT_TRUE(display_state->selected_engine_index.has_value());
  EXPECT_EQ(display_state->selected_engine_index.value(), 0);
}

TEST_F(SearchEngineChoiceUtilsTest, ChoiceScreenDisplayState_FromDict_Errors) {
  base::DictValue dict;
  EXPECT_FALSE(ChoiceScreenDisplayState::FromDict(dict).has_value());

  dict.Set("country_id", kFranceCountryId.Serialize());
  EXPECT_FALSE(ChoiceScreenDisplayState::FromDict(dict).has_value());

  auto* search_engines = dict.EnsureList("search_engines");
  search_engines->Append(SEARCH_ENGINE_DUCKDUCKGO);
  search_engines->Append(SEARCH_ENGINE_GOOGLE);
  search_engines->Append(SEARCH_ENGINE_BING);
  EXPECT_TRUE(ChoiceScreenDisplayState::FromDict(dict).has_value());

  // Optional fields
  dict.Set("selected_engine_index", 0);
  EXPECT_TRUE(ChoiceScreenDisplayState::FromDict(dict).has_value());
}

TEST_F(SearchEngineChoiceUtilsTest, ChoiceScreenDisplayStateConstuction) {
  SearchTermsData search_terms_data;

  auto owned_template_urls = ToOwnedTemplateURLs(
      regional_capabilities::GetDefaultPrepopulatedEngines());
  ChoiceScreenData choice_screen_data(std::move(owned_template_urls),
                                      /* current_default_to_highlight=*/nullptr,
                                      CountryId(), search_terms_data);

  EXPECT_FALSE(
      choice_screen_data.display_state().is_current_default_search_presented);
  EXPECT_FALSE(
      choice_screen_data.display_state().includes_non_regional_set_engine);
}

TEST_F(SearchEngineChoiceUtilsTest,
       ChoiceScreenDisplayStateConstuction_DseHighlightProperties) {
  SearchTermsData search_terms_data;
  auto owned_template_urls = ToOwnedTemplateURLs(
      regional_capabilities::GetDefaultPrepopulatedEngines());
  const TemplateURL* current_default_to_highlight =
      owned_template_urls[0].get();

  ChoiceScreenData choice_screen_data(std::move(owned_template_urls),
                                      current_default_to_highlight, CountryId(),
                                      search_terms_data);

  EXPECT_TRUE(
      choice_screen_data.display_state().is_current_default_search_presented);
  EXPECT_FALSE(
      choice_screen_data.display_state().includes_non_regional_set_engine);
}

TEST_F(SearchEngineChoiceUtilsTest,
       ChoiceScreenDisplayStateConstuction_DseHighlightNonRegional) {
  SearchTermsData search_terms_data;

  auto owned_template_urls = ToOwnedTemplateURLs(
      regional_capabilities::GetDefaultPrepopulatedEngines());

  TemplateURLData template_url_data;
  template_url_data.id = kInvalidTemplateURLID;
  template_url_data.SetKeyword(u"custom");
  template_url_data.SetURL("https://www.example.com/?q={searchTerms}");
  auto current_default_to_highlight =
      std::make_unique<TemplateURL>(template_url_data);

  ChoiceScreenData choice_screen_data(std::move(owned_template_urls),
                                      current_default_to_highlight.get(),
                                      CountryId(), search_terms_data);

  EXPECT_TRUE(
      choice_screen_data.display_state().is_current_default_search_presented);
  EXPECT_TRUE(
      choice_screen_data.display_state().includes_non_regional_set_engine);
}

}  // namespace search_engines
