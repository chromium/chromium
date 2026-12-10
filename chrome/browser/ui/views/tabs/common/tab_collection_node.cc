// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"

#include <algorithm>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "chrome/browser/ui/views/tabs/common/pinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/common/root_tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/split_tab_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"

namespace {

template <typename HandleT>
auto* GetFromHandle(const tabs::TabCollectionNodeHandle& handle) {
  auto* ptr = std::get<HandleT>(handle).Get();
  CHECK(ptr);
  return ptr;
}

TabCollectionNode::Type GetTypeFromHandle(
    tabs::TabCollectionNodeHandle handle) {
  if (std::holds_alternative<tabs::TabCollectionHandle>(handle)) {
    switch (GetFromHandle<tabs::TabCollectionHandle>(handle)->type()) {
      case tabs::TabCollection::Type::TABSTRIP:
        return TabCollectionNode::Type::TABSTRIP;
      case tabs::TabCollection::Type::PINNED:
        return TabCollectionNode::Type::PINNED;
      case tabs::TabCollection::Type::UNPINNED:
        return TabCollectionNode::Type::UNPINNED;
      case tabs::TabCollection::Type::GROUP:
        return TabCollectionNode::Type::GROUP;
      case tabs::TabCollection::Type::SPLIT:
        return TabCollectionNode::Type::SPLIT;
    }
    NOTREACHED();
  }
  CHECK(std::get<tabs::TabHandle>(handle).Get());
  return TabCollectionNode::Type::TAB;
}

class CollectionTestViewImpl : public views::View {
 public:
  explicit CollectionTestViewImpl(TabCollectionNode* node) {
    node->set_add_child_to_node(
        base::BindRepeating<TabCollectionNode::CustomAddChildView>(
            &views::View::AddChildView, base::Unretained(this)));
  }
  ~CollectionTestViewImpl() override = default;
};

}  // anonymous namespace

// static
std::unique_ptr<views::View> TabCollectionNode::CreateViewForNode(
    TabCollectionNode* node_for_view) {
  switch (node_for_view->type()) {
    case Type::TABSTRIP:
      return std::make_unique<TabStripView>(
          static_cast<RootTabCollectionNode*>(node_for_view));
    case Type::PINNED:
      return std::make_unique<PinnedTabContainerView>(node_for_view);
    case Type::UNPINNED:
      return std::make_unique<UnpinnedTabContainerView>(node_for_view);
    case Type::SPLIT:
      return std::make_unique<SplitTabView>(node_for_view);
    case Type::GROUP:
      return std::make_unique<TabGroupView>(node_for_view);
    case Type::TAB:
      return std::make_unique<TabView>(node_for_view);
  }
  return std::make_unique<CollectionTestViewImpl>(node_for_view);
}

TabCollectionNode::TabCollectionNode(tabs::TabCollectionNodeHandle handle,
                                     TabStripOrientation orientation)
    : type_(GetTypeFromHandle(handle)),
      handle_(handle),
      orientation_(orientation) {}

TabCollectionNode::
    ~TabCollectionNode() {  // NOLINT(modernize-use-equals-default)
  on_will_destroy_callback_list_.Notify();
}

tabs::TabInterface* TabCollectionNode::GetTabInterface() {
  CHECK_EQ(type_, Type::TAB);
  return GetFromHandle<tabs::TabHandle>(handle_);
}

const tabs::TabInterface* TabCollectionNode::GetTabInterface() const {
  CHECK_EQ(type_, Type::TAB);
  return GetFromHandle<tabs::TabHandle>(handle_);
}

tabs::TabCollection* TabCollectionNode::GetTabCollection() {
  CHECK_NE(type_, Type::TAB);
  return GetFromHandle<tabs::TabCollectionHandle>(handle_);
}

const tabs::TabCollection* TabCollectionNode::GetTabCollection() const {
  CHECK_NE(type_, Type::TAB);
  return GetFromHandle<tabs::TabCollectionHandle>(handle_);
}

tabs::TabCollectionNodeHandle TabCollectionNode::GetHandle() const {
  return handle_;
}

std::unique_ptr<views::View> TabCollectionNode::Initialize() {
  std::unique_ptr<views::View> node_view = CreateAndSetView();
  if (type_ == Type::TAB) {
    return node_view;
  }

  const tabs::TabCollection* collection = GetTabCollection();
  for (const auto& child_data : collection->GetChildren()) {
    const tabs::TabCollectionNodeHandle child_handle = std::visit(
        [](const auto& child) -> tabs::TabCollectionNodeHandle {
          return child->GetHandle();
        },
        child_data);
    AddNewChild(GetPassKey(), child_handle, children_.size(),
                /*perform_initialization=*/true);
  }

  return node_view;
}

