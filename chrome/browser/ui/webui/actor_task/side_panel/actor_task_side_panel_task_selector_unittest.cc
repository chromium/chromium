// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel_task_selector.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/chrome_actor_surface_registry_delegate.h"
#include "chrome/browser/actor/headless_web_contents_manager.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/actor/task_ui/test/fake_actor_task_ui_model.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

namespace {

using Lifecycle = actor::ActorTaskUiModel::Lifecycle;
using TaskUiId = actor::ActorTaskUiModel::TaskUiId;
using TaskView = actor::ActorTaskUiModel::TaskView;

// Stateful TabListInterface double that dispatches real observer notifications.
class FakeTabList : public testing::NiceMock<MockTabListInterface> {
 public:
  explicit FakeTabList(BrowserWindowInterface* browser)
      : scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this) {}
  ~FakeTabList() override { NotifyDestroyed(); }

  void AddTabListInterfaceObserver(
      TabListInterfaceObserver* observer) override {
    observers_.AddObserver(observer);
  }

  void RemoveTabListInterfaceObserver(
      TabListInterfaceObserver* observer) override {
    observers_.RemoveObserver(observer);
  }

  tabs::TabInterface* GetActiveTab() override { return active_tab_; }

  void SetActiveTab(tabs::TabInterface* tab) {
    active_tab_ = tab;
    if (tab) {
      for (TabListInterfaceObserver& observer : observers_) {
        observer.OnActiveTabChanged(*this, tab);
      }
    }
  }

  void NotifyDestroyed() {
    for (TabListInterfaceObserver& observer : observers_) {
      observer.OnTabListDestroyed(*this);
    }
  }

 private:
  ui::ScopedUnownedUserData<TabListInterface> scoped_unowned_user_data_;
  raw_ptr<tabs::TabInterface> active_tab_ = nullptr;
  base::ObserverList<TabListInterfaceObserver, /*check_empty=*/true> observers_;
};

class ActorTaskSidePanelTaskSelectorTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    ON_CALL(browser_window_, GetProfile())
        .WillByDefault(testing::Return(profile()));
    ON_CALL(browser_window_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(unowned_user_data_host_));

    tab_list_ = std::make_unique<FakeTabList>(&browser_window_);
    headless_manager_ =
        std::make_unique<actor::HeadlessWebContentsManager>(profile());
    surface_registry_ = std::make_unique<actor::ActorSurfaceRegistry>(
        std::make_unique<actor::ChromeActorSurfaceRegistryDelegate>(
            *headless_manager_));

    panel_contents_ = content::WebContents::Create(
        content::WebContents::CreateParams(profile()));
    webui::SetBrowserWindowInterface(panel_contents_.get(), &browser_window_);
  }

  void TearDown() override {
    selector_.reset();
    if (panel_contents_) {
      webui::SetBrowserWindowInterface(panel_contents_.get(), nullptr);
    }
    panel_contents_.reset();
    surface_registry_.reset();
    headless_manager_.reset();
    tab_contents_.clear();
    tab_list_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  actor::ActorSurfaceHandle RegisterTab(tabs::MockTabInterface& tab) {
    auto contents =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    ON_CALL(tab, GetContents()).WillByDefault(testing::Return(contents.get()));
    tab_contents_.push_back(std::move(contents));
    surface_registry_->OnTabCreated(tab);
    actor::ActorSurface* surface =
        surface_registry_->GetForTab(tab.GetHandle());
    CHECK(surface);
    return surface->GetHandle();
  }

  void CreateSelector(actor::ActorTaskUiModel* model) {
    selector_ = std::make_unique<ActorTaskSidePanelTaskSelector>(
        panel_contents_.get(), model,
        base::BindRepeating(
            &ActorTaskSidePanelTaskSelectorTest::OnSelectedTaskChanged,
            base::Unretained(this)));
  }

  void OnSelectedTaskChanged(std::optional<TaskUiId> task_id) {
    selections_.push_back(task_id);
  }

  std::optional<TaskUiId> last_selection() const {
    return selections_.empty() ? std::nullopt : selections_.back();
  }

  TaskView MakeTask(const std::string& title,
                    Lifecycle lifecycle,
                    int start_seconds,
                    actor::ActorSurfaceHandle surface = {}) {
    TaskView view;
    view.title = title;
    view.lifecycle = lifecycle;
    view.start_time = base::Time::FromSecondsSinceUnixEpoch(start_seconds);
    view.actor_surface_handle = surface;
    return view;
  }

 protected:
  tabs::MockTabInterface tab_a_;
  tabs::MockTabInterface tab_b_;
  tabs::MockTabInterface tab_c_;
  std::vector<std::unique_ptr<content::WebContents>> tab_contents_;

  ui::UnownedUserDataHost unowned_user_data_host_;
  testing::NiceMock<MockBrowserWindowInterface> browser_window_;
  std::unique_ptr<FakeTabList> tab_list_;
  std::unique_ptr<actor::HeadlessWebContentsManager> headless_manager_;
  std::unique_ptr<actor::ActorSurfaceRegistry> surface_registry_;
  std::unique_ptr<content::WebContents> panel_contents_;

  actor::FakeActorTaskUiModel model_;
  std::vector<std::optional<TaskUiId>> selections_;
  std::unique_ptr<ActorTaskSidePanelTaskSelector> selector_;
};

