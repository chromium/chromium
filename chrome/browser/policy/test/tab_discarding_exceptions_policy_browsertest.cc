// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <string_view>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "chrome/browser/performance_manager/policies/cannot_discard_reason.h"
#include "chrome/browser/performance_manager/policies/discard_eligibility_policy.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace policy {
namespace {

using performance_manager::PageNode;
using performance_manager::PerformanceManager;
using performance_manager::policies::CannotDiscardReason;
using performance_manager::policies::DiscardEligibilityPolicy;

constexpr char kOptedOutHost[] = "a.com";

class TabDiscardingExceptionsPolicyTest : public PolicyTest {
 protected:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  static PolicyMap OptOutPolicy() {
    PolicyMap policies;
    SetPolicy(&policies, key::kTabDiscardingExceptions,
              base::Value(base::ListValue().Append(kOptedOutHost)));
    return policies;
  }

  void NavigateActiveTabTo(std::string_view host) {
    content::WebContents* web_contents =
        chrome_test_utils::GetActiveWebContents(this);
    ASSERT_TRUE(web_contents);
    ASSERT_TRUE(content::NavigateToURL(
        web_contents, embedded_test_server()->GetURL(host, "/empty.html")));
  }

  // Sets `*is_opted_out` to true if the active tab's `PageNode` is protected
  // from browser-initiated discards by the opt-out list.
  void GetActiveTabOptedOut(bool* is_opted_out) const {
    content::WebContents* web_contents =
        chrome_test_utils::GetActiveWebContents(this);
    ASSERT_TRUE(web_contents);
    base::WeakPtr<PageNode> page_node =
        PerformanceManager::GetPrimaryPageNodeForWebContents(web_contents);
    ASSERT_TRUE(page_node);
    DiscardEligibilityPolicy* eligibility_policy =
        DiscardEligibilityPolicy::GetFromGraph(PerformanceManager::GetGraph());
    ASSERT_TRUE(eligibility_policy);

    std::vector<CannotDiscardReason> reasons;
    eligibility_policy->CanDiscard(
        page_node.get(), DiscardEligibilityPolicy::DiscardReason::URGENT,
        /*ignore_recent_visibility=*/false, &reasons);
    // Ensure `CanDiscard()` evaluated the opt-out check instead of returning
    // early before collecting protection reasons.
    ASSERT_FALSE(std::ranges::contains(reasons, CannotDiscardReason::kNotATab));
    ASSERT_FALSE(
        std::ranges::contains(reasons, CannotDiscardReason::kNoMainFrame));
    *is_opted_out =
        std::ranges::contains(reasons, CannotDiscardReason::kOptedOut);
  }
};

// Tests `TabDiscardingExceptions` configured before browser startup.
class TabDiscardingExceptionsPolicyAtStartupTest
    : public TabDiscardingExceptionsPolicyTest {
 protected:
  void SetUpInProcessBrowserTestFixture() override {
    TabDiscardingExceptionsPolicyTest::SetUpInProcessBrowserTestFixture();
    UpdateProviderPolicy(OptOutPolicy());
  }
};

IN_PROC_BROWSER_TEST_F(TabDiscardingExceptionsPolicyAtStartupTest,
                       ProtectsOnlyMatchingUrls) {
  ASSERT_NO_FATAL_FAILURE(NavigateActiveTabTo(kOptedOutHost));
  bool is_opted_out = false;
  ASSERT_NO_FATAL_FAILURE(GetActiveTabOptedOut(&is_opted_out));
  EXPECT_TRUE(is_opted_out);

  static constexpr char kOtherHost[] = "b.com";
  ASSERT_NO_FATAL_FAILURE(NavigateActiveTabTo(kOtherHost));
  ASSERT_NO_FATAL_FAILURE(GetActiveTabOptedOut(&is_opted_out));
  EXPECT_FALSE(is_opted_out);
}

IN_PROC_BROWSER_TEST_F(TabDiscardingExceptionsPolicyTest, AppliesDynamically) {
  ASSERT_NO_FATAL_FAILURE(NavigateActiveTabTo(kOptedOutHost));
  // When the policy is unset, an empty pattern list is registered for the
  // profile; a missing profile entry would instead report opted-out.
  bool is_opted_out = true;
  ASSERT_NO_FATAL_FAILURE(GetActiveTabOptedOut(&is_opted_out));
  EXPECT_FALSE(is_opted_out);

  UpdateProviderPolicy(OptOutPolicy());
  ASSERT_NO_FATAL_FAILURE(GetActiveTabOptedOut(&is_opted_out));
  EXPECT_TRUE(is_opted_out);

  UpdateProviderPolicy(PolicyMap());
  ASSERT_NO_FATAL_FAILURE(GetActiveTabOptedOut(&is_opted_out));
  EXPECT_FALSE(is_opted_out);
}

}  // namespace
}  // namespace policy
