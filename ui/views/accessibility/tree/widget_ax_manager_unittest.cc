// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/accessibility/tree/widget_ax_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_clipping_behavior.h"
#include "ui/accessibility/ax_coordinate_system.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_event_generator.h"
#include "ui/accessibility/ax_tree.h"
#include "ui/accessibility/ax_tree_data.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_manager.h"
#include "ui/accessibility/platform/ax_platform_for_test.h"
#include "ui/accessibility/platform/browser_accessibility.h"
#include "ui/accessibility/platform/browser_accessibility_manager.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/accessibility/ax_virtual_view.h"
#include "ui/views/accessibility/tree/widget_ax_manager_test_api.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace views::test {

namespace {

ui::AXNodeID GetUniqueId(View* view) {
  return static_cast<ui::AXNodeID>(view->GetViewAccessibility().GetUniqueId());
}

}  // namespace

class WidgetAXManagerTest : public test::WidgetTest {
 protected:
  WidgetAXManagerTest() = default;
  ~WidgetAXManagerTest() override = default;

  void SetUp() override {
    WidgetTest::SetUp();
    widget_.reset(CreateTopLevelPlatformWidget());
  }

  void TearDown() override {
    widget_.reset();
    WidgetTest::TearDown();
  }

  Widget* widget() { return widget_.get(); }
  WidgetAXManager* manager() { return widget_->ax_manager(); }

  View* AddFocusableView() { return AddFocusableView(widget()->GetRootView()); }

  View* AddFocusableView(View* parent) {
    auto* view = parent->AddChildView(std::make_unique<View>());
    view->SetFocusBehavior(View::FocusBehavior::ALWAYS);
    view->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);
    view->GetViewAccessibility().SetName("Focusable test view");
    return view;
  }

  // Waits for earlier tasks on this sequence, not tasks they enqueue.
  void WaitForPreviouslyPostedTasks() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  std::unique_ptr<Widget> CreateChildWidget(Widget* parent) {
    return base::WrapUnique(CreateChildNativeWidgetWithParent(
        parent, Widget::InitParams::CLIENT_OWNS_WIDGET));
  }

  static ViewAccessibility* FindChildWidgetTreeHost(
      Widget* parent,
      const ui::AXTreeID& child_tree_id) {
    for (ViewAccessibility* child :
         parent->GetRootView()->GetViewAccessibility().GetChildren()) {
      if (!child->view() && child->GetChildTreeID() == child_tree_id) {
        return child;
      }
    }
    return nullptr;
  }

  void ExpectUnhostedTree(const WidgetAXManagerTestApi& api, View* host) {
    EXPECT_EQ(api.parent_ax_tree_id(), ui::AXTreeIDUnknown());
    EXPECT_EQ(host->GetViewAccessibility().GetChildTreeID(),
              ui::AXTreeIDUnknown());
  }

 private:
  WidgetAutoclosePtr widget_;

  base::test::ScopedFeatureList scoped_feature_list_{
      features::kAccessibilityTreeForViews};
};

class WidgetAXManagerObserver : public views::WidgetAXManagerObserver {
 public:
  explicit WidgetAXManagerObserver(base::RepeatingClosure on_enabled = {},
                                   base::RepeatingClosure on_disabled = {})
      : on_enabled_(std::move(on_enabled)),
        on_disabled_(std::move(on_disabled)) {}
  WidgetAXManagerObserver(const WidgetAXManagerObserver&) = delete;
  WidgetAXManagerObserver& operator=(const WidgetAXManagerObserver&) = delete;
  ~WidgetAXManagerObserver() override = default;

  void OnWidgetAXManagerEnabled() override {
    ++enabled_count_;
    if (on_enabled_) {
      on_enabled_.Run();
    }
  }
  void OnWidgetAXManagerDisabled() override {
    ++disabled_count_;
    if (on_disabled_) {
      on_disabled_.Run();
    }
  }

  int enabled_count() const { return enabled_count_; }
  int disabled_count() const { return disabled_count_; }

 private:
  int enabled_count_ = 0;
  int disabled_count_ = 0;
  base::RepeatingClosure on_enabled_;
  base::RepeatingClosure on_disabled_;
};

class WidgetAXManagerEnabledTest : public WidgetAXManagerTest {
 protected:
  void SetUp() override {
    WidgetAXManagerTest::SetUp();
    // The fixture widget predates the AX mode change; enable its manager
    // explicitly when a test needs its native tree.
    enable_accessibility_.emplace(ui::AXMode::kNativeAPIs);
  }

  void TearDown() override {
    enable_accessibility_.reset();
    WidgetAXManagerTest::TearDown();
  }

 private:
  std::optional<ui::ScopedAXModeSetter> enable_accessibility_;
};

TEST_F(WidgetAXManagerTest, InitiallyDisabled) {
  EXPECT_FALSE(manager()->is_enabled());
}

TEST_F(WidgetAXManagerTest, EnableSetsEnabled) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();
  EXPECT_TRUE(manager()->is_enabled());
}

TEST_F(WidgetAXManagerTest, DisableClearsActiveStateAndCancelsPendingUpdates) {
  WidgetAXManagerTestApi api(manager());
  View* view = AddFocusableView();
  widget()->Show();
  api.Enable();
  view->RequestFocus();
  manager()->OnEvent(view->GetViewAccessibility(), ax::mojom::Event::kAlert);
  ASSERT_TRUE(api.processing_update_posted());
  auto native_manager = manager()->GetAXTreeManagerWeakPtrForTesting();

  int callback_count = 0;
  manager()->SetUpdatesAndEventsCallbackForTesting(base::BindLambdaForTesting(
      [&](const std::optional<ui::AXUpdatesAndEvents>&) { ++callback_count; }));
  api.Disable();

  EXPECT_FALSE(manager()->is_enabled());
  EXPECT_FALSE(api.processing_update_posted());
  EXPECT_TRUE(api.pending_events().empty());
  EXPECT_TRUE(api.pending_data_updates().empty());
  EXPECT_FALSE(api.is_observing_focus());
  EXPECT_EQ(manager()->GetFocusedNodeId(), ui::kInvalidAXNodeID);
  EXPECT_FALSE(api.tree_source());
  EXPECT_FALSE(api.has_tree_serializer());
  EXPECT_EQ(api.ax_tree_manager(), nullptr);
  EXPECT_FALSE(native_manager);
  EXPECT_EQ(api.cache()->Get(GetUniqueId(view)), nullptr);

  manager()->OnDataChanged(view->GetViewAccessibility());
  manager()->OnEvent(view->GetViewAccessibility(), ax::mojom::Event::kAlert);
  WaitForPreviouslyPostedTasks();
  EXPECT_EQ(callback_count, 0);
}

TEST_F(WidgetAXManagerTest, DisableNeverEnabledPreservesBasicTree) {
  WidgetAXManagerTestApi api(manager());
  ASSERT_FALSE(manager()->is_enabled());
  auto* basic_manager = api.ax_tree_manager();
  ASSERT_NE(basic_manager, nullptr);
  api.Disable();
  api.Disable();
  EXPECT_EQ(api.ax_tree_manager(), basic_manager);
  EXPECT_EQ(basic_manager->ax_tree()->size(), 1);
}

TEST_F(WidgetAXManagerTest, WidgetCreationUsesCurrentMode) {
  class WidgetWithModeChange : public Widget {
   public:
    explicit WidgetWithModeChange(bool native_at_creation)
        : native_at_creation_(native_at_creation) {}

    void OnNativeWidgetCreated() override {
      ASSERT_TRUE(ax_manager());
      WidgetAXManagerTestApi api(ax_manager());
      EXPECT_FALSE(ax_manager()->is_enabled());
      // Initial setup ran with the opposite mode.
      EXPECT_EQ(api.ax_tree_manager() != nullptr, native_at_creation_);

      // The test platform changes its mode without notifying observers.
      const ui::ScopedAXModeSetter ready_mode(
          native_at_creation_ ? ui::AXMode(ui::AXMode::kNativeAPIs)
                              : ui::AXMode());
      Widget::OnNativeWidgetCreated();
      EXPECT_EQ(ax_manager()->is_enabled(), native_at_creation_);
      ASSERT_NE(api.ax_tree_manager(), nullptr);
      if (!native_at_creation_) {
        EXPECT_EQ(api.ax_tree_manager()->ax_tree()->size(), 1);
      }
      observed_creation = true;
    }

    bool observed_creation = false;

   private:
    const bool native_at_creation_;
  };

  for (bool native_at_creation : {false, true}) {
    SCOPED_TRACE(native_at_creation);
    const ui::ScopedAXModeSetter initial_mode(
        native_at_creation ? ui::AXMode()
                           : ui::AXMode(ui::AXMode::kNativeAPIs));
    WidgetWithModeChange widget(native_at_creation);
    widget.Init(CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                             Widget::InitParams::TYPE_WINDOW));
    EXPECT_TRUE(widget.observed_creation);
  }
}

TEST_F(WidgetAXManagerTest, DisableNotifiesOncePerTransition) {
  WidgetAXManagerTestApi api(manager());
  WidgetAXManagerObserver observer(
      base::BindLambdaForTesting([&] { api.Enable(); }),
      base::BindLambdaForTesting([&] { api.Disable(); }));
  manager()->AddObserver(&observer);
  api.Disable();
  EXPECT_EQ(observer.disabled_count(), 0);
  api.Enable();
  api.Disable();
  api.Disable();
  EXPECT_EQ(observer.disabled_count(), 1);
  api.Enable();
  api.Disable();
  EXPECT_EQ(observer.disabled_count(), 2);
  manager()->RemoveObserver(&observer);
}

TEST_F(WidgetAXManagerTest, EnableDuringDisabledNotificationIsDisallowed) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();
  WidgetAXManagerObserver observer(
      {}, base::BindLambdaForTesting([&] { api.Enable(); }));
  manager()->AddObserver(&observer);

  EXPECT_CHECK_DEATH_WITH(api.Disable(), "!is_changing_enabled_state_");
  manager()->RemoveObserver(&observer);
}

TEST_F(WidgetAXManagerTest, DisableDuringInitialUpdateIsDisallowed) {
  WidgetAXManagerTestApi api(manager());
  manager()->SetUpdatesAndEventsCallbackForTesting(base::BindLambdaForTesting(
      [&](const std::optional<ui::AXUpdatesAndEvents>&) { api.Disable(); }));

  EXPECT_CHECK_DEATH_WITH(api.Enable(), "!is_enabling");
}

TEST_F(WidgetAXManagerTest, DisableDuringEnabledNotificationIsDisallowed) {
  WidgetAXManagerTestApi api(manager());
  WidgetAXManagerObserver observer(
      base::BindLambdaForTesting([&] { api.Disable(); }));
  manager()->AddObserver(&observer);

  EXPECT_CHECK_DEATH_WITH(api.Enable(), "!is_enabling");
  manager()->RemoveObserver(&observer);
}

TEST_F(WidgetAXManagerTest, RehostingDuringEnabledNotificationIsDisallowed) {
  WidgetAXManagerTestApi api(manager());
  WidgetAXManagerObserver observer(base::BindLambdaForTesting([&] {
    manager()->HostAXTreeInView(
        widget()->GetRootView()->GetViewAccessibility());
  }));
  manager()->AddObserver(&observer);

  EXPECT_CHECK_DEATH_WITH(api.Enable(), "!is_enabling");
  manager()->RemoveObserver(&observer);
}

TEST_F(WidgetAXManagerTest, ReenableRebuildsCurrentHierarchyAndFocus) {
  WidgetAXManagerTestApi api(manager());
  View* retained = AddFocusableView();
  View* removed = AddFocusableView();
  const ui::AXNodeID removed_id = GetUniqueId(removed);
  widget()->Show();
  api.Enable();
  retained->RequestFocus();
  const ui::AXTreeID tree_id = manager()->GetAXTreeID();
  api.Disable();

  retained->GetViewAccessibility().SetName("Changed while disabled");
  widget()->GetRootView()->RemoveChildViewT(removed).reset();
  View* added = AddFocusableView();
  added->RequestFocus();

  api.Enable();
  EXPECT_EQ(manager()->GetAXTreeID(), tree_id);
  auto* tree = api.ax_tree_manager()->ax_tree();
  EXPECT_EQ(tree->GetFromId(removed_id), nullptr);
  ASSERT_NE(tree->GetFromId(GetUniqueId(retained)), nullptr);
  EXPECT_EQ(tree->GetFromId(GetUniqueId(retained))
                ->data()
                .GetStringAttribute(ax::mojom::StringAttribute::kName),
            "Changed while disabled");
  EXPECT_NE(tree->GetFromId(GetUniqueId(added)), nullptr);
  EXPECT_EQ(api.ax_tree_manager()->GetTreeData().focus_id, GetUniqueId(added));

  added->GetViewAccessibility().SetName("Updated after re-enable");
  api.WaitForNextSerialization();
  EXPECT_EQ(tree->GetFromId(GetUniqueId(added))
                ->data()
                .GetStringAttribute(ax::mojom::StringAttribute::kName),
            "Updated after re-enable");
}

TEST_F(WidgetAXManagerTest, IsEnabledAfterAXModeAdded) {
  // Initially, the manager should not be enabled.
  ASSERT_FALSE(manager()->is_enabled());

  // Simulate that AXMode with kNativeAPIs was added.
  ui::AXPlatform::GetInstance().NotifyModeAdded(ui::AXMode::kNativeAPIs);
  EXPECT_TRUE(manager()->is_enabled());
}

TEST_F(WidgetAXManagerTest,
       AXModeAddedInitializesDescendantCachesBeforeSerialization) {
  class LazyInitView : public View {
   public:
    void OnAccessibilityInitializing(ui::AXNodeData* data) override {
      data->AddStringAttribute(ax::mojom::StringAttribute::kDescription,
                               "lazy description");
    }
  };

  WidgetAXManagerTestApi api(manager());
  View* child = widget()->GetRootView()->AddChildView<View>(
      std::make_unique<LazyInitView>());
  ASSERT_FALSE(manager()->is_enabled());
  ASSERT_FALSE(child->GetViewAccessibility().is_initialized());

  const ui::ScopedAXModeSetter ax_mode_setter(ui::AXMode::kNativeAPIs);
  ui::AXPlatform::GetInstance().NotifyModeAdded(ui::AXMode::kNativeAPIs);

  ASSERT_TRUE(manager()->is_enabled());
  EXPECT_TRUE(child->GetViewAccessibility().is_initialized());
  EXPECT_FALSE(api.processing_update_posted());
  EXPECT_TRUE(api.pending_data_updates().empty());

  const ui::AXNode* node =
      api.ax_tree_manager()->ax_tree()->GetFromId(GetUniqueId(child));
  ASSERT_NE(nullptr, node);
  EXPECT_EQ("lazy description", node->data().GetStringAttribute(
                                    ax::mojom::StringAttribute::kDescription));
}

