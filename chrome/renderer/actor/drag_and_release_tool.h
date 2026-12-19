// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_RENDERER_ACTOR_DRAG_AND_RELEASE_TOOL_H_
#define CHROME_RENDERER_ACTOR_DRAG_AND_RELEASE_TOOL_H_

#include <cstdint>

#include "base/memory/raw_ref.h"
#include "base/types/expected.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/renderer/actor/tool_base.h"
#include "components/actor/core/task_id.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/page/drag_operation.h"
#include "third_party/blink/public/platform/web_drag_data.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom-shared.h"

namespace blink {
class WebFrameWidget;
class WebWidget;
}  // namespace blink

namespace content {
class RenderFrame;
}  // namespace content

namespace gfx {
class PointF;
}  // namespace gfx

namespace actor {

// A tool that can be invoked to perform a drag and release over a target.
class DragAndReleaseTool : public ToolBase {
 public:
  DragAndReleaseTool(content::RenderFrame& frame,
                     TaskId task_id,
                     Journal& journal,
                     mojom::DragAndReleaseActionPtr action,
                     mojom::ToolTargetPtr target,
                     mojom::ObservedToolTargetPtr observed_target);

  ~DragAndReleaseTool() override;

  // actor::ToolBase
  ValidationResult Validate() override;
  void Execute(ToolFinishedCallback callback) override;
  void Cancel() override;
  std::string DebugString() const override;

 private:
  struct DragParams {
    ResolvedTarget from;
    ResolvedTarget to;
  };

  struct Html5DragState {
    blink::WebDragData drag_data;
    blink::DragOperationsMask operations_allowed = blink::kDragOperationNone;
    ui::mojom::DragOperation last_operation = ui::mojom::DragOperation::kNone;
  };

  blink::WebFrameWidget* GetFrameWidget() const;
  void OnDragStarted(const blink::WebDragData& drag_data,
                     blink::DragOperationsMask operations_allowed);
  void OnDragOperationUpdated(ui::mojom::DragOperation operation,
                              bool document_is_handling_drag);

  void ProcessDrag(ResolvedTarget from,
                   ResolvedTarget to,
                   ToolFinishedCallback callback);
  void ProcessRelease(ResolvedTarget to, ToolFinishedCallback callback);

  bool InjectMouseEvent(blink::WebWidget& widget,
                        gfx::PointF& position_in_widget,
                        blink::WebInputEvent::Type type,
                        blink::WebMouseEvent::Button button);

  mojom::DragAndReleaseActionPtr action_;
  scoped_refptr<base::SequencedTaskRunner> task_runner_;
  std::optional<DragParams> validated_drag_params_;
  std::optional<Html5DragState> html5_drag_state_;
  base::WeakPtrFactory<DragAndReleaseTool> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_RENDERER_ACTOR_DRAG_AND_RELEASE_TOOL_H_
