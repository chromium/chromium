// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/permissions/chip/chip_controller.h"

#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "chrome/browser/ui/content_settings/content_setting_image_view_delegate.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/page_info/page_info_dialog.h"
#include "chrome/browser/ui/views/content_setting_bubble_contents.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_specification.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_constants.h"
#include "chrome/browser/ui/views/permissions/chip/permission_dashboard_controller.h"
#include "chrome/browser/ui/views/permissions/chip/permission_dashboard_view.h"
#include "chrome/browser/ui/views/permissions/chip/permission_prompt_chip_model.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_base_view.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_view_factory.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_style.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/permissions/features.h"
#include "components/permissions/permission_prompt.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/permission_util.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/visibility.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/button_controller.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

ChipController::ChipController(
    LocationBar* location_bar,
    ContentSettingImageViewDelegate* content_settings_image_delegate,
    PermissionChipInterface* chip,
    PermissionDashboardInterface* permission_dashboard,
    PermissionDashboardController* permission_dashboard_controller)
    : location_bar_(location_bar),
      content_settings_image_delegate_(content_settings_image_delegate),
      chip_(chip),
      permission_dashboard_(permission_dashboard),
      permission_dashboard_controller_(permission_dashboard_controller) {
  chip_->SetVisible(false);
}

ChipController::~ChipController() {
  if (chip_) {
    chip_->SetBubbleOwner(nullptr);
  }
  ResetPermissionPromptChip();
  if (active_chip_permission_request_manager_.has_value()) {
    active_chip_permission_request_manager_.value()->RemoveObserver(this);
  }
  observation_.Reset();
}

void ChipController::OnPermissionRequestManagerDestructed() {
  ResetPermissionPromptChip();
  if (active_chip_permission_request_manager_.has_value()) {
    active_chip_permission_request_manager_.value()->RemoveObserver(this);
    active_chip_permission_request_manager_.reset();
  }
}

void ChipController::OnNavigation(
    content::NavigationHandle* navigation_handle) {
  // TODO(crbug.com/40256881): Refactor this so that this observer method is
  // only called when a non-same-document navigation starts in the primary main
  // frame.
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  ResetPermissionPromptChip();
}

void ChipController::OnTabActiveChanged(bool is_active) {
  if (!is_active) {
    ResetPermissionPromptChip();
  }
}

void ChipController::OnRequestsFinalized() {
  // Due to a permissions requests queue reordering, currently active
  // permission request may get finalized without a user deciding on a
  // permission prompt. That means `OnRequestDecided` will not be executed.
  ResetPermissionRequestChip();
}

void ChipController::OnPromptRemoved() {
  ResetPermissionRequestChip();
}

void ChipController::OnRequestDecided(
    permissions::PermissionAction permission_action) {
  RemoveBubbleObserverAndResetTimersAndChipCallbacks();
  if (!GetLocationBar()->IsDrawn() || GetLocationBar()->IsFullscreen() ||
      permission_action == permissions::PermissionAction::IGNORED ||
      permission_action == permissions::PermissionAction::DISMISSED ||
      permission_action == permissions::PermissionAction::REVOKED ||
      // Do not show the confirmation chip for Camera and Mic because they will
      // be displayed as LHS indicator.
      permission_prompt_model_->content_settings_type() ==
          ContentSettingsType::MEDIASTREAM_CAMERA ||
      permission_prompt_model_->content_settings_type() ==
          ContentSettingsType::MEDIASTREAM_MIC) {
    // Reset everything and hide chip if:
    // - `LocationBar` isn't visible
    // - Permission request was ignored or dismissed as we do not confirm such
    // actions.
    // - LHS indicator is displayed.
    ResetPermissionPromptChip();
  } else {
    HandleConfirmation(permission_action);
  }
}

bool ChipController::IsBubbleShowing() {
  return chip_ != nullptr && (GetBubbleWidget() != nullptr);
}

bool ChipController::IsAnimating() const {
  return chip_->IsAnimating();
}

void ChipController::RestartTimersOnMouseHover() {
  ResetTimers();
  if (!permission_prompt_model_ || IsBubbleShowing() ||
      is_waiting_for_anchor_ || IsAnimating()) {
    return;
  }

  if (is_confirmation_showing_) {
    collapse_timer_.Start(FROM_HERE, kPermissionConfirmationDisplayDuration,
                          this, &ChipController::CollapseConfirmation);
  } else {
    StartCollapseOrDismissTimer();
  }
}

