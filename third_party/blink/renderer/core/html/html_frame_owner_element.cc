/*
 * Copyright (C) 2006, 2007, 2009 Apple Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/time/time.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/content_security_policy.mojom-blink-forward.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-blink.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/frame/fenced_frame_sandbox_flags.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/color_scheme.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/deferred_fetch_policy.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/frame.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/frame_owner_properties.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/resource_timing.mojom-blink.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/events/current_input_event.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/exported/web_plugin_container_impl.h"
#include "third_party/blink/renderer/core/fetch/fetch_later_util.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/frame/frame_name_digest.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/remote_frame.h"
#include "third_party/blink/renderer/core/frame/remote_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/fenced_frame/html_fenced_frame_element.h"
#include "third_party/blink/renderer/core/html/lazy_load_frame_observer.h"
#include "third_party/blink/renderer/core/html/loading_attribute.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_embedded_content.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/loader/frame_load_request.h"
#include "third_party/blink/renderer/core/loader/frame_loader.h"
#include "third_party/blink/renderer/core/loader/resource_initiator_helper.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/scrolling/root_scroller_controller.h"
#include "third_party/blink/renderer/core/paint/object_paint_invalidator.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/resource_timing_context.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/instrumentation/resource_coordinator/renderer_resource_coordinator.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_initiator_type_names.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_timing_utils.h"
#include "third_party/blink/renderer/platform/network/network_state_notifier.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/task_attribution_info.h"
#include "third_party/blink/renderer/platform/scheduler/public/task_attribution_tracker.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"

namespace blink {

namespace {

bool DoesParentAllowLazyLoadingChildren(Document& document) {
  LocalFrame* containing_frame = document.GetFrame();
  if (!containing_frame)
    return true;

  // If the embedding document has no owner, then by default allow lazy loading
  // children.
  FrameOwner* containing_frame_owner = containing_frame->Owner();
  if (!containing_frame_owner)
    return true;

  return containing_frame_owner->ShouldLazyLoadChildren();
}

bool IsFrameLazyLoadable(ExecutionContext* context,
                         const KURL& url,
                         bool is_loading_attr_lazy,
                         bool should_lazy_load_children) {
  // Only http:// or https:// URLs are eligible for lazy loading, excluding
  // URLs like invalid or empty URLs, "about:blank", local file URLs, etc.
  // that it doesn't make sense to lazily load.
  if (!url.ProtocolIsInHttpFamily()) {
    return false;
  }

  // Do not lazyload frames when JavaScript is disabled, regardless of the
  // `loading` attribute.
  if (!context->CanExecuteScripts(kNotAboutToExecuteScript))
    return false;

  if (is_loading_attr_lazy)
    return true;

  if (!should_lazy_load_children ||
      // Disallow lazy loading by default if javascript in the embedding
      // document would be able to access the contents of the frame, since in
      // those cases deferring the frame could break the page. Note that this
      // check does not take any possible redirects of |url| into account.
      context->GetSecurityOrigin()->CanAccess(
          SecurityOrigin::Create(url).get())) {
    return false;
  }

  return true;
}

bool CheckAndRecordIfShouldLazilyLoadFrame(const Document& document,
                                           bool is_loading_attr_lazy) {
  DCHECK(document.GetSettings());
  if (!document.GetSettings()->GetLazyLoadEnabled()) {
    return false;
  }

  // Disable explicit lazyload for backgrounded pages.
  if (!document.IsPageVisible())
    return false;

  if (is_loading_attr_lazy)
    return true;

  return false;
}

}  // namespace

SubframeLoadingDisabler::SubtreeRootSet&
SubframeLoadingDisabler::DisabledSubtreeRoots() {
  DCHECK(IsMainThread());
  static base::NoDestructor<SubtreeRootSet> nodes;
  return *nodes;
}

// static
bool SubframeLoadingDisabler::IsSubtreeDisabled(const Node& root) {
  const SubtreeRootSet& disabled_roots = DisabledSubtreeRoots();
  if (disabled_roots.empty()) {
    return false;
  }
  for (const Node* node = &root; node; node = node->ParentOrShadowHostNode()) {
    if (disabled_roots.Contains(node)) {
      return true;
    }
  }
  return false;
}

HTMLFrameOwnerElement::HTMLFrameOwnerElement(const QualifiedName& tag_name,
                                             Document& document)
    : HTMLElement(tag_name, document),
      should_lazy_load_children_(DoesParentAllowLazyLoadingChildren(document)) {
  SetHasCustomStyleCallbacks();
}

const QualifiedName& HTMLFrameOwnerElement::SubResourceAttributeName() const {
  // This doesn't really make sense, but it preserves existing behavior
  // that may or may not matter for the one caller of this method.

  // It might make more sense for this to be pure virtual and the
  // remaining subclasses that don't override this (frame, iframe,
  // fenced frame) to do so.
  return QualifiedName::Null();
}

LayoutEmbeddedContent* HTMLFrameOwnerElement::GetLayoutEmbeddedContent() const {
  // HTMLObjectElement and HTMLEmbedElement may return arbitrary layoutObjects
  // when using fallback content.
  return DynamicTo<LayoutEmbeddedContent>(GetLayoutObject());
}

HTMLFrameOwnerElement::AllowInUserAgentShadowTreeScope::
    AllowInUserAgentShadowTreeScope(Document& document)
    : document_(&document),
      previous_value_(
          std::exchange(document.should_allow_frame_owner_in_ua_shadow_tree_,
                        true)) {}

HTMLFrameOwnerElement::AllowInUserAgentShadowTreeScope::
    ~AllowInUserAgentShadowTreeScope() {
  document_->should_allow_frame_owner_in_ua_shadow_tree_ = previous_value_;
}

Node::InsertionNotificationRequest HTMLFrameOwnerElement::InsertedInto(
    ContainerNode& insertion_point) {
  // Except for when state-preserving atomic moves are enabled, we should never
  // have a content frame at the point where we got inserted into a tree.
  SECURITY_CHECK(!ContentFrame() || IsInAtomicMoveSubtree());

  // Prevent frame owners from being inserted into user-agent shadow trees
  // (including through nested author shadow trees), which can otherwise turn
  // UA shadow root exposure into UAF or UXSS via subframe detachment.
  if (RuntimeEnabledFeatures::ForbidFrameOwnerInUserAgentShadowTreeEnabled() &&
      insertion_point.IsInShadowTree()) {
    for (const ShadowRoot* shadow_root = insertion_point.ContainingShadowRoot();
         shadow_root;
         shadow_root = shadow_root->host().ContainingShadowRoot()) {
      if (shadow_root->IsUserAgent()) {
        CHECK(GetDocument().should_allow_frame_owner_in_ua_shadow_tree_);
        CHECK_EQ(shadow_root, ContainingShadowRoot());
      }
    }
  }

  InsertionNotificationRequest result =
      HTMLElement::InsertedInto(insertion_point);

  // If a state-preserving atomic move is in progress, then we have to manually
  // perform some bookkeeping that ordinarily would only be done deeper in the
  // frame setup logic that gets triggered in the *NON* state-preserving atomic
  // move flow.
  if (IsInAtomicMoveSubtree() && ContentFrame()) {
    // During a state-preserving atomic move, we must specifically inform all of
    // `this`'s new ancestor nodes, starting from `insertion_point`, of the new
    // connected frame they are adopting. We also re-increment `this` to match
    // the decrement performed in `RemovedFrom()` below.
    //
    // For the non-state-preserving atomic move case (i.e., when we're setting
    // up a full frame due to real insertion), this is done in
    // `HTMLFrameOwnerElement::SetContentFrame()` below.
    IncrementConnectedSubframeCount();
    for (ContainerNode* node = &insertion_point; node;
         node = node->ParentOrShadowHostNode()) {
      node->IncrementConnectedSubframeCount();
    }
  }

  return result;
}

void HTMLFrameOwnerElement::RemovedFrom(ContainerNode& insertion_point) {
  // See documentation in `InsertedInto()` above. In the state-preserving atomic
  // move case, we don't invoke `ClearContentFrame()`, which would normally do
  // at least two things:
  //   1. Teardown the underlying `ContentFrame()`.
  //   2. Notify all of the ancestor nodes that they lost a connected subframe.
  //
  // Not doing (1) is a good thing, since we're trying to preserve the frame,
  // but we still have to do (2) manually to maintain bookkeeping consistency
  // among the ancestor nodes.
  if (IsInAtomicMoveSubtree() && ContentFrame()) {
    // `this` is no longer connected, so we have to decrement our subframe count
    // separately from our old ancestors's subframe count (i.e.,
    // `insertion_point`).
    DecrementConnectedSubframeCount();
    for (ContainerNode* node = &insertion_point; node;
         node = node->ParentOrShadowHostNode()) {
      node->DecrementConnectedSubframeCount();
    }
  }

  HTMLElement::RemovedFrom(insertion_point);
}

void HTMLFrameOwnerElement::DetachLayoutTree(DetachReason reason) {
  if (reason == DetachReason::kAtomicMove) {
    DCHECK(RuntimeEnabledFeatures::MoveBeforeEagerDetachLayoutTreeEnabled());
    ClearEmbeddedContentViewForAtomicMove();
  }
  HTMLElement::DetachLayoutTree(reason);
  if (reason == DetachReason::kRemove) {
    FlushDeferredDisplayNoneNotification();
  }
}

void HTMLFrameOwnerElement::ClearEmbeddedContentViewForAtomicMove() {
  SetEmbeddedContentViewInternal(nullptr,
                                 /*defer_display_none_notification=*/true);
}

