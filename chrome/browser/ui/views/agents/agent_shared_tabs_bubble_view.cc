// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_shared_tabs_bubble_view.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/grit/generated_resources.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_id.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/style/typography.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace agents {

namespace {

constexpr int kFaviconSizeDip = 16;
constexpr int kMaxScrollHeightDip = 280;
constexpr int kRowCornerRadiusDip = 8;
constexpr int kRowHorizontalPaddingDip = 6;
constexpr int kRowSpacingDip = 8;
constexpr int kRowVerticalPaddingDip = 4;
constexpr int kSecondarySeparatorMarginDip = 4;

class TabRowButton : public views::Button {
  METADATA_HEADER(TabRowButton, views::Button)

 public:
  explicit TabRowButton(PressedCallback callback)
      : views::Button(std::move(callback)),
        ink_drop_container_(
            AddChildView(std::make_unique<views::InkDropContainerView>())) {
    ink_drop_container_->SetAutoMatchParentBounds(true);
    ink_drop_container_->SetVisible(false);
    SetFocusBehavior(FocusBehavior::ALWAYS);
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(),
                                                  kRowCornerRadiusDip);
    views::InkDrop::Get(this)->SetMode(views::InkDropHost::InkDropMode::ON);
    views::InkDrop::UseInkDropForFloodFillRipple(views::InkDrop::Get(this),
                                                 /*highlight_on_hover=*/true,
                                                 /*highlight_on_focus=*/false);
    views::InkDrop::Get(this)->SetBaseColor(kColorHoverButtonBackgroundHovered);
    views::InkDrop::Get(this)->SetVisibleOpacity(1.0f);
    views::InkDrop::Get(this)->SetHighlightOpacity(1.0f);
  }
  ~TabRowButton() override {
    // Remove the InkDrop before ~View so it does not call the non-overridden
    // RemoveLayerFromRegions() during base-class destruction.
    views::InkDrop::Remove(this);
  }

  // views::View:
  void AddLayerToRegion(ui::Layer* new_layer,
                        views::LayerRegion region) override {
    ink_drop_container_->SetVisible(true);
    ink_drop_container_->AddLayerToRegion(new_layer, region);
  }

  void RemoveLayerFromRegions(ui::Layer* old_layer) override {
    ink_drop_container_->RemoveLayerFromRegions(old_layer);
    ink_drop_container_->SetVisible(false);
  }

 private:
  raw_ptr<views::InkDropContainerView> ink_drop_container_ = nullptr;
};

BEGIN_METADATA(TabRowButton)
END_METADATA

// Single shared-tab row containing a focusable `TabRowButton` (favicon, title,
// head-elided origin + non-shrinking access mode) and a `Stop` button.
// Supports in-place updates so live tab UI changes preserve focus and scroll.
class TabRowView : public views::View {
  METADATA_HEADER(TabRowView, views::View)