TEST_F(ActorTaskSidePanelTaskSelectorTest,
       SelectsControllingTaskOnActiveTabChange) {
  const actor::ActorSurfaceHandle surface_a = RegisterTab(tab_a_);
  const actor::ActorSurfaceHandle surface_b = RegisterTab(tab_b_);
  RegisterTab(tab_c_);

  const TaskUiId task_a =
      model_.AddTask(MakeTask("Task A", Lifecycle::kRunning, 100, surface_a));
  const TaskUiId task_b =
      model_.AddTask(MakeTask("Task B", Lifecycle::kRunning, 200, surface_b));

  tab_list_->SetActiveTab(&tab_a_);
  CreateSelector(&model_);

  ASSERT_EQ(selections_.size(), 1u);
  EXPECT_EQ(last_selection(), task_a);

  tab_list_->SetActiveTab(&tab_b_);
  ASSERT_EQ(selections_.size(), 2u);
  EXPECT_EQ(last_selection(), task_b);

  tab_list_->SetActiveTab(&tab_a_);
  ASSERT_EQ(selections_.size(), 3u);
  EXPECT_EQ(last_selection(), task_a);

  // Unrelated updates that do not change the selected task do not emit
  // duplicate notifications.
  model_.AppendWorklog(task_b, "Background progress");
  EXPECT_EQ(selections_.size(), 3u);
}

TEST_F(ActorTaskSidePanelTaskSelectorTest,
       FallbackPrefersNeedsUserThenActiveThenFinished) {
  const actor::ActorSurfaceHandle surface_a = RegisterTab(tab_a_);
  const actor::ActorSurfaceHandle surface_b = RegisterTab(tab_b_);
  RegisterTab(tab_c_);

  const TaskUiId needs_user_task = model_.AddTask(
      MakeTask("Needs user", Lifecycle::kNeedsUser, 100, surface_a));
  const TaskUiId running_task =
      model_.AddTask(MakeTask("Running", Lifecycle::kRunning, 200, surface_b));
  const TaskUiId finished_task =
      model_.AddTask(MakeTask("Finished", Lifecycle::kSucceeded, 300));

  tab_list_->SetActiveTab(&tab_c_);
  CreateSelector(&model_);
  EXPECT_EQ(last_selection(), needs_user_task);

  model_.RemoveTask(needs_user_task);
  EXPECT_EQ(last_selection(), running_task);

  model_.RemoveTask(running_task);
  EXPECT_EQ(last_selection(), finished_task);

  model_.RemoveTask(finished_task);
  EXPECT_EQ(last_selection(), std::nullopt);
}

TEST_F(ActorTaskSidePanelTaskSelectorTest,
       ActiveTaskOnActiveTabBeatsFinishedTaskOnSameTab) {
  const actor::ActorSurfaceHandle surface_a = RegisterTab(tab_a_);
  const TaskUiId active_task =
      model_.AddTask(MakeTask("Active", Lifecycle::kRunning, 100, surface_a));
  model_.AddTask(MakeTask("Finished", Lifecycle::kSucceeded, 200, surface_a));

  tab_list_->SetActiveTab(&tab_a_);
  CreateSelector(&model_);
  EXPECT_EQ(last_selection(), active_task);
}

TEST_F(ActorTaskSidePanelTaskSelectorTest,
       FinishedTaskOnActiveTabBeatsTasksOnOtherTabs) {
  const actor::ActorSurfaceHandle surface_a = RegisterTab(tab_a_);
  const actor::ActorSurfaceHandle surface_b = RegisterTab(tab_b_);

  model_.AddTask(
      MakeTask("Older finished", Lifecycle::kFailed, 100, surface_a));
  const TaskUiId newer_finished = model_.AddTask(
      MakeTask("Newer finished", Lifecycle::kSucceeded, 200, surface_a));
  model_.AddTask(
      MakeTask("Needs user elsewhere", Lifecycle::kNeedsUser, 300, surface_b));

  tab_list_->SetActiveTab(&tab_a_);
  CreateSelector(&model_);
  EXPECT_EQ(last_selection(), newer_finished);
}

