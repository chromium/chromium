// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_base.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/permissions/permission_request_manager.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_tasks/contextual_tasks_location_bar.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/ui/location_bar/location_bar_override_data.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_chip.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_dashboard.h"
#include "components/contextual_tasks/public/features.h"
#endif

namespace contextual_tasks {

#if !BUILDFLAG(IS_ANDROID)
namespace {

// Maps a toolbar chip identifier and state to its UMA permission chip type, or
// `std::nullopt` for post-decision confirmation chips (which are neither active
// permission request prompts nor activity indicators).
std::optional<ContextualTasksPermissionChipType> GetChipType(
    toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier,
    const toolbar_ui_api::mojom::PermissionChipState& chip_state) {
  switch (chip_identifier) {
    case toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest:
      if (chip_state.user_decision !=
          toolbar_ui_api::mojom::PermissionAction::kUnspecified) {
        return std::nullopt;
      }
      switch (chip_state.prompt_style) {
        case toolbar_ui_api::mojom::PermissionPromptStyle::kQuietChip:
          return ContextualTasksPermissionChipType::kQuietPermissionRequest;
        case toolbar_ui_api::mojom::PermissionPromptStyle::kChip:
          return ContextualTasksPermissionChipType::kPermissionRequest;
        case toolbar_ui_api::mojom::PermissionPromptStyle::kUnspecified:
        case toolbar_ui_api::mojom::PermissionPromptStyle::kBubbleOnly:
        case toolbar_ui_api::mojom::PermissionPromptStyle::
            kLocationBarRightIcon:
          // `PermissionPromptChipModel` only produces `kChip` or `kQuietChip`.
          NOTREACHED();
      }
    case toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator:
      switch (chip_state.theme) {
        case toolbar_ui_api::mojom::PermissionChipTheme::
            kBlockedActivityIndicator:
          return ContextualTasksPermissionChipType::kBlockedActivityIndicator;
        case toolbar_ui_api::mojom::PermissionChipTheme::
            kOnSystemBlockedActivityIndicator:
          return ContextualTasksPermissionChipType::
              kSystemBlockedActivityIndicator;
        default:
          return ContextualTasksPermissionChipType::kInUseActivityIndicator;
      }
    default:
      NOTREACHED();
  }
}

}  // namespace
#endif

ContextualTasksPermissionController::ContextualTasksPermissionController(
    BrowserWindowInterface* browser_window) {
#if !BUILDFLAG(IS_ANDROID)
  if (browser_window && IsContextualTasksSidePanelRearchitectureEnabled()) {
    // Connect dashboard and single location bar for contextual tasks side
    // panel.
    location_bar_ = std::make_unique<ContextualTasksLocationBar>(
        browser_window,
        base::BindRepeating(
            &ContextualTasksPermissionController::PushStateToWebUI,
            weak_factory_.GetWeakPtr()));
  }
#endif
}

ContextualTasksPermissionController::~ContextualTasksPermissionController() =
    default;

void ContextualTasksPermissionController::RegisterWebContents(
    content::WebContents* web_contents) {
#if !BUILDFLAG(IS_ANDROID)
  if (!web_contents || !location_bar_) {
    return;
  }
  web_contents->RemoveUserData(
      location_bar::LocationBarOverrideData::UserDataKey());
  location_bar::LocationBarOverrideData::CreateForWebContents(
      web_contents, location_bar_.get());
#endif
}

void ContextualTasksPermissionController::UnregisterWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
#if !BUILDFLAG(IS_ANDROID)
  web_contents->RemoveUserData(
      location_bar::LocationBarOverrideData::UserDataKey());
#endif

  if (auto* prm =
          permissions::PermissionRequestManager::FromWebContents(web_contents);
      prm && prm_observation_.IsObservingSource(prm)) {
    prm_observation_.Reset();
  }
}

void ContextualTasksPermissionController::Update(
    content::WebContents* web_contents) {
  prm_observation_.Reset();
  if (web_contents) {
    if (auto* prm = permissions::PermissionRequestManager::FromWebContents(
            web_contents)) {
      prm_observation_.Observe(prm);
    }
  }

  // Push state to webUI from location bar if it exists.
  // Otherwise, push from the permission controller.
#if !BUILDFLAG(IS_ANDROID)
  if (location_bar_) {
    if (location_bar_->GetWebContents() != web_contents) {
      last_visible_request_chip_type_.reset();
      last_visible_indicator_chip_type_.reset();
    }
    location_bar_->Update(web_contents);
    return;
  }
#endif
  PushStateToWebUI();
}

