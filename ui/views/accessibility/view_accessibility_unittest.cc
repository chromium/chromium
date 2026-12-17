// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/accessibility/view_accessibility.h"

#include <algorithm>

#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/platform/ax_platform_for_test.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/accessibility/ax_virtual_view.h"
#include "ui/views/test/views_test_base.h"

namespace views::test {

namespace {
class TestView : public View {
  METADATA_HEADER(TestView, View)

 public:
  TestView() = default;
  TestView(const TestView&) = delete;
  TestView& operator=(const TestView&) = delete;
  ~TestView() override = default;

  // View:
  void OnAccessibilityInitializing(ui::AXNodeData* data) override {
    views::ViewAccessibilityUtils::Merge(/*source*/ lazy_loading_data_,
                                         /*destination*/ *data);
  }

  void OnRoleChanged(ax::mojom::Role role) {
    GetViewAccessibility().SetRole(role);
  }

  void OnNameChanged(ax::mojom::StringAttribute attribute,
                     const std::optional<std::string>& name) {
    // If we don't want any attribute related events to be fired twice (once in
    // the originating View and once in the subscriber View), we can use a
    // scoped blocker on the callback function so that the event is only fired
    // on the originating View.
    ScopedAccessibilityEventBlocker blocker(GetViewAccessibility());
    if (name.has_value()) {
      GetViewAccessibility().SetName(name.value());
    } else {
      GetViewAccessibility().RemoveName();
    }
  }

  void OnClassNameChanged(ax::mojom::StringAttribute attribute,
                          const std::optional<std::string>& class_name) {
    ScopedAccessibilityEventBlocker blocker(GetViewAccessibility());
    if (class_name.has_value()) {
      GetViewAccessibility().SetClassName(class_name.value());
    }
  }

  void OnSelectedChanged(ax::mojom::BoolAttribute attribute,
                         std::optional<bool> selected) {
    if (selected.has_value()) {
      GetViewAccessibility().SetIsSelected(selected.value());
    }
  }

  void OnEditableChanged(ax::mojom::State state, bool editable) {
    GetViewAccessibility().SetIsEditable(editable);
  }

  void OnPosInSetChanged(ax::mojom::IntAttribute attribute,
                         std::optional<int> pos_in_set) {
    if (pos_in_set.has_value()) {
      GetViewAccessibility().SetPosInSet(pos_in_set.value());
    } else {
      GetViewAccessibility().ClearPosInSet();
    }
  }

  void OnCharacterOffsetsChanged(
      ax::mojom::IntListAttribute attribute,
      const std::optional<std::vector<int32_t>>& offsets) {
    ScopedAccessibilityEventBlocker blocker(GetViewAccessibility());
    if (offsets.has_value()) {
      GetViewAccessibility().SetCharacterOffsets(offsets.value());
    } else {
      GetViewAccessibility().ClearTextOffsets();
    }
  }

  ui::AXNodeData lazy_loading_data_;
};

BEGIN_METADATA(TestView)
END_METADATA

}  // namespace

ui::AXNodeData GetNodeData(View* view) {
  ui::AXNodeData data;
  view->GetViewAccessibility().GetAccessibleNodeData(&data);
  return data;
}

ui::AXNodeID GetUniqueId(View* view) {
  return static_cast<ui::AXNodeID>(view->GetViewAccessibility().GetUniqueId());
}

void ExpectLiveRegionContainer(View* view,
                               const std::string& status,
                               const std::string& relevant,
                               bool atomic = false) {
  SCOPED_TRACE("ExpectLiveRegionContainer on " +
               std::string(view->GetClassName()));
  ui::AXNodeData data = GetNodeData(view);
  EXPECT_EQ(status,
            data.GetStringAttribute(ax::mojom::StringAttribute::kLiveStatus));
  EXPECT_EQ(relevant,
            data.GetStringAttribute(ax::mojom::StringAttribute::kLiveRelevant));
  EXPECT_EQ(atomic,
            data.GetBoolAttribute(ax::mojom::BoolAttribute::kLiveAtomic));
  EXPECT_EQ(status, data.GetStringAttribute(
                        ax::mojom::StringAttribute::kContainerLiveStatus));
  EXPECT_EQ(relevant, data.GetStringAttribute(
                          ax::mojom::StringAttribute::kContainerLiveRelevant));
}

void ExpectLiveRegionDescendant(View* view,
                                const std::string& status,
                                const std::string& relevant) {
  SCOPED_TRACE("ExpectLiveRegionDescendant on " +
               std::string(view->GetClassName()));
  ui::AXNodeData data = GetNodeData(view);
  EXPECT_FALSE(
      data.HasStringAttribute(ax::mojom::StringAttribute::kLiveStatus));
  EXPECT_FALSE(
      data.HasStringAttribute(ax::mojom::StringAttribute::kLiveRelevant));
  EXPECT_FALSE(data.HasBoolAttribute(ax::mojom::BoolAttribute::kLiveAtomic));
  EXPECT_EQ(status, data.GetStringAttribute(
                        ax::mojom::StringAttribute::kContainerLiveStatus));
  EXPECT_EQ(relevant, data.GetStringAttribute(
                          ax::mojom::StringAttribute::kContainerLiveRelevant));
}

void ExpectNotInLiveRegion(View* view) {
  SCOPED_TRACE("ExpectNotInLiveRegion on " + std::string(view->GetClassName()));
  ui::AXNodeData data = GetNodeData(view);
  EXPECT_FALSE(
      data.HasStringAttribute(ax::mojom::StringAttribute::kLiveStatus));
  EXPECT_FALSE(
      data.HasStringAttribute(ax::mojom::StringAttribute::kLiveRelevant));
  EXPECT_FALSE(data.HasBoolAttribute(ax::mojom::BoolAttribute::kLiveAtomic));
  EXPECT_FALSE(data.HasStringAttribute(
      ax::mojom::StringAttribute::kContainerLiveStatus));
  EXPECT_FALSE(data.HasStringAttribute(
      ax::mojom::StringAttribute::kContainerLiveRelevant));
}

void CollectEvents(View* view, std::vector<ax::mojom::Event>* out) {
  view->GetViewAccessibility().set_accessibility_events_callback(
      base::BindRepeating(
          [](std::vector<ax::mojom::Event>* events,
             const ui::AXPlatformNodeDelegate*,
             ax::mojom::Event event) { events->push_back(event); },
          out));
}

bool HasEvent(const std::vector<ax::mojom::Event>& events,
              ax::mojom::Event event) {
  return std::find(events.begin(), events.end(), event) != events.end();
}

class ViewAccessibilityTest : public ViewsTestBase {
 public:
  ViewAccessibilityTest() : ax_mode_setter_(ui::kAXModeComplete) {
    view_ = std::make_unique<TestView>();
    child_view_ = view_->AddChildView(std::make_unique<View>());
  }
  ViewAccessibilityTest(const ViewAccessibilityTest&) = delete;
  ViewAccessibilityTest& operator=(const ViewAccessibilityTest&) = delete;
  ~ViewAccessibilityTest() override = default;

