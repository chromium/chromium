// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/tree/tree_view.h"

#include <stddef.h>

#include <algorithm>
#include <ranges>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/i18n/rtl.h"
#include "base/memory/ptr_util.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/native_theme/native_theme.h"
#include "ui/resources/grit/ui_resources.h"
#include "ui/views/accessibility/ax_virtual_view.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/border.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/prefix_selector.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/tree/tree_view_controller.h"
#include "ui/views/deprecated_layout_immediately_pass_key.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/widget/widget.h"

using ui::TreeModel;
using ui::TreeModelNode;

namespace views {

// Insets around the view.
static constexpr int kHorizontalInset = 2;
// Padding before/after the image.
static constexpr int kImagePadding = 4;
// Size of the arrow region.
static constexpr int kArrowRegionSize = 12;
// Padding around the text (on each side).
static constexpr int kTextVerticalPadding = 3;
static constexpr int kTextHorizontalPadding = 2;
// Padding between the auxiliary text and the end of the line, handles RTL.
static constexpr int kAuxiliaryTextLineEndPadding = 5;
// How much children are indented from their parent.
static constexpr int kIndent = 20;

// The horizontal padding (10 pixels) of the Textfield is retrieved via
// DISTANCE_TEXTFIELD_HORIZONTAL_TEXT_PADDING. This value is excessively large
// when used in the tree view, resulting in layout overlap between the icon and
// the Textfield. To resolve this overlap issue while ensuring the text inside
// the Textfield remains fully aligned with the line text before editing, we
// reduce the horizontal padding of the Textfield by 5 pixels and shift the
// entire Textfield 5 pixels to the right.
// See https://crbug.com/360815370
static constexpr int kEditorHorizontalExtraInsets = -5;

namespace {

void PaintRowIcon(gfx::Canvas* canvas,
                  const gfx::ImageSkia& icon,
                  int x,
                  const gfx::Rect& rect) {
  canvas->DrawImageInt(icon, rect.x() + x,
                       rect.y() + (rect.height() - icon.height()) / 2);
}

bool EventIsDoubleTapOrClick(const ui::LocatedEvent& event) {
  if (event.type() == ui::EventType::kGestureTap) {
    return event.AsGestureEvent()->details().tap_count() == 2;
  }
  return !!(event.flags() & ui::EF_IS_DOUBLE_CLICK);
}

int GetSpaceThicknessForFocusRing() {
  static const int kSpaceThicknessForFocusRing =
      FocusRing::kDefaultHaloThickness - FocusRing::kDefaultHaloInset;
  return kSpaceThicknessForFocusRing;
}

}  // namespace

class TreeView::InternalNode {
 public:
  using Children = std::vector<std::unique_ptr<InternalNode>>;

  InternalNode();

  InternalNode(const InternalNode&) = delete;
  InternalNode& operator=(const InternalNode&) = delete;

  ~InternalNode();

  void Reset(ui::TreeModelNode* node);

  InternalNode* Add(std::unique_ptr<InternalNode> node, size_t index);
  InternalNode* Add(std::unique_ptr<InternalNode> node);

  void Remove(size_t index);

  void RemoveAllChildren();

  const InternalNode* parent() const { return parent_; }
  InternalNode* parent() { return parent_; }

  const Children& children() const { return children_; }

  std::optional<size_t> GetIndexOf(const InternalNode* node) const;

  bool HasAncestor(const InternalNode* ancestor) const;

  ui::TreeModelNode* model_node() { return model_node_; }

  void set_accessibility_view(AXVirtualView* accessibility_view) {
    accessibility_view_ = accessibility_view;
  }
  AXVirtualView* accessibility_view() const { return accessibility_view_; }

  void set_is_expanded(bool expanded);
  bool is_expanded() const { return is_expanded_; }
  void SetAccessibleIsExpanded(bool expanded);

  void set_loaded_children(bool value) { loaded_children_ = value; }
  bool loaded_children() const { return loaded_children_; }

  void set_text_width(int width) { text_width_ = width; }
  int text_width() const { return text_width_; }

  size_t NumExpandedNodes() const;

  void UpdateAccessibleName();

  int GetMaxWidth(TreeView* tree, int indent, int depth);

  std::string AsString() const;

 private:
  raw_ptr<InternalNode> parent_ = nullptr;

  Children children_;

  raw_ptr<ui::TreeModelNode> model_node_ = nullptr;

  raw_ptr<AXVirtualView> accessibility_view_ = nullptr;

  bool loaded_children_ = false;

  bool is_expanded_ = false;

  int text_width_ = 0;
};

TreeView::TreeView()
    : root_(std::make_unique<InternalNode>()),
      row_height_(font_list_.GetHeight() + kTextVerticalPadding * 2),
      drawing_provider_(std::make_unique<TreeViewDrawingProvider>()) {
  // Always focusable, even on Mac (consistent with NSOutlineView).
  SetFocusBehavior(FocusBehavior::ALWAYS);

  folder_icon_ = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled()
          ? vector_icons::kFolderFlippableIcon
          : vector_icons::kFolderChromeRefreshOldIcon,
      ui::kColorIcon);

  text_offset_ = folder_icon_.Size().width() + kImagePadding + kImagePadding +
                 kArrowRegionSize;

  SetInitialAccessibilityAttributes();
}

TreeView::~TreeView() {
  if (GetInputMethod() && selector_.get()) {
    // TreeView should have been blurred before destroy.
    CHECK(selector_.get() != GetInputMethod()->GetTextInputClient(),
          base::NotFatalUntil::M163);
  }
}

// static
std::unique_ptr<ScrollView> TreeView::CreateScrollViewWithTree(
    std::unique_ptr<TreeView> tree) {
  auto scroll_view = ScrollView::CreateScrollViewWithBorder();
  scroll_view->SetContents(std::move(tree));
  return scroll_view;
}

void TreeView::SetModel(TreeModel* model) {
  if (model == model_) {
    return;
  }

  tree_model_observation_.Reset();

  CancelEdit();

  model_ = model;
  selected_node_ = nullptr;
  active_node_ = nullptr;
  root_->Reset(nullptr);
  root_->RemoveAllChildren();
  GetViewAccessibility().RemoveAllVirtualChildViews();

  if (model_) {
    tree_model_observation_.Observe(model_);

    ConfigureInternalNode(model_->GetRoot(), root_.get());
    std::unique_ptr<AXVirtualView> ax_root_view =
        CreateAndSetAccessibilityView(root_.get());
    GetViewAccessibility().AddVirtualChildView(std::move(ax_root_view));
    LoadChildren(root_.get());
    root_->set_is_expanded(true);
    UpdateAccessiblePositionalPropertiesForNodeAndChildren(root_.get());

    if (root_shown_) {
      SetSelectedNode(root_->model_node());
    } else if (!root_->children().empty()) {
      SetSelectedNode(root_->children().front().get()->model_node());
    }
  }

  DrawnNodesChanged();
}

void TreeView::SetEditable(bool editable) {
  if (editable == editable_) {
    return;
  }
  editable_ = editable;
  CancelEdit();
}

