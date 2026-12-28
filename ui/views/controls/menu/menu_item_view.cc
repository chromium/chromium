// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/menu/menu_item_view.h"

#include <math.h>
#include <stddef.h>

#include <algorithm>
#include <memory>
#include <numeric>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/i18n/case_conversion.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "components/vector_icons/vector_icons.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/platform/ax_platform.h"
#include "ui/base/class_property.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/render_text.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/gfx/text_utils.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/accessibility/ax_virtual_view.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/actions/action_view_interface.h"
#include "ui/views/badge_painter.h"
#include "ui/views/controls/button/menu_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/menu/menu_config.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_scroll_view_container.h"
#include "ui/views/controls/menu/menu_separator.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/controls/separator.h"
#include "ui/views/deprecated_layout_immediately_pass_key.h"
#include "ui/views/property_effects.h"
#include "ui/views/style/typography.h"
#include "ui/views/style/typography_provider.h"
#include "ui/views/vector_icons.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_guard.h"
#include "ui/views/view_hierarchy_changed_details.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace views {

namespace {

// VerticalSeparator ----------------------------------------------------------

class VerticalSeparator : public Separator {
  METADATA_HEADER(VerticalSeparator, Separator)

 public:
  VerticalSeparator();
  VerticalSeparator(const VerticalSeparator&) = delete;
  VerticalSeparator& operator=(const VerticalSeparator&) = delete;
  ~VerticalSeparator() override = default;
};

VerticalSeparator::VerticalSeparator() {
  SetFocusBehavior(FocusBehavior::NEVER);
  const MenuConfig& config = MenuConfig::instance();
  SetPreferredSize(
      gfx::Size(config.actionable_submenu_vertical_separator_width,
                config.actionable_submenu_vertical_separator_height));
  SetCanProcessEventsWithinSubtree(false);
  ui::ColorId id = ui::kColorMenuSeparator;
#if BUILDFLAG(IS_CHROMEOS)
  id = ui::kColorAshSystemUIMenuSeparator;
#endif
  SetColorId(id);
}

BEGIN_METADATA(VerticalSeparator)
END_METADATA

std::u16string GetBadgeString(ui::NewBadgeType new_badge_type) {
  switch (new_badge_type) {
    case ui::NewBadgeType::kNew:
      return l10n_util::GetStringUTF16(IDS_NEW_BADGE);
    case ui::NewBadgeType::kPreview:
      return l10n_util::GetStringUTF16(IDS_PREVIEW_BADGE);
  }
}

}  // namespace

// MenuItemView ---------------------------------------------------------------

MenuItemView::MenuItemView(MenuDelegate* delegate)
    : MenuItemView(/* parent */ nullptr,
                   /* command */ 0,
                   Type::kSubMenu,
                   delegate) {}

MenuItemView::~MenuItemView() {
  SetAnchorView(nullptr);
  // Only the root item holds `controller_`, so walk up to the root to also
  // cover destruction of a non-root subtree (e.g. via RemoveMenuItem()). This
  // is safe because each item clears its children's `parent_menu_item_` below,
  // before those children are destroyed.
  if (MenuController* controller = GetMenuController()) {
    controller->OnMenuItemDestroying(this);
  }
  if (submenu_) {
    for (MenuItemView* item : submenu_->GetMenuItems(/*include_empty=*/true)) {
      item->parent_menu_item_ = nullptr;
    }
  }
  for (auto& item : std::exchange(removed_items_, {})) {
    if (auto* menu_item = AsViewClass<MenuItemView>(item.get())) {
      menu_item->parent_menu_item_ = nullptr;
    }
    delete item.ExtractAsDangling();
  }
}

void MenuItemView::SetAnchorView(View* anchor_view) {
  if (anchor_view_ == anchor_view) {
    return;
  }
  if (anchor_view_) {
    anchor_view_->ClearProperty(kSubmenuItemKey);
  }
  anchor_view_ = anchor_view;
  if (anchor_view_) {
    anchor_view_->SetProperty(kSubmenuItemKey, this);
    anchor_view_->GetViewAccessibility().SetHasPopup(
        ax::mojom::HasPopup::kMenu);
    anchor_view_->GetViewAccessibility().SetIsCollapsed();
  }
}

void MenuItemView::ChildPreferredSizeChanged(View* child) {
  invalidate_dimensions();
  PreferredSizeChanged();
}

void MenuItemView::OnThemeChanged() {
  View::OnThemeChanged();
  // Force updating as the colors may have changed.
  if (!IsScheduledForDeletion()) {
    UpdateSelectionBasedState(ShouldPaintAsSelected(PaintMode::kNormal));
  }

  // Update the name when the theme changes, as the name depends on few
  // attributes like title, minor_text, which are likely to change with the
  // theme.
  UpdateAccessibleName();
}

void MenuItemView::UpdateAccessibleCheckedState() {
  if (type_ == Type::kCheckbox || type_ == Type::kRadio) {
    bool is_checked =
        GetDelegate() && GetDelegate()->IsItemChecked(GetCommand());
    const ax::mojom::CheckedState checked_state =
        is_checked ? ax::mojom::CheckedState::kTrue
                   : ax::mojom::CheckedState::kFalse;
    GetViewAccessibility().SetCheckedState(checked_state);
    if (auto* submenuview_accessibility = GetSubmenuViewAccessibility()) {
      submenuview_accessibility->SetCheckedState(checked_state);
    }
    if (auto* scrollview_accessibility =
            GetScrollViewContainerViewAccessibility()) {
      scrollview_accessibility->SetCheckedState(checked_state);
    }
  } else {
    GetViewAccessibility().RemoveCheckedState();
    if (auto* submenuview_accessibility = GetSubmenuViewAccessibility()) {
      submenuview_accessibility->RemoveCheckedState();
    }
    if (auto* scrollview_accessibility =
            GetScrollViewContainerViewAccessibility()) {
      scrollview_accessibility->RemoveCheckedState();
    }
  }
}

void MenuItemView::RefreshCheckmarkState() {
  UpdateAccessibleCheckedState();
  UpdateAccessibleDefaultActionVerb();
  if (radio_check_image_view_) {
    if (type_ == Type::kCheckbox) {
      bool is_checked =
          GetDelegate() && GetDelegate()->IsItemChecked(GetCommand());
      radio_check_image_view_->SetVisible(is_checked);
    }
    if (GetWidget()) {
      UpdateSelectionBasedState(last_paint_as_selected_);
    }
  }
}

void MenuItemView::SetCommand(int command) {
  command_ = command;
  UpdateAccessibleCheckedState();
  UpdateAccessibleDefaultActionVerb();
}

void MenuItemView::SetMayHaveMnemonics(bool may_have_mnemonics) {
  if (may_have_mnemonics_ == may_have_mnemonics) {
    return;
  }
  if (GetViewAccessibility().GetCachedName().empty()) {
    may_have_mnemonics_ = may_have_mnemonics;
    UpdateAccessibleKeyShortcuts();
    return;
  }
  const std::u16string previous_default_name = CalculateDefaultAccessibleName();
  may_have_mnemonics_ = may_have_mnemonics;
  UpdateAccessibleKeyShortcuts();
  if (GetViewAccessibility().GetCachedName() == previous_default_name) {
    UpdateAccessibleName(CalculateDefaultAccessibleName());
  }
}

void MenuItemView::ViewHierarchyChanged(
    const ViewHierarchyChangedDetails& details) {
  // Whether the selection is painted may change based on the number of
  // children.
  if (details.parent == this &&
      update_selection_based_state_in_view_herarchy_changed_) {
    UpdateSelectionBasedStateIfChanged(PaintMode::kNormal);
  }
}

void MenuItemView::UpdateTooltipText(std::optional<std::u16string> new_text) {
  if (new_text.has_value()) {
    custom_tooltip_ = new_text.value();
    SetTooltipText(custom_tooltip_);
    return;
  }

  if (!custom_tooltip_.empty()) {
    SetTooltipText(custom_tooltip_);
    return;
  }

  SetTooltipText(std::u16string());
}

std::u16string MenuItemView::GetRenderedTooltipText(const gfx::Point& p) const {
  if (!GetTooltipText().empty()) {
    return GetTooltipText();
  }

  const MenuDelegate* delegate = GetDelegate();
  return delegate
             ? delegate->GetTooltipText(command_, ConvertPointToScreen(this, p))
             : std::u16string();
}

bool MenuItemView::HandleAccessibleAction(const ui::AXActionData& action_data) {
  // Ensure that if menu-controller is null, default action should be
  // performend.
  if (!GetMenuController()) {
    return View::HandleAccessibleAction(action_data);
  }

  switch (action_data.action) {
    case ax::mojom::Action::kExpand: {
      CHECK(HasSubmenu(), base::NotFatalUntil::M163);
      GetMenuController()->SelectItemAndOpenSubmenu(this);
      return true;
    }
    case ax::mojom::Action::kDoDefault: {
      if (HasSubmenu()) {
        GetMenuController()->SelectItemAndOpenSubmenu(this);
        return true;
      }

      // kDoDefault in View would simulate a mouse click in the center of this
      // MenuItemView. However, mouse events for menus are dispatched via
      // Widget::SetCapture() to the MenuController rather than to
      // MenuItemView, so there is no effect. VKEY_RETURN provides a better UX
      // anyway, since it will move focus to a submenu.
      ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_RETURN,
                         ui::DomCode::ENTER, ui::EF_NONE, ui::DomKey::ENTER,
                         ui::EventTimeForNow());
      GetMenuController()->SetSelection(this,
                                        MenuController::SELECTION_DEFAULT);
      GetMenuController()->OnWillDispatchKeyEvent(&event);
      return true;
    }

    case ax::mojom::Action::kCollapse: {
      CHECK(HasSubmenu(), base::NotFatalUntil::M163);
      GetMenuController()->CloseSubmenu();
      return true;
    }

    default:
      return View::HandleAccessibleAction(action_data);
  }
}

View::FocusBehavior MenuItemView::GetFocusBehavior() const {
  // If the creator/owner of the MenuItemView has explicitly set the focus
  // behavior to something other than the default NEVER, don't override it.
  View::FocusBehavior focus_behavior = View::GetFocusBehavior();
  if (focus_behavior != FocusBehavior::NEVER) {
    return focus_behavior;
  }

  // Some MenuItemView types are presumably never focusable, even by assistive
  // technologies.
  if (type_ == Type::kEmpty || type_ == Type::kSeparator) {
    return FocusBehavior::NEVER;
  }

  // The rest of the MenuItemView types are presumably focusable, at least by
  // assistive technologies. But if they lack presentable information, then
  // there won't be anything for ATs to convey to the user. Filter those out.
  if (title_.empty() && secondary_title_.empty() && minor_text_.empty()) {
    return FocusBehavior::NEVER;
  }

  return FocusBehavior::ACCESSIBLE_ONLY;
}

// static
bool MenuItemView::IsBubble(MenuAnchorPosition anchor) {
  switch (anchor) {
    case MenuAnchorPosition::kTopLeft:
    case MenuAnchorPosition::kTopRight:
    case MenuAnchorPosition::kBottomCenter:
      return false;
    case MenuAnchorPosition::kBubbleTopLeft:
    case MenuAnchorPosition::kBubbleTopRight:
    case MenuAnchorPosition::kBubbleLeft:
    case MenuAnchorPosition::kBubbleRight:
    case MenuAnchorPosition::kBubbleBottomLeft:
    case MenuAnchorPosition::kBubbleBottomRight:
      return true;
  }
}

