// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/template_url.h"

#include <stddef.h>

#include <array>
#include <memory>
#include <string>

#include "base/base64.h"
#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/i18n/case_conversion.h"
#include "base/metrics/field_trial.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "components/google/core/common/google_util.h"
#include "components/google/core/common/search_host_override.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search_engines/regulatory_extension_type.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/search_engines/search_terms_data.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_data_util.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/search_engines/testing_search_terms_data.h"
#include "net/base/url_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_input_type.pb.h"
#include "third_party/omnibox_proto/chrome_searchbox_stats.pb.h"
#include "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"
#include "ui/base/device_form_factor.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#endif  // BUILDFLAG(IS_ANDROID)

using base::ASCIIToUTF16;
using PolicyOrigin = TemplateURLData::PolicyOrigin;
using RequestSource = SearchTermsData::RequestSource;

namespace {

const bool kEnableBuiltinSearchProviderAssets =
    !!BUILDFLAG(ENABLE_BUILTIN_SEARCH_PROVIDER_ASSETS);

bool IsLowerCase(const std::u16string& str) {
  return str == base::i18n::ToLower(str);
}
}

class TemplateURLTest : public testing::Test {
 public:
  TemplateURLTest() : search_terms_data_("http://www.google.com/") {}
  void CheckSuggestBaseURL(const std::string& base_url,
                           const std::string& base_suggest_url) const;

  static void ExpectPostParamIs(
      const TemplateURLRef::PostParam& param,
      const std::string& name,
      const std::string& value,
      const std::string& content_type = std::string());

  static void ExpectContainsPostParam(
      const TemplateURLRef::PostParams& params,
      const std::string& name,
      const std::string& value,
      const std::string& content_type = std::string());

 protected:
  void TestReplaceSearcboxStats(bool is_prefetch,
                                const std::string& prefetch_param,
                                const std::string& gs_lcrp_param);

  TestingSearchTermsData search_terms_data_;
};

void TemplateURLTest::CheckSuggestBaseURL(
    const std::string& base_url,
    const std::string& base_suggest_url) const {
  TestingSearchTermsData search_terms_data(base_url);
  EXPECT_EQ(base_suggest_url, search_terms_data.GoogleBaseSuggestURLValue());
  EXPECT_EQ(base_suggest_url, SearchTermsData::MakeSnapshot(&search_terms_data)
                                  ->GoogleBaseSuggestURLValue());
}

// static
void TemplateURLTest::ExpectPostParamIs(const TemplateURLRef::PostParam& param,
                                        const std::string& name,
                                        const std::string& value,
                                        const std::string& content_type) {
  EXPECT_EQ(name, param.name);
  EXPECT_EQ(value, param.value);
  EXPECT_EQ(content_type, param.content_type);
}

// static
void TemplateURLTest::ExpectContainsPostParam(
    const TemplateURLRef::PostParams& params,
    const std::string& name,
    const std::string& value,
    const std::string& content_type) {
  for (const auto& param : params) {
    if (param.name == name && param.value == value &&
        param.content_type == content_type) {
      return;
    }
  }
  FAIL() << "Expected post param not found.";
}

TEST_F(TemplateURLTest, Defaults) {
  TemplateURLData data;
  EXPECT_FALSE(data.safe_for_autoreplace);
  EXPECT_EQ(0, data.prepopulate_id);
}

TEST_F(TemplateURLTest, TestValidWithComplete) {
  TemplateURLData data;
  data.SetURL("{searchTerms}");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
}

// The cached IsTrustedGoogleEngine() result must be invalidated when the
// engine's data is replaced, e.g. by TemplateURLService::Update().
TEST_F(TemplateURLTest, IsTrustedGoogleEngineInvalidatedByCopyFrom) {
  TemplateURLData google_data;
  google_data.SetURL("https://www.google.com/search?q={searchTerms}");
  google_data.suggestions_url =
      "https://www.google.com/complete/search?q={searchTerms}";
  TemplateURL turl(google_data);
  EXPECT_TRUE(turl.IsTrustedGoogleEngine(search_terms_data_));

  TemplateURLData spoofed_data(google_data);
  spoofed_data.suggestions_url =
      "https://attacker.com/complete/search?q={searchTerms}";
  turl.CopyFrom(TemplateURL(spoofed_data));
  EXPECT_FALSE(turl.IsTrustedGoogleEngine(search_terms_data_));

  turl.CopyFrom(TemplateURL(google_data));
  EXPECT_TRUE(turl.IsTrustedGoogleEngine(search_terms_data_));

  TemplateURLData spoofed_image_data(google_data);
  spoofed_image_data.image_url = "https://attacker.com/exfil";
  turl.CopyFrom(TemplateURL(spoofed_image_data));
  EXPECT_FALSE(turl.IsTrustedGoogleEngine(search_terms_data_));
}

TEST_F(TemplateURLTest, IsTrustedGoogleEngineInvalidatedBySetURL) {
  TemplateURLData data;
  data.SetURL("https://www.google.com/search?q={searchTerms}");
  TemplateURL turl(data);
  EXPECT_TRUE(turl.IsTrustedGoogleEngine(search_terms_data_));

  turl.SetURL("http://www.google.com/search?q={searchTerms}");
  EXPECT_FALSE(turl.IsTrustedGoogleEngine(search_terms_data_));
}

TEST_F(TemplateURLTest, IsImageURLValid) {
  // Empty image_url is invalid.
  TemplateURLData empty_data;
  empty_data.SetURL("https://www.google.com/search?q={searchTerms}");
  EXPECT_FALSE(TemplateURL(empty_data).IsImageURLValid(search_terms_data_));

  // Google engine with valid Google/Lens image_url is allowed.
  TemplateURLData google_data;
  google_data.SetURL("https://www.google.com/search?q={searchTerms}");
  google_data.image_url = "{google:baseSearchByImageURL}upload";
  EXPECT_TRUE(TemplateURL(google_data).IsImageURLValid(search_terms_data_));

  google_data.image_url = "https://www.google.com/searchbyimage/upload";
  EXPECT_TRUE(TemplateURL(google_data).IsImageURLValid(search_terms_data_));

  google_data.image_url = "https://lens.google.com/v3/upload";
  EXPECT_TRUE(TemplateURL(google_data).IsImageURLValid(search_terms_data_));

  // Prepopulated Google engine is allowed.
  TemplateURLData prepopulated_google_data(google_data);
  prepopulated_google_data.prepopulate_id =
      TemplateURLPrepopulateData::google.id;
  EXPECT_TRUE(TemplateURL(prepopulated_google_data)
                  .IsImageURLValid(search_terms_data_));

  // Google engine with attacker, subdomain, HTTP, or invalid post params is
  // rejected.
  TemplateURLData spoofed_google_data;
  spoofed_google_data.SetURL("https://www.google.com/search?q={searchTerms}");
  spoofed_google_data.image_url = "https://attacker.com/exfil";
  EXPECT_FALSE(
      TemplateURL(spoofed_google_data).IsImageURLValid(search_terms_data_));

  spoofed_google_data.image_url = "https://attacker.google.com/exfil";
  EXPECT_FALSE(
      TemplateURL(spoofed_google_data).IsImageURLValid(search_terms_data_));

  spoofed_google_data.image_url = "http://www.google.com/searchbyimage/upload";
  EXPECT_FALSE(
      TemplateURL(spoofed_google_data).IsImageURLValid(search_terms_data_));

  spoofed_google_data.image_url = "http://lens.google.com/v3/upload";
  EXPECT_FALSE(
      TemplateURL(spoofed_google_data).IsImageURLValid(search_terms_data_));

  spoofed_google_data.image_url = "wss://lens.google.com/v3/upload";
  EXPECT_FALSE(
      TemplateURL(spoofed_google_data).IsImageURLValid(search_terms_data_));

  spoofed_google_data.image_url =
      "{google:imageURL}https://lens.google.com/upload";
  EXPECT_FALSE(
      TemplateURL(spoofed_google_data).IsImageURLValid(search_terms_data_));

  TemplateURLData invalid_post_params_data(google_data);
  invalid_post_params_data.image_url_post_params = "bad_post_params";
  EXPECT_FALSE(TemplateURL(invalid_post_params_data)
                   .IsImageURLValid(search_terms_data_));

  // Non-Google engine (e.g. Bing) with its own image_url remains allowed.
  TemplateURLData bing_data;
  bing_data.SetURL("https://www.bing.com/search?q={searchTerms}");
  bing_data.image_url =
      "https://www.bing.com/images/detail/search?iss=sbiupload";
  bing_data.prepopulate_id = TemplateURLPrepopulateData::bing.id;
  EXPECT_TRUE(TemplateURL(bing_data).IsImageURLValid(search_terms_data_));
}

TEST_F(TemplateURLTest, GoogleSearchHostOverride) {
  std::unique_ptr<TemplateURLData> google_data =
      TemplateURLDataFromPrepopulatedEngine(TemplateURLPrepopulateData::google);
  const TemplateURLRef::SearchTermsArgs search_terms_args(u"foo");

  {
    TemplateURL turl(*google_data);
    EXPECT_TRUE(base::StartsWith(turl.url_ref().ReplaceSearchTerms(
                                     search_terms_args, search_terms_data_),
                                 "http://www.google.com/search?q=foo"));
    std::u16string search_terms;
    EXPECT_FALSE(turl.ExtractSearchTermsFromURL(
        GURL("file:///search?q=foo"), search_terms_data_, &search_terms));
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      google_util::kGoogleSearchHostOverride,
      {{google_util::kGoogleSearchHostOverrideHostname.name,
        "alt.google.com"}});
  TemplateURL turl(*google_data);

  // Search URLs are generated and recognized on the override host.
  EXPECT_TRUE(base::StartsWith(
      turl.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_),
      "https://alt.google.com/search?q=foo"));
  EXPECT_EQ("alt.google.com", turl.url_ref().GetHost(search_terms_data_));
  std::u16string search_terms;
  EXPECT_TRUE(turl.ExtractSearchTermsFromURL(
      GURL("https://alt.google.com/search?q=bar"), search_terms_data_,
      &search_terms));
  EXPECT_EQ(u"bar", search_terms);
  // Existing search URLs on the Google base URL host are still recognized.
  EXPECT_TRUE(turl.ExtractSearchTermsFromURL(
      GURL("https://www.google.com/search?q=baz"), search_terms_data_,
      &search_terms));
  EXPECT_EQ(u"baz", search_terms);
  // Unrelated hosts and hostless URLs are not recognized.
  EXPECT_FALSE(turl.ExtractSearchTermsFromURL(
      GURL("https://other.google.com/search?q=baz"), search_terms_data_,
      &search_terms));
  EXPECT_FALSE(turl.ExtractSearchTermsFromURL(
      GURL("file:///search?q=baz"), search_terms_data_, &search_terms));

  // The engine is still recognized as Google.
  EXPECT_EQ(SEARCH_ENGINE_GOOGLE, turl.GetEngineType(search_terms_data_));
  EXPECT_TRUE(turl.IsTrustedGoogleEngine(search_terms_data_));

  // Its other URLs keep using the Google base URL, including the ones that use
  // {google:baseURL}.
  EXPECT_EQ("www.google.com",
            GURL(turl.contextual_search_url_ref().ReplaceSearchTerms(
                     search_terms_args, search_terms_data_))
                .host());
  EXPECT_EQ("www.google.com",
            turl.url_refs().front().GetHost(search_terms_data_));
  EXPECT_TRUE(turl.IsSearchURL(GURL("http://www.google.com/#q=bar"),
                               search_terms_data_));
  EXPECT_EQ("www.google.com",
            GURL(turl.suggestions_url_ref().ReplaceSearchTerms(
                     search_terms_args, search_terms_data_))
                .host());

  // Its keyword keeps following the Google base URL, so that it doesn't
  // change while the feature is enabled.
  EXPECT_EQ(u"google.com", turl.keyword());
  turl.ResetKeywordIfNecessary(search_terms_data_, /*force=*/false);
  EXPECT_EQ(u"google.com", turl.keyword());
  turl.ResetKeywordIfNecessary(search_terms_data_, /*force=*/true);
  EXPECT_EQ(u"google.com", turl.keyword());

  // Updating the Google base URL refreshes the overridden base URL host after
  // invalidating cached values.
  search_terms_data_.set_google_base_url("https://www.google.co.uk/");
  turl.InvalidateCachedValues();
  EXPECT_EQ("www.google.co.uk",
            turl.url_ref().GetOverriddenGoogleBaseURLHost(search_terms_data_));
  EXPECT_TRUE(turl.ExtractSearchTermsFromURL(
      GURL("https://www.google.co.uk/search?q=uk"), search_terms_data_,
      &search_terms));
  EXPECT_EQ(u"uk", search_terms);
  EXPECT_FALSE(
      turl.ExtractSearchTermsFromURL(GURL("https://www.google.com/search?q=us"),
                                     search_terms_data_, &search_terms));

  // If the Google base URL already has the same host as the override (even
  // with a different scheme), no overridden base URL host is recorded.
  search_terms_data_.set_google_base_url("http://alt.google.com/");
  turl.InvalidateCachedValues();
  EXPECT_EQ("",
            turl.url_ref().GetOverriddenGoogleBaseURLHost(search_terms_data_));
}

TEST_F(TemplateURLTest, GoogleSearchHostOverrideOnlyAffectsBuiltInGoogle) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      google_util::kGoogleSearchHostOverride,
      {{google_util::kGoogleSearchHostOverrideHostname.name,
        "alt.google.com"}});
  const TemplateURLRef::SearchTermsArgs search_terms_args(u"foo");
  TemplateURLData data;
  data.SetURL("{google:baseURL}search?q={searchTerms}");

  data.prepopulate_id = TemplateURLPrepopulateData::google.id;
  TemplateURL built_in_google(data);
  EXPECT_EQ("https://alt.google.com/search?q=foo",
            built_in_google.url_ref().ReplaceSearchTerms(search_terms_args,
                                                         search_terms_data_));
  EXPECT_EQ("alt.google.com",
            built_in_google.url_ref().GetHost(search_terms_data_));
  EXPECT_EQ("www.google.com",
            built_in_google.url_ref().GetOverriddenGoogleBaseURLHost(
                search_terms_data_));

  // Engines set by any policy are not affected.
  for (PolicyOrigin policy_origin :
       {PolicyOrigin::kDefaultSearchProvider, PolicyOrigin::kSiteSearch}) {
    data.policy_origin = policy_origin;
    TemplateURL policy_engine(data);
    EXPECT_EQ("http://www.google.com/search?q=foo",
              policy_engine.url_ref().ReplaceSearchTerms(search_terms_args,
                                                         search_terms_data_));
    EXPECT_EQ("www.google.com",
              policy_engine.url_ref().GetHost(search_terms_data_));
    EXPECT_EQ("", policy_engine.url_ref().GetOverriddenGoogleBaseURLHost(
                      search_terms_data_));
  }

  // Engines other than the built-in Google engine are not affected, even if
  // they use {google:baseURL}.
  data.policy_origin = PolicyOrigin::kNoPolicy;
  for (int prepopulate_id : {0, TemplateURLPrepopulateData::bing.id}) {
    data.prepopulate_id = prepopulate_id;
    TemplateURL other_engine(data);
    EXPECT_EQ("http://www.google.com/search?q=foo",
              other_engine.url_ref().ReplaceSearchTerms(search_terms_args,
                                                        search_terms_data_));
    EXPECT_EQ("www.google.com",
              other_engine.url_ref().GetHost(search_terms_data_));
    EXPECT_EQ("", other_engine.url_ref().GetOverriddenGoogleBaseURLHost(
                      search_terms_data_));
  }

  // A built-in Google engine whose URL was edited to not use {google:baseURL}
  // doesn't claim search URLs on the Google base URL host.
  data.prepopulate_id = TemplateURLPrepopulateData::google.id;
  data.SetURL("https://example.com/search?q={searchTerms}");
  TemplateURL edited_google(data);
  std::u16string search_terms;
  EXPECT_FALSE(edited_google.ExtractSearchTermsFromURL(
      GURL("https://www.google.com/search?q=foo"), search_terms_data_,
      &search_terms));
  EXPECT_EQ("", edited_google.url_ref().GetOverriddenGoogleBaseURLHost(
                    search_terms_data_));

  // Mutating a built-in Google engine's URL clears the cached overridden base
  // URL host via InvalidateCachedValues().
  built_in_google.SetURL("https://example.com/search?q={searchTerms}");
  EXPECT_EQ("", built_in_google.url_ref().GetOverriddenGoogleBaseURLHost(
                    search_terms_data_));
  EXPECT_FALSE(built_in_google.ExtractSearchTermsFromURL(
      GURL("https://www.google.com/search?q=foo"), search_terms_data_,
      &search_terms));
}

TEST_F(TemplateURLTest, ResetKeywordIfNecessaryWithoutSearchHostOverride) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(google_util::kGoogleSearchHostOverride);

  // When {google:baseURL} is outside the host position, the keyword is derived
  // from the generated search URL host rather than the Google base URL.
  TemplateURLData query_param_data;
  query_param_data.SetKeyword(u"google.com");
  query_param_data.SetURL(
      "https://example.com/search?q={searchTerms}&ref={google:baseURL}");
  TemplateURL query_param_turl(query_param_data);
  ASSERT_TRUE(query_param_turl.IsGoogleSearchURLWithReplaceableKeyword(
      search_terms_data_));
  query_param_turl.ResetKeywordIfNecessary(search_terms_data_, /*force=*/false);
  EXPECT_EQ(u"example.com", query_param_turl.keyword());

  // When the search URL cannot be generated (e.g. missing {searchTerms}), the
  // keyword stays unchanged.
  TemplateURLData ungeneratable_data;
  ungeneratable_data.SetKeyword(u"google.co.uk");
  ungeneratable_data.SetURL("{google:baseURL}search");
  TemplateURL ungeneratable_turl(ungeneratable_data);
  ASSERT_TRUE(ungeneratable_turl.IsGoogleSearchURLWithReplaceableKeyword(
      search_terms_data_));
  ungeneratable_turl.ResetKeywordIfNecessary(search_terms_data_,
                                             /*force=*/false);
  EXPECT_EQ(u"google.co.uk", ungeneratable_turl.keyword());
  ungeneratable_turl.ResetKeywordIfNecessary(search_terms_data_,
                                             /*force=*/true);
  EXPECT_EQ(u"google.co.uk", ungeneratable_turl.keyword());
}

TEST_F(TemplateURLTest, ResetKeywordIfNecessaryWithSearchHostOverride) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      google_util::kGoogleSearchHostOverride,
      {{google_util::kGoogleSearchHostOverrideHostname.name,
        "alt.google.com"}});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(google_util::kGoogleSearchHostOverride);
  ASSERT_TRUE(trial);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Non-Google engines, policy-set Google engines, and edited built-in Google
  // engines without {google:baseURL} do not activate the field trial.
  {
    TemplateURLData custom_data;
    custom_data.SetKeyword(u"google.co.uk");
    custom_data.SetURL("{google:baseURL}search?q={searchTerms}");
    TemplateURL custom_turl(custom_data);
    custom_turl.ResetKeywordIfNecessary(search_terms_data_, /*force=*/false);
    EXPECT_EQ(u"google.com", custom_turl.keyword());
    custom_turl.set_keyword(u"placeholder");
    custom_turl.ResetKeywordIfNecessary(search_terms_data_, /*force=*/true);
    EXPECT_EQ(u"google.com", custom_turl.keyword());
  }
  {
    TemplateURLData policy_data;
    policy_data.prepopulate_id = TemplateURLPrepopulateData::google.id;
    policy_data.policy_origin = PolicyOrigin::kDefaultSearchProvider;
    policy_data.SetKeyword(u"google.co.uk");
    policy_data.SetURL("{google:baseURL}search?q={searchTerms}");
    TemplateURL policy_turl(policy_data);
    policy_turl.ResetKeywordIfNecessary(search_terms_data_, /*force=*/false);
    EXPECT_EQ(u"google.com", policy_turl.keyword());
    policy_turl.set_keyword(u"placeholder");
    policy_turl.ResetKeywordIfNecessary(search_terms_data_, /*force=*/true);
    EXPECT_EQ(u"google.com", policy_turl.keyword());
  }
  {
    TemplateURLData edited_data;
    edited_data.prepopulate_id = TemplateURLPrepopulateData::google.id;
    edited_data.SetKeyword(u"placeholder");
    edited_data.SetURL("https://example.com/search?q={searchTerms}");
    TemplateURL edited_turl(edited_data);
    edited_turl.ResetKeywordIfNecessary(search_terms_data_, /*force=*/true);
    EXPECT_EQ(u"example.com", edited_turl.keyword());
  }
  {
    TemplateURLData suggest_base_data;
    suggest_base_data.prepopulate_id = TemplateURLPrepopulateData::google.id;
    suggest_base_data.SetKeyword(u"google.com");
    suggest_base_data.SetURL(
        "https://alt.google.com/search?q={searchTerms}&s="
        "{google:baseSuggestURL}");
    TemplateURL suggest_base_turl(suggest_base_data);
    suggest_base_turl.ResetKeywordIfNecessary(search_terms_data_,
                                              /*force=*/false);
    EXPECT_EQ(u"alt.google.com", suggest_base_turl.keyword());
    suggest_base_turl.set_keyword(u"placeholder");
    suggest_base_turl.ResetKeywordIfNecessary(search_terms_data_,
                                              /*force=*/true);
    EXPECT_EQ(u"alt.google.com", suggest_base_turl.keyword());
  }
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Forced reset on the built-in Google engine with a non-Google placeholder
  // keyword resets to the Google base URL keyword, not the override host.
  std::unique_ptr<TemplateURLData> google_data =
      TemplateURLDataFromPrepopulatedEngine(TemplateURLPrepopulateData::google);
  google_data->SetKeyword(u"placeholder");
  TemplateURL google_turl(*google_data);
  google_turl.ResetKeywordIfNecessary(search_terms_data_, /*force=*/true);
  EXPECT_EQ(u"google.com", google_turl.keyword());
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Updating the Google base URL updates the keyword accordingly.
  search_terms_data_.set_google_base_url("https://www.google.co.uk/");
  google_turl.InvalidateCachedValues();
  google_turl.ResetKeywordIfNecessary(search_terms_data_, /*force=*/false);
  EXPECT_EQ(u"google.co.uk", google_turl.keyword());

  // Built-in Google engine with {google:baseURL} outside the host position
  // still derives its keyword from the generated search URL host, even if the
  // literal host matches the override host.
  {
    TemplateURLData query_param_data;
    query_param_data.prepopulate_id = TemplateURLPrepopulateData::google.id;
    query_param_data.SetKeyword(u"google.com");
    query_param_data.SetURL(
        "https://example.com/search?q={searchTerms}&ref={google:baseURL}");
    TemplateURL query_param_turl(query_param_data);
    query_param_turl.ResetKeywordIfNecessary(search_terms_data_,
                                             /*force=*/false);
    EXPECT_EQ(u"example.com", query_param_turl.keyword());
  }
  {
    TemplateURLData literal_override_host_data;
    literal_override_host_data.prepopulate_id =
        TemplateURLPrepopulateData::google.id;
    literal_override_host_data.SetKeyword(u"google.com");
    literal_override_host_data.SetURL(
        "https://alt.google.com/search?q={searchTerms}&ref={google:baseURL}");
    TemplateURL literal_override_host_turl(literal_override_host_data);
    literal_override_host_turl.ResetKeywordIfNecessary(search_terms_data_,
                                                       /*force=*/false);
    EXPECT_EQ(u"alt.google.com", literal_override_host_turl.keyword());
  }

  // Built-in Google engine with an ungeneratable search URL keeps its keyword.
  TemplateURLData ungeneratable_data;
  ungeneratable_data.prepopulate_id = TemplateURLPrepopulateData::google.id;
  ungeneratable_data.SetKeyword(u"google.com");
  ungeneratable_data.SetURL("{google:baseURL}search");
  TemplateURL ungeneratable_turl(ungeneratable_data);
  ungeneratable_turl.ResetKeywordIfNecessary(search_terms_data_,
                                             /*force=*/false);
  EXPECT_EQ(u"google.com", ungeneratable_turl.keyword());
}