void TabCollectionNode::Deinitialize() {
  while (!children_.empty()) {
    RemoveChildNode(children_.end() - 1, RemoveChildReason::kClosed);
  }
}

bool TabCollectionNode::Contains(
    const tabs::TabCollectionNodeHandle& handle) const {
  return GetHandle() == handle ||
         std::ranges::any_of(children_, [&handle](const auto& child) {
           return child->Contains(handle);
         });
}

TabCollectionNode* TabCollectionNode::GetParentNodeForHandle(
    const tabs::TabCollectionNodeHandle& handle) {
  return const_cast<TabCollectionNode*>(
      std::as_const(*this).GetParentNodeForHandle(handle));
}

const TabCollectionNode* TabCollectionNode::GetParentNodeForHandle(
    const tabs::TabCollectionNodeHandle& handle) const {
  for (auto& child_node : children_) {
    if (child_node->GetHandle() == handle) {
      return this;
    }
  }

  for (auto& child_node : children_) {
    TabCollectionNode* parent = child_node->GetParentNodeForHandle(handle);
    if (parent) {
      return parent;
    }
  }

  return nullptr;
}

TabCollectionNode* TabCollectionNode::GetChildNodeOfType(const Type type) {
  if (type_ == type) {
    return this;
  }

  const auto it = std::ranges::find_if(
      children_, [type](const auto& child) { return child->type() == type; });
  return it != children_.end() ? it->get() : nullptr;
}

void TabCollectionNode::AddNewChild(
    base::PassKey<TabCollectionNode> pass_key,
    tabs::TabCollectionNodeHandle handle,
    size_t model_index,
    bool perform_initialization,
    base::OnceCallback<void(TabCollectionNode*)> on_node_created) {
  auto child_node = std::make_unique<TabCollectionNode>(handle, orientation_);
  auto* child_node_ptr = child_node.get();
  AddChildNode(std::move(child_node), model_index);

  std::unique_ptr<views::View> child_node_view;
  if (perform_initialization) {
    child_node_view = child_node_ptr->Initialize();
  } else {
    child_node_view = child_node_ptr->CreateAndSetView();
  }

  // Adding the view below may already look the new nodes up through the root,
  // e.g. TabView::AddedToWidget() resolves the tab's accessible name that way.
  std::move(on_node_created).Run(child_node_ptr);

  if (add_child_to_node_) {
    add_child_to_node_.Run(std::move(child_node_view));
  } else {
    node_view_->AddChildView(std::move(child_node_view));
  }

  EnsureFocusOrder(model_index);
}

void TabCollectionNode::RemoveChild(base::PassKey<TabCollectionNode> pass_key,
                                    const tabs::TabCollectionNodeHandle& handle,
                                    RemoveChildReason remove_reason) {
  for (auto it = children_.begin(); it != children_.end(); ++it) {
    if ((*it)->GetHandle() != handle) {
      continue;
    }

    RemoveChildNode(it, remove_reason);
    return;
  }

  // The node to remove should be a direct child of this.
  NOTREACHED();
}

void TabCollectionNode::MoveChild(base::PassKey<TabCollectionNode> pass_key,
                                  const tabs::TabCollectionNodeHandle& handle,
                                  int new_index) {
  auto it = std::find_if(
      children_.begin(), children_.end(),
      [&handle](const auto& node) { return node->GetHandle() == handle; });
  CHECK(it != children_.end());

  const size_t old_index = std::distance(children_.begin(), it);
  const size_t target_index = static_cast<size_t>(
      std::clamp(new_index, 0, static_cast<int>(children_.size() - 1)));

  if (old_index == target_index) {
    return;
  }

  if (old_index < target_index) {
    std::rotate(children_.begin() + old_index,
                children_.begin() + old_index + 1,
                children_.begin() + target_index + 1);
  } else {
    std::rotate(children_.begin() + target_index, children_.begin() + old_index,
                children_.begin() + old_index + 1);
  }

  node_view_->InvalidateLayout();

  EnsureFocusOrder(target_index);
}