// static
std::u16string MenuItemView::GetAccessibleNameForMenuItem(
    const std::u16string& item_text,
    const std::u16string& minor_text,
    std::optional<ui::NewBadgeType> new_badge_type,
    bool may_have_mnemonics) {
  std::u16string accessible_name = item_text;

  // Filter out the "&" for accessibility clients when mnemonics are enabled.
  size_t index = 0;
  const char16_t amp = '&';
  while (may_have_mnemonics &&
         (index = accessible_name.find(amp, index)) != std::u16string::npos &&
         index + 1 < accessible_name.length()) {
    accessible_name.replace(index, accessible_name.length() - index,
                            accessible_name.substr(index + 1));

    // Special case for "&&" (escaped for "&").
    if (accessible_name[index] == '&') {
      ++index;
    }
  }

  // Append subtext.
  if (!minor_text.empty()) {
    accessible_name.push_back(' ');
    accessible_name.append(minor_text);
  }

  if (new_badge_type.has_value()) {
    accessible_name.push_back(' ');

    switch (new_badge_type.value()) {
      case ui::NewBadgeType::kNew:
        accessible_name.append(
            l10n_util::GetStringUTF16(IDS_NEW_BADGE_SCREEN_READER_MESSAGE));
        break;
      case ui::NewBadgeType::kPreview:
        accessible_name.append(
            l10n_util::GetStringUTF16(IDS_PREVIEW_BADGE_SCREEN_READER_MESSAGE));
        break;
    }
  }

  return accessible_name;
}

void MenuItemView::Cancel() {
  CHECK(!parent_menu_item_);
  if (controller_ && !canceled_) {
    canceled_ = true;
    controller_->Cancel(MenuController::ExitType::kAll);
  }
}

MenuItemView* MenuItemView::AddMenuItemAt(
    size_t index,
    int item_id,
    const std::u16string& label,
    const std::u16string& secondary_label,
    const std::u16string& minor_text,
    const ui::ImageModel& minor_icon,
    const ui::ImageModel& icon,
    Type type,
    ui::MenuSeparatorType separator_style,
    std::optional<ui::ColorId> submenu_background_color,
    std::optional<ui::ColorId> foreground_color,
    std::optional<ui::ColorId> selected_color_id,
    std::optional<ui::ColorId> submenu_arrow_color_id) {
  if (type == Type::kSeparator) {
    AddSeparatorAt(index, separator_style);
    return nullptr;
  }
  auto item = base::WrapUnique(new MenuItemView(this, item_id, type));
  item->SetTitle(label.empty() && GetDelegate()
                     ? GetDelegate()->GetLabel(item_id)
                     : label);
  item->SetSecondaryTitle(secondary_label);
  item->SetMinorText(minor_text);
  item->SetMinorIcon(minor_icon);
  item->SetIcon(icon);
  return AddMenuItemViewImpl(std::move(item), index, submenu_background_color,
                             foreground_color, selected_color_id,
                             submenu_arrow_color_id);
}

MenuItemView* MenuItemView::AddMenuItemViewImpl(
    std::unique_ptr<MenuItemView> item,
    std::optional<size_t> index,
    std::optional<ui::ColorId> submenu_background_color,
    std::optional<ui::ColorId> foreground_color,
    std::optional<ui::ColorId> selected_color_id,
    std::optional<ui::ColorId> submenu_arrow_color_id) {
  CHECK(item);
  const Type type = item->GetType();
  CHECK_NE(type, Type::kEmpty, base::NotFatalUntil::M163);
  CHECK_NE(type, Type::kSeparator, base::NotFatalUntil::M163);
  if (!submenu_) {
    CreateSubmenu();
    // Set the submenu border color to be the same as the first submenu
    // background color;
    submenu_->SetBorderColorId(submenu_background_color);
    if (submenu_background_color.has_value()) {
      submenu_->SetBackground(
          views::CreateSolidBackground(submenu_background_color.value()));
    }
  }
  const size_t insert_index = index.value_or(submenu_->children().size());
  // TODO(crbug.com/590732167): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK_LE(insert_index, submenu_->children().size());

  item->SetForegroundColorId(foreground_color);
  item->SetSelectedColorId(selected_color_id);
  item->SetSubmenuArrowColorId(submenu_arrow_color_id);

  if (type == Type::kSubMenu || type == Type::kActionableSubMenu) {
    item->CreateSubmenu();
  }
  if (type == Type::kHighlighted) {
    item->set_vertical_margin(MenuConfig::instance().footnote_vertical_margin);
  }
  if (GetDelegate() && !GetDelegate()->IsCommandVisible(item->GetCommand())) {
    item->SetVisible(false);
  }

  // There are cases where menu insertions can lead to synchronous accessibility
  // events, which can in turn lead to a miscalibrated or malicious
  // accessibility tool attempting to close the menu mid-insertion. Guard
  // against the item being destroyed while it is being added.
  ViewGuard item_guard(*item);

  auto* added_item = submenu_->AddChildViewAt(std::move(item), insert_index);

  added_item->UpdateTooltipText();

  // Some of the lines above can change the focus behavior of the item. This is
  // because `MenuItemView` is a special case where the focus behavior can be
  // dictated inside `MenuItemView::GetFocusBehavior` without actually calling
  // `SetFocusBehavior`. This is why we must special case this call and update
  // the a11y ignored state of the item, since it depends on the focus behavior.
  added_item->GetViewAccessibility().SetHasFocusableAncestorRecursive(
      added_item->GetFocusBehavior() != FocusBehavior::NEVER);

  return added_item;
}

void MenuItemView::SetIsPinned(bool is_pinned) {
  if (is_pinned_ == is_pinned) {
    return;
  }
  is_pinned_ = is_pinned;
  if (is_pinned_ && parent_menu_item_ && parent_menu_item_->HasSubmenu()) {
    if (MenuScrollViewContainer* container =
            parent_menu_item_->GetSubmenu()->scroll_view_container()) {
      container->UpdatePinnedItems();
    }
  }
}

void MenuItemView::RemoveMenuItem(View* item) {
  CHECK(item, base::NotFatalUntil::M163);
  CHECK(submenu_, base::NotFatalUntil::M163);
  View* const parent = item->parent();
  // Pinned items live in the scroll view container's header/footer containers
  // rather than directly in the SubmenuView.
  const MenuScrollViewContainer* const container =
      submenu_->scroll_view_container();
  CHECK(parent == submenu_.get() ||
            (container && (parent == container->header_container() ||
                           parent == container->footer_container())),
        base::NotFatalUntil::M163);
  removed_items_.push_back(item);
  parent->RemoveChildView(item);
}

void MenuItemView::RemoveAllMenuItems() {
  CHECK(submenu_, base::NotFatalUntil::M163);

  // Pinned items live in the scroll view container's header/footer containers
  // rather than directly in the SubmenuView.
  if (const MenuScrollViewContainer* const container =
          submenu_->scroll_view_container()) {
    for (const View* pinned_container :
         {container->header_container(), container->footer_container()}) {
      if (!pinned_container) {
        continue;
      }
      while (!pinned_container->children().empty()) {
        RemoveMenuItem(pinned_container->children().front());
      }
    }
  }

  removed_items_.insert(removed_items_.end(), submenu_->children().begin(),
                        submenu_->children().end());

  submenu_->RemoveAllChildViewsWithoutDeleting();
}

MenuItemView* MenuItemView::AppendMenuItem(int item_id,
                                           const std::u16string& label,
                                           const ui::ImageModel& icon) {
  return AppendMenuItemImpl(item_id, label, icon, Type::kNormal);
}

MenuItemView* MenuItemView::AppendTitle(const std::u16string& label) {
  return AppendMenuItemImpl(ui::MenuModel::kTitleId, label, ui::ImageModel(),
                            Type::kTitle);
}

MenuItemView* MenuItemView::AddTitleAt(const std::u16string& label,
                                       size_t index) {
  return AddMenuItemAt(index, ui::MenuModel::kTitleId, label, std::u16string(),
                       std::u16string(), ui::ImageModel(), ui::ImageModel(),
                       Type::kTitle, ui::NORMAL_SEPARATOR);
}

MenuItemView* MenuItemView::AppendSubMenu(int item_id,
                                          const std::u16string& label,
                                          const ui::ImageModel& icon) {
  return AppendMenuItemImpl(item_id, label, icon, Type::kSubMenu);
}

MenuSeparator* MenuItemView::AppendSeparator(ui::MenuSeparatorType type) {
  const size_t index = submenu_ ? submenu_->children().size() : size_t{0};
  return AddSeparatorAt(index, type);
}

MenuSeparator* MenuItemView::AddSeparatorAt(size_t index,
                                            ui::MenuSeparatorType type) {
  if (!submenu_) {
    CreateSubmenu();
  }
  CHECK_LE(index, submenu_->children().size(), base::NotFatalUntil::M163);
  auto separator = std::make_unique<MenuSeparator>(type);
  return submenu_->AddChildViewAt(std::move(separator), index);
}

MenuItemView* MenuItemView::AppendMenuItemImpl(int item_id,
                                               const std::u16string& label,
                                               const ui::ImageModel& icon,
                                               Type type) {
  const size_t index = submenu_ ? submenu_->children().size() : size_t{0};
  return AddMenuItemAt(index, item_id, label, std::u16string(),
                       std::u16string(), ui::ImageModel(), icon, type,
                       ui::NORMAL_SEPARATOR);
}

SubmenuView* MenuItemView::CreateSubmenu() {
  if (submenu_) {
    return submenu_.get();
  }

  submenu_ = std::make_unique<SubmenuView>(/*parent=*/this);
  submenu_->SetProperty(kElementIdentifierKey, submenu_id_);
  UpdateAccessibleHasPopup();
  UpdateAccessibleExpandedCollapsedState();
#if BUILDFLAG(IS_MAC)
  // All MenuItemViews of Type kSubMenu have a respective SubmenuView.
  // However, in the Views hierarchy, this SubmenuView is not a child of the
  // MenuItemView. This confuses VoiceOver, because it expects the submenu
  // itself to be a child of the menu item. To allow VoiceOver to recognize
  // submenu items, we create a virtual child of type Menu.
  std::unique_ptr<AXVirtualView> virtual_child =
      std::make_unique<AXVirtualView>();
  virtual_child->SetRole(ax::mojom::Role::kMenu);
  GetViewAccessibility().AddVirtualChildView(std::move(virtual_child));
#endif  //  BUILDFLAG(IS_MAC)

  // Initialize the submenu indicator icon (arrow).
  submenu_arrow_image_view_ = AddChildView(std::make_unique<ImageView>());

  // Cannot have the minor icon on the right if a sub-menu is set.
  CHECK(!minor_icon_on_right_);

  // Force an update as `submenu_arrow_image_view_` needs to be updated. The
  // state is also updated when the theme changes (which is also called when
  // added to a widget).
  if (GetWidget()) {
    UpdateSelectionBasedState(ShouldPaintAsSelected(PaintMode::kNormal));
  }

  SchedulePaint();

  return submenu_.get();
}

bool MenuItemView::HasSubmenu() const {
  return (submenu_ != nullptr);
}

SubmenuView* MenuItemView::GetSubmenu() {
  return submenu_.get();
}

const SubmenuView* MenuItemView::GetSubmenu() const {
  return submenu_.get();
}