TEST_F(WidgetAXManagerTest, Enable_SerializesSubtree) {
  WidgetAXManagerTestApi api(manager());

  View* root = widget()->GetRootView();
  auto* c1 = root->AddChildView(std::make_unique<View>());
  auto* c2 = root->AddChildView(std::make_unique<View>());
  auto* g1 = c1->AddChildView(std::make_unique<View>());
  auto* g2 = c2->AddChildView(std::make_unique<View>());

  auto& rax = root->GetViewAccessibility();
  auto& c1ax = c1->GetViewAccessibility();
  auto& c2ax = c2->GetViewAccessibility();
  auto& g1ax = g1->GetViewAccessibility();
  auto& g2ax = g2->GetViewAccessibility();

  EXPECT_EQ(api.cache()->Get(rax.GetUniqueId()),
            &widget()->GetRootView()->GetViewAccessibility());
  EXPECT_EQ(api.cache()->Get(c1ax.GetUniqueId()), nullptr);
  EXPECT_EQ(api.cache()->Get(c2ax.GetUniqueId()), nullptr);
  EXPECT_EQ(api.cache()->Get(g1ax.GetUniqueId()), nullptr);
  EXPECT_EQ(api.cache()->Get(g2ax.GetUniqueId()), nullptr);

  api.Enable();

  EXPECT_EQ(api.cache()->Get(rax.GetUniqueId()), &rax);
  EXPECT_EQ(api.cache()->Get(c1ax.GetUniqueId()), &c1ax);
  EXPECT_EQ(api.cache()->Get(c2ax.GetUniqueId()), &c2ax);
  EXPECT_EQ(api.cache()->Get(g1ax.GetUniqueId()), &g1ax);
  EXPECT_EQ(api.cache()->Get(g2ax.GetUniqueId()), &g2ax);

  EXPECT_FALSE(api.cache()->HasCachedChildren(&rax));
  EXPECT_FALSE(api.cache()->HasCachedChildren(&c1ax));
  EXPECT_FALSE(api.cache()->HasCachedChildren(&c2ax));
  EXPECT_FALSE(api.cache()->HasCachedChildren(&g1ax));
  EXPECT_FALSE(api.cache()->HasCachedChildren(&g2ax));
}

TEST_F(WidgetAXManagerTest, InitInitializesBasicAXTreeManagerWhenAXOff) {
  WidgetAXManager manager(widget());
  WidgetAXManagerTestApi api(&manager);

  EXPECT_EQ(api.ax_tree_manager(), nullptr);
  manager.Init();
  EXPECT_NE(api.ax_tree_manager(), nullptr);

  auto& rax = widget()->GetRootView()->GetViewAccessibility();
  EXPECT_EQ(api.cache()->Get(rax.GetUniqueId()), &rax);
  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->size(), 1);

  EXPECT_EQ(api.ax_tree_manager()->GetRoot()->id(), rax.GetUniqueId());
  auto* basic_manager = api.ax_tree_manager();
  manager.Init();
  EXPECT_EQ(api.ax_tree_manager(), basic_manager);
}

TEST_F(WidgetAXManagerTest, InitInitializesFullyAXTreeManagerWhenAXOn) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAXManager manager(widget());
  WidgetAXManagerTestApi api(&manager);

  EXPECT_EQ(api.ax_tree_manager(), nullptr);
  manager.Init();
  EXPECT_TRUE(manager.is_enabled());
  EXPECT_NE(api.ax_tree_manager(), nullptr);

  EXPECT_GT(api.ax_tree_manager()->ax_tree()->size(), 1);
}

// Init() should enable the manager when kNativeAPIs is set
// alongside other AXMode flags.
TEST_F(WidgetAXManagerTest, InitEnablesWhenMultipleAXModeFlagsSet) {
  ui::ScopedAXModeSetter enable_accessibility(ui::kAXModeComplete);
  WidgetAXManager manager(widget());
  WidgetAXManagerTestApi api(&manager);

  EXPECT_EQ(api.ax_tree_manager(), nullptr);
  manager.Init();
  EXPECT_TRUE(manager.is_enabled());
  EXPECT_NE(api.ax_tree_manager(), nullptr);

  EXPECT_GT(api.ax_tree_manager()->ax_tree()->size(), 1);
}

TEST_F(WidgetAXManagerTest, InitWithAXModeOnTracksFocusAfterWidgetCreated) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAutoclosePtr widget(CreateTopLevelPlatformWidget());
  WidgetAXManager* manager = widget->ax_manager();

  ASSERT_TRUE(manager->is_enabled());

  View* view = widget->GetRootView()->AddChildView(std::make_unique<View>());
  view->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  view->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);

  widget->Show();
  view->RequestFocus();

  EXPECT_EQ(manager->GetFocusedNodeId(),
            view->GetViewAccessibility().GetUniqueId());
}

TEST_F(WidgetAXManagerTest, Init_DoesNotInitAXTreeManagerForNonTopLevel) {
  std::unique_ptr<Widget> child_widget =
      base::WrapUnique(CreateChildNativeWidgetWithParent(
          widget(), Widget::InitParams::CLIENT_OWNS_WIDGET));

  auto* child_mgr = child_widget->ax_manager();
  WidgetAXManagerTestApi child_api(child_mgr);

  ASSERT_FALSE(child_widget->is_top_level());

  // Init() should not create an AXTreeManager on that child widget.
  EXPECT_EQ(child_api.ax_tree_manager(), nullptr);
  child_mgr->Init();
  EXPECT_EQ(child_api.ax_tree_manager(), nullptr);

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerTest, ChildWidget_EnableSerializesFullTree) {
  std::unique_ptr<Widget> child_widget =
      base::WrapUnique(CreateChildNativeWidgetWithParent(
          widget(), Widget::InitParams::CLIENT_OWNS_WIDGET));
  auto* child_mgr = child_widget->ax_manager();
  child_mgr->Init();

  WidgetAXManagerTestApi child_api(child_mgr);

  View* child_root = child_widget->GetRootView();
  auto* c1 = child_root->AddChildView(std::make_unique<View>());
  auto* c2 = child_root->AddChildView(std::make_unique<View>());
  auto* g1 = c1->AddChildView(std::make_unique<View>());
  auto* g2 = c2->AddChildView(std::make_unique<View>());

  EXPECT_EQ(child_api.ax_tree_manager(), nullptr);

  ui::AXPlatform::GetInstance().NotifyModeAdded(ui::AXMode::kNativeAPIs);

  EXPECT_TRUE(child_mgr->is_enabled());
  EXPECT_NE(child_api.ax_tree_manager(), nullptr);

  // Expect >1 because the whole subtree (root + descendants) should be
  // serialized.
  EXPECT_GT(child_api.ax_tree_manager()->ax_tree()->size(), 1);

  // Spot-check that descendants made it into the tree.
  EXPECT_NE(child_api.ax_tree_manager()->ax_tree()->GetFromId(
                GetUniqueId(child_root)),
            nullptr);
  EXPECT_NE(child_api.ax_tree_manager()->ax_tree()->GetFromId(GetUniqueId(c1)),
            nullptr);
  EXPECT_NE(child_api.ax_tree_manager()->ax_tree()->GetFromId(GetUniqueId(c2)),
            nullptr);
  EXPECT_NE(child_api.ax_tree_manager()->ax_tree()->GetFromId(GetUniqueId(g1)),
            nullptr);
  EXPECT_NE(child_api.ax_tree_manager()->ax_tree()->GetFromId(GetUniqueId(g2)),
            nullptr);

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerEnabledTest, InitParamsCreatesParentRelationship) {
  WidgetAXManagerTestApi parent_api(manager());

  std::unique_ptr<Widget> child_widget =
      base::WrapUnique(CreateChildNativeWidgetWithParent(
          widget(), Widget::InitParams::CLIENT_OWNS_WIDGET));
  auto* child_mgr = child_widget->ax_manager();
  WidgetAXManagerTestApi child_api(child_mgr);

  // The AX manager should have picked up the parent when Init() ran.
  EXPECT_EQ(child_api.parent_ax_tree_id(), parent_api.ax_tree_id());

  child_api.TearDown();

  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerTest, ChildWidgetSerializedTreeDataIncludesParentTreeId) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAutoclosePtr parent(CreateTopLevelPlatformWidget());
  WidgetAXManagerTestApi parent_api(parent->ax_manager());
  ASSERT_TRUE(parent->ax_manager()->is_enabled());

  std::unique_ptr<Widget> child_widget =
      base::WrapUnique(CreateChildNativeWidgetWithParent(
          parent.get(), Widget::InitParams::CLIENT_OWNS_WIDGET));
  WidgetAXManager* child_manager = child_widget->ax_manager();
  WidgetAXManagerTestApi child_api(child_manager);
  ASSERT_TRUE(child_manager->is_enabled());
  ASSERT_NE(child_api.ax_tree_manager(), nullptr);

  EXPECT_EQ(child_api.parent_ax_tree_id(), parent_api.ax_tree_id());
  EXPECT_EQ(child_api.ax_tree_manager()->GetTreeData().parent_tree_id,
            parent_api.ax_tree_id());

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerEnabledTest, ReparentWidgetBetweenParents) {
  WidgetAXManagerTestApi parent1_api(manager());

  WidgetAutoclosePtr parent2(CreateTopLevelPlatformWidget());
  WidgetAXManagerTestApi parent2_api(parent2->ax_manager());

  std::unique_ptr<Widget> child_widget =
      base::WrapUnique(CreateChildNativeWidgetWithParent(
          widget(), Widget::InitParams::CLIENT_OWNS_WIDGET));

  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  EXPECT_EQ(child_api.parent_ax_tree_id(), parent1_api.ax_tree_id());

  // Reparent via Widget::Reparent() should update the parent AXTreeID.
  child_widget->Reparent(parent2.get());
  EXPECT_EQ(child_api.parent_ax_tree_id(), parent2_api.ax_tree_id());

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerEnabledTest, RemovingChildResetsParent) {
  std::unique_ptr<Widget> child_widget =
      base::WrapUnique(CreateChildNativeWidgetWithParent(
          widget(), Widget::InitParams::CLIENT_OWNS_WIDGET));
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  ASSERT_NE(child_api.parent_ax_tree_id(), ui::AXTreeID());

  // Detach the child widget from its parent should reset the parent AXTreeID.
  child_widget->Reparent(nullptr);
  EXPECT_EQ(child_api.parent_ax_tree_id(), ui::AXTreeID());

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerEnabledTest, HostAXTreeInViewSetsParentAndChildTreeIds) {
  View* host_view = AddFocusableView();
  WidgetAutoclosePtr hosted_widget(CreateTopLevelPlatformWidget());
  WidgetAXManager* hosted_manager = hosted_widget->ax_manager();

  WidgetAXManagerTestApi host_api(manager());
  {
    WidgetAXManagerTestApi hosted_api(hosted_manager);

    hosted_manager->HostAXTreeInView(host_view->GetViewAccessibility());

    EXPECT_EQ(host_api.ax_tree_id(), hosted_api.parent_ax_tree_id());
    EXPECT_EQ(hosted_api.ax_tree_id(),
              host_view->GetViewAccessibility().GetChildTreeID());
  }
}

TEST_F(WidgetAXManagerEnabledTest, HostAXTreeInViewWithSameWidgetClearsHost) {
  View* host_view = AddFocusableView();
  WidgetAutoclosePtr hosted_widget(CreateTopLevelPlatformWidget());
  WidgetAXManager* hosted_manager = hosted_widget->ax_manager();
  View* hosted_view =
      hosted_widget->GetRootView()->AddChildView(std::make_unique<View>());

  {
    WidgetAXManagerTestApi hosted_api(hosted_manager);

    hosted_manager->HostAXTreeInView(host_view->GetViewAccessibility());
    ASSERT_EQ(hosted_api.ax_tree_id(),
              host_view->GetViewAccessibility().GetChildTreeID());

    hosted_manager->HostAXTreeInView(hosted_view->GetViewAccessibility());

    EXPECT_EQ(ui::AXTreeIDUnknown(), hosted_api.parent_ax_tree_id());
    EXPECT_EQ(ui::AXTreeIDUnknown(),
              host_view->GetViewAccessibility().GetChildTreeID());
    EXPECT_EQ(ui::AXTreeIDUnknown(),
              hosted_view->GetViewAccessibility().GetChildTreeID());
  }
}

TEST_F(WidgetAXManagerEnabledTest, ScheduleUnhostAXTreeClearsAfterPostedTask) {
  View* host_view = AddFocusableView();
  WidgetAutoclosePtr hosted_widget(CreateTopLevelPlatformWidget());
  WidgetAXManager* hosted_manager = hosted_widget->ax_manager();

  WidgetAXManagerTestApi host_api(manager());
  {
    WidgetAXManagerTestApi hosted_api(hosted_manager);

    hosted_manager->HostAXTreeInView(host_view->GetViewAccessibility());
    hosted_manager->ScheduleUnhostAXTree();

    EXPECT_EQ(host_api.ax_tree_id(), hosted_api.parent_ax_tree_id());
    EXPECT_EQ(hosted_api.ax_tree_id(),
              host_view->GetViewAccessibility().GetChildTreeID());

    WaitForPreviouslyPostedTasks();

    EXPECT_EQ(ui::AXTreeIDUnknown(), hosted_api.parent_ax_tree_id());
    EXPECT_EQ(ui::AXTreeIDUnknown(),
              host_view->GetViewAccessibility().GetChildTreeID());
  }
}

