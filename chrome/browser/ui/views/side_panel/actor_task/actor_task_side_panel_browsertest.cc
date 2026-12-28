// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/actor/task_ui/test/fake_actor_task_ui_model.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_content_proxy.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_util.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/actor_task/actor_task_side_panel_coordinator.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/views/side_panel/side_panel_web_ui_view.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom.h"
#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel.mojom.h"
#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel_ui.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_browser_interface_broker_registry.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/browser_interface_broker.mojom.h"
#include "ui/actions/actions.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

namespace {

bool IsActorTaskSidePanelShowing(BrowserWindowInterface* browser) {
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  return side_panel_ui && side_panel_ui->IsSidePanelEntryShowing(
                              SidePanelEntryKey(SidePanelEntryId::kActorTask));
}

ActorTaskSidePanelUI* GetActorTaskSidePanelUI(BrowserWindowInterface* browser) {
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  if (!side_panel_ui) {
    return nullptr;
  }
  content::WebContents* web_contents =
      side_panel_ui->GetWebContentsForTest(SidePanelEntryId::kActorTask);
  if (!web_contents || !web_contents->GetWebUI()) {
    return nullptr;
  }
  return web_contents->GetWebUI()
      ->GetController()
      ->GetAs<ActorTaskSidePanelUI>();
}

template <typename Interface>
mojo::Remote<Interface> BindWebUIInterface(
    ActorTaskSidePanelUI& side_panel_ui) {
  std::unique_ptr<blink::mojom::BrowserInterfaceBroker> broker =
      content::WebUIBrowserInterfaceBrokerRegistry::GetTrustedRegistry()
          .CreateInterfaceBroker(side_panel_ui);
  CHECK(broker);
  mojo::Remote<Interface> remote;
  broker->GetInterface(remote.BindNewPipeAndPassReceiver());
  return remote;
}

class FakeSidePanelPage : public actor_task_side_panel::mojom::Page {
 public:
  mojo::PendingRemote<actor_task_side_panel::mojom::Page>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void OnSelectedTaskChanged(std::optional<int32_t> task_id) override {
    selected_task_ids_.push_back(task_id);
  }

  const std::vector<std::optional<int32_t>>& selected_task_ids() const {
    return selected_task_ids_;
  }

 private:
  std::vector<std::optional<int32_t>> selected_task_ids_;
  mojo::Receiver<actor_task_side_panel::mojom::Page> receiver_{this};
};

class FakeTaskListClient : public actor_task::mojom::TaskListClient {
 public:
  mojo::PendingRemote<actor_task::mojom::TaskListClient>
  BindNewPipeAndPassRemote() {
    auto remote = receiver_.BindNewPipeAndPassRemote();
    receiver_.set_disconnect_handler(base::BindOnce(
        &FakeTaskListClient::OnDisconnect, base::Unretained(this)));
    return remote;
  }

  void OnTasksSnapshot(std::vector<actor_task::mojom::TaskPtr> tasks) override {
    snapshot_received_ = true;
    tasks_ = std::move(tasks);
  }

  void OnTaskUpdated(actor_task::mojom::TaskPtr task) override {
    for (auto& existing : tasks_) {
      if (existing->id == task->id) {
        existing = std::move(task);
        return;
      }
    }
    tasks_.push_back(std::move(task));
  }

  void OnTaskRemoved(int32_t id) override {
    std::erase_if(tasks_, [id](const auto& task) { return task->id == id; });
  }

  bool disconnected() const { return disconnected_; }
  bool snapshot_received() const { return snapshot_received_; }
  const std::vector<actor_task::mojom::TaskPtr>& tasks() const {
    return tasks_;
  }

 private:
  void OnDisconnect() { disconnected_ = true; }

  mojo::Receiver<actor_task::mojom::TaskListClient> receiver_{this};
  bool disconnected_ = false;
  bool snapshot_received_ = false;
  std::vector<actor_task::mojom::TaskPtr> tasks_;
};

}  // namespace