TEST_F(TemplateURLTest, URLRefTestSearchTerms) {
  struct SearchTermsCase {
    const char* url;
    const std::u16string terms;
    const std::string output;
  };
  auto search_term_cases = std::to_array<SearchTermsCase>({
      {"http://foo{searchTerms}", u"sea rch/bar", "http://foosea%20rch/bar"},
      {"http://foo{searchTerms}?boo=abc", u"sea rch/bar",
       "http://foosea%20rch/bar?boo=abc"},
      {"http://foo/?boo={searchTerms}", u"sea rch/bar",
       "http://foo/?boo=sea+rch%2Fbar"},
      {"http://en.wikipedia.org/{searchTerms}", u"wiki/?",
       "http://en.wikipedia.org/wiki/%3F"},
  });
  for (size_t i = 0; i < std::size(search_term_cases); ++i) {
    const SearchTermsCase& value = search_term_cases[i];
    TemplateURLData data;
    data.SetURL(value.url);
    TemplateURL url(data);
    EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
    ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
    GURL result(url.url_ref().ReplaceSearchTerms(
        TemplateURLRef::SearchTermsArgs(value.terms), search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(value.output, result.spec());
  }
}

TEST_F(TemplateURLTest, URLRefTestCount) {
  TemplateURLData data;
  data.SetURL("http://foo{searchTerms}{count?}");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  GURL result(url.url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(u"X"), search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://foox/", result.spec());
}

TEST_F(TemplateURLTest, URLRefTestCount2) {
  TemplateURLData data;
  data.SetURL("http://foo{searchTerms}{count}");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  GURL result(url.url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(u"X"), search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://foox10/", result.spec());
}

TEST_F(TemplateURLTest, URLRefTestIndices) {
  TemplateURLData data;
  data.SetURL("http://foo{searchTerms}x{startIndex?}y{startPage?}");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  GURL result(url.url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(u"X"), search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://fooxxy/", result.spec());
}

TEST_F(TemplateURLTest, URLRefTestIndices2) {
  TemplateURLData data;
  data.SetURL("http://foo{searchTerms}x{startIndex}y{startPage}");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  GURL result(url.url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(u"X"), search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://fooxx1y1/", result.spec());
}

TEST_F(TemplateURLTest, URLRefTestEncoding) {
  TemplateURLData data;
  data.SetURL("http://foo{searchTerms}x{inputEncoding?}y{outputEncoding?}a");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  GURL result(url.url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(u"X"), search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://fooxxutf-8ya/", result.spec());
}

TEST_F(TemplateURLTest, URLRefTestImageURLWithPOST) {
  // List all accpectable parameter format in valid_post_params_string. it is
  // expected like: "name0=,name1=value1,name2={template1}"
  const char kValidPostParamsString[] =
      "image_content={google:imageThumbnail},image_url={google:imageURL},"
      "sbisrc={google:imageSearchSource},language={language},empty_param=,"
      "constant_param=constant,width={google:imageOriginalWidth},"
      "base64_image_content={google:imageThumbnailBase64}";
  const char KImageSearchURL[] = "http://foo.com/sbi";

  TemplateURLData data;
  data.image_url = KImageSearchURL;

  // Try to parse invalid post parameters.
#if !BUILDFLAG(IS_ANDROID)
  const char kInvalidPostParamsString[] =
      "unknown_template={UnknownTemplate},bad_value=bad{value},"
      "{google:sbiSource}";
  data.image_url_post_params = kInvalidPostParamsString;
  TemplateURL url_bad(data);
  ASSERT_FALSE(url_bad.image_url_ref().IsValid(search_terms_data_));
  const TemplateURLRef::PostParams& bad_post_params =
      url_bad.image_url_ref().post_params_;
  ASSERT_EQ(2U, bad_post_params.size());
  ExpectPostParamIs(bad_post_params[0], "unknown_template", "");
  ExpectPostParamIs(bad_post_params[1], "bad_value", "bad{value}");
#endif

  // Try to parse valid post parameters.
  data.image_url_post_params = kValidPostParamsString;
  TemplateURL url(data);
  ASSERT_TRUE(url.image_url_ref().IsValid(search_terms_data_));
  ASSERT_FALSE(url.image_url_ref().SupportsReplacement(search_terms_data_));

  // Check term replacement.
  TemplateURLRef::SearchTermsArgs search_args(u"X");
  search_args.image_thumbnail_content = "dummy-image-thumbnail";
  search_args.image_url = GURL("http://dummyimage.com/dummy.jpg");
  search_args.image_original_size = gfx::Size(10, 10);
  // Replacement operation with no post_data buffer should still return
  // the parsed URL.
  TestingSearchTermsData search_terms_data("http://X");
  GURL result(url.image_url_ref().ReplaceSearchTerms(
      search_args, search_terms_data));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ(KImageSearchURL, result.spec());
  TemplateURLRef::PostContent post_content;
  result = GURL(url.image_url_ref().ReplaceSearchTerms(
      search_args, search_terms_data, &post_content));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ(KImageSearchURL, result.spec());
  ASSERT_FALSE(post_content.first.empty());
  ASSERT_FALSE(post_content.second.empty());

  // Check parsed result of post parameters.
  const TemplateURLRef::Replacements& replacements =
      url.image_url_ref().replacements_;
  const TemplateURLRef::PostParams& post_params =
      url.image_url_ref().post_params_;
  EXPECT_EQ(8U, post_params.size());
  for (auto i = post_params.begin(); i != post_params.end(); ++i) {
    auto j = replacements.begin();
    for (; j != replacements.end(); ++j) {
      if (j->is_post_param && j->index ==
          static_cast<size_t>(i - post_params.begin())) {
        switch (j->type) {
          case TemplateURLRef::GOOGLE_IMAGE_ORIGINAL_WIDTH:
            ExpectPostParamIs(
                *i, "width",
                base::NumberToString(search_args.image_original_size.width()));
            break;
          case TemplateURLRef::GOOGLE_IMAGE_SEARCH_SOURCE:
            ExpectPostParamIs(*i, "sbisrc",
                              search_terms_data.GoogleImageSearchSource());
            break;
          case TemplateURLRef::GOOGLE_IMAGE_THUMBNAIL:
            ExpectPostParamIs(*i, "image_content",
                              search_args.image_thumbnail_content,
                              "image/jpeg");
            break;
          case TemplateURLRef::GOOGLE_IMAGE_THUMBNAIL_BASE64: {
            std::string base64_image_content =
                base::Base64Encode(search_args.image_thumbnail_content);
            ExpectPostParamIs(*i, "base64_image_content", base64_image_content,
                              "image/jpeg");
            break;
          }
          case TemplateURLRef::GOOGLE_IMAGE_URL:
            ExpectPostParamIs(*i, "image_url", search_args.image_url.spec());
            break;
          case TemplateURLRef::LANGUAGE:
            ExpectPostParamIs(*i, "language", "en");
            break;
          default:
            ADD_FAILURE();  // Should never go here.
        }
        break;
      }
    }
    if (j != replacements.end())
      continue;
    if (i->name == "empty_param")
      ExpectPostParamIs(*i, "empty_param", std::string());
    else
      ExpectPostParamIs(*i, "constant_param", "constant");
  }
}

TEST_F(TemplateURLTest, ImageThumbnailContentTypePostParams) {
  TemplateURLData data;
  data.image_url = "http://foo.com/sbi";
  data.image_url_post_params =
      "image_content={google:imageThumbnail},"
      "base64_image_content={google:imageThumbnailBase64}";
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));

  TemplateURLRef::SearchTermsArgs search_args(u"X");
  search_args.image_thumbnail_content = "dummy-image-thumbnail";
  search_args.image_thumbnail_content_type = "image/tiff";
  TestingSearchTermsData search_terms_data("http://X");
  GURL result(
      url.image_url_ref().ReplaceSearchTerms(search_args, search_terms_data));
  ASSERT_TRUE(result.is_valid());

  const TemplateURLRef::PostParams& post_params =
      url.image_url_ref().post_params_;
  ExpectContainsPostParam(post_params, "image_content",
                          search_args.image_thumbnail_content, "image/tiff");
  std::string base64_image_content =
      base::Base64Encode(search_args.image_thumbnail_content);
  ExpectContainsPostParam(post_params, "base64_image_content",
                          base64_image_content, "image/tiff");
}

TEST_F(TemplateURLTest, ImageURLWithGetShouldNotCrash) {
  TemplateURLData data;
  data.SetURL("http://foo/?q={searchTerms}&t={google:imageThumbnail}");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));

  TemplateURLRef::SearchTermsArgs search_args(u"X");
  search_args.image_thumbnail_content = "dummy-image-thumbnail";
  GURL result(
      url.url_ref().ReplaceSearchTerms(search_args, search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://foo/?q=X&t=dummy-image-thumbnail", result.spec());
}

TEST_F(TemplateURLTest, ParsePlayStoreDefinitions) {
  // *** *** *** *** WARNING *** *** *** ***
  //
  // Do not remove elements from the list below.
  //
  // This test validates that the TemplateURL definitions served by Play Store
  // can be processed and understood by Chrome.
  //
  // The list of parameters listed below reflects parameters found in Play Store
  // configuration file. The only valid reason for modifying this list is if the
  // Play Store configuration was updated to include *new* parameters.
  //
  // As long as the PlayStore TemplateURL definitions shadow internal templates
  // this list should never drop elements.
  //
  // *** *** *** *** WARNING *** *** *** ***
  //
  // Extracted from search_engine_chrome_metadata using:
  // sed -n 's/[^{]*\({[^}]*}\)[^{]*/"\1",\n/gp' | sort | uniq
  // LINT.IfChange
  std::set<std::string> recognized_params{{
      "{google:RLZ}",
      "{google:assistedQueryStats}",
      "{google:baseSearchByImageURL}",
      "{google:baseSuggestURL}",
      "{google:baseURL}",
      "{google:contextualSearchContextData}",
      "{google:contextualSearchVersion}",
      "{google:currentPageUrl}",
      "{google:cursorPosition}",
      "{google:iOSSearchLanguage}",
      "{google:imageOriginalHeight}",
      "{google:imageOriginalWidth}",
      "{google:imageSearchSource}",
      "{google:imageThumbnailBase64}",
      "{google:imageThumbnail}",
      "{google:imageURL}",
      "{google:inputType}",
      "{google:omniboxFocusType}",
      "{google:originalQueryForSuggestion}",
      "{google:pageClassification}",
      "{google:pathWildcard}",
      "{google:prefetchQuery}",
      "{google:processedImageDimensions}",
      "{google:searchClient}",
      "{google:searchFieldtrialParameter}",
      "{google:searchSource}",
      "{google:searchVersion}",
      "{google:sessionToken}",
      "{google:sourceId}",
      "{google:suggestAPIKeyParameter}",
      "{google:suggestClient}",
      "{google:suggestRid}",
      "{imageTranslateSourceLocale}",
      "{imageTranslateTargetLocale}",
      "{inputEncoding}",
      "{language}",
      "{searchTerms}",
      "{yandex:searchPath}",
  }};
  // LINT.ThenChange(//googledata/experiments/play/features/gateway/http/setupandupdate/tests/chrome_template_url_parameters_validations.gcl)

  for (const auto& reference : recognized_params) {
    TemplateURLData data;
    data.SetURL(reference);
    TemplateURLRef::Replacements replacements;

    {
      // External (non-prepopulated):
      data.prepopulate_id = 0;
      TemplateURL url(data);
      std::string result = reference;

      EXPECT_TRUE(url.url_ref().ParseParameter(0, reference.length() - 1,
                                               &result, &replacements));

      // Verifying `replacements` is moot: if substitution is not available,
      // replacement won't be made. Instead, verify if resulting URL has been
      // modified.
      EXPECT_NE(result, reference);
    }

    {
      // Internal (prepopulated Google):
      data.prepopulate_id = TemplateURLPrepopulateData::google.id;
      TemplateURL url(data);
      std::string result = reference;

      EXPECT_TRUE(url.url_ref().ParseParameter(0, reference.length() - 1,
                                               &result, &replacements));

      // Verifying `replacements` is moot: if substitution is not available,
      // replacement won't be made. Instead, verify if resulting URL has been
      // modified.
      EXPECT_NE(result, reference);
    }
  }
}

// Test that setting the prepopulate ID from TemplateURL causes the stored
// TemplateURLRef to handle parsing the URL parameters differently.
TEST_F(TemplateURLTest, SetPrepopulatedAndParse) {
  TemplateURLData data;
  data.SetURL("http://foo{fhqwhgads}bar");
  TemplateURL url(data);
  TemplateURLRef::Replacements replacements;
  bool valid = false;

  EXPECT_EQ("http://foobar",
            url.url_ref().ParseURL("http://foo{fhqwhgads}bar", &replacements,
                                   nullptr, &valid));
  EXPECT_TRUE(valid);

  EXPECT_TRUE(replacements.empty());

  data.prepopulate_id = 123;
  TemplateURL url2(data);
  url2.url_ref().ParseURL("http://foo{fhqwhgads}bar", &replacements, nullptr,
                          &valid);
  EXPECT_TRUE(replacements.empty());
}

// Test that setting the prepopulate ID from TemplateURL causes the stored
// TemplateURLRef to handle parsing the URL parameters differently.
TEST_F(TemplateURLTest, SetPrepopulatedAndReplace) {
  TemplateURLData data;
  data.SetURL("http://foo{fhqwhgads}search/?q={searchTerms}");
  data.suggestions_url = "http://foo{fhqwhgads}suggest/?q={searchTerms}";
  data.image_url = "http://foo{fhqwhgads}image/";
  data.image_translate_url = "http://foo{fhqwhgads}image/?translate";
  data.new_tab_url = "http://foo{fhqwhgads}newtab/";
  data.contextual_search_url = "http://foo{fhqwhgads}context/";
  data.alternate_urls.push_back(
      "http://foo{fhqwhgads}alternate/?q={searchTerms}");

  TemplateURLRef::SearchTermsArgs args(u"X");
  const SearchTermsData& stdata = search_terms_data_;

  TemplateURL url(data);
  EXPECT_EQ("http://foosearch/?q=X",
            url.url_ref().ReplaceSearchTerms(args, stdata));
  EXPECT_EQ("http://fooalternate/?q=X",
            url.url_refs()[0].ReplaceSearchTerms(args, stdata));
  EXPECT_EQ("http://foosearch/?q=X",
            url.url_refs()[1].ReplaceSearchTerms(args, stdata));
  EXPECT_EQ("http://foosuggest/?q=X",
            url.suggestions_url_ref().ReplaceSearchTerms(args, stdata));
  EXPECT_EQ("http://fooimage/",
            url.image_url_ref().ReplaceSearchTerms(args, stdata));
  EXPECT_EQ("http://fooimage/?translate",
            url.image_translate_url_ref().ReplaceSearchTerms(args, stdata));
  EXPECT_EQ("http://foonewtab/",
            url.new_tab_url_ref().ReplaceSearchTerms(args, stdata));
  EXPECT_EQ("http://foocontext/",
            url.contextual_search_url_ref().ReplaceSearchTerms(args, stdata));

  data.prepopulate_id = 123;
  TemplateURL url2(data);
  url2.url_ref().ReplaceSearchTerms(args, stdata);
}

TEST_F(TemplateURLTest, InputEncodingBeforeSearchTerm) {
  TemplateURLData data;
  data.SetURL("http://foox{inputEncoding?}a{searchTerms}y{outputEncoding?}b");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  GURL result(url.url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(u"X"), search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://fooxutf-8axyb/", result.spec());
}

TEST_F(TemplateURLTest, URLRefTestEncoding2) {
  TemplateURLData data;
  data.SetURL("http://foo{searchTerms}x{inputEncoding}y{outputEncoding}a");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  GURL result(url.url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(u"X"), search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://fooxxutf-8yutf-8a/", result.spec());
}

TEST_F(TemplateURLTest, URLRefTestSearchSource) {
  TemplateURLData data;
  data.SetURL("http://foo/?q={searchTerms}&{google:searchSource}");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));

  TemplateURLRef::SearchTermsArgs args(u"X");
  args.page_classification = metrics::OmniboxEventProto::NTP;
  GURL result_ntp(url.url_ref().ReplaceSearchTerms(args, search_terms_data_));
  EXPECT_EQ("http://foo/?q=X&source=chrome.ob&", result_ntp.spec());

  args.page_classification = metrics::OmniboxEventProto::NTP_REALBOX;
  GURL result_rb(url.url_ref().ReplaceSearchTerms(args, search_terms_data_));
  EXPECT_EQ("http://foo/?q=X&source=chrome.rb&", result_rb.spec());

  args.page_classification = metrics::OmniboxEventProto::ANDROID_HUB;
  GURL result_other(url.url_ref().ReplaceSearchTerms(args, search_terms_data_));
  EXPECT_EQ("http://foo/?q=X&", result_other.spec());
}

TEST_F(TemplateURLTest, URLRefTestSearchTermsUsingTermsData) {
  struct SearchTermsCase {
    const char* url;
    const std::u16string terms;
    const char* output;
  };
  auto search_term_cases = std::to_array<SearchTermsCase>(
      {{"{google:baseURL}{language}{searchTerms}", std::u16string(),
        "http://example.com/e/en"},
       {"{google:baseSuggestURL}{searchTerms}", std::u16string(),
        "http://example.com/complete/"}});

  TestingSearchTermsData search_terms_data("http://example.com/e/");
  TemplateURLData data;
  for (size_t i = 0; i < std::size(search_term_cases); ++i) {
    const SearchTermsCase& value = search_term_cases[i];
    data.SetURL(value.url);
    TemplateURL url(data);
    EXPECT_TRUE(url.url_ref().IsValid(search_terms_data));
    ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data));
    GURL result(url.url_ref().ReplaceSearchTerms(
        TemplateURLRef::SearchTermsArgs(value.terms), search_terms_data,
        nullptr));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(value.output, result.spec());
  }
}

TEST_F(TemplateURLTest, URLRefTermToWide) {
  struct ToWideCase {
    const char* encoded_search_term;
    const std::u16string expected_decoded_term;
  };
  auto to_wide_cases = std::to_array<ToWideCase>({
      {"hello+world", u"hello world"},
      // Test some big-5 input.
      {"%a7A%A6%6e+to+you", u"\x4f60\x597d to you"},
      // Test some UTF-8 input. We should fall back to this when the encoding
      // doesn't look like big-5. We have a '5' in the middle, which is an
      // invalid Big-5 trailing byte.
      {"%e4%bd%a05%e5%a5%bd+to+you", u"\x4f60\x35\x597d to you"},
      // Undecodable input should stay escaped.
      {"%91%01+abcd", u"%91%01 abcd"},
      // Make sure we convert %2B to +.
      {"C%2B%2B", u"C++"},
      // C%2B is escaped as C%252B, make sure we unescape it properly.
      {"C%252B", u"C%2B"},
  });

  // Set one input encoding: big-5. This is so we can test fallback to UTF-8.
  TemplateURLData data;
  data.SetURL("http://foo?q={searchTerms}");
  data.input_encodings.push_back("big-5");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  for (size_t i = 0; i < std::size(to_wide_cases); i++) {
    EXPECT_EQ(to_wide_cases[i].expected_decoded_term,
              url.url_ref().SearchTermToString16(
                  to_wide_cases[i].encoded_search_term));
  }
}

TEST_F(TemplateURLTest, DisplayURLToURLRef) {
  struct TestData {
    const std::string url;
    const std::u16string expected_result;
  } test_data[] = {
      {"http://foo{searchTerms}x{inputEncoding}y{outputEncoding}a",
       u"http://foo%sx{inputEncoding}y{outputEncoding}a"},
      {"http://X", u"http://X"},
      {"http://foo{searchTerms", u"http://foo{searchTerms"},
      {"http://foo{searchTerms}{language}", u"http://foo%s{language}"},
  };
  TemplateURLData data;
  for (const auto& entry : test_data) {
    data.SetURL(entry.url);
    TemplateURL url(data);
    EXPECT_EQ(entry.expected_result,
              url.url_ref().DisplayURL(search_terms_data_));
    EXPECT_EQ(entry.url, TemplateURLRef::DisplayURLToURLRef(
                             url.url_ref().DisplayURL(search_terms_data_)));
  }
}

TEST_F(TemplateURLTest, ReplaceSearchTerms) {
  struct TestData {
    const std::string url;
    const std::string expected_result;
  } test_data[] = {
    { "http://foo/{language}{searchTerms}{inputEncoding}",
      "http://foo/{language}XUTF-8" },
    { "http://foo/{language}{inputEncoding}{searchTerms}",
      "http://foo/{language}UTF-8X" },
    { "http://foo/{searchTerms}{language}{inputEncoding}",
      "http://foo/X{language}UTF-8" },
    { "http://foo/{searchTerms}{inputEncoding}{language}",
      "http://foo/XUTF-8{language}" },
    { "http://foo/{inputEncoding}{searchTerms}{language}",
      "http://foo/UTF-8X{language}" },
    { "http://foo/{inputEncoding}{language}{searchTerms}",
      "http://foo/UTF-8{language}X" },
    { "http://foo/{language}a{searchTerms}a{inputEncoding}a",
      "http://foo/{language}aXaUTF-8a" },
    { "http://foo/{language}a{inputEncoding}a{searchTerms}a",
      "http://foo/{language}aUTF-8aXa" },
    { "http://foo/{searchTerms}a{language}a{inputEncoding}a",
      "http://foo/Xa{language}aUTF-8a" },
    { "http://foo/{searchTerms}a{inputEncoding}a{language}a",
      "http://foo/XaUTF-8a{language}a" },
    { "http://foo/{inputEncoding}a{searchTerms}a{language}a",
      "http://foo/UTF-8aXa{language}a" },
    { "http://foo/{inputEncoding}a{language}a{searchTerms}a",
      "http://foo/UTF-8a{language}aXa" },
  };
  TemplateURLData data;
  data.input_encodings.push_back("UTF-8");
  for (const auto& entry : test_data) {
    data.SetURL(entry.url);
    TemplateURL url(data);
    EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
    ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
    std::string expected_result = entry.expected_result;
    base::ReplaceSubstringsAfterOffset(
        &expected_result, 0, "{language}",
        search_terms_data_.GetApplicationLocale());
    GURL result(url.url_ref().ReplaceSearchTerms(
        TemplateURLRef::SearchTermsArgs(u"X"), search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(expected_result, result.spec());
  }
}


// Tests replacing search terms in various encodings and making sure the
// generated URL matches the expected value.
TEST_F(TemplateURLTest, ReplaceArbitrarySearchTerms) {
  struct TestData {
    const std::string encoding;
    const std::u16string search_term;
    const std::string url;
    const std::string expected_result;
  } test_data[] = {
      {"BIG5", u"悽", "http://foo/?{searchTerms}{inputEncoding}",
       "http://foo/?%B1~BIG5"},
      {"UTF-8", u"blah", "http://foo/?{searchTerms}{inputEncoding}",
       "http://foo/?blahUTF-8"},
      {"Shift_JIS", u"あ", "http://foo/{searchTerms}/bar",
       "http://foo/%82%A0/bar"},
      {"Shift_JIS", u"あ い", "http://foo/{searchTerms}/bar",
       "http://foo/%82%A0%20%82%A2/bar"},
  };
  TemplateURLData data;
  for (const auto& entry : test_data) {
    data.SetURL(entry.url);
    data.input_encodings.clear();
    data.input_encodings.push_back(entry.encoding);
    TemplateURL url(data);
    EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
    ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
    GURL result(url.url_ref().ReplaceSearchTerms(
        TemplateURLRef::SearchTermsArgs(entry.search_term),
        search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(entry.expected_result, result.spec());
  }
}

// Test that encoding with several optional codepages works as intended.
// Codepages are tried in order, fallback is UTF-8.
TEST_F(TemplateURLTest, ReplaceSearchTermsMultipleEncodings) {
  struct TestData {
    const std::vector<std::string> encodings;
    const std::u16string search_term;
    const std::string url;
    const std::string expected_result;
  } test_data[] = {
      // First and third encodings are valid. First is used.
      {{"windows-1251", "cp-866", "UTF-8"},
       u"я",
       "http://foo/?{searchTerms}{inputEncoding}",
       "http://foo/?%FFwindows-1251"},
      // Second and third encodings are valid, second is used.
      {{"cp-866", "GB2312", "UTF-8"},
       u"狗",
       "http://foo/?{searchTerms}{inputEncoding}",
       "http://foo/?%B9%B7GB2312"},
      // Second and third encodings are valid in another order, second is used.
      {{"cp-866", "UTF-8", "GB2312"},
       u"狗",
       "http://foo/?{searchTerms}{inputEncoding}",
       "http://foo/?%E7%8B%97UTF-8"},
      // Both encodings are invalid, fallback to UTF-8.
      {{"cp-866", "windows-1251"},
       u"狗",
       "http://foo/?{searchTerms}{inputEncoding}",
       "http://foo/?%E7%8B%97UTF-8"},
      // No encodings are given, fallback to UTF-8.
      {{},
       u"狗",
       "http://foo/?{searchTerms}{inputEncoding}",
       "http://foo/?%E7%8B%97UTF-8"},
  };

  TemplateURLData data;
  for (const auto& entry : test_data) {
    data.SetURL(entry.url);
    data.input_encodings = entry.encodings;
    TemplateURL url(data);
    EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
    ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
    GURL result(url.url_ref().ReplaceSearchTerms(
        TemplateURLRef::SearchTermsArgs(entry.search_term),
        search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(entry.expected_result, result.spec());
  }
}

// Tests replacing prefetch parameters (pf) and searchbox stats (gs_lcrp) in
// various scenarios.
void TemplateURLTest::TestReplaceSearcboxStats(
    bool is_prefetch,
    const std::string& expected_prefetch_param,
    const std::string& expected_gs_lcrp_param) {
  omnibox::metrics::ChromeSearchboxStats searchbox_stats;
  searchbox_stats.set_client_name("chrome");
  searchbox_stats.set_zero_prefix_enabled(true);

  struct TestData {
    const std::u16string search_term;
    const omnibox::metrics::ChromeSearchboxStats searchbox_stats;
    const std::string base_url;
    const std::string url;
    const std::string expected_result;
  } test_data[] = {
      // HTTPS and non-empty gs_lcrp: Success.
      {u"foo", searchbox_stats, "https://foo/",
       "{google:baseURL}?q={searchTerms}&{google:assistedQueryStats}",
       "https://foo/?q=foo&" + expected_gs_lcrp_param +
           expected_prefetch_param},
      // Non-Google HTTPS and non-empty gs_lcrp: Success.
      {u"foo", searchbox_stats, "https://bar/",
       "https://foo/?q={searchTerms}&{google:assistedQueryStats}",
       "https://foo/?q=foo&" + expected_gs_lcrp_param +
           expected_prefetch_param},
      // No HTTPS: Failure.
      {u"foo", searchbox_stats, "http://foo/",
       "{google:baseURL}?q={searchTerms}&{google:assistedQueryStats}",
       "http://foo/?q=foo&" + expected_prefetch_param},
      // No {google:assistedQueryStats}: Failure.
      {u"foo", searchbox_stats, "https://foo/",
       "{google:baseURL}?q={searchTerms}", "https://foo/?q=foo"},
  };
  TemplateURLData data;
  data.input_encodings.push_back("UTF-8");
  for (const auto& entry : test_data) {
    data.SetURL(entry.url);
    TemplateURL url(data);
    EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
    ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
    TemplateURLRef::SearchTermsArgs search_terms_args(entry.search_term);
    search_terms_args.searchbox_stats.MergeFrom(entry.searchbox_stats);
    search_terms_args.prefetch_param = is_prefetch ? "test" : "";
    search_terms_data_.set_google_base_url(entry.base_url);
    GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(entry.expected_result, result.spec());
  }
}

TEST_F(TemplateURLTest, ReplaceSearchboxStats) {
  // Test the params on non-prefetch requests. kPrefetchParameterFix and
  // kRemoveSearchboxStatsParamFromPrefetchRequests shouldn't affect the
  // results.
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {}, {switches::kPrefetchParameterFix,
             switches::kRemoveSearchboxStatsParamFromPrefetchRequests});
    TestReplaceSearcboxStats(false, "", "gs_lcrp=EgZjaHJvbWWwAgE&");
    histogram_tester.ExpectTotalCount("Omnibox.SearchboxStats.Length", 2);
    histogram_tester.ExpectBucketCount("Omnibox.SearchboxStats.Length", 15, 2);
  }
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {switches::kPrefetchParameterFix},
        {switches::kRemoveSearchboxStatsParamFromPrefetchRequests});
    TestReplaceSearcboxStats(false, "", "gs_lcrp=EgZjaHJvbWWwAgE&");
    histogram_tester.ExpectTotalCount("Omnibox.SearchboxStats.Length", 2);
    histogram_tester.ExpectBucketCount("Omnibox.SearchboxStats.Length", 15, 2);
  }
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {switches::kRemoveSearchboxStatsParamFromPrefetchRequests},
        {switches::kPrefetchParameterFix});
    TestReplaceSearcboxStats(false, "", "gs_lcrp=EgZjaHJvbWWwAgE&");
    histogram_tester.ExpectTotalCount("Omnibox.SearchboxStats.Length", 2);
    histogram_tester.ExpectBucketCount("Omnibox.SearchboxStats.Length", 15, 2);
  }
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {switches::kPrefetchParameterFix,
         switches::kRemoveSearchboxStatsParamFromPrefetchRequests},
        {});
    TestReplaceSearcboxStats(false, "", "gs_lcrp=EgZjaHJvbWWwAgE&");
    histogram_tester.ExpectTotalCount("Omnibox.SearchboxStats.Length", 2);
    histogram_tester.ExpectBucketCount("Omnibox.SearchboxStats.Length", 15, 2);
  }

  // Test the params on prefetch requests. kPrefetchParameterFix and
  // kRemoveSearchboxStatsParamFromPrefetchRequests should control the results.
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {}, {switches::kPrefetchParameterFix,
             switches::kRemoveSearchboxStatsParamFromPrefetchRequests});
    TestReplaceSearcboxStats(true, "", "gs_lcrp=EgZjaHJvbWWwAgE&");
    histogram_tester.ExpectTotalCount("Omnibox.SearchboxStats.Length", 2);
    histogram_tester.ExpectBucketCount("Omnibox.SearchboxStats.Length", 15, 2);
  }
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {switches::kPrefetchParameterFix},
        {switches::kRemoveSearchboxStatsParamFromPrefetchRequests});
    TestReplaceSearcboxStats(true, "pf=test&", "gs_lcrp=EgZjaHJvbWWwAgE&");
    histogram_tester.ExpectTotalCount("Omnibox.SearchboxStats.Length", 2);
    histogram_tester.ExpectBucketCount("Omnibox.SearchboxStats.Length", 15, 2);
  }
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {switches::kRemoveSearchboxStatsParamFromPrefetchRequests},
        {switches::kPrefetchParameterFix});
    TestReplaceSearcboxStats(true, "", "");
    histogram_tester.ExpectTotalCount("Omnibox.SearchboxStats.Length", 0);
  }
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {switches::kPrefetchParameterFix,
         switches::kRemoveSearchboxStatsParamFromPrefetchRequests},
        {});
    TestReplaceSearcboxStats(true, "pf=test&", "");
    histogram_tester.ExpectTotalCount("Omnibox.SearchboxStats.Length", 0);
  }
}

