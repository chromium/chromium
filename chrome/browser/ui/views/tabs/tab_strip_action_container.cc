// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_strip_action_container.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/notimplemented.h"
#include "build/build_config.h"
#include "chrome/browser/actor/ui/actor_ui_metrics.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/glic/browser_ui/activity_list_bubble/glic_activity_list_bubble.h"
#include "chrome/browser/glic/browser_ui/activity_list_bubble/glic_activity_list_bubble_controller.h"
#include "chrome/browser/glic/browser_ui/glic_actor_nudge_controller.h"
#include "chrome/browser/glic/browser_ui/glic_nudge_controller.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_controller.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/public/service/legacy_glic_activity_manager.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/browser/ui/views/frame/frame_separator.h"
#include "chrome/browser/ui/views/tabs/glic/glic_and_actor_buttons_container.h"
#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_actor_task_icon.h"
#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_button.h"
#include "chrome/browser/ui/views/tabs/tab_strip_nudge_button.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/branded_strings.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/mouse_watcher.h"
#include "ui/views/mouse_watcher_view_host.h"
#include "ui/views/view_class_properties.h"

namespace {

constexpr int kInsideBorderAroundGlicButtons = 2;
constexpr int kOutsideBorderAroundGlicButtons = 11;
#if !BUILDFLAG(IS_MAC)
constexpr int kLargeSpaceBetweenSeparatorRight = 8;
constexpr int kLargeSpaceBetweenSeparatorLeft = 2;
#endif  // !BUILDFLAG(IS_MAC)
using WidthState = glic::TabStripGlicActorTaskIcon::WidthState;

bool g_disable_hover_lock_for_testing = false;

gfx::Insets NormalizeGlicVerticalInsets(gfx::Insets border_insets) {
  const int min_vertical_inset =
      std::min(border_insets.top(), border_insets.bottom());
  border_insets.set_top_bottom(min_vertical_inset, min_vertical_inset);
  return border_insets;
}

gfx::Insets GetUnsplitGlicButtonBorder(gfx::Insets border_insets) {
  border_insets = NormalizeGlicVerticalInsets(border_insets);
  return gfx::Insets().set_left_right(border_insets.top(),
                                      border_insets.bottom()) +
         border_insets;
}
}  // namespace

TabStripActionContainer::TabStripActionContainer(
    BrowserWindowInterface* browser_window_interface)
    : locked_expansion_view_(this),
      browser_window_interface_(browser_window_interface) {
  SetProperty(views::kElementIdentifierKey, kTabStripActionContainerElementId);

  mouse_watcher_ = std::make_unique<views::MouseWatcher>(
      std::make_unique<views::MouseWatcherViewHost>(locked_expansion_view_,
                                                    gfx::Insets()),
      this);

  if (agents::AgentService* agent_service =
          agents::AgentServiceFactory::GetForProfile(
              browser_window_interface_->GetProfile())) {
    agent_buttons_container_ =
        AddChildView(std::make_unique<agents::AgentToolbarButtonsContainer>(
            browser_window_interface_, *agent_service,
            agents::AgentToolbarButtonsContainer::Style::kTabStrip));
    agent_buttons_container_->SetCanShow(false);
    agent_buttons_container_->SetProperty(views::kCrossAxisAlignmentKey,
                                          views::LayoutAlignment::kCenter);
  }

  if (glic::GlicEnabling::IsProfileEligible(
          browser_window_interface_->GetProfile()) &&
      !base::FeatureList::IsEnabled(
          features::kGlicHorizontalTabToolbarButton) &&
      !base::FeatureList::IsEnabled(
          features::kGlicHorizontalTabToolbarButtonWhitespace)) {
    if ((base::FeatureList::IsEnabled(features::kGlicActorUi) &&
         features::kGlicActorUiTaskIcon.Get()) ||
        glic::GetGlicProviderSpec(browser_window_interface_->GetProfile())
            .SupportsFeature(glic::GlicFeature::kActivityHub)) {
      glic_actor_button_container_ =
          AddChildView(CreateGlicActorButtonContainer());
      glic_secondary_button_ = glic_actor_button_container_->AddChildView(
          CreateGlicSecondaryButton());
      UpdateGlicSecondaryButtonVisibility(false);
      glic_actor_button_container_->SetVisible(false);
    }
    glic_button_ = AddChildView(CreateGlicButton());
  }

  if (glic::GlicEnabling::IsProfileEligible(
          browser_window_interface_->GetProfile()) ||
      agent_buttons_container_) {
#if !BUILDFLAG(IS_MAC)
    auto* const separator = AddChildView(std::make_unique<FrameSeparator>());
    separator->SetBorderRadius(TabStyle::Get()->GetSeparatorCornerRadius());
    separator->SetPreferredSize(TabStyle::Get()->GetSeparatorSize());
    separator->SetColorId(kColorTabDividerFrameActive);
    separator->SetInactiveColorId(kColorTabDividerFrameInactive);

    gfx::Insets margin;
    margin.set_left_right(kLargeSpaceBetweenSeparatorLeft,
                          kLargeSpaceBetweenSeparatorRight);

    separator->SetProperty(views::kMarginsKey, margin);

    separator_ = separator;
    UpdateSeparatorVisibility();
#endif  // !BUILDFLAG(IS_MAC)
  }

  SetLayoutManager(std::make_unique<views::FlexLayout>())
      ->SetOrientation(views::LayoutOrientation::kHorizontal)
      .SetMainAxisAlignment(views::LayoutAlignment::kStart)
      .SetCrossAxisAlignment(views::LayoutAlignment::kCenter)
      .SetCollapseMargins(false);

  if (auto* glic_split_button_controller =
          glic::GlicSplitButtonController::From(browser_window_interface)) {
    glic_split_button_controller_ = glic_split_button_controller->GetWeakPtr();
    glic_split_button_controller_->SetHorizontalTabsDelegate(this);
  }
}

