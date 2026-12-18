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
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/performance_manager/public/graph/frame_node.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/performance_manager/public/graph/process_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/performance_manager/public/priority/priority.h"
#include "components/performance_manager/public/render_process_host_proxy.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/tabs/public/tab_interface.h"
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

constexpr char kForceForegroundForAllReason[] = "Force foreground for all.";

bool HasPriorityReason(const performance_manager::FrameNode* frame_node,
                       std::string_view expected_reason) {
  const char* reason = frame_node->GetPriorityAndReason().reason();
  return reason && std::string_view(reason) == expected_reason;
}

}  // namespace

class ForceForegroundPriorityForAllTabsPolicyBrowserTest
    : public PolicyTest,
      public testing::WithParamInterface<PolicyTest::BooleanPolicy> {
 protected:
  BooleanPolicy policy_state() const { return GetParam(); }

  void SetUpInProcessBrowserTestFixture() override {
    PolicyTest::SetUpInProcessBrowserTestFixture();
    ApplyPolicies();
  }

  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());

    TabListInterface* tab_list = GetTabListInterface();
    ASSERT_TRUE(tab_list);
    content::WebContents* background_contents =
        chrome_test_utils::GetActiveWebContents(this);
    ASSERT_TRUE(background_contents);
    background_web_contents_ = background_contents->GetWeakPtr();

    // Open a second foreground tab so `background_web_contents_` remains a
    // genuine background tab even if the test window receives focus/activation
    // events from the window manager.
    tabs::TabInterface* foreground_tab =
        tab_list->OpenTab(GURL("about:blank"), /*index=*/-1);
    ASSERT_TRUE(foreground_tab);
    ASSERT_NE(background_contents, foreground_tab->GetContents());
    ASSERT_EQ(background_contents->GetVisibility(),
              content::Visibility::HIDDEN);
  }

  void ApplyPolicies(
      std::initializer_list<std::string_view> url_patterns = {}) {
    PolicyMap policies;
    if (policy_state() != BooleanPolicy::kNotConfigured) {
      policies.Set(
          key::kForceForegroundPriorityForAllTabs, POLICY_LEVEL_MANDATORY,
          POLICY_SCOPE_MACHINE, POLICY_SOURCE_CLOUD,
          base::Value(policy_state() == BooleanPolicy::kTrue), nullptr);
    }
    if (url_patterns.size() > 0) {
      base::ListValue list;
      for (std::string_view pattern : url_patterns) {
        list.Append(pattern);
      }
      SetPolicy(&policies, key::kForceForegroundPriorityForUrls,
                base::Value(std::move(list)));
    }
    UpdateProviderPolicy(policies);
  }

  void NavigateBackgroundTab(std::string_view host,
                             std::string_view relative_url) {
    ASSERT_TRUE(background_web_contents_);
    ASSERT_TRUE(chrome_test_utils::NavigateToURL(
        background_web_contents_.get(),
        embedded_test_server()->GetURL(host, relative_url)));
    ASSERT_EQ(background_web_contents_->GetVisibility(),
              content::Visibility::HIDDEN);
  }

  void WaitForBackgroundTabPriority(
      base::Process::Priority expected_priority,
      std::optional<std::string_view> expected_reason = std::nullopt,
      bool wait_for_load_complete = true) const {
    BackgroundTabNodes nodes = GetBackgroundTabNodes();
    ASSERT_TRUE(nodes.page_node);
    ASSERT_TRUE(nodes.frame_node);
    ASSERT_TRUE(nodes.process_node);

    ASSERT_TRUE(base::test::RunUntil([&nodes, wait_for_load_complete,
                                      expected_priority, &expected_reason]() {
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

 private:
  struct BackgroundTabNodes {
    base::WeakPtr<const performance_manager::PageNode> page_node;
    base::WeakPtr<const performance_manager::FrameNode> frame_node;
    base::WeakPtr<const performance_manager::ProcessNode> process_node;
  };

  BackgroundTabNodes GetBackgroundTabNodes() const {
    EXPECT_TRUE(background_web_contents_);
    if (!background_web_contents_) {
      return {};
    }
    content::RenderFrameHost* rfh =
        background_web_contents_->GetPrimaryMainFrame();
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
            GetPrimaryPageNodeForWebContents(background_web_contents_.get()),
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

  base::WeakPtr<content::WebContents> background_web_contents_;
};

IN_PROC_BROWSER_TEST_P(ForceForegroundPriorityForAllTabsPolicyBrowserTest,
                       HiddenTabPriorityMatchesPolicy) {
  const bool all_tabs_enabled = policy_state() == BooleanPolicy::kTrue;
  const base::Process::Priority expected_priority =
      all_tabs_enabled ? base::Process::Priority::kUserBlocking
                       : base::Process::Priority::kBestEffort;
  const std::optional<std::string_view> expected_reason =
      all_tabs_enabled
          ? std::optional<std::string_view>(kForceForegroundForAllReason)
          : std::nullopt;

  NavigateBackgroundTab("example.com", "/title1.html");
  WaitForBackgroundTabPriority(expected_priority, expected_reason);

  NavigateBackgroundTab("other.com", "/title2.html");
  WaitForBackgroundTabPriority(expected_priority, expected_reason);
}

IN_PROC_BROWSER_TEST_P(ForceForegroundPriorityForAllTabsPolicyBrowserTest,
                       TakesPrecedenceOverForceForegroundPriorityForUrls) {
  static constexpr char kForceForegroundForUrlsReason[] =
      "Force foreground for URLs.";
  ApplyPolicies({"example.com"});

  const bool all_tabs_enabled = policy_state() == BooleanPolicy::kTrue;
  const base::Process::Priority non_matching_priority =
      all_tabs_enabled ? base::Process::Priority::kUserBlocking
                       : base::Process::Priority::kBestEffort;
  const std::optional<std::string_view> non_matching_reason =
      all_tabs_enabled
          ? std::optional<std::string_view>(kForceForegroundForAllReason)
          : std::nullopt;

  NavigateBackgroundTab("example.com", "/title1.html");
  WaitForBackgroundTabPriority(base::Process::Priority::kUserBlocking,
                               all_tabs_enabled
                                   ? kForceForegroundForAllReason
                                   : kForceForegroundForUrlsReason);

  NavigateBackgroundTab("other.com", "/title2.html");
  WaitForBackgroundTabPriority(non_matching_priority, non_matching_reason);

  // Dynamically update the URL list while keeping the startup all-tabs
  // policy intact. When all-tabs is enabled,
  // `ProfileForceForegroundPriorityListHelper` is skipped and updating URLs
  // must not crash or alter priority.
  ApplyPolicies({"other.com"});
  WaitForBackgroundTabPriority(base::Process::Priority::kUserBlocking,
                               all_tabs_enabled
                                   ? kForceForegroundForAllReason
                                   : kForceForegroundForUrlsReason);

  NavigateBackgroundTab("example.com", "/title1.html");
  WaitForBackgroundTabPriority(non_matching_priority, non_matching_reason);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ForceForegroundPriorityForAllTabsPolicyBrowserTest,
    testing::Values(PolicyTest::BooleanPolicy::kNotConfigured,
                    PolicyTest::BooleanPolicy::kFalse,
                    PolicyTest::BooleanPolicy::kTrue),
    [](const testing::TestParamInfo<PolicyTest::BooleanPolicy>& info) {
      switch (info.param) {
        case PolicyTest::BooleanPolicy::kNotConfigured:
          return "NotConfigured";
        case PolicyTest::BooleanPolicy::kFalse:
          return "Disabled";
        case PolicyTest::BooleanPolicy::kTrue:
          return "Enabled";
      }
    });

}  // namespace policy