bool MenuItemView::SubmenuIsShowing() const {
  return HasSubmenu() && GetSubmenu()->IsShowing();
}

void MenuItemView::SetSubmenuId(ui::ElementIdentifier id) {
  CHECK(type_ == Type::kSubMenu || type_ == Type::kActionableSubMenu)
      << "SetSubmenuId called on menu item with type "
      << static_cast<int>(type_);
  submenu_id_ = id;
  if (submenu_) {
    submenu_->SetProperty(kElementIdentifierKey, id);
  }
}

void MenuItemView::SetTitle(const std::u16string& title) {
  if (title_ != title) {
    title_ = title;
    highlight_ranges_.clear();
  }
  invalidate_dimensions();  // Triggers preferred size recalculation.
  UpdateAccessibleKeyShortcuts();
}

void MenuItemView::SetHighlightRanges(
    std::vector<gfx::Range> highlight_ranges) {
  const size_t title_length = title_.length();
  std::erase_if(highlight_ranges, [title_length](const gfx::Range& range) {
    return !range.IsValid() || range.is_empty() || range.is_reversed() ||
           range.end() > title_length;
  });
  if (highlight_ranges_ == highlight_ranges) {
    return;
  }
  highlight_ranges_ = std::move(highlight_ranges);
  SchedulePaint();
}

void MenuItemView::SetSecondaryTitle(const std::u16string& secondary_title) {
  if (secondary_title_ == secondary_title) {
    return;
  }
  secondary_title_ = secondary_title;
  invalidate_dimensions();  // Triggers preferred size recalculation.
  GetViewAccessibility().SetDescription(secondary_title_);
}

void MenuItemView::SetIconLabelSpacing(std::optional<int> icon_label_spacing) {
  if (icon_label_spacing_ == icon_label_spacing) {
    return;
  }
  icon_label_spacing_ = icon_label_spacing;
  invalidate_dimensions();
  InvalidateLayout();
}

int MenuItemView::GetLabelTextHeight() const {
  const int text_height = GetFontList().GetHeight();
  if (secondary_title_.empty()) {
    return text_height;
  }
  return text_height + secondary_title_vertical_spacing_ +
         GetSecondaryFontList().GetHeight();
}

void MenuItemView::SetMinorText(const std::u16string& minor_text) {
  minor_text_ = minor_text;
  invalidate_dimensions();  // Triggers preferred size recalculation.
}

void MenuItemView::SetMinorTextIsUrl(bool is_url) {
  minor_text_is_url_ = is_url;
  invalidate_dimensions();  // Triggers preferred size recalculation.
}

void MenuItemView::SetMinorIcon(const ui::ImageModel& minor_icon) {
  minor_icon_ = minor_icon;
  invalidate_dimensions();  // Triggers preferred size recalculation.
}

void MenuItemView::SetMinorIconOnRight(bool minor_icon_on_right) {
  minor_icon_on_right_ = minor_icon_on_right;
  CHECK(!minor_icon_on_right_ || !submenu_arrow_image_view_);
  invalidate_dimensions();
}

void MenuItemView::SetSelected(bool selected) {
  if (selected_ == selected) {
    return;
  }

  selected_ = selected;
  if (anchor_view_) {
    if (Button* anchor_button = Button::AsButton(anchor_view_)) {
      anchor_button->SetHotTracked(selected);
    }
    if (selected) {
      anchor_view_->GetViewAccessibility().SetIsExpanded();
    } else {
      anchor_view_->GetViewAccessibility().SetIsCollapsed();
    }
  }
  UpdateAccessibleSelection();
  UpdateSelectionBasedStateIfChanged(PaintMode::kNormal);
  OnPropertyChanged(&selected_, PropertyEffects::kPaint);
}

base::CallbackListSubscription MenuItemView::AddSelectedChangedCallback(
    PropertyChangedCallback callback) {
  return AddPropertyChangedCallback(&selected_, std::move(callback));
}

void MenuItemView::SetSelectionOfActionableSubmenu(
    bool submenu_area_of_actionable_submenu_selected) {
  CHECK_EQ(Type::kActionableSubMenu, type_, base::NotFatalUntil::M163);
  if (submenu_area_of_actionable_submenu_selected_ ==
      submenu_area_of_actionable_submenu_selected) {
    return;
  }

  submenu_area_of_actionable_submenu_selected_ =
      submenu_area_of_actionable_submenu_selected;
  SchedulePaint();
}

void MenuItemView::SetTooltip(const std::u16string& tooltip, int item_id) {
  MenuItemView* item = GetMenuItemByID(item_id);
  CHECK(item, base::NotFatalUntil::M163);
  item->UpdateTooltipText(tooltip);
}

void MenuItemView::SetIcon(const ui::ImageModel& icon) {
  if (icon.IsEmpty()) {
    SetIconView(nullptr);
    return;
  }

  if (icon.IsVectorIcon()) {
    icon_color_ = icon.GetVectorIcon().color();
  }

  auto icon_view = std::make_unique<ImageView>();
  icon_view->SetImage(icon);
  SetIconView(std::move(icon_view));
}

const ui::ImageModel MenuItemView::GetIcon() const {
  return icon_view_ ? icon_view_->GetImageModel() : ui::ImageModel();
}

void MenuItemView::SetIconColor(std::optional<ui::ColorVariant> icon_color) {
  icon_color_ = icon_color;
  RefreshSelectionBasedState();
}

void MenuItemView::SetIconView(std::unique_ptr<ImageView> icon_view) {
  {
    // See comment in `update_selection_based_state_in_view_herarchy_changed_`
    // as to why setting the field and explicitly calling
    // RefreshSelectionBasedState() is necessary.
    base::AutoReset setter(
        &update_selection_based_state_in_view_herarchy_changed_, false);
    if (icon_view_) {
      RemoveChildViewT(icon_view_.ExtractAsDangling());
    }

    if (icon_view) {
      icon_view_ = AddChildView(std::move(icon_view));
    }
  }

  // Reapply disabled and selection colors to the new icon even when selection
  // state has not changed.
  RefreshSelectionBasedState();

  InvalidateLayout();
  SchedulePaint();
}

gfx::Size MenuItemView::GetIconPreferredSize() const {
  return icon_view_ ? icon_view_->GetPreferredSize({}) : gfx::Size();
}

void MenuItemView::OnDropOrSelectionStatusMayHaveChanged() {
  UpdateSelectionBasedStateIfChanged(PaintMode::kNormal);
}

void MenuItemView::OnPaint(gfx::Canvas* canvas) {
  OnPaintImpl(canvas, PaintMode::kNormal);
}

gfx::Size MenuItemView::CalculatePreferredSize(
    const SizeBounds& available_size) const {
  // If this is a container, we can just use the preferred size.
  if (IsContainer()) {
    const gfx::Insets margins = GetContainerMargins();
    gfx::Size content_size =
        children().front()->GetPreferredSize(available_size.Inset(margins));
    content_size.set_height(ApplyMinIconHeight(content_size.height()));
    content_size.Enlarge(margins.width(), margins.height());
    return content_size;
  }

  const MenuItemDimensions& dimensions(GetDimensions());
  return gfx::Size(dimensions.standard_width + dimensions.children_width,
                   dimensions.height);
}

gfx::Rect MenuItemView::GetSubmenuAreaOfActionableSubmenu() const {
  CHECK_EQ(Type::kActionableSubMenu, type_, base::NotFatalUntil::M163);
  const MenuConfig& config = MenuConfig::instance();
  return gfx::Rect(gfx::Point(vertical_separator_->bounds().right(), 0),
                   gfx::Size(config.actionable_submenu_width, height()));
}

const MenuItemView::MenuItemDimensions& MenuItemView::GetDimensions() const {
  if (!is_dimensions_valid()) {
    dimensions_ = CalculateDimensions();
  }
  CHECK(is_dimensions_valid(), base::NotFatalUntil::M163);
  return dimensions_;
}

int MenuItemView::GetContentStart() const {
  if (GetBorder()) {
    return GetInsets().left();
  }
  const MenuConfig& config = MenuConfig::instance();
  const auto* const controller = GetMenuController();
  return GetItemHorizontalBorder() +
         ((controller && controller->use_ash_system_ui_layout())
              ? config.touchable_item_horizontal_padding
              : config.item_horizontal_padding);
}

int MenuItemView::GetDefaultIconLabelSpacing() const {
  const MenuConfig& config = MenuConfig::instance();
  const auto* const controller = GetMenuController();
  return (controller && controller->use_ash_system_ui_layout())
             ? config.touchable_item_horizontal_padding
             : config.icon_label_spacing;
}

int MenuItemView::GetTrailingPadding() const {
  if (GetBorder()) {
    return GetInsets().right();
  }
  return GetItemHorizontalBorder() +
         MenuConfig::instance().item_horizontal_padding;
}

void MenuItemView::SetController(MenuController* controller) {
  // Only the root holds the controller; everything else goes through
  // GetMenuController(), which walks up to the root.
  CHECK(!parent_menu_item_);
  if (controller) {
    controller_ = controller->AsWeakPtr();
  } else {
    controller_.reset();
  }
}

MenuController* MenuItemView::GetMenuController() {
  return GetRootMenuItem()->controller_.get();
}

const MenuController* MenuItemView::GetMenuController() const {
  return GetRootMenuItem()->controller_.get();
}

MenuDelegate* MenuItemView::GetDelegate() {
  return const_cast<MenuDelegate*>(std::as_const(*this).GetDelegate());
}

const MenuDelegate* MenuItemView::GetDelegate() const {
  const auto* const root = GetRootMenuItem();
  return root ? root->delegate_ : nullptr;
}

MenuItemView* MenuItemView::GetRootMenuItem() {
  return const_cast<MenuItemView*>(std::as_const(*this).GetRootMenuItem());
}

const MenuItemView* MenuItemView::GetRootMenuItem() const {
  const MenuItemView* item = this;
  while (item->parent_menu_item_) {
    item = item->parent_menu_item_;
  }
  return item;
}

char16_t MenuItemView::GetMnemonic() {
  if (!GetRootMenuItem()->has_mnemonics_ ||
      !MenuConfig::instance().use_mnemonics || !may_have_mnemonics()) {
    return 0;
  }

  size_t index = 0;
  do {
    index = title_.find('&', index);
    if (index != std::u16string::npos) {
      if (index + 1 != title_.size() && title_[index + 1] != '&') {
        char16_t char_array[] = {title_[index + 1], 0};
        // TODO(jshin): What about Turkish locale? See http://crbug.com/81719.
        // If the mnemonic is capital I and the UI language is Turkish,
        // lowercasing it results in 'small dotless i', which is different
        // from a 'dotted i'. Similar issues may exist for az and lt locales.
        return base::i18n::ToLower(char_array)[0];
      }
      // "&&" shows a literal "&" and isn't a mnemonic marker. Skip both
      // characters, so the second "&" isn't read as a marker for the next one.
      index += 2;
    }
  } while (index != std::u16string::npos);
  return 0;
}

MenuItemView* MenuItemView::GetMenuItemByID(int id) {
  if (GetCommand() == id) {
    return this;
  }
  if (!HasSubmenu()) {
    return nullptr;
  }
  for (MenuItemView* item : GetSubmenu()->GetMenuItems()) {
    MenuItemView* result = item->GetMenuItemByID(id);
    if (result) {
      return result;
    }
  }
  return nullptr;
}