TabStripActionContainer::~TabStripActionContainer() {
  if (scoped_tab_strip_modal_ui_) {
    scoped_tab_strip_modal_ui_.reset();
  }
  if (glic_split_button_controller_) {
    glic_split_button_controller_->SetHorizontalTabsDelegate(nullptr);
  }
}

// static
base::AutoReset<bool> TabStripActionContainer::DisableHoverLockForTesting() {
  return base::AutoReset<bool>(&g_disable_hover_lock_for_testing, true);
}

void TabStripActionContainer::AddedToWidget() {
  views::View::AddedToWidget();
  if (glic_split_button_controller_) {
    if (glic_split_button_controller_->actor_nudge_controller()) {
      glic_split_button_controller_->actor_nudge_controller()
          ->UpdateCurrentActorNudgeState();
    } else if (glic::GetGlicProviderSpec(
                   browser_window_interface_->GetProfile())
                   .SupportsFeature(glic::GlicFeature::kActivityHub)) {
      glic_split_button_controller_->UpdateSplitButtonState();
    }
  }
}

void TabStripActionContainer::ChildVisibilityChanged(views::View* child) {
  views::View::ChildVisibilityChanged(child);
  if (child == agent_buttons_container_) {
    UpdateSeparatorVisibility();
  }
}

void TabStripActionContainer::OnThemeChanged() {
  views::View::OnThemeChanged();
  UpdateReservedGlicWidth();
}

void TabStripActionContainer::OnDeviceScaleFactorChanged(
    float old_device_scale_factor,
    float new_device_scale_factor) {
  views::View::OnDeviceScaleFactorChanged(old_device_scale_factor,
                                          new_device_scale_factor);
  UpdateReservedGlicWidth();
}

void TabStripActionContainer::MouseMovedOutOfHost() {
  SetLockedExpansionMode(LockedExpansionMode::kNone, nullptr);
}

void TabStripActionContainer::OnTriggerGlicNudgeUI(glic::NudgeParams params) {
  if (IsSecondaryButtonInNudgeState()) {
    return;
  }

  if (!glic_button_) {
    return;
  }

  if (!params.label.empty()) {
    glic_button_->SetNudgeLabel(std::move(params.label));
    if (!glic_button_->GetIsShowingNudge()) {
      ShowTabStripNudge(glic_button_);
    }
  }
}

void TabStripActionContainer::OnHideGlicNudgeUI() {
  if (glic_button_ && (glic_button_->GetIsShowingNudge() ||
                       locked_expansion_button_ == glic_button_)) {
    HideTabStripNudge(glic_button_);
  }
}

bool TabStripActionContainer::GetIsShowingGlicNudge() {
  return glic_button_ && glic_button_->GetIsShowingNudge();
}