void HTMLFrameOwnerElement::FlushDeferredDisplayNoneNotification() {
  if (!has_deferred_display_none_notification_) {
    return;
  }
  has_deferred_display_none_notification_ = false;
  if (IsDisplayNone()) {
    FrameOwnerPropertiesChanged();
  }
}

void HTMLFrameOwnerElement::SetContentFrame(Frame& frame) {
  // Make sure we will not end up with two frames referencing the same owner
  // element.
  DCHECK(!content_frame_ || content_frame_->Owner() != this);
  // Disconnected frames should not be allowed to load.
  DCHECK(isConnected());

  // During a state-preserving atomic move, we never set up a new underlying
  // `content_frame_`, since it is preserved. Therefore when `SetContentFrame()`
  // is called, we can be sure that we're not in the middle of a
  // state-preserving atomic move of this element.
  DCHECK(!IsInAtomicMoveSubtree());

  // There should be no lazy load in progress since before SetContentFrame,
  // |this| frame element should have been disconnected.
  DCHECK(!lazy_load_frame_observer_ ||
         !lazy_load_frame_observer_->IsLazyLoadPending());

  DCHECK_NE(content_frame_, &frame);
  auto* resource_coordinator = RendererResourceCoordinator::Get();
  if (content_frame_)
    resource_coordinator->OnBeforeContentFrameDetached(*content_frame_, *this);
  resource_coordinator->OnBeforeContentFrameAttached(frame, *this);

  content_frame_ = &frame;

  // Invalidate compositing inputs, because a remote frame child can cause the
  // owner to become composited.
  if (auto* box = GetLayoutBox()) {
    if (auto* layer = box->Layer())
      layer->SetNeedsCompositingInputsUpdate();
  }
  SetNeedsStyleRecalc(kLocalStyleChange, StyleChangeReasonForTracing::Create(
                                             style_change_reason::kFrame));

  for (ContainerNode* node = this; node; node = node->ParentOrShadowHostNode())
    node->IncrementConnectedSubframeCount();
}