void MenuItemView::ChildrenChanged() {
  if (MenuController* const controller = GetMenuController()) {
    MenuController::ScopedDeletionGuard controller_guard(
        controller->AsWeakPtr());
    // Detach before `controller_guard` runs deferred destructions.
    ViewGuard self_guard(*this);
    absl::Cleanup flush_removed_items = [&] {
      for (auto& item : std::exchange(removed_items_, {})) {
        controller->DeferViewDestruction(
            base::WrapUnique(item.ExtractAsDangling().get()));
      }
    };
    // Null `GetMenuController()` means `this` was detached or closed.
    auto should_abort = [&] {
      return controller->destroy_pending_ || !GetMenuController();
    };

    UpdateEmptyMenusAndMetrics();
    if (should_abort()) {
      return;
    }

    // The border has no bottom inset while the last item is a highlighted
    // footnote, so it must follow the items before the bounds are recomputed.
    if (submenu_) {
      if (MenuScrollViewContainer* const container =
              submenu_->scroll_view_container()) {
        container->UpdateBorderForFootnote();
      }
    }

    // Certain accessibility callbacks could destroy the menu indirectly through
    // activation changes.
    controller->MenuChildrenChanged(this);
    if (should_abort()) {
      return;
    }

    if (submenu_) {
      // Force a paint and a synchronous layout. This needs a synchronous layout
      // as UpdateSubmenuSelection() looks at bounds. This handles the case of
      // the top level window's size remaining the same, resulting in no change
      // to the submenu's size and no layout.
      if (MenuScrollViewContainer* const container =
              submenu_->scroll_view_container()) {
        container->DeprecatedLayoutImmediately(
            DeprecatedLayoutImmediatelyPassKey());
        container->SchedulePaint();
      } else {
        submenu_->DeprecatedLayoutImmediately(
            DeprecatedLayoutImmediatelyPassKey());
        submenu_->SchedulePaint();
      }
      controller->UpdateSubmenuSelection(submenu_.get());
    }
    return;
  }

  for (auto& item : std::exchange(removed_items_, {})) {
    delete item.ExtractAsDangling();
  }
}

ProposedLayout MenuItemView::CalculateProposedLayout(
    const SizeBounds& size_bounds) const {
  ProposedLayout layout;
  CHECK(size_bounds.is_fully_bounded(), base::NotFatalUntil::M163);
  layout.host_size =
      gfx::Size(size_bounds.width().value(), size_bounds.height().value());

  if (children().empty()) {
    return layout;
  }

  if (IsContainer()) {
    // This MenuItemView is acting as a thin wrapper around the sole child view,
    // and the size has already been set appropriately for the child's preferred
    // size and margins. The child's bounds can simply be set to the content
    // bounds, less the margins.
    gfx::Rect bounds = GetContentsBounds();
    bounds.Inset(GetContainerMargins());
    layout.child_layouts.emplace_back(children().front(),
                                      children().front()->GetVisible(), bounds);
  } else {
    // Child views are laid out right aligned and given the full height of the
    // row, which excludes the background's padding. To right align start with
    // the last view and progress to the first.
    gfx::Rect row(layout.host_size);
    row.Inset(GetBackgroundPadding());
    const SubmenuView* const submenu = GetContainingSubmenu();
    int child_end =
        layout.host_size.width() -
        (children_use_full_width_ ? 0 : submenu->trailing_padding());
    for (View* child : std::views::reverse(children())) {
      if (icon_view_ == child) {
        continue;
      }
      if (radio_check_image_view_ == child) {
        continue;
      }
      if (submenu_arrow_image_view_ == child) {
        continue;
      }
      if (vertical_separator_ == child) {
        continue;
      }
      int width = child->GetPreferredSize({}).width();
      layout.child_layouts.emplace_back(
          child, child->GetVisible(),
          gfx::Rect(child_end - width, row.y(), width, row.height()));
      child_end -= width + kChildHorizontalPadding;
    }

    // Position the icons.
    const MenuConfig& config = MenuConfig::instance();

    if (radio_check_image_view_) {
      const int x = CalculateIconX(radio_check_image_view_);
      const int y = CalculateIconY(row, kMenuCheckSize);
      layout.child_layouts.emplace_back(
          radio_check_image_view_.get(), radio_check_image_view_->GetVisible(),
          gfx::Rect(x, y, kMenuCheckSize, kMenuCheckSize));
    }
    if (icon_view_) {
      const gfx::Size preferred_size = icon_view_->GetPreferredSize({});
      const int x = CalculateIconX(icon_view_);
      const int y = CalculateIconY(row, preferred_size.height());
      layout.child_layouts.emplace_back(
          icon_view_.get(), icon_view_->GetVisible(),
          gfx::Rect(x, y, preferred_size.width(), preferred_size.height()));
    }

    if (submenu_arrow_image_view_) {
      const int right_border =
          submenu->trailing_padding() - config.item_horizontal_padding +
          (type_ == Type::kActionableSubMenu
               ? config.actionable_submenu_arrow_to_edge_padding
               : config.arrow_to_edge_padding);
      const int x = layout.host_size.width() - right_border - config.arrow_size;
      const int y = row.y() + (row.height() - config.arrow_size) / 2;
      layout.child_layouts.emplace_back(
          submenu_arrow_image_view_.get(),
          submenu_arrow_image_view_->GetVisible(),
          gfx::Rect(x, y, config.arrow_size, config.arrow_size));
    }

    if (vertical_separator_) {
      const gfx::Size preferred_size =
          vertical_separator_->GetPreferredSize({});
      const int x = layout.host_size.width() - config.actionable_submenu_width -
                    config.actionable_submenu_vertical_separator_width;
      const int y = row.y() + (row.height() - preferred_size.height()) / 2;
      layout.child_layouts.emplace_back(
          vertical_separator_.get(), vertical_separator_->GetVisible(),
          gfx::Rect(x, y, preferred_size.width(), preferred_size.height()));
    }
  }

  return layout;
}

bool MenuItemView::ShouldShowMnemonics() const {
  const MenuItemView* root = GetRootMenuItem();
  return root->has_mnemonics_ &&
         (MenuConfig::instance().show_mnemonics || root->show_mnemonics_);
}

void MenuItemView::SetForcedVisualSelection(bool selected) {
  if (selected == forced_visual_selection_) {
    return;
  }

  forced_visual_selection_ = selected;
  UpdateSelectionBasedStateIfChanged(PaintMode::kNormal);
  SchedulePaint();
}

void MenuItemView::SetBottomCornersRadius(int lower_left_radius,
                                          int lower_right_radius) {
  CHECK_EQ(Type::kHighlighted, type_, base::NotFatalUntil::M163);
  bottom_rounded_corners_ =
      gfx::RoundedCornersF(0, 0, lower_left_radius, lower_right_radius);
  invalidate_dimensions();  // Triggers preferred size recalculation.
}

void MenuItemView::SetAlerted() {
  is_alerted_ = true;
  SchedulePaint();
}

bool MenuItemView::IsTraversableByKeyboard() const {
  const ui::AXMode mode = ui::AXPlatform::GetInstance().GetMode();
  // Disabled items are traversable with assistive technology so they can be
  // discovered. Titles (section headers) aren't actionable, so they require
  // screen-reader-class AT (kScreenReader, which also covers magnifiers).
  // kNativeAPIs alone is often set on Windows by tools that aren't AT.
  const bool ignore_enabled = type_ == Type::kTitle
                                  ? mode.has_mode(ui::AXMode::kScreenReader)
                                  : mode.has_mode(ui::AXMode::kNativeAPIs);
  return GetVisible() && (ignore_enabled || GetEnabledInViewsSubtree());
}

int MenuItemView::GetItemHorizontalBorder() const {
  const auto* const controller = GetMenuController();
  const MenuConfig& config = MenuConfig::instance();
  return (controller && controller->use_ash_system_ui_layout())
             ? config.ash_item_horizontal_border_padding
             : config.item_horizontal_border_padding;
}

MenuItemView::MenuItemView(MenuItemView* parent,
                           int command,
                           MenuItemView::Type type)
    : MenuItemView(parent, command, type, /* delegate */ nullptr) {}

MenuItemView::MenuItemView(MenuItemView* parent,
                           int command,
                           Type type,
                           MenuDelegate* delegate)
    : delegate_(delegate),
      parent_menu_item_(parent),
      type_(type),
      command_(command) {
  GetViewAccessibility().set_needs_ax_tree_manager(true);
  UpdateAccessibleRole();
  UpdateAccessibleHasPopup();
  if (type_ == Type::kCheckbox || type_ == Type::kRadio) {
    radio_check_image_view_ = AddChildView(std::make_unique<ImageView>());
    bool show_check_radio_icon =
        type_ == Type::kRadio || (type_ == Type::kCheckbox && GetDelegate() &&
                                  GetDelegate()->IsItemChecked(GetCommand()));
    radio_check_image_view_->SetVisible(show_check_radio_icon);
    radio_check_image_view_->SetCanProcessEventsWithinSubtree(false);
    UpdateAccessibleCheckedState();
  }

  if (type_ == Type::kActionableSubMenu) {
    vertical_separator_ = AddChildView(std::make_unique<VerticalSeparator>());
  }

  // Don't request enabled status from the root menu item as it is just
  // a container for real items. kEmpty items will be disabled.
  MenuDelegate* root_delegate = GetDelegate();
  if (parent && type != Type::kEmpty && root_delegate) {
    SetEnabled(root_delegate->IsCommandEnabled(command));
  }
  SetLayoutManager(std::make_unique<DelegatingLayoutManager>(this));

  visible_changed_callback_ = AddVisibleChangedCallback(base::BindRepeating(
      &MenuItemView::UpdateAccessibleSelection, base::Unretained(this)));
  enabled_changed_callback_ =
      AddEnabledInViewsSubtreeChangedCallback(base::BindRepeating(
          [](MenuItemView* item) {
            item->UpdateAccessibleSelection();
            item->UpdateAccessibleDefaultActionVerb();
            item->RefreshSelectionBasedState();
          },
          base::Unretained(this)));

  UpdateAccessibleSelection();
  UpdateAccessibleKeyShortcuts();
  UpdateAccessibleDefaultActionVerb();
  UpdateAccessibleExpandedCollapsedState();

  UpdateTooltipText();
}

void MenuItemView::PrepareForRun(bool has_mnemonics, bool show_mnemonics) {
  // Currently we only support showing the root.
  // TODO(crbug.com/586323130): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(!parent_menu_item_);

  // Force us to have a submenu.
  CreateSubmenu();
  actual_menu_position_ = requested_menu_position_;
  canceled_ = false;

  has_mnemonics_ = has_mnemonics;
  show_mnemonics_ = has_mnemonics && show_mnemonics;

  UpdateEmptyMenusAndMetrics();

  // Update accessible key shortcuts for all menu items when root's
  // `has_mnemonics_` changes.
  for (MenuItemView* item : GetSubmenu()->GetMenuItems()) {
    item->UpdateAccessibleKeyShortcuts();
  }
}

int MenuItemView::GetDrawStringFlags() const {
  int flags = base::i18n::IsRTL() ? gfx::Canvas::TEXT_ALIGN_RIGHT
                                  : gfx::Canvas::TEXT_ALIGN_LEFT;

  if (GetRootMenuItem()->has_mnemonics_ && may_have_mnemonics()) {
    flags |= ShouldShowMnemonics() ? gfx::Canvas::SHOW_PREFIX
                                   : gfx::Canvas::HIDE_PREFIX;
  }
  return flags;
}

