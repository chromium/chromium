// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/page_tool.h"

#include <optional>
#include <variant>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_tab_data.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/aggregated_journal_render_frame_binder.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/page_target_util.h"
#include "chrome/browser/actor/tools/page_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/common/actor.mojom-forward.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor/actor_constants.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/message.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/dip_util.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"

namespace actor {

using ::content::GlobalRenderFrameHostId;
using ::content::RenderFrameHost;
using ::content::RenderWidgetHost;
using ::content::WebContents;
using ::content::WebContentsObserver;
using ::optimization_guide::DocumentIdentifierUserData;
using optimization_guide::TargetNodeInfo;
using optimization_guide::proto::AnnotatedPageContent;
using ::tabs::TabHandle;

namespace {

mojom::ActionResultPtr ValidateTargetInLastApc(
    const PageToolRequest& request,
    WebContents& web_contents,
    base::optional_ref<const TargetNodeInfo> observed_target_node_info) {
  if (!request.RequiresTargetInLastApc()) {
    return nullptr;
  }

  const DomNode* node = std::get_if<DomNode>(&request.GetTarget());
  if (!node || node->node_id == kRootElementDomNodeId) {
    // APC identifies targets by DOM node id. Coordinates and the root sentinel
    // cannot name a target in the saved snapshot.
    return MakeResult(mojom::ActionResultCode::kArgumentsInvalid,
                      /*requires_page_stabilization=*/false,
                      "This action requires a non-root DOM node target.");
  }

  if (!request.IsSubframeTargetingAllowed() &&
      node->document_identifier !=
          DocumentIdentifierUserData::GetOrCreateForCurrentDocument(
              web_contents.GetPrimaryMainFrame())
              ->serialized_token()) {
    // Reject actions that only support main-frame targets.
    return MakeResult(
        mojom::ActionResultCode::kArgumentsInvalid,
        /*requires_page_stabilization=*/false,
        "This action is only supported for main-frame DOM node targets.");
  }

  if (!observed_target_node_info) {
    // Reject targets that were not in the action generator's last APC.
    // TODO(aleventhal): Add kTargetNotFoundInLastApcSnapshot to distinguish
    // this case from a node that no longer exists in the live DOM.
    return MakeResult(mojom::ActionResultCode::kInvalidDomNodeId,
                      /*requires_page_stabilization=*/false,
                      "The target was not found in the last APC snapshot.");
  }

  return nullptr;
}

// Helper function to create ObservedToolTarget mojom struct from
// TargetNodeInfo struct. Returns nullptr if `observed_target_node_info` is not
// present, or std::nullopt if observed geometry cannot be transformed into
// `target_frame`'s view coordinate space.
std::optional<mojom::ObservedToolTargetPtr> ToMojoObservedToolTarget(
    base::optional_ref<const optimization_guide::TargetNodeInfo>
        observed_target_node_info,
    RenderFrameHost& target_frame) {
  if (!observed_target_node_info) {
    return nullptr;
  }
  mojom::ObservedToolTargetPtr observed_target =
      mojom::ObservedToolTarget::New();
  observed_target->node_attribute =
      blink::mojom::AIPageContentAttributes::New();
  const auto& content_attributes =
      observed_target_node_info->node->content_attributes();
  if (content_attributes.has_common_ancestor_dom_node_id()) {
    observed_target->node_attribute->dom_node_id =
        content_attributes.common_ancestor_dom_node_id();
  }
  if (content_attributes.has_geometry()) {
    content::RenderWidgetHostView* view = target_frame.GetView();
    if (!view) {
      return std::nullopt;
    }
    const float dsf = view->GetDeviceScaleFactor();
    CHECK_GT(dsf, 0.0f);
    // Transform to frame's widget coordinate space.
    // `content_attributes.geometry()` is in physical pixels, while
    // `TryTransformRootPointToViewCoordSpace` operates in DIPs.
    auto transform_box = [view,
                          dsf](const auto& box) -> std::optional<gfx::Rect> {
      const gfx::PointF root_origin_in_dips =
          gfx::ConvertPointToDips(gfx::Point(box.x(), box.y()), dsf);
      std::optional<gfx::PointF> view_origin_in_dips =
          view->TryTransformRootPointToViewCoordSpace(root_origin_in_dips);
      if (!view_origin_in_dips.has_value()) {
        return std::nullopt;
      }
      const gfx::Point view_origin_in_pixels = gfx::ToRoundedPoint(
          gfx::ConvertPointToPixels(*view_origin_in_dips, dsf));
      return gfx::Rect(view_origin_in_pixels, {box.width(), box.height()});
    };
    const auto& geometry = content_attributes.geometry();
    std::optional<gfx::Rect> outer_box =
        transform_box(geometry.outer_bounding_box());
    std::optional<gfx::Rect> visible_box =
        transform_box(geometry.visible_bounding_box());
    if (!outer_box.has_value() || !visible_box.has_value()) {
      return std::nullopt;
    }
    observed_target->node_attribute->geometry =
        blink::mojom::AIPageContentGeometry::New();
    observed_target->node_attribute->geometry->outer_bounding_box = *outer_box;
    observed_target->node_attribute->geometry->visible_bounding_box =
        *visible_box;
  }
  return observed_target;
}

}  // namespace

// Observer to track if the a given RenderFrameHost is changed.
class RenderFrameChangeObserver : public WebContentsObserver {
 public:
  RenderFrameChangeObserver(RenderFrameHost& rfh,
                            base::OnceClosure on_frame_navigated_callback,
                            base::OnceClosure on_frame_process_gone_callback)
      : WebContentsObserver(WebContents::FromRenderFrameHost(&rfh)),
        rfh_id_(rfh.GetGlobalId()),
        on_frame_navigated_callback_(std::move(on_frame_navigated_callback)),
        on_frame_process_gone_callback_(
            std::move(on_frame_process_gone_callback)) {}

