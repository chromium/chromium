// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/byte_size.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/memory/enterprise_memory_limit_pref_observer.h"
#include "chrome/browser/performance_manager/policies/discard_eligibility_policy.h"
#include "chrome/browser/performance_manager/policies/policy_features.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_observer.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_source.h"
#include "chrome/browser/resource_coordinator/utils.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/memory_pressure/multi_source_memory_pressure_monitor.h"
#include "components/performance_manager/graph/page_node_impl.h"
#include "components/performance_manager/graph/process_node_impl.h"
#include "components/performance_manager/graph/system_node_impl.h"
#include "components/performance_manager/public/features.h"
#include "components/performance_manager/public/graph/graph.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/performance_manager/public/graph/process_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/performance_manager/public/resource_attribution/memory_measurement_delegate.h"
#include "components/performance_manager/test_support/resource_attribution/measurement_delegates.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"

namespace performance_manager::policies {

namespace {

// Waits for any tab's LifecycleUnit to transition to DISCARDED.
class TabDiscardWaiter : public resource_coordinator::LifecycleUnitObserver {
 public:
  TabDiscardWaiter() {
    resource_coordinator::GetTabLifecycleUnitSource()->AddLifecycleObserver(
        this);
  }
  ~TabDiscardWaiter() override {
    resource_coordinator::GetTabLifecycleUnitSource()->RemoveLifecycleObserver(
        this);
  }

  void Wait() {
    if (!discarded_) {
      run_loop_.Run();
    }
  }

 private:
  void OnLifecycleUnitStateChanged(
      resource_coordinator::LifecycleUnit* lifecycle_unit,
      ::mojom::LifecycleUnitState last_state) override {
    if (lifecycle_unit->GetState() == ::mojom::LifecycleUnitState::DISCARDED) {
      discarded_ = true;
      run_loop_.Quit();
    }
  }

  bool discarded_ = false;
  base::RunLoop run_loop_;
};

bool IsTabDiscarded(content::WebContents* contents) {
  auto* external =
      resource_coordinator::TabLifecycleUnitExternal::FromWebContents(contents);
  return external &&
         external->GetTabState() == ::mojom::LifecycleUnitState::DISCARDED;
}

void FlushCurrentSequence() {
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

void ResetAllProcessNodeMemory(Graph* graph) {
  for (const ProcessNode* node : graph->GetAllProcessNodes()) {
    ProcessNodeImpl* impl = ProcessNodeImpl::FromNode(node);
    impl->set_resident_set(base::ByteSize());
    impl->set_private_footprint(base::ByteSize());
  }
}

class EnterpriseMemoryLimitBrowserTest : public policy::PolicyTest {
 protected:
  EnterpriseMemoryLimitBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{performance_manager::features::
                                  kUrgentPageDiscarding},
        /*disabled_features=*/{
            performance_manager::features::kDisableTabDiscarding,
            performance_manager::features::kDiscardOnCommitLimit,
            performance_manager::features::kSustainedPMUrgentDiscarding});
  }

  void SetUpOnMainThread() override {
    policy::PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());

    ASSERT_TRUE(
        memory::EnterpriseMemoryLimitPrefObserver::PlatformIsSupported());
    // BrowserMainLoop skips creating MultiSourceMemoryPressureMonitor under
    // --test-type=browser; install one without starting the OS voter so host
    // memory conditions never affect the test.
    if (!memory_pressure::MultiSourceMemoryPressureMonitor::Get()) {
      monitor_ =
          std::make_unique<memory_pressure::MultiSourceMemoryPressureMonitor>();
    }
    // Prevent ProcessMetricsDecorator's async QueryOnce() from reading live
    // process memory and overwriting synthetic ProcessNode values mid-test.
    resource_attribution::MemoryMeasurementDelegate::
        SetDelegateFactoryForTesting(PerformanceManager::GetGraph(),
                                     &memory_delegate_factory_);
    pref_observer_ =
        std::make_unique<memory::EnterpriseMemoryLimitPrefObserver>(
            g_browser_process->local_state());
  }