void ChipController::OnWidgetDestroying(views::Widget* widget) {
  CHECK_EQ(GetBubbleWidget(), widget, base::NotFatalUntil::M162);
  ResetTimers();

  disallowed_custom_cursors_scope_.RunAndReset();

  // Notify observers before `OnPromptBubbleDismissed()` below, which can
  // resolve the permission request and destroy `PermissionPromptChip`.
  permission_prompt_observers_.Notify(&Observer::OnPermissionPromptHidden);

  if (!prompt_decision_.has_value()) {
    PromptOptions dismissed_options = std::monostate();
    if (auto* prompt_bubble =
            views::AsViewClass<PermissionPromptBubbleBaseView>(
                bubble_tracker_.view())) {
      dismissed_options = prompt_bubble->GetPromptOptions();
    }
    widget->RemoveObserver(this);
    bubble_tracker_.SetView(nullptr);
    if (IsPermissionPromptChipVisible() &&
        permission_prompt_model_->ShouldKeepChipOnBubbleClose()) {
      // The request stays pending. The user can reopen the bubble from the
      // chip, which collapses and expires like a chip without a bubble.
      // TODO(crbug.com/567563304): Remember on the request that the user
      // closed the bubble, so that a recreated prompt, e.g. after switching
      // tabs, starts with only the chip. Currently, the bubble opens again
      // and the timers start over.
      StartCollapseOrDismissTimer();
    } else {
      observation_.Reset();
      // This method will be called only if a user dismissed permission prompt
      // popup bubble. In case the user made decision, prompt_decision_ will
      // not be empty.
      OnPromptBubbleDismissed(dismissed_options);
    }
  }
}

void ChipController::OnWidgetDestroyed(views::Widget* widget) {
  widget->RemoveObserver(this);
  bubble_tracker_.SetView(nullptr);

  if (!prompt_decision_.has_value()) {
    return;
  }

  permissions::PermissionAction action = prompt_decision_.value();
  prompt_decision_.reset();
  PromptOptions prompt_options =
      std::exchange(prompt_options_, std::monostate());

  if (!active_chip_permission_request_manager_.has_value() ||
      !active_chip_permission_request_manager_.value()->IsRequestInProgress()) {
    return;
  }

  switch (action) {
    case permissions::PermissionAction::GRANTED:
      active_chip_permission_request_manager_.value()->Accept(prompt_options);
      break;
    case permissions::PermissionAction::GRANTED_ONCE:
      active_chip_permission_request_manager_.value()->AcceptThisTime(
          prompt_options);
      break;
    case permissions::PermissionAction::DENIED:
      active_chip_permission_request_manager_.value()->Deny(prompt_options);
      break;
    default:
      NOTREACHED();
  }
}

void ChipController::OnWidgetActivationChanged(views::Widget* widget,
                                               bool active) {
  // This logic prevents clickjacking. See https://crbug.com/40054242
  auto* prompt_bubble_widget = GetBubbleWidget();
  if (active && !parent_was_visible_when_activation_changed_) {
    // If the widget is active and the primary window wasn't active the last
    // time activation changed, we know that the window just came to the
    // foreground and trigger input protection.
    GetPromptBubbleView()->AsDialogDelegate()->TriggerInputProtection(
        /*force_early*/ true);
  }
  parent_was_visible_when_activation_changed_ =
      prompt_bubble_widget->GetPrimaryWindowWidget()->IsVisible();
}

bool ChipController::ShouldWaitForConfirmationToComplete() const {
  return is_confirmation_showing_ && collapse_timer_.IsRunning();
}

bool ChipController::ShouldWaitForLHSIndicatorToCollapse() const {
  return permission_dashboard_controller_->is_verbose();
}

void ChipController::AddObserver(Observer* observer) {
  permission_prompt_observers_.AddObserver(observer);
}

void ChipController::RemoveObserver(Observer* observer) {
  permission_prompt_observers_.RemoveObserver(observer);
}