const gfx::FontList MenuItemView::GetFontList() const {
  if (const MenuDelegate* delegate = GetDelegate()) {
    if (const gfx::FontList* font_list =
            delegate->GetLabelFontList(GetCommand())) {
      return *font_list;
    }
  }
  auto* menu_controller = GetMenuController();
  if (menu_controller && menu_controller->use_ash_system_ui_layout()) {
    return TypographyProvider::Get().GetFont(style::CONTEXT_TOUCH_MENU,
                                             style::STYLE_PRIMARY);
  }
  return menu_controller && menu_controller->IsContextMenu()
             ? MenuConfig::instance().context_menu_font_list
             : MenuConfig::instance().font_list;
}

const gfx::FontList MenuItemView::GetSecondaryFontList() const {
  if (const MenuDelegate* delegate = GetDelegate()) {
    if (const gfx::FontList* font_list =
            delegate->GetSecondaryLabelFontList(GetCommand())) {
      return *font_list;
    }
  }
  return GetFontList();
}

const std::optional<SkColor> MenuItemView::GetMenuLabelColor() const {
  if (const MenuDelegate* delegate = GetDelegate()) {
    if (const auto& label_color = delegate->GetLabelColor(GetCommand())) {
      return label_color;
    }
  }
  return std::nullopt;
}

void MenuItemView::UpdateEmptyMenusAndMetrics() {
  CHECK(HasSubmenu());

  // Null before a controller is attached (e.g. `PrepareForRun()`).
  MenuController* const controller = GetMenuController();
  std::optional<MenuController::ScopedDeletionGuard> controller_guard;
  if (controller) {
    controller_guard.emplace(controller->AsWeakPtr());
  }

  // Remove any existing empty menu items, and see whether that leaves any other
  // visible items. Copy the children, since we may mutate them as we go.
  const Views children = submenu_->children();
  bool has_visible_menu_items = false;

  // Making changes to selection, accessible text, etc. can cause `this` to be
  // deleted via malicious or poorly-coded accessibility callbacks. Rather than
  // risk the entire tree being deleted out from under us (and having to check
  // the validity of all pointers in every call triggered below), just CHECK()
  // if `this` disappears under us. Declared after `controller_guard` so it
  // detaches before deferred destruction runs on unwind.
  ViewGuard guard(*this);

  for (View* child : children) {
    MenuItemView* const child_menu = AsViewClass<MenuItemView>(child);
    if (!child_menu) {
      continue;
    }
    if (IsViewClass<EmptyMenuMenuItem>(child)) {
      const bool selected = child_menu->IsSelected();
      // Prevent view destruction until selection is updated.
      // We remove the child before updating selection in case of re-entrancy.
      std::unique_ptr<View> removed_child = submenu_->RemoveChildViewT(child);
      if (selected) {
        CHECK(controller);
        // Update selection to this menu before deleting the currently
        // selected child.
        controller->SetSelection(this,
                                 MenuController::SELECTION_UPDATE_IMMEDIATELY);
      }
      if (controller) {
        controller->DeferViewDestruction(std::move(removed_child));
        if (controller->destroy_pending_ || !GetMenuController()) {
          return;
        }
      }
      // TODO(https://crbug.com/537701460): Remove after SubmenuView gets a
      // proper layout.
      submenu_->InvalidateLayout();
    } else {
      has_visible_menu_items |= child->GetVisible();
    }
  }

  if (!has_visible_menu_items && submenu_->scroll_view_container()) {
    has_visible_menu_items =
        std::ranges::any_of(submenu_->GetMenuItems(), &View::GetVisible);
  }

  // Now add back an empty menu item if need be.
  if (!has_visible_menu_items) {
    submenu_->AddChildViewAt(std::make_unique<EmptyMenuMenuItem>(this), 0);
    submenu_->InvalidateLayout();  // Ideally the submenu would have a layout
                                   // manager that would do this automatically.
  }

  submenu_->UpdateMenuPartSizes();
}

void MenuItemView::AdjustBoundsForRTLUI(gfx::Rect* rect) const {
  rect->set_x(GetMirroredXForRect(*rect));
}

void MenuItemView::PaintForDrag(gfx::Canvas* canvas) {
  // Selection state may change when painting a drag operation. Set state for
  // a drag operation, paint, and then set state back to non-drag (normal)
  // state.
  UpdateSelectionBasedStateIfChanged(PaintMode::kForDrag);
  OnPaintImpl(canvas, PaintMode::kForDrag);
  UpdateSelectionBasedStateIfChanged(PaintMode::kNormal);
}

void MenuItemView::OnPaintImpl(gfx::Canvas* canvas, PaintMode mode) {
  const bool paint_as_selected = ShouldPaintAsSelected(mode);
  // If these are out of sync, UpdateSelectionBasedStateIfChanged() was not
  // called.
  CHECK_EQ(paint_as_selected, last_paint_as_selected_,
           base::NotFatalUntil::M163);

  // Render the background. MenuScrollViewContainer draws the menu background,
  // so this only paints it for drag images and when the item should look
  // different, e.g. when selected.
  PaintBackground(canvas, mode, paint_as_selected);

  const Colors colors = CalculateColors(paint_as_selected);

  // The content is centered in the row, inside the background's padding.
  gfx::Rect row(size());
  row.Inset(GetBackgroundPadding());

  // Paint the icon for drag handles. In normal mode, the icon is painted by
  // View::PaintChildren().
  if (icon_view_ && icon_view_->GetVisible() && mode == PaintMode::kForDrag) {
    const gfx::Size preferred_size = icon_view_->GetPreferredSize({});
    // Use the shared helper functions to determine the icon coordinates.
    const int x = CalculateIconX(icon_view_);
    const int y = CalculateIconY(row, preferred_size.height());
    gfx::Rect icon_bounds(x, y, preferred_size.width(),
                          preferred_size.height());
    AdjustBoundsForRTLUI(&icon_bounds);

    const gfx::ImageSkia image =
        icon_view_->GetImageModel().Rasterize(GetColorProvider());
    if (!image.isNull()) {
      cc::PaintFlags paint_flags;
      canvas->DrawImageInt(image, icon_bounds.x(), icon_bounds.y(),
                           paint_flags);
    }
  }

  const gfx::FontList& font_list = GetFontList();
  const int text_height = font_list.GetHeight();
  const int top_margin = CalculateTitleY(row);

  // Render the foreground.
  const SubmenuView* const submenu = GetContainingSubmenu();
  int accel_width = submenu->max_minor_text_width();
  int label_start = GetLabelStartForThisItem();

  int width =
      this->width() - submenu->trailing_padding() - accel_width - label_start;
  gfx::Rect text_bounds(label_start, top_margin, width, text_height);
  text_bounds.set_x(GetMirroredXForRect(text_bounds));
  int flags = GetDrawStringFlags();
  if (mode == PaintMode::kForDrag) {
    flags |= gfx::Canvas::NO_SUBPIXEL_RENDERING;
  }
  PaintTitle(canvas, font_list, colors.fg_color, text_bounds, flags);

  // The rest should be drawn with the minor foreground color.
  if (!secondary_title().empty()) {
    const gfx::FontList& secondary_font_list = GetSecondaryFontList();
    text_bounds.set_y(text_bounds.y() + text_height +
                      secondary_title_vertical_spacing_);
    text_bounds.set_height(secondary_font_list.GetHeight());
    canvas->DrawStringRectWithFlags(secondary_title(), secondary_font_list,
                                    colors.minor_fg_color, text_bounds, flags);
  }

  if (new_badge_type_.has_value()) {
    BadgePainter::PaintBadge(
        canvas, this,
        label_start + gfx::GetStringWidth(title(), font_list) +
            BadgePainter::kBadgeHorizontalMargin,
        top_margin, GetBadgeString(new_badge_type_.value()), font_list);
  }

  PaintMinorIconAndText(canvas, colors.minor_fg_color);
}

void MenuItemView::PaintBackground(gfx::Canvas* canvas,
                                   PaintMode mode,
                                   bool paint_as_selected) {
  // A drag image has no MenuScrollViewContainer behind it, so paint the menu
  // background. Otherwise only the text is drawn, which may be unreadable over
  // the content below the drag (e.g. light text in dark mode).
  if (mode == PaintMode::kForDrag) {
    canvas->DrawColor(GetColorProvider()->GetColor(ui::kColorMenuBackground));
  }

  // The background's shape, which the highlight may be clipped to below.
  SkRRect background_rrect;
  if (menu_item_background_.has_value()) {
    MenuItemBackground background_info = menu_item_background_.value();
    const int horizontal_margin =
        background_info.horizontal_margin.value_or(GetItemHorizontalBorder());
    gfx::Rect bounds = GetLocalBounds();
    bounds.Inset(gfx::Insets::VH(0, horizontal_margin));
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kFill_Style);
    flags.setColor(
        GetColorProvider()->GetColor(background_info.background_color_id));

    SkVector radii[4] = {
        {SkIntToScalar(background_info.top_radius),
         SkIntToScalar(background_info.top_radius)},
        {SkIntToScalar(background_info.top_radius),
         SkIntToScalar(background_info.top_radius)},
        {SkIntToScalar(background_info.bottom_radius),
         SkIntToScalar(background_info.bottom_radius)},
        {SkIntToScalar(background_info.bottom_radius),
         SkIntToScalar(background_info.bottom_radius)},
    };
    background_rrect.setRectRadii(gfx::RectToSkRect(bounds), radii);
    canvas->sk_canvas()->drawRRect(background_rrect, flags);
  }
  const auto& config = MenuConfig::instance();
  if (type_ == Type::kHighlighted || is_alerted_ ||
      (paint_as_selected && selected_color_id_.has_value())) {
    SkColor color = gfx::kPlaceholderColor;

    ui::ColorProvider* color_provider = GetColorProvider();
    if (type_ == Type::kHighlighted ||
        (paint_as_selected && selected_color_id_.has_value())) {
      const ui::ColorId color_id = selected_color_id_.value_or(
          paint_as_selected ? ui::kColorMenuItemBackgroundSelected
                            : ui::kColorMenuItemBackgroundHighlighted);
      color = color_provider->GetColor(color_id);
    } else {
      const auto* animation = GetMenuController()->GetAlertAnimation();
      color = gfx::Tween::ColorValueBetween(
          animation->GetCurrentValue(),
          color_provider->GetColor(ui::kColorMenuItemBackgroundAlertedInitial),
          color_provider->GetColor(ui::kColorMenuItemBackgroundAlertedTarget));
    }

    CHECK_NE(color, gfx::kPlaceholderColor, base::NotFatalUntil::M163);

    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kFill_Style);
    flags.setColor(color);

    // Note that `bottom_rounded_corners_` should only be set when the
    // highlighted item is at the bottom of the menu.
    gfx::RectF highlight_bounds(GetLocalBounds());
    SkVector radii[4]{{0, 0}, {0, 0}, {0, 0}, {0, 0}};
    bool clip_to_background = false;
    if (menu_item_background_.has_value()) {
      // The highlight covers only the row, not the background's padding.
      highlight_bounds.Inset(gfx::InsetsF(GetHighlightInsets()));
      const SkScalar top_r = SkIntToScalar(menu_item_background_->top_radius);
      const SkScalar bot_r =
          SkIntToScalar(menu_item_background_->bottom_radius);
      radii[0] = {top_r, top_r};
      radii[1] = {top_r, top_r};
      radii[2] = {bot_r, bot_r};
      radii[3] = {bot_r, bot_r};
      // Padding next to a rounded corner moves the row's corner inside the
      // curve, where the background's radius no longer fits the row.
      clip_to_background =
          (menu_item_background_->top_padding > 0 && top_r > 0) ||
          (menu_item_background_->bottom_padding > 0 && bot_r > 0);
    } else {
      radii[2].set(bottom_rounded_corners_.lower_right(),
                   bottom_rounded_corners_.lower_right());
      radii[3].set(bottom_rounded_corners_.lower_left(),
                   bottom_rounded_corners_.lower_left());
    }

    if (clip_to_background) {
      // Draw a plain rect clipped to the background, so the highlight follows
      // the background's curve.
      gfx::ScopedCanvas scoped_canvas(canvas);
      canvas->sk_canvas()->clipRRect(background_rrect, /*do_anti_alias=*/true);
      canvas->sk_canvas()->drawRect(gfx::RectFToSkRect(highlight_bounds),
                                    flags);
    } else {
      SkRRect rounded_rect;
      rounded_rect.setRectRadii(gfx::RectFToSkRect(highlight_bounds), radii);
      canvas->sk_canvas()->drawRRect(rounded_rect, flags);
    }
  } else if (paint_as_selected) {
    gfx::Rect item_bounds = GetLocalBounds();
    item_bounds.Inset(GetHighlightInsets());
    if (type_ == Type::kActionableSubMenu) {
      if (submenu_area_of_actionable_submenu_selected_) {
        item_bounds = GetSubmenuAreaOfActionableSubmenu();
      } else {
        item_bounds.set_width(item_bounds.width() -
                              config.actionable_submenu_width - 1);
      }
    }
    AdjustBoundsForRTLUI(&item_bounds);

    ui::NativeTheme::MenuItemExtraParams menu_item_extra_params;
    menu_item_extra_params.corner_radius = config.item_corner_radius;
    GetNativeTheme()->Paint(
        canvas->sk_canvas(), GetColorProvider(),
        ui::NativeTheme::kMenuItemBackground, ui::NativeTheme::kHovered,
        item_bounds, ui::NativeTheme::ExtraParams(menu_item_extra_params));
  }
}