  void TearDown() override { ViewsTestBase::TearDown(); }

  TestView* view() { return view_.get(); }
  View* child_view() { return child_view_; }

 protected:
  // std::unique_ptr<Widget> widget_;
  ::ui::ScopedAXModeSetter ax_mode_setter_;
  std::unique_ptr<TestView> view_ = nullptr;
  raw_ptr<View> child_view_ = nullptr;
};

TEST_F(ViewAccessibilityTest, ViewUsesChildViewRole) {
  base::CallbackListSubscription role_changed_subscription_ =
      child_view()->GetViewAccessibility().AddRoleChangedCallback(
          base::BindRepeating(&TestView::OnRoleChanged,
                              base::Unretained(view())));
  view()->GetViewAccessibility().SetRole(ax::mojom::Role::kTextField);
  ui::AXNodeData data;
  view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kTextField);
  child_view()->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);
  data = ui::AXNodeData();
  view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, child_view()->GetViewAccessibility().GetCachedRole());
}

TEST_F(ViewAccessibilityTest, ViewUsesChildViewName) {
  view()->GetViewAccessibility().SetRole(ax::mojom::Role::kTextField);
  child_view()->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);
  base::CallbackListSubscription name_changed_subscription_ =
      child_view()->GetViewAccessibility().AddStringAttributeChangedCallback(
          ax::mojom::StringAttribute::kName,
          base::BindRepeating(&TestView::OnNameChanged,
                              base::Unretained(view())));
  base::CallbackListSubscription class_name_changed_subscription_ =
      child_view()->GetViewAccessibility().AddStringAttributeChangedCallback(
          ax::mojom::StringAttribute::kClassName,
          base::BindRepeating(&TestView::OnClassNameChanged,
                              base::Unretained(view())));
  child_view()->GetViewAccessibility().SetName("My button");
  ui::AXNodeData data;
  ui::AXNodeData data_2;
  view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  child_view()->GetViewAccessibility().GetAccessibleNodeData(&data_2);
  EXPECT_EQ(data_2.GetStringAttribute(ax::mojom::StringAttribute::kName),
            "My button");
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            data_2.GetString16Attribute(ax::mojom::StringAttribute::kName));

  // Make sure adding another string attribute callback doesnt override the
  // name.
  child_view()->GetViewAccessibility().SetClassName("My class");
  data = ui::AXNodeData();
  data_2 = ui::AXNodeData();
  view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  child_view()->GetViewAccessibility().GetAccessibleNodeData(&data_2);
  EXPECT_EQ(data_2.GetStringAttribute(ax::mojom::StringAttribute::kName),
            "My button");
  EXPECT_EQ(data_2.GetStringAttribute(ax::mojom::StringAttribute::kClassName),
            "My class");
  EXPECT_EQ(data.GetStringAttribute(ax::mojom::StringAttribute::kClassName),
            data_2.GetStringAttribute(ax::mojom::StringAttribute::kClassName));
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName),
            data_2.GetString16Attribute(ax::mojom::StringAttribute::kName));

  child_view()->GetViewAccessibility().RemoveName();
  data = ui::AXNodeData();
  data_2 = ui::AXNodeData();
  view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  child_view()->GetViewAccessibility().GetAccessibleNodeData(&data_2);
  EXPECT_FALSE(data_2.HasStringAttribute(ax::mojom::StringAttribute::kName));
  EXPECT_FALSE(data.HasStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(ViewAccessibilityTest, EmptyDescriptionNotifiesAttributeRemoval) {
  auto& view_accessibility = view()->GetViewAccessibility();
  view_accessibility.SetDescription("Description");

  bool description_removed = false;
  base::CallbackListSubscription description_changed_subscription =
      view_accessibility.AddStringAttributeChangedCallback(
          ax::mojom::StringAttribute::kDescription,
          base::BindRepeating(
              [](bool* description_removed,
                 ax::mojom::StringAttribute attribute,
                 const std::optional<std::string>& description) {
                EXPECT_EQ(attribute, ax::mojom::StringAttribute::kDescription);
                *description_removed = !description.has_value();
              },
              &description_removed));
  bool description_from_removed = false;
  base::CallbackListSubscription description_from_changed_subscription =
      view_accessibility.AddIntAttributeChangedCallback(
          ax::mojom::IntAttribute::kDescriptionFrom,
          base::BindRepeating(
              [](bool* description_from_removed,
                 ax::mojom::IntAttribute attribute,
                 std::optional<int> description_from) {
                EXPECT_EQ(attribute, ax::mojom::IntAttribute::kDescriptionFrom);
                *description_from_removed = !description_from.has_value();
              },
              &description_from_removed));

  view_accessibility.SetDescription("");

  EXPECT_TRUE(description_removed);
  EXPECT_TRUE(description_from_removed);
}

TEST_F(ViewAccessibilityTest, ViewUsesChildViewSelected) {
  base::CallbackListSubscription selected_changed_subscription_ =
      child_view()->GetViewAccessibility().AddBoolAttributeChangedCallback(
          ax::mojom::BoolAttribute::kSelected,
          base::BindRepeating(&TestView::OnSelectedChanged,
                              base::Unretained(view())));
  child_view()->GetViewAccessibility().SetIsSelected(true);
  ui::AXNodeData data;
  ui::AXNodeData data_2;
  view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  child_view()->GetViewAccessibility().GetAccessibleNodeData(&data_2);
  EXPECT_EQ(data.GetBoolAttribute(ax::mojom::BoolAttribute::kSelected),
            data_2.GetBoolAttribute(ax::mojom::BoolAttribute::kSelected));
}

TEST_F(ViewAccessibilityTest, SetIsSelectedFiresSelectionEvents) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* listbox = widget->SetContentsView(std::make_unique<TestView>());
  auto* option = listbox->AddChildView(std::make_unique<TestView>());
  listbox->GetViewAccessibility().SetRole(ax::mojom::Role::kListBox);
  option->GetViewAccessibility().SetRole(ax::mojom::Role::kListBoxOption);

  std::vector<ax::mojom::Event> listbox_events;
  CollectEvents(listbox, &listbox_events);
  std::vector<ax::mojom::Event> option_events;
  CollectEvents(option, &option_events);

  option->GetViewAccessibility().SetIsSelected(true);
  EXPECT_TRUE(HasEvent(option_events, ax::mojom::Event::kSelection));
  EXPECT_TRUE(
      HasEvent(listbox_events, ax::mojom::Event::kSelectedChildrenChanged));

  listbox_events.clear();
  option_events.clear();
  option->GetViewAccessibility().SetIsSelected(false);
  EXPECT_TRUE(HasEvent(option_events, ax::mojom::Event::kSelection));
  EXPECT_TRUE(
      HasEvent(listbox_events, ax::mojom::Event::kSelectedChildrenChanged));
}

