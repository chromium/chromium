// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/load_and_extract_content_tool.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "url/gurl.h"

namespace actor {
namespace {

using ::optimization_guide::proto::TabObservation;
using ::testing::_;

class FakeAIPageContentAgent : public blink::mojom::AIPageContentAgent {
 public:
  explicit FakeAIPageContentAgent(content::RenderFrameHost* render_frame_host)
      : frame_token_(render_frame_host->GetGlobalFrameToken()) {
    service_manager::InterfaceProvider::TestApi(
        render_frame_host->GetRemoteInterfaces())
        .SetBinderForName(blink::mojom::AIPageContentAgent::Name_,
                          base::BindRepeating(&FakeAIPageContentAgent::Bind,
                                              base::Unretained(this)));
  }

  ~FakeAIPageContentAgent() override {
    receivers_.Clear();
    if (content::RenderFrameHost* rfh =
            content::RenderFrameHost::FromFrameToken(frame_token_)) {
      service_manager::InterfaceProvider::TestApi test_api(
          rfh->GetRemoteInterfaces());
      if (test_api.HasBinderForName(blink::mojom::AIPageContentAgent::Name_)) {
        test_api.ClearBinderForName(blink::mojom::AIPageContentAgent::Name_);
      }
    }
  }

  void GetAIPageContent(blink::mojom::AIPageContentOptionsPtr options,
                        GetAIPageContentCallback callback) override {
    saved_callbacks_.push_back(std::move(callback));
    if (on_request_) {
      std::move(on_request_).Run();
    }
  }

  void GetImageBytes(int32_t dom_node_id,
                     const blink::DocumentToken& document_token,
                     GetImageBytesCallback callback) override {
    std::move(callback).Run(nullptr);
  }

  void WaitForRequest() {
    if (!saved_callbacks_.empty()) {
      return;
    }
    base::RunLoop run_loop;
    on_request_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void RespondWithValidContent() {
    for (GetAIPageContentCallback& callback :
         std::exchange(saved_callbacks_, {})) {
      auto page_content = blink::mojom::AIPageContent::New();
      page_content->root_node = blink::mojom::AIPageContentNode::New();
      page_content->root_node->content_attributes =
          blink::mojom::AIPageContentAttributes::New();
      page_content->root_node->content_attributes->attribute_type =
          blink::mojom::AIPageContentAttributeType::kRoot;
      page_content->frame_data = blink::mojom::AIPageContentFrameData::New();
      page_content->frame_data->frame_interaction_info =
          blink::mojom::AIPageContentFrameInteractionInfo::New();
      page_content->frame_data->default_line_height_px = 16;
      std::move(callback).Run(std::move(page_content));
    }
  }

 private:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this,
                   mojo::PendingReceiver<blink::mojom::AIPageContentAgent>(
                       std::move(handle)));
  }

  content::GlobalRenderFrameHostToken frame_token_;
  std::vector<GetAIPageContentCallback> saved_callbacks_;
  base::OnceClosure on_request_;
  mojo::ReceiverSet<blink::mojom::AIPageContentAgent> receivers_;
};

}  // namespace

class LoadAndExtractContentToolTest : public testing::Test {
 public:
  LoadAndExtractContentToolTest() {
    scoped_feature_list_.InitWithFeatures(
        {
            features::kGlicActor,
            kGlicActorLoadAndExtractContentTool,
            kGlicActorWithholdEnterpriseBlockedObservations,
        },
        {});
  }
  ~LoadAndExtractContentToolTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(testing_profile_manager_.SetUp());
    profile_ = testing_profile_manager_.CreateTestingProfile("profile");
    ASSERT_TRUE(profile_);

    auto* actor_service = ActorKeyedService::Get(profile_);
    ASSERT_TRUE(actor_service);
    policy_checker_ = std::make_unique<ActorEnterprisePolicyChecker>(profile_);
    task_id_ =
        actor_service->CreateTask(TestTaskSourceInfo(), policy_checker_.get());

