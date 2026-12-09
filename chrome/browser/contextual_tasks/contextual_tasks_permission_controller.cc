// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_base.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/permissions/permission_request_manager.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/speech_recognition_manager.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_tasks/contextual_tasks_location_bar.h"
#include "chrome/browser/ui/location_bar/location_bar_override_data.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_chip.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_dashboard.h"
#include "components/contextual_tasks/public/features.h"
#endif

namespace contextual_tasks {

namespace {

// Aborts starting or active Web Speech recognition sessions across all frames
// belonging to `web_contents` (including subframes and inner `WebContents`).
void AbortSpeechRecognitionSessions(content::WebContents* web_contents) {
  if (!content::BrowserThread::IsThreadInitialized(
          content::BrowserThread::IO)) {
    return;
  }
  // Snapshot frame IDs on the UI thread before hopping to the IO thread, where
  // `SpeechRecognitionManager` owns active recognition sessions.
  std::vector<content::GlobalRenderFrameHostId> frame_ids;
  web_contents->ForEachRenderFrameHost(
      [&frame_ids](content::RenderFrameHost* rfh) {
        frame_ids.push_back(rfh->GetGlobalId());
      });
  if (frame_ids.empty()) {
    return;
  }
  content::GetIOThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](std::vector<content::GlobalRenderFrameHostId> ids) {
            if (auto* speech_manager =
                    content::SpeechRecognitionManager::GetInstance()) {
              for (const auto& id : ids) {
                speech_manager->AbortAllSessionsForRenderFrame(id);
              }
            }
          },
          std::move(frame_ids)));
}

// Controls whether `PermissionRequestManager` accepts new permission requests
// on `web_contents` without dismissing a prompt already in progress.
void SetPermissionRequestsSupported(content::WebContents* web_contents,
                                    bool supported) {
  if (auto* prm = permissions::PermissionRequestManager::FromWebContents(
          web_contents)) {
    prm->set_web_contents_supports_permission_requests(supported);
  }
}

#if !BUILDFLAG(IS_ANDROID)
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
#endif

}  // namespace

// Observes `MediaStreamCaptureIndicator` so streams finishing setup after
// deactivation still stop immediately on registered inactive panel
// `WebContents`.
class ContextualTasksPermissionController::CaptureIndicatorObserver
    : public MediaStreamCaptureIndicator::Observer {
 public:
  // `controller` must be non-null and outlive this observer.
  explicit CaptureIndicatorObserver(
      ContextualTasksPermissionController* controller)
      : controller_(CHECK_DEREF(controller)) {
    if (auto* dispatcher = MediaCaptureDevicesDispatcher::GetInstance()) {
      capture_indicator_ = dispatcher->GetMediaStreamCaptureIndicator();
      if (capture_indicator_) {
        observation_.Observe(capture_indicator_.get());
      }
    }
  }
  CaptureIndicatorObserver(const CaptureIndicatorObserver&) = delete;
  CaptureIndicatorObserver& operator=(const CaptureIndicatorObserver&) = delete;
  ~CaptureIndicatorObserver() override = default;

  void StopMediaCapturing(content::WebContents* web_contents) {
    if (capture_indicator_) {
      capture_indicator_->StopMediaCapturing(
          web_contents,
          MediaStreamCaptureIndicator::MediaType::kUserMedia |
              MediaStreamCaptureIndicator::MediaType::kDisplayMedia);
    }
  }

  // MediaStreamCaptureIndicator::Observer:
  void OnIsCapturingVideoChanged(content::WebContents* web_contents,
                                 bool is_capturing_video) override {
    if (is_capturing_video) {
      controller_->HandleCaptureStarted(web_contents);
    }
  }

  void OnIsCapturingAudioChanged(content::WebContents* web_contents,
                                 bool is_capturing_audio) override {
    if (is_capturing_audio) {
      controller_->HandleCaptureStarted(web_contents);
    }
  }

  void OnIsCapturingTabChanged(content::WebContents* web_contents,
                               bool is_capturing_tab) override {
    if (is_capturing_tab) {
      controller_->HandleCaptureStarted(web_contents);
    }
  }

  void OnIsCapturingWindowChanged(content::WebContents* web_contents,
                                  bool is_capturing_window) override {
    if (is_capturing_window) {
      controller_->HandleCaptureStarted(web_contents);
    }
  }

  void OnIsCapturingDisplayChanged(content::WebContents* web_contents,
                                   bool is_capturing_display) override {
    if (is_capturing_display) {
      controller_->HandleCaptureStarted(web_contents);
    }
  }

 private:
  const raw_ref<ContextualTasksPermissionController> controller_;
  scoped_refptr<MediaStreamCaptureIndicator> capture_indicator_;
  base::ScopedObservation<MediaStreamCaptureIndicator,
                          MediaStreamCaptureIndicator::Observer>
      observation_{this};
};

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
  capture_observer_ = std::make_unique<CaptureIndicatorObserver>(this);
}

ContextualTasksPermissionController::~ContextualTasksPermissionController() =
    default;

