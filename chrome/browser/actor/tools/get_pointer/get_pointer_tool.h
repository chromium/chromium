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
#include "base/timer/timer.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_request.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_context_capturer.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "components/actor/core/actor_surface_handle.h"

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

// Tells what the user pointed at in a tab. If the request has a snapshot
// source and it has snapshots made as the user spoke, the tool answers from
// those. Otherwise it captures the tab's page and answers with what
// `BuildGetPointerResult()` makes of it.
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
                 base::TimeDelta capture_timeout,
                 PointerSnapshotSource snapshot_source);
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
  // Answers the call from `snapshots`, which the snapshot source gave, or by
  // capturing the page if there are none. Does nothing if the wait for the
  // source is over.
  void OnSnapshotsFetched(
      std::optional<std::vector<PointerSnapshot>> snapshots);
  // Fails the call: the snapshot source did not answer.
  void OnSnapshotWaitTimedOut();
  // Captures the page, giving up after `timeout`, and answers `callback` from
  // the capture.
  void CapturePage(base::TimeDelta timeout, ToolResultCallback callback);
  void OnCaptured(base::ElapsedTimer capture_timer,
                  ToolResultCallback callback,
                  PointerContextCapturer::Result context);
  void OnResultBuilt(ToolResultCallback callback, ToolResult result);

  const ActorSurfaceHandle actor_surface_handle_;
  const base::WeakPtr<content::Page> target_page_;
  const std::vector<PointerLocation> locations_;
  const GetPointerResultOptions options_;
  const base::TimeDelta capture_timeout_;
  const PointerSnapshotSource snapshot_source_;
  // Set while the tool waits for `snapshot_source_` to answer.
  ToolResultCallback snapshot_wait_callback_;
  base::TimeTicks snapshot_wait_start_;
  base::OneShotTimer snapshot_wait_timer_;
  // Set once the tool captures the page.
  std::optional<PointerContextCapturer> capturer_;
  base::WeakPtrFactory<GetPointerTool> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_GET_POINTER_TOOL_H_