void ChipController::InitializePermissionPrompt(
    base::WeakPtr<permissions::PermissionPrompt::Delegate> delegate,
    base::OnceCallback<void()> callback) {
  if (ShouldWaitForConfirmationToComplete()) {
    delay_prompt_timer_.Start(
        FROM_HERE, collapse_timer_.GetCurrentDelay(),
        base::BindOnce(&ChipController::InitializePermissionPrompt,
                       weak_factory_.GetWeakPtr(), delegate,
                       std::move(callback)));
    return;
  }

  ResetPermissionPromptChip();

  if (!delegate || delegate->Requests().empty()) {
    return;
  }

  // Here we just initialize the controller with the current request. We might
  // not yet want to display the chip, for example when a prompt bubble without
  // a request chip is shown --> only once a confirmation should be displayed,
  // the chip should become visible.
  chip_->SetVisible(false);
  if (permission_dashboard_ &&
      !permission_dashboard_->GetIndicatorChip()->GetVisible()) {
    permission_dashboard_->SetVisible(false);
  }
  permission_prompt_model_ =
      std::make_unique<PermissionPromptChipModel>(delegate);

  if (active_chip_permission_request_manager_.has_value()) {
    active_chip_permission_request_manager_.value()->RemoveObserver(this);
  }

  active_chip_permission_request_manager_ =
      permissions::PermissionRequestManager::FromWebContents(
          delegate->GetAssociatedWebContents());
  active_chip_permission_request_manager_.value()->AddObserver(this);

  observation_.Reset();
  observation_.Observe(chip_);
  std::move(callback).Run();
}

void ChipController::ShowPermissionUi(
    base::WeakPtr<permissions::PermissionPrompt::Delegate> delegate) {
  if (permission_dashboard_controller_ &&
      permission_dashboard_controller_->SuppressVerboseIndicator()) {
    delay_prompt_timer_.Start(
        FROM_HERE, base::Milliseconds(250),
        base::BindOnce(&ChipController::ShowPermissionPrompt,
                       weak_factory_.GetWeakPtr(), delegate));
    return;
  }

  if (ShouldWaitForConfirmationToComplete()) {
    delay_prompt_timer_.Start(
        FROM_HERE, collapse_timer_.GetCurrentDelay(),
        base::BindOnce(&ChipController::ShowPermissionPrompt,
                       weak_factory_.GetWeakPtr(), delegate));
    return;
  }

  if (!delegate || delegate->Requests().empty()) {
    ResetPermissionRequestChip();
    return;
  }

  InitializePermissionPrompt(delegate);

  // `InitializePermissionPrompt` calls `ResetPermissionPromptChip()`, which can
  // synchronously clear `delegate->Requests()` (e.g. via `Ignore()` when user
  // input is in progress in the omnibox) and abort model creation.
  if (!permission_prompt_model_) {
    return;
  }

  // HaTS surveys may be triggered while a quiet chip is displayed. If that
  // happens, the quiet chip should not collapse anymore, because otherwise a
  // user answering a survey would no longer be able to click on the chip. To
  // enable the PRM to handle this case, we pass a callback to stop the timers.
  if (delegate->ReasonForUsingQuietUi().has_value()) {
    delegate->SetHatsShownCallback(base::BindOnce(&ChipController::ResetTimers,
                                                  weak_factory_.GetWeakPtr()));
  }

  // The permission prompt bubble has its own accessibility announcement. We
  // should not announce the chip.
  if (!permission_prompt_model_->ShouldBubbleStartOpen()) {
    AnnouncePermissionRequestForAccessibility(
        permission_prompt_model_->GetAccessibilityChipText());
  }

  chip_->SetVisible(true);

  if (permission_dashboard_) {
    permission_dashboard_->SetVisible(true);
  }

  SyncChipWithModel();

  chip_->SetBubbleOwner(this);
  // Discard `is_pointer_interaction` (indicating pointer vs. keyboard event)
  // as it is not needed when handling request chip presses.
  chip_->SetPressedCallback(base::IgnoreArgs<bool>(
      base::BindRepeating(&ChipController::OnRequestChipButtonPressed,
                          weak_factory_.GetWeakPtr())));
  chip_->ResetAnimation(PermissionChipInterface::AnimationState::kCollapsed);
  ObservePromptBubble();

  if (permission_prompt_model_->IsExpandAnimationAllowed()) {
    AnimateExpand();
  } else {
    StartDismissTimer();
  }
}