  // `WebContentsObserver`:
  void RenderFrameHostChanged(RenderFrameHost* old_host,
                              RenderFrameHost* /*new_host*/) override {
    if (old_host && old_host->GetGlobalId() == rfh_id_) {
      Notify(on_frame_navigated_callback_);
    }
  }
  void RenderFrameHostStateChanged(
      RenderFrameHost* rfh,
      RenderFrameHost::LifecycleState /*old_state*/,
      RenderFrameHost::LifecycleState new_state) override {
    if (rfh->GetGlobalId() != rfh_id_ ||
        new_state == RenderFrameHost::LifecycleState::kActive) {
      return;
    }
    if (new_state == RenderFrameHost::LifecycleState::kInBackForwardCache) {
      Notify(on_frame_navigated_callback_);
    } else {
      Notify(on_frame_process_gone_callback_);
    }
  }
  void RenderFrameDeleted(RenderFrameHost* rfh) override {
    // The scoped frame has exited. It is not safe to continue the task.
    // TODO(crbug.com/423932492): Ideally the task could continue and the model
    // should be able to refresh the page. Currently the model is not aware of
    // the crashed frame because the screenshot does not include the sad tab
    // WebUI.
    if (rfh->GetGlobalId() == rfh_id_) {
      Notify(on_frame_process_gone_callback_);
    }
  }
  void WebContentsDestroyed() override {
    Notify(on_frame_process_gone_callback_);
  }

 private:
  void Notify(base::OnceClosure& callback) {
    if (!callback) {
      return;
    }
    Observe(nullptr);
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(callback));
  }

  const GlobalRenderFrameHostId rfh_id_;
  base::OnceClosure on_frame_navigated_callback_;
  base::OnceClosure on_frame_process_gone_callback_;
};

PageTool::PageTool(TaskId task_id,
                   ToolDelegate& tool_delegate,
                   const PageToolRequest& request)
    : Tool(task_id, tool_delegate),
      request_(request.Clone()),
      actor_surface_handle_(request.GetActorSurfaceHandle()) {}

PageTool::~PageTool() = default;