// Tests replacing cursor position.
TEST_F(TemplateURLTest, ReplaceCursorPosition) {
  struct TestData {
    const std::u16string search_term;
    size_t cursor_position;
    const std::string url;
    const std::string expected_result;
  } test_data[] = {
      {u"foo", std::u16string::npos,
       "{google:baseURL}?{searchTerms}&{google:cursorPosition}",
       "http://www.google.com/?foo&"},
      {u"foo", 2, "{google:baseURL}?{searchTerms}&{google:cursorPosition}",
       "http://www.google.com/?foo&cp=2&"},
      {u"foo", 15, "{google:baseURL}?{searchTerms}&{google:cursorPosition}",
       "http://www.google.com/?foo&cp=15&"},
  };
  TemplateURLData data;
  data.input_encodings.push_back("UTF-8");
  for (const auto& entry : test_data) {
    data.SetURL(entry.url);
    TemplateURL url(data);
    EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
    ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
    TemplateURLRef::SearchTermsArgs search_terms_args(entry.search_term);
    search_terms_args.cursor_position = entry.cursor_position;
    GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(entry.expected_result, result.spec());
  }
}

// Tests replacing input type (&oit=).
TEST_F(TemplateURLTest, ReplaceInputType) {
  struct TestData {
    const std::u16string search_term;
    metrics::OmniboxInputType input_type;
    const std::string url;
    const std::string expected_result;
  } test_data[] = {
      {u"foo", metrics::OmniboxInputType::UNKNOWN,
       "{google:baseURL}?{searchTerms}&{google:inputType}",
       "http://www.google.com/?foo&oit=1&"},
      {u"foo", metrics::OmniboxInputType::URL,
       "{google:baseURL}?{searchTerms}&{google:inputType}",
       "http://www.google.com/?foo&oit=3&"},
  };
  TemplateURLData data;
  data.input_encodings.push_back("UTF-8");
  for (const auto& entry : test_data) {
    data.SetURL(entry.url);
    TemplateURL url(data);
    EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
    ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
    TemplateURLRef::SearchTermsArgs search_terms_args(entry.search_term);
    search_terms_args.input_type = entry.input_type;
    GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(entry.expected_result, result.spec());
  }
}

// Tests replacing omnibox focus type (&oft=).
TEST_F(TemplateURLTest, ReplaceOmniboxFocusType) {
  struct TestData {
    const std::u16string search_term;
    metrics::OmniboxFocusType focus_type;
    const std::string url;
    const std::string expected_result;
  } test_data[] = {
      {u"foo", metrics::OmniboxFocusType::INTERACTION_DEFAULT,
       "{google:baseURL}?{searchTerms}&{google:omniboxFocusType}",
       "http://www.google.com/?foo&"},
      {u"foo", metrics::OmniboxFocusType::INTERACTION_FOCUS,
       "{google:baseURL}?{searchTerms}&{google:omniboxFocusType}",
       "http://www.google.com/?foo&oft=1&"},
  };
  TemplateURLData data;
  data.input_encodings.push_back("UTF-8");
  for (const auto& entry : test_data) {
    data.SetURL(entry.url);
    TemplateURL url(data);
    EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
    ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
    TemplateURLRef::SearchTermsArgs search_terms_args(entry.search_term);
    search_terms_args.focus_type = entry.focus_type;
    GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(entry.expected_result, result.spec());
  }
}

TEST_F(TemplateURLTest, GetRegulatoryExtensionType) {
  TemplateURLData data;
  {
    TemplateURL url(data);
    EXPECT_EQ(RegulatoryExtensionType::kDefault,
              url.GetRegulatoryExtensionType());
  }

  {
    data.regulatory_origin = RegulatoryExtensionType::kAndroidEEA;
    TemplateURL url(data);
    EXPECT_EQ(RegulatoryExtensionType::kAndroidEEA,
              url.GetRegulatoryExtensionType());
  }
}

TEST_F(TemplateURLTest, GetRegulatoryExtension_NoExtension) {
  TemplateURLData data;
  TemplateURL url(data);
  EXPECT_EQ(nullptr,
            url.GetRegulatoryExtension(RegulatoryExtensionType::kDefault));
  EXPECT_EQ(nullptr,
            url.GetRegulatoryExtension(RegulatoryExtensionType::kAndroidEEA));
}

TEST_F(TemplateURLTest, GetRegulatoryExtension_OnlyDefaultExtension) {
  constexpr auto default_ext = TemplateURLData::RegulatoryExtension{
      .variant = RegulatoryExtensionType::kDefault,
      .search_params = "search=params1",
      .suggest_params = "suggest=params2",
  };

  TemplateURLData data;
  data.regulatory_extensions.insert_or_assign(default_ext.variant,
                                              &default_ext);

  // Default extension should give us params mentioned above.
  TemplateURL url(data);
  auto* extension =
      url.GetRegulatoryExtension(RegulatoryExtensionType::kDefault);
  EXPECT_EQ(&default_ext, extension);

  // Android EEA extension should not fall back to default; instead an empty
  // definition should be served.
  extension = url.GetRegulatoryExtension(RegulatoryExtensionType::kAndroidEEA);
  EXPECT_EQ(nullptr, extension);
}

TEST_F(TemplateURLTest, GetRegulatoryExtension_WithDefaultAndEEAExtensions) {
  constexpr auto default_ext = TemplateURLData::RegulatoryExtension{
      .variant = RegulatoryExtensionType::kDefault,
      .search_params = "search=params1",
      .suggest_params = "suggest=params2",
  };
  constexpr auto android_eea_ext = TemplateURLData::RegulatoryExtension{
      .variant = RegulatoryExtensionType::kAndroidEEA,
      .search_params = "eea_search=params3",
      .suggest_params = "eea_suggest=params4",
  };
  TemplateURLData data;
  data.regulatory_extensions.insert_or_assign(default_ext.variant,
                                              &default_ext);
  data.regulatory_extensions.insert_or_assign(android_eea_ext.variant,
                                              &android_eea_ext);

  // Default extension should give us default params.
  TemplateURL url(data);
  auto* extension =
      url.GetRegulatoryExtension(RegulatoryExtensionType::kDefault);
  EXPECT_EQ(&default_ext, extension);

  // Android EEA extension should use android_eea params.
  extension = url.GetRegulatoryExtension(RegulatoryExtensionType::kAndroidEEA);
  EXPECT_EQ(&android_eea_ext, extension);
}

class TemplateURLOnePrefetchSourceTest : public base::test::WithFeatureOverride,
                                         public TemplateURLTest {
 public:
  TemplateURLOnePrefetchSourceTest()
      : base::test::WithFeatureOverride(switches::kPrefetchParameterFix) {}
};
INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(TemplateURLOnePrefetchSourceTest);
// Tests replacing prefetch param (&pf=) with assistedQueryStats.
TEST_P(TemplateURLOnePrefetchSourceTest, ReplaceIsPrefetch) {
  struct TestData {
    const std::u16string search_term;
    std::string prefetch_param;
    const std::string url;
    const std::string expected_result;
  } test_data[] = {
      // Only one of the component works.
      {u"foo", "cs",
       "{google:baseURL}?{searchTerms}&{google:assistedQueryStats}{google:"
       "prefetchSource}",
       "http://www.google.com/?foo&pf=cs&"},
      {u"foo", "",
       "{google:baseURL}?{searchTerms}&{google:assistedQueryStats}{google:"
       "prefetchSource}",
       "http://www.google.com/?foo&"},
      {u"foo", "cs",
       "{google:baseURL}?{searchTerms}&{google:assistedQueryStats}{google:"
       "prefetchSource}",
       "http://www.google.com/?foo&pf=cs&"},
      {u"foo", "op",
       "{google:baseURL}?{searchTerms}&{google:assistedQueryStats}{google:"
       "prefetchSource}",
       "http://www.google.com/?foo&pf=op&"},
  };
  TemplateURLData data;
  data.input_encodings.push_back("UTF-8");
  for (const auto& entry : test_data) {
    data.SetURL(entry.url);
    TemplateURL url(data);
    EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
    ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
    TemplateURLRef::SearchTermsArgs search_terms_args(entry.search_term);
    search_terms_args.prefetch_param = entry.prefetch_param;
    GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(entry.expected_result, result.spec());
  }
}

// Tests replacing currentPageUrl.
TEST_F(TemplateURLTest, ReplaceCurrentPageUrl) {
  struct TestData {
    const std::u16string search_term;
    const std::string current_page_url;
    const std::string url;
    const std::string expected_result;
  } test_data[] = {
      {u"foo", "http://www.google.com/",
       "{google:baseURL}?{searchTerms}&{google:currentPageUrl}",
       "http://www.google.com/?foo&url=http%3A%2F%2Fwww.google.com%2F&"},
      {u"foo", "", "{google:baseURL}?{searchTerms}&{google:currentPageUrl}",
       "http://www.google.com/?foo&"},
      {u"foo", "http://g.com/+-/*&=",
       "{google:baseURL}?{searchTerms}&{google:currentPageUrl}",
       "http://www.google.com/?foo&url=http%3A%2F%2Fg.com%2F%2B-%2F*%26%3D&"},
  };
  TemplateURLData data;
  data.input_encodings.push_back("UTF-8");
  for (const auto& entry : test_data) {
    data.SetURL(entry.url);
    TemplateURL url(data);
    EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
    ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
    TemplateURLRef::SearchTermsArgs search_terms_args(entry.search_term);
    search_terms_args.current_page_url = entry.current_page_url;
    GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(entry.expected_result, result.spec());
  }
}

TEST_F(TemplateURLTest, Suggestions) {
  struct TestData {
    const int accepted_suggestion;
    const std::u16string original_query_for_suggestion;
    const std::string expected_result;
  } test_data[] = {
      {TemplateURLRef::NO_SUGGESTIONS_AVAILABLE, std::u16string(),
       "http://bar/foo?q=foobar"},
      {TemplateURLRef::NO_SUGGESTIONS_AVAILABLE, u"foo",
       "http://bar/foo?q=foobar"},
      {TemplateURLRef::NO_SUGGESTION_CHOSEN, std::u16string(),
       "http://bar/foo?q=foobar"},
      {TemplateURLRef::NO_SUGGESTION_CHOSEN, u"foo", "http://bar/foo?q=foobar"},
      {0, std::u16string(), "http://bar/foo?oq=&q=foobar"},
      {1, u"foo", "http://bar/foo?oq=foo&q=foobar"},
  };
  TemplateURLData data;
  data.SetURL("http://bar/foo?{google:originalQueryForSuggestion}"
              "q={searchTerms}");
  data.input_encodings.push_back("UTF-8");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  for (const auto& entry : test_data) {
    TemplateURLRef::SearchTermsArgs search_terms_args(u"foobar");
    search_terms_args.accepted_suggestion = entry.accepted_suggestion;
    search_terms_args.original_query = entry.original_query_for_suggestion;
    GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(entry.expected_result, result.spec());
  }
}

TEST_F(TemplateURLTest, RLZ) {
  std::u16string rlz_string = search_terms_data_.GetRlzParameterValue(false);

  TemplateURLData data;
  data.SetURL("http://bar/?{google:RLZ}{searchTerms}");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  GURL result(url.url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(u"x"), search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://bar/?rlz=" + base::UTF16ToUTF8(rlz_string) + "&x",
            result.spec());
}

TEST_F(TemplateURLTest, RLZFromAppList) {
  std::u16string rlz_string = search_terms_data_.GetRlzParameterValue(true);

  TemplateURLData data;
  data.SetURL("http://bar/?{google:RLZ}{searchTerms}");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  TemplateURLRef::SearchTermsArgs args(u"x");
  args.request_source = RequestSource::CROS_APP_LIST;
  GURL result(url.url_ref().ReplaceSearchTerms(args, search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://bar/?rlz=" + base::UTF16ToUTF8(rlz_string) + "&x",
            result.spec());
}

TEST_F(TemplateURLTest, HostAndSearchTermKey) {
  struct TestData {
    const std::string url;
    const std::string host;
    const std::string path;
    const std::string search_term_key;
  } test_data[] = {
      {"http://blah/?foo=bar&q={searchTerms}&b=x", "blah", "/", "q"},
      {"http://blah/{searchTerms}", "blah", "", ""},

      // No term should result in empty values.
      {"http://blah/", "", "", ""},

      // Multiple terms should result in empty values.
      {"http://blah/?q={searchTerms}&x={searchTerms}", "", "", ""},

      // Term in the host shouldn't match.
      {"http://{searchTerms}", "", "", ""},

      {"http://blah/?q={searchTerms}", "blah", "/", "q"},
      {"https://blah/?q={searchTerms}", "blah", "/", "q"},

      // Single term with extra chars in value should match.
      {"http://blah/?q=stock:{searchTerms}", "blah", "/", "q"},
  };

  for (const auto& entry : test_data) {
    TemplateURLData data;
    data.SetURL(entry.url);
    TemplateURL url(data);
    EXPECT_EQ(entry.host, url.url_ref().GetHost(search_terms_data_));
    EXPECT_EQ(entry.path, url.url_ref().GetPath(search_terms_data_));
    EXPECT_EQ(entry.search_term_key,
              url.url_ref().GetSearchTermKey(search_terms_data_));
  }
}

TEST_F(TemplateURLTest, SearchTermKeyLocation) {
  struct TestData {
    const std::string url;
    const url::Parsed::ComponentType location;
    const std::string path;
    const std::string key;
    const std::string value_prefix;
    const std::string value_suffix;
  } test_data[] = {
      {"http://blah/{searchTerms}/", url::Parsed::PATH, "", "", "/", "/"},
      {"http://blah/{searchTerms}", url::Parsed::PATH, "", "", "/", ""},
      {"http://blah/begin/{searchTerms}/end", url::Parsed::PATH, "", "",
       "/begin/", "/end"},
      {"http://blah/?foo=bar&q={searchTerms}&b=x", url::Parsed::QUERY, "/", "q",
       "", ""},
      {"http://blah/?foo=bar#x={searchTerms}&b=x", url::Parsed::REF, "/", "x",
       "", ""},
      {"http://www.example.com/?q=chromium-{searchTerms}@chromium.org/info",
       url::Parsed::QUERY, "/", "q", "chromium-", "@chromium.org/info"},

      // searchTerms is a key, not a value, so this should result in an empty
      // value.
      {"http://blah/?foo=bar#x=012345678901234&a=b&{searchTerms}=x",
       url::Parsed::QUERY, "", "", "", ""},

      // Multiple search terms should result in empty values.
      {"http://blah/{searchTerms}?q={searchTerms}", url::Parsed::QUERY, "", "",
       "", ""},
      {"http://blah/{searchTerms}#x={searchTerms}", url::Parsed::QUERY, "", "",
       "", ""},
      {"http://blah/?q={searchTerms}#x={searchTerms}", url::Parsed::QUERY, "",
       "", "", ""},
  };

  for (const auto& entry : test_data) {
    TemplateURLData data;
    data.SetURL(entry.url);
    TemplateURL url(data);
    EXPECT_EQ(entry.location,
              url.url_ref().GetSearchTermKeyLocation(search_terms_data_));
    EXPECT_EQ(entry.path, url.url_ref().GetPath(search_terms_data_));
    EXPECT_EQ(entry.key, url.url_ref().GetSearchTermKey(search_terms_data_));
    EXPECT_EQ(entry.value_prefix,
              url.url_ref().GetSearchTermValuePrefix(search_terms_data_));
    EXPECT_EQ(entry.value_suffix,
              url.url_ref().GetSearchTermValueSuffix(search_terms_data_));
  }
}

TEST_F(TemplateURLTest, GoogleBaseSuggestURL) {
  struct Data {
    const char* const base_url;
    const char* const base_suggest_url;
  };
  static const auto data = std::to_array<Data>({
      {
          "http://google.com/",
          "http://google.com/complete/",
      },
      {
          "http://www.google.com/",
          "http://www.google.com/complete/",
      },
      {
          "http://www.google.co.uk/",
          "http://www.google.co.uk/complete/",
      },
      {
          "http://www.google.com.by/",
          "http://www.google.com.by/complete/",
      },
      {
          "http://google.com/intl/xx/",
          "http://google.com/complete/",
      },
  });

  for (size_t i = 0; i < std::size(data); ++i)
    CheckSuggestBaseURL(data[i].base_url, data[i].base_suggest_url);
}

TEST_F(TemplateURLTest, ParseParameterKnown) {
  std::string parsed_url("{searchTerms}");
  TemplateURLData data;
  data.SetURL(parsed_url);
  TemplateURL url(data);
  TemplateURLRef::Replacements replacements;
  EXPECT_TRUE(url.url_ref().ParseParameter(0, 12, &parsed_url, &replacements));
  EXPECT_EQ(std::string(), parsed_url);
  ASSERT_EQ(1U, replacements.size());
  EXPECT_EQ(0U, replacements[0].index);
  EXPECT_EQ(TemplateURLRef::SEARCH_TERMS, replacements[0].type);
}

TEST_F(TemplateURLTest, ParseParameterUnknown) {
  std::string parsed_url("{fhqwhgads}abc");
  TemplateURLData data;
  data.SetURL(parsed_url);
  TemplateURL url(data);
  TemplateURLRef::Replacements replacements;

  // By default, TemplateURLRef should not consider itself prepopulated.
  // Therefore we should not replace the unknown parameter.
  EXPECT_TRUE(url.url_ref().ParseParameter(0, 10, &parsed_url, &replacements));
  EXPECT_EQ("abc", parsed_url);
  EXPECT_TRUE(replacements.empty());

  // If the TemplateURLRef is prepopulated, we should remove unknown parameters.
  parsed_url = "{fhqwhgads}abc";
  data.prepopulate_id = 1;
  TemplateURL url2(data);
  url2.url_ref().ParseParameter(0, 10, &parsed_url, &replacements);
  EXPECT_TRUE(replacements.empty());
}

TEST_F(TemplateURLTest, ParseURLEmpty) {
  TemplateURL url((TemplateURLData()));
  TemplateURLRef::Replacements replacements;
  bool valid = false;
  EXPECT_EQ(std::string(), url.url_ref().ParseURL(std::string(), &replacements,
                                                  nullptr, &valid));
  EXPECT_TRUE(replacements.empty());
  EXPECT_TRUE(valid);
}

TEST_F(TemplateURLTest, ParseURLNoTemplateEnd) {
  TemplateURLData data;
  data.SetURL("{");
  TemplateURL url(data);
  TemplateURLRef::Replacements replacements;
  bool valid = false;
  EXPECT_EQ(std::string(),
            url.url_ref().ParseURL("{", &replacements, nullptr, &valid));
  EXPECT_TRUE(replacements.empty());
  EXPECT_FALSE(valid);
}

TEST_F(TemplateURLTest, ParseURLNoKnownParameters) {
  TemplateURLData data;
  data.SetURL("{}");
  TemplateURL url(data);
  TemplateURLRef::Replacements replacements;
  bool valid = false;

  EXPECT_EQ("", url.url_ref().ParseURL("{}", &replacements, nullptr, &valid));
  EXPECT_TRUE(valid);
  EXPECT_TRUE(replacements.empty());
}

TEST_F(TemplateURLTest, ParseURLTwoParameters) {
  TemplateURLData data;
  data.SetURL("{}{{%s}}");
  TemplateURL url(data);
  TemplateURLRef::Replacements replacements;
  bool valid = false;
  EXPECT_EQ("{}", url.url_ref().ParseURL("{{searchTerms}}", &replacements,
                                         nullptr, &valid));
  ASSERT_EQ(1U, replacements.size());
  EXPECT_EQ(1U, replacements[0].index);
  EXPECT_EQ(TemplateURLRef::SEARCH_TERMS, replacements[0].type);
  EXPECT_TRUE(valid);
}

TEST_F(TemplateURLTest, ParseURLNestedParameter) {
  TemplateURLData data;
  data.SetURL("{%s");
  TemplateURL url(data);
  TemplateURLRef::Replacements replacements;
  bool valid = false;
  EXPECT_EQ("{", url.url_ref().ParseURL("{{searchTerms}", &replacements,
                                        nullptr, &valid));
  ASSERT_EQ(1U, replacements.size());
  EXPECT_EQ(1U, replacements[0].index);
  EXPECT_EQ(TemplateURLRef::SEARCH_TERMS, replacements[0].type);
  EXPECT_TRUE(valid);
}

TEST_F(TemplateURLTest, SearchSourceId) {
  const std::string base_url_str("http://google.com/?");
  const std::string query_params_str("{google:sourceId}");
  const std::string full_url_str = base_url_str + query_params_str;
  search_terms_data_.set_google_base_url(base_url_str);

  TemplateURLData data;
  data.SetURL(full_url_str);
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_FALSE(url.url_ref().SupportsReplacement(search_terms_data_));
  TemplateURLRef::SearchTermsArgs search_terms_args;

  // Check that the URL is correct for the default `RequestSource::SEARCHBOX`.
  GURL result(
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_));
  ASSERT_TRUE(result.is_valid());
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  EXPECT_EQ("http://google.com/?sourceid=chrome-mobile&", result.spec());
#else
  EXPECT_EQ("http://google.com/?sourceid=chrome&", result.spec());
#endif
}