void MenuItemView::PaintTitle(gfx::Canvas* canvas,
                              const gfx::FontList& font_list,
                              SkColor color,
                              const gfx::Rect& bounds,
                              int flags) {
  if (!highlight_ranges_.empty()) {
    std::unique_ptr<gfx::RenderText> render_text =
        gfx::RenderText::CreateRenderText();
    render_text->SetText(title());
    render_text->SetFontList(font_list);
    render_text->SetColor(color);
    render_text->SetDisplayRect(bounds);
    render_text->SetHorizontalAlignment((flags & gfx::Canvas::TEXT_ALIGN_RIGHT)
                                            ? gfx::ALIGN_RIGHT
                                            : gfx::ALIGN_LEFT);
    render_text->SetElideBehavior(gfx::ELIDE_TAIL);
    render_text->set_subpixel_rendering_suppressed(
        (flags & gfx::Canvas::NO_SUBPIXEL_RENDERING) != 0);
    for (const gfx::Range& range : highlight_ranges_) {
      render_text->ApplyWeight(gfx::Font::Weight::BOLD, range);
    }
    render_text->Draw(canvas);
    return;
  }
  canvas->DrawStringRectWithFlags(title(), font_list, color, bounds, flags);
}

void MenuItemView::PaintMinorIconAndText(gfx::Canvas* canvas, SkColor color) {
  const std::u16string minor_text = GetMinorText();
  if (minor_text.empty() && minor_icon_.IsEmpty()) {
    return;
  }

  const SubmenuView* const submenu = GetContainingSubmenu();
  const int max_minor_text_width = submenu->max_minor_text_width();
  const MenuConfig& config = MenuConfig::instance();
  const int vertical_margin = GetVerticalMargin();
  const int submenu_arrow_width =
      submenu_arrow_image_view_
          ? submenu_arrow_image_view_->width() + config.item_horizontal_padding
          : 0;
  const int minor_icon_width =
      !minor_icon_.IsEmpty()
          ? minor_icon_.Size().width() +
                (minor_text.empty() ? 0 : config.item_horizontal_padding)
          : 0;

  std::unique_ptr<gfx::RenderText> render_text =
      gfx::RenderText::CreateRenderText();

  // Center the minor text and icon in the row, inside the background padding.
  const gfx::Insets padding = GetBackgroundPadding();
  gfx::Rect minor_text_bounds(
      width() - submenu->trailing_padding() - max_minor_text_width,
      padding.top() + vertical_margin,
      max_minor_text_width - submenu_arrow_width -
          (minor_icon_on_right_ ? minor_icon_width : 0),
      height() - padding.height() - vertical_margin * 2);
  minor_text_bounds.set_x(GetMirroredXForRect(minor_text_bounds));

  auto paint_minor_icon = [&](bool paint_on_right) {
    if (!minor_icon_.IsEmpty()) {
      const gfx::ImageSkia image = minor_icon_.Rasterize(GetColorProvider());

      const int padding =
          minor_text.empty() ? 0 : config.item_horizontal_padding;
      const int image_x =
          (paint_on_right)
              ? GetMirroredRect(minor_text_bounds).right() + padding
              : GetMirroredRect(minor_text_bounds).right() -
                    render_text->GetContentWidth() - padding - image.width();
      const int image_y = minor_text_bounds.y() +
                          (minor_text_bounds.height() - image.height()) / 2;
      canvas->DrawImageInt(
          image, GetMirroredXWithWidthInView(image_x, image.width()), image_y);
    }
  };

  if (!minor_text.empty()) {
    render_text->SetText(minor_text);
    render_text->SetFontList(GetFontList());
    render_text->SetColor(color);
    render_text->SetDisplayRect(minor_text_bounds);
    render_text->SetHorizontalAlignment(base::i18n::IsRTL() ? gfx::ALIGN_LEFT
                                                            : gfx::ALIGN_RIGHT);
    if (GetMinorTextIsUrl()) {
      render_text->SetDirectionalityMode(gfx::DIRECTIONALITY_AS_URL);
    }
    render_text->Draw(canvas);
  }

  paint_minor_icon(minor_icon_on_right_);
}

SkColor MenuItemView::GetTextColor(bool minor, bool paint_as_selected) const {
  // Use a custom color if provided by the controller. If the item is selected,
  // use the default color.
  if (!paint_as_selected && foreground_color_id_.has_value()) {
    return GetColorProvider()->GetColor(foreground_color_id_.value());
  }

  // If the menu item is highlighted and a custom selected color and foreground
  // color have been set, use the custom foreground color. Otherwise, use the
  // default color.
  if (paint_as_selected && selected_color_id_.has_value() &&
      foreground_color_id_.has_value()) {
    return GetColorProvider()->GetColor(foreground_color_id_.value());
  }

  style::TextContext context =
      GetMenuController() && GetMenuController()->use_ash_system_ui_layout()
          ? style::CONTEXT_TOUCH_MENU
          : style::CONTEXT_MENU;

  style::TextStyle text_style = style::STYLE_PRIMARY;
  if (type_ == Type::kHighlighted) {
    text_style = style::STYLE_HIGHLIGHTED;
  } else if (!GetEnabledInViewsSubtree()) {
    text_style = style::STYLE_DISABLED;
  } else if (paint_as_selected) {
    text_style = style::STYLE_SELECTED;
  } else if (minor) {
    text_style = style::STYLE_SECONDARY;
  }

  return GetColorProvider()->GetColor(
      TypographyProvider::Get().GetColorId(context, text_style));
}

MenuItemView::Colors MenuItemView::CalculateColors(
    bool paint_as_selected) const {
  const std::optional<SkColor> label_color_from_delegate = GetMenuLabelColor();
  Colors colors;
  colors.fg_color = label_color_from_delegate
                        ? *label_color_from_delegate
                        : GetTextColor(/*minor=*/false, paint_as_selected);
  colors.icon_color = color_utils::DeriveDefaultIconColor(colors.fg_color);
  colors.minor_fg_color = GetTextColor(/*minor=*/true, paint_as_selected);
  return colors;
}

std::u16string MenuItemView::CalculateAccessibleName() const {
  std::u16string item_text = View::GetViewAccessibility().GetCachedName();
  if (!item_text.empty()) {
    return item_text;
  }

  return CalculateDefaultAccessibleName();
}

std::u16string MenuItemView::CalculateDefaultAccessibleName() const {
  std::u16string item_text;
  // Use the default accessible name if none is provided.
  if (IsContainer()) {
    // The first child is taking over, just use its accessible name instead of
    // |title_|.
    View* child = children().front();
    item_text = child->GetViewAccessibility().GetCachedName();
  } else {
    item_text = title_;
  }

  return GetAccessibleNameForMenuItem(item_text, GetMinorText(),
                                      new_badge_type_, may_have_mnemonics_);
}

void MenuItemView::DestroyAllMenuHosts() {
  if (!HasSubmenu()) {
    return;
  }

  submenu_->Close();
  for (MenuItemView* item : submenu_->GetMenuItems()) {
    item->DestroyAllMenuHosts();
  }
}

gfx::Size MenuItemView::GetChildPreferredSize() const {
  if (children().empty()) {
    return gfx::Size();
  }

  if (IsContainer()) {
    return children().front()->GetPreferredSize({});
  }

  const auto add_width = [this](int width, const View* child) {
    if (child == icon_view_ || child == radio_check_image_view_ ||
        child == submenu_arrow_image_view_ || child == vertical_separator_) {
      return width;
    }
    if (width) {
      width += kChildHorizontalPadding;
    }
    return width + child->GetPreferredSize({}).width();
  };
  const int width =
      std::accumulate(children().cbegin(), children().cend(), 0, add_width);

  // If there is no icon view it returns a height of 0 to indicate that
  // we should use the title height instead.
  const int height = icon_view_ ? icon_view_->GetPreferredSize({}).height() : 0;

  return gfx::Size(width, height);
}