void TreeView::StartEditing(TreeModelNode* node) {
  CHECK(node, base::NotFatalUntil::M163);
  // Cancel the current edit.
  CancelEdit();
  // Make sure all ancestors are expanded.
  if (node->parent()) {
    Expand(node->parent());
  }
  // Select the node, else if the user commits the edit the selection reverts.
  SetSelectedNode(node);
  if (GetSelectedNode() != node) {
    return;  // Selection failed for some reason, don't start editing.
  }
  CHECK(!editing_, base::NotFatalUntil::M163);
  editing_ = true;
  if (!editor_) {
    editor_ = new Textfield;
    // Add the editor immediately as GetPreferredSize returns the wrong thing if
    // not parented.
    AddChildViewRaw(editor_.get());
    editor_->SetFontList(font_list_);
    empty_editor_size_ = editor_->GetPreferredSize({});
    editor_->set_controller(this);
    editor_->SetExtraInsets(gfx::Insets::VH(0, kEditorHorizontalExtraInsets));
  }
  editor_->SetText(selected_node_->model_node()->GetTitle());
  // TODO(crbug.com/40853810): Investigate whether accessible name should stay
  // in sync during editing.
  editor_->GetViewAccessibility().SetName(
      std::u16string(selected_node_->model_node()->GetAccessibleTitle()));
  LayoutEditor();
  editor_->SetVisible(true);
  SchedulePaintForNode(selected_node_);
  editor_->RequestFocus();
  editor_->SelectAll(false);

  // Listen for focus changes so that we can cancel editing.
  if (FocusManager* focus_manager = GetFocusManager()) {
    focus_manager_observation_.Observe(focus_manager);
  }

  // Accelerators to commit/cancel edit.
  AddAccelerator(ui::Accelerator(ui::VKEY_RETURN, ui::EF_NONE));
  AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
}

void TreeView::CancelEdit() {
  if (!editing_) {
    return;
  }

  // WARNING: don't touch |selected_node_|, it may be bogus.

  editing_ = false;
  focus_manager_observation_.Reset();
  editor_->SetVisible(false);
  SchedulePaint();

  RemoveAccelerator(ui::Accelerator(ui::VKEY_RETURN, ui::EF_NONE));
  RemoveAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
}

void TreeView::CommitEdit() {
  if (!editing_) {
    return;
  }

  CHECK(selected_node_, base::NotFatalUntil::M163);
  const bool editor_has_focus = editor_->HasFocus();
  model_->SetTitle(GetSelectedNode(), std::u16string(editor_->GetText()));
  editor_->GetViewAccessibility().SetName(
      std::u16string(GetSelectedNode()->GetAccessibleTitle()));
  selected_node_->UpdateAccessibleName();
  CancelEdit();
  if (editor_has_focus) {
    RequestFocus();
  }
}

TreeModelNode* TreeView::GetEditingNode() {
  return editing_ ? selected_node_->model_node() : nullptr;
}

void TreeView::SetSelectedNode(TreeModelNode* model_node) {
  UpdateSelection(model_node, SelectionType::kActiveAndSelected);
}

const TreeModelNode* TreeView::GetSelectedNode() const {
  return selected_node_ ? selected_node_->model_node() : nullptr;
}

void TreeView::SetActiveNode(TreeModelNode* model_node) {
  UpdateSelection(model_node, SelectionType::kActive);
}

const TreeModelNode* TreeView::GetActiveNode() const {
  return active_node_ ? active_node_->model_node() : nullptr;
}

void TreeView::Collapse(ui::TreeModelNode* model_node) {
  // Don't collapse the root if the root isn't shown, otherwise nothing is
  // displayed.
  if (model_node == root_->model_node() && !root_shown_) {
    return;
  }
  InternalNode* node = GetInternalNodeForModelNode(
      model_node, CreateType::kDontCreateIfNotLoaded);
  if (!node) {
    return;
  }
  bool was_expanded = IsExpanded(model_node);
  if (node->is_expanded()) {
    if (selected_node_ && selected_node_->HasAncestor(node)) {
      UpdateSelection(model_node, SelectionType::kActiveAndSelected);
    } else if (active_node_ && active_node_->HasAncestor(node)) {
      UpdateSelection(model_node, SelectionType::kActive);
    }
    node->set_is_expanded(false);
    UpdateAccessiblePositionalPropertiesForNodeAndChildren(node);
  }
  if (was_expanded) {
    DrawnNodesChanged();
    AXVirtualView* ax_view = node->accessibility_view();
    if (ax_view) {
      ax_view->NotifyEvent(ax::mojom::Event::kRowCollapsed, true);
    }
    NotifyAccessibilityEventDeprecated(ax::mojom::Event::kRowCountChanged,
                                       true);
  }
}

void TreeView::Expand(TreeModelNode* node) {
  if (ExpandImpl(node)) {
    DrawnNodesChanged();
    InternalNode* internal_node =
        GetInternalNodeForModelNode(node, CreateType::kDontCreateIfNotLoaded);
    AXVirtualView* ax_view =
        internal_node ? internal_node->accessibility_view() : nullptr;
    if (ax_view) {
      ax_view->NotifyEvent(ax::mojom::Event::kRowExpanded, true);
    }
    NotifyAccessibilityEventDeprecated(ax::mojom::Event::kRowCountChanged,
                                       true);
  }
  // TODO(sky): need to support auto_expand_children_.
}

void TreeView::ExpandAll(TreeModelNode* node) {
  CHECK(node, base::NotFatalUntil::M163);
  // Expand the node.
  bool expanded_at_least_one = ExpandImpl(node);
  // And recursively expand all the children.
  for (const auto& child : std::views::reverse(node->children())) {
    if (ExpandImpl(child.get())) {
      expanded_at_least_one = true;
    }
  }
  if (expanded_at_least_one) {
    DrawnNodesChanged();
    InternalNode* internal_node =
        GetInternalNodeForModelNode(node, CreateType::kDontCreateIfNotLoaded);
    AXVirtualView* ax_view =
        internal_node ? internal_node->accessibility_view() : nullptr;
    if (ax_view) {
      ax_view->NotifyEvent(ax::mojom::Event::kRowExpanded, true);
    }
    NotifyAccessibilityEventDeprecated(ax::mojom::Event::kRowCountChanged,
                                       true);
  }
}

bool TreeView::IsExpanded(TreeModelNode* model_node) {
  if (!model_node) {
    // NULL check primarily for convenience for uses in this class so don't have
    // to add NULL checks every where we look up the parent.
    return true;
  }
  InternalNode* node = GetInternalNodeForModelNode(
      model_node, CreateType::kDontCreateIfNotLoaded);
  if (!node) {
    return false;
  }

  while (node) {
    if (!node->is_expanded()) {
      return false;
    }
    node = node->parent();
  }
  return true;
}

void TreeView::SetRootShown(bool root_shown) {
  if (root_shown_ == root_shown) {
    return;
  }
  root_shown_ = root_shown;
  if (!root_shown_ &&
      (selected_node_ == root_.get() || active_node_ == root_.get())) {
    const auto& children = root_->model_node()->children();
    TreeModelNode* first_child =
        children.empty() ? nullptr : children.front().get();
    if (selected_node_ == root_.get()) {
      UpdateSelection(first_child, SelectionType::kActiveAndSelected);
    } else if (active_node_ == root_.get()) {
      UpdateSelection(first_child, SelectionType::kActive);
    }
  }

  UpdateAccessiblePositionalPropertiesForNodeAndChildren(root_.get());
  DrawnNodesChanged();
}

ui::TreeModelNode* TreeView::GetNodeForRow(int row) {
  int depth = 0;
  InternalNode* node = GetNodeByRow(row, &depth);
  return node ? node->model_node() : nullptr;
}

int TreeView::GetRowForNode(ui::TreeModelNode* node) {
  InternalNode* internal_node =
      GetInternalNodeForModelNode(node, CreateType::kDontCreateIfNotLoaded);
  if (!internal_node) {
    return -1;
  }
  int depth = 0;
  return GetRowForInternalNode(internal_node, &depth);
}