TEST_F(WidgetAXManagerEnabledTest, ScheduleUnhostAXTreeDoesNotClearNewHost) {
  View* old_host_view = AddFocusableView();
  View* new_host_view = AddFocusableView();
  WidgetAutoclosePtr hosted_widget(CreateTopLevelPlatformWidget());
  WidgetAXManager* hosted_manager = hosted_widget->ax_manager();

  WidgetAXManagerTestApi host_api(manager());
  {
    WidgetAXManagerTestApi hosted_api(hosted_manager);

    hosted_manager->HostAXTreeInView(old_host_view->GetViewAccessibility());
    hosted_manager->ScheduleUnhostAXTree();
    hosted_manager->HostAXTreeInView(new_host_view->GetViewAccessibility());

    EXPECT_EQ(ui::AXTreeIDUnknown(),
              old_host_view->GetViewAccessibility().GetChildTreeID());
    EXPECT_EQ(host_api.ax_tree_id(), hosted_api.parent_ax_tree_id());
    EXPECT_EQ(hosted_api.ax_tree_id(),
              new_host_view->GetViewAccessibility().GetChildTreeID());

    WaitForPreviouslyPostedTasks();

    EXPECT_EQ(ui::AXTreeIDUnknown(),
              old_host_view->GetViewAccessibility().GetChildTreeID());
    EXPECT_EQ(host_api.ax_tree_id(), hosted_api.parent_ax_tree_id());
    EXPECT_EQ(hosted_api.ax_tree_id(),
              new_host_view->GetViewAccessibility().GetChildTreeID());
  }
}

TEST_F(WidgetAXManagerEnabledTest, VisibleChildWidgetGetsAHostInTheParentTree) {
  WidgetAXManagerTestApi parent_api(manager());
  widget()->Show();

  std::unique_ptr<Widget> child_widget = CreateChildWidget(widget());
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  child_widget->Show();

  ViewAccessibility* host =
      FindChildWidgetTreeHost(widget(), child_api.ax_tree_id());
  ASSERT_NE(host, nullptr);
  EXPECT_TRUE(host->GetIsIgnored());
  EXPECT_EQ(child_api.parent_ax_tree_id(), parent_api.ax_tree_id());

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerEnabledTest, ChildWidgetHostComesAfterTheRealChildren) {
  widget()->Show();
  View* real_child = AddFocusableView();

  std::unique_ptr<Widget> child_widget = CreateChildWidget(widget());
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  child_widget->Show();

  {
    // The children hold raw pointers, so drop them before the hosts go away.
    const auto children =
        widget()->GetRootView()->GetViewAccessibility().GetChildren();
    const auto real_child_it =
        std::ranges::find(children, &real_child->GetViewAccessibility());
    const auto host_it = std::ranges::find(
        children, FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()));
    ASSERT_NE(real_child_it, children.end());
    ASSERT_NE(host_it, children.end());
    EXPECT_LT(real_child_it, host_it);
  }

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerEnabledTest, ChildWidgetHostFollowsTheWidgetVisibility) {
  widget()->Show();

  std::unique_ptr<Widget> child_widget = CreateChildWidget(widget());
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  child_widget->Show();
  ASSERT_NE(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);

  child_widget->Hide();
  EXPECT_EQ(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);

  child_widget->Show();
  EXPECT_NE(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerEnabledTest, EachChildWidgetGetsItsOwnHost) {
  widget()->Show();

  std::unique_ptr<Widget> first = CreateChildWidget(widget());
  std::unique_ptr<Widget> second = CreateChildWidget(widget());
  WidgetAXManagerTestApi first_api(first->ax_manager());
  WidgetAXManagerTestApi second_api(second->ax_manager());
  first->Show();
  second->Show();

  ViewAccessibility* first_host =
      FindChildWidgetTreeHost(widget(), first_api.ax_tree_id());
  ViewAccessibility* second_host =
      FindChildWidgetTreeHost(widget(), second_api.ax_tree_id());
  ASSERT_NE(first_host, nullptr);
  ASSERT_NE(second_host, nullptr);
  EXPECT_NE(first_host, second_host);

  first_api.TearDown();
  second_api.TearDown();
  first->CloseNow();
  second->CloseNow();
  first.reset();
  second.reset();
}

TEST_F(WidgetAXManagerEnabledTest, ChildWidgetHostGoesAwayWithTheWidget) {
  widget()->Show();

  std::unique_ptr<Widget> child_widget = CreateChildWidget(widget());
  const ui::AXTreeID child_tree_id =
      WidgetAXManagerTestApi(child_widget->ax_manager()).ax_tree_id();
  child_widget->Show();
  ASSERT_NE(FindChildWidgetTreeHost(widget(), child_tree_id), nullptr);

  child_widget->CloseNow();
  child_widget.reset();

  EXPECT_EQ(FindChildWidgetTreeHost(widget(), child_tree_id), nullptr);
}

TEST_F(WidgetAXManagerEnabledTest, HostAXTreeInViewReplacesTheChildWidgetHost) {
  widget()->Show();
  View* host_view = AddFocusableView();

  std::unique_ptr<Widget> child_widget = CreateChildWidget(widget());
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  child_widget->Show();
  ASSERT_NE(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);

  child_widget->ax_manager()->HostAXTreeInView(
      host_view->GetViewAccessibility());

  EXPECT_EQ(host_view->GetViewAccessibility().GetChildTreeID(),
            child_api.ax_tree_id());
  EXPECT_EQ(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerEnabledTest, UnhostingRestoresTheChildWidgetHost) {
  widget()->Show();
  View* host_view = AddFocusableView();

  std::unique_ptr<Widget> child_widget = CreateChildWidget(widget());
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  child_widget->Show();

  child_widget->ax_manager()->HostAXTreeInView(
      host_view->GetViewAccessibility());
  ASSERT_EQ(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);

  child_widget->ax_manager()->ScheduleUnhostAXTree();
  WaitForPreviouslyPostedTasks();

  EXPECT_EQ(host_view->GetViewAccessibility().GetChildTreeID(),
            ui::AXTreeIDUnknown());
  EXPECT_NE(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerEnabledTest, ReparentingAChildWidgetMovesItsHost) {
  widget()->Show();
  WidgetAutoclosePtr new_parent(CreateTopLevelPlatformWidget());
  new_parent->Show();

  std::unique_ptr<Widget> child_widget = CreateChildWidget(widget());
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  child_widget->Show();
  ASSERT_NE(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);

  child_widget->Reparent(new_parent.get());

  EXPECT_EQ(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);
  EXPECT_NE(FindChildWidgetTreeHost(new_parent.get(), child_api.ax_tree_id()),
            nullptr);
  EXPECT_EQ(child_api.parent_ax_tree_id(),
            WidgetAXManagerTestApi(new_parent->ax_manager()).ax_tree_id());

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerEnabledTest,
       HostedTreeKeepsItsParentIdWhenTheWidgetHides) {
  View* host_view = AddFocusableView();
  WidgetAutoclosePtr hosted_widget(CreateTopLevelPlatformWidget());
  WidgetAXManagerTestApi host_api(manager());
  WidgetAXManagerTestApi hosted_api(hosted_widget->ax_manager());

  hosted_widget->ax_manager()->HostAXTreeInView(
      host_view->GetViewAccessibility());
  ASSERT_EQ(hosted_api.parent_ax_tree_id(), host_api.ax_tree_id());

  // The host View lives in a widget that is not the parent widget, so the
  // visibility of this widget must not drop the connection.
  hosted_widget->Show();
  EXPECT_EQ(hosted_api.parent_ax_tree_id(), host_api.ax_tree_id());

  hosted_widget->Hide();
  EXPECT_EQ(hosted_api.parent_ax_tree_id(), host_api.ax_tree_id());
  EXPECT_EQ(host_view->GetViewAccessibility().GetChildTreeID(),
            hosted_api.ax_tree_id());

  hosted_api.TearDown();
}

TEST_F(WidgetAXManagerEnabledTest, DisableRemovesAndReenableRestoresChildHost) {
  widget()->Show();
  auto child_widget = CreateChildWidget(widget());
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  child_widget->Show();
  ASSERT_NE(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);

  child_api.Disable();
  EXPECT_EQ(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);
  EXPECT_EQ(child_api.parent_ax_tree_id(), ui::AXTreeIDUnknown());
  child_widget->Hide();
  child_widget->Show();
  EXPECT_EQ(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);

  child_api.Enable();
  EXPECT_NE(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);
  EXPECT_EQ(child_api.parent_ax_tree_id(), manager()->GetAXTreeID());
  EXPECT_EQ(child_api.ax_tree_manager()->GetTreeData().parent_tree_id,
            manager()->GetAXTreeID());
  EXPECT_EQ(manager()->child_widget_tree_host_count(), 1u);
}

TEST_F(WidgetAXManagerEnabledTest,
       ReenablePreservesChildHostsAsStructuralIntent) {
  widget()->Show();
  auto child_widget = CreateChildWidget(widget());
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  WidgetAXManagerTestApi parent_api(manager());
  parent_api.Enable();
  child_widget->Show();
  WaitForPreviouslyPostedTasks();
  ASSERT_TRUE(child_api.ax_tree_manager()->CanFireEvents());

  parent_api.Disable();

  EXPECT_TRUE(child_widget->ax_manager()->is_enabled());
  EXPECT_EQ(manager()->child_widget_tree_host_count(), 1u);
  EXPECT_FALSE(child_api.ax_tree_manager()->CanFireEvents());
  EXPECT_EQ(child_api.ax_tree_manager()->GetParentNodeFromParentTree(),
            nullptr);

  parent_api.Enable();
  WaitForPreviouslyPostedTasks();

  EXPECT_EQ(child_api.ax_tree_manager()->GetRootManager(),
            parent_api.ax_tree_manager());
  EXPECT_TRUE(child_api.ax_tree_manager()->CanFireEvents());
  EXPECT_EQ(manager()->child_widget_tree_host_count(), 1u);
}

TEST_F(WidgetAXManagerEnabledTest,
       ReenableRestoresExplicitHostWithoutDuplicate) {
  widget()->Show();
  auto child_widget = CreateChildWidget(widget());
  WidgetAutoclosePtr host_widget(CreateTopLevelPlatformWidget());
  View* host_view =
      host_widget->GetContentsView()->AddChildView(std::make_unique<View>());
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  child_widget->Show();
  child_widget->ax_manager()->HostAXTreeInView(
      host_view->GetViewAccessibility());

  child_api.Disable();
  ExpectUnhostedTree(child_api, host_view);
  EXPECT_EQ(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);

  bool initial_update_attempted = false;
  child_widget->ax_manager()->SetUpdatesAndEventsCallbackForTesting(
      base::BindLambdaForTesting(
          [&](const std::optional<ui::AXUpdatesAndEvents>&) {
            initial_update_attempted = true;
            EXPECT_EQ(host_view->GetViewAccessibility().GetChildTreeID(),
                      ui::AXTreeIDUnknown());
          }));
  child_api.Enable();
  child_widget->ax_manager()->SetUpdatesAndEventsCallbackForTesting({});
  EXPECT_TRUE(initial_update_attempted);
  EXPECT_EQ(child_api.parent_ax_tree_id(),
            host_widget->ax_manager()->GetAXTreeID());
  EXPECT_EQ(host_view->GetViewAccessibility().GetChildTreeID(),
            child_api.ax_tree_id());
  EXPECT_EQ(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);
}

TEST_F(WidgetAXManagerTest, HostingWhileDisabledConnectsOnlyOnEnable) {
  View* host_view = AddFocusableView();
  WidgetAutoclosePtr hosted_widget(CreateTopLevelPlatformWidget());
  WidgetAXManagerTestApi hosted_api(hosted_widget->ax_manager());
  hosted_widget->ax_manager()->HostAXTreeInView(
      host_view->GetViewAccessibility());
  ExpectUnhostedTree(hosted_api, host_view);
  hosted_api.Enable();
  EXPECT_EQ(hosted_api.parent_ax_tree_id(),
            WidgetAXManagerTestApi(manager()).ax_tree_id());
  EXPECT_EQ(host_view->GetViewAccessibility().GetChildTreeID(),
            hosted_api.ax_tree_id());
}

TEST_F(WidgetAXManagerEnabledTest, ScheduledUnhostWhileDisabledClearsIntent) {
  View* host_view = AddFocusableView();
  WidgetAutoclosePtr hosted_widget(CreateTopLevelPlatformWidget());
  WidgetAXManagerTestApi hosted_api(hosted_widget->ax_manager());
  hosted_widget->ax_manager()->HostAXTreeInView(
      host_view->GetViewAccessibility());
  // The unhost task must survive Disable(), unlike pending update tasks.
  hosted_widget->ax_manager()->ScheduleUnhostAXTree();
  hosted_api.Disable();
  WaitForPreviouslyPostedTasks();
  hosted_api.Enable();
  ExpectUnhostedTree(hosted_api, host_view);
}

TEST_F(WidgetAXManagerEnabledTest,
       DetachedExplicitHostFallsBackToWidgetParent) {
  widget()->Show();
  auto child_widget = CreateChildWidget(widget());
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  child_widget->Show();
  WidgetAutoclosePtr host_widget(CreateTopLevelPlatformWidget());
  View* host_view =
      host_widget->GetContentsView()->AddChildView(std::make_unique<View>());
  child_widget->ax_manager()->HostAXTreeInView(
      host_view->GetViewAccessibility());
  ASSERT_EQ(child_api.parent_ax_tree_id(),
            WidgetAXManagerTestApi(host_widget->ax_manager()).ax_tree_id());

  child_api.Disable();
  auto detached_host =
      host_widget->GetContentsView()->RemoveChildViewT(host_view);
  child_api.Enable();

  EXPECT_EQ(child_api.parent_ax_tree_id(), manager()->GetAXTreeID());
  EXPECT_EQ(detached_host->GetViewAccessibility().GetChildTreeID(),
            ui::AXTreeIDUnknown());
  EXPECT_NE(FindChildWidgetTreeHost(widget(), child_api.ax_tree_id()), nullptr);
  EXPECT_EQ(manager()->child_widget_tree_host_count(), 1u);
}

TEST_F(WidgetAXManagerTest, ChildWidgetTreeIsWalkableFromTheParentTree) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAutoclosePtr parent(CreateTopLevelPlatformWidget());
  parent->Show();
  WidgetAXManagerTestApi parent_api(parent->ax_manager());
  ASSERT_TRUE(parent->ax_manager()->is_enabled());

  std::unique_ptr<Widget> child_widget = CreateChildWidget(parent.get());
  WidgetAXManagerTestApi child_api(child_widget->ax_manager());
  child_widget->Show();
  ASSERT_TRUE(child_widget->ax_manager()->is_enabled());

  WaitForPreviouslyPostedTasks();
  WaitForPreviouslyPostedTasks();

  ViewAccessibility* host =
      FindChildWidgetTreeHost(parent.get(), child_api.ax_tree_id());
  ASSERT_NE(host, nullptr);
  ui::AXNode* host_node =
      parent_api.ax_tree_manager()->ax_tree()->GetFromId(host->GetUniqueId());
  ASSERT_NE(host_node, nullptr);

  ui::AXTreeManager* child_tree_manager =
      ui::AXTreeManager::ForChildTree(*host_node);
  ASSERT_NE(child_tree_manager, nullptr);
  EXPECT_EQ(child_tree_manager->GetTreeID(), child_api.ax_tree_id());
  EXPECT_EQ(child_api.ax_tree_manager()->GetParentNodeFromParentTree(),
            host_node);

  // The host is ignored, thus the hosted tree takes its place.
  ui::AXNode* parent_root = parent_api.ax_tree_manager()->ax_tree()->root();
  EXPECT_TRUE(host_node->IsIgnoredChildTreeHost());
  EXPECT_GT(parent_root->GetUnignoredChildCountCrossingTreeBoundary(),
            parent_root->GetUnignoredChildCount());

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

class WidgetAXManagerOffTest : public ViewsTestBase {
 protected:
  WidgetAXManagerOffTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kAccessibilityTreeForViews);
  }
  ~WidgetAXManagerOffTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// This death test verifies that Create() crashes (via CHECK) when the flag is
// off.
TEST_F(WidgetAXManagerOffTest, CrashesWhenFlagOff) {
  auto widget = std::make_unique<Widget>();
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(0, 0, 500, 500);
  widget->Init(std::move(params));

  auto create_manager = [&]() { WidgetAXManager manager(widget.get()); };
  EXPECT_DEATH(create_manager(), "");

  widget->CloseNow();
  widget.reset();
}

TEST_F(WidgetAXManagerTest, OnEvent_PostsSingleTaskAndQueuesCorrectly) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  EXPECT_TRUE(api.pending_events().empty());
  EXPECT_TRUE(api.pending_data_updates().empty());
  EXPECT_FALSE(api.processing_update_posted());

  auto* v1 = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  auto* v2 = widget()->GetRootView()->AddChildView(std::make_unique<View>());

  // Wait for the serialization triggered by adding the child views to flush.
  api.WaitForNextSerialization();

  // Fire an event on v1, one on v2, before the first send.
  auto before = task_environment()->GetPendingMainThreadTaskCount();
  manager()->OnEvent(v1->GetViewAccessibility(),
                     ax::mojom::Event::kControlsChanged);
  manager()->OnEvent(v2->GetViewAccessibility(),
                     ax::mojom::Event::kControlsChanged);

  // Still just one task posted.
  EXPECT_EQ(task_environment()->GetPendingMainThreadTaskCount(), before + 1u);
  EXPECT_TRUE(api.processing_update_posted());

  // pending_events has three entries, pending_data_updates has two unique IDs.
  EXPECT_EQ(api.pending_events().size(), 2u);
  EXPECT_EQ(api.pending_data_updates().size(), 2u);

  // After run, everything clears.
  api.WaitForNextSerialization();
  EXPECT_EQ(api.pending_events().size(), 0u);
  EXPECT_EQ(api.pending_data_updates().size(), 0u);
  EXPECT_FALSE(api.processing_update_posted());

  ASSERT_EQ(api.last_serialization().events.size(), 2u);
  ASSERT_GE(api.last_serialization().updates.size(), 1u);
  EXPECT_EQ(api.last_serialization().events[0].event_type,
            ax::mojom::Event::kControlsChanged);
  EXPECT_EQ(api.last_serialization().events[1].event_type,
            ax::mojom::Event::kControlsChanged);
}

TEST_F(WidgetAXManagerTest, DiesOnUnhandledEventRouting) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  EXPECT_CHECK_DEATH_WITH(
      {
        manager()->OnEvent(widget()->GetRootView()->GetViewAccessibility(),
                           ax::mojom::Event::kMouseMoved);
        api.WaitForNextSerialization();
      },
      "Unhandled event");
}

