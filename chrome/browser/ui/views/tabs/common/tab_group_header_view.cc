// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_group_header_view.h"

#include "base/numerics/safe_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/tab_group_data.h"
#include "chrome/browser/ui/tabs/tab_group_strings.h"
#include "chrome/browser/ui/tabs/tab_group_theme.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/event_utils.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_utils.h"
#include "chrome/browser/ui/views/tabs/groups/tab_group_editor_bubble_tracker.h"
#include "chrome/browser/ui/views/tabs/horizontal/horizontal_tab_closing_helper.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "chrome/grit/generated_resources.h"
#include "components/data_sharing/public/features.h"
#include "components/strings/grit/components_strings.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom-shared.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/color_utils.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/button_controller.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/label_button_border.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_MAC)
#include "base/i18n/break_iterator.h"
#include "base/i18n/char_iterator.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#endif

namespace {
constexpr int kIconSize = 16;
constexpr int kFocusRingInset = 2;
constexpr int kAttentionIndicatorWidth = 8;
// The amount of padding between the label and any sync icon.
constexpr int kSyncIconLabelPadding = 2;

#if BUILDFLAG(IS_MAC)
// Returns true if `text` renders with Apple Color Emoji on macOS.
// This intentionally uses a conservative heuristic: only default
// emoji-presentation codepoints and regional indicators (flag sequences).
//
// We intentionally do not treat Variation Selector-16 (U+FE0F) alone as a
// trigger. Some text-default symbols followed by VS-16 can still render with
// text-like metrics in this UI context (e.g. U+2666 U+FE0F), and applying the
// 1px compensation to them introduces a visible right bias.
bool RendersAsColorEmoji(std::u16string_view text) {
  for (base::i18n::UTF16CharIterator iter(text); !iter.end(); iter.Advance()) {
    const UChar32 codepoint = iter.get();
    if (u_hasBinaryProperty(codepoint, UCHAR_EMOJI_PRESENTATION) ||
        u_hasBinaryProperty(codepoint, UCHAR_REGIONAL_INDICATOR)) {
      return true;
    }
  }
  return false;
}

// Returns true if `text` consists of exactly one grapheme cluster (a single
// user-perceived character). This includes multi-codepoint sequences such as
// emoji with skin tone modifiers, ZWJ sequences, and regional indicator
// pairs.
bool IsSingleGrapheme(std::u16string_view text) {
  if (text.empty()) {
    return false;
  }
  base::i18n::BreakIterator graphemes(
      text, base::i18n::BreakIterator::BREAK_CHARACTER);
  if (!graphemes.Init() || !graphemes.Advance()) {
    return false;
  }
  return !graphemes.Advance();
}
#endif

// Returns a horizontal pixel offset to apply to the tab group title for
// visual centering, accounting for RTL. Most titles return 0 (advance-width
// centering is correct). On macOS, Apple Color Emoji glyphs have asymmetric
// side bearings — the colored ink sits slightly left of the glyph's advance
// box — so a single-emoji title centered using advance-width metrics looks
// ~1px left of the chip's geometric center. Shift such titles right by 1px
// to compensate. Under RTL the offset is negated so the on-screen visual
// direction (rightward shift) is preserved after framework mirroring.
int GetTitleVisualCenteringOffset(std::u16string_view title) {
#if BUILDFLAG(IS_MAC)
  if (IsSingleGrapheme(title) && RendersAsColorEmoji(title)) {
    return base::i18n::IsRTL() ? -1 : 1;
  }
#endif
  return 0;
}

void ConfigureEditorBubbleButton(views::LabelButton* button) {
  button->SetHasInkDropActionOnClick(true);

  // Inkdrop configuration
  auto highlight_path =
      std::make_unique<views::CircleHighlightPathGenerator>(gfx::Insets());

  highlight_path->set_use_contents_bounds(true);
  views::HighlightPathGenerator::Install(button, std::move(highlight_path));

  views::InkDrop::Get(button)->SetMode(views::InkDropHost::InkDropMode::ON);
  views::InkDrop::Get(button)->SetHighlightOpacity(0.2f);
  views::InkDrop::Get(button)->SetVisibleOpacity(0.08f);

  button->button_controller()->set_notify_action(
      views::ButtonController::NotifyAction::kOnPress);
  button->GetViewAccessibility().SetName(
      l10n_util::GetStringUTF16(IDS_VERTICAL_TAB_GROUP_MORE_OPTIONS));
  button->SetFocusBehavior(TabGroupHeaderView::FocusBehavior::ACCESSIBLE_ONLY);
  button->SetVisible(false);
  views::FocusRing::Install(button);
  button->SetProperty(views::kElementIdentifierKey,
                      kTabGroupEditorBubbleButtonElementId);
}

void UpdateEditorButtonColors(views::LabelButton* button,
                              SkColor foreground_color) {
  views::InkDrop::Get(button)->SetBaseColor(
      color_utils::GetColorWithMaxContrast(foreground_color));
  button->SetImageModel(
      views::Button::STATE_NORMAL,
      ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                         ? kMoreVertIcon
                                         : kBrowserToolsChromeRefreshOldIcon,
                                     foreground_color, kIconSize));
  button->SetImageModel(
      views::Button::STATE_HOVERED,
      ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                         ? kMoreVertIcon
                                         : kBrowserToolsChromeRefreshOldIcon,
                                     foreground_color, kIconSize));
  button->SetImageModel(
      views::Button::STATE_PRESSED,
      ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                         ? kMoreVertIcon
                                         : kBrowserToolsChromeRefreshOldIcon,
                                     foreground_color, kIconSize));
}

