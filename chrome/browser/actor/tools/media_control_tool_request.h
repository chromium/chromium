// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_MEDIA_CONTROL_TOOL_REQUEST_H_
#define CHROME_BROWSER_ACTOR_TOOLS_MEDIA_CONTROL_TOOL_REQUEST_H_

#include <optional>
#include <string_view>

#include "base/time/time.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "components/actor/core/actor_surface_handle.h"
#include "content/public/browser/media_session.h"

namespace actor {
class ToolRequestVisitorFunctor;

// Starts or resumes media playback in a specific tab.
class PlayMediaToolRequest : public TabToolRequest {
 public:
  static constexpr char kName[] = "PlayMedia";
  // Canonical model-facing name exposed in LLM prompt schemas and indexed by
  // `ToolRegistry` for lookup and routing via `GetToolDefinition()`.
  static constexpr std::string_view kModelFacingName = "play_video";

  // `suspend_type` controls the origin passed to `MediaSession::Resume()`:
  // `kSystem` only resumes media paused by the system, whereas `kUI` acts like
  // user/global media controls, resuming media paused by the page as well and
  // routing to the page's MediaSession play handler if registered. Only
  // `kSystem` and `kUI` are supported; passing `kContent` causes `CreateTool()`
  // to fail with `kArgumentsInvalid`.
  explicit PlayMediaToolRequest(
      ActorSurfaceHandle actor_surface_handle,
      content::MediaSession::SuspendType suspend_type =
          content::MediaSession::SuspendType::kSystem);
  ~PlayMediaToolRequest() override;

  // Returns the `ToolId::kPlayVideo` tool schema definition.
  static std::optional<ToolDefinition> GetToolDefinition();

  // TabToolRequest:
  CreateToolResult CreateTool(TaskId task_id,
                              ToolDelegate& tool_delegate) const override;
  void Apply(ToolRequestVisitorFunctor& f) const override;
  std::string_view Name() const override;

 private:
  content::MediaSession::SuspendType suspend_type_;
};

// Pauses media playback in a specific tab.
class PauseMediaToolRequest : public TabToolRequest {
 public:
  static constexpr char kName[] = "PauseMedia";
  // Canonical model-facing name exposed in LLM prompt schemas and indexed by
  // `ToolRegistry` for lookup and routing via `GetToolDefinition()`.
  static constexpr std::string_view kModelFacingName = "pause_video";

  // `suspend_type` controls the origin passed to `MediaSession::Suspend()`:
  // `kSystem` suspends as a system interruption (allowing a later `kSystem`
  // resume), whereas `kUI` acts like user/global media controls (also routing
  // to the page's MediaSession pause handler if registered). Only `kSystem` and
  // `kUI` are supported; passing `kContent` causes `CreateTool()` to fail with
  // `kArgumentsInvalid`.
  explicit PauseMediaToolRequest(
      ActorSurfaceHandle actor_surface_handle,
      content::MediaSession::SuspendType suspend_type =
          content::MediaSession::SuspendType::kSystem);
  ~PauseMediaToolRequest() override;

  // Returns the `ToolId::kPauseVideo` tool schema definition.
  static std::optional<ToolDefinition> GetToolDefinition();

  // TabToolRequest:
  CreateToolResult CreateTool(TaskId task_id,
                              ToolDelegate& tool_delegate) const override;
  void Apply(ToolRequestVisitorFunctor& f) const override;
  std::string_view Name() const override;

 private:
  content::MediaSession::SuspendType suspend_type_;
};

// Seeks to a specific time in the media in a specific tab.
class SeekMediaToolRequest : public TabToolRequest {
 public:
  static constexpr char kName[] = "SeekMedia";
  // Canonical model-facing name exposed in LLM prompt schemas and indexed by
  // `ToolRegistry` for lookup and routing via `GetToolDefinition()`.
  static constexpr std::string_view kModelFacingName = "seek_to_timestamp";
  // JSON argument key for the target timecode parameter.
  static constexpr std::string_view kTimecodeParam = "timecode";

  // Parses a timecode of the form "S", "M:SS" or "H:MM:SS" (e.g. "30", "1:45",
  // "1:02:15"). Returns std::nullopt if `timecode` is malformed.
  static std::optional<base::TimeDelta> FromTimecode(std::string_view timecode);

  SeekMediaToolRequest(ActorSurfaceHandle actor_surface_handle,
                       base::TimeDelta seek_time);
  ~SeekMediaToolRequest() override;

  // Returns the `ToolId::kSeekToTimestamp` tool schema definition.
  static std::optional<ToolDefinition> GetToolDefinition();

  // TabToolRequest:
  CreateToolResult CreateTool(TaskId task_id,
                              ToolDelegate& tool_delegate) const override;
  void Apply(ToolRequestVisitorFunctor& f) const override;
  std::string_view Name() const override;

 private:
  base::TimeDelta seek_time_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_MEDIA_CONTROL_TOOL_REQUEST_H_