TEST_F(ViewAccessibilityTest, ViewUsesChildViewEditable) {
  base::CallbackListSubscription editable_changed_subscription_ =
      child_view()->GetViewAccessibility().AddStateChangedCallback(
          ax::mojom::State::kEditable,
          base::BindRepeating(&TestView::OnEditableChanged,
                              base::Unretained(view())));
  child_view()->GetViewAccessibility().SetIsEditable(true);
  ui::AXNodeData data;
  ui::AXNodeData data_2;
  view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  child_view()->GetViewAccessibility().GetAccessibleNodeData(&data_2);
  EXPECT_EQ(data.HasState(ax::mojom::State::kEditable),
            data_2.HasState(ax::mojom::State::kEditable));
}

TEST_F(ViewAccessibilityTest, ViewUsesChildViewPosInSet) {
  base::CallbackListSubscription pos_in_set_changed_subscription_ =
      child_view()->GetViewAccessibility().AddIntAttributeChangedCallback(
          ax::mojom::IntAttribute::kPosInSet,
          base::BindRepeating(&TestView::OnPosInSetChanged,
                              base::Unretained(view())));
  child_view()->GetViewAccessibility().SetPosInSet(1);
  ui::AXNodeData data;
  ui::AXNodeData data_2;
  view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  child_view()->GetViewAccessibility().GetAccessibleNodeData(&data_2);
  EXPECT_EQ(data.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet),
            data_2.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));
}

TEST_F(ViewAccessibilityTest, ViewUsesChildViewCharacterOffsets) {
  base::CallbackListSubscription character_offsets_changed_subscription_ =
      child_view()->GetViewAccessibility().AddIntListAttributeChangedCallback(
          ax::mojom::IntListAttribute::kCharacterOffsets,
          base::BindRepeating(&TestView::OnCharacterOffsetsChanged,
                              base::Unretained(view())));
  std::vector<int32_t> offsets = {1, 2, 3};
  child_view()->GetViewAccessibility().SetCharacterOffsets(offsets);
  ui::AXNodeData data;
  ui::AXNodeData data_2;
  view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  child_view()->GetViewAccessibility().GetAccessibleNodeData(&data_2);
  EXPECT_EQ(
      data.GetIntListAttribute(ax::mojom::IntListAttribute::kCharacterOffsets),
      data_2.GetIntListAttribute(
          ax::mojom::IntListAttribute::kCharacterOffsets));
}

TEST_F(ViewAccessibilityTest, AccessibleURL) {
  const std::string& test_url("https://example.com");
  view()->GetViewAccessibility().SetRootViewURL(test_url);
  ui::AXNodeData node_data;
  view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ(node_data.GetStringAttribute(ax::mojom::StringAttribute::kUrl),
            test_url);

  // Setting the root view URL is only supported on the root view.
  EXPECT_CHECK_DEATH(
      child_view()->GetViewAccessibility().SetRootViewURL(test_url));
}

TEST_F(ViewAccessibilityTest, LazyLoadingNoOverlap) {
  auto lazy_loading_view = std::make_unique<TestView>();
  lazy_loading_view->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);

  EXPECT_FALSE(lazy_loading_view->GetViewAccessibility().is_initialized());

  lazy_loading_view->lazy_loading_data_.AddStringAttribute(
      ax::mojom::StringAttribute::kName, "My button");
  lazy_loading_view->GetViewAccessibility().CompleteCacheInitialization();

  ui::AXNodeData data;
  lazy_loading_view->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetStringAttribute(ax::mojom::StringAttribute::kName),
            "My button");
}

TEST_F(ViewAccessibilityTest, LazyLoadingOverlapString) {
  auto lazy_loading_view = std::make_unique<TestView>();
  lazy_loading_view->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);

  lazy_loading_view->lazy_loading_data_.AddStringAttribute(
      ax::mojom::StringAttribute::kName, "Lazy Name");
  lazy_loading_view->GetViewAccessibility().SetName("My button");
  EXPECT_DCHECK_DEATH(
      lazy_loading_view->GetViewAccessibility().CompleteCacheInitialization());
}

TEST_F(ViewAccessibilityTest, LazyLoadingOverlapBool) {
  auto lazy_loading_view = std::make_unique<TestView>();
  lazy_loading_view->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);

  lazy_loading_view->lazy_loading_data_.AddBoolAttribute(
      ax::mojom::BoolAttribute::kSelected, true);
  lazy_loading_view->GetViewAccessibility().SetIsSelected(true);
  EXPECT_DCHECK_DEATH(
      lazy_loading_view->GetViewAccessibility().CompleteCacheInitialization());
}

TEST_F(ViewAccessibilityTest, LazyLoadingOverlapInt) {
  auto lazy_loading_view = std::make_unique<TestView>();
  lazy_loading_view->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);

  lazy_loading_view->lazy_loading_data_.AddIntAttribute(
      ax::mojom::IntAttribute::kPosInSet, 1);
  lazy_loading_view->GetViewAccessibility().SetPosInSet(2);
  EXPECT_DCHECK_DEATH(
      lazy_loading_view->GetViewAccessibility().CompleteCacheInitialization());
}

// Need to rebase to use this function.
TEST_F(ViewAccessibilityTest, LazyLoadingOverlapFloat) {
  auto lazy_loading_view = std::make_unique<TestView>();
  lazy_loading_view->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);

  lazy_loading_view->lazy_loading_data_.AddFloatAttribute(
      ax::mojom::FloatAttribute::kChildTreeScale, 1.0f);
  lazy_loading_view->GetViewAccessibility().SetChildTreeID(
      ui::AXTreeID::CreateNewAXTreeID());
  lazy_loading_view->GetViewAccessibility().SetChildTreeScaleFactor(2.0f);
  EXPECT_DCHECK_DEATH(
      lazy_loading_view->GetViewAccessibility().CompleteCacheInitialization());
}

TEST_F(ViewAccessibilityTest, LazyLoadingOverlapIntList) {
  auto lazy_loading_view = std::make_unique<TestView>();
  lazy_loading_view->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);

  std::vector<int32_t> list_1 = {1, 2, 3};
  lazy_loading_view->lazy_loading_data_.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, list_1);
  std::vector<int32_t> list_2 = {4, 5, 6};
  lazy_loading_view->GetViewAccessibility().SetCharacterOffsets(list_2);
  EXPECT_DCHECK_DEATH(
      lazy_loading_view->GetViewAccessibility().CompleteCacheInitialization());
}

TEST_F(ViewAccessibilityTest, CantSetStateInLazyLoading) {
  auto lazy_loading_view = std::make_unique<TestView>();
  lazy_loading_view->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);

  lazy_loading_view->lazy_loading_data_.AddState(ax::mojom::State::kCollapsed);
  EXPECT_DCHECK_DEATH(
      lazy_loading_view->GetViewAccessibility().CompleteCacheInitialization());
}

TEST_F(ViewAccessibilityTest, CantSetActionsInLazyLoading) {
  auto lazy_loading_view = std::make_unique<TestView>();
  lazy_loading_view->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);

  lazy_loading_view->lazy_loading_data_.AddAction(
      ax::mojom::Action::kDoDefault);
  EXPECT_DCHECK_DEATH(
      lazy_loading_view->GetViewAccessibility().CompleteCacheInitialization());
}