void ChipController::ShowPermissionChip(
    base::WeakPtr<permissions::PermissionPrompt::Delegate> delegate) {
  is_bubble_suppressed_ = true;
  ShowPermissionUi(delegate);
}

void ChipController::ShowPermissionPrompt(
    base::WeakPtr<permissions::PermissionPrompt::Delegate> delegate) {
  is_bubble_suppressed_ = false;
  ShowPermissionUi(delegate);
}

void ChipController::ClosePermissionPrompt() {
  views::Widget* const bubble_widget = GetBubbleWidget();
  // If a user decided on a prompt, the widget should not be `nullptr` as it is
  // 1:1 with the prompt.
  CHECK(bubble_widget);
  bubble_widget->Close();
}

void ChipController::PromptDecided(permissions::PermissionAction action,
                                   const PromptOptions& prompt_options) {
  prompt_decision_ = action;
  prompt_options_ = prompt_options;
  // Keep prompt decision inside ChipController and wait for `widget` to be
  // closed.
  ClosePermissionPrompt();
}

void ChipController::RemoveBubbleObserverAndResetTimersAndChipCallbacks() {
  is_waiting_for_anchor_ = false;
  anchor_weak_factory_.InvalidateWeakPtrs();
  disallowed_custom_cursors_scope_.RunAndReset();
  prompt_decision_.reset();
  prompt_options_ = std::monostate();

  views::Widget* const bubble_widget = GetBubbleWidget();
  if (bubble_widget) {
    bubble_widget->RemoveObserver(this);
    // `Close()` is asynchronous. Forget the bubble and any decision made on it
    // before closing it, so that neither synchronous close callbacks nor a
    // prompt shown in the same task (e.g. for the tab switched to) see it as
    // showing, and its destruction can't dismiss or decide that prompt's
    // requests.
    bubble_tracker_.SetView(nullptr);
    bubble_widget->Close();
    permission_prompt_observers_.Notify(&Observer::OnPermissionPromptHidden);
  }

  // Reset button click callback
  chip_->SetPressedCallback(base::RepeatingCallback<void(bool)>());

  ResetTimers();
}

void ChipController::ResetPermissionPromptChip() {
  RemoveBubbleObserverAndResetTimersAndChipCallbacks();
  observation_.Reset();
  base::WeakPtr<permissions::PermissionPrompt::Delegate> delegate_to_ignore;
  if (permission_prompt_model_) {
    // permission_request_manager_ is empty if the PermissionRequestManager
    // instance has destructed, which triggers the observer method
    // OnPermissionRequestManagerDestructed() implemented by this controller.
    if (active_chip_permission_request_manager_.has_value()) {
      permissions::PermissionRequestManager* manager =
          active_chip_permission_request_manager_.value();
      manager->RemoveObserver(this);

      // When the user starts typing into the location bar we need to inform the
      // PermissionRequestManager to update the PermissionPrompt reference it
      // is holding. The typical update is for it to destruct the
      // PermissionPrompt instance and not to hold any PermissionPrompt instance
      // during the edit time.
      //
      // Keep the permission request active for WebUI pages (NTP, Omnibox Popup,
      // Contextual Tasks) that should bypass the omnibox empty or editing state
      // check.
      const GURL visible_url = manager->web_contents()->GetVisibleURL();
      const GURL committed_url = manager->web_contents()->GetLastCommittedURL();
      bool should_ignore_omnibox_state_check =
          visible_url == chrome::ChromeUINewTabURLAsGURL() ||
          visible_url == chrome::ChromeUINewTabPageURLAsGURL() ||
          committed_url.host() == chrome::kChromeUIOmniboxPopupHost ||
          committed_url.host() == chrome::kChromeUIContextualTasksHost;

      const bool is_user_input_in_progress =
          GetLocationBar() && GetLocationBar()->GetOmniboxController() &&
          GetLocationBar()
              ->GetOmniboxController()
              ->edit_model()
              ->user_input_in_progress();
      if (is_user_input_in_progress && manager->IsRequestInProgress() &&
          !should_ignore_omnibox_state_check) {
        delegate_to_ignore = manager->GetWeakPtr();
      }
      active_chip_permission_request_manager_.reset();
    }
    permission_prompt_model_.reset();
  }

  is_confirmation_showing_ = false;
  HideChip();

  // `Ignore()` synchronously runs the requests' callbacks, which can refresh
  // the location bar and so call this method again (e.g. from
  // `WebUILocationBar::UpdateLhsChipsState()`). Clear this controller's state
  // first, so that a nested call sees no active prompt and doesn't call
  // `Ignore()` again. That second call would free the requests this one is
  // still cancelling. `HideChip()` above can notify observers and refresh the
  // location bar synchronously, so re-check that the requests still exist.
  if (delegate_to_ignore && !delegate_to_ignore->Requests().empty()) {
    delegate_to_ignore->Ignore(/*prompt_options=*/std::monostate());
  }
}