void ContextualTasksPermissionController::InvalidateChipTokens() {
#if !BUILDFLAG(IS_ANDROID)
  if (location_bar_) {
    location_bar_->InvalidateChipTokens();
  }
#endif
}

void ContextualTasksPermissionController::RefreshContentSettingsIcons() {
#if !BUILDFLAG(IS_ANDROID)
  if (location_bar_) {
    location_bar_->UpdateContentSettingsIcons();
  }
#endif
}

toolbar_ui_api::mojom::PermissionDashboardStatePtr
ContextualTasksPermissionController::GetState() const {
#if !BUILDFLAG(IS_ANDROID)
  if (location_bar_ && location_bar_->permission_dashboard()) {
    if (auto state = location_bar_->permission_dashboard()->GetState()) {
      return state;
    }
  }
#endif
  // `PermissionDashboardState`'s chip fields are non-nullable, so the "nothing
  // to show" state still needs fully populated (hidden) chips.
  auto state = toolbar_ui_api::mojom::PermissionDashboardState::New();
  state->request_chip = toolbar_ui_api::mojom::PermissionChipState::New();
  state->indicator_chip = toolbar_ui_api::mojom::PermissionChipState::New();
  state->is_divider_visible = false;
  return state;
}

void ContextualTasksPermissionController::PushStateToWebUI() {
  // Coalesce mojo updates. Only send one update at a time.
  if (state_push_pending_) {
    return;
  }

  state_push_pending_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ContextualTasksPermissionController::PushStateToWebUINow,
                     weak_factory_.GetWeakPtr()));
}

void ContextualTasksPermissionController::PushStateToWebUINow() {
  state_push_pending_ = false;

#if !BUILDFLAG(IS_ANDROID)
  if (!location_bar_) {
    return;
  }
  RecordChipImpressions();
  // Resolved on demand rather than cached: the toolbar WebUI is shared by all
  // tasks in the side panel and is torn down and rebuilt independently of this
  // controller, so holding a pointer to it would mean tracking its lifetime.
  if (auto* ui = ContextualTasksUIBase::FromWebContents(
          location_bar_->GetToolbarWebContents())) {
    // `ui` drops the update if this isn't its window's controller.
    ui->NotifyPermissionDashboardStateChanged(this);
  }
#endif
}

// ============================================================================
// permissions::PermissionRequestManager::Observer:
// ============================================================================

void ContextualTasksPermissionController::OnRequestsFinalized() {
  PushStateToWebUI();
}

void ContextualTasksPermissionController::OnPromptRemoved() {
  PushStateToWebUI();
}

void ContextualTasksPermissionController::OnNavigation(
    content::NavigationHandle* navigation_handle) {
  if (navigation_handle && navigation_handle->IsInPrimaryMainFrame()) {
    PushStateToWebUI();
  }
}

void ContextualTasksPermissionController::
    OnPermissionRequestManagerDestructed() {
  prm_observation_.Reset();
}

// ============================================================================
// Chip Interactions (called from Mojo via ContextualTasksUI):
// ============================================================================

#if !BUILDFLAG(IS_ANDROID)
WebUIPermissionChip* ContextualTasksPermissionController::GetChip(
    toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier) {
  WebUIPermissionDashboard* permission_dashboard =
      location_bar_ ? location_bar_->permission_dashboard() : nullptr;
  if (!permission_dashboard) {
    return nullptr;
  }
  switch (chip_identifier) {
    case toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest:
      return permission_dashboard->request_chip();
    case toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator:
      return permission_dashboard->indicator_chip();
    default:
      NOTREACHED();
  }
}