TEST_F(ViewAccessibilityTest, CantSetRelativeBoundsInLazyLoading) {
  auto lazy_loading_view = std::make_unique<TestView>();
  lazy_loading_view->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);

  gfx::RectF relative_bounds(0, 0, 10, 10);
  lazy_loading_view->lazy_loading_data_.relative_bounds.bounds =
      relative_bounds;
  EXPECT_DCHECK_DEATH(
      lazy_loading_view->GetViewAccessibility().CompleteCacheInitialization());
}

TEST_F(ViewAccessibilityTest, OffsetContainerId_NoParent) {
  EXPECT_EQ(GetNodeData(view()).relative_bounds.offset_container_id,
            ui::kInvalidAXNodeID);
}

TEST_F(ViewAccessibilityTest, OffsetContainerId_ViewAddedToParent) {
  EXPECT_EQ(GetNodeData(child_view()).relative_bounds.offset_container_id,
            GetUniqueId(view()));
}

TEST_F(ViewAccessibilityTest, OffsetContainerId_ViewReparented) {
  View* new_parent = view()->AddChildView(std::make_unique<View>());
  new_parent->AddChildView(view()->RemoveChildViewT(child_view()));

  EXPECT_EQ(GetNodeData(child_view()).relative_bounds.offset_container_id,
            GetUniqueId(new_parent));
}

TEST_F(ViewAccessibilityTest, OffsetContainerId_ViewRemovedFromParent) {
  View* child = view()->AddChildView(std::make_unique<View>());
  ASSERT_EQ(GetNodeData(child).relative_bounds.offset_container_id,
            GetUniqueId(view()));

  std::unique_ptr<View> removed = view()->RemoveChildViewT(child);

  EXPECT_EQ(GetNodeData(removed.get()).relative_bounds.offset_container_id,
            ui::kInvalidAXNodeID);
}

TEST_F(ViewAccessibilityTest, OffsetContainerId_NestedHierarchy) {
  View* grandchild = child_view()->AddChildView(std::make_unique<View>());
  View* great_grandchild = grandchild->AddChildView(std::make_unique<View>());

  EXPECT_EQ(GetNodeData(child_view()).relative_bounds.offset_container_id,
            GetUniqueId(view()));
  EXPECT_EQ(GetNodeData(grandchild).relative_bounds.offset_container_id,
            GetUniqueId(child_view()));
  EXPECT_EQ(GetNodeData(great_grandchild).relative_bounds.offset_container_id,
            GetUniqueId(grandchild));
}

TEST_F(ViewAccessibilityTest, OffsetContainerId_SubtreeReparented) {
  View* subtree_root = child_view()->AddChildView(std::make_unique<View>());
  View* descendant = subtree_root->AddChildView(std::make_unique<View>());
  View* new_parent = view()->AddChildView(std::make_unique<View>());

  new_parent->AddChildView(child_view()->RemoveChildViewT(subtree_root));

  EXPECT_EQ(GetNodeData(subtree_root).relative_bounds.offset_container_id,
            GetUniqueId(new_parent));
  EXPECT_EQ(GetNodeData(descendant).relative_bounds.offset_container_id,
            GetUniqueId(subtree_root));
}

TEST_F(ViewAccessibilityTest, EmptyWhenNoChildren) {
  auto view = std::make_unique<TestView>();
  auto children = view->GetViewAccessibility().GetChildren();
  EXPECT_TRUE(children.empty());
}

TEST_F(ViewAccessibilityTest, ReturnsVirtualChildrenOnly) {
  auto view = std::make_unique<TestView>();
  auto virtual_view_1 = std::make_unique<AXVirtualView>();
  auto virtual_view_2 = std::make_unique<AXVirtualView>();

  auto virtual_view_1_id = virtual_view_1->ViewAccessibility::GetUniqueId();
  auto virtual_view_2_id = virtual_view_2->ViewAccessibility::GetUniqueId();

  view->GetViewAccessibility().AddVirtualChildView(std::move(virtual_view_1));
  view->GetViewAccessibility().AddVirtualChildView(std::move(virtual_view_2));

  auto children = view->GetViewAccessibility().GetChildren();
  ASSERT_EQ(children.size(), 2u);
  EXPECT_EQ(children[0]->GetUniqueId(), virtual_view_1_id);
  EXPECT_EQ(children[1]->GetUniqueId(), virtual_view_2_id);
}

TEST_F(ViewAccessibilityTest, ReturnsRealViewChildren) {
  auto parent_view = std::make_unique<TestView>();
  auto child_view_1 = std::make_unique<TestView>();
  auto child_view_2 = std::make_unique<TestView>();

  auto child_view_1_id = child_view_1->GetViewAccessibility().GetUniqueId();
  auto child_view_2_id = child_view_2->GetViewAccessibility().GetUniqueId();

  parent_view->AddChildView(std::move(child_view_1));
  parent_view->AddChildView(std::move(child_view_2));

  auto children = parent_view->GetViewAccessibility().GetChildren();
  ASSERT_EQ(children.size(), 2u);
  EXPECT_EQ(children[0]->GetUniqueId(), child_view_1_id);
  EXPECT_EQ(children[1]->GetUniqueId(), child_view_2_id);
}

TEST_F(ViewAccessibilityTest, VirtualChildrenOverrideRealOnes) {
  auto view = std::make_unique<TestView>();
  auto virtual_view = std::make_unique<AXVirtualView>();
  auto child_view = std::make_unique<TestView>();

  auto virtual_view_id = virtual_view->ViewAccessibility::GetUniqueId();

  view->GetViewAccessibility().AddVirtualChildView(std::move(virtual_view));
  view->AddChildView(std::move(child_view));

  auto children = view->GetViewAccessibility().GetChildren();
  ASSERT_EQ(children.size(), 1u);
  EXPECT_EQ(children[0]->GetUniqueId(), virtual_view_id);
}

TEST_F(ViewAccessibilityTest, EmptyWhenIsLeaf) {
  auto view = std::make_unique<TestView>();
  auto virtual_view = std::make_unique<AXVirtualView>();
  auto child_view = std::make_unique<TestView>();
  view->AddChildView(std::move(child_view));
  view->GetViewAccessibility().AddVirtualChildView(std::move(virtual_view));

  view->GetViewAccessibility().SetIsLeaf(true);

  auto children = view->GetViewAccessibility().GetChildren();
  ASSERT_EQ(children.size(), 0u);
}

TEST_F(ViewAccessibilityTest, GetParent_ReturnsImmediateParent) {
  EXPECT_EQ(child_view()->GetViewAccessibility().GetViewAccessibilityParent(),
            &view()->GetViewAccessibility());
}

TEST_F(ViewAccessibilityTest, GetParent_NoParent) {
  auto lone = std::make_unique<TestView>();
  EXPECT_EQ(lone->GetViewAccessibility().GetViewAccessibilityParent(), nullptr);
}

TEST_F(ViewAccessibilityTest, GetUnignoredParent_NoParent) {
  auto lone = std::make_unique<TestView>();
  EXPECT_EQ(lone->GetViewAccessibility().GetUnignoredParent(), nullptr);
}