TEST_F(WidgetAXManagerTest, OnDataChanged_PostsSingleTaskAndQueuesCorrectly) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  EXPECT_TRUE(api.pending_events().empty());
  EXPECT_TRUE(api.pending_data_updates().empty());
  EXPECT_FALSE(api.processing_update_posted());

  auto before = task_environment()->GetPendingMainThreadTaskCount();

  auto* v1 = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  widget()->GetRootView()->AddChildView(std::make_unique<View>());

  // We don't explicitly call OnDataChanged for v1 and v2 because adding those
  // views as children of the root view should automatically call it.

  // One task scheduled, two unique IDs in pending_data_updates.
  EXPECT_EQ(task_environment()->GetPendingMainThreadTaskCount(), before + 1u);
  EXPECT_TRUE(api.processing_update_posted());
  EXPECT_EQ(api.pending_events().size(), 0u);
  // Three unique IDs: v1, v2, and their parent view.
  EXPECT_EQ(api.pending_data_updates().size(), 3u);

  // Duplicate data-change for v1 should not grow the set.
  before = task_environment()->GetPendingMainThreadTaskCount();
  manager()->OnDataChanged(v1->GetViewAccessibility());
  EXPECT_EQ(api.pending_data_updates().size(), 3u);
  EXPECT_EQ(task_environment()->GetPendingMainThreadTaskCount(), before);

  // After run, clear everything.
  api.WaitForNextSerialization();

  EXPECT_EQ(api.pending_data_updates().size(), 0u);
  EXPECT_FALSE(api.processing_update_posted());

  ASSERT_EQ(api.last_serialization().updates.size(), 1u);
  EXPECT_FALSE(api.last_serialization().updates[0].nodes.empty());
}

TEST_F(WidgetAXManagerTest, OnEvent_CanScheduleAgainAfterSend) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  api.WaitForNextSerialization();

  // First batch.
  manager()->OnEvent(v->GetViewAccessibility(),
                     ax::mojom::Event::kControlsChanged);
  api.WaitForNextSerialization();

  EXPECT_FALSE(api.processing_update_posted());
  EXPECT_TRUE(api.pending_events().empty());
  EXPECT_TRUE(api.pending_data_updates().empty());
  ASSERT_EQ(api.last_serialization().events.size(), 1u);
  EXPECT_EQ(api.last_serialization().events[0].event_type,
            ax::mojom::Event::kControlsChanged);

  // Second batch.
  auto before = task_environment()->GetPendingMainThreadTaskCount();
  manager()->OnEvent(v->GetViewAccessibility(),
                     ax::mojom::Event::kControlsChanged);
  EXPECT_EQ(task_environment()->GetPendingMainThreadTaskCount(), before + 1u);
  EXPECT_TRUE(api.processing_update_posted());
  EXPECT_EQ(api.pending_events().size(), 1u);
  EXPECT_EQ(api.pending_data_updates().size(), 1u);

  api.WaitForNextSerialization();
  ASSERT_EQ(api.last_serialization().events.size(), 1u);
  EXPECT_EQ(api.last_serialization().events[0].event_type,
            ax::mojom::Event::kControlsChanged);
}

TEST_F(WidgetAXManagerTest, OnDataChanged_CanScheduleAgainAfterSend) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  api.WaitForNextSerialization();

  // First batch.
  manager()->OnDataChanged(v->GetViewAccessibility());
  WaitForPreviouslyPostedTasks();
  EXPECT_FALSE(api.processing_update_posted());
  EXPECT_TRUE(api.pending_events().empty());
  EXPECT_TRUE(api.pending_data_updates().empty());

  // Second batch.
  auto before = task_environment()->GetPendingMainThreadTaskCount();
  manager()->OnDataChanged(v->GetViewAccessibility());
  EXPECT_EQ(task_environment()->GetPendingMainThreadTaskCount(), before + 1u);
  EXPECT_TRUE(api.processing_update_posted());
  EXPECT_EQ(api.pending_events().size(), 0u);
  EXPECT_EQ(api.pending_data_updates().size(), 1u);
}

TEST_F(WidgetAXManagerTest, UpdatesIgnoredWhenDisabled) {
  WidgetAXManagerTestApi api(manager());

  // Manager is disabled by default.
  auto* v = widget()->GetRootView()->AddChildView(std::make_unique<View>());

  auto before = task_environment()->GetPendingMainThreadTaskCount();
  manager()->OnEvent(v->GetViewAccessibility(), ax::mojom::Event::kFocus);
  EXPECT_FALSE(api.processing_update_posted());
  EXPECT_TRUE(api.pending_events().empty());
  EXPECT_TRUE(api.pending_data_updates().empty());
  EXPECT_EQ(task_environment()->GetPendingMainThreadTaskCount(), before);

  manager()->OnDataChanged(v->GetViewAccessibility());
  EXPECT_FALSE(api.processing_update_posted());
  EXPECT_TRUE(api.pending_data_updates().empty());
  EXPECT_EQ(task_environment()->GetPendingMainThreadTaskCount(), before);
}

TEST_F(WidgetAXManagerTest,
       SendPendingUpdate_SerializationOnChildAddedAndRemoved) {
  WidgetAXManagerTestApi api(manager());

  api.Enable();

  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->root()->id(),
            GetUniqueId(widget()->GetRootView()));
  EXPECT_GT(api.ax_tree_manager()->ax_tree()->size(), 1);

  // Adding a child view should automatically call OnDataChanged, which in turn
  // should schedule a pending serialization.
  auto* child = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  ui::AXNodeID child_id = GetUniqueId(child);
  api.WaitForNextSerialization();

  EXPECT_NE(api.ax_tree_manager()->ax_tree()->GetFromId(child_id), nullptr);

  // Removing a child view should also schedule a pending serialization.
  widget()->GetRootView()->RemoveChildViewT(child);
  api.WaitForNextSerialization();

  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->GetFromId(child_id), nullptr);
}

// A view either shows a subtree (through the child tree id attribute) or its
// own children. This test validates that adding a child tree id removes the
// known children from the cache, and removing it adds the view's children back
// into it.
TEST_F(WidgetAXManagerTest, SendPendingUpdate_CacheFollowsChildTreeID) {
  View* host = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  View* child = host->AddChildView(std::make_unique<View>());
  View* grandchild = child->AddChildView(std::make_unique<View>());

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  const ui::AXNodeID child_id =
      static_cast<ui::AXNodeID>(child->GetViewAccessibility().GetUniqueId());
  const ui::AXNodeID grandchild_id = static_cast<ui::AXNodeID>(
      grandchild->GetViewAccessibility().GetUniqueId());
  EXPECT_NE(api.cache()->Get(child_id), nullptr);
  EXPECT_NE(api.cache()->Get(grandchild_id), nullptr);

  host->GetViewAccessibility().SetChildTreeID(
      ui::AXTreeID::CreateNewAXTreeID());
  api.WaitForNextSerialization();

  EXPECT_EQ(api.cache()->Get(child_id), nullptr);
  EXPECT_EQ(api.cache()->Get(grandchild_id), nullptr);
  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->GetFromId(child_id), nullptr);
  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->GetFromId(grandchild_id),
            nullptr);

  host->GetViewAccessibility().RemoveChildTreeID();
  api.WaitForNextSerialization();

  EXPECT_NE(api.cache()->Get(child_id), nullptr);
  EXPECT_NE(api.cache()->Get(grandchild_id), nullptr);
  EXPECT_NE(api.ax_tree_manager()->ax_tree()->GetFromId(child_id), nullptr);
  EXPECT_NE(api.ax_tree_manager()->ax_tree()->GetFromId(grandchild_id),
            nullptr);
}

// A view either shows nothing (when marked as a leaf) or its own children. This
// test validates that marking a view as a leaf removes the known children from
// the cache, and unmarking it adds the view's children back into it.
TEST_F(WidgetAXManagerTest, SendPendingUpdate_CacheFollowsLeafState) {
  View* host = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  View* child = host->AddChildView(std::make_unique<View>());
  View* grandchild = child->AddChildView(std::make_unique<View>());

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  const ui::AXNodeID child_id =
      static_cast<ui::AXNodeID>(child->GetViewAccessibility().GetUniqueId());
  const ui::AXNodeID grandchild_id = static_cast<ui::AXNodeID>(
      grandchild->GetViewAccessibility().GetUniqueId());
  EXPECT_NE(api.cache()->Get(child_id), nullptr);
  EXPECT_NE(api.cache()->Get(grandchild_id), nullptr);

  host->GetViewAccessibility().SetIsLeaf(true);
  api.WaitForNextSerialization();

  EXPECT_EQ(api.cache()->Get(child_id), nullptr);
  EXPECT_EQ(api.cache()->Get(grandchild_id), nullptr);
  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->GetFromId(child_id), nullptr);
  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->GetFromId(grandchild_id),
            nullptr);

  host->GetViewAccessibility().SetIsLeaf(false);
  api.WaitForNextSerialization();

  EXPECT_NE(api.cache()->Get(child_id), nullptr);
  EXPECT_NE(api.cache()->Get(grandchild_id), nullptr);
  EXPECT_NE(api.ax_tree_manager()->ax_tree()->GetFromId(child_id), nullptr);
  EXPECT_NE(api.ax_tree_manager()->ax_tree()->GetFromId(grandchild_id),
            nullptr);
}

// A view either shows its virtual children or its own children. This test
// validates that adding the first virtual child removes the known children from
// the cache, and removing the last one adds the view's children back into it.
TEST_F(WidgetAXManagerTest, SendPendingUpdate_CacheFollowsVirtualChildren) {
  View* host = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  View* child = host->AddChildView(std::make_unique<View>());
  View* grandchild = child->AddChildView(std::make_unique<View>());

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  const ui::AXNodeID child_id =
      static_cast<ui::AXNodeID>(child->GetViewAccessibility().GetUniqueId());
  const ui::AXNodeID grandchild_id = static_cast<ui::AXNodeID>(
      grandchild->GetViewAccessibility().GetUniqueId());
  EXPECT_NE(api.cache()->Get(child_id), nullptr);
  EXPECT_NE(api.cache()->Get(grandchild_id), nullptr);

  auto virtual_child = std::make_unique<AXVirtualView>();
  AXVirtualView* virtual_child_ptr = virtual_child.get();
  host->GetViewAccessibility().AddVirtualChildView(std::move(virtual_child));
  api.WaitForNextSerialization();

  EXPECT_EQ(api.cache()->Get(child_id), nullptr);
  EXPECT_EQ(api.cache()->Get(grandchild_id), nullptr);
  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->GetFromId(child_id), nullptr);
  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->GetFromId(grandchild_id),
            nullptr);

  host->GetViewAccessibility().RemoveVirtualChildView(virtual_child_ptr);
  api.WaitForNextSerialization();

  EXPECT_NE(api.cache()->Get(child_id), nullptr);
  EXPECT_NE(api.cache()->Get(grandchild_id), nullptr);
  EXPECT_NE(api.ax_tree_manager()->ax_tree()->GetFromId(child_id), nullptr);
  EXPECT_NE(api.ax_tree_manager()->ax_tree()->GetFromId(grandchild_id),
            nullptr);
}