void TreeView::SetDrawingProvider(
    std::unique_ptr<TreeViewDrawingProvider> provider) {
  drawing_provider_ = std::move(provider);
}

void TreeView::SetInitialAccessibilityAttributes() {
  GetViewAccessibility().SetRole(ax::mojom::Role::kTree);
  GetViewAccessibility().SetIsVertical(true);
  GetViewAccessibility().SetReadOnly(true);
  GetViewAccessibility().SetDefaultActionVerb(
      ax::mojom::DefaultActionVerb::kActivate);
  GetViewAccessibility().SetName(
      std::string(), ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
}

void TreeView::Layout(PassKey) {
  int width = preferred_size_.width();
  int height = preferred_size_.height();
  if (parent()) {
    width = std::max(parent()->width(), width);
    height = std::max(parent()->height(), height);
  }
  SetBounds(x(), y(), width, height);
  LayoutEditor();
}

gfx::Size TreeView::CalculatePreferredSize(
    const SizeBounds& /*available_size*/) const {
  return preferred_size_;
}

bool TreeView::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if (accelerator.key_code() == ui::VKEY_RETURN) {
    CommitEdit();
  } else {
    CHECK_EQ(ui::VKEY_ESCAPE, accelerator.key_code(),
             base::NotFatalUntil::M163);
    CancelEdit();
    RequestFocus();
  }
  return true;
}

bool TreeView::OnMousePressed(const ui::MouseEvent& event) {
  return OnClickOrTap(event);
}

void TreeView::OnGestureEvent(ui::GestureEvent* event) {
  if (event->type() == ui::EventType::kGestureTap) {
    if (OnClickOrTap(*event)) {
      event->SetHandled();
    }
  }
}

void TreeView::ShowContextMenu(const gfx::Point& p,
                               ui::mojom::MenuSourceType source_type) {
  if (!model_) {
    return;
  }
  if (source_type == ui::mojom::MenuSourceType::kMouse) {
    // Only invoke View's implementation (which notifies the
    // ContextMenuController) if over a node.
    gfx::Point local_point(p);
    ConvertPointFromScreen(this, &local_point);
    if (!GetNodeAtPoint(local_point)) {
      return;
    }
  }
  View::ShowContextMenu(p, source_type);
}

bool TreeView::HandleAccessibleAction(const ui::AXActionData& action_data) {
  if (!model_) {
    return false;
  }

  AXVirtualView* ax_view = AXVirtualView::GetFromId(action_data.target_node_id);
  InternalNode* node =
      ax_view ? GetInternalNodeForVirtualView(ax_view) : nullptr;
  if (!node) {
    switch (action_data.action) {
      case ax::mojom::Action::kFocus:
        if (active_node_) {
          return false;
        }
        if (!HasFocus()) {
          RequestFocus();
        }
        return true;
      case ax::mojom::Action::kBlur:
      case ax::mojom::Action::kScrollToMakeVisible:
        return View::HandleAccessibleAction(action_data);
      default:
        return false;
    }
  }

  switch (action_data.action) {
    case ax::mojom::Action::kDoDefault:
      SetSelectedNode(node->model_node());
      if (!HasFocus()) {
        RequestFocus();
      }
      if (IsExpanded(node->model_node())) {
        Collapse(node->model_node());
      } else {
        Expand(node->model_node());
      }
      break;

    case ax::mojom::Action::kFocus:
      SetSelectedNode(node->model_node());
      if (!HasFocus()) {
        RequestFocus();
      }
      break;

    case ax::mojom::Action::kScrollToMakeVisible:
      // GetForegroundBoundsForNode() returns RTL-flipped coordinates for paint.
      // Un-flip before passing to ScrollRectToVisible(), which uses layout
      // coordinates.
      ScrollRectToVisible(GetMirroredRect(GetForegroundBoundsForNode(node)));
      break;

    case ax::mojom::Action::kShowContextMenu:
      SetSelectedNode(node->model_node());
      if (!HasFocus()) {
        RequestFocus();
      }
      ShowContextMenu(GetBoundsInScreen().CenterPoint(),
                      ui::mojom::MenuSourceType::kKeyboard);
      break;

    default:
      return false;
  }

  return true;
}

void TreeView::TreeNodeAdded(TreeModel* model,
                             TreeModelNode* parent,
                             size_t index) {
  InternalNode* parent_node =
      GetInternalNodeForModelNode(parent, CreateType::kDontCreateIfNotLoaded);
  if (!parent_node || !parent_node->loaded_children()) {
    return;
  }

  auto child = std::make_unique<InternalNode>();
  ConfigureInternalNode(parent->children()[index].get(), child.get());
  std::unique_ptr<AXVirtualView> ax_view =
      CreateAndSetAccessibilityView(child.get());
  UpdateAccessiblePositionalProperties(child.get());
  parent_node->Add(std::move(child), index);
  CHECK_LE(index, parent_node->accessibility_view()->GetChildCount(),
           base::NotFatalUntil::M163);
  parent_node->accessibility_view()->AddChildViewAt(std::move(ax_view), index);

  // Adding a node may change positional properties of its existing siblings,
  // like the set size and position in set.
  for (auto& sibling : parent_node->children()) {
    UpdateAccessiblePositionalProperties(sibling.get());
  }

  if (IsExpanded(parent)) {
    NotifyAccessibilityEventDeprecated(ax::mojom::Event::kRowCountChanged,
                                       true);
    DrawnNodesChanged();
  }
}

void TreeView::TreeNodeRemoved(TreeModel* model,
                               TreeModelNode* parent,
                               size_t index) {
  InternalNode* parent_node =
      GetInternalNodeForModelNode(parent, CreateType::kDontCreateIfNotLoaded);

  if (!parent_node || !parent_node->loaded_children()) {
    return;
  }

  bool reset_selected_node = false;
  bool reset_active_node = false;
  InternalNode* child_removing = parent_node->children()[index].get();
  if (selected_node_ && selected_node_->HasAncestor(child_removing)) {
    selected_node_ = nullptr;
    reset_selected_node = true;
  }
  if (active_node_ && active_node_->HasAncestor(child_removing)) {
    active_node_ = nullptr;
    reset_active_node = true;
  }

  CHECK(parent_node->accessibility_view()->Contains(
            child_removing->accessibility_view()),
        base::NotFatalUntil::M163);
  {
    AXVirtualView* view_to_remove = child_removing->accessibility_view();
    child_removing = nullptr;
    parent_node->Remove(index);
    parent_node->accessibility_view()->RemoveChildView(view_to_remove);
  }

  // Removing a node may change positional properties of its existing siblings,
  // like the set size and position in set.
  for (auto& sibling : parent_node->children()) {
    UpdateAccessiblePositionalProperties(sibling.get());
  }

  if (reset_selected_node || reset_active_node) {
    // Replace invalidated states with the nearest valid node.
    const auto& children = parent->children();
    TreeModelNode* nearest_node = nullptr;
    if (!children.empty()) {
      nearest_node = children[std::min(index, children.size() - 1)].get();
    } else if (parent != root_->model_node() || root_shown_) {
      nearest_node = parent;
    }
    if (reset_selected_node) {
      UpdateSelection(nearest_node, SelectionType::kActiveAndSelected);
    } else if (reset_active_node) {
      UpdateSelection(nearest_node, SelectionType::kActive);
    }
  }

  if (IsExpanded(parent)) {
    NotifyAccessibilityEventDeprecated(ax::mojom::Event::kRowCountChanged,
                                       true);
    DrawnNodesChanged();
  }
}