void ContextualTasksPermissionController::RecordChipImpressions() {
  if (auto* panel_controller =
          ContextualTasksPanelController::From(location_bar_->GetBrowser());
      panel_controller && !panel_controller->IsPanelOpenForContextualTask()) {
    last_visible_request_chip_type_.reset();
    last_visible_indicator_chip_type_.reset();
    return;
  }

  toolbar_ui_api::mojom::PermissionDashboardStatePtr state = GetState();
  if (!state) {
    return;
  }

  auto maybe_record_impression =
      [](toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier,
         const toolbar_ui_api::mojom::PermissionChipStatePtr& chip_state,
         std::optional<ContextualTasksPermissionChipType>& last_visible_type) {
        if (!chip_state || !chip_state->is_visible) {
          last_visible_type.reset();
          return;
        }
        const std::optional<ContextualTasksPermissionChipType> chip_type =
            GetChipType(chip_identifier, *chip_state);
        if (!chip_type.has_value()) {
          last_visible_type.reset();
        } else if (last_visible_type != *chip_type) {
          last_visible_type = *chip_type;
          base::UmaHistogramEnumeration(
              "ContextualTasks.PermissionChip.Impression", *chip_type);
        }
      };

  maybe_record_impression(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest,
      state->request_chip, last_visible_request_chip_type_);
  maybe_record_impression(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator,
      state->indicator_chip, last_visible_indicator_chip_type_);
}
#endif

void ContextualTasksPermissionController::OnChipClicked(
    toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier,
    bool is_mouse_interaction,
    uint32_t state_token) {
#if !BUILDFLAG(IS_ANDROID)
  if (WebUIPermissionChip* chip = GetChip(chip_identifier)) {
    std::optional<ContextualTasksPermissionChipType> chip_type;
    if (chip->has_pressed_callback()) {
      chip_type = GetChipType(chip_identifier, *chip->GetState());
    }
    // Always run `OnClickedIfCurrent()` even when `chip_type` is `std::nullopt`
    // (e.g. confirmation chips are excluded from click UMA, but clicking them
    // still opens Page Info). `chip_type` is captured beforehand in case the
    // pressed callback hides or mutates the chip.
    const bool click_handled =
        chip->OnClickedIfCurrent(is_mouse_interaction, state_token);
    if (click_handled && chip_type.has_value()) {
      base::UmaHistogramEnumeration("ContextualTasks.PermissionChip.Click",
                                    *chip_type);
    }
  }

  // Ignore the event if the chip does not exist (if dashboard is torn down
  // and mojo event arrives afterwards).
#endif
}

void ContextualTasksPermissionController::OnChipMousePressed(
    toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier) {
#if !BUILDFLAG(IS_ANDROID)
  if (WebUIPermissionChip* chip = GetChip(chip_identifier)) {
    chip->OnMousePressed();
  }
  // No state to push to webUI, so do not push state to webUI here.
#endif
}

void ContextualTasksPermissionController::OnChipPointerEntered(
    toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier) {
#if !BUILDFLAG(IS_ANDROID)
  if (WebUIPermissionChip* chip = GetChip(chip_identifier)) {
    chip->OnMouseEntered();
  }
  // No state to push to webUI, so do not push state to webUI here.
#endif
}

void ContextualTasksPermissionController::OnChipPointerExited(
    toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier) {
#if !BUILDFLAG(IS_ANDROID)
  if (WebUIPermissionChip* chip = GetChip(chip_identifier)) {
    chip->OnMouseExited();
  }
  // No state to push to webUI, so do not push state to webUI here.
#endif
}

void ContextualTasksPermissionController::OnChipExpandAnimationEnded(
    toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier) {
#if !BUILDFLAG(IS_ANDROID)
  if (WebUIPermissionChip* chip = GetChip(chip_identifier)) {
    chip->OnExpandAnimationEnded();
  }
  // No state to push to webUI, so do not push state to webUI here.
#endif
}

void ContextualTasksPermissionController::OnChipCollapseAnimationEnded(
    toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier) {
#if !BUILDFLAG(IS_ANDROID)
  if (WebUIPermissionChip* chip = GetChip(chip_identifier)) {
    chip->OnCollapseAnimationEnded();
  }
  // No state to push to webUI, so do not push state to webUI here.
#endif
}

void ContextualTasksPermissionController::CompletePendingCollapseAnimations() {
#if !BUILDFLAG(IS_ANDROID)
  // `WebUIPermissionChip::OnCollapseAnimationEnded()` is a no-op unless the
  // chip has `is_animating_ && should_collapse_`, so calling it unconditionally
  // here only settles in-progress collapse animations and leaves idle or
  // expanding chips untouched.
  if (WebUIPermissionChip* request_chip = GetChip(
          toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest)) {
    request_chip->OnCollapseAnimationEnded();
  }
  if (WebUIPermissionChip* indicator_chip = GetChip(
          toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator)) {
    indicator_chip->OnCollapseAnimationEnded();
  }
#endif
}

}  // namespace contextual_tasks