class TabGroupHeaderLabel : public views::Label {
  METADATA_HEADER(TabGroupHeaderLabel, views::Label)
 public:
  TabGroupHeaderLabel() {
    SetHorizontalAlignment(gfx::ALIGN_TO_HEAD);
    SetElideBehavior(gfx::FADE_TAIL);
    SetAutoColorReadabilityEnabled(false);
  }
};

BEGIN_METADATA(TabGroupHeaderLabel)
END_METADATA
}  // namespace

TabGroupHeaderView::TabGroupHeaderView(
    Delegate& delegate,
    TabStripOrientation orientation,
    tabs::VerticalTabStripStateController* state_controller,
    const tab_groups::TabGroupVisualData* tab_group_visual_data)
    : HoverCardAnchorTarget(this),
      delegate_(delegate),
      orientation_(orientation),
      tab_group_visual_data_(*tab_group_visual_data),
      sync_icon_(AddChildView(std::make_unique<views::ImageView>())),
      group_header_label_(
          AddChildView(std::make_unique<TabGroupHeaderLabel>())),
      attention_indicator_(AddChildView(std::make_unique<views::ImageView>())),
      editor_bubble_button_(
          orientation == TabStripOrientation::kVertical
              ? AddChildView(std::make_unique<views::LabelButton>(
                    base::BindRepeating(&TabGroupHeaderView::ShowEditorBubble,
                                        base::Unretained(this))))
              : nullptr),
      collapse_icon_(orientation == TabStripOrientation::kVertical
                         ? AddChildView(std::make_unique<views::ImageView>())
                         : nullptr),
      editor_bubble_tracker_(state_controller) {
  SetProperty(views::kElementIdentifierKey, kTabGroupHeaderElementId);
  attention_indicator_->SetProperty(views::kElementIdentifierKey,
                                    kTabGroupHeaderAttentionIndicatorElementId);
  sync_icon_->SetCanProcessEventsWithinSubtree(false);
  sync_icon_->SetVisible(false);
  sync_icon_->SetImageSize(gfx::Size(kIconSize, kIconSize));
  group_header_label_->SetCanProcessEventsWithinSubtree(false);
  attention_indicator_->SetCanProcessEventsWithinSubtree(false);
  if (collapse_icon_) {
    collapse_icon_->SetCanProcessEventsWithinSubtree(false);
  }
  SetNotifyEnterExitOnChild(true);

  if (editor_bubble_button_) {
    ConfigureEditorBubbleButton(editor_bubble_button_);
    UpdateEditorBubbleButtonVisibility(/*hovered=*/false);
  }
  editor_bubble_opened_subscription_ =
      editor_bubble_tracker_.RegisterOnBubbleOpened(base::BindRepeating(
          &TabGroupHeaderView::OnBubbleOpened, base::Unretained(this)));
  editor_bubble_closed_subscription_ =
      editor_bubble_tracker_.RegisterOnBubbleClosed(base::BindRepeating(
          &TabGroupHeaderView::OnBubbleClosed, base::Unretained(this)));

  SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
  SetInteriorMargin(GetHeaderInsets());
  SetDefault(views::kFlexBehaviorKey,
             views::FlexSpecification(
                 views::MinimumFlexSizeRule::kScaleToMinimumSnapToZero,
                 views::MaximumFlexSizeRule::kPreferred));
  // Let the header label grow to fill any extra available space but at a lower
  // order so that things like the editor bubble button will be shown over the
  // label. Set the cross axis minimum flex size rule to kScaleToZero so that
  // as much of the label shows as possible if the height is taller than the max
  // height.
  group_header_label_->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(
          views::LayoutOrientation::kHorizontal,
          views::MinimumFlexSizeRule::kScaleToMinimumSnapToZero,
          views::MaximumFlexSizeRule::kUnbounded,
          /*adjust_height_for_width=*/false,
          views::MinimumFlexSizeRule::kScaleToZero)
          .WithOrder(2));
  // The collapse icon should be seen when not in focus mode.
  // Let the collapse icon grow to fill the remaining available space while
  // keeping the icon trailing aligned.
  if (collapse_icon_) {
    collapse_icon_->SetHorizontalAlignment(
        views::ImageViewBase::Alignment::kTrailing);
    collapse_icon_->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::MinimumFlexSizeRule::kPreferred,
                                 views::MaximumFlexSizeRule::kPreferred));
    collapse_icon_->SetVisible(!delegate_->ShouldUseFocusedHeaderStyle());
  }

  sync_icon_->SetProperty(views::kMarginsKey,
                          gfx::Insets::TLBR(0, 0, 0, kSyncIconLabelPadding));
  attention_indicator_->SetProperty(
      views::kMarginsKey, gfx::Insets::TLBR(0, kSyncIconLabelPadding, 0, 0));

  // Add accessibility and focus ring for the header.
  SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
  GetViewAccessibility().SetRole(ax::mojom::Role::kTabList);
  GetViewAccessibility().SetIsEditable(true);
  views::FocusRing::Install(this);
  GetViewAccessibility().SetName(
      std::string(), ax::mojom::NameFrom::kAttributeExplicitlyEmpty);

  // Rounds the corners of the focus ring to match the header's shape
  views::HighlightPathGenerator::Install(
      this, std::make_unique<views::RoundRectHighlightPathGenerator>(
                gfx::Insets(kFocusRingInset),
                TabGroupStyle::GetHeaderCornerRadii(
                    orientation_,
                    delegate_->ShouldUseFocusedHeaderStyle() ? 1.0f : 0.0f)));

  set_context_menu_controller(this);
}