void HTMLFrameOwnerElement::ClearContentFrame() {
  // See similar documentation in `SetContentFrame()` above.
  DCHECK(!IsInAtomicMoveSubtree());

  if (!content_frame_)
    return;

  // It's possible for there to be a lazy load in progress right now if
  // Frame::Detach() was called without
  // HTMLFrameOwnerElement::DisconnectContentFrame() being called first, so
  // cancel any pending lazy load here.
  // TODO(dcheng): Change this back to a DCHECK asserting that no lazy load is
  // in progress once https://crbug.com/773683 is fixed.
  CancelPendingLazyLoad();

  DCHECK_EQ(content_frame_->Owner(), this);
  RendererResourceCoordinator::Get()->OnBeforeContentFrameDetached(
      *content_frame_, *this);

  content_frame_ = nullptr;
  has_deferred_display_none_notification_ = false;

  for (ContainerNode* node = this; node; node = node->ParentOrShadowHostNode())
    node->DecrementConnectedSubframeCount();
}

void HTMLFrameOwnerElement::DisconnectContentFrame() {
  if (!ContentFrame())
    return;

  CancelPendingLazyLoad();

  // Removing a subframe that was still loading can impact the result of
  // AllDescendantsAreComplete that is consulted by Document::ShouldComplete.
  // Therefore we might need to re-check this after removing the subframe. The
  // re-check is not needed for local frames (which will handle re-checking from
  // FrameLoader::DidFinishNavigation that responds to LocalFrame::Detach).
  // OTOH, re-checking is required for OOPIFs - see https://crbug.com/779433.
  Document& parent_doc = GetDocument();
  bool have_to_check_if_parent_is_completed =
      ContentFrame()->IsRemoteFrame() && ContentFrame()->IsLoading();

  // FIXME: Currently we don't do this in removedFrom because this causes an
  // unload event in the subframe which could execute script that could then
  // reach up into this document and then attempt to look back down. We should
  // see if this behavior is really needed as Gecko does not allow this.
  ContentFrame()->Detach(FrameDetachType::kRemove);

  // Check if removing the subframe caused |parent_doc| to finish loading.
  if (have_to_check_if_parent_is_completed)
    parent_doc.CheckCompleted();

  // Reset the collapsed state. The frame element will be collapsed again if it
  // is blocked again in the future.
  SetCollapsed(false);
}

HTMLFrameOwnerElement::~HTMLFrameOwnerElement() {
  // An owner must by now have been informed of detachment
  // when the frame was closed.
  DCHECK(!content_frame_);
}

Document* HTMLFrameOwnerElement::contentDocument() const {
  auto* content_local_frame = DynamicTo<LocalFrame>(content_frame_.Get());
  return content_local_frame ? content_local_frame->GetDocument() : nullptr;
}

DOMWindow* HTMLFrameOwnerElement::contentWindow() const {
  return content_frame_ ? content_frame_->DomWindow() : nullptr;
}

void HTMLFrameOwnerElement::SetSandboxFlags(
    network::mojom::blink::WebSandboxFlags flags) {
  frame_policy_.sandbox_flags = flags;
  // Recalculate the container policy in case the allow-same-origin flag has
  // changed.
  frame_policy_.container_policy = ConstructContainerPolicy();

  // Don't notify about updates if ContentFrame() is null, for example when
  // the subframe hasn't been created yet.
  if (ContentFrame()) {
    GetDocument().GetFrame()->GetLocalFrameHostRemote().DidChangeFramePolicy(
        ContentFrame()->GetFrameToken(), frame_policy_);
  }
}

bool HTMLFrameOwnerElement::IsKeyboardFocusableSlow(
    UpdateBehavior update_behavior) const {
  return content_frame_ &&
         HTMLElement::IsKeyboardFocusableSlow(update_behavior);
}

