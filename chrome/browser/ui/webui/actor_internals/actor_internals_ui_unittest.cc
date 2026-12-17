// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_internals/actor_internals_ui.h"

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/actor/task_ui/test/fake_actor_task_ui_model.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/actor/core/actor_features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

class FakeTaskListClient : public actor_task::mojom::TaskListClient {
 public:
  mojo::PendingRemote<actor_task::mojom::TaskListClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  std::vector<actor_task::mojom::TaskPtr> TakeSnapshot() {
    return snapshot_future_.Take();
  }

  // actor_task::mojom::TaskListClient:
  void OnTasksSnapshot(std::vector<actor_task::mojom::TaskPtr> tasks) override {
    snapshot_future_.SetValue(std::move(tasks));
  }
  void OnTaskUpdated(actor_task::mojom::TaskPtr task) override {}
  void OnTaskRemoved(int32_t id) override {}

 private:
  base::test::TestFuture<std::vector<actor_task::mojom::TaskPtr>>
      snapshot_future_;
  mojo::Receiver<actor_task::mojom::TaskListClient> receiver_{this};
};

struct ScopedActorTaskViewerFeatures {
  ScopedActorTaskViewerFeatures() {
    feature_list.InitWithFeatures(
        {actor::kActorTaskViewerDebugUI, features::kGlicActor}, {});
  }
  base::test::ScopedFeatureList feature_list;
};

class ActorInternalsUITest : private ScopedActorTaskViewerFeatures,
                             public ChromeRenderViewHostTestHarness {};

TEST_F(ActorInternalsUITest, BindsTaskListHandlerAndSupportsRebind) {
  auto model = std::make_unique<actor::FakeActorTaskUiModel>();
  actor::ActorTaskUiModel::TaskView task;
  task.title = "Check flights";
  const actor::ActorTaskUiModel::TaskUiId ui_id =
      model->AddTask(std::move(task));
  actor::ActorKeyedService* service = actor::ActorKeyedService::Get(profile());
  ASSERT_TRUE(service);
  service->SetActorTaskUiModelForTesting(std::move(model));

  content::TestWebUI test_web_ui;
  test_web_ui.set_web_contents(web_contents());
  ActorInternalsUI ui(&test_web_ui);

  mojo::Remote<actor_task::mojom::TaskListHandlerFactory> factory1;
  ui.BindInterface(factory1.BindNewPipeAndPassReceiver());

  FakeTaskListClient client1;
  mojo::Remote<actor_task::mojom::TaskListHandler> handler1;
  factory1->CreateTaskListHandler(client1.BindNewPipeAndPassRemote(),
                                  handler1.BindNewPipeAndPassReceiver());

  std::vector<actor_task::mojom::TaskPtr> snapshot1 = client1.TakeSnapshot();
  ASSERT_EQ(snapshot1.size(), 1u);
  EXPECT_EQ(snapshot1[0]->id, ui_id.value());
  EXPECT_EQ(snapshot1[0]->title, "Check flights");
  EXPECT_EQ(snapshot1[0]->surface_type, actor_task::mojom::SurfaceType::kNone);

  mojo::Remote<actor_task::mojom::TaskListHandlerFactory> factory2;
  ui.BindInterface(factory2.BindNewPipeAndPassReceiver());
  EXPECT_TRUE(base::test::RunUntil([&] { return !factory1.is_connected(); }));

  FakeTaskListClient client2;
  mojo::Remote<actor_task::mojom::TaskListHandler> handler2;
  factory2->CreateTaskListHandler(client2.BindNewPipeAndPassRemote(),
                                  handler2.BindNewPipeAndPassReceiver());
  EXPECT_TRUE(base::test::RunUntil([&] { return !handler1.is_connected(); }));

  std::vector<actor_task::mojom::TaskPtr> snapshot2 = client2.TakeSnapshot();
  ASSERT_EQ(snapshot2.size(), 1u);
  EXPECT_EQ(snapshot2[0]->id, ui_id.value());
  EXPECT_EQ(snapshot2[0]->title, "Check flights");
  EXPECT_EQ(snapshot2[0]->surface_type, actor_task::mojom::SurfaceType::kNone);
}

TEST_F(ActorInternalsUITest,
       CreateTaskListHandlerReplacesExistingHandlerOnSameFactory) {
  auto model = std::make_unique<actor::FakeActorTaskUiModel>();
  actor::ActorTaskUiModel::TaskView task;
  task.title = "Track package";
  const actor::ActorTaskUiModel::TaskUiId ui_id =
      model->AddTask(std::move(task));
  actor::ActorKeyedService* service = actor::ActorKeyedService::Get(profile());
  ASSERT_TRUE(service);
  service->SetActorTaskUiModelForTesting(std::move(model));

  content::TestWebUI test_web_ui;
  test_web_ui.set_web_contents(web_contents());
  ActorInternalsUI ui(&test_web_ui);

  mojo::Remote<actor_task::mojom::TaskListHandlerFactory> factory;
  ui.BindInterface(factory.BindNewPipeAndPassReceiver());

  FakeTaskListClient client1;
  mojo::Remote<actor_task::mojom::TaskListHandler> handler1;
  factory->CreateTaskListHandler(client1.BindNewPipeAndPassRemote(),
                                 handler1.BindNewPipeAndPassReceiver());
  EXPECT_EQ(client1.TakeSnapshot().size(), 1u);

  FakeTaskListClient client2;
  mojo::Remote<actor_task::mojom::TaskListHandler> handler2;
  factory->CreateTaskListHandler(client2.BindNewPipeAndPassRemote(),
                                 handler2.BindNewPipeAndPassReceiver());
  EXPECT_TRUE(base::test::RunUntil([&] { return !handler1.is_connected(); }));
  EXPECT_TRUE(handler2.is_connected());

  std::vector<actor_task::mojom::TaskPtr> snapshot2 = client2.TakeSnapshot();
  ASSERT_EQ(snapshot2.size(), 1u);
  EXPECT_EQ(snapshot2[0]->id, ui_id.value());
  EXPECT_EQ(snapshot2[0]->title, "Track package");
}

TEST_F(ActorInternalsUITest,
       CreateTaskListHandlerClosesPipeWhenModelUnavailable) {
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<content::WebContents> otr_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  content::TestWebUI test_web_ui;
  test_web_ui.set_web_contents(otr_contents.get());
  ActorInternalsUI ui(&test_web_ui);

  mojo::Remote<actor_task::mojom::TaskListHandlerFactory> factory;
  ui.BindInterface(factory.BindNewPipeAndPassReceiver());

  FakeTaskListClient client;
  mojo::Remote<actor_task::mojom::TaskListHandler> handler;
  factory->CreateTaskListHandler(client.BindNewPipeAndPassRemote(),
                                 handler.BindNewPipeAndPassReceiver());

  EXPECT_TRUE(base::test::RunUntil([&] { return !handler.is_connected(); }));
  factory.FlushForTesting();
  EXPECT_TRUE(factory.is_connected());
}

}  // namespace