TEST_F(ViewAccessibilityTest, GetUnignoredParent_ImmediateNotIgnored) {
  auto parent = std::make_unique<TestView>();
  auto* child = parent->AddChildView(std::make_unique<TestView>());
  EXPECT_EQ(child->GetViewAccessibility().GetUnignoredParent(),
            &parent->GetViewAccessibility());
}

TEST_F(ViewAccessibilityTest, GetUnignoredParent_SkipIgnoredToGrandparent) {
  auto grand = std::make_unique<TestView>();
  auto* parent = grand->AddChildView(std::make_unique<TestView>());
  auto* child = parent->AddChildView(std::make_unique<TestView>());
  parent->GetViewAccessibility().SetIsIgnored(true);
  EXPECT_EQ(child->GetViewAccessibility().GetUnignoredParent(),
            &grand->GetViewAccessibility());
}

TEST_F(ViewAccessibilityTest, AXVirtualView_GetParent_NoParent) {
  AXVirtualView v;
  EXPECT_EQ(v.GetViewAccessibilityParent(), nullptr);
}

TEST_F(ViewAccessibilityTest,
       AXVirtualView_GetParent_ImmediateVirtualViewNotIgnored) {
  AXVirtualView parent;
  auto child = std::make_unique<AXVirtualView>();
  auto* child_ptr = child.get();
  parent.AddChildView(std::move(child));

  EXPECT_EQ(child_ptr->GetViewAccessibilityParent(), &parent);
}

TEST_F(ViewAccessibilityTest,
       AXVirtualView_GetUnignoredParent_SkipIgnoredToGrandparentVirtualView) {
  AXVirtualView grand;
  auto parent = std::make_unique<AXVirtualView>();
  parent->SetIsIgnored(true);
  auto child = std::make_unique<AXVirtualView>();
  auto* child_ptr = child.get();

  parent->AddChildView(std::move(child));
  grand.AddChildView(std::move(parent));

  EXPECT_EQ(child_ptr->GetUnignoredParent(), &grand);
}

TEST_F(ViewAccessibilityTest,
       AXVirtualView_GetUnignoredParent_VirtualIfNoReal) {
  auto view = std::make_unique<TestView>();
  auto parent = std::make_unique<AXVirtualView>();
  parent->SetIsIgnored(true);
  auto child = std::make_unique<AXVirtualView>();
  auto* child_ptr = child.get();
  parent->AddChildView(std::move(child));
  view->GetViewAccessibility().AddVirtualChildView(std::move(parent));

  EXPECT_EQ(child_ptr->GetUnignoredParent(), &view->GetViewAccessibility());
}

TEST_F(ViewAccessibilityTest, FeatureFlagEnabled) {
#if BUILDFLAG(IS_CHROMEOS)
  // ChromeOS should always return false, even when the feature is enabled.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAccessibilityTreeForViews);
  EXPECT_FALSE(ViewAccessibility::IsViewsAccessibilityTreeEnabled());
#else
  // Other platforms should respect the feature flag.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAccessibilityTreeForViews);
  EXPECT_TRUE(ViewAccessibility::IsViewsAccessibilityTreeEnabled());
#endif
}

TEST_F(ViewAccessibilityTest, FeatureFlagDisabled) {
  // All platforms should return false when the feature is disabled.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAccessibilityTreeForViews);
  EXPECT_FALSE(ViewAccessibility::IsViewsAccessibilityTreeEnabled());
}

// Tests for SetActiveDescendant and GetActiveDescendantView functionality.

TEST_F(ViewAccessibilityTest, SetActiveDescendant_View) {
  auto parent = std::make_unique<TestView>();
  auto child = std::make_unique<TestView>();
  auto* child_ptr = child.get();
  parent->AddChildView(std::move(child));

  // Initially, no active descendant.
  EXPECT_EQ(parent->GetViewAccessibility().GetActiveDescendantView(), nullptr);

  // Set active descendant to child view.
  parent->GetViewAccessibility().SetActiveDescendant(*child_ptr);

  // Verify active descendant is set correctly.
  ViewAccessibility* active =
      parent->GetViewAccessibility().GetActiveDescendantView();
  ASSERT_NE(active, nullptr);
  EXPECT_EQ(active, &child_ptr->GetViewAccessibility());
  EXPECT_EQ(active->GetUniqueId(),
            child_ptr->GetViewAccessibility().GetUniqueId());
}

TEST_F(ViewAccessibilityTest, SetActiveDescendant_ViewAccessibility) {
  auto parent = std::make_unique<TestView>();
  auto child = std::make_unique<TestView>();
  auto* child_ptr = child.get();
  parent->AddChildView(std::move(child));

  // Set active descendant using ViewAccessibility reference.
  parent->GetViewAccessibility().SetActiveDescendant(
      child_ptr->GetViewAccessibility());

  // Verify active descendant is set correctly.
  ViewAccessibility* active =
      parent->GetViewAccessibility().GetActiveDescendantView();
  ASSERT_NE(active, nullptr);
  EXPECT_EQ(active, &child_ptr->GetViewAccessibility());
}

TEST_F(ViewAccessibilityTest, SetActiveDescendant_AXVirtualView) {
  auto parent = std::make_unique<TestView>();
  auto virtual_child = std::make_unique<AXVirtualView>();
  auto* virtual_child_ptr = virtual_child.get();
  parent->GetViewAccessibility().AddVirtualChildView(std::move(virtual_child));

  // Set active descendant to virtual view using its ViewAccessibility
  // reference.
  parent->GetViewAccessibility().SetActiveDescendant(*virtual_child_ptr);

  // Verify active descendant is the virtual view.
  ViewAccessibility* active =
      parent->GetViewAccessibility().GetActiveDescendantView();
  ASSERT_NE(active, nullptr);
  EXPECT_EQ(active, virtual_child_ptr);
}

TEST_F(ViewAccessibilityTest, ClearActiveDescendant) {
  auto parent = std::make_unique<TestView>();
  auto child = std::make_unique<TestView>();
  auto* child_ptr = child.get();
  parent->AddChildView(std::move(child));

  // Set active descendant.
  parent->GetViewAccessibility().SetActiveDescendant(*child_ptr);
  EXPECT_NE(parent->GetViewAccessibility().GetActiveDescendantView(), nullptr);

  // Clear active descendant.
  parent->GetViewAccessibility().ClearActiveDescendant();
  EXPECT_EQ(parent->GetViewAccessibility().GetActiveDescendantView(), nullptr);
}

TEST_F(ViewAccessibilityTest, SetActiveDescendant_NoChangeIfSameId) {
  auto parent = std::make_unique<TestView>();
  auto child = std::make_unique<TestView>();
  auto* child_ptr = child.get();
  parent->AddChildView(std::move(child));

  // Set active descendant.
  parent->GetViewAccessibility().SetActiveDescendant(*child_ptr);

  int event_count = 0;
  parent->GetViewAccessibility().set_accessibility_events_callback(
      base::BindRepeating([](int* count, const ui::AXPlatformNodeDelegate*,
                             ax::mojom::Event) { (*count)++; },
                          &event_count));

  // Setting to the same descendant should not fire events.
  parent->GetViewAccessibility().SetActiveDescendant(*child_ptr);
  EXPECT_EQ(event_count, 0);
}