FocusgroupFlags HTMLFrameOwnerElement::NativeArrowKeyAxes() const {
  // Frames (iframe/frame) and object/embed elements host content that
  // typically has its own arrow key handling.
  return FocusgroupFlags::kInline | FocusgroupFlags::kBlock;
}

void HTMLFrameOwnerElement::NaturalSizingInfoChanged() {
  if (auto* frame_view = DynamicTo<FrameView>(OwnedEmbeddedContentView())) {
    last_natural_sizing_info_ = frame_view->GetNaturalDimensions();
  }
}

void HTMLFrameOwnerElement::ClearLastNaturalSizingInfo() {
  last_natural_sizing_info_.reset();
}

void HTMLFrameOwnerElement::ClearAllNaturalSizingInfo() {
  last_natural_sizing_info_.reset();
  if (auto* frame_view = DynamicTo<FrameView>(OwnedEmbeddedContentView())) {
    frame_view->ClearNaturalDimensions();
  }
  NaturalSizingInfoChanged();
}

void HTMLFrameOwnerElement::UpdateContainerPolicy() {
  frame_policy_.container_policy = ConstructContainerPolicy();
  DidChangeContainerPolicy();
}

void HTMLFrameOwnerElement::DidChangeContainerPolicy() {
  // Don't notify about updates if ContentFrame() is null, for example when
  // the subframe hasn't been created yet.
  if (ContentFrame()) {
    GetDocument().GetFrame()->GetLocalFrameHostRemote().DidChangeFramePolicy(
        ContentFrame()->GetFrameToken(), frame_policy_);
  }
}

void HTMLFrameOwnerElement::UpdateRequiredPolicy() {
  if (!RuntimeEnabledFeatures::DocumentPolicyNegotiationEnabled(
          GetExecutionContext()))
    return;

  auto* frame = GetDocument().GetFrame();
  DocumentPolicyFeatureState new_required_policy =
      frame
          ? DocumentPolicy::MergeFeatureState(
                ConstructRequiredPolicy(), /* self_required_policy */
                frame->GetRequiredDocumentPolicy() /* parent_required_policy */)
          : ConstructRequiredPolicy();

  // Filter out policies that are disabled by origin trials.
  frame_policy_.required_document_policy.clear();
  for (auto i = new_required_policy.begin(), last = new_required_policy.end();
       i != last;) {
    if (!DisabledByOriginTrial(i->first, GetExecutionContext()))
      frame_policy_.required_document_policy.insert(*i);
    ++i;
  }

  if (ContentFrame()) {
    frame->GetLocalFrameHostRemote().DidChangeFramePolicy(
        ContentFrame()->GetFrameToken(), frame_policy_);
  }
}

void HTMLFrameOwnerElement::UpdateDeferredFetchPolicy(
    scoped_refptr<const SecurityOrigin> to_origin) {
  if (!IsFetchLaterUseDeferredFetchPolicyEnabled()) {
    return;
  }
  frame_policy_.deferred_fetch_policy =
      FetchLaterUtil::GetContainerDeferredFetchPolicyOnNavigation(this,
                                                                  to_origin);
  DidChangeContainerPolicy();
}

void HTMLFrameOwnerElement::MaybeClearDeferredFetchPolicy() {
  if (!IsFetchLaterUseDeferredFetchPolicyEnabled()) {
    return;
  }

  // Must only be called from content frame.
  CHECK(ContentFrame());
  if (FetchLaterUtil::ShouldClearDeferredFetchPolicy(ContentFrame())) {
    frame_policy_.deferred_fetch_policy =
        mojom::blink::DeferredFetchPolicy::kDisabled;
    DidChangeContainerPolicy();
  }
}

network::mojom::blink::TrustTokenParamsPtr
HTMLFrameOwnerElement::ConstructTrustTokenParams() const {
  return nullptr;
}

bool HTMLFrameOwnerElement::BrowsingContextContainerNameEquals(
    const AtomicString& name) const {
  CHECK(!name.empty());
  return name == BrowsingContextContainerName();
}

const std::optional<FrameNameDigest>&
HTMLFrameOwnerElement::BrowsingContextContainerNameDigest() const {
  AtomicString name = BrowsingContextContainerName();
  if (name != digested_container_name_) {
    digested_container_name_ = name;
    container_name_digest_ = ComputeFrameNameDigest(name);
  }
  return container_name_digest_;
}

void HTMLFrameOwnerElement::FrameOwnerPropertiesChanged() {
  // Don't notify about updates if ContentFrame() is null, for example when
  // the subframe hasn't been created yet; or if we are in the middle of
  // swapping one frame for another, in which case the final state of
  // properties will be propagated at the end of the swapping operation.
  if (is_swapping_frames_ || !ContentFrame())
    return;

  mojom::blink::FrameOwnerPropertiesPtr properties =
      mojom::blink::FrameOwnerProperties::New();
  properties->name_digest = BrowsingContextContainerNameDigest();
  properties->scrollbar_mode = ScrollbarMode();
  properties->margin_width = MarginWidth();
  properties->margin_height = MarginHeight();
  properties->allow_fullscreen = AllowFullscreen();
  properties->allow_payment_request = AllowPaymentRequest();
  properties->is_display_none =
      IsDisplayNone() && !has_deferred_display_none_notification_;
  properties->color_scheme = GetColorScheme();
  properties->preferred_color_scheme = GetPreferredColorScheme();
  properties->responsive_sizing = GetResponsiveSizing();

  GetDocument()
      .GetFrame()
      ->GetLocalFrameHostRemote()
      .DidChangeFrameOwnerProperties(ContentFrame()->GetFrameToken(),
                                     std::move(properties));
}