 public:
  TabRowView(
      const AgentSharedTabEntry& entry,
      AgentSharedTabsBubbleView::ActivateTabCallback on_activate_tab,
      AgentSharedTabsBubbleView::StopSharingTabCallback on_stop_sharing_tab)
      : entry_(entry), on_stop_sharing_tab_(std::move(on_stop_sharing_tab)) {
    auto* row_layout = SetLayoutManager(std::make_unique<views::FlexLayout>());
    row_layout->SetOrientation(views::LayoutOrientation::kHorizontal);
    row_layout->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
    row_layout->SetDefault(views::kMarginsKey,
                           gfx::Insets::TLBR(0, 0, 0, kRowSpacingDip));

    // Clickable row button wrapping favicon and labels to jump to the tab.
    auto tab_button = std::make_unique<TabRowButton>(
        base::BindRepeating(std::move(on_activate_tab), entry.tab));
    auto* button_layout =
        tab_button->SetLayoutManager(std::make_unique<views::FlexLayout>());
    button_layout->SetOrientation(views::LayoutOrientation::kHorizontal);
    button_layout->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
    button_layout->SetInteriorMargin(
        gfx::Insets::VH(kRowVerticalPaddingDip, kRowHorizontalPaddingDip));
    button_layout->SetDefault(views::kMarginsKey,
                              gfx::Insets::TLBR(0, 0, 0, kRowSpacingDip));
    tab_button->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                                 views::MinimumFlexSizeRule::kScaleToZero,
                                 views::MaximumFlexSizeRule::kUnbounded));

    auto icon_view = std::make_unique<views::ImageView>();
    icon_view->SetCanProcessEventsWithinSubtree(false);
    icon_view->SetImageSize(gfx::Size(kFaviconSizeDip, kFaviconSizeDip));
    icon_view_ = tab_button->AddChildView(std::move(icon_view));

    auto text_container = std::make_unique<views::View>();
    text_container->SetCanProcessEventsWithinSubtree(false);
    text_container->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical));
    text_container->SetProperty(views::kMarginsKey, gfx::Insets());
    text_container->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                                 views::MinimumFlexSizeRule::kScaleToZero,
                                 views::MaximumFlexSizeRule::kUnbounded));

    auto title_label = std::make_unique<views::Label>(
        std::u16string(), views::style::CONTEXT_LABEL,
        views::style::STYLE_BODY_3_EMPHASIS);
    title_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    title_label_ = text_container->AddChildView(std::move(title_label));

    // Split the secondary line into a head-elided, shrinkable origin label
    // and a non-shrinking access-level label so long subdomains cannot push
    // the registrable domain or the Controlling/Reading indicator off-screen.
    auto secondary_container = std::make_unique<views::View>();
    auto* secondary_layout = secondary_container->SetLayoutManager(
        std::make_unique<views::FlexLayout>());
    secondary_layout->SetOrientation(views::LayoutOrientation::kHorizontal);
    secondary_layout->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);

    auto origin_label = std::make_unique<views::Label>(
        std::u16string(), views::style::CONTEXT_LABEL,
        views::style::STYLE_BODY_4);
    origin_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    origin_label->SetElideBehavior(gfx::ELIDE_HEAD);
    origin_label->SetEnabledColor(ui::kColorLabelForegroundSecondary);
    origin_label->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                                 views::MinimumFlexSizeRule::kScaleToZero,
                                 views::MaximumFlexSizeRule::kPreferred));
    origin_label_ = secondary_container->AddChildView(std::move(origin_label));

    auto separator_label = std::make_unique<views::Label>(
        l10n_util::GetStringUTF16(IDS_AGENTS_SHARED_TABS_SECONDARY_SEPARATOR),
        views::style::CONTEXT_LABEL, views::style::STYLE_BODY_4);
    separator_label->SetEnabledColor(ui::kColorLabelForegroundSecondary);
    separator_label->SetProperty(
        views::kMarginsKey, gfx::Insets::VH(0, kSecondarySeparatorMarginDip));
    separator_label_ =
        secondary_container->AddChildView(std::move(separator_label));

    auto access_label = std::make_unique<views::Label>(
        std::u16string(), views::style::CONTEXT_LABEL,
        views::style::STYLE_BODY_4);
    access_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    access_label->SetEnabledColor(ui::kColorLabelForegroundSecondary);
    access_label_ = secondary_container->AddChildView(std::move(access_label));

    text_container->AddChildView(std::move(secondary_container));
    tab_button->AddChildView(std::move(text_container));
    tab_button_ = AddChildView(std::move(tab_button));

    auto stop_button = std::make_unique<views::MdTextButton>(
        base::BindRepeating(&TabRowView::HandleStopClicked,
                            base::Unretained(this)),
        l10n_util::GetStringUTF16(IDS_AGENTS_SHARED_TABS_STOP_BUTTON));
    stop_button->SetStyle(ui::ButtonStyle::kTonal);
    stop_button->SetProperty(views::kMarginsKey, gfx::Insets());
    stop_button_ = AddChildView(std::move(stop_button));

    Update(entry);
  }
  TabRowView(const TabRowView&) = delete;
  TabRowView& operator=(const TabRowView&) = delete;
  ~TabRowView() override = default;

  tabs::TabHandle tab() const { return entry_.tab; }
  views::Button* tab_button() { return tab_button_; }
  views::MdTextButton* stop_button() { return stop_button_; }

  void Update(const AgentSharedTabEntry& entry) {
    entry_ = entry;

    icon_view_->SetImage(entry.favicon.IsEmpty()
                             ? ui::ImageModel::FromVectorIcon(
                                   kTabIcon, ui::kColorIcon, kFaviconSizeDip)
                             : entry.favicon);
    title_label_->SetText(entry.title);

    const std::u16string access = l10n_util::GetStringUTF16(
        entry.can_write ? IDS_AGENTS_SHARED_TABS_ACCESS_CONTROLLING
                        : IDS_AGENTS_SHARED_TABS_ACCESS_READING);
    access_label_->SetText(access);

    // Omit the origin on the secondary line when untitled tabs already fall
    // back to displaying the origin as their title.
    const bool show_origin =
        !entry.origin.empty() && entry.title != entry.origin;
    origin_label_->SetVisible(show_origin);
    separator_label_->SetVisible(show_origin);
    if (show_origin) {
      origin_label_->SetText(entry.origin);
    }

    const std::u16string details =
        show_origin
            ? l10n_util::GetStringFUTF16(IDS_AGENTS_SHARED_TABS_SECONDARY_TEXT,
                                         entry.origin, access)
            : access;
    tab_button_->GetViewAccessibility().SetName(l10n_util::GetStringFUTF16(
        IDS_AGENTS_SHARED_TABS_ROW_ACCESSIBLE_NAME, entry.title, details));
    stop_button_->GetViewAccessibility().SetName(l10n_util::GetStringFUTF16(
        IDS_AGENTS_SHARED_TABS_STOP_BUTTON_ACCESSIBLE_NAME, entry.title));
  }

 private:
  void HandleStopClicked() { on_stop_sharing_tab_.Run(entry_); }

  AgentSharedTabEntry entry_;
  AgentSharedTabsBubbleView::StopSharingTabCallback on_stop_sharing_tab_;
  raw_ptr<views::Button> tab_button_ = nullptr;
  raw_ptr<views::ImageView> icon_view_ = nullptr;
  raw_ptr<views::Label> title_label_ = nullptr;
  raw_ptr<views::Label> origin_label_ = nullptr;
  raw_ptr<views::Label> separator_label_ = nullptr;
  raw_ptr<views::Label> access_label_ = nullptr;
  raw_ptr<views::MdTextButton> stop_button_ = nullptr;
};