    ON_CALL(delegate_, GetProfile())
        .WillByDefault(testing::ReturnRef(*profile_));
    ON_CALL(delegate_, GetJournal())
        .WillByDefault(testing::ReturnRef(actor_service->GetJournal()));
    ON_CALL(delegate_, GetEnterprisePolicyChecker())
        .WillByDefault(testing::ReturnRef(*policy_checker_));
    ON_CALL(delegate_, AddActorSurface(_, _, _))
        .WillByDefault(
            [this](ActorSurfaceHandle handle, bool /*stop_task_on_detach*/,
                   base::OnceCallback<void(mojom::ActionResultPtr)> callback) {
              tracked_surfaces_.insert(handle);
              std::move(callback).Run(MakeOkResult());
            });
    ON_CALL(delegate_, HasActorSurface(_))
        .WillByDefault([this](ActorSurfaceHandle handle) {
          return tracked_surfaces_.contains(handle);
        });
    ON_CALL(delegate_, RemoveActorSurface(_))
        .WillByDefault([this](ActorSurfaceHandle handle) {
          tracked_surfaces_.erase(handle);
        });
  }

  void TearDown() override {
    CloseMockTab();
    if (profile_) {
      if (auto* actor_service = ActorKeyedService::Get(profile_)) {
        if (actor_service->GetTask(task_id_)) {
          actor_service->StopTask(task_id_,
                                  ActorTask::StoppedReason::kTaskComplete);
          WaitForPostedTask();
        }
      }
    }
    policy_checker_.reset();
    profile_ = nullptr;
  }

 protected:
  TestingProfile* profile() { return profile_.get(); }
  content::WebContents* web_contents() { return web_contents_.get(); }

  ActorTask* GetTask() {
    return ActorKeyedService::Get(profile_)->GetTask(task_id_);
  }

  std::unique_ptr<LoadAndExtractContentTool> CreateTool(
      const std::vector<GURL>& urls) {
    return std::make_unique<LoadAndExtractContentTool>(
        task_id_, delegate_, SessionID::NewUnique(), urls);
  }

  void SetBlockedUrl(const std::string& pattern) {
    base::test::TestFuture<void> on_url_lists_updated;
    base::CallbackListSubscription subscription =
        policy_checker_->AddUrlListsUpdateObserver(
            on_url_lists_updated.GetRepeatingCallback());
    base::ListValue blocklist;
    blocklist.Append(pattern);
    profile()->GetPrefs()->SetList(
        glic::prefs::kGlicActuationOnWebBlockedForURLs, std::move(blocklist));
    ASSERT_TRUE(on_url_lists_updated.Wait());
  }

  void PrepareOpenedTab(const GURL& url) {
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
    ASSERT_TRUE(web_contents_);
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents_.get(), url);

    mock_tab_ = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*mock_tab_, GetProfile).WillByDefault(testing::Return(profile_));
    ON_CALL(*mock_tab_, GetContents)
        .WillByDefault(testing::Return(web_contents_.get()));
    ON_CALL(*mock_tab_, Close).WillByDefault([this]() { CloseMockTab(); });
    ActorKeyedService::Get(profile_)->GetSurfaceRegistry().OnTabCreated(
        *mock_tab_);

    last_surface_handle_ = ActorSurfaceHandle::From(mock_tab_->GetHandle());
    ASSERT_FALSE(last_surface_handle_.is_null());
  }

  void TriggerObservation(LoadAndExtractContentTool& tool,
                          ToolResultCallback callback) {
    tool.RunFromDelayForTesting(last_surface_handle_, std::move(callback));
  }

  void DropSurfaceKeepWebContentsAlive() {
    if (mock_tab_ && profile_) {
      if (auto* actor_service = ActorKeyedService::Get(profile_)) {
        actor_service->GetSurfaceRegistry().OnTabWillBeDestroyed(
            mock_tab_->GetHandle());
      }
    }
    mock_tab_.reset();
  }

  void CloseMockTab() {
    DropSurfaceKeepWebContentsAlive();
    web_contents_.reset();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfileManager testing_profile_manager_{
      TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<tabs::MockTabInterface> mock_tab_;
  std::unique_ptr<ActorEnterprisePolicyChecker> policy_checker_;
  testing::NiceMock<MockToolDelegate> delegate_;
  base::flat_set<ActorSurfaceHandle> tracked_surfaces_;
  ActorSurfaceHandle last_surface_handle_;
  TaskId task_id_;
};

TEST_F(LoadAndExtractContentToolTest,
       PreExtractionEnterprisePolicyBlocksObservation) {
  ASSERT_NO_FATAL_FAILURE(SetBlockedUrl("blocked.example.com"));

  const GURL url("https://blocked.example.com/secret");
  std::unique_ptr<LoadAndExtractContentTool> tool = CreateTool({url});

  base::test::TestFuture<ToolResult> invoke_future;
  ASSERT_NO_FATAL_FAILURE(PrepareOpenedTab(url));
  TriggerObservation(*tool, invoke_future.GetCallback());

  ToolResult result = invoke_future.Take();
  EXPECT_TRUE(result.Ok());

  ActorTask* actor_task = GetTask();
  ASSERT_TRUE(actor_task);
  base::test::TestFuture<ToolResult> update_future;
  tool->UpdateTaskAfterInvoke(*actor_task, std::move(result),
                              update_future.GetCallback());
  EXPECT_TRUE(update_future.Get().Ok());

  const std::vector<TabObservation>& observations =
      actor_task->GetAdditionalTabObservations();
  ASSERT_EQ(observations.size(), 1u);
  EXPECT_EQ(observations[0].result(),
            TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE);
  EXPECT_FALSE(observations[0].has_screenshot_result());
  EXPECT_FALSE(observations[0].has_annotated_page_content_result());
  EXPECT_FALSE(observations[0].has_annotated_page_content());
}

TEST_F(LoadAndExtractContentToolTest, SucceedsWhenAllowedByEnterprisePolicy) {
  ASSERT_NO_FATAL_FAILURE(SetBlockedUrl("blocked.example.com"));

  const GURL url("https://allowed.example.com/page");
  std::unique_ptr<LoadAndExtractContentTool> tool = CreateTool({url});

  base::test::TestFuture<ToolResult> invoke_future;
  ASSERT_NO_FATAL_FAILURE(PrepareOpenedTab(url));
  FakeAIPageContentAgent agent(web_contents()->GetPrimaryMainFrame());
  TriggerObservation(*tool, invoke_future.GetCallback());
  agent.WaitForRequest();
  agent.RespondWithValidContent();

  ToolResult result = invoke_future.Take();
  EXPECT_TRUE(result.Ok());

  ActorTask* actor_task = GetTask();
  ASSERT_TRUE(actor_task);
  base::test::TestFuture<ToolResult> update_future;
  tool->UpdateTaskAfterInvoke(*actor_task, std::move(result),
                              update_future.GetCallback());
  EXPECT_TRUE(update_future.Get().Ok());

  const std::vector<TabObservation>& observations =
      actor_task->GetAdditionalTabObservations();
  ASSERT_EQ(observations.size(), 1u);
  EXPECT_EQ(observations[0].result(), TabObservation::TAB_OBSERVATION_OK);
  EXPECT_EQ(observations[0].annotated_page_content_result(),
            TabObservation::ANNOTATED_PAGE_CONTENT_OK);
  EXPECT_TRUE(observations[0].has_annotated_page_content());
}

TEST_F(LoadAndExtractContentToolTest,
       MidExtractionEnterprisePolicyUpdateBlocksObservation) {
  const GURL url("https://allowed.example.com/page");
  std::unique_ptr<LoadAndExtractContentTool> tool = CreateTool({url});

  base::test::TestFuture<ToolResult> invoke_future;
  ASSERT_NO_FATAL_FAILURE(PrepareOpenedTab(url));
  FakeAIPageContentAgent agent(web_contents()->GetPrimaryMainFrame());
  TriggerObservation(*tool, invoke_future.GetCallback());
  agent.WaitForRequest();

  ASSERT_NO_FATAL_FAILURE(SetBlockedUrl("allowed.example.com"));
  agent.RespondWithValidContent();

  ToolResult result = invoke_future.Take();
  EXPECT_TRUE(result.Ok());

  ActorTask* actor_task = GetTask();
  ASSERT_TRUE(actor_task);
  base::test::TestFuture<ToolResult> update_future;
  tool->UpdateTaskAfterInvoke(*actor_task, std::move(result),
                              update_future.GetCallback());
  EXPECT_TRUE(update_future.Get().Ok());

  const std::vector<TabObservation>& observations =
      actor_task->GetAdditionalTabObservations();
  ASSERT_EQ(observations.size(), 1u);
  EXPECT_EQ(observations[0].result(),
            TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE);
  EXPECT_FALSE(observations[0].has_screenshot_result());
  EXPECT_FALSE(observations[0].has_annotated_page_content_result());
  EXPECT_FALSE(observations[0].has_annotated_page_content());
}

TEST_F(LoadAndExtractContentToolTest,
       MidExtractionSameDocumentUrlChangeWithholdsObservation) {
  ASSERT_NO_FATAL_FAILURE(SetBlockedUrl("other.example.com"));

  const GURL url("https://allowed.example.com/page1");
  std::unique_ptr<LoadAndExtractContentTool> tool = CreateTool({url});

  base::test::TestFuture<ToolResult> invoke_future;
  ASSERT_NO_FATAL_FAILURE(PrepareOpenedTab(url));
  FakeAIPageContentAgent agent(web_contents()->GetPrimaryMainFrame());
  TriggerObservation(*tool, invoke_future.GetCallback());
  agent.WaitForRequest();

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://allowed.example.com/page2"),
      web_contents()->GetPrimaryMainFrame())
      ->CommitSameDocument();
  agent.RespondWithValidContent();

  ToolResult result = invoke_future.Take();
  EXPECT_TRUE(result.Ok());

  ActorTask* actor_task = GetTask();
  ASSERT_TRUE(actor_task);
  base::test::TestFuture<ToolResult> update_future;
  tool->UpdateTaskAfterInvoke(*actor_task, std::move(result),
                              update_future.GetCallback());
  EXPECT_TRUE(update_future.Get().Ok());

  const std::vector<TabObservation>& observations =
      actor_task->GetAdditionalTabObservations();
  ASSERT_EQ(observations.size(), 1u);
  EXPECT_EQ(observations[0].result(),
            TabObservation::TAB_OBSERVATION_FETCH_ERROR);
  EXPECT_EQ(observations[0].annotated_page_content_result(),
            TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
  EXPECT_FALSE(observations[0].has_annotated_page_content());
}

TEST_F(LoadAndExtractContentToolTest,
       MidExtractionTabClosedReportsTabWentAway) {
  const GURL url("https://allowed.example.com/page");
  std::unique_ptr<LoadAndExtractContentTool> tool = CreateTool({url});

  base::test::TestFuture<ToolResult> invoke_future;
  ASSERT_NO_FATAL_FAILURE(PrepareOpenedTab(url));
  FakeAIPageContentAgent agent(web_contents()->GetPrimaryMainFrame());
  TriggerObservation(*tool, invoke_future.GetCallback());
  agent.WaitForRequest();

  // Drop the actor surface while keeping `web_contents_` alive so APC
  // succeeds and `OnGotAIPageContent()` must reject via
  // `GetWebContentsIfSurfaceAlive()`.
  DropSurfaceKeepWebContentsAlive();
  agent.RespondWithValidContent();

  ToolResult result = invoke_future.Take();
  EXPECT_TRUE(result.Ok());

  ActorTask* actor_task = GetTask();
  ASSERT_TRUE(actor_task);
  base::test::TestFuture<ToolResult> update_future;
  tool->UpdateTaskAfterInvoke(*actor_task, std::move(result),
                              update_future.GetCallback());
  EXPECT_TRUE(update_future.Get().Ok());

  const std::vector<TabObservation>& observations =
      actor_task->GetAdditionalTabObservations();
  ASSERT_EQ(observations.size(), 1u);
  EXPECT_EQ(observations[0].result(),
            TabObservation::TAB_OBSERVATION_TAB_WENT_AWAY);
  EXPECT_FALSE(observations[0].has_annotated_page_content());
}

}  // namespace actor
