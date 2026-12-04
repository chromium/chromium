// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <initializer_list>
#include <optional>
#include <string_view>
#include <utility>

#include "base/memory/weak_ptr.h"
#include "base/process/process.h"
#include "base/test/run_until.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/performance_manager/public/graph/frame_node.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/performance_manager/public/graph/process_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/performance_manager/public/priority/priority.h"
#include "components/performance_manager/public/render_process_host_proxy.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "content/public/browser/android/child_process_importance.h"
#endif

namespace policy {

namespace {

constexpr char kForceForegroundReason[] = "Force foreground for URLs.";

bool HasPriorityReason(const performance_manager::FrameNode* frame_node,
                       std::string_view expected_reason) {
  const char* reason = frame_node->GetPriorityAndReason().reason();
  return reason && std::string_view(reason) == expected_reason;
}

}  // namespace

class ForceForegroundPriorityForUrlsPolicyBrowserTest : public PolicyTest {
 protected:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void SetForceForegroundUrlsPolicy(
      std::initializer_list<std::string_view> patterns) {
    base::ListValue list;
    for (std::string_view pattern : patterns) {
      list.Append(pattern);
    }
    PolicyMap policies;
    SetPolicy(&policies, key::kForceForegroundPriorityForUrls,
              base::Value(std::move(list)));
    UpdateProviderPolicy(policies);
  }

  void ClearForceForegroundUrlsPolicy() { UpdateProviderPolicy(PolicyMap()); }

  void NavigateAndHideActiveTab(std::string_view relative_url) {
    ASSERT_TRUE(NavigateToUrl(
        embedded_test_server()->GetURL("example.com", relative_url), this));
    content::WebContents* web_contents =
        chrome_test_utils::GetActiveWebContents(this);
    ASSERT_TRUE(web_contents);
    web_contents->WasHidden();
    ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::HIDDEN);
  }

  void WaitForActiveTabPriority(
      base::Process::Priority expected_priority,
      std::optional<std::string_view> expected_reason = std::nullopt,
      bool wait_for_load_complete = false) const {
    ActiveTabNodes nodes = GetActiveTabNodes();
    ASSERT_TRUE(nodes.page_node);
    ASSERT_TRUE(nodes.frame_node);
    ASSERT_TRUE(nodes.process_node);

    ASSERT_TRUE(base::test::RunUntil([&]() {
      if (!nodes.page_node || !nodes.frame_node || !nodes.process_node) {
        return false;
      }
      if (wait_for_load_complete &&
          (nodes.page_node->GetLoadingState() ==
               performance_manager::PageNode::LoadingState::kLoading ||
           nodes.page_node->GetLoadingState() ==
               performance_manager::PageNode::LoadingState::kLoadingTimedOut)) {
        return false;
      }
      return HasExpectedPriority(nodes.frame_node.get(),
                                 nodes.process_node.get(), expected_priority,
                                 expected_reason);
    }));
  }

  void ExpectActiveTabPriority(
      base::Process::Priority expected_priority,
      std::optional<std::string_view> expected_reason = std::nullopt) const {
    ActiveTabNodes nodes = GetActiveTabNodes();
    ASSERT_TRUE(nodes.frame_node);
    ASSERT_TRUE(nodes.process_node);

    EXPECT_TRUE(HasExpectedPriority(nodes.frame_node.get(),
                                    nodes.process_node.get(), expected_priority,
                                    expected_reason));
  }

#if BUILDFLAG(IS_ANDROID)
  std::optional<content::ChildProcessImportance>
  GetActiveTabEffectiveImportance() const {
    content::WebContents* web_contents =
        chrome_test_utils::GetActiveWebContents(this);
    EXPECT_TRUE(web_contents);
    if (!web_contents) {
      return std::nullopt;
    }
    content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
    EXPECT_TRUE(rfh);
    if (!rfh) {
      return std::nullopt;
    }
    content::RenderProcessHost* rph = rfh->GetProcess();
    EXPECT_TRUE(rph);
    if (!rph) {
      return std::nullopt;
    }
    return rph->GetEffectiveImportance();
  }
#endif

 private:
  struct ActiveTabNodes {
    base::WeakPtr<performance_manager::PageNode> page_node;
    base::WeakPtr<performance_manager::FrameNode> frame_node;
    base::WeakPtr<performance_manager::ProcessNode> process_node;
  };