TEST_F(ViewAccessibilityTest,
       SetActiveDescendant_FiresActiveDescendantChangedEvent) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  auto* child = contents->AddChildView(std::make_unique<TestView>());

  std::vector<ax::mojom::Event> fired_events;
  contents->GetViewAccessibility().set_accessibility_events_callback(
      base::BindRepeating(
          [](std::vector<ax::mojom::Event>* events,
             const ui::AXPlatformNodeDelegate*,
             ax::mojom::Event event) { events->push_back(event); },
          &fired_events));

  // Set active descendant.
  contents->GetViewAccessibility().SetActiveDescendant(*child);

  // Verify kActiveDescendantChanged event was fired.
  EXPECT_NE(std::find(fired_events.begin(), fired_events.end(),
                      ax::mojom::Event::kActiveDescendantChanged),
            fired_events.end());
}

TEST_F(ViewAccessibilityTest,
       SetActiveDescendant_FiresFocusEventWhenViewHasFocus) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->Show();
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  auto* child = contents->AddChildView(std::make_unique<TestView>());

  // Give focus to the parent view.
  contents->RequestFocus();
  ASSERT_TRUE(contents->HasFocus());

  std::vector<ax::mojom::Event> parent_events;
  contents->GetViewAccessibility().set_accessibility_events_callback(
      base::BindRepeating(
          [](std::vector<ax::mojom::Event>* events,
             const ui::AXPlatformNodeDelegate*,
             ax::mojom::Event event) { events->push_back(event); },
          &parent_events));

  std::vector<ax::mojom::Event> child_events;
  child->GetViewAccessibility().set_accessibility_events_callback(
      base::BindRepeating(
          [](std::vector<ax::mojom::Event>* events,
             const ui::AXPlatformNodeDelegate*,
             ax::mojom::Event event) { events->push_back(event); },
          &child_events));

  // Set active descendant.
  contents->GetViewAccessibility().SetActiveDescendant(*child);

  // Verify kFocus event was fired on the child (not the parent container).
  EXPECT_EQ(std::find(parent_events.begin(), parent_events.end(),
                      ax::mojom::Event::kFocus),
            parent_events.end());
  EXPECT_NE(std::find(child_events.begin(), child_events.end(),
                      ax::mojom::Event::kFocus),
            child_events.end());
}

TEST_F(ViewAccessibilityTest,
       SetActiveDescendant_NoFocusEventWhenViewNotFocused) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->Show();
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  auto* child = contents->AddChildView(std::make_unique<TestView>());

  // Parent view does not have focus.
  ASSERT_FALSE(contents->HasFocus());

  std::vector<ax::mojom::Event> child_events;
  child->GetViewAccessibility().set_accessibility_events_callback(
      base::BindRepeating(
          [](std::vector<ax::mojom::Event>* events,
             const ui::AXPlatformNodeDelegate*,
             ax::mojom::Event event) { events->push_back(event); },
          &child_events));

  // Set active descendant.
  contents->GetViewAccessibility().SetActiveDescendant(*child);

  // Verify kFocus event was NOT fired on the child.
  EXPECT_EQ(std::find(child_events.begin(), child_events.end(),
                      ax::mojom::Event::kFocus),
            child_events.end());
}

// GetFocusedDescendant should NOT redirect to real view active descendants.
// Redirecting accFocus to a real view causes get_accState to report focused=0
// on the container, breaking screen readers like JAWS. Real view active
// descendants are communicated via kActiveDescendantChanged events instead.
TEST_F(ViewAccessibilityTest,
       GetFocusedDescendantDoesNotRedirectForRealViewActiveDescendant) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  auto* child = contents->AddChildView(std::make_unique<TestView>());

  contents->GetViewAccessibility().SetActiveDescendant(*child);

  EXPECT_EQ(contents->GetViewAccessibility().GetNativeObject(),
            contents->GetViewAccessibility().GetFocusedDescendant());
}

// GetFocusedDescendant SHOULD redirect to virtual view active descendants.
// Virtual views have no independent platform focus and rely on the parent's
// GetFocusedDescendant to indicate which virtual child has a11y focus.
TEST_F(ViewAccessibilityTest,
       GetFocusedDescendantRedirectsForVirtualViewActiveDescendant) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  auto virtual_child = std::make_unique<AXVirtualView>();
  AXVirtualView* virtual_child_ptr = virtual_child.get();
  contents->GetViewAccessibility().AddVirtualChildView(
      std::move(virtual_child));

  contents->GetViewAccessibility().SetActiveDescendant(*virtual_child_ptr);

  EXPECT_EQ(virtual_child_ptr->GetNativeObject(),
            contents->GetViewAccessibility().GetFocusedDescendant());

  contents->GetViewAccessibility().ClearActiveDescendant();
  EXPECT_EQ(contents->GetViewAccessibility().GetNativeObject(),
            contents->GetViewAccessibility().GetFocusedDescendant());
}

TEST_F(ViewAccessibilityTest,
       GetFocusedDescendantAfterRealViewActiveDescendantDestroyed) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  auto* child = contents->AddChildView(std::make_unique<TestView>());

  contents->GetViewAccessibility().SetActiveDescendant(*child);
  EXPECT_EQ(contents->GetViewAccessibility().GetNativeObject(),
            contents->GetViewAccessibility().GetFocusedDescendant());

  // Destroying the active descendant should not crash or change behavior.
  contents->RemoveChildViewT(child);
  EXPECT_EQ(contents->GetViewAccessibility().GetNativeObject(),
            contents->GetViewAccessibility().GetFocusedDescendant());
}

TEST_F(ViewAccessibilityTest, GetChildrenReturnsNestedVirtualChildren) {
  auto view = std::make_unique<TestView>();
  auto parent_virtual = std::make_unique<AXVirtualView>();
  auto child_virtual_1 = std::make_unique<AXVirtualView>();
  auto child_virtual_2 = std::make_unique<AXVirtualView>();

  auto child_virtual_1_id = child_virtual_1->ViewAccessibility::GetUniqueId();
  auto child_virtual_2_id = child_virtual_2->ViewAccessibility::GetUniqueId();

  AXVirtualView* parent_virtual_ptr = parent_virtual.get();
  parent_virtual->AddChildView(std::move(child_virtual_1));
  parent_virtual->AddChildView(std::move(child_virtual_2));
  view->GetViewAccessibility().AddVirtualChildView(std::move(parent_virtual));

  // GetChildren() on the AXVirtualView should return its nested children.
  auto children = parent_virtual_ptr->GetChildren();
  ASSERT_EQ(children.size(), 2u);
  EXPECT_EQ(children[0]->GetUniqueId(), child_virtual_1_id);
  EXPECT_EQ(children[1]->GetUniqueId(), child_virtual_2_id);
}