void HTMLFrameOwnerElement::AddResourceTiming(
    mojom::blink::ResourceTimingInfoPtr info) {
  // Resource timing info should only be reported if the subframe is attached.
  DCHECK(ContentFrame());

  // Make sure we don't double-report, e.g. in the case of restored iframes.
  if (!HasPendingFallbackTimingInfo()) {
    return;
  }

  info->initiator_url = fallback_timing_info_->initiator_url;

  // When the kSanitizeOriginalUrlDuringNavigation feature is enabled, the
  // original URL will be sanitized in the child frame's commit parameters.
  // Restore it from the fallback info.
  info->name = fallback_timing_info_->name;

  DOMWindowPerformance::performance(*GetDocument().domWindow())
      ->AddResourceTiming(std::move(info), localName());
  DidReportResourceTiming();
}

bool HTMLFrameOwnerElement::HasPendingFallbackTimingInfo() const {
  return !!fallback_timing_info_;
}

void HTMLFrameOwnerElement::DidReportResourceTiming() {
  fallback_timing_info_.reset();
}

// This will report fallback timing only if the "real" resource timing had not
// been previously reported: e.g. a cross-origin iframe without TAO.
void HTMLFrameOwnerElement::ReportFallbackResourceTimingIfNeeded() {
  if (!fallback_timing_info_) {
    return;
  }

  mojom::blink::ResourceTimingInfoPtr resource_timing_info;
  resource_timing_info.Swap(&fallback_timing_info_);
  resource_timing_info->response_end = base::TimeTicks::Now();

  DOMWindowPerformance::performance(*GetDocument().domWindow())
      ->AddResourceTiming(std::move(resource_timing_info), localName());
}

void HTMLFrameOwnerElement::DispatchLoad() {
  ReportFallbackResourceTimingIfNeeded();
  DispatchScopedEvent(*Event::Create(event_type_names::kLoad));
  if (RuntimeEnabledFeatures::PotentialPermissionsPolicyReportingEnabled() &&
      GetExecutionContext()) {
    CheckPotentialPermissionsPolicyViolation();
  }
}

Document* HTMLFrameOwnerElement::getSVGDocument() const {
  Document* doc = contentDocument();
  if (doc && doc->IsSVGDocument())
    return doc;
  return nullptr;
}

void HTMLFrameOwnerElement::SetEmbeddedContentView(
    EmbeddedContentView* embedded_content_view) {
  SetEmbeddedContentViewInternal(embedded_content_view,
                                 /*defer_display_none_notification=*/false);
}

void HTMLFrameOwnerElement::SetEmbeddedContentViewInternal(
    EmbeddedContentView* embedded_content_view,
    bool defer_display_none_notification) {
  if (embedded_content_view == embedded_content_view_)
    return;

  Document* doc = contentDocument();
  if (doc && doc->GetFrame()) {
    bool will_be_display_none = !embedded_content_view;
    if (IsDisplayNone() != will_be_display_none) {
      doc->WillChangeFrameOwnerProperties(
          MarginWidth(), MarginHeight(), ScrollbarMode(), will_be_display_none,
          GetColorScheme(), GetPreferredColorScheme());
    }
  }

  EmbeddedContentView* old_view = embedded_content_view_.Get();
  embedded_content_view_ = embedded_content_view;
  if (old_view && old_view->IsAttached()) {
    old_view->DetachFromLayout();
    // Dispose a plugin but not a FrameView here. FrameViews are owned and
    // disposed by their Frame, and an <iframe> that becomes display:none keeps
    // an active FrameView which could be reattached later.
    if (auto* plugin = DynamicTo<WebPluginContainerImpl>(old_view)) {
      plugin->Dispose();
    }
  }

  if (!embedded_content_view && defer_display_none_notification) {
    // Defer the `is_display_none` IPC across an atomic move's eager detach so
    // an OOPIF does not transiently detach and rebuild its layout tree before
    // the outer frame reattaches this owner element on the next update.
    has_deferred_display_none_notification_ = true;
  } else {
    if (embedded_content_view_) {
      has_deferred_display_none_notification_ = false;
    }
    FrameOwnerPropertiesChanged();
  }

  GetDocument().GetRootScrollerController().DidUpdateIFrameFrameView(*this);

  LayoutEmbeddedContent* layout_embedded_content = GetLayoutEmbeddedContent();
  if (!layout_embedded_content)
    return;

  layout_embedded_content->UpdateOnEmbeddedContentViewChange();

  if (embedded_content_view_) {
    if (doc) {
      DCHECK_NE(doc->Lifecycle().GetState(), DocumentLifecycle::kStopping);
    }

    DCHECK_EQ(GetDocument().View(), layout_embedded_content->GetFrameView());
    DCHECK(layout_embedded_content->GetFrameView());
    embedded_content_view_->AttachToLayout();
  }

  if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache())
    cache->ChildrenChanged(layout_embedded_content);
}