TEST_F(ActorTaskSidePanelTaskSelectorTest,
       RebindsTabListWhenEmbeddingBrowserWindowChanges) {
  const actor::ActorSurfaceHandle surface_a = RegisterTab(tab_a_);
  const actor::ActorSurfaceHandle surface_b = RegisterTab(tab_b_);

  const TaskUiId task_a =
      model_.AddTask(MakeTask("Task A", Lifecycle::kRunning, 100, surface_a));
  const TaskUiId task_b =
      model_.AddTask(MakeTask("Task B", Lifecycle::kRunning, 200, surface_b));

  tab_list_->SetActiveTab(&tab_a_);
  CreateSelector(&model_);
  EXPECT_EQ(last_selection(), task_a);

  ui::UnownedUserDataHost second_host;
  testing::NiceMock<MockBrowserWindowInterface> second_browser;
  ON_CALL(second_browser, GetProfile())
      .WillByDefault(testing::Return(profile()));
  ON_CALL(second_browser, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(second_host));
  FakeTabList second_tab_list(&second_browser);
  second_tab_list.SetActiveTab(&tab_b_);

  webui::SetBrowserWindowInterface(panel_contents_.get(), &second_browser);
  EXPECT_EQ(last_selection(), task_b);

  tab_list_->SetActiveTab(&tab_c_);
  EXPECT_EQ(last_selection(), task_b);

  second_tab_list.SetActiveTab(&tab_a_);
  EXPECT_EQ(last_selection(), task_a);

  webui::SetBrowserWindowInterface(panel_contents_.get(), nullptr);
  EXPECT_EQ(last_selection(), task_b);
}

TEST_F(ActorTaskSidePanelTaskSelectorTest,
       UpdatesSelectionWhenTaskAttachesToActiveTab) {
  const actor::ActorSurfaceHandle surface_a = RegisterTab(tab_a_);
  const actor::ActorSurfaceHandle surface_b = RegisterTab(tab_b_);

  TaskView task_a_view = MakeTask("Task A", Lifecycle::kRunning, 100);
  const TaskUiId task_a = model_.AddTask(task_a_view);
  const TaskUiId task_b =
      model_.AddTask(MakeTask("Task B", Lifecycle::kRunning, 200, surface_b));

  tab_list_->SetActiveTab(&tab_a_);
  CreateSelector(&model_);
  EXPECT_EQ(last_selection(), task_b);

  task_a_view.id = task_a;
  task_a_view.actor_surface_handle = surface_a;
  model_.UpdateTask(task_a_view);
  EXPECT_EQ(last_selection(), task_a);
}

TEST_F(ActorTaskSidePanelTaskSelectorTest,
       FallsBackCleanlyWhenTabListIsDestroyed) {
  const actor::ActorSurfaceHandle surface_a = RegisterTab(tab_a_);
  const actor::ActorSurfaceHandle surface_b = RegisterTab(tab_b_);

  const TaskUiId task_a =
      model_.AddTask(MakeTask("Task A", Lifecycle::kRunning, 100, surface_a));
  const TaskUiId task_b =
      model_.AddTask(MakeTask("Task B", Lifecycle::kRunning, 200, surface_b));

  tab_list_->SetActiveTab(&tab_a_);
  CreateSelector(&model_);
  EXPECT_EQ(last_selection(), task_a);

  tab_list_.reset();
  EXPECT_EQ(last_selection(), task_b);
}

TEST_F(ActorTaskSidePanelTaskSelectorTest,
       PrefersNeedsUserOverNewerRunningTaskOnActiveTab) {
  const actor::ActorSurfaceHandle surface_a = RegisterTab(tab_a_);

  const TaskUiId needs_user = model_.AddTask(
      MakeTask("Needs input", Lifecycle::kNeedsUser, 100, surface_a));
  model_.AddTask(
      MakeTask("Newer running", Lifecycle::kRunning, 200, surface_a));

  tab_list_->SetActiveTab(&tab_a_);
  CreateSelector(&model_);
  EXPECT_EQ(last_selection(), needs_user);
}

TEST_F(ActorTaskSidePanelTaskSelectorTest, FallsBackWhenWebContentsIsNull) {
  const actor::ActorSurfaceHandle surface_a = RegisterTab(tab_a_);
  const TaskUiId task_a =
      model_.AddTask(MakeTask("Task A", Lifecycle::kNeedsUser, 100, surface_a));
  model_.AddTask(MakeTask("Task B", Lifecycle::kRunning, 200, surface_a));

  selector_ = std::make_unique<ActorTaskSidePanelTaskSelector>(
      /*web_contents=*/nullptr, &model_,
      base::BindRepeating(
          &ActorTaskSidePanelTaskSelectorTest::OnSelectedTaskChanged,
          base::Unretained(this)));
  ASSERT_EQ(selections_.size(), 1u);
  EXPECT_EQ(last_selection(), task_a);
}

TEST_F(ActorTaskSidePanelTaskSelectorTest, EmitsNulloptWithoutModel) {
  CreateSelector(/*model=*/nullptr);
  ASSERT_EQ(selections_.size(), 1u);
  EXPECT_EQ(last_selection(), std::nullopt);
}

}  // namespace