TEST_F(WidgetAXManagerTest, SendPendingUpdate_SendsSerializedUpdates) {
  WidgetAXManagerTestApi api(manager());

  api.Enable();

  manager()->OnEvent(widget()->GetRootView()->GetViewAccessibility(),
                     ax::mojom::Event::kControlsChanged);
  api.WaitForNextSerialization();

  EXPECT_EQ(api.last_serialization().events.size(), 1u);
  EXPECT_EQ(api.last_serialization().events[0].event_type,
            ax::mojom::Event::kControlsChanged);

  EXPECT_FALSE(api.last_serialization().updates.empty());

  EXPECT_NE(api.ax_tree_manager()->ax_tree()->GetFromId(
                GetUniqueId(widget()->GetRootView())),
            nullptr);
}

TEST_F(WidgetAXManagerTest, SendPendingUpdate_NoSerializeWhenNodeNotInTree) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  // This view is not part of the widget.
  auto v = ViewAccessibility::Create(nullptr);

  manager()->OnDataChanged(*v.get());
  api.WaitForNextSerialization();

  EXPECT_EQ(api.has_last_serialization(), false);
  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->GetFromId(
                static_cast<ui::AXNodeID>(v->GetUniqueId())),
            nullptr);
}

TEST_F(WidgetAXManagerTest,
       GetNativeViewAccessibleForIdReturnsBrowserAccessible) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* child = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  api.WaitForNextSerialization();

  ui::BrowserAccessibilityManager* browser_manager = api.ax_tree_manager();
  ASSERT_NE(browser_manager, nullptr);

  const ui::AXNodeID child_id = GetUniqueId(child);
  ui::BrowserAccessibility* browser_node = browser_manager->GetFromID(child_id);
  ASSERT_NE(browser_node, nullptr);

  gfx::NativeViewAccessible expected = browser_node->GetNativeViewAccessible();
  EXPECT_NE(expected, gfx::NativeViewAccessible());
  EXPECT_EQ(expected, manager()->GetNativeViewAccessibleForId(child_id));
}

TEST_F(WidgetAXManagerTest, AnnouncementsAreSerialized) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAXManagerTestApi api(manager());
  api.Enable();
  widget()->Show();

  auto* child = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  child->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);
  api.WaitForNextSerialization();

  std::vector<std::pair<ui::AXEventGenerator::Event, ui::AXNodeID>>
      generated_events;
  api.ax_tree_manager()->SetGeneratedEventCallbackForTesting(
      base::BindLambdaForTesting(
          [&generated_events](ui::BrowserAccessibilityManager*,
                              ui::AXEventGenerator::Event event_type,
                              ui::AXNodeID node_id) {
            if (event_type ==
                ui::AXEventGenerator::Event::ARIA_NOTIFICATIONS_POSTED) {
              generated_events.emplace_back(event_type, node_id);
            }
          }));

  ASSERT_TRUE(manager()->CanFireAccessibilityEvents());
  ASSERT_TRUE(api.ax_tree_manager()->CanFireEvents());
  child->GetViewAccessibility().AnnounceAlert(u"Alert announcement");
  child->GetViewAccessibility().AnnouncePolitely(u"Polite announcement");

  ui::AXNodeData pending_data;
  widget()->GetRootView()->GetViewAccessibility().GetAccessibleNodeData(
      &pending_data);
  EXPECT_EQ(
      pending_data.GetStringListAttribute(
          ax::mojom::StringListAttribute::kAriaNotificationAnnouncements),
      (std::vector<std::string>{"Alert announcement", "Polite announcement"}));

  api.WaitForNextSerialization();

  const ui::AXNodeID root_id = GetUniqueId(widget()->GetRootView());
  ui::BrowserAccessibility* browser_node =
      api.ax_tree_manager()->GetFromID(root_id);
  ASSERT_NE(browser_node, nullptr);
  EXPECT_EQ(
      browser_node->GetStringListAttribute(
          ax::mojom::StringListAttribute::kAriaNotificationAnnouncements),
      (std::vector<std::string>{"Alert announcement", "Polite announcement"}));
  EXPECT_EQ(
      browser_node->GetIntListAttribute(
          ax::mojom::IntListAttribute::kAriaNotificationPriorityProperties),
      (std::vector<int32_t>{
          static_cast<int32_t>(ax::mojom::AriaNotificationPriority::kHigh),
          static_cast<int32_t>(ax::mojom::AriaNotificationPriority::kNormal)}));
  EXPECT_EQ(
      browser_node->GetIntListAttribute(
          ax::mojom::IntListAttribute::kAriaNotificationInterruptProperties),
      (std::vector<int32_t>{
          static_cast<int32_t>(ax::mojom::AriaNotificationInterrupt::kNone),
          static_cast<int32_t>(ax::mojom::AriaNotificationInterrupt::kNone)}));
  EXPECT_EQ(browser_node->GetStringListAttribute(
                ax::mojom::StringListAttribute::kAriaNotificationTypes),
            (std::vector<std::string>{"", ""}));
  EXPECT_TRUE(api.last_serialization().events.empty());
  EXPECT_EQ(
      generated_events,
      (std::vector<std::pair<ui::AXEventGenerator::Event, ui::AXNodeID>>{
          {ui::AXEventGenerator::Event::ARIA_NOTIFICATIONS_POSTED, root_id}}));

  ui::AXNodeData cleared_data;
  widget()->GetRootView()->GetViewAccessibility().GetAccessibleNodeData(
      &cleared_data);
  EXPECT_FALSE(cleared_data.HasStringListAttribute(
      ax::mojom::StringListAttribute::kAriaNotificationAnnouncements));

  child->GetViewAccessibility().AnnounceAlert(u"Alert announcement");
  api.WaitForNextSerialization();

  EXPECT_EQ(browser_node->GetStringListAttribute(
                ax::mojom::StringListAttribute::kAriaNotificationAnnouncements),
            (std::vector<std::string>{"Alert announcement"}));
  ASSERT_EQ(generated_events.size(), 2u);
  EXPECT_EQ(
      generated_events.back(),
      std::make_pair(ui::AXEventGenerator::Event::ARIA_NOTIFICATIONS_POSTED,
                     root_id));
}

TEST_F(WidgetAXManagerTest, AnnouncementsAreDroppedWhenDisabled) {
  WidgetAXManagerTestApi api(manager());
  widget()->Show();

  auto* child = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  child->GetViewAccessibility().AnnounceAlert(u"Stale announcement");

  std::vector<ui::AXEventGenerator::Event> generated_events;
  api.ax_tree_manager()->SetGeneratedEventCallbackForTesting(
      base::BindLambdaForTesting(
          [&generated_events](ui::BrowserAccessibilityManager*,
                              ui::AXEventGenerator::Event event_type,
                              ui::AXNodeID) {
            if (event_type ==
                ui::AXEventGenerator::Event::ARIA_NOTIFICATIONS_POSTED) {
              generated_events.push_back(event_type);
            }
          }));

  api.Enable();

  ui::BrowserAccessibility* browser_root =
      api.ax_tree_manager()->GetFromID(GetUniqueId(widget()->GetRootView()));
  ASSERT_NE(browser_root, nullptr);
  EXPECT_FALSE(browser_root->HasStringListAttribute(
      ax::mojom::StringListAttribute::kAriaNotificationAnnouncements));
  EXPECT_TRUE(generated_events.empty());
}

TEST_F(WidgetAXManagerTest, SerializesDefaultActionVerbChanges) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* child = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  api.WaitForNextSerialization();
  ui::BrowserAccessibility* browser_node =
      api.ax_tree_manager()->GetFromID(GetUniqueId(child));
  ASSERT_NE(browser_node, nullptr);
  EXPECT_EQ(browser_node->GetData().GetDefaultActionVerb(),
            ax::mojom::DefaultActionVerb::kNone);

  child->GetViewAccessibility().SetDefaultActionVerb(
      ax::mojom::DefaultActionVerb::kOpen);
  api.WaitForNextSerialization();
  EXPECT_EQ(browser_node->GetData().GetDefaultActionVerb(),
            ax::mojom::DefaultActionVerb::kOpen);

  child->GetViewAccessibility().SetDefaultActionVerb(
      ax::mojom::DefaultActionVerb::kPress);
  api.WaitForNextSerialization();
  EXPECT_EQ(browser_node->GetData().GetDefaultActionVerb(),
            ax::mojom::DefaultActionVerb::kPress);

  child->GetViewAccessibility().SetDefaultActionVerb(
      ax::mojom::DefaultActionVerb::kPress);
  EXPECT_TRUE(api.pending_data_updates().empty());
  EXPECT_FALSE(api.processing_update_posted());

  child->GetViewAccessibility().SetDefaultActionVerb(
      ax::mojom::DefaultActionVerb::kNone);
  api.WaitForNextSerialization();
  EXPECT_EQ(browser_node->GetData().GetDefaultActionVerb(),
            ax::mojom::DefaultActionVerb::kNone);
}

TEST_F(WidgetAXManagerTest,
       GetNativeViewAccessibleForIdWithoutAXTreeManagerReturnsNull) {
  std::unique_ptr<Widget> child_widget =
      base::WrapUnique(CreateChildNativeWidgetWithParent(
          widget(), Widget::InitParams::CLIENT_OWNS_WIDGET));
  auto* child_manager = child_widget->ax_manager();
  ASSERT_NE(child_manager, nullptr);

  WidgetAXManagerTestApi child_api(child_manager);
  EXPECT_EQ(child_api.ax_tree_manager(), nullptr);

  ui::AXNodeID child_root_id = GetUniqueId(child_widget->GetRootView());
  EXPECT_EQ(child_manager->GetNativeViewAccessibleForId(child_root_id),
            gfx::NativeViewAccessible());

  child_api.TearDown();
  child_widget->CloseNow();
  child_widget.reset();
}

TEST_F(WidgetAXManagerTest,
       ViewAccessibilityGetNativeObjectMatchesBrowserAccessible) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* child = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  api.WaitForNextSerialization();

  ui::BrowserAccessibilityManager* browser_manager = api.ax_tree_manager();
  ASSERT_NE(browser_manager, nullptr);

  const ui::AXNodeID child_id = GetUniqueId(child);
  ui::BrowserAccessibility* browser_node = browser_manager->GetFromID(child_id);
  ASSERT_NE(browser_node, nullptr);

  gfx::NativeViewAccessible expected = browser_node->GetNativeViewAccessible();
  EXPECT_NE(expected, gfx::NativeViewAccessible());
  EXPECT_EQ(expected, child->GetViewAccessibility().GetNativeObject());
}

TEST_F(WidgetAXManagerTest, SerializesOffsetContainerIdToBrowserAccessible) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  View* root = widget()->GetRootView();
  auto* child = root->AddChildView(std::make_unique<View>());
  auto* grandchild = child->AddChildView(std::make_unique<View>());
  api.WaitForNextSerialization();

  ui::BrowserAccessibilityManager* browser_manager = api.ax_tree_manager();
  ASSERT_NE(browser_manager, nullptr);

  ui::BrowserAccessibility* root_node =
      browser_manager->GetFromID(GetUniqueId(root));
  ui::BrowserAccessibility* child_node =
      browser_manager->GetFromID(GetUniqueId(child));
  ui::BrowserAccessibility* grandchild_node =
      browser_manager->GetFromID(GetUniqueId(grandchild));
  ASSERT_NE(root_node, nullptr);
  ASSERT_NE(child_node, nullptr);
  ASSERT_NE(grandchild_node, nullptr);

  EXPECT_EQ(root_node->GetData().relative_bounds.offset_container_id,
            ui::kInvalidAXNodeID);
  EXPECT_EQ(child_node->GetData().relative_bounds.offset_container_id,
            GetUniqueId(root));
  EXPECT_EQ(grandchild_node->GetData().relative_bounds.offset_container_id,
            GetUniqueId(child));
}

TEST_F(WidgetAXManagerTest, SerializesOffsetContainerIdAfterReparenting) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  View* root = widget()->GetRootView();
  auto* child = root->AddChildView(std::make_unique<View>());
  auto* grandchild = child->AddChildView(std::make_unique<View>());
  api.WaitForNextSerialization();

  auto offset_container_id = [&](View* v) {
    ui::BrowserAccessibility* node =
        api.ax_tree_manager()->GetFromID(GetUniqueId(v));
    return node ? node->GetData().relative_bounds.offset_container_id
                : ui::kInvalidAXNodeID;
  };

  ASSERT_EQ(offset_container_id(grandchild), GetUniqueId(child));

  root->AddChildView(child->RemoveChildViewT(grandchild));
  api.WaitForNextSerialization();

  EXPECT_EQ(offset_container_id(grandchild), GetUniqueId(root));
  EXPECT_EQ(offset_container_id(child), GetUniqueId(root));
}

TEST_F(WidgetAXManagerTest, SerializesVirtualViewOffsetContainerId) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto container = std::make_unique<View>();
  auto virtual_child = std::make_unique<AXVirtualView>();
  auto nested_virtual = std::make_unique<AXVirtualView>();
  virtual_child->SetRole(ax::mojom::Role::kGroup);
  nested_virtual->SetRole(ax::mojom::Role::kGroup);
  const ui::AXNodeID virtual_child_id = static_cast<ui::AXNodeID>(
      virtual_child->ViewAccessibility::GetUniqueId());
  const ui::AXNodeID nested_virtual_id = static_cast<ui::AXNodeID>(
      nested_virtual->ViewAccessibility::GetUniqueId());

  virtual_child->AddChildView(std::move(nested_virtual));
  container->GetViewAccessibility().AddVirtualChildView(
      std::move(virtual_child));

  View* root = widget()->GetRootView();
  auto* container_ptr = root->AddChildView(std::move(container));
  api.WaitForNextSerialization();

  const ui::AXNodeID container_id = GetUniqueId(container_ptr);
  ui::BrowserAccessibilityManager* browser_manager = api.ax_tree_manager();
  ASSERT_NE(browser_manager, nullptr);

  ui::BrowserAccessibility* virtual_child_node =
      browser_manager->GetFromID(virtual_child_id);
  ui::BrowserAccessibility* nested_virtual_node =
      browser_manager->GetFromID(nested_virtual_id);
  ASSERT_NE(virtual_child_node, nullptr);
  ASSERT_NE(nested_virtual_node, nullptr);

  EXPECT_EQ(virtual_child_node->GetData().relative_bounds.offset_container_id,
            container_id);
  EXPECT_EQ(nested_virtual_node->GetData().relative_bounds.offset_container_id,
            container_id);
}