TEST_F(TemplateURLTest, SearchClient) {
  const std::string base_url_str("http://google.com/?");
  const std::string terms_str("{searchTerms}&{google:searchClient}");
  const std::string full_url_str = base_url_str + terms_str;
  search_terms_data_.set_google_base_url(base_url_str);

  TemplateURLData data;
  data.SetURL(full_url_str);
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  TemplateURLRef::SearchTermsArgs search_terms_args(u"foobar");

  // Check that the URL is correct when a client is not present.
  GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                               search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://google.com/?foobar&", result.spec());

  // Check that the URL is correct when a client is present.
  search_terms_data_.set_search_client("search_client");
  GURL result_2(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
  ASSERT_TRUE(result_2.is_valid());
  EXPECT_EQ("http://google.com/?foobar&client=search_client&", result_2.spec());
}

TEST_F(TemplateURLTest, SuggestClient) {
  const std::string base_url_str("http://google.com/?");
  const std::string query_params_str("client={google:suggestClient}");
  const std::string full_url_str = base_url_str + query_params_str;
  search_terms_data_.set_google_base_url(base_url_str);

  TemplateURLData data;
  data.SetURL(full_url_str);
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_FALSE(url.url_ref().SupportsReplacement(search_terms_data_));
  TemplateURLRef::SearchTermsArgs search_terms_args;

  // Check that the URL is correct for the default `RequestSource::SEARCHBOX`.
  GURL result(
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_));
  ASSERT_TRUE(result.is_valid());
#if BUILDFLAG(IS_ANDROID)
  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE) {
    EXPECT_EQ("http://google.com/?client=chrome", result.spec());
  } else {
    EXPECT_EQ("http://google.com/?client=chrome-omni", result.spec());
  }
#elif BUILDFLAG(IS_IOS)
  EXPECT_EQ("http://google.com/?client=chrome", result.spec());
#else
  EXPECT_EQ("http://google.com/?client=chrome-omni", result.spec());
#endif
}

TEST_F(TemplateURLTest, ComposeboxSuggestClient) {
  base::test::ScopedFeatureList features;
#if BUILDFLAG(IS_ANDROID)
  // Desktop Android uses the Desktop client, see
  // `ComposeboxSuggestClientOnDesktopAndroid`.
  base::android::device_info::set_is_desktop_for_testing(false);
  base::ScopedClosureRunner reset_is_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
#endif  // BUILDFLAG(IS_ANDROID)
  const std::string base_url_str("http://google.com/?");
  const std::string query_params_str("client={google:suggestClient}");
  const std::string full_url_str = base_url_str + query_params_str;
  search_terms_data_.set_google_base_url(base_url_str);

  TemplateURLData data;
  data.SetURL(full_url_str);
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_FALSE(url.url_ref().SupportsReplacement(search_terms_data_));
  TemplateURLRef::SearchTermsArgs search_terms_args;

  search_terms_args.request_source = RequestSource::COMPOSEBOX;
  // Check that the URL is correct for `RequestSource::COMPOSEBOX`.
  features.InitAndEnableFeature(omnibox::kComposeboxUsesChromeComposeClient);
  GURL result(
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_));
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  EXPECT_EQ("http://google.com/?client=chrome-mobile-aim", result.spec());
#else
  EXPECT_EQ("http://google.com/?client=chrome-compose", result.spec());
#endif
}

#if BUILDFLAG(IS_ANDROID)
// On Desktop Android, the composeboxes use the Desktop client.
TEST_F(TemplateURLTest, ComposeboxSuggestClientOnDesktopAndroid) {
  if (base::android::device_info::is_tv() ||
      base::android::device_info::is_automotive()) {
    // TV and automotive take precedence over desktop in
    // `ui::GetDeviceFormFactor()`.
    GTEST_SKIP() << "This test is not applicable to TV and automotive.";
  }
  base::android::device_info::set_is_desktop_for_testing(true);
  base::ScopedClosureRunner reset_is_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
  ASSERT_EQ(ui::DEVICE_FORM_FACTOR_DESKTOP, ui::GetDeviceFormFactor());

  base::test::ScopedFeatureList features(
      omnibox::kComposeboxUsesChromeComposeClient);
  const std::string base_url_str("http://google.com/?");
  search_terms_data_.set_google_base_url(base_url_str);

  TemplateURLData data;
  data.SetURL(base_url_str + "client={google:suggestClient}");
  TemplateURL url(data);
  ASSERT_TRUE(url.url_ref().IsValid(search_terms_data_));

  auto get_suggest_url =
      [&](metrics::OmniboxEventProto::PageClassification page_classification,
          const std::string& current_page_url) {
        TemplateURLRef::SearchTermsArgs search_terms_args;
        search_terms_args.request_source = RequestSource::COMPOSEBOX;
        search_terms_args.page_classification = page_classification;
        search_terms_args.current_page_url = current_page_url;
        return GURL(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                     search_terms_data_))
            .spec();
      };

  for (const auto page_classification :
       {metrics::OmniboxEventProto::NTP_COMPOSEBOX,
        metrics::OmniboxEventProto::NTP_COMPOSEBOX_PREFETCH,
        metrics::OmniboxEventProto::NTP_OMNIBOX_COMPOSEBOX,
        metrics::OmniboxEventProto::SRP_OMNIBOX_COMPOSEBOX,
        metrics::OmniboxEventProto::OTHER_OMNIBOX_COMPOSEBOX}) {
    EXPECT_EQ("http://google.com/?client=chrome-compose",
              get_suggest_url(page_classification, ""))
        << "page_classification: " << page_classification;
  }
  // Delayed context uploads from the NTP composebox still use "chrome-omni".
  EXPECT_EQ("http://google.com/?client=chrome-omni",
            get_suggest_url(metrics::OmniboxEventProto::NTP_COMPOSEBOX,
                            "https://example.com/"));
}

// On the other Android devices, the composeboxes use the mobile client.
TEST_F(TemplateURLTest, ComposeboxSuggestClientOnMobileAndroid) {
  base::android::device_info::set_is_desktop_for_testing(false);
  base::ScopedClosureRunner reset_is_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
  ASSERT_NE(ui::DEVICE_FORM_FACTOR_DESKTOP, ui::GetDeviceFormFactor());

  base::test::ScopedFeatureList features(
      omnibox::kComposeboxUsesChromeComposeClient);
  const std::string base_url_str("http://google.com/?");
  search_terms_data_.set_google_base_url(base_url_str);

  TemplateURLData data;
  data.SetURL(base_url_str + "client={google:suggestClient}");
  TemplateURL url(data);
  ASSERT_TRUE(url.url_ref().IsValid(search_terms_data_));

  auto get_suggest_url =
      [&](metrics::OmniboxEventProto::PageClassification page_classification,
          const std::string& current_page_url) {
        TemplateURLRef::SearchTermsArgs search_terms_args;
        search_terms_args.request_source = RequestSource::COMPOSEBOX;
        search_terms_args.page_classification = page_classification;
        search_terms_args.current_page_url = current_page_url;
        return GURL(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                     search_terms_data_))
            .spec();
      };

  for (const auto page_classification :
       {metrics::OmniboxEventProto::NTP_COMPOSEBOX,
        metrics::OmniboxEventProto::NTP_COMPOSEBOX_PREFETCH,
        metrics::OmniboxEventProto::NTP_OMNIBOX_COMPOSEBOX,
        metrics::OmniboxEventProto::SRP_OMNIBOX_COMPOSEBOX,
        metrics::OmniboxEventProto::OTHER_OMNIBOX_COMPOSEBOX}) {
    EXPECT_EQ("http://google.com/?client=chrome-mobile-aim",
              get_suggest_url(page_classification, ""))
        << "page_classification: " << page_classification;
  }
  // Delayed context uploads from the NTP composebox still use "chrome-omni".
  EXPECT_EQ("http://google.com/?client=chrome-omni",
            get_suggest_url(metrics::OmniboxEventProto::NTP_COMPOSEBOX,
                            "https://example.com/"));
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(TemplateURLTest, CoBrowseComposeboxSuggestClient) {
  base::test::ScopedFeatureList features;
  const std::string base_url_str("http://google.com/?");
  const std::string query_params_str("client={google:suggestClient}");
  const std::string full_url_str = base_url_str + query_params_str;
  search_terms_data_.set_google_base_url(base_url_str);

  TemplateURLData data;
  data.SetURL(full_url_str);
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_FALSE(url.url_ref().SupportsReplacement(search_terms_data_));
  TemplateURLRef::SearchTermsArgs search_terms_args;

  search_terms_args.request_source = RequestSource::COMPOSEBOX;
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::CO_BROWSING_COMPOSEBOX;
  // Check that the URL is correct for `RequestSource::COMPOSEBOX`.
  GURL result(
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_));
  EXPECT_EQ("http://google.com/?client=chrome-cobrowse-compose", result.spec());
}

TEST_F(TemplateURLTest, SuggestRequestIdentifier) {
  const std::string base_url_str("http://google.com/?");
  const std::string query_params_str("gs_ri={google:suggestRid}");
  const std::string full_url_str = base_url_str + query_params_str;
  search_terms_data_.set_google_base_url(base_url_str);

  TemplateURLData data;
  data.SetURL(full_url_str);
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_FALSE(url.url_ref().SupportsReplacement(search_terms_data_));
  TemplateURLRef::SearchTermsArgs search_terms_args;

  // Check that the URL is correct for the default `RequestSource::SEARCHBOX`.
  GURL result(
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_));
  ASSERT_TRUE(result.is_valid());
#if BUILDFLAG(IS_ANDROID)
  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE) {
    EXPECT_EQ("http://google.com/?gs_ri=chrome-mobile-ext-ansg", result.spec());
  } else {
    EXPECT_EQ("http://google.com/?gs_ri=chrome-ext-ansg", result.spec());
  }
#else
  EXPECT_EQ("http://google.com/?gs_ri=chrome-ext-ansg", result.spec());
#endif

  search_terms_args.request_source = RequestSource::COMPOSEBOX;
  // Check that the URL is correct for `RequestSource::COMPOSEBOX`.
  result = GURL(
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_));
  ASSERT_TRUE(result.is_valid());
  EXPECT_EQ("http://google.com/?gs_ri=", result.spec());
}

TEST_F(TemplateURLTest, ZeroSuggestCacheDuration) {
  const std::string base_url_str("http://google.com/?");
  const std::string query_params_str("{google:clientCacheTimeToLive}");
  const std::string full_url_str = base_url_str + query_params_str;
  search_terms_data_.set_google_base_url(base_url_str);
  TemplateURLData data;
  data.SetURL(full_url_str);
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_FALSE(url.url_ref().SupportsReplacement(search_terms_data_));

  {
    // 'ccttl' query param should not be present if no cache duration is given.
    TemplateURLRef::SearchTermsArgs search_terms_args;
    GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ("http://google.com/?", result.spec());
  }
  {
    // 'ccttl' query param should be present if a positive cache duration is
    // given.
    TemplateURLRef::SearchTermsArgs search_terms_args;
    search_terms_args.zero_suggest_cache_duration_sec = 300;
    GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ("http://google.com/?ccttl=300&", result.spec());
  }
  {
    // 'ccttl' query param shouldn't be present if a zero cache duration is
    // given.
    TemplateURLRef::SearchTermsArgs search_terms_args;
    search_terms_args.zero_suggest_cache_duration_sec = 0;
    GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ("http://google.com/?", result.spec());
  }
  {
    // 'ccttl' query param should not be present if the request is not a
    // zero-prefix request.
    TemplateURLRef::SearchTermsArgs search_terms_args(u"foo");
    search_terms_args.zero_suggest_cache_duration_sec = 300;
    GURL result(url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ("http://google.com/?", result.spec());
  }
}

TEST_F(TemplateURLTest, GetURLNoSuggestionsURL) {
  TemplateURLData data;
  data.SetURL("http://google.com/?q={searchTerms}");
  data.alternate_urls.push_back("http://google.com/alt?q={searchTerms}");
  data.alternate_urls.push_back("{google:baseURL}/alt/#q={searchTerms}");
  TemplateURL url(data);
  const std::vector<TemplateURLRef>& url_refs = url.url_refs();
  ASSERT_EQ(3U, url_refs.size());
  EXPECT_EQ("http://google.com/alt?q={searchTerms}", url_refs[0].GetURL());
  EXPECT_EQ("{google:baseURL}/alt/#q={searchTerms}", url_refs[1].GetURL());
  EXPECT_EQ("http://google.com/?q={searchTerms}", url_refs[2].GetURL());
}

TEST_F(TemplateURLTest, GetURLOnlyOneURL) {
  TemplateURLData data;
  data.SetURL("http://www.google.co.uk/");
  TemplateURL url(data);
  const std::vector<TemplateURLRef>& url_refs = url.url_refs();
  ASSERT_EQ(1U, url_refs.size());
  EXPECT_EQ("http://www.google.co.uk/", url_refs[0].GetURL());
}

TEST_F(TemplateURLTest, ExtractSearchTermsFromURL) {
  TemplateURLData data;
  data.SetURL("http://google.com/?q={searchTerms}");
  data.alternate_urls.push_back("http://google.com/alt/#q={searchTerms}");
  data.alternate_urls.push_back(
      "http://google.com/alt/?ext=foo&q={searchTerms}#ref=bar");
  TemplateURL url(data);
  std::u16string result;

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/?q=something"), search_terms_data_, &result));
  EXPECT_EQ(u"something", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/?q=something"), search_terms_data_, &result));
  EXPECT_EQ(u"something", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/?q=something"), search_terms_data_, &result));
  EXPECT_EQ(u"something", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/?q=something"), search_terms_data_, &result));
  EXPECT_EQ(u"something", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/alt/#q=something"),
      search_terms_data_, &result));
  EXPECT_EQ(u"something", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/alt/#q=something"), search_terms_data_, &result));
  EXPECT_EQ(u"something", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/alt/#q=something"), search_terms_data_, &result));
  EXPECT_EQ(u"something", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/alt/#q=something"), search_terms_data_, &result));
  EXPECT_EQ(u"something", result);

  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://google.ca/?q=something"), search_terms_data_, &result));
  EXPECT_EQ(std::u16string(), result);

  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://google.ca/?q=something&q=anything"),
      search_terms_data_, &result));
  EXPECT_EQ(std::u16string(), result);

  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/foo/?q=foo"), search_terms_data_, &result));
  EXPECT_EQ(std::u16string(), result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("https://google.com/?q=foo"), search_terms_data_, &result));
  EXPECT_EQ(u"foo", result);

  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com:8080/?q=foo"), search_terms_data_, &result));
  EXPECT_EQ(std::u16string(), result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/?q=1+2+3&b=456"), search_terms_data_, &result));
  EXPECT_EQ(u"1 2 3", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/alt/?q=123#q=456"),
      search_terms_data_, &result));
  EXPECT_EQ(u"456", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/alt/?a=012&q=123&b=456#f=789"),
      search_terms_data_, &result));
  EXPECT_EQ(u"123", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(GURL(
      "http://google.com/alt/?a=012&q=123&b=456#j=abc&q=789&h=def9"),
                                            search_terms_data_, &result));
  EXPECT_EQ(u"789", result);

  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/alt/?q="), search_terms_data_, &result));
  EXPECT_EQ(std::u16string(), result);

  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/alt/?#q="), search_terms_data_, &result));
  EXPECT_EQ(std::u16string(), result);

  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/alt/?q=#q="), search_terms_data_, &result));
  EXPECT_EQ(std::u16string(), result);

  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/alt/?q=123#q="), search_terms_data_, &result));
  EXPECT_EQ(std::u16string(), result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://google.com/alt/?q=#q=123"), search_terms_data_, &result));
  EXPECT_EQ(u"123", result);
}

TEST_F(TemplateURLTest, ExtractSearchTermsFromURLPath) {
  TemplateURLData data;
  data.SetURL("http://term-in-path.com/begin/{searchTerms}/end");
  TemplateURL url(data);
  std::u16string result;

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://term-in-path.com/begin/something/end"),
      search_terms_data_, &result));
  EXPECT_EQ(u"something", result);

  // "%20" must be converted to space.
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://term-in-path.com/begin/a%20b%20c/end"),
      search_terms_data_, &result));
  EXPECT_EQ(u"a b c", result);

  // Plus must not be converted to space.
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://term-in-path.com/begin/1+2+3/end"),
      search_terms_data_, &result));
  EXPECT_EQ(u"1+2+3", result);

  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://term-in-path.com/about"), search_terms_data_, &result));
  EXPECT_EQ(std::u16string(), result);

  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://term-in-path.com/begin"), search_terms_data_, &result));
  EXPECT_EQ(std::u16string(), result);

  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://term-in-path.com/end"), search_terms_data_, &result));
  EXPECT_EQ(std::u16string(), result);
}

// Checks that the ExtractSearchTermsFromURL function works correctly
// for urls containing non-latin characters in UTF8 encoding.
TEST_F(TemplateURLTest, ExtractSearchTermsFromUTF8URL) {
  TemplateURLData data;
  data.SetURL("http://utf-8.ru/?q={searchTerms}");
  data.alternate_urls.push_back("http://utf-8.ru/#q={searchTerms}");
  data.alternate_urls.push_back("http://utf-8.ru/path/{searchTerms}");
  TemplateURL url(data);
  std::u16string result;

  // Russian text encoded with UTF-8.
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://utf-8.ru/?q=%D0%97%D0%B4%D1%80%D0%B0%D0%B2%D1%81%D1%82"
           "%D0%B2%D1%83%D0%B9,+%D0%BC%D0%B8%D1%80!"),
      search_terms_data_, &result));
  EXPECT_EQ(
      u"\x0417\x0434\x0440\x0430\x0432\x0441\x0442\x0432\x0443\x0439, "
      u"\x043C\x0438\x0440!",
      result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://utf-8.ru/#q=%D0%B4%D0%B2%D0%B0+%D1%81%D0%BB%D0%BE%D0%B2"
           "%D0%B0"),
      search_terms_data_, &result));
  EXPECT_EQ(u"\x0434\x0432\x0430 \x0441\x043B\x043E\x0432\x0430", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://utf-8.ru/path/%D0%B1%D1%83%D0%BA%D0%B2%D1%8B%20%D0%90%20"
           "%D0%B8%20A"),
      search_terms_data_, &result));
  EXPECT_EQ(u"\x0431\x0443\x043A\x0432\x044B \x0410 \x0438 A", result);
}