EmbeddedContentView* HTMLFrameOwnerElement::ReleaseEmbeddedContentView() {
  if (!embedded_content_view_)
    return nullptr;
  if (embedded_content_view_->IsAttached())
    embedded_content_view_->DetachFromLayout();
  LayoutEmbeddedContent* layout_embedded_content = GetLayoutEmbeddedContent();
  if (layout_embedded_content) {
    if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache())
      cache->ChildrenChanged(layout_embedded_content);
  }
  return embedded_content_view_.Release();
}

bool HTMLFrameOwnerElement::LoadImmediatelyIfLazy() {
  if (!lazy_load_frame_observer_)
    return false;

  bool lazy_load_pending = lazy_load_frame_observer_->IsLazyLoadPending();
  if (lazy_load_pending)
    lazy_load_frame_observer_->LoadImmediately();
  return lazy_load_pending;
}

bool HTMLFrameOwnerElement::LazyLoadIfPossible(
    const KURL& url,
    const ResourceRequestHead& request,
    WebFrameLoadType frame_load_type) {
  const auto& loading_attr = FastGetAttribute(html_names::kLoadingAttr);
  bool loading_lazy_set = EqualIgnoringAsciiCase(loading_attr, "lazy");

  if (!IsFrameLazyLoadable(GetExecutionContext(), url, loading_lazy_set,
                           should_lazy_load_children_)) {
    return false;
  }

  // Avoid automatically deferring subresources inside
  // a lazily loaded frame. This will make it possible
  // for subresources in hidden frames to load that
  // will never be visible, as well as make it so that
  // deferred frames that have multiple layers of
  // iframes inside them can load faster once they're
  // near the viewport or visible.
  should_lazy_load_children_ = false;

  if (lazy_load_frame_observer_)
    lazy_load_frame_observer_->CancelPendingLazyLoad();

  lazy_load_frame_observer_ = MakeGarbageCollected<LazyLoadFrameObserver>(
      *this, LazyLoadFrameObserver::LoadType::kSubsequent);

  if (CheckAndRecordIfShouldLazilyLoadFrame(GetDocument(), loading_lazy_set)) {
    lazy_load_frame_observer_->DeferLoadUntilNearViewport(request,
                                                          frame_load_type);
    return true;
  }
  return false;
}

bool HTMLFrameOwnerElement::IsCurrentlyWithinFrameLimit() const {
  LocalFrame* frame = GetDocument().GetFrame();
  if (!frame)
    return false;
  Page* page = frame->GetPage();
  if (!page)
    return false;
  return page->SubframeCount() < Page::MaxNumberOfFrames();
}