TEST_F(WidgetAXManagerTest,
       SerializesVirtualViewOffsetContainerIdAfterReparenting) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto container = std::make_unique<View>();
  auto virtual_child = std::make_unique<AXVirtualView>();
  auto nested_virtual = std::make_unique<AXVirtualView>();
  virtual_child->SetRole(ax::mojom::Role::kGroup);
  nested_virtual->SetRole(ax::mojom::Role::kGroup);
  auto* virtual_child_ptr = virtual_child.get();
  const ui::AXNodeID virtual_child_id = static_cast<ui::AXNodeID>(
      virtual_child->ViewAccessibility::GetUniqueId());
  const ui::AXNodeID nested_virtual_id = static_cast<ui::AXNodeID>(
      nested_virtual->ViewAccessibility::GetUniqueId());

  virtual_child->AddChildView(std::move(nested_virtual));
  container->GetViewAccessibility().AddVirtualChildView(
      std::move(virtual_child));

  View* root = widget()->GetRootView();
  auto* container_ptr = root->AddChildView(std::move(container));
  auto* other_container_ptr = root->AddChildView(std::make_unique<View>());
  api.WaitForNextSerialization();

  auto offset_container_id = [&](ui::AXNodeID id) {
    ui::BrowserAccessibility* node = api.ax_tree_manager()->GetFromID(id);
    return node ? node->GetData().relative_bounds.offset_container_id
                : ui::kInvalidAXNodeID;
  };

  ASSERT_EQ(offset_container_id(virtual_child_id), GetUniqueId(container_ptr));

  other_container_ptr->GetViewAccessibility().AddVirtualChildView(
      container_ptr->GetViewAccessibility().RemoveVirtualChildView(
          virtual_child_ptr));
  api.WaitForNextSerialization();

  const ui::AXNodeID other_container_id = GetUniqueId(other_container_ptr);
  EXPECT_EQ(offset_container_id(virtual_child_id), other_container_id);
  EXPECT_EQ(offset_container_id(nested_virtual_id), other_container_id);
}

TEST_F(WidgetAXManagerTest, AccessibilityViewHasFocusAndSetFocus) {
  EXPECT_FALSE(widget()->IsActive());
  EXPECT_FALSE(manager()->AccessibilityViewHasFocus());

  manager()->AccessibilityViewSetFocus();
  EXPECT_TRUE(widget()->IsActive());
  EXPECT_TRUE(manager()->AccessibilityViewHasFocus());

  // Calling SetFocus again doesn't change the active state.
  manager()->AccessibilityViewSetFocus();
  EXPECT_TRUE(widget()->IsActive());
  EXPECT_TRUE(manager()->AccessibilityViewHasFocus());
}

TEST_F(WidgetAXManagerTest,
       AccessibilityGetViewBounds_ReturnsClientAreaBounds) {
  widget()->SetBounds(gfx::Rect(10, 20, 300, 400));

  EXPECT_EQ(manager()->AccessibilityGetViewBounds(),
            widget()->GetClientAreaBoundsInScreen());
  EXPECT_EQ(manager()->AccessibilityGetViewBounds().origin(),
            widget()->GetRootView()->GetBoundsInScreen().origin());
}

TEST_F(WidgetAXManagerTest, ScreenBoundsMatchViewBoundsInScreen) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  widget()->SetBounds(gfx::Rect(120, 240, 500, 400));

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  View* root = widget()->GetRootView();
  auto* container = root->AddChildView(std::make_unique<View>());
  auto* child = container->AddChildView(std::make_unique<View>());
  child->SetBounds(10, 20, 300, 200);
  auto* grandchild = child->AddChildView(std::make_unique<View>());
  grandchild->SetBounds(5, 7, 100, 50);
  auto* great_grandchild = grandchild->AddChildView(std::make_unique<View>());
  great_grandchild->SetBounds(3, 4, 40, 20);
  RunScheduledLayout(widget());
  api.WaitForNextSerialization();

  for (View* view : {root, container, child, grandchild, great_grandchild}) {
    ui::BrowserAccessibility* node =
        api.ax_tree_manager()->GetFromID(GetUniqueId(view));
    ASSERT_NE(node, nullptr);
    EXPECT_EQ(node->GetBoundsRect(ui::AXCoordinateSystem::kScreenDIPs,
                                  ui::AXClippingBehavior::kUnclipped),
              view->GetBoundsInScreen());
  }
}

TEST_F(WidgetAXManagerTest, ScreenBoundsFollowWidgetMove) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  widget()->SetBounds(gfx::Rect(20, 30, 500, 400));

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* container =
      widget()->GetRootView()->AddChildView(std::make_unique<View>());
  auto* child = container->AddChildView(std::make_unique<View>());
  child->SetBounds(10, 20, 300, 200);
  RunScheduledLayout(widget());
  api.WaitForNextSerialization();

  ui::BrowserAccessibility* node =
      api.ax_tree_manager()->GetFromID(GetUniqueId(child));
  ASSERT_NE(node, nullptr);
  ASSERT_EQ(node->GetBoundsRect(ui::AXCoordinateSystem::kScreenDIPs,
                                ui::AXClippingBehavior::kUnclipped),
            child->GetBoundsInScreen());

  widget()->SetBounds(gfx::Rect(300, 450, 500, 400));

  EXPECT_EQ(node->GetBoundsRect(ui::AXCoordinateSystem::kScreenDIPs,
                                ui::AXClippingBehavior::kUnclipped),
            child->GetBoundsInScreen());
}

TEST_F(WidgetAXManagerTest, VirtualViewScreenBoundsMatchLegacyPath) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  widget()->SetBounds(gfx::Rect(120, 240, 500, 400));

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto virtual_child = std::make_unique<AXVirtualView>();
  auto nested_virtual = std::make_unique<AXVirtualView>();
  virtual_child->SetRole(ax::mojom::Role::kGroup);
  nested_virtual->SetRole(ax::mojom::Role::kGroup);
  virtual_child->SetBounds(gfx::RectF(10, 15, 60, 20));
  nested_virtual->SetBounds(gfx::RectF(25, 30, 10, 10));
  AXVirtualView* virtual_child_ptr = virtual_child.get();
  AXVirtualView* nested_virtual_ptr = nested_virtual.get();
  const ui::AXNodeID virtual_child_id = static_cast<ui::AXNodeID>(
      virtual_child->ViewAccessibility::GetUniqueId());
  const ui::AXNodeID nested_virtual_id = static_cast<ui::AXNodeID>(
      nested_virtual->ViewAccessibility::GetUniqueId());

  virtual_child->AddChildView(std::move(nested_virtual));

  auto container = std::make_unique<View>();
  auto owner = std::make_unique<View>();
  owner->SetBounds(30, 40, 200, 100);
  owner->GetViewAccessibility().AddVirtualChildView(std::move(virtual_child));
  auto* owner_ptr = container->AddChildView(std::move(owner));
  widget()->GetRootView()->AddChildView(std::move(container));
  RunScheduledLayout(widget());
  api.WaitForNextSerialization();

  ui::BrowserAccessibility* virtual_child_node =
      api.ax_tree_manager()->GetFromID(virtual_child_id);
  ui::BrowserAccessibility* nested_virtual_node =
      api.ax_tree_manager()->GetFromID(nested_virtual_id);
  ASSERT_NE(virtual_child_node, nullptr);
  ASSERT_NE(nested_virtual_node, nullptr);

  EXPECT_EQ(
      virtual_child_node->GetBoundsRect(ui::AXCoordinateSystem::kScreenDIPs,
                                        ui::AXClippingBehavior::kUnclipped),
      virtual_child_ptr->GetBoundsRect(ui::AXCoordinateSystem::kScreenDIPs,
                                       ui::AXClippingBehavior::kUnclipped));
  EXPECT_EQ(
      nested_virtual_node->GetBoundsRect(ui::AXCoordinateSystem::kScreenDIPs,
                                         ui::AXClippingBehavior::kUnclipped),
      nested_virtual_ptr->GetBoundsRect(ui::AXCoordinateSystem::kScreenDIPs,
                                        ui::AXClippingBehavior::kUnclipped));

  gfx::Rect expected_nested(25, 30, 10, 10);
  View::ConvertRectToScreen(owner_ptr, &expected_nested);
  EXPECT_EQ(
      nested_virtual_node->GetBoundsRect(ui::AXCoordinateSystem::kScreenDIPs,
                                         ui::AXClippingBehavior::kUnclipped),
      expected_nested);
}

TEST_F(WidgetAXManagerTest, BoundsForEachCoordinateSystem) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  widget()->SetBounds(gfx::Rect(120, 240, 500, 400));

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* container =
      widget()->GetRootView()->AddChildView(std::make_unique<View>());
  auto* child = container->AddChildView(std::make_unique<View>());
  child->SetBounds(10, 20, 300, 200);
  auto* grandchild = child->AddChildView(std::make_unique<View>());
  grandchild->SetBounds(5, 7, 100, 50);
  RunScheduledLayout(widget());
  api.WaitForNextSerialization();

  ui::BrowserAccessibility* node =
      api.ax_tree_manager()->GetFromID(GetUniqueId(grandchild));
  ASSERT_NE(node, nullptr);

  const gfx::Rect screen_bounds = node->GetBoundsRect(
      ui::AXCoordinateSystem::kScreenDIPs, ui::AXClippingBehavior::kUnclipped);
  EXPECT_EQ(screen_bounds, grandchild->GetBoundsInScreen());
  EXPECT_EQ(node->GetBoundsRect(ui::AXCoordinateSystem::kScreenPhysicalPixels,
                                ui::AXClippingBehavior::kUnclipped),
            screen_bounds);

  gfx::Point widget_origin;
  View::ConvertPointToWidget(grandchild, &widget_origin);
  const gfx::Rect widget_bounds(widget_origin, grandchild->size());
  EXPECT_EQ(node->GetBoundsRect(ui::AXCoordinateSystem::kRootFrame,
                                ui::AXClippingBehavior::kUnclipped),
            widget_bounds);
  EXPECT_EQ(node->GetBoundsRect(ui::AXCoordinateSystem::kFrame,
                                ui::AXClippingBehavior::kUnclipped),
            widget_bounds);
}

TEST_F(WidgetAXManagerTest, OverflowingChildIsNotClippedOrOffscreen) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  widget()->SetBounds(gfx::Rect(120, 240, 500, 400));

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* container =
      widget()->GetRootView()->AddChildView(std::make_unique<View>());
  auto* child = container->AddChildView(std::make_unique<View>());
  child->SetBounds(10, 20, 100, 50);
  auto* grandchild = child->AddChildView(std::make_unique<View>());
  grandchild->SetBounds(80, 40, 200, 100);
  RunScheduledLayout(widget());
  api.WaitForNextSerialization();

  ui::BrowserAccessibility* node =
      api.ax_tree_manager()->GetFromID(GetUniqueId(grandchild));
  ASSERT_NE(node, nullptr);

  EXPECT_EQ(node->GetClippedScreenBoundsRect(),
            node->GetUnclippedScreenBoundsRect());
  EXPECT_EQ(node->GetUnclippedScreenBoundsRect(),
            grandchild->GetBoundsInScreen());
  EXPECT_FALSE(node->IsOffscreen());
}

TEST_F(WidgetAXManagerTest, HostedWidgetBoundsUseItsOwnClientArea) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  widget()->SetBounds(gfx::Rect(100, 100, 400, 300));

  WidgetAXManagerTestApi host_api(manager());
  host_api.Enable();

  auto* host_container =
      widget()->GetRootView()->AddChildView(std::make_unique<View>());
  auto* host_view = host_container->AddChildView(std::make_unique<View>());
  host_view->SetBounds(50, 60, 100, 100);
  RunScheduledLayout(widget());

  WidgetAutoclosePtr hosted_widget(CreateTopLevelPlatformWidget());
  hosted_widget->SetBounds(gfx::Rect(700, 800, 200, 150));
  {
    WidgetAXManagerTestApi hosted_api(hosted_widget->ax_manager());
    hosted_api.Enable();
    hosted_widget->ax_manager()->HostAXTreeInView(
        host_view->GetViewAccessibility());

    auto* hosted_container =
        hosted_widget->GetRootView()->AddChildView(std::make_unique<View>());
    auto* hosted_child =
        hosted_container->AddChildView(std::make_unique<View>());
    hosted_child->SetBounds(5, 7, 40, 30);
    RunScheduledLayout(hosted_widget.get());
    WaitForPreviouslyPostedTasks();

    ui::BrowserAccessibility* node =
        hosted_api.ax_tree_manager()->GetFromID(GetUniqueId(hosted_child));
    ASSERT_NE(node, nullptr);

    EXPECT_EQ(node->GetBoundsRect(ui::AXCoordinateSystem::kScreenDIPs,
                                  ui::AXClippingBehavior::kUnclipped),
              hosted_child->GetBoundsInScreen());
  }
}

TEST_F(WidgetAXManagerTest, DestroyingHostedWidgetClearsItsHost) {
  ui::ScopedAXModeSetter enable_accessibility(ui::AXMode::kNativeAPIs);
  WidgetAXManagerTestApi host_api(manager());
  host_api.Enable();

  auto* host_view =
      widget()->GetRootView()->AddChildView(std::make_unique<View>());

  {
    WidgetAutoclosePtr hosted_widget(CreateTopLevelPlatformWidget());
    WidgetAXManagerTestApi hosted_api(hosted_widget->ax_manager());
    hosted_api.Enable();
    hosted_widget->ax_manager()->HostAXTreeInView(
        host_view->GetViewAccessibility());
    ASSERT_NE(host_view->GetViewAccessibility().GetChildTreeID(),
              ui::AXTreeIDUnknown());
  }

  EXPECT_EQ(host_view->GetViewAccessibility().GetChildTreeID(),
            ui::AXTreeIDUnknown());
}