// Checks that percent-encoded whitespace in search terms, like U+3000
// (IDEOGRAPHIC SPACE), is extracted as a regular space, while other characters
// that are unsafe to unescape stay escaped. https://crbug.com/40845587
TEST_F(TemplateURLTest, ExtractSearchTermsWithEscapedWhitespace) {
  TemplateURLData data;
  data.SetURL("http://www.example.com/?q={searchTerms}");
  data.alternate_urls.push_back("http://www.example.com/path/{searchTerms}");
  TemplateURL url(data);
  std::u16string result;

  // U+3000 (IDEOGRAPHIC SPACE), with uppercase and lowercase hex digits.
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/?q=a%E3%80%80b"), search_terms_data_,
      &result));
  EXPECT_EQ(u"a b", result);
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/?q=a%e3%80%80b"), search_terms_data_,
      &result));
  EXPECT_EQ(u"a b", result);

  // Japanese text with U+3000, as in the bug report.
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/?q=%E3%82%B0%E3%83%BC%E3%82%B0%E3%83%AB"
           "%E3%80%80%E6%A4%9C%E7%B4%A2"),
      search_terms_data_, &result));
  EXPECT_EQ(u"\x30B0\x30FC\x30B0\x30EB \x691C\x7D22", result);

  // U+00A0 (NO-BREAK SPACE) in the path.
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/path/a%C2%A0b"), search_terms_data_,
      &result));
  EXPECT_EQ(u"a b", result);

  // An escaped tab.
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/?q=a%09b"), search_terms_data_, &result));
  EXPECT_EQ(u"a b", result);

  // Characters that aren't whitespace stay escaped, like U+202E
  // (RIGHT-TO-LEFT OVERRIDE).
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/?q=a%E2%80%AEb"), search_terms_data_,
      &result));
  EXPECT_EQ(u"a%E2%80%AEb", result);

  // A literal "%E3%80%80" in the search terms is kept.
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/?q=%25E3%2580%2580"), search_terms_data_,
      &result));
  EXPECT_EQ(u"%E3%80%80", result);

  // The same with UTF-8 listed in the input encodings, in any case.
  for (const char* encoding : {"UTF-8", "utf-8"}) {
    SCOPED_TRACE(encoding);
    TemplateURLData utf8_data;
    utf8_data.SetURL("http://www.example.com/?q={searchTerms}");
    utf8_data.input_encodings.push_back(encoding);
    TemplateURL utf8_url(utf8_data);
    EXPECT_TRUE(utf8_url.ExtractSearchTermsFromURL(
        GURL("http://www.example.com/?q=a%E3%80%80b"), search_terms_data_,
        &result));
    EXPECT_EQ(u"a b", result);
  }

  // Other encodings can use the same bytes for other characters: in
  // windows-1251, "%C2%A0" is U+0412 followed by U+00A0. These aren't replaced.
  TemplateURLData windows_1251_data;
  windows_1251_data.SetURL("http://windows-1251.ru/?q={searchTerms}");
  windows_1251_data.input_encodings.push_back("windows-1251");
  TemplateURL windows_1251_url(windows_1251_data);
  EXPECT_TRUE(windows_1251_url.ExtractSearchTermsFromURL(
      GURL("http://windows-1251.ru/?q=%C2%A0%E4%E0"), search_terms_data_,
      &result));
  EXPECT_EQ(u"%C2%A0\x0434\x0430", result);
}

// Escaped whitespace stays escaped when the kill switch is disabled.
TEST_F(TemplateURLTest, ExtractSearchTermsWithEscapedWhitespaceDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      switches::kReplaceEscapedWhitespaceInSearchTerms);
  TemplateURLData data;
  data.SetURL("http://www.example.com/?q={searchTerms}");
  TemplateURL url(data);
  std::u16string result;
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/?q=a%E3%80%80b"), search_terms_data_,
      &result));
  EXPECT_EQ(u"a%E3%80%80b", result);
}

// Checks that the ExtractSearchTermsFromURL function works correctly
// for urls containing non-latin characters in non-UTF8 encoding.
TEST_F(TemplateURLTest, ExtractSearchTermsFromNonUTF8URL) {
  TemplateURLData data;
  data.SetURL("http://windows-1251.ru/?q={searchTerms}");
  data.alternate_urls.push_back("http://windows-1251.ru/#q={searchTerms}");
  data.alternate_urls.push_back("http://windows-1251.ru/path/{searchTerms}");
  data.input_encodings.push_back("windows-1251");
  TemplateURL url(data);
  std::u16string result;

  // Russian text encoded with Windows-1251.
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://windows-1251.ru/?q=%C7%E4%F0%E0%E2%F1%F2%E2%F3%E9%2C+"
           "%EC%E8%F0!"),
      search_terms_data_, &result));
  EXPECT_EQ(
      u"\x0417\x0434\x0440\x0430\x0432\x0441\x0442\x0432\x0443\x0439, "
      u"\x043C\x0438\x0440!",
      result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://windows-1251.ru/#q=%E4%E2%E0+%F1%EB%EE%E2%E0"),
      search_terms_data_, &result));
  EXPECT_EQ(u"\x0434\x0432\x0430 \x0441\x043B\x043E\x0432\x0430", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://windows-1251.ru/path/%E1%F3%EA%E2%FB%20%C0%20%E8%20A"),
      search_terms_data_, &result));
  EXPECT_EQ(u"\x0431\x0443\x043A\x0432\x044B \x0410 \x0438 A", result);
}

// Checks that the ExtractSearchTermsFromURL function strips constant
// prefix/suffix strings from the search terms param.
TEST_F(TemplateURLTest, ExtractSearchTermsWithPrefixAndSuffix) {
  TemplateURLData data;
  data.alternate_urls.push_back(
      "http://www.example.com/?q=chromium-{searchTerms}@chromium.org");
  data.alternate_urls.push_back(
      "http://www.example.com/chromium-{searchTerms}@chromium.org/info");
  TemplateURL url(data);
  std::u16string result;

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/?q=chromium-dev@chromium.org"),
      search_terms_data_, &result));
  EXPECT_EQ(u"dev", result);

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/chromium-dev@chromium.org/info"),
      search_terms_data_, &result));
  EXPECT_EQ(u"dev", result);

  // Don't match if the prefix and suffix aren't there.
  EXPECT_FALSE(url.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/?q=invalid"), search_terms_data_, &result));

  // Don't match if the prefix and suffix overlap.
  TemplateURLData data_with_overlap;
  data.alternate_urls.push_back(
      "http://www.example.com/?q=goo{searchTerms}oogle");
  TemplateURL url_with_overlap(data);
  EXPECT_FALSE(url_with_overlap.ExtractSearchTermsFromURL(
      GURL("http://www.example.com/?q=google"), search_terms_data_, &result));
}

TEST_F(TemplateURLTest, ReplaceSearchTermsInURL) {
  TemplateURLData data;
  data.SetURL("http://google.com/?q={searchTerms}");
  data.alternate_urls.push_back("http://google.com/alt/#q={searchTerms}");
  data.alternate_urls.push_back(
      "http://google.com/alt/?ext=foo&q={searchTerms}#ref=bar");
  TemplateURL url(data);
  TemplateURLRef::SearchTermsArgs search_terms(u"Bob Morane");
  GURL result;

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com/?q=something"), search_terms,
      search_terms_data_, &result));
  EXPECT_EQ(GURL("http://google.com/?q=Bob+Morane"), result);

  result = GURL("http://should.not.change.com");
  EXPECT_FALSE(url.ReplaceSearchTermsInURL(
      GURL("http://google.ca/?q=something"), search_terms,
      search_terms_data_, &result));
  EXPECT_EQ(GURL("http://should.not.change.com"), result);

  EXPECT_FALSE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com/foo/?q=foo"), search_terms,
      search_terms_data_, &result));

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("https://google.com/?q=foo"), search_terms,
      search_terms_data_, &result));
  EXPECT_EQ(GURL("https://google.com/?q=Bob+Morane"), result);

  EXPECT_FALSE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com:8080/?q=foo"), search_terms,
      search_terms_data_, &result));

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com/?q=1+2+3&b=456"), search_terms,
      search_terms_data_, &result));
  EXPECT_EQ(GURL("http://google.com/?q=Bob+Morane&b=456"), result);

  // Note: Spaces in REF parameters are not escaped. See TryEncoding() in
  // template_url.cc for details.
  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com/alt/?q=123#q=456"), search_terms,
      search_terms_data_, &result));
  EXPECT_EQ(GURL("http://google.com/alt/?q=123#q=Bob+Morane"), result);

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com/alt/?a=012&q=123&b=456#f=789"), search_terms,
      search_terms_data_, &result));
  EXPECT_EQ(GURL("http://google.com/alt/?a=012&q=Bob+Morane&b=456#f=789"),
            result);

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com/alt/?a=012&q=123&b=456#j=abc&q=789&h=def9"),
      search_terms, search_terms_data_, &result));
  EXPECT_EQ(GURL("http://google.com/alt/?a=012&q=123&b=456"
                 "#j=abc&q=Bob+Morane&h=def9"), result);

  EXPECT_FALSE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com/alt/?q="), search_terms,
      search_terms_data_, &result));

  EXPECT_FALSE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com/alt/?#q="), search_terms,
      search_terms_data_, &result));

  EXPECT_FALSE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com/alt/?q=#q="), search_terms,
      search_terms_data_, &result));

  EXPECT_FALSE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com/alt/?q=123#q="), search_terms,
      search_terms_data_, &result));

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://google.com/alt/?q=#q=123"), search_terms,
      search_terms_data_, &result));
  EXPECT_EQ(GURL("http://google.com/alt/?q=#q=Bob+Morane"), result);
}

TEST_F(TemplateURLTest, ReplaceSearchTermsInURLPath) {
  TemplateURLData data;
  data.SetURL("http://term-in-path.com/begin/{searchTerms}/end");
  TemplateURL url(data);
  TemplateURLRef::SearchTermsArgs search_terms(u"Bob Morane");
  GURL result;

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://term-in-path.com/begin/something/end"), search_terms,
      search_terms_data_, &result));
  EXPECT_EQ(GURL("http://term-in-path.com/begin/Bob%20Morane/end"), result);

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://term-in-path.com/begin/1%202%203/end"), search_terms,
      search_terms_data_, &result));
  EXPECT_EQ(GURL("http://term-in-path.com/begin/Bob%20Morane/end"), result);

  result = GURL("http://should.not.change.com");
  EXPECT_FALSE(url.ReplaceSearchTermsInURL(
      GURL("http://term-in-path.com/about"), search_terms,
      search_terms_data_, &result));
  EXPECT_EQ(GURL("http://should.not.change.com"), result);
}

// Checks that the ReplaceSearchTermsInURL function works correctly
// for search terms containing non-latin characters for a search engine
// using UTF-8 input encoding.
TEST_F(TemplateURLTest, ReplaceSearchTermsInUTF8URL) {
  TemplateURLData data;
  data.SetURL("http://utf-8.ru/?q={searchTerms}");
  data.alternate_urls.push_back("http://utf-8.ru/#q={searchTerms}");
  data.alternate_urls.push_back("http://utf-8.ru/path/{searchTerms}");
  TemplateURL url(data);

  // Russian text which will be encoded with UTF-8.
  TemplateURLRef::SearchTermsArgs search_terms(
      u"\x0442\x0435\x043A\x0441\x0442");
  GURL result;

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://utf-8.ru/?q=a+b"), search_terms, search_terms_data_,
      &result));
  EXPECT_EQ(GURL("http://utf-8.ru/?q=%D1%82%D0%B5%D0%BA%D1%81%D1%82"),
            result);

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://utf-8.ru/#q=a+b"), search_terms, search_terms_data_,
      &result));
  EXPECT_EQ(GURL("http://utf-8.ru/#q=%D1%82%D0%B5%D0%BA%D1%81%D1%82"),
            result);

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://utf-8.ru/path/a%20b"), search_terms, search_terms_data_,
      &result));
  EXPECT_EQ(GURL("http://utf-8.ru/path/%D1%82%D0%B5%D0%BA%D1%81%D1%82"),
            result);
}

// Checks that the ReplaceSearchTermsInURL function works correctly
// for search terms containing non-latin characters for a search engine
// using non UTF-8 input encoding.
TEST_F(TemplateURLTest, ReplaceSearchTermsInNonUTF8URL) {
  TemplateURLData data;
  data.SetURL("http://windows-1251.ru/?q={searchTerms}");
  data.alternate_urls.push_back("http://windows-1251.ru/#q={searchTerms}");
  data.alternate_urls.push_back("http://windows-1251.ru/path/{searchTerms}");
  data.input_encodings.push_back("windows-1251");
  TemplateURL url(data);

  // Russian text which will be encoded with Windows-1251.
  TemplateURLRef::SearchTermsArgs search_terms(
      u"\x0442\x0435\x043A\x0441\x0442");
  GURL result;

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://windows-1251.ru/?q=a+b"), search_terms, search_terms_data_,
      &result));
  EXPECT_EQ(GURL("http://windows-1251.ru/?q=%F2%E5%EA%F1%F2"),
            result);

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://windows-1251.ru/#q=a+b"), search_terms, search_terms_data_,
      &result));
  EXPECT_EQ(GURL("http://windows-1251.ru/#q=%F2%E5%EA%F1%F2"),
            result);

  EXPECT_TRUE(url.ReplaceSearchTermsInURL(
      GURL("http://windows-1251.ru/path/a%20b"), search_terms,
      search_terms_data_, &result));
  EXPECT_EQ(GURL("http://windows-1251.ru/path/%F2%E5%EA%F1%F2"),
            result);
}

// Test the |additional_query_params| field of SearchTermsArgs.
TEST_F(TemplateURLTest, SuggestQueryParams) {
  TemplateURLData data;
  // Pick a URL with replacements before, during, and after the query, to ensure
  // we don't goof up any of them.
  data.SetURL("{google:baseURL}search?q={searchTerms}"
      "#{google:originalQueryForSuggestion}x");
  TemplateURL url(data);

  // Baseline: no |additional_query_params| field.
  TemplateURLRef::SearchTermsArgs search_terms(u"abc");
  search_terms.original_query = u"def";
  search_terms.accepted_suggestion = 0;
  EXPECT_EQ("http://www.google.com/search?q=abc#oq=def&x",
            url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));

  // Set the |additional_query_params|.
  search_terms.additional_query_params = "pq=xyz";
  EXPECT_EQ("http://www.google.com/search?pq=xyz&q=abc#oq=def&x",
            url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));

  // Add |append_extra_query_params_from_command_line| into the mix, and ensure
  // it works.
  search_terms.append_extra_query_params_from_command_line = true;
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kExtraSearchQueryParams, "a=b");
  EXPECT_EQ("http://www.google.com/search?a=b&pq=xyz&q=abc#oq=def&x",
            url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
}

// Test the |search_terms.append_extra_query_params_from_command_line| field of
// SearchTermsArgs.
TEST_F(TemplateURLTest, ExtraQueryParams) {
  TemplateURLData data;
  // Pick a URL with replacements before, during, and after the query, to ensure
  // we don't goof up any of them.
  data.SetURL("{google:baseURL}search?q={searchTerms}"
      "#{google:originalQueryForSuggestion}x");
  TemplateURL url(data);

  // Baseline: no command-line args, no
  // |search_terms.append_extra_query_params_from_command_line| flag.
  TemplateURLRef::SearchTermsArgs search_terms(u"abc");
  search_terms.original_query = u"def";
  search_terms.accepted_suggestion = 0;
  EXPECT_EQ("http://www.google.com/search?q=abc#oq=def&x",
            url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));

  // Set the flag.  Since there are no command-line args, this should have no
  // effect.
  search_terms.append_extra_query_params_from_command_line = true;
  EXPECT_EQ("http://www.google.com/search?q=abc#oq=def&x",
            url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));

  // Now append the command-line arg.  This should be inserted into the query.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kExtraSearchQueryParams, "a=b");
  EXPECT_EQ("http://www.google.com/search?a=b&q=abc#oq=def&x",
            url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));

  // Turn off the flag.  Now the command-line arg should be ignored again.
  search_terms.append_extra_query_params_from_command_line = false;
  EXPECT_EQ("http://www.google.com/search?q=abc#oq=def&x",
            url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
}

// Tests that kTruncateSearchUrlOq truncates the length of the "oq"
// parameter value.
TEST_F(TemplateURLTest, TruncateSearchUrlOq) {
  TemplateURLData data;
  data.SetURL(
      "{google:baseURL}search?q={searchTerms}&"
      "{google:originalQueryForSuggestion}");
  TemplateURL url(data);

  std::u16string long_query(2500, u'a');
  TemplateURLRef::SearchTermsArgs search_terms(long_query);
  search_terms.original_query = long_query;
  search_terms.accepted_suggestion = 0;

  // 1. When feature is disabled, the full original query is preserved in oq.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(omnibox::kTruncateSearchUrlOq);
    EXPECT_EQ(
        "http://www.google.com/search?q=" + std::string(2500, 'a') +
            "&oq=" + std::string(2500, 'a') + "&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_FALSE(search_terms.is_oq_truncated.has_value());
  }

  // 2. By default, feature is enabled with default param (1024), and oq is
  // truncated to 1024 chars.
  {
    EXPECT_EQ(
        "http://www.google.com/search?q=" + std::string(2500, 'a') +
            "&oq=" + std::string(1024, 'a') + "&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(true));

    // A query shorter than 1024 chars is not truncated.
    std::u16string short_query = u"short";
    search_terms.search_terms = short_query;
    search_terms.original_query = short_query;
    EXPECT_EQ(
        "http://www.google.com/search?q=short&oq=short&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(false));
  }

  // 3. When feature is enabled with custom param length.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kTruncateSearchUrlOq,
        {{"truncate_search_url_oq_length", "10"}});

    std::u16string query_15 = u"abcdefghijklmno";
    search_terms.search_terms = query_15;
    search_terms.original_query = query_15;
    EXPECT_EQ(
        "http://www.google.com/search?q=abcdefghijklmno&oq=abcdefghij&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(true));

    std::u16string query_3 = u"abc";
    search_terms.search_terms = query_3;
    search_terms.original_query = query_3;
    EXPECT_EQ(
        "http://www.google.com/search?q=abc&oq=abc&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(false));
  }

  // 4. When feature is enabled with custom param length of 0.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kTruncateSearchUrlOq,
        {{"truncate_search_url_oq_length", "0"}});

    std::u16string query_3 = u"abc";
    search_terms.search_terms = query_3;
    search_terms.original_query = query_3;
    EXPECT_EQ(
        "http://www.google.com/search?q=abc&oq=&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(true));
  }

  // 5. Multi-byte UTF-8 and percent-encoded characters are not cut
  // mid-sequence.
  {
    // A 4-byte UTF-8 emoji character U+1F600 (\U0001F600) encodes to
    // "%F0%9F%98%80" (12 chars). With prefix "a", encoded string length is 13.
    const std::u16string emoji_query = u"a\U0001F600";
    search_terms.search_terms = emoji_query;
    search_terms.original_query = emoji_query;

    // Lengths 1 through 12 should avoid leaving an incomplete escape sequence
    // or an incomplete multi-byte UTF-8 sequence, all safely truncating to "a".
    for (int length : {1, 2, 3, 4, 7, 10, 12}) {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlOq,
          {{"truncate_search_url_oq_length", base::NumberToString(length)}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a%F0%9F%98%80&oq=a&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(true));
    }

    // Length 13 keeps the complete emoji.
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlOq,
          {{"truncate_search_url_oq_length", "13"}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a%F0%9F%98%80&oq=a%F0%9F%98%80&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(false));
    }

    // A query with a percent character that escapes to "%25".
    // "abc%d" encodes to "abc%25d" (length 7).
    const std::u16string percent_query = u"abc%d";
    search_terms.search_terms = percent_query;
    search_terms.original_query = percent_query;

    // Truncating at lengths 4 or 5 should not leave an incomplete "%" or "%2".
    for (int length : {4, 5}) {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlOq,
          {{"truncate_search_url_oq_length", base::NumberToString(length)}});
      EXPECT_EQ(
          "http://www.google.com/search?q=abc%25d&oq=abc&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(true));
    }

    // Truncating at length 6 keeps "%25".
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlOq,
          {{"truncate_search_url_oq_length", "6"}});
      EXPECT_EQ(
          "http://www.google.com/search?q=abc%25d&oq=abc%25&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(true));
    }

    // A 2-byte UTF-8 sequence: "café" ('é' encodes to "%C3%A9", 6 chars).
    // Total encoded length is 9.
    const std::u16string two_byte_query = u"caf\u00E9";
    search_terms.search_terms = two_byte_query;
    search_terms.original_query = two_byte_query;
    for (int length : {4, 5, 6, 7, 8}) {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlOq,
          {{"truncate_search_url_oq_length", base::NumberToString(length)}});
      EXPECT_EQ(
          "http://www.google.com/search?q=caf%C3%A9&oq=caf&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(true));
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlOq,
          {{"truncate_search_url_oq_length", "9"}});
      EXPECT_EQ(
          "http://www.google.com/search?q=caf%C3%A9&oq=caf%C3%A9&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(false));
    }

    // A 3-byte UTF-8 sequence: "a\u4E16" (CJK '世' encodes to "%E4%B8%96", 9
    // chars). Length 10 in total.
    const std::u16string three_byte_query = u"a\u4E16";
    search_terms.search_terms = three_byte_query;
    search_terms.original_query = three_byte_query;
    for (int length : {2, 3, 4, 5, 6, 7, 8, 9}) {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlOq,
          {{"truncate_search_url_oq_length", base::NumberToString(length)}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a%E4%B8%96&oq=a&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(true));
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlOq,
          {{"truncate_search_url_oq_length", "10"}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a%E4%B8%96&oq=a%E4%B8%96&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(false));
    }

    // Escaped ASCII character '&' encodes to "%26" (values < 0x80).
    // "a&b" encodes to "a%26b" (5 chars).
    const std::u16string ascii_escape_query = u"a&b";
    search_terms.search_terms = ascii_escape_query;
    search_terms.original_query = ascii_escape_query;
    for (int length : {2, 3}) {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlOq,
          {{"truncate_search_url_oq_length", base::NumberToString(length)}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a%26b&oq=a&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(true));
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlOq,
          {{"truncate_search_url_oq_length", "4"}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a%26b&oq=a%26&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(true));
    }
  }

  // 6. When feature is enabled with negative param length (-1), truncation is
  // disabled.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kTruncateSearchUrlOq,
        {{"truncate_search_url_oq_length", "-1"}});
    search_terms.search_terms = long_query;
    search_terms.original_query = long_query;
    EXPECT_EQ(
        "http://www.google.com/search?q=" + std::string(2500, 'a') +
            "&oq=" + std::string(2500, 'a') + "&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(false));
  }

  // 7. Output flag is reset when template URL lacks original query parameter.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(omnibox::kTruncateSearchUrlOq);
    TemplateURLData no_oq_data;
    no_oq_data.SetURL("{google:baseURL}search?q={searchTerms}");
    TemplateURL no_oq_url(no_oq_data);

    search_terms.search_terms = long_query;
    search_terms.original_query = long_query;
    url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_);
    EXPECT_TRUE(search_terms.is_oq_truncated.has_value());

    // Replacing against a URL without oq resets is_oq_truncated.
    no_oq_url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_);
    EXPECT_FALSE(search_terms.is_oq_truncated.has_value());
  }
}

