// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/media_control_tool.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/web_contents.h"
#include "services/media_session/public/mojom/media_session.mojom.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"

namespace actor {

namespace {

struct MediaControlNameVisitor {
  std::string_view operator()(const MediaControlTool::PlayMedia&) const {
    return "PlayMedia";
  }
  std::string_view operator()(const MediaControlTool::PauseMedia&) const {
    return "PauseMedia";
  }
  std::string_view operator()(const MediaControlTool::SeekMedia&) const {
    return "SeekMedia";
  }
};

std::string_view MediaControlName(
    const MediaControlTool::MediaControl& media_control) {
  return std::visit(MediaControlNameVisitor{}, media_control);
}

}  // namespace

MediaControlTool::MediaControlTool(TaskId task_id,
                                   ToolDelegate& tool_delegate,
                                   ActorSurface& actor_surface,
                                   MediaControl media_control)
    : Tool(task_id, tool_delegate),
      actor_surface_handle_(actor_surface.GetHandle()),
      media_control_(media_control) {}

MediaControlTool::~MediaControlTool() = default;

void MediaControlTool::Validate(DeprecatedToolCallback callback) {
  PostResponseTask(std::move(callback), MakeOkResult());
}

void MediaControlTool::Invoke(ToolResultCallback callback) {
  ActorSurface* actor_surface = actor_surface_handle_.Get();
  if (!actor_surface) {
    PostResponseTask(
        std::move(callback),
        ToolResult(ToolError(mojom::ActionResultCode::kTabWentAway)));
    return;
  }

  // Get the media session associated with the surface's web contents.
  CHECK(actor_surface->GetWebContents());
  content::MediaSession* media_session =
      content::MediaSession::GetIfExists(actor_surface->GetWebContents());
  if (!media_session) {
    PostResponseTask(
        std::move(callback),
        ToolResult(ToolError(mojom::ActionResultCode::kMediaControlNoMedia)));
    return;
  }

  using SessionState = media_session::mojom::MediaSessionInfo::SessionState;

  // The media session doesn't track muted players (e.g. muted autoplay) or
  // players that haven't started. When inactive, report an error unless the
  // session will still route the action to a page MediaSession handler.
  const SessionState state = media_session->GetMediaSessionInfoSync()->state;
  const bool is_inactive = state == SessionState::kInactive;
  // When `is_inactive`, `MediaSessionInfo::is_controllable is false, so
  // `GetMediaSessionActionsSync()` only contains the page's own handlers.
  auto has_page_action =
      [media_session](media_session::mojom::MediaSessionAction action) {
        return std::ranges::contains(
            media_session->GetMediaSessionActionsSync(), action);
      };
  auto make_no_media_error = []() {
    return ToolError(mojom::ActionResultCode::kMediaControlNoMedia,
                     "No controllable media player found. The media may be "
                     "muted or not started yet.");
  };

  // Invoke the appropriate media control action.
  std::optional<ToolError> error = std::visit(
      absl::Overload(
          [media_session, state, is_inactive, &has_page_action,
           &make_no_media_error](
              const PlayMedia& arg) -> std::optional<ToolError> {
            if (is_inactive &&
                (arg.suspend_type != content::MediaSession::SuspendType::kUI ||
                 !has_page_action(
                     media_session::mojom::MediaSessionAction::kPlay))) {
              return make_no_media_error();
            }
            media_session->Resume(arg.suspend_type);
            // Detect when a `kSystem` resume was a no-op:
            // `MediaSessionImpl::Resume(kSystem)` only resumes media that was
            // suspended by `kSystem`, and synchronously transitions session
            // state from `kSuspended` to `kActive` when it does. If the media
            // was paused by the page (`kContent`) or user (`kUI`),
            // `Resume(kSystem)` returns early and leaves the session
            // `kSuspended`.
            //
            // This check must be limited to `kSystem`; `Resume(kUI)` on a page
            // with a registered 'play' handler routes asynchronously to the
            // page without updating session state first, so staying
            // `kSuspended` immediately after `Resume(kUI)` does not mean it
            // failed.
            if (arg.suspend_type ==
                    content::MediaSession::SuspendType::kSystem &&
                state == SessionState::kSuspended &&
                media_session->GetMediaSessionInfoSync()->state ==
                    SessionState::kSuspended) {
              return ToolError(
                  mojom::ActionResultCode::kMediaControlCannotResume,
                  "Cannot resume media that was paused by the page or user.");
            }
            return std::nullopt;
          },
          [media_session, is_inactive, &make_no_media_error](
              const PauseMedia& arg) -> std::optional<ToolError> {
            // `MediaSessionImpl::Suspend()` returns early when not active
            // before checking page pause handlers, so an inactive session
            // never routes a pause.
            if (is_inactive) {
              return make_no_media_error();
            }
            media_session->Suspend(arg.suspend_type);
            return std::nullopt;
          },
          [media_session, is_inactive, &has_page_action, &make_no_media_error](
              const SeekMedia& arg) -> std::optional<ToolError> {
            auto media_position = media_session->GetMediaSessionPosition();
            bool no_seek_available_on_session =
                is_inactive &&
                !has_page_action(
                    media_session::mojom::MediaSessionAction::kSeekTo);
            if (!media_position || no_seek_available_on_session) {
              return make_no_media_error();
            }
            if (arg.seek_time < base::Seconds(0) ||
                arg.seek_time > media_position->duration()) {
              return ToolError(
                  mojom::ActionResultCode::kMediaSeekToTimeOutOfBounds,
                  "Invalid time sought on media.");
            }
            media_session->SeekTo(arg.seek_time);
            return std::nullopt;
          }),
      media_control_);

  if (error) {
    PostResponseTask(std::move(callback), ToolResult(std::move(*error)));
    return;
  }

  // Post a task to run the callback with a success result.
  PostResponseTask(std::move(callback), ToolResult::Success());
}

std::string MediaControlTool::DebugString() const {
  return absl::StrFormat("MediaControlTool[%s]",
                         MediaControlName(media_control_));
}

std::string MediaControlTool::JournalEvent() const {
  return std::string(MediaControlName(media_control_));
}

std::unique_ptr<ObservationDelayController>
MediaControlTool::GetObservationDelayer(
    ObservationDelayController::PageStabilityConfig page_stability_config) {
  ActorSurface* actor_surface = actor_surface_handle_.Get();
  if (!actor_surface) {
    return nullptr;
  }
  return std::make_unique<ObservationDelayController>(
      *actor_surface->GetWebContents()->GetPrimaryMainFrame(), task_id(),
      journal(), page_stability_config);
}

ActorSurfaceHandle MediaControlTool::GetTargetActorSurface() const {
  return actor_surface_handle_;
}

}  // namespace actor