bool HTMLFrameOwnerElement::LoadOrRedirectSubframe(
    const KURL& url,
    const AtomicString& frame_name,
    bool replace_current_item) {
  TRACE_EVENT0("navigation", "HTMLFrameOwnerElement::LoadOrRedirectSubframe");

  // If the subframe navigation is aborted or TAO fails, we report a "fallback"
  // entry that starts at navigation and ends at load/error event.
  if (url.ProtocolIsInHttpFamily()) {
    fallback_timing_info_ =
        CreateResourceTimingInfo(base::TimeTicks::Now(), url,
                                 /*response=*/nullptr);

    if (RuntimeEnabledFeatures::ResourceTimingInitiatorEnabled()) {
      v8::Isolate* isolate =
          ResourceInitiatorHelper::GetIsolateIfRunningScript();
      fallback_timing_info_->initiator_url =
          isolate ? ResourceInitiatorHelper::GetScriptInitiatorUrl(*isolate)
                  : GetDocument().Url();
    }
  }

  // Update the |should_lazy_load_children_| value according to the "loading"
  // attribute immediately, so that it still gets respected even if the "src"
  // attribute gets parsed in ParseAttribute() before the "loading" attribute
  // does.
  if (should_lazy_load_children_ &&
      EqualIgnoringAsciiCase(FastGetAttribute(html_names::kLoadingAttr),
                             "eager")) {
    should_lazy_load_children_ = false;
  }

  UpdateContainerPolicy();
  UpdateRequiredPolicy();

  KURL url_to_request = url.IsNull() ? BlankUrl() : url;
  ResourceRequestHead request(url_to_request);
  request.SetReferrerPolicy(ReferrerPolicyAttribute());

  network::mojom::blink::TrustTokenParamsPtr trust_token_params =
      ConstructTrustTokenParams();
  if (trust_token_params)
    request.SetTrustTokenParams(*trust_token_params);

  if (ContentFrame()) {
    FrameLoadRequest frame_load_request(GetDocument().domWindow(), request);
    frame_load_request.SetIsContainerInitiated(true);
    frame_load_request.SetClientNavigationReason(
        ClientNavigationReason::kFrameNavigation);
    WebFrameLoadType frame_load_type = WebFrameLoadType::kStandard;
    if (replace_current_item)
      frame_load_type = WebFrameLoadType::kReplaceCurrentItem;

    // Check if the existing frame is eligible to be lazy-loaded. This method
    // should be called before starting the navigation.
    if (LazyLoadIfPossible(url, request, frame_load_type)) {
      return true;
    }

    ContentFrame()->Navigate(frame_load_request, frame_load_type);
    return true;
  }

  if (!SubframeLoadingDisabler::CanLoadFrame(*this))
    return false;

  if (GetDocument().GetFrame()->GetPage()->SubframeCount() >=
      Page::MaxNumberOfFrames()) {
    return false;
  }

  LocalFrame* child_frame =
      GetDocument().GetFrame()->Client()->CreateFrame(frame_name, this);
  DCHECK_EQ(ContentFrame(), child_frame);
  if (!child_frame)
    return false;

  // Propagate attributes like 'csp' or 'anonymous' to the browser process.
  DidChangeAttributes();

  WebFrameLoadType child_load_type = WebFrameLoadType::kReplaceCurrentItem;
  // If the frame URL is not about:blank, see if it should do a
  // kReloadBypassingCache navigation, following the parent frame. If the frame
  // URL is about:blank, it should be committed synchronously as a
  // kReplaceCurrentItem navigation (see https://crbug.com/778318).
  if (url != BlankUrl() && !GetDocument().LoadEventFinished() &&
      GetDocument().Loader()->LoadType() ==
          WebFrameLoadType::kReloadBypassingCache) {
    child_load_type = WebFrameLoadType::kReloadBypassingCache;
    request.SetCacheMode(mojom::FetchCacheMode::kBypassCache);
  }

  // Plug-ins should not load via service workers as plug-ins may have their
  // own origin checking logic that may get confused if service workers respond
  // with resources from another origin.
  // https://w3c.github.io/ServiceWorker/#implementer-concerns
  if (IsPlugin())
    request.SetSkipServiceWorker(true);

  // Check if the newly created child frame is eligible to be lazy-loaded.
  // This method should be called before starting the navigation.
  if (!lazy_load_frame_observer_ &&
      LazyLoadIfPossible(url, request, child_load_type)) {
    return true;
  }

  FrameLoadRequest frame_load_request(GetDocument().domWindow(), request);
  frame_load_request.SetIsContainerInitiated(true);
  frame_load_request.SetClientNavigationReason(
      ClientNavigationReason::kInitialFrameNavigation);
  if (!child_frame->Loader().AllowRequestForThisFrame(
          frame_load_request, /*is_same_document_navigation=*/false)) {
    return false;
  }
  child_frame->Loader().StartNavigation(frame_load_request, child_load_type);

  return true;
}

void HTMLFrameOwnerElement::CancelPendingLazyLoad() {
  if (!lazy_load_frame_observer_)
    return;
  lazy_load_frame_observer_->CancelPendingLazyLoad();
}

bool HTMLFrameOwnerElement::ShouldLazyLoadChildren() const {
  return should_lazy_load_children_;
}

// This is the FrameOwner concept of display-locked
bool HTMLFrameOwnerElement::IsDisplayLocked() const {
  if (Frame* frame = GetDocument().GetFrame()) {
    if (FrameOwner* owner = frame->Owner(); owner && owner->IsDisplayLocked()) {
      return true;
    }
  }
  return DisplayLockUtilities::LockedInclusiveAncestorPreventingPaint(*this);
}

void HTMLFrameOwnerElement::UpdateThrottlingStatusAfterMove() {
  if (!ContentFrame()) {
    return;
  }
  if (FrameView* content_view = ContentFrame()->View()) {
    LocalFrameView* parent_view = GetDocument().View();
    bool display_locked =
        (parent_view && parent_view->IsDisplayLockThrottled()) ||
        IsDisplayLocked();
    content_view->UpdateRenderThrottlingStatus(
        content_view->IsHiddenForThrottling(),
        content_view->IsSubtreeThrottled(), display_locked,
        /*recurse=*/true);
  }
}

void HTMLFrameOwnerElement::ParseAttribute(
    const AttributeModificationParams& params) {
  if (params.name == html_names::kLoadingAttr) {
    LoadingAttributeValue loading = GetLoadingAttributeValue(params.new_value);
    if (loading == LoadingAttributeValue::kEager) {
      UseCounter::Count(GetDocument(),
                        WebFeature::kLazyLoadFrameLoadingAttributeEager);
    } else if (loading == LoadingAttributeValue::kLazy) {
      UseCounter::Count(GetDocument(),
                        WebFeature::kLazyLoadFrameLoadingAttributeLazy);
    }

    // Setting the loading attribute to eager should eagerly load any pending
    // requests, just as unsetting the loading attribute does if automatic lazy
    // loading is disabled.
    if (loading == LoadingAttributeValue::kEager ||
        (GetDocument().GetSettings() &&
         !CheckAndRecordIfShouldLazilyLoadFrame(
             GetDocument(), loading == LoadingAttributeValue::kLazy))) {
      should_lazy_load_children_ = false;
      if (lazy_load_frame_observer_ &&
          lazy_load_frame_observer_->IsLazyLoadPending()) {
        lazy_load_frame_observer_->LoadImmediately();
      }
    }
  } else {
    HTMLElement::ParseAttribute(params);
  }
}