void PageTool::Validate(DeprecatedToolCallback callback) {
  CHECK(!pending_callback_);
  bool validation_supported =
      base::FeatureList::IsEnabled(
          features::kGlicActorSplitValidateAndExecute) &&
      base::FeatureList::IsEnabled(features::kGlicActorUiMagicCursor);
  bool scanning_enabled = base::FeatureList::IsEnabled(
      enterprise_connectors::kGlicBulkDataEntrySupport);

  if (!validation_supported && !scanning_enabled) {
    // No browser-side validation yet.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), MakeOkResult()));
    return;
  }

  RenderFrameHost* frame =
      FindTargetLocalRootFrame(actor_surface_handle_, request_->GetTarget());
  if (!frame || !frame->IsRenderFrameLive()) {
    mojom::ActionResultCode result_code =
        MaybeGetErrorCodeForActorSurface(actor_surface_handle_.Get())
            .value_or(mojom::ActionResultCode::kFrameWentAway);
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), MakeResult(result_code)));
    return;
  }

  const optimization_guide::proto::AnnotatedPageContent* last_observation =
      nullptr;
  if (auto* tab_data = ActorTabData::From(actor_surface_handle_)) {
    last_observation = tab_data->GetLastObservedPageContent();
  }

  mojom::ToolInvocationPtr invocation;
  if (validation_supported) {
    base::expected<RenderFrameHost*, mojom::ActionResultPtr> target_frame =
        ComputeObservedTargetAndValidateFrame(last_observation, frame);

    if (!target_frame.has_value()) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(std::move(callback), std::move(target_frame).error()));
      return;
    }

    invocation = CreateToolInvocation(*frame);
    if (!invocation) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              std::move(callback),
              MakeResult(mojom::ActionResultCode::
                             kFrameLocationChangedSinceObservation)));
      return;
    }
  }
  target_document_ = frame->GetWeakDocumentPtr();

  // Skip content scanning if no text is being sent to the renderer.
  std::string text = request_->GetTextContentSentToRenderer();
  if (text.empty() || !scanning_enabled) {
    if (validation_supported) {
      pending_callback_ = std::move(callback);
      InitializeToolInRenderer(*frame, std::move(invocation));
    } else {
      std::move(callback).Run(MakeOkResult());
    }
    return;
  }

  const EnterprisePolicyChecker& checker =
      tool_delegate().GetEnterprisePolicyChecker();

  std::unique_ptr<AggregatedJournal::PendingAsyncEntry> trace_entry =
      journal().CreatePendingAsyncEntry(JournalURL(), task_id(),
                                        journal().AllocateDynamicTrackUUID(),
                                        "ContentAnalysisScan", {});

  pending_callback_ = std::move(callback);
  // If the enterprise scan drops this callback (e.g. frame/content torn down
  // midscan and the warn dialog is destroyed), resolve via OnRenderFrameGone
  // instead of hanging the action indefinitely.
  base::ScopedClosureRunner on_dropped(base::BindOnce(
      &PageTool::OnRenderFrameGone, weak_ptr_factory_.GetWeakPtr()));

  checker.ValidateContentSentToRenderer(
      frame, text,
      base::BindOnce(
          [](base::WeakPtr<PageTool> self, base::ScopedClosureRunner on_dropped,
             mojom::ToolInvocationPtr invocation, bool validation_supported,
             std::unique_ptr<AggregatedJournal::PendingAsyncEntry> trace_entry,
             EnterprisePolicyChecker::ContentValidationReason reason) {
            on_dropped.ReplaceClosure(base::DoNothing());
            trace_entry->EndEntry(
                JournalDetailsBuilder()
                    .Add("result", reason ==
                                           EnterprisePolicyChecker::
                                               ContentValidationReason::kAllowed
                                       ? "Allowed"
                                       : "Blocked")
                    .Build());
            trace_entry.reset();
            if (!self || !self->pending_callback_) {
              return;
            }
            // The frame might have gone away or become inactive during the
            // async scan.
            content::RenderFrameHost* rfh =
                self->target_document_.AsRenderFrameHostIfValid();
            if (!rfh || !rfh->IsActive() || !rfh->IsRenderFrameLive()) {
              self->OnRenderFrameGone();
              return;
            }

            // TODO(crbug.com/473047343): Add specific handling for kWarned
            // verdicts when the policy checker starts returning them.
            if (reason ==
                EnterprisePolicyChecker::ContentValidationReason::kBlocked) {
              self->Finish(
                  MakeResult(mojom::ActionResultCode::
                                 kActionBlockedByEnterpriseContentScan));
              return;
            }
            if (validation_supported) {
              self->InitializeToolInRenderer(*rfh, std::move(invocation));
            } else {
              self->Finish(MakeOkResult());
            }
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(on_dropped),
          std::move(invocation), validation_supported, std::move(trace_entry)));
}