TabGroupHeaderView::~TabGroupHeaderView() = default;

gfx::Size TabGroupHeaderView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  gfx::Size size =
      views::FlexLayoutView::CalculatePreferredSize(available_size);
  if (orientation_ == TabStripOrientation::kVertical) {
    return size;
  }

  // The horizontal layout's preferred size is dynamic based on the label and
  // leading icon (agent icon or sync/share icon).
  int sync_icon_width_with_margin = 0;
  if (sync_icon_ && sync_icon_->GetVisible()) {
    const auto* margins = sync_icon_->GetProperty(views::kMarginsKey);
    sync_icon_width_with_margin = sync_icon_->GetPreferredSize().width() +
                                  (margins ? margins->width() : 0);
  }

  int non_label_width = sync_icon_width_with_margin;
  if (attention_indicator_ && attention_indicator_->GetVisible()) {
    const auto* margins = attention_indicator_->GetProperty(views::kMarginsKey);
    non_label_width += attention_indicator_->GetPreferredSize().width() +
                       (margins ? margins->width() : 0);
  }
  non_label_width += GetTargetHeaderInsets().width();

  int label_width =
      group_header_label_ ? group_header_label_->GetPreferredSize().width() : 0;
  const TabStyle* tab_style = TabStyle::Get();
  const int text_max_width =
      std::max(0, (tab_style->GetStandardWidth(/*is_split*/ false) -
                   tab_style->GetTabOverlap()) /
                          2 -
                      sync_icon_width_with_margin);
  label_width = std::min(label_width, text_max_width);

  const int header_height =
      TabGroupStyle::GetHeaderHeight(delegate_->ShouldUseFocusedHeaderStyle());
  size.set_width(std::max(header_height, non_label_width + label_width));
  size.set_height(header_height);
  return size;
}

gfx::Rect TabGroupHeaderView::GetAnchorBoundsInScreen() const {
  gfx::Rect bounds = View::GetAnchorBoundsInScreen();
  if (orientation_ == TabStripOrientation::kHorizontal && parent()) {
    gfx::Rect parent_bounds = parent()->GetAnchorBoundsInScreen();
    bounds.set_y(parent_bounds.y());
    bounds.set_height(parent_bounds.height());
  }
  return bounds;
}

bool TabGroupHeaderView::OnKeyPressed(const ui::KeyEvent& event) {
  if ((event.key_code() == ui::VKEY_SPACE ||
       event.key_code() == ui::VKEY_RETURN) &&
      !delegate_->IsGroupFocused() && !editor_bubble_tracker_.is_open()) {
    delegate_->ToggleCollapsedState(
        ToggleTabGroupCollapsedStateOrigin::kKeyboard);
    views::ElementTrackerViews::GetInstance()->NotifyViewActivated(
        kTabGroupHeaderElementId, this);
    return true;
  }

  const views::LayoutOrientation layout_orientation =
      orientation_ == TabStripOrientation::kVertical
          ? views::LayoutOrientation::kVertical
          : views::LayoutOrientation::kHorizontal;
  std::optional<event_utils::ReorderDirection> reorder_direction =
      event_utils::GetReorderCommandForKeyboardEvent(event, layout_orientation);
  if (!reorder_direction) {
    return false;
  }

  switch (*reorder_direction) {
    case event_utils::ReorderDirection::kPrevious: {
      delegate_->ShiftGroupPrevious();
      return true;
    }
    case event_utils::ReorderDirection::kNext: {
      delegate_->ShiftGroupNext();
      return true;
    }
  }

  return false;
}