  ActiveTabNodes GetActiveTabNodes() const {
    content::WebContents* web_contents =
        chrome_test_utils::GetActiveWebContents(this);
    EXPECT_TRUE(web_contents);
    if (!web_contents) {
      return {};
    }
    content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
    EXPECT_TRUE(rfh);
    if (!rfh) {
      return {};
    }
    content::RenderProcessHost* rph = rfh->GetProcess();
    EXPECT_TRUE(rph);
    if (!rph) {
      return {};
    }

    return {
        .page_node = performance_manager::PerformanceManager::
            GetPrimaryPageNodeForWebContents(web_contents),
        .frame_node = performance_manager::PerformanceManager::
            GetFrameNodeForRenderFrameHost(rfh),
        .process_node = performance_manager::PerformanceManager::
            GetProcessNodeForRenderProcessHost(rph),
    };
  }

  static bool HasExpectedPriority(
      const performance_manager::FrameNode* frame_node,
      const performance_manager::ProcessNode* process_node,
      base::Process::Priority expected_priority,
      std::optional<std::string_view> expected_reason) {
    content::RenderProcessHost* rph =
        process_node->GetRenderProcessHostProxy().Get();
    if (!rph) {
      return false;
    }
    if (frame_node->GetPriorityAndReason().priority() != expected_priority ||
        process_node->GetPriority() != expected_priority) {
      return false;
    }
    if (expected_reason && !HasPriorityReason(frame_node, *expected_reason)) {
      return false;
    }
#if BUILDFLAG(IS_ANDROID)
    if (expected_priority == base::Process::Priority::kUserBlocking) {
      return rph->GetEffectiveImportance() ==
             content::ChildProcessImportance::IMPORTANT;
    }
    return rph->GetEffectiveImportance() <
           content::ChildProcessImportance::IMPORTANT;
#else
    return rph->GetPriority() == expected_priority;
#endif
  }
};

IN_PROC_BROWSER_TEST_F(
    ForceForegroundPriorityForUrlsPolicyBrowserTest,
    DynamicPolicyForcesForegroundPriorityForMatchingHiddenTab) {
  NavigateAndHideActiveTab("/title1.html");
  WaitForActiveTabPriority(base::Process::Priority::kBestEffort);

#if BUILDFLAG(IS_ANDROID)
  const std::optional<content::ChildProcessImportance> baseline_importance =
      GetActiveTabEffectiveImportance();
  ASSERT_TRUE(baseline_importance.has_value());
  ASSERT_LT(*baseline_importance, content::ChildProcessImportance::IMPORTANT);
#endif

  // A non-matching URL pattern leaves the hidden tab at baseline priority.
  SetForceForegroundUrlsPolicy({"other.com"});
  ExpectActiveTabPriority(base::Process::Priority::kBestEffort);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(GetActiveTabEffectiveImportance(), baseline_importance);
#endif

  // Dynamically adding a matching URL pattern boosts the hidden tab and its
  // renderer process to foreground priority.
  SetForceForegroundUrlsPolicy({"example.com"});
  WaitForActiveTabPriority(base::Process::Priority::kUserBlocking,
                           kForceForegroundReason);

  // Clearing the policy restores baseline priority.
  ClearForceForegroundUrlsPolicy();
  WaitForActiveTabPriority(base::Process::Priority::kBestEffort);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(GetActiveTabEffectiveImportance(), baseline_importance);
#endif
}

IN_PROC_BROWSER_TEST_F(ForceForegroundPriorityForUrlsPolicyBrowserTest,
                       PolicyMatchesUrlPathOnSubsequentNavigation) {
  SetForceForegroundUrlsPolicy({"example.com/title1.html"});

  NavigateAndHideActiveTab("/title2.html");
  WaitForActiveTabPriority(base::Process::Priority::kBestEffort);

  NavigateAndHideActiveTab("/title1.html");
  // Wait for page loading to finish so `kPMLoadingPageVoterV2` cannot mask
  // `ForceForegroundVoterForUrls`.
  WaitForActiveTabPriority(base::Process::Priority::kUserBlocking,
                           kForceForegroundReason,
                           /*wait_for_load_complete=*/true);
}

}  // namespace policy