BEGIN_METADATA(TabRowView)
END_METADATA

}  // namespace

AgentSharedTabsBubbleView::AgentSharedTabsBubbleView(
    views::View* anchor_view,
    const AgentSharedTabsSnapshot& initial_snapshot,
    ActivateTabCallback on_activate_tab,
    StopSharingTabCallback on_stop_sharing_tab)
    : views::BubbleDialogDelegate(anchor_view),
      on_activate_tab_(std::move(on_activate_tab)),
      on_stop_sharing_tab_(std::move(on_stop_sharing_tab)) {
  SetArrow(views::BubbleBorder::TOP_RIGHT);
  SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  SetShowCloseButton(true);
  // `AgentSharedTabsChip` manages its pressed state via
  // `MenuButtonController::PressedLock`.
  set_highlight_button_when_shown(false);
  set_fixed_width(views::LayoutProvider::Get()->GetDistanceMetric(
      views::DISTANCE_BUBBLE_PREFERRED_WIDTH));

  auto scroll_view = std::make_unique<views::ScrollView>();
  scroll_view->ClipHeightTo(0, kMaxScrollHeightDip);
  scroll_view->SetHorizontalScrollBarMode(
      views::ScrollView::ScrollBarMode::kDisabled);
  scroll_view->SetDrawOverflowIndicator(false);

  // Inset the list slightly so row and Stop FocusRing halos are not clipped by
  // the ScrollView viewport.
  const int focus_ring_inset =
      static_cast<int>(views::FocusRing::kDefaultHaloThickness);
  auto list_container = std::make_unique<views::View>();
  list_container->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(focus_ring_inset),
      kRowSpacingDip));
  tab_list_container_tracker_.SetView(
      scroll_view->SetContents(std::move(list_container)));

  SetContentsView(std::move(scroll_view));
  Update(initial_snapshot);
}