bool TabGroupHeaderView::OnMousePressed(const ui::MouseEvent& event) {
  // Ignore the click if the editor is already open. Do this so clicking
  // on us again doesn't re-trigger the editor.
  //
  // Though the bubble is deactivated before we receive a mouse event,
  // the actual widget destruction happens in a posted task. That task
  // gets run after we receive the mouse event. If this sounds brittle,
  // that's because it is!
  if (editor_bubble_tracker_.is_open()) {
    return false;
  }

  // Hide the group hovercard if it is currently showing.
  delegate_->HideHoverCard(HoverCardUpdateType::kEvent);

  // Potentially start the drag for the mouse press.
  // Follow-up mouse-movement events will update the drag controller and
  // eventually kick off the drag-loop.
  delegate_->InitHeaderDrag(event);

  // Return true so that we receive subsequent MouseRelease event.
  return true;
}

bool TabGroupHeaderView::OnMouseDragged(const ui::MouseEvent& event) {
  return delegate_->ContinueHeaderDrag(event);
}

void TabGroupHeaderView::OnMouseReleased(const ui::MouseEvent& event) {
  delegate_->CancelHeaderDrag();

  bool open_editor_bubble =
      event.IsRightMouseButton() && !editor_bubble_tracker_.is_open();
  bool toggle_collapse =
      event.IsLeftMouseButton() && !delegate_->IsGroupFocused();
  if (open_editor_bubble) {
    ShowEditorBubble();
  } else if (toggle_collapse) {
    delegate_->ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMouse);
    views::ElementTrackerViews::GetInstance()->NotifyViewActivated(
        kTabGroupHeaderElementId, this);
  }
}

void TabGroupHeaderView::OnGestureEvent(ui::GestureEvent* event) {
  delegate_->HideHoverCard(HoverCardUpdateType::kEvent);

  switch (event->type()) {
    case ui::EventType::kGestureTapDown:
      // Required to allow the touch system to know this is a gesture target
      // for subsequent events like LongPress and Scroll.
      event->SetHandled();
      break;

    case ui::EventType::kGestureTap:
      if (!delegate_->IsGroupFocused()) {
        delegate_->ToggleCollapsedState(
            ToggleTabGroupCollapsedStateOrigin::kGesture);
        views::ElementTrackerViews::GetInstance()->NotifyViewActivated(
            kTabGroupHeaderElementId, this);
      }
      event->SetHandled();
      break;

    case ui::EventType::kGestureScrollBegin:
      if (!CanScrollAlongAxis(this, orientation_, *event)) {
        delegate_->InitHeaderDrag(*event);
        event->SetHandled();
      }
      break;

    case ui::EventType::kGestureLongPress:
      delegate_->InitHeaderDrag(*event);
      event->SetHandled();
      break;

    case ui::EventType::kGestureLongTap:
      ShowEditorBubble();
      event->SetHandled();
      break;

    default:
      break;
  }
}

void TabGroupHeaderView::OnMouseMoved(const ui::MouseEvent& event) {
  // Linux enter/leave events are sometimes flaky, so we don't want to "miss"
  // an enter event and fail to update state.
  UpdateEditorBubbleButtonVisibility();
}

void TabGroupHeaderView::OnMouseEntered(const ui::MouseEvent& event) {
  delegate_->UpdateHoverCard(HoverCardUpdateType::kHover);
  UpdateEditorBubbleButtonVisibility();
}

void TabGroupHeaderView::OnMouseExited(const ui::MouseEvent& event) {
  UpdateEditorBubbleButtonVisibility(
#if BUILDFLAG(IS_LINUX)
      // Bypasses the synchronous IsMouseHovered() check which can be stale on
      // Linux Wayland/X11 due to asynchronous cursor updates during mouse exit
      // events.
      /*hovered=*/false
#else
      std::nullopt
#endif
  );
  if (delegate_->IsGroupFocused()) {
    delegate_->HideHoverCard(HoverCardUpdateType::kHover);
  }
}

void TabGroupHeaderView::OnFocus() {
  UpdateEditorBubbleButtonVisibility();
  delegate_->UpdateHoverCard(HoverCardUpdateType::kFocus);
}

void TabGroupHeaderView::OnBlur() {
  UpdateEditorBubbleButtonVisibility();
  if (!delegate_->IsFocusInTabStrip() || delegate_->IsUnfocusButtonFocused()) {
    delegate_->HideHoverCard(HoverCardUpdateType::kFocus);
  }
}

void TabGroupHeaderView::AddedToWidget() {
  views::FlexLayoutView::AddedToWidget();
  GetFocusManager()->AddFocusChangeListener(this);
  editor_bubble_tracker_.SetScrollView(GetScrollView(this));
}

void TabGroupHeaderView::RemovedFromWidget() {
  GetFocusManager()->RemoveFocusChangeListener(this);
  views::FlexLayoutView::RemovedFromWidget();
}

void TabGroupHeaderView::OnWillChangeFocus(views::View* focused_before,
                                           views::View* focused_now) {
  if (Contains(focused_now)) {
    UpdateEditorBubbleButtonVisibility();
    // If navigating upward from below, the button is initially hidden and gets
    // skipped. We detect reverse focus traversal (from a view physically below
    // this one) and manually forward the focus to the button.
    if (focused_now == this && delegate_->CanShowEditorBubbleButton() &&
        focused_before &&
        focused_before->GetBoundsInScreen().y() > GetBoundsInScreen().y()) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<TabGroupHeaderView> view) {
                if (view && view->editor_bubble_button_) {
                  view->GetFocusManager()->SetFocusedViewWithReason(
                      view->editor_bubble_button_,
                      views::FocusManager::FocusChangeReason::kFocusTraversal);
                }
              },
              weak_ptr_factory_.GetWeakPtr()));
    }
  }
}