TEST_F(ViewAccessibilityTest, GetActiveDescendantView_ValidatesIdSync) {
  auto parent = std::make_unique<TestView>();
  auto child1 = std::make_unique<TestView>();
  auto child2 = std::make_unique<TestView>();
  auto* child1_ptr = child1.get();
  auto* child2_ptr = child2.get();
  parent->AddChildView(std::move(child1));
  parent->AddChildView(std::move(child2));

  // Set active descendant to child1.
  parent->GetViewAccessibility().SetActiveDescendant(*child1_ptr);

  // Verify we get child1 back.
  EXPECT_EQ(parent->GetViewAccessibility().GetActiveDescendantView(),
            &child1_ptr->GetViewAccessibility());

  // Change active descendant to child2.
  parent->GetViewAccessibility().SetActiveDescendant(*child2_ptr);

  // Verify we get child2 back.
  EXPECT_EQ(parent->GetViewAccessibility().GetActiveDescendantView(),
            &child2_ptr->GetViewAccessibility());
}

TEST_F(ViewAccessibilityTest, SetLiveRegionContainer) {
  ExpectNotInLiveRegion(view());

  view()->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);
  ExpectLiveRegionContainer(view(), "polite", "additions text");

  view()->GetViewAccessibility().RemoveLiveRegionContainer();
  ExpectNotInLiveRegion(view());
}

TEST_F(ViewAccessibilityTest, LiveRegionPropagation) {
  view()->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);
  ExpectLiveRegionDescendant(child_view(), "polite", "additions text");

  view()->GetViewAccessibility().RemoveLiveRegionContainer();
  ExpectNotInLiveRegion(child_view());
}

TEST_F(ViewAccessibilityTest, InternalLiveRegionPropagation) {
  // Grandparent -> Parent (Live Region) -> Child
  auto grandparent = std::make_unique<TestView>();
  auto* parent = grandparent->AddChildView(std::make_unique<TestView>());
  auto* child = parent->AddChildView(std::make_unique<TestView>());

  parent->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);

  ExpectNotInLiveRegion(grandparent.get());
  ExpectLiveRegionContainer(parent, "polite", "additions text");
  ExpectLiveRegionDescendant(child, "polite", "additions text");
}

TEST_F(ViewAccessibilityTest, NestedLiveRegionPrecedence) {
  // Parent (Live: polite) -> Child (Live: assertive) -> Grandchild
  view()->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);

  auto child = std::make_unique<TestView>();
  auto* child_ptr = view()->AddChildView(std::move(child));
  child_ptr->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kAssertive);

  auto grandchild = std::make_unique<TestView>();
  auto* grandchild_ptr = child_ptr->AddChildView(std::move(grandchild));

  ExpectLiveRegionContainer(view(), "polite", "additions text");
  ExpectLiveRegionContainer(child_ptr, "assertive", "additions text");
  ExpectLiveRegionDescendant(grandchild_ptr, "assertive", "additions text");
}

TEST_F(ViewAccessibilityTest, ReparentingUpdatesLiveStatus) {
  auto live_container = std::make_unique<TestView>();
  live_container->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);

  auto child = std::make_unique<TestView>();
  auto* child_ptr = child.get();

  ExpectNotInLiveRegion(child_ptr);

  // Attach to live container.
  live_container->AddChildView(std::move(child));
  ExpectLiveRegionDescendant(child_ptr, "polite", "additions text");
}

TEST_F(ViewAccessibilityTest, SetLiveRegionContainerFullAttributes) {
  auto live_view = std::make_unique<TestView>();

  live_view->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kAssertive);
  ExpectLiveRegionContainer(live_view.get(), "assertive", "additions text");

  live_view->GetViewAccessibility().RemoveLiveRegionContainer();
  ExpectNotInLiveRegion(live_view.get());
}

TEST_F(ViewAccessibilityTest, LiveRegionChangedFiredOnNameChange) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  // Changing the container's own name should fire kLiveRegionChanged.
  contents->GetViewAccessibility().SetName("Updated name");

  EXPECT_TRUE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest, LiveRegionChangedNotFiredOutsideLiveRegion) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  auto* child = contents->AddChildView(std::make_unique<TestView>());

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  child->GetViewAccessibility().SetRole(ax::mojom::Role::kStaticText);
  child->GetViewAccessibility().SetName("Updated name");

  EXPECT_FALSE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest, LiveRegionChangedFiredOnViewAddition) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  contents->AddChildView(std::make_unique<TestView>());

  EXPECT_TRUE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest,
       LiveRegionChangedNotFiredOnRemovalWithDefaultRelevant) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);
  auto* child = contents->AddChildView(std::make_unique<TestView>());

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  // Default relevant is "additions text", so removing a child should NOT
  // fire kLiveRegionChanged.
  auto removed = contents->RemoveChildViewT(child);

  EXPECT_FALSE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest, LiveRegionChangedFiredOnLiveRegionRoot) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);
  contents->AddChildView(std::make_unique<TestView>());

  std::vector<ax::mojom::Event> root_events;
  CollectEvents(contents, &root_events);

  // Changing the container's own name should fire kLiveRegionChanged.
  contents->GetViewAccessibility().SetName("Updated announcement");

  EXPECT_TRUE(HasEvent(root_events, ax::mojom::Event::kLiveRegionChanged));
}

