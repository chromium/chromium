// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_strip_action_container.h"

#include <memory>

#include "base/feature_list.h"
#include "base/notimplemented.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/actor/ui/actor_ui_metrics.h"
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
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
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
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/frame_separator.h"
#include "chrome/browser/ui/views/glic/glic_actor_task_icon.h"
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
#include "ui/gfx/animation/tween.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/mouse_watcher.h"
#include "ui/views/mouse_watcher_view_host.h"
#include "ui/views/view_class_properties.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/feature_list.h"
#include "base/time/time.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace {

constexpr base::TimeDelta kExpansionInDuration = base::Milliseconds(500);
constexpr base::TimeDelta kExpansionOutDuration = base::Milliseconds(250);
constexpr base::TimeDelta kOpacityInDuration = base::Milliseconds(300);
constexpr base::TimeDelta kOpacityOutDuration = base::Milliseconds(100);
constexpr base::TimeDelta kOpacityDelay = base::Milliseconds(100);

constexpr int kLargeSpaceBetweenButtons = 6;
constexpr int kInsideBorderAroundGlicButtons = 2;
constexpr int kOutsideBorderAroundGlicButtons = 11;
#if !BUILDFLAG(IS_MAC)
constexpr int kLargeSpaceBetweenSeparatorRight = 8;
constexpr int kLargeSpaceBetweenSeparatorLeft = 2;
#endif  // !BUILDFLAG(IS_MAC)
using TaskIconAnimationMode = glic::AnimationMode;
}  // namespace

TabStripActionContainer::TabStripNudgeAnimationSession::
    TabStripNudgeAnimationSession(TabStripNudgeButton* button,
                                  TabStripActionContainer* container,
                                  AnimationSessionType session_type,
                                  base::OnceCallback<void()> on_animation_ended,
                                  bool is_opacity_animated)
    : button_(button),
      container_(container),
      expansion_animation_(container),
      opacity_animation_(container),
      session_type_(session_type),
      on_animation_ended_(std::move(on_animation_ended)),
      is_opacity_animated_(is_opacity_animated),
      is_executing_show_or_hide_(false) {
  if (session_type_ == AnimationSessionType::kHide) {
    expansion_animation_.Reset(1);
    if (is_opacity_animated) {
      opacity_animation_.Reset(1);
    }
  }
}

TabStripActionContainer::TabStripNudgeAnimationSession::
    ~TabStripNudgeAnimationSession() = default;

void TabStripActionContainer::TabStripNudgeAnimationSession::
    ApplyAnimationValue(const gfx::Animation* animation) {
  float value = animation->GetCurrentValue();
  if (animation == &expansion_animation_) {
    button_->SetWidthFactor(value);
  } else if (animation == &opacity_animation_) {
    button_->SetOpacity(value);
  }
}

void TabStripActionContainer::TabStripNudgeAnimationSession::MarkAnimationDone(
    const gfx::Animation* animation) {
  if (animation == &expansion_animation_) {
    expansion_animation_done_ = true;
  } else {
    opacity_animation_done_ = true;
  }

  const bool opacity_animation_not_running =
      opacity_animation_done_ || !is_opacity_animated_;

  if (expansion_animation_done_ && opacity_animation_not_running) {
    if (on_animation_ended_) {
      if (is_executing_show_or_hide_) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, std::move(on_animation_ended_));
      } else {
        std::move(on_animation_ended_).Run();
      }
    }
  }
}

void TabStripActionContainer::TabStripNudgeAnimationSession::Start() {
  if (session_type_ ==
      TabStripNudgeAnimationSession::AnimationSessionType::kShow) {
    Show();
  } else {
    Hide();
  }
}

void TabStripActionContainer::TabStripNudgeAnimationSession::
    ResetExpansionAnimationForTesting(double value) {
  expansion_animation_.Reset(value);
}

void TabStripActionContainer::TabStripNudgeAnimationSession::
    ResetOpacityAnimationForTesting(double value) {
  if (is_opacity_animated_) {
    if (opacity_animation_delay_timer_.IsRunning()) {
      opacity_animation_delay_timer_.FireNow();
    }
  }

  if (is_opacity_animated_) {
    opacity_animation_.Reset(value);
  }
}