void TabGroupHeaderView::OnDidChangeFocus(views::View* focused_before,
                                          views::View* focused_now) {
  if (Contains(focused_before) && !Contains(focused_now)) {
    UpdateEditorBubbleButtonVisibility();
  }
}

void TabGroupHeaderView::ShowContextMenuForViewImpl(
    views::View* source,
    const gfx::Point& point,
    ui::mojom::MenuSourceType source_type) {
  if (editor_bubble_tracker_.is_open()) {
    return;
  }

  // When the context menu is triggered via keyboard, the keyboard event
  // propagates to the textfield inside the Editor Bubble. In those cases, we
  // want to tell the Editor Bubble to stop the event by setting
  // stop_context_menu_propagation to true.
  //
  // However, when the context menu is triggered via mouse, the same event
  // sequence doesn't happen. Stopping the context menu propagation in that case
  // would artificially hide the textfield's context menu the first time the
  // user tried to access it. So we don't want to stop the context menu
  // propagation if this call is reached via mouse.
  //
  // Notably, event behavior with a mouse is inconsistent depending on
  // OS. When not on Mac, the OnMouseReleased() event happens first and opens
  // the Editor Bubble early, preempting the Show() call below. On Mac, the
  // ShowContextMenu() event happens first and the Show() call is made here.
  //
  // So, because of the event order on non-Mac, and because there is no native
  // way to open a context menu via keyboard on Mac, we assume that we've
  // reached this function via mouse if and only if the current OS is Mac.
  // Therefore, we don't stop the menu propagation in that case.
  constexpr bool kStopContextMenuPropagation =
#if BUILDFLAG(IS_MAC)
      false;
#else
      true;
#endif

  if (!expand_on_hover_lock_) {
    expand_on_hover_lock_ = delegate_->AcquireExpandOnHoverLock();
  }

  editor_bubble_tracker_.Opened(
      delegate_->ShowGroupEditorBubble(kStopContextMenuPropagation));
}

bool TabGroupHeaderView::NeedsToShowThumbnail() const {
  return false;
}

bool TabGroupHeaderView::IsValidHoverCardTarget() const {
  return delegate_->IsValid();
}

views::BubbleAnchor TabGroupHeaderView::GetAnchor() {
  return views::BubbleAnchor(this);
}

views::BubbleBorder::Arrow TabGroupHeaderView::GetAnchorPosition() const {
  if (orientation_ == TabStripOrientation::kHorizontal) {
    return views::BubbleBorder::Arrow::TOP_LEFT;
  }
  return views::BubbleBorder::Arrow::LEFT_TOP;
}

tab_groups::TabGroupId TabGroupHeaderView::group() const {
  return delegate_->GetTabGroup().id();
}

bool TabGroupHeaderView::IsGroupFocused() const {
  return delegate_->IsGroupFocused();
}

bool TabGroupHeaderView::HasAgentIcon() const {
  return !IsEphemeralGroup() && !agent_icon_.IsEmpty();
}

void TabGroupHeaderView::OnDataChanged(
    const tabs::TabGroupData& tab_group_data) {
  tab_group_visual_data_ = tab_group_data.visual_data;
  is_shared_ = tab_group_data.is_sharing_group;
  agent_icon_ = tab_group_data.agent_icon;

  if (IsEphemeralGroup()) {
    OnTabCountChanged();
  } else {
    group_header_label_->SetText(tab_group_visual_data_.title());
  }

  UpdateLeadingIconLayout();
  SetInteriorMargin(GetHeaderInsets());
  UpdateColors();
  if (GetColorProvider()) {
    UpdateAttentionState(
        data_sharing::features::IsDataSharingFunctionalityEnabled() &&
        tab_group_data.needs_attention);
  }

  UpdateIsCollapsed();
  UpdateAccessibleName();
  SetHoverCardDataFrom(tab_group_data);
}

void TabGroupHeaderView::OnTabCountChanged() {
  if (IsEphemeralGroup()) {
    const int tab_count = delegate_->GetTabGroup().tab_count();
    group_header_label_->SetText(l10n_util::GetPluralStringFUTF16(
        IDS_TAB_GROUP_HEADER_EPHEMERAL_TAB_COUNT, tab_count));
    UpdateAccessibleName();
  }
}

void TabGroupHeaderView::SetFocusAnimationState(
    const TabGroupFocusAnimationState& state) {
  if (focus_animation_state_ == state) {
    return;
  }
  const bool colors_changed =
      focus_animation_state_.content_opacity != state.content_opacity ||
      focus_animation_state_.blend_color_id != state.blend_color_id ||
      focus_animation_state_.blend_is_agent != state.blend_is_agent ||
      focus_animation_state_.color_blend != state.color_blend;
  focus_animation_state_ = state;
  SetInteriorMargin(GetHeaderInsets());
  if (colors_changed) {
    UpdateColors();
  } else {
    UpdateBackground();
  }
}