void TreeView::TreeNodeChanged(TreeModel* model, TreeModelNode* model_node) {
  InternalNode* node = GetInternalNodeForModelNode(
      model_node, CreateType::kDontCreateIfNotLoaded);
  if (!node) {
    return;
  }
  int old_width = node->text_width();
  UpdateNodeTextWidth(node);
  if (old_width != node->text_width() &&
      ((node == root_.get() && root_shown_) ||
       (node != root_.get() && IsExpanded(node->parent()->model_node())))) {
    node->accessibility_view()->NotifyEvent(ax::mojom::Event::kLocationChanged,
                                            true);
    DrawnNodesChanged();
  }

  node->UpdateAccessibleName();
}

void TreeView::ContentsChanged(Textfield* sender,
                               const std::u16string& new_contents) {}

bool TreeView::HandleKeyEvent(Textfield* sender,
                              const ui::KeyEvent& key_event) {
  if (key_event.type() != ui::EventType::kKeyPressed) {
    return false;
  }

  switch (key_event.key_code()) {
    case ui::VKEY_RETURN:
      CommitEdit();
      return true;

    case ui::VKEY_ESCAPE:
      CancelEdit();
      RequestFocus();
      return true;

    default:
      return false;
  }
}

void TreeView::OnWillChangeFocus(View* focused_before, View* focused_now) {}

void TreeView::OnDidChangeFocus(View* focused_before, View* focused_now) {
  CommitEdit();
}

size_t TreeView::GetRowCount() {
  size_t row_count = root_->NumExpandedNodes();
  if (!root_shown_) {
    row_count--;
  }
  return row_count;
}

std::optional<size_t> TreeView::GetSelectedRow() {
  // Type-ahead searches should be relative to the active node, so return the
  // row of the active node for |PrefixSelector|.
  ui::TreeModelNode* model_node = GetActiveNode();
  if (!model_node) {
    return std::nullopt;
  }
  const int row = GetRowForNode(model_node);
  return (row == -1) ? std::nullopt
                     : std::make_optional(static_cast<size_t>(row));
}

void TreeView::SetSelectedRow(std::optional<size_t> row) {
  // Type-ahead manipulates selection because active node is synced to selected
  // node, so call SetSelectedNode() instead of SetActiveNode().
  // TODO(crbug.com/40691087): Decouple active node from selected node by adding
  // new keyboard affordances.
  SetSelectedNode(
      GetNodeForRow(row.has_value() ? static_cast<int>(row.value()) : -1));
}

std::u16string TreeView::GetTextForRow(size_t row) {
  return std::u16string(GetNodeForRow(static_cast<int>(row))->GetTitle());
}

gfx::Point TreeView::GetKeyboardContextMenuLocation() {
  gfx::Rect vis_bounds(GetVisibleBounds());
  int x = 0;
  int y = 0;
  if (active_node_) {
    gfx::Rect node_bounds(GetForegroundBoundsForNode(active_node_));
    if (node_bounds.Intersects(vis_bounds)) {
      node_bounds.Intersect(vis_bounds);
    }
    gfx::Point menu_point(node_bounds.CenterPoint());
    x = std::clamp(menu_point.x(), vis_bounds.x(), vis_bounds.right());
    y = std::clamp(menu_point.y(), vis_bounds.y(), vis_bounds.bottom());
  }
  gfx::Point screen_loc(x, y);
  if (base::i18n::IsRTL()) {
    screen_loc.set_x(vis_bounds.width() - screen_loc.x());
  }
  ConvertPointToScreen(this, &screen_loc);
  return screen_loc;
}

bool TreeView::OnKeyPressed(const ui::KeyEvent& event) {
  if (!HasFocus()) {
    return false;
  }

  switch (event.key_code()) {
    case ui::VKEY_F2:
      if (!editing_) {
        TreeModelNode* active_node = GetActiveNode();
        if (active_node &&
            (!controller_ || controller_->CanEdit(this, active_node))) {
          StartEditing(active_node);
        }
      }
      return true;

    case ui::VKEY_UP:
    case ui::VKEY_DOWN:
      IncrementSelection(event.key_code() == ui::VKEY_UP
                             ? IncrementType::kPrevious
                             : IncrementType::kNext);
      return true;

    case ui::VKEY_LEFT:
      if (base::i18n::IsRTL()) {
        ExpandOrSelectChild();
      } else {
        CollapseOrSelectParent();
      }
      return true;

    case ui::VKEY_RIGHT:
      if (base::i18n::IsRTL()) {
        CollapseOrSelectParent();
      } else {
        ExpandOrSelectChild();
      }
      return true;

    default:
      break;
  }
  return false;
}

void TreeView::OnPaint(gfx::Canvas* canvas) {
  // Don't invoke View::OnPaint so that we can render our own focus border.
  canvas->DrawColor(GetColorProvider()->GetColor(ui::kColorTreeBackground));

  int min_y, max_y;
  {
    SkRect sk_clip_rect;
    if (canvas->sk_canvas()->getLocalClipBounds(&sk_clip_rect)) {
      // Pixels partially inside the clip rect should be included.
      gfx::Rect clip_rect =
          gfx::ToEnclosingRect(gfx::SkRectToRectF(sk_clip_rect));
      min_y = clip_rect.y();
      max_y = clip_rect.bottom();
    } else {
      gfx::Rect vis_bounds = GetVisibleBounds();
      min_y = vis_bounds.y();
      max_y = vis_bounds.bottom();
    }
  }

  int min_row = std::max(0, min_y / row_height_);
  int max_row = max_y / row_height_;
  if (max_y % row_height_ != 0) {
    max_row++;
  }
  int current_row = root_row();
  PaintRows(canvas, min_row, max_row, root_.get(), root_depth(), &current_row);
}

void TreeView::OnFocus() {
  if (GetInputMethod()) {
    GetInputMethod()->SetFocusedTextInputClient(GetPrefixSelector());
  }
  View::OnFocus();
  SchedulePaintForNode(selected_node_);

  // Notify the InputMethod so that it knows to query the TextInputClient.
  if (GetInputMethod()) {
    GetInputMethod()->OnCaretBoundsChanged(GetPrefixSelector());
  }

  SetHasFocusIndicator(true);
}

void TreeView::OnBlur() {
  if (GetInputMethod()) {
    GetInputMethod()->DetachTextInputClient(GetPrefixSelector());
  }
  SchedulePaintForNode(selected_node_);
  if (selector_) {
    selector_->OnViewBlur();
  }
  SetHasFocusIndicator(false);
}