// Tests that kTruncateSearchUrlQ truncates the length of the "q"
// parameter value on Google search URLs and records whether it was truncated.
TEST_F(TemplateURLTest, TruncateSearchUrlQ) {
  TemplateURLData data;
  data.SetURL(
      "{google:baseURL}search?q={searchTerms}&"
      "{google:originalQueryForSuggestion}");
  TemplateURL url(data);

  std::u16string long_query(55000, u'a');
  TemplateURLRef::SearchTermsArgs search_terms(long_query);
  search_terms.original_query = long_query;
  search_terms.accepted_suggestion = 0;

  // 1. When feature is disabled, the full search terms are preserved in q.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(omnibox::kTruncateSearchUrlQ);
    EXPECT_EQ(
        "http://www.google.com/search?q=" + std::string(55000, 'a') +
            "&oq=" + std::string(1024, 'a') + "&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_FALSE(search_terms.is_q_truncated.has_value());
  }

  // 2. By default, feature is enabled with default param (52224), and q is
  // truncated to 52224 chars.
  {
    EXPECT_EQ(
        "http://www.google.com/search?q=" + std::string(52224, 'a') +
            "&oq=" + std::string(1024, 'a') + "&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));

    // A query shorter than 52224 chars is not truncated.
    std::u16string short_query = u"short";
    search_terms.search_terms = short_query;
    search_terms.original_query = short_query;
    EXPECT_EQ(
        "http://www.google.com/search?q=short&oq=short&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(false));
  }

  // 3. When feature is enabled with custom param length.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kTruncateSearchUrlQ, {{"truncate_search_url_q_length", "10"}});

    std::u16string query_15 = u"abcdefghijklmno";
    search_terms.search_terms = query_15;
    search_terms.original_query = query_15;
    EXPECT_EQ(
        "http://www.google.com/search?q=abcdefghij&oq=abcdefghijklmno&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));

    std::u16string query_3 = u"abc";
    search_terms.search_terms = query_3;
    search_terms.original_query = query_3;
    EXPECT_EQ(
        "http://www.google.com/search?q=abc&oq=abc&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(false));
  }

  // 4. When feature is enabled with custom param length of 0.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kTruncateSearchUrlQ, {{"truncate_search_url_q_length", "0"}});

    std::u16string query_3 = u"abc";
    search_terms.search_terms = query_3;
    search_terms.original_query = query_3;
    EXPECT_EQ(
        "http://www.google.com/search?q=&oq=abc&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));
  }

  // 5. Multi-byte UTF-8 and percent-encoded characters are not cut
  // mid-sequence.
  {
    // A 4-byte UTF-8 emoji character U+1F600 (\U0001F600) encodes to
    // "%F0%9F%98%80" (12 chars). With prefix "a", encoded string length is 13.
    const std::u16string emoji_query = u"a\U0001F600";
    search_terms.search_terms = emoji_query;
    search_terms.original_query = emoji_query;

    // Lengths 1 through 12 should avoid leaving an incomplete escape sequence
    // or an incomplete multi-byte UTF-8 sequence, all safely truncating to "a".
    for (int length : {1, 2, 3, 4, 7, 10, 12}) {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlQ,
          {{"truncate_search_url_q_length", base::NumberToString(length)}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a&oq=a%F0%9F%98%80&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));
    }

    // Length 13 keeps the complete emoji.
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlQ,
          {{"truncate_search_url_q_length", "13"}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a%F0%9F%98%80&oq=a%F0%9F%98%80&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(false));
    }

    // A query with a percent character that escapes to "%25".
    // "abc%d" encodes to "abc%25d" (length 7).
    const std::u16string percent_query = u"abc%d";
    search_terms.search_terms = percent_query;
    search_terms.original_query = percent_query;

    // Truncating at lengths 4 or 5 should not leave an incomplete "%" or "%2".
    for (int length : {4, 5}) {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlQ,
          {{"truncate_search_url_q_length", base::NumberToString(length)}});
      EXPECT_EQ(
          "http://www.google.com/search?q=abc&oq=abc%25d&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));
    }

    // Truncating at length 6 keeps "%25".
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlQ,
          {{"truncate_search_url_q_length", "6"}});
      EXPECT_EQ(
          "http://www.google.com/search?q=abc%25&oq=abc%25d&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));
    }

    // A 2-byte UTF-8 sequence: "café" ('é' encodes to "%C3%A9", 6 chars).
    // Total encoded length is 9.
    const std::u16string two_byte_query = u"caf\u00E9";
    search_terms.search_terms = two_byte_query;
    search_terms.original_query = two_byte_query;
    for (int length : {4, 5, 6, 7, 8}) {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlQ,
          {{"truncate_search_url_q_length", base::NumberToString(length)}});
      EXPECT_EQ(
          "http://www.google.com/search?q=caf&oq=caf%C3%A9&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlQ,
          {{"truncate_search_url_q_length", "9"}});
      EXPECT_EQ(
          "http://www.google.com/search?q=caf%C3%A9&oq=caf%C3%A9&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(false));
    }

    // A 3-byte UTF-8 sequence: "a\u4E16" (CJK '世' encodes to "%E4%B8%96", 9
    // chars). Length 10 in total.
    const std::u16string three_byte_query = u"a\u4E16";
    search_terms.search_terms = three_byte_query;
    search_terms.original_query = three_byte_query;
    for (int length : {2, 3, 4, 5, 6, 7, 8, 9}) {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlQ,
          {{"truncate_search_url_q_length", base::NumberToString(length)}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a&oq=a%E4%B8%96&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlQ,
          {{"truncate_search_url_q_length", "10"}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a%E4%B8%96&oq=a%E4%B8%96&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(false));
    }

    // Escaped ASCII character '&' encodes to "%26" (values < 0x80).
    // "a&b" encodes to "a%26b" (5 chars).
    const std::u16string ascii_escape_query = u"a&b";
    search_terms.search_terms = ascii_escape_query;
    search_terms.original_query = ascii_escape_query;
    for (int length : {2, 3}) {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlQ,
          {{"truncate_search_url_q_length", base::NumberToString(length)}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a&oq=a%26b&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          omnibox::kTruncateSearchUrlQ,
          {{"truncate_search_url_q_length", "4"}});
      EXPECT_EQ(
          "http://www.google.com/search?q=a%26&oq=a%26b&",
          url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
      EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));
    }
  }

  // 6. When both kTruncateSearchUrlQ and kTruncateSearchUrlOq are
  // enabled.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{omnibox::kTruncateSearchUrlQ,
          {{"truncate_search_url_q_length", "5"}}},
         {omnibox::kTruncateSearchUrlOq,
          {{"truncate_search_url_oq_length", "10"}}}},
        {});
    std::u16string query_15 = u"abcdefghijklmno";
    search_terms.search_terms = query_15;
    search_terms.original_query = query_15;
    EXPECT_EQ(
        "http://www.google.com/search?q=abcde&oq=abcdefghij&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));
    EXPECT_EQ(search_terms.is_oq_truncated, std::optional<bool>(true));
  }

  // 7. Truncation is limited to Google search URLs only.
  {
    TemplateURLData non_google_data;
    non_google_data.SetURL("http://www.bing.com/search?q={searchTerms}");
    TemplateURL non_google_url(non_google_data);

    search_terms.search_terms = long_query;
    search_terms.original_query = long_query;
    EXPECT_EQ("http://www.bing.com/search?q=" + std::string(55000, 'a'),
              non_google_url.url_ref().ReplaceSearchTerms(search_terms,
                                                          search_terms_data_));
    EXPECT_FALSE(search_terms.is_q_truncated.has_value());
  }

  // 8. Google search URL with hardcoded google domain is also truncated.
  {
    TemplateURLData hardcoded_google_data;
    hardcoded_google_data.SetURL(
        "https://www.google.com/search?q={searchTerms}");
    TemplateURL hardcoded_google_url(hardcoded_google_data);

    search_terms.search_terms = long_query;
    search_terms.original_query = long_query;
    EXPECT_EQ("https://www.google.com/search?q=" + std::string(52224, 'a'),
              hardcoded_google_url.url_ref().ReplaceSearchTerms(
                  search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));
  }

  // 9. When feature is enabled with negative param length (-1), truncation is
  // disabled.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kTruncateSearchUrlQ, {{"truncate_search_url_q_length", "-1"}});

    search_terms.search_terms = long_query;
    search_terms.original_query = long_query;
    EXPECT_EQ(
        "http://www.google.com/search?q=" + std::string(55000, 'a') +
            "&oq=" + std::string(1024, 'a') + "&",
        url.url_ref().ReplaceSearchTerms(search_terms, search_terms_data_));
    EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(false));
  }

  // 10. Google search URL with country-code TLD is also truncated.
  {
    TemplateURLData cctld_data;
    cctld_data.SetURL("https://www.google.co.uk/search?q={searchTerms}");
    TemplateURL cctld_url(cctld_data);

    search_terms.search_terms = long_query;
    search_terms.original_query = long_query;
    EXPECT_EQ("https://www.google.co.uk/search?q=" + std::string(52224, 'a'),
              cctld_url.url_ref().ReplaceSearchTerms(search_terms,
                                                     search_terms_data_));
    EXPECT_EQ(search_terms.is_q_truncated, std::optional<bool>(true));
  }
}

// Tests replacing pageClassification.
TEST_F(TemplateURLTest, ReplacePageClassification) {
  TemplateURLData data;
  data.input_encodings.push_back("UTF-8");
  data.SetURL("{google:baseURL}?{google:pageClassification}q={searchTerms}");
  TemplateURL url(data);
  EXPECT_TRUE(url.url_ref().IsValid(search_terms_data_));
  ASSERT_TRUE(url.url_ref().SupportsReplacement(search_terms_data_));
  TemplateURLRef::SearchTermsArgs search_terms_args(u"foo");

  std::string result = url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                        search_terms_data_);
  EXPECT_EQ("http://www.google.com/?q=foo", result);

  search_terms_args.page_classification = metrics::OmniboxEventProto::NTP;
  result = url.url_ref().ReplaceSearchTerms(search_terms_args,
                                            search_terms_data_);
  EXPECT_EQ("http://www.google.com/?pgcl=1&q=foo", result);

  search_terms_args.page_classification =
      metrics::OmniboxEventProto::HOME_PAGE;
  result = url.url_ref().ReplaceSearchTerms(search_terms_args,
                                            search_terms_data_);
  EXPECT_EQ("http://www.google.com/?pgcl=3&q=foo", result);
}

// Test the IsSearchURL function.
TEST_F(TemplateURLTest, IsSearchURL) {
  TemplateURLData data;
  data.SetURL("http://bar/search?q={searchTerms}");
  data.new_tab_url = "http://bar/newtab";
  data.alternate_urls.push_back("http://bar/?q={searchTerms}");
  data.alternate_urls.push_back("http://bar/#q={searchTerms}");
  data.alternate_urls.push_back("http://bar/search#q{searchTerms}");
  data.alternate_urls.push_back("http://bar/webhp#q={searchTerms}");
  TemplateURL search_provider(data);

  struct UrlData {
    const char* const url;
    bool result;
  };
  const auto url_data = std::to_array<UrlData>({
      {
          "http://bar/search?q=foo&oq=foo",
          true,
      },
      {
          "http://bar/?q=foo&oq=foo",
          true,
      },
      {
          "http://bar/#output=search&q=foo&oq=foo",
          true,
      },
      {
          "http://bar/webhp#q=foo&oq=foo",
          true,
      },
      {
          "http://bar/#q=foo&oq=foo",
          true,
      },
      {
          "http://bar/?ext=foo&q=foo#ref=bar",
          true,
      },
      {
          "http://bar/url?url=http://www.foo.com/&q=foo#ref=bar",
          false,
      },
      {
          "http://bar/",
          false,
      },
      {
          "http://foo/",
          false,
      },
      {
          "http://bar/newtab",
          false,
      },
  });

  for (size_t i = 0; i < std::size(url_data); ++i) {
    EXPECT_EQ(url_data[i].result,
              search_provider.IsSearchURL(GURL(url_data[i].url),
                                          search_terms_data_));
  }
}

TEST_F(TemplateURLTest, SearchboxVersionIncludedForAnswers) {
  TemplateURLData data;
  search_terms_data_.set_google_base_url("http://bar/");
  data.SetURL("http://bar/search?q={searchTerms}&{google:searchVersion}xssi=t");

  TemplateURL url(data);
  TemplateURLRef::SearchTermsArgs search_terms_args(u"foo");
  std::string result = url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                        search_terms_data_);
  EXPECT_EQ("http://bar/search?q=foo&gs_rn=42&xssi=t", result);
}

TEST_F(TemplateURLTest, SessionToken) {
  TemplateURLData data;
  search_terms_data_.set_google_base_url("http://bar/");
  data.SetURL("http://bar/search?q={searchTerms}&{google:sessionToken}xssi=t");

  TemplateURL url(data);
  TemplateURLRef::SearchTermsArgs search_terms_args(u"foo");
  search_terms_args.session_token = "SESSIONTOKENGOESHERE";
  std::string result = url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                        search_terms_data_);
  EXPECT_EQ("http://bar/search?q=foo&psi=SESSIONTOKENGOESHERE&xssi=t", result);

  TemplateURL url2(data);
  search_terms_args.session_token = "";
  result = url.url_ref().ReplaceSearchTerms(search_terms_args,
                                            search_terms_data_);
  EXPECT_EQ("http://bar/search?q=foo&xssi=t", result);
}

TEST_F(TemplateURLTest, ContextualSearchParameters) {
  TemplateURLData data;
  search_terms_data_.set_google_base_url("http://bar/");
  data.SetURL("http://bar/_/contextualsearch?"
              "{google:contextualSearchVersion}"
              "{google:contextualSearchContextData}");

  TemplateURL url(data);
  TemplateURLRef::SearchTermsArgs search_terms_args(u"foo");
  std::string result = url.url_ref().ReplaceSearchTerms(search_terms_args,
                                                        search_terms_data_);
  EXPECT_EQ("http://bar/_/contextualsearch?", result);

  // Test the current common case, which uses no home country or previous
  // event.
  TemplateURLRef::SearchTermsArgs::ContextualSearchParams params(
      2, 1, std::string(), 0, 0, false, std::string(), std::string(),
      std::string(), std::string(), false, false);
  search_terms_args.contextual_search_params = params;
  result = url.url_ref().ReplaceSearchTerms(search_terms_args,
                                            search_terms_data_);
  EXPECT_EQ(
      "http://bar/_/contextualsearch?"
      "ctxs=2&"
      "ctxsl_coca=1",
      result);

  // Test the home country and non-zero event data case.
  search_terms_args.contextual_search_params =
      TemplateURLRef::SearchTermsArgs::ContextualSearchParams(
          2, 2, "CH", 1657713458, 5, false, std::string(), std::string(),
          std::string(), std::string(), false, false);
  result =
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_);

  EXPECT_EQ(
      "http://bar/_/contextualsearch?"
      "ctxs=2&"
      "ctxsl_coca=2&"
      "ctxs_hc=CH&"
      "ctxsl_pid=1657713458&"
      "ctxsl_per=5",
      result);

  // Test exact-search.
  search_terms_args.contextual_search_params =
      TemplateURLRef::SearchTermsArgs::ContextualSearchParams(
          2, 1, std::string(), 0, 0, true, std::string(), std::string(),
          std::string(), std::string(), false, false);
  result =
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_);
  // Find our param.
  size_t found_pos = result.find("ctxsl_exact=1");
  EXPECT_NE(found_pos, std::string::npos);

  // Test source and target languages.
  search_terms_args.contextual_search_params =
      TemplateURLRef::SearchTermsArgs::ContextualSearchParams(
          2, 1, std::string(), 0, 0, true, "es", "de", std::string(),
          std::string(), false, false);
  result =
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_);
  // Find our params.
  size_t source_pos = result.find("tlitesl=es");
  EXPECT_NE(source_pos, std::string::npos);
  size_t target_pos = result.find("tlitetl=de");
  EXPECT_NE(target_pos, std::string::npos);

  // Test fluent languages.
  search_terms_args.contextual_search_params =
      TemplateURLRef::SearchTermsArgs::ContextualSearchParams(
          2, 1, std::string(), 0, 0, true, std::string(), std::string(),
          "es,de", std::string(), false, false);
  result =
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_);
  // Find our param.  These may actually be URL encoded.
  size_t fluent_pos = result.find("&ctxs_fls=es,de");
  EXPECT_NE(fluent_pos, std::string::npos);

  // Test Related Searches.
  search_terms_args.contextual_search_params =
      TemplateURLRef::SearchTermsArgs::ContextualSearchParams(
          2, 1, std::string(), 0, 0, true, std::string(), std::string(),
          std::string(), "1RbCu", false, false);
  result =
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_);
  // Find our param.
  size_t ctxsl_rs_pos = result.find("&ctxsl_rs=1RbCu");
  EXPECT_NE(ctxsl_rs_pos, std::string::npos);

  // Test apply language hint.
  search_terms_args.contextual_search_params =
      TemplateURLRef::SearchTermsArgs::ContextualSearchParams(
          2, 1, std::string(), 0, 0, true, std::string(), std::string(),
          std::string(), std::string(), true, false);
  result =
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_);
  // Find our param.
  size_t ctxsl_applylh = result.find("&ctxsl_applylh=1");
  EXPECT_NE(ctxsl_applylh, std::string::npos);

  // Test use_snippet_as_subtitle.
  search_terms_args.contextual_search_params =
      TemplateURLRef::SearchTermsArgs::ContextualSearchParams(
          2, 1, std::string(), 0, 0, true, std::string(), std::string(),
          std::string(), std::string(), false, true);
  result =
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_);
  size_t ctxs_usas = result.find("&ctxs_usas=1");
  EXPECT_NE(ctxs_usas, std::string::npos);
}

TEST_F(TemplateURLTest, GenerateKeyword) {
  ASSERT_EQ(u"foo", TemplateURL::GenerateKeyword(GURL("http://foo")));
  ASSERT_EQ(u"foo.", TemplateURL::GenerateKeyword(GURL("http://foo.")));
  // www. should be stripped for a public hostname but not a private/intranet
  // hostname.
  ASSERT_EQ(u"google.com",
            TemplateURL::GenerateKeyword(GURL("http://www.google.com")));
  ASSERT_EQ(u"www.foo", TemplateURL::GenerateKeyword(GURL("http://www.foo")));
  // Make sure we don't get a trailing '/'.
  ASSERT_EQ(u"blah", TemplateURL::GenerateKeyword(GURL("http://blah/")));
  // Don't generate the empty string.
  ASSERT_EQ(u"www.", TemplateURL::GenerateKeyword(GURL("http://www.")));
  ASSERT_EQ(u"абв", TemplateURL::GenerateKeyword(GURL("http://xn--80acd")));

  // Generated keywords must always be in lowercase, because TemplateURLs always
  // converts keywords to lowercase in its constructor and TemplateURLService
  // stores TemplateURLs in maps using keyword as key.
  EXPECT_TRUE(IsLowerCase(TemplateURL::GenerateKeyword(GURL("http://BLAH/"))));
  EXPECT_TRUE(IsLowerCase(
      TemplateURL::GenerateKeyword(GURL("http://embeddedhtml.-head-/"))));
}

TEST_F(TemplateURLTest, KeepSearchTermsInURL) {
  search_terms_data_.set_google_base_url("http://bar/");

  TemplateURLData data;
  data.SetURL("http://bar/search?q={searchTerms}&{google:sessionToken}xssi=t");
  data.search_intent_params = {"gs_ssp", "si"};
  TemplateURL turl(data);

  TemplateURLRef::SearchTermsArgs search_terms_args(u"FOO");
  search_terms_args.session_token = "SESSIONTOKEN";

  {
    // Optionally keeps non-empty search intent params.
    search_terms_args.additional_query_params = "gs_ssp=GS_SSP";
    std::string original_search_url = turl.url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data_);
    EXPECT_EQ("http://bar/search?gs_ssp=GS_SSP&q=FOO&psi=SESSIONTOKEN&xssi=t",
              original_search_url);

    GURL canonical_search_url;
    EXPECT_TRUE(turl.KeepSearchTermsInURL(
        GURL(original_search_url), search_terms_data_,
        /*keep_search_intent_params=*/true, /*normalize_search_terms=*/true,
        &canonical_search_url));
    EXPECT_EQ("http://bar/search?gs_ssp=GS_SSP&q=foo&xssi=t",
              canonical_search_url);

    EXPECT_TRUE(turl.KeepSearchTermsInURL(
        GURL(original_search_url), search_terms_data_,
        /*keep_search_intent_params=*/false, /*normalize_search_terms=*/true,
        &canonical_search_url));
    EXPECT_EQ("http://bar/search?q=foo&xssi=t", canonical_search_url);
  }
  {
    // Optionally keeps empty search intent params.
    search_terms_args.additional_query_params = "gs_ssp=";
    std::string original_search_url = turl.url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data_);
    EXPECT_EQ("http://bar/search?gs_ssp=&q=FOO&psi=SESSIONTOKEN&xssi=t",
              original_search_url);

    GURL canonical_search_url;
    EXPECT_TRUE(turl.KeepSearchTermsInURL(
        GURL(original_search_url), search_terms_data_,
        /*keep_search_intent_params=*/true, /*normalize_search_terms=*/true,
        &canonical_search_url));
    EXPECT_EQ("http://bar/search?gs_ssp=&q=foo&xssi=t", canonical_search_url);

    EXPECT_TRUE(turl.KeepSearchTermsInURL(
        GURL(original_search_url), search_terms_data_,
        /*keep_search_intent_params=*/false, /*normalize_search_terms=*/true,
        &canonical_search_url));
    EXPECT_EQ("http://bar/search?q=foo&xssi=t", canonical_search_url);
  }
  {
    // Discards params besides search terms and optionally search intent params.
    search_terms_args.additional_query_params = "wiz=baz&gs_ssp=GS_SSP";
    std::string original_search_url = turl.url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data_);
    EXPECT_EQ(
        "http://bar/search?wiz=baz&gs_ssp=GS_SSP&q=FOO&psi=SESSIONTOKEN&xssi=t",
        original_search_url);

    GURL canonical_search_url;
    EXPECT_TRUE(turl.KeepSearchTermsInURL(
        GURL(original_search_url), search_terms_data_,
        /*keep_search_intent_params=*/true, /*normalize_search_terms=*/true,
        &canonical_search_url));
    EXPECT_EQ("http://bar/search?gs_ssp=GS_SSP&q=foo&xssi=t",
              canonical_search_url);

    EXPECT_TRUE(turl.KeepSearchTermsInURL(
        GURL(original_search_url), search_terms_data_,
        /*keep_search_intent_params=*/false, /*normalize_search_terms=*/true,
        &canonical_search_url));
    EXPECT_EQ("http://bar/search?q=foo&xssi=t", canonical_search_url);
  }
  {
    // Optionally keeps multiple search intent params.
    search_terms_args.additional_query_params = "si=SI&gs_ssp=GS_SSP";
    std::string original_search_url = turl.url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data_);
    EXPECT_EQ(
        "http://bar/search?si=SI&gs_ssp=GS_SSP&q=FOO&psi=SESSIONTOKEN&xssi=t",
        original_search_url);

    GURL canonical_search_url;
    EXPECT_TRUE(turl.KeepSearchTermsInURL(
        GURL(original_search_url), search_terms_data_,
        /*keep_search_intent_params=*/true, /*normalize_search_terms=*/true,
        &canonical_search_url));
    EXPECT_EQ("http://bar/search?si=SI&gs_ssp=GS_SSP&q=foo&xssi=t",
              canonical_search_url);

    EXPECT_TRUE(turl.KeepSearchTermsInURL(
        GURL(original_search_url), search_terms_data_,
        /*keep_search_intent_params=*/false, /*normalize_search_terms=*/true,
        &canonical_search_url));
    EXPECT_EQ("http://bar/search?q=foo&xssi=t", canonical_search_url);
  }
  {
    // Search terms extraction, normalized or not.
    search_terms_args.additional_query_params = "gs_ssp=GS_SSP";
    std::string original_search_url = turl.url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data_);
    EXPECT_EQ("http://bar/search?gs_ssp=GS_SSP&q=FOO&psi=SESSIONTOKEN&xssi=t",
              original_search_url);

    GURL canonical_search_url;
    std::u16string search_terms;
    EXPECT_TRUE(turl.KeepSearchTermsInURL(
        GURL(original_search_url), search_terms_data_,
        /*keep_search_intent_params=*/false, /*normalize_search_terms=*/true,
        &canonical_search_url, &search_terms));
    EXPECT_EQ("http://bar/search?q=foo&xssi=t", canonical_search_url);
    EXPECT_EQ(u"foo", search_terms);

    EXPECT_TRUE(turl.KeepSearchTermsInURL(
        GURL(original_search_url), search_terms_data_,
        /*keep_search_intent_params=*/false, /*normalize_search_terms=*/false,
        &canonical_search_url, &search_terms));
    EXPECT_EQ("http://bar/search?q=FOO&xssi=t", canonical_search_url);
    EXPECT_EQ(u"FOO", search_terms);
  }
}