void TabGroupHeaderView::UpdateIsCollapsed() {
  const bool is_collapsed = tab_group_visual_data_.is_collapsed();
  if (is_collapsed) {
    GetViewAccessibility().SetIsCollapsed();
  } else {
    GetViewAccessibility().SetIsExpanded();
  }
}

void TabGroupHeaderView::UpdateLeadingIconLayout() {
  const bool show_agent_icon = HasAgentIcon();
  const bool show_leading_icon = show_agent_icon || is_shared_;
  sync_icon_->SetVisible(show_leading_icon);
  if (!show_leading_icon) {
    return;
  }
  const int trailing_margin =
      !tab_group_visual_data_.title().empty() ? kSyncIconLabelPadding : 0;
  sync_icon_->SetProperty(views::kMarginsKey,
                          gfx::Insets::TLBR(0, 0, 0, trailing_margin));
  if (!GetColorProvider() && show_agent_icon &&
      sync_icon_->GetImageModel() != agent_icon_) {
    sync_icon_->SetImage(agent_icon_);
  }
}

void TabGroupHeaderView::UpdateAttentionState(bool needs_attention) {
  if (needs_attention_ == needs_attention) {
    return;
  }
  needs_attention_ = needs_attention;

  if (tab_group_visual_data_.is_collapsed() && needs_attention_) {
    attention_indicator_->SetVisible(true);
    attention_indicator_->SetImage(ui::ImageModel::FromVectorIcon(
        kDefaultTouchFaviconMaskCustomIcon, GetContentForegroundColor(),
        kAttentionIndicatorWidth));
  } else {
    attention_indicator_->SetVisible(false);
  }

  UpdateAccessibleName();
}

void TabGroupHeaderView::UpdateAccessibleName() {
  if (!delegate_->IsValid()) {
    return;
  }
  const tabs::TabGroupData& data = delegate_->GetTabGroupData();
  if (delegate_->GetTabGroup().is_ephemeral()) {
    GetViewAccessibility().SetName(
        tab_groups::GetEphemeralGroupAccessibilityText(data));
    GetViewAccessibility().SetRoleDescription(l10n_util::GetStringUTF16(
        IDS_GROUP_AX_ROLE_DESCRIPTION_EPHEMERAL_GROUP));
    return;
  }
  GetViewAccessibility().RemoveRoleDescription();
  GetViewAccessibility().SetName(
      delegate_->IsGroupFocused()
          ? tab_groups::GetFocusedGroupAccessibilityText(data)
          : tab_groups::GetHoverCardAccessibilityText(data));
}

SkColor TabGroupHeaderView::GetBackgroundColor() const {
  if (!GetColorProvider()) {
    return SK_ColorBLACK;
  }
  const bool frame_active = GetWidget() && GetWidget()->ShouldPaintAsActive();
  if (IsEphemeralGroup()) {
    const SkColor bg_color = GetColorProvider()->GetColor(
        frame_active ? kColorTabGroupEphemeralHeaderBackgroundFrameActive
                     : kColorTabGroupEphemeralHeaderBackgroundFrameInactive);
    if (editor_bubble_tracker_.is_open()) {
      const SkColor press_ink =
          GetColorProvider()->GetColor(ui::kColorSysStateHoverOnSubtle);
      return color_utils::GetResultingPaintColor(press_ink, bg_color);
    }
    return bg_color;
  }
  SkColor bg_color =
      HasAgentIcon() ? GetColorProvider()->GetColor(
                           kColorTabGroupAgentHeaderBackgroundGradientStart)
                     : GetColorProvider()->GetColor(GetTabGroupTabStripColorId(
                           tab_group_visual_data_.color(), frame_active));
  if ((focus_animation_state_.blend_color_id.has_value() ||
       focus_animation_state_.blend_is_agent) &&
      focus_animation_state_.color_blend > 0.0f) {
    const SkColor target_bg_color =
        focus_animation_state_.blend_is_agent
            ? GetColorProvider()->GetColor(
                  kColorTabGroupAgentHeaderBackgroundGradientStart)
            : GetColorProvider()->GetColor(GetTabGroupTabStripColorId(
                  *focus_animation_state_.blend_color_id, frame_active));
    bg_color = color_utils::AlphaBlend(target_bg_color, bg_color,
                                       focus_animation_state_.color_blend);
  }
  return bg_color;
}

SkColor TabGroupHeaderView::GetForegroundColor() const {
  if (!GetColorProvider()) {
    return SK_ColorBLACK;
  }
  if (IsEphemeralGroup()) {
    const bool frame_active = GetWidget() && GetWidget()->ShouldPaintAsActive();
    return GetColorProvider()->GetColor(
        frame_active ? kColorTabGroupEphemeralHeaderForegroundFrameActive
                     : kColorTabGroupEphemeralHeaderForegroundFrameInactive);
  }
  const bool is_blending_color =
      (focus_animation_state_.blend_color_id.has_value() ||
       focus_animation_state_.blend_is_agent) &&
      focus_animation_state_.color_blend > 0.0f;
  if (HasAgentIcon() && !is_blending_color) {
    return GetColorProvider()->GetColor(kColorTabGroupAgentHeaderForeground);
  }
  return color_utils::GetColorWithMaxContrast(GetBackgroundColor());
}