void ChipController::ResetPermissionRequestChip() {
  if (!is_confirmation_showing_) {
    ResetPermissionPromptChip();
  }
}

void ChipController::ShowPageInfoDialog() {
  content::WebContents* contents = GetLocationBar()->GetWebContents();
  if (!contents) {
    return;
  }

  content::NavigationEntry* entry = contents->GetController().GetVisibleEntry();
  if (entry->IsInitialEntry()) {
    return;
  }

  views::BubbleAnchor anchor = chip_->GetAnchor();
  if (anchor.IsNull()) {
    return;
  }

  // Prevent chip from collapsing while prompt bubble is open.
  ResetTimers();

  std::unique_ptr<PageInfoBubbleSpecification> specification =
      PageInfoBubbleSpecification::Builder(anchor,
                                           contents->GetTopLevelNativeWindow(),
                                           contents, entry->GetVirtualURL())
          .AddInitializedCallback(
              GetPageInfoDialogCreatedCallbackForTesting()
                  ? std::move(GetPageInfoDialogCreatedCallbackForTesting())
                  : base::DoNothing())
          .AddPageInfoClosingCallback(
              base::BindOnce(&ChipController::OnPageInfoBubbleClosed,
                             weak_factory_.GetWeakPtr()))
          .Build();
  GetLocationBar()->ConfigurePageInfoBubbleSpecification(*specification);

  views::BubbleDialogDelegateView* const bubble =
      PageInfoBubbleView::CreatePageInfoBubble(std::move(specification));
  bubble->GetWidget()->Show();
  bubble_tracker_.SetView(bubble);
}

void ChipController::OnPageInfoBubbleClosed(
    views::Widget::ClosedReason closed_reason,
    bool reload_prompt) {
  HideChip();
}

void ChipController::CollapseConfirmation() {
  is_confirmation_showing_ = false;
  is_waiting_for_confirmation_collapse_ = true;
  chip_->AnimateCollapse(
      gfx::Animation::RichAnimationDuration(base::Milliseconds(75)));
}

bool ChipController::should_expand_for_testing() {
  CHECK_IS_TEST();
  return permission_prompt_model_->ShouldExpand();
}

void ChipController::AnimateExpand() {
  chip_->ResetAnimation(PermissionChipInterface::AnimationState::kCollapsed);
  chip_->AnimateExpand(
      gfx::Animation::RichAnimationDuration(base::Milliseconds(350)));
  chip_->SetVisible(true);
  if (permission_dashboard_) {
    permission_dashboard_->SetVisible(true);
  }
}

void ChipController::HandleConfirmation(
    permissions::PermissionAction user_decision) {
  CHECK(permission_prompt_model_, base::NotFatalUntil::M162);
  permission_prompt_model_->UpdateWithUserDecision(user_decision);
  SyncChipWithModel();
  if (active_chip_permission_request_manager_.has_value() &&
      !active_chip_permission_request_manager_.value()
           ->has_pending_requests() &&
      permission_prompt_model_->CanDisplayConfirmation()) {
    is_confirmation_showing_ = true;

    if (chip_->GetVisible()) {
      chip_->AnimateToFit(
          gfx::Animation::RichAnimationDuration(base::Milliseconds(200)));
    } else {
      // No request chip was shown, always expand independently of what contents
      // were stored in the previous chip.
      AnimateExpand();
    }

    // Page Info shows the setting of the permission, so clicking the chip opens
    // it only if the permission has one. E.g. ambient login has none.
    if (permission_prompt_model_->content_settings_type() !=
        ContentSettingsType::DEFAULT) {
      // Discard `is_pointer_interaction` (indicating pointer vs. keyboard
      // event) as it is not needed when showing the page info dialog.
      chip_->SetPressedCallback(base::IgnoreArgs<bool>(base::BindRepeating(
          &ChipController::ShowPageInfoDialog, weak_factory_.GetWeakPtr())));
    }
    AnnouncePermissionRequestForAccessibility(
        permission_prompt_model_->GetAccessibilityChipText());

    if (!do_no_collapse_for_testing_) {
      collapse_timer_.Start(FROM_HERE, kPermissionConfirmationDisplayDuration,
                            this, &ChipController::CollapseConfirmation);
    }
  } else {
    ResetPermissionPromptChip();
  }
}