class ActorTaskSidePanelBrowserTest : public InProcessBrowserTest {
 public:
  ActorTaskSidePanelBrowserTest() {
    features_.InitAndEnableFeature(features::kActorTaskUi);
  }
  ~ActorTaskSidePanelBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest, ShowAndClose) {
  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);

  // The entry is not showing until the page has loaded and called `ShowUI()`.
  coordinator->Show();
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser()));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser()); }));

  coordinator->Close();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !IsActorTaskSidePanelShowing(browser()); }));
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest,
                       CloseDoesNotCloseOtherPanel) {
  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(side_panel_ui);
  side_panel_ui->SetNoDelaysForTesting(true);
  side_panel_ui->DisableAnimationsForTesting();

  const SidePanelEntryKey reading_list_key(SidePanelEntryId::kReadingList);
  side_panel_ui->Show(SidePanelEntryId::kReadingList);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(reading_list_key);
  }));

  coordinator->Close();
  EXPECT_TRUE(side_panel_ui->IsSidePanelEntryShowing(reading_list_key));
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser()));
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest,
                       CloseWhileLoadingCancelsShow) {
  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(side_panel_ui);
  SidePanelEntry* entry = SidePanelRegistry::From(browser())->GetEntryForKey(
      SidePanelEntryKey(SidePanelEntryId::kActorTask));
  ASSERT_TRUE(entry);

  coordinator->Show();
  ASSERT_EQ(side_panel_ui->GetLoadingEntryForTesting(), entry);
  SidePanelContentProxy* content_proxy =
      SidePanelUtil::GetSidePanelContentProxy(entry->CachedView().get());

  coordinator->Close();
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);

  // The panel stays closed after the page calls `ShowUI()`.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return content_proxy->IsAvailable(); }));
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest, ShowFromAction) {
  actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
      kActionSidePanelShowActorTask,
      BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(action_item);

  action_item->InvokeAction();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser()); }));
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest, NotAvailableInIncognito) {
  BrowserWindowInterface* incognito_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  Profile* incognito_profile = incognito_browser->GetProfile();
  ASSERT_TRUE(incognito_profile->IsOffTheRecord());

  EXPECT_EQ(ActorTaskSidePanelCoordinator::From(incognito_browser), nullptr);
  EXPECT_FALSE(ActorTaskSidePanelCoordinator::IsSupported(incognito_profile));
  EXPECT_FALSE(ActorTaskSidePanelUIConfig().IsWebUIEnabled(incognito_profile));
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest, NotAvailableInPopup) {
  BrowserWindowInterface* popup_browser =
      CreateBrowserForPopup(browser()->GetProfile());

  EXPECT_EQ(ActorTaskSidePanelCoordinator::From(popup_browser), nullptr);
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest, CloseUIClosesPanel) {
  SidePanelEntry* entry = SidePanelRegistry::From(browser())->GetEntryForKey(
      SidePanelEntryKey(SidePanelEntryId::kActorTask));
  ASSERT_TRUE(entry);
  EXPECT_FALSE(entry->should_show_header());

  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);
  SidePanelUI* side_panel = SidePanelUI::From(browser());
  ASSERT_TRUE(side_panel);
  // Without animations, `CloseUI()` destroys the page handler while it is
  // still on the stack.
  side_panel->DisableAnimationsForTesting();

  coordinator->Show();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser()); }));

  // `GetActorTaskSidePanelUI()` would create a second page while the panel is
  // showing, so get the live one from the panel.
  views::View* web_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->side_panel()
          ->GetViewByID(SidePanelWebUIView::kSidePanelWebViewId);
  ASSERT_TRUE(web_view);
  ActorTaskSidePanelUI* side_panel_ui =
      static_cast<SidePanelWebUIView*>(web_view)
          ->web_contents()
          ->GetWebUI()
          ->GetController()
          ->GetAs<ActorTaskSidePanelUI>();
  ASSERT_TRUE(side_panel_ui);

  auto factory =
      BindWebUIInterface<actor_task_side_panel::mojom::PageHandlerFactory>(
          *side_panel_ui);
  FakeSidePanelPage page;
  mojo::Remote<actor_task_side_panel::mojom::PageHandler> handler;
  factory->CreatePageHandler(page.BindNewPipeAndPassRemote(),
                             handler.BindNewPipeAndPassReceiver());

  handler->CloseUI();
  handler.FlushForTesting();
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser()));
  EXPECT_FALSE(handler.is_connected());
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelBrowserTest,
                       CloseUIFromCachedPageDoesNotCloseOtherPanel) {
  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);
  SidePanelUI* side_panel = SidePanelUI::From(browser());
  ASSERT_TRUE(side_panel);
  side_panel->DisableAnimationsForTesting();

  coordinator->Show();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser()); }));

  // Showing another entry keeps the actor task page alive in the cache.
  const SidePanelEntryKey reading_list_key(SidePanelEntryId::kReadingList);
  side_panel->Show(SidePanelEntryId::kReadingList);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return side_panel->IsSidePanelEntryShowing(reading_list_key); }));
  SidePanelEntry* entry = SidePanelRegistry::From(browser())->GetEntryForKey(
      SidePanelEntryKey(SidePanelEntryId::kActorTask));
  ASSERT_TRUE(entry);
  ASSERT_TRUE(entry->CachedView());

  ActorTaskSidePanelUI* side_panel_ui = GetActorTaskSidePanelUI(browser());
  ASSERT_TRUE(side_panel_ui);
  auto factory =
      BindWebUIInterface<actor_task_side_panel::mojom::PageHandlerFactory>(
          *side_panel_ui);
  FakeSidePanelPage page;
  mojo::Remote<actor_task_side_panel::mojom::PageHandler> handler;
  factory->CreatePageHandler(page.BindNewPipeAndPassRemote(),
                             handler.BindNewPipeAndPassReceiver());

  handler->CloseUI();
  handler.FlushForTesting();
  EXPECT_TRUE(handler.is_connected());
  EXPECT_TRUE(side_panel->IsSidePanelEntryShowing(reading_list_key));
}