void TreeView::UpdateSelection(TreeModelNode* model_node,
                               SelectionType selection_type) {
  CancelEdit();
  if (model_node && model_node->parent()) {
    Expand(model_node->parent());
  }
  if (model_node && model_node == root_->model_node() && !root_shown_) {
    return;  // Ignore requests for the root when not shown.
  }
  InternalNode* node = model_node
                           ? GetInternalNodeForModelNode(
                                 model_node, CreateType::kCreateIfNotLoaded)
                           : nullptr;

  // Force update if old value was nullptr to handle case of TreeNodesRemoved
  // explicitly resetting selected_node_ or active_node_ before invoking this.
  bool active_changed = (!active_node_ || active_node_ != node);
  bool selection_changed =
      (selection_type == SelectionType::kActiveAndSelected &&
       (!selected_node_ || selected_node_ != node));

  // Update tree view states to new values.
  if (active_changed) {
    active_node_ = node;
  }

  if (active_changed && node) {
    // GetForegroundBoundsForNode() returns RTL-flipped coordinates for paint.
    // Un-flip before passing to ScrollRectToVisible(), which uses layout
    // coordinates.
    // TODO(crbug.com/40204541): We should not be doing synchronous layout here
    // but instead we should call into this asynchronously after the Views
    // tree has processed a layout pass which happens asynchronously.
    if (auto* widget = GetWidget()) {
      widget->LayoutRootViewIfNecessary();
    }
    ScrollRectToVisible(GetMirroredRect(GetForegroundBoundsForNode(node)));
  }

  // Notify assistive technologies of state changes.
  if (active_changed) {
    // Update |ViewAccessibility| so that focus lands directly on this node when
    // |FocusManager| gives focus to the tree view. This update also fires an
    // accessible focus event.
    if (node && node->accessibility_view()) {
      GetViewAccessibility().SetActiveDescendant(*node->accessibility_view());
    } else {
      GetViewAccessibility().ClearActiveDescendant();
    }
  }

  if (selection_changed) {
    SchedulePaintForNode(selected_node_);
    SetAccessibleSelectionForNode(selected_node_, false);
    selected_node_ = node;
    SetAccessibleSelectionForNode(selected_node_, true);
    SchedulePaintForNode(selected_node_);
    AXVirtualView* ax_selected_view =
        node ? node->accessibility_view() : nullptr;
    if (!ax_selected_view) {
      NotifyAccessibilityEventDeprecated(ax::mojom::Event::kSelection, true);
    }
  }

  // Notify controller of state changes.
  if (selection_changed && controller_) {
    controller_->OnTreeViewSelectionChanged(this);
  }
}

bool TreeView::OnClickOrTap(const ui::LocatedEvent& event) {
  CommitEdit();

  InternalNode* node = GetNodeAtPoint(event.location());
  if (node) {
    bool hits_arrow = IsPointInExpandControl(node, event.location());
    if (!hits_arrow) {
      SetSelectedNode(node->model_node());
    }

    if (hits_arrow || EventIsDoubleTapOrClick(event)) {
      if (node->is_expanded()) {
        Collapse(node->model_node());
      } else {
        Expand(node->model_node());
      }
    }
  }

  if (!HasFocus()) {
    RequestFocus();
  }
  return true;
}

void TreeView::LoadChildren(InternalNode* node) {
  CHECK(node->children().empty(), base::NotFatalUntil::M163);
  CHECK(!node->loaded_children(), base::NotFatalUntil::M163);
  node->set_loaded_children(true);
  for (const auto& model_child : node->model_node()->children()) {
    std::unique_ptr<InternalNode> child = std::make_unique<InternalNode>();
    ConfigureInternalNode(model_child.get(), child.get());
    std::unique_ptr<AXVirtualView> ax_view =
        CreateAndSetAccessibilityView(child.get());
    auto* added_node = node->Add(std::move(child));
    node->accessibility_view()->AddChildView(std::move(ax_view));
    UpdateAccessiblePositionalProperties(added_node);
  }
}

void TreeView::UpdateAccessiblePositionalProperties(InternalNode* node) {
  if (!node || !node->accessibility_view()) {
    return;
  }

  AXVirtualView* accessibility_view = node->accessibility_view();

  int row = -1;

  if (IsRoot(node)) {
    const int depth = root_depth();
    if (depth >= 0) {
      row = 1;
      accessibility_view->SetHierarchicalLevel(int32_t{depth + 1});
      accessibility_view->SetPosInSet(1);
      accessibility_view->SetSetSize(1);
    }
  } else {
    if (!node->parent()) {
      return;
    }

    if (IsExpanded(node->parent()->model_node())) {
      int depth = 0;
      row = GetRowForInternalNode(node, &depth);
      if (depth >= 0) {
        accessibility_view->SetHierarchicalLevel(int32_t{depth + 1});
      }
    }

    // Per the ARIA Spec, aria-posinset and aria-setsize are 1-based
    // not 0-based.
    size_t pos_in_parent = node->parent()->GetIndexOf(node).value() + 1;
    size_t sibling_size = node->parent()->model_node()->children().size();
    accessibility_view->SetPosInSet(static_cast<int32_t>(pos_in_parent));
    accessibility_view->SetSetSize(static_cast<int32_t>(sibling_size));
  }

  int ignored_depth;
  const bool is_visible_or_offscreen =
      row >= 0 && GetNodeByRow(row, &ignored_depth) == node;
  if (is_visible_or_offscreen) {
    accessibility_view->ForceSetIsFocusable(true);
    accessibility_view->SetIsInvisible(false);
    accessibility_view->AddAction(ax::mojom::Action::kFocus);
    accessibility_view->AddAction(ax::mojom::Action::kScrollToMakeVisible);
    gfx::Rect node_bounds = GetBackgroundBoundsForNode(node);
    accessibility_view->SetBounds(gfx::RectF(node_bounds));
  } else {
    if (node != root_.get() || root_shown_) {
      accessibility_view->SetIsInvisible(true);
    } else {
      accessibility_view->SetIsIgnored(true);
    }
  }
}

void TreeView::UpdateAccessiblePositionalPropertiesForNodeAndChildren(
    InternalNode* node) {
  UpdateAccessiblePositionalProperties(node);
  for (auto& child : node->children()) {
    UpdateAccessiblePositionalProperties(child.get());
  }
}

void TreeView::ConfigureInternalNode(TreeModelNode* model_node,
                                     InternalNode* node) {
  node->Reset(model_node);
  UpdateNodeTextWidth(node);
}

bool TreeView::IsRoot(const InternalNode* node) const {
  return node == root_.get();
}

void TreeView::UpdateNodeTextWidth(InternalNode* node) {
  int width = 0, height = 0;
  gfx::Canvas::SizeStringInt(node->model_node()->GetTitle(), font_list_, &width,
                             &height, 0, gfx::Canvas::NO_ELLIPSIS);
  node->set_text_width(width);
}

std::unique_ptr<AXVirtualView> TreeView::CreateAndSetAccessibilityView(
    InternalNode* node) {
  CHECK(node, base::NotFatalUntil::M163);
  auto ax_view = std::make_unique<AXVirtualView>();
  ax_view->SetRole(ax::mojom::Role::kTreeItem);
  if (base::i18n::IsRTL()) {
    ax_view->SetTextDirection(
        static_cast<int>(ax::mojom::WritingDirection::kRtl));
  }

  node->set_accessibility_view(ax_view.get());
  node->SetAccessibleIsExpanded(node->is_expanded());
  node->UpdateAccessibleName();
  return ax_view;
}

void TreeView::SetAccessibleSelectionForNode(InternalNode* node,
                                             bool selected) {
  if (!node) {
    return;
  }
  AXVirtualView* ax_view = node->accessibility_view();
  CHECK(ax_view, base::NotFatalUntil::M163);

  ax_view->SetIsSelected(selected);
  ax_view->SetDefaultActionVerb(ax::mojom::DefaultActionVerb::kSelect);
}

void TreeView::DrawnNodesChanged() {
  UpdatePreferredSize();
  PreferredSizeChanged();
  SchedulePaint();
}