void TabStripActionContainer::SetGlicShowState(bool show) {
  should_show_glic_button_ = show;
  if (glic_button_) {
    UpdateGlicButtonVisibility();
  }
  UpdateSeparatorVisibility();
  UpdateReservedGlicWidth();
}

bool TabStripActionContainer::CanPlayGlicWayfindingCue() const {
  return glic_button_ != nullptr;
}

void TabStripActionContainer::SetHoldingGlicWayfindingOpenLook(bool hold) {
  if (glic_button_) {
    glic_button_->SetHoldingWayfindingOpenLook(hold);
  }
}

void TabStripActionContainer::PlayGlicWayfindingCue() {
  if (glic_button_) {
    glic_button_->PlayWayfindingCue();
  }
}

void TabStripActionContainer::SetGlicPanelIsOpen(bool open) {
  if (!glic_button_) {
    return;
  }

  glic_button_->SetGlicPanelIsOpen(open);
}

void TabStripActionContainer::ShowGlicSecondaryButton() {
  if (!glic_button_ || !glic_secondary_button_ ||
      !glic_actor_button_container_) {
    return;
  }

  if (locked_expansion_button_ == glic_secondary_button_ &&
      locked_expansion_mode_ == LockedExpansionMode::kWillShow) {
    ClearLockedExpansionForSecondaryButton();
  }

  // If the nudge is showing (ex: previous state was CheckTasks), hide the
  // nudge.
  if (IsSecondaryButtonInNudgeState()) {
    HideTabStripNudge(glic_secondary_button_);
    return;
  }

  AttachGlicSecondaryButton();
  if (glic::GetGlicProviderSpec(browser_window_interface_->GetProfile())
          .SupportsFeature(glic::GlicFeature::kActivityHub)) {
    glic_button_->Expand();
  } else {
    glic_button_->Collapse();
  }

  AnimateSecondaryButton(WidthState::kIcon);
}

void TabStripActionContainer::HideGlicSecondaryButton() {
  ClearLockedExpansionForSecondaryButton();
  if (!glic_secondary_button_) {
    return;
  }
  if (!IsShowingGlicSecondaryButton()) {
    glic_secondary_button_->AnimateToWidthState(WidthState::kHidden,
                                                /*animate=*/false);
    return;
  }

  AnimateSecondaryButton(WidthState::kHidden);
}

bool TabStripActionContainer::GetIsShowingGlicSecondaryNudge() {
  return IsSecondaryButtonInNudgeState() &&
         !(locked_expansion_mode_ == LockedExpansionMode::kWillHide &&
           locked_expansion_button_ == glic_secondary_button_);
}

views::FlexLayoutView* TabStripActionContainer::glic_actor_button_container() {
  return glic_actor_button_container_;
}

void TabStripActionContainer::SetGlicSecondaryNudgeLabel(
    const std::u16string& nudge_label) {
  ShowGlicSecondaryNudge(nudge_label);
}

void TabStripActionContainer::TriggerGlicSecondaryNudge(
    const std::u16string& nudge_label) {
  ShowGlicSecondaryNudge(nudge_label);
}

void TabStripActionContainer::SetGlicSecondaryButtonPressedState(bool pressed) {
  if (!glic_secondary_button_) {
    return;
  }
  glic_secondary_button_->SetPressedState(pressed);
}

void TabStripActionContainer::UpdateGlicSplitButtonUi(
    const glic::GlicSplitButtonUiState& state) {
  if (glic_secondary_button_) {
    glic_secondary_button_->UpdateSplitButtonUi(state, *this);
  }
}

void TabStripActionContainer::ShowActivityListBubble() {
  if (!glic_secondary_button_) {
    return;
  }
  if (activity_list_bubble_) {
    activity_list_bubble_->Close();
    activity_list_bubble_.reset();
  }
  if (auto* controller = glic::GlicActivityListBubbleController::From(
          browser_window_interface_)) {
    activity_list_bubble_ = std::make_unique<glic::GlicActivityListBubble>(
        controller->CreateRowViewModels(),
        base::BindRepeating(
            &glic::GlicActivityListBubbleController::OnBubbleDestroyed,
            controller->GetWeakPtr()));
    activity_list_bubble_->Show(views::BubbleAnchor(glic_secondary_button_));
    // All rows may be skipped, in which case the bubble is not shown.
    if (activity_list_bubble_->IsShowing()) {
      controller->OnBubbleShown();
    }
  }
}