class ActorTaskSidePanelTaskListBrowserTest : public InProcessBrowserTest {
 public:
  ActorTaskSidePanelTaskListBrowserTest() {
    features_.InitWithFeatures({features::kActorTaskUi, features::kGlicActor},
                               {});
  }
  ~ActorTaskSidePanelTaskListBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelTaskListBrowserTest,
                       BindsTaskListHandlerToModel) {
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(browser()->GetProfile());
  ASSERT_TRUE(actor_service);

  auto fake_model = std::make_unique<actor::FakeActorTaskUiModel>();
  actor::ActorTaskUiModel::TaskView view;
  view.title = "Book a flight";
  view.lifecycle = actor::ActorTaskUiModel::Lifecycle::kRunning;
  view.allowed_controls = actor::ActorTaskUiModel::Controls(
      {actor::ActorTaskUiModel::Control::kStop});
  const actor::ActorTaskUiModel::TaskUiId task_id =
      fake_model->AddTask(std::move(view));
  actor_service->SetActorTaskUiModelForTesting(std::move(fake_model));

  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);
  coordinator->Show();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser()); }));

  ActorTaskSidePanelUI* side_panel_ui = GetActorTaskSidePanelUI(browser());
  ASSERT_TRUE(side_panel_ui);

  auto factory = BindWebUIInterface<actor_task::mojom::TaskListHandlerFactory>(
      *side_panel_ui);
  FakeTaskListClient client;
  mojo::Remote<actor_task::mojom::TaskListHandler> handler;
  factory->CreateTaskListHandler(client.BindNewPipeAndPassRemote(),
                                 handler.BindNewPipeAndPassReceiver());

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.snapshot_received(); }));
  ASSERT_EQ(client.tasks().size(), 1u);
  EXPECT_EQ(client.tasks()[0]->id, task_id.value());
  EXPECT_EQ(client.tasks()[0]->title, "Book a flight");
  EXPECT_EQ(client.tasks()[0]->lifecycle,
            actor_task::mojom::Lifecycle::kRunning);

  auto page_factory =
      BindWebUIInterface<actor_task_side_panel::mojom::PageHandlerFactory>(
          *side_panel_ui);
  FakeSidePanelPage page;
  mojo::Remote<actor_task_side_panel::mojom::PageHandler> page_handler;
  page_factory->CreatePageHandler(page.BindNewPipeAndPassRemote(),
                                  page_handler.BindNewPipeAndPassReceiver());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !page.selected_task_ids().empty(); }));
  EXPECT_EQ(page.selected_task_ids().back(), task_id.value());

  handler->Stop(task_id.value());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return client.tasks().size() == 1u &&
           client.tasks()[0]->lifecycle ==
               actor_task::mojom::Lifecycle::kCancelled;
  }));
}

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelTaskListBrowserTest,
                       ActiveTabSelectsControllingTaskInLivePanel) {
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(browser()->GetProfile());
  ASSERT_TRUE(actor_service);

  // Open two additional tabs so the window has Tab 0, Tab 1, and Tab 2.
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  ASSERT_TRUE(AddTabAtIndex(2, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  TabListInterface* tab_list = TabListInterface::From(browser());
  ASSERT_TRUE(tab_list);
  ASSERT_EQ(tab_list->GetTabCount(), 3);

  tabs::TabInterface* tab_0 = tab_list->GetTab(0);
  tabs::TabInterface* tab_1 = tab_list->GetTab(1);
  tabs::TabInterface* tab_2 = tab_list->GetTab(2);
  ASSERT_TRUE(tab_0);
  ASSERT_TRUE(tab_1);
  ASSERT_TRUE(tab_2);

  const actor::ActorSurfaceHandle surface_0 =
      actor::ActorSurfaceHandle::From(tab_0->GetHandle());
  const actor::ActorSurfaceHandle surface_1 =
      actor::ActorSurfaceHandle::From(tab_1->GetHandle());
  ASSERT_FALSE(surface_0.is_null());
  ASSERT_FALSE(surface_1.is_null());

  auto fake_model = std::make_unique<actor::FakeActorTaskUiModel>();
  actor::ActorTaskUiModel::TaskView task_0;
  task_0.title = "Task on tab 0";
  task_0.lifecycle = actor::ActorTaskUiModel::Lifecycle::kNeedsUser;
  task_0.start_time = base::Time::FromSecondsSinceUnixEpoch(100);
  task_0.actor_surface_handle = surface_0;
  fake_model->AddTask(std::move(task_0));

  actor::ActorTaskUiModel::TaskView task_1;
  task_1.title = "Task on tab 1";
  task_1.lifecycle = actor::ActorTaskUiModel::Lifecycle::kRunning;
  task_1.start_time = base::Time::FromSecondsSinceUnixEpoch(200);
  task_1.actor_surface_handle = surface_1;
  fake_model->AddTask(std::move(task_1));

  actor_service->SetActorTaskUiModelForTesting(std::move(fake_model));

  // Start on Tab 1 and open the side panel: it should display Task 1.
  tab_list->ActivateTab(tab_1->GetHandle());
  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);
  coordinator->Show();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser()); }));

  SidePanel* side_panel =
      BrowserView::GetBrowserViewForBrowser(browser())->side_panel();
  ASSERT_TRUE(side_panel);
  views::WebView* side_panel_web_view = views::AsViewClass<views::WebView>(
      side_panel->GetViewByID(SidePanelWebUIView::kSidePanelWebViewId));
  ASSERT_TRUE(side_panel_web_view);
  content::WebContents* panel_contents = side_panel_web_view->web_contents();
  ASSERT_TRUE(panel_contents);

  auto wait_for_panel_title = [&](std::string_view expected) {
    return content::EvalJs(panel_contents, content::JsReplace(
                                               R"(new Promise((resolve) => {
                     const expected = $1;
                     const getTitle = () =>
                         document.querySelector('actor-task-app')
                             ?.shadowRoot?.querySelector('#title')
                             ?.textContent?.trim() ?? '';
                     if (getTitle() === expected) {
                       resolve(true);
                       return;
                     }
                     let shadowObserver = null;
                     const check = () => {
                       if (getTitle() === expected) {
                         docObserver.disconnect();
                         shadowObserver?.disconnect();
                         resolve(true);
                         return true;
                       }
                       return false;
                     };
                     const attachShadowObserver = () => {
                       if (shadowObserver) {
                         return;
                       }
                       const root =
                           document.querySelector('actor-task-app')?.shadowRoot;
                       if (root) {
                         shadowObserver = new MutationObserver(check);
                         shadowObserver.observe(root, {
                           childList: true,
                           subtree: true,
                           characterData: true,
                         });
                       }
                     };
                     const docObserver = new MutationObserver(() => {
                       attachShadowObserver();
                       check();
                     });
                     docObserver.observe(document.documentElement, {
                       childList: true,
                       subtree: true,
                     });
                     attachShadowObserver();
                     check();
                   }))",
                                               expected));
  };

  EXPECT_EQ(true, wait_for_panel_title("Task on tab 1"));

  // Switching to Tab 0 selects Task 0.
  tab_list->ActivateTab(tab_0->GetHandle());
  EXPECT_EQ(true, wait_for_panel_title("Task on tab 0"));

  // Switching back to Tab 1 selects Task 1 again.
  tab_list->ActivateTab(tab_1->GetHandle());
  EXPECT_EQ(true, wait_for_panel_title("Task on tab 1"));

  // Switching to Tab 2 (no controlling task) falls back to the kNeedsUser task
  // on Tab 0.
  tab_list->ActivateTab(tab_2->GetHandle());
  EXPECT_EQ(true, wait_for_panel_title("Task on tab 0"));
}