void TreeView::UpdatePreferredSize() {
  preferred_size_ = gfx::Size();
  if (!model_) {
    return;
  }

  preferred_size_.SetSize(
      root_->GetMaxWidth(this, text_offset_, root_shown_ ? 1 : 0) +
          kTextHorizontalPadding * 2,
      row_height_ * base::checked_cast<int>(GetRowCount()));

  // When the editor is visible, more space is needed beyond the regular row,
  // such as for drawing the focus ring.
  // If this tree view is scrolled through layers, there is contension for
  // updating layer bounds and scroll within the same layout call. So an
  // extra row's height is added as the buffer space.
  int horizontal_space = GetSpaceThicknessForFocusRing();
  int vertical_space =
      std::max(0, (empty_editor_size_.height() - font_list_.GetHeight()) / 2 -
                      kTextVerticalPadding) +
      GetSpaceThicknessForFocusRing() + row_height_;
  preferred_size_.Enlarge(horizontal_space, vertical_space);
}

void TreeView::LayoutEditor() {
  if (!editing_) {
    return;
  }

  CHECK(selected_node_, base::NotFatalUntil::M163);
  // Position the editor so that its text aligns with the text we drew.
  gfx::Rect row_bounds = GetForegroundBoundsForNode(selected_node_);

  // GetForegroundBoundsForNode() returns a "flipped" x for painting. First, un-
  // flip it for the following calculations and ScrollRectToVisible().
  row_bounds.set_x(
      GetMirroredXWithWidthInView(row_bounds.x(), row_bounds.width()));
  row_bounds.set_x(row_bounds.x() + text_offset_ +
                   (-kEditorHorizontalExtraInsets));
  row_bounds.set_width(row_bounds.width() - text_offset_);
  row_bounds.Inset(
      gfx::Insets::VH(kTextVerticalPadding, kTextHorizontalPadding));
  row_bounds.Inset(gfx::Insets::VH(
      -(empty_editor_size_.height() - font_list_.GetHeight()) / 2,
      -empty_editor_size_.width() / 2));
  // Give a little extra space for editing.
  row_bounds.set_width(row_bounds.width() + 50);
  // If contained within a ScrollView, make sure the editor doesn't extend past
  // the viewport bounds.
  ScrollView* scroll_view = ScrollView::GetScrollViewForContents(this);
  if (scroll_view) {
    gfx::Rect content_bounds = scroll_view->GetContentsBounds();
    row_bounds.set_size(
        gfx::Size(std::min(row_bounds.width(), content_bounds.width()),
                  std::min(row_bounds.height(), content_bounds.height())));
  }
  // The visible bounds should include the focus ring which is outside the
  // |row_bounds|.
  gfx::Rect outter_bounds = row_bounds;
  outter_bounds.Inset(-GetSpaceThicknessForFocusRing());
  // Scroll as necessary to ensure that the editor is visible.
  ScrollRectToVisible(outter_bounds);
  editor_->SetBoundsRect(row_bounds);
  editor_->DeprecatedLayoutImmediately(DeprecatedLayoutImmediatelyPassKey());
}

void TreeView::SchedulePaintForNode(InternalNode* node) {
  if (!node) {
    return;  // Explicitly allow NULL to be passed in.
  }
  SchedulePaintInRect(GetBoundsForNode(node));
}

void TreeView::PaintRows(gfx::Canvas* canvas,
                         int min_row,
                         int max_row,
                         InternalNode* node,
                         int depth,
                         int* row) {
  if (*row >= max_row) {
    return;
  }

  if (*row >= min_row && *row < max_row) {
    PaintRow(canvas, node, *row, depth);
  }
  (*row)++;
  if (!node->is_expanded()) {
    return;
  }
  depth++;
  for (size_t i = 0; i < node->children().size() && *row < max_row; ++i) {
    PaintRows(canvas, min_row, max_row, node->children()[i].get(), depth, row);
  }
}

void TreeView::PaintRow(gfx::Canvas* canvas,
                        InternalNode* node,
                        int row,
                        int depth) {
  gfx::Rect bounds(GetForegroundBoundsForNodeImpl(node, row, depth));
  const SkColor selected_row_bg_color =
      drawing_provider()->GetBackgroundColorForNode(this, node->model_node());

  // Paint the row background.
  if constexpr (PlatformStyle::kTreeViewSelectionPaintsEntireRow) {
    if (selected_node_ == node) {
      canvas->FillRect(GetBackgroundBoundsForNode(node), selected_row_bg_color);
    }
  }

  if (!node->model_node()->children().empty()) {
    PaintExpandControl(canvas, bounds, node->is_expanded());
  }

  if (drawing_provider()->ShouldDrawIconForNode(this, node->model_node())) {
    PaintNodeIcon(canvas, node, bounds);
  }

  // Paint the text background and text. In edit mode, the selected node is a
  // separate editing control, so it does not need to be painted here.
  if (editing_ && selected_node_ == node) {
    return;
  }

  gfx::Rect text_bounds(GetTextBoundsForNode(node));
  if (base::i18n::IsRTL()) {
    text_bounds.set_x(bounds.x());
  }

  // Paint the background on the selected row.
  if constexpr (!PlatformStyle::kTreeViewSelectionPaintsEntireRow) {
    if (node == selected_node_) {
      canvas->FillRect(text_bounds, selected_row_bg_color);
    }
  }

  // Paint the auxiliary text.
  std::u16string aux_text =
      drawing_provider()->GetAuxiliaryTextForNode(this, node->model_node());
  if (!aux_text.empty()) {
    gfx::Rect aux_text_bounds = GetAuxiliaryTextBoundsForNode(node);
    // Only draw if there's actually some space left for the auxiliary text.
    if (!aux_text_bounds.IsEmpty()) {
      int align = base::i18n::IsRTL() ? gfx::Canvas::TEXT_ALIGN_LEFT
                                      : gfx::Canvas::TEXT_ALIGN_RIGHT;
      canvas->DrawStringRectWithFlags(
          aux_text, font_list_,
          drawing_provider()->GetAuxiliaryTextColorForNode(this,
                                                           node->model_node()),
          aux_text_bounds, align);
    }
  }

  // Paint the text.
  const gfx::Rect internal_bounds(
      text_bounds.x() + kTextHorizontalPadding,
      text_bounds.y() + kTextVerticalPadding,
      text_bounds.width() - kTextHorizontalPadding * 2,
      text_bounds.height() - kTextVerticalPadding * 2);
  canvas->DrawStringRect(
      node->model_node()->GetTitle(), font_list_,
      drawing_provider()->GetTextColorForNode(this, node->model_node()),
      internal_bounds);
}

void TreeView::PaintExpandControl(gfx::Canvas* canvas,
                                  const gfx::Rect& node_bounds,
                                  bool expanded) {
  gfx::ImageSkia arrow = gfx::CreateVectorIcon(
      features::IsRoundedIconsEnabled() ? vector_icons::kArrowRightFlippableIcon
                                        : vector_icons::kSubmenuArrowOldIcon,
      color_utils::DeriveDefaultIconColor(
          drawing_provider()->GetTextColorForNode(this, nullptr)));
  if (expanded) {
    arrow = gfx::ImageSkiaOperations::CreateRotatedImage(
        arrow, base::i18n::IsRTL() ? SkBitmapOperations::ROTATION_270_CW
                                   : SkBitmapOperations::ROTATION_90_CW);
  }
  gfx::Rect arrow_bounds = node_bounds;
  arrow_bounds.Inset(
      gfx::Insets::VH((node_bounds.height() - arrow.height()) / 2,
                      (kArrowRegionSize - arrow.width()) / 2));
  canvas->DrawImageInt(arrow,
                       base::i18n::IsRTL()
                           ? arrow_bounds.right() - arrow.width()
                           : arrow_bounds.x(),
                       arrow_bounds.y());
}

