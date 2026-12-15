// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_POLICY_SAFE_SEARCH_POLICY_TEST_H_
#define CHROME_BROWSER_POLICY_SAFE_SEARCH_POLICY_TEST_H_

#include <optional>
#include <string>

#include "base/values.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}  // namespace content

namespace policy {

class SafeSearchPolicyTest : public PolicyTest {
 protected:
  SafeSearchPolicyTest();
  ~SafeSearchPolicyTest() override;

  void ApplySafeSearchPolicy(std::optional<base::Value> legacy_safe_search,
                             std::optional<base::Value> google_safe_search,
                             std::optional<base::Value> legacy_youtube,
                             std::optional<base::Value> youtube_restrict);

  static GURL GetExpectedSearchURL(bool expect_safe_search);

  // Navigates `web_contents`, which must not be null, to `url` and checks that
  // the navigation commits the Google search URL, with the SafeSearch
  // parameters if `expect_safe_search` is true.
  static void CheckSafeSearch(content::WebContents* web_contents,
                              bool expect_safe_search,
                              const std::string& url = "https://google.com/");
};

}  // namespace policy

#endif  // CHROME_BROWSER_POLICY_SAFE_SEARCH_POLICY_TEST_H_
