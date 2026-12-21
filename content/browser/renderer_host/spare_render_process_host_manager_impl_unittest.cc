// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/spare_render_process_host_manager_impl.h"

#include "base/memory/scoped_refptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "content/browser/site_instance_impl.h"
#include "content/public/browser/process_allocation_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace content {

class SpareRenderProcessHostManagerImplTest : public RenderViewHostTestHarness {
 public:
  SpareRenderProcessHostManagerImplTest()
      : RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    feature_list_.InitAndEnableFeature(kSuppressSpareRendererOnWaivedKillBurst);
  }

  SpareRenderProcessHostManagerImplTest(
      const SpareRenderProcessHostManagerImplTest&) = delete;
  SpareRenderProcessHostManagerImplTest& operator=(
      const SpareRenderProcessHostManagerImplTest&) = delete;

 protected:
  void SetUp() override {
    SetRenderProcessHostFactory(&rph_factory_);
    RenderViewHostTestHarness::SetUp();
    SetContents(nullptr);
    auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
    spare_manager.CleanupSparesForTesting();
    spare_manager.ResetWaivedKillBurstStateForTesting();
  }

  void TearDown() override {
    auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
    spare_manager.CleanupSparesForTesting();
    spare_manager.ResetWaivedKillBurstStateForTesting();
    DeleteContents();
    rph_factory_.GetProcesses()->clear();
    RenderViewHostTestHarness::TearDown();
  }

  base::test::ScopedFeatureList feature_list_;
  MockRenderProcessHostFactory rph_factory_;
};

TEST_F(SpareRenderProcessHostManagerImplTest, WaivedKillBurstSuppression) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();

  // Kills older than the 10 s window age out and do not trigger suppression.
  spare_manager.OnUnexpectedWaivedRendererKill();
  spare_manager.OnUnexpectedWaivedRendererKill();
  task_environment()->FastForwardBy(base::Seconds(11));
  spare_manager.OnUnexpectedWaivedRendererKill();
  spare_manager.OnUnexpectedWaivedRendererKill();
  EXPECT_TRUE(spare_manager.WarmupSpare(browser_context()));
  spare_manager.CleanupSparesForTesting();

  // A 3rd kill within the window enters the 15 s cooldown, suppressing warmup
  // and recording `NoSpareRendererReason::kWaivedKillBurst`.
  spare_manager.OnUnexpectedWaivedRendererKill();
  EXPECT_FALSE(spare_manager.WarmupSpare(browser_context()));

  base::HistogramTester histograms;
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateForTesting(browser_context(),
                                         GURL("http://a.com"));
  EXPECT_EQ(nullptr,
            spare_manager.MaybeTakeSpare(
                browser_context(), site_instance.get(),
                ProcessAllocationContext{ProcessAllocationSource::kTest}));
  histograms.ExpectUniqueSample(
      "BrowserRenderProcessHost.NoSparePresentReason2",
      NoSpareRendererReason::kWaivedKillBurst, 1);
  histograms.ExpectUniqueSample(
      "BrowserRenderProcessHost.NoSpareRenderer.AllocationSource."
      "WaivedKillBurst",
      ProcessAllocationSource::kTest, 1);

  // A kill 2 s later (while the window still has >= 3 kills) extends cooldown
  // by 2 s; an isolated kill 11 s later (after earlier kills age out) does not.
  task_environment()->FastForwardBy(base::Seconds(2));
  spare_manager.OnUnexpectedWaivedRendererKill();
  task_environment()->FastForwardBy(base::Seconds(11));
  spare_manager.OnUnexpectedWaivedRendererKill();

  // Still suppressed 1 s before the extended deadline, then recovers.
  task_environment()->FastForwardBy(base::Seconds(3));
  EXPECT_FALSE(spare_manager.WarmupSpare(browser_context()));

  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(spare_manager.WarmupSpare(browser_context()));
}

}  // namespace content
