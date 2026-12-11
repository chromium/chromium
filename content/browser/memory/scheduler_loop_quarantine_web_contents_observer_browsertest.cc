// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/memory/scheduler_loop_quarantine_web_contents_observer.h"

#include <algorithm>
#include <string>

#include "base/memory/safety_checks.h"
#include "base/strings/escape.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "content/common/features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/test_host_resolver.h"
#include "content/shell/browser/shell.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "partition_alloc/buildflags.h"

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
#include "base/allocator/partition_alloc_features.h"
#include "base/allocator/partition_alloc_support.h"
#include "partition_alloc/partition_alloc_public_constants.h"
#include "partition_alloc/scheduler_loop_quarantine_support.h"
#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

namespace content {
namespace {
// We currently only test the browser UI thread quarantine, to minimize the
// impact if params get changed we only do the bare minimum config the test
// needs.
constexpr char kQuarantineConfigJson[] = R"(
  {
    "browser": {
      "main": {
        "enable-quarantine":true,
        "activate-lazily":true,
        "branch-capacity-in-bytes":524288
      }
    }
  })";
// The finch jsons requires there be no spaces or new lines for some reason
// (encoded or otherwise).
std::string GetQuarantineConfigJson() {
  std::string config_json;
  base::RemoveChars(kQuarantineConfigJson, " \n", &config_json);
  return base::EscapeQueryParamValue(config_json,
                                     /*use_plus=*/false);
}
}  // namespace

class SchedulerLoopQuarantineWebContentsObserverBrowserTestBase
    : public ContentBrowserTest {
 public:
  SchedulerLoopQuarantineWebContentsObserverBrowserTestBase() {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
    use_partition_alloc_as_malloc_ = true;
#else
    use_partition_alloc_as_malloc_ = false;
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ContentBrowserTest::SetUpOnMainThread();
  }

  WebContents* web_contents() { return shell()->web_contents(); }

 protected:
  bool use_partition_alloc_as_malloc_;
};