void ChipController::AnnouncePermissionRequestForAccessibility(
    const std::u16string& text) {
  chip_->AnnounceText(text);
}

void ChipController::CollapsePrompt(bool allow_restart) {
  if (allow_restart && chip_->IsMouseHovered()) {
    StartCollapseTimer();
  } else {
    permission_prompt_model_->UpdateAutoCollapsePromptChipState(true);
    SyncChipWithModel();

    if (!chip_->IsFullyCollapsed()) {
      chip_->AnimateCollapse(
          gfx::Animation::RichAnimationDuration(base::Milliseconds(250)));
    }

    StartDismissTimer();
  }
}

void ChipController::OnExpandAnimationEnded() {
  if (is_confirmation_showing_ || IsBubbleShowing() ||
      !IsPermissionPromptChipVisible() || !permission_prompt_model_) {
    return;
  }

  if (permission_prompt_model_->ShouldBubbleStartOpen() &&
      !is_bubble_suppressed_) {
    OpenPermissionPromptBubble(/*user_initiated=*/false);
  } else {
    StartCollapseTimer();
  }
}

void ChipController::OnCollapseAnimationEnded() {
  if (is_waiting_for_confirmation_collapse_) {
    HideChip();
    is_waiting_for_confirmation_collapse_ = false;
  }
}

void ChipController::HideChip() {
  if (!chip_->GetVisible()) {
    return;
  }

  chip_->SetVisible(false);
  if (permission_dashboard_) {
    // Hide the parent view `permission_dashboard_` if no children are
    // visible.
    if (!permission_dashboard_->GetIndicatorChip()->GetVisible()) {
      permission_dashboard_->SetVisible(false);
    }
  }
  // When the chip visibility changed from visible -> hidden, the locationbar
  // layout should be updated.
  GetLocationBar()->InvalidateLayout();
}

void ChipController::OpenPermissionPromptBubble(bool user_initiated) {
  CHECK(!IsBubbleShowing(), base::NotFatalUntil::M162);
  if (!permission_prompt_model_ || !permission_prompt_model_->GetDelegate() ||
      permission_prompt_model_->GetDelegate()->Requests().empty() ||
      !location_bar_->GetWebContents()) {
    return;
  }

  BrowserWindowInterface* browser = location_bar_->GetBrowser();
  if (!browser) {
    DLOG(WARNING) << "Permission prompt suppressed because the WebContents is "
                     "not attached to any Browser window.";
    return;
  }

  // Prevent re-entrancy while waiting for an asynchronous anchor resolution
  // (e.g. if the user clicks the chip again before WebUI finishes registering
  // the tracked element over Mojo).
  if (is_waiting_for_anchor_) {
    return;
  }

  // Prevent chip from collapsing while prompt bubble is open.
  ResetTimers();

  is_waiting_for_anchor_ = true;
  chip_->WaitForAnchor(
      base::BindOnce(&ChipController::OnPromptBubbleAnchorReady,
                     anchor_weak_factory_.GetWeakPtr(), user_initiated));
}

