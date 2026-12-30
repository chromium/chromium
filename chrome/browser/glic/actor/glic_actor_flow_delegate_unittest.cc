// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/actor/glic_actor_flow_delegate.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/actor/glic_actor_task_manager.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/glic_enums.mojom.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/actor/core/task_id.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

using ::testing::_;
using ::testing::Return;

TEST(GlicActorFlowDelegateTest, ShowsBrowserUi) {
  GlicActorFlowDelegate flow_delegate;
  EXPECT_TRUE(flow_delegate.GetUiOptions().show_browser_ui);
}

TEST(GlicActorFlowDelegateTest, ShowsInTaskActivityUi) {
  GlicActorFlowDelegate flow_delegate;
  EXPECT_TRUE(flow_delegate.GetUiOptions().show_in_task_activity_ui);
}

TEST(GlicActorFlowDelegateTest, ShowsBackgroundUi) {
  GlicActorFlowDelegate flow_delegate;
  EXPECT_TRUE(flow_delegate.GetUiOptions().show_background_ui);
}

TEST(GlicActorFlowDelegateTest, GetWeakPtrInvalidatedOnDestruction) {
  auto flow_delegate = std::make_unique<GlicActorFlowDelegate>();
  base::WeakPtr<actor::ActorFlowDelegate> weak_ptr =
      flow_delegate->GetWeakPtr();
  EXPECT_EQ(weak_ptr.get(), flow_delegate.get());

  flow_delegate.reset();
  EXPECT_FALSE(weak_ptr);
}

class FakeGlicActorTaskManagerDelegate : public GlicActorTaskManager::Delegate {
 public:
  // GlicActorTaskManager::Delegate:
  std::optional<std::string> conversation_id() const override {
    return "test-conversation-id";
  }
  void OnTabAddedToTask(actor::TaskId task_id,
                        const tabs::TabInterface::Handle& tab_handle) override {
  }
  void OnTaskIdChanged(std::optional<int> task_id) override {}
};

class GlicActorFlowDelegateTakeOverTest : public testing::Test {
 public:
  GlicActorFlowDelegateTakeOverTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kGlicActor, features::kGlicActorPolicyControlExemption}, {});
  }

  // testing::Test:
  void SetUp() override {
    glic_profile_manager_ = std::make_unique<GlicProfileManager>();
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());
    TestingProfile::TestingFactories factories;
    factories.emplace_back(
        GlicKeyedServiceFactory::GetInstance(),
        base::BindOnce(
            &GlicActorFlowDelegateTakeOverTest::BuildMockGlicKeyedService,
            base::Unretained(this)));
    profile_ = profile_manager_->CreateTestingProfile("test-profile",
                                                      std::move(factories));
    mock_browser_window_ =
        std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();
    ON_CALL(*mock_browser_window_, GetProfile())
        .WillByDefault(Return(profile_.get()));
  }

  void TearDown() override {
    mock_browser_window_.reset();
    profile_ = nullptr;
    profile_manager_.reset();
    glic_profile_manager_.reset();
  }

 protected:
  Profile* profile() { return profile_; }

  MockGlicKeyedService* GetMockGlicService() {
    return static_cast<MockGlicKeyedService*>(
        GlicKeyedServiceFactory::GetGlicKeyedService(profile_,
                                                     /*create=*/true));
  }

  MockBrowserWindowInterface& mock_browser_window() {
    return *mock_browser_window_;
  }

 private:
  std::unique_ptr<KeyedService> BuildMockGlicKeyedService(
      content::BrowserContext* context) const {
    Profile* profile = Profile::FromBrowserContext(context);
    return std::make_unique<testing::NiceMock<MockGlicKeyedService>>(
        profile, IdentityManagerFactory::GetForProfile(profile),
        profile_manager_->profile_manager(), glic_profile_manager_.get(),
        /*contextual_cueing_service=*/nullptr,
        /*actor_keyed_service=*/nullptr);
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass_;
  std::unique_ptr<GlicProfileManager> glic_profile_manager_;
  std::unique_ptr<TestingProfileManager> profile_manager_;
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<testing::NiceMock<MockBrowserWindowInterface>>
      mock_browser_window_;
};

TEST_F(GlicActorFlowDelegateTakeOverTest, OnTaskTakenOverShowsGlicUi) {
  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetBrowserWindowInterface())
      .WillByDefault(Return(&mock_browser_window()));

  EXPECT_CALL(
      *GetMockGlicService(),
      ShowUI(&mock_browser_window(), mojom::InvocationSource::kHandoffButton))
      .Times(1);

  GlicActorFlowDelegate flow_delegate;
  flow_delegate.OnTaskTakenOver(actor::TaskId(1), mock_tab.GetHandle());
}

TEST_F(GlicActorFlowDelegateTakeOverTest,
       OnTaskTakenOverIgnoresInvalidOrDetachedTab) {
  tabs::MockTabInterface detached_tab;
  ON_CALL(detached_tab, GetBrowserWindowInterface())
      .WillByDefault(Return(nullptr));

  EXPECT_CALL(*GetMockGlicService(), ShowUI(_, _)).Times(0);

  GlicActorFlowDelegate flow_delegate;
  flow_delegate.OnTaskTakenOver(actor::TaskId(1), tabs::TabHandle());
  flow_delegate.OnTaskTakenOver(actor::TaskId(1), detached_tab.GetHandle());
}

TEST_F(GlicActorFlowDelegateTakeOverTest,
       TaskCreatedThroughTaskManagerShowsGlicUiOnTakeOver) {
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedServiceFactory::GetActorKeyedService(profile());
  ASSERT_TRUE(actor_service);

  FakeGlicActorTaskManagerDelegate delegate;
  metrics::ProfileMetricsService profile_metrics_service;
  GlicInstanceMetrics instance_metrics(&profile_metrics_service, profile());
  GlicActorPolicyChecker policy_checker(*profile());
  GlicActorTaskManager task_manager(profile(), actor_service, policy_checker,
                                    &instance_metrics,
                                    /*sharing_manager=*/nullptr, &delegate);

  mojo::Remote<mojom::ActorHandler> actor_handler;
  mojo::PendingReceiver<mojom::ActorClient> actor_client_receiver;
  task_manager.Bind(actor_handler.BindNewPipeAndPassReceiver(),
                    actor_client_receiver.InitWithNewPipeAndPassRemote());

  base::test::TestFuture<base::expected<int32_t, mojom::CreateTaskErrorReason>>
      create_future;
  actor_handler->CreateTask(/*task_options=*/nullptr,
                            create_future.GetCallback());
  ASSERT_TRUE(create_future.Get().has_value());

  actor::ActorTask* task =
      actor_service->GetTask(actor::TaskId(create_future.Get().value()));
  ASSERT_TRUE(task);
  task->SetState(actor::ActorTask::State::kReflecting);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetBrowserWindowInterface())
      .WillByDefault(Return(&mock_browser_window()));

  EXPECT_CALL(
      *GetMockGlicService(),
      ShowUI(&mock_browser_window(), mojom::InvocationSource::kHandoffButton))
      .Times(1);

  task->TakeOver(mock_tab.GetHandle());
  EXPECT_TRUE(task->IsTakenOver());

  task_manager.UnbindSession();
}

}  // namespace
}  // namespace glic