// Descendant text changes (e.g. a child Label's SetText) should NOT fire
// kLiveRegionChanged. Only the container's own SetName fires the event.
TEST_F(ViewAccessibilityTest,
       DescendantTextChangeDoesNotFireLiveRegionChanged) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);
  auto* child = contents->AddChildView(std::make_unique<TestView>());
  auto* grandchild = child->AddChildView(std::make_unique<TestView>());

  std::vector<ax::mojom::Event> root_events;
  CollectEvents(contents, &root_events);
  std::vector<ax::mojom::Event> child_events;
  CollectEvents(child, &child_events);

  grandchild->GetViewAccessibility().SetRole(ax::mojom::Role::kStaticText);
  grandchild->GetViewAccessibility().SetName("Updated");

  // kLiveRegionChanged should NOT fire from a descendant text change.
  EXPECT_FALSE(HasEvent(root_events, ax::mojom::Event::kLiveRegionChanged));
  EXPECT_FALSE(HasEvent(child_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest, EmptyNameDoesNotFireLiveRegionChanged) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);
  contents->GetViewAccessibility().SetName("Initial");

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  contents->GetViewAccessibility().SetName(std::u16string());

  EXPECT_FALSE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest, LiveRegionChangedFiredOnNestedLiveRegionRoot) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);
  auto* child = contents->AddChildView(std::make_unique<TestView>());
  child->GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);
  child->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kAssertive);

  std::vector<ax::mojom::Event> outer_events;
  CollectEvents(contents, &outer_events);
  std::vector<ax::mojom::Event> inner_events;
  CollectEvents(child, &inner_events);

  // Changing the nested container's own name should fire on the inner root.
  child->GetViewAccessibility().SetName("Updated");

  EXPECT_TRUE(HasEvent(inner_events, ax::mojom::Event::kLiveRegionChanged));
  EXPECT_FALSE(HasEvent(outer_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest, VirtualChildAddedToLiveRegionFiresEvent) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  auto virtual_child = std::make_unique<AXVirtualView>();
  virtual_child->SetRole(ax::mojom::Role::kStaticText);
  virtual_child->SetName("Virtual text");
  contents->GetViewAccessibility().AddVirtualChildView(
      std::move(virtual_child));

  EXPECT_TRUE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest,
       VirtualChildRemovedFromLiveRegionNoEventWithDefaultRelevant) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);

  auto virtual_child = std::make_unique<AXVirtualView>();
  virtual_child->SetRole(ax::mojom::Role::kStaticText);
  virtual_child->SetName("Virtual text");
  AXVirtualView* virtual_child_ptr = virtual_child.get();
  contents->GetViewAccessibility().AddVirtualChildView(
      std::move(virtual_child));

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  contents->GetViewAccessibility().RemoveVirtualChildView(virtual_child_ptr);

  // Default relevant is "additions text", removals should NOT fire.
  EXPECT_FALSE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest, ContainerLiveStatusAndEventOnReparent) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  auto* live_container = contents->AddChildView(std::make_unique<TestView>());
  live_container->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite);
  auto* non_live = contents->AddChildView(std::make_unique<TestView>());
  auto* child = non_live->AddChildView(std::make_unique<TestView>());

  ExpectNotInLiveRegion(child);

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(live_container, &fired_events);

  // Reparent child into the live region container.
  live_container->AddChildView(child);

  ExpectLiveRegionDescendant(child, "polite", "additions text");

  // kLiveRegionChanged should fire (kAdditions is in default relevant).
  EXPECT_TRUE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest, SetLiveRegionContainerCustomRelevantAndAtomic) {
  auto live_view = std::make_unique<TestView>();

  live_view->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite,
      ViewAccessibility::kLiveRegionRelevantRemovals,
      /*atomic=*/true);

  ExpectLiveRegionContainer(live_view.get(), "polite", "removals",
                            /*atomic=*/true);
}

TEST_F(ViewAccessibilityTest, LiveRegionCustomRelevantRemovalsFiresOnRemoval) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite,
      ViewAccessibility::kLiveRegionRelevantRemovals);
  auto* child = contents->AddChildView(std::make_unique<TestView>());

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  // With relevant=kLiveRegionRelevantRemovals, removing a child SHOULD fire.
  auto removed = contents->RemoveChildViewT(child);

  EXPECT_TRUE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest,
       LiveRegionCustomRelevantRemovalsDoesNotFireOnAddition) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite,
      ViewAccessibility::kLiveRegionRelevantRemovals);

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  // With relevant=kLiveRegionRelevantRemovals, adding a child should NOT fire.
  contents->AddChildView(std::make_unique<TestView>());

  EXPECT_FALSE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest,
       LiveRegionCustomRelevantRemovalsDoesNotFireOnText) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite,
      ViewAccessibility::kLiveRegionRelevantRemovals);
  auto* child = contents->AddChildView(std::make_unique<TestView>());

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  // With relevant=kLiveRegionRelevantRemovals, changing text should NOT fire.
  child->GetViewAccessibility().SetRole(ax::mojom::Role::kStaticText);
  child->GetViewAccessibility().SetName("New name");

  EXPECT_FALSE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest, LiveRegionRelevantAllFiresOnAllTriggers) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kPolite,
      ViewAccessibility::kLiveRegionRelevantAll);

  // Test additions.
  {
    std::vector<ax::mojom::Event> fired_events;
    CollectEvents(contents, &fired_events);

    auto* child = contents->AddChildView(std::make_unique<TestView>());

    EXPECT_TRUE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));

    // Test text change on the container itself.
    fired_events.clear();
    contents->GetViewAccessibility().SetName("Updated");
    EXPECT_TRUE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));

    // Test removals.
    fired_events.clear();
    auto removed = contents->RemoveChildViewT(child);
    EXPECT_TRUE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
  }
}

TEST_F(ViewAccessibilityTest, LiveRegionOffDoesNotFireEvents) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());
  contents->GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);
  contents->GetViewAccessibility().SetLiveRegionContainer(
      ViewAccessibility::LiveRegionStatus::kOff);

  ExpectLiveRegionContainer(contents, "off", "additions text");

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  // Adding a child to an "off" live region should NOT fire.
  contents->AddChildView(std::make_unique<TestView>());
  EXPECT_FALSE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));

  // Changing the name should NOT fire either.
  fired_events.clear();
  contents->GetViewAccessibility().SetName("Updated");
  EXPECT_FALSE(HasEvent(fired_events, ax::mojom::Event::kLiveRegionChanged));
}

TEST_F(ViewAccessibilityTest, SetIsEnabled_FiresEnabledChangedEvent) {
  auto widget = CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* contents = widget->SetContentsView(std::make_unique<TestView>());

  std::vector<ax::mojom::Event> fired_events;
  CollectEvents(contents, &fired_events);

  contents->GetViewAccessibility().SetIsEnabled(false);
  EXPECT_TRUE(HasEvent(fired_events, ax::mojom::Event::kEnabledChanged));

  fired_events.clear();
  contents->GetViewAccessibility().SetIsEnabled(true);
  EXPECT_TRUE(HasEvent(fired_events, ax::mojom::Event::kEnabledChanged));

  // Setting the same value should not fire again.
  fired_events.clear();
  contents->GetViewAccessibility().SetIsEnabled(true);
  EXPECT_FALSE(HasEvent(fired_events, ax::mojom::Event::kEnabledChanged));
}

TEST_F(ViewAccessibilityTest, CompleteCacheInitializationLocksChildren) {
  class MutatingChildView : public View {
   public:
    void OnAccessibilityInitializing(ui::AXNodeData* data) override {
      if (parent()) {
        parent()->AddChildView(std::make_unique<View>());
      }
    }
  };

  auto parent = std::make_unique<View>();
  parent->AddChildView<View>(std::make_unique<MutatingChildView>());
  EXPECT_CHECK_DEATH_WITH(
      parent->GetViewAccessibility().CompleteCacheInitialization(),
      "Check failed: !iterating_.");
}

TEST_F(ViewAccessibilityTest, SetHasFocusableAncestorRecursiveLocksChildren) {
  auto parent = std::make_unique<View>();
  auto* child = parent->AddChildView(std::make_unique<View>());
  child->GetViewAccessibility().SetRole(ax::mojom::Role::kGenericContainer);
  auto subscription = child->GetViewAccessibility().AddStateChangedCallback(
      ax::mojom::State::kIgnored,
      base::BindRepeating(
          [](View* parent, ax::mojom::State state, bool is_enabled) {
            parent->AddChildView(std::make_unique<View>());
          },
          parent.get()));
  EXPECT_CHECK_DEATH_WITH(parent->SetFocusBehavior(View::FocusBehavior::ALWAYS),
                          "Check failed: !iterating_.");
}

}  // namespace views::test
