// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/performance_manager/policies/termination_target_policy.h"

#include <memory>

#include "base/byte_size.h"
#include "chrome/browser/performance_manager/mechanisms/termination_target_setter.h"
#include "chrome/browser/performance_manager/policies/discard_eligibility_policy.h"
#include "chrome/browser/performance_manager/test_support/page_discarding_utils.h"
#include "chrome/test/base/testing_profile.h"
#include "components/performance_manager/graph/process_node_impl.h"
#include "components/performance_manager/public/render_process_host_id.h"
#include "components/performance_manager/public/render_process_host_proxy.h"
#include "content/public/test/mock_render_process_host.h"

namespace performance_manager {

namespace {

class LenientMockTerminationTargetSetter : public TerminationTargetSetter {
 public:
  LenientMockTerminationTargetSetter() = default;
  ~LenientMockTerminationTargetSetter() override = default;
  LenientMockTerminationTargetSetter(
      const LenientMockTerminationTargetSetter& other) = delete;
  LenientMockTerminationTargetSetter& operator=(
      const LenientMockTerminationTargetSetter&) = delete;

  MOCK_METHOD1(SetTerminationTarget, void(const ProcessNode*));

 private:
};
using MockTerminationTargetSetter =
    ::testing::StrictMock<LenientMockTerminationTargetSetter>;

class TerminationTargetPolicyTest : public GraphTestHarness {
 public:
  TerminationTargetPolicyTest() = default;
  ~TerminationTargetPolicyTest() override = default;

  void SetUp() override {
    GraphTestHarness::SetUp();

    auto termination_target_setter =
        std::make_unique<MockTerminationTargetSetter>();
    termination_target_setter_ = termination_target_setter.get();
    graph()->PassToGraph(std::make_unique<TerminationTargetPolicy>(
        std::move(termination_target_setter)));

    auto eligibility_policy =
        std::make_unique<policies::DiscardEligibilityPolicy>();
    eligibility_policy->SetNoDiscardPatternsForProfile(base::UnguessableToken(),
                                                       {});

    graph()->PassToGraph(std::move(eligibility_policy));
  }

  void TearDown() override {
    termination_target_setter_ = nullptr;
    policy_.reset();

    GraphTestHarness::TearDown();
  }

  raw_ptr<MockTerminationTargetSetter> termination_target_setter_ = nullptr;