void ChipController::OnPromptBubbleAnchorReady(bool user_initiated) {
  is_waiting_for_anchor_ = false;

  if (IsBubbleShowing() || !permission_prompt_model_ ||
      !permission_prompt_model_->GetDelegate() ||
      permission_prompt_model_->GetDelegate()->Requests().empty() ||
      !location_bar_->GetWebContents() || !IsPermissionPromptChipVisible() ||
      is_bubble_suppressed_) {
    if (!IsBubbleShowing() && IsPermissionPromptChipVisible()) {
      StartCollapseOrDismissTimer();
    }
    return;
  }

  disallowed_custom_cursors_scope_ =
      permission_prompt_model_->GetDelegate()
          ->GetAssociatedWebContents()
          ->CreateDisallowCustomCursorScope(/*max_dimension_dips=*/0);

  if (permission_prompt_model_->GetPromptStyle() ==
      PermissionPromptStyle::kChip) {
    // Loud prompt bubble.
    raw_ptr<PermissionPromptBubbleBaseView> prompt_bubble =
        CreatePermissionPromptBubbleView(
            location_bar_->GetWebContents(),
            permission_prompt_model_->GetDelegate(),
            PermissionPromptStyle::kChip);
    bubble_tracker_.SetView(prompt_bubble);
    prompt_bubble->set_opened_by_user(user_initiated);
    prompt_bubble->Show();
  } else if (permission_prompt_model_->GetPromptStyle() ==
             PermissionPromptStyle::kQuietChip) {
    // Quiet prompt bubble.
    content::WebContents* web_contents =
        content_settings_image_delegate_->GetContentSettingWebContents();

    if (web_contents) {
      if (ui::TrackedElement* anchor = location_bar_->GetAnchorOrNull()) {
        std::unique_ptr<ContentSettingQuietRequestBubbleModel>
            content_setting_bubble_model =
                std::make_unique<ContentSettingQuietRequestBubbleModel>(
                    content_settings_image_delegate_
                        ->GetContentSettingBubbleModelDelegate(),
                    web_contents->GetPrimaryPage());
        ContentSettingBubbleContents* quiet_request_bubble =
            new ContentSettingBubbleContents(
                std::move(content_setting_bubble_model), web_contents,
                views::BubbleAnchor(anchor), views::BubbleBorder::TOP_LEFT);
        quiet_request_bubble->set_close_on_deactivate(false);
        views::Widget* bubble_widget =
            views::BubbleDialogDelegateView::CreateBubble(quiet_request_bubble);
        quiet_request_bubble->set_close_on_deactivate(false);
        bubble_tracker_.SetView(quiet_request_bubble);
        bubble_widget->Show();
      }
    }
  }

  // It is possible that a Chip got reset while the permission prompt bubble was
  // displayed, or that no bubble could be shown (e.g. when the quiet-chip
  // location bar anchor is not tracked).
  if (permission_prompt_model_ && IsBubbleShowing()) {
    ObservePromptBubble();
    permission_prompt_model_->GetDelegate()->SetPromptShown();
    permission_prompt_observers_.Notify(&Observer::OnPermissionPromptShown);
  } else {
    disallowed_custom_cursors_scope_.RunAndReset();
    if (IsPermissionPromptChipVisible()) {
      StartCollapseOrDismissTimer();
    }
  }
}

void ChipController::ClosePermissionPromptBubbleWithReason(
    views::Widget::ClosedReason reason) {
  CHECK(IsBubbleShowing(), base::NotFatalUntil::M162);
  GetBubbleWidget()->CloseWithReason(reason);
}

void ChipController::ObservePromptBubble() {
  views::Widget* prompt_bubble_widget = GetBubbleWidget();
  if (prompt_bubble_widget) {
    parent_was_visible_when_activation_changed_ =
        prompt_bubble_widget->GetPrimaryWindowWidget()->IsVisible();
    prompt_bubble_widget->AddObserver(this);
  }
}

void ChipController::OnPromptBubbleDismissed(
    const PromptOptions& prompt_options) {
  CHECK(permission_prompt_model_, base::NotFatalUntil::M162);
  if (!permission_prompt_model_) {
    return;
  }

  if (permission_prompt_model_->GetDelegate()) {
    permission_prompt_model_->GetDelegate()->SetDismissOnTabClose();
    // If the permission prompt bubble is closed, we count it as "Dismissed",
    // hence it should record the time when the bubble is closed.
    permission_prompt_model_->GetDelegate()->SetDecisionTime();
    // If a permission popup bubble is closed/dismissed, a permission request
    // should be dismissed as well.
    permission_prompt_model_->GetDelegate()->Dismiss(prompt_options);
  }
}