void PageTool::InitializeToolInRenderer(content::RenderFrameHost& frame,
                                        mojom::ToolInvocationPtr invocation) {
  AggregatedJournalRenderFrameBinder::EnsureBound(journal(), frame);
  frame.GetRemoteAssociatedInterfaces()->GetInterface(&chrome_render_frame_);

  // Abort validation if the frame navigates away, enters BFCache, is deleted,
  // or its WebContents/process goes away before InitializeTool replies.
  frame_change_observer_ = std::make_unique<RenderFrameChangeObserver>(
      frame,
      base::BindOnce(&PageTool::OnRenderFrameGone,
                     weak_ptr_factory_.GetWeakPtr()),
      base::BindOnce(&PageTool::OnRenderFrameGone,
                     weak_ptr_factory_.GetWeakPtr()));

  timeout_timer_.Start(
      FROM_HERE, kActorPageToolTimeoutParam.Get(),
      base::BindOnce(&PageTool::OnTimeout, weak_ptr_factory_.GetWeakPtr()));

  chrome_render_frame_->InitializeTool(
      std::move(invocation),
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindOnce(&PageTool::OnInitializeToolComplete,
                         weak_ptr_factory_.GetWeakPtr()),
          mojom::InitializeToolResultPtr{}));
}

void PageTool::OnInitializeToolComplete(mojom::InitializeToolResultPtr result) {
  if (!result) {
    OnRenderFrameGone();
    return;
  }
  if (result->is_error_result()) {
    mojom::ActionResultPtr error_result = std::move(result->get_error_result());
    if (IsOk(*error_result)) {
      base::WeakPtr<PageTool> weak_self = weak_ptr_factory_.GetWeakPtr();
      mojo::ReportBadMessage("InitializeTool returned error_result with kOk.");
      if (weak_self) {
        Finish(MakeResult(mojom::ActionResultCode::kFrameWentAway));
      }
      return;
    }
    Finish(std::move(error_result));
    return;
  }
  CHECK(result->is_success_point());

  content::RenderFrameHost* frame = target_document_.AsRenderFrameHostIfValid();
  if (!frame || !frame->IsActive() || !frame->IsRenderFrameLive()) {
    OnRenderFrameGone();
    return;
  }

  std::optional<gfx::Point> success_point = result->get_success_point();
  ActorTabData* actor_tab_data = ActorTabData::From(actor_surface_handle_);
  if (success_point.has_value() && (actor_tab_data != nullptr) &&
      frame->GetView()) {
    float dsf = frame->GetView()->GetDeviceScaleFactor();
    // Convert to DIPs.
    gfx::PointF dip_point =
        gfx::ScalePoint(gfx::PointF(success_point.value()), 1.0f / dsf);
    // Perform view transformation, which require DIPs.
    gfx::PointF root_dip_point =
        frame->GetView()->TransformPointToRootCoordSpaceF(dip_point);
    // Scale back to physical pixels.
    gfx::Point renderer_resolved_point =
        gfx::ToRoundedPoint(gfx::ScalePoint(root_dip_point, dsf));
    actor_tab_data->SetLastRendererResolvedTarget(renderer_resolved_point);
  }
  has_tool_been_initialized_ = true;
  Finish(MakeOkResult());
}

mojom::ActionResultPtr PageTool::TimeOfUseValidation(
    const AnnotatedPageContent* last_observation) {
  if (!actor_surface_handle_.Get()) {
    return MakeResult(mojom::ActionResultCode::kTabWentAway);
  }

  journal().Log(
      JournalURL(), task_id(), "TimeOfUseValidation",
      JournalDetailsBuilder()
          .AddActorSurface(actor_surface_handle_.raw_value(),
                           actor_surface_handle_.GetTabHandle().raw_value())
          .Build());

  RenderFrameHost* frame =
      FindTargetLocalRootFrame(actor_surface_handle_, request_->GetTarget());
  if (!frame) {
    return MakeResult(mojom::ActionResultCode::kFrameWentAway);
  }

  if (base::FeatureList::IsEnabled(
          features::kGlicActorSplitValidateAndExecute) &&
      base::FeatureList::IsEnabled(features::kGlicActorUiMagicCursor)) {
    CHECK(has_tool_been_initialized_);
    RenderFrameHost* initialized_frame =
        target_document_.AsRenderFrameHostIfValid();
    // If the target document is initialized during the Validate step, we need
    // to verify that the frame associated with it is equivalent to the one we
    // grabbed from the PageToolRequest.
    if (frame != initialized_frame) {
      SplitModeTimeOfUseFrameStatus status =
          initialized_frame == nullptr
              ? SplitModeTimeOfUseFrameStatus::kInitializedFrameDestroyed
              : SplitModeTimeOfUseFrameStatus::kFrameMismatch;
      RecordSplitModeTimeOfUseFrameStatus(status);
      return MakeResult(
          mojom::ActionResultCode::kFrameLocationChangedSinceObservation);
    }
    RecordSplitModeTimeOfUseFrameStatus(SplitModeTimeOfUseFrameStatus::kMatch);
  }

  base::expected<RenderFrameHost*, mojom::ActionResultPtr> target_frame =
      ComputeObservedTargetAndValidateFrame(last_observation, frame);
  RecordTimeOfUseObservationSuccess(target_frame.has_value());

  if (!target_frame.has_value()) {
    return std::move(target_frame).error();
  }

  has_completed_time_of_use_ = true;
  target_document_ = frame->GetWeakDocumentPtr();
  tool_delegate().OnActionTargetFrameResolved(**target_frame);

  return MakeOkResult();
}

