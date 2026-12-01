// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_GET_POINTER_TOOL_H_
#define CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_GET_POINTER_TOOL_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_surface_handle.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_result_builder.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_context_capturer.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"

class GURL;

namespace base {
class ElapsedTimer;
}  // namespace base

namespace content {
class Page;
}  // namespace content

namespace actor {

class ActorSurface;

// The histograms that `GetPointerTool` records.
inline constexpr char kGetPointerCaptureLatencyHistogram[] =
    "Actor.Tools.GetPointer.CaptureLatency";
inline constexpr char kGetPointerImageBytesHistogram[] =
    "Actor.Tools.GetPointer.ImageBytes";

// Tells what the user pointed at in a tab: captures the tab's page and answers
// with what `BuildGetPointerResult()` makes of it.
class GetPointerTool : public Tool {
 public:
  // `target_page` is the page that the user pointed at. See
  // `GetPointerToolRequest` for the other arguments.
  GetPointerTool(TaskId task_id,
                 ToolDelegate& tool_delegate,
                 ActorSurface& actor_surface,
                 base::WeakPtr<content::Page> target_page,
                 std::vector<PointerLocation> locations,
                 GetPointerResultOptions options,
                 base::TimeDelta capture_timeout);
  ~GetPointerTool() override;

  // Tool:
  void Validate(DeprecatedToolCallback callback) override;
  mojom::ActionResultPtr TimeOfUseValidation(
      const optimization_guide::proto::AnnotatedPageContent* last_observation)
      override;
  void Invoke(ToolResultCallback callback) override;
  std::string DebugString() const override;
  std::string JournalEvent() const override;
  GURL JournalURL() const override;
  std::unique_ptr<ObservationDelayController> GetObservationDelayer(
      ObservationDelayController::PageStabilityConfig page_stability_config)
      override;
  ActorSurfaceHandle GetTargetActorSurface() const override;

 private:
  // Returns the error to fail with if the tab cannot be captured or no longer
  // shows `target_page_`.
  std::optional<mojom::ActionResultCode> CheckTargetPage() const;

  void OnCaptured(base::ElapsedTimer capture_timer,
                  ToolResultCallback callback,
                  PointerContextCapturer::Result context);
  void OnResultBuilt(ToolResultCallback callback, ToolResult result);

  const ActorSurfaceHandle actor_surface_handle_;
  const base::WeakPtr<content::Page> target_page_;
  const std::vector<PointerLocation> locations_;
  const GetPointerResultOptions options_;
  PointerContextCapturer capturer_;
  base::WeakPtrFactory<GetPointerTool> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_GET_POINTER_TOOL_H_