MenuItemView::MenuItemDimensions MenuItemView::CalculateDimensions() const {
  const gfx::Size child_size = GetChildPreferredSize();
  const bool use_ash_system_ui_layout =
      GetMenuController() && GetMenuController()->use_ash_system_ui_layout();

  MenuItemDimensions dimensions;
  dimensions.children_width = child_size.width();
  const MenuConfig& config = MenuConfig::instance();
  dimensions.height = use_ash_system_ui_layout ? config.touchable_menu_height
                                               : child_size.height();

  // In the container case, only the child size plus margins need to be
  // considered.
  if (IsContainer()) {
    const gfx::Insets margins = GetContainerMargins();
    dimensions.height =
        ApplyMinIconHeight(dimensions.height) + margins.height();
    dimensions.children_width += margins.width();
    ApplyMinimumDimensions(&dimensions);
    return dimensions;
  }

  const gfx::FontList& font_list = GetFontList();
  const int title_width = gfx::GetStringWidth(title_, font_list);
  int badge_width = 0;
  if (new_badge_type_.has_value()) {
    badge_width = BadgePainter::kBadgeHorizontalMargin +
                  views::BadgePainter::GetBadgeSize(
                      GetBadgeString(new_badge_type_.value()), font_list)
                      .width();
  }
  const int secondary_width =
      secondary_title_.empty()
          ? 0
          : gfx::GetStringWidth(secondary_title_, GetSecondaryFontList());
  const int label_width = std::max(title_width + badge_width, secondary_width);
  dimensions.standard_width = GetLabelStartForThisItem() + label_width +
                              GetContainingSubmenu()->trailing_padding();
  // Add additional padding to ensure that titles have enough space between
  // themselves and child views.
  if (label_width && dimensions.children_width) {
    dimensions.standard_width += LayoutProvider::Get()->GetDistanceMetric(
        views::DISTANCE_RELATED_LABEL_HORIZONTAL);
  }

  if (use_ash_system_ui_layout) {
    // Calculate total item width to make sure the current |title_|
    // has enough room within the context menu.
    dimensions.standard_width =
        std::clamp(dimensions.standard_width, config.touchable_menu_min_width,
                   config.touchable_menu_max_width);

    if (icon_view_) {
      dimensions.height =
          std::max(dimensions.height,
                   icon_view_->GetPreferredSize({}).height() +
                       2 * config.vertical_touchable_menu_item_padding);
    }
    dimensions.height += GetBackgroundPadding().height();
    return dimensions;
  }

  const int vertical_margins = GetTopMargin() + GetBottomMargin();
  dimensions.height = ApplyMinIconHeight(dimensions.height) + vertical_margins;

  // Determine the length of the right-side text.
  std::u16string minor_text = GetMinorText();
  dimensions.minor_text_width =
      (minor_text.empty() ? 0 : gfx::GetStringWidth(minor_text, font_list));
  if (int minor_icon_width = minor_icon_.Size().width()) {
    if (dimensions.minor_text_width) {
      dimensions.minor_text_width += config.item_horizontal_padding;
    }
    dimensions.minor_text_width += minor_icon_width;
  }
  if (!config.reserve_dedicated_arrow_column && HasSubmenu()) {
    if (dimensions.minor_text_width) {
      dimensions.minor_text_width += config.item_horizontal_padding;
    }
    dimensions.minor_text_width +=
        config.arrow_size +
        ((type_ == Type::kActionableSubMenu)
             ? config.actionable_submenu_arrow_to_edge_padding
             : config.arrow_to_edge_padding);
  }

  // Determine the height to use.
  dimensions.height =
      std::max(dimensions.height, GetLabelTextHeight() + vertical_margins);

  ApplyMinimumDimensions(&dimensions);
  // The background's padding is outside the row, so add it last.
  dimensions.height += GetBackgroundPadding().height();
  return dimensions;
}

void MenuItemView::ApplyMinimumDimensions(MenuItemDimensions* dims) const {
  // Don't apply minimums to menus without controllers or to comboboxes.
  if (const auto* const controller = GetMenuController();
      !controller || controller->IsCombobox()) {
    return;
  }

  const MenuConfig& config = MenuConfig::instance();
  dims->height = std::max(dims->height,
                          IsContainer() ? config.minimum_container_item_height
                                        : config.minimum_text_item_height);
}

int MenuItemView::ApplyMinIconHeight(int height) const {
  // Separators have their own config values for minimum height, and don't look
  // odd if they happen to be "shorter" than normal items, so exclude them.
  return type_ == Type::kSeparator
             ? height
             : std::max(height, GetContainingSubmenu()->min_icon_height());
}

int MenuItemView::GetLabelStartForThisItem() const {
  const bool icons_in_label = MenuConfig::instance().icons_in_label;

  // Titles without icons should always be flush left. (This happens
  // automatically when `icons_in_label` is true.)
  if (!icons_in_label && type_ == Type::kTitle && !icon_view_) {
    return GetContentStart();
  }

  // When `!icons_in_label`, checkbox or radio items that also have icons draw
  // the check/radio in the normal icon space and move the icon to where the
  // label starts; see comments in Layout().
  const SubmenuView* const submenu = GetContainingSubmenu();
  if (!icon_view_ ||
      (!icons_in_label && type_ != Type::kCheckbox && type_ != Type::kRadio)) {
    return submenu->GetLabelStartFor(*this) + GetExtraIconLabelSpacing();
  }

  // The icon will be drawn starting where the label normally starts, so indent
  // past it.
  const int icon_width = icons_in_label
                             ? submenu->GetIconAreaWidthFor(*this)
                             : icon_view_->GetPreferredSize({}).width();
  return submenu->GetLabelStartFor(*this) + icon_width +
         icon_label_spacing_.value_or(LayoutProvider::Get()->GetDistanceMetric(
             DISTANCE_RELATED_LABEL_HORIZONTAL));
}

int MenuItemView::GetExtraIconLabelSpacing() const {
  // The menu only leaves a gap before the label start when it has a leading
  // icon or check/radio column before it.
  const SubmenuView* const submenu = GetContainingSubmenu();
  if (!icon_label_spacing_.has_value() ||
      submenu->GetLabelStartFor(*this) == submenu->content_start()) {
    return 0;
  }
  // The shared label start already includes the default spacing.
  return icon_label_spacing_.value() - GetDefaultIconLabelSpacing();
}

std::u16string MenuItemView::GetMinorText() const {
  std::u16string accel_text;
  return MenuConfig::instance().ShouldShowAcceleratorText(this, &accel_text)
             ? accel_text
             : minor_text_;
}

bool MenuItemView::GetMinorTextIsUrl() const {
  return minor_text_is_url_;
}

ui::ImageModel MenuItemView::GetMinorIcon() const {
  return minor_icon_;
}

bool MenuItemView::IsContainer() const {
  // Let the first child take over |this| when we only have one child and no
  // title.
  return (NonIconChildViewsCount() == 1) && title_.empty();
}

gfx::Insets MenuItemView::GetContainerMargins() const {
  CHECK(IsContainer(), base::NotFatalUntil::M163);

  // Use the child's preferred margins but take the standard top and bottom
  // margins as minimums.
  const gfx::Insets* margins_prop =
      children().front()->GetProperty(views::kMarginsKey);
  gfx::Insets margins = margins_prop ? *margins_prop : gfx::Insets();
  const int vertical_margin = GetVerticalMargin();
  margins.set_top(std::max(margins.top(), vertical_margin));
  margins.set_bottom(std::max(margins.bottom(), vertical_margin));
  // The child is laid out in the row, inside the background's padding.
  return margins + GetBackgroundPadding();
}

int MenuItemView::NonIconChildViewsCount() const {
  // WARNING: if adding a new field that is checked here you may need to
  // set `update_selection_based_state_in_view_herarchy_changed_` to false
  // when setting the field and explicitly call
  // UpdateSelectionBasedStateIfChanged(). See comment in header
  // for details.
  return static_cast<int>(children().size()) - (icon_view_ ? 1 : 0) -
         (radio_check_image_view_ ? 1 : 0) -
         (submenu_arrow_image_view_ ? 1 : 0) - (vertical_separator_ ? 1 : 0);
}

void MenuItemView::UpdateSelectionBasedStateIfChanged(PaintMode mode) {
  // Selection state depends upon NativeTheme. Selection based state could also
  // depend on the menu model so avoid the update if the item is scheduled to be
  // deleted.
  if (!GetWidget() || IsScheduledForDeletion()) {
    return;
  }

  const bool paint_as_selected = ShouldPaintAsSelected(mode);
  if (paint_as_selected != last_paint_as_selected_) {
    UpdateSelectionBasedState(paint_as_selected);
  }
}

void MenuItemView::RefreshSelectionBasedState() {
  if (GetWidget() && !IsScheduledForDeletion()) {
    UpdateSelectionBasedState(parent_menu_item_
                                  ? ShouldPaintAsSelected(PaintMode::kNormal)
                                  : last_paint_as_selected_);
  }
}

void MenuItemView::UpdateSelectionBasedState(bool paint_as_selected) {
  // This code makes use of the NativeTheme, which should only be accessed
  // when in a Widget.
  CHECK(GetWidget(), base::NotFatalUntil::M163);
  last_paint_as_selected_ = paint_as_selected;
  const Colors colors = CalculateColors(paint_as_selected);
  if (submenu_arrow_image_view_) {
    const ui::ColorVariant arrow_color =
        submenu_arrow_color_id_.has_value()
            ? ui::ColorVariant(GetEnabledInViewsSubtree()
                                   ? *submenu_arrow_color_id_
                                   : ui::kColorMenuIconDisabled)
            : ui::ColorVariant(colors.icon_color);
    submenu_arrow_image_view_->SetImage(ui::ImageModel::FromVectorIcon(
        features::IsRoundedIconsEnabled()
            ? vector_icons::kKeyboardArrowRightFlippableIcon
            : vector_icons::kSubmenuArrowChromeRefreshOldIcon,
        arrow_color));
  }
  MenuDelegate* delegate = GetDelegate();
  if (type_ == Type::kCheckbox && delegate &&
      delegate->IsItemChecked(GetCommand())) {
    radio_check_image_view_->SetImage(ui::ImageModel::FromVectorIcon(
        features::IsRoundedIconsEnabled() ? kCheckIcon : kMenuCheckOldIcon,
        colors.icon_color));
  } else if (type_ == Type::kRadio) {
    const bool toggled = delegate && delegate->IsItemChecked(GetCommand());
    const gfx::VectorIcon& radio_icon =
        toggled ? features::IsRoundedIconsEnabled() ? kRadioButtonCheckedIcon
                                                    : kMenuRadioSelectedOldIcon
        : features::IsRoundedIconsEnabled() ? kCircleIcon
                                            : kMenuRadioEmptyOldIcon;
    const SkColor radio_icon_color = GetColorProvider()->GetColor(
        toggled ? ui::kColorRadioButtonForegroundChecked
                : ui::kColorRadioButtonForegroundUnchecked);
    radio_check_image_view_->SetImage(ui::ImageModel::FromVectorIcon(
        radio_icon, radio_icon_color, kMenuCheckSize));
  }

  // Update the main icon view color.
  if (icon_view_) {
    ui::ImageModel icon_model = icon_view_->GetImageModel();
    if (!icon_model.IsEmpty() && icon_model.IsVectorIcon()) {
      ui::VectorIconModel model = icon_model.GetVectorIcon();
      const gfx::VectorIcon* icon = model.vector_icon();

      ui::ColorVariant icon_color =
          icon_color_.has_value() ? icon_color_.value() : colors.icon_color;

      if (!GetEnabledInViewsSubtree()) {
        // Disabled color.
        icon_color = GetColorProvider()->GetColor(ui::kColorMenuIconDisabled);
      } else if (paint_as_selected) {
        // Selected color.
        if (foreground_color_id_.has_value() &&
            !selected_color_id_.has_value()) {
          // Use foreground color if selected color is unset.
          icon_color =
              GetColorProvider()->GetColor(foreground_color_id_.value());
        } else {
          // Use calculated icon color if icon color is unset or default.
          const bool is_default_icon =
              !icon_color_.has_value() ||
              icon_color_.value() == ui::kColorMenuIcon;
          if (is_default_icon) {
            icon_color = colors.icon_color;
          }
        }
      }
      const ui::ImageModel& image_model =
          ui::ImageModel::FromVectorIcon(*icon, icon_color, model.icon_size());
      icon_view_->SetImage(image_model);
    }
  }
}

bool MenuItemView::ShouldPaintAsSelected(PaintMode mode) const {
  return forced_visual_selection_.value_or(
      mode == PaintMode::kNormal && IsSelected() &&
      GetContainingSubmenu()->GetShowSelection(this) &&
      (NonIconChildViewsCount() == 0 ||
       highlight_when_selected_with_child_views_));
}

