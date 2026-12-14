// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/preloading/prefetch/search_prefetch/field_trial_settings.h"

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/preloading/search_preload/search_preload_features.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/suggest_template_info.pb.h"
#include "url/gurl.h"

class FieldTrialSettingsTest : public testing::Test {
 public:
  FieldTrialSettingsTest() = default;
  ~FieldTrialSettingsTest() override = default;
};

TEST_F(FieldTrialSettingsTest, SuppressPrefetchForUnsupportedModeDisabled) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(kSuppressPrefetchForUnsupportedSearchMode);
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=50")));
}

TEST_F(FieldTrialSettingsTest,
       SuppressPrefetchForUnsupportedModeEnabled_DefaultParams) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      kSuppressPrefetchForUnsupportedSearchMode,
      {{"unsupported_search_prefetch_modes", "udm=50"}});
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=50")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=14")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=5")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=500")));
}

TEST_F(FieldTrialSettingsTest, SuppressPrefetchForUnsupportedModeCustomParams) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      kSuppressPrefetchForUnsupportedSearchMode,
      {{"unsupported_search_prefetch_modes", "udm=1,udm=2,foo=bar,a=b,a=c"}});
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=1")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=2")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&foo=bar")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&a=b")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&a=c")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=3")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&foo=baz")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&a=d")));
}

TEST_F(FieldTrialSettingsTest,
       SuppressPrefetchForUnsupportedModeEnabled_CustomMultipleValues) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      kSuppressPrefetchForUnsupportedSearchMode,
      {{"unsupported_search_prefetch_modes", "udm=50=15,a=1=2"}});
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=50")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=15")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=33")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&a=33")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&a=2")));
}

TEST_F(FieldTrialSettingsTest,
       SuppressPrefetchForUnsupportedModeAutocompleteMatch) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(kSuppressPrefetchForUnsupportedSearchMode);

  // IsSearchAimSuggestion() is true, so it should be suppressed.
  AutocompleteMatch search_aim_match;
  search_aim_match.destination_url =
      GURL("https://www.google.com/search?q=foo&udm=50");
  omnibox::SuggestTemplateInfo suggest_template;
  (*suggest_template.mutable_default_search_parameters())["udm"] = "50";
  search_aim_match.suggest_template = suggest_template;

  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(search_aim_match));

  // IsSearchAimSuggestion() is false.
  AutocompleteMatch normal_match;
  normal_match.destination_url = GURL("https://www.google.com/search?q=foo");
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(normal_match));

  AutocompleteMatch normal_match_supported;
  normal_match_supported.destination_url =
      GURL("https://www.google.com/search?q=foo&udm=14");
  EXPECT_FALSE(
      ShouldSuppressPrefetchForUnsupportedMode(normal_match_supported));
}

TEST_F(FieldTrialSettingsTest,
       SuppressPrefetchForUnsupportedModeEnabledByDefault) {
  // Default feature state is enabled and blocks AIM, SHAQ, and multimodal
  // search mode parameters while leaving conventional SRP URLs unaffected.
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=50")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&imgn=1")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&imgn=1&amc=1")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&amc=1")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&cinpts=eyJ0ZXN0IjoxfQ")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&aai=eyJ0ZXN0IjoxfQ")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&nem=143")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&vsrid=abc123")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&vsint=xyz789")));

  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&oq=fo&gs_lcrp=abc")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=14")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&imgn=0")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&amc=0")));
}

TEST_F(FieldTrialSettingsTest,
       SuppressPrefetchForUnsupportedModeKeyOnlyParams) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      kSuppressPrefetchForUnsupportedSearchMode,
      {{"unsupported_search_prefetch_modes", "udm=50,cinpts,aai=foo=bar,nem"}});

  // Presence-only keys match regardless of value (including empty/valueless).
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&cinpts=encoded")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&cinpts=")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&cinpts")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&nem=143")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&cinpts2=1")));

  // Value-matched keys still require an exact value match.
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&aai=foo")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&aai=bar")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&aai=baz")));
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&aai")));
}

TEST_F(FieldTrialSettingsTest,
       SuppressPrefetchForUnsupportedModeRepeatedAndMalformedParams) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      kSuppressPrefetchForUnsupportedSearchMode,
      {{"unsupported_search_prefetch_modes", "udm=,=50,,udm=50,cinpts"}});

  // Malformed "udm=" must not act as key-only and block other udm values.
  EXPECT_FALSE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=14")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=14&udm=50")));
  EXPECT_TRUE(ShouldSuppressPrefetchForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&cinpts=payload")));
}

TEST_F(FieldTrialSettingsTest, DsePreload2SuppressForUnsupportedModeByUrl) {
  EXPECT_TRUE(features::ShouldDsePreload2SuppressForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&imgn=1")));
  EXPECT_TRUE(features::ShouldDsePreload2SuppressForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&amc=1")));
  EXPECT_TRUE(features::ShouldDsePreload2SuppressForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&cinpts=payload")));
  EXPECT_TRUE(features::ShouldDsePreload2SuppressForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&aai=payload")));
  EXPECT_TRUE(features::ShouldDsePreload2SuppressForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&nem=143")));
  EXPECT_TRUE(features::ShouldDsePreload2SuppressForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&udm=50")));
  EXPECT_FALSE(features::ShouldDsePreload2SuppressForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo")));

  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(
      features::kDsePreload2SuppressForUnsupportedSearchMode);
  EXPECT_FALSE(features::ShouldDsePreload2SuppressForUnsupportedMode(
      GURL("https://www.google.com/search?q=foo&imgn=1")));
}
