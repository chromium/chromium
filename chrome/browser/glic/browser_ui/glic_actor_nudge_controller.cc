// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/browser_ui/glic_actor_nudge_controller.h"

#include "base/functional/bind.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "chrome/browser/actor/ui/actor_ui_metrics.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_controller.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_delegate.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/service/legacy_glic_activity_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "ui/base/l10n/l10n_util.h"

namespace glic {

using actor::ui::ActorTaskNudgeState;
using glic::GlicInstance;
using glic::GlicKeyedService;
using glic::Host;

DEFINE_USER_DATA(GlicActorNudgeController);

GlicActorNudgeController::GlicActorNudgeController(
    BrowserWindowInterface* browser,
    GlicSplitButtonController* split_button_controller)
    : profile_(browser->GetProfile()),
      browser_(browser),
      split_button_controller_(split_button_controller),
      scoped_data_holder_(browser->GetUnownedUserDataHost(), *this) {
  CHECK(split_button_controller_);
  if (base::FeatureList::IsEnabled(features::kGlicActorUi)) {
    RegisterActorNudgeStateCallback();
  }
}

GlicActorNudgeController::~GlicActorNudgeController() = default;

// static
GlicActorNudgeController* GlicActorNudgeController::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

void GlicActorNudgeController::SetHorizontalTabsDelegate(
    GlicSplitButtonDelegate* delegate) {
  split_button_controller_->SetHorizontalTabsDelegate(delegate);
}

void GlicActorNudgeController::SetVerticalTabsDelegate(
    GlicSplitButtonDelegate* delegate) {
  split_button_controller_->SetVerticalTabsDelegate(delegate);
}

base::WeakPtr<GlicActorNudgeController> GlicActorNudgeController::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void GlicActorNudgeController::OnStateUpdate(
    bool show_bubble,
    ActorTaskNudgeState actor_task_nudge_state) {
  auto* manager = LegacyGlicActivityManager::Get(profile_);
  if (!manager || manager->actor_task_list_bubble_rows().empty() ||
      !GlicEnabling::ShouldShowGlicButton(profile_)) {
    HideGlicSecondaryButton();
    CloseBubble();
    return;
  }

  size_t num_tasks_need_processing = manager->GetNumActorTasksNeedProcessing();
  switch (actor_task_nudge_state.text) {
    case ActorTaskNudgeState::Text::kDefault:
      ShowGlicSecondaryButton();
      if (show_bubble) {
        ShowBubble();
      } else {
        // Do not close the bubble if there are still active tasks in progress.
        if (num_tasks_need_processing == 0) {
          CloseBubble();
        }
      }
      break;
    case ActorTaskNudgeState::Text::kNeedsAttention:
      UpdateNudgeLabelOrRetrigger(
          l10n_util::GetPluralStringFUTF16(
              IDS_ACTOR_TASK_NUDGE_CHECK_TASK_LABEL, num_tasks_need_processing),
          show_bubble);
      break;
    case ActorTaskNudgeState::Text::kCompleteTasks:
      UpdateNudgeLabelOrRetrigger(
          l10n_util::GetPluralStringFUTF16(
              IDS_ACTOR_TASK_NUDGE_TASK_COMPLETE_LABEL,
              actor::ui::ActorUiStateManager::Get(profile_)
                  ->GetInactiveTaskCount()),
          show_bubble);
      break;
    default:
      NOTREACHED();
  }

  if (IsShowingNudge()) {
    actor::ui::RecordGlobalTaskIndicatorNudgeShown(actor_task_nudge_state);
  }
}

void GlicActorNudgeController::UpdateNudgeLabelOrRetrigger(
    std::u16string nudge_label,
    bool show_bubble) {
  if (IsShowingNudge()) {
    SetGlicSecondaryNudgeLabel(nudge_label);
  } else {
    TriggerGlicSecondaryNudge(nudge_label);
  }

  if (show_bubble) {
    ShowBubble();
  }
}

void GlicActorNudgeController::RegisterActorNudgeStateCallback() {
  if (auto* manager = LegacyGlicActivityManager::Get(profile_)) {
    actor_nudge_state_change_callback_subscription_.push_back(
        manager->RegisterTaskNudgeStateChange(base::BindRepeating(
            &GlicActorNudgeController::OnStateUpdate, base::Unretained(this))));
  }
}

void GlicActorNudgeController::UpdateCurrentActorNudgeState() {
  if (auto* manager = LegacyGlicActivityManager::Get(profile_)) {
    // This will "sync" a new window's state to the current nudge state. Do not
    // show the bubble in the new window as the user navigated away from the
    // bubble that was previously shown.
    OnStateUpdate(/*show_bubble=*/false,
                  manager->GetCurrentActorTaskNudgeState());
  }
}

void GlicActorNudgeController::ShowGlicSecondaryButton() {
  CallOnBoth(base::BindRepeating([](GlicSplitButtonDelegate& delegate) {
    delegate.ShowGlicSecondaryButton();
  }));
}

void GlicActorNudgeController::HideGlicSecondaryButton() {
  CallOnBoth(base::BindRepeating([](GlicSplitButtonDelegate& delegate) {
    delegate.HideGlicSecondaryButton();
  }));
}

void GlicActorNudgeController::SetGlicSecondaryNudgeLabel(
    const std::u16string& nudge_label) {
  CallOnBoth(base::BindRepeating(
      [](const std::u16string& nudge_label, GlicSplitButtonDelegate& delegate) {
        delegate.SetGlicSecondaryNudgeLabel(nudge_label);
      },
      nudge_label));
}

void GlicActorNudgeController::TriggerGlicSecondaryNudge(
    const std::u16string& nudge_label) {
  CallOnBoth(base::BindRepeating(
      [](const std::u16string& nudge_label, GlicSplitButtonDelegate& delegate) {
        delegate.TriggerGlicSecondaryNudge(nudge_label);
      },
      nudge_label));
}

void GlicActorNudgeController::ShowBubble() {
  split_button_controller_->ShowBubble();
}

void GlicActorNudgeController::CloseBubble() {
  split_button_controller_->CloseBubble();
}

bool GlicActorNudgeController::IsShowingNudge() {
  if (auto* delegate = split_button_controller_->GetActiveDelegate()) {
    return delegate->GetIsShowingGlicSecondaryNudge();
  }
  return false;
}

void GlicActorNudgeController::CallOnBoth(
    base::RepeatingCallback<void(GlicSplitButtonDelegate&)> fn) {
  split_button_controller_->CallOnBoth(fn);
}

}  // namespace glic