void TabStripActionContainer::UpdateActivityListBubble() {
  if (!glic_secondary_button_ || !IsActivityListBubbleShowing()) {
    return;
  }
  if (auto* controller = glic::GlicActivityListBubbleController::From(
          browser_window_interface_)) {
    activity_list_bubble_->UpdateRows(controller->CreateRowViewModels());
  }
}

void TabStripActionContainer::CloseActivityListBubble() {
  if (activity_list_bubble_) {
    activity_list_bubble_->Close();
  }
}

bool TabStripActionContainer::IsActivityListBubbleShowing() {
  return activity_list_bubble_ && activity_list_bubble_->IsShowing();
}

void TabStripActionContainer::ShowGlicSecondaryNudge(
    const std::u16string& nudge_label) {
  if (!glic_button_ || !glic_secondary_button_ ||
      !glic_actor_button_container_) {
    return;
  }
  if (locked_expansion_button_ == glic_secondary_button_ &&
      locked_expansion_mode_ == LockedExpansionMode::kWillHide) {
    ClearLockedExpansionForSecondaryButton();
  }
  glic_secondary_button_->ShowNudgeLabel(nudge_label);
  ShowTabStripNudge(glic_secondary_button_);
}

void TabStripActionContainer::UpdateButtonBorders(
    const gfx::Insets border_insets) {
  const bool insets_changed = border_insets_ != border_insets;
  border_insets_ = border_insets;

  if (glic_button_) {
    UpdateGlicActorButtonContainerBorders();
  }
  UpdateAgentButtonsContainerBorders();
  // Avoid notifying when insets are unchanged since
  // HorizontalTabStripRegionView calls UpdateButtonBorders() during Layout().
  if (insets_changed) {
    UpdateReservedGlicWidth();
  }
}

base::CallbackListSubscription
TabStripActionContainer::RegisterReservedGlicWidthChangedCallback(
    base::RepeatingCallback<void(int)> callback) {
  return reserved_glic_width_changed_callbacks_.Add(std::move(callback));
}

void TabStripActionContainer::ShowTabStripNudge(TabStripNudgeButton* button) {
  if (!g_disable_hover_lock_for_testing &&
      locked_expansion_view_->IsMouseHovered()) {
    SetLockedExpansionMode(LockedExpansionMode::kWillShow, button);
  }
  if (locked_expansion_mode_ == LockedExpansionMode::kNone) {
    ExecuteShowTabStripNudge(button);
  }
}

void TabStripActionContainer::HideTabStripNudge(TabStripNudgeButton* button) {
  if (!g_disable_hover_lock_for_testing &&
      locked_expansion_view_->IsMouseHovered()) {
    SetLockedExpansionMode(LockedExpansionMode::kWillHide, button);
  }
  if (locked_expansion_mode_ == LockedExpansionMode::kNone) {
    ExecuteHideTabStripNudge(button);
  }
}

void TabStripActionContainer::SetLockedExpansionMode(
    LockedExpansionMode mode,
    TabStripNudgeButton* button) {
  if (mode == LockedExpansionMode::kNone) {
    TabStripNudgeButton* locked_button = locked_expansion_button_;
    const LockedExpansionMode previous_mode = locked_expansion_mode_;
    locked_expansion_button_ = nullptr;
    locked_expansion_mode_ = LockedExpansionMode::kNone;
    if (previous_mode == LockedExpansionMode::kWillShow) {
      ExecuteShowTabStripNudge(locked_button);
    } else if (previous_mode == LockedExpansionMode::kWillHide) {
      ExecuteHideTabStripNudge(locked_button);
    }
    return;
  }
  locked_expansion_button_ = button;
  mouse_watcher_->Start(GetWidget()->GetNativeWindow());
  locked_expansion_mode_ = mode;
}