void ContextualTasksPermissionController::RegisterWebContents(
    content::WebContents* web_contents,
    bool start_inactive) {
  if (!web_contents) {
    return;
  }
  std::erase_if(
      registered_web_contents_,
      [](const base::WeakPtr<content::WebContents>& entry) { return !entry; });
  if (!IsRegisteredWebContents(web_contents)) {
    registered_web_contents_.push_back(web_contents->GetWeakPtr());
  }
#if !BUILDFLAG(IS_ANDROID)
  if (location_bar_) {
    web_contents->RemoveUserData(
        location_bar::LocationBarOverrideData::UserDataKey());
    location_bar::LocationBarOverrideData::CreateForWebContents(
        web_contents, location_bar_.get());
  }
#endif
  // Newly created cached panel `WebContents` start inactive so they cannot
  // trigger permission prompts before becoming visible in the side panel.
  if (start_inactive) {
    if (active_web_contents_.get() == web_contents) {
      active_web_contents_.reset();
    }
    SetPermissionRequestsSupported(web_contents, /*supported=*/false);
  }
}

void ContextualTasksPermissionController::UnregisterWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  std::erase_if(
      registered_web_contents_,
      [web_contents](const base::WeakPtr<content::WebContents>& entry) {
        return !entry || entry.get() == web_contents;
      });
  if (active_web_contents_.get() == web_contents) {
    active_web_contents_.reset();
  }
#if !BUILDFLAG(IS_ANDROID)
  web_contents->RemoveUserData(
      location_bar::LocationBarOverrideData::UserDataKey());
#endif
  // Restore permission request support when a `WebContents` leaves the side
  // panel so detached tabs can prompt normally.
  SetPermissionRequestsSupported(web_contents, /*supported=*/true);

  if (auto* prm =
          permissions::PermissionRequestManager::FromWebContents(web_contents);
      prm && prm_observation_.IsObservingSource(prm)) {
    prm_observation_.Reset();
  }
}

void ContextualTasksPermissionController::SetActiveWebContents(
    content::WebContents* web_contents) {
  // Return early when the active `WebContents` is unchanged so paired
  // `Close()`/`Hide()` and `OnSurfaceStateChanged(kClosed)` calls stay
  // idempotent.
  content::WebContents* prev_active = active_web_contents_.get();
  if (prev_active == web_contents) {
    return;
  }
  if (prev_active) {
    DeactivateWebContents(prev_active);
  }
  active_web_contents_ = web_contents ? web_contents->GetWeakPtr() : nullptr;
  if (web_contents) {
    ActivateWebContents(web_contents);
  }
}

void ContextualTasksPermissionController::DeactivateWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  if (active_web_contents_.get() == web_contents) {
    active_web_contents_.reset();
  }

  // Reject new permission requests while hidden while preserving any
  // already-pending prompt for when the user reopens the panel.
  SetPermissionRequestsSupported(web_contents, /*supported=*/false);

  // Stop active user-media and display capture streams (`kAllScreensMedia` is
  // excluded because `StopMediaCapturing()` rejects it).
  if (capture_observer_) {
    capture_observer_->StopMediaCapturing(web_contents);
  }

  // Clear pending mic grants and post-stop voice submit grace windows so
  // closing the panel revokes implicit submit authorization.
  if (auto* user_data =
          ContextualTasksWebContentsUserData::FromWebContents(web_contents)) {
    user_data->ResetAudioCapture();
  }

  // Abort any starting or active Web Speech recognition sessions across frames.
  AbortSpeechRecognitionSessions(web_contents);
}

bool ContextualTasksPermissionController::IsActiveWebContents(
    const content::WebContents* web_contents) const {
  return web_contents && active_web_contents_.get() == web_contents;
}

// static
bool ContextualTasksPermissionController::IsMediaAccessAllowed(
    BrowserWindowInterface* browser_window,
    content::WebContents* web_contents) {
  if (!browser_window || !web_contents ||
      web_contents->GetVisibility() != content::Visibility::VISIBLE) {
    return false;
  }
  auto* panel_controller = ContextualTasksPanelController::From(browser_window);
  if (!panel_controller || !panel_controller->permission_controller()) {
    return false;
  }
  return panel_controller->permission_controller()->IsActiveWebContents(
      web_contents);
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

void ContextualTasksPermissionController::ActivateWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  SetPermissionRequestsSupported(web_contents, /*supported=*/true);
}

bool ContextualTasksPermissionController::IsRegisteredWebContents(
    const content::WebContents* web_contents) const {
  return web_contents &&
         std::ranges::any_of(
             registered_web_contents_,
             [web_contents](const base::WeakPtr<content::WebContents>& entry) {
               return entry.get() == web_contents;
             });
}

void ContextualTasksPermissionController::HandleCaptureStarted(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  content::WebContents* panel_web_contents =
      web_contents->GetOutermostWebContents();
  if (!IsRegisteredWebContents(panel_web_contents) ||
      active_web_contents_.get() == panel_web_contents) {
    return;
  }
  // `MediaStreamCaptureIndicator` notifies observers inside `AddDevice()`
  // before registering the stream's stop callback, so post deactivation until
  // the current registration finishes.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &ContextualTasksPermissionController::DeactivateIfStillInactive,
          weak_factory_.GetWeakPtr(), panel_web_contents->GetWeakPtr()));
}

void ContextualTasksPermissionController::DeactivateIfStillInactive(
    base::WeakPtr<content::WebContents> web_contents) {
  if (!web_contents || !IsRegisteredWebContents(web_contents.get()) ||
      active_web_contents_.get() == web_contents.get()) {
    return;
  }
  DeactivateWebContents(web_contents.get());
}

}  // namespace contextual_tasks
