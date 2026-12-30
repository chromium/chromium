// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/preloading/prerender/prerender_utils.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/preloading/preloading_features.h"
#include "components/google/core/common/search_host_override.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace prerender_utils {
namespace {

TEST(PrerenderUtilsTest, IsPrewarmUrlDisabledByDefault) {
  const GURL www_prewarm("https://www.google.com/search/warmup.html");
  const GURL alt_prewarm("https://alt.google.com/search/warmup.html");
  const url::Origin www_origin = url::Origin::Create(www_prewarm);
  const url::Origin alt_origin = url::Origin::Create(alt_prewarm);

  EXPECT_EQ(www_prewarm, ChromeContentBrowserClient::GetPrewarmUrl());
  EXPECT_TRUE(IsPrewarmUrl(www_prewarm, www_origin,
                           /*use_google_search_host_override=*/true));
  EXPECT_TRUE(IsPrewarmUrl(www_prewarm, www_origin,
                           /*use_google_search_host_override=*/false));
  EXPECT_FALSE(IsPrewarmUrl(alt_prewarm, alt_origin,
                            /*use_google_search_host_override=*/true));
  EXPECT_FALSE(IsPrewarmUrl(alt_prewarm, www_origin,
                            /*use_google_search_host_override=*/true));
}

// Checks that IsPrewarmUrl() follows the Google search host override without
// activating the field trial for unrelated origins, non-Google default search
// engines, policy-set/custom Google DSEs, or non-prewarm Google pages.
TEST(PrerenderUtilsTest, IsPrewarmUrlGoogleSearchHostOverride) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      google_util::kGoogleSearchHostOverride,
      {{google_util::kGoogleSearchHostOverrideHostname.name,
        "alt.google.com"}});

  const url::Origin alt_origin =
      url::Origin::Create(GURL("https://alt.google.com/"));
  const url::Origin http_alt_origin =
      url::Origin::Create(GURL("http://alt.google.com/"));
  const url::Origin google_origin =
      url::Origin::Create(GURL("https://google.com/"));
  const url::Origin www_origin =
      url::Origin::Create(GURL("https://www.google.com/"));
  const url::Origin bing_origin =
      url::Origin::Create(GURL("https://www.bing.com/"));

  EXPECT_FALSE(IsPrewarmUrl(GURL("https://example.com/search/warmup.html"),
                            alt_origin,
                            /*use_google_search_host_override=*/true));
  EXPECT_FALSE(IsPrewarmUrl(GURL("https://www.bing.com/news"), bing_origin,
                            /*use_google_search_host_override=*/true));
  EXPECT_FALSE(IsPrewarmUrl(GURL("https://www.bing.com/search/warmup.html"),
                            bing_origin,
                            /*use_google_search_host_override=*/true));
  EXPECT_FALSE(IsPrewarmUrl(GURL("https://www.google.com/"), www_origin,
                            /*use_google_search_host_override=*/true));
  EXPECT_FALSE(IsPrewarmUrl(GURL("http://alt.google.com/search/warmup.html"),
                            http_alt_origin,
                            /*use_google_search_host_override=*/true));
  EXPECT_FALSE(IsPrewarmUrl(GURL("https://google.com/search/warmup.html"),
                            google_origin,
                            /*use_google_search_host_override=*/true));

  // When the DSE is not eligible for the override (e.g., policy-set or custom
  // www.google.com), IsPrewarmUrl() matches the base URL without activating
  // the trial.
  EXPECT_TRUE(IsPrewarmUrl(GURL("https://www.google.com/search/warmup.html"),
                           www_origin,
                           /*use_google_search_host_override=*/false));
  EXPECT_FALSE(IsPrewarmUrl(GURL("https://alt.google.com/search/warmup.html"),
                            alt_origin,
                            /*use_google_search_host_override=*/false));

  // None of the checks above should activate the Google search host override.
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(google_util::kGoogleSearchHostOverride);
  ASSERT_TRUE(trial);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  EXPECT_EQ(GURL("https://alt.google.com/search/warmup.html"),
            ChromeContentBrowserClient::GetPrewarmUrl());
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  EXPECT_TRUE(IsPrewarmUrl(GURL("https://alt.google.com/search/warmup.html"),
                           alt_origin,
                           /*use_google_search_host_override=*/true));
  EXPECT_FALSE(IsPrewarmUrl(
      GURL("https://alt.google.com/search/warmup.html?a=b"), alt_origin,
      /*use_google_search_host_override=*/true));
  EXPECT_FALSE(
      IsPrewarmUrl(GURL("https://alt.google.com:8443/search/warmup.html"),
                   url::Origin::Create(GURL("https://alt.google.com:8443/")),
                   /*use_google_search_host_override=*/true));
  EXPECT_FALSE(IsPrewarmUrl(GURL("https://www.google.com/search/warmup.html"),
                            alt_origin,
                            /*use_google_search_host_override=*/true));
  EXPECT_FALSE(IsPrewarmUrl(GURL("https://www.google.com/search/warmup.html"),
                            www_origin,
                            /*use_google_search_host_override=*/true));
}

// Checks how GetPrewarmUrl() and IsPrewarmUrl() interact with
// kPrewarmUrlOverride: a www.google.com override moves to the search host
// override, while a staging host stays unchanged without activating the trial.
TEST(PrerenderUtilsTest, GetPrewarmUrlWithPrewarmUrlOverride) {
  {
    const GURL staging_url("https://staging.google.com/search/warmup.html");
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kPrewarm,
          {{features::kPrewarmUrlOverride.name, staging_url.spec()}}},
         {google_util::kGoogleSearchHostOverride,
          {{google_util::kGoogleSearchHostOverrideHostname.name,
            "alt.google.com"}}}},
        {});

    EXPECT_EQ(staging_url, ChromeContentBrowserClient::GetPrewarmUrl());
    EXPECT_TRUE(IsPrewarmUrl(staging_url, url::Origin::Create(staging_url),
                             /*use_google_search_host_override=*/true));

    base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
        google_util::kGoogleSearchHostOverride);
    ASSERT_TRUE(trial);
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kPrewarm,
          {{features::kPrewarmUrlOverride.name,
            "https://www.google.com/custom/warmup.html"}}},
         {google_util::kGoogleSearchHostOverride,
          {{google_util::kGoogleSearchHostOverrideHostname.name,
            "alt.google.com"}}}},
        {});

    const url::Origin bing_origin =
        url::Origin::Create(GURL("https://www.bing.com/"));
    const url::Origin www_origin =
        url::Origin::Create(GURL("https://www.google.com/"));
    EXPECT_FALSE(IsPrewarmUrl(GURL("https://www.bing.com/news"), bing_origin,
                              /*use_google_search_host_override=*/true));
    EXPECT_FALSE(IsPrewarmUrl(GURL("https://www.google.com/"), www_origin,
                              /*use_google_search_host_override=*/true));

    base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
        google_util::kGoogleSearchHostOverride);
    ASSERT_TRUE(trial);
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

    const GURL expected_url("https://alt.google.com/custom/warmup.html");
    const url::Origin alt_origin = url::Origin::Create(expected_url);
    EXPECT_EQ(expected_url, ChromeContentBrowserClient::GetPrewarmUrl());
    EXPECT_TRUE(IsPrewarmUrl(expected_url, alt_origin,
                             /*use_google_search_host_override=*/true));
    EXPECT_FALSE(IsPrewarmUrl(GURL("https://www.google.com/custom/warmup.html"),
                              alt_origin,
                              /*use_google_search_host_override=*/true));
  }
}

}  // namespace
}  // namespace prerender_utils