class SchedulerLoopQuarantineWebContentsObserverBrowserTest
    : public SchedulerLoopQuarantineWebContentsObserverBrowserTestBase {
 public:
  SchedulerLoopQuarantineWebContentsObserverBrowserTest() {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
    feature_list_.InitWithFeaturesAndParameters(
        {{base::features::kPartitionAllocSchedulerLoopQuarantine,
          std::map<std::string, std::string> {
            { base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name,
              GetQuarantineConfigJson() }
          }},
         { base::features::kPartitionAllocWithAdvancedChecks,
           {} }},
        {});
    // `TestSuite`'s `FeatureListScopedToEachTest::OnTestStart()` calls
    // `ReconfigureAfterFeatureListInit("")` before this fixture constructor
    // overrides `feature_list_`. Re-apply `kQuarantineConfigJson` so the test
    // exercises this config rather than compiled-in defaults or launcher flags.
    base::allocator::PartitionAllocSupport::Get()
        ->ReconfigureMiracleObjectForTesting("");
#else
    feature_list_.InitWithFeatures(
        {},
        {});
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
    // Ensure even when USE_PARTITION_ALLOC_AS_MALLOC is false we use the
    // function and that the string parses properly.
    EXPECT_TRUE(!GetQuarantineConfigJson().empty());
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

// First we test that a web observer doesn't trigger if the feature is disabled.
class SchedulerLoopQuarantineWebContentsObserverBrowserTestDisabled
    : public SchedulerLoopQuarantineWebContentsObserverBrowserTestBase {
 public:
  SchedulerLoopQuarantineWebContentsObserverBrowserTestDisabled() {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
    feature_list_.InitWithFeatures(
        {},
        // Disable preloading `kPrewarm` because it causes the browser to load a
        // webpage before each test starts (during SetUp) which breaks our
        // tests.
        {base::features::kPartitionAllocSchedulerLoopQuarantine,
         base::features::kPartitionAllocWithAdvancedChecks});
    base::allocator::PartitionAllocSupport::Get()
        ->ReconfigureMiracleObjectForTesting("");
#else
    feature_list_.InitWithFeatures(
        {},
        // Disable preloading `kPrewarm` because it causes the browser to load a
        // webpage before each test starts (during SetUp) which breaks our
        // tests.
        {});
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

// Disabled test so everything is EXPECT_FALSE.
IN_PROC_BROWSER_TEST_F(
    SchedulerLoopQuarantineWebContentsObserverBrowserTestDisabled,
    FirstNavigationDoesNotTrigger) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_FALSE(SchedulerLoopQuarantineWebContentsObserver::
                   AlreadyTriggeredReconfiguration());

  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(NavigateToURL(web_contents(), url));

  // If the PartitionAllocAsMalloc is built then this will be true.
  EXPECT_FALSE(SchedulerLoopQuarantineWebContentsObserver::
                   AlreadyTriggeredReconfiguration());
}

// Same test as the disabled one but now EXPECT_EQ if building with
// PartitionAllocAsMalloc & feature enabled.
IN_PROC_BROWSER_TEST_F(SchedulerLoopQuarantineWebContentsObserverBrowserTest,
                       FirstNavigationTriggers) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_FALSE(SchedulerLoopQuarantineWebContentsObserver::
                   AlreadyTriggeredReconfiguration());

  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(NavigateToURL(web_contents(), url));

  // If the PartitionAllocAsMalloc is built then this will be true.
  EXPECT_EQ(use_partition_alloc_as_malloc_,
            SchedulerLoopQuarantineWebContentsObserver::
                AlreadyTriggeredReconfiguration());
}

// Regression test for crbug.com/489892198.
IN_PROC_BROWSER_TEST_F(SchedulerLoopQuarantineWebContentsObserverBrowserTest,
                       FirstNavigationWhilePaused) {
  base::ScopedSafetyChecksExclusion exclusion;
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_FALSE(SchedulerLoopQuarantineWebContentsObserver::
                   AlreadyTriggeredReconfiguration());

  // This used to crash see crbug.com/489892198 (when
  // `use_partition_alloc_as_malloc_` is true), because the quarantine had been
  // paused but we attempted to configure it inside the navigation.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(NavigateToURL(web_contents(), url));

  // If the PartitionAllocAsMalloc is built then this will be true.
  EXPECT_EQ(use_partition_alloc_as_malloc_,
            SchedulerLoopQuarantineWebContentsObserver::
                AlreadyTriggeredReconfiguration());
}

// This helper function, observer, and test only make sense when partition alloc
// is malloc.
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
// By allocating and freeing a pointer we can check if the quarantine is active
// or not.
bool IsQuarantineActive() {
  auto* root = allocator_shim::internal::PartitionAllocMalloc::Allocator();
  CHECK(root != nullptr);
  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch_accessor(
          root);
  void* ptr = root->Alloc(10);
  CHECK(ptr != nullptr);
  CHECK(!branch_accessor.IsQuarantined(ptr));
  // We explicitly request the quarantine here, but if it was paused it might
  // return false.
  root->Free<partition_alloc::FreeFlags::kSchedulerLoopQuarantine>(ptr);
  return branch_accessor.IsQuarantined(ptr);
}

// A helper class that checks mid-navigation whether the quarantine is active
// during ReadyToCommitNavigation.
class TestQuarantineStateWebContentsObserver
    : public WebContentsObserver,
      public WebContentsUserData<TestQuarantineStateWebContentsObserver> {
 public:
  int ready_to_commit_count() const { return ready_to_commit_count_; }

 private:
  TestQuarantineStateWebContentsObserver(WebContents* web_contents,
                                         bool expect_active)
      : WebContentsObserver(web_contents),
        WebContentsUserData<TestQuarantineStateWebContentsObserver>(
            *web_contents),
        expect_active_(expect_active) {}

  void ReadyToCommitNavigation(NavigationHandle* navigation_handle) override {
    ++ready_to_commit_count_;
    EXPECT_EQ(expect_active_, IsQuarantineActive());
  }

  const bool expect_active_;
  int ready_to_commit_count_ = 0;
  friend class WebContentsUserData<TestQuarantineStateWebContentsObserver>;
  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(TestQuarantineStateWebContentsObserver);

class SchedulerLoopQuarantineWebContentsObserverBrowserTestNoExcludeNavigations
    : public SchedulerLoopQuarantineWebContentsObserverBrowserTestBase {
 public:
  SchedulerLoopQuarantineWebContentsObserverBrowserTestNoExcludeNavigations() {
    feature_list_.InitWithFeaturesAndParameters(
        {{base::features::kPartitionAllocSchedulerLoopQuarantine,
          {{base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name,
            GetQuarantineConfigJson()}}},
         {base::features::kPartitionAllocWithAdvancedChecks, {}}},
        {features::kExcludeNavigationsFromSchedulerLoopQuarantine});
    base::allocator::PartitionAllocSupport::Get()
        ->ReconfigureMiracleObjectForTesting("");
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SchedulerLoopQuarantineWebContentsObserverBrowserTest,
                       SecondNavigationPausesQuarantineByDefault) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_FALSE(SchedulerLoopQuarantineWebContentsObserver::
                   AlreadyTriggeredReconfiguration());
  // With `"activate-lazily": true`, the branch starts disabled before the first
  // navigation. Attach `TestQuarantineStateWebContentsObserver` before the
  // first navigation as well so we verify that `QuarantineExclusionHolder`
  // created in `DidStartNavigation()` keeps quarantine paused even right after
  // `ActivateMiracleObject()` runs in `ReadyToCommitNavigation()`.
  EXPECT_FALSE(IsQuarantineActive());
  TestQuarantineStateWebContentsObserver::CreateForWebContents(
      web_contents(), /*expect_active=*/false);

  const GURL url1 = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(NavigateToURL(web_contents(), url1));
  EXPECT_EQ(
      1, TestQuarantineStateWebContentsObserver::FromWebContents(web_contents())
             ->ready_to_commit_count());

  EXPECT_TRUE(SchedulerLoopQuarantineWebContentsObserver::
                  AlreadyTriggeredReconfiguration());
  // With kExcludeNavigationsFromSchedulerLoopQuarantine enabled by default, the
  // observer stays attached after reconfiguration and new WebContents also
  // attach one.
  EXPECT_NE(nullptr,
            SchedulerLoopQuarantineWebContentsObserver::FromWebContents(
                web_contents()));
  Shell* second_shell = CreateBrowser();
  EXPECT_NE(nullptr,
            SchedulerLoopQuarantineWebContentsObserver::FromWebContents(
                second_shell->web_contents()));

  // Before the second navigation starts the quarantine is active.
  EXPECT_TRUE(IsQuarantineActive());
  // With kExcludeNavigationsFromSchedulerLoopQuarantine enabled by default, the
  // second navigation also pauses the quarantine until it finishes.
  const GURL url2 = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(NavigateToURL(web_contents(), url2));
  EXPECT_EQ(
      2, TestQuarantineStateWebContentsObserver::FromWebContents(web_contents())
             ->ready_to_commit_count());
  // After the navigation finishes it should be active again.
  EXPECT_TRUE(IsQuarantineActive());
}

IN_PROC_BROWSER_TEST_F(
    SchedulerLoopQuarantineWebContentsObserverBrowserTestNoExcludeNavigations,
    SecondNavigationDoesNotPauseQuarantineWhenDisabled) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_FALSE(SchedulerLoopQuarantineWebContentsObserver::
                   AlreadyTriggeredReconfiguration());
  // With `"activate-lazily": true`, the branch starts disabled before the first
  // navigation. With `kExcludeNavigationsFromSchedulerLoopQuarantine` disabled,
  // no exclusion is attached in `DidStartNavigation()`, so quarantine is
  // immediately active once `ActivateMiracleObject()` runs in
  // `ReadyToCommitNavigation()`.
  EXPECT_FALSE(IsQuarantineActive());
  TestQuarantineStateWebContentsObserver::CreateForWebContents(
      web_contents(), /*expect_active=*/true);

  const GURL url1 = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(NavigateToURL(web_contents(), url1));
  EXPECT_EQ(
      1, TestQuarantineStateWebContentsObserver::FromWebContents(web_contents())
             ->ready_to_commit_count());

  EXPECT_TRUE(SchedulerLoopQuarantineWebContentsObserver::
                  AlreadyTriggeredReconfiguration());
  // With kExcludeNavigationsFromSchedulerLoopQuarantine disabled, the observer
  // detaches after reconfiguration and new WebContents skip attaching one.
  EXPECT_EQ(nullptr,
            SchedulerLoopQuarantineWebContentsObserver::FromWebContents(
                web_contents()));
  Shell* second_shell = CreateBrowser();
  EXPECT_EQ(nullptr,
            SchedulerLoopQuarantineWebContentsObserver::FromWebContents(
                second_shell->web_contents()));

  // Before, during, and after the second navigation the quarantine stays active
  // when kExcludeNavigationsFromSchedulerLoopQuarantine is disabled.
  EXPECT_TRUE(IsQuarantineActive());
  const GURL url2 = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(NavigateToURL(web_contents(), url2));
  EXPECT_EQ(
      2, TestQuarantineStateWebContentsObserver::FromWebContents(web_contents())
             ->ready_to_commit_count());
  EXPECT_TRUE(IsQuarantineActive());
}
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

IN_PROC_BROWSER_TEST_F(SchedulerLoopQuarantineWebContentsObserverBrowserTest,
                       NewTabNavigationTriggersIfNotTriggered) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_FALSE(SchedulerLoopQuarantineWebContentsObserver::
                   AlreadyTriggeredReconfiguration());

  // Open a new tab, but we ignore about:blank because it doesn't have any
  // website generated content.
  ASSERT_TRUE(NavigateToURL(web_contents(), GURL("about:blank")));

  EXPECT_FALSE(SchedulerLoopQuarantineWebContentsObserver::
                   AlreadyTriggeredReconfiguration());
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  EXPECT_FALSE(IsQuarantineActive());
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

  // Navigate the new tab with content.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(NavigateToURL(web_contents(), url));

  // If the PartitionAllocAsMalloc is built then this will be true.
  EXPECT_EQ(use_partition_alloc_as_malloc_,
            SchedulerLoopQuarantineWebContentsObserver::
                AlreadyTriggeredReconfiguration());
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  EXPECT_TRUE(IsQuarantineActive());
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
}
}  // namespace content