base::expected<RenderFrameHost*, mojom::ActionResultPtr>
PageTool::ComputeObservedTargetAndValidateFrame(
    const AnnotatedPageContent* last_observation,
    content::RenderFrameHost* frame) {
  ActorSurface* actor_surface = actor_surface_handle_.Get();
  if (!actor_surface) {
    return base::unexpected(MakeResult(mojom::ActionResultCode::kTabWentAway));
  }
  WebContents* web_contents = actor_surface->GetWebContents();

  if (std::holds_alternative<gfx::Point>(request_->GetTarget())) {
    // Coordinate targets are provided in DIPs (view/widget logical pixels)
    // relative to the local root frame.
    //
    // Note: DIPs are not always numerically equal to CSS pixels when page zoom
    // is not 1.0. This bounds check compares against WebContents::GetSize(),
    // which is also in DIPs, so it must remain in DIP space.
    const gfx::Point& point = std::get<gfx::Point>(request_->GetTarget());
    gfx::Size content_size = web_contents->GetSize();
    if (!gfx::Rect(content_size).Contains(point)) {
      return base::unexpected(
          MakeResult(mojom::ActionResultCode::kCoordinatesOutOfBounds));
    }
  }

  if (!ToMojo(request_->GetTarget(), *frame) ||
      !request_->ToMojoToolAction(*frame)) {
    return base::unexpected(MakeResult(
        mojom::ActionResultCode::kFrameLocationChangedSinceObservation));
  }

  std::optional<TargetNodeInfo> observed_target_node_info =
      FindLastObservedNodeForActionTarget(
          last_observation, request_->GetTarget(), actor_surface_handle_);

  if (!observed_target_node_info) {
    journal().Log(JournalURL(), task_id(), "ComputeObservedTarget",
                  JournalDetailsBuilder()
                      .Add("details", "No observed target found in APC.")
                      .Build());
  }

  if (mojom::ActionResultPtr validation_result = ValidateTargetInLastApc(
          *request_, *web_contents, observed_target_node_info)) {
    CHECK(!IsOk(*validation_result));
    return base::unexpected(std::move(validation_result));
  }

  // Perform validation for coordinate based target only.
  if (std::holds_alternative<gfx::Point>(request_->GetTarget())) {
    // TODO(b/503778449): Re-examine checking for actionable mode here once the
    // observation handoff between Glic and Actor is fixed.
    const bool has_actionable_observation =
        last_observation &&
        last_observation->mode() ==
            optimization_guide::proto::
                ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS;
    // TODO(b/445210509): To enforce TOCTOU for coordinate actuation we must
    // ensure every action has a prior observation.  This is not always the case
    // for the first action.
    if (base::FeatureList::IsEnabled(features::kGlicActorToctouValidation) &&
        !has_actionable_observation) {
      return base::unexpected(MakeResult(
          mojom::ActionResultCode::kFrameLocationChangedSinceObservation,
          /*requires_page_stabilization=*/false,
          "No prior actionable observation available for TOCTOU validation"));
    } else if (has_actionable_observation &&
               !ValidateTargetFrameCandidate(request_->GetTarget(), frame,
                                             *web_contents,
                                             observed_target_node_info)) {
      return base::unexpected(MakeResult(
          mojom::ActionResultCode::kFrameLocationChangedSinceObservation));
    }
  }

  std::optional<mojom::ObservedToolTargetPtr> observed_target =
      ToMojoObservedToolTarget(observed_target_node_info, *frame);
  if (!observed_target.has_value()) {
    return base::unexpected(MakeResult(
        mojom::ActionResultCode::kFrameLocationChangedSinceObservation));
  }
  observed_target_ = std::move(*observed_target);
  return &GetMostSpecificTargetFrame(request_->GetTarget(), *frame,
                                     *web_contents, observed_target_node_info);
}