  void TearDownOnMainThread() override {
    pref_observer_.reset();
    resource_attribution::MemoryMeasurementDelegate::
        SetDelegateFactoryForTesting(PerformanceManager::GetGraph(), nullptr);
    monitor_.reset();
    policy::PolicyTest::TearDownOnMainThread();
  }

  void SetTotalMemoryLimitPolicy(std::optional<int> limit_mb) {
    policy::PolicyMap policies;
    if (limit_mb.has_value()) {
      SetPolicy(&policies, policy::key::kTotalMemoryLimitMb,
                base::Value(*limit_mb));
    }
    UpdateProviderPolicy(policies);
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  resource_attribution::FakeMemoryMeasurementDelegateFactory
      memory_delegate_factory_;
  std::unique_ptr<memory_pressure::MultiSourceMemoryPressureMonitor> monitor_;
  std::unique_ptr<memory::EnterpriseMemoryLimitPrefObserver> pref_observer_;
};

IN_PROC_BROWSER_TEST_F(EnterpriseMemoryLimitBrowserTest,
                       ExceedingPolicyLimitUrgentlyDiscardsBackgroundTab) {
  const GURL fg_url = embedded_test_server()->GetURL("/title1.html");
  const GURL bg_url = embedded_test_server()->GetURL("/title2.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), fg_url));
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), bg_url, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  TabStripModel* const tab_strip = browser()->GetTabStripModel();
  ASSERT_EQ(tab_strip->count(), 2);
  ASSERT_EQ(tab_strip->active_index(), 0);

  Graph* const graph = PerformanceManager::GetGraph();
  auto* const eligibility_policy =
      DiscardEligibilityPolicy::GetFromGraph(graph);
  ASSERT_TRUE(eligibility_policy);

  // Age the background tab past the 10-minute recent-visibility protection
  // window while leaving the active foreground tab genuinely protected.
  base::WeakPtr<PageNode> fg_page =
      PerformanceManager::GetPrimaryPageNodeForWebContents(
          tab_strip->GetWebContentsAt(0));
  base::WeakPtr<PageNode> bg_page =
      PerformanceManager::GetPrimaryPageNodeForWebContents(
          tab_strip->GetWebContentsAt(1));
  ASSERT_TRUE(fg_page);
  ASSERT_TRUE(bg_page);
  PageNodeImpl::FromNode(bg_page.get())
      ->SetLastVisibilityChangeTimeForTesting(
          base::TimeTicks::Now() -
          internal::kNonVisiblePagesUrgentProtectionTime - base::Minutes(1));
  EXPECT_EQ(eligibility_policy->CanDiscard(
                fg_page.get(), DiscardEligibilityPolicy::DiscardReason::URGENT),
            CanDiscardResult::kProtected);
  EXPECT_EQ(eligibility_policy->CanDiscard(
                bg_page.get(), DiscardEligibilityPolicy::DiscardReason::URGENT),
            CanDiscardResult::kEligible);

  // Apply the TotalMemoryLimitMb enterprise policy (1024 MiB).
  PrefService* const local_state = g_browser_process->local_state();
  EXPECT_FALSE(
      local_state->FindPreference(prefs::kTotalMemoryLimitMb)->IsManaged());
  EXPECT_FALSE(pref_observer_->IsRunningForTesting());

  SetTotalMemoryLimitPolicy(1024);
  const PrefService::Preference* const pref =
      local_state->FindPreference(prefs::kTotalMemoryLimitMb);
  ASSERT_TRUE(pref->IsManaged());
  EXPECT_EQ(pref->GetValue()->GetInt(), 1024);
  EXPECT_TRUE(pref_observer_->IsRunningForTesting());
  EXPECT_EQ(pref_observer_->GetLimitMbForTesting(), 1024u);
  EXPECT_TRUE(resource_coordinator::GetTabLifecycleUnitSource()
                  ->memory_limit_enterprise_policy());

  base::WeakPtr<ProcessNode> browser_process_node =
      PerformanceManager::GetProcessNodeForBrowserProcess();
  ASSERT_TRUE(browser_process_node);
  ProcessNodeImpl* const browser_proc =
      ProcessNodeImpl::FromNode(browser_process_node.get());
  auto* const pressure_monitor =
      memory_pressure::MultiSourceMemoryPressureMonitor::Get();
  ASSERT_TRUE(pressure_monitor);

  // Memory usage below 1024 MiB must not trigger critical pressure or discard
  // tabs. On Linux, also verify that inflated shared VmRSS above the limit
  // does not trigger discarding when private footprint stays under the limit.
  ResetAllProcessNodeMemory(graph);
#if BUILDFLAG(IS_LINUX)
  browser_proc->set_resident_set(base::MiB(2048));
  browser_proc->set_private_footprint(base::MiB(512));
#else
  browser_proc->set_resident_set(base::MiB(512));
#endif
  SystemNodeImpl::FromNode(graph->GetSystemNode())
      ->OnProcessMemoryMetricsAvailable();
  FlushCurrentSequence();
  EXPECT_EQ(
      pressure_monitor->aggregator_for_testing()->EvaluateVotesForTesting(),
      base::MEMORY_PRESSURE_LEVEL_NONE);
  EXPECT_FALSE(IsTabDiscarded(tab_strip->GetWebContentsAt(0)));
  EXPECT_FALSE(IsTabDiscarded(tab_strip->GetWebContentsAt(1)));

  // Exceeding 1024 MiB triggers critical memory pressure and urgently discards
  // the background tab while preserving the active foreground tab.
  TabDiscardWaiter discard_waiter;
  ResetAllProcessNodeMemory(graph);
#if BUILDFLAG(IS_LINUX)
  browser_proc->set_private_footprint(base::MiB(1536));
#else
  browser_proc->set_resident_set(base::MiB(1536));
#endif
  SystemNodeImpl::FromNode(graph->GetSystemNode())
      ->OnProcessMemoryMetricsAvailable();
  discard_waiter.Wait();

  EXPECT_EQ(
      pressure_monitor->aggregator_for_testing()->EvaluateVotesForTesting(),
      base::MEMORY_PRESSURE_LEVEL_CRITICAL);
  EXPECT_FALSE(IsTabDiscarded(tab_strip->GetWebContentsAt(0)));
  EXPECT_TRUE(IsTabDiscarded(tab_strip->GetWebContentsAt(1)));
  EXPECT_TRUE(tab_strip->GetWebContentsAt(1)->WasDiscarded());

  // Dropping back below the limit clears critical memory pressure.
  ResetAllProcessNodeMemory(graph);
#if BUILDFLAG(IS_LINUX)
  browser_proc->set_private_footprint(base::MiB(512));
#else
  browser_proc->set_resident_set(base::MiB(512));
#endif
  SystemNodeImpl::FromNode(graph->GetSystemNode())
      ->OnProcessMemoryMetricsAvailable();
  FlushCurrentSequence();
  EXPECT_EQ(
      pressure_monitor->aggregator_for_testing()->EvaluateVotesForTesting(),
      base::MEMORY_PRESSURE_LEVEL_NONE);

  // Clearing the policy while CRITICAL stops the evaluator, resets the memory
  // pressure vote to NONE, and clears the enterprise policy flag.
  ResetAllProcessNodeMemory(graph);
#if BUILDFLAG(IS_LINUX)
  browser_proc->set_private_footprint(base::MiB(1536));
#else
  browser_proc->set_resident_set(base::MiB(1536));
#endif
  SystemNodeImpl::FromNode(graph->GetSystemNode())
      ->OnProcessMemoryMetricsAvailable();
  FlushCurrentSequence();
  EXPECT_EQ(
      pressure_monitor->aggregator_for_testing()->EvaluateVotesForTesting(),
      base::MEMORY_PRESSURE_LEVEL_CRITICAL);

  SetTotalMemoryLimitPolicy(std::nullopt);
  EXPECT_FALSE(
      local_state->FindPreference(prefs::kTotalMemoryLimitMb)->IsManaged());
  EXPECT_FALSE(pref_observer_->IsRunningForTesting());
  EXPECT_EQ(
      pressure_monitor->aggregator_for_testing()->EvaluateVotesForTesting(),
      base::MEMORY_PRESSURE_LEVEL_NONE);
  EXPECT_FALSE(resource_coordinator::GetTabLifecycleUnitSource()
                   ->memory_limit_enterprise_policy());
}

}  // namespace

}  // namespace performance_manager::policies