std::unique_ptr<glic::TabStripGlicButton>
TabStripActionContainer::CreateGlicButton() {
  glic::GlicKeyedService* service =
      glic::GlicKeyedService::Get(browser_window_interface_->GetProfile());
  // TODO(b/512097288): Use IsPanelShowingForBrowser() instead of
  // IsAnyPanelShowing() to avoid state leakage across windows.
  // Also, refactor this so only one class is responsible for setting the
  // tooltip.
  std::u16string tooltip_text = l10n_util::GetStringUTF16(
      service->instance_coordinator().IsAnyPanelShowing()
          ? IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP_CLOSE
          : IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP);
  std::unique_ptr<glic::TabStripGlicButton> glic_button =
      std::make_unique<glic::TabStripGlicButton>(
          browser_window_interface_,
          base::BindRepeating(
              &TabStripActionContainer::OnGlicButtonAnimationEnded,
              weak_factory_.GetWeakPtr()),
          tooltip_text,
          base::BindRepeating(&TabStripActionContainer::OnGlicButtonClicked,
                              base::Unretained(this)),
          base::BindRepeating(&TabStripActionContainer::OnGlicButtonDismissed,
                              base::Unretained(this)));

  glic_button->SetProperty(views::kCrossAxisAlignmentKey,
                           views::LayoutAlignment::kCenter);

  return glic_button;
}

void TabStripActionContainer::OnGlicButtonClicked() {
  glic::GlicSplitButtonController::From(browser_window_interface_)
      ->OnGlicButtonClicked();

  ExecuteHideTabStripNudge(glic_button_);
  // Reset state manually since there wont be a mouse up event as the animation
  // moves the button out of the way.
  glic_button_->SetState(views::Button::ButtonState::STATE_NORMAL);
}

void TabStripActionContainer::OnGlicButtonDismissed() {
  CHECK(glic_split_button_controller_);
  glic::GlicNudgeController* nudge_controller =
      glic_split_button_controller_->nudge_controller();
  CHECK(nudge_controller);
  nudge_controller->OnNudgeActivity(glic::GlicNudgeActivity::kNudgeDismissed);

  // Force hide the button when pressed, bypassing locked expansion mode.
  ExecuteHideTabStripNudge(glic_button_);
}

void TabStripActionContainer::OnGlicButtonAnimationEnded() {
  if (!glic_button_->GetIsShowingNudge()) {
    UpdateModalUiLock();

    if (locked_expansion_button_ == glic_button_) {
      locked_expansion_button_->SetIsShowingNudge(false);
    }
  }
}

std::unique_ptr<glic::TabStripGlicActorTaskIcon>
TabStripActionContainer::CreateGlicSecondaryButton() {
  std::unique_ptr<glic::TabStripGlicActorTaskIcon> glic_secondary_button =
      std::make_unique<glic::TabStripGlicActorTaskIcon>(
          browser_window_interface_,
          base::BindRepeating(
              &TabStripActionContainer::OnGlicSecondaryButtonClicked,
              base::Unretained(this)),
          base::BindRepeating(
              &TabStripActionContainer::OnGlicSecondaryButtonAnimationEnded,
              weak_factory_.GetWeakPtr()));

  // Add a MenuButtonController in order to keep the secondary button pressed
  // while the bubble is visible.
  glic_secondary_button->SetButtonController(
      std::make_unique<views::MenuButtonController>(
          glic_secondary_button.get(),
          base::BindRepeating(
              &TabStripActionContainer::OnGlicSecondaryButtonClicked,
              base::Unretained(this)),
          std::make_unique<views::Button::DefaultButtonControllerDelegate>(
              glic_secondary_button.get())));

  glic_secondary_button->SetProperty(views::kCrossAxisAlignmentKey,
                                     views::LayoutAlignment::kCenter);

  return glic_secondary_button;
}

void TabStripActionContainer::OnGlicSecondaryButtonClicked() {
  if (glic::GetGlicProviderSpec(browser_window_interface_->GetProfile())
          .SupportsFeature(glic::GlicFeature::kActivityHub)) {
    if (glic_split_button_controller_) {
      glic_split_button_controller_->OnSecondaryButtonClicked();
    }
    return;
  }

  Profile* const profile = browser_window_interface_->GetProfile();
  auto* activity_manager = glic::LegacyGlicActivityManager::Get(profile);
  if (!activity_manager) {
    return;
  }

  // Only show the bubble if the button is not currently pressed. Clicking on
  // the pressed button should dismiss the nudge.
  if (!glic_secondary_button_->GetIsPressed()) {
    if (auto* controller = glic::GlicActivityListBubbleController::From(
            browser_window_interface_)) {
      controller->ShowBubble();
    }
  }

  auto current_task_nudge_state =
      activity_manager->GetCurrentActorTaskNudgeState();
  actor::ui::LogGlobalTaskIndicatorClick(current_task_nudge_state);
}

