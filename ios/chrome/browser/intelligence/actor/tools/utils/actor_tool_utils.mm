// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/tools/utils/actor_tool_utils.h"

#import <optional>

#import "base/notreached.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state.h"

namespace actor {

using optimization_guide::proto::Action;

std::optional<std::string> ToolTypeToToolDisplayString(ToolType tool) {
  switch (tool) {
    case ToolType::kClick:
      return "Clicking";
    case ToolType::kType:
      return "Typing";
    case ToolType::kScroll:
      return "Scrolling";
    case ToolType::kSelect:
      return "Selecting";
    case ToolType::kDragAndRelease:
      return "Dragging";
    case ToolType::kNavigate:
      return "Navigating";
    case ToolType::kBack:
      return "Rewinding history";
    case ToolType::kForward:
      return "Forwarding history";
    case ToolType::kWait:
    case ToolType::kWaitZeroDuration:
      return "Waiting";
    case ToolType::kScrollTo:
      return "Scrolling";
    case ToolType::kAttemptLogin:
      return "Attempting login";
    case ToolType::kAttemptFormFilling:
      return "Attempting form filling";
    case ToolType::kCloseTab:
      return "Closing tab";
    case ToolType::kCreateTab:
      return "Creating tab";
    case ToolType::kActivateTab:
      return "Activating tab";
    case ToolType::kUnknown:
      return std::nullopt;
  }
  NOTREACHED();
}

std::optional<std::string> ActorActionCaseToToolName(Action::ActionCase tool) {
  switch (tool) {
    case Action::kClick:
      return ToolTypeToToolName(ToolType::kClick);
    case Action::kType:
      return ToolTypeToToolName(ToolType::kType);
    case Action::kScroll:
      return ToolTypeToToolName(ToolType::kScroll);
    case Action::kDragAndRelease:
      return ToolTypeToToolName(ToolType::kDragAndRelease);
    case Action::kSelect:
      return ToolTypeToToolName(ToolType::kSelect);
    case Action::kNavigate:
      return ToolTypeToToolName(ToolType::kNavigate);
    case Action::kBack:
      return ToolTypeToToolName(ToolType::kBack);
    case Action::kForward:
      return ToolTypeToToolName(ToolType::kForward);
    case Action::kWait:
      return ToolTypeToToolName(ToolType::kWait);
    case Action::kCreateTab:
      return ToolTypeToToolName(ToolType::kCreateTab);
    case Action::kCloseTab:
      return ToolTypeToToolName(ToolType::kCloseTab);
    case Action::kActivateTab:
      return ToolTypeToToolName(ToolType::kActivateTab);
    case Action::kAttemptLogin:
      return ToolTypeToToolName(ToolType::kAttemptLogin);
    case Action::kScrollTo:
      return ToolTypeToToolName(ToolType::kScrollTo);
    case Action::kAttemptFormFilling:
      return ToolTypeToToolName(ToolType::kAttemptFormFilling);
    case Action::ACTION_NOT_SET:
    default:
      return std::nullopt;
  }
}

web::WebFramesManager* FindFramesManagerForFrame(web::WebState* web_state,
                                                 web::WebFrame* target_frame) {
  if (!web_state || !target_frame) {
    return nullptr;
  }
  const std::string frame_id = target_frame->GetFrameId();
  web::WebFramesManager* isolated_manager =
      web_state->GetWebFramesManager(web::ContentWorld::kIsolatedWorld);
  if (isolated_manager &&
      isolated_manager->GetFrameWithId(frame_id) == target_frame) {
    return isolated_manager;
  }
  web::WebFramesManager* page_manager =
      web_state->GetPageWorldWebFramesManager();
  if (page_manager && page_manager->GetFrameWithId(frame_id) == target_frame) {
    return page_manager;
  }
  return nullptr;
}

}  // namespace actor