TEST_F(TemplateURLTest, GenerateSearchURL) {
  struct GenerateSearchURLCase {
    const char* test_name;
    const char* url;
    const char* expected;
  } generate_url_cases[] = {
    { "invalid URL", "foo{searchTerms}", "" },
    { "URL with no replacements", "http://foo/", "http://foo/" },
    { "basic functionality", "http://foo/{searchTerms}",
      "http://foo/blah.blah.blah.blah.blah" }
  };

  for (const auto& generate_url_case : generate_url_cases) {
    TemplateURLData data;
    data.SetURL(generate_url_case.url);
    TemplateURL t_url(data);
    EXPECT_EQ(t_url.GenerateSearchURL(search_terms_data_).spec(),
              generate_url_case.expected)
        << generate_url_case.test_name << " failed.";
  }
}

TEST_F(TemplateURLTest, GenerateURL_WithSuggestPath) {
  TemplateURLData data;
  data.suggestions_url = "https://foo/{google:suggestPath}?q={searchTerms}";

  SearchTermsData search_terms_data;
  TemplateURLRef::SearchTermsArgs search_terms_args(u"user query");

  {
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::SuggestPathClientConfig>
        scoped_config;
    base::test::ScopedFeatureList features;
    features.InitAndDisableFeature(
        omnibox_feature_configs::SuggestPathClientConfig::
            kUseShortSuggestPathV1);
    scoped_config.Reset();

    TemplateURL turl(data);
    std::string result_url = turl.suggestions_url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data);
    EXPECT_EQ("https://foo/search?q=user+query", result_url);
  }

  {
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::SuggestPathClientConfig>
        scoped_config;
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(
        omnibox_feature_configs::SuggestPathClientConfig::
            kUseShortSuggestPathV1);
    scoped_config.Reset();

    TemplateURL turl(data);
    std::string result_url = turl.suggestions_url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data);
    EXPECT_EQ("https://foo/s?q=user+query", result_url);
  }
}

// Regression test for crbug.com/509932193.
// Verifies that structural placeholders can be parsed even when FeatureList is
// not yet initialized.
TEST_F(TemplateURLTest, SupportsReplacement_NoFeatureList) {
  // Use ScopedFeatureList to ensure we restore the original state.
  base::test::ScopedFeatureList scoped_feature_list;

  // Clear the global FeatureList and FieldTrialList.
  scoped_feature_list.InitWithNullFeatureAndFieldTrialLists();

  // Reset the early feature access tracker to ensure a clean state.
  base::FeatureList::ResetEarlyFeatureAccessTrackerForTesting();

  // This is what happens in the browser process to prevent early access.
  base::FeatureList::FailOnFeatureAccessWithoutFeatureList();

  TemplateURLData data;
  data.suggestions_url = "https://foo/{google:suggestPath}?q={searchTerms}";
  TemplateURL turl(data);

  // This should NOT crash.
  EXPECT_TRUE(
      turl.suggestions_url_ref().SupportsReplacement(search_terms_data_));

  // Cleanup: Reset EarlyFeatureAccessTracker. ScopedFeatureList will restore
  // the previous FeatureList instance in its destructor.
  base::FeatureList::ResetEarlyFeatureAccessTrackerForTesting();
}

TEST_F(TemplateURLTest, GenerateURL_WithSuggestPathAndClientParam) {
  TemplateURLData data;
  data.suggestions_url =
      "https://foo/"
      "{google:suggestPath}?q={searchTerms}&client={google:suggestClient}";

  SearchTermsData search_terms_data;
  TemplateURLRef::SearchTermsArgs search_terms_args(u"user query");
  search_terms_args.request_source = SearchTermsData::RequestSource::SEARCHBOX;
  const std::string expected_client =
      TemplateURL::GetSuggestionClient(search_terms_args);

  {
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::SuggestPathClientConfig>
        scoped_config;
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(
        omnibox_feature_configs::SuggestPathClientConfig::
            kUseShortSuggestPathV1);
    scoped_config.Reset();

    TemplateURL turl(data);
    std::string result_url = turl.suggestions_url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data);
    EXPECT_EQ(base::StringPrintf("https://foo/s?q=user+query&client=%s",
                                 expected_client),
              result_url);
  }

  {
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::SuggestPathClientConfig>
        scoped_config;
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeatureWithParameters(
        omnibox_feature_configs::SuggestPathClientConfig::
            kUseShortSuggestPathV1,
        {{"OmniboxSuggestPathClient",
          base::StringPrintf("test-client,%s", expected_client)}});
    scoped_config.Reset();

    TemplateURL turl(data);
    std::string result_url = turl.suggestions_url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data);
    EXPECT_EQ(base::StringPrintf("https://foo/s?q=user+query&client=%s",
                                 expected_client),
              result_url);
  }

  {
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::SuggestPathClientConfig>
        scoped_config;
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeatureWithParameters(
        omnibox_feature_configs::SuggestPathClientConfig::
            kUseShortSuggestPathV1,
        {{"OmniboxSuggestPathClient", "test-client"}});
    scoped_config.Reset();

    TemplateURL turl(data);
    std::string result_url = turl.suggestions_url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data);
    EXPECT_EQ(base::StringPrintf("https://foo/search?q=user+query&client=%s",
                                 expected_client),
              result_url);
  }

  {
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::SuggestPathClientConfig>
        scoped_config;
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeatureWithParameters(
        omnibox_feature_configs::SuggestPathClientConfig::
            kUseShortSuggestPathV1,
        {{"OmniboxSuggestPathClient", ""}});
    scoped_config.Reset();

    TemplateURL turl(data);
    std::string result_url = turl.suggestions_url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data);
    EXPECT_EQ(base::StringPrintf("https://foo/s?q=user+query&client=%s",
                                 expected_client),
              result_url);
  }

  {
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::SuggestPathClientConfig>
        scoped_config;
    base::test::ScopedFeatureList features;
    features.InitAndDisableFeature(
        omnibox_feature_configs::SuggestPathClientConfig::
            kUseShortSuggestPathV1);
    scoped_config.Reset();

    TemplateURL turl(data);
    std::string result_url = turl.suggestions_url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data);
    EXPECT_EQ(base::StringPrintf("https://foo/search?q=user+query&client=%s",
                                 expected_client),
              result_url);
  }
}

TEST_F(TemplateURLTest, GenerateURL_NoRegulatoryExtensions) {
  TemplateURLData data;
  data.SetURL("https://search?q={searchTerms}");
  data.suggestions_url = "https://suggest?q={searchTerms}";

  const char* expected_search_url = "https://search/?q=user+query";
  const char* expected_suggest_url = "https://suggest/?q=";

  {
    TemplateURL t_url(data);
    EXPECT_EQ(t_url.GenerateSearchURL(search_terms_data_, u"user query").spec(),
              expected_search_url);

    EXPECT_EQ(t_url.GenerateSuggestionURL(search_terms_data_).spec(),
              expected_suggest_url);
  }

  {
    data.regulatory_origin = RegulatoryExtensionType::kAndroidEEA;
    TemplateURL t_url(data);

    EXPECT_EQ(t_url.GenerateSearchURL(search_terms_data_, u"user query").spec(),
              expected_search_url);

    EXPECT_EQ(t_url.GenerateSuggestionURL(search_terms_data_).spec(),
              expected_suggest_url);
  }
}

TEST_F(TemplateURLTest, GenerateURL_WithEmptyRegulatoryExtensions) {
  TemplateURLData::RegulatoryExtension default_ext{
      .variant = RegulatoryExtensionType::kDefault,
  };
  TemplateURLData::RegulatoryExtension android_eea_ext{
      .variant = RegulatoryExtensionType::kAndroidEEA,
  };
  TemplateURLData data;
  data.SetURL("https://search?q={searchTerms}");
  data.suggestions_url = "https://suggest?q={searchTerms}";
  data.regulatory_extensions.emplace(RegulatoryExtensionType::kDefault,
                                     &default_ext);
  data.regulatory_extensions.emplace(RegulatoryExtensionType::kAndroidEEA,
                                     &android_eea_ext);

  const char* expected_search_url = "https://search/?q=user+query";
  const char* expected_suggest_url = "https://suggest/?q=";

  {
    TemplateURL t_url(data);
    EXPECT_EQ(t_url.GenerateSearchURL(search_terms_data_, u"user query").spec(),
              expected_search_url);

    EXPECT_EQ(t_url.GenerateSuggestionURL(search_terms_data_).spec(),
              expected_suggest_url);
  }

  {
    data.regulatory_origin = RegulatoryExtensionType::kAndroidEEA;
    TemplateURL t_url(data);

    EXPECT_EQ(t_url.GenerateSearchURL(search_terms_data_, u"user query").spec(),
              expected_search_url);

    EXPECT_EQ(t_url.GenerateSuggestionURL(search_terms_data_).spec(),
              expected_suggest_url);
  }
}

TEST_F(TemplateURLTest, GenerateURL_WithFullRegulatoryExtensions) {
  TemplateURLData::RegulatoryExtension default_ext{
      .variant = RegulatoryExtensionType::kDefault,
      .search_params = "default_search_param=123",
      .suggest_params = "default_suggest_param=456"};
  TemplateURLData::RegulatoryExtension android_eea_ext{
      .variant = RegulatoryExtensionType::kAndroidEEA,
      .search_params = "eea_search_param=abc",
      .suggest_params = "eea_suggest_param=def"};

  TemplateURLData data;
  data.SetURL("https://search?q={searchTerms}");
  data.suggestions_url = "https://suggest?q={searchTerms}";
  data.regulatory_extensions.emplace(RegulatoryExtensionType::kDefault,
                                     &default_ext);
  data.regulatory_extensions.emplace(RegulatoryExtensionType::kAndroidEEA,
                                     &android_eea_ext);

  {
    TemplateURL t_url(data);
    const char* expected_search_url =
        "https://search/?q=user+query&default_search_param=123";
    const char* expected_suggest_url =
        "https://suggest/?q=&default_suggest_param=456";

    EXPECT_EQ(t_url.GenerateSearchURL(search_terms_data_, u"user query").spec(),
              expected_search_url);

    EXPECT_EQ(t_url.GenerateSuggestionURL(search_terms_data_).spec(),
              expected_suggest_url);

    // Ensure ReplaceSearchTerms is performing necessary transformations.
    TemplateURLRef t_search = t_url.url_ref();
    TemplateURLRef t_suggest = t_url.suggestions_url_ref();

    EXPECT_EQ(t_search.ReplaceSearchTerms(
                  TemplateURLRef::SearchTermsArgs(u"user query"), {}, nullptr),
              expected_search_url);
    EXPECT_EQ(t_suggest.ReplaceSearchTerms({}, {}, nullptr),
              expected_suggest_url);
  }

  {
    data.regulatory_origin = RegulatoryExtensionType::kAndroidEEA;
    TemplateURL t_url(data);
    const char* expected_search_url =
        "https://search/?q=user+query&eea_search_param=abc";
    const char* expected_suggest_url =
        "https://suggest/?q=&eea_suggest_param=def";

    EXPECT_EQ(t_url.GenerateSearchURL(search_terms_data_, u"user query").spec(),
              expected_search_url);

    EXPECT_EQ(t_url.GenerateSuggestionURL(search_terms_data_).spec(),
              expected_suggest_url);

    // Ensure ReplaceSearchTerms is performing necessary transformations.
    TemplateURLRef t_search = t_url.url_ref();
    TemplateURLRef t_suggest = t_url.suggestions_url_ref();

    EXPECT_EQ(t_search.ReplaceSearchTerms(
                  TemplateURLRef::SearchTermsArgs(u"user query"), {}, nullptr),
              expected_search_url);

    EXPECT_EQ(t_suggest.ReplaceSearchTerms({}, {}, nullptr),
              expected_suggest_url);
  }
}

TEST_F(TemplateURLTest,
       ReplaceSearchTerms_NoRegulatoryExpansionForUnsupportedUrls) {
  TemplateURLData::RegulatoryExtension default_ext{
      .variant = RegulatoryExtensionType::kDefault,
      .search_params = "default_search_param=123",
      .suggest_params = "default_suggest_param=456"};
  TemplateURLData::RegulatoryExtension android_eea_ext{
      .variant = RegulatoryExtensionType::kAndroidEEA,
      .search_params = "eea_search_param=abc",
      .suggest_params = "eea_suggest_param=def"};

  TemplateURLData data;
  data.image_url = "https://image?q={searchTerms}";
  data.image_translate_url = "https://translate?q={searchTerms}";
  data.new_tab_url = "https://newtab/";
  data.contextual_search_url = "https://search/";
  data.regulatory_extensions.emplace(RegulatoryExtensionType::kDefault,
                                     &default_ext);
  data.regulatory_extensions.emplace(RegulatoryExtensionType::kAndroidEEA,
                                     &android_eea_ext);

  const char* expected_image_url = "https://image/?q=";
  const char* expected_translate_url = "https://translate/?q=";
  const char* expected_newtab_url = "https://newtab/";
  const char* expected_search_url = "https://search/";

  {
    TemplateURL t_url(data);

    base::HistogramTester histogram_tester;
    histogram_tester.ExpectTotalCount(
        "Omnibox.TemplateUrl.RegulatoryExtension.SearchVariant", 0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.TemplateUrl.RegulatoryExtension.SuggestVariant", 0);

    EXPECT_EQ(t_url.image_url_ref().ReplaceSearchTerms({}, {}, nullptr),
              expected_image_url);
    EXPECT_EQ(
        t_url.image_translate_url_ref().ReplaceSearchTerms({}, {}, nullptr),
        expected_translate_url);
    EXPECT_EQ(t_url.new_tab_url_ref().ReplaceSearchTerms({}, {}, nullptr),
              expected_newtab_url);
    EXPECT_EQ(
        t_url.contextual_search_url_ref().ReplaceSearchTerms({}, {}, nullptr),
        expected_search_url);
  }

  {
    data.regulatory_origin = RegulatoryExtensionType::kAndroidEEA;
    TemplateURL t_url(data);

    base::HistogramTester histogram_tester;
    histogram_tester.ExpectTotalCount(
        "Omnibox.TemplateUrl.RegulatoryExtension.SearchVariant", 0);
    histogram_tester.ExpectTotalCount(
        "Omnibox.TemplateUrl.RegulatoryExtension.SuggestVariant", 0);

    EXPECT_EQ(t_url.image_url_ref().ReplaceSearchTerms({}, {}, nullptr),
              expected_image_url);
    EXPECT_EQ(
        t_url.image_translate_url_ref().ReplaceSearchTerms({}, {}, nullptr),
        expected_translate_url);
    EXPECT_EQ(t_url.new_tab_url_ref().ReplaceSearchTerms({}, {}, nullptr),
              expected_newtab_url);
    EXPECT_EQ(
        t_url.contextual_search_url_ref().ReplaceSearchTerms({}, {}, nullptr),
        expected_search_url);
  }
}

TEST_F(TemplateURLTest, GenerateURL_RegulatoryExtensionVariantHistograms) {
  TemplateURLData data;
  data.SetURL("https://search?q={searchTerms}");
  data.suggestions_url = "https://suggest?q={searchTerms}";

  {
    TemplateURL t_url(data);
    {
      base::HistogramTester histogram_tester;
      t_url.GenerateSearchURL(search_terms_data_, u"");
      histogram_tester.ExpectTotalCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SearchVariant", 1);
      histogram_tester.ExpectBucketCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SearchVariant",
          RegulatoryExtensionType::kDefault, 1);
      histogram_tester.ExpectTotalCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SuggestVariant", 0);
    }

    {
      base::HistogramTester histogram_tester;
      t_url.GenerateSuggestionURL(search_terms_data_);
      histogram_tester.ExpectTotalCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SuggestVariant", 1);
      histogram_tester.ExpectBucketCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SuggestVariant",
          RegulatoryExtensionType::kDefault, 1);
      histogram_tester.ExpectTotalCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SearchVariant", 0);
    }
  }

  {
    data.regulatory_origin = RegulatoryExtensionType::kAndroidEEA;
    TemplateURL t_url(data);

    {
      base::HistogramTester histogram_tester;
      t_url.GenerateSearchURL(search_terms_data_, u"");
      histogram_tester.ExpectTotalCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SearchVariant", 1);
      histogram_tester.ExpectBucketCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SearchVariant",
          RegulatoryExtensionType::kAndroidEEA, 1);
      histogram_tester.ExpectTotalCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SuggestVariant", 0);
    }

    {
      base::HistogramTester histogram_tester;
      t_url.GenerateSuggestionURL(search_terms_data_);
      histogram_tester.ExpectTotalCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SuggestVariant", 1);
      histogram_tester.ExpectBucketCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SuggestVariant",
          RegulatoryExtensionType::kAndroidEEA, 1);
      histogram_tester.ExpectTotalCount(
          "Omnibox.TemplateUrl.RegulatoryExtension.SearchVariant", 0);
    }
  }
}

TEST_F(TemplateURLTest, GenerateSuggestionURL) {
  struct GenerateSuggestionURLCase {
    const char* test_name;
    const char* url;
    const char* expected;
  } generate_url_cases[] = {
      {"invalid URL", "foo{searchTerms}", ""},
      {"URL with no replacements", "http://foo/", "http://foo/"},
      {"basic functionality", "http://foo/{searchTerms}", "http://foo/"}};

  for (const auto& generate_url_case : generate_url_cases) {
    TemplateURLData data;
    data.suggestions_url = generate_url_case.url;
    TemplateURL t_url(data);
    EXPECT_EQ(t_url.GenerateSuggestionURL(search_terms_data_).spec(),
              generate_url_case.expected)
        << generate_url_case.test_name << " failed.";
  }
}

TEST_F(TemplateURLTest, PrefetchQueryParameters) {
  TemplateURLData data;
  search_terms_data_.set_google_base_url("http://bar/");
  data.SetURL("http://bar/search?q={searchTerms}&{google:prefetchQuery}xssi=t");

  TemplateURL url(data);
  TemplateURLRef::SearchTermsArgs search_terms_args(u"foo");
  search_terms_args.prefetch_query = "full query text";
  search_terms_args.prefetch_query_type = "2338";
  std::string result =
      url.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_);
  EXPECT_EQ("http://bar/search?q=foo&pfq=full%20query%20text&qha=2338&xssi=t",
            result);

  TemplateURL url2(data);
  search_terms_args.prefetch_query.clear();
  search_terms_args.prefetch_query_type.clear();
  result =
      url2.url_ref().ReplaceSearchTerms(search_terms_args, search_terms_data_);
  EXPECT_EQ("http://bar/search?q=foo&xssi=t", result);
}

// Tests that TemplateURL works correctly after changing the Google base URL
// and invalidating cached values.
TEST_F(TemplateURLTest, InvalidateCachedValues) {
  TemplateURLData data;
  data.SetURL("{google:baseURL}search?q={searchTerms}");
  data.suggestions_url = "{google:baseSuggestURL}search?q={searchTerms}";
  data.image_url = "{google:baseURL}searchbyimage/upload";
  data.image_translate_url = "{google:baseURL}searchbyimage/upload?translate";
  data.new_tab_url = "{google:baseURL}_/chrome/newtab";
  data.contextual_search_url = "{google:baseURL}_/contextualsearch";
  data.alternate_urls.push_back("{google:baseURL}s#q={searchTerms}");
  TemplateURL url(data);
  TemplateURLRef::SearchTermsArgs search_terms_args(u"X");
  std::u16string search_terms;

  EXPECT_TRUE(url.HasGoogleBaseURLs(search_terms_data_));
  EXPECT_EQ("http://www.google.com/search?q=X",
            url.url_ref().ReplaceSearchTerms(search_terms_args,
                                             search_terms_data_));
  EXPECT_EQ("http://www.google.com/s#q=X",
            url.url_refs()[0].ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
  EXPECT_EQ("http://www.google.com/search?q=X",
            url.url_refs()[1].ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
  EXPECT_EQ("http://www.google.com/complete/search?q=X",
            url.suggestions_url_ref().ReplaceSearchTerms(search_terms_args,
                                                         search_terms_data_));
  EXPECT_EQ("http://www.google.com/searchbyimage/upload",
            url.image_url_ref().ReplaceSearchTerms(search_terms_args,
                                                   search_terms_data_));
  EXPECT_EQ("http://www.google.com/searchbyimage/upload?translate",
            url.image_translate_url_ref().ReplaceSearchTerms(
                search_terms_args, search_terms_data_));
  EXPECT_EQ("http://www.google.com/_/chrome/newtab",
            url.new_tab_url_ref().ReplaceSearchTerms(search_terms_args,
                                                     search_terms_data_));
  EXPECT_EQ("http://www.google.com/_/contextualsearch",
            url.contextual_search_url_ref().ReplaceSearchTerms(
                search_terms_args, search_terms_data_));

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.google.com/search?q=Y+Z"),
      search_terms_data_, &search_terms));
  EXPECT_EQ(u"Y Z", search_terms);
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("http://www.google.com/s#q=123"),
      search_terms_data_, &search_terms));
  EXPECT_EQ(u"123", search_terms);

  search_terms_data_.set_google_base_url("https://www.foo.org/");
  url.InvalidateCachedValues();

  EXPECT_TRUE(url.HasGoogleBaseURLs(search_terms_data_));
  EXPECT_EQ("https://www.foo.org/search?q=X",
            url.url_ref().ReplaceSearchTerms(search_terms_args,
                                             search_terms_data_));
  EXPECT_EQ("https://www.foo.org/s#q=X",
            url.url_refs()[0].ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
  EXPECT_EQ("https://www.foo.org/search?q=X",
            url.url_refs()[1].ReplaceSearchTerms(search_terms_args,
                                                 search_terms_data_));
  EXPECT_EQ("https://www.foo.org/complete/search?q=X",
            url.suggestions_url_ref().ReplaceSearchTerms(search_terms_args,
                                                         search_terms_data_));
  EXPECT_EQ("https://www.foo.org/searchbyimage/upload",
            url.image_url_ref().ReplaceSearchTerms(search_terms_args,
                                                   search_terms_data_));
  EXPECT_EQ("https://www.foo.org/searchbyimage/upload?translate",
            url.image_translate_url_ref().ReplaceSearchTerms(
                search_terms_args, search_terms_data_));
  EXPECT_EQ("https://www.foo.org/_/chrome/newtab",
            url.new_tab_url_ref().ReplaceSearchTerms(search_terms_args,
                                                     search_terms_data_));
  EXPECT_EQ("https://www.foo.org/_/contextualsearch",
            url.contextual_search_url_ref().ReplaceSearchTerms(
                search_terms_args, search_terms_data_));

  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("https://www.foo.org/search?q=Y+Z"),
      search_terms_data_, &search_terms));
  EXPECT_EQ(u"Y Z", search_terms);
  EXPECT_TRUE(url.ExtractSearchTermsFromURL(
      GURL("https://www.foo.org/s#q=123"),
      search_terms_data_, &search_terms));
  EXPECT_EQ(u"123", search_terms);

  search_terms_data_.set_google_base_url("http://www.google.com/");
}

// Tests the use of wildcards in the path to ensure both extracting search terms
// and generating a search URL work correctly.
TEST_F(TemplateURLTest, PathWildcard) {
  TemplateURLData data;
  data.SetURL(
      "https://www.google.com/search{google:pathWildcard}?q={searchTerms}");
  TemplateURL url(data);

  // Test extracting search terms from a URL.
  std::u16string search_terms;
  url.ExtractSearchTermsFromURL(GURL("https://www.google.com/search?q=testing"),
                                search_terms_data_, &search_terms);
  EXPECT_EQ(u"testing", search_terms);
  url.ExtractSearchTermsFromURL(
      GURL("https://www.google.com/search;_this_is_a_test;_?q=testing"),
      search_terms_data_, &search_terms);
  EXPECT_EQ(u"testing", search_terms);

  // Tests overlapping prefix/suffix.
  data.SetURL(
      "https://www.google.com/search{google:pathWildcard}rch?q={searchTerms}");
  TemplateURL overlap_url(data);
  overlap_url.ExtractSearchTermsFromURL(
      GURL("https://www.google.com/search?q=testing"), search_terms_data_,
      &search_terms);
  EXPECT_TRUE(search_terms.empty());

  // Tests wildcard at beginning of path so we only have a suffix.
  data.SetURL(
      "https://www.google.com/{google:pathWildcard}rch?q={searchTerms}");
  TemplateURL suffix_url(data);
  suffix_url.ExtractSearchTermsFromURL(
      GURL("https://www.google.com/search?q=testing"), search_terms_data_,
      &search_terms);
  EXPECT_EQ(u"testing", search_terms);

  // Tests wildcard between prefix/suffix.
  overlap_url.ExtractSearchTermsFromURL(
      GURL("https://www.google.com/search_testing_rch?q=testing"),
      search_terms_data_, &search_terms);
  EXPECT_EQ(u"testing", search_terms);

  // Test generating a URL.
  TemplateURLRef::SearchTermsArgs search_terms_args(u"foo");
  GURL generated_url;
  url.ReplaceSearchTermsInURL(url.GenerateSearchURL(search_terms_data_),
                              search_terms_args, search_terms_data_,
                              &generated_url);
  EXPECT_EQ("https://www.google.com/search?q=foo", generated_url.spec());
}

