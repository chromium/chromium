// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/tree_view_example.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/menu/menu_model_adapter.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/tree/tree_view.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view_class_properties.h"

using l10n_util::GetStringUTF16;

namespace views::examples {

TreeViewExample::TreeViewExample()
    : model_(std::make_unique<ui::TreeModelNode>(
          GetStringUTF16(IDS_TREE_VIEW_ROOT_NODE_LABEL))) {}

TreeViewExample::~TreeViewExample() {
  if (tree_view_) {
    tree_view_->SetModel(nullptr);
    tree_view_->set_context_menu_controller(nullptr);
    tree_view_->SetController(nullptr);
  }
}

void TreeViewExample::CreateExampleView(View* container) {
  // Add some sample data.
  ui::TreeModelNode* colors_node =
      model_.Add(model_.GetRoot(),
                 std::make_unique<ui::TreeModelNode>(
                     GetStringUTF16(IDS_TREE_VIEW_COLOR_NODE_LABEL)),
                 0);
  model_.Add(colors_node,
             std::make_unique<ui::TreeModelNode>(
                 GetStringUTF16(IDS_TREE_VIEW_COLOR_RED_LABEL)),
             0);
  model_.Add(colors_node,
             std::make_unique<ui::TreeModelNode>(
                 GetStringUTF16(IDS_TREE_VIEW_COLOR_GREEN_LABEL)),
             1);
  model_.Add(colors_node,
             std::make_unique<ui::TreeModelNode>(
                 GetStringUTF16(IDS_TREE_VIEW_COLOR_BLUE_LABEL)),
             2);

  ui::TreeModelNode* sheep_node =
      model_.Add(model_.GetRoot(),
                 std::make_unique<ui::TreeModelNode>(
                     GetStringUTF16(IDS_TREE_VIEW_SHEEP_NODE_LABEL)),
                 0);
  model_.Add(sheep_node,
             std::make_unique<ui::TreeModelNode>(
                 GetStringUTF16(IDS_TREE_VIEW_SHEEP1_LABEL)),
             0);
  model_.Add(sheep_node,
             std::make_unique<ui::TreeModelNode>(
                 GetStringUTF16(IDS_TREE_VIEW_SHEEP2_LABEL)),
             1);

  // SetController() comes after SetModel(), so that the controller isn't
  // notified of the initial selection, before the buttons exist.
  std::unique_ptr<ScrollView> scroll_view =
      TreeView::CreateScrollViewWithTree(Builder<TreeView>()
                                             .CopyAddressTo(&tree_view_)
                                             .SetRootShown(false)
                                             .SetModel(&model_)
                                             .SetController(this)
                                             .Build());
  tree_view_->set_context_menu_controller(this);

  auto button = [this](int message_id, void (TreeViewExample::*method)(),
                       raw_ptr<LabelButton>* address) {
    return Builder<LabelButton>()
        .CopyAddressTo(address)
        .SetText(GetStringUTF16(message_id))
        .SetCallback(base::BindRepeating(method, base::Unretained(this)))
        .SetRequestFocusOnPress(true);
  };

  Builder<View>(container)
      .AddChild(CreateFillingExampleLayout().AddChildren(
          Builder<ScrollView>(std::move(scroll_view))
              .SetProperty(kBoxLayoutFlexKey, BoxLayoutFlexSpecification()),
          // Control buttons, laid out horizontally.
          Builder<BoxLayoutView>().AddChildren(
              button(IDS_TREE_VIEW_ADD_BUTTON_LABEL,
                     &TreeViewExample::AddNewNode, &add_),
              button(IDS_TREE_VIEW_REMOVE_BUTTON_LABEL,
                     &TreeViewExample::RemoveSelectedNode, &remove_),
              button(IDS_TREE_VIEW_CHANGE_TITLE_LABEL,
                     &TreeViewExample::SetSelectedNodeTitle, &change_title_))))
      .BuildChildren();
}

void TreeViewExample::AddNewNode() {
  ui::TreeModelNode* selected_node = tree_view_->GetSelectedNode();
  if (!selected_node) {
    selected_node = model_.GetRoot();
  }
  ui::TreeModelNode* new_node = model_.Add(
      selected_node,
      std::make_unique<ui::TreeModelNode>(selected_node->GetTitle()));
  tree_view_->SetSelectedNode(new_node);
}

void TreeViewExample::RemoveSelectedNode() {
  ui::TreeModelNode* selected_node = tree_view_->GetSelectedNode();
  CHECK(selected_node, base::NotFatalUntil::M163);
  CHECK_NE(model_.GetRoot(), selected_node, base::NotFatalUntil::M163);
  model_.Remove(selected_node);
}

void TreeViewExample::SetSelectedNodeTitle() {
  ui::TreeModelNode* selected_node = tree_view_->GetSelectedNode();
  CHECK(selected_node, base::NotFatalUntil::M163);
  model_.SetTitle(
      selected_node,
      selected_node->GetTitle() + GetStringUTF16(IDS_TREE_VIEW_NEW_NODE_LABEL));
}

bool TreeViewExample::IsCommandIdEnabled(int command_id) {
  return command_id != ID_REMOVE ||
         tree_view_->GetSelectedNode() != model_.GetRoot();
}

void TreeViewExample::OnTreeViewSelectionChanged(TreeView* tree_view) {
  ui::TreeModelNode* node = tree_view_->GetSelectedNode();
  if (node) {
    change_title_->SetEnabled(true);
    remove_->SetEnabled(node != model_.GetRoot());
  } else {
    change_title_->SetEnabled(false);
    remove_->SetEnabled(false);
  }
}

bool TreeViewExample::CanEdit(TreeView* tree_view, ui::TreeModelNode* node) {
  return true;
}

void TreeViewExample::ShowContextMenuForViewImpl(
    View* source,
    const gfx::Point& point,
    ui::mojom::MenuSourceType source_type) {
  context_menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  context_menu_model_->AddItem(ID_EDIT,
                               GetStringUTF16(IDS_TREE_VIEW_EDIT_BUTTON_LABEL));
  context_menu_model_->AddItem(
      ID_REMOVE, GetStringUTF16(IDS_TREE_VIEW_REMOVE_BUTTON_LABEL));
  context_menu_model_->AddItem(ID_ADD,
                               GetStringUTF16(IDS_TREE_VIEW_ADD_BUTTON_LABEL));
  context_menu_runner_ =
      std::make_unique<MenuRunner>(context_menu_model_.get(), 0);
  context_menu_runner_->RunMenuAt(source->GetWidget(), nullptr,
                                  gfx::Rect(point, gfx::Size()),
                                  MenuAnchorPosition::kTopLeft, source_type);
}

bool TreeViewExample::IsCommandIdChecked(int command_id) const {
  return false;
}

bool TreeViewExample::IsCommandIdEnabled(int command_id) const {
  return const_cast<TreeViewExample*>(this)->IsCommandIdEnabled(command_id);
}

void TreeViewExample::ExecuteCommand(int command_id, int event_flags) {
  ui::TreeModelNode* selected_node = tree_view_->GetSelectedNode();
  switch (command_id) {
    case ID_EDIT:
      tree_view_->StartEditing(selected_node);
      break;
    case ID_REMOVE:
      model_.Remove(selected_node);
      break;
    case ID_ADD:
      AddNewNode();
      break;
    default:
      NOTREACHED();
  }
}

}  // namespace views::examples