// TODO(crbug.com/431015299): Clean up when GlicButton and GlicActorTaskIcon
// have been combined.
std::unique_ptr<GlicAndActorButtonsContainer>
TabStripActionContainer::CreateGlicActorButtonContainer() {
  auto glic_actor_button_container =
      std::make_unique<GlicAndActorButtonsContainer>();

  // Should be hidden until a task starts.
  glic_actor_button_container->SetVisible(false);

  return glic_actor_button_container;
}

bool TabStripActionContainer::IsShowingGlicSecondaryButton() const {
  return glic_button_ && glic_secondary_button_ &&
         glic_actor_button_container_ &&
         glic_button_->parent() == glic_actor_button_container_;
}

void TabStripActionContainer::UpdateGlicActorButtonContainerBorders() {
  CHECK(glic_button_);
  gfx::Insets glic_border;

  // Ensure buttons look vertically centered by making the top and bottom insets
  // match.
  const gfx::Insets border_insets = NormalizeGlicVerticalInsets(border_insets_);

  // Use `IsShowingGlicSecondaryButton()` rather than `IsDrawn()` because
  // `HorizontalTabStripRegionView::Layout()` calls `UpdateButtonBorders()`
  // before `FlexLayout` updates child visibility, and pre-show widgets are not
  // yet drawn.
  if (IsShowingGlicSecondaryButton()) {
    gfx::Insets task_icon_border;
    const gfx::Insets right_icon_border =
        gfx::Insets().set_left_right(0, kOutsideBorderAroundGlicButtons);
    const gfx::Insets left_icon_border = gfx::Insets().set_left_right(
        kOutsideBorderAroundGlicButtons, kInsideBorderAroundGlicButtons);
    task_icon_border = right_icon_border + border_insets;
    glic_border = left_icon_border + border_insets;
    glic_secondary_button_->SetBorder(
        views::CreateEmptyBorder(task_icon_border));
    // Force a background repaint to account for the new border insets.
    glic_secondary_button_->RefreshBackground();
  } else {
    // Reset GlicButton border if secondary button is hidden.
    glic_border = GetUnsplitGlicButtonBorder(border_insets_);
  }
  glic_button_->SetBorder(views::CreateEmptyBorder(glic_border));
  // Force a background repaint to account for the new border insets.
  glic_button_->RefreshBackground();
}

void TabStripActionContainer::UpdateAgentButtonsContainerBorders() {
  if (!agent_buttons_container_) {
    return;
  }
  const int min_vertical_inset =
      std::min(border_insets_.top(), border_insets_.bottom());
  agent_buttons_container_->UpdateButtonBorders(
      gfx::Insets::VH(min_vertical_inset, 0));

  // Match `glic_button_`'s outer horizontal inset (`min_vertical_inset`). When
  // `glic_button_` is visible immediately to the right, its left border
  // supplies the gap between containers and its right border supplies trailing
  // padding; otherwise add trailing margin here against the tab strip edge or
  // separator.
  const bool has_visible_glic = glic_button_ && glic_button_->GetVisible();
  agent_buttons_container_->SetProperty(
      views::kMarginsKey,
      gfx::Insets::TLBR(0, min_vertical_inset, 0,
                        has_visible_glic ? 0 : min_vertical_inset));
}

void TabStripActionContainer::ExecuteShowTabStripNudge(
    TabStripNudgeButton* button) {
  if (button == glic_secondary_button_) {
    if (GetIsShowingGlicNudge()) {
      // Hide the primary nudge before evaluating CanAnimateSecondaryButton() so
      // the primary collapse and secondary nudge expansion run in parallel.
      ExecuteHideTabStripNudge(glic_button_);
      OnGlicButtonAnimationEnded();
    }
    if (!CanAnimateSecondaryButton()) {
      // If the secondary button is currently hidden and another modal UI
      // blocks expanding the nudge, still snap the icon visible so the
      // indicator remains reachable. If an icon (e.g. the chevron) is already
      // shown, leave it untouched.
      if (glic_secondary_button_->target_width_state() == WidthState::kHidden) {
        ShowGlicSecondaryButton();
      }
      return;
    }

    if (!IsSecondaryButtonInNudgeState()) {
      AttachGlicSecondaryButton();
      // Start minimizing the glic button after split borders are applied so
      // Collapse() snapshots the split preferred width.
      if (glic_button_) {
        glic_button_->Collapse();
      }
    }
    AnimateSecondaryButton(WidthState::kNudge);
    button->SetProperty(views::kMarginsKey, gfx::Insets());
    return;
  }

  if (!browser_window_interface_->GetTabStripModel()->CanShowModalUI()) {
    return;
  }
  button->SetIsShowingNudge(true);
  UpdateModalUiLock();
  button->SetProperty(views::kMarginsKey, gfx::Insets());
}