TEST_F(WidgetAXManagerTest, AccessibilityGetAcceleratedWidget) {
  gfx::AcceleratedWidget aw = manager()->AccessibilityGetAcceleratedWidget();
#if BUILDFLAG(IS_WIN)
  // On Windows we should get a real HWND.
  EXPECT_NE(aw, gfx::kNullAcceleratedWidget);
#else
  // Everywhere else it always returns the null widget.
  EXPECT_EQ(aw, gfx::kNullAcceleratedWidget);
#endif
}

TEST_F(WidgetAXManagerTest, AccessibilityGetNativeViewAccessible) {
#if BUILDFLAG(IS_MAC)
  // On macOS we get the NSView’s accessibility object.
  auto view_acc = manager()->AccessibilityGetNativeViewAccessible();
  EXPECT_NE(view_acc, gfx::NativeViewAccessible());
#elif BUILDFLAG(IS_WIN)
  // On Windows we should get a real IAccessible*.
  auto win_acc = manager()->AccessibilityGetNativeViewAccessible();
  EXPECT_NE(win_acc, nullptr);
#else
  // On other platforms it always falls back to empty.
  EXPECT_EQ(manager()->AccessibilityGetNativeViewAccessible(),
            gfx::NativeViewAccessible());
#endif
}

// AccessibilityGetNativeViewAccessibleForWindow

TEST_F(WidgetAXManagerTest, AccessibilityGetNativeViewAccessibleForWindow) {
#if BUILDFLAG(IS_MAC)
  // On macOS we get the NSWindow’s accessibility object.
  auto win_acc = manager()->AccessibilityGetNativeViewAccessibleForWindow();
  EXPECT_NE(win_acc, gfx::NativeViewAccessible());
#else
  // On other platforms it always returns empty.
  EXPECT_EQ(manager()->AccessibilityGetNativeViewAccessibleForWindow(),
            gfx::NativeViewAccessible());
#endif
}

TEST_F(WidgetAXManagerTest, GetTopLevelNativeWindow) {
  // Null widget should return nullptr.
  WidgetAXManager null_manager(nullptr);
  EXPECT_EQ(null_manager.GetTopLevelNativeWindow(), gfx::NativeWindow());

  // Top-level widget should return its native window.
  gfx::NativeWindow top_native = widget()->GetNativeWindow();
  EXPECT_EQ(manager()->GetTopLevelNativeWindow(), top_native);

  // Child widget should still return the top-level native window.
  std::unique_ptr<Widget> child_widget =
      base::WrapUnique(CreateChildNativeWidgetWithParent(
          widget(), Widget::InitParams::CLIENT_OWNS_WIDGET));
  auto* child_mgr = child_widget->ax_manager();
  EXPECT_EQ(child_mgr->GetTopLevelNativeWindow(), top_native);

  child_widget->CloseNow();
}

TEST_F(WidgetAXManagerTest, CanFireAccessibilityEvents) {
  // Null widget should always return false.
  WidgetAXManager null_mgr(nullptr);
  EXPECT_FALSE(null_mgr.CanFireAccessibilityEvents());

  // Newly created widget is not visible by default.
  EXPECT_TRUE(widget()->IsNativeWidgetInitialized());
  EXPECT_FALSE(widget()->IsVisible());
  EXPECT_FALSE(manager()->CanFireAccessibilityEvents());

  // Once shown (visible), it should return true.
  widget()->Show();
  EXPECT_TRUE(widget()->IsVisible());
  EXPECT_TRUE(manager()->CanFireAccessibilityEvents());
}

TEST_F(WidgetAXManagerTest, GetOrCreateAXNodeUniqueId) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto v = std::make_unique<View>();
  EXPECT_EQ(manager()->GetOrCreateAXNodeUniqueId(
                v->GetViewAccessibility().GetUniqueId()),
            ui::AXUniqueId::CreateInvalid());

  View* v_raw = widget()->GetRootView()->AddChildView(std::move(v));

  WidgetAXManagerTestApi test_api(manager());
  test_api.WaitForNextSerialization();

  EXPECT_EQ(manager()->GetOrCreateAXNodeUniqueId(
                v_raw->GetViewAccessibility().GetUniqueId()),
            v_raw->GetViewAccessibility().GetUniqueId());
}

TEST_F(WidgetAXManagerTest, OnChildAddedAndRemoved_ReserializeOnParent) {
  WidgetAXManagerTestApi api(manager());

  api.Enable();

  auto child = ViewAccessibility::Create(nullptr);
  auto parent = ViewAccessibility::Create(nullptr);

  // Adding a child should schedule a pending serialization on the parent.
  manager()->OnChildAdded(*child, *parent);
  EXPECT_EQ(api.pending_data_updates().size(), 1u);
  EXPECT_TRUE(api.pending_data_updates().contains(parent->GetUniqueId()));

  // Process the pending update to clear it.
  api.WaitForNextSerialization();

  // Removing a child should also schedule a pending serialization on the
  // parent.
  EXPECT_TRUE(api.pending_data_updates().empty());
  manager()->OnChildRemoved(*child, *parent);
  EXPECT_EQ(api.pending_data_updates().size(), 1u);
  EXPECT_TRUE(api.pending_data_updates().contains(parent->GetUniqueId()));
}

TEST_F(WidgetAXManagerTest, CacheTracksChildAddRemoveAfterEnable) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  View* root = widget()->GetRootView();

  auto* child = root->AddChildView(std::make_unique<View>());
  const auto child_id = child->GetViewAccessibility().GetUniqueId();
  EXPECT_EQ(api.cache()->Get(child_id), &child->GetViewAccessibility());

  root->RemoveChildViewT(child);
  EXPECT_EQ(api.cache()->Get(child_id), nullptr);
}

TEST_F(WidgetAXManagerTest, ChildUpdatesUseImmediateIgnoredParent) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  View* root = widget()->GetRootView();
  auto* parent = root->AddChildView(std::make_unique<View>());
  parent->GetViewAccessibility().SetIsIgnored(true);
  api.WaitForNextSerialization();

  auto* child = parent->AddChildView(std::make_unique<View>());
  const auto child_id = child->GetViewAccessibility().GetUniqueId();
  EXPECT_EQ(api.cache()->Get(child_id), &child->GetViewAccessibility());
  EXPECT_TRUE(api.pending_data_updates().contains(
      parent->GetViewAccessibility().GetUniqueId()));

  api.WaitForNextSerialization();
  parent->RemoveChildViewT(child);
  EXPECT_EQ(api.cache()->Get(child_id), nullptr);
  EXPECT_TRUE(api.pending_data_updates().contains(
      parent->GetViewAccessibility().GetUniqueId()));
}

TEST_F(WidgetAXManagerTest, ObserverReceivesNotificationWhenEnabled) {
  WidgetAXManagerObserver observer;
  manager()->AddObserver(&observer);

  WidgetAXManagerTestApi api(manager());
  EXPECT_EQ(observer.enabled_count(), 0);

  api.Enable();
  EXPECT_EQ(observer.enabled_count(), 1);

  manager()->RemoveObserver(&observer);
}

TEST_F(WidgetAXManagerTest, ObserverNotifiedOnlyOnceForRepeatedEnable) {
  WidgetAXManagerObserver observer;
  manager()->AddObserver(&observer);

  WidgetAXManagerTestApi api(manager());
  api.Enable();
  EXPECT_EQ(observer.enabled_count(), 1);

  manager()->OnAXModeAdded(ui::AXMode::kNativeAPIs);
  EXPECT_EQ(observer.enabled_count(), 1);

  manager()->RemoveObserver(&observer);
}

TEST_F(WidgetAXManagerTest, RemovedObserverDoesNotReceiveNotifications) {
  WidgetAXManagerObserver observer;
  manager()->AddObserver(&observer);
  manager()->RemoveObserver(&observer);

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  EXPECT_EQ(observer.enabled_count(), 0);
}

TEST_F(WidgetAXManagerTest,
       VirtualChildrenAddedBeforeWidgetAreRegisteredInCache) {
  // Create a view with nested virtual children *before* attaching to widget.
  auto container = std::make_unique<View>();
  auto virtual_child = std::make_unique<AXVirtualView>();
  auto nested_virtual = std::make_unique<AXVirtualView>();

  auto virtual_child_id = virtual_child->ViewAccessibility::GetUniqueId();
  auto nested_virtual_id = nested_virtual->ViewAccessibility::GetUniqueId();

  virtual_child->AddChildView(std::move(nested_virtual));
  container->GetViewAccessibility().AddVirtualChildView(
      std::move(virtual_child));

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  // Now attach the view to the widget's tree. OnViewAddedToWidget should
  // recursively register the pre-existing virtual children.
  View* root = widget()->GetRootView();
  auto* container_ptr = root->AddChildView(std::move(container));

  EXPECT_EQ(
      api.cache()->Get(container_ptr->GetViewAccessibility().GetUniqueId()),
      &container_ptr->GetViewAccessibility());
  EXPECT_NE(api.cache()->Get(virtual_child_id), nullptr);
  EXPECT_NE(api.cache()->Get(nested_virtual_id), nullptr);
}

TEST_F(WidgetAXManagerTest, VirtualChildrenRemovedFromCacheWhenViewDetached) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  View* root = widget()->GetRootView();
  auto container = std::make_unique<View>();
  auto virtual_child = std::make_unique<AXVirtualView>();
  auto nested_virtual = std::make_unique<AXVirtualView>();

  auto virtual_child_id = virtual_child->ViewAccessibility::GetUniqueId();
  auto nested_virtual_id = nested_virtual->ViewAccessibility::GetUniqueId();

  virtual_child->AddChildView(std::move(nested_virtual));
  container->GetViewAccessibility().AddVirtualChildView(
      std::move(virtual_child));

  auto* container_ptr = root->AddChildView(std::move(container));
  auto container_id = container_ptr->GetViewAccessibility().GetUniqueId();

  // Verify they are all cached.
  ASSERT_NE(api.cache()->Get(container_id), nullptr);
  ASSERT_NE(api.cache()->Get(virtual_child_id), nullptr);
  ASSERT_NE(api.cache()->Get(nested_virtual_id), nullptr);

  // Detach the view from the widget.
  root->RemoveChildViewT(container_ptr);

  // All should be removed from the cache.
  EXPECT_EQ(api.cache()->Get(container_id), nullptr);
  EXPECT_EQ(api.cache()->Get(virtual_child_id), nullptr);
  EXPECT_EQ(api.cache()->Get(nested_virtual_id), nullptr);
}

TEST_F(WidgetAXManagerTest, VirtualSubtreeAddedToAttachedViewIsCached) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  View* container =
      widget()->GetRootView()->AddChildView(std::make_unique<View>());
  api.WaitForNextSerialization();

  auto virtual_child = std::make_unique<AXVirtualView>();
  auto nested_virtual = std::make_unique<AXVirtualView>();
  const ui::AXNodeID virtual_child_id = static_cast<ui::AXNodeID>(
      virtual_child->ViewAccessibility::GetUniqueId());
  const ui::AXNodeID nested_virtual_id = static_cast<ui::AXNodeID>(
      nested_virtual->ViewAccessibility::GetUniqueId());

  virtual_child->AddChildView(std::move(nested_virtual));
  container->GetViewAccessibility().AddVirtualChildView(
      std::move(virtual_child));

  ASSERT_NE(api.cache()->Get(virtual_child_id), nullptr);
  ASSERT_NE(api.cache()->Get(nested_virtual_id), nullptr);

  api.WaitForNextSerialization();

  EXPECT_NE(api.ax_tree_manager()->ax_tree()->GetFromId(nested_virtual_id),
            nullptr);
}

TEST_F(WidgetAXManagerTest, NestedVirtualSubtreeAddedToVirtualViewIsCached) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  View* container =
      widget()->GetRootView()->AddChildView(std::make_unique<View>());
  auto host = std::make_unique<AXVirtualView>();
  AXVirtualView* host_ptr = host.get();
  container->GetViewAccessibility().AddVirtualChildView(std::move(host));
  api.WaitForNextSerialization();

  auto virtual_child = std::make_unique<AXVirtualView>();
  auto nested_virtual = std::make_unique<AXVirtualView>();
  const ui::AXNodeID virtual_child_id = static_cast<ui::AXNodeID>(
      virtual_child->ViewAccessibility::GetUniqueId());
  const ui::AXNodeID nested_virtual_id = static_cast<ui::AXNodeID>(
      nested_virtual->ViewAccessibility::GetUniqueId());

  virtual_child->AddChildView(std::move(nested_virtual));
  host_ptr->AddChildView(std::move(virtual_child));

  ASSERT_NE(api.cache()->Get(virtual_child_id), nullptr);
  ASSERT_NE(api.cache()->Get(nested_virtual_id), nullptr);

  api.WaitForNextSerialization();

  EXPECT_NE(api.ax_tree_manager()->ax_tree()->GetFromId(nested_virtual_id),
            nullptr);
}

TEST_F(WidgetAXManagerTest, VirtualSubtreeRemovedFromAttachedViewIsUncached) {
  auto container = std::make_unique<View>();
  auto virtual_child = std::make_unique<AXVirtualView>();
  auto nested_virtual = std::make_unique<AXVirtualView>();
  AXVirtualView* virtual_child_ptr = virtual_child.get();
  const ui::AXNodeID virtual_child_id = static_cast<ui::AXNodeID>(
      virtual_child->ViewAccessibility::GetUniqueId());
  const ui::AXNodeID nested_virtual_id = static_cast<ui::AXNodeID>(
      nested_virtual->ViewAccessibility::GetUniqueId());

  virtual_child->AddChildView(std::move(nested_virtual));
  container->GetViewAccessibility().AddVirtualChildView(
      std::move(virtual_child));
  View* container_ptr =
      widget()->GetRootView()->AddChildView(std::move(container));

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  ASSERT_NE(api.cache()->Get(nested_virtual_id), nullptr);

  container_ptr->GetViewAccessibility().RemoveVirtualChildView(
      virtual_child_ptr);

  EXPECT_EQ(api.cache()->Get(virtual_child_id), nullptr);
  EXPECT_EQ(api.cache()->Get(nested_virtual_id), nullptr);

  api.WaitForNextSerialization();

  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->GetFromId(virtual_child_id),
            nullptr);
  EXPECT_EQ(api.ax_tree_manager()->ax_tree()->GetFromId(nested_virtual_id),
            nullptr);
}

