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
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/public/mojom/actor_internals.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/browser/per_web_ui_browser_interface_broker.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_browser_interface_broker_registry.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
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

class ActorInternalsUIBrowserTestBase : public InProcessBrowserTest {
 protected:
  ActorInternalsUIBrowserTestBase(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features) {
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  ActorInternalsUI* NavigateToActorInternalsAndGetUI() {
    g_browser_process->local_state()->SetBoolean(
        chrome_urls::kInternalOnlyUisEnabled, true);
    if (!ui_test_utils::NavigateToURL(
            browser(),
            content::GetWebUIURL(chrome::kChromeUIActorInternalsHost))) {
      ADD_FAILURE() << "Failed to navigate to chrome://actor-internals";
      return nullptr;
    }
    content::WebContents* contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    if (!contents) {
      ADD_FAILURE() << "Active WebContents was null";
      return nullptr;
    }
    content::WebUI* web_ui = contents->GetWebUI();
    if (!web_ui) {
      ADD_FAILURE() << "WebUI was null";
      return nullptr;
    }
    content::WebUIController* controller = web_ui->GetController();
    if (!controller) {
      ADD_FAILURE() << "WebUIController was null";
      return nullptr;
    }
    ActorInternalsUI* ui = controller->GetAs<ActorInternalsUI>();
    if (!ui) {
      ADD_FAILURE() << "Controller was not ActorInternalsUI";
      return nullptr;
    }
    return ui;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class ActorInternalsUIBrowserTest : public ActorInternalsUIBrowserTestBase {
 public:
  ActorInternalsUIBrowserTest()
      : ActorInternalsUIBrowserTestBase(
            {actor::kActorTaskViewerDebugUI, features::kGlicActor},
            {}) {}
};

class ActorInternalsUITasksViewerDisabledBrowserTest
    : public ActorInternalsUIBrowserTestBase {
 public:
  ActorInternalsUITasksViewerDisabledBrowserTest()
      : ActorInternalsUIBrowserTestBase({features::kGlicActor},
                                        {actor::kActorTaskViewerDebugUI}) {}
};

IN_PROC_BROWSER_TEST_F(ActorInternalsUIBrowserTest,
                       TrustedBrokerRegistersTasksViewerWhenEnabled) {
  auto model = std::make_unique<actor::FakeActorTaskUiModel>();
  actor::ActorTaskUiModel::TaskView task;
  task.title = "Check flights";
  const actor::ActorTaskUiModel::TaskUiId ui_id =
      model->AddTask(std::move(task));
  actor::ActorKeyedService* service =
      actor::ActorKeyedService::Get(browser()->GetProfile());
  ASSERT_TRUE(service);
  service->SetActorTaskUiModelForTesting(std::move(model));

  ActorInternalsUI* ui = NavigateToActorInternalsAndGetUI();
  ASSERT_TRUE(ui);

  std::unique_ptr<content::PerWebUIBrowserInterfaceBroker> broker =
      content::WebUIBrowserInterfaceBrokerRegistry::GetTrustedRegistry()
          .CreateInterfaceBroker(*ui);
  ASSERT_TRUE(broker);

  mojo::Remote<actor_internals::mojom::PageHandlerFactory> page_factory;
  broker->GetInterface(page_factory.BindNewPipeAndPassReceiver());
  page_factory.FlushForTesting();
  EXPECT_TRUE(page_factory.is_connected());

  mojo::Remote<actor_task::mojom::TaskListHandlerFactory> task_factory;
  broker->GetInterface(task_factory.BindNewPipeAndPassReceiver());

  FakeTaskListClient client;
  mojo::Remote<actor_task::mojom::TaskListHandler> handler;
  task_factory->CreateTaskListHandler(client.BindNewPipeAndPassRemote(),
                                      handler.BindNewPipeAndPassReceiver());

  std::vector<actor_task::mojom::TaskPtr> snapshot = client.TakeSnapshot();
  ASSERT_EQ(snapshot.size(), 1u);
  EXPECT_EQ(snapshot[0]->id, ui_id.value());
  EXPECT_EQ(snapshot[0]->title, "Check flights");
  EXPECT_EQ(snapshot[0]->surface_type, actor_task::mojom::SurfaceType::kNone);
}

IN_PROC_BROWSER_TEST_F(ActorInternalsUITasksViewerDisabledBrowserTest,
                       TrustedBrokerRejectsTasksViewerWhenDisabled) {
  ActorInternalsUI* ui = NavigateToActorInternalsAndGetUI();
  ASSERT_TRUE(ui);

  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(contents);

  std::unique_ptr<content::PerWebUIBrowserInterfaceBroker> broker =
      content::WebUIBrowserInterfaceBrokerRegistry::GetTrustedRegistry()
          .CreateInterfaceBroker(*ui);
  ASSERT_TRUE(broker);

  mojo::Remote<actor_internals::mojom::PageHandlerFactory> page_factory;
  broker->GetInterface(page_factory.BindNewPipeAndPassReceiver());
  page_factory.FlushForTesting();
  EXPECT_TRUE(page_factory.is_connected());

  content::RenderProcessHostWatcher crash_observer(
      contents, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);

  mojo::Remote<actor_task::mojom::TaskListHandlerFactory> task_factory;
  broker->GetInterface(task_factory.BindNewPipeAndPassReceiver());

  ASSERT_TRUE(crash_observer.Wait());
  EXPECT_FALSE(crash_observer.did_exit_normally());
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !task_factory.is_connected(); }));
}

}  // namespace