void ChipController::OnPromptExpired() {
  AnnouncePermissionRequestForAccessibility(l10n_util::GetStringUTF16(
      IDS_PERMISSIONS_EXPIRED_SCREENREADER_ANNOUNCEMENT));
  if (active_chip_permission_request_manager_.has_value()) {
    active_chip_permission_request_manager_.value()->RemoveObserver(this);
    active_chip_permission_request_manager_.reset();
  }

  // Because `OnPromptExpired` is called async, make sure that there is an
  // existing permission request before resolving it as `Ignore`.
  if (permission_prompt_model_ && permission_prompt_model_->GetDelegate() &&
      !permission_prompt_model_->GetDelegate()->Requests().empty()) {
    permission_prompt_model_->GetDelegate()->Ignore(
        /*prompt_options=*/std::monostate());
  }

  ResetPermissionPromptChip();
}

void ChipController::OnRequestChipButtonPressed() {
  if (IsBubbleShowing()) {
    // A mouse click on chip while a permission prompt is open should close
    // the prompt, which dismisses the request unless it keeps the chip. See
    // OnWidgetDestroying().
    ClosePermissionPromptBubbleWithReason(
        views::Widget::ClosedReason::kCloseButtonClicked);
  } else {
    OpenPermissionPromptBubble(/*user_initiated=*/true);
  }
}

void ChipController::OnChipVisibilityChanged(bool is_visible) {
  auto* prompt_bubble = GetBubbleWidget();
  if (!chip_->GetVisible() && prompt_bubble) {
    // In case if the prompt bubble isn't closed on focus loss, manually close
    // it when chip is hidden.
    prompt_bubble->Close();
  }
}

void ChipController::SyncChipWithModel() {
  PermissionPromptChipModel* const model = permission_prompt_model_.get();
  chip_->SetChipIcon(model->GetIcon());
  chip_->SetTheme(model->GetChipTheme());
  chip_->SetMessage(model->GetChipText());
  chip_->SetUserDecision(model->GetUserDecision());
  chip_->SetPermissionPromptStyle(model->GetPromptStyle());
  chip_->SetBlockedIconShowing(model->ShouldDisplayBlockedIcon());
}

void ChipController::StartCollapseTimer() {
  collapse_timer_.Start(FROM_HERE, base::Seconds(12),
                        base::BindOnce(&ChipController::CollapsePrompt,
                                       weak_factory_.GetWeakPtr(),
                                       /*allow_restart=*/true));
}

void ChipController::StartDismissTimer() {
  if (!permission_prompt_model_) {
    return;
  }

  dismiss_timer_.Start(FROM_HERE,
                       permission_prompt_model_->ShouldExpand()
                           ? base::Seconds(6)
                           // Abusive origins do not support expand animation,
                           // hence the dismiss timer should be longer.
                           : base::Seconds(18),
                       this, &ChipController::OnPromptExpired);
}

void ChipController::StartCollapseOrDismissTimer() {
  if (chip_->IsFullyCollapsed()) {
    // Quiet chip can collapse from a verbose state to an icon state. After it
    // is collapsed, it should be dismissed.
    StartDismissTimer();
  } else {
    StartCollapseTimer();
  }
}

void ChipController::ResetTimers() {
  collapse_timer_.Stop();
  dismiss_timer_.Stop();
  delay_prompt_timer_.Stop();
}

views::Widget* ChipController::GetBubbleWidget() {
  // We can't call GetPromptBubbleView() here, because the bubble_tracker may
  // hold objects that aren't of typ `PermissionPromptBubbleBaseView`.
  return bubble_tracker_.view() ? bubble_tracker_.view()->GetWidget() : nullptr;
}

PermissionPromptBubbleBaseView* ChipController::GetPromptBubbleView() {
  // The tracked bubble view is a `PermissionPromptBubbleBaseView` only when
  // `kChip` is used.
  CHECK_EQ(permission_prompt_model_->GetPromptStyle(),
           PermissionPromptStyle::kChip);
  auto* view = bubble_tracker_.view();
  return view ? static_cast<PermissionPromptBubbleBaseView*>(view) : nullptr;
}

ContentSettingBubbleContents*
ChipController::GetContentSettingBubbleContentsForTesting() {
  CHECK_IS_TEST();
  // The tracked bubble view is a `ContentSettingBubbleContents` only when
  // `kQuietChip` is used.
  CHECK_EQ(permission_prompt_model_->GetPromptStyle(),
           PermissionPromptStyle::kQuietChip);
  auto* view = bubble_tracker_.view();
  return view ? static_cast<ContentSettingBubbleContents*>(view) : nullptr;
}