mojom::ToolInvocationPtr PageTool::CreateToolInvocation(
    content::RenderFrameHost& frame) {
  auto invocation = actor::mojom::ToolInvocation::New();
  invocation->action = request_->ToMojoToolAction(frame);
  if (!invocation->action) {
    return nullptr;
  }

  // For coordinate targets, the model supplies `coordinate_dip` in the local
  // root's DIP coordinate space (see actor.mojom.ToolTarget.coordinate_dip).
  //
  // This invocation is routed to a specific RenderFrameHost. If that frame is
  // in a different widget (e.g. an OOPIF), we must transform the root DIP point
  // into that frame's view coordinate space. The transformed coordinate is
  // still in DIPs; the renderer will later convert DIPs to device pixels
  // (BlinkSpace) for hit testing via WebFrameWidget::DIPsToBlinkSpace().
  invocation->target = ToMojo(request_->GetTarget(), frame);
  if (!invocation->target) {
    return nullptr;
  }

  invocation->observed_target = std::move(observed_target_);

  invocation->task_id = task_id();

  return invocation;
}

void PageTool::Invoke(DeprecatedToolCallback callback) {
  CHECK(!pending_callback_);
  // Frame was validated in TimeOfUseValidation.
  CHECK(GetFrame());
  RenderFrameHost& frame = *GetFrame();
  pending_callback_ = std::move(callback);

  AggregatedJournalRenderFrameBinder::EnsureBound(journal(), frame);

  if (base::FeatureList::IsEnabled(
          features::kGlicActorSplitValidateAndExecute) &&
      base::FeatureList::IsEnabled(features::kGlicActorUiMagicCursor)) {
    CHECK(has_tool_been_initialized_);
    if (!chrome_render_frame_.is_bound()) {
      Finish(MakeResult(mojom::ActionResultCode::kFrameWentAway));
      return;
    }
  } else {
    CHECK(!chrome_render_frame_.is_bound());
    frame.GetRemoteAssociatedInterfaces()->GetInterface(&chrome_render_frame_);
  }

  // Watch for the RenderFrameHost being swapped out by a navigation (e.g. after
  // clicking on a link). In that case, finish the invocation successfully as
  // the ToolController will wait on the new page to load if needed. We rely on
  // this running before the RenderFrameHost is destroyed since otherwise the
  // chrome_render_frame_ mojo pipe will call the disconnect error handler which
  // finishes the invocation with an error. Finally, this also handles cases
  // where the old frame is put into the BFCache since in that case we may not
  // get a reply from the renderer at all.
  // Note: If there's already an in progress navigation then
  // frame_change_observer may call Finish as a result of that navigation
  // rather than the tool use. In that case we'll return success as if the tool
  // completed successfully (expecting that's fine, as a new observation will be
  // taken).
  // The observer also listens to the process exit signal from the renderer
  // (i.e., crashed). The invoke is finished with an error in this case.
  frame_change_observer_ = std::make_unique<RenderFrameChangeObserver>(
      frame,
      base::BindOnce(&PageTool::OnRenderFrameHostChanged,
                     weak_ptr_factory_.GetWeakPtr()),
      base::BindOnce(&PageTool::OnRenderFrameGone,
                     weak_ptr_factory_.GetWeakPtr()));

  timeout_timer_.Start(
      FROM_HERE, kActorPageToolTimeoutParam.Get(),
      base::BindOnce(&PageTool::OnTimeout, weak_ptr_factory_.GetWeakPtr()));

  if (base::FeatureList::IsEnabled(kActorSendBrowserSignalForAction)) {
    request_->WillSendToRenderer(frame.GetRenderWidgetHost());
  }
  if (base::FeatureList::IsEnabled(
          features::kGlicActorSplitValidateAndExecute) &&
      base::FeatureList::IsEnabled(features::kGlicActorUiMagicCursor)) {
    chrome_render_frame_->ExecuteTool(
        task_id(),
        base::BindOnce(&PageTool::Finish, weak_ptr_factory_.GetWeakPtr()));
  } else {
    auto invocation = CreateToolInvocation(frame);
    if (!invocation) {
      Finish(MakeResult(
          mojom::ActionResultCode::kFrameLocationChangedSinceObservation));
      return;
    }
    chrome_render_frame_->InvokeTool(
        std::move(invocation),
        base::BindOnce(&PageTool::Finish, weak_ptr_factory_.GetWeakPtr()));
  }
}

