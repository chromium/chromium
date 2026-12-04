// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/dry_run_tool_request_adapter.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "url/gurl.h"

namespace actor {

namespace {

class DryRunTool : public Tool {
 public:
  DryRunTool(TaskId task_id,
             ToolDelegate& tool_delegate,
             std::unique_ptr<Tool> inner_tool,
             std::string name)
      : Tool(task_id, tool_delegate),
        inner_tool_(std::move(inner_tool)),
        name_(std::move(name)) {
    CHECK(inner_tool_);
  }
  DryRunTool(const DryRunTool&) = delete;
  DryRunTool& operator=(const DryRunTool&) = delete;
  ~DryRunTool() override = default;

  // Tool:
  void Validate(DeprecatedToolCallback callback) override {
    inner_tool_->Validate(std::move(callback));
  }

  mojom::ActionResultPtr TimeOfUseValidation(
      const optimization_guide::proto::AnnotatedPageContent* last_observation)
      override {
    return inner_tool_->TimeOfUseValidation(last_observation);
  }

  void Invoke(ToolResultCallback callback) override {
    PostResponseTask(std::move(callback),
                     ToolResult::FromDeprecatedActionResult(
                         MakeOkResult(/*requires_page_stabilization=*/false)));
  }

  void Cancel() override { inner_tool_->Cancel(); }

  void NotifyPaused() override { inner_tool_->NotifyPaused(); }

  std::string DebugString() const override {
    return absl::StrFormat("DryRunValidate[%s]", name_);
  }

  GURL JournalURL() const override { return inner_tool_->JournalURL(); }

  std::string JournalEvent() const override { return name_; }

  std::unique_ptr<ObservationDelayController> GetObservationDelayer(
      ObservationDelayController::PageStabilityConfig page_stability_config)
      override {
    return nullptr;
  }

  ActorSurfaceHandle GetTargetActorSurface() const override {
    return inner_tool_->GetTargetActorSurface();
  }

  content::RenderFrameHost* GetTargetFrame() const override {
    return inner_tool_->GetTargetFrame();
  }

 private:
  std::unique_ptr<Tool> inner_tool_;
  std::string name_;
};

}  // namespace

DryRunToolRequestAdapter::DryRunToolRequestAdapter(
    std::unique_ptr<ToolRequest> request,
    std::string name)
    : request_(std::move(request)), name_(std::move(name)) {
  CHECK(request_);
}

DryRunToolRequestAdapter::~DryRunToolRequestAdapter() = default;

GURL DryRunToolRequestAdapter::GetURLForJournal() const {
  return request_->GetURLForJournal();
}

ActorSurfaceHandle DryRunToolRequestAdapter::GetActorSurfaceHandle() const {
  return request_->GetActorSurfaceHandle();
}

bool DryRunToolRequestAdapter::ActsOnWebContents() const {
  return request_->ActsOnWebContents();
}

bool DryRunToolRequestAdapter::RequiresUrlCheckInCurrentTab() const {
  return request_->RequiresUrlCheckInCurrentTab();
}

ActorSurfaceHandle DryRunToolRequestAdapter::GetActorSurfaceForValidation()
    const {
  return request_->GetActorSurfaceForValidation();
}

std::string_view DryRunToolRequestAdapter::Name() const {
  return name_;
}

bool DryRunToolRequestAdapter::SkipsSideEffects() const {
  return true;
}

void DryRunToolRequestAdapter::Apply(ToolRequestVisitorFunctor& f) const {
  request_->Apply(f);
}

ToolRequest::CreateToolResult DryRunToolRequestAdapter::CreateTool(
    TaskId task_id,
    ToolDelegate& tool_delegate) const {
  CreateToolResult inner_result = request_->CreateTool(task_id, tool_delegate);
  if (!IsOk(*inner_result.result)) {
    return {/*tool=*/nullptr, std::move(inner_result.result)};
  }
  return {std::make_unique<DryRunTool>(task_id, tool_delegate,
                                       std::move(inner_result.tool), name_),
          MakeOkResult()};
}

}  // namespace actor
