// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "chrome/browser/actor/actor_surface.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_result_builder.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_context.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

namespace actor {

GetPointerTool::GetPointerTool(TaskId task_id,
                               ToolDelegate& tool_delegate,
                               ActorSurface& actor_surface,
                               base::WeakPtr<content::Page> target_page,
                               std::vector<PointerLocation> locations,
                               GetPointerResultOptions options,
                               base::TimeDelta capture_timeout)
    : Tool(task_id, tool_delegate),
      actor_surface_handle_(actor_surface.GetHandle()),
      target_page_(std::move(target_page)),
      locations_(std::move(locations)),
      options_(options),
      capturer_(capture_timeout) {}

GetPointerTool::~GetPointerTool() = default;

void GetPointerTool::Validate(DeprecatedToolCallback callback) {
  // The page is checked at the time of use, just before `Invoke()`.
  PostResponseTask(std::move(callback),
                   base::FeatureList::IsEnabled(kActorGetPointerTool)
                       ? MakeOkResult()
                       : MakeResult(mojom::ActionResultCode::kNotImplemented,
                                    /*requires_page_stabilization=*/false,
                                    "The get_pointer tool is not enabled."));
}

mojom::ActionResultPtr GetPointerTool::TimeOfUseValidation(
    const optimization_guide::proto::AnnotatedPageContent* last_observation) {
  const std::optional<mojom::ActionResultCode> error = CheckTargetPage();
  return error ? MakeResult(*error) : MakeOkResult();
}

void GetPointerTool::Invoke(ToolResultCallback callback) {
  // The tab was found to be there just before this was called.
  capturer_.Capture(actor_surface_handle_.Get()->GetWebContents(),
                    base::BindOnce(&GetPointerTool::OnCaptured,
                                   weak_ptr_factory_.GetWeakPtr(),
                                   base::ElapsedTimer(), std::move(callback)));
}

std::optional<mojom::ActionResultCode> GetPointerTool::CheckTargetPage() const {
  ActorSurface* actor_surface = actor_surface_handle_.Get();
  if (!actor_surface || !actor_surface->GetWebContents()) {
    return mojom::ActionResultCode::kTabWentAway;
  }
  content::WebContents* web_contents = actor_surface->GetWebContents();
  if (web_contents->IsCrashed()) {
    return mojom::ActionResultCode::kRendererCrashed;
  }
  if (!target_page_ || &*target_page_ != &web_contents->GetPrimaryPage()) {
    return mojom::ActionResultCode::kScreenshotCapturePageChanged;
  }
  return std::nullopt;
}

void GetPointerTool::OnCaptured(base::ElapsedTimer capture_timer,
                                ToolResultCallback callback,
                                PointerContextCapturer::Result context) {
  if (!context.has_value()) {
    PostResponseTask(std::move(callback),
                     ToolResult::Error(std::move(context).error()));
    return;
  }
  base::UmaHistogramTimes(kGetPointerCaptureLatencyHistogram,
                          capture_timer.Elapsed());
  // Making the image is CPU-bound, so not for this thread; someone may be
  // waiting on the answer, so not to be put off either.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_BLOCKING},
      base::BindOnce(&BuildGetPointerResult, std::move(context).value(),
                     locations_, options_),
      base::BindOnce(&GetPointerTool::OnResultBuilt,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void GetPointerTool::OnResultBuilt(ToolResultCallback callback,
                                   ToolResult result) {
  // The tab may have crashed or gone to another page since the capture.
  if (std::optional<mojom::ActionResultCode> error = CheckTargetPage()) {
    result = ToolResult::Error(ToolError(*error));
  } else if (result.Ok()) {
    result.deprecated_action_result()->requires_page_stabilization = false;
    if (std::optional<ToolResultImage> image = result.data()->GetImage()) {
      base::UmaHistogramCounts1M(kGetPointerImageBytesHistogram,
                                 image->data.size());
    }
  }
  std::move(callback).Run(std::move(result));
}

std::string GetPointerTool::DebugString() const {
  return "GetPointerTool";
}

std::string GetPointerTool::JournalEvent() const {
  return "GetPointer";
}

GURL GetPointerTool::JournalURL() const {
  ActorSurface* actor_surface = actor_surface_handle_.Get();
  if (actor_surface && actor_surface->GetWebContents()) {
    return actor_surface->GetWebContents()->GetLastCommittedURL();
  }
  return GURL();
}

std::unique_ptr<ObservationDelayController>
GetPointerTool::GetObservationDelayer(
    ObservationDelayController::PageStabilityConfig page_stability_config) {
  return nullptr;
}

ActorSurfaceHandle GetPointerTool::GetTargetActorSurface() const {
  return actor_surface_handle_;
}

}  // namespace actor