void TabStripActionContainer::ExecuteHideTabStripNudge(
    TabStripNudgeButton* button) {
  if (button == glic_secondary_button_) {
    if (!IsShowingGlicSecondaryButton() ||
        (!glic_secondary_button_->GetIsShowingNudge() &&
         glic_secondary_button_->target_width_state() != WidthState::kNudge)) {
      return;
    }
    if (glic_button_ &&
        glic::GetGlicProviderSpec(browser_window_interface_->GetProfile())
            .SupportsFeature(glic::GlicFeature::kActivityHub)) {
      glic_button_->Expand();
    }
    AnimateSecondaryButton(WidthState::kIcon);
    return;
  }

  if (!button->GetVisible()) {
    return;
  }
  button->SetIsShowingNudge(false);
  UpdateModalUiLock();
}

bool TabStripActionContainer::CanAnimateSecondaryButton() const {
  return browser_window_interface_->GetTabStripModel()->CanShowModalUI() ||
         (scoped_tab_strip_modal_ui_ &&
          !(glic_button_ && glic_button_->GetIsShowingNudge()));
}

bool TabStripActionContainer::IsSecondaryButtonInNudgeState() const {
  return glic_secondary_button_ &&
         glic_secondary_button_->target_width_state() == WidthState::kNudge;
}

void TabStripActionContainer::AttachGlicSecondaryButton() {
  glic_button_ =
      glic_actor_button_container_->InsertGlicButton(glic_button_.get());
  UpdateGlicSecondaryButtonVisibility(true);
  if (glic::GlicEnabling::ShouldShowGlicButton(
          browser_window_interface_->GetProfile())) {
    should_show_glic_button_ = true;
  }
  UpdateGlicButtonVisibility();
  glic_button_->SetSplitButtonCornerStyling();
  UpdateGlicActorButtonContainerBorders();
}

void TabStripActionContainer::AnimateSecondaryButton(WidthState state) {
  glic_secondary_button_->AnimateToWidthState(state,
                                              CanAnimateSecondaryButton());
  UpdateModalUiLock();
}

void TabStripActionContainer::OnGlicSecondaryButtonAnimationEnded() {
  if (glic_secondary_button_ &&
      glic_secondary_button_->target_width_state() == WidthState::kHidden) {
    FinalizeHideGlicSecondaryButton();
  }
  UpdateModalUiLock();
}

void TabStripActionContainer::UpdateModalUiLock() {
  const bool needs_lock = GetIsShowingGlicNudge() ||
                          IsSecondaryButtonInNudgeState() ||
                          (glic_secondary_button_ &&
                           glic_secondary_button_->IsAnimatingEntryOrExit());
  if (!needs_lock) {
    scoped_tab_strip_modal_ui_.reset();
  } else if (!scoped_tab_strip_modal_ui_ &&
             browser_window_interface_->GetTabStripModel()->CanShowModalUI()) {
    scoped_tab_strip_modal_ui_ =
        browser_window_interface_->GetTabStripModel()->ShowModalUI();
  }
}

void TabStripActionContainer::ClearLockedExpansionForSecondaryButton() {
  if (locked_expansion_button_ == glic_secondary_button_) {
    locked_expansion_mode_ = LockedExpansionMode::kNone;
    locked_expansion_button_ = nullptr;
    mouse_watcher_->Stop();
  }
}