SkColor TabGroupHeaderView::GetContentForegroundColor() const {
  const SkColor fg_color = GetForegroundColor();
  const float content_opacity = focus_animation_state_.content_opacity;
  if (content_opacity >= 1.0f ||
      (!IsEphemeralGroup() &&
       !focus_animation_state_.blend_color_id.has_value() &&
       !focus_animation_state_.blend_is_agent)) {
    return fg_color;
  }
  return SkColorSetA(fg_color, base::ClampRound<U8CPU>(SkColorGetA(fg_color) *
                                                       content_opacity));
}

void TabGroupHeaderView::UpdateColors() {
  if (!GetColorProvider()) {
    return;
  }
  const SkColor foreground_color = GetForegroundColor();
  const SkColor content_color = GetContentForegroundColor();

  // Update label.
  group_header_label_->SetEnabledColor(content_color);

  // Update leading icon (agent icon replaces the share icon when present) and
  // attention indicator.
  const bool show_agent_icon = HasAgentIcon();
  sync_icon_->SetVisible(show_agent_icon || is_shared_);
  if (show_agent_icon) {
    const ui::ImageModel resolved_icon = TabGroupStyle::ResolveAgentHeaderIcon(
        agent_icon_, content_color, kIconSize, GetColorProvider());
    if (sync_icon_->GetImageModel() != resolved_icon) {
      sync_icon_->SetImage(resolved_icon);
    }
  } else if (is_shared_) {
    const ui::ImageModel share_icon = ui::ImageModel::FromVectorIcon(
        features::IsRoundedIconsEnabled() ? kGroupCustomIcon
                                          : kPeopleGroupOldIcon,
        content_color, kIconSize);
    if (sync_icon_->GetImageModel() != share_icon) {
      sync_icon_->SetImage(share_icon);
    }
  }
  if (tab_group_visual_data_.is_collapsed() && needs_attention_) {
    attention_indicator_->SetVisible(true);
    attention_indicator_->SetImage(ui::ImageModel::FromVectorIcon(
        kDefaultTouchFaviconMaskCustomIcon, content_color,
        kAttentionIndicatorWidth));
  } else {
    attention_indicator_->SetVisible(false);
  }

  // Update editor bubble button.
  if (editor_bubble_button_) {
    UpdateEditorButtonColors(editor_bubble_button_, IsEphemeralGroup()
                                                        ? content_color
                                                        : foreground_color);
    UpdateEditorBubbleButtonVisibility();
  }

  // Update collapse icon.
  if (collapse_icon_) {
    collapse_icon_->SetVisible(!delegate_->ShouldUseFocusedHeaderStyle());
    collapse_icon_->SetImage(ui::ImageModel::FromVectorIcon(
        tab_group_visual_data_.is_collapsed()
            ? features::IsRoundedIconsEnabled()
                  ? kKeyboardArrowDownIcon
                  : kKeyboardArrowDownChromeRefreshOldIcon
        : features::IsRoundedIconsEnabled()
            ? vector_icons::kKeyboardArrowUpIcon
            : kKeyboardArrowUpChromeRefreshOldIcon,
        content_color, kIconSize));
  }

  UpdateBackground();
}

void TabGroupHeaderView::UpdateBackground() {
  if (!GetColorProvider()) {
    return;
  }
  const float focus_progress = focus_animation_state_.progress.value_or(
      delegate_->ShouldUseFocusedHeaderStyle() ? 1.0f : 0.0f);
  const gfx::RoundedCornersF radii =
      TabGroupStyle::GetHeaderCornerRadii(orientation_, focus_progress);
  const bool is_blending_color =
      (focus_animation_state_.blend_color_id.has_value() ||
       focus_animation_state_.blend_is_agent) &&
      focus_animation_state_.color_blend > 0.0f;
  if (HasAgentIcon() && !is_blending_color) {
    SetBackground(TabGroupStyle::CreateAgentHeaderBackground(
        kColorTabGroupAgentHeaderBackgroundGradientStart,
        kColorTabGroupAgentHeaderBackgroundGradientEnd, radii));
    return;
  }
  SetBackground(
      views::CreateRoundedRectBackground(GetBackgroundColor(), radii));
}