void TabStripActionContainer::TabStripNudgeAnimationSession::Hide() {
  base::AutoReset<bool> resetter(&is_executing_show_or_hide_, true);
  // Animate and hide existing chip.
  if (session_type_ ==
      TabStripNudgeAnimationSession::AnimationSessionType::kShow) {
    if (is_opacity_animated_ && opacity_animation_delay_timer_.IsRunning()) {
      opacity_animation_delay_timer_.FireNow();
    }
    session_type_ = TabStripNudgeAnimationSession::AnimationSessionType::kHide;
  }

  expansion_animation_.SetTweenType(gfx::Tween::Type::ACCEL_20_DECEL_100);

  expansion_animation_.SetSlideDuration(
      GetAnimationDuration(kExpansionOutDuration));
  expansion_animation_.Hide();

  if (is_opacity_animated_) {
    opacity_animation_.SetTweenType(gfx::Tween::Type::LINEAR);
    opacity_animation_.SetSlideDuration(
        GetAnimationDuration(kOpacityOutDuration));
    opacity_animation_.Hide();
  }
}

base::TimeDelta
TabStripActionContainer::TabStripNudgeAnimationSession::GetAnimationDuration(
    base::TimeDelta duration) {
  return gfx::Animation::ShouldRenderRichAnimation() ? duration
                                                     : base::TimeDelta();
}

void TabStripActionContainer::TabStripNudgeAnimationSession::
    ShowOpacityAnimation() {
  opacity_animation_.Show();
}

void TabStripActionContainer::TabStripNudgeAnimationSession::Show() {
  base::AutoReset<bool> resetter(&is_executing_show_or_hide_, true);
  expansion_animation_.SetTweenType(gfx::Tween::Type::ACCEL_20_DECEL_100);
  if (is_opacity_animated_) {
    opacity_animation_.SetTweenType(gfx::Tween::Type::LINEAR);
  }
  expansion_animation_.SetSlideDuration(
      GetAnimationDuration(kExpansionInDuration));
  expansion_animation_.Show();

  if (is_opacity_animated_) {
    opacity_animation_.SetSlideDuration(
        GetAnimationDuration(kOpacityInDuration));

    const base::TimeDelta delay = GetAnimationDuration(kOpacityDelay);
    opacity_animation_delay_timer_.Start(
        FROM_HERE, delay, this,
        &TabStripActionContainer::TabStripNudgeAnimationSession::
            ShowOpacityAnimation);
  }
}