void TreeView::PaintNodeIcon(gfx::Canvas* canvas,
                             InternalNode* node,
                             const gfx::Rect& bounds) {
  int icon_x = kArrowRegionSize + kImagePadding;
  gfx::ScopedCanvas scoped_canvas(canvas);
  canvas->Translate(gfx::Vector2d(bounds.x(), 0));
  scoped_canvas.FlipIfRTL(bounds.width());
  PaintRowIcon(canvas, folder_icon_.Rasterize(GetColorProvider()), icon_x,
               gfx::Rect(0, bounds.y(), bounds.width(), bounds.height()));
}

TreeView::InternalNode* TreeView::GetInternalNodeForModelNode(
    ui::TreeModelNode* model_node,
    CreateType create_type) {
  if (model_node == root_->model_node()) {
    return root_.get();
  }
  CHECK(model_node);
  InternalNode* parent_internal_node =
      GetInternalNodeForModelNode(model_node->parent(), create_type);
  if (!parent_internal_node) {
    return nullptr;
  }
  if (!parent_internal_node->loaded_children()) {
    if (create_type == CreateType::kDontCreateIfNotLoaded) {
      return nullptr;
    }
    LoadChildren(parent_internal_node);
  }
  size_t index =
      parent_internal_node->model_node()->GetIndexOf(model_node).value();
  return parent_internal_node->children()[index].get();
}

TreeView::InternalNode* TreeView::GetInternalNodeForVirtualView(
    AXVirtualView* ax_view) {
  if (ax_view == root_->accessibility_view()) {
    return root_.get();
  }
  CHECK(ax_view, base::NotFatalUntil::M163);
  InternalNode* parent_internal_node =
      GetInternalNodeForVirtualView(ax_view->virtual_parent_view());
  if (!parent_internal_node) {
    return nullptr;
  }
  CHECK(parent_internal_node->loaded_children(), base::NotFatalUntil::M163);
  AXVirtualView* parent_ax_view = parent_internal_node->accessibility_view();
  CHECK(parent_ax_view, base::NotFatalUntil::M163);
  auto index = parent_ax_view->GetIndexOf(ax_view);
  return parent_internal_node->children()[index.value()].get();
}

gfx::Rect TreeView::GetBoundsForNode(InternalNode* node) {
  int row, ignored_depth;
  row = GetRowForInternalNode(node, &ignored_depth);
  return gfx::Rect(0, row * row_height_, width(), row_height_);
}

gfx::Rect TreeView::GetBackgroundBoundsForNode(InternalNode* node) {
  return PlatformStyle::kTreeViewSelectionPaintsEntireRow
             ? GetBoundsForNode(node)
             : GetForegroundBoundsForNode(node);
}

gfx::Rect TreeView::GetForegroundBoundsForNode(InternalNode* node) {
  int row, depth;
  row = GetRowForInternalNode(node, &depth);
  return GetForegroundBoundsForNodeImpl(node, row, depth);
}

gfx::Rect TreeView::GetTextBoundsForNode(InternalNode* node) {
  gfx::Rect bounds(GetForegroundBoundsForNode(node));
  if (drawing_provider()->ShouldDrawIconForNode(this, node->model_node())) {
    bounds.Inset(gfx::Insets::TLBR(0, text_offset_, 0, 0));
  } else {
    bounds.Inset(gfx::Insets::TLBR(0, kArrowRegionSize, 0, 0));
  }
  return bounds;
}

// The auxiliary text for a node can use all the parts of the row's bounds that
// are logical-after the row's text, and is aligned opposite to the row's text -
// that is, in LTR locales it is trailing aligned, and in RTL locales it is
// leading aligned.
gfx::Rect TreeView::GetAuxiliaryTextBoundsForNode(InternalNode* node) {
  gfx::Rect text_bounds = GetTextBoundsForNode(node);
  int width = base::i18n::IsRTL()
                  ? text_bounds.x() - kTextHorizontalPadding -
                        kAuxiliaryTextLineEndPadding
                  : bounds().width() - text_bounds.right() -
                        kTextHorizontalPadding - kAuxiliaryTextLineEndPadding;
  if (width < 0) {
    return gfx::Rect();
  }
  int x = base::i18n::IsRTL()
              ? kAuxiliaryTextLineEndPadding
              : bounds().right() - width - kAuxiliaryTextLineEndPadding;
  return gfx::Rect(x, text_bounds.y(), width, text_bounds.height());
}

gfx::Rect TreeView::GetForegroundBoundsForNodeImpl(InternalNode* node,
                                                   int row,
                                                   int depth) {
  int width =
      drawing_provider()->ShouldDrawIconForNode(this, node->model_node())
          ? text_offset_ + node->text_width() + kTextHorizontalPadding * 2
          : kArrowRegionSize + node->text_width() + kTextHorizontalPadding * 2;

  gfx::Rect rect(depth * kIndent + kHorizontalInset, row * row_height_, width,
                 row_height_);
  rect.set_x(GetMirroredXWithWidthInView(rect.x(), rect.width()));
  return rect;
}

int TreeView::GetRowForInternalNode(InternalNode* node, int* depth) {
  CHECK(!node->parent() || IsExpanded(node->parent()->model_node()),
        base::NotFatalUntil::M163);
  *depth = -1;
  int row = -1;
  const InternalNode* tmp_node = node;
  while (tmp_node->parent()) {
    size_t index_in_parent = tmp_node->parent()->GetIndexOf(tmp_node).value();
    (*depth)++;
    row++;  // For node.
    for (size_t i = 0; i < index_in_parent; ++i) {
      row += static_cast<int>(
          tmp_node->parent()->children()[i]->NumExpandedNodes());
    }
    tmp_node = tmp_node->parent();
  }
  if (root_shown_) {
    (*depth)++;
    row++;
  }
  return row;
}

TreeView::InternalNode* TreeView::GetNodeAtPoint(const gfx::Point& point) {
  int row = point.y() / row_height_;
  int depth = -1;
  InternalNode* node = GetNodeByRow(row, &depth);
  if (!node) {
    return nullptr;
  }

  // If the entire row gets a selected background, clicking anywhere in the row
  // serves to hit this node.
  if constexpr (PlatformStyle::kTreeViewSelectionPaintsEntireRow) {
    return node;
  }
  gfx::Rect bounds(GetForegroundBoundsForNodeImpl(node, row, depth));
  return bounds.Contains(point) ? node : nullptr;
}

TreeView::InternalNode* TreeView::GetNodeByRow(int row, int* depth) {
  int current_row = root_row();
  *depth = 0;
  return GetNodeByRowImpl(root_.get(), row, root_depth(), &current_row, depth);
}

TreeView::InternalNode* TreeView::GetNodeByRowImpl(InternalNode* node,
                                                   int target_row,
                                                   int current_depth,
                                                   int* current_row,
                                                   int* node_depth) {
  if (*current_row == target_row) {
    *node_depth = current_depth;
    return node;
  }
  (*current_row)++;
  if (node->is_expanded()) {
    current_depth++;
    for (const auto& child : node->children()) {
      InternalNode* result = GetNodeByRowImpl(
          child.get(), target_row, current_depth, current_row, node_depth);
      if (result) {
        return result;
      }
    }
  }
  return nullptr;
}