AgentSharedTabsBubbleView::~AgentSharedTabsBubbleView() = default;

void AgentSharedTabsBubbleView::Update(
    const AgentSharedTabsSnapshot& snapshot) {
  views::View* tab_list_container = tab_list_container_tracker_.view();
  if (!tab_list_container) {
    return;
  }

  SetTitle(snapshot.agent_title.empty()
               ? l10n_util::GetStringUTF16(
                     IDS_AGENTS_SHARED_TABS_BUBBLE_TITLE_DEFAULT_AGENT)
               : l10n_util::GetStringFUTF16(IDS_AGENTS_SHARED_TABS_BUBBLE_TITLE,
                                            snapshot.agent_title));
  SetSubtitle(snapshot.conversation_title);

  // Update existing rows in place when the ordered list of tab handles is
  // unchanged, preserving keyboard focus, hover state, and scroll offset.
  bool updated_in_place = false;
  if (!snapshot.tabs.empty() &&
      tab_list_container->children().size() == snapshot.tabs.size()) {
    bool all_rows_match = true;
    for (size_t i = 0; i < snapshot.tabs.size(); ++i) {
      auto* row = views::AsViewClass<TabRowView>(
          tab_list_container->children()[i].get());
      if (!row || row->tab() != snapshot.tabs[i].tab) {
        all_rows_match = false;
        break;
      }
    }
    if (all_rows_match) {
      for (size_t i = 0; i < snapshot.tabs.size(); ++i) {
        views::AsViewClass<TabRowView>(tab_list_container->children()[i].get())
            ->Update(snapshot.tabs[i]);
      }
      updated_in_place = true;
    }
  }

  if (!updated_in_place) {
    // Capture focus within the current rows before rebuilding so revoking a tab
    // with keyboard activation moves focus cleanly to a neighboring control.
    views::FocusManager* focus_manager =
        GetWidget() ? GetWidget()->GetFocusManager() : nullptr;
    views::View* focused_view =
        focus_manager ? focus_manager->GetFocusedView() : nullptr;
    std::optional<size_t> focused_row_index;
    bool focused_stop_button = false;
    if (focused_view) {
      for (size_t i = 0; i < tab_list_container->children().size(); ++i) {
        auto* row = views::AsViewClass<TabRowView>(
            tab_list_container->children()[i].get());
        if (row && row->Contains(focused_view)) {
          focused_row_index = i;
          focused_stop_button = row->stop_button()->Contains(focused_view);
          break;
        }
      }
    }

    tab_list_container->RemoveAllChildViews();

    if (snapshot.tabs.empty()) {
      auto empty_label = std::make_unique<views::Label>(
          l10n_util::GetStringUTF16(IDS_AGENTS_SHARED_TABS_EMPTY),
          views::style::CONTEXT_LABEL, views::style::STYLE_BODY_3);
      empty_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
      empty_label->SetEnabledColor(ui::kColorLabelForegroundSecondary);
      empty_label->SetMultiLine(true);
      tab_list_container->AddChildView(std::move(empty_label));
      if (focused_row_index.has_value()) {
        if (views::BubbleFrameView* frame = GetBubbleFrameView();
            frame && frame->close_button()) {
          frame->close_button()->RequestFocus();
        }
      }
    } else {
      for (const AgentSharedTabEntry& entry : snapshot.tabs) {
        tab_list_container->AddChildView(std::make_unique<TabRowView>(
            entry, on_activate_tab_, on_stop_sharing_tab_));
      }

      if (focused_row_index.has_value()) {
        const size_t target_index = std::min(
            *focused_row_index, tab_list_container->children().size() - 1);
        if (auto* target_row = views::AsViewClass<TabRowView>(
                tab_list_container->children()[target_index].get())) {
          views::View* target_control =
              focused_stop_button
                  ? static_cast<views::View*>(target_row->stop_button())
                  : static_cast<views::View*>(target_row->tab_button());
          target_control->RequestFocus();
        }
      }
    }
  }

  if (GetWidget()) {
    SizeToContents();
  }
}

}  // namespace agents