// static
void TabCollectionNode::MoveChild(base::PassKey<TabCollectionNode> pass_key,
                                  const tabs::TabCollectionNodeHandle& handle,
                                  int new_index,
                                  TabCollectionNode* src_parent_node,
                                  TabCollectionNode* dst_parent_node) {
  for (auto it = src_parent_node->children_.begin();
       it != src_parent_node->children_.end(); ++it) {
    TabCollectionNode* child_node = it->get();
    if (child_node->GetHandle() != handle) {
      continue;
    }

    const gfx::Rect previous_bounds_in_screen =
        child_node->node_view_->GetBoundsInScreen();
    const bool was_focused = child_node->node_view_->HasFocus();

    // Remove the node from `src_parent_node->children_` before detaching the
    // view so that layout recalculations triggered during view removal do not
    // include the removed node.
    std::unique_ptr<TabCollectionNode> removed_node = std::move(*it);
    src_parent_node->children_.erase(it);

    std::unique_ptr<views::View> removed_view =
        src_parent_node->detach_child_from_node_
            ? src_parent_node->detach_child_from_node_.Run(
                  child_node->node_view_)
            : src_parent_node->node_view_->RemoveChildViewT(
                  child_node->node_view_);

    dst_parent_node->AddChildNode(std::move(removed_node), new_index);
    if (dst_parent_node->attach_child_to_node_) {
      dst_parent_node->attach_child_to_node_.Run(std::move(removed_view),
                                                 previous_bounds_in_screen);
    } else {
      dst_parent_node->node_view_->AddChildView(std::move(removed_view));
    }
    dst_parent_node->EnsureFocusOrder(new_index);
    if (was_focused) {
      if (auto* focus_manager = child_node->node_view_->GetFocusManager()) {
        focus_manager->SetFocusedViewWithReason(
            child_node->node_view_,
            views::FocusManager::FocusChangeReason::kFocusTraversal);
      }
    }
    return;
  }

  // The node to remove should be a direct child of src_parent_node.
  NOTREACHED();
}


std::unique_ptr<views::View> TabCollectionNode::CreateAndSetView() {
  auto node_view = CreateViewForNode(this);
  node_view_ = node_view.get();
  return node_view;
}

void TabCollectionNode::AddChildNode(
    std::unique_ptr<TabCollectionNode> child_node,
    size_t model_index) {
  child_node->SetController(tab_strip_controller_);
  children_.insert(children_.begin() + model_index, std::move(child_node));
}

void TabCollectionNode::RemoveChildNode(NodeChildren::iterator child_it,
                                        RemoveChildReason remove_reason) {
  TabCollectionNode* child_node = child_it->get();
  if (remove_reason == RemoveChildReason::kClosed) {
    child_node->Deinitialize();
  }

  views::View* node_view_to_remove = child_node->node_view_;

  // We must remove the TabCollectionNode from `children_` before destroying
  // the node itself to prevent potential UAF issues resulting from listeners
  // fired in its destructor. See crbug.com/491286738 for details.
  std::unique_ptr<TabCollectionNode> node_to_remove = std::move(*child_it);
  children_.erase(child_it);
  node_to_remove.reset();

  if (remove_child_from_node_ &&
      remove_reason != RemoveChildReason::kDetached) {
    remove_child_from_node_.Run(node_view_to_remove);
  } else {
    node_view_->RemoveChildViewT(node_view_to_remove);
  }
}

void TabCollectionNode::DeinitializeWithoutRemovingViews() {
  while (!children_.empty()) {
    children_.back()->DeinitializeWithoutRemovingViews();
    // Remove from `children_` before destroying the node to prevent UAF issues
    // from listeners fired in its destructor (see crbug.com/491286738).
    std::unique_ptr<TabCollectionNode> node_to_remove =
        std::move(children_.back());
    children_.pop_back();
    node_to_remove.reset();
  }
}

void TabCollectionNode::EnsureFocusOrder(size_t child_index) {
  if (type() == Type::TABSTRIP) {
    return;
  }

  if (child_index > 0) {
    children_[child_index]->node_view_->InsertAfterInFocusList(
        children_[child_index - 1]->node_view_);
  } else if (children_.size() > 1) {
    children_[child_index]->node_view_->InsertBeforeInFocusList(
        children_[1]->node_view_);
  }
}

base::CallbackListSubscription TabCollectionNode::RegisterWillDestroyCallback(
    base::OnceClosure callback) {
  return on_will_destroy_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription
TabCollectionNode::RegisterTabSelectionChangedCallback(
    base::RepeatingClosure callback) {
  return on_tab_selection_changed_callback_list_.Add(std::move(callback));
}

void TabCollectionNode::NotifyTabSelectionChanged() {
  on_tab_selection_changed_callback_list_.Notify();
}

void TabCollectionNode::UpdateAccessibleTabIndex(int pos_in_set, int set_size) {
  CHECK_EQ(type_, Type::TAB);
  if (!node_view_) {
    return;
  }
  if (ax_pos_in_set_ != pos_in_set) {
    ax_pos_in_set_ = pos_in_set;
    node_view_->GetViewAccessibility().SetPosInSet(pos_in_set);
  }
  if (ax_set_size_ != set_size) {
    ax_set_size_ = set_size;
    node_view_->GetViewAccessibility().SetSetSize(set_size);
  }
}

void TabCollectionNode::SetController(
    TabStripCollectionController* controller) {
  tab_strip_controller_ = controller;
  for (const auto& child : children_) {
    child->SetController(controller);
  }
}