bool MenuItemView::IsScheduledForDeletion() const {
  return parent_menu_item_ &&
         (std::ranges::contains(parent_menu_item_->removed_items_, this) ||
          parent_menu_item_->IsScheduledForDeletion());
}

int MenuItemView::CalculateIconX(const ImageView* icon_view) const {
  CHECK(icon_view, base::NotFatalUntil::M163);

  const SubmenuView* const submenu = GetContainingSubmenu();

  // Case 1: The check or radio icon (primary icon for checkbox/radio items).
  if (icon_view == radio_check_image_view_) {
    // The check/radio icon is always placed at the start of the content area
    // (the gutter), aligned left.
    return submenu->content_start();
  }

  // Case 2: The standard icon (icon_view_).
  CHECK_EQ(icon_view, icon_view_);

  // If this is a checkbox or radio item that also has a secondary icon
  // (icon_view_), the primary icon (radio_check_image_view_) occupies the
  // standard icon slot (Case 1), and this secondary icon is moved to where the
  // label starts.
  if (type_ == Type::kCheckbox || type_ == Type::kRadio) {
    return submenu->GetLabelStartFor(*this);
  }

  // For other item types (kNormal, kSubMenu, etc.), calculate the standard icon
  // position.
  const MenuConfig& config = MenuConfig::instance();

  int icon_area_start_x;
  if (config.icons_in_label) {
    // Icons start where the label starts.
    icon_area_start_x = submenu->GetLabelStartFor(*this);
  } else {
    // Icons start at the beginning of the content area (the gutter).
    icon_area_start_x = submenu->content_start();
  }

  // Center the icon within this item's icon area.
  const gfx::Size preferred_size = icon_view->GetPreferredSize({});
  const int icon_area_width = submenu->GetIconAreaWidthFor(*this);
  const int icon_width = preferred_size.width();
  const int centering_offset = (icon_area_width - icon_width) / 2;

  return icon_area_start_x + centering_offset;
}

int MenuItemView::CalculateIconY(const gfx::Rect& row, int icon_height) const {
  return CalculateTitleY(row) + (GetFontList().GetHeight() - icon_height) / 2;
}

int MenuItemView::CalculateTitleY(const gfx::Rect& row) const {
  // The title, and the secondary title below it if there is one, are centered
  // between the row's margins.
  const int available_height =
      row.height() - GetTopMargin() - GetBottomMargin();
  return row.y() + GetTopMargin() +
         (available_height - GetLabelTextHeight()) / 2;
}

int MenuItemView::GetVerticalMargin() const {
  if (vertical_margin_.has_value()) {
    return vertical_margin_.value();
  }

  const auto* const controller = GetMenuController();
  const MenuConfig& config = MenuConfig::instance();
  return (controller && controller->use_ash_system_ui_layout())
             ? config.ash_item_vertical_margin
             : config.item_vertical_margin;
}

gfx::Insets MenuItemView::GetBackgroundPadding() const {
  if (!menu_item_background_.has_value()) {
    return gfx::Insets();
  }
  return gfx::Insets::TLBR(menu_item_background_->top_padding, 0,
                           menu_item_background_->bottom_padding, 0);
}

gfx::Insets MenuItemView::GetHighlightInsets() const {
  if (!menu_item_background_.has_value()) {
    return gfx::Insets();
  }
  // Used by PaintBackground() and for positioning child menus.
  const int horizontal_margin =
      menu_item_background_->horizontal_margin.value_or(
          GetItemHorizontalBorder());
  return GetBackgroundPadding() + gfx::Insets::VH(0, horizontal_margin);
}

ViewAccessibility* MenuItemView::GetSubmenuViewAccessibility() {
  return submenu_ ? &submenu_->GetViewAccessibility() : nullptr;
}

ViewAccessibility* MenuItemView::GetScrollViewContainerViewAccessibility() {
  return submenu_ && submenu_->GetScrollViewContainer()
             ? &submenu_->GetScrollViewContainer()->GetViewAccessibility()
             : nullptr;
}

void MenuItemView::UpdateAccessibleKeyShortcuts() {
  char16_t mnemonic = GetMnemonic();
  if (mnemonic != '\0') {
    std::string key_shortcuts = base::UTF16ToUTF8(std::u16string(1, mnemonic));
    GetViewAccessibility().SetKeyShortcuts(key_shortcuts);
    if (auto* submenuview_accessibility = GetSubmenuViewAccessibility()) {
      submenuview_accessibility->SetKeyShortcuts(key_shortcuts);
    }
    if (auto* scrollview_accessibility =
            GetScrollViewContainerViewAccessibility()) {
      scrollview_accessibility->SetKeyShortcuts(key_shortcuts);
    }
  } else {
    GetViewAccessibility().RemoveKeyShortcuts();
    if (auto* submenuview_accessibility = GetSubmenuViewAccessibility()) {
      submenuview_accessibility->RemoveKeyShortcuts();
    }
    if (auto* scrollview_accessibility =
            GetScrollViewContainerViewAccessibility()) {
      scrollview_accessibility->RemoveKeyShortcuts();
    }
  }
}

void MenuItemView::UpdateAccessibleSelection() {
  GetViewAccessibility().SetIsSelected(IsTraversableByKeyboard() && selected_);
}

void MenuItemView::UpdateAccessibleDefaultActionVerb() {
  if (!parent_menu_item_ || !GetEnabledInViewsSubtree()) {
    GetViewAccessibility().RemoveDefaultActionVerb();
    return;
  }

  switch (type_) {
    case Type::kSubMenu:
    case Type::kActionableSubMenu:
      GetViewAccessibility().SetDefaultActionVerb(
          ax::mojom::DefaultActionVerb::kOpen);
      return;
    case Type::kCheckbox:
      GetViewAccessibility().SetDefaultActionVerb(
          GetDelegate() && GetDelegate()->IsItemChecked(GetCommand())
              ? ax::mojom::DefaultActionVerb::kUncheck
              : ax::mojom::DefaultActionVerb::kCheck);
      return;
    case Type::kRadio:
    case Type::kNormal:
    case Type::kHighlighted:
      GetViewAccessibility().SetDefaultActionVerb(
          ax::mojom::DefaultActionVerb::kSelect);
      return;
    case Type::kTitle:
    case Type::kSeparator:
    case Type::kEmpty:
      GetViewAccessibility().RemoveDefaultActionVerb();
      return;
  }
}

void MenuItemView::UpdateAccessibleRole() {
  // Set the role based on the type of menu item.
  switch (type_) {
    case Type::kCheckbox:
      GetViewAccessibility().SetRole(ax::mojom::Role::kMenuItemCheckBox);
      break;
    case Type::kRadio:
      GetViewAccessibility().SetRole(ax::mojom::Role::kMenuItemRadio);
      break;
    default:
      GetViewAccessibility().SetRole(ax::mojom::Role::kMenuItem);
      break;
  }
}

void MenuItemView::UpdateAccessibleHasPopup() {
  switch (type_) {
    case Type::kSubMenu:
    case Type::kActionableSubMenu:
      // Note: This is neither necessary nor sufficient for macOS. See
      // CreateSubmenu() for virtual child creation and explanation.
      GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);
      if (auto* submenuview_accessibility = GetSubmenuViewAccessibility()) {
        submenuview_accessibility->SetHasPopup(ax::mojom::HasPopup::kMenu);
      }
      if (auto* scrollview_accessibility =
              GetScrollViewContainerViewAccessibility()) {
        scrollview_accessibility->SetHasPopup(ax::mojom::HasPopup::kMenu);
      }
      break;
    case Type::kCheckbox:
    case Type::kRadio:
    case Type::kTitle:
    case Type::kNormal:
    case Type::kSeparator:
    case Type::kEmpty:
    case Type::kHighlighted:
      // No additional accessibility states currently for these menu states.
      break;
  }
}

void MenuItemView::UpdateAccessibleName() {
  UpdateAccessibleName(CalculateAccessibleName());
}

void MenuItemView::UpdateAccessibleName(const std::u16string& accessible_name) {
  if (accessible_name.empty()) {
    GetViewAccessibility().SetName(
        std::string(), ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
    if (auto* submenuview_accessibility = GetSubmenuViewAccessibility()) {
      submenuview_accessibility->SetName(
          std::string(), ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
    }
    if (auto* scrollview_accessibility =
            GetScrollViewContainerViewAccessibility()) {
      scrollview_accessibility->SetName(
          std::string(), ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
    }
  } else {
    GetViewAccessibility().SetName(accessible_name);
    if (auto* submenuview_accessibility = GetSubmenuViewAccessibility()) {
      submenuview_accessibility->SetName(accessible_name);
    }
    if (auto* scrollview_accessibility =
            GetScrollViewContainerViewAccessibility()) {
      scrollview_accessibility->SetName(accessible_name);
    }
  }
}

void MenuItemView::UpdateAccessibleExpandedCollapsedState() {
  if (type_ != Type::kSubMenu && type_ != Type::kActionableSubMenu) {
    GetViewAccessibility().RemoveExpandCollapseState();
    return;
  }

  if (SubmenuIsShowing()) {
    GetViewAccessibility().SetIsExpanded();
  } else {
    GetViewAccessibility().SetIsCollapsed();
  }
}

std::unique_ptr<ActionViewInterface> MenuItemView::GetActionViewInterface() {
  return std::make_unique<MenuItemActionViewInterface>(this);
}

MenuItemActionViewInterface::MenuItemActionViewInterface(
    MenuItemView* action_view)
    : BaseActionViewInterface(action_view) {}

void MenuItemActionViewInterface::ActionItemChangedImpl(
    actions::ActionItem* action_item) {
  BaseActionViewInterface::ActionItemChangedImpl(action_item);
  auto* menu_item_view = views::AsViewClass<MenuItemView>(action_view());
  CHECK(menu_item_view);
  menu_item_view->SetTitle(std::u16string(action_item->GetTextWithMnemonic()));
  if (!action_item->GetImage().IsEmpty()) {
    menu_item_view->SetIcon(action_item->GetImage());
  }
  menu_item_view->RefreshCheckmarkState();
}

BEGIN_METADATA(MenuItemView)
ADD_PROPERTY_METADATA(std::optional<int>, IconLabelSpacing)
END_METADATA

// EmptyMenuMenuItem ----------------------------------------------------------

EmptyMenuMenuItem::EmptyMenuMenuItem(MenuItemView* parent)
    : MenuItemView(parent, 0, Type::kEmpty) {
  SetTitle(l10n_util::GetStringUTF16(IDS_APP_MENU_EMPTY_SUBMENU));
  SetEnabled(false);
}

BEGIN_METADATA(EmptyMenuMenuItem)
END_METADATA

DEFINE_UI_CLASS_PROPERTY_KEY(MenuItemView*, kSubmenuItemKey, nullptr)
DEFINE_UI_CLASS_PROPERTY_KEY(char16_t, kMenuMnemonicKey, 0)
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(std::u16string, kMenuPrefixTextKey)

}  // namespace views

DEFINE_EXPORTED_UI_CLASS_PROPERTY_TYPE(VIEWS_EXPORT, char16_t)
DEFINE_EXPORTED_UI_CLASS_PROPERTY_TYPE(VIEWS_EXPORT, views::MenuItemView*)