mojom::blink::ColorScheme HTMLFrameOwnerElement::GetColorScheme() const {
  if (const auto* style = GetComputedStyle())
    return style->UsedColorScheme();
  return mojom::blink::ColorScheme::kLight;
}

void HTMLFrameOwnerElement::SetColorScheme(
    mojom::blink::ColorScheme color_scheme) {
  Document* doc = contentDocument();
  if (doc && doc->GetFrame()) {
    doc->WillChangeFrameOwnerProperties(
        MarginWidth(), MarginHeight(), ScrollbarMode(), IsDisplayNone(),
        color_scheme, GetPreferredColorScheme());
  }
  FrameOwnerPropertiesChanged();
}

mojom::blink::PreferredColorScheme
HTMLFrameOwnerElement::GetPreferredColorScheme() const {
  return preferred_color_scheme_;
}

void HTMLFrameOwnerElement::SetPreferredColorScheme(
    mojom::blink::PreferredColorScheme preferred_color_scheme) {
  if (preferred_color_scheme_ == preferred_color_scheme) {
    return;
  }
  preferred_color_scheme_ = preferred_color_scheme;
  Document* doc = contentDocument();
  if (doc && doc->GetFrame()) {
    doc->WillChangeFrameOwnerProperties(
        MarginWidth(), MarginHeight(), ScrollbarMode(), IsDisplayNone(),
        GetColorScheme(), preferred_color_scheme);
  }
  FrameOwnerPropertiesChanged();
}

void HTMLFrameOwnerElement::Trace(Visitor* visitor) const {
  visitor->Trace(content_frame_);
  visitor->Trace(embedded_content_view_);
  visitor->Trace(lazy_load_frame_observer_);
  HTMLElement::Trace(visitor);
  FrameOwner::Trace(visitor);
}

// static
network::ParsedPermissionsPolicy
HTMLFrameOwnerElement::GetLegacyFramePolicies() {
  network::ParsedPermissionsPolicy container_policy;
  {
    // Legacy frames are not allowed to enable the fullscreen feature. Add an
    // empty allowlist for the fullscreen feature so that the nested browsing
    //  context is unable to use the API, regardless of origin.
    // https://fullscreen.spec.whatwg.org/#model
    network::ParsedPermissionsPolicyDeclaration allowlist(
        network::mojom::PermissionsPolicyFeature::kFullscreen);
    container_policy.push_back(allowlist);
  }
  {
    // Legacy frames are unable to enable the unload feature via permissions
    // policy as they have no `allow` attribute. To make it possible to continue
    // to enable unload handlers, this pushes an allowlist to allow it for all
    // origins. Even with this, it still requires permission from the containing
    // frame for the origin.
    // https://fergald.github.io/docs/explainers/permissions-policy-deprecate-unload.html
    network::ParsedPermissionsPolicyDeclaration allowlist(
        network::mojom::PermissionsPolicyFeature::kUnload, {}, std::nullopt,
        /*matches_all_origins=*/true, /*matches_opaque_src=*/true);
    container_policy.push_back(allowlist);
  }
  return container_policy;
}

void HTMLFrameOwnerElement::DidRecalcStyle(
    const StyleRecalcChange style_recalc_change) {
  HTMLElement::DidRecalcStyle(style_recalc_change);
  SetPreferredColorScheme(
      GetDocument().GetStyleEngine().ResolveColorSchemeForEmbedding(
          GetComputedStyle()));

  mojom::blink::FrameResponsiveSizing new_responsive_sizing =
      GetResponsiveSizing();
  if (new_responsive_sizing != responsive_sizing_) {
    responsive_sizing_ = new_responsive_sizing;
    FrameOwnerPropertiesChanged();
  }
}

mojom::blink::FrameResponsiveSizing HTMLFrameOwnerElement::GetResponsiveSizing()
    const {
  if (const ComputedStyle* style = GetComputedStyle()) {
    switch (style->FrameSizing()) {
      case EFrameSizing::kAuto:
        return mojom::blink::FrameResponsiveSizing::kNone;
      case EFrameSizing::kContentWidth:
        return mojom::blink::FrameResponsiveSizing::kWidth;
      case EFrameSizing::kContentHeight:
        return mojom::blink::FrameResponsiveSizing::kHeight;
      case EFrameSizing::kContentInlineSize:
        return style->IsHorizontalWritingMode()
                   ? mojom::blink::FrameResponsiveSizing::kWidth
                   : mojom::blink::FrameResponsiveSizing::kHeight;
      case EFrameSizing::kContentBlockSize:
        return style->IsHorizontalWritingMode()
                   ? mojom::blink::FrameResponsiveSizing::kHeight
                   : mojom::blink::FrameResponsiveSizing::kWidth;
    }
  }
  return mojom::blink::FrameResponsiveSizing::kNone;
}

}  // namespace blink