void TreeView::IncrementSelection(IncrementType type) {
  if (!model_) {
    return;
  }

  if (!active_node_) {
    // If nothing is selected select the first or last node.
    if (root_->children().empty()) {
      return;
    }
    if (type == IncrementType::kPrevious) {
      size_t row_count = GetRowCount();
      int depth = 0;
      CHECK(row_count, base::NotFatalUntil::M163);
      InternalNode* node =
          GetNodeByRow(static_cast<int>(row_count - 1), &depth);
      SetSelectedNode(node->model_node());
    } else if (root_shown_) {
      SetSelectedNode(root_->model_node());
    } else {
      SetSelectedNode(root_->children().front()->model_node());
    }
    return;
  }

  int depth = 0;
  int delta = type == IncrementType::kPrevious ? -1 : 1;
  int row = GetRowForInternalNode(active_node_, &depth);
  int new_row =
      std::clamp(row + delta, 0, base::checked_cast<int>(GetRowCount()) - 1);
  if (new_row == row) {
    return;  // At the end/beginning.
  }
  SetSelectedNode(GetNodeByRow(new_row, &depth)->model_node());
}

void TreeView::CollapseOrSelectParent() {
  if (active_node_) {
    if (active_node_->is_expanded()) {
      Collapse(active_node_->model_node());
    } else if (active_node_->parent()) {
      SetSelectedNode(active_node_->parent()->model_node());
    }
  }
}

void TreeView::ExpandOrSelectChild() {
  if (active_node_) {
    if (!active_node_->is_expanded()) {
      Expand(active_node_->model_node());
    } else if (!active_node_->children().empty()) {
      SetSelectedNode(active_node_->children().front()->model_node());
    }
  }
}

bool TreeView::ExpandImpl(TreeModelNode* model_node) {
  CHECK(model_node);
  TreeModelNode* parent = model_node->parent();
  if (!parent) {
    // Node should be the root.
    CHECK_EQ(root_->model_node(), model_node, base::NotFatalUntil::M163);
    bool was_expanded = root_->is_expanded();
    root_->set_is_expanded(true);
    UpdateAccessiblePositionalPropertiesForNodeAndChildren(root_.get());
    return !was_expanded;
  }

  // Expand all the parents.
  bool return_value = ExpandImpl(parent);
  InternalNode* internal_node =
      GetInternalNodeForModelNode(model_node, CreateType::kCreateIfNotLoaded);
  CHECK(internal_node, base::NotFatalUntil::M163);
  if (!internal_node->is_expanded()) {
    if (!internal_node->loaded_children()) {
      LoadChildren(internal_node);
    }
    internal_node->set_is_expanded(true);
    UpdateAccessiblePositionalPropertiesForNodeAndChildren(internal_node);
    return_value = true;
  }
  return return_value;
}

PrefixSelector* TreeView::GetPrefixSelector() {
  if (!selector_) {
    selector_ = std::make_unique<PrefixSelector>(this, this);
  }
  return selector_.get();
}

bool TreeView::IsPointInExpandControl(InternalNode* node,
                                      const gfx::Point& point) {
  if (node->model_node()->children().empty()) {
    return false;
  }

  int depth = -1;
  int row = GetRowForInternalNode(node, &depth);

  int arrow_dx = depth * kIndent + kHorizontalInset;
  gfx::Rect arrow_bounds(arrow_dx, row * row_height_, kArrowRegionSize,
                         row_height_);
  if (base::i18n::IsRTL()) {
    arrow_bounds.set_x(width() - arrow_dx - kArrowRegionSize);
  }
  return arrow_bounds.Contains(point);
}

void TreeView::SetHasFocusIndicator(bool shows) {
  // If this View is the grandchild of a ScrollView, use the grandparent
  // ScrollView for the focus ring instead of this View so that the focus ring
  // won't be scrolled.
  ScrollView* scroll_view = ScrollView::GetScrollViewForContents(this);
  if (scroll_view) {
    scroll_view->SetHasFocusIndicator(shows);
  }
}

std::string TreeView::GetContentsAsStringForTesting() const {
  return root_->AsString();
}

// InternalNode ----------------------------------------------------------------

TreeView::InternalNode::InternalNode() {
  SetAccessibleIsExpanded(is_expanded_);
}

TreeView::InternalNode::~InternalNode() = default;

void TreeView::InternalNode::Reset(ui::TreeModelNode* node) {
  model_node_ = node;
  loaded_children_ = false;
  is_expanded_ = false;
  text_width_ = 0;
  accessibility_view_ = nullptr;
}

TreeView::InternalNode* TreeView::InternalNode::Add(
    std::unique_ptr<InternalNode> node,
    size_t index) {
  CHECK(node);
  CHECK_LE(index, children_.size());
  CHECK(!node->parent_);
  node->parent_ = this;
  InternalNode* node_ptr = node.get();
  children_.insert(children_.begin() + static_cast<ptrdiff_t>(index),
                   std::move(node));
  return node_ptr;
}

TreeView::InternalNode* TreeView::InternalNode::Add(
    std::unique_ptr<InternalNode> node) {
  return Add(std::move(node), children_.size());
}

void TreeView::InternalNode::Remove(size_t index) {
  CHECK_LT(index, children_.size());
  children_.erase(children_.begin() + static_cast<ptrdiff_t>(index));
}

void TreeView::InternalNode::RemoveAllChildren() {
  children_.clear();
}

std::optional<size_t> TreeView::InternalNode::GetIndexOf(
    const InternalNode* node) const {
  CHECK(node);
  const auto it =
      std::ranges::find(children_, node, &std::unique_ptr<InternalNode>::get);
  return it != children_.end()
             ? std::make_optional(static_cast<size_t>(it - children_.begin()))
             : std::nullopt;
}

bool TreeView::InternalNode::HasAncestor(const InternalNode* ancestor) const {
  CHECK(ancestor);
  for (const InternalNode* node = this; node; node = node->parent_) {
    if (node == ancestor) {
      return true;
    }
  }
  return false;
}

void TreeView::InternalNode::set_is_expanded(bool expanded) {
  is_expanded_ = expanded;
  SetAccessibleIsExpanded(is_expanded_);
}

void TreeView::InternalNode::SetAccessibleIsExpanded(bool expanded) {
  if (!accessibility_view_) {
    return;
  }

  if (expanded) {
    accessibility_view_->SetIsExpanded();
  } else {
    accessibility_view_->SetIsCollapsed();
  }
}

size_t TreeView::InternalNode::NumExpandedNodes() const {
  size_t result = 1;  // For this.
  if (!is_expanded_) {
    return result;
  }
  for (const auto& child : children()) {
    result += child->NumExpandedNodes();
  }
  return result;
}

void TreeView::InternalNode::UpdateAccessibleName() {
  if (!accessibility_view_) {
    return;
  }

  std::u16string name = model_node()->GetTitle();
  if (name.empty()) {
    accessibility_view_->SetName(
        std::u16string(), ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
  } else {
    accessibility_view_->SetName(name);
  }
}

int TreeView::InternalNode::GetMaxWidth(TreeView* tree, int indent, int depth) {
  bool has_icon =
      tree->drawing_provider()->ShouldDrawIconForNode(tree, model_node());
  int max_width = (has_icon ? text_width_ : kArrowRegionSize) + indent * depth;
  if (!is_expanded_) {
    return max_width;
  }
  for (const auto& child : children()) {
    max_width =
        std::max(max_width, child->GetMaxWidth(tree, indent, depth + 1));
  }
  return max_width;
}

std::string TreeView::InternalNode::AsString() const {
  std::string result = base::UTF16ToASCII(model_node_->GetTitle());
  if (is_expanded_ && !children_.empty()) {
    result += " [";
    for (size_t i = 0; i < children_.size(); ++i) {
      if (i > 0) {
        result += " ";
      }
      result += children_[i]->AsString();
    }
    result += "]";
  }
  return result;
}

BEGIN_METADATA(TreeView)
END_METADATA

}  // namespace views