TabStripActionContainer::TabStripActionContainer(
    BrowserWindowInterface* browser_window_interface)
    : AnimationDelegateViews(this),
      locked_expansion_view_(this),
      browser_window_interface_(browser_window_interface) {
  SetProperty(views::kElementIdentifierKey, kTabStripActionContainerElementId);

  mouse_watcher_ = std::make_unique<views::MouseWatcher>(
      std::make_unique<views::MouseWatcherViewHost>(locked_expansion_view_,
                                                    gfx::Insets()),
      this);

  if (glic::GlicEnabling::IsProfileEligible(
          browser_window_interface_->GetProfile()) &&
      !base::FeatureList::IsEnabled(
          features::kGlicHorizontalTabToolbarButton)) {
    if ((base::FeatureList::IsEnabled(features::kGlicActorUi) &&
         features::kGlicActorUiTaskIcon.Get()) ||
        base::FeatureList::IsEnabled(features::kGlicActivityHub)) {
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
          browser_window_interface_->GetProfile())) {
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

void TabStripActionContainer::AddedToWidget() {
  views::View::AddedToWidget();
  if (glic_split_button_controller_) {
    if (glic_split_button_controller_->actor_nudge_controller()) {
      glic_split_button_controller_->actor_nudge_controller()
          ->UpdateCurrentActorNudgeState();
    } else if (base::FeatureList::IsEnabled(features::kGlicActivityHub)) {
      glic_split_button_controller_->UpdateSplitButtonState();
    }
  }
}

void TabStripActionContainer::MouseMovedOutOfHost() {
  SetLockedExpansionMode(LockedExpansionMode::kNone, nullptr);
}

void TabStripActionContainer::OnTriggerGlicNudgeUI(glic::NudgeParams params) {
  if (GetIsShowingGlicSecondaryNudge()) {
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
  if (glic_button_) {
    HideTabStripNudge(glic_button_);
  }
}

bool TabStripActionContainer::GetIsShowingGlicNudge() {
  return glic_button_ && glic_button_->GetIsShowingNudge();
}

void TabStripActionContainer::SetGlicShowState(bool show) {
  if (glic_button_) {
    UpdateGlicButtonVisibility(show);
  }
  UpdateSeparatorVisibility();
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

  // If the nudge is showing (ex: previous state was CheckTasks), hide the
  // nudge.
  if (glic_secondary_button_->GetIsShowingNudge()) {
    HideTabStripNudge(glic_secondary_button_);
    return;
  }
  glic_button_ =
      glic_actor_button_container_->InsertGlicButton(glic_button_.get());
  UpdateGlicSecondaryButtonVisibility(true);
  UpdateGlicButtonVisibility(true);
  glic_button_->SetSplitButtonCornerStyling();
  UpdateGlicActorButtonContainerBorders();
  if (!base::FeatureList::IsEnabled(features::kGlicActivityHub)) {
    glic_button_->Collapse();
  }

  // If in entry mode, attempt to animate the icon's appearance. If the tab
  // strip is blocked (e.g. by another nudge), skip the entrance animation and
  // jump straight to the nudge state to ensure the icon is visible.
  if (glic_secondary_button_->GetAnimationMode() ==
      TaskIconAnimationMode::kEntry) {
    if (browser_window_interface_->GetTabStripModel()->CanShowModalUI()) {
      scoped_tab_strip_modal_ui_ =
          browser_window_interface_->GetTabStripModel()->ShowModalUI();

      animation_session_ = std::make_unique<TabStripNudgeAnimationSession>(
          glic_secondary_button_, this,
          TabStripNudgeAnimationSession::AnimationSessionType::kShow,
          base::BindOnce(&TabStripActionContainer::OnAnimationSessionEnded,
                         weak_factory_.GetWeakPtr()),
          /*is_opacity_animated=*/false);
      animation_session_->Start();
    } else {
      glic_secondary_button_->SetAnimationMode(TaskIconAnimationMode::kNudge);
    }
  }
}

void TabStripActionContainer::HideGlicSecondaryButton() {
  if (!glic_secondary_button_) {
    return;
  }

  // If it's already hidden, do nothing.
  if (!IsShowingGlicSecondaryButton()) {
    return;
  }
  glic_secondary_button_->SetIsShowingNudge(false);
  glic_secondary_button_->SetAnimationMode(TaskIconAnimationMode::kEntry);
  if (browser_window_interface_->GetTabStripModel()->CanShowModalUI()) {
    scoped_tab_strip_modal_ui_ =
        browser_window_interface_->GetTabStripModel()->ShowModalUI();

    animation_session_ = std::make_unique<TabStripNudgeAnimationSession>(
        glic_secondary_button_, this,
        TabStripNudgeAnimationSession::AnimationSessionType::kHide,
        base::BindOnce(&TabStripActionContainer::OnAnimationSessionEnded,
                       weak_factory_.GetWeakPtr()),
        /*is_opacity_animated=*/false);
    animation_session_->Start();
    return;
  }
  // If animation isn't possible, snap hide immediately.
  FinalizeHideGlicSecondaryButton();
}

bool TabStripActionContainer::GetIsShowingGlicSecondaryNudge() {
  return glic_secondary_button_ && glic_secondary_button_->GetIsShowingNudge();
}

views::FlexLayoutView* TabStripActionContainer::glic_actor_button_container() {
  return glic_actor_button_container_;
}

void TabStripActionContainer::SetGlicSecondaryNudgeLabel(
    const std::u16string& nudge_label) {
  if (!glic_secondary_button_) {
    return;
  }
  glic_secondary_button_->ShowNudgeLabel(nudge_label);
}

void TabStripActionContainer::TriggerGlicSecondaryNudge(
    const std::u16string& nudge_label) {
  if (!glic_button_ || !glic_secondary_button_) {
    return;
  }

  if (GetIsShowingGlicNudge()) {
    // If the glic button is showing, start the hide animation in parallel to
    // the show secondary nudge animation.
    HideTabStripNudge(glic_button_);
    OnGlicButtonAnimationEnded();
  }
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
  if (!glic_button_ || !glic_secondary_button_) {
    return;
  }
  ShowGlicSecondaryButton();
  // Start animation for minimizing the glic button after split borders are
  // applied so Collapse() snapshots the split preferred width.
  glic_button_->Collapse();
  glic_secondary_button_->ShowNudgeLabel(nudge_label);
  ShowTabStripNudge(glic_secondary_button_);
}

void TabStripActionContainer::UpdateButtonBorders(
    const gfx::Insets border_insets) {
  border_insets_ = border_insets;

  if (glic_button_) {
    UpdateGlicActorButtonContainerBorders();
  }
}

void TabStripActionContainer::ShowTabStripNudge(TabStripNudgeButton* button) {
  if (locked_expansion_view_->IsMouseHovered()) {
    SetLockedExpansionMode(LockedExpansionMode::kWillShow, button);
  }
  if (locked_expansion_mode_ == LockedExpansionMode::kNone) {
    ExecuteShowTabStripNudge(button);
  }
}

void TabStripActionContainer::HideTabStripNudge(TabStripNudgeButton* button) {
  if (locked_expansion_view_->IsMouseHovered()) {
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
    if (locked_expansion_mode_ == LockedExpansionMode::kWillShow) {
      ExecuteShowTabStripNudge(locked_expansion_button_);
    } else if (locked_expansion_mode_ == LockedExpansionMode::kWillHide) {
      ExecuteHideTabStripNudge(locked_expansion_button_);
    }
    locked_expansion_button_ = nullptr;
  } else {
    locked_expansion_button_ = button;
    mouse_watcher_->Start(GetWidget()->GetNativeWindow());
  }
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
              base::Unretained(this)),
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
    scoped_tab_strip_modal_ui_.reset();

    if (locked_expansion_button_) {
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
              base::Unretained(this)));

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
  if (base::FeatureList::IsEnabled(features::kGlicActivityHub)) {
    if (glic_split_button_controller_ && glic_secondary_button_) {
      glic_secondary_button_->ToggleActivityBubble(
          *glic_split_button_controller_);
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
  gfx::Insets border_insets = border_insets_;
  int min_vertical_inset =
      std::min(border_insets.top(), border_insets.bottom());
  border_insets.set_top_bottom(min_vertical_inset, min_vertical_inset);

  // Use `IsShowingGlicSecondaryButton()` rather than `IsDrawn()` because
  // `FlexLayout` hides the 0-width secondary button at the start of its
  // `kEntry` animation, `HorizontalTabStripRegionView::Layout()` calls
  // `UpdateButtonBorders()` before `FlexLayout` updates child visibility, and
  // pre-show widgets are not yet drawn.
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
    glic_border = gfx::Insets().set_left_right(border_insets.top(),
                                               border_insets.bottom()) +
                  border_insets;
  }
  glic_button_->SetBorder(views::CreateEmptyBorder(glic_border));
  // Force a background repaint to account for the new border insets.
  glic_button_->RefreshBackground();
}

void TabStripActionContainer::OnTabStripNudgeButtonTimeout(
    TabStripNudgeButton* button) {
  // Hide the button if not pressed. Use locked expansion mode to avoid
  // disrupting the user.
  HideTabStripNudge(button);
}

void TabStripActionContainer::AnimationCanceled(
    const gfx::Animation* animation) {
  AnimationEnded(animation);
}

void TabStripActionContainer::AnimationEnded(const gfx::Animation* animation) {
  animation_session_->ApplyAnimationValue(animation);
  animation_session_->MarkAnimationDone(animation);
  if (glic_button_) {
    glic_button_->OnAnimationEnded();
  }
}

void TabStripActionContainer::AnimationProgressed(
    const gfx::Animation* animation) {
  animation_session_->ApplyAnimationValue(animation);
}

void TabStripActionContainer::ExecuteShowTabStripNudge(
    TabStripNudgeButton* button) {
  bool can_show_modal_ui =
      browser_window_interface_->GetTabStripModel()->CanShowModalUI();
  // The tab strip might currently be animating a hide for this button. If we
  // receive a show request during this time, we allow it to interrupt the hide
  // animation so the button can re-expand immediately.
  if (!can_show_modal_ui && animation_session_ &&
      animation_session_->session_type() ==
          TabStripNudgeAnimationSession::AnimationSessionType::kHide &&
      animation_session_->button() == button) {
    can_show_modal_ui = true;
  }
  // The glic secondary button might currently be running its entrance
  // animation. If we receive a nudge request during this time, we allow it to
  // interrupt the entrance animation so the text can appear immediately
  // alongside the icon.
  if (!can_show_modal_ui && animation_session_ &&
      animation_session_->button() == glic_secondary_button_ &&
      animation_session_->session_type() ==
          TabStripNudgeAnimationSession::AnimationSessionType::kShow) {
    glic_secondary_button_->SetAnimationMode(TaskIconAnimationMode::kNudge);
    can_show_modal_ui = true;
  }
  if (!can_show_modal_ui) {
    return;
  }

  button->SetIsShowingNudge(true);

  // Only change the margins between the GlicButton and nudges that are NOT
  // coming from the GlicSecondaryButton.
  if (glic_button_ && glic_button_->GetVisible() && button != glic_button_ &&
      button != glic_secondary_button_) {
    const int space_between_buttons = kLargeSpaceBetweenButtons;
    gfx::Insets margin;
    margin.set_right(space_between_buttons);
    button->SetProperty(views::kMarginsKey, margin);
  } else {
    // Reset the margins.
    button->SetProperty(views::kMarginsKey, gfx::Insets());
  }
  scoped_tab_strip_modal_ui_.reset();
  scoped_tab_strip_modal_ui_ =
      browser_window_interface_->GetTabStripModel()->ShowModalUI();

  if (!ButtonOwnsAnimation(button)) {
    animation_session_ = std::make_unique<TabStripNudgeAnimationSession>(
        button, this,
        TabStripNudgeAnimationSession::AnimationSessionType::kShow,
        base::BindOnce(&TabStripActionContainer::OnAnimationSessionEnded,
                       weak_factory_.GetWeakPtr()),
        (button != glic_button_ && button != glic_secondary_button_));
    animation_session_->Start();
  }
}

void TabStripActionContainer::ExecuteHideTabStripNudge(
    TabStripNudgeButton* button) {
  // Hide the current animation if the shown button is the same button. Do not
  // create a new animation session.
  if (animation_session_ &&
      animation_session_->session_type() ==
          TabStripNudgeAnimationSession::AnimationSessionType::kShow &&
      animation_session_->button() == button) {
    hide_tab_strip_nudge_timer_.Stop();
    animation_session_->Hide();
    if (button == glic_secondary_button_ && glic_button_ &&
        base::FeatureList::IsEnabled(features::kGlicActivityHub)) {
      glic_button_->Expand();
    }
    return;
  }

  if (!button->GetVisible()) {
    return;
  }
  // Since the glic button is still visible in it's hidden state we need to have
  // a special case to query if it's in its Hide state.
  if (button == glic_button_ && button->GetWidthFactor() == 0.0 &&
      !ButtonOwnsAnimation(button)) {
    return;
  }
  const bool is_secondary_nudge_mode =
      (button == glic_secondary_button_ &&
       glic_secondary_button_->GetAnimationMode() ==
           TaskIconAnimationMode::kNudge);
  // For secondary button in nudge mode, only animate if the nudge text is
  // actually showing.
  if (is_secondary_nudge_mode && !button->GetIsShowingNudge()) {
    return;
  }
  // The secondary button nudge must keep the text for the animation duration so
  // it slides out visibly.
  if (!is_secondary_nudge_mode) {
    button->SetIsShowingNudge(false);
  }

  // Reset the modal UI lock immediately when hiding starts, so that subsequent
  // show requests (e.g. from a quick selection change) aren't blocked by
  // CanAcquireLock checks.
  scoped_tab_strip_modal_ui_.reset();

  // Stop the timer since the chip might be getting hidden on user actions like
  // dismissal or click and not timeout.
  hide_tab_strip_nudge_timer_.Stop();
  if (button == glic_secondary_button_ && glic_button_ &&
      base::FeatureList::IsEnabled(features::kGlicActivityHub)) {
    glic_button_->Expand();
  }
  if (!ButtonOwnsAnimation(button)) {
    animation_session_ = std::make_unique<TabStripNudgeAnimationSession>(
        button, this,
        TabStripNudgeAnimationSession::AnimationSessionType::kHide,
        base::BindOnce(&TabStripActionContainer::OnAnimationSessionEnded,
                       weak_factory_.GetWeakPtr()),
        (button != glic_button_ && button != glic_secondary_button_));
    animation_session_->Start();
  }
}

void TabStripActionContainer::OnAnimationSessionEnded() {
  // If the button went from shown -> hidden, unblock the tab strip from
  // showing other modal UIs.
  bool should_reset_modal_ui =
      (animation_session_ &&
       animation_session_->session_type() ==
           TabStripNudgeAnimationSession::AnimationSessionType::kHide);

  // Handle state transitions for the secondary button, which uses two distinct
  // animation modes:
  // 1. kEntry: The icon animating into existence.
  // 2. kNudge: The label expanding/collapsing.
  if (animation_session_ &&
      animation_session_->button() == glic_secondary_button_) {
    const bool is_show =
        animation_session_->session_type() ==
        TabStripNudgeAnimationSession::AnimationSessionType::kShow;
    // Case 1: Entry Animation Finished -> Switch to Nudge Mode
    if (is_show && glic_secondary_button_->GetAnimationMode() ==
                       TaskIconAnimationMode::kEntry) {
      glic_secondary_button_->SetAnimationMode(TaskIconAnimationMode::kNudge);
      should_reset_modal_ui = true;
    } else if (!is_show && glic_secondary_button_->GetAnimationMode() ==
                               TaskIconAnimationMode::kNudge) {
      // Case 2: Nudge Collapse Finished -> Reset Text
      glic_secondary_button_->SetIsShowingNudge(false);
      glic_secondary_button_->SetTaskIconToDefault();
    } else if (!is_show && glic_secondary_button_->GetAnimationMode() ==
                               TaskIconAnimationMode::kEntry) {
      // Case 3: Exit Animation Finished (Hide + kEntry) -> Run Cleanup
      FinalizeHideGlicSecondaryButton();
      should_reset_modal_ui = true;
    }
  }
  if (should_reset_modal_ui) {
    scoped_tab_strip_modal_ui_.reset();

    if (locked_expansion_button_) {
      locked_expansion_button_->SetIsShowingNudge(false);
    }
  }

  animation_session_.reset();
}

bool TabStripActionContainer::ButtonOwnsAnimation(
    const TabStripNudgeButton* button) const {
  return button == glic_button_;
}

void TabStripActionContainer::FinalizeHideGlicSecondaryButton() {
  if (!glic_button_ || !glic_secondary_button_ ||
      !glic_actor_button_container_) {
    return;
  }
  // 1. Reset Nudge State
  // If snap-hiding interrupts an in-flight animation owned by this icon, cancel
  // the session and release the modal UI lock it acquired (since
  // `OnAnimationSessionEnded()` will not run).
  if (animation_session_ &&
      animation_session_->button() == glic_secondary_button_) {
    animation_session_.reset();
    scoped_tab_strip_modal_ui_.reset();
  }
  if (glic_secondary_button_->GetIsShowingNudge()) {
    glic_secondary_button_->SetIsShowingNudge(false);
  }
  UpdateGlicSecondaryButtonVisibility(false);
  glic_secondary_button_->SetTaskIconToDefault();
  glic_button_ = AddChildView(std::move(glic_button_));
  glic_actor_button_container_->SetVisible(false);
  glic_button_->Expand();
  glic_button_->ResetSplitButtonCornerStyling();
  // Reset the animation mode for the next time the icon is shown.
  glic_secondary_button_->SetAnimationMode(TaskIconAnimationMode::kEntry);
  UpdateGlicActorButtonContainerBorders();
#if !BUILDFLAG(IS_MAC)
  // Re-add the separator so it's ordered after the GlicButton.
  separator_ = AddChildView(std::move(separator_));
  UpdateSeparatorVisibility();
#endif  // !BUILDFLAG(IS_MAC)
}

void TabStripActionContainer::UpdateGlicSecondaryButtonVisibility(
    bool should_show) {
  if (!glic_secondary_button_) {
    return;
  }

  bool is_glic_secondary_visible =
      should_show &&
      !base::FeatureList::IsEnabled(features::kGlicHorizontalTabToolbarButton);

  glic_secondary_button_->SetVisible(is_glic_secondary_visible);
}

void TabStripActionContainer::UpdateGlicButtonVisibility(bool should_show) {
  if (!glic_button_) {
    return;
  }

  bool is_glic_visible =
      should_show &&
      !base::FeatureList::IsEnabled(features::kGlicHorizontalTabToolbarButton);

  glic_button_->SetVisible(is_glic_visible);

  if (glic_actor_button_container_) {
    // glic_actor_button_container_ should only be visible at the same time as
    // glic_button_.
    glic_actor_button_container_->SetVisible(is_glic_visible);
  }
}

void TabStripActionContainer::UpdateSeparatorVisibility() {
  if (!separator_) {
    return;
  }

  const bool has_visible_button = glic_button_ && glic_button_->GetVisible();
  separator_->SetVisible(has_visible_button);
}

BEGIN_METADATA(TabStripActionContainer)
END_METADATA