 private:
  std::unique_ptr<TerminationTargetPolicy> policy_;
};

}  // namespace

TEST_F(TerminationTargetPolicyTest, Basic) {
  AdvanceClock(base::Milliseconds(1));

  // Old, small, non-discardable
  auto process1 = CreateRendererProcessNode();
  process1->SetProcess(base::Process::Current(), base::TimeTicks::Now());
  auto page1 = CreateNode<PageNodeImpl>();
  auto frame1 = CreateFrameNodeAutoId(process1.get(), page1.get());
  testing::MakePageNodeDiscardable(page1.get(), task_env());
  process1->set_private_footprint(base::MiB(2));
  page1->SetIsAudible(true);

  // Old, small, discardable, same process as `page1`
  auto page2 = CreateNode<PageNodeImpl>();
  auto frame2 = CreateFrameNodeAutoId(process1.get(), page2.get());
  testing::MakePageNodeDiscardable(page2.get(), task_env());
  AdvanceClock(base::Milliseconds(1));

  // Large, discardable
  auto process3 = CreateRendererProcessNode();
  process3->SetProcess(base::Process::Current(), base::TimeTicks::Now());
  auto page3 = CreateNode<PageNodeImpl>();
  auto frame3 = CreateFrameNodeAutoId(process3.get(), page3.get());
  testing::MakePageNodeDiscardable(page3.get(), task_env());
  process3->set_private_footprint(base::MiB(600));
  AdvanceClock(base::Milliseconds(1));

  // Recent, small, discardable
  auto process4 = CreateRendererProcessNode();
  process4->SetProcess(base::Process::Current(), base::TimeTicks::Now());
  auto page4 = CreateNode<PageNodeImpl>();
  auto frame4 = CreateFrameNodeAutoId(process4.get(), page4.get());
  testing::MakePageNodeDiscardable(page4.get(), task_env());
  process4->set_private_footprint(base::MiB(80));
  AdvanceClock(base::Milliseconds(1));

  // Not a renderer
  auto process5 = CreateNode<ProcessNodeImpl>(BrowserProcessNodeTag{});
  process5->SetProcess(base::Process::Current(), base::TimeTicks::Now());
  AdvanceClock(base::Milliseconds(1));

  // Renderer without a valid process handle
  auto process6 = CreateRendererProcessNode();
  AdvanceClock(base::Milliseconds(1));

  // Verify that termination targets are set correctly.
  EXPECT_CALL(*termination_target_setter_,
              SetTerminationTarget(process3.get()));
  GetSystemNode()->OnProcessMemoryMetricsAvailable();
  ::testing::Mock::VerifyAndClearExpectations(termination_target_setter_);

  EXPECT_CALL(*termination_target_setter_,
              SetTerminationTarget(process4.get()));
  frame3.reset();
  page3.reset();
  process3.reset();
  ::testing::Mock::VerifyAndClearExpectations(termination_target_setter_);

  EXPECT_CALL(*termination_target_setter_,
              SetTerminationTarget(process1.get()));
  frame1.reset();
  page1.reset();
  ::testing::Mock::VerifyAndClearExpectations(termination_target_setter_);

  EXPECT_CALL(*termination_target_setter_,
              SetTerminationTarget(process4.get()));
  page2->SetIsVisible(true);
  page2->SetIsVisible(false);
  ::testing::Mock::VerifyAndClearExpectations(termination_target_setter_);

  frame2.reset();
  EXPECT_CALL(*termination_target_setter_,
              SetTerminationTarget(process1.get()));
  page2.reset();
  ::testing::Mock::VerifyAndClearExpectations(termination_target_setter_);

  EXPECT_CALL(*termination_target_setter_,
              SetTerminationTarget(process4.get()));
  process1.reset();
  ::testing::Mock::VerifyAndClearExpectations(termination_target_setter_);

  EXPECT_CALL(*termination_target_setter_, SetTerminationTarget(nullptr));
  frame4.reset();
  page4.reset();
  process4.reset();
  ::testing::Mock::VerifyAndClearExpectations(termination_target_setter_);
}

TEST_F(TerminationTargetPolicyTest, IgnoreTopChromeWebUI) {
  AdvanceClock(base::Milliseconds(1));

  TestingProfile profile;

  // Back every process node in this test with a MockRenderProcessHost so that
  // RenderProcessHostIds cannot collide with synthetic test IDs.
  content::MockRenderProcessHost top_chrome_rph(&profile);
  top_chrome_rph.SetIsForTopChromeWebUI(true);
  content::MockRenderProcessHost regular_rph(&profile);

  // Large, frame-less Top Chrome WebUI process. Without the Top Chrome WebUI
  // exclusion, it would outrank every small process (due to >100MB PMF, empty
  // frame list defaulting to discardable, and zero last_visible_time).
  auto top_chrome_process =
      CreateRendererProcessNode(RenderProcessHostProxy::CreateForTesting(
          RenderProcessHostId(top_chrome_rph.GetID())));
  top_chrome_process->SetProcess(base::Process::Current(),
                                 base::TimeTicks::Now());
  top_chrome_process->set_private_footprint(base::MiB(600));

  // When only the Top Chrome WebUI process exists, no termination target is
  // set.
  GetSystemNode()->OnProcessMemoryMetricsAvailable();
  ::testing::Mock::VerifyAndClearExpectations(termination_target_setter_);

  // Add a small, visible, non-discardable regular tab renderer. It should be
  // selected over the large Top Chrome WebUI process.
  auto regular_process =
      CreateRendererProcessNode(RenderProcessHostProxy::CreateForTesting(
          RenderProcessHostId(regular_rph.GetID())));
  regular_process->SetProcess(base::Process::Current(), base::TimeTicks::Now());
  regular_process->set_private_footprint(base::MiB(2));
  auto regular_page = CreateNode<PageNodeImpl>();
  auto regular_frame =
      CreateFrameNodeAutoId(regular_process.get(), regular_page.get());
  testing::MakePageNodeDiscardable(regular_page.get(), task_env());
  regular_page->SetIsAudible(true);

  EXPECT_CALL(*termination_target_setter_,
              SetTerminationTarget(regular_process.get()));
  regular_page->SetIsVisible(true);
  ::testing::Mock::VerifyAndClearExpectations(termination_target_setter_);

  // Attaching a Top Chrome WebUI page (both visible and then hidden, e.g.,
  // WebUI toolbar entering fullscreen) to the large Top Chrome WebUI process
  // still does not make it a valid target.
  auto top_chrome_page = CreateNode<PageNodeImpl>();
  top_chrome_page->SetType(PageType::kNonTabWebUI);
  auto top_chrome_frame =
      CreateFrameNodeAutoId(top_chrome_process.get(), top_chrome_page.get());
  top_chrome_page->SetIsVisible(true);
  top_chrome_page->SetIsVisible(false);
  GetSystemNode()->OnProcessMemoryMetricsAvailable();
  ::testing::Mock::VerifyAndClearExpectations(termination_target_setter_);

  // Removing the regular renderer leaves only the Top Chrome WebUI process, so
  // the termination target must be cleared rather than falling back to it.
  EXPECT_CALL(*termination_target_setter_, SetTerminationTarget(nullptr));
  regular_frame.reset();
  regular_page.reset();
  regular_process.reset();
  ::testing::Mock::VerifyAndClearExpectations(termination_target_setter_);

  top_chrome_frame.reset();
  top_chrome_page.reset();
  top_chrome_process.reset();
}

}  // namespace performance_manager
