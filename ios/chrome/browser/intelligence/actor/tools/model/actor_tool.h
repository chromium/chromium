// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_ACTOR_TOOL_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_ACTOR_TOOL_H_

#import <string>

#import "base/functional/callback_forward.h"
#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"

namespace optimization_guide::proto {
class AnnotatedPageContent;
}  // namespace optimization_guide::proto

namespace web {
class WebState;
class WebFrame;
}  // namespace web

namespace actor {

// Abstract base class for all actor tools.
class ActorTool {
 public:
  virtual ~ActorTool() = default;

  // Validates the tool before execution.
  virtual void Validate(ToolExecutionCallback callback) = 0;

  // Validates that the target page state at time of use still matches
  // `last_observation`. Runs `callback` with `ToolExecutionResult::Ok()` if
  // valid; subclasses should run `callback` as their last step because a
  // synchronous `Ok()` enters `Execute()` before this returns.
  virtual void TimeOfUseValidation(
      const optimization_guide::proto::AnnotatedPageContent* last_observation,
      ToolExecutionCallback callback);

  // Executes the tool.
  virtual void Execute(ToolExecutionCallback callback) = 0;

  // Cancels the tool execution.
  virtual void Cancel();

  // Returns the target WebState for this tool, if any.
  virtual base::WeakPtr<web::WebState> GetTargetWebState() const = 0;

  // Returns the target WebFrame for this tool, if any.
  virtual base::WeakPtr<web::WebFrame> GetTargetWebFrame() const;

  // Returns the type of this tool.
  virtual ToolType GetToolType() const = 0;

  // Returns a human-readable description of the tool and its arguments for
  // debugging and trace logging.
  virtual std::string DebugString() const = 0;

  // Called when the owning task enters `kWaitingOnUser` while this tool is
  // invoking. Subclasses with internal timeouts should pause their timers.
  virtual void NotifyPaused();

  // Called when the owning task resumes from `kWaitingOnUser` while this tool
  // is invoking. Subclasses should resume any paused timers.
  virtual void NotifyResumed();
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_ACTOR_TOOL_H_