class ActorTaskSidePanelNoActorServiceBrowserTest
    : public InProcessBrowserTest {
 public:
  ActorTaskSidePanelNoActorServiceBrowserTest() {
    features_.InitWithFeatures({features::kActorTaskUi},
                               {features::kGlicActor});
  }
  ~ActorTaskSidePanelNoActorServiceBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelNoActorServiceBrowserTest,
                       CreateTaskListHandlerClosesPipesWithoutModel) {
  ASSERT_EQ(actor::ActorKeyedService::Get(browser()->GetProfile()), nullptr);

  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);
  coordinator->Show();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser()); }));

  ActorTaskSidePanelUI* side_panel_ui = GetActorTaskSidePanelUI(browser());
  ASSERT_TRUE(side_panel_ui);

  auto factory = BindWebUIInterface<actor_task::mojom::TaskListHandlerFactory>(
      *side_panel_ui);
  FakeTaskListClient client;
  mojo::Remote<actor_task::mojom::TaskListHandler> handler;
  factory->CreateTaskListHandler(client.BindNewPipeAndPassRemote(),
                                 handler.BindNewPipeAndPassReceiver());

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !handler.is_connected() && client.disconnected(); }));
  EXPECT_TRUE(factory.is_connected());
  EXPECT_FALSE(client.snapshot_received());

  auto page_factory =
      BindWebUIInterface<actor_task_side_panel::mojom::PageHandlerFactory>(
          *side_panel_ui);
  FakeSidePanelPage page;
  mojo::Remote<actor_task_side_panel::mojom::PageHandler> page_handler;
  page_factory->CreatePageHandler(page.BindNewPipeAndPassRemote(),
                                  page_handler.BindNewPipeAndPassReceiver());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !page.selected_task_ids().empty(); }));
  EXPECT_EQ(page.selected_task_ids().back(), std::nullopt);
}