TEST_F(WidgetAXManagerTest, FocusTracking_InitiallyNoFocus) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  EXPECT_EQ(manager()->GetFocusedNodeId(), ui::kInvalidAXNodeID);
}

TEST_F(WidgetAXManagerTest, FocusTracking_TracksFocusedView) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v1 = AddFocusableView();
  auto* v2 = AddFocusableView();

  api.WaitForNextSerialization();

  widget()->Show();
  v1->RequestFocus();

  EXPECT_EQ(manager()->GetFocusedNodeId(), GetUniqueId(v1));

  v2->RequestFocus();
  EXPECT_EQ(manager()->GetFocusedNodeId(), GetUniqueId(v2));
}

TEST_F(WidgetAXManagerTest, FocusTracking_ClearsFocusOnBlur) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v = AddFocusableView();

  api.WaitForNextSerialization();

  widget()->Show();
  v->RequestFocus();
  ASSERT_NE(manager()->GetFocusedNodeId(), ui::kInvalidAXNodeID);

  widget()->GetFocusManager()->ClearFocus();
  EXPECT_EQ(manager()->GetFocusedNodeId(), ui::kInvalidAXNodeID);
}

TEST_F(WidgetAXManagerTest, FocusTracking_SchedulesPendingUpdate) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v = AddFocusableView();

  api.WaitForNextSerialization();
  ASSERT_FALSE(api.processing_update_posted());

  widget()->Show();
  v->RequestFocus();
  EXPECT_TRUE(api.processing_update_posted());
}

TEST_F(WidgetAXManagerTest, FocusTracking_DoesNotResolveActiveDescendant) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* parent = AddFocusableView();
  auto* child = parent->AddChildView(std::make_unique<View>());

  api.WaitForNextSerialization();

  parent->GetViewAccessibility().SetActiveDescendant(*child);

  widget()->Show();
  parent->RequestFocus();

  // focus_id should point to the focused VIEW, not its active descendant.
  // The BAM resolves active descendants itself via GetActiveDescendant()
  // in GetFocusFromThisOrDescendantFrame().
  EXPECT_EQ(manager()->GetFocusedNodeId(), GetUniqueId(parent));
}

TEST_F(WidgetAXManagerTest, FocusTracking_HandlesManagerDestruction) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v = AddFocusableView();

  api.WaitForNextSerialization();

  widget()->Show();
  v->RequestFocus();
  ASSERT_NE(manager()->GetFocusedNodeId(), ui::kInvalidAXNodeID);

  // Simulate FocusManager destruction by calling the listener callback
  // directly, then verify focused_node_id_ is cleared.
  manager()->OnFocusManagerDestroying(widget()->GetFocusManager());
  EXPECT_EQ(manager()->GetFocusedNodeId(), ui::kInvalidAXNodeID);
}

TEST_F(WidgetAXManagerTest, FocusTracking_FocusIdInTreeData) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v = AddFocusableView();
  api.WaitForNextSerialization();

  widget()->Show();
  v->RequestFocus();
  api.WaitForNextSerialization();

  // Find the update that contains tree data with the focus_id.
  bool found_focus_id = false;
  const ui::AXNodeID expected_id = GetUniqueId(v);
  for (const auto& update : api.last_serialization().updates) {
    if (update.has_tree_data && update.tree_data.focus_id == expected_id) {
      found_focus_id = true;
      break;
    }
  }
  EXPECT_TRUE(found_focus_id);
}

TEST_F(WidgetAXManagerTest, FocusTracking_FocusIdUpdatesOnFocusChange) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v1 = AddFocusableView();
  auto* v2 = AddFocusableView();
  api.WaitForNextSerialization();

  widget()->Show();

  // Focus v1.
  v1->RequestFocus();
  api.WaitForNextSerialization();

  const ui::AXNodeID v1_id = GetUniqueId(v1);
  bool found_v1 = false;
  for (const auto& update : api.last_serialization().updates) {
    if (update.has_tree_data && update.tree_data.focus_id == v1_id) {
      found_v1 = true;
      break;
    }
  }
  EXPECT_TRUE(found_v1);

  // Move focus to v2.
  v2->RequestFocus();
  api.WaitForNextSerialization();

  const ui::AXNodeID v2_id = GetUniqueId(v2);
  bool found_v2 = false;
  for (const auto& update : api.last_serialization().updates) {
    if (update.has_tree_data && update.tree_data.focus_id == v2_id) {
      found_v2 = true;
      break;
    }
  }
  EXPECT_TRUE(found_v2);
}

TEST_F(WidgetAXManagerTest, TransientFocus_SerializesBeforeRestoredFocus) {
  struct FocusEvent {
    ui::AXNodeID id;
    std::string name;
  };

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* root = widget()->GetRootView();
  auto* focused_view = AddFocusableView();
  api.WaitForNextSerialization();

  widget()->Show();

  const ui::AXNodeID root_id = GetUniqueId(root);
  const ui::AXNodeID focused_view_id = GetUniqueId(focused_view);

  std::vector<FocusEvent> focus_events;
  ui::AXTreeManager::SetFocusChangeCallbackForTesting(base::BindRepeating(
      [](std::vector<FocusEvent>* focus_events,
         ui::BrowserAccessibilityManager* manager) {
        ui::BrowserAccessibility* focus = manager->GetFocus();
        focus_events->push_back({focus ? focus->GetId() : ui::kInvalidAXNodeID,
                                 focus ? focus->GetStringAttribute(
                                             ax::mojom::StringAttribute::kName)
                                       : std::string()});
      },
      &focus_events, api.ax_tree_manager()));
  base::ScopedClosureRunner reset_focus_callback(base::BindOnce(
      []() { ui::AXTreeManager::SetFocusChangeCallbackForTesting({}); }));

  constexpr char kUpdatedTitle[] = "Updated window title";
  root->GetViewAccessibility().SetName(kUpdatedTitle);
  root->GetViewAccessibility().NotifyTransientFocus();

  bool found_context_focus_id = false;
  bool found_updated_root = false;
  for (const auto& update : api.last_serialization().updates) {
    if (update.has_tree_data && update.tree_data.focus_id == root_id) {
      found_context_focus_id = true;
    }
    for (const auto& node : update.nodes) {
      if (node.id == root_id &&
          node.GetStringAttribute(ax::mojom::StringAttribute::kName) ==
              kUpdatedTitle) {
        found_updated_root = true;
      }
    }
  }
  EXPECT_TRUE(found_context_focus_id);
  EXPECT_TRUE(found_updated_root);
  EXPECT_TRUE(api.last_serialization().events.empty());
  ASSERT_EQ(focus_events.size(), 1u);
  EXPECT_EQ(focus_events[0].id, root_id);
  EXPECT_EQ(focus_events[0].name, kUpdatedTitle);
  EXPECT_EQ(api.ax_tree_manager()->GetTreeData().focus_id, root_id);

  focused_view->RequestFocus();
  api.WaitForNextSerialization();

  ASSERT_GE(focus_events.size(), 2u);
  EXPECT_EQ(focus_events[0].id, root_id);
  EXPECT_EQ(focus_events[1].id, focused_view_id);
  EXPECT_EQ(api.ax_tree_manager()->GetTreeData().focus_id, focused_view_id);
}

TEST_F(WidgetAXManagerTest, TransientFocus_SerializesVirtualView) {
  auto* root = widget()->GetRootView();
  auto* container = root->AddChildView(std::make_unique<View>());
  auto virtual_context = std::make_unique<AXVirtualView>();
  auto* virtual_context_ptr = virtual_context.get();
  virtual_context_ptr->SetRole(ax::mojom::Role::kGroup);
  virtual_context_ptr->SetName("Virtual context");
  const ui::AXNodeID virtual_context_id = static_cast<ui::AXNodeID>(
      virtual_context_ptr->ViewAccessibility::GetUniqueId());
  container->GetViewAccessibility().AddVirtualChildView(
      std::move(virtual_context));

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  constexpr char kUpdatedContextName[] = "Updated virtual context";
  virtual_context_ptr->SetName(kUpdatedContextName);
  virtual_context_ptr->NotifyTransientFocus();

  bool found_virtual_focus_id = false;
  bool found_updated_virtual_context = false;
  for (const auto& update : api.last_serialization().updates) {
    if (update.has_tree_data &&
        update.tree_data.focus_id == virtual_context_id) {
      found_virtual_focus_id = true;
    }
    for (const auto& node : update.nodes) {
      if (node.id == virtual_context_id &&
          node.GetStringAttribute(ax::mojom::StringAttribute::kName) ==
              kUpdatedContextName) {
        found_updated_virtual_context = true;
      }
    }
  }
  EXPECT_TRUE(found_virtual_focus_id);
  EXPECT_TRUE(found_updated_virtual_context);
  EXPECT_TRUE(api.last_serialization().events.empty());
  EXPECT_EQ(api.ax_tree_manager()->GetTreeData().focus_id, virtual_context_id);
}

TEST_F(WidgetAXManagerTest, TextSelection_PopulatesTreeData) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  v->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  v->GetViewAccessibility().SetRole(ax::mojom::Role::kTextField);
  v->GetViewAccessibility().SetTextSelStart(2);
  v->GetViewAccessibility().SetTextSelEnd(5);
  api.WaitForNextSerialization();

  widget()->Show();
  v->RequestFocus();
  api.WaitForNextSerialization();

  const ui::AXNodeID v_id = GetUniqueId(v);
  bool found_selection = false;
  for (const auto& update : api.last_serialization().updates) {
    if (update.has_tree_data && update.tree_data.sel_anchor_object_id == v_id &&
        update.tree_data.sel_focus_object_id == v_id &&
        !update.tree_data.sel_is_backward &&
        update.tree_data.sel_anchor_offset == 2 &&
        update.tree_data.sel_focus_offset == 5) {
      found_selection = true;
      break;
    }
  }
  EXPECT_TRUE(found_selection);
}

TEST_F(WidgetAXManagerTest, TextSelection_PopulatesBackwardTreeData) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  v->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  v->GetViewAccessibility().SetRole(ax::mojom::Role::kTextField);
  v->GetViewAccessibility().SetName(u"Selection text field");
  v->GetViewAccessibility().SetTextSelStart(5);
  v->GetViewAccessibility().SetTextSelEnd(2);
  api.WaitForNextSerialization();

  widget()->Show();
  v->RequestFocus();
  api.WaitForNextSerialization();

  const ui::AXNodeID v_id = GetUniqueId(v);
  bool found_selection = false;
  for (const auto& update : api.last_serialization().updates) {
    if (update.has_tree_data && update.tree_data.sel_anchor_object_id == v_id &&
        update.tree_data.sel_focus_object_id == v_id &&
        update.tree_data.sel_is_backward &&
        update.tree_data.sel_anchor_offset == 5 &&
        update.tree_data.sel_focus_offset == 2) {
      found_selection = true;
      break;
    }
  }
  EXPECT_TRUE(found_selection);
}

TEST_F(WidgetAXManagerTest, TextSelection_NotPopulatedWhenNoSelAttributes) {
  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  v->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  api.WaitForNextSerialization();

  widget()->Show();
  v->RequestFocus();
  api.WaitForNextSerialization();

  for (const auto& update : api.last_serialization().updates) {
    if (update.has_tree_data) {
      EXPECT_EQ(update.tree_data.sel_anchor_object_id, ui::kInvalidAXNodeID);
      EXPECT_EQ(update.tree_data.sel_focus_object_id, ui::kInvalidAXNodeID);
    }
  }
}

TEST_F(WidgetAXManagerTest,
       TextSelection_FiresTextfieldSelectionEventForViews) {
  enum class FiredEvent {
    kFocus,
    kDocumentSelectionChanged,
    kTextSelectionChanged,
  };

  WidgetAXManagerTestApi api(manager());
  api.Enable();

  auto* v = widget()->GetRootView()->AddChildView(std::make_unique<View>());
  v->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  v->GetViewAccessibility().SetRole(ax::mojom::Role::kTextField);
  v->GetViewAccessibility().SetName(u"Selection text field");
  v->GetViewAccessibility().SetTextSelStart(0);
  v->GetViewAccessibility().SetTextSelEnd(0);
  api.WaitForNextSerialization();

  std::vector<FiredEvent> fired_events;
  ui::AXTreeManager::SetFocusChangeCallbackForTesting(base::BindRepeating(
      [](std::vector<FiredEvent>* fired_events) {
        fired_events->push_back(FiredEvent::kFocus);
      },
      &fired_events));
  base::ScopedClosureRunner reset_focus_callback(base::BindOnce(
      []() { ui::AXTreeManager::SetFocusChangeCallbackForTesting({}); }));

  api.ax_tree_manager()->SetGeneratedEventCallbackForTesting(
      base::BindRepeating(
          [](std::vector<FiredEvent>* fired_events,
             ui::BrowserAccessibilityManager*,
             ui::AXEventGenerator::Event event_type, ui::AXNodeID) {
            if (event_type ==
                ui::AXEventGenerator::Event::DOCUMENT_SELECTION_CHANGED) {
              fired_events->push_back(FiredEvent::kDocumentSelectionChanged);
            } else if (event_type ==
                       ui::AXEventGenerator::Event::TEXT_SELECTION_CHANGED) {
              fired_events->push_back(FiredEvent::kTextSelectionChanged);
            }
          },
          &fired_events));

  widget()->Show();
  v->RequestFocus();
  api.WaitForNextSerialization();
  EXPECT_EQ(fired_events,
            (std::vector<FiredEvent>{FiredEvent::kFocus,
                                     FiredEvent::kTextSelectionChanged}));

  fired_events.clear();
  v->GetViewAccessibility().SetTextSelStart(2);
  v->GetViewAccessibility().SetTextSelEnd(5);
  api.WaitForNextSerialization();
  EXPECT_EQ(fired_events,
            (std::vector<FiredEvent>{FiredEvent::kTextSelectionChanged}));

  widget()->GetFocusManager()->ClearFocus();
  api.WaitForNextSerialization();

  fired_events.clear();
  v->GetViewAccessibility().SetTextSelStart(1);
  v->GetViewAccessibility().SetTextSelEnd(1);
  api.WaitForNextSerialization();
  EXPECT_TRUE(fired_events.empty());
}

}  // namespace views::test