void PageTool::Cancel() {
  if (chrome_render_frame_.is_bound()) {
    journal().Log(
        JournalURL(), task_id(), "PageTool::Cancel",
        JournalDetailsBuilder()
            .AddActorSurface(actor_surface_handle_.raw_value(),
                             actor_surface_handle_.GetTabHandle().raw_value())
            .Build());

    chrome_render_frame_->CancelTool(task_id());
  }
  Finish(MakeResult(mojom::ActionResultCode::kInvokeCanceled));
}

std::string PageTool::DebugString() const {
  // TODO(crbug.com/402210051): Add more details here about tool params.
  return absl::StrFormat("PageTool:%s", JournalEvent().c_str());
}

GURL PageTool::JournalURL() const {
  if (has_completed_time_of_use_) {
    if (RenderFrameHost* frame = GetFrame()) {
      return frame->GetLastCommittedURL();
    } else {
      return GURL();
    }
  }
  return request_->GetURLForJournal();
}

std::string PageTool::JournalEvent() const {
  return request_->JournalEvent();
}

std::unique_ptr<ObservationDelayController> PageTool::GetObservationDelayer(
    ObservationDelayController::PageStabilityConfig page_stability_config) {
  CHECK(has_completed_time_of_use_);

  RenderFrameHost* frame = GetFrame();

  // It's the caller's responsibility to ensure a frame is still live if calling
  // this method.
  CHECK(frame);

  return std::make_unique<ObservationDelayController>(
      *frame, task_id(), journal(), page_stability_config);
}

ActorSurfaceHandle PageTool::GetTargetActorSurface() const {
  return actor_surface_handle_;
}

content::RenderFrameHost* PageTool::GetTargetFrame() const {
  return GetFrame();
}

void PageTool::OnRenderFrameHostChanged() {
  // Return error if tab itself is closed or the WebContents hosted in the tab
  // is being destroyed.
  if (auto tab_error =
          MaybeGetErrorCodeForActorSurface(actor_surface_handle_.Get())) {
    Finish(MakeResult(*tab_error));
    return;
  }

  // The RenderFrameHost has been swapped out. This is likely due to a
  // navigation. Finish the invocation successfully as the ToolController will
  // wait on the new page to load if needed.
  Finish(MakeOkResult());
}

void PageTool::OnRenderFrameGone() {
  if (!pending_callback_) {
    return;
  }
  if (chrome_render_frame_.is_bound()) {
    chrome_render_frame_->CancelTool(task_id());
  }
  mojom::ActionResultCode result_code =
      MaybeGetErrorCodeForActorSurface(actor_surface_handle_.Get())
          .value_or(mojom::ActionResultCode::kFrameWentAway);
  Finish(MakeResult(result_code));
}

void PageTool::OnTimeout() {
  if (chrome_render_frame_.is_bound()) {
    journal().Log(
        JournalURL(), task_id(), "PageTool::OnTimeout",
        JournalDetailsBuilder()
            .AddActorSurface(actor_surface_handle_.raw_value(),
                             actor_surface_handle_.GetTabHandle().raw_value())
            .Add("phase", has_completed_time_of_use_ ? "invoke" : "validate")
            .Build());

    chrome_render_frame_->CancelTool(task_id());
  }
  Finish(MakeResult(mojom::ActionResultCode::kToolTimeout));
}

void PageTool::Finish(mojom::ActionResultPtr result) {
  if (!pending_callback_) {
    return;
  }

  DeprecatedToolCallback callback = std::move(pending_callback_);
  timeout_timer_.Stop();
  frame_change_observer_.reset();
  if (!IsOk(*result)) {
    chrome_render_frame_.reset();
  }

  // Only ExecuteJsToolHost accepts and sanitizes `execute_js_response`.
  // TODO(crbug.com/574534362): Enforce per-tool response fields in the type
  // system instead of stripping unrelated fields here.
  result->execute_js_response.reset();

  std::move(callback).Run(std::move(result));

  // WARNING: `this` may now be destroyed.
}

content::RenderFrameHost* PageTool::GetFrame() const {
  CHECK(has_completed_time_of_use_);
  return target_document_.AsRenderFrameHostIfValid();
}

}  // namespace actor
