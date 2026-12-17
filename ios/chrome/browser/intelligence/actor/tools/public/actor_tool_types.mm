// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"

#import <utility>

#import "base/check.h"
#import "base/check_op.h"
#import "base/notreached.h"
#import "base/strings/stringprintf.h"
#import "components/actor/public/mojom/actor_types.mojom.h"

namespace actor {

ToolExecutionResult::ToolExecutionResult(mojom::ActionResultCode external_code,
                                         InternalToolErrorCode internal_code,
                                         bool requires_page_stabilization,
                                         std::optional<std::string> message)
    : external_code_(external_code),
      internal_code_(internal_code),
      requires_page_stabilization_(requires_page_stabilization),
      message_(std::move(message)) {}

ToolExecutionResult::ToolExecutionResult(mojom::ActionResultCode external_code,
                                         bool requires_page_stabilization,
                                         std::optional<std::string> message)
    : external_code_(external_code),
      internal_code_(std::nullopt),
      requires_page_stabilization_(requires_page_stabilization),
      message_(std::move(message)) {}

ToolExecutionResult::ToolExecutionResult(InternalToolErrorCode internal_code,
                                         bool requires_page_stabilization,
                                         std::optional<std::string> message)
    : internal_code_(internal_code),
      requires_page_stabilization_(requires_page_stabilization),
      message_(std::move(message)) {
  mojom::ActionResultCode external_code =
      mojom::ActionResultCode::kArgumentsInvalid;
  switch (internal_code) {
    case InternalToolErrorCode::kUnsupportedAction:
    case InternalToolErrorCode::kToolDisabledByFeature:
      external_code = mojom::ActionResultCode::kToolUnknown;
      break;
    case InternalToolErrorCode::kExecutionMissingDependencies:
    case InternalToolErrorCode::kCreationMissingRequiredFields:
      external_code = mojom::ActionResultCode::kArgumentsInvalid;
      break;
    case InternalToolErrorCode::kCreationTargetTabNotFound:
    case InternalToolErrorCode::kCreationMissingWebStateList:
    case InternalToolErrorCode::kCreationMissingWebState:
      external_code = mojom::ActionResultCode::kTabWentAway;
      break;
    case InternalToolErrorCode::kJavascriptFeatureGotInvalidResult:
    case InternalToolErrorCode::
        kJavascriptFeatureFailedToCallJavaScriptFunction:
    case InternalToolErrorCode::kJavascriptFeatureFailedInJavaScriptExecution:
      // TODO(crbug.com/505037793): Add a more appropriate ActionResultCode for
      // this case, or Bling-specific errors more generally.
      external_code = mojom::ActionResultCode::kArgumentsInvalid;
      break;
    case InternalToolErrorCode::kActorTargetWebFrameInvalidated:
      external_code = mojom::ActionResultCode::kFrameWentAway;
      break;
    case InternalToolErrorCode::kNavigationInvalidURL:
      external_code = mojom::ActionResultCode::kNavigateInvalidUrl;
      break;
    case InternalToolErrorCode::kNavigationTabNotRealized:
      external_code = mojom::ActionResultCode::kNavigateFailedToStart;
      break;
    case InternalToolErrorCode::kHistoryBackNotPossible:
      external_code = mojom::ActionResultCode::kHistoryNoBackEntries;
      break;
    case InternalToolErrorCode::kHistoryForwardNotPossible:
      external_code = mojom::ActionResultCode::kHistoryNoForwardEntries;
      break;
  }
  external_code_ = external_code;
}

ToolExecutionResult::~ToolExecutionResult() = default;

ToolExecutionResult::ToolExecutionResult(const ToolExecutionResult& other) =
    default;
ToolExecutionResult& ToolExecutionResult::operator=(
    const ToolExecutionResult& other) = default;

ToolExecutionResult::ToolExecutionResult(ToolExecutionResult&& other) = default;
ToolExecutionResult& ToolExecutionResult::operator=(
    ToolExecutionResult&& other) = default;

// static
ToolExecutionResult ToolExecutionResult::Takeover(
    mojom::ActionResultCode fallback_code) {
  CHECK_NE(fallback_code, mojom::ActionResultCode::kOk);
  CHECK_NE(fallback_code, mojom::ActionResultCode::kTaskPaused);
  ToolExecutionResult result(mojom::ActionResultCode::kTaskPaused);
  result.takeover_fallback_code_ = fallback_code;
  return result;
}

ToolExecutionResult ToolExecutionResult::TakeoverFallbackResult() const {
  CHECK(takeover_fallback_code_.has_value());
  return ToolExecutionResult(*takeover_fallback_code_);
}

std::string GetToolExecutionResultMessage(const ToolExecutionResult& result) {
  if (result.message().has_value()) {
    return result.message().value();
  }
  if (result.requests_takeover()) {
    return "Tool requested user takeover.";
  }
  if (result.internal_code()) {
    switch (result.internal_code().value()) {
      case InternalToolErrorCode::kUnsupportedAction:
        return "There isn't a tool to support this action.";
      case InternalToolErrorCode::kToolDisabledByFeature:
        return "Tool is disabled via feature parameter.";
      case InternalToolErrorCode::kExecutionMissingDependencies:
        return "On tool execution, required dependencies were missing.";
      case InternalToolErrorCode::kCreationMissingRequiredFields:
        return "On tool creation, required fields were missing.";
      case InternalToolErrorCode::kCreationTargetTabNotFound:
        return "On tool creation, target tab isn't in any Browser.";
      case InternalToolErrorCode::kCreationMissingWebStateList:
        return "On tool creation, failed to get WebStateList.";
      case InternalToolErrorCode::kCreationMissingWebState:
        return "On tool creation, failed to get WebState.";
      case InternalToolErrorCode::kJavascriptFeatureGotInvalidResult:
        return "The JavaScriptFeature got an unexpected response from the "
               "JavaScript function.";
      case InternalToolErrorCode::
          kJavascriptFeatureFailedToCallJavaScriptFunction:
        return "The JavaScriptFeature::CallJavaScriptFunction call failed.";
      case InternalToolErrorCode::kJavascriptFeatureFailedInJavaScriptExecution:
        return "The JavaScriptFeature failed when executing the JavaScript.";
      case InternalToolErrorCode::kActorTargetWebFrameInvalidated:
        return "The target WebFrame was invalidated before the JavaScript "
               "function could be called.";
      case InternalToolErrorCode::kNavigationInvalidURL:
        return "Navigation failed due to invalid destination URL.";
      case InternalToolErrorCode::kNavigationTabNotRealized:
        return "Navigation failed because the target tab is not realized.";
      case InternalToolErrorCode::kHistoryBackNotPossible:
        return "Cannot go back.";
      case InternalToolErrorCode::kHistoryForwardNotPossible:
        return "Cannot go forward.";
    }
    // This case is only reached if an InternalToolErrorCode is added but not
    // handled here.
    NOTREACHED();
  }
  return base::StringPrintf("Tool resulted in mojom::ActionResultCode[%d]",
                            result.code());
}

// LINT.IfChange(IOSActorUiToolName)
std::optional<std::string> ToolTypeToToolName(ToolType tool) {
  switch (tool) {
    case ToolType::kClick:
      return "ClickTool";
    case ToolType::kType:
      return "TypeTool";
    case ToolType::kScroll:
      return "ScrollTool";
    case ToolType::kSelect:
      return "SelectTool";
    case ToolType::kDragAndRelease:
      return "DragAndReleaseTool";
    case ToolType::kNavigate:
      return "NavigateTool";
    case ToolType::kBack:
      return "HistoryBackTool";
    case ToolType::kForward:
      return "HistoryForwardTool";
    case ToolType::kWait:
    case ToolType::kWaitZeroDuration:
      return "WaitTool";
    case ToolType::kScrollTo:
      return "ScrollToTool";
    case ToolType::kAttemptLogin:
      return "AttemptLoginTool";
    case ToolType::kAttemptFormFilling:
      return "AttemptFormFillingTool";
    case ToolType::kCloseTab:
      return "CloseTabTool";
    case ToolType::kCreateTab:
      return "CreateTabTool";
    case ToolType::kActivateTab:
      return "ActivateTabTool";
    case ToolType::kUnknown:
      return std::nullopt;
  }
  NOTREACHED();
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/ios/histograms.xml:IOSActorUiToolName)

}  // namespace actor
