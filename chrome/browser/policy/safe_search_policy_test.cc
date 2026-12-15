// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/policy/safe_search_policy_test.h"

#include "components/policy/policy_constants.h"
#include "components/safe_search_api/safe_search_util.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy {

SafeSearchPolicyTest::SafeSearchPolicyTest() = default;

SafeSearchPolicyTest::~SafeSearchPolicyTest() = default;

void SafeSearchPolicyTest::ApplySafeSearchPolicy(
    std::optional<base::Value> legacy_safe_search,
    std::optional<base::Value> google_safe_search,
    std::optional<base::Value> legacy_youtube,
    std::optional<base::Value> youtube_restrict) {
  PolicyMap policies;
  SetPolicy(&policies, key::kForceSafeSearch, std::move(legacy_safe_search));
  SetPolicy(&policies, key::kForceGoogleSafeSearch,
            std::move(google_safe_search));
  SetPolicy(&policies, key::kForceYouTubeSafetyMode, std::move(legacy_youtube));
  SetPolicy(&policies, key::kForceYouTubeRestrict, std::move(youtube_restrict));
  UpdateProviderPolicy(policies);
}

// static
GURL SafeSearchPolicyTest::GetExpectedSearchURL(bool expect_safe_search) {
  std::string expected_url("https://google.com/");
  if (expect_safe_search) {
    expected_url += "?" +
                    std::string(safe_search_api::kSafeSearchSafeParameter) +
                    "&" + safe_search_api::kSafeSearchSsuiParameter;
  }
  return GURL(expected_url);
}

// static
void SafeSearchPolicyTest::CheckSafeSearch(content::WebContents* web_contents,
                                           bool expect_safe_search,
                                           const std::string& url) {
  content::NavigateToURLBlockUntilNavigationsComplete(
      web_contents, GURL(url), /*number_of_navigations=*/1);
  EXPECT_EQ(GetExpectedSearchURL(expect_safe_search),
            web_contents->GetLastCommittedURL());
}

}  // namespace policy