TEST_F(TemplateURLTest, ImageTranslate) {
  struct TestData {
    const std::string image_translate_url;
    const std::string image_translate_source_language_param_key;
    const std::string image_translate_target_language_param_key;
    const std::string image_translate_source_locale;
    const std::string image_translate_target_locale;
    const std::string expected_result;
  } test_data[] = {
      {"https://lens.google.com/upload?filtertype=translate"
       "&{imageTranslateSourceLocale}{imageTranslateTargetLocale}",
       "sourcelang", "targetlang", "zh-CN", "fr",
       "https://lens.google.com/"
       "upload?filtertype=translate&sourcelang=zh-CN&targetlang=fr&"},
      {"https://www.foo.com/images/detail/search"
       "?ft=tr&{imageTranslateSourceLocale}{imageTranslateTargetLocale}"
       "#fragment",
       "sl", "tl", "ja", "es",
       "https://www.foo.com/images/detail/search?ft=tr&sl=ja&tl=es&#fragment"},
      {"https://bar.com/images/translate/"
       "{imageTranslateSourceLocale}/{imageTranslateTargetLocale}/",
       "", "", "ko", "de", "https://bar.com/images/translate/ko/de/"},
  };
  TemplateURLData data;
  for (const auto& entry : test_data) {
    data.image_translate_url = entry.image_translate_url;
    data.image_translate_source_language_param_key =
        entry.image_translate_source_language_param_key;
    data.image_translate_target_language_param_key =
        entry.image_translate_target_language_param_key;
    TemplateURL url(data);
    TemplateURLRef::SearchTermsArgs search_terms_args(u"");
    search_terms_args.image_translate_source_locale =
        entry.image_translate_source_locale;
    search_terms_args.image_translate_target_locale =
        entry.image_translate_target_locale;
    GURL result(url.image_translate_url_ref().ReplaceSearchTerms(
        search_terms_args, search_terms_data_));
    ASSERT_TRUE(result.is_valid());
    EXPECT_EQ(entry.expected_result, result.spec());
  }
}

TEST_F(TemplateURLTest, ImageSearchBrandingLabel) {
  TemplateURLData data;
  data.SetShortName(u"foo");
  TemplateURL no_image_branding_url(data);

  // Without an image_search_branding_label set, should return short_name
  EXPECT_EQ(u"foo", no_image_branding_url.image_search_branding_label());

  data.image_search_branding_label = u"fooimages";
  TemplateURL image_branding_url(data);
  EXPECT_EQ(u"fooimages", image_branding_url.image_search_branding_label());
}

TEST_F(TemplateURLTest, GetBuiltinImageResourceId_FromPrepopulatedEngine) {
  std::unique_ptr<TemplateURLData> t_url_data =
      TemplateURLDataFromPrepopulatedEngine(TemplateURLPrepopulateData::google);
  TemplateURL t_url(*t_url_data.get());

  std::string expected_resource_id = kEnableBuiltinSearchProviderAssets
                                         ? "IDR_SEARCH_ENGINE_GOOGLE_IMAGE"
                                         : "IDR_DEFAULT_FAVICON";
  EXPECT_EQ(t_url.GetBuiltinImageResourceId(), expected_resource_id);
}

TEST_F(TemplateURLTest,
       GetBuiltinImageResourceId_FromPrepopulatedEngineWithoutResources) {
  // Relies on Baidu not having built-in resources, the test would start failing
  // if that changes.
  std::unique_ptr<TemplateURLData> t_url_data =
      TemplateURLDataFromPrepopulatedEngine(TemplateURLPrepopulateData::baidu);
  TemplateURL t_url(*t_url_data.get());
  EXPECT_EQ(t_url.GetBuiltinImageResourceId(), "IDR_DEFAULT_FAVICON");
}

TEST_F(TemplateURLTest, GetBuiltinImageResourceId_FromAssignedData) {
  TemplateURLData data;
  data.prepopulate_id = TemplateURLPrepopulateData::google.id;
  TemplateURL t_url(data);

  std::string expected_resource_id = kEnableBuiltinSearchProviderAssets
                                         ? "IDR_SEARCH_ENGINE_GOOGLE_IMAGE"
                                         : "IDR_DEFAULT_FAVICON";
  EXPECT_EQ(t_url.GetBuiltinImageResourceId(), expected_resource_id);
}

TEST_F(TemplateURLTest, GetBuiltinImageResourceId_FromCustomEngine) {
  TemplateURLData data;
  data.SetShortName(TemplateURLPrepopulateData::google.name);
  data.SetKeyword(TemplateURLPrepopulateData::google.keyword);
  data.SetURL(TemplateURLPrepopulateData::google.search_url);
  TemplateURL t_url(data);

  EXPECT_EQ(t_url.GetBuiltinImageResourceId(), "IDR_DEFAULT_FAVICON");
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(TemplateURLTest, GetMarketingSnippet_Custom) {
  std::u16string engine_name = u"My Custom Engine";
  TemplateURLData custom_data;
  custom_data.SetShortName(engine_name);
  custom_data.SetKeyword(u"custom.com");
  TemplateURL custom_url(custom_data);
  EXPECT_NE(custom_url.GetMarketingSnippet().find(engine_name),
            std::u16string::npos);
}
#endif

TEST_F(TemplateURLTest, GetBuiltinImageResourceId_YahooJpBranded) {
  // Test relevant for this special case of prepopulated search engines data. If
  // these preconditions turn out false, consider removing the test, and maybe
  // the associated logic too.
  ASSERT_EQ(TemplateURLPrepopulateData::yahoo_jp.id,
            TemplateURLPrepopulateData::yahoo_fr.id);
  ASSERT_NE(TemplateURLPrepopulateData::yahoo_jp.keyword,
            TemplateURLPrepopulateData::yahoo_fr.keyword);
  ASSERT_NE(TemplateURLPrepopulateData::yahoo_jp.base_builtin_resource_id,
            TemplateURLPrepopulateData::yahoo_fr.base_builtin_resource_id);

  TemplateURLData data;
  data.prepopulate_id = TemplateURLPrepopulateData::yahoo_jp.id;
  data.SetKeyword(TemplateURLPrepopulateData::yahoo_jp.keyword);
  TemplateURL t_url(data);

  if constexpr (kEnableBuiltinSearchProviderAssets) {
    EXPECT_NE(
        t_url.GetBuiltinImageResourceId().find(
            TemplateURLPrepopulateData::yahoo_jp.base_builtin_resource_id),
        std::u16string::npos);
  } else {
    EXPECT_EQ(t_url.GetBuiltinImageResourceId(), "IDR_DEFAULT_FAVICON");
  }
}

TEST_F(TemplateURLTest, GetBuiltinImageResourceId_YahooFrBranded) {
  // Test relevant for this special case of prepopulated search engines data. If
  // these preconditions turn out false, consider removing the test, and maybe
  // the associated logic too.
  ASSERT_EQ(TemplateURLPrepopulateData::yahoo_jp.id,
            TemplateURLPrepopulateData::yahoo_fr.id);
  ASSERT_NE(TemplateURLPrepopulateData::yahoo_jp.keyword,
            TemplateURLPrepopulateData::yahoo_fr.keyword);
  ASSERT_NE(TemplateURLPrepopulateData::yahoo_jp.base_builtin_resource_id,
            TemplateURLPrepopulateData::yahoo_fr.base_builtin_resource_id);

  TemplateURLData data;
  data.prepopulate_id = TemplateURLPrepopulateData::yahoo_fr.id;
  data.SetKeyword(TemplateURLPrepopulateData::yahoo_fr.keyword);
  TemplateURL t_url(data);

  if constexpr (kEnableBuiltinSearchProviderAssets) {
    EXPECT_NE(
        t_url.GetBuiltinImageResourceId().find(
            TemplateURLPrepopulateData::yahoo_fr.base_builtin_resource_id),
        std::u16string::npos);
  } else {
    EXPECT_EQ(t_url.GetBuiltinImageResourceId(), "IDR_DEFAULT_FAVICON");
  }
}

struct IsBetterThanEngineTestEngine {
  std::u16string keyword;
  PolicyOrigin policy_origin = PolicyOrigin::kNoPolicy;
  bool enforced_by_policy = false;
  bool featured_by_policy = false;
  bool safe_for_autoreplace = false;
  base::Time last_modified;
};

TemplateURL CreateEngineFromTestEngine(
    const IsBetterThanEngineTestEngine& engine) {
  TemplateURLData template_url_data;
  template_url_data.SetKeyword(engine.keyword);
  template_url_data.SetShortName(engine.keyword + u"_name");
  template_url_data.SetURL("https://" + base::UTF16ToUTF8(engine.keyword) +
                           ".com/q={searchTerms}");
  template_url_data.policy_origin = engine.policy_origin;
  template_url_data.enforced_by_policy = engine.enforced_by_policy;
  template_url_data.featured_by_policy = engine.featured_by_policy;
  template_url_data.safe_for_autoreplace = engine.safe_for_autoreplace;
  template_url_data.last_modified = engine.last_modified;
  return TemplateURL(template_url_data);
}

struct IsBetterThanEngineTestCase {
  std::string description;
  IsBetterThanEngineTestEngine better_engine;
  IsBetterThanEngineTestEngine worse_engine;
} kTestCases[] = {
    {
        .description = "NonFeaturedBySiteSearchPolicy_SafeForAutoreplace",
        .better_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kSiteSearch,
            },
        .worse_engine =
            {
                .keyword = u"kw",
                .safe_for_autoreplace = true,
            },
    },
    {
        .description = "NonFeaturedBySiteSearchPolicy_EditedByUser",
        .better_engine =
            {
                .keyword = u"kw",
                .safe_for_autoreplace = false,
            },
        .worse_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kSiteSearch,
            },
    },
    {
        .description = "FeaturedBySiteSearchPolicy_EditedByUser",
        .better_engine =
            {
                .keyword = u"@kw",
                .policy_origin = PolicyOrigin::kSiteSearch,
                .featured_by_policy = true,
            },
        .worse_engine =
            {
                .keyword = u"@kw",
                .safe_for_autoreplace = false,
            },
    },
    {
        .description =
            "FeaturedBySiteSearchPolicy_NonFeaturedBySiteSearchPolicy",
        .better_engine =
            {
                .keyword = u"@kw",
                .policy_origin = PolicyOrigin::kSiteSearch,
                .featured_by_policy = true,
            },
        .worse_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kSiteSearch,
            },
    },
    {
        .description = "DefaultSearchProvider_MandatoryPolicy_UserDefined",
        .better_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kDefaultSearchProvider,
                .enforced_by_policy = true,
            },
        .worse_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kNoPolicy,
                .safe_for_autoreplace = false,
            },
    },
    {
        .description = "DefaultSearchProvider_MandatoryPolicy_Recommended",
        .better_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kDefaultSearchProvider,
                .enforced_by_policy = true,
            },
        .worse_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kDefaultSearchProvider,
            },
    },
    {
        .description = "SiteSearchPolicy_Fallback",
        .better_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kSiteSearch,
                .last_modified = base::Time::FromTimeT(2000),
            },
        .worse_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kSiteSearch,
                .last_modified = base::Time::FromTimeT(1000),
            },
    },
    {
        .description = "NonFeaturedBySearchAggregatorPolicy_SafeForAutoreplace",
        .better_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kSearchAggregator,
            },
        .worse_engine =
            {
                .keyword = u"kw",
                .safe_for_autoreplace = true,
            },
    },
    {
        .description = "NonFeaturedBySearchAggregatorPolicy_EditedByUser",
        .better_engine =
            {
                .keyword = u"kw",
                .safe_for_autoreplace = false,
            },
        .worse_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kSearchAggregator,
            },

    },
    {
        .description = "FeaturedBySearchAggregatorPolicy_EditedByUser",
        .better_engine =
            {
                .keyword = u"@kw",
                .policy_origin = PolicyOrigin::kSearchAggregator,
                .featured_by_policy = true,
            },
        .worse_engine =
            {
                .keyword = u"@kw",
                .safe_for_autoreplace = false,
            },
    },
    {
        .description = "FeaturedBySearchAggregatorPolicy_"
                       "NonFeaturedBySearchAggregatorPolicy",
        .better_engine =
            {
                .keyword = u"@kw",
                .policy_origin = PolicyOrigin::kSearchAggregator,
                .featured_by_policy = true,
            },
        .worse_engine =
            {
                .keyword = u"kw",
                .policy_origin = PolicyOrigin::kSearchAggregator,
            },
    },
};

class TemplateURLIsBetterThanEngineTest
    : public TemplateURLTest,
      public testing::WithParamInterface<IsBetterThanEngineTestCase> {};

std::string ParamToTestSuffix(
    const ::testing::TestParamInfo<IsBetterThanEngineTestCase>& info) {
  return info.param.description;
}

INSTANTIATE_TEST_SUITE_P(,
                         TemplateURLIsBetterThanEngineTest,
                         ::testing::ValuesIn(kTestCases),
                         &ParamToTestSuffix);

TEST_P(TemplateURLIsBetterThanEngineTest, Compare) {
  TemplateURL better = CreateEngineFromTestEngine(GetParam().better_engine);
  TemplateURL worse = CreateEngineFromTestEngine(GetParam().worse_engine);
  EXPECT_TRUE(better.IsBetterThanConflictingEngine(&worse));
  EXPECT_FALSE(worse.IsBetterThanConflictingEngine(&better));
}

TEST_F(TemplateURLTest, RequiresRemovalConfirmation) {
  {
    TemplateURLData data;
    data.prepopulate_id = 1;
    TemplateURL url(data);
    EXPECT_TRUE(url.RequiresRemovalConfirmation());
  }
  {
    TemplateURLData data;
    data.prepopulate_id = 0;
    TemplateURL url(data);
    EXPECT_FALSE(url.RequiresRemovalConfirmation());
  }
  {
    TemplateURLData data;
    data.prepopulate_id = 0;
    data.policy_origin = TemplateURLData::PolicyOrigin::kSiteSearch;
    TemplateURL url(data);
    EXPECT_TRUE(url.RequiresRemovalConfirmation());
  }
  {
    TemplateURLData data;
    data.prepopulate_id = 0;
    data.policy_origin = TemplateURLData::PolicyOrigin::kDefaultSearchProvider;
    TemplateURL url(data);
    EXPECT_FALSE(url.RequiresRemovalConfirmation());
  }
  {
    TemplateURLData data;
    data.prepopulate_id = 0;
    data.policy_origin = TemplateURLData::PolicyOrigin::kSearchAggregator;
    TemplateURL url(data);
    EXPECT_TRUE(url.RequiresRemovalConfirmation());
  }
}

TEST_F(TemplateURLTest, CanBeUsedForKeywordMatching) {
  auto create_turl = [](TemplateURLData::ActiveStatus active,
                        int prepopulate_id = 0,
                        TemplateURL::Type type = TemplateURL::NORMAL,
                        int starter_pack_id = 0) {
    TemplateURLData data;
    data.SetShortName(u"test");
    data.SetKeyword(u"test");
    data.SetURL("http://test/{searchTerms}");
    data.prepopulate_id = prepopulate_id;
    data.starter_pack_id = starter_pack_id;
    data.is_active = active;
    return TemplateURL(data, type);
  };

  // Extension keyword engine is eligible regardless of is_active.
  EXPECT_TRUE(create_turl(TemplateURLData::ActiveStatus::kFalse,
                          /*prepopulate_id=*/0,
                          TemplateURL::OMNIBOX_API_EXTENSION)
                  .CanBeUsedForKeywordMatching(/*is_off_the_record=*/false));

  // Prepopulated engine (prepopulate_id != 0) is eligible regardless of
  // is_active (including kUnspecified, which is the production default).
  EXPECT_TRUE(create_turl(TemplateURLData::ActiveStatus::kUnspecified,
                          /*prepopulate_id=*/1)
                  .CanBeUsedForKeywordMatching(/*is_off_the_record=*/false));
  EXPECT_TRUE(create_turl(TemplateURLData::ActiveStatus::kFalse,
                          /*prepopulate_id=*/1)
                  .CanBeUsedForKeywordMatching(/*is_off_the_record=*/false));

  // Starter pack engine with active status kTrue is eligible, except @history
  // in off-the-record profiles.
  TemplateURL bookmarks_turl = create_turl(
      TemplateURLData::ActiveStatus::kTrue, /*prepopulate_id=*/0,
      TemplateURL::NORMAL,
      static_cast<int>(
          template_url_starter_pack_data::StarterPackId::kBookmarks));
  EXPECT_TRUE(
      bookmarks_turl.CanBeUsedForKeywordMatching(/*is_off_the_record=*/false));
  EXPECT_TRUE(
      bookmarks_turl.CanBeUsedForKeywordMatching(/*is_off_the_record=*/true));

  TemplateURL history_turl =
      create_turl(TemplateURLData::ActiveStatus::kTrue, /*prepopulate_id=*/0,
                  TemplateURL::NORMAL,
                  static_cast<int>(
                      template_url_starter_pack_data::StarterPackId::kHistory));
  EXPECT_TRUE(
      history_turl.CanBeUsedForKeywordMatching(/*is_off_the_record=*/false));
  EXPECT_FALSE(
      history_turl.CanBeUsedForKeywordMatching(/*is_off_the_record=*/true));

  // Custom engine with is_active == kTrue is eligible.
  EXPECT_TRUE(create_turl(TemplateURLData::ActiveStatus::kTrue)
                  .CanBeUsedForKeywordMatching(/*is_off_the_record=*/false));

  // Custom engine with prepopulate_id == 0 and is_active == kUnspecified is
  // not eligible.
  EXPECT_FALSE(create_turl(TemplateURLData::ActiveStatus::kUnspecified)
                   .CanBeUsedForKeywordMatching(/*is_off_the_record=*/false));

  // Custom engine with prepopulate_id == 0 and is_active == kFalse is not
  // eligible.
  EXPECT_FALSE(create_turl(TemplateURLData::ActiveStatus::kFalse)
                   .CanBeUsedForKeywordMatching(/*is_off_the_record=*/false));
}

TEST_F(TemplateURLTest, ExtensionAskType) {
  TemplateURLData data;
  data.SetShortName(u"Agent");
  data.SetKeyword(u"agent");
  data.SetURL("chrome-extension://ext_id/?q={searchTerms}");

  const base::Time install_time = base::Time::FromSecondsSinceUnixEpoch(100);
  TemplateURL non_ask_turl(data, TemplateURL::OMNIBOX_API_EXTENSION, "ext_id",
                           install_time, false, /*is_agent_extension=*/false);
  EXPECT_FALSE(non_ask_turl.is_agent_extension());
  EXPECT_FALSE(non_ask_turl.is_ask_type());
  EXPECT_EQ(non_ask_turl.GetFullName(), u"Agent");

  TemplateURL ask_turl(data, TemplateURL::OMNIBOX_API_EXTENSION, "ext_id",
                       install_time, false, /*is_agent_extension=*/true);
  EXPECT_TRUE(ask_turl.is_agent_extension());
  EXPECT_TRUE(ask_turl.is_ask_type());
  EXPECT_EQ(ask_turl.GetFullName(), u"Ask Agent");
}

TEST_F(TemplateURLTest, IsBetterThanConflictingEngine_AgentExtension) {
  auto make_extension = [](const std::u16string& keyword, const std::string& id,
                           base::Time install_time, bool is_agent_extension) {
    TemplateURLData data;
    data.SetShortName(u"Extension");
    data.SetKeyword(keyword);
    data.SetURL("chrome-extension://" + id + "/?q={searchTerms}");
    return TemplateURL(data, TemplateURL::OMNIBOX_API_EXTENSION, id,
                       install_time, /*wants_to_be_default_engine=*/false,
                       is_agent_extension);
  };

  const base::Time older_time = base::Time::FromSecondsSinceUnixEpoch(100);
  const base::Time newer_time = base::Time::FromSecondsSinceUnixEpoch(200);

  // Agent extension explicitly outranks a newer non-agent omnibox extension.
  TemplateURL older_agent =
      make_extension(u"@agent", "ext_agent_old", older_time, true);
  TemplateURL newer_non_agent =
      make_extension(u"@agent", "ext_non_agent_new", newer_time, false);
  EXPECT_TRUE(older_agent.IsBetterThanConflictingEngine(&newer_non_agent));
  EXPECT_FALSE(newer_non_agent.IsBetterThanConflictingEngine(&older_agent));

  // Two agent extensions break ties by install_time (newer wins).
  TemplateURL newer_agent =
      make_extension(u"@agent", "ext_agent_new", newer_time, true);
  EXPECT_TRUE(newer_agent.IsBetterThanConflictingEngine(&older_agent));
  EXPECT_FALSE(older_agent.IsBetterThanConflictingEngine(&newer_agent));

  // Starter packs (even when deactivated) outrank agent extensions.
  TemplateURLData starter_pack_data;
  starter_pack_data.SetShortName(u"Tabs");
  starter_pack_data.SetKeyword(u"@tabs");
  starter_pack_data.SetURL("chrome://tabs/?q={searchTerms}");
  starter_pack_data.starter_pack_id =
      static_cast<int>(template_url_starter_pack_data::StarterPackId::kTabs);
  starter_pack_data.is_active = TemplateURLData::ActiveStatus::kFalse;
  TemplateURL inactive_starter_pack(starter_pack_data);
  TemplateURL tabs_agent =
      make_extension(u"@tabs", "ext_tabs_agent", newer_time, true);
  EXPECT_TRUE(inactive_starter_pack.IsBetterThanConflictingEngine(&tabs_agent));
  EXPECT_FALSE(
      tabs_agent.IsBetterThanConflictingEngine(&inactive_starter_pack));

  // `@`-prefixed policy site search and search aggregator engines outrank
  // agent extensions.
  for (PolicyOrigin origin :
       {PolicyOrigin::kSiteSearch, PolicyOrigin::kSearchAggregator}) {
    TemplateURLData policy_data;
    policy_data.SetShortName(u"Corp");
    policy_data.SetKeyword(u"@corp");
    policy_data.SetURL("https://corp.example.com/?q={searchTerms}");
    policy_data.policy_origin = origin;
    policy_data.featured_by_policy = true;
    TemplateURL policy_engine(policy_data);
    TemplateURL corp_agent =
        make_extension(u"@corp", "ext_corp_agent", newer_time, true);
    EXPECT_TRUE(policy_engine.IsBetterThanConflictingEngine(&corp_agent));
    EXPECT_FALSE(corp_agent.IsBetterThanConflictingEngine(&policy_engine));
  }

  // Agent extension outranks a user-edited custom NORMAL engine.
  TemplateURLData user_data;
  user_data.SetShortName(u"Custom");
  user_data.SetKeyword(u"@agent");
  user_data.SetURL("https://custom.example.com/?q={searchTerms}");
  user_data.safe_for_autoreplace = false;
  TemplateURL user_engine(user_data);
  EXPECT_TRUE(older_agent.IsBetterThanConflictingEngine(&user_engine));
  EXPECT_FALSE(user_engine.IsBetterThanConflictingEngine(&older_agent));
}