class ActorTaskSidePanelDisabledBrowserTest : public InProcessBrowserTest {
 public:
  ActorTaskSidePanelDisabledBrowserTest() {
    features_.InitAndDisableFeature(features::kActorTaskUi);
  }
  ~ActorTaskSidePanelDisabledBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelDisabledBrowserTest,
                       NotAvailableWhenFeatureDisabled) {
  EXPECT_EQ(ActorTaskSidePanelCoordinator::From(browser()), nullptr);
}

// TODO(crbug.com/451876195): WebUI browser tests are disabled on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
class ActorTaskSidePanelWebUIBrowserTest : public InProcessBrowserTest {
 public:
  ActorTaskSidePanelWebUIBrowserTest() {
    features_.InitWithFeatures({features::kActorTaskUi, features::kWebium}, {});
  }
  ~ActorTaskSidePanelWebUIBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelWebUIBrowserTest,
                       NotAvailableInWebUIBrowser) {
  EXPECT_FALSE(
      ActorTaskSidePanelCoordinator::IsSupported(browser()->GetProfile()));
  EXPECT_EQ(ActorTaskSidePanelCoordinator::From(browser()), nullptr);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Showing the panel with WebUIPinnedToolbarActions enabled CHECKs on an
// unsupported pinned action unless the entry calls
// `set_should_show_ephemerally_in_toolbar(false)`.
class ActorTaskSidePanelWebUIPinnedToolbarActionsBrowserTest
    : public InProcessBrowserTest {
 public:
  ActorTaskSidePanelWebUIPinnedToolbarActionsBrowserTest() {
    features_.InitWithFeatures({features::kActorTaskUi, features::kInitialWebUI,
                                features::kWebUIPinnedToolbarActions},
                               {});
  }
  ~ActorTaskSidePanelWebUIPinnedToolbarActionsBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorTaskSidePanelWebUIPinnedToolbarActionsBrowserTest,
                       Show) {
  ActorTaskSidePanelCoordinator* coordinator =
      ActorTaskSidePanelCoordinator::From(browser());
  ASSERT_TRUE(coordinator);

  coordinator->Show();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser()); }));
}