void TabGroupHeaderView::UpdateEditorBubbleButtonVisibility(
    std::optional<bool> hovered) {
  // The editor bubble button only exists in the vertical orientation.
  if (!editor_bubble_button_) {
    return;
  }

  const bool is_hovered_or_focused =
      hovered.value_or(IsMouseHovered()) ||
      (GetFocusManager() && Contains(GetFocusManager()->GetFocusedView()));
  const bool is_focused = delegate_->ShouldUseFocusedHeaderStyle();
  editor_bubble_button_->SetBorder(
      is_focused ? views::CreateEmptyBorder(gfx::Insets())
                 : std::unique_ptr<views::Border>(
                       editor_bubble_button_->CreateDefaultBorder()));
  editor_bubble_button_->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(
          is_focused ? views::MinimumFlexSizeRule::kPreferred
                     : views::MinimumFlexSizeRule::kScaleToMinimumSnapToZero,
          is_focused ? views::MaximumFlexSizeRule::kUnbounded
                     : views::MaximumFlexSizeRule::kPreferred)
          .WithAlignment(views::LayoutAlignment::kEnd));
  // In focus mode, the button is always visible. It should never be visible in
  // the collapsed state. Otherwise it is visible on hover or when the editor
  // bubble is open.
  editor_bubble_button_->SetVisible(
      is_focused ||
      (delegate_->CanShowEditorBubbleButton() &&
       (editor_bubble_tracker_.is_open() || is_hovered_or_focused)));
}

void TabGroupHeaderView::OnBubbleOpened() {
  if (!expand_on_hover_lock_) {
    expand_on_hover_lock_ = delegate_->AcquireExpandOnHoverLock();
  }
  if (!hover_card_hide_lock_) {
    hover_card_hide_lock_ = delegate_->AcquireHoverCardHideLock();
  }
  if (auto* closing_helper = delegate_->GetTabClosingHelper()) {
    closing_helper->PauseMouseWatcher();
  }

  UpdateEditorBubbleButtonVisibility();
  UpdateColors();
}

void TabGroupHeaderView::OnBubbleClosed() {
  expand_on_hover_lock_.reset();
  hover_card_hide_lock_.reset();
  if (auto* closing_helper = delegate_->GetTabClosingHelper()) {
    closing_helper->ResumeMouseWatcher();
  }
  UpdateEditorBubbleButtonVisibility();
  UpdateColors();
}

void TabGroupHeaderView::ShowEditorBubble() {
  if (editor_bubble_tracker_.is_open()) {
    return;
  }
  if (!expand_on_hover_lock_) {
    expand_on_hover_lock_ = delegate_->AcquireExpandOnHoverLock();
  }

  editor_bubble_tracker_.Opened(delegate_->ShowGroupEditorBubble(
      /*stop_context_menu_propagation=*/false));
}

gfx::Insets TabGroupHeaderView::ApplyTitleVisualCenteringOffset(
    gfx::Insets insets) const {
  if (orientation_ == TabStripOrientation::kHorizontal &&
      (!sync_icon_ || !sync_icon_->GetVisible()) &&
      (!attention_indicator_ || !attention_indicator_->GetVisible())) {
    const int offset =
        GetTitleVisualCenteringOffset(tab_group_visual_data_.title());
    return gfx::Insets::TLBR(insets.top(), insets.left() + offset,
                             insets.bottom(), insets.right() - offset);
  }
  return insets;
}

gfx::Insets TabGroupHeaderView::GetTargetHeaderInsets() const {
  return ApplyTitleVisualCenteringOffset(TabGroupStyle::GetHeaderInsets(
      orientation_, delegate_->ShouldUseFocusedHeaderStyle()));
}

gfx::Insets TabGroupHeaderView::GetHeaderInsets() const {
  // Ephemeral headers keep their focused insets and collapse in width instead
  // (see the group layouts), so only persistent headers interpolate.
  if (orientation_ == TabStripOrientation::kHorizontal &&
      focus_animation_state_.progress.has_value() && !IsEphemeralGroup()) {
    const float p = *focus_animation_state_.progress;
    const gfx::Insets unfocused = ApplyTitleVisualCenteringOffset(
        TabGroupStyle::GetHeaderInsets(orientation_,
                                       /*in_focused_state=*/false));
    const gfx::Insets focused = ApplyTitleVisualCenteringOffset(
        TabGroupStyle::GetHeaderInsets(orientation_,
                                       /*in_focused_state=*/true));
    return gfx::Insets::TLBR(
        gfx::Tween::LinearIntValueBetween(p, unfocused.top(), focused.top()),
        gfx::Tween::LinearIntValueBetween(p, unfocused.left(), focused.left()),
        gfx::Tween::LinearIntValueBetween(p, unfocused.bottom(),
                                          focused.bottom()),
        gfx::Tween::LinearIntValueBetween(p, unfocused.right(),
                                          focused.right()));
  }
  gfx::Insets insets = GetTargetHeaderInsets();
  if (orientation_ == TabStripOrientation::kVertical &&
      focus_animation_state_.content_horizontal_offset != 0) {
    insets.set_left(std::max(
        0, insets.left() + focus_animation_state_.content_horizontal_offset));
  }
  return insets;
}

bool TabGroupHeaderView::IsEphemeralGroup() const {
  return delegate_->IsValid() && delegate_->GetTabGroup().is_ephemeral();
}

BEGIN_METADATA(TabGroupHeaderView)
END_METADATA