void TabStripActionContainer::FinalizeHideGlicSecondaryButton() {
  if (!glic_button_ || !glic_secondary_button_ ||
      !glic_actor_button_container_) {
    return;
  }
  const bool has_pending_show =
      locked_expansion_button_ == glic_secondary_button_ &&
      locked_expansion_mode_ == LockedExpansionMode::kWillShow;
  if (!has_pending_show) {
    ClearLockedExpansionForSecondaryButton();
  }
  if (glic_secondary_button_->GetIsShowingNudge()) {
    glic_secondary_button_->SetIsShowingNudge(false);
  }
  UpdateGlicSecondaryButtonVisibility(false);
  if (!has_pending_show) {
    glic_secondary_button_->SetTaskIconToDefault();
  } else {
    // Preserve staged `pending_nudge_label_` / `pending_icon_` for the
    // deferred `kWillShow`, while resetting stale visual text and tooltip.
    glic_secondary_button_
        ->GlicActorTaskIcon<TabStripNudgeButton>::SetTaskIconToDefault();
  }
  glic_button_ = AddChildView(std::move(glic_button_));
  glic_actor_button_container_->SetVisible(false);
  glic_button_->Expand();
  glic_button_->ResetSplitButtonCornerStyling();
  UpdateGlicActorButtonContainerBorders();
#if !BUILDFLAG(IS_MAC)
  // Re-add the separator so it's ordered after the GlicButton.
  separator_ = AddChildView(std::move(separator_));
  UpdateSeparatorVisibility();
#endif  // !BUILDFLAG(IS_MAC)
  UpdateModalUiLock();
}

void TabStripActionContainer::UpdateGlicSecondaryButtonVisibility(
    bool should_show) {
  if (!glic_secondary_button_) {
    return;
  }

  bool is_glic_secondary_visible =
      should_show &&
      !base::FeatureList::IsEnabled(
          features::kGlicHorizontalTabToolbarButton) &&
      !base::FeatureList::IsEnabled(
          features::kGlicHorizontalTabToolbarButtonWhitespace);

  glic_secondary_button_->SetVisible(is_glic_secondary_visible);
}

void TabStripActionContainer::UpdateGlicButtonVisibility() {
  if (!glic_button_) {
    return;
  }

  bool is_glic_visible =
      should_show_glic_button_ &&
      !base::FeatureList::IsEnabled(
          features::kGlicHorizontalTabToolbarButton) &&
      !base::FeatureList::IsEnabled(
          features::kGlicHorizontalTabToolbarButtonWhitespace);

  glic_button_->SetVisible(is_glic_visible);

  if (glic_actor_button_container_) {
    // glic_actor_button_container_ should only be visible when glic_button_ is
    // visible and grouped inside it.
    glic_actor_button_container_->SetVisible(is_glic_visible &&
                                             IsShowingGlicSecondaryButton());
  }
  UpdateAgentButtonsContainerBorders();
}

void TabStripActionContainer::UpdateSeparatorVisibility() {
  if (!separator_) {
    return;
  }

  const bool has_visible_button =
      (glic_button_ && glic_button_->GetVisible()) ||
      (agent_buttons_container_ && agent_buttons_container_->GetVisible());
  separator_->SetVisible(has_visible_button);
}

int TabStripActionContainer::CalculateReservedGlicWidth() const {
  if (!base::FeatureList::IsEnabled(
          features::kGlicHorizontalTabToolbarButtonWhitespace) ||
      !features::kGlicHorizontalTabToolbarButtonReserveSpace.Get() ||
      !should_show_glic_button_ ||
      !glic::GlicEnabling::IsProfileEligible(
          browser_window_interface_->GetProfile())) {
    return 0;
  }

  int width = glic::TabStripGlicButton::CalculateNormalPreferredWidth(
      GetUnsplitGlicButtonBorder(border_insets_));
#if !BUILDFLAG(IS_MAC)
  width += TabStyle::Get()->GetSeparatorSize().width() +
           kLargeSpaceBetweenSeparatorLeft + kLargeSpaceBetweenSeparatorRight;
#endif  // !BUILDFLAG(IS_MAC)
  return width;
}

void TabStripActionContainer::UpdateReservedGlicWidth() {
  const int new_width = CalculateReservedGlicWidth();
  if (reserved_glic_width_ == new_width) {
    return;
  }
  reserved_glic_width_ = new_width;
  reserved_glic_width_changed_callbacks_.Notify(reserved_glic_width_);
}

BEGIN_METADATA(TabStripActionContainer)
END_METADATA
